#include "UsageLog.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QThread>

/* Пути заданы заданием. Флаг проверяется один раз при старте: его наличие и
   есть включатель, содержимое не читается. */
static const char* FLAG_PATH = "/etc/yi-monitor/usage-log";
static const char* LOG_PATH = "/var/log/yi-usage.log";

/* Предел одного файла. 2 МиБ — это примерно полтора десятка тысяч строк, а
   событий в журнале не больше, чем действий человека: отрисовка кадров сюда не
   попадает. Обоснование на съёмочный день — в отчёте. */
static const qint64 MAX_FILE_BYTES = 2 * 1024 * 1024;

/* Потолок очереди. При зависшей eMMC события теряются, но память не растёт, а
   GUI-поток не ждёт: строка не влезла — выходим сразу. */
static const int MAX_QUEUED_BYTES = 256 * 1024;

/* Такт записи. Раз в секунду — достаточно часто, чтобы при аварийном выключении
   потерять не больше секунды действий, и достаточно редко, чтобы eMMC не
   тратила ресурс на строку за строкой. */
static const int FLUSH_MS = 1000;

UsageLog* UsageLog::s_instance = nullptr;

UsageLog::UsageLog() = default;
UsageLog::~UsageLog() = default;

void UsageLog::start() {
    if (s_instance)
        return;
    /* Нет флага — нет журнала. Ни файла, ни каталога не создаём. */
    if (!QFile::exists(QString::fromLatin1(FLAG_PATH)))
        return;

    s_instance = new UsageLog;
    s_instance->m_clock.start();

    UsageLog* self = s_instance;
    s_instance->m_thread = QThread::create([self]() { self->writerLoop(); });
    s_instance->m_thread->start();

    QJsonObject f;
    f.insert(QStringLiteral("what"), QStringLiteral("start"));
    /* Своей константы версии в проекте нет (см. отчёт), поэтому пишем то, что
       действительно известно: applicationVersion() и время сборки бинарника. */
    f.insert(QStringLiteral("version"), QCoreApplication::applicationVersion());
    f.insert(QStringLiteral("build"), QString::fromLatin1(__DATE__ " " __TIME__));
    s_instance->enqueue(QStringLiteral("session"), f);
}

void UsageLog::stop() {
    if (!s_instance)
        return;

    /* Панель и плашка могли остаться открытыми: закрываем их ДО конца сеанса,
       иначе их длительности в журнале не будет вовсе. */
    sheetClosed();
    noteWarning(QString());

    QJsonObject f;
    f.insert(QStringLiteral("what"), QStringLiteral("stop"));
    f.insert(QStringLiteral("uptime_ms"), double(s_instance->m_clock.elapsed()));
    if (s_instance->m_dropped > 0)
        f.insert(QStringLiteral("dropped"), double(s_instance->m_dropped));
    s_instance->enqueue(QStringLiteral("session"), f);

    {
        QMutexLocker<QMutex> lock(&s_instance->m_mutex);
        s_instance->m_stopRequested = true;
        s_instance->m_wake.wakeAll();
    }
    QThread* t = s_instance->m_thread;
    s_instance->m_thread = nullptr;
    if (!t->wait(3000)) {
        /* eMMC зависла: ждать её на выходе нельзя, а убивать поток посреди
           write() опаснее, чем не дописать хвост. Процесс всё равно
           завершается, поэтому поток и журнал оставляем как есть. */
        qWarning("поток журнала не остановился за 3 с — хвост мог не записаться");
        s_instance = nullptr;
        return;
    }
    delete t;
    delete s_instance;
    s_instance = nullptr;
}

void UsageLog::enqueue(const QString& ev, const QJsonObject& fields) {
    /* JSON собирается ДО замка: под ним остаётся только append. */
    QJsonObject o = fields;
    o.insert(QStringLiteral("t"), double(m_clock.elapsed()));
    o.insert(QStringLiteral("wall"),
             QDateTime::currentDateTime().toString(Qt::ISODateWithMs));
    o.insert(QStringLiteral("ev"), ev);
    const QByteArray line = QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';

    QMutexLocker<QMutex> lock(&m_mutex);
    if (m_queuedBytes + line.size() > MAX_QUEUED_BYTES) {
        ++m_dropped;
        return;
    }
    m_queue.append(line);
    m_queuedBytes += line.size();
    // Поток не будим: он сам просыпается раз в секунду и забирает очередь целиком.
}

void UsageLog::writerLoop() {
    QFile file(QString::fromLatin1(LOG_PATH));
    bool isOpen = false;
    qint64 size = 0;

    for (;;) {
        QVector<QByteArray> batch;
        {
            QMutexLocker<QMutex> lock(&m_mutex);
            if (m_queue.isEmpty() && !m_stopRequested)
                m_wake.wait(&m_mutex, FLUSH_MS);
            if (m_stopRequested && m_queue.isEmpty())
                break;
            batch.swap(m_queue);
            m_queuedBytes = 0;
        }

        if (!isOpen) {
            isOpen = file.open(QIODevice::WriteOnly | QIODevice::Append);
            if (!isOpen)
                continue;       // нет прав/каталога: пакет теряем, повтор через секунду
            size = file.size();
        }

        for (const QByteArray& line : batch) {
            if (size + line.size() > MAX_FILE_BYTES) {
                /* Ротация целиком здесь, в потоке записи: GUI о ней не знает. */
                file.close();
                const QString path = QString::fromLatin1(LOG_PATH);
                const QString rotated = path + QStringLiteral(".1");
                QFile::remove(rotated);     // старая половина перезаписывается
                if (QFile::rename(path, rotated)) {
                    isOpen = file.open(QIODevice::WriteOnly | QIODevice::Append);
                } else {
                    /* Переименовать не вышло (каталог только на чтение и т.п.):
                       предел важнее прошлой половины, обрезаем на месте. */
                    isOpen = file.open(QIODevice::WriteOnly | QIODevice::Truncate);
                }
                if (!isOpen)
                    break;
                size = file.size();
            }
            if (file.write(line) != line.size()) {
                /* Диск полон или eMMC не отвечает. Хвост пакета теряем, файл
                   закрываем: следующая попытка — на следующем витке, через
                   секунду. GUI-поток об этом не узнает и не ждёт. */
                file.close();
                isOpen = false;
                break;
            }
            size += line.size();
        }
        if (isOpen)
            file.flush();
    }

    if (file.isOpen())
        file.close();
}

void UsageLog::touch(int x, int y, const QString& action, qint64 durMs,
                     const QString& note) {
    if (!s_instance)
        return;
    QJsonObject f;
    f.insert(QStringLiteral("x"), x);
    f.insert(QStringLiteral("y"), y);
    f.insert(QStringLiteral("action"), action);
    f.insert(QStringLiteral("dur_ms"), double(durMs));
    if (!note.isEmpty())
        f.insert(QStringLiteral("note"), note);
    s_instance->enqueue(QStringLiteral("touch"), f);
}

void UsageLog::keyEvent(int code, const QString& action, bool screenOff, bool handled) {
    if (!s_instance)
        return;
    QJsonObject f;
    f.insert(QStringLiteral("code"), code);
    f.insert(QStringLiteral("action"), action);
    f.insert(QStringLiteral("screen_off"), screenOff);
    f.insert(QStringLiteral("handled"), handled);
    s_instance->enqueue(QStringLiteral("key"), f);
}

void UsageLog::action(const QString& name, int outcome) {
    if (!s_instance)
        return;
    QJsonObject f;
    f.insert(QStringLiteral("name"), name);
    if (outcome >= 0)
        f.insert(QStringLiteral("ok"), outcome > 0);
    s_instance->enqueue(QStringLiteral("action"), f);
}

void UsageLog::setting(const QString& key, const QString& from, const QString& to,
                       bool ok, int touches) {
    if (!s_instance)
        return;
    QJsonObject f;
    f.insert(QStringLiteral("key"), key);
    f.insert(QStringLiteral("from"), from);
    f.insert(QStringLiteral("to"), to);
    f.insert(QStringLiteral("ok"), ok);
    f.insert(QStringLiteral("touches"), touches);
    s_instance->enqueue(QStringLiteral("setting"), f);
}

void UsageLog::record(const QString& what, const QString& reason) {
    if (!s_instance)
        return;
    QJsonObject f;
    f.insert(QStringLiteral("what"), what);
    if (!reason.isEmpty())
        f.insert(QStringLiteral("reason"), reason);
    s_instance->enqueue(QStringLiteral("record"), f);
}

void UsageLog::sheetOpened(const QString& name, const QString& layout,
                           const QString& field) {
    if (!s_instance)
        return;
    /* Панель сменилась, не закрывшись (например, из настроек сразу в файлы):
       прежнюю закрываем здесь, иначе её длительность потеряется. */
    if (s_instance->m_sheetOpen)
        sheetClosed();

    s_instance->m_sheetOpen = true;
    s_instance->m_sheetName = name;
    s_instance->m_sheetLayout = layout;
    s_instance->m_sheetField = field;
    s_instance->m_sheetTouches = 0;
    s_instance->m_sheetClock.start();

    QJsonObject f;
    f.insert(QStringLiteral("what"), QStringLiteral("open"));
    f.insert(QStringLiteral("name"), name);
    f.insert(QStringLiteral("layout"), layout);
    if (!field.isEmpty())
        f.insert(QStringLiteral("field"), field);
    s_instance->enqueue(QStringLiteral("sheet"), f);
}

void UsageLog::sheetContext(const QString& layout, const QString& field) {
    if (!s_instance || !s_instance->m_sheetOpen)
        return;
    s_instance->m_sheetLayout = layout;
    s_instance->m_sheetField = field;
}

void UsageLog::sheetClosed() {
    if (!s_instance || !s_instance->m_sheetOpen)
        return;
    const qint64 dur = s_instance->m_sheetClock.elapsed();
    s_instance->m_sheetOpen = false;

    QJsonObject f;
    f.insert(QStringLiteral("what"), QStringLiteral("close"));
    f.insert(QStringLiteral("name"), s_instance->m_sheetName);
    f.insert(QStringLiteral("layout"), s_instance->m_sheetLayout);
    if (!s_instance->m_sheetField.isEmpty())
        f.insert(QStringLiteral("field"), s_instance->m_sheetField);
    f.insert(QStringLiteral("dur_ms"), double(dur));
    s_instance->enqueue(QStringLiteral("sheet"), f);
}

void UsageLog::touchCounted() {
    if (s_instance && s_instance->m_sheetOpen)
        ++s_instance->m_sheetTouches;
}

int UsageLog::sheetTouches() {
    return (s_instance && s_instance->m_sheetOpen) ? s_instance->m_sheetTouches : 0;
}

void UsageLog::noteState(const char* link, bool recording, bool videoMode,
                         bool screenOn) {
    if (!s_instance)
        return;
    UsageLog* u = s_instance;
    if (!u->m_stateKnown) {
        /* Первый кадр — это точка отсчёта, а не событие: состояние на старте
           описывает session start. */
        u->m_lastLink = link;
        u->m_lastRecording = recording;
        u->m_lastVideoMode = videoMode;
        u->m_lastScreenOn = screenOn;
        u->m_stateKnown = true;
        return;
    }

    auto changed = [u](const char* what, const QString& value) {
        QJsonObject f;
        f.insert(QStringLiteral("what"), QString::fromLatin1(what));
        f.insert(QStringLiteral("value"), value);
        u->enqueue(QStringLiteral("state"), f);
    };
    if (u->m_lastLink != link) {
        changed("link", QString::fromLatin1(link));
        u->m_lastLink = link;
    }
    if (recording != u->m_lastRecording) {
        changed("recording", recording ? QStringLiteral("on") : QStringLiteral("off"));
        u->m_lastRecording = recording;
    }
    if (videoMode != u->m_lastVideoMode) {
        changed("mode", videoMode ? QStringLiteral("video") : QStringLiteral("photo"));
        u->m_lastVideoMode = videoMode;
    }
    if (screenOn != u->m_lastScreenOn) {
        changed("screen", screenOn ? QStringLiteral("on") : QStringLiteral("off"));
        u->m_lastScreenOn = screenOn;
    }
}

void UsageLog::noteWarning(const QString& text) {
    if (!s_instance)
        return;
    UsageLog* u = s_instance;
    if (text == u->m_warningText)
        return;

    /* Прежняя плашка уходит — показываем, сколько она провисела. Это же
       закрывает случай «одна плашка заменила другую». */
    if (!u->m_warningText.isEmpty()) {
        QJsonObject h;
        h.insert(QStringLiteral("what"), QStringLiteral("hide"));
        h.insert(QStringLiteral("text"), u->m_warningText);
        h.insert(QStringLiteral("dur_ms"), double(u->m_warningClock.elapsed()));
        u->enqueue(QStringLiteral("warning"), h);
    }
    u->m_warningText = text;
    if (!text.isEmpty()) {
        u->m_warningClock.start();
        QJsonObject s;
        s.insert(QStringLiteral("what"), QStringLiteral("show"));
        s.insert(QStringLiteral("text"), text);
        u->enqueue(QStringLiteral("warning"), s);
    }
}
