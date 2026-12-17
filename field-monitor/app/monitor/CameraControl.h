#pragma once
#include <QNetworkAccessManager>
#include <QObject>
#include <QQueue>
#include <functional>
#include <QImage>
#include <QElapsedTimer>
#include <QTimer>

/*
 * Команды камере YI M1.
 *
 * Протокол разобран в основном проекте: обычный HTTP GET, тело — JSON в
 * параметре data:
 *     http://192.168.0.10/?data={"command":"RCStartRemoteCtl"}
 *
 * Успех обозначается "code":200, а НЕ "code":0 — на это легко попасться.
 *
 * Поток камера сама не шлёт: пока не отправлен RCStartRemoteCtl, на UDP 54321
 * тишина. Поэтому подключение к камере — это не только Wi-Fi, но и эта команда.
 */
/* Состояния сеанса. disconnecting — НЕ формальность: камера обслуживает одного
   клиента, и пока она не подтвердила освобождение слота, новое подключение
   отлетает с «rc only one». Поэтому «отключаемся» отличается от «отключены». */
enum class ConnState { Disconnected, Pairing, Connecting, Connected, Disconnecting, Error };

class CameraControl : public QObject {
    Q_OBJECT
public:
    explicit CameraControl(QObject* parent = nullptr);

    /* Открывает сеанс и, если не вышло, повторяет попытки сама.
       Прибор включают раньше камеры куда чаще, чем наоборот, и одной попытки
       при запуске не хватает: без повторов оператору пришлось бы перезапускать
       приложение руками. */
    void startSession();        // GetCameraStatus + RCStartRemoteCtl
    void shootPhoto();          // RCDoShooting
    /* С необязательным ответом. Автоперезапуск клипа ОБЯЗАН знать, началась ли
       запись: иначе оператор видит горящий REC и растущий таймер, а камера не
       пишет — дубль потерян молча, и выяснится это дома. */
    void startRecording(std::function<void(bool, const QString&)> done = {});
    void stopRecording(std::function<void(bool, const QString&)> done = {});
    void setSetting(const QString& command, const QString& param, const QString& value);

    /* Файлы на карте. Скачивания полного файла нет намеренно: оно тянуло бы
       десятки мегабайт по тому же Wi-Fi, по которому идёт поток. */
    void listFiles();
    /* Качество: "Thumbnail" — крошечная картинка для списка файлов;
       "MidThumb" — около 228 КБ, для предпросмотра после снимка (столько же
       использует iOS, см. Commands.swift). "Original" НЕ БРАТЬ никогда: это
       десятки мегабайт по тому же Wi-Fi, по которому идёт поток. */
    void fetchThumbnail(const QString& path, const QString& quality = "Thumbnail",
                        bool reportProgress = false);
    void deleteFile(const QString& path);

    /* Отключение — последовательность, а не разрыв: сначала остановить запись,
       если идёт, затем RCStopRemoteCtl, и только по его подтверждению считать
       слот освобождённым. */
    void stopSession(bool recording);
    void reset();               // всё забыть и вернуться в исходное

    /* Отпустить слот ПЕРЕД выходом, синхронно. Иначе камера остаётся с занятым
       слотом и клиентом, которого больше нет: следующий запуск приложения не
       может ни подключиться, ни даже узнать состояние — её HTTP молчит целиком.
       Наблюдалось после перезапуска службы.

       recording: тем же порядком, что и в stopSession(), сначала закрыть файл
       записи, и только потом освобождать слот. Иначе последний клип остаётся
       нефинализированным, если прибор выключили во время съёмки. */
    void releaseSessionBlocking(bool recording = false);

    ConnState state() const { return m_state; }
    void setState(ConnState st);
    void setAutoConnect(bool on) { m_autoConnect = on; }

    /* Кадры — настоящий признак живого сеанса. Опрос состояния по HTTP на
       рваном канале может молчать, пока поток идёт: объявлять потерю в этот
       момент нельзя, иначе мы сами рвём работающее соединение. */
    void noteFrameReceived() { m_lastFrame.restart(); }

    bool sessionActive() const { return m_sessionActive; }
    int batteryPercent() const { return m_battery; }

signals:
    void stateChanged(ConnState st);
    void sessionStarted();
    void sessionFailed(const QString& reason);
    /* Сеанс закрыт по нашей команде: слот камеры отпущен (или попытка сделана).
       По нему MonitorWindow отпускает сеть камеры, не полагаясь на таймер. */
    void sessionClosed();
    void batteryChanged(int percent);
    void shotsLeftChanged(int shots);   // SurplusPhotoCnts: сколько кадров ещё влезет на карту
    void commandDone(const QString& command, bool ok, const QString& body);
    void fileListReady(const QStringList& paths);
    void thumbnailReady(const QString& path, const QImage& image);
    /* Ход загрузки предпросмотра. Кадр в 228 КБ по загруженному каналу идёт
       заметное время, и пустой экран в этот момент читается как «не сработало». */
    void previewProgress(qint64 received, qint64 total);
    void fileDeleted(const QString& path, bool ok);

private:
    /* Запрос с произвольным телом. Отдаёт reply НЕ сразу, а когда до него дойдёт
       очередь, — поэтому через обработчик, а не возвращаемым значением. */
    void rawGet(const QString& json, std::function<void(QNetworkReply*)> onFinished,
                int timeoutMs = 15000,
                std::function<void(QNetworkReply*)> onCreated = {});

    /*
     * ОЧЕРЕДЬ HTTP: к камере идёт СТРОГО ОДИН запрос за раз.
     *
     * Камера обслуживает одного клиента и параллельных запросов не выносит —
     * отвечает тем же {"code":1515,"RC only one"}. В приложении для iOS это
     * закрыто общей цепочкой (HTTPClient.swift, chainTail) с записанным
     * симптомом: «файловый браузер не открывается с первого раза, открывается
     * со второго» — список файлов столкнулся с опросом состояния, а повтор
     * попал в промежуток между опросами.
     *
     * У нас источников запросов не меньше: опрос состояния раз в пять секунд,
     * список файлов, миниатюры, запись настроек, команды записи. Qt по
     * умолчанию держит к хосту до шести соединений, то есть наложение не
     * гипотетическое, а обычное дело.
     */
    void enqueueHttp(std::function<void()> start);
    void pumpHttp();
    void httpFinished();

    QQueue<std::function<void()>> m_httpQueue;
    bool m_httpBusy = false;

    /*
     * ПОКОЛЕНИЕ СЕАНСА. Ответы приходят асинхронно, и между отправкой команды и
     * её ответом оператор успевает нажать «отключиться» или «сброс». Ответ
     * старого сеанса, пришедший после этого, не должен ничего решать: иначе
     * прибор «подключается сам, хотя я нажал сброс» — классическая гонка,
     * которую невозможно поймать в поле.
     *
     * В iOS то же самое сделано проверками состояния перед каждым терминальным
     * присваиванием (CameraSession.swift). Счётчик надёжнее: состояние может
     * успеть вернуться к прежнему значению, а поколение — нет.
     */
    int m_sessionEpoch = 0;
    /* Потолок очереди. Если камера замолчала, задачи копились бы без предела:
       опрос состояния добавляет по одной каждые пять секунд, миниатюры — пачкой.
       Лишнее отбрасываем СТАРОЕ: свежий запрос всегда нужнее устаревшего. */
    static const int MAX_HTTP_QUEUE = 16;
    void send(const QString& command,
              std::function<void(bool ok, const QString& body)> done = nullptr);
    void pollStatus();
    bool onCameraNetwork() const;
    /* Единственное место, где меняется заряд камеры. Раньше присваивания были
       разбросаны, и при сбросе/потере сессии m_battery обнулялся молча — без
       batteryChanged(-1). Иконка на экране оставалась со старым процентом. */
    void setBattery(int percent);

    QNetworkAccessManager m_net;
    QTimer m_statusTimer;
    QTimer m_retryTimer;
    bool m_sessionActive = false;
    /* ТОЛЬКО РУЧНОЕ ПОДКЛЮЧЕНИЕ. Автоматические попытки убраны намеренно: они
       лезли в эфир и занимали камеру ровно тогда, когда оператор сам пытался
       подключиться, а сеанс камеры однопользовательский. Включается по явному
       действию оператора («Connect direct»), чтобы после разрыва прибор всё же
       возвращался в строй сам. */
    bool m_autoConnect = false;
    ConnState m_state = ConnState::Disconnected;
    int m_battery = -1;
    int m_statusFailures = 0;
    bool m_everConnected = false;
    /* Запуск сеанса идёт в три HTTP-запроса и занимает секунды. Всё это время
       нельзя начинать второй: наш запуск НАЧИНАЕТСЯ с RCStopRemoteCtl, и второй
       заход останавливает поток, который только что запустил первый. Именно так
       и выглядел обвал до одного кадра в секунду. */
    bool m_startInFlight = false;
    QElapsedTimer m_lastFrame;
};
