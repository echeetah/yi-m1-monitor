/* Рисует интерфейс монитора в PNG для набора заданных состояний — БЕЗ прибора
   и камеры. Использует настоящий Ui.cpp, поэтому картинки — это то, что
   нарисует приложение, а не макет рядом с ним.

   Что НЕ воспроизводится: кадр камеры (его рисует GL; здесь вместо него
   подложка), затемнение вне рамки, пикинг и зебра (шейдеры). Остальное — как на
   приборе.

   Сборка и запуск — см. tools/ui_render/README.md. */
#include <QGuiApplication>
#include <QFontDatabase>
#include <QImage>
#include <QPainter>
#include <QLinearGradient>
#include <QDir>
#include "Ui.h"
#include "Settings.h"
#include "Detents.h"

static QImage backdrop(bool bright) {
    /* Подложка вместо кадра 4:3. Яркая — для проверки читаемости на светлой
       сцене (небо, асфальт): именно на ней оформление, нарисованное тонкими
       линиями, теряется. */
    QImage img(800, 600, QImage::Format_RGB32);
    QPainter p(&img);
    QLinearGradient g(0, 0, 0, 600);
    if (bright) {
        g.setColorAt(0.0, QColor(0xb8, 0xd4, 0xee));
        g.setColorAt(0.55, QColor(0xe9, 0xee, 0xf2));
        g.setColorAt(0.56, QColor(0x8a, 0x86, 0x7e));
        g.setColorAt(1.0, QColor(0x5d, 0x5a, 0x55));
    } else {
        g.setColorAt(0.0, QColor(0x1c, 0x24, 0x30));
        g.setColorAt(0.6, QColor(0x2a, 0x2e, 0x36));
        g.setColorAt(1.0, QColor(0x10, 0x10, 0x12));
    }
    p.fillRect(img.rect(), g);
    p.setPen(Qt::NoPen);
    p.setBrush(bright ? QColor(0x40, 0x48, 0x50) : QColor(0x60, 0x64, 0x6c));
    p.drawRect(300, 250, 90, 160);
    p.drawRect(420, 300, 140, 110);
    return img;
}

static QImage thumb(int i) {
    QImage t(160, 120, QImage::Format_RGB32);
    QPainter p(&t);
    p.fillRect(t.rect(), QColor::fromHsv((i * 47) % 360, 60, 90 + (i * 13) % 80));
    p.setPen(QColor(255, 255, 255, 120));
    p.drawLine(0, 120, 160, 0);
    return t;
}

struct Scene {
    QString name;
    UiState s;
    bool bright = false;
    bool showFrame = false;    // рисовать подложку-кадр под оформлением
};

static void sheetValues(UiState& s, const QString& title, const QStringList& vals,
                        int page, const QString& current) {
    s.sheet = UiSheet::Settings;
    s.sheetLayout = SheetLayout::Grid;
    s.sheetBack = true;
    s.sheetTitle = title;
    s.sheetNote = "tap a value";
    const int per = 24;
    s.sheetPages = qMax(1, (vals.size() + per - 1) / per);
    s.sheetPage = page;
    for (int i = page * per; i < vals.size() && i < (page + 1) * per; ++i)
        s.sheetRows.push_back({vals[i], "", true, vals[i] == current});
}

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    const QString outDir = argc > 1 ? QString::fromUtf8(argv[1]) : "out";
    const QString fontDir = argc > 2 ? QString::fromUtf8(argv[2]) : "";
    if (!fontDir.isEmpty()) {
        QFontDatabase::addApplicationFont(fontDir + "/JetBrainsMono-Regular.ttf");
        QFontDatabase::addApplicationFont(fontDir + "/JetBrainsMono-Bold.ttf");
        qApp->setFont(QFont("JetBrains Mono"));
    }
    QDir().mkpath(outDir);

    UiState base;
    base.monitorBattery = 87;
    base.monitorBatteryTrusted = true;
    base.wifi = RadioState::Linked;
    base.bluetooth = RadioState::Enabled;

    QVector<int> calm, lossyTrace;
    for (int i = 0; i < 40; ++i) {
        calm.push_back(46 + (i * 7) % 30);
        lossyTrace.push_back((i == 8 || i == 19 || i == 27 || i == 33) ? 120 + (i * 13) % 80 : 46 + (i * 7) % 30);
    }

    UiState live = base;
    live.connected = true;
    live.statusText = "disconnect";
    live.link = LinkState::On;
    live.fps = 30;
    live.decodeMs = 12.0;
    live.batteryPercent = 74;
    live.quickIso = "400";
    live.quickShutter = "1/250s";
    live.quickWb = "Sunny";
    live.videoFormat = "FHD_30";
    live.imageAspect = "4:3";
    live.gapTrace = calm;
    live.shotsLeft = 1821;

    QVector<Scene> scenes;
    auto add = [&](const QString& n, const UiState& s, bool bright, bool frame) {
        scenes.push_back({n, s, bright, frame});
    };

    // 1. Без камеры — должен совпасть со снимком прибора.
    UiState idle = base;
    idle.statusText = "connect";
    idle.link = LinkState::Failed;
    idle.wifi = RadioState::Off;
    idle.bluetooth = RadioState::Off;
    add("01_idle_no_camera", idle, false, false);

    UiState conn = base;
    conn.statusText = "pairing";
    conn.link = LinkState::Busy;
    conn.connectProgress = 0.42;
    conn.connectNote = "pairing - press Agree on the camera";
    add("02_pairing", conn, false, false);

    UiState incand = live;
    incand.quickWb = "Incandescent";
    incand.quickShutter = "1/4000s";
    add("26_quick_long_values", incand, true, true);

    UiState photo = live;
    photo.peaking = true;
    photo.thirds = true;
    photo.crop = false;
    add("03_photo_live_dark", photo, false, true);
    add("04_photo_live_bright", photo, true, true);

    UiState video = live;
    video.videoMode = true;
    video.crop = true;
    add("05_video_live_bright", video, true, true);

    UiState rec = video;
    rec.recording = true;
    rec.recordingSeconds = 754;
    rec.recordingClip = 2;
    add("06_recording_dark", rec, false, true);
    add("07_recording_bright", rec, true, true);

    UiState weak = rec;
    weak.linkUnstable = true;
    weak.gapTrace = lossyTrace;
    weak.lostNetwork = 14;
    weak.lostLocal = 2;
    weak.fps = 17;
    add("08_recording_weak_link", weak, false, true);

    UiState lossyLive = live;
    lossyLive.linkUnstable = true;
    lossyLive.gapTrace = lossyTrace;
    lossyLive.lostNetwork = 14;
    lossyLive.lostLocal = 2;
    lossyLive.fps = 17;
    add("08b_lossy_live_dark", lossyLive, false, true);
    // Для замера по пикселям: без кадра под строкой, всё включено сразу.
    UiState measure = lossyLive;
    measure.batteryPercent = 75;
    measure.monitorBattery = 87;
    add("99_measure_topbar", measure, false, false);

    UiState warn = video;
    warn.warning = "recording did not resume - check the camera";
    add("09_warning", warn, false, true);

    UiState warn2 = video;
    warn2.warning = "recording did not resume - check the camera now please";
    add("09b_warning_long", warn2, false, true);

    UiState lowbat = rec;
    lowbat.batteryPercent = 9;
    lowbat.monitorBattery = 8;
    add("10_low_batteries", lowbat, false, true);

    UiState empty = live;
    empty.batteryPercent = 0;
    empty.monitorBattery = 0;
    add("10b_batteries_empty", empty, false, true);
    UiState nocam = live;
    nocam.batteryPercent = -1;
    add("10c_camera_battery_unknown", nocam, false, true);

    UiState cs = idle;
    cs.sheet = UiSheet::Connection;
    cs.sheetTitle = "Connection - disconnected";
    cs.sheetNote = "The camera forgets its Wi-Fi password every time it is switched off, "
                   "so pairing is needed after each power-on.";
    cs.sheetRows = {{"Connect (Bluetooth pairing)", "", true, false},
                    {"Connect direct (already on camera Wi-Fi)", "", true, false},
                    {"Disconnect", "", false, false},
                    {"Reset connection", "", true, false},
                    {"Wi-Fi", "-", false, false}};
    add("11_connection_sheet", cs, false, false);

    UiState ss = live;
    ss.sheet = UiSheet::Settings;
    ss.sheetTitle = "Photo settings";
    ss.sheetNote = "Values come from the live stream header.";
    const QStringList vals = {"ON", "M", "2.8", "1/250s", "0.0", "400", "Sunny",
                              "Standard", "Multi", "S-AF", "20", "4:3", "JPG-L", "Single"};
    ss.sheetRows.push_back({"Auto-restart clip", "OFF", true, false});
    {
        int i = 1;
        for (const QString& f : Settings::photoOrder()) {
            const Settings::Item* it = Settings::find(f);
            if (!it) continue;
            ss.sheetRows.push_back({QString::fromUtf8(it->label), vals.value(i++ % vals.size()),
                                    true, false});
        }
    }
    add("12_settings_list_photo", ss, false, true);

    UiState wb = live;
    sheetValues(wb, "WB", Settings::find("WB")->values, 0, "Sunny");
    add("13_value_grid_wb_p1", wb, false, true);
    UiState wb2 = live;
    sheetValues(wb2, "WB", Settings::find("WB")->values, 1, "5600");
    add("14_value_grid_wb_p2", wb2, false, true);
    UiState sh = live;
    sheetValues(sh, "Shutter", Settings::find("ShutterSpeed")->values, 1, "1/250s");
    add("15_value_grid_shutter_p2", sh, false, true);

    UiState fs = live;
    fs.sheet = UiSheet::Files;
    fs.sheetLayout = SheetLayout::Grid;
    fs.sheetTitle = "Card - 118 files";
    fs.sheetNote = "tap a file to delete it";
    fs.sheetPages = 5;
    fs.sheetPage = 0;
    for (int i = 0; i < 24; ++i) {
        SheetRow r;
        r.label = QString("YDXJ%1.JPG").arg(4000 + i);
        r.thumb = thumb(i);
        fs.sheetRows.push_back(r);
    }
    add("16_files_grid", fs, false, true);

    UiState del = live;
    del.sheet = UiSheet::Files;
    del.sheetTitle = "Delete?";
    del.sheetNote = "YDXJ4003.JPG";
    del.sheetRows = {{"Delete from card", "", true, true}, {"Keep it", "", true, false}};
    add("17_delete_confirm", del, false, true);

    UiState rev = live;
    rev.review = thumb(5).scaled(800, 600);
    add("18_photo_review", rev, true, true);

    UiState fv = live;
    fv.sheet = UiSheet::Files;
    fv.view.active = true;
    fv.view.name = "YDXJ4003.JPG";
    fv.view.index = 3;
    fv.view.count = 118;
    fv.view.image = thumb(5).scaled(800, 600);
    add("27_file_view", fv, false, true);
    UiState fvLoad = fv;
    fvLoad.view.image = QImage();
    fvLoad.view.loading = true;
    fvLoad.view.progress = 0.4;
    add("28_file_view_loading", fvLoad, false, true);
    UiState fvVid = fv;
    fvVid.view.image = QImage();
    fvVid.view.isVideo = true;
    fvVid.view.name = "YDXJ4010.MP4";
    fvVid.view.index = 0;
    add("29_file_view_video", fvVid, false, true);

    UiState off = live;
    off.poweringOff = true;
    add("19_powering_off", off, false, false);
    UiState restart = off;
    restart.restarting = true;
    add("25_restarting", restart, false, false);

    auto ruler = [&](const QString& name, const QString& field, const QString& current) {
        UiState u = live;
        const Settings::Item* it = Settings::find(field);
        u.sheet = UiSheet::Settings;
        u.ruler.active = true;
        u.ruler.title = QString::fromUtf8(it->label);
        u.ruler.values = it->values;
        u.ruler.detents = Detents::indices(field, it->values);
        u.ruler.index = qMax(0, it->values.indexOf(current));
        add(name, u, false, true);
    };
    ruler("20_ruler_shutter", "ShutterSpeed", "1/250s");
    ruler("21_ruler_wb_kelvin", "WB", "5600");
    ruler("22_ruler_wb_preset", "WB", "Sunny");
    ruler("23_ruler_iso", "ISOSetting", "400");
    ruler("24_ruler_shutter_first", "ShutterSpeed", "TIME");

    Ui ui;
    for (const Scene& sc : scenes) {
        QImage img(int(Ui::W), int(Ui::H), QImage::Format_RGB32);
        img.fill(QColor(0x0f, 0x0f, 0x12));   // фон окна на приборе (снимок 25.10.2026)
        QPainter p(&img);
        if (sc.showFrame) {
            const QRectF r = ui.videoRect(800, 600);
            p.drawImage(r, backdrop(sc.bright));
        }
        ui.paint(p, sc.s);
        p.end();
        img.save(outDir + "/" + sc.name + ".png");
    }
    return 0;
}
