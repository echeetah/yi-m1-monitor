#pragma once
#include <QElapsedTimer>
#include <QHash>
#include <QPair>
#include <QQueue>
#include <QVector>
#include <QSet>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QTimer>
#include <QWindow>
#include <turbojpeg.h>
#include "CameraControl.h"
#include "Network.h"
#include "Settings.h"
#include "StreamReceiver.h"
#include "Crops.h"
#include "Haptics.h"
#include "Ui.h"

class QOpenGLPaintDevice;
class QOpenGLFramebufferObject;
class QSocketNotifier;

class MonitorWindow : public QWindow, protected QOpenGLFunctions {
    Q_OBJECT
public:
    explicit MonitorWindow(QWindow* parent = nullptr);
    ~MonitorWindow() override;

protected:
    void exposeEvent(QExposeEvent* event) override;
    void touchEvent(QTouchEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void render();

private slots:
    void onFrameReady(const QByteArray& jpegData, const QByteArray& metadata);
    void onBindFailed(const QString& reason);
    void checkTimeout();
    /* Единая точка разбора ответов камеры: отказ настройки, подтверждение и
       одноразовый журнал полного тела GetCameraStatus. */
    void onCameraCommandDone(const QString& command, bool ok, const QString& body);

private:
    void initializeGL();
    void drawVideo();
    /* Оформление живёт отдельным слоем в FBO и перерисовывается только когда
       изменилось состояние: между кадрами оно почти всегда одно и то же, а
       рисуется дорого — сотня примитивов, каждый со своей сменой состояния GL.
       Кадр при этом остаётся кадром: на него уходит один прямоугольник. */
    void updateChromeLayer();       // перерисовать слой, если устарел
    void drawChromeLayer();         // наложить слой на кадр
    void handleAction(UiAction a);
    void readMonitorBattery();
    void checkBatteryLevel();       // предупреждение при 15%, выключение при 5% без USB
    void readRadioState();          // Wi-Fi и Bluetooth самого прибора
    void sampleLinkQuality();       // раз в 5 секунд
    void tickRecording();           // раз в секунду
    double clipLimitFor(const QString& videoFormat) const;
    void openConnectionSheet();
    void refreshConnectionSheet();
    void closeSheet();
    void handleSheetRow(int index);
    void openSettingsSheet();
    void refreshSettingsSheet();
    void openValueSheet(const QString& field);
    void openRuler(const QString& field);
    void stepRuler(UiAction a);
    void moveRulerTo(int index);       // общая часть шагов кнопками и смахивания
    void openFileView(int index);      // просмотр файла с карты
    void loadFileView();
    void closeFileView();
    void flushRuler();             // применить выбранное на линейке немедленно
    void applyCameraSetting(const QString& field, const QString& value);
    void refreshValueSheet();
    void openFilesSheet();
    void refreshFilesSheet();
    void pumpThumbnails();

    /* Снимок экрана по запросу: появился файл /tmp/shot — на следующем кадре
       содержимое буфера сохраняется в /tmp/shot.png. Нужен, чтобы разбирать
       вопросы вида «что на самом деле на экране», не полагаясь на пересказ. */
    void maybeGrabScreenshot();

    /* Кнопка питания. Событие KEY_POWER ядро выдаёт, но до сих пор его никто не
       слушал: выключить прибор можно было только удержанием на десять секунд,
       когда PMIC обрубает питание аппаратно — с обрывом файловой системы.
       Короткое нажатие гасит экран, долгое выключает по-человечески. */
    /* Все аппаратные кнопки читаются напрямую из /dev/input. Сенсорные клавиши
       сидят на ТОМ ЖЕ устройстве, что и тачскрин (Goodix), а им распоряжается
       Qt — поэтому открываем устройство вторым читателем: evdev это позволяет,
       пока никто не захватил его через EVIOCGRAB. */
    void openHardwareKeys();
    void onKeyEvent(int fd);
    void setScreenOn(bool on);
    void powerOff();

    /* Прибор используется только горизонтально, а панель физически 720x1280.
       Поэтому вся раскладка живёт в повёрнутой системе 1280x720, и обе
       эти функции — единственное место, где о повороте вообще нужно помнить. */
    QPointF logicalToNdc(double lx, double ly) const;
    QPointF screenToLogical(const QPointF& screen) const;

    /* Журнал действий оператора. Длительность касания известна только по
       отпусканию, а раскладка реагирует на нажатие: поэтому нажатие
       запоминаем здесь, а строку пишем в endTouchLog(). На поведение это не
       влияет — ветка отпускания больше ничего не делает. */
    void beginTouchLog(const QPointF& logical, UiAction action,
                       const QString& note = QString());
    void endTouchLog();

    QOpenGLContext* m_context;
    QOpenGLShaderProgram* m_program;
    QOpenGLShaderProgram* m_blitProgram = nullptr;  // наложение слоя оформления
    QOpenGLPaintDevice* m_paintDevice = nullptr;
    GLuint m_textureId;

    QOpenGLFramebufferObject* m_chromeFbo = nullptr;
    UiState m_chromeState;          // состояние, при котором слой был нарисован
    int m_chromeTexW = -1;          // и размер кадра: от него зависит рамка кропа
    int m_chromeTexH = -1;
    bool m_chromeNoSignal = false;
    bool m_chromeValid = false;

    StreamReceiver* m_receiver;
    CameraControl* m_camera;
    Network* m_network;
    QByteArray m_currentJpeg;
    bool m_frameDirty;

    QTimer* m_timeoutTimer;
    QTimer* m_batteryTimer;
    QTimer* m_linkTimer;
    QTimer* m_rulerApply = nullptr;
    bool m_batteryWarned = false;     // предупреждение о заряде уже показано
    QTimer* m_batteryShutdown = nullptr;  // отсчёт до выключения при критическом заряде
    bool m_powerWokeScreen = false;   // питание нажато при погашенном экране: оно только будит
    bool m_rulerDragging = false;     // идёт смахивание по линейке
    double m_rulerDragStartX = 0.0;   // где палец лёг (логическая x)
    double m_rulerDragStartPos = 0.0; // положение указателя в этот момент   // отложенное применение значения с линейки
    QTimer* m_recTimer;

    /* Слабая связь считается по числу разрывов между кадрами длиннее 50 мс.
       ФАКТ КАМЕРЫ: во время записи она сама душит поток до ~7.5 к/с, отдавая
       ресурсы кодировщику, и тогда КАЖДЫЙ разрыв (~133 мс) превышает порог.
       Без блокировки индикатор горел бы всю запись напролёт. */
    QElapsedTimer m_sinceLastFrame;
    /* Раскладка пауз между кадрами и вес кадра — ими разбирается просадка
       частоты (см. onFrameReady). Корзины: <25, 25-40, 40-50, 50-70, 70-120,
       >120 мс; тридцать кадров дают 33 мс, семнадцать — 58. */
    int m_gapBuckets[6] = {0, 0, 0, 0, 0, 0};
    qint64 m_gapMax = 0;
    qint64 m_gapPeakSec = 0;    // пик разрыва за текущую секунду (лента потока)
    qint64 m_jpegBytes = 0;
    int m_jpegMax = 0;
    int m_gapsOver50ms = 0;
    int m_gapsAtLastSample = 0;
    bool m_lastSampleWasRecording = false;

    QElapsedTimer m_recordingClock;
    double m_recordingLimitSec = 0.0;
    /* Продолжать ли запись новым клипом при достижении предела файла.
       Переключается первой строкой в настройках. По умолчанию включено: длинный
       дубль важнее, а кому не нужно — выключит один раз перед съёмкой. */
    bool m_autoRestartClip = true;
    /* Любая команда записи в работе — и ручная с кнопки, и автоперезапуск клипа.
       Флаг ОДИН на оба пути намеренно: заклинивает камеру именно наложение
       команд, а ей всё равно, кто их подал (см. разбор в handleAction). */
    bool m_recordCmdInFlight = false;
    /* Счётчики для распознавания самостоятельной остановки камеры по частоте
       кадров (см. tickRecording): сначала копятся медленные замеры — детектор
       вооружается, — потом быстрые. */
    int m_slowWhileRecording = 0;
    int m_fastWhileRecording = 0;
    bool m_noSignal;

    Ui m_ui;
    UiState m_uiState;

    QElapsedTimer m_fpsTimer;
    int m_frameCount = 0;      // накопление внутри текущей секунды
    int m_fpsDisplay = 0;      // готовое значение за прошлую секунду
    /* Частота ПРИНЯТЫХ кадров, независимая от render(): обновляется из
       onFrameReady, поэтому работает и при погашенном экране. Нужна детектору
       самостоятельной остановки записи: m_fpsDisplay при погашенном экране
       замирает, и вибрация «съёмка встала» не срабатывала бы. */
    int m_intakeFrames = 0;    // накопление с прошлого тика tickRecording
    int m_intakeFps = 0;       // готовое значение за прошлый тик
    QElapsedTimer m_intakeClock;
    int m_arrived = 0;         // сколько кадров дошло до окна
    int m_renderSkipped = 0;   // и сколько из них не отрисовалось
    qint64 m_decodeAccumMs = 0;
    int m_droppedFrames = 0;
    qint64 m_stageVideo = 0, m_stageSwap = 0;
    /* Стадии надо делить на число ВЫЗОВОВ render(), а не на число декодированных
       кадров: render() дёргается ещё и от таймеров и от ввода, а без камеры
       кадров нет вовсе, и деление на max(1, m_frameCount) выдавало сумму за
       секунду за среднее — «интерфейс 25 мс» на приборе, где поток не идёт. */
    int m_renderCount = 0;
    /* Слой оформления меряется отдельно от его наложения: первое случается редко
       и стоит дорого, второе — каждый кадр и стоит один прямоугольник. Одним
       числом это не выразить, а именно в их разнице весь смысл кэша. */
    qint64 m_stageChrome = 0, m_stageBlit = 0;
    int m_chromeRepaints = 0;

    int m_texWidth = 0;
    int m_texHeight = 0;

    /* Текущие значения настроек берутся из метаданных потока, но применённое
       оператором значение показываем сразу, не дожидаясь следующего кадра:
       камера обновляет метаданные с задержкой, и плашка успевала «отскочить»
       назад. Так же поступает оригинал. */
    bool m_metaKeysLogged = false;      // список полей заголовка пишем один раз
    /* Одноразовый журнал полного тела GetCameraStatus: в нём кроме
       batteryLevel могут быть состояние карты/записи, которых мы сейчас не
       видим. Нужен для разведки, не для логики. */
    bool m_statusBodyLogged = false;
    /* Соотношение сторон, выбранное оператором. Камера его не подтверждает —
       в заголовке потока всегда 4:3, — поэтому верим себе (см. onFrameReady). */
    QString m_aspectChosen;
    QHash<QString, QString> m_settings;
    QHash<QString, QString> m_settingsPending;
    /* Очередь отправленных настроек: пара (команда, значение). Очередь, а не
       карта, потому что один и тот же параметр можно выбрать дважды до прихода
       ответа; HTTP-очередь камеры сохраняет порядок, и ответы приходят в том же
       порядке. commandDone приносит только имя команды — значение берём отсюда. */
    QQueue<QPair<QString, QString>> m_settingInFlight;
    /* Снимок для журнала: (старое значение, касаний с открытия панели) на
       момент выбора. Ответ камеры приходит позже, а панель к тому времени уже
       закрыта — восстановить эти числа из состояния было бы нечем. Очередь
       идёт параллельно m_settingInFlight: ответы приходят в том же порядке. */
    QQueue<QPair<QString, int>> m_settingLog;
    /* Настройка, которая ещё не подтверждена камерой: поле → показать значение.
       Сюда попадает выбор, на который за 3 с не пришёл ответ с ok, и ImageAspect
       (эту настройку камера не отражает в заголовке в принципе). В m_settings
       такие значения не пишутся. */
    QHash<QString, QString> m_settingsUnconfirmed;
    /* Последний отказ настройки вместе с телом ответа камеры. Показывается
       строкой в панели настроек; сбрасывается следующим успешным применением. */
    QString m_settingsError;
    QString m_valueField;       // какой параметр выбираем сейчас

    QStringList m_files;
    QHash<QString, QImage> m_thumbs;
    QSet<QString> m_thumbsRequested;    // чтобы не просить повторно
    QString m_fileToDelete;
    QString m_viewPath;               // файл, MidThumb которого сейчас грузится для просмотра
    /* Предпросмотр после спуска: ждём обновлённый список файлов, затем тянем
       миниатюру именно этого снимка. */
    bool m_awaitingReview = false;
    QString m_reviewPath;
    /* Миниатюры запрашиваются СТРОГО ПО ОДНОЙ. Пачкой по двадцать четыре камера
       захлёбывается: замечено на живом приборе — часть миниатюр не приходила, а
       опрос состояния не успевал ответить, и связь «терялась». */
    QStringList m_thumbQueue;
    bool m_thumbInFlight = false;

    Haptics m_haptics;
    QVector<int> m_keyFds;
    QTimer* m_powerHoldTimer = nullptr;
    bool m_screenOn = true;
    int m_savedBrightness = 128;

    /* Касание, ещё не попавшее в журнал: ждём отпускания, чтобы знать
       длительность. Невалидный m_touchClock — касания в работе нет. */
    QElapsedTimer m_touchClock;
    QPointF m_touchPoint;
    UiAction m_touchAction = UiAction::None;
    QString m_touchNote;

    /* Ожидание закрытия сеанса перед отключением сети камеры. Выставляется по
       «Disconnect», снимается, когда CameraControl::sessionClosed подтвердил,
       что команды освобождения слота отработали (или сработала страховка). */
    bool m_leaveCameraPending = false;

    tjhandle m_tjHandle;
    std::vector<unsigned char> m_rgbaBuf;
};
