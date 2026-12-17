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
