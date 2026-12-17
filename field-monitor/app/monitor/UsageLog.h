#pragma once
#include <QByteArray>
#include <QElapsedTimer>
#include <QMutex>
#include <QString>
#include <QVector>
#include <QWaitCondition>

class QJsonObject;
class QThread;

/*
 * Журнал действий оператора: JSON Lines в /var/log/yi-usage.log.
 *
 * Зачем отдельный класс: запись на eMMC — единственное место, где интерфейс мог
 * бы встать. Поэтому файл трогает отдельный поток, а окно только кладёт готовую
 * строку в очередь под коротким замком. Заполненный диск или зависшая eMMC
 * стоят этого потока, но не кадра.
 *
 * Включается НАЛИЧИЕМ файла /etc/yi-monitor/usage-log. Без него не создаётся ни
 * файл, ни каталог: start() проверяет только существование флага, а содержимое
 * флага не читается вовсе.
 *
 * Общие поля каждой строки: t — миллисекунды QElapsedTimer от старта
 * приложения, wall — локальное время в ISO 8601 (часы прибора могут быть
 * неверными, поэтому оба), ev — тип события. Остальные поля — по типу.
 */
class UsageLog {
public:
    /* Читает флаг и запускает поток записи. Вызывается один раз из main(). */
    static void start();
    /* Дописывает последние строки (панель, плашка, конец сеанса) и
       останавливает поток. Вызывается из main() после разрушения окна. */
    static void stop();

    static void touch(int x, int y, const QString& action, qint64 durMs,
                      const QString& note = QString());
    static void keyEvent(int code, const QString& action, bool screenOff, bool handled);
    /* outcome: 1 — выполнено, 0 — заведомо не выполнено, -1 — исход придёт
       позже отдельным событием (record/setting). При -1 поля ok в строке нет. */
    static void action(const QString& name, int outcome);
    static void setting(const QString& key, const QString& from, const QString& to,
                        bool ok, int touches);
    static void record(const QString& what, const QString& reason = QString());

    /* Панель: открытие, закрытие, счёт касаний с момента открытия. Счёт нужен
       событию setting: ответ камеры приходит, когда панель уже закрыта. */
    static void sheetOpened(const QString& name, const QString& layout, const QString& field);
    /* Сменить вид открытой панели, не закрывая её: список настроек переходит в
       выбор значения, а панель остаётся той же. */
    static void sheetContext(const QString& layout, const QString& field);
    static void sheetClosed();
    static void touchCounted();
    static int sheetTouches();

    /* Состояние и плашка пишутся по ИЗМЕНЕНИЮ, а не по кадру: noteState зовут
       на каждой отрисовке, но строку она даёт только когда что-то поменялось. */
    static void noteState(const char* link, bool recording, bool videoMode, bool screenOn);
    static void noteWarning(const QString& text);

private:
    UsageLog();
    ~UsageLog();
    UsageLog(const UsageLog&) = delete;
    UsageLog& operator=(const UsageLog&) = delete;

    void enqueue(const QString& ev, const QJsonObject& fields);
    void writerLoop();

    static UsageLog* s_instance;

    QElapsedTimer m_clock;
    QThread* m_thread = nullptr;

    /* Очередь GUI-поток → поток записи. Замок держится только на append, без
       единого обращения к файлу. */
    QMutex m_mutex;
    QWaitCondition m_wake;
    QVector<QByteArray> m_queue;
    int m_queuedBytes = 0;
    bool m_stopRequested = false;
    qint64 m_dropped = 0;       // сколько строк не влезло в очередь

    /* Только GUI-поток. */
    bool m_sheetOpen = false;
    QString m_sheetName;
    QString m_sheetLayout;
    QString m_sheetField;
    QElapsedTimer m_sheetClock;
    int m_sheetTouches = 0;

    QString m_warningText;
    QElapsedTimer m_warningClock;

    bool m_stateKnown = false;
    QByteArray m_lastLink;
    bool m_lastRecording = false;
    bool m_lastVideoMode = false;
    bool m_lastScreenOn = true;
};
