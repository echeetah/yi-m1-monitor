#include "Splash.h"
#include <QFile>
#include <QFont>
#include <QImage>
#include <QPainter>

/*
 * Заставка на время загрузки системы, ПРЯМО В ФРЕЙМБУФЕР.
 *
 * Зачем отдельно от приложения. От включения до появления интерфейса проходит
 * около полуминуты: загрузчик, ядро, OpenRC со своими службами. Всё это время
 * оператор смотрел то на логотип Lenovo, то на бегущие строки запуска — то
 * есть на внутренности, к которым его не звали. Приложение показать это не
 * может: оно само и есть последнее, что стартует.
 *
 * Поэтому рисуем один кадр в /dev/fb0 из самого раннего места, до которого
 * дотягиваемся, и он висит, пока Qt не заберёт экран себе.
 *
 * Почему не картинка на диске: шрифт в системе уже есть, а PNG пришлось бы чем-
 * то распаковывать. Рисуем тем же QPainter, которым рисуется весь интерфейс.
 *
 * Панель физически 720x1280 (портрет), прибор держат горизонтально — поэтому
 * рисуем в 1280x720 и поворачиваем при выводе, ровно как в MonitorWindow.
 */
/* Собирает готовый кусок памяти под фреймбуфер: повёрнутый кадр с учётом шага
   строки. Общий для записи в /dev/fb0 и в файл для initramfs. */
static QByteArray renderSplashBytes(const QString& note) {
    static const int PW = 720, PH = 1280;       // физические размеры панели
    static const int LW = 1280, LH = 720;       // логическая раскладка

    QImage canvas(LW, LH, QImage::Format_RGB32);
    canvas.fill(QColor(0x0c, 0x0c, 0x0e));
    {
        QPainter p(&canvas);
        p.setRenderHint(QPainter::Antialiasing, true);

        QFont f = p.font();
        f.setPixelSize(46);
        f.setBold(true);
        p.setFont(f);
        p.setPen(QColor(0xf0, 0xf0, 0xf2));
        p.drawText(QRect(0, LH / 2 - 90, LW, 60), Qt::AlignCenter, "YI M1 MONITOR");

        f.setPixelSize(18);
        f.setBold(false);
        p.setFont(f);
        p.setPen(QColor(0x9a, 0x9e, 0xa6));
        p.drawText(QRect(0, LH / 2 - 26, LW, 26), Qt::AlignCenter, "FIELD MONITOR");

        if (!note.isEmpty()) {
            p.setPen(QColor(0xff, 0x6a, 0x1a));
            p.drawText(QRect(0, LH / 2 + 30, LW, 26), Qt::AlignCenter, note.toUpper());
        }
    }

    // Поворот на 90°: строка физической панели — это столбец логической картинки.
    QImage rotated = canvas.transformed(QTransform().rotate(90));
    if (rotated.width() != PW || rotated.height() != PH)
        rotated = rotated.scaled(PW, PH);

    /* ШАГ СТРОКИ БЕРЁМ У САМОГО ФРЕЙМБУФЕРА, а не считаем как ширина×4.
       У этой панели он 2944 байта при 720 точках, то есть на 64 байта длиннее
       видимой части — выравнивание. Плотная запись съезжала на эти 64 байта с
       каждой строкой, и картинка расползалась наклонными полосами: ровно то,
       что было видно на экране. */
    int stride = PW * 4;
    QFile strideFile("/sys/class/graphics/fb0/stride");
    if (strideFile.open(QIODevice::ReadOnly)) {
        const int v = QString::fromLatin1(strideFile.readAll()).trimmed().toInt();
        if (v >= PW * 4)
            stride = v;
        strideFile.close();
    }

    QByteArray out;
    out.resize(stride * PH);
    out.fill('\0');
    for (int y = 0; y < PH; ++y) {
        memcpy(out.data() + y * stride, rotated.constScanLine(y), PW * 4);
    }
    return out;
}

bool drawSplashToFramebuffer(const QString& note) {
    QFile fb("/dev/fb0");
    if (!fb.open(QIODevice::WriteOnly))
        return false;
    const QByteArray out = renderSplashBytes(note);
    const qint64 written = fb.write(out);
    fb.close();
    return written == out.size();
}

bool writeSplashRaw(const QString& path, const QString& note) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const QByteArray out = renderSplashBytes(note);
    const qint64 written = f.write(out);
    f.close();
    return written == out.size();
}
