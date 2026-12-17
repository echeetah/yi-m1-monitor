#pragma once
#include <QThread>
#include <QUdpSocket>
#include <QElapsedTimer>
#include <QByteArray>
#include <QMutex>
#include <atomic>
#include <cstdint>
#include <vector>

struct IncompleteFrame {
    uint32_t frameIdx = 0;
    uint32_t expectedPieces = 0;
    uint32_t receivedCount = 0;
    uint64_t seq = 0;           // когда слот занят; по нему вытесняем самый старый
    std::vector<QByteArray> pieces;
    bool active = false;

    void reset() {
        active = false;
        receivedCount = 0;
        expectedPieces = 0;
        pieces.clear();
    }
};

class StreamReceiver : public QThread {
    Q_OBJECT
public:
    explicit StreamReceiver(QObject* parent = nullptr);
    ~StreamReceiver() override;

    void stop();
    /* Снимает счётчики и обнуляет их. */
    void takeStats(int& datagrams, int& completed, int& stale, int& evicted, int& missing);

    /* Разбор судьбы датаграмм. Перенесено из приложения для iOS
       (LiveViewReceiver.swift, LiveViewStats) — там эти же три величины были
       заведены ради того же вопроса, и каждая отвечает на свою половину:

         started        — кадров НАЧАТО, то есть первый кусок увиден. Это
                          настоящая частота отдачи камеры: если начато 30, а
                          собрано 7, камера шлёт исправно и теряем мы;
         missing/expected для вытесненных — не хватило немногого из многого
                          значит потерю хвостом (буфер камеры переполнился на
                          всплеске); не хватило большинства значит, что радио
                          отсутствовало целыми отрезками;
         maxGap         — самый долгий разрыв МЕЖДУ ДАТАГРАММАМИ. При тысяче
                          пакетов в секунду он обязан быть около миллисекунды;
                          50-300 мс — прямая улика ухода радио. Разрыв между
                          кадрами такого не показывает: он растёт и когда камера
                          просто снизила частоту. */
    struct IntakeStats {
        int total = 0;          // принято из сокета до всякого разбора
        int rejected = 0;
        int duplicate = 0;
        int started = 0;
        int expectedOfDropped = 0;
        int maxGapMs = 0;
        int gapsOver50ms = 0;
        int lateIdx = 0;        // куски кадров не новее последнего собранного
    };
    IntakeStats takeIntakeStats();

    /* Вызывается окном после того, как кадр отрисован: снимает запрет на приём
       новых кадров. Куски уже начатых кадров принимаются всегда. */
    void releaseFrame();

signals:
    /* Вместе с кадром отдаём и заголовок: в первых 2048 байтах лежит JSON с
       текущими настройками камеры, и по нему выбирается рамка кадрирования. */
    void frameReady(const QByteArray& jpegData, const QByteArray& metadata);
    void bindFailed(const QString& reason);

protected:
    void run() override;

private:
    IncompleteFrame* slotFor(uint32_t frameIdx, uint32_t totalPieces);

    std::atomic<bool> m_running;
    std::atomic<bool> m_framePending;
    std::vector<IncompleteFrame> m_pending;
    uint64_t m_seqCounter;

    /* Пока окно рисует кадр, следующие НЕ отбрасываются, а складываются сюда,
       вытесняя предыдущий. Прежний вариант отказывался начинать новый кадр, и
       при 30 к/с от камеры до экрана доходило 16-20: каждый кадр, пришедший во
       время отрисовки, терялся целиком. Теперь теряются только устаревшие. */
    QMutex m_latestLock;
    QByteArray m_latestJpeg;
    QByteArray m_latestMeta;

    /* Счётчики, чтобы понять, куда деваются кадры: камера шлёт 30 в секунду и
       все пакеты доходят, а на экране 20. */
    std::atomic<int> m_statCompleted{0};   // собрано целиком
    std::atomic<int> m_statStale{0};       // собрано, но вытеснено более свежим
    std::atomic<int> m_statEvicted{0};     // не добралось, слот отняли
    std::atomic<int> m_statDatagrams{0};   // уложено в слоты
    std::atomic<int> m_statMissing{0};
    /* Принято из сокета ВСЕГО, до всякого разбора. Разница с m_statDatagrams —
       это повторы и куски, для которых слот не нашёлся; без неё непонятно,
       теряем мы куски в эфире или отвергаем сами. */
    std::atomic<int> m_statDgTotal{0};
    std::atomic<int> m_statRejected{0};    // слот не дали или кусок не в размер
    std::atomic<int> m_statDuplicate{0};   // этот кусок уже лежит
    std::atomic<int> m_statStarted{0};     // кадров начато (первый кусок увиден)
    std::atomic<int> m_statExpected{0};    // сколько кусков ждали вытесненные
    std::atomic<int> m_statMaxGapMs{0};    // самый долгий разрыв между датаграммами
    std::atomic<int> m_statGapsOver50{0};
    std::atomic<int> m_statLateIdx{0};     // куски кадров не новее собранного

    /* Номер последнего СОБРАННОГО кадра: по нему отсекаются опоздавшие куски,
       чтобы они не заводили слот заново и не вытесняли живые кадры. */
    uint32_t m_lastCompletedIdx = 0;
    bool m_haveCompleted = false;
    QElapsedTimer m_sinceCompleted;     // с последнего собранного кадра
};
