#include <QGuiApplication>
#include <QFontDatabase>
#include <csignal>
#include "MonitorWindow.h"
#include "Splash.h"
#include "UsageLog.h"

/* По SIGTERM (так нас останавливает OpenRC) выходим ЧЕРЕЗ цикл событий, а не
   мгновенно: только так успеет отработать освобождение слота у камеры в
   деструкторе окна. Без этого камера остаётся с занятым слотом, и следующий
   запуск не может к ней подключиться вовсе. */
static void onTerm(int) {
    QCoreApplication::quit();
}

/* JetBrains Mono не входит в систему (в отличие от прежнего DejaVu Sans Mono,
   который был уже поставлен пакетом dejavu-fonts) — поэтому грузим файлы сами,
   приложенным шрифтом (QFontDatabase::addApplicationFont), а не через
   fontconfig: не трогаем системные шрифты, не зависим от того, переживёт ли
   их кэш очередной деплой. Путь — рядом с бинарником на приборе, кладётся
   вручную один раз при первом деплое этой правки (см. HANDOVER.md). Если
   файлов нет — молча остаёмся на предыдущем системном шрифте: лучше
   DejaVu Sans без Mono, чем совсем нечитаемый интерфейс. */
static void loadAppFont() {
    const QString dir = "/usr/local/share/yi-monitor/fonts/";
    const int regular = QFontDatabase::addApplicationFont(dir + "JetBrainsMono-Regular.ttf");
    const int bold = QFontDatabase::addApplicationFont(dir + "JetBrainsMono-Bold.ttf");
    if (regular == -1 || bold == -1) {
        qWarning("JetBrains Mono не найден в %s, шрифт не сменён", qPrintable(dir));
        return;
    }
    qApp->setFont(QFont("JetBrains Mono"));
}

int main(int argc, char *argv[]) {
    /* Режим заставки: нарисовать один кадр в фреймбуфер и выйти. Вызывается
       из служб при запуске и при остановке, когда своего экрана у прибора ещё
       (или уже) нет. Окно при этом не создаётся вовсе — платформа offscreen,
       иначе Qt полез бы забирать DRM у того, кто им сейчас распоряжается. */
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLatin1(argv[i]);
        if (arg != "--splash" && arg != "--splash-file")
            continue;
        qputenv("QT_QPA_PLATFORM", "offscreen");
        QGuiApplication splashApp(argc, argv);
        loadAppFont();
        if (arg == "--splash-file") {
            // --splash-file <путь> [подпись]
            if (i + 1 >= argc)
                return 1;
            const QString path = QString::fromUtf8(argv[i + 1]);
            const QString note = (i + 2 < argc) ? QString::fromUtf8(argv[i + 2]) : QString();
            return writeSplashRaw(path, note) ? 0 : 1;
        }
        const QString note = (i + 1 < argc) ? QString::fromUtf8(argv[i + 1]) : QString();
        return drawSplashToFramebuffer(note) ? 0 : 1;
    }

    QGuiApplication app(argc, argv);
    /* Журнал включается флагом /etc/yi-monitor/usage-log. Запускаем до окна:
       первая строка — старт сеанса, и она должна быть раньше первого касания. */
    UsageLog::start();
    loadAppFont();
    std::signal(SIGTERM, onTerm);
    std::signal(SIGINT, onTerm);
    int rc = 0;
    {
        /* Окно живёт в отдельном блоке: к моменту UsageLog::stop() оно уже
           отпустило камеру, и сеанс закрывается последней строкой журнала. */
        MonitorWindow window;
        window.resize(1280, 720);
        window.showFullScreen();
        rc = app.exec();
    }
    UsageLog::stop();
    return rc;
}
