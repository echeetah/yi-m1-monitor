#include "MonitorWindow.h"
#include "Detents.h"
#include <QCoreApplication>
#include <QDebug>
#include <QMouseEvent>
#include <QOpenGLFramebufferObject>
#include <QOpenGLPaintDevice>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QTime>
#include <QTouchEvent>
#include <QDir>
#include <QFile>
#include <QSocketNotifier>
#include <linux/input.h>
#include <unistd.h>
#include <fcntl.h>
#include <QJsonDocument>
#include <QJsonObject>
#include <QVector2D>
#include <turbojpeg.h>
#include "UsageLog.h"

/* 4:3 — состояние по умолчанию, и камера в заголовке потока всегда сообщает
   именно его. «unconfirmed» имеет смысл только для выбранного кропа: там
   подтвердить действительно нечем. */
static bool aspectNeedsConfirmation(const QString& value) {
    return value != QLatin1String("4:3");
}

const char* vshader = R"(
#version 100
attribute vec2 position;
attribute vec2 texcoord;
varying vec2 v_texcoord;
void main() {
    gl_Position = vec4(position, 0.0, 1.0);
    v_texcoord = texcoord;
}
)";

const char* fshader = R"(
#version 100
precision mediump float;
varying vec2 v_texcoord;
uniform sampler2D u_texture;
uniform vec2 u_texelSize;
uniform bool u_peaking;
uniform bool u_zebra;
uniform bool u_falseColor;

float getLuma(vec2 uv) {
    return dot(texture2D(u_texture, uv).rgb, vec3(0.299, 0.587, 0.114));
}

void main() {
    vec4 color = texture2D(u_texture, v_texcoord);
    float luma = dot(color.rgb, vec3(0.299, 0.587, 0.114));

    if (u_falseColor) {
        if (luma < 0.05) color.rgb = vec3(0.0, 0.0, 1.0);
        else if (luma < 0.15) color.rgb = vec3(0.0, 1.0, 1.0);
        else if (luma > 0.95) color.rgb = vec3(1.0, 0.0, 0.0);
        else if (luma > 0.85) color.rgb = vec3(1.0, 0.5, 0.0);
        else if (luma > 0.45 && luma < 0.55) color.rgb = vec3(0.0, 1.0, 0.0);
    }

    if (u_zebra) {
        float zebraPattern = fract((gl_FragCoord.x + gl_FragCoord.y) / 20.0);
        if (luma > 0.95 && zebraPattern > 0.5) {
            color.rgb = vec3(1.0);
        } else if (luma > 0.95) {
            color.rgb = vec3(0.0);
        }
    }

    if (u_peaking) {
        float tx = u_texelSize.x;
        float ty = u_texelSize.y;
        float l = getLuma(v_texcoord + vec2(-tx, 0.0));
        float r = getLuma(v_texcoord + vec2(tx, 0.0));
        float t = getLuma(v_texcoord + vec2(0.0, ty));
        float b = getLuma(v_texcoord + vec2(0.0, -ty));
        float tl = getLuma(v_texcoord + vec2(-tx, ty));
        float tr = getLuma(v_texcoord + vec2(tx, ty));
        float bl = getLuma(v_texcoord + vec2(-tx, -ty));
        float br = getLuma(v_texcoord + vec2(tx, -ty));

        float gx = (tr + 2.0*r + br) - (tl + 2.0*l + bl);
        float gy = (tl + 2.0*t + tr) - (bl + 2.0*b + br);

        float grad = abs(gx) + abs(gy);
        if (grad > (150.0/255.0)) {
            color.rgb = mix(color.rgb, vec3(245.0/255.0, 166.0/255.0, 35.0/255.0), 230.0/255.0);
        }
    }

    gl_FragColor = color;
}
)";

/* Наложение слоя оформления. Отдельная программа, а не ветка в основной: там
   уже три условия на эффекты, и добавлять четвёртое ради прямого копирования
   текстуры значило бы гонять весь этот фрагментный код на каждой точке экрана. */
const char* blitFshader = R"(
#version 100
precision mediump float;
varying vec2 v_texcoord;
uniform sampler2D u_texture;
void main() {
    gl_FragColor = texture2D(u_texture, v_texcoord);
}
)";

MonitorWindow::MonitorWindow(QWindow* parent)
    : QWindow(parent), m_context(new QOpenGLContext(this)), m_program(nullptr),
      m_textureId(0), m_frameDirty(false), m_noSignal(true), m_tjHandle(tjInitDecompress())
{
    setSurfaceType(QWindow::OpenGLSurface);

    QSurfaceFormat format;
    format.setRenderableType(QSurfaceFormat::OpenGLES);
    format.setVersion(2, 0);
    setFormat(format);

    m_receiver = new StreamReceiver(this);
    connect(m_receiver, &StreamReceiver::frameReady, this, &MonitorWindow::onFrameReady, Qt::QueuedConnection);
    connect(m_receiver, &StreamReceiver::bindFailed, this, &MonitorWindow::onBindFailed, Qt::QueuedConnection);
    m_receiver->start();

    m_camera = new CameraControl(this);
    /* Текст плашки здесь НЕ трогаем: он собирается в render() из состояния
       камеры (chipWord) и всё равно затёр бы любую фразу через кадр. Раньше
       сюда писались «camera connected» и «camera unreachable» — они мелькали
       доли секунды и не поместились бы в зону связи. */
    connect(m_camera, &CameraControl::sessionStarted, this, [this]() {
        /* Новый сеанс отменяет отложенное отключение сети от прошлого
           «Disconnect»: иначе оно погасило бы только что поднятую сеть. */
        m_leaveCameraPending = false;
        qInfo("сеанс с камерой открыт");
        if (isExposed()) render();
    });
    connect(m_camera, &CameraControl::sessionFailed, this, [this](const QString& why) {
        qWarning("%s", qPrintable(why));
        /* Сеанс потерян — запись больше никем не подтверждена. Без этого REC,
           таймер и номер клипа продолжали бы идти на несуществующей записи. */
        if (m_uiState.recording)
            UsageLog::record("self-stop", "session-failed");
        /* Потеря СЕАНСА, которого не было заметно оператору, — отказ, который
           нельзя пропустить: раньше только серая плашка и NO SIGNAL, без слов.
           Говорим только о том, что было подключено (неудача старта показана
           в меню подключения). Камера при потере связи ЗАПИСЬ НЕ ПРЕКРАЩАЕТ. */
        const bool wasRecording = m_uiState.recording;
        const bool wasConnected = m_uiState.connected;
        m_uiState.recording = false;
        m_uiState.recordingSeconds = 0;
        m_uiState.recordingClip = 0;
        m_uiState.warning.clear();
        if (wasConnected) {
            m_uiState.warning = wasRecording ? "CONNECTION LOST - CAMERA MAY STILL BE RECORDING"
                                             : "CAMERA CONNECTION LOST";
            if (wasRecording)
                m_haptics.burst(4);
        }
        m_slowWhileRecording = 0;
        m_fastWhileRecording = 0;
        if (isExposed())
            render();
    });
    connect(m_camera, &CameraControl::batteryChanged, this, [this](int p) {
        m_uiState.batteryPercent = p;
    });
    connect(m_camera, &CameraControl::shotsLeftChanged, this, [this](int n) {
        m_uiState.shotsLeft = n;
    });
    connect(m_camera, &CameraControl::stateChanged, this, [this](ConnState) {
        refreshConnectionSheet();
        if (isExposed()) render();
    });
    /* Единая точка разбора ответов: отказ настройки + одноразовый журнал
       полного тела GetCameraStatus. */
    connect(m_camera, &CameraControl::commandDone,
            this, &MonitorWindow::onCameraCommandDone);
    /* Сеть камеры отпускаем только после того, как команды освобождения слота
       реально отработали. 1.5 с теперь отсчитываются от ПОДТВЕРЖДЕНИЯ, а не от
       нажатия: камере нужно время закрыть файл/слот. Если подтверждение вообще
       не придёт, ожидание снимет страховочный таймер в handleSheetRow. */
    connect(m_camera, &CameraControl::sessionClosed, this, [this]() {
        if (!m_leaveCameraPending)
            return;
        QTimer::singleShot(1500, this, [this]() {
            if (!m_leaveCameraPending)
                return;
            m_leaveCameraPending = false;
            m_network->leaveCamera();
        });
    });

    connect(m_camera, &CameraControl::fileListReady, this, [this](const QStringList& paths) {
        m_files = paths;
        refreshFilesSheet();

        /* Ждём кадр для предпросмотра — берём последний снимок с карты.
           Именно последний в списке: камера отдаёт файлы по возрастанию, и
           только что снятый оказывается в конце. Видео пропускаем: для него
           предпросмотр не нужен, а запрос миниатюры видеофайла вешает камеру
           (она начинает слать клип целиком). */
        if (m_awaitingReview) {
            m_awaitingReview = false;
            for (int i = paths.size() - 1; i >= 0; --i) {
                /* Берём последний НЕ ВИДЕО файл, а не «последний .jpg».
                   Камера пишет в RAW (FileFormat=RAW у владельца), и снимки
                   лежат как .dng — фильтр по .jpg не находил ничего вовсе, и
                   предпросмотр молча не появлялся. Миниатюру камера отдаёт и
                   для RAW: внутри файла лежит обычное JPEG-превью.
                   Видео исключаем: запрос миниатюры видеофайла заставляет
                   камеру слать клип целиком и вешает её HTTP. */
                const QString lower = paths[i].toLower();
                if (lower.endsWith(".mp4") || lower.endsWith(".mov") ||
                    lower.endsWith(".avi"))
                    continue;
                m_reviewPath = paths[i];
                /* MidThumb, а не Thumbnail: миниатюра из списка файлов слишком
                   мелкая, чтобы оценить по ней экспозицию. Средний размер —
                   около 228 КБ, столько же берёт iOS для этого же экрана.
                   Original не берём никогда: десятки мегабайт по каналу, по
                   которому идёт поток. */
                m_uiState.reviewProgress = 0.0;
                m_camera->fetchThumbnail(m_reviewPath, "MidThumb", true);
                break;
            }
        }
        if (isExposed()) render();
    });
    connect(m_camera, &CameraControl::previewProgress, this,
            [this](qint64 received, qint64 total) {
        /* Пока размер неизвестен (камера не шлёт Content-Length), показываем
           полосу «в начале» — важно само присутствие отклика, а не точность. */
        const double frac = total > 0 ? double(received) / double(total) : 0.05;
        /* Ход загрузки одного и того же сигнала относится либо к просмотру файла, либо к
           предпросмотру снятого кадра. Раньше просмотр писал его и в reviewProgress —
           оверлей «LOADING SHOT» после этого не гас вовсе (его снимает только приход
           кадра предпросмотра), и висел поверх экрана (25.10.2026, найдено владельцем). */
        if (m_uiState.view.active && m_uiState.view.loading)
            m_uiState.view.progress = frac;
        else
            m_uiState.reviewProgress = frac;
        if (isExposed())
            render();
    });
    connect(m_camera, &CameraControl::thumbnailReady, this,
            [this](const QString& path, const QImage& img) {
        if (!img.isNull())
            m_thumbs.insert(path, img);
        m_thumbInFlight = false;
        /* Предпросмотр не ждём — оверлей «LOADING SHOT» не должен висеть (страховка). */
        if (m_reviewPath.isEmpty())
            m_uiState.reviewProgress = -1.0;

        /* Кадр для просмотра файла: показываем, если это тот, что открыт сейчас
           (оператор мог успеть перелистнуть). */
        if (m_uiState.view.active && !path.isEmpty() && path == m_viewPath) {
            m_viewPath.clear();
            m_uiState.view.loading = false;
            m_uiState.view.progress = -1.0;
            if (!img.isNull())
                m_uiState.view.image = img;
        }

        /* Пришёл кадр для предпросмотра — показываем поверх всего.
           ТРИ СЕКУНДЫ, а не одна: секунды хватало, только чтобы понять, что
           кадр вообще снялся. Экспозицию по нему смотрят внимательнее — и
           отсчёт идёт от ПОЯВЛЕНИЯ картинки, загрузка сюда не входит.
           Досрочно убирается касанием, см. touchEvent. */
        static const int REVIEW_MS = 3000;
        if (!path.isEmpty() && path == m_reviewPath) {
            m_reviewPath.clear();
            m_uiState.reviewProgress = -1.0;        // полоса больше не нужна
            if (!img.isNull()) {
                m_uiState.review = img;
                QTimer::singleShot(REVIEW_MS, this, [this]() {
                    m_uiState.review = QImage();
                    if (isExposed())
                        render();
                });
            }
        }
        refreshFilesSheet();
        pumpThumbnails();
        if (isExposed()) render();
    });
    connect(m_camera, &CameraControl::fileDeleted, this, [this](const QString& path, bool ok) {
        if (ok) {
            m_files.removeAll(path);
            m_thumbs.remove(path);
        }
        m_fileToDelete.clear();
        refreshFilesSheet();
        if (isExposed()) render();
    });

    m_network = new Network(this);
    connect(m_network, &Network::progress, this, [this](const QString& line) {
        /* Сырую строку скрипта на экран НЕ выводим: он пишет по-русски, а
           интерфейс целиком английский. Строка идёт в журнал, а оператору
           показывается английское описание распознанного шага (ниже). */
        qInfo("[сеть] %s", qPrintable(line));

        /* Тот же ход — полосой на заставке. Шаги узнаём по строкам журнала
           сопряжения: другого источника у нас нет, скрипт внешний. Доли взяты
           по замерам 31.07.2026, поэтому полоса движется примерно равномерно, а
           не прыгает от нуля к концу. */
        {
            struct Step { const char* mark; double at; const char* note; };
            static const Step steps[] = {
                {"ищем камеру",            0.10, "looking for the camera"},
                {"камера найдена",         0.20, "camera found"},
                {"характеристик найдено",  0.35, "reading services"},
                {"соединение установлено", 0.45, "connected over bluetooth"},
                {"нажмите Accept",         0.55, "PRESS ACCEPT ON THE CAMERA"},
                {"токен получен",          0.70, "accepted"},
                {"получены ключи",         0.80, "got the keys"},
                {"подключаемся",           0.88, "joining camera wi-fi"},
                {"ждём ассоциации",        0.92, "joining camera wi-fi"},
                {"подключено",             0.97, "almost there"},
            };
            for (const Step& st : steps) {
                if (line.contains(QString::fromUtf8(st.mark))) {
                    m_uiState.connectProgress = st.at;
                    m_uiState.connectNote = QString::fromUtf8(st.note);
                    // Ход сопряжения виден и в меню: там же, где оператор нажал кнопку.
                    m_uiState.sheetNote = m_uiState.connectNote;
                    break;
                }
            }
        }
        if (isExposed()) render();
    });
    connect(m_network, &Network::paired, this, [this]() {
        m_leaveCameraPending = false;   // новый сеанс отменяет отложенное отключение сети
        m_camera->setAutoConnect(true);
        m_camera->startSession();
        refreshConnectionSheet();
    });
    connect(m_network, &Network::pairingFailed, this, [this](const QString& why) {
        m_camera->setState(ConnState::Error);
        m_uiState.sheetNote = why;
        /* Не вышло — полоса уходит, остаётся один «no signal» и кнопки. */
        m_uiState.connectProgress = -1.0;
        m_uiState.connectNote.clear();
        refreshConnectionSheet();
        if (isExposed()) render();
    });
    connect(m_network, &Network::leftCamera, this, [this](bool restored) {
        m_uiState.sheetNote = restored ? "returned to the previous network"
                                       : "no previous network configured";
        refreshConnectionSheet();
    });

    /*
     * ОДНА попытка сопряжения при включении — и больше никаких самостоятельных
     * подключений.
     *
     * Так устроена работа: оператор приходит на место, включает камеру, включает
     * прибор. Камеру только что включили, значит её пароль сменился и нужно
     * полное рукопожатие по Bluetooth — то самое, что делает эта кнопка. Ждать
     * от оператора нажатия незачем: другого осмысленного действия у него в этот
     * момент всё равно нет.
     *
     * Если не вышло (камера ещё не готова, оператор не нажал Accept) — прибор
     * больше НЕ ЛЕЗЕТ сам. Камера обслуживает одного клиента, и повторные
     * попытки занимали бы её ровно тогда, когда оператор пробует подключиться
     * вручную. Дальше — только по нажатию.
     *
     * Пять секунд: за это время поднимается Wi-Fi и Bluetooth, иначе сопряжение
     * начнётся раньше, чем появится радио.
     */
    /* Полоса подключения заводится сразу: она живёт на кадре рядом с
       «no signal», и оператор с первой секунды видит, чем прибор занят. */
    m_uiState.connectProgress = 0.03;
    m_uiState.connectNote = "starting up";

    QTimer::singleShot(5000, this, [this]() {
        if (m_camera->state() == ConnState::Connected)
            return;
        qInfo("сопряжение при включении: камеру только что включали, ключи всё равно сменились");
        m_camera->setState(ConnState::Pairing);
        m_uiState.sheetNote = "pairing - press Agree on the camera";
        m_network->pairWithCamera();
        if (isExposed())
            render();
    });

    m_timeoutTimer = new QTimer(this);
    connect(m_timeoutTimer, &QTimer::timeout, this, &MonitorWindow::checkTimeout);
    m_timeoutTimer->start(3000);

    m_batteryTimer = new QTimer(this);
    connect(m_batteryTimer, &QTimer::timeout, this, &MonitorWindow::readMonitorBattery);
    m_batteryTimer->start(15000);
    readMonitorBattery();

    /* Линейка выбора значения: камере уходит НЕ каждый шаг, а значение, на
       котором оператор остановился на полсекунды. Камера не терпит частых
       запросов, а кадр при этом остаётся виден — экспозицию видно сразу. */
    m_rulerApply = new QTimer(this);
    m_rulerApply->setSingleShot(true);
    connect(m_rulerApply, &QTimer::timeout, this, &MonitorWindow::flushRuler);

    m_linkTimer = new QTimer(this);
    connect(m_linkTimer, &QTimer::timeout, this, &MonitorWindow::sampleLinkQuality);
    // Тем же тактом опрашиваем радиомодули: оба вопроса про связь.
    connect(m_linkTimer, &QTimer::timeout, this, &MonitorWindow::readRadioState);
    m_linkTimer->start(5000);
    readRadioState();       // чтобы значки не пустовали до первого срабатывания

    m_recTimer = new QTimer(this);
    connect(m_recTimer, &QTimer::timeout, this, &MonitorWindow::tickRecording);
    m_recTimer->start(1000);

    m_fpsTimer.start();
    m_intakeClock.start();
    openHardwareKeys();
    m_haptics.open();       // нет мотора — прибор просто работает молча
}

MonitorWindow::~MonitorWindow() {
    /* Таймеры монитора на время синхронного прощания с камерой не нужны: иначе
       их обработчики могут сработать внутри вложенного цикла внутри
       releaseSessionBlocking() и, например, начать новую команду записи. */
    m_timeoutTimer->stop();
    m_batteryTimer->stop();
    m_linkTimer->stop();
    m_recTimer->stop();

    // Первым делом отпускаем слот у камеры, пока сеть ещё жива.
    /* Запись, оборванная выходом, — тоже конец записи: без этой строки в
       журнале не видно, чем закончился последний клип. */
    if (m_uiState.recording)
        UsageLog::record("stop", "exit");
    if (m_camera)
        m_camera->releaseSessionBlocking(m_uiState.recording);
    /* quit() останавливает цикл событий, а у приёмника его нет: он крутит
       собственный while. Без stop() программа зависала бы в wait() при выходе. */
    m_receiver->stop();
    m_receiver->wait();
    delete m_paintDevice;
    delete m_chromeFbo;
    if (m_program) delete m_program;
    if (m_tjHandle) tjDestroy(m_tjHandle);
}

// ─────────────────────────── поворот ───────────────────────────

/* Панель 720x1280, прибор горизонтальный. Логическая система 1280x720
   разворачивается на экран так: логический X идёт снизу вверх по экрану,
   логический Y — слева направо. */
QPointF MonitorWindow::logicalToNdc(double lx, double ly) const {
    const double sx = double(width()) - ly;
    const double sy = lx;
    return QPointF(2.0 * sx / double(width()) - 1.0,
                   1.0 - 2.0 * sy / double(height()));
}

QPointF MonitorWindow::screenToLogical(const QPointF& s) const {
    return QPointF(s.y(), double(width()) - s.x());
}

// ─────────────────────────── GL ───────────────────────────

void MonitorWindow::initializeGL() {
    m_context->create();
    m_context->makeCurrent(this);
    initializeOpenGLFunctions();

    qInfo("GL_VERSION: %s", (const char*)glGetString(GL_VERSION));
    qInfo("GL_RENDERER: %s", (const char*)glGetString(GL_RENDERER));

    /* Без этих проверок несобравшийся шейдер выглядит ровно как исправная
       программа, рисующая чёрный кадр: bind() тихо возвращает false, остаётся
       только glClear. Отличить одно от другого можно лишь по журналу. */
    m_program = new QOpenGLShaderProgram(this);
    if (!m_program->addShaderFromSourceCode(QOpenGLShader::Vertex, vshader))
        qCritical("вершинный шейдер не собрался: %s", qPrintable(m_program->log()));
    if (!m_program->addShaderFromSourceCode(QOpenGLShader::Fragment, fshader))
        qCritical("фрагментный шейдер не собрался: %s", qPrintable(m_program->log()));
    if (!m_program->link())
        qCritical("программа не слинковалась: %s", qPrintable(m_program->log()));

    glGenTextures(1, &m_textureId);
    glBindTexture(GL_TEXTURE_2D, m_textureId);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    m_blitProgram = new QOpenGLShaderProgram(this);
    if (!m_blitProgram->addShaderFromSourceCode(QOpenGLShader::Vertex, vshader))
        qCritical("вершинный шейдер наложения не собрался: %s", qPrintable(m_blitProgram->log()));
    if (!m_blitProgram->addShaderFromSourceCode(QOpenGLShader::Fragment, blitFshader))
        qCritical("фрагментный шейдер наложения не собрался: %s", qPrintable(m_blitProgram->log()));
    if (!m_blitProgram->link())
        qCritical("программа наложения не слинковалась: %s", qPrintable(m_blitProgram->log()));

    m_paintDevice = new QOpenGLPaintDevice(size());
}

void MonitorWindow::exposeEvent(QExposeEvent*) {
    if (isExposed()) {
        if (!m_context->isValid())
            initializeGL();
        render();
    }
}

void MonitorWindow::onFrameReady(const QByteArray& jpegData, const QByteArray& metadata) {
    /* Заголовок кадра — JSON, добитый нулями до 2048 байт. Оттуда берётся
       текущий формат съёмки, а по нему — рамка кадрирования. Битый заголовок
       здесь дело обычное (кадр собран из датаграмм), поэтому молча пропускаем. */
    const int nul = metadata.indexOf('\0');
    const QByteArray json = nul >= 0 ? metadata.left(nul) : metadata;
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    if (!o.isEmpty()) {
        /* Один раз за сеанс — ПОЛНЫЙ список полей заголовка. Имена в нём должны
           совпадать с полем `field` из Settings.h: по ним снимается пометка
           «применяется» и показывается текущее значение. Если камера называет
           поле иначе, настройка навсегда останется подсвеченной, будто команда
           не дошла, — хотя команда прошла и вернула code 200. */
        if (!m_metaKeysLogged) {
            m_metaKeysLogged = true;
            QStringList pairs;
            for (auto it = o.constBegin(); it != o.constEnd(); ++it)
                pairs << QString("%1=%2").arg(it.key(), it.value().toString());
            qInfo("поля заголовка потока (%d): %s",
                  int(pairs.size()), qPrintable(pairs.join(", ")));
        }
        /* Имя поля метаданных совпадает с ключом настройки, поэтому текущие
           значения всех параметров берутся отсюда же — отдельного опроса
           камеры не нужно. */
        for (auto it = o.constBegin(); it != o.constEnd(); ++it) {
            const QString v = it.value().toString();
            if (v.isEmpty())
                continue;
            m_settings.insert(it.key(), v);
            // Камера подтвердила наше значение — снимаем пометки.
            if (m_settingsPending.value(it.key()) == v)
                m_settingsPending.remove(it.key());
            /* «?» снимается только по эху, и только для полей, которые камера
               действительно отражает. ImageAspect остаётся «?» осознанно. */
            if (it.key() != QLatin1String("ImageAspect") &&
                m_settingsUnconfirmed.value(it.key()) == v)
                m_settingsUnconfirmed.remove(it.key());
        }
        const QString vf = o.value("VideoFormat").toString();
        const QString ia = o.value("ImageAspect").toString();
        if (!vf.isEmpty()) m_uiState.videoFormat = vf;
        /* Соотношение сторон берём СВОЁ, если оператор его менял.
           ФАКТ КАМЕРЫ (проверено 28.07.2026): в заголовке потока ImageAspect
           всегда 4:3, что бы ни было установлено — команда RCImageAspect
           возвращает code 200, а поле не меняется. Раньше рамка кропа читала
           именно это поле и потому не двигалась вовсе; со стороны выглядело,
           будто настройка не доходит до камеры.
           Наше значение живёт до конца сеанса: подтвердить его камера всё равно
           не может, а показывать заведомо неверные 4:3 хуже, чем показывать
           выбранное оператором. */
        if (!m_aspectChosen.isEmpty())
            m_uiState.imageAspect = m_aspectChosen;
        else if (!ia.isEmpty())
            m_uiState.imageAspect = ia;
    }

    /* Разбор ПРОСАДКИ ЧАСТОТЫ. Камера отдаёт то тридцать кадров, то семнадцать,
       и цепочка при этом чистая: недобранных нет, всё собранное доходит до
       экрана. Значит вопрос не в приёме, а в том, что именно шлёт камера, и
       ответ дают две величины.

       Раскладка пауз между кадрами отличает равномерную выдачу от рваной:
       ровные 58 мс — камера сознательно снизила частоту вдвое; вперемешку 33 и
       100 — она шлёт по-прежнему, но что-то пропадает пачками.

       Размер кадра отличает решение камеры по битрейту от потерь: если при
       семнадцати кадрах каждый вдвое тяжелее, поток в байтах тот же, и это её
       выбор, а не наша беда. */
    if (m_sinceLastFrame.isValid()) {
        const qint64 gap = m_sinceLastFrame.elapsed();
        if (gap > 50)
            m_gapsOver50ms++;       // сырьё для индикатора связи
        // Границы вокруг 33 мс (тридцать кадров) и 58 мс (семнадцать).
        const int bucket = gap < 25 ? 0 : gap < 40 ? 1 : gap < 50 ? 2
                         : gap < 70 ? 3 : gap < 120 ? 4 : 5;
        m_gapBuckets[bucket]++;
        if (gap > m_gapMax)
            m_gapMax = gap;
        if (gap > m_gapPeakSec)
            m_gapPeakSec = gap;     // пик за текущую секунду — для ленты потока
    }
    m_sinceLastFrame.restart();

    m_jpegBytes += jpegData.size();
    if (jpegData.size() > m_jpegMax)
        m_jpegMax = jpegData.size();

    // Пошли кадры — полоса подключения больше не нужна.
    if (m_uiState.connectProgress >= 0.0) {
        m_uiState.connectProgress = -1.0;
        m_uiState.connectNote.clear();
    }

    m_arrived++;
    /* Счётчик принятых кадров для детектора записи. Обновляется здесь, а не в
       render(): при погашенном экране render() выходит сразу, и частота кадров
       там не считается вовсе. */
    m_intakeFrames++;
    m_camera->noteFrameReceived();
    m_currentJpeg = jpegData;
    m_frameDirty = true;
    m_noSignal = false;
    m_timeoutTimer->start(3000);
    if (isExposed())
        render();
    else
        m_renderSkipped++;
    m_receiver->releaseFrame();
}

void MonitorWindow::onBindFailed(const QString& reason) {
    /* Порт занят или недоступен. Молчать нельзя: снаружи это неотличимо от
       «камера не шлёт» и «кадр не декодируется». */
    qCritical("UDP 54321 занять не удалось: %s", qPrintable(reason));
    m_noSignal = true;
    if (isExposed())
        render();
}

void MonitorWindow::checkTimeout() {
    m_noSignal = true;
    if (isExposed())
        render();
}

/* Единая точка разбора ответов камеры.

   Зачем: до этого отказа настройки никто не слушал — commandDone испускался, но
   не был подключён. Значение «применялось» через 3 с даже при отказе, и оператор
   видел на экране не то, что стоит в камере. Здесь же — одноразовый журнал
   полного тела GetCameraStatus: в нём кроме batteryLevel могут быть поля карты
   и записи, которых мы пока не видим. */
void MonitorWindow::onCameraCommandDone(const QString& command, bool ok,
                                        const QString& body) {
    if (command == "GetCameraStatus") {
        if (ok && !m_statusBodyLogged) {
            m_statusBodyLogged = true;
            qInfo("GetCameraStatus целиком (разведка): %s", qPrintable(body));
        }
        return;
    }

    const Settings::Item* item = Settings::findByCommand(command);
    if (!item)
        return;             // прочие команды — не про настройки
    const QString field = QString::fromUtf8(item->field);

    if (m_settingInFlight.isEmpty() || m_settingInFlight.head().first != command) {
        /* Ответ не совпал с очередью отправленных настроек: команда потерялась
           (переполнение HTTP-очереди) или пришёл чужой ответ. Не угадываем —
           иначе сопоставление разъедется навсегда. */
        if (!m_settingInFlight.isEmpty()) {
            qWarning("ответ %s не совпал с очередью настроек (%s) — сопоставление сброшено",
                     qPrintable(command), qPrintable(m_settingInFlight.head().first));
            m_settingInFlight.clear();
            m_settingLog.clear();
        }
        return;
    }
    /* Пара из очереди — снимок, сделанный при выборе значения: старое значение
       нужно журналу, потому что ниже m_settings его уже заменит новое. */
    const QString value = m_settingInFlight.dequeue().second;
    const QPair<QString, int> logged =
            m_settingLog.isEmpty() ? QPair<QString, int>(QString(), 0)
                                   : m_settingLog.dequeue();
    if (m_settingsPending.value(field) == value)
        m_settingsPending.remove(field);

    if (ok) {
        /* Единственное место, где выбранное оператором значение попадает в
           m_settings: камера подтвердила приём. Только после этого UI вправе
           показывать его как текущее. */
        m_settings.insert(field, value);
        if (field == "ImageAspect") {
            if (aspectNeedsConfirmation(value))
                m_settingsUnconfirmed.insert(field, value);    // подтвердить не может
            else
                m_settingsUnconfirmed.remove(field);
        } else {
            m_settingsUnconfirmed.remove(field);
        }
        m_settingsError.clear();
    } else {
        /* Отказ: значение НЕ фиксируем. Показываем оператору предупреждение и
           тело ответа — по нему видно, чем камера недовольна (404 на неверное
           значение, 1515 на занятый слот и т.п.). */
        m_settingsUnconfirmed.remove(field);
        QString detail = body.simplified();
        if (detail.size() > 200)
            detail = detail.left(197) + "...";
        if (detail.isEmpty())
            detail = "(the camera sent no reply body)";
        const QString label = QString::fromUtf8(item->label);
        m_settingsError = QString("%1 rejected: %2").arg(label, detail);
        m_uiState.warning = QString("SETTING REJECTED - %1").arg(label);
        qWarning("настройка %s (%s) отклонена: %s", qPrintable(command),
                 qPrintable(field), qPrintable(detail));
        /* ImageAspect остаётся выбранным: камера его не отражает в принципе, и
           откат к 4:3 сделал бы рамку кропа заведомо неверной. */
        if (field == "ImageAspect" && aspectNeedsConfirmation(value))
            m_settingsUnconfirmed.insert(field, value);
    }

    /* Смена настройки пишется ЗДЕСЬ, а не при нажатии: только тут известен
       ответ камеры. Отказ — тоже смена (её не приняли), просто ok=false. */
    UsageLog::setting(field, logged.first, value, ok, logged.second);

    if (m_uiState.sheet == UiSheet::Settings && m_uiState.sheetLayout == SheetLayout::List)
        refreshSettingsSheet();
    if (isExposed())
        render();
}

/* Заряд самого прибора. Топливомер MAX17058 без таблицы разряда врёт — видели
   203%, — но показывать надо уже сейчас; недостоверность отмечена вопросительным
   знаком рядом с числом. Когда таблица ocv-capacity-table-0 будет снята на цикле
   разряда, останется убрать пометку. */
/* Состояние радиомодулей ПРИБОРА. Всё берётся из sysfs, без запуска утилит:
   опрос идёт каждые пять секунд, и плодить процессы ради двух битов незачем.

   rfkill говорит, включён ли модуль, carrier — держится ли связь. Пара нужна
   целиком: залипание wcn36xx (28.07.2026) выглядело как включённый модуль без
   связи и без единой сети в эфире, и по одному лишь «включён» его не отличить
   от исправной работы. Лечится перезапуском интерфейса. */
static RadioState readRadio(const QString& rfkillType, const QString& carrierPath) {
    bool blocked = false;
    bool found = false;
    QDir dir("/sys/class/rfkill");
    for (const QString& entry : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QFile t(dir.filePath(entry + "/type"));
        if (!t.open(QIODevice::ReadOnly))
            continue;
        if (QString::fromUtf8(t.readAll()).trimmed() != rfkillType)
            continue;
        found = true;
        QFile s(dir.filePath(entry + "/soft"));
        if (s.open(QIODevice::ReadOnly))
            blocked = QString::fromUtf8(s.readAll()).trimmed() == "1";
        break;
    }
    if (!found)
        return RadioState::Off;         // модуля нет вовсе
    if (blocked)
        return RadioState::Off;

    if (carrierPath.isEmpty())
        return RadioState::Enabled;     // у Bluetooth «связи» в этом смысле нет
    QFile c(carrierPath);
    if (c.open(QIODevice::ReadOnly) &&
        QString::fromUtf8(c.readAll()).trimmed() == "1")
        return RadioState::Linked;
    return RadioState::Enabled;
}

void MonitorWindow::readRadioState() {
    const RadioState wifi = readRadio("wlan", "/sys/class/net/wlan0/carrier");
    const RadioState bt = readRadio("bluetooth", QString());
    if (wifi != m_uiState.wifi || bt != m_uiState.bluetooth) {
        m_uiState.wifi = wifi;
        m_uiState.bluetooth = bt;
        if (isExposed())
            render();
    }
}

static bool usbPowered();

/* Пороги заряда прибора (решение владельца 25.10.2026): предупреждение при 15% и ниже,
   штатное выключение при 5% и ниже (если не подключён USB) через 30 секунд. До этого порога
   не было, и при нуле питание обрывалось на полуслове — риск для файловой системы eMMC.
   Гистерезис: предупреждение снова возможно после подъёма выше 20% (или подключения USB).
   Топливомер вольтметрический, под нагрузкой процент занижается — отсюда запас. */
void MonitorWindow::checkBatteryLevel() {
    if (!m_uiState.monitorBatteryTrusted)
        return;
    const int pct = m_uiState.monitorBattery;
    const bool usb = usbPowered();
    if (usb || pct > 20) {
        m_batteryWarned = false;
        if (m_batteryShutdown && m_batteryShutdown->isActive())
            m_batteryShutdown->stop();
        return;
    }
    if (pct <= 15 && !m_batteryWarned) {
        m_batteryWarned = true;
        qWarning("заряд прибора %d%%: предупреждение", pct);
        m_uiState.warning = "MONITOR BATTERY LOW";
        m_haptics.burst(2);
        if (isExposed())
            render();
    }
    if (pct <= 5 && (!m_batteryShutdown || !m_batteryShutdown->isActive())) {
        qWarning("заряд прибора %d%%: выключение через 30 с", pct);
        m_uiState.warning = "MONITOR BATTERY CRITICAL - SHUTTING DOWN IN 30 S";
        m_haptics.burst(4);
        if (!m_batteryShutdown) {
            m_batteryShutdown = new QTimer(this);
            m_batteryShutdown->setSingleShot(true);
            connect(m_batteryShutdown, &QTimer::timeout, this, [this]() {
                if (!usbPowered() && m_uiState.monitorBattery <= 7)
                    powerOff();
            });
        }
        m_batteryShutdown->start(30000);
        if (isExposed())
            render();
    } else if (pct > 7 && m_batteryShutdown && m_batteryShutdown->isActive()) {
        m_batteryShutdown->stop();
    }
}

void MonitorWindow::readMonitorBattery() {
    QFile f("/sys/class/power_supply/battery/capacity");
    if (!f.open(QIODevice::ReadOnly))
        return;
    bool ok = false;
    const int v = f.readAll().trimmed().toInt(&ok);
    if (!ok)
        return;
    const int was = m_uiState.monitorBattery;
    m_uiState.monitorBattery = qBound(0, v, 100);
    m_uiState.monitorBatteryTrusted = (v >= 0 && v <= 100);
    /* Перерисовать САМИМ фактом изменения. Без потока и без записи окно не
       обновляется вовсе — это экономия заряда, и она правильная, но заряд тогда
       читался бы раз в пятнадцать секунд и не доходил до экрана: индикатор
       замирал бы до первого касания. */
    if (m_uiState.monitorBattery != was && isExposed())
        render();
    checkBatteryLevel();
}

// ─────────────────────────── меню подключения ───────────────────────────

/* Для ПЛАШКИ — то, что случится по нажатию, а не то, что происходит сейчас:
   слово короче причастия, а состояние показывает цвет самой зоны. В заголовке
   панели по-прежнему стоит состояние (stateWord) — там место есть, и там как
   раз важно «что сейчас». */
static QString chipWord(ConnState st) {
    switch (st) {
        case ConnState::Connected:     return "disconnect";
        case ConnState::Disconnected:  return "connect";
        case ConnState::Error:         return "connect";
        case ConnState::Pairing:       return "pairing";
        case ConnState::Connecting:    return "connecting";
        case ConnState::Disconnecting: return "closing";
    }
    return "";
}

static LinkState chipState(ConnState st) {
    switch (st) {
        case ConnState::Connected:     return LinkState::On;
        case ConnState::Error:         return LinkState::Failed;
        case ConnState::Pairing:
        case ConnState::Connecting:
        case ConnState::Disconnecting: return LinkState::Busy;
        case ConnState::Disconnected:  return LinkState::Off;
    }
    return LinkState::Off;
}

/* Ключ состояния для журнала: та же таблица, но без QString — stateKey зовут
   на каждой отрисовке, а строка нужна только когда состояние изменилось. */
static const char* stateKey(ConnState st) {
    switch (st) {
        case ConnState::Disconnected:  return "disconnected";
        case ConnState::Pairing:       return "pairing";
        case ConnState::Connecting:    return "connecting";
        case ConnState::Connected:     return "connected";
        case ConnState::Disconnecting: return "disconnecting";
        case ConnState::Error:         return "error";
    }
    return "";
}

static QString stateWord(ConnState st) {
    return QString::fromLatin1(stateKey(st));
}

void MonitorWindow::openConnectionSheet() {
    UsageLog::sheetOpened("connection", "list", QString());
    m_uiState.sheet = UiSheet::Connection;
    m_uiState.sheetNote.clear();
    refreshConnectionSheet();
}

void MonitorWindow::refreshConnectionSheet() {
    if (m_uiState.sheet != UiSheet::Connection)
        return;
    const ConnState st = m_camera->state();
    const bool busy = m_network->busy() || st == ConnState::Disconnecting;

    m_uiState.sheetTitle = "Connection - " + stateWord(st);
    m_uiState.sheetRows.clear();
    m_uiState.sheetRows.push_back(
        {"Connect (Bluetooth pairing)", "", !busy && st != ConnState::Connected, false});
    m_uiState.sheetRows.push_back(
        {"Connect direct (already on camera Wi-Fi)", "", !busy && st != ConnState::Connected, false});
    m_uiState.sheetRows.push_back(
        {"Disconnect", "", !busy && st == ConnState::Connected, false});
    m_uiState.sheetRows.push_back({"Reset connection", "", !busy, false});
    m_uiState.sheetRows.push_back(
        {"Wi-Fi", m_network->currentSsid().isEmpty() ? "-" : m_network->currentSsid(), false, false});

    if (m_uiState.sheetNote.isEmpty()) {
        /* Сопряжение нужно при каждом включении камеры — она сбрасывает
           настройки. Это не очевидно, поэтому написано прямо в меню. */
        m_uiState.sheetNote = (st == ConnState::Connected)
                ? "Session open. Disconnect releases the camera's single client slot."
                : "The camera forgets its Wi-Fi password every time it is switched off, "
                  "so pairing is needed after each power-on.";
    }
}

/* Закрытие панели — одним местом, а не россыпью присваиваний: у панели пять
   полей состояния, и забытое при закрытии всплывало бы в следующей открытой
   (например, страница выбора значения — в списке настроек). */
void MonitorWindow::closeSheet() {
    m_rulerDragging = false;
    m_uiState.view = FileViewState();
    m_viewPath.clear();
    if (m_uiState.ruler.active) {
        flushRuler();           // закрыли — значит выбор сделан
        m_uiState.ruler = RulerState();
    }
    /* Единственный выход из панели: длительность считается здесь, а не в
       нескольких местах, которые её закрывают. */
    UsageLog::sheetClosed();
    m_uiState.sheet = UiSheet::None;
    m_uiState.sheetRows.clear();
    m_uiState.sheetLayout = SheetLayout::List;
    m_uiState.sheetBack = false;
    m_uiState.sheetPages = 1;
    m_uiState.sheetPage = 0;
    m_valueField.clear();
    m_fileToDelete.clear();
}

void MonitorWindow::handleSheetRow(int index) {
    qInfo("панель: строка %d из %d, вид %s, страница %d/%d, поле %s",
          index, int(m_uiState.sheetRows.size()),
          m_uiState.sheetLayout == SheetLayout::Grid ? "плитки" : "список",
          m_uiState.sheetPage + 1, m_uiState.sheetPages,
          m_valueField.isEmpty() ? "-" : qPrintable(m_valueField));
    if (m_uiState.sheet == UiSheet::Files) {
        if (!m_fileToDelete.isEmpty()) {
            if (index == 0)
                m_camera->deleteFile(m_fileToDelete);
            else
                m_fileToDelete.clear();
            refreshFilesSheet();
            return;
        }
        const int i = m_uiState.sheetPage * 24 + index;
        if (i < m_files.size())
            openFileView(i);      // удаление — из просмотра, кнопкой DELETE
        return;
    }
    if (m_uiState.sheet == UiSheet::Settings) {
        if (m_uiState.sheetLayout == SheetLayout::Grid) {
            // Выбрано значение: отправляем и показываем сразу, но фиксируем в
            // m_settings только по подтверждению камеры (onCameraCommandDone).
            const Settings::Item* item = Settings::find(m_valueField);
            if (item && index < m_uiState.sheetRows.size()) {
                const QString value = m_uiState.sheetRows[index].label;
                const QString field = m_valueField;
                applyCameraSetting(field, value);
                /* После выбора значения возвращаемся СРАЗУ НА КАДР, а не в
                   список настроек. Оператор меняет один параметр и смотрит, что
                   вышло; лишний экран между ним и картинкой только мешает. */
                closeSheet();
            }
            return;
        }
        /* Первая строка — переключатель прибора (см. refreshSettingsSheet),
           поэтому настройки камеры смещены на единицу. */
        if (index == 0) {
            const bool wasAutoRestart = m_autoRestartClip;
            m_autoRestartClip = !m_autoRestartClip;
            /* Настройка самого прибора, камеру не спрашиваем: ok=true здесь
               значит «применено», а не «камера ответила 200». */
            UsageLog::setting("autoRestartClip", wasAutoRestart ? "ON" : "OFF",
                              m_autoRestartClip ? "ON" : "OFF", true,
                              UsageLog::sheetTouches());
            qInfo("автопродолжение записи: %s", m_autoRestartClip ? "включено" : "выключено");
            if (!m_autoRestartClip)
                m_recordingLimitSec = 0;    // текущую запись больше не трогаем
            else if (m_uiState.recording)
                m_recordingLimitSec = clipLimitFor(m_uiState.videoFormat);
            refreshSettingsSheet();
            return;
        }
        const QStringList order = m_uiState.videoMode ? Settings::videoOrder()
                                                      : Settings::photoOrder();
        if (index - 1 < order.size())
            openValueSheet(order[index - 1]);
        return;
    }
    if (m_uiState.sheet != UiSheet::Connection)
        return;
    switch (index) {
        case 0:
            m_leaveCameraPending = false;   // новое подключение отменяет отложенное отключение
            m_camera->setState(ConnState::Pairing);
            m_uiState.sheetNote = "pairing - press Agree on the camera";
            m_network->pairWithCamera();
            break;
        case 1:
            m_leaveCameraPending = false;
            m_camera->setAutoConnect(true);
            m_camera->startSession();
            break;
        case 2:
            /* Сначала отпускаем слот у камеры и только потом уходим из её сети:
               иначе камера остаётся с занятым клиентом и не пустит обратно.
               Ждём РЕАЛЬНОГО завершения stopSession (сигнал sessionClosed), а не
               фиксированные 1.5 с: команды могут стоять в HTTP-очереди дольше. */
            m_camera->setAutoConnect(false);
            m_leaveCameraPending = true;
            if (m_uiState.recording)
                UsageLog::record("stop", "disconnect");
            m_camera->stopSession(m_uiState.recording);
            m_uiState.recording = false;
            /* Страховка: если подтверждение почему-то не придёт (команда
               потерялась, камера молчит), сеть всё равно отпускаем. Таймер
               рассчитан с запасом на очередь и таймауты двух команд. */
            QTimer::singleShot(12000, this, [this]() {
                if (!m_leaveCameraPending)
                    return;
                m_leaveCameraPending = false;
                qWarning("подтверждение закрытия сеанса не пришло — отпускаем сеть по страховочному таймеру");
                m_network->leaveCamera();
            });
            break;
        case 3:
            m_leaveCameraPending = false;   // сброс отменяет отложенное отключение сети
            m_camera->setAutoConnect(true);
            m_network->abort();
            m_camera->reset();
            m_uiState.sheetNote = "state cleared";
            break;
        default:
            break;
    }
    refreshConnectionSheet();
}

/* Оценка связи. Порог и блокировка во время записи взяты из оригинала: там это
   выяснено полевым замером, а не подобрано. Одна проба после конца записи тоже
   блокируется — первая проба ещё захватывает придушенный участок, и без этого
   индикатор вспыхивал после каждой остановки. */
void MonitorWindow::sampleLinkQuality() {
    const int delta = m_gapsOver50ms - m_gapsAtLastSample;
    m_gapsAtLastSample = m_gapsOver50ms;

    const bool recordingAffects = m_uiState.recording || m_lastSampleWasRecording;
    m_lastSampleWasRecording = m_uiState.recording;

    const bool wasUnstable = m_uiState.linkUnstable;
    if (recordingAffects)
        m_uiState.linkUnstable = false;
    else if (delta > 10)
        m_uiState.linkUnstable = true;
    else if (delta <= 5)
        /* Было «delta == 0»: на живом потоке 31 к/с разрывов длиннее 50 мс
           около одного в секунду (3-8 за пробу в журнале 25.10.2026), нулевой
           пробы не бывает, и флаг, однажды поднятый при старте потока, не
           гас никогда — лента висела в «плохой связи» при нормальном потоке. */
        m_uiState.linkUnstable = false;
    // Та же причина, что и у заряда: без потока окно само не обновится.
    if (m_uiState.linkUnstable != wasUnstable && isExposed())
        render();
}

/* Таймер записи и автоперезапуск.

   Непрерывной записи камера не умеет. Предел — НЕ время, а потолок файла в
   4 ГБ (FAT32): чем выше битрейт, тем раньше он достигается. Поэтому пороги
   разные для разных режимов, и «общий предел 30 минут», записанный в исходном
   проекте, оказался неверным обобщением.

   Замер владельца 28 июля 2026: FHD_24 пишет 37 минут 33 секунды. Это заметно
   больше тридцати, и объясняется как раз низким битрейтом при 24 кадрах.

   Приложение останавливает и запускает запись чуть раньше порога, чтобы паузой
   управляло оно, а не камера. */
/* Предел длительности клипа по замерам:
     FHD_24  37:00 — камера сама останавливается на 37:33 (замер владельца
             28.07.2026);
     4K      7:23 — под остановку на 7:29 (потолок файла 4 ГБ);
     2K      29:50, прочие FHD и 720p 29:55 — не перемерялись.

   Для FHD_24 порог отдельный НАМЕРЕННО. Битрейт при 24 кадрах ниже, поэтому
   четыре гигабайта набираются позже; переносить 37 минут на FHD_30 и FHD_60
   нельзя — там камера остановится раньше нас, и пауза окажется неуправляемой.

   Ноль означает «не перезапускать»: для VGA предел неизвестен, и лучше не
   трогать запись вовсе, чем оборвать её на выдуманном пороге. */
double MonitorWindow::clipLimitFor(const QString& videoFormat) const {
    const QString f = videoFormat.toUpper();
    if (f.startsWith("4K"))       return 7 * 60 + 23;
    if (f.startsWith("2K"))       return 29 * 60 + 50;
    if (f.startsWith("VGA"))      return 0;
    if (f == "FHD_24")            return 37 * 60;
    return 29 * 60 + 55;
}

void MonitorWindow::tickRecording() {
    /* Лента потока в верхней строке: раз в секунду добавляем пик разрыва между
       кадрами за эту секунду. Если кадров за секунду не было вовсе, пиком служит
       время с последнего кадра — иначе молчащий поток рисовался бы ровной
       «хорошей» линией. Хранится 40 секунд; без связи лента чистится. */
    {
        qint64 peak = m_gapPeakSec;
        if (m_sinceLastFrame.isValid())
            peak = qMax(peak, m_sinceLastFrame.elapsed());
        m_gapPeakSec = 0;
        if (!m_uiState.connected) {
            m_uiState.gapTrace.clear();
        } else if (m_noSignal && m_uiState.gapTrace.isEmpty()) {
            /* Сеанс открыт, но кадров ещё не было: пока поток не пошёл, ленту не
               начинаем — иначе первая точка («тишина с запуска») выбросом на всю
               шкалу сорок секунд висела бы на ленте при нормальном потоке. */
        } else {
            m_uiState.gapTrace.push_back(int(qMin<qint64>(peak, 1000)));
            while (m_uiState.gapTrace.size() > 40)
                m_uiState.gapTrace.removeFirst();
        }
    }

    /* Запрошенный снимок экрана forces перерисовку. Сам снимок снимается внутри
       отрисовки кадра, а в простое — без потока и без записи — окно не
       перерисовывается вовсе (и правильно делает, это экономия заряда). Тогда
       файл /tmp/shot.png появлялся с задержкой в минуты или не появлялся
       совсем, и снимок показывал прошлое состояние: на этом я дважды принял
       старую картинку за свежую. Проверка стоит один stat в секунду. */
    if (QFile::exists("/tmp/shot") && isExposed())
        render();

    /* Частота ПРИНЯТЫХ кадров за прошедший тик. Считается здесь, а не по
       m_fpsDisplay: тот обновляется только в render(), а render() при погашенном
       экране сразу выходит. Детектор ниже обязан работать именно в этом режиме —
       экран блокируют как раз во время съёмки. */
    if (m_intakeClock.isValid()) {
        const qint64 elapsed = m_intakeClock.elapsed();
        if (elapsed > 0)
            m_intakeFps = int(m_intakeFrames * 1000.0 / double(elapsed));
    }
    m_intakeFrames = 0;
    m_intakeClock.restart();

    if (!m_uiState.recording) {
        m_uiState.recordingSeconds = 0;
        m_slowWhileRecording = 0;
        m_fastWhileRecording = 0;
        return;
    }
    if (!m_recordingClock.isValid())
        m_recordingClock.start();
    m_uiState.recordingSeconds = int(m_recordingClock.elapsed() / 1000);

    /* КАМЕРА ОСТАНОВИЛАСЬ САМА — распознаётся по частоте кадров. Перенос
       механизма из iOS (CameraSession.swift, детектор self-stop).
       ФАКТ КАМЕРЫ: во время записи она душит живой вид до ~7.5 к/с, отдавая
       ресурсы кодировщику. Значит высокая частота при включённом REC означает,
       что камера уже не пишет: карта кончилась, перегрев, внутренний сбой —
       причин мы не узнаем, но факт видим.

       Детектор сперва ВООРУЖАЕТСЯ двумя медленными замерами подряд: это
       доказательство, что душение вообще началось и сигнатура работает на этом
       формате. Только потом два быстрых замера считаются остановкой. Без
       вооружения он срабатывал бы в первые секунды записи, пока поток ещё не
       задушен, и на форматах, где душения нет вовсе.

       Наши собственные команды не в счёт: во время автоперезапуска и ручного
       переключения поток закономерно скачет. */
    if (!m_recordCmdInFlight && m_intakeFps > 0) {
        static const int THROTTLED_CEILING = 15;    // между 7.5 душёными и 30 обычными
        if (m_intakeFps < THROTTLED_CEILING) {
            m_fastWhileRecording = 0;
            m_slowWhileRecording++;
        } else if (m_slowWhileRecording >= 2) {     // детектор вооружён
            m_fastWhileRecording++;
            if (m_fastWhileRecording >= 2) {
                qCritical("камера прекратила запись сама: поток вернулся к %d к/с",
                          m_intakeFps);
                UsageLog::record("self-stop", "fps");
                m_uiState.recording = false;
                m_recordingLimitSec = 0;
                m_slowWhileRecording = 0;
                m_fastWhileRecording = 0;
                /* Причину камера не сообщает (в GetCameraStatus состояния карты и записи нет),
                   поэтому подсказываем, куда смотреть: при заряде камеры 25% и ниже — на батарею,
                   иначе на карту и батарею. */
                m_uiState.warning = (m_uiState.batteryPercent >= 0 && m_uiState.batteryPercent <= 25)
                    ? "CAMERA STOPPED RECORDING - BATTERY LOW"
                    : "CAMERA STOPPED RECORDING - CHECK CARD AND BATTERY";
                m_haptics.burst(4);         // съёмка встала не по нашей воле
                if (isExposed())
                    render();
                return;
            }
        }
    }

    if (m_recordingLimitSec > 0 && !m_recordCmdInFlight &&
        m_uiState.recordingSeconds >= m_recordingLimitSec) {
        /* Флаг обязателен: счётчик клипа сбрасывается только ПО ФАКТУ начала
           новой записи, а до тех пор условие остаётся истинным — без флага
           tickRecording слал бы stop и start каждую секунду, пока идёт обмен. */
        m_recordCmdInFlight = true;
        qInfo("предел клипа (%.0f с) — перезапускаем запись", m_recordingLimitSec);
        m_camera->stopRecording();
        /* Пауза перед новым стартом: камера закрывает файл на карте, и команда,
           поданная сразу, отлетает. Запас есть — предел клипа выставлен на
           несколько секунд раньше, чем камера останавливается сама. */
        QTimer::singleShot(1200, this, [this]() {
            if (!m_uiState.recording) {      // остановили вручную, пока ждали
                m_recordCmdInFlight = false;
                return;
            }
            m_camera->startRecording([this](bool ok, const QString& body) {
                m_recordCmdInFlight = false;
                if (ok) {
                    UsageLog::record("auto-restart");
                    m_uiState.recordingClip++;
                    m_recordingClock.restart();
                    m_uiState.recordingSeconds = 0;
                    /* Два толчка — «клип продолжен». Экран в этот момент обычно
                       заблокирован, и это единственный способ сообщить. */
                    m_haptics.burst(2);
                } else {
                    /* Молчать нельзя. Если запись не возобновилась, а на экране
                       по-прежнему REC и бегущий таймер, оператор снимает в
                       пустоту и узнает об этом дома. */
                    qCritical("перезапуск записи НЕ УДАЛСЯ: %s", qPrintable(body.left(120)));
                    UsageLog::record("restart-failed");
                    m_uiState.recording = false;
                    m_recordingLimitSec = 0;
                    m_uiState.warning = "RECORDING STOPPED - restart failed";
                    // Четыре толчка — беда: съёмка встала, а экран может быть погашен.
                    m_haptics.burst(4);
                }
                if (isExposed())
                    render();
            });
        });
    }
    if (isExposed())
        render();
}

void MonitorWindow::maybeGrabScreenshot() {
    if (!QFile::exists("/tmp/shot"))
        return;
    QFile::remove("/tmp/shot");

    const int w = width(), h = height();
    QImage img(w, h, QImage::Format_RGBA8888);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, img.bits());
    /* glReadPixels отдаёт строки снизу вверх, а панель ещё и повёрнута
       относительно раскладки — разворачиваем, чтобы снимок совпадал с тем, что
       видит оператор. */
    img = img.mirrored(false, true);
    QTransform t;
    t.rotate(-90);
    img = img.transformed(t);
    if (img.save("/tmp/shot.png"))
        qInfo("снимок экрана сохранён (%dx%d)", img.width(), img.height());
    else
        qWarning("снимок сохранить не удалось");
}

// ─────────────────────────── кнопка питания ───────────────────────────

/* Коды кнопок этого аппарата — определены опросом на живом железе, а не взяты
   из общих соображений:

     115  громкость вверх   gpio-keys      event3
     114  громкость вниз    pm8941_resin   event1
     116  питание           pm8941_pwrkey  event0
      60  сенсорная верхняя }
      59  сенсорная средняя } тачскрин Goodix, event2
     125  сенсорная нижняя  }

   Сенсорные клавиши физически расположены ПОД экраном, а прибор горизонтальный:
   при нашем повороте они оказываются вдоль ПРАВОГО края, ровно там, где раньше
   был экранный столбец. Поэтому порядок сверху вниз (60, 59, 125) ложится на
   спуск, настройки и файлы без всяких натяжек. */
static const int KEY_CAP_TOP    = 60;
static const int KEY_CAP_MIDDLE = 59;
static const int KEY_CAP_BOTTOM = 125;

/* Какая кнопка какое действие вызывает. Вынесено отдельно, потому что журналу
   нужно ровно то же соответствие, что и обработчику: код без действия и
   действие без кода в журнале одинаково бесполезны.
   Громкость переключает режим съёмки двумя раздельными кнопками, а не одной по
   кругу: вслепую, не глядя на экран, «вверх — фото, вниз — видео» однозначно,
   а переключатель по кругу требует смотреть. */
static UiAction keyAction(int code) {
    switch (code) {
        case KEY_VOLUMEUP:   return UiAction::ModePhoto;
        case KEY_VOLUMEDOWN: return UiAction::ModeVideo;
        case KEY_CAP_TOP:    return UiAction::Shutter;
        case KEY_CAP_MIDDLE: return UiAction::Settings;
        case KEY_CAP_BOTTOM: return UiAction::Files;
        default:             return UiAction::None;
    }
}

/* Имя UiAction для журнала — латиницей и ровно как в перечислении, чтобы
   строки журнала считались без словаря. actionName() ниже для этого не
   годится: она по-русски и только для сообщений в системный журнал. */
static const char* actionKey(UiAction a) {
    switch (a) {
        case UiAction::Peaking:         return "Peaking";
        case UiAction::Zebra:           return "Zebra";
        case UiAction::FalseColor:      return "FalseColor";
        case UiAction::Crop:            return "Crop";
        case UiAction::Thirds:          return "Thirds";
        case UiAction::Diagonals:       return "Diagonals";
        case UiAction::Shutter:         return "Shutter";
        case UiAction::Settings:        return "Settings";
        case UiAction::Files:           return "Files";
        case UiAction::ModePhoto:       return "ModePhoto";
        case UiAction::ModeVideo:       return "ModeVideo";
        case UiAction::QuickIso:        return "QuickIso";
        case UiAction::QuickShutter:    return "QuickShutter";
        case UiAction::QuickWb:         return "QuickWb";
        case UiAction::OpenConnection:  return "OpenConnection";
        case UiAction::SheetClose:      return "SheetClose";
        case UiAction::ConnectBle:      return "ConnectBle";
        case UiAction::ConnectDirect:   return "ConnectDirect";
        case UiAction::Disconnect:      return "Disconnect";
        case UiAction::ResetConnection: return "ResetConnection";
        case UiAction::SheetRow0:       return "SheetRow0";
        case UiAction::SheetRow1:       return "SheetRow1";
        case UiAction::SheetRow2:       return "SheetRow2";
        case UiAction::SheetRow3:       return "SheetRow3";
        case UiAction::SheetRow4:       return "SheetRow4";
        case UiAction::SheetRow5:       return "SheetRow5";
        case UiAction::SheetRow6:       return "SheetRow6";
        case UiAction::SheetRow7:       return "SheetRow7";
        case UiAction::SheetRow8:       return "SheetRow8";
        case UiAction::SheetRow9:       return "SheetRow9";
        case UiAction::SheetRow10:      return "SheetRow10";
        case UiAction::SheetRow11:      return "SheetRow11";
        case UiAction::SheetRow12:      return "SheetRow12";
        case UiAction::SheetRow13:      return "SheetRow13";
        case UiAction::SheetRow14:      return "SheetRow14";
        case UiAction::SheetRow15:      return "SheetRow15";
        case UiAction::SheetRow16:      return "SheetRow16";
        case UiAction::SheetRow17:      return "SheetRow17";
        case UiAction::SheetRow18:      return "SheetRow18";
        case UiAction::SheetRow19:      return "SheetRow19";
        case UiAction::SheetRow20:      return "SheetRow20";
        case UiAction::SheetRow21:      return "SheetRow21";
        case UiAction::SheetRow22:      return "SheetRow22";
        case UiAction::SheetRow23:      return "SheetRow23";
        case UiAction::SheetPrevPage:   return "SheetPrevPage";
        case UiAction::SheetNextPage:   return "SheetNextPage";
        case UiAction::SheetBack:       return "SheetBack";
        case UiAction::RulerBigPrev:    return "RulerBigPrev";
        case UiAction::RulerPrev:       return "RulerPrev";
        case UiAction::RulerNext:       return "RulerNext";
        case UiAction::RulerBigNext:    return "RulerBigNext";
        case UiAction::RulerDrag:       return "RulerDrag";
        case UiAction::FileViewPrev:    return "FileViewPrev";
        case UiAction::FileViewNext:    return "FileViewNext";
        case UiAction::FileViewDelete:  return "FileViewDelete";
        case UiAction::FileViewClose:   return "FileViewClose";
        case UiAction::None:            return "none";
    }
    return "none";
}

/* Исход действия, известный СРАЗУ: 1 — выполнено, 0 — заведомо не выполнено,
   -1 — исход придёт позже отдельным событием (record/setting). */
static int actionOutcome(UiAction a) {
    if (a >= UiAction::SheetRow0 && a <= UiAction::SheetRow23)
        return -1;          // настройка и удаление подтверждаются камерой
    switch (a) {
        case UiAction::Peaking:
        case UiAction::Zebra:
        case UiAction::FalseColor:
        case UiAction::Crop:
        case UiAction::Thirds:
        case UiAction::Diagonals:
        case UiAction::ModePhoto:
        case UiAction::ModeVideo:
        case UiAction::OpenConnection:
        case UiAction::Settings:
        case UiAction::Files:
        case UiAction::QuickIso:
        case UiAction::QuickShutter:
        case UiAction::QuickWb:
        case UiAction::SheetBack:
        case UiAction::SheetPrevPage:
        case UiAction::SheetNextPage:
        case UiAction::SheetClose:
        case UiAction::RulerBigPrev:
        case UiAction::RulerPrev:
        case UiAction::RulerNext:
        case UiAction::RulerBigNext:
        case UiAction::RulerDrag:
        case UiAction::FileViewPrev:
        case UiAction::FileViewNext:
        case UiAction::FileViewClose:
            return 1;
        default:
            return -1;      // спуск, строки панели, подключение
    }
}

void MonitorWindow::openHardwareKeys() {
    for (const char* path : {"/dev/input/event0", "/dev/input/event1",
                             "/dev/input/event2", "/dev/input/event3"}) {
        const int fd = ::open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0)
            continue;
        char name[128] = {0};
        ::ioctl(fd, EVIOCGNAME(sizeof(name)), name);
        qInfo("кнопки: %s (%s)", path, name);
        m_keyFds.push_back(fd);
        auto* n = new QSocketNotifier(fd, QSocketNotifier::Read, this);
        connect(n, &QSocketNotifier::activated, this, [this, fd]() { onKeyEvent(fd); });
    }
    if (m_keyFds.isEmpty())
        qWarning("устройства ввода не открылись — аппаратные кнопки работать не будут");
}

void MonitorWindow::onKeyEvent(int fd) {
    struct input_event ev;
    while (::read(fd, &ev, sizeof(ev)) == sizeof(ev)) {
        if (ev.type != EV_KEY)
            continue;

        if (ev.code == KEY_POWER) {
            if (ev.value == 1) {
                /* У питания действие не UiAction: короткое и долгое нажатие
                   различаются по отпусканию. В журнале остаются код и состояние
                   экрана, а результат — событием state. */
                UsageLog::keyEvent(ev.code, QStringLiteral("none"), !m_screenOn, true);
                /* ПРИ ПОГАШЕННОМ ЭКРАНЕ ПИТАНИЕ ТОЛЬКО БУДИТ — сразу на нажатии, и
                   отсчёт выключения не начинается. Раньше блокировка и выключение
                   были одним движением: оператор держал кнопку, чтобы разбудить
                   прибор вслепую, и на 1,5 с он выключался (25.10.2026). Выключить
                   можно только при включённом экране, где виден отсчёт. */
                if (!m_screenOn) {
                    setScreenOn(true);
                    m_powerWokeScreen = true;
                    continue;
                }
                m_powerWokeScreen = false;
                /* Отсчёт идёт ПОКА КНОПКА ЗАЖАТА, а не после отпускания:
                   иначе непонятно, сколько ещё держать и понял ли прибор
                   команду. Порог 1.5 с — меньше легко нажать случайно в поле,
                   больше начинает спорить с аппаратным удержанием PMIC. */
                if (!m_powerHoldTimer) {
                    m_powerHoldTimer = new QTimer(this);
                    m_powerHoldTimer->setSingleShot(true);
                    connect(m_powerHoldTimer, &QTimer::timeout, this, &MonitorWindow::powerOff);
                }
                m_powerHoldTimer->start(1500);
            } else if (ev.value == 0) {
                if (m_powerWokeScreen) {         // разбудили на нажатии; отпускание ничего не значит
                    m_powerWokeScreen = false;
                    continue;
                }
                const bool wasCounting = m_powerHoldTimer && m_powerHoldTimer->isActive();
                if (m_powerHoldTimer)
                    m_powerHoldTimer->stop();
                if (wasCounting && !m_uiState.poweringOff)
                    setScreenOn(!m_screenOn);
            }
            continue;
        }

        if (ev.value != 1)      // остальные кнопки — только по нажатию
            continue;

        /* Журнал пишется ДО проверки экрана: «нажали при погашенном» — тот
           самый факт, ради которого в событии есть screen_off. */
        const UiAction ka = keyAction(ev.code);
        UsageLog::keyEvent(ev.code, QString::fromLatin1(actionKey(ka)),
                           !m_screenOn, m_screenOn && ka != UiAction::None);

        /* ЭКРАН ПОГАШЕН — ЗНАЧИТ ЗАБЛОКИРОВАН. Ни сенсорные клавиши, ни
           громкость его не будят и ничего не делают: прибор в это время висит
           на камере или лежит в сумке, и случайное касание не должно ни
           переключить режим, ни запустить съёмку. Будит ТОЛЬКО питание —
           обработано выше и до сюда не доходит.
           Съёмка при этом продолжается: гасится лишь подсветка, все службы
           работают, поток принимается, запись идёт. */
        if (!m_screenOn)
            continue;

        /* Соответствие «код → действие» одно на журнал и на обработчик: две
           копии таблицы однажды разошлись бы. */
        if (ka != UiAction::None)
            handleAction(ka);
    }
}

void MonitorWindow::setScreenOn(bool on) {
    const QString path = "/sys/class/backlight/1a98000.dsi.0/brightness";
    QFile f(path);
    if (!f.open(QIODevice::ReadWrite))
        return;
    if (!on) {
        bool ok = false;
        const int cur = f.readAll().trimmed().toInt(&ok);
        if (ok && cur > 0)
            m_savedBrightness = cur;
        f.seek(0);
        f.write("0");
    } else {
        f.seek(0);
        f.write(QByteArray::number(m_savedBrightness));
    }
    m_screenOn = on;
    qInfo("экран %s", on ? "включён" : "погашен");
    /* Журнал: погашение экрана не вызывает render(), поэтому состояние пишем
       здесь, не дожидаясь следующего кадра. */
    UsageLog::noteState(stateKey(m_camera->state()), m_uiState.recording,
                        m_uiState.videoMode, m_screenOn);
    if (on && isExposed())
        render();
}

/* Питание от USB: любой источник типа USB/Mains в /sys/class/power_supply с
   online=1 (на этом аппарате pm8916-lbc-chgr). */
static bool usbPowered() {
    const QDir dir("/sys/class/power_supply");
    for (const QString& name : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        auto read = [&](const char* file) {
            QFile f(dir.filePath(name) + "/" + file);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed() : QString();
        };
        const QString type = read("type");
        if ((type == "USB" || type.startsWith("USB_") || type == "Mains") && read("online") == "1")
            return true;
    }
    return false;
}

void MonitorWindow::powerOff() {
    if (m_uiState.poweringOff)
        return;
    qInfo("выключение по кнопке");

    /* Сначала показываем отклик и отдаём кадр на экран, и только потом гасим и
       выключаем: иначе оператор отпускает кнопку вслепую, не зная, сработало ли. */
    m_uiState.poweringOff = true;
    m_uiState.restarting = usbPowered();
    qInfo("USB %s -> %s", m_uiState.restarting ? "подключён" : "не подключён",
          m_uiState.restarting ? "reboot" : "poweroff");
    if (!m_screenOn)
        setScreenOn(true);
    if (isExposed())
        render();

    QTimer::singleShot(700, this, [this]() {
        /* Через poweroff, а не мгновенным отключением: OpenRC остановит службы,
           размонтирует корень и сбросит кэш на eMMC. Аппаратное удержание кнопки
           этого не делает и рвёт файловую систему на полуслове.
           С подключённым USB — reboot: выключение с кабелем на этом аппарате
           PMIC всё равно превращает в запуск, а 25.10.2026 оно закончилось
           аварийным режимом Qualcomm (EDL, USB 05c6:9008), из которого выходили
           принудительной перезагрузкой. Перезагрузка — то, что с кабелем и так
           происходит, только без этой неопределённости. */
        QProcess::startDetached(m_uiState.restarting ? "reboot" : "poweroff", {});
    });
}

// ─────────────────────────── файлы на карте ───────────────────────────

void MonitorWindow::openFilesSheet() {
    UsageLog::sheetOpened("files", "grid", QString());
    m_uiState.sheet = UiSheet::Files;
    m_uiState.sheetLayout = SheetLayout::Grid;
    m_uiState.sheetPage = 0;
    m_uiState.sheetBack = false;
    m_fileToDelete.clear();
    m_uiState.sheetTitle = "Card";
    m_uiState.sheetNote = "loading...";
    m_uiState.sheetRows.clear();
    m_camera->listFiles();
}

void MonitorWindow::refreshFilesSheet() {
    if (m_uiState.sheet != UiSheet::Files)
        return;

    if (!m_fileToDelete.isEmpty()) {
        // Подтверждение: удаление отменить нельзя.
        m_uiState.sheetLayout = SheetLayout::List;
        m_uiState.sheetTitle = "Delete?";
        m_uiState.sheetNote = m_fileToDelete;
        m_uiState.sheetPages = 1;
        m_uiState.sheetRows.clear();
        m_uiState.sheetRows.push_back({"Delete from card", "", true, true});
        m_uiState.sheetRows.push_back({"Keep it", "", true, false});
        return;
    }

    const int perPage = 24;
    m_uiState.sheetLayout = SheetLayout::Grid;
    m_uiState.sheetPages = qMax(1, (int(m_files.size()) + perPage - 1) / perPage);
    m_uiState.sheetPage = qBound(0, m_uiState.sheetPage, m_uiState.sheetPages - 1);
    m_uiState.sheetTitle = QString("Card - %1 files").arg(m_files.size());
    m_uiState.sheetNote = m_files.isEmpty() ? "nothing on the card (or camera not connected)"
                                            : "tap a file to view it";
    m_uiState.sheetRows.clear();
    for (int i = m_uiState.sheetPage * perPage;
         i < m_files.size() && i < (m_uiState.sheetPage + 1) * perPage; ++i) {
        const QString& path = m_files[i];
        SheetRow row;
        row.label = path.section('/', -1);
        row.enabled = true;
        row.thumb = m_thumbs.value(path);
        m_uiState.sheetRows.push_back(row);
        /* Миниатюры грузятся только для показанной страницы и только один раз:
           камера отдаёт их по одной и по тому же каналу, что и поток. */
        if (row.thumb.isNull() && !m_thumbsRequested.contains(path)) {
            m_thumbsRequested.insert(path);
            m_thumbQueue.append(path);
        }
    }
    /* ЗАВЕСТИ насос. Раньше pumpThumbnails() вызывался только по приходу
       очередной миниатюры — то есть цепочка сама себя продолжала, но никто её
       не начинал: очередь наполнялась и стояла, а на экране не появлялось ни
       одной картинки. */
    pumpThumbnails();
}

/* Очередь миниатюр: следующая уходит только после ответа на предыдущую. */
void MonitorWindow::pumpThumbnails() {
    if (m_thumbInFlight || m_thumbQueue.isEmpty())
        return;
    m_thumbInFlight = true;
    m_camera->fetchThumbnail(m_thumbQueue.takeFirst());
}

// ─────────────────────────── настройки камеры ───────────────────────────

void MonitorWindow::openSettingsSheet() {
    if (m_uiState.ruler.active) {
        flushRuler();
        m_uiState.ruler = RulerState();
    }
    UsageLog::sheetOpened("settings", "list", QString());
    m_uiState.sheet = UiSheet::Settings;
    m_uiState.sheetLayout = SheetLayout::List;
    m_uiState.sheetPage = 0;
    m_uiState.sheetPages = 1;
    m_uiState.sheetBack = false;
    m_valueField.clear();
    refreshSettingsSheet();
}

void MonitorWindow::refreshSettingsSheet() {
    const QStringList order = m_uiState.videoMode ? Settings::videoOrder()
                                                  : Settings::photoOrder();
    m_uiState.sheetTitle = m_uiState.videoMode ? "Video settings" : "Photo settings";
    /* Отказ камеры показываем строкой в панели, с телом ответа: иначе оператор
       видит только «значение отскочило назад» и не знает почему. */
    if (!m_settingsError.isEmpty())
        m_uiState.sheetNote = m_settingsError;
    else
        m_uiState.sheetNote = (m_camera->state() == ConnState::Connected)
                ? "Values come from the live stream header."
                : "Not connected - values unknown and changes will not reach the camera.";
    m_uiState.sheetRows.clear();
    /* ПЕРВОЙ строкой — настройка САМОГО ПРИБОРА, а не камеры: продолжать ли
       запись новым клипом, когда камера упрётся в предел файла. В iOS это тоже
       отдельный переключатель. Стоит первой, потому что решается один раз перед
       съёмкой, а дальше не трогается. */
    m_uiState.sheetRows.push_back(
        {"Auto-restart clip", m_autoRestartClip ? "ON" : "OFF", true, m_autoRestartClip});
    for (const QString& field : order) {
        const Settings::Item* item = Settings::find(field);
        if (!item)
            continue;
        const bool unconfirmed = m_settingsUnconfirmed.contains(field);
        /* «...» — команда ещё в пути; «?» — ответа не дождались или камера не
           может подтвердить поле (ImageAspect). Значение «?» в m_settings не
           записано, оно показывается из отправленного. */
        const bool applying = m_settingsPending.contains(field);
        QString value;
        if (applying)
            value = m_settingsPending.value(field);
        else if (unconfirmed)
            value = m_settingsUnconfirmed.value(field);
        else
            value = m_settings.value(field, "-");
        if (field == "ImageAspect" && !m_aspectChosen.isEmpty())
            value = m_aspectChosen;
        if (applying)
            value += " ...";
        else if (unconfirmed)
            value += " ?";
        m_uiState.sheetRows.push_back(
            {QString::fromUtf8(item->label), value,
             m_camera->state() == ConnState::Connected, applying});
    }
}


/* Применение значения настройки: отправляем и показываем сразу, но фиксируем в
   m_settings только по подтверждению камеры (onCameraCommandDone). Общее для
   сетки значений и линейки; закрытием панели занимается вызывающий. */
void MonitorWindow::applyCameraSetting(const QString& field, const QString& value) {
    const Settings::Item* item = Settings::find(field);
    if (!item)
        return;

    /* Снимок для журнала: старое значение и число касаний внутри панели.
       Камера ответит позже, когда панель уже закроется. */
    QString oldValue = m_settings.value(field, QString());
    if (field == "ImageAspect" && !m_aspectChosen.isEmpty())
        oldValue = m_aspectChosen;   // камера всегда отдаёт 4:3
    m_settingLog.enqueue(QPair<QString, int>(oldValue, UsageLog::sheetTouches()));

    m_settingsPending.insert(field, value);
    /* Имя команды уникально для настройки — по нему в onCameraCommandDone
       находим поле и значение; значение запоминаем в очереди, потому что
       commandDone несёт только имя команды. */
    m_settingInFlight.enqueue(
        QPair<QString, QString>(QString::fromUtf8(item->command), value));
    m_camera->setSetting(item->command, item->param, value);

    /* Соотношение запоминаем отдельно: заголовок потока его не отражает, и рамка
       кропа иначе осталась бы на 4:3 навсегда. Значение считаем выбранным сразу,
       но «unconfirmed»: камера не может подтвердить его принципиально. */
    if (field == "ImageAspect") {
        m_aspectChosen = value;
        m_uiState.imageAspect = value;
        if (aspectNeedsConfirmation(value))
            m_settingsUnconfirmed.insert(field, value);
        else
            m_settingsUnconfirmed.remove(field);
    }

    /* Через 3 с снимаем «применяется», но НИЧЕГО не записываем в m_settings:
       если ответа камеры ещё нет, значение помечается неподтверждённым («?»). В
       m_settings выбранное значение попадает только по ответу с ok. */
    QTimer::singleShot(3000, this, [this, field, value]() {
        if (m_settingsPending.value(field) != value)
            return;             // уже подтвердилось или сменилось
        m_settingsPending.remove(field);
        if (field != "ImageAspect" || aspectNeedsConfirmation(value))
            m_settingsUnconfirmed.insert(field, value);
        if (m_uiState.sheet == UiSheet::Settings &&
            m_uiState.sheetLayout == SheetLayout::List)
            refreshSettingsSheet();
        if (isExposed())
            render();
    });
}


/* Просмотр файла с карты. Кадр — MidThumb (около 228 КБ, как у предпросмотра после снимка),
   Original не берём никогда: десятки мегабайт по каналу потока. Видео не запрашиваем — камера
   шлёт клип целиком и вешает HTTP. */
void MonitorWindow::openFileView(int index) {
    if (index < 0 || index >= m_files.size())
        return;
    FileViewState& v = m_uiState.view;
    v = FileViewState();
    v.active = true;
    v.index = index;
    v.count = int(m_files.size());
    loadFileView();
}

void MonitorWindow::loadFileView() {
    FileViewState& v = m_uiState.view;
    if (!v.active || v.index < 0 || v.index >= m_files.size())
        return;
    const QString path = m_files[v.index];
    v.name = path.section('/', -1);
    v.count = int(m_files.size());
    v.image = QImage();
    v.progress = -1.0;
    const QString lower = path.toLower();
    v.isVideo = lower.endsWith(".mp4") || lower.endsWith(".mov") || lower.endsWith(".avi");
    v.loading = false;
    if (v.isVideo)
        return;
    /* Уже загружали (MidThumb лежит в m_thumbs вместе с миниатюрами списка) —
       показываем сразу, не трогая камеру. Миниатюра списка мелкая (около 160 пикселей),
       по ней кадр не смотрят, поэтому считаем «средним» только то, что больше 400 по
       ширине. */
    const QImage have = m_thumbs.value(path);
    if (!have.isNull() && have.width() >= 400) {
        v.image = have;
        return;
    }
    v.loading = true;
    m_viewPath = path;
    m_camera->fetchThumbnail(path, "MidThumb", true);
}

void MonitorWindow::closeFileView() {
    if (!m_uiState.view.active)
        return;
    /* Возвращаемся в список на той странице, где лежит просмотренный файл. */
    m_uiState.sheetPage = m_uiState.view.index / 24;
    m_uiState.view = FileViewState();
    m_viewPath.clear();
    refreshFilesSheet();
}

/* Линейка выбора значения — см. Detents.h и design/probe-03.html. */
void MonitorWindow::openRuler(const QString& field) {
    const Settings::Item* item = Settings::find(field);
    if (!item)
        return;
    if (m_uiState.sheet != UiSheet::Settings)
        UsageLog::sheetOpened("settings", "ruler", field);
    else
        UsageLog::sheetContext("ruler", field);

    QString current;
    if (m_settingsPending.contains(field))
        current = m_settingsPending.value(field);
    else if (m_settingsUnconfirmed.contains(field))
        current = m_settingsUnconfirmed.value(field);
    else
        current = m_settings.value(field);

    RulerState r;
    r.active = true;
    r.title = QString::fromUtf8(item->label);
    r.values = item->values;
    r.detents = Detents::indices(field, item->values);
    r.index = item->values.indexOf(current);
    if (r.index < 0)    // значение неизвестно: встаём на середину шкалы фиксаций
        r.index = r.detents.isEmpty() ? 0 : r.detents[r.detents.size() / 2];

    m_uiState.sheet = UiSheet::Settings;
    m_valueField = field;
    m_uiState.sheetLayout = SheetLayout::Grid;
    m_uiState.sheetBack = false;
    m_uiState.sheetRows.clear();
    m_uiState.sheetNote.clear();
    m_uiState.ruler = r;
}

void MonitorWindow::stepRuler(UiAction a) {
    RulerState& r = m_uiState.ruler;
    if (!r.active || r.values.isEmpty())
        return;
    const int last = r.values.size() - 1;
    int n = r.index;
    switch (a) {
        case UiAction::RulerPrev: n = r.index - 1; break;
        case UiAction::RulerNext: n = r.index + 1; break;
        case UiAction::RulerBigPrev: {
            n = 0;                                  // нет фиксации левее — до самого начала
            for (int i = r.detents.size() - 1; i >= 0; --i)
                if (r.detents[i] < r.index) { n = r.detents[i]; break; }
            break;
        }
        case UiAction::RulerBigNext: {
            n = last;
            for (int d : r.detents)
                if (d > r.index) { n = d; break; }
            break;
        }
        default: return;
    }
    moveRulerTo(n);
}

/* Общее для кнопок и смахивания: ставит указатель на значение, даёт щелчок и
   перезапускает отложенное применение. Щелчок — когда указатель прошёл или
   встал на крупный шаг: на каждом значении он превращается в дрожь и ничего не
   сообщает. Мотор вращающийся, форму и силу не менять. */
void MonitorWindow::moveRulerTo(int index) {
    RulerState& r = m_uiState.ruler;
    if (!r.active || r.values.isEmpty())
        return;
    const int n = qBound(0, index, int(r.values.size()) - 1);
    if (n == r.index)
        return;
    const double before = Ui::rulerPos(r.detents, r.index);
    const double after = Ui::rulerPos(r.detents, n);
    r.index = n;
    if (r.detents.contains(n) || std::floor(after + 1e-9) != std::floor(before + 1e-9))
        m_haptics.tap();
    m_rulerApply->start(500);
}

void MonitorWindow::flushRuler() {
    m_rulerApply->stop();
    const RulerState& r = m_uiState.ruler;
    if (!r.active || r.index < 0 || r.index >= r.values.size())
        return;
    const QString field = m_valueField;
    const QString value = r.values[r.index];
    QString current = m_settingsPending.contains(field) ? m_settingsPending.value(field)
                    : m_settings.value(field);
    if (value == current)
        return;
    applyCameraSetting(field, value);
    if (isExposed())
        render();
}

void MonitorWindow::openValueSheet(const QString& field) {
    /* Упорядоченные настройки (выдержка, ISO, диафрагма, EV, баланс белого,
       громкость) — линейкой, остальные — сеткой плиток. */
    if (Detents::usesRuler(field)) {
        openRuler(field);
        return;
    }
    /* Панель может быть ещё закрыта: сюда приходят и быстрые настройки прямо с
       кадра, а не только строки из списка. */
    /* Список настроек и выбор значения — одна панель: открывать её заново,
       когда оператор просто выбрал строку, значило бы разрезать её время. */
    if (m_uiState.sheet != UiSheet::Settings)
        UsageLog::sheetOpened("settings", "grid", field);
    else
        UsageLog::sheetContext("grid", field);
    m_uiState.sheet = UiSheet::Settings;
    m_valueField = field;
    m_uiState.sheetLayout = SheetLayout::Grid;
    m_uiState.sheetPage = 0;
    m_uiState.sheetBack = true;
    refreshValueSheet();
}

void MonitorWindow::refreshValueSheet() {
    if (m_uiState.ruler.active)
        return;
    const Settings::Item* item = Settings::find(m_valueField);
    if (!item)
        return;
    const int perPage = 24;
    const QStringList& vals = item->values;
    m_uiState.sheetPages = qMax(1, (vals.size() + perPage - 1) / perPage);
    m_uiState.sheetPage = qBound(0, m_uiState.sheetPage, m_uiState.sheetPages - 1);

    QString current;
    if (m_settingsPending.contains(m_valueField))
        current = m_settingsPending.value(m_valueField);
    else if (m_settingsUnconfirmed.contains(m_valueField))
        current = m_settingsUnconfirmed.value(m_valueField);
    else
        current = m_settings.value(m_valueField);
    /* ImageAspect камера всегда отдаёт как 4:3, поэтому текущее значение для
       оператора — выбранное им, а не то, что в заголовке. Помечаем, что оно
       не подтверждено камерой. */
    if (m_valueField == "ImageAspect" && !m_aspectChosen.isEmpty())
        current = m_aspectChosen;
    m_uiState.sheetTitle = QString::fromUtf8(item->label);
    const bool unconfirmed = m_settingsUnconfirmed.contains(m_valueField);
    QString suffix;
    if (unconfirmed)
        suffix = (m_valueField == "ImageAspect")
                ? QStringLiteral(" (unconfirmed - camera does not report it)")
                : QStringLiteral(" (unconfirmed)");
    m_uiState.sheetNote = current.isEmpty()
            ? "current value unknown"
            : QString("current: %1%2").arg(current, suffix);
    m_uiState.sheetRows.clear();
    for (int i = m_uiState.sheetPage * perPage;
         i < vals.size() && i < (m_uiState.sheetPage + 1) * perPage; ++i) {
        m_uiState.sheetRows.push_back({vals[i], "", true, vals[i] == current});
    }
}

// ─────────────────────────── касания ───────────────────────────

void MonitorWindow::mousePressEvent(QMouseEvent* event) {
    const QPointF lg = screenToLogical(event->position());
    if (!m_screenOn) {
        beginTouchLog(lg, UiAction::None, "screen-off");
        return;
    }
    UsageLog::touchCounted();
    if (!m_uiState.review.isNull()) {        // то же, что и для касания
        beginTouchLog(lg, UiAction::None, "review");
        m_uiState.review = QImage();
        if (isExposed())
            render();
        return;
    }
    qInfo("нажатие: экран %.0f,%.0f -> раскладка %.0f,%.0f",
          event->position().x(), event->position().y(), lg.x(), lg.y());
    const UiAction a = m_ui.hit(lg, m_uiState);
    beginTouchLog(lg, a);
    handleAction(a);
}

void MonitorWindow::mouseReleaseEvent(QMouseEvent*) {
    endTouchLog();
}

void MonitorWindow::touchEvent(QTouchEvent* event) {
    // touchPoints() в Qt6 объявлено устаревшим, points() — замена.
    if (event->points().isEmpty())
        return;
    const QEventPoint& p = event->points().first();
    /* Смахивание по линейке: палец тянет шкалу, как ленту — влево значения
       растут. Положение считается от того места, где палец лёг, а не по шагам,
       поэтому нет накопления ошибки. */
    if (m_rulerDragging) {
        if (p.state() == QEventPoint::Updated && m_uiState.ruler.active) {
            const double dx = screenToLogical(p.position()).x() - m_rulerDragStartX;
            const double target = m_rulerDragStartPos - dx / Ui::RULER_MAJ;
            const int idx = Ui::rulerIndexAt(m_uiState.ruler, target);
            if (idx != m_uiState.ruler.index) {
                moveRulerTo(idx);
                if (isExposed())
                    render();
            }
        } else if (p.state() == QEventPoint::Released) {
            m_rulerDragging = false;
            endTouchLog();
        }
        return;
    }
    /* Отпускание нужно только журналу: до него длительность касания неизвестна.
       Ветка ничего, кроме записи, не делает, поэтому поведение не меняется. */
    if (p.state() == QEventPoint::Released) {
        endTouchLog();
        return;
    }
    if (p.state() != QEventPoint::Pressed)
        return;

    const QPointF lg = screenToLogical(p.position());
    /* Касание по погашенному экрану тоже попадает в журнал: «трогали
       заблокированный прибор» — такой же факт использования. Но в счёт касаний
       панели оно не идёт: панель в этот момент не работает. */
    if (!m_screenOn) {
        beginTouchLog(lg, UiAction::None, "screen-off");
        return;
    }
    UsageLog::touchCounted();
    /* Пока показан снятый кадр, касание ТОЛЬКО убирает его и дальше не идёт.
       Иначе нажатие пришлось бы на кнопку, спрятанную под предпросмотром: три
       секунды — достаточный срок, чтобы попасть в спуск или переключить режим,
       целясь закрыть картинку. */
    if (!m_uiState.review.isNull()) {
        beginTouchLog(lg, UiAction::None, "review");
        m_uiState.review = QImage();
        m_haptics.tap();
        if (isExposed())
            render();
        return;
    }
    qInfo("касание: экран %.0f,%.0f -> раскладка %.0f,%.0f",
          p.position().x(), p.position().y(), lg.x(), lg.y());
    const UiAction a = m_ui.hit(lg, m_uiState);
    beginTouchLog(lg, a);
    if (a == UiAction::RulerDrag) {
        m_rulerDragging = true;
        m_rulerDragStartX = lg.x();
        m_rulerDragStartPos = Ui::rulerPos(m_uiState.ruler.detents, m_uiState.ruler.index);
        return;
    }
    handleAction(a);
}

/* Нажатие запоминается, строка пишется на отпускании: только тогда известна
   длительность. Промах (UiAction::None) тоже попадает в журнал — по нему видно,
   сколько касаний уходит в пустое место. */
void MonitorWindow::beginTouchLog(const QPointF& logical, UiAction action,
                                  const QString& note) {
    m_touchClock.start();
    m_touchPoint = logical;
    m_touchAction = action;
    m_touchNote = note;
}

void MonitorWindow::endTouchLog() {
    if (!m_touchClock.isValid())
        return;             // отпускание без нажатия (экран был погашен и т.п.)
    const qint64 durMs = m_touchClock.elapsed();
    m_touchClock.invalidate();
    UsageLog::touch(qRound(m_touchPoint.x()), qRound(m_touchPoint.y()),
                    QString::fromLatin1(actionKey(m_touchAction)), durMs, m_touchNote);
    m_touchNote.clear();
}

static const char* actionName(UiAction a) {
    switch (a) {
        case UiAction::Peaking:    return "пикинг";
        case UiAction::Zebra:      return "зебра";
        case UiAction::FalseColor: return "ложные цвета";
        case UiAction::Crop:       return "кроп";
        case UiAction::Thirds:     return "трети";
        case UiAction::Diagonals:  return "диагонали";
        case UiAction::Shutter:    return "спуск";
        case UiAction::Settings:   return "настройки";
        case UiAction::Files:      return "файлы";
        case UiAction::ModePhoto:  return "режим фото";
        case UiAction::ModeVideo:  return "режим видео";
        case UiAction::OpenConnection: return "меню подключения";
        case UiAction::QuickIso:     return "быстро: ISO";
        case UiAction::QuickShutter: return "быстро: выдержка";
        case UiAction::QuickWb:      return "быстро: баланс белого";
        default:                   return "";
    }
}

void MonitorWindow::handleAction(UiAction a) {
    /* Идёт выключение: на экране «отпустите кнопку», и касания в эти 700 мс не
       должны ничего менять (раньше можно было открыть панель или переключить
       режим прямо перед poweroff). */
    if (m_uiState.poweringOff)
        return;
    if (const char* n = actionName(a); n && *n)
        qInfo("действие: %s", n);
    /* Толчок ровно на ПРИНЯТОЕ действие, а не на всякое касание: промах по
       пустому месту не должен отзываться так же, как попадание по кнопке —
       иначе отклик перестаёт что-либо сообщать. */
    /* Шаги линейки отвечают сами (только на крупных шагах), см. stepRuler. */
    const bool rulerStep = a == UiAction::RulerBigPrev || a == UiAction::RulerPrev ||
                           a == UiAction::RulerNext || a == UiAction::RulerBigNext ||
                           a == UiAction::RulerDrag;
    if (a != UiAction::None && !rulerStep)
        m_haptics.tap();
    /* Любое осмысленное действие означает, что оператор предупреждение увидел.
       Само по себе оно не гаснет намеренно: сообщение о потерянной записи
       должно дождаться человека, а не истечь по таймеру, пока он отвернулся. */
    if (a != UiAction::None)
        m_uiState.warning.clear();
    /* Журнал: действие пишется на отправке. Исход, который камера подтверждает
       позже, живёт отдельным событием record/setting; здесь ok только там, где
       результат действительно известен сразу. */
    if (a != UiAction::None)
        UsageLog::action(QString::fromLatin1(actionKey(a)), actionOutcome(a));
    switch (a) {
        case UiAction::Peaking:    m_uiState.peaking = !m_uiState.peaking; break;
        case UiAction::Zebra:      m_uiState.zebra = !m_uiState.zebra; break;
        case UiAction::FalseColor: m_uiState.falseColor = !m_uiState.falseColor; break;
        case UiAction::Thirds:     m_uiState.thirds = !m_uiState.thirds; break;
        case UiAction::Diagonals:  m_uiState.diagonals = !m_uiState.diagonals; break;
        case UiAction::Crop:       m_uiState.crop = !m_uiState.crop; break;
        case UiAction::ModePhoto:
        case UiAction::ModeVideo: {
            const bool toVideo = (a == UiAction::ModeVideo);
            if (toVideo == m_uiState.videoMode)
                break;
            /* Во время записи режим не меняется: иначе REC и таймер идут при
               плашке PHOTO и белом круге спуска, а полоса SHOOT обещает снимок
               при идущей записи. Стопнуть запись — сначала. */
            if (m_uiState.recording) {
                m_uiState.warning = "STOP RECORDING TO CHANGE MODE";
                break;
            }
            m_uiState.videoMode = toVideo;
            /* Список настроек зависит от режима: открытый при смене режима
               (громкость работает и при открытой панели) показывал строки
               прежнего режима, а нажатие брало порядок нового — то есть мог
               открыться другой параметр, чем нарисован. */
            if (m_uiState.sheet == UiSheet::Settings)
                openSettingsSheet();
            break;
        }
        case UiAction::Shutter:
            if (!m_uiState.videoMode) {
                m_camera->shootPhoto();
                /* ПРЕДПРОСМОТР СНЯТОГО. Камера полностью ручная, и по экрану
                   живого вида экспозицию не оценить: до старта записи он идёт
                   с собственной автоматикой и слабо связан с выставленными
                   параметрами (разобрано в live-testing-findings.md). Поэтому
                   после спуска берём с карты сам кадр.

                   Полторы секунды до запроса — камере надо успеть записать
                   файл; спросив раньше, получим список без последнего снимка. */
                QTimer::singleShot(1500, this, [this]() {
                    m_awaitingReview = true;
                    m_camera->listFiles();
                });
                break;
            }
            /* ДВА ЗАМКА на команду записи, оба перенесены из iOS
               (CameraSession.swift, toggleRecording) вместе с причиной.
               Там записано полевым замером 2026-07-09: быстрое переключение
               старт-стоп ЗАКЛИНИЛО камеру — она осталась писать с
               заблокированными собственными органами управления, притом что
               стоп «успешно» прошёл по транспорту. Прошивке нужен вдох, чтобы
               закрыть файл, а видео короче полутора секунд бессмысленно.

               Замок первый: пока команда в работе, следующая игнорируется, плюс
               выдержка после ответа. Замок второй: состояние записи меняется
               ТОЛЬКО по подтверждению камеры. Раньше флаг переключался сразу
               при отправке, и отказ команды оставлял экран уверять, что идёт
               запись, которой нет. */
            if (m_recordCmdInFlight)
                break;
            m_recordCmdInFlight = true;
            {
                const bool wasRecording = m_uiState.recording;
                auto done = [this, wasRecording](bool ok, const QString& body) {
                    if (ok) {
                        m_uiState.recording = !wasRecording;
                        if (wasRecording) {
                            m_recordingLimitSec = 0;
                        } else {
                            m_uiState.recordingClip = 1;
                            m_recordingClock.restart();
                            m_uiState.recordingSeconds = 0;
                            m_recordingLimitSec = m_autoRestartClip
                                    ? clipLimitFor(m_uiState.videoFormat) : 0.0;
                        }
                        UsageLog::record(wasRecording ? "stop" : "start");
                    } else {
                        qCritical("команда записи отклонена: %s", qPrintable(body.left(120)));
                        UsageLog::record(wasRecording ? "stop-failed" : "start-failed");
                        m_uiState.warning = wasRecording ? "STOP FAILED - camera still recording"
                                                         : "START FAILED - not recording";
                    }
                    // Выдержка сверх ожидания ответа — та самая, из разбора выше.
                    QTimer::singleShot(1500, this, [this]() { m_recordCmdInFlight = false; });
                    if (isExposed())
                        render();
                };
                if (wasRecording)
                    m_camera->stopRecording(done);
                else
                    m_camera->startRecording(done);
            }
            break;
        case UiAction::OpenConnection: openConnectionSheet(); break;
        /* Быстрые настройки открывают СРАЗУ выбор значения, минуя список: в
           этом весь их смысл — одно касание вместо трёх. */
        case UiAction::QuickIso:     openValueSheet("ISOSetting"); break;
        case UiAction::QuickShutter: openValueSheet("ShutterSpeed"); break;
        case UiAction::QuickWb:      openValueSheet("WB"); break;
        /* Та же клавиша закрывает то, что открыла. Раньше выйти из панели можно
           было только нажатием по экрану мимо строк: оператор жал SETUP ещё раз,
           панель послушно открывалась заново, и это читалось как зависание.
           Клавиши сенсорные, у них нет своего «назад», поэтому единственный
           естественный выход — повторное нажатие. Тап мимо панели продолжает
           работать: оба пути нужны, в поле удобны разные. */
        case UiAction::Settings:
            if (m_uiState.sheet == UiSheet::Settings)
                closeSheet();
            else
                openSettingsSheet();
            break;
        case UiAction::Files:
            if (m_uiState.sheet == UiSheet::Files)
                closeSheet();
            else
                openFilesSheet();
            break;
        case UiAction::RulerBigPrev:
        case UiAction::RulerPrev:
        case UiAction::RulerNext:
        case UiAction::RulerBigNext:
            stepRuler(a);
            break;
        case UiAction::FileViewPrev:
        case UiAction::FileViewNext: {
            FileViewState& v = m_uiState.view;
            const int n = v.index + (a == UiAction::FileViewNext ? 1 : -1);
            if (v.active && n >= 0 && n < m_files.size()) {
                v.index = n;
                loadFileView();
            }
            break;
        }
        case UiAction::FileViewDelete:
            if (m_uiState.view.active && m_uiState.view.index < m_files.size()) {
                /* Удаление — через то же подтверждение «Delete?», что и раньше. */
                m_fileToDelete = m_files[m_uiState.view.index];
                m_uiState.sheetPage = m_uiState.view.index / 24;
                m_uiState.view = FileViewState();
                m_viewPath.clear();
                refreshFilesSheet();
            }
            break;
        case UiAction::FileViewClose:
            closeFileView();
            break;
        case UiAction::SheetBack:
            UsageLog::sheetContext("list", QString());
            m_uiState.sheetLayout = SheetLayout::List;
            m_uiState.sheetBack = false;
            m_uiState.sheetPages = 1;
            m_uiState.sheetPage = 0;
            refreshSettingsSheet();
            break;
        case UiAction::SheetPrevPage:
            m_uiState.sheetPage--;
            if (m_uiState.sheet == UiSheet::Files) refreshFilesSheet();
            else refreshValueSheet();
            break;
        case UiAction::SheetNextPage:
            m_uiState.sheetPage++;
            if (m_uiState.sheet == UiSheet::Files) refreshFilesSheet();
            else refreshValueSheet();
            break;
        case UiAction::SheetClose:
            qInfo("панель закрыта нажатием мимо строк");
            closeSheet();
            break;
        default:
            /* ДО SheetRow23, а не до SheetRow9. Строк в панели больше десяти:
               список настроек показывает 14, сетка значений — 24, и попадание
               пальцем честно возвращает любую из них. Всё, что дальше десятой,
               раньше проваливалось в default и молча пропадало: подсветка при
               нажатии есть, отклика нет. Так не выбирались значения выдержки
               (их шестьдесят, сеткой) и нижние строки списка настроек.
               Диапазон обязан покрывать sheetCapacity() из Ui.cpp — если там
               станет больше строк, править и здесь. */
            if (a >= UiAction::SheetRow0 && a <= UiAction::SheetRow23) {
                handleSheetRow(int(a) - int(UiAction::SheetRow0));
                break;
            }
            return;     // мимо кнопок — перерисовывать незачем
    }
    if (isExposed())
        render();
}

// ─────────────────────────── отрисовка ───────────────────────────

void MonitorWindow::drawVideo() {
    if (m_texWidth <= 0 || m_texHeight <= 0)
        return;
    if (!m_program->bind()) {
        static bool complained = false;
        if (!complained) {
            qCritical("программа шейдеров не привязывается — изображения не будет");
            complained = true;
        }
        return;
    }

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_textureId);

    const QRectF v = m_ui.videoRect(m_texWidth, m_texHeight);
    const QPointF tl = logicalToNdc(v.left(),  v.top());
    const QPointF tr = logicalToNdc(v.right(), v.top());
    const QPointF bl = logicalToNdc(v.left(),  v.bottom());
    const QPointF br = logicalToNdc(v.right(), v.bottom());

    // Порядок для TRIANGLE_STRIP: TL, BL, TR, BR — с ними же согласованы
    // текстурные координаты, поэтому поворот кадра получается сам собой.
    const GLfloat vertices[] = {
        GLfloat(tl.x()), GLfloat(tl.y()),
        GLfloat(bl.x()), GLfloat(bl.y()),
        GLfloat(tr.x()), GLfloat(tr.y()),
        GLfloat(br.x()), GLfloat(br.y()),
    };
    const GLfloat texcoords[] = {0.0f, 0.0f,  0.0f, 1.0f,  1.0f, 0.0f,  1.0f, 1.0f};

    const int posAttr = m_program->attributeLocation("position");
    const int texAttr = m_program->attributeLocation("texcoord");
    m_program->enableAttributeArray(posAttr);
    m_program->enableAttributeArray(texAttr);
    m_program->setAttributeArray(posAttr, vertices, 2);
    m_program->setAttributeArray(texAttr, texcoords, 2);

    m_program->setUniformValue("u_texture", 0);
    m_program->setUniformValue("u_texelSize",
                               QVector2D(1.0f / m_texWidth, 1.0f / m_texHeight));
    m_program->setUniformValue("u_peaking", m_uiState.peaking);
    m_program->setUniformValue("u_zebra", m_uiState.zebra);
    m_program->setUniformValue("u_falseColor", m_uiState.falseColor);

    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    m_program->disableAttributeArray(posAttr);
    m_program->disableAttributeArray(texAttr);
    m_program->release();
}

void MonitorWindow::updateChromeLayer() {
    if (!m_paintDevice)
        return;

    /* Слой размером с окно. Пересоздаётся только если размер изменился — на
       приборе он не меняется никогда, но окно есть окно. */
    if (!m_chromeFbo || m_chromeFbo->size() != size()) {
        delete m_chromeFbo;
        /* CombinedDepthStencil, а не NoAttachment: QPainter чертит скруглённые
           прямоугольники и любые пути через трафарет, и без stencil-буфера они
           просто не появятся — а это все кнопки и вся панель. В экранном буфере
           трафарет был по умолчанию, здесь его надо просить. */
        m_chromeFbo = new QOpenGLFramebufferObject(
            size(), QOpenGLFramebufferObject::CombinedDepthStencil);
        m_chromeValid = false;
    }
    if (!m_chromeFbo->isValid()) {
        static bool complained = false;
        if (!complained) {
            qCritical("слой оформления не создался — интерфейса не будет");
            complained = true;
        }
        return;
    }

    /* Вот ради чего всё: между кадрами оформление почти всегда прежнее.
       Кроме состояния интерфейса слой зависит от размера кадра (по нему
       считается рамка кропа) и от наличия сигнала. */
    if (m_chromeValid && m_chromeState == m_uiState &&
        m_chromeTexW == m_texWidth && m_chromeTexH == m_texHeight &&
        m_chromeNoSignal == m_noSignal)
        return;

    QElapsedTimer overlayStage;
    overlayStage.start();

    m_chromeFbo->bind();
    glViewport(0, 0, width(), height());
    /* Прозрачным, а не чёрным: слой накладывается на кадр, и всё, чего мы не
       нарисовали, обязано остаться кадром. */
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    m_paintDevice->setSize(size());

    QPainter p(m_paintDevice);
    // Единственное место, где применяется поворот для оформления. Дальше всё
    // рисуется в горизонтальных координатах 1280x720 и о панели не думает.
    p.translate(width(), 0);
    p.rotate(90);

    /* Рамки и сетки. Правила взяты из LiveViewCanvas.swift, guideOverlay —
       они выверены на живой съёмке, а не придуманы:

       - в ВИДЕО кроп не выбор, а факт камеры: FHD и 4K всегда пишут 16:9, и
         удалённо это не меняется. Поэтому рамка показывается ВСЕГДА, а
         переключатель заблокирован во включённом виде;
       - в ФОТО кроп — выбор (соотношение сторон), переключатель работает;
       - трети и диагонали чертятся ВНУТРИ рамки, когда она показана, и по всему
         кадру, когда нет. Это заметно в поле: сетка по всему кадру уводит
         композицию, если пишется вырез;
       - во время ЗАПИСИ рамка не рисуется вовсе — камера уже отдаёт обрезанный
         кадр, и вторая рамка поверх обманывала бы. Вместо неё пометка. */
    if (m_texWidth > 0 && !m_noSignal) {
        const QRectF full = m_ui.videoRect(m_texWidth, m_texHeight);
        QRectF guideRect = full;
        const bool cropShown = m_uiState.videoMode || m_uiState.crop;

        p.setRenderHint(QPainter::Antialiasing, true);

        if (m_uiState.recording) {
            QFont fr = p.font();
            fr.setPixelSize(16);
            p.setFont(fr);
            p.setPen(QColor(0xe5, 0x39, 0x35));
            /* ВНИЗУ, а не вверху: кадр теперь занимает весь экран, и верхняя
               строка лежит поверх него — надпись под ней просто не читалась. */
            p.drawText(full.adjusted(8, 0, -8, -8), Qt::AlignBottom | Qt::AlignLeft,
                       "REC - LIVE VIEW ALREADY SHOWS THE REAL CROP");
        } else if (cropShown) {
            bool known = true;
            const Crops::Rect cr = m_uiState.videoMode
                    ? Crops::videoCrop(m_uiState.videoFormat, &known)
                    : Crops::photoCrop(m_uiState.imageAspect);

            if (!cr.full()) {
                const QRectF in = cr.within(full);
                guideRect = in;
                QPainterPath outside, inside;
                outside.addRect(full);
                inside.addRect(in);
                // 0.45 — как в оригинале.
                p.fillPath(outside.subtracted(inside), QColor(0, 0, 0, 115));
            }
            /* Обводка рисуется и когда вырез равен всему кадру, но только в
               ФОТО: там переключатель нажимается, и нажатие без единого видимого
               изменения читается как поломка. В видео переключателя нет, поэтому
               случай 2K (полный кадр) остаётся чистым. */
            if (!m_uiState.videoMode || !cr.full()) {
                p.setPen(QPen(QColor(0xff, 0x6a, 0x1a), 1.5));
                p.setBrush(Qt::NoBrush);
                p.drawRect(guideRect);

                QFont fc = p.font();
                fc.setPixelSize(16);
                p.setFont(fc);
                p.setPen(QColor(0xff, 0x6a, 0x1a));
                const QString label = m_uiState.videoMode
                        ? (known ? m_uiState.videoFormat
                                 : m_uiState.videoFormat + " (ASSUMED 16:9)")
                        : m_uiState.imageAspect;
                /* Тоже внизу рамки: сверху её угол уходит под верхнюю строку. */
                if (!label.isEmpty())
                    p.drawText(guideRect.adjusted(6, 0, -6, -6),
                               Qt::AlignBottom | Qt::AlignLeft, label.toUpper());
            }
            /* Соотношение для фото в потоке недостоверно: камера сообщает "4:3"
               независимо от настройки. Молчать нельзя — оператор решит, что
               рамка сломана. */
            if (!m_uiState.videoMode && m_uiState.imageAspect.isEmpty()) {
                QFont fw = p.font();
                fw.setPixelSize(15);
                p.setFont(fw);
                p.setPen(QColor(0xff, 0x6a, 0x1a));
                /* На строку выше метки соотношения — иначе они наложились бы:
                   обе теперь живут в левом нижнем углу. */
                p.drawText(full.adjusted(8, 0, -8, -30),
                           Qt::AlignBottom | Qt::AlignLeft, "PHOTO ASPECT NOT KNOWN YET");
            }
        }

        // Сетки — по guideRect: внутри рамки, если она показана.
        if (m_uiState.thirds || m_uiState.diagonals) {
            /* Сглаживание для этих линий ВЫКЛЮЧЕНО намеренно.
               С ним включённые диагонали заливали белым весь кадр вместо двух
               линий — видно на снимке экрана 28.07.2026. Трети при этом
               рисовались верно: разница в том, что они осевые, а диагонали
               наклонные, и наклонная линия со сглаживанием идёт в Qt другим
               путём отрисовки, который на этом драйвере (freedreno) ломается.
               Без сглаживания линии чуть грубее, но их видно. */
            p.setRenderHint(QPainter::Antialiasing, false);
            p.setPen(QPen(QColor(255, 255, 255, 140), 1.0));
            if (m_uiState.thirds) {
                for (int i = 1; i <= 2; ++i) {
                    const double x = guideRect.left() + guideRect.width() * i / 3.0;
                    const double y = guideRect.top() + guideRect.height() * i / 3.0;
                    p.drawLine(QPointF(x, guideRect.top()), QPointF(x, guideRect.bottom()));
                    p.drawLine(QPointF(guideRect.left(), y), QPointF(guideRect.right(), y));
                }
            }
            if (m_uiState.diagonals) {
                /* Диагонали рисуются ЗАЛИВКОЙ узких четырёхугольников, а не
                   линиями. Причина: на этом драйвере наклонная линия в Qt
                   заливает белым весь прямоугольник вместо того, чтобы
                   прочертиться — снято на экран 28.07.2026, при этом осевые
                   линии третей рисуются верно. Отключение сглаживания помогло
                   третям, но диагонали остались залитыми. Заливка идёт другим
                   путём отрисовки и работает. */
                auto band = [&](QPointF a, QPointF b) {
                    QPointF d = b - a;
                    const double len = std::hypot(d.x(), d.y());
                    if (len < 1.0)
                        return;
                    const QPointF n(-d.y() / len * 0.9, d.x() / len * 0.9);
                    QPolygonF quad;
                    quad << a + n << b + n << b - n << a - n;
                    p.drawPolygon(quad);
                };
                p.setPen(Qt::NoPen);
                p.setBrush(QColor(255, 255, 255, 140));
                band(guideRect.topLeft(), guideRect.bottomRight());
                band(guideRect.topRight(), guideRect.bottomLeft());
                p.setBrush(Qt::NoBrush);
            }
            p.setRenderHint(QPainter::Antialiasing, true);
        }
    }

    if (m_noSignal) {
        const QRectF area = m_ui.videoArea();
        p.setPen(QColor(0x9a, 0x9e, 0xa6));
        QFont f = p.font();
        f.setPixelSize(20);
        p.setFont(f);
        p.drawText(area, Qt::AlignCenter, "NO SIGNAL");

        /* Ход подключения — прямо здесь, под надписью. Пока прибор ищет камеру
           и сопрягается (это около полуминуты), «no signal» само по себе
           выглядит как поломка: оператор не понимает, работает прибор или
           завис. Полоса идёт по шагам сопряжения и говорит, чего ждём — в том
           числе «нажми Accept», ради чего всё и останавливается. */
        if (m_uiState.connectProgress >= 0.0) {
            const QRectF bar(area.center().x() - 210, area.center().y() + 26, 420, 8);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0x2a, 0x2d, 0x33));
            p.drawRoundedRect(bar, 4, 4);
            p.setBrush(QColor(0xff, 0x6a, 0x1a));
            p.drawRoundedRect(QRectF(bar.left(), bar.top(),
                                     bar.width() * qBound(0.0, m_uiState.connectProgress, 1.0),
                                     bar.height()), 4, 4);

            f.setPixelSize(17);
            p.setFont(f);
            p.setPen(QColor(0xff, 0x6a, 0x1a));
            p.drawText(QRectF(area.left(), bar.bottom() + 12, area.width(), 24),
                       Qt::AlignHCenter | Qt::AlignTop, m_uiState.connectNote.toUpper());
        }
    }

    m_ui.paint(p, m_uiState);
    p.end();

    m_chromeFbo->release();
    m_chromeState = m_uiState;
    m_chromeTexW = m_texWidth;
    m_chromeTexH = m_texHeight;
    m_chromeNoSignal = m_noSignal;
    m_chromeValid = true;
    m_stageChrome += overlayStage.elapsed();
    m_chromeRepaints++;
}

void MonitorWindow::drawChromeLayer() {
    if (!m_chromeValid || !m_chromeFbo || !m_blitProgram->bind())
        return;

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_chromeFbo->texture());

    /* Слой ровно по экрану, поэтому координаты берутся прямо в NDC, без
       logicalToNdc: поворот уже учтён при отрисовке слоя. Начало текстуры FBO
       и начало NDC оба внизу слева, так что соответствие прямое. */
    const GLfloat vertices[] = {-1.0f, -1.0f,  1.0f, -1.0f,  -1.0f, 1.0f,  1.0f, 1.0f};
    const GLfloat texcoords[] = {0.0f, 0.0f,  1.0f, 0.0f,  0.0f, 1.0f,  1.0f, 1.0f};

    const int posAttr = m_blitProgram->attributeLocation("position");
    const int texAttr = m_blitProgram->attributeLocation("texcoord");
    m_blitProgram->enableAttributeArray(posAttr);
    m_blitProgram->enableAttributeArray(texAttr);
    m_blitProgram->setAttributeArray(posAttr, vertices, 2);
    m_blitProgram->setAttributeArray(texAttr, texcoords, 2);
    m_blitProgram->setUniformValue("u_texture", 0);

    /* ONE, а не SRC_ALPHA: QPainter оставляет в буфере цвет, уже умноженный на
       альфу. Со SRC_ALPHA всё полупрозрачное — затемнение под панелью, подложки
       плашек — потемнело бы вдвое. */
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisable(GL_BLEND);

    m_blitProgram->disableAttributeArray(posAttr);
    m_blitProgram->disableAttributeArray(texAttr);
    m_blitProgram->release();
}

void MonitorWindow::render() {
    /* Журнал: состояние и плашка сравниваются с прошлым на КАЖДОЙ отрисовке, но
       строка пишется только при изменении. render() — единственное место, через
       которое проходят все смены состояния, в том числе случившиеся при
       погашенном экране: tickRecording зовёт его раз в секунду. */
    UsageLog::noteState(stateKey(m_camera->state()), m_uiState.recording,
                        m_uiState.videoMode, m_screenOn);
    UsageLog::noteWarning(m_uiState.warning);

    if (!isExposed() || !m_context->makeCurrent(this))
        return;
    if (!m_screenOn) {
        /* Экран погашен: декодировать и рисовать незачем, кадры продолжают
           приходить и отбрасываться приёмником. Это и есть экономия заряда. */
        m_frameDirty = false;
        return;
    }

    if (m_frameDirty && !m_currentJpeg.isEmpty()) {
        QElapsedTimer decodeTimer;
        decodeTimer.start();

        const unsigned char* jpeg = (const unsigned char*)m_currentJpeg.constData();
        const unsigned long jpegSize = (unsigned long)m_currentJpeg.size();
        int width = 0, height = 0, subsamp = 0, colorspace = 0;

        /* Кадр приходит по UDP, часть кусков теряется — битый JPEG здесь норма,
           а не исключение. Без этой проверки width и height остались бы мусором,
           и следом мы бы либо запросили гигантский буфер, либо декодировали в
           слишком маленький. */
        if (tjDecompressHeader3(m_tjHandle, jpeg, jpegSize,
                                &width, &height, &subsamp, &colorspace) == 0 &&
            width > 0 && height > 0 && width <= 8192 && height <= 8192) {

            const size_t needed = (size_t)width * (size_t)height * 4;
            if (m_rgbaBuf.size() < needed)
                m_rgbaBuf.resize(needed);

            /* Только ПОЛНОСТЬЮ разобранный кадр. Принимать предупреждения
               декодера пробовали 28.07.2026 вместе с показом кадров, которым не
               хватило пары кусков, — чтобы поднять частоту. Отказались: полоса
               мусора в кадре мешает работать сильнее, чем низкая частота, а
               монитор нужен именно для оценки картинки. */
            if (tjDecompress2(m_tjHandle, jpeg, jpegSize, m_rgbaBuf.data(),
                              width, 0, height, TJPF_RGBA, TJFLAG_FASTDCT) == 0) {
                glBindTexture(GL_TEXTURE_2D, m_textureId);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0,
                             GL_RGBA, GL_UNSIGNED_BYTE, m_rgbaBuf.data());
                m_texWidth = width;
                m_texHeight = height;
                m_decodeAccumMs += decodeTimer.elapsed();
                m_frameCount++;
            } else {
                m_droppedFrames++;
            }
        } else {
            m_droppedFrames++;
        }
        m_frameDirty = false;
    }

    m_renderCount++;

    /* Состояние приводится в порядок ДО слоя оформления: слой перерисовывается
       по сравнению с прежним состоянием, и правка задним числом означала бы
       лишний кадр устаревшего интерфейса.
       Именно m_fpsDisplay, а не m_frameCount: второе — счётчик, набегающий
       внутри текущей секунды, и на экране он выглядел как бегущее по кругу
       число, а не как частота кадров. */
    m_uiState.connected = (m_camera->state() == ConnState::Connected);
    m_uiState.link = chipState(m_camera->state());
    /* Сеанс открыт, но кадров нет (поток ещё не пошёл или замолчал): кромка вкладки
       связи НЕ зелёная, а оранжевая — вместе с «NO SIGNAL» на кадре. Раньше до 15 секунд
       после пропадания кадров были видны и «NO SIGNAL», и зелёная «DISCONNECT»:
       противоречивая комбинация (проверено по коду аудитом DeepSeek, D17). */
    if (m_uiState.link == LinkState::On && m_noSignal)
        m_uiState.link = LinkState::Busy;
    if (m_uiState.sheet == UiSheet::None)
        m_uiState.statusText = chipWord(m_camera->state());
    m_uiState.fps = m_fpsDisplay;

    /* Значения быстрых настроек. Применяемое показываем сразу, не дожидаясь
       заголовка потока, — так же, как в списке настроек; неподтверждённое берём
       из m_settingsUnconfirmed, иначе вышло бы, что «?» пропал. */
    auto quickValue = [this](const QString& field) {
        if (m_settingsPending.contains(field))
            return m_settingsPending.value(field);
        return m_settingsUnconfirmed.value(field, m_settings.value(field, QString()));
    };
    m_uiState.quickIso = quickValue("ISOSetting");
    m_uiState.quickShutter = quickValue("ShutterSpeed");
    m_uiState.quickWb = quickValue("WB");

    /* Слой рисуется ПЕРЕД кадром: он привязывает свой FBO, а возвращаться к
       экранному буферу посреди отрисовки кадра пришлось бы вручную. */
    updateChromeLayer();

    glViewport(0, 0, width(), height());
    glClearColor(0.06f, 0.06f, 0.07f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    /* Замер по частям: надо понять, где уходит время между декодированием
       (11 мс) и фактическими 20 кадрами в секунду при 30 приходящих. */
    QElapsedTimer stage;
    stage.start();
    if (!m_noSignal)
        drawVideo();
    const qint64 tVideo = stage.restart();
    drawChromeLayer();
    const qint64 tBlit = stage.restart();
    maybeGrabScreenshot();
    m_context->swapBuffers(this);
    const qint64 tSwap = stage.elapsed();
    m_stageVideo += tVideo;
    m_stageBlit += tBlit;
    m_stageSwap += tSwap;

    /* Раз в секунду, а не на каждый кадр: тридцать строк в секунду на одном
       ядре тратят ровно тот бюджет, который ими же меряется. */
    if (m_fpsTimer.elapsed() >= 1000) {
        m_uiState.decodeMs = m_frameCount ? double(m_decodeAccumMs) / m_frameCount : 0.0;
        /* Делить надо на вызовы render(), а не на кадры: см. m_renderCount. */
        const int n = qMax(1, m_renderCount);
        qInfo("кадров/с %d, декодирование %.1f мс, битых %d | отрисовок %d: кадр %.1f, наложение %.1f, вывод %.1f мс | слой перерисован %d раз, по %.1f мс",
              m_frameCount, m_uiState.decodeMs, m_droppedFrames, m_renderCount,
              double(m_stageVideo) / n, double(m_stageBlit) / n, double(m_stageSwap) / n,
              m_chromeRepaints,
              m_chromeRepaints ? double(m_stageChrome) / m_chromeRepaints : 0.0);
        m_stageVideo = m_stageSwap = m_stageBlit = 0;
        m_stageChrome = 0;
        m_renderCount = m_chromeRepaints = 0;
        int dg = 0, comp = 0, stale = 0, evic = 0, miss = 0;
        m_receiver->takeStats(dg, comp, stale, evic, miss);
        /* На экран — две РАЗНЫЕ потери, не сумма (см. UiState::lostNetwork).
           Сеть: кадры, которым не хватило кусков, — их у нас отняли до прихода.
           Мы: кадры, собранные целиком, но не показанные, потому что прибор не
           успел отрисовать предыдущий. */
        m_uiState.lostNetwork = evic;
        m_uiState.lostLocal = stale + m_renderSkipped;
        qInfo("приём: датаграмм %d, собрано %d, вытеснено свежим %d, недобрано %d (не хватило кусков всего %d, в среднем %.1f) | дошло до окна %d, не отрисовано %d",
              dg, comp, stale, evic, miss, evic ? double(miss) / evic : 0.0,
              m_arrived, m_renderSkipped);
        const StreamReceiver::IntakeStats in = m_receiver->takeIntakeStats();
        /* Начато против собрано — главная пара: если камера начала тридцать
           кадров, а собралось семь, шлёт она исправно и теряем мы. Доля
           недостающих кусков у вытесненных отличает потерю хвостом от ухода
           радио, а разрыв между датаграммами ловит уход напрямую. */
        qInfo("датаграммы: принято %d, уложено %d, отвергнуто %d, повторов %d | кадров начато %d, собрано %d | у недобранных не хватило %d из %d кусков (%.0f%%) | разрыв между датаграммами макс %d мс, дольше 50 мс: %d",
              in.total, dg, in.rejected, in.duplicate,
              in.started, comp, miss, in.expectedOfDropped,
              in.expectedOfDropped ? 100.0 * miss / in.expectedOfDropped : 0.0,
              in.maxGapMs, in.gapsOver50ms);
        if (in.lateIdx)
            qInfo("опоздавших кусков отброшено: %d", in.lateIdx);
        /* Со временем суток: просадку надо не только увидеть, но и привязать к
           моменту — рядом идёт отдельный сборщик состояния Wi-Fi, и сшивать два
           журнала иначе не по чему. */
        qInfo("%s поток: паузы <25/25-40/40-50/50-70/70-120/>120 = %d/%d/%d/%d/%d/%d, макс %lld мс | кадр в среднем %.0f КБ, макс %.0f КБ | формат %s",
              qPrintable(QTime::currentTime().toString("HH:mm:ss")),
              m_gapBuckets[0], m_gapBuckets[1], m_gapBuckets[2],
              m_gapBuckets[3], m_gapBuckets[4], m_gapBuckets[5], m_gapMax,
              m_frameCount ? double(m_jpegBytes) / m_frameCount / 1024.0 : 0.0,
              m_jpegMax / 1024.0,
              qPrintable(m_uiState.videoFormat.isEmpty() ? QStringLiteral("-")
                                                         : m_uiState.videoFormat));
        for (int& b : m_gapBuckets)
            b = 0;
        m_gapMax = 0;
        m_jpegBytes = 0;
        m_jpegMax = 0;
        m_arrived = m_renderSkipped = 0;
        m_fpsDisplay = m_frameCount;
        m_frameCount = 0;
        m_decodeAccumMs = 0;
        m_droppedFrames = 0;
        m_fpsTimer.restart();
    }
}
