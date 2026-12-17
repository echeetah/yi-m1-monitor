#pragma once
#include <QImage>
#include <QPainter>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVector>

/*
 * Интерфейс монитора: перенос горизонтальной раскладки приложения для iOS
 * (yi-m1-ios/YiM1Monitor/Views/RootView.swift, landscapeBody).
 *
 * Раскладка оттуда:
 *   верхняя строка   — состояние связи, счётчик кадров, переключатель фото/видео;
 *   левый столбец    — шесть одинаковых переключателей;
 *   центр            — изображение с камеры;
 *   правый столбец   — спуск, настройки, файлы.
 *
 * Только горизонтальная: вертикально прибор не используется. Панель физически
 * 720x1280, поэтому всё рисуется в повёрнутой системе координат 1280x720, а
 * поворот делается один раз при выводе (см. MonitorWindow::logicalTransform).
 *
 * Кнопки рисуются QPainter поверх кадра, а не средствами GL: значки и скруглённые
 * прямоугольники руками на шейдерах обошлись бы во много кода без выигрыша —
 * изображение остаётся на быстром пути GL, а поверх идёт только оформление.
 */

enum class UiAction {
    None,
    Peaking,        // фокус-пикинг
    Zebra,          // зебра
    FalseColor,     // ложные цвета
    Crop,           // рамка записи
    Thirds,         // сетка третей
    Diagonals,      // диагонали
    Shutter,        // спуск
    Settings,       // настройки
    Files,          // файлы
    ModePhoto,
    ModeVideo,

    /* Три параметра, которые правят чаще всего. Вынесены на кадр, чтобы не
       ходить в меню ради одного значения. */
    QuickIso,
    QuickShutter,
    QuickWb,

    /* Панели поверх кадра. Одна основа на все три: меню подключения, настройки
       камеры и список файлов устроены одинаково — заголовок и строки. */
    OpenConnection,     // нажатие по плашке состояния в верхней строке
    SheetClose,
    ConnectBle,
    ConnectDirect,
    Disconnect,
    ResetConnection,
    SheetRow0,  SheetRow1,  SheetRow2,  SheetRow3,  SheetRow4,  SheetRow5,
    SheetRow6,  SheetRow7,  SheetRow8,  SheetRow9,  SheetRow10, SheetRow11,
    SheetRow12, SheetRow13, SheetRow14, SheetRow15, SheetRow16, SheetRow17,
    SheetRow18, SheetRow19, SheetRow20, SheetRow21, SheetRow22, SheetRow23,
    SheetPrevPage, SheetNextPage, SheetBack,

    /* Линейка выбора значения: на одно значение и к следующему крупному шагу. */
    RulerBigPrev, RulerPrev, RulerNext, RulerBigNext,
    RulerDrag,      // касание в окне линейки: дальше — смахивание, см. MonitorWindow::touchEvent

    /* Просмотр снятого файла с карты (из плиток «Card»). */
    FileViewPrev, FileViewNext, FileViewDelete, FileViewClose,
};

/* Панель бывает двух видов: список настроек (подпись + значение) и выбор
   значения (плитки). У баланса белого шестьдесят значений, списком их не
   показать, поэтому для выбора отдельная раскладка с постраничным листанием. */
enum class SheetLayout { List, Grid };

/* Какая панель открыта поверх кадра. */
enum class UiSheet { None, Connection, Settings, Files };

/* Состояние связи для плашки. Подробные состояния камеры (сопряжение, закрытие
   сеанса) сведены к трём: плашка мелкая, и на ней важно не «что именно сейчас
   происходит», а можно ли снимать. Точное состояние показывает панель. */
enum class LinkState { Off, Busy, On, Failed };

/* Состояние РАДИОМОДУЛЯ САМОГО ПРИБОРА — отдельно от состояния камеры.
   Различать обязательно: «камера молчит» и «наше радио отвалилось» выглядят на
   экране одинаково (нет картинки), а лечатся по-разному. Залипание wcn36xx,
   пойманное 28.07.2026, выглядит именно как Enabled без Linked: модуль включён,
   сеть не держится, сканирование пустое. */
enum class RadioState {
    Off,        // выключен (rfkill)
    Enabled,    // включён, но связи нет
    Linked      // связь есть
};

/* Строка панели: подпись, значение справа, доступность. */
struct SheetRow {
    QString label;
    QString value;
    bool enabled = true;
    bool highlighted = false;
    QImage thumb;           // для списка файлов

    bool operator==(const SheetRow& o) const {
        /* Миниатюра сравнивается по cacheKey, а не побайтово: ключ меняется при
           любой правке содержимого, а мы сравниваем на каждой отрисовке, и
           побайтовое сравнение двух десятков картинок стоило бы дороже самой
           отрисовки, которую мы этим сравнением экономим. */
        return label == o.label && value == o.value && enabled == o.enabled &&
               highlighted == o.highlighted && thumb.cacheKey() == o.thumb.cacheKey();
    }
    bool operator!=(const SheetRow& o) const { return !(*this == o); }
};

/* Линейка выбора значения (выдержка, ISO, диафрагма, EV, баланс белого). Рисуется
   панелью у нижнего края БЕЗ затемнения: кадр остаётся виден, пока меняешь
   экспозицию. */
struct RulerState {
    bool active = false;
    QString title;
    QStringList values;         // все значения параметра по порядку
    QVector<int> detents;       // индексы крупных шагов
    int index = 0;              // выбранное значение
    bool operator==(const RulerState& o) const {
        return active == o.active && title == o.title && values == o.values &&
               detents == o.detents && index == o.index;
    }
};

/* Просмотр файла с карты: кадр среднего размера (MidThumb, как у «just shot»), листание и
   удаление. Видео не грузим (камера на запрос миниатюры видео шлёт клип целиком и вешает
   HTTP), для него показывается заглушка. */
struct FileViewState {
    bool active = false;
    QString name;
    int index = 0;
    int count = 0;
    bool isVideo = false;
    bool loading = false;
    double progress = -1.0;     // 0..1, отрицательное — размер неизвестен
    QImage image;
    bool operator==(const FileViewState& o) const {
        return active == o.active && name == o.name && index == o.index && count == o.count &&
               isVideo == o.isVideo && loading == o.loading &&
               qFuzzyCompare(progress + 2.0, o.progress + 2.0) &&
               image.cacheKey() == o.image.cacheKey();
    }
};

struct UiButton {
    QRectF rect;
    UiAction action = UiAction::None;
    bool active = false;
    bool enabled = true;
};

/* Состояние, от которого зависит отрисовка. */
struct UiState {
    bool connected = false;
    bool recording = false;
    bool videoMode = false;
    int fps = 0;
    double decodeMs = 0.0;
    /* Диагностика потока в верхней строке — перенос liveViewStatsChip из iOS.
       Две потери РАЗДЕЛЕНЫ намеренно: они лечатся разным. «Сеть» — кадры, до
       которых не дошли куски (радио, буфер камеры), тут код не поможет; «у
       нас» — кадры, собранные целиком, но не показанные, потому что прибор не
       успел, и вот это уже наша забота. Видеть, какая из двух растёт, важнее,
       чем их сумму. */
    int lostNetwork = 0;
    int lostLocal = 0;
    int batteryPercent = -1;      // заряд камеры, -1 — неизвестно
    int shotsLeft = -1;           // сколько снимков ещё влезет на карту, -1 — неизвестно
    int monitorBattery = -1;      // заряд самого прибора
    /* Топливомер MAX17058 без таблицы разряда врёт (видели 203%), но показывать
       надо уже сейчас: оператору важно видеть оба заряда. Значение помечается
       вопросительным знаком, пока таблица не снята. */
    bool monitorBatteryTrusted = false;
    QString statusText = "no camera";
    LinkState link = LinkState::Off;
    RadioState wifi = RadioState::Off;      // модуль прибора, не камера
    RadioState bluetooth = RadioState::Off;

    bool peaking = false;
    bool zebra = false;
    bool falseColor = false;
    bool thirds = false;
    bool diagonals = false;
    bool crop = false;
    /* Значения быстрых настроек — показываются прямо на кадре. */
    QString quickIso;
    QString quickShutter;
    QString quickWb;

    QString videoFormat;    // из метаданных потока, например "FHD_30"
    QString imageAspect;    // из метаданных потока; для фото недостоверно

    UiSheet sheet = UiSheet::None;
    SheetLayout sheetLayout = SheetLayout::List;
    int sheetPage = 0;
    int sheetPages = 1;
    bool sheetBack = false;         // показывать возврат к списку настроек

    bool linkUnstable = false;      // связь рвётся
    /* Максимальный разрыв между кадрами (мс) по последним секундам, старые первыми,
       не больше 40 значений. Рисуется лентой в верхней строке. */
    QVector<int> gapTrace;
    /* Отказ, о котором оператор обязан узнать немедленно: например, запись не
       возобновилась после автоперезапуска. Пустая строка — плашки нет.
       Снимается следующим действием оператора, а не по таймеру: пропустить
       такое сообщение нельзя. */
    QString warning;
    int recordingSeconds = 0;       // длительность текущего клипа
    int recordingClip = 1;          // номер клипа при автоперезапуске
    bool poweringOff = false;       // показать, что выключение началось
    bool restarting = false;        // вместо выключения идёт перезагрузка (подключён USB)
    /* Ход подключения — показывается ПРЯМО НА КАДРЕ, там же где «no signal»:
       отдельная заставка ради этого не нужна, интерфейс и так на месте, а
       оператор видит и кнопки, и то, чего ждёт прибор.
       Отрицательный прогресс — подключение не идёт. */
    double connectProgress = -1.0;
    QString connectNote;
    /* Предпросмотр только что снятого кадра. Камера полностью ручная, и
       оператору надо сразу видеть, не промахнулся ли он по экспозиции. */
    QImage review;
    /* Ход загрузки предпросмотра: 0..1, отрицательное — не грузится. Кадр
       среднего размера идёт по занятому потоком каналу секунду и дольше, и без
       полосы это выглядит как «спуск не сработал». */
    double reviewProgress = -1.0;
    RulerState ruler;
    FileViewState view;
    QString sheetTitle;
    QString sheetNote;              // пояснение под заголовком
    QVector<SheetRow> sheetRows;

    /* Оформление кэшируется в отдельном слое и перерисовывается, только когда
       состояние изменилось (MonitorWindow::updateChromeLayer). Поэтому сравнение
       обязано учитывать КАЖДОЕ поле, от которого зависит картинка: забытое поле
       не вызовет ошибки сборки, оно просто перестанет появляться на экране.
       Добавил поле — добавь его и сюда. */
    bool operator==(const UiState& o) const {
        return connected == o.connected && recording == o.recording &&
               videoMode == o.videoMode && fps == o.fps &&
               qFuzzyCompare(decodeMs + 1.0, o.decodeMs + 1.0) &&
               lostNetwork == o.lostNetwork && lostLocal == o.lostLocal &&
               batteryPercent == o.batteryPercent && shotsLeft == o.shotsLeft &&
               monitorBattery == o.monitorBattery &&
               monitorBatteryTrusted == o.monitorBatteryTrusted &&
               statusText == o.statusText && link == o.link &&
               wifi == o.wifi && bluetooth == o.bluetooth && peaking == o.peaking &&
               zebra == o.zebra && falseColor == o.falseColor &&
               thirds == o.thirds && diagonals == o.diagonals && crop == o.crop &&
               quickIso == o.quickIso && quickShutter == o.quickShutter &&
               quickWb == o.quickWb &&
               videoFormat == o.videoFormat && imageAspect == o.imageAspect &&
               sheet == o.sheet && sheetLayout == o.sheetLayout &&
               sheetPage == o.sheetPage && sheetPages == o.sheetPages &&
               sheetBack == o.sheetBack && linkUnstable == o.linkUnstable &&
               gapTrace == o.gapTrace &&
               warning == o.warning &&
               recordingSeconds == o.recordingSeconds &&
               recordingClip == o.recordingClip && poweringOff == o.poweringOff &&
               restarting == o.restarting &&
               connectNote == o.connectNote &&
               qFuzzyCompare(connectProgress + 2.0, o.connectProgress + 2.0) &&
               review.cacheKey() == o.review.cacheKey() &&
               qFuzzyCompare(reviewProgress + 2.0, o.reviewProgress + 2.0) &&
               ruler == o.ruler && view == o.view &&
               sheetTitle == o.sheetTitle && sheetNote == o.sheetNote &&
               sheetRows == o.sheetRows;
    }
    bool operator!=(const UiState& o) const { return !(*this == o); }
};

class Ui {
public:
    /* Логический размер горизонтальной раскладки. */
    static constexpr double W = 1280.0;
    static constexpr double H = 720.0;

    Ui();

    /* Область под изображение — между столбцами кнопок, ниже верхней строки. */
    QRectF videoArea() const { return m_videoArea; }

    /* Куда вписывается кадр с сохранением пропорций. */
    QRectF videoRect(int texW, int texH) const;

    void paint(QPainter& p, const UiState& s) const;

    /* Линейка: окно со шкалой (по нему смахивают), положение значения в «крупных
       интервалах» и обратное — какое значение ближе к заданному положению. */
    static constexpr double RULER_MAJ = 84.0;           // pt между крупными шагами
    QRectF rulerWindowRect() const;
    static double rulerPos(const QVector<int>& detents, int index);
    static int rulerIndexAt(const RulerState& rs, double pos);

    /* Логическая точка → действие. UiAction::None, если мимо. */
    UiAction hit(const QPointF& logical, const UiState& s) const;

private:
    void paintButton(QPainter& p, const UiButton& b, const UiState& s) const;
    void paintIcon(QPainter& p, UiAction a, const QRectF& r, const QColor& c) const;
    void paintTopBar(QPainter& p, const UiState& s) const;
    /* Экран запуска и выключения — один на оба случая. */
    void paintSplash(QPainter& p, const UiState& s, const QString& note,
                     double progress, const QColor& accent) const;
    /* Рисует один заряд справа налево от rightX и возвращает свою левую границу,
       чтобы следующий встал вплотную. Значок слева говорит, ЧЕЙ это заряд:
       в поле два одинаковых столбика без пометки путались бы. */
    double paintBattery(QPainter& p, double rightX, int percent,
                        bool trusted, bool isCamera) const;
    /* Значок радиомодуля прибора, тоже справа налево. */
    double paintRadio(QPainter& p, double rightX, RadioState st, bool isWifi) const;
    void paintSheet(QPainter& p, const UiState& s) const;
    void paintRuler(QPainter& p, const UiState& s) const;
    void paintFileView(QPainter& p, const UiState& s) const;
    QRectF fileViewButtonRect(int which) const;   // 0 назад, 1 вперёд, 2 удалить, 3 закрыть
    QRectF rulerPanelRect() const;
    QRectF rulerButtonRect(int which) const;   // 0 назад к фиксации, 1 назад, 2 вперёд, 3 вперёд к фиксации
    QRectF sheetRect() const;
    QRectF sheetRowRect(int i, const UiState& s) const;
    QRectF sheetNavRect(int which) const;   // 0 назад, 1 предыдущая, 2 следующая
    int sheetCapacity(const UiState& s) const;
    void paintGuides(QPainter& p, const UiState& s, const QRectF& video) const;

    QVector<UiButton> m_buttons;
    QRectF m_videoArea;
    QRectF m_statusChip;
    QRectF m_modePhoto;
    QRectF m_modeVideo;
    QRectF m_quick[3];      // ISO, выдержка, баланс белого — внизу кадра
};
