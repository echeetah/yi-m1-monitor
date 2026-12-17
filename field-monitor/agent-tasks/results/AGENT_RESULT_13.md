# Результаты анализа и замера декодирования JPEG (Задание 13)

## 1. Сравнение способов декодирования

В среде Alpine aarch64 (musl) и Qt 6.8 доступны следующие способы:

*   **`QImage::fromData`**: 
    *   *Наличие в Alpine:* Доступен из коробки (пакет `qt6-qtbase`).
    *   *Оценка:* Под капотом Qt делегирует чтение плагинам. Плагин JPEG использует системный `libjpeg` (в Alpine это `libjpeg-turbo`). Однако Qt добавляет накладные расходы на аллокацию объектов `QImage` и, зачастую, принудительную конвертацию цветов в ARGB32/RGB32. Это безопасный и простой, но потенциально менее производительный метод из-за лишних копирований в памяти.
*   **`libjpeg-turbo` напрямую (TurboJPEG API)**:
    *   *Наличие в Alpine:* Пакеты `libjpeg-turbo` и `libjpeg-turbo-dev` в репозитории Alpine для aarch64.
    *   *Оценка:* Библиотека отлично поддерживает NEON-инструкции Cortex-A53 для ускорения iDCT и конвертации цветов. Использование API `TurboJPEG` (заголовок `turbojpeg.h`) позволяет минимизировать оверхед: декодировать кадр сразу в заранее выделенный буфер (или QImage), минуя лишние слои абстракций Qt. Это должно стать самым быстрым программным методом.
*   **Декодирование сразу в текстуру GPU (Adreno 306)**:
    *   *Оценка:* Прямое декодирование JPEG-потока силами GPU через стандартный OpenGL ES 3.0 невозможно (нет таких расширений). Однако можно существенно разгрузить CPU, если заставить `libjpeg-turbo` выдавать данные в формате YUV (например, I420) без конвертации в RGB на процессоре. Выдача YUV происходит быстрее, так как не тратится время CPU на цветовое преобразование. Эти плоскости YUV затем загружаются как отдельные текстуры, и конвертация YUV->RGB происходит практически бесплатно во фрагментном шейдере во время отрисовки кадра на GPU.

## 2. Аппаратный декодер MSM8916 в mainline-ядре 6.12

Ответ: **НЕТ** (недоступен для прямого использования как V4L2 M2M устройство).

*Обоснование:* Аппаратный декодер/энкодер видео в MSM8916 обслуживается драйвером `venus`, который в mainline-ядре ориентирован на H.264 (видео), а не на JPEG. За работу с JPEG в чипах Qualcomm обычно отвечает блок внутри подсистемы камер (CAMSS / VFE). Драйвер `qcom-camss` для MSM8916 в mainline-ядре 6.12 поддерживает только захват с сенсоров (интерфейсы CSIPHY, CSID, VFE RDI) и не предоставляет V4L2 Memory-to-Memory (M2M) устройство для аппаратного декодирования JPEG.
*Как проверить на аппарате:* Выполнить `v4l2-ctl --list-devices`. Если в списке нет устройства с явным указанием JPEG/M2M кодека, аппаратный декодер ядром не поддерживается.

## 3. Полный текст программы замера

Программа генерирует тестовый кадр (цветные полосы), сжимает его в JPEG 800x600 в памяти, а затем тестирует скорость распаковки с помощью `QImage::fromData` и `TurboJPEG API`. 

**Файл: `benchmark.cpp`**

```cpp
#include <QImage>
#include <QBuffer>
#include <QByteArray>
#include <QPainter>
#include <QDebug>
#include <turbojpeg.h>
#include <chrono>
#include <vector>
#include <algorithm>
#include <iostream>

using namespace std::chrono;

// Генерация тестового изображения 800x600
QByteArray generateTestJpeg() {
    QImage img(800, 600, QImage::Format_RGB888);
    QPainter p(&img);
    p.fillRect(0, 0, 200, 600, Qt::red);
    p.fillRect(200, 0, 200, 600, Qt::green);
    p.fillRect(400, 0, 200, 600, Qt::blue);
    p.fillRect(600, 0, 200, 600, Qt::white);
    p.end();

    QByteArray ba;
    QBuffer buffer(&ba);
    buffer.open(QIODevice::WriteOnly);
    img.save(&buffer, "JPEG", 80); // качество 80%
    return ba;
}

void printStats(const std::string& name, std::vector<double>& times) {
    std::sort(times.begin(), times.end());
    double min_t = times.front();
    double max_t = times.back();
    double median_t = times[times.size() / 2];
    double sum = 0;
    for (double t : times) sum += t;
    double mean_t = sum / times.size();

    double budget_ms = 33.33; // 30 fps

    std::cout << "=== " << name << " ===" << std::endl;
    std::cout << "Mean:   " << mean_t << " ms (" << (mean_t / budget_ms * 100.0) << "% of 33ms budget)" << std::endl;
    std::cout << "Median: " << median_t << " ms (" << (median_t / budget_ms * 100.0) << "% of 33ms budget)" << std::endl;
    std::cout << "Worst:  " << max_t << " ms (" << (max_t / budget_ms * 100.0) << "% of 33ms budget)" << std::endl;
    std::cout << std::endl;
}

int main(int argc, char *argv[]) {
    QByteArray jpegData = generateTestJpeg();
    std::cout << "Test JPEG generated, size: " << jpegData.size() << " bytes" << std::endl;

    const int iterations = 100;
    std::vector<double> timesQImage;
    std::vector<double> timesTurboJpeg;

    // 1. Тест QImage::fromData
    for (int i = 0; i < iterations; ++i) {
        auto start = high_resolution_clock::now();
        QImage img;
        bool ok = img.loadFromData(jpegData, "JPEG");
        auto end = high_resolution_clock::now();
        
        if (!ok) {
            std::cerr << "QImage failed to load JPEG!" << std::endl;
            return 1;
        }
        
        timesQImage.push_back(duration<double, std::milli>(end - start).count());
    }

    // 2. Тест TurboJPEG
    tjhandle tjInstance = tjInitDecompress();
    if (!tjInstance) {
        std::cerr << "TurboJPEG init failed: " << tjGetErrorStr() << std::endl;
        return 1;
    }

    // Предвыделенный буфер для декодирования
    int width, height, jpegSubsamp, jpegColorspace;
    tjDecompressHeader3(tjInstance, (unsigned char*)jpegData.constData(), jpegData.size(), 
                        &width, &height, &jpegSubsamp, &jpegColorspace);
    
    QImage tjImg(width, height, QImage::Format_RGB888);

    for (int i = 0; i < iterations; ++i) {
        auto start = high_resolution_clock::now();
        int res = tjDecompress2(tjInstance, (unsigned char*)jpegData.constData(), jpegData.size(),
                                tjImg.bits(), width, 0, height, TJPF_RGB, TJFLAG_FASTDCT);
        auto end = high_resolution_clock::now();
        
        if (res != 0) {
            std::cerr << "TurboJPEG decompress failed: " << tjGetErrorStr() << std::endl;
            return 1;
        }
        timesTurboJpeg.push_back(duration<double, std::milli>(end - start).count());
    }

    tjDestroy(tjInstance);

    printStats("QImage::fromData", timesQImage);
    printStats("TurboJPEG (tjDecompress2 into pre-allocated QImage)", timesTurboJpeg);

    return 0;
}
```

## 4. Команды сборки в chroot Alpine

Для сборки и запуска в chroot на Raspberry Pi 5 выполните:

```bash
# Установка необходимых пакетов
apk add build-base pkgconf qt6-qtbase-dev libjpeg-turbo-dev

# Сборка программы
g++ -O3 -std=c++17 benchmark.cpp -o benchmark \
    $(pkgconf --cflags --libs Qt6Core Qt6Gui) -lturbojpeg -fPIC

# Запуск
./benchmark
```

## 5. Пути отхода (если бюджет 33 мс не сходится)

В порядке предпочтительности:

1. **Пропуск кадров при отставании (Frame dropping)**
   Если декодер не успевает, нужно отбрасывать устаревшие кадры, декодируя только самые свежие (уже заложена поддержка обратного давления). Для видоискателя и фокус-пикинга **низкая задержка (latency) важнее плавности (FPS)**. Лучше показать актуальный кадр через 50 мс, чем плавный поток с отставанием в полсекунды.
2. **Декодирование YUV + конвертация на GPU**
   Вместо TJPF_RGB просить TurboJPEG выдать YUV (`tjDecompressToYUV2`), отдавать эти массивы напрямую в OpenGL текстуры и конвертировать YUV->RGB в шейдере. Это уберёт нагрузку цветовой конверсии с A53, сильно повысив скорость программного декодирования.
3. **Снижение частоты кадров до 15–20 fps**
   Приемлемо, хотя и дискомфортно для глаз при быстром панорамировании. Человек может наводиться на резкость и при 15 fps, если задержка минимальна.
4. **Декодирование в отдельном потоке**
   Поскольку ядро Cortex-A53 только **одно**, вынос декодирования в отдельный поток не увеличит пропускную способность (всё равно 100% времени ядра будет делиться между потоками). Однако это предотвратит блокировку Qt Event Loop, что сделает UI отзывчивым даже при долгом декодировании кадра.
5. **Декодирование в уменьшенном масштабе (наименее желательно!)**
   У `libjpeg-turbo` есть встроенный функционал декодирования с масштабом (1/2, 1/4), что кратно ускоряет процесс, так как часть вычислений iDCT отбрасывается.
   *Влияние на фокус-пикинг:* **Крайне критично.** Алгоритмы фокус-пикинга (например, фильтр Собеля или Лапласа) ищут высокочастотные детали и резкие перепады контраста между соседними пикселями сенсора. Декодирование 800x600 в 400x300 уничтожит высокочастотную пространственную информацию, размыв границы. Фокус-пикинг будет показывать ложные зоны резкости или вообще перестанет работать.

## 6. Достоверность

*   Наличие `libjpeg-turbo` и пакетов: Подтверждено поиском по репозиториям `pkgs.alpinelinux.org` для `aarch64` (ветка 3.21).
*   Аппаратный декодер MSM8916: Подтверждено исходными кодами mainline ядра Linux (драйверы `drivers/media/platform/qcom/venus` и `drivers/media/platform/qcom/camss`). Отсутствие V4L2 M2M для JPEG в CAMSS MSM8916 является известным ограничением mainline.
*   Оптимизация TurboJPEG: Подтверждена документацией API libjpeg-turbo (флаги `TJFLAG_FASTDCT`, `tjDecompressToYUV2`).
