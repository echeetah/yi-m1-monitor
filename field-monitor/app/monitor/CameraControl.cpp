#include "CameraControl.h"
#include <QJsonDocument>
#include <QJsonArray>
#include <QSharedPointer>
#include <QJsonObject>
#include <QEventLoop>
#include <QFile>
#include <QProcess>
#include <QNetworkReply>
#include <QUrl>
#include <QUrlQuery>
#include <QVariant>
#include <QDebug>

static const char* CAMERA_HOST = "192.168.0.10";

CameraControl::CameraControl(QObject* parent) : QObject(parent) {
    m_statusTimer.setInterval(5000);
    connect(&m_statusTimer, &QTimer::timeout, this, &CameraControl::pollStatus);

    /* Повторы РЕДКИЕ и только когда сеть камеры уже есть.
     *
     * В оригинале подключение вообще ручное: пользователь нажимает Connect. Мы
     * автоматизируем, потому что это прибор, а не приложение, — но частые
     * повторы вредны. Каждая попытка это три HTTP-запроса, включая
     * RCStopRemoteCtl; на камере, которая обслуживает одного клиента и туго
     * отвечает, они накладываются и мешают друг другу.
     *
     * Поэтому: раз в 20 секунд вместо восьми, и только если прибор уже в сети
     * камеры. Нет сети — подключаться некуда, и долбить эфир незачем. */
    m_retryTimer.setInterval(20000);
    connect(&m_retryTimer, &QTimer::timeout, this, [this]() {
        // После явного «отключиться» прибор не должен подключаться сам обратно.
        if (m_sessionActive || !m_autoConnect || m_state == ConnState::Disconnecting)
            return;
        if (!onCameraNetwork())
            return;
        startSession();
    });
    m_retryTimer.start();
}

void CameraControl::enqueueHttp(std::function<void()> start) {
    if (m_httpQueue.size() >= MAX_HTTP_QUEUE) {
        /* Камера молчит и очередь распухла. Выбрасываем САМОЕ СТАРОЕ: оно уже
           неактуально (опрос состояния пятиминутной давности никому не нужен),
           а свежая команда оператора — нужна. */
        m_httpQueue.dequeue();
        qWarning("очередь запросов переполнена, отброшен самый старый");
    }
    m_httpQueue.enqueue(std::move(start));
    pumpHttp();
}

void CameraControl::pumpHttp() {
    if (m_httpBusy || m_httpQueue.isEmpty())
        return;
    m_httpBusy = true;
    const auto op = m_httpQueue.dequeue();
    op();
}

void CameraControl::httpFinished() {
    m_httpBusy = false;
    /* Следующий запрос — ЧЕРЕЗ ЦИКЛ СОБЫТИЙ, а не прямо отсюда: этот вызов
       происходит внутри обработчика finished, и запускать оттуда новый запрос
       значит наращивать стек на каждый элемент очереди. */
    QTimer::singleShot(0, this, [this]() { pumpHttp(); });
}

void CameraControl::setBattery(int percent) {
    if (percent == m_battery)
        return;
    m_battery = percent;
    emit batteryChanged(percent);
}

void CameraControl::send(const QString& command,
                         std::function<void(bool, const QString&)> done) {
    QUrl url;
    url.setScheme("http");
    url.setHost(CAMERA_HOST);
    url.setPath("/");
    QUrlQuery q;
    q.addQueryItem("data", QString("{\"command\":\"%1\"}").arg(command));
    url.setQuery(q);

    enqueueHttp([this, url, command, done]() {
        QNetworkRequest req(url);
        req.setTransferTimeout(5000);
        QNetworkReply* reply = m_net.get(req);
        connect(reply, &QNetworkReply::finished, this, [this, reply, command, done]() {
            const bool http_ok = reply->error() == QNetworkReply::NoError;
            /* Тело читаем и при HTTP-ошибке, если ответ вообще был: на неверное
               значение настройки камера отвечает 404 с телом, и именно оно нужно,
               чтобы объяснить оператору, ЧТО отклонено. При сетевой ошибке
               (статуса нет, устройство закрыто) читать по-прежнему нечего. */
            const bool hadHttpResponse =
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).isValid();
            const QByteArray body = (http_ok || hadHttpResponse) ? reply->readAll()
                                                                : QByteArray();
            // Камера отвечает {"code":200,...}. Именно 200, не 0.
            bool ok = false;
            if (http_ok) {
                const QJsonObject o = QJsonDocument::fromJson(body).object();
                ok = o.value("code").toInt() == 200;
            }
            if (ok && command == "GetCameraStatus") {
                const QJsonObject data =
                    QJsonDocument::fromJson(body).object().value("data").toObject();
                setBattery(data.value("batteryLevel").toString().toInt());
                /* Сколько снимков осталось при текущем качестве. Других полей
                   в ответе нет (проверено 25.10.2026: batteryLevel, SurplusPhotoCnts,
                   lenVer, lenType) — состояния карты и записи в нём не бывает. */
                bool shotsOk = false;
                const int shots = data.value("SurplusPhotoCnts").toString().toInt(&shotsOk);
                if (shotsOk)
                    emit shotsLeftChanged(shots);
            }
            emit commandDone(command, ok, QString::fromUtf8(body));
            if (done)
                done(ok, QString::fromUtf8(body));
            reply->deleteLater();
            httpFinished();
        });
    });
}

/* Есть ли у прибора адрес в сети камеры. Без него подключаться некуда, и
   попытки только засоряют эфир и журнал. */
bool CameraControl::onCameraNetwork() const {
    QFile f("/proc/net/route");
    if (!f.open(QIODevice::ReadOnly))
        return true;        // не смогли проверить — не мешаем
    QProcess p;
    p.start("ip", {"-4", "addr", "show", "wlan0"});
    p.waitForFinished(1500);
    return QString::fromUtf8(p.readAllStandardOutput()).contains("192.168.0.");
}

void CameraControl::setState(ConnState st) {
    if (m_state == st)
        return;
    m_state = st;
    emit stateChanged(st);
}

void CameraControl::stopSession(bool recording) {
    setState(ConnState::Disconnecting);
    m_statusTimer.stop();
    auto finish = [this]() {
        m_sessionActive = false;
        setBattery(-1);
        setState(ConnState::Disconnected);
        /* Сеанс закрыт: теперь можно отпускать сеть камеры. Раньше сеть гасили
           по таймеру 1.5 с, не дожидаясь этих команд, — и камера оставалась с
           занятым слотом. */
        emit sessionClosed();
    };
    if (recording) {
        send("VideoRecordingStop", [this, finish](bool, const QString&) {
            send("RCStopRemoteCtl", [finish](bool, const QString&) { finish(); });
        });
    } else {
        send("RCStopRemoteCtl", [finish](bool, const QString&) { finish(); });
    }
}

void CameraControl::releaseSessionBlocking(bool recording) {
    if (!m_sessionActive)
        return;
    /* Очередь ОБНУЛЯЕТСЯ: всё, что в ней ждало, относится к сеансу, который мы
       сейчас закрываем, и отправлять это уже некуда. Обе команды идут мимо
       очереди намеренно — они последние и обязаны уйти сейчас. */
    m_httpQueue.clear();
    m_httpBusy = false;
    ++m_sessionEpoch;
    /* И опрос состояния тоже останавливаем: его таймер может сработать внутри
       вложенного цикла ожидания ниже и поставить второй HTTP-запрос параллельно
       с освобождением слота. */
    m_statusTimer.stop();

    auto blockingSend = [this](const QString& command, int timeoutMs) {
        QUrl url;
        url.setScheme("http");
        url.setHost(CAMERA_HOST);
        url.setPath("/");
        QUrlQuery q;
        q.addQueryItem("data", QString("{\"command\":\"%1\"}").arg(command));
        url.setQuery(q);

        QNetworkRequest req(url);
        req.setTransferTimeout(timeoutMs);
        QNetworkReply* reply = m_net.get(req);
        /* Ждём ответа: асинхронный вызов не успеет уйти, если следом процесс
           завершается. Таймаут на команду — потолок, дольше держать выход нельзя. */
        QEventLoop loop;
        connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
        loop.exec();
        reply->deleteLater();
    };

    /* Тем же порядком, что и stopSession(): сначала закрыть файл записи, иначе
       последний клип останется нефинализированным. Потом — освободить слот.
       Суммарный потолок выхода — 3.5 с. */
    if (recording)
        blockingSend("VideoRecordingStop", 1500);
    blockingSend("RCStopRemoteCtl", 2000);
    qInfo("слот камеры отпущен при выходе");
    m_sessionActive = false;
}

void CameraControl::reset() {
    m_statusTimer.stop();
    m_sessionActive = false;
    m_startInFlight = false;
    setBattery(-1);
    /* Накопленные запросы принадлежали прежнему сеансу. Отправить их после
       сброса значит получить пачку отказов и, что хуже, занять камеру ими в тот
       момент, когда мы открываем новый сеанс. Уже улетевший запрос дождётся
       ответа сам и освободит очередь через httpFinished. */
    m_httpQueue.clear();
    /* Новое поколение: всё, что вернётся от прежнего сеанса, теперь никого не
       касается и молча отбрасывается в колбэках startSession. */
    ++m_sessionEpoch;
    setState(ConnState::Disconnected);
}

void CameraControl::startSession() {
    if (m_state == ConnState::Disconnecting)
        return;     // слот ещё не отпущен, подключаться рано
    if (m_startInFlight)
        return;     // уже запускаемся, второй заход всё сломает
    if (m_sessionActive)
        return;     // сеанс уже открыт, перезапускать нечего
    m_startInFlight = true;
    setState(ConnState::Connecting);
    // Всё, что вернётся из этой попытки, действительно только для этого поколения.
    const int epoch = m_sessionEpoch;

    /* Если сеанс уже когда-то открывался, сначала ОТПУСКАЕМ слот.
     *
     * Камера обслуживает ровно одного клиента. Когда связь рвётся, мы узнаём об
     * этом только по молчанию камеры и объявляем сеанс потерянным У СЕБЯ — а она
     * продолжает считать слот занятым. Дальше каждая попытка подключиться
     * отлетает с {"code":1515,"data":"RC only one"}, и прибор крутится в этом
     * кругу до полного пересопряжения по BLE, которое сбрасывает состояние
     * камеры. Ровно это и наблюдалось: «подключается, один кадр, отключается».
     *
     * RCStopRemoteCtl шлём вслепую, не дожидаясь ответа: если слот и так
     * свободен, команда безвредна. */
    if (m_everConnected)
        send("RCStopRemoteCtl");

    send("GetCameraStatus", [this, epoch](bool ok, const QString& body) {
        if (epoch != m_sessionEpoch)
            return;             // сеанс отменён, пока шёл запрос
        if (!ok) {
            m_startInFlight = false;
            setState(ConnState::Disconnected);
            emit sessionFailed(QString("камера не отвечает: %1").arg(body.left(120)));
            return;
        }
        send("RCStartRemoteCtl", [this, epoch](bool ok2, const QString& body2) {
            if (epoch != m_sessionEpoch)
                return;
            if (!ok2) {
                /* Отдельный случай: слот занят. Тогда не считаем это ошибкой —
                   отпускаем слот и пробуем ещё раз, один раз, чтобы не устроить
                   бесконечную череду. */
                if (body2.contains("only one") || body2.contains("1515")) {
                    qWarning("камера держит слот занятым, отпускаем и пробуем ещё раз");
                    send("RCStopRemoteCtl", [this, epoch](bool, const QString&) {
                        if (epoch != m_sessionEpoch)
                            return;
                        send("RCStartRemoteCtl", [this, epoch](bool ok3, const QString& b3) {
                            if (epoch != m_sessionEpoch)
                                return;
                            m_startInFlight = false;
                            if (!ok3) {
                                setState(ConnState::Error);
                                emit sessionFailed("слот освободить не удалось: " + b3.left(120));
                                return;
                            }
                            m_sessionActive = true;
                            m_everConnected = true;
                            m_statusFailures = 0;
                            m_statusTimer.start();
                            setState(ConnState::Connected);
                            emit sessionStarted();
                        });
                    });
                    return;
                }
                m_startInFlight = false;
                setState(ConnState::Error);
                emit sessionFailed(QString("RCStartRemoteCtl отклонена: %1").arg(body2.left(120)));
                return;
            }
            m_startInFlight = false;
            m_sessionActive = true;
            m_everConnected = true;
            m_statusFailures = 0;
            m_statusTimer.start();
            setState(ConnState::Connected);
            emit sessionStarted();
        });
    });
}

void CameraControl::pollStatus() {
    send("GetCameraStatus", [this](bool ok, const QString&) {
        if (!m_sessionActive)
            return;
        if (ok) {
            m_statusFailures = 0;
            return;
        }
        /* Пока идут кадры — сеанс жив, что бы ни отвечал опрос состояния.
           Канал до камеры рваный (задержка гуляет 1-332 мс), и HTTP на нём
           замолкает куда раньше, чем прекращается поток. Объявив потерю в этот
           момент, мы сами обрываем работающее соединение — а камера остаётся с
           занятым слотом и дальше не пускает вовсе. */
        if (m_lastFrame.isValid() && m_lastFrame.elapsed() < 5000) {
            m_statusFailures = 0;
            return;
        }

        /* Разрыв объявляем только после ТРЁХ неудач подряд.
           Одной мало: замечено на живом приборе — пока идёт список файлов или
           тянутся миниатюры, камера не успевает ответить на опрос состояния, и
           связь «терялась» на ровном месте прямо во время работы. В оригинале
           по той же причине счётчик подряд идущих неудач. */
        if (++m_statusFailures < 3)
            return;
        m_statusFailures = 0;
        m_sessionActive = false;
        m_statusTimer.stop();
        setBattery(-1);
        /* Обязательно сообщаем камере, что уходим. Иначе она держит слот, и все
           последующие подключения получают "RC only one". */
        send("RCStopRemoteCtl");
        setState(ConnState::Disconnected);
        emit sessionFailed("связь с камерой потеряна");
    });
}

/* Запись настройки: {"command": ..., "<param>": "<value>"}. Имя параметра у
   каждой настройки своё и не совпадает с именем поля в метаданных — например,
   разрешение видео читается из VideoFormat, а пишется параметром Resolution. */
void CameraControl::setSetting(const QString& command, const QString& param,
                               const QString& value) {
    QUrl url;
    url.setScheme("http");
    url.setHost(CAMERA_HOST);
    url.setPath("/");
    QUrlQuery q;
    q.addQueryItem("data", QString("{\"command\":\"%1\",\"%2\":\"%3\"}")
                               .arg(command, param, value));
    url.setQuery(q);
    enqueueHttp([this, url, command, value]() {
        QNetworkRequest req(url);
        req.setTransferTimeout(5000);
        QNetworkReply* reply = m_net.get(req);
        connect(reply, &QNetworkReply::finished, this, [this, reply, command, value]() {
            const bool http_ok = reply->error() == QNetworkReply::NoError;
            /* Как и в send(): тело нужно и при HTTP-ошибке — по нему оператор
               увидит, чем именно камера недовольна. */
            const bool hadHttpResponse =
                reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).isValid();
            const QByteArray body = (http_ok || hadHttpResponse) ? reply->readAll()
                                                                : QByteArray();
            bool ok = false;
            if (http_ok)
                ok = QJsonDocument::fromJson(body).object().value("code").toInt() == 200;
            qInfo("%s %s -> %s", qPrintable(command), qPrintable(value), ok ? "ок" : "отказ");
            emit commandDone(command, ok, QString::fromUtf8(body));
            reply->deleteLater();
            httpFinished();
        });
    });
}

/* Общий запрос с произвольным телом: команды файлов сложнее «одного слова» —
   у списка есть диапазон, у миниатюры путь, у удаления массив. */
void CameraControl::rawGet(const QString& json,
                           std::function<void(QNetworkReply*)> onFinished, int timeoutMs,
                           std::function<void(QNetworkReply*)> onCreated) {
    QUrl url;
    url.setScheme("http");
    url.setHost(CAMERA_HOST);
    url.setPath("/");
    QUrlQuery q;
    q.addQueryItem("data", json);
    url.setQuery(q);

    enqueueHttp([this, url, onFinished, timeoutMs, onCreated]() {
        QNetworkRequest req(url);
        req.setTransferTimeout(timeoutMs);
        QNetworkReply* reply = m_net.get(req);
        /* Даём вызывающему подключиться к ответу ДО его завершения: миниатюры
           читаются по кускам, чтобы оборвать приём, если камера вместо картинки
           погнала целый клип. */
        if (onCreated)
            onCreated(reply);
        connect(reply, &QNetworkReply::finished, this, [this, reply, onFinished]() {
            /* Обработчик вызывающего идёт ПЕРЕД освобождением очереди: он читает
               тело ответа, и следующий запрос не должен стартовать, пока ответ
               ещё разбирается. */
            if (onFinished)
                onFinished(reply);
            reply->deleteLater();
            httpFinished();
        });
    });
}

void CameraControl::listFiles() {
    rawGet("{\"command\":\"GetFileList\",\"range_start\":\"0\",\"range_end\":\"200\","
           "\"filetype\":\"all\"}",
           [this](QNetworkReply* reply) {
        QStringList paths;
        if (reply->error() == QNetworkReply::NoError) {
            const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
            const QJsonValue data = o.value("data");
            /* Формат ответа плавает: то массив строк, то массив объектов с
               полем path/name/file. Оригинал разбирает все варианты, потому что
               встречал их на живых прошивках. */
            const QJsonArray arr = data.isArray() ? data.toArray()
                                                  : data.toObject().value("files").toArray();
            for (const QJsonValue& v : arr) {
                if (v.isString()) {
                    paths << v.toString();
                } else if (v.isObject()) {
                    const QJsonObject e = v.toObject();
                    QString p = e.value("path").toString();
                    if (p.isEmpty()) p = e.value("name").toString();
                    if (p.isEmpty()) p = e.value("file").toString();
                    if (!p.isEmpty()) paths << p;
                }
            }
        }
        qInfo("файлов на карте: %d", int(paths.size()));
        emit fileListReady(paths);
    });
}

void CameraControl::fetchThumbnail(const QString& path, const QString& quality,
                                   bool reportProgress) {
    /* ВИДЕО НЕ ЗАПРАШИВАЕМ ВОВСЕ.
     *
     * Камера не соблюдает параметр качества для видеофайлов: вместо миниатюры
     * она начинает слать КЛИП ЦЕЛИКОМ, сотни мегабайт. Разобрано в основном
     * проекте (camera_session.py, _do_fetch_image, правка 24.07.2026), и это
     * ровно то, что мы наблюдали: список файлов открыт — канал забит, поток
     * падает до кадра в несколько секунд, а затем камера перестаёт отвечать по
     * HTTP вовсе. Она обслуживает одного клиента, и брошенный на полуответе
     * запрос вешает её целиком.
     */
    const QString lower = path.toLower();
    if (lower.endsWith(".mp4") || lower.endsWith(".mov") || lower.endsWith(".avi")) {
        emit thumbnailReady(path, QImage());
        return;
    }

    /* Потолок на объём. Если камера всё же начнёт слать целый файл (например,
       расширение окажется незнакомым), мы перестаём копить, но ПРОДОЛЖАЕМ
       читать до конца. Дочитать обязательно: оборванный на полуслове ответ
       оставляет камеру писать в закрытый сокет, после чего её HTTP встаёт. */
    auto buf = QSharedPointer<QByteArray>::create();
    auto over = QSharedPointer<bool>::create(false);

    /* «resulotion» — опечатка САМОЙ КАМЕРЫ в имени параметра. Повторяем её
        буквально, иначе запрос не понимается. */
    rawGet(QString("{\"command\":\"GetFile\",\"path\":\"%1\",\"resulotion\":\"%2\"}")
               .arg(path, quality),
           [this, buf, over, path](QNetworkReply* reply) {
               QImage img;
               if (!*over && reply->error() == QNetworkReply::NoError)
                   img.loadFromData(*buf);
               emit thumbnailReady(path, img);
           },
           15000,
           [this, buf, over, path, reportProgress](QNetworkReply* reply) {
               if (reportProgress) {
                   connect(reply, &QNetworkReply::downloadProgress, this,
                           [this](qint64 received, qint64 total) {
                       emit previewProgress(received, total);
                   });
               }
               connect(reply, &QNetworkReply::readyRead, this, [reply, buf, over, path]() {
                   const QByteArray chunk = reply->readAll();
                   if (*over)
                       return;                      // дочитываем и выбрасываем
                   buf->append(chunk);
                   if (buf->size() > 4 * 1024 * 1024) {
                       *over = true;
                       buf->clear();
                       qWarning("миниатюра %s: камера шлёт файл целиком, дочитываем и бросаем",
                                qPrintable(path));
                   }
               });
           });
}

void CameraControl::deleteFile(const QString& path) {
    rawGet(QString("{\"command\":\"DeleteFile\",\"file_list\":[\"%1\"]}").arg(path),
           [this, path](QNetworkReply* reply) {
               bool ok = false;
               if (reply->error() == QNetworkReply::NoError)
                   ok = QJsonDocument::fromJson(reply->readAll()).object()
                            .value("code").toInt() == 200;
               qInfo("удаление %s -> %s", qPrintable(path), ok ? "ок" : "отказ");
               emit fileDeleted(path, ok);
           });
}

void CameraControl::shootPhoto()     { send("RCDoShooting"); }
void CameraControl::startRecording(std::function<void(bool, const QString&)> done) {
    send("VideoRecordingStart", done);
}
void CameraControl::stopRecording(std::function<void(bool, const QString&)> done) {
    send("VideoRecordingStop", done);
}
