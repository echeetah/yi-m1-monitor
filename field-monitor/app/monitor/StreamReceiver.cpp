#include "StreamReceiver.h"
#include <QDataStream>
#include <QDebug>
#include <QElapsedTimer>
#include <QHostAddress>
#include <sys/socket.h>

static const quint16 STREAM_PORT = 54321;
static const int HEADER_SIZE = 12;      // номер кадра, всего кусков, номер куска
static const int METADATA_SIZE = 2048;  // первые байты собранного кадра — не JPEG

StreamReceiver::StreamReceiver(QObject* parent)
    : QThread(parent), m_running(true), m_framePending(false), m_seqCounter(0) {
    /* Четыре слота, а не два. Кадр с потерянными кусками не соберётся никогда и
       занимает слот до вытеснения; при двух слотах один такой оставлял ровно
       один рабочий, и новые кадры начинали вытеснять друг друга, не успевая
       собраться — на живом приборе это дало падение с 17 до 1 кадра в секунду. */
    m_pending.resize(16);
}

StreamReceiver::~StreamReceiver() {
    stop();
    wait();
}

void StreamReceiver::stop() {
    m_running = false;
}

void StreamReceiver::takeStats(int& datagrams, int& completed, int& stale, int& evicted, int& missing) {
    datagrams = m_statDatagrams.exchange(0);
    completed = m_statCompleted.exchange(0);
    stale     = m_statStale.exchange(0);
    /* Присваивать строго по имени параметра. Раньше здесь стояло наоборот —
       evicted получал m_statMissing, а missing получал m_statEvicted, — и в
       журнал число вытесненных кадров и сумма недостающих кусков уходили под
       чужими подписями. Отсюда взялось «недобранных ноль, цепочка чистая»:
       читали не то поле. */
    evicted   = m_statEvicted.exchange(0);
    missing   = m_statMissing.exchange(0);
}

StreamReceiver::IntakeStats StreamReceiver::takeIntakeStats() {
    IntakeStats s;
    s.total             = m_statDgTotal.exchange(0);
    s.rejected          = m_statRejected.exchange(0);
    s.duplicate         = m_statDuplicate.exchange(0);
    s.started           = m_statStarted.exchange(0);
    s.expectedOfDropped = m_statExpected.exchange(0);
    /* Пик за промежуток, а не с начала работы: иначе одна давняя заминка
       навсегда осталась бы в журнале и перестала что-либо значить. */
    s.maxGapMs          = m_statMaxGapMs.exchange(0);
    s.gapsOver50ms      = m_statGapsOver50.exchange(0);
    s.lateIdx           = m_statLateIdx.exchange(0);
    return s;
}

void StreamReceiver::releaseFrame() {
    /* Окно отрисовало кадр. Если пока оно рисовало, успел собраться новый —
       сразу отдаём самый свежий, не дожидаясь следующей датаграммы. */
    QByteArray jpeg, meta;
    {
        QMutexLocker lock(&m_latestLock);
        jpeg.swap(m_latestJpeg);
        meta.swap(m_latestMeta);
    }
    if (!jpeg.isEmpty()) {
        emit frameReady(jpeg, meta);
        return;         // m_framePending остаётся взведённым: кадр снова в работе
    }
    m_framePending = false;
}

/*
 * ПОКАЗ НЕПОЛНЫХ КАДРОВ — ПРОБОВАЛИ И ОТКАЗАЛИСЬ (28.07.2026).
 *
 * Замысел был такой: камера начинает свои тридцать кадров, а собирается
 * половина, при том что недобранным не хватает всего 4-7% кусков — одного-двух
 * пакетов из сорока. Кадр выбрасывался целиком, и ровно на этом терялась
 * половина частоты. JPEG разбирается последовательно, поэтому кадр с дырой
 * показывается почти весь: портится полоса ниже места пропажи.
 *
 * Сделали, замерили на живом приборе: спасалось 1-3 кадра в секунду. Владелец
 * посмотрел и забраковал — полосы мусора мешают работать сильнее, чем низкая
 * частота. Монитор нужен, чтобы оценивать картинку: артефакт врёт оператору о
 * кадре, а фокус-пикинг вдобавок подсвечивает границу мусора как резкую деталь.
 *
 * Вывод: показываем ТОЛЬКО целые кадры. Частоту поднимать надо, уменьшая потери
 * в эфире, а не достраивая то, что не долетело.
 */

/* Возвращает слот для кадра frameIdx, при необходимости заводя новый.
   nullptr означает «новый кадр сейчас не начинаем». */
IncompleteFrame* StreamReceiver::slotFor(uint32_t frameIdx, uint32_t totalPieces) {
    for (auto& frame : m_pending) {
        if (frame.active && frame.frameIdx == frameIdx) {
            /* Число кусков обязано совпадать с тем, что объявил первый пришедший
               кусок этого кадра. Если нет — датаграмма чужая или битая, а сверять
               pieceIdx с ней означало бы писать мимо выделенного вектора. */
            if (frame.expectedPieces != totalPieces)
                return nullptr;
            return &frame;
        }
    }

    /* ОПОЗДАВШИЙ КУСОК НЕ ВОСКРЕШАЕТ КАДР.
       Слота для этого кадра нет — либо он уже собран, либо вытеснен. Если его
       номер не новее последнего собранного, кусок бесполезен: показывать этот
       кадр мы всё равно не станем. А завести под него слот значит вытеснить
       живой кадр, который сейчас собирается, и тогда одна потеря выбивает
       соседей — каскад. Он и виден в журнале: «кадров начато 55» при тридцати
       отправленных камерой, то есть один кадр начинался по нескольку раз.
       Сравнение через разность со знаком — счётчик кадров камеры переполняется
       и идёт по кругу, прямое < здесь однажды сработало бы наоборот. */
    /* Вторая страховка к окну ниже: если давно не собрано ни одного кадра,
       планка неверна по определению — держать её значит длить залипание.
       Три секунды: при тридцати кадрах в секунду это заведомо не заминка. */
    if (m_haveCompleted && m_sinceCompleted.isValid() && m_sinceCompleted.elapsed() > 3000) {
        qInfo("три секунды без собранного кадра — планка номеров сброшена");
        m_haveCompleted = false;
    }

    if (m_haveCompleted) {
        const int32_t behind = int32_t(frameIdx - m_lastCompletedIdx);
        /* ОКНО, а не просто «номер меньше». Камера начинает нумерацию заново
           каждый раз, когда поток перезапускается (RCStopRemoteCtl и следом
           RCStartRemoteCtl), и тогда номера падают с многих тысяч до нуля. Без
           окна это выглядело бы как бесконечная череда опоздавших: планка стоит
           высоко, новые кадры её никогда не перешагнут, и поток отвергался бы
           ЦЕЛИКОМ И НАВСЕГДА. Проверено вживую 28.07.2026 — ноль кадров при
           исправной камере, отвечающей на RCStartRemoteCtl кодом 200.
           Поэтому отставание отсекается только БЛИЗКОЕ: далеко назад — это не
           опоздавший кусок, а новая нумерация. */
        static const int32_t LATE_WINDOW = 512;
        if (behind <= 0 && behind > -LATE_WINDOW) {
            m_statLateIdx++;
            return nullptr;
        }
        if (behind <= -LATE_WINDOW) {
            qInfo("нумерация кадров пошла заново (%u после %u) — поток перезапущен",
                  frameIdx, m_lastCompletedIdx);
            m_haveCompleted = false;
        }
    }

    IncompleteFrame* target = nullptr;
    for (auto& frame : m_pending) {
        if (!frame.active) {
            target = &frame;
            break;
        }
    }
    if (!target) {
        /* Свободных нет — вытесняем кадр с САМЫМ СТАРЫМ номером, а не тот, что
           раньше начат: старый кадр уже неинтересен, даже если досбирается. */
        target = &m_pending[0];
        for (auto& frame : m_pending)
            if (frame.frameIdx < target->frameIdx)
                target = &frame;
        if (target->active) {
            m_statEvicted++;
            /* Сколько кусков не хватило вытесненному кадру. Один-два означают
               потерю в эфире; много — что мы отняли слот слишком рано. */
            m_statMissing += int(target->expectedPieces - target->receivedCount);
            // Со сколькими сравнивать: доля решает, хвост это или уход радио.
            m_statExpected += int(target->expectedPieces);
        }
    }

    /* Кадр НАЧАТ: первый его кусок увиден. Считается здесь, а не при сборке —
       в этом и смысл, начатые против собранных показывают, шлёт ли камера. */
    m_statStarted++;
    target->reset();
    target->active = true;
    target->frameIdx = frameIdx;
    target->expectedPieces = totalPieces;
    target->seq = ++m_seqCounter;
    target->pieces.resize(totalPieces);
    return target;
}

void StreamReceiver::run() {
    QUdpSocket socket;
    if (!socket.bind(QHostAddress::Any, STREAM_PORT, QUdpSocket::ShareAddress)) {
        /* Без этой проверки приложение молча показывало бы пустой экран, и мы
           искали бы причину в камере, сети или декодировании. */
        const QString reason = socket.errorString();
        qWarning() << "не удалось занять UDP" << STREAM_PORT << ":" << reason;
        emit bindFailed(reason);
        return;
    }

    /* Поток даёт около 1260 датаграмм в секунду. Приёмный буфер по умолчанию
       мал, и при задержке отрисовки ядро начнёт выбрасывать пакеты.
       Запрошенное значение ядро молча урезает до net.core.rmem_max, поэтому
       читаем обратно и пишем в журнал: иначе «мы просили мегабайт» и «нам дали
       мегабайт» легко перепутать, а это разные подозреваемые. */
    int rcvbuf = 4 * 1024 * 1024;
    setsockopt(socket.socketDescriptor(), SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));
    int granted = 0;
    socklen_t glen = sizeof(granted);
    getsockopt(socket.socketDescriptor(), SOL_SOCKET, SO_RCVBUF, &granted, &glen);
    qInfo("приёмный буфер: запрошено %d, выдано %d байт", rcvbuf, granted);

    /* ПОДДЕРЖАНИЕ РАДИО В БОДРСТВОВАНИИ.
     *
     * Перенесено из приложения для iOS (LiveViewReceiver.swift, keepAliveHost),
     * где эта же беда была найдена полевыми замерами и описана дословно нашими
     * симптомами: частота скачет, а у потерянных кадров не хватает горстки
     * пакетов пачками.
     *
     * Суть: когда трафик выглядит односторонним (только входящий), Wi-Fi
     * засыпает между маячками точки доступа. Камера в это время копит пакеты в
     * своём крошечном буфере, он переполняется, и пакеты гибнут ДО передачи —
     * то есть до нас они не доходят вовсе, и ни счётчики ядра, ни размер
     * приёмного буфера этого не показывают.
     *
     * Лечится исходящим трафиком: содержимое и порт неважны, важна сама
     * радиоактивность. Интервал 100 мс подобран в оригинале по частоте маячков;
     * 250 мс пробовали — не хватило, окна сна оставались.
     *
     * У НАС ЭТО НЕ РАБОТАЕТ, поэтому по умолчанию выключено. Замерено на живом
     * приборе 28.07.2026, два варианта, оба хуже исходного:
     *
     *   порт 54321 (как в оригинале) — камера обрывает поток: стартует под
     *     тысячу датаграмм в секунду и через секунду падает до тридцати;
     *   порт 9 (заведомо свободный) — поток идёт, но кадрам не хватает уже по
     *     13-19 кусков вместо 3-8, доходит 1-17 кадров вместо двадцати.
     *
     * Причина, видимо, в другом радио и другом драйвере: у нас wcn36xx, а не
     * то, для чего писался оригинал. Отдельно проверено, что и выключение
     * штатного энергосбережения (`iw dev wlan0 set power_save off`) делает
     * ХУЖЕ, а не лучше.
     *
     * Код оставлен намеренно: он проверен, задокументирован, и включается одной
     * строкой, если появится причина попробовать снова.
     */
    /* Шлём ИЗ ТОГО ЖЕ сокета, что принимаем: тогда у датаграммы исходящий порт
       54321, как ждёт камера. Первая попытка с отдельным сокетом уходила со
       случайного порта, и поток тут же просел с тысячи датаграмм в секунду до
       полусотни — камера явно на это реагирует. В оригинале ровно поэтому
       sendto() вызывается на том же дескрипторе, что и recv(). */
    QElapsedTimer keepAliveClock;
    keepAliveClock.start();
    QElapsedTimer gapClock;     // время с предыдущей принятой датаграммы
    const QHostAddress cameraAddr("192.168.0.10");
    const QByteArray ping(1, '\0');
    /* Порт НЕ потоковый. В оригинале сказано, что порт неважен — важна сама
       радиоактивность, — но там он совпал с потоковым и работал. У нашей камеры
       посылка в 54321 обрывает поток: измерено дважды, стартует под тысячу
       датаграмм в секунду и через секунду падает до тридцати. Поэтому шлём в
       заведомо незанятый порт: камера ответит «порт недоступен», что нам и
       нужно — это тоже исходящий и входящий трафик, не трогающий поток. */
    const quint16 KEEPALIVE_PORT = 9;
    const int KEEPALIVE_MS = 0;      // 0 — выключено, см. разбор выше

    while (m_running) {
        if (KEEPALIVE_MS > 0 && keepAliveClock.elapsed() >= KEEPALIVE_MS) {
            socket.writeDatagram(ping, cameraAddr, KEEPALIVE_PORT);
            keepAliveClock.restart();
        }

        if (!socket.waitForReadyRead(100))
            continue;

        while (socket.hasPendingDatagrams()) {
            QByteArray datagram;
            datagram.resize(socket.pendingDatagramSize());
            socket.readDatagram(datagram.data(), datagram.size());

            /* Разрыв до предыдущей датаграммы. Меряется ДО разбора и до всех
               отказов: важен сам момент прихода, а не судьба содержимого. */
            if (gapClock.isValid()) {
                const qint64 gap = gapClock.elapsed();
                if (gap > 50)
                    m_statGapsOver50++;
                int prev = m_statMaxGapMs.load();
                while (gap > prev && !m_statMaxGapMs.compare_exchange_weak(prev, int(gap)))
                    ;
            }
            gapClock.restart();

            m_statDgTotal++;
            if (datagram.size() < HEADER_SIZE) {
                m_statRejected++;
                continue;
            }

            QDataStream stream(datagram);
            stream.setByteOrder(QDataStream::BigEndian);
            uint32_t frameIdx = 0, totalPieces = 0, pieceIdx = 0;
            stream >> frameIdx >> totalPieces >> pieceIdx;

            /* Верхняя граница ОБЯЗАТЕЛЬНА: totalPieces приходит с провода, и по
               нему дальше выделяется вектор кусков. Битый заголовок (кадр
               собирается из датаграмм, битые здесь норма) или чужая датаграмма
               на общий порт 54321 — и resize уходит на миллиарды элементов,
               то есть в отказ выделения и падение прибора посреди съёмки.
               Настоящий кадр это 30-40 кусков: 50 КБ JPEG по 1400 байт.
               Тысяча — потолок с запасом, как в LiveViewReceiver.swift. */
            static const uint32_t MAX_PIECES = 1024;
            if (totalPieces == 0 || totalPieces > MAX_PIECES || pieceIdx >= totalPieces) {
                m_statRejected++;
                continue;
            }

            IncompleteFrame* target = slotFor(frameIdx, totalPieces);
            if (!target) {
                m_statRejected++;
                continue;
            }

            if (pieceIdx >= target->pieces.size()) {
                m_statRejected++;
                continue;   // страховка: вектор всегда expectedPieces длиной
            }
            if (!target->pieces[pieceIdx].isEmpty()) {
                m_statDuplicate++;
                continue;   // повтор
            }

            m_statDatagrams++;
            target->pieces[pieceIdx] = datagram.mid(HEADER_SIZE);
            target->receivedCount++;

            if (target->receivedCount < target->expectedPieces)
                continue;

            QByteArray fullFrame;
            for (const auto& p : target->pieces)
                fullFrame.append(p);
            /* Планка для опоздавших кусков поднимается ДО reset: после него
               frameIdx в слоте уже не прочесть. */
            m_lastCompletedIdx = target->frameIdx;
            m_haveCompleted = true;
            m_sinceCompleted.restart();
            target->reset();

            if (fullFrame.size() <= METADATA_SIZE)
                continue;

            /* Если окно ещё рисует предыдущий кадр, этот не выбрасываем, а
               кладём про запас, вытесняя тот, что там лежал: на экран всегда
               должен идти самый свежий кадр, а не самый первый в очереди. */
            m_statCompleted++;
            if (m_framePending) {
                QMutexLocker lock(&m_latestLock);
                if (!m_latestJpeg.isEmpty())
                    m_statStale++;
                m_latestJpeg = fullFrame.mid(METADATA_SIZE);
                m_latestMeta = fullFrame.left(METADATA_SIZE);
                continue;
            }
            m_framePending = true;
            emit frameReady(fullFrame.mid(METADATA_SIZE), fullFrame.left(METADATA_SIZE));
        }
    }
}
