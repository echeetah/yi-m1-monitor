# Отчёт по задаче 12: Приёмник живого потока на C++

## 1. Класс приёмника (C++)

Ниже приведена реализация приёмника видеопотока, которая выполняет приём UDP-датаграмм, пересборку кадров с окном в 2 кадра (для устойчивости к перестановкам) и управление обратным давлением (backpressure).

### `StreamReceiver.h`
```cpp
#pragma once

#include <QThread>
#include <QImage>
#include <QHash>
#include <QString>
#include <QByteArray>
#include <atomic>
#include <vector>
#include <memory>

class StreamReceiver : public QThread {
    Q_OBJECT
public:
    explicit StreamReceiver(QObject *parent = nullptr);
    ~StreamReceiver() override;

    void stop();

    // Потребитель обязан вызывать этот метод после того, как он забрал и обработал кадр,
    // чтобы снять блокировку (обратное давление) для следующего кадра.
    void releaseFrame();

signals:
    // Сигнал передаёт готовый JPEG и разобранные метаданные
    void frameReady(const QByteArray &jpegData, const QHash<QString, QString> &metadata);

protected:
    void run() override;

private:
    std::atomic<bool> m_running;
    std::atomic<bool> m_framePending;

    struct IncompleteFrame {
        uint32_t frameIdx = 0;
        uint32_t expectedPieces = 0;
        uint32_t receivedCount = 0;
        std::vector<QByteArray> pieces;
    };

    QHash<QString, QString> parseMetadata(const QByteArray &metaBytes);
    void processCompletedFrame(const IncompleteFrame &frame);
};
```

### `StreamReceiver.cpp`
```cpp
#include "StreamReceiver.h"
#include <QUdpSocket>
#include <QDataStream>
#include <QtEndian>
#include <QDebug>
#include <sys/socket.h>

StreamReceiver::StreamReceiver(QObject *parent)
    : QThread(parent), m_running(false), m_framePending(false) {
}

StreamReceiver::~StreamReceiver() {
    stop();
    wait();
}

void StreamReceiver::stop() {
    m_running = false;
}

void StreamReceiver::releaseFrame() {
    m_framePending = false;
}

QHash<QString, QString> StreamReceiver::parseMetadata(const QByteArray &metaBytes) {
    QHash<QString, QString> metadata;
    // Парсинг метаданных как текста (разделитель строк - \n, пары ключ-значение).
    // Формат YI M1 использует текстовые пары
    QString metaString = QString::fromUtf8(metaBytes).trimmed();
    QStringList lines = metaString.split('\n', Qt::SkipEmptyParts);
    for (const QString &line : lines) {
        int eqIdx = line.indexOf('=');
        if (eqIdx > 0) {
            QString key = line.left(eqIdx).trimmed();
            QString value = line.mid(eqIdx + 1).trimmed();
            metadata.insert(key, value);
        } else {
            int colonIdx = line.indexOf(':');
            if (colonIdx > 0) {
                QString key = line.left(colonIdx).trimmed();
                QString value = line.mid(colonIdx + 1).trimmed();
                metadata.insert(key, value);
            }
        }
    }
    return metadata;
}

void StreamReceiver::processCompletedFrame(const IncompleteFrame &frame) {
    // Если потребитель не успел обработать предыдущий кадр — новый ОТБРАСЫВАЕТСЯ.
    // Обратное давление (backpressure).
    if (m_framePending.load()) {
        qDebug() << "Frame dropped due to backpressure";
        return;
    }

    QByteArray fullPayload;
    for (const auto &piece : frame.pieces) {
        fullPayload.append(piece);
    }

    if (fullPayload.size() > 2048) {
        QByteArray metaBytes = fullPayload.left(2048);
        QByteArray jpegData = fullPayload.mid(2048);
        QHash<QString, QString> metadata = parseMetadata(metaBytes);

        m_framePending = true;
        emit frameReady(jpegData, metadata);
    }
}

void StreamReceiver::run() {
    m_running = true;

    QUdpSocket socket;
    if (!socket.bind(QHostAddress::Any, 54321, QUdpSocket::ShareAddress)) {
        qWarning() << "Failed to bind UDP port 54321";
        return;
    }

    // Устанавливаем размер буфера (см. обоснование)
    int rcvbuf = 256 * 1024;
    socket.setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, rcvbuf);

    std::vector<IncompleteFrame> pending;
    
    char buffer[65536];

    while (m_running) {
        // Блокирующее ожидание пакета. Избегаем лишних переключений контекста.
        if (!socket.waitForReadyRead(100)) {
            continue;
        }

        while (socket.hasPendingDatagrams()) {
            qint64 size = socket.pendingDatagramSize();
            if (size < 12 || size > sizeof(buffer)) {
                socket.receiveDatagram(); // просто считываем и игнорируем
                continue;
            }

            QNetworkDatagram datagram = socket.receiveDatagram(sizeof(buffer));
            QByteArray data = datagram.data();
            if (data.size() < 12) continue;

            const uchar* ptr = reinterpret_cast<const uchar*>(data.constData());
            uint32_t frameIdx = qFromBigEndian<uint32_t>(ptr);
            uint32_t totalPieces = qFromBigEndian<uint32_t>(ptr + 4);
            uint32_t pieceIdx = qFromBigEndian<uint32_t>(ptr + 8);
            
            QByteArray payload = data.mid(12);

            // Поиск кадра в списке ожидающих
            auto it = std::find_if(pending.begin(), pending.end(), [frameIdx](const IncompleteFrame &f) {
                return f.frameIdx == frameIdx;
            });

            if (it == pending.end()) {
                // Если пришёл слишком старый кадр, игнорируем
                bool isOld = false;
                for (const auto &f : pending) {
                    if (frameIdx < f.frameIdx) isOld = true;
                }
                if (isOld) continue;

                // Добавляем новый кадр
                IncompleteFrame newFrame;
                newFrame.frameIdx = frameIdx;
                newFrame.expectedPieces = totalPieces;
                newFrame.pieces.resize(totalPieces);
                pending.push_back(newFrame);

                // Поддерживаем окно в 2 кадра
                if (pending.size() > 2) {
                    pending.erase(pending.begin()); // вытесняем самый старый незавершенный кадр
                }
                
                it = std::prev(pending.end());
            }

            // Заполняем кусок
            if (pieceIdx < it->expectedPieces && it->pieces[pieceIdx].isEmpty()) {
                it->pieces[pieceIdx] = payload;
                it->receivedCount++;

                // Если кадр собран полностью
                if (it->receivedCount == it->expectedPieces) {
                    processCompletedFrame(*it);
                    pending.erase(it);
                }
            }
        }
    }
}
```

## 2. Обоснование выбора работы с потоками

**Рекомендация:** Выделенный поток `QThread` с блокирующим чтением через `waitForReadyRead()` (или нативный `recvfrom`), **а не** `QSocketNotifier` в главном потоке.

**Обоснование:**
Аппарат имеет **всего одно ядро**, а камера шлёт ~1260 пакетов в секунду (каждые ~800 мкс). 
Если использовать `QSocketNotifier` или сигналы `readyRead` `QUdpSocket` в главном потоке, каждый пакет будет вызывать срабатывание Qt Event Loop (генерация события, его постановка в очередь, диспетчеризация). Это приведёт к колоссальному оверхеду (context switching и обработка очереди событий Qt 1260 раз в секунду).
Использование отдельного потока с `waitForReadyRead` (внутри которого ядро ОС блокирует поток до прихода данных) позволяет:
1. Минимизировать накладные расходы на Event Loop. Цикл `while(socket.hasPendingDatagrams())` выгребает данные максимально эффективно.
2. Пробуждать главный поток сигналом `frameReady` **только** тогда, когда кадр собран целиком (30 раз в секунду), а не 1260 раз.
Декодирование JPEG должно происходить уже на стороне потребителя (в главном или пуле потоков), но приемник при этом свою работу делает с абсолютным минимумом процессорного времени.

## 3. Размер приёмного буфера (SO_RCVBUF)

**Выбранный размер:** `256 KB` (`262144` байт)

**Расчёт:**
- Битрейт потока: ~1.7 МБ/с.
- Наихудшая пауза, когда поток-приёмник может быть вытеснен потоком декодирования (ядро-то одно): 30 мс (время одного кадра).
- За 30 мс паузы по сети набежит данных: `1.7 * 1024 * 1024 * 0.030 сек ≈ 53 477 байт`.
Дефолтные значения `SO_RCVBUF` в Linux часто составляют от 128 KB до 212 KB. 
Чтобы гарантировать отсутствие потерь UDP-пакетов при вытеснении потока на 30+ мс, нам нужно просить ядро выделить не менее 64 KB, но для надежности выбирается `256 KB`. Запрашивать мегабайты не имеет смысла (память ограничена 2 ГБ, а задержек больше 30 мс быть не должно из-за отбрасывания кадров).

## 4. Программа-заглушка (Python)

Скрипт для тестирования без реальной камеры. Отправляет кадры, имитируя 2048 байт метаданных и фиктивный JPEG (используется случайный мусор). **Важно:** пакеты намеренно переставляются перед отправкой (эмуляция поведения Wi-Fi), чтобы проверить правильность сборки окна кадров.

### `dummy_camera.py`
```python
import socket
import struct
import time
import random

UDP_IP = "127.0.0.1"
UDP_PORT = 54321
FPS = 30
PACKETS_PER_FRAME = 42 # ~1.7 MB/s -> 1.7*1024*1024 / 30 / 1400 ~= 42
PAYLOAD_SIZE = 1400

sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
print(f"Streaming dummy packets to {UDP_IP}:{UDP_PORT} at {FPS} fps...")

frame_idx = 0
while True:
    start_time = time.time()
    
    packets = []
    # 2048 byte metadata
    meta = b"Resolution=800x600\nFPS=30\n"
    meta += b" " * (2048 - len(meta))
    
    # Fake JPEG data
    fake_jpeg = bytes([random.randint(0, 255) for _ in range(PACKETS_PER_FRAME * PAYLOAD_SIZE - 2048)])
    frame_data = meta + fake_jpeg
    
    # Split into chunks
    for piece_idx in range(PACKETS_PER_FRAME):
        chunk_data = frame_data[piece_idx*PAYLOAD_SIZE : (piece_idx+1)*PAYLOAD_SIZE]
        # header: frame (4), total pieces (4), piece idx (4)
        header = struct.pack(">III", frame_idx, PACKETS_PER_FRAME, piece_idx)
        packets.append(header + chunk_data)
        
    # SHUFFLE PACKETS to simulate Wi-Fi reordering
    random.shuffle(packets)
    
    for packet in packets:
        sock.sendto(packet, (UDP_IP, UDP_PORT))
        # Small sleep so we don't overflow localhost buffers instantly
        time.sleep(0.0005)
        
    frame_idx += 1
    
    elapsed = time.time() - start_time
    sleep_time = max(0.0, (1.0 / FPS) - elapsed)
    time.sleep(sleep_time)
```

## 5. Команды сборки в Alpine (chroot Raspberry Pi 5)

Поскольку используется Alpine 3.21 с musl и Qt 6.8.2, сборка будет осуществляться через CMake.
```bash
# Установка необходимых пакетов для сборки (внутри chroot)
apk update
apk add build-base cmake qt6-qtbase-dev qt6-qtbase qt6-qtdeclarative-dev linux-headers

# Сборка проекта
mkdir build && cd build
cmake -DCMAKE_BUILD_TYPE=Release ..
make -j4
```
Если класс добавляется в существующий проект на CMake, достаточно убедиться, что включен модуль `Qt6::Network` в `CMakeLists.txt`:
```cmake
find_package(Qt6 COMPONENTS Core Network Gui REQUIRED)
target_link_libraries(myapp PRIVATE Qt6::Core Qt6::Network Qt6::Gui)
```

## 6. Достоверность

- **Обратное давление (backpressure)** реализовано посредством `std::atomic<bool> m_framePending`, который защищает потребителя от бесконечной очереди и падения производительности. Кадр не эмитится, пока потребитель не вызовет `releaseFrame()`.
- **Пересборка кадров** учитывает потери и переупорядочивание. Использование контейнера `pending` с окном в 2 кадра (вытеснение по `.erase(pending.begin())`) позволяет успешно закрывать старые кадры, даже если часть их пакетов пришла позже пакетов следующего кадра.
- **Однопоточность и процессорный бюджет** учтены выбором `waitForReadyRead` в отдельном QThread. Блокирующий сокет на системном уровне не потребляет CPU.
- **Формат и смещение метаданных** (2048 байт) строго перенесены из эталона (big-endian заголовки извлечены через `qFromBigEndian`).
