#include "Ui.h"
#include <QFontMetricsF>
#include <QPainterPath>
#include <cmath>

/* Оформление взято из Theme.swift приложения для iOS: тёмный фон, приглушённый
   серый для неактивного, акцент для включённого. Акцент отклонился от
   iOS-эталона НАМЕРЕННО: вместо жёлто-золотого 0xf5a623 — более красный
   Braun/TE-оранжевый, по дизайн-референсам владельца. Запись (COL_REC) не
   трогать — это отдельный, несвязанный с акцентом цвет. */
static const QColor COL_BG(0x10, 0x10, 0x12);
static const QColor COL_SURFACE(0x22, 0x24, 0x28);
static const QColor COL_HAIRLINE(0x3a, 0x3d, 0x44);
static const QColor COL_TEXT(0xf0, 0xf0, 0xf2);
static const QColor COL_TEXT2(0x9a, 0x9e, 0xa6);
static const QColor COL_ACCENT(0xff, 0x6a, 0x1a);
static const QColor COL_REC(0xe5, 0x39, 0x35);

/* Весь текст в интерфейсе — КАПСЛОКОМ: иерархия держится на жирности и
   размере, а не на регистре. Камерные значения (выдержка "1/500s", фокус-режим
   и т.п.) тоже проходят через это — они короткие буквенно-цифровые коды, не
   предложения, регистр для них не несёт смысла. */
static QString up(const QString& s) { return s.toUpper(); }

/* Размеры под живой экран, а не под макет. Логическая единица здесь равна
   физической точке, а панель 5 дюймов при ~294 точках на дюйм: кнопки в 56
   точек оказались меньше подушечки пальца, а подписи в 14 точек — нечитаемы.
   Проверено на аппарате. */
static const double BTN = 92.0;      // сторона кнопки (была 78; шесть кнопок вместо семи — освободилось место)
static const double GAP = 14.0;      // между кнопками
static const double MARGIN = 12.0;
/* Верхняя строка (DESIGN_DECISIONS.md, раздел 10): высота 46 — тело вкладок 42
   плюс цветная кромка 4. Единая линия центров BAR_CY=21 — середина тела вкладки:
   на ней лежат текст вкладок, FPS, проблемы, лента, радио и заряды. */
static const double TOPBAR = 46.0;
static const double BAR_BODY = 42.0;     // тело вкладки над кромкой
static const double BAR_EDGE = 4.0;      // цветная кромка включённой вкладки
static const double BAR_CY = 21.0;       // линия центров
static const double FONT_MODE = 18.0;
/* Скругление ВСЕХ кнопок: 4 pt (решение владельца 25.10.2026, probe-09). Кнопки —
   левый столбец, быстрые настройки, строки и плитки панелей, навигация панелей,
   полосы подписей у правого края и три вкладки верхней строки (скруглены только
   нижние углы). Плашки-сообщения живут по своим радиусам. */
static const double BTN_RADIUS = 4.0;

/*
 * ПРИВЯЗКА К ЖЕЛЕЗНЫМ КНОПКАМ.
 *
 * Прибор держат горизонтально, и оба ряда кнопок оказываются за краями экрана:
 * качелька громкости и питание — вдоль ВЕРХНЕГО края, три сенсорные клавиши —
 * вдоль ПРАВОГО. Так выходит из поворота: панель физически 720x1280, рисуем мы
 * в 1280x720, отчего верх раскладки — это правое ребро аппарата, а правый край
 * раскладки — низ портретной панели, где и сидят сенсорные клавиши.
 *
 * Экранные подписи поэтому не «где нашлось место», а точно под своей кнопкой:
 * они продолжают её на экране, и палец идёт от подписи к кнопке не глядя.
 *
 * Числа сняты с фотографии аппарата 28.07.2026 и уточняются по снимку экрана:
 * приложить палец к кнопке и подвинуть константу, если подпись ушла в сторону.
 * Сенсорные стоят на четвертях ширины панели (180/360/540 из 720), что после
 * поворота даёт ровные четверти высоты раскладки.
 */
static const double VOL_X0 = 175.0;   // качелька громкости, ближний к нам край
static const double VOL_X1 = 395.0;   // и дальний
static const double PWR_X0 = 530.0;   // кнопка питания
static const double PWR_X1 = 635.0;
static const double MODE_H = 46.0;    // высота плашек режима под качелькой
static const double PWR_MARK_H = 6.0; // высота метки под питанием
/* Центры сенсорных клавиш. Выверено по снимкам аппарата 28.07.2026: средняя
   стоит ровно посередине, крайние разнесены шире, чем казалось по первому
   фото — шаг 222, а не 180. */
static const double CAP_Y[3] = {138.0, 360.0, 582.0};
static const double CAP_H = 92.0;     // высота подписи к сенсорной клавише
static const double CAP_W = 38.0;     // и ширина полосы у правого края

/* Контур БЕЗ грани у правого края: обводка идёт сверху, слева и снизу, а у
   кромки панели обрывается. Замкнутый контур — тонкая вертикальная линия вдоль
   самого края — зрительно отрезал полосу от клавиши, лежащей сразу за экраном,
   и она снова читалась как отдельная экранная кнопка. Для ЗАЛИВКИ путь нужен
   замкнутый, поэтому контур строится отдельно. */
static QPainterPath openRightOutline(const QRectF& r, double radius) {
    QPainterPath path;
    const double d = radius * 2.0;
    path.moveTo(r.topRight());
    path.lineTo(r.left() + radius, r.top());
    path.arcTo(QRectF(r.left(), r.top(), d, d), 90, 90);
    path.lineTo(r.left(), r.bottom() - radius);
    path.arcTo(QRectF(r.left(), r.bottom() - d, d, d), 180, 90);
    path.lineTo(r.bottomRight());
    return path;       // намеренно не closeSubpath
}

/* Скругление ТОЛЬКО с одной стороны: плашка продолжает кнопку, поэтому со
   стороны кнопки она обязана упираться в край экрана без закругления, иначе
   связь с кнопкой теряется. drawRoundedRect так не умеет — строим путь. */
static QPainterPath oneSidedRounded(const QRectF& r, double radius, Qt::Edge flat) {
    QPainterPath path;
    const double d = radius * 2.0;
    switch (flat) {
        case Qt::TopEdge:       // прямой верх, скруглённый низ
            path.moveTo(r.topLeft());
            path.lineTo(r.topRight());
            path.lineTo(r.right(), r.bottom() - radius);
            path.arcTo(QRectF(r.right() - d, r.bottom() - d, d, d), 0, -90);
            path.lineTo(r.left() + radius, r.bottom());
            path.arcTo(QRectF(r.left(), r.bottom() - d, d, d), 270, -90);
            break;
        default:                // прямой правый край, скруглённый левый
            path.moveTo(r.topRight());
            path.lineTo(r.left() + radius, r.top());
            path.arcTo(QRectF(r.left(), r.top(), d, d), 90, 90);
            path.lineTo(r.left(), r.bottom() - radius);
            path.arcTo(QRectF(r.left(), r.bottom() - d, d, d), 180, 90);
            path.lineTo(r.bottomRight());
            break;
    }
    path.closeSubpath();
    return path;
}

Ui::Ui() {
    // Левый столбец: шесть переключателей, как шесть кнопок в landscapeBody.
    // Вместо iOS-ного «поворот» — зебра и ложные цвета: поворот прибору не нужен,
    // он закреплён горизонтально. Кроп оставлен и работает в обоих режимах: для
    // видео это главное, ради чего монитор и нужен — живой кадр 4:3, а пишется
    // вырез, и без рамки не видно, что попадёт в запись.
    /* Кнопки «i» (FieldTips) больше нет: она ничего не делала, владелец решил
       её убрать (25.10.2026). Шесть кнопок вместо семи, поэтому каждая крупнее. */
    const UiAction left[] = {UiAction::Peaking, UiAction::Zebra,
                             UiAction::FalseColor, UiAction::Crop, UiAction::Thirds,
                             UiAction::Diagonals};
    const double colH = 6 * BTN + 5 * GAP;
    double y = TOPBAR + (H - TOPBAR - colH) / 2.0;
    for (UiAction a : left) {
        m_buttons.push_back({QRectF(MARGIN, y, BTN, BTN), a, false, true});
        y += BTN + GAP;
    }

    /* Справа больше не столбец кнопок, а узкая полоса подписей: спуск,
       настройки и файлы переехали на СЕНСОРНЫЕ клавиши аппарата. Они физически
       под экраном, а прибор горизонтальный — значит приходятся как раз на правый
       край, и подписи стоят вплотную к ним, объясняя, что какая делает.

       Полоса остаётся нажимаемой: сенсорные клавиши без подсветки нащупать в
       темноте непросто, и запасной путь через экран лишним не будет.

       Освободившиеся 40 точек ширины отданы изображению. */
    /* Полоса подписей у правого края, каждая ОТЦЕНТРОВАНА по своей сенсорной
       клавише, а не расставлена с равным шагом «на глаз»: клавиша не светится,
       и подпись — единственное, чем оператор её находит. */
    const double rightX = W - CAP_W;
    m_buttons.push_back({QRectF(rightX, CAP_Y[0] - CAP_H / 2, CAP_W, CAP_H),
                         UiAction::Shutter, false, true});
    m_buttons.push_back({QRectF(rightX, CAP_Y[1] - CAP_H / 2, CAP_W, CAP_H),
                         UiAction::Settings, false, true});
    m_buttons.push_back({QRectF(rightX, CAP_Y[2] - CAP_H / 2, CAP_W, CAP_H),
                         UiAction::Files, false, true});

    /* КАДР ЗАНИМАЕТ ВЕСЬ ЭКРАН, а интерфейс лежит поверх полупрозрачным.
       Раньше картинку зажимали между верхней строкой и краями: при кадре 4:3 в
       области 1124x652 она выходила 869 точек шириной, то есть треть панели
       пропадала под оформление. Для монитора это дорого — на него смотрят,
       чтобы разглядеть кадр.

       Заодно решается вторая задача: во время записи камера отдаёт уже
       обрезанный кадр 16:9, и он ровно ложится на экран 1280x720 без полей —
       картинка сама «растягивается», как только запись пошла. */
    m_videoArea = QRectF(0, 0, W, H);

    /* Плашка состояния слева — по ней открывается меню подключения, как в
       оригинале (ConnectionMenu поверх statusChip). Прижата к верхнему и левому
       краю экрана и скруглена только снизу справа — как плашки режима, которые
       «свисают» от верхнего края: тянуться к кнопке читается одинаково. */
    m_statusChip = QRectF(0, 0, 160, TOPBAR);

    /* Режим съёмки переключает КАЧЕЛЬКА ГРОМКОСТИ, поэтому плашки стоят ровно
       под её половинками и растут от самого верха экрана — читаются как её
       продолжение. Ближняя к нам половина (громкость вверх) — фото, дальняя
       (вниз) — видео; так же, как обрабатываются сами клавиши.
       Нажатие по плашке пальцем тоже работает: сенсорные клавиши в темноте
       нащупать непросто, а запасной путь через экран лишним не бывает. */
    const double half = (VOL_X1 - VOL_X0) / 2.0;
    m_modePhoto = QRectF(VOL_X0, 0, half, MODE_H);
    m_modeVideo = QRectF(VOL_X0 + half, 0, half, MODE_H);

    /* Три частых параметра — внизу, в ряд по центру кадра. Именно эти: ISO,
       выдержка и баланс белого правятся на съёмке постоянно, и ради каждого
       открывать меню — терять момент. Остальное живёт в SETUP. */
    const double qw = 136.0, qh = 54.0, qgap = 10.0;   // компактнее прежних 156×52 (probe-01, вариант B)
    const double totalW = qw * 3 + qgap * 2;
    const double qx = (W - totalW) / 2.0;
    const double qy = H - qh - 10.0;
    for (int i = 0; i < 3; ++i)
        m_quick[i] = QRectF(qx + i * (qw + qgap), qy, qw, qh);
}

QRectF Ui::videoRect(int texW, int texH) const {
    if (texW <= 0 || texH <= 0)
        return m_videoArea;
    const double ar = double(texW) / double(texH);
    double w = m_videoArea.width();
    double h = w / ar;
    if (h > m_videoArea.height()) {
        h = m_videoArea.height();
        w = h * ar;
    }
    return QRectF(m_videoArea.center().x() - w / 2,
                  m_videoArea.center().y() - h / 2, w, h);
}

UiAction Ui::hit(const QPointF& p, const UiState& s) const {
    /* Открытая панель перехватывает касания целиком: нажатие мимо неё закрывает,
       иначе оператор случайно переключал бы оверлеи, целясь в строку меню. */
    if (s.sheet != UiSheet::None) {
        /* Просмотр файла: только четыре кнопки, остальное экрана ничего не делает (закрыть —
           кнопкой CLOSE: касание по картинке не должно закрывать её случайно). */
        if (s.view.active) {
            static const UiAction acts[4] = {UiAction::FileViewPrev, UiAction::FileViewNext,
                                             UiAction::FileViewDelete, UiAction::FileViewClose};
            for (int i = 0; i < 4; ++i)
                if (fileViewButtonRect(i).adjusted(-6, -6, 6, 6).contains(p))
                    return acts[i];
            return UiAction::None;
        }
        /* Линейка: четыре кнопки шага; остальная панель ничего не делает, нажатие
           ВЫШЕ панели (по кадру) закрывает и применяет выбранное. */
        if (s.ruler.active) {
            static const UiAction acts[4] = {UiAction::RulerBigPrev, UiAction::RulerPrev,
                                             UiAction::RulerNext, UiAction::RulerBigNext};
            for (int i = 0; i < 4; ++i)
                if (rulerButtonRect(i).contains(p))
                    return acts[i];
            if (rulerWindowRect().contains(p))
                return UiAction::RulerDrag;
            return rulerPanelRect().contains(p) ? UiAction::None : UiAction::SheetClose;
        }
        if (s.sheetBack && sheetNavRect(0).adjusted(-4, -6, 4, 6).contains(p))
            return UiAction::SheetBack;
        if (s.sheetPages > 1) {
            if (s.sheetPage > 0 && sheetNavRect(1).adjusted(-4, -6, 4, 6).contains(p))
                return UiAction::SheetPrevPage;
            if (s.sheetPage + 1 < s.sheetPages && sheetNavRect(2).adjusted(-4, -6, 4, 6).contains(p))
                return UiAction::SheetNextPage;
        }
        for (int i = 0; i < s.sheetRows.size() && i < sheetCapacity(s); ++i) {
            const QRectF rr = sheetRowRect(i, s);
            if (rr.isNull() || !rr.adjusted(-5, -4, 5, 4).contains(p))
                continue;
            /* Недоступная строка не делает НИЧЕГО. Раньше её пропускали, и точка
               проваливалась в «нажатие мимо», то есть касание по серой строке
               (например, Connect при занятом сопряжении или строке Wi-Fi) молча
               закрывало панель. */
            if (!s.sheetRows[i].enabled)
                return UiAction::None;
            return UiAction(int(UiAction::SheetRow0) + i);
        }
        /* Панель закрывается ТОЛЬКО нажатием за её пределами. Нажатие между
           строками и по пустым местам внутри панели не делает ничего: на ходу
           легко промахнуться мимо строки, и тогда панель пришлось бы открывать
           заново (решение владельца 25.10.2026). */
        if (sheetRect().contains(p))
            return UiAction::None;
        return UiAction::SheetClose;
    }

    /* Зоны нажатия шире видимого: пальцем в 4-5 мм на ходу попасть непросто, а
       рисунок раздувать незачем. Вкладки «свисают» от края — продлеваем вниз; соседние
       зоны не пересекаются (между плашками есть зазор или общая граница). */
    if (m_statusChip.adjusted(0, 0, 6, 10).contains(p)) return UiAction::OpenConnection;
    if (m_modePhoto.adjusted(0, 0, 0, 10).contains(p)) return UiAction::ModePhoto;
    if (m_modeVideo.adjusted(0, 0, 6, 10).contains(p)) return UiAction::ModeVideo;
    /* Не нажимаются, пока их не видно (идёт запись) — иначе оператор попадал бы
       по невидимой кнопке, целясь в таймер. */
    if (!s.recording) {
        // Плашки внизу: вверх на 10, в стороны на 4 (между плашками зазор 10), вниз до края экрана.
        const QMarginsF qm(4, 10, 4, 10);
        if (m_quick[0].marginsAdded(qm).contains(p)) return UiAction::QuickIso;
        if (m_quick[1].marginsAdded(qm).contains(p)) return UiAction::QuickShutter;
        if (m_quick[2].marginsAdded(qm).contains(p)) return UiAction::QuickWb;
    }
    for (const UiButton& b : m_buttons) {
        if (!b.enabled)
            continue;
        /* В видео кроп — факт камеры, а не выбор: она всегда пишет вырез, и
           удалённо это не меняется. Кнопка показана включённой, но не нажимается,
           как в оригинале. */
        if (b.action == UiAction::Crop && s.videoMode)
            continue;
        // Немного расширяем зону: пальцем в 56 точек попасть на ходу непросто.
        if (b.rect.adjusted(-8, -8, 8, 8).contains(p))
            return b.action;
    }
    return UiAction::None;
}

static bool isActive(UiAction a, const UiState& s) {
    switch (a) {
        case UiAction::Peaking:    return s.peaking;
        case UiAction::Zebra:      return s.zebra;
        case UiAction::FalseColor: return s.falseColor;
        case UiAction::Thirds:     return s.thirds;
        case UiAction::Diagonals:  return s.diagonals;
        case UiAction::Crop:       return s.crop || s.videoMode;
        case UiAction::Shutter:    return s.recording;
        default:                   return false;
    }
}

/* Экран выключения. Прибор заканчивает работу, и от оператора нужно только
   отпустить кнопку — поэтому крупно и без подробностей. */
void Ui::paintSplash(QPainter& p, const UiState& s, const QString& note,
                     double progress, const QColor& accent) const {
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x0c, 0x0c, 0x0e));
    p.drawRect(QRectF(0, 0, W, H));

    QFont ft = p.font();
    ft.setPixelSize(44);
    ft.setBold(true);
    p.setFont(ft);
    p.setPen(COL_TEXT);
    p.drawText(QRectF(0, H / 2 - 110, W, 56), Qt::AlignCenter, "YI M1 MONITOR");

    ft.setPixelSize(17);
    ft.setBold(false);
    p.setFont(ft);
    p.setPen(COL_TEXT2);
    p.drawText(QRectF(0, H / 2 - 52, W, 24), Qt::AlignCenter, "FIELD MONITOR");

    const QRectF bar((W - 420) / 2, H / 2 + 10, 420, 10);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x24, 0x26, 0x2b));
    p.drawRoundedRect(bar, 5, 5);
    p.setBrush(accent);
    p.drawRoundedRect(QRectF(bar.left(), bar.top(),
                             bar.width() * qBound(0.0, progress, 1.0), bar.height()),
                      5, 5);

    ft.setPixelSize(18);
    p.setFont(ft);
    p.setPen(COL_TEXT2);
    p.drawText(QRectF(0, bar.bottom() + 16, W, 26), Qt::AlignCenter, up(note));

    /* Заряд прибора — единственное, что показываем на заставке: если он на
       нуле, оператор должен узнать это до того, как соберётся снимать. */
    if (s.monitorBattery >= 0) {
        ft.setPixelSize(15);
        p.setFont(ft);
        p.setPen(s.monitorBattery <= 15 ? COL_REC : COL_TEXT2);
        p.drawText(QRectF(0, H - 46, W, 22), Qt::AlignCenter,
                   QString("BATTERY %1%").arg(s.monitorBattery));
    }
}

void Ui::paint(QPainter& p, const UiState& s) const {
    p.setRenderHint(QPainter::Antialiasing, true);

    /* Заставки на запуске НЕТ намеренно: интерфейс появляется сразу, а ход
       подключения показывается на самом кадре, рядом с «no signal». Отдельный
       экран прятал бы от оператора кнопки в тот единственный момент, когда они
       могут понадобиться — если сопряжение не задалось. */
    if (s.poweringOff) {
        paintSplash(p, s, s.restarting ? "restarting - you can let go of the button"
                                      : "powering off - you can let go of the button", 1.0, COL_REC);
        return;
    }
    paintTopBar(p, s);
    for (const UiButton& b : m_buttons) {
        UiButton x = b;
        x.active = isActive(b.action, s);
        paintButton(p, x, s);
    }
    /* Быстрые настройки внизу кадра. Подпись мелкая и приглушённая, значение
       крупное и светлое: оператор считывает именно значение, а что это за
       параметр, он и так помнит по месту. */
    /* Во время записи быстрые настройки УБИРАЕМ: там же внизу идёт таймер
       клипа, и они налезали друг на друга. Спор решается в пользу таймера —
       на записи важнее видеть, сколько уже пишется и какой это клип, а менять
       ISO или выдержку посреди дубля всё равно не станешь.
       Во время предпросмотра — по той же причине: подпись под снимком попадала
       ровно на этот ряд. */
    if (!s.recording && s.review.isNull() && !s.ruler.active) {
        const char* names[3] = {"ISO", "SHUTTER", "WB"};
        const QString values[3] = {s.quickIso, s.quickShutter, s.quickWb};
        for (int i = 0; i < 3; ++i) {
            const QRectF& q = m_quick[i];
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0x10, 0x10, 0x12, 208));
            p.drawRoundedRect(q, BTN_RADIUS, BTN_RADIUS);
            /* Оранжевая кромка сверху — «нажимается» (probe-01, вариант B). */
            p.save();
            QPainterPath shape;
            shape.addRoundedRect(q, BTN_RADIUS, BTN_RADIUS);
            p.setClipPath(shape);
            p.setBrush(COL_ACCENT);
            p.drawRect(QRectF(q.left(), q.top(), q.width(), 2));
            p.restore();

            /* Подпись мельче и серая (11 pt, разрядка), значение крупное
               жирное. Длинное значение («INCANDESCENT» в баланс белого) в 26 pt
               не помещается — уменьшаем кеглем, но не мельче 16. */
            QFont fl = p.font();
            fl.setPixelSize(11);
            fl.setBold(false);
            fl.setLetterSpacing(QFont::AbsoluteSpacing, 1.3);
            p.setFont(fl);
            p.setPen(COL_TEXT2);
            p.drawText(QRectF(q.left() + 11, q.top() + 6, q.width() - 22, 14),
                       Qt::AlignTop | Qt::AlignLeft, QString::fromLatin1(names[i]));

            const QString v = values[i].isEmpty() ? QStringLiteral("-") : up(values[i]);
            QFont fv = p.font();
            fv.setLetterSpacing(QFont::AbsoluteSpacing, 0);
            fv.setBold(true);
            int px = 26;
            fv.setPixelSize(px);
            while (px > 16 && QFontMetricsF(fv).horizontalAdvance(v) > q.width() - 22) {
                fv.setPixelSize(--px);
            }
            p.setFont(fv);
            p.setPen(values[i].isEmpty() ? COL_TEXT2 : COL_TEXT);
            p.drawText(QRectF(q.left() + 11, q.top(), q.width() - 22, q.height() - 3),
                       Qt::AlignBottom | Qt::AlignLeft, v);
        }

        /* Четвёртая плашка — только сведение, не кнопка: сколько снимков ещё
           влезет на карту при текущем качестве (SurplusPhotoCnts из
           GetCameraStatus, обновляется раз в 5 секунд). Только в фото и пока
           камера подключена; без оранжевой кромки — не нажимается. Три кнопки
           остаются на месте, чтобы ряд не «прыгал» при смене режима. */
        if (!s.videoMode && s.connected && s.shotsLeft >= 0) {
            const QRectF last = m_quick[2];
            const QRectF q(last.right() + 10, last.top(), last.width(), last.height());
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0x10, 0x10, 0x12, 208));
            p.drawRoundedRect(q, BTN_RADIUS, BTN_RADIUS);
            QFont fl = p.font();
            fl.setPixelSize(11);
            fl.setBold(false);
            fl.setLetterSpacing(QFont::AbsoluteSpacing, 1.3);
            p.setFont(fl);
            p.setPen(COL_TEXT2);
            p.drawText(QRectF(q.left() + 11, q.top() + 6, q.width() - 22, 14),
                       Qt::AlignTop | Qt::AlignLeft, QStringLiteral("SHOTS LEFT"));
            QFont fv = p.font();
            fv.setLetterSpacing(QFont::AbsoluteSpacing, 0);
            fv.setBold(true);
            fv.setPixelSize(26);
            p.setFont(fv);
            p.setPen(s.shotsLeft < 20 ? COL_ACCENT : COL_TEXT);
            p.drawText(QRectF(q.left() + 11, q.top(), q.width() - 22, q.height() - 3),
                       Qt::AlignBottom | Qt::AlignLeft, QString::number(s.shotsLeft));
        }
    }

    /* Предупреждения поверх кадра: слабая связь и таймер записи. Оба намеренно
       по центру сверху и снизу — там их видно, не отвлекаясь от композиции. */
    QFont fw = p.font();
    fw.setPixelSize(18);
    p.setFont(fw);
    /* Плашки «WEAK LINK» больше нет: слабая связь видна на ленте потока в
       верхней строке (штриховая кромка и оранжевые выбросы), см. paintTopBar. */
    /* Отказ рисуется КРАСНЫМ и по центру кадра, а не строкой в углу: остальные
       плашки сообщают о состоянии, эта — о потере съёмки, и пропустить её
       оператор не должен. */
    if (!s.warning.isEmpty()) {
        /* Та же причина, что у плашки слабой связи: минимум 420, но не уже
           самого сообщения — отказ нельзя показать обрезанным. */
        const double cw = qMin(W - 2 * MARGIN,
                               qMax(420.0, p.fontMetrics().horizontalAdvance(up(s.warning)) + 40.0));
        const QRectF chip((W - cw) / 2, TOPBAR + 54, cw, 40);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 200));
        p.drawRoundedRect(chip, 10, 10);
        p.setPen(QPen(COL_REC, 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(chip, 10, 10);
        p.setPen(COL_REC);
        p.drawText(chip, Qt::AlignCenter, up(s.warning));
    }

    if (s.recording) {
        const QRectF chip((W - 240) / 2, H - 56, 240, 36);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 170));
        p.drawRoundedRect(chip, 10, 10);
        p.setBrush(COL_REC);
        p.drawEllipse(QPointF(chip.left() + 22, chip.center().y()), 7, 7);
        p.setPen(COL_TEXT);
        p.drawText(chip.adjusted(38, 0, -10, 0), Qt::AlignVCenter | Qt::AlignLeft,
                   QString("REC %1:%2   CLIP %3")
                       .arg(s.recordingSeconds / 60, 2, 10, QChar('0'))
                       .arg(s.recordingSeconds % 60, 2, 10, QChar('0'))
                       .arg(s.recordingClip));
    }

    /* Пока кадр качается — затемнение и полоса. Без неё между спуском и
       картинкой секунда пустоты, которая читается как «не сработало». */
    if (s.review.isNull() && s.reviewProgress >= 0.0) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 205));
        p.drawRect(QRectF(0, 0, W, H));

        const QRectF bar((W - 320) / 2, H / 2 - 4, 320, 8);
        p.setBrush(QColor(0x2a, 0x2d, 0x33));
        p.drawRoundedRect(bar, 4, 4);
        p.setBrush(COL_ACCENT);
        p.drawRoundedRect(QRectF(bar.left(), bar.top(),
                                 bar.width() * qBound(0.0, s.reviewProgress, 1.0),
                                 bar.height()), 4, 4);

        QFont fp2 = p.font();
        fp2.setPixelSize(16);
        p.setFont(fp2);
        p.setPen(COL_TEXT2);
        p.drawText(QRectF(0, bar.bottom() + 10, W, 24), Qt::AlignCenter,
                   "LOADING SHOT");
    }

    /* Предпросмотр снятого кадра — поверх всего, крупно и по центру. Показывать
       мелко бессмысленно: смотрят на него ради экспозиции, а не ради того,
       чтобы убедиться, что кадр вообще снялся. */
    if (!s.review.isNull()) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 205));
        p.drawRect(QRectF(0, 0, W, H));

        const QSizeF sz = QSizeF(s.review.size()).scaled(QSizeF(W - 200, H - 120),
                                                         Qt::KeepAspectRatio);
        const QRectF box((W - sz.width()) / 2, (H - sz.height()) / 2 - 8,
                         sz.width(), sz.height());
        p.drawImage(box, s.review);
        p.setPen(QPen(COL_TEXT2, 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawRect(box);

        QFont fr = p.font();
        fr.setPixelSize(15);
        p.setFont(fr);
        p.setPen(COL_TEXT2);
        p.drawText(QRectF(0, box.bottom() + 6, W, 22), Qt::AlignCenter, "JUST SHOT");
    }

    /* Экран выключения рисуется в начале paint() вместе с заставкой запуска —
       вид у них общий. */

    if (s.sheet != UiSheet::None) {
        if (s.ruler.active)
            paintRuler(p, s);
        else
            paintSheet(p, s);
        if (s.view.active)
            paintFileView(p, s);
    }
}

QRectF Ui::sheetRect() const {
    const double w = 900.0, h = 600.0;
    return QRectF((W - w) / 2, (H - h) / 2 + 14, w, h);
}

int Ui::sheetCapacity(const UiState& s) const {
    return s.sheetLayout == SheetLayout::Grid ? 24 : 14;
}

/* Список — в две колонки по семь строк: тринадцать настроек в одну колонку не
   помещаются, а листать основной список неудобно. Выбор значения — плитками
   4x6 с постраничным листанием. */
QRectF Ui::sheetRowRect(int i, const UiState& s) const {
    const QRectF r = sheetRect();
    const double top = r.top() + 92;
    if (s.sheetLayout == SheetLayout::Grid) {
        const int cols = 4, rows = 6;
        const double gw = (r.width() - 32 - (cols - 1) * 10) / cols;
        const double gh = 60.0;
        const int c = i % cols, rw = i / cols;
        if (rw >= rows)
            return QRectF();
        return QRectF(r.left() + 16 + c * (gw + 10), top + rw * (gh + 10), gw, gh);
    }
    const int cols = 2, rows = 7;
    const double gw = (r.width() - 32 - 12) / cols;
    const double gh = 58.0;
    const int c = i / rows, rw = i % rows;
    if (c >= cols)
        return QRectF();
    return QRectF(r.left() + 16 + c * (gw + 12), top + rw * (gh + 8), gw, gh);
}

QRectF Ui::sheetNavRect(int which) const {
    const QRectF r = sheetRect();
    const double w = 150.0, h = 44.0, y = r.bottom() - h - 12;
    if (which == 0) return QRectF(r.left() + 16, y, w, h);              // назад
    if (which == 1) return QRectF(r.right() - 16 - w * 2 - 10, y, w, h); // предыдущая
    return QRectF(r.right() - 16 - w, y, w, h);                          // следующая
}

/* Линейка выбора значения. Геометрия (probe-03, design/probe-03.html): панель
   150 pt у нижнего края, до полосы подписей справа; сверху заголовок, большое
   значение по центру и «n/m»; ниже окно линейки с неподвижным оранжевым
   указателем и четыре кнопки шага по бокам. */
static const double RULER_H = 150.0;

QRectF Ui::rulerPanelRect() const {
    return QRectF(0, H - RULER_H, W - CAP_W, RULER_H);
}

QRectF Ui::rulerButtonRect(int which) const {
    const QRectF r = rulerPanelRect();
    const double y = r.top() + 62.0, h = 76.0;
    switch (which) {
        case 0:  return QRectF(10, y, 64, h);
        case 1:  return QRectF(78, y, 56, h);
        case 2:  return QRectF(r.right() - 134, y, 56, h);
        default: return QRectF(r.right() - 74, y, 64, h);
    }
}

/* Положение значения в «крупных интервалах»: целая часть — номер фиксации, дробная
   — доля пути до следующей. У выдержки каждая промежуточная риска — настоящее
   значение (треть ступени), у баланса белого между фиксациями до девяти значений,
   и указатель встаёт между рисками: шкала честная. До первой и после последней
   фиксации шаг равен соседнему интервалу. */
double Ui::rulerPos(const QVector<int>& det, int i) {
    if (det.size() < 2)
        return 0.0;
    if (i <= det.first())
        return double(i - det.first()) / double(det[1] - det[0]);
    const int last = det.size() - 1;
    if (i >= det[last])
        return last + double(i - det[last]) / double(det[last] - det[last - 1]);
    for (int j = 0; j < last; ++j)
        if (i <= det[j + 1])
            return j + double(i - det[j]) / double(det[j + 1] - det[j]);
    return 0.0;
}

QRectF Ui::rulerWindowRect() const {
    const QRectF r = rulerPanelRect();
    return QRectF(150, r.top() + 56, r.width() - 300, 82);
}

/* Значение, ближайшее к заданному положению на шкале (положения значений растут
   монотонно, но не равномерно: между фиксациями их разное число). */
int Ui::rulerIndexAt(const RulerState& rs, double pos) {
    int best = 0;
    double bestD = 1e9;
    for (int i = 0; i < rs.values.size(); ++i) {
        const double d = std::fabs(rulerPos(rs.detents, i) - pos);
        if (d < bestD) { bestD = d; best = i; }
    }
    return best;
}

QRectF Ui::fileViewButtonRect(int which) const {
    const double w = 150, h = 68, gap = 14;
    const double x0 = (W - (4 * w + 3 * gap)) / 2.0;
    return QRectF(x0 + which * (w + gap), H - h - 12, w, h);
}

/* Просмотр файла с карты: поверх всего ниже верхней строки, кадр вписан по центру, снизу
   четыре кнопки. Видео — заглушка (запрос его миниатюры вешает камеру). */
void Ui::paintFileView(QPainter& p, const UiState& s) const {
    const FileViewState& v = s.view;
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x0b, 0x0b, 0x0d));
    p.drawRect(QRectF(0, TOPBAR, W, H - TOPBAR));

    QFont f = p.font();
    f.setPixelSize(15);
    f.setBold(false);
    p.setFont(f);
    p.setPen(COL_TEXT2);
    p.drawText(QRectF(16, TOPBAR + 8, 600, 22), Qt::AlignVCenter | Qt::AlignLeft, up(v.name));
    p.drawText(QRectF(W - 316, TOPBAR + 8, 300, 22), Qt::AlignVCenter | Qt::AlignRight,
               QString("%1/%2").arg(v.index + 1).arg(v.count));

    const QRectF area(60, TOPBAR + 40, W - 120, H - TOPBAR - 40 - 96);
    if (!v.image.isNull()) {
        const QSizeF sz = QSizeF(v.image.size()).scaled(area.size(), Qt::KeepAspectRatio);
        const QRectF box(area.center().x() - sz.width() / 2, area.center().y() - sz.height() / 2,
                         sz.width(), sz.height());
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(box, v.image);
    } else {
        f.setPixelSize(24);
        p.setFont(f);
        p.setPen(COL_TEXT2);
        const QString msg = v.isVideo ? QStringLiteral("VIDEO FILE - NO PREVIEW")
                          : (v.loading ? QStringLiteral("LOADING...") : QStringLiteral("NO PREVIEW"));
        p.drawText(area, Qt::AlignCenter, msg);
        if (v.loading && v.progress >= 0.0) {
            const QRectF bar(area.center().x() - 210, area.center().y() + 36, 420, 8);
            p.setBrush(QColor(0x24, 0x26, 0x2b));
            p.drawRoundedRect(bar, 4, 4);
            p.setBrush(COL_ACCENT);
            p.drawRoundedRect(QRectF(bar.left(), bar.top(), bar.width() * qBound(0.0, v.progress, 1.0), bar.height()), 4, 4);
        }
    }

    static const char* labels[4] = {"< PREV", "NEXT >", "DELETE", "CLOSE"};
    f.setPixelSize(18);
    f.setBold(true);
    p.setFont(f);
    for (int i = 0; i < 4; ++i) {
        const QRectF r = fileViewButtonRect(i);
        const bool enabled = (i == 0) ? v.index > 0 : (i == 1) ? v.index + 1 < v.count : true;
        p.setPen(Qt::NoPen);
        p.setBrush(COL_SURFACE);
        p.drawRoundedRect(r, BTN_RADIUS, BTN_RADIUS);
        p.setPen(!enabled ? COL_HAIRLINE : (i == 2 ? COL_REC : COL_TEXT));
        p.drawText(r, Qt::AlignCenter, QString::fromLatin1(labels[i]));
    }
}

void Ui::paintRuler(QPainter& p, const UiState& s) const {
    const RulerState& rs = s.ruler;
    const QRectF panel = rulerPanelRect();

    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x0f, 0x0f, 0x12, 247));
    p.drawRect(panel);
    p.setBrush(COL_HAIRLINE);
    p.drawRect(QRectF(panel.left(), panel.top(), panel.width(), 1));

    const int n = rs.values.size();
    const int idx = qBound(0, rs.index, qMax(0, n - 1));

    QFont f = p.font();
    f.setPixelSize(13);
    f.setBold(false);
    p.setFont(f);
    p.setPen(COL_TEXT2);
    p.drawText(QRectF(16, panel.top() + 8, 300, 20), Qt::AlignVCenter | Qt::AlignLeft, up(rs.title));
    p.drawText(QRectF(panel.right() - 316, panel.top() + 8, 300, 20),
               Qt::AlignVCenter | Qt::AlignRight, QString("%1/%2").arg(idx + 1).arg(n));

    const QRectF win = rulerWindowRect();
    const double cx = win.center().x();

    f.setPixelSize(34);
    f.setBold(true);
    p.setFont(f);
    p.setPen(COL_TEXT);
    p.drawText(QRectF(cx - 200, panel.top() + 4, 400, 48), Qt::AlignCenter,
               n ? up(rs.values[idx]) : QString());

    // Кнопки шага: «в начало» и «к следующей фиксации» отличаются двойным значком.
    const bool canBack = idx > 0, canFwd = idx < n - 1;
    for (int b = 0; b < 4; ++b) {
        const QRectF r = rulerButtonRect(b);
        const bool enabled = (b < 2) ? canBack : canFwd;
        p.setPen(Qt::NoPen);
        p.setBrush(COL_SURFACE);
        p.drawRoundedRect(r, BTN_RADIUS, BTN_RADIUS);
        p.setBrush(enabled ? COL_TEXT : COL_HAIRLINE);
        const bool left = (b < 2), dbl = (b == 0 || b == 3);
        const double th = 11.0, tw = 9.0;            // половина высоты и ширина треугольника
        const double gap = 4.0;
        const int count = dbl ? 2 : 1;
        const double total = count * tw + (count - 1) * gap;
        double x = r.center().x() - total / 2;
        for (int k = 0; k < count; ++k, x += tw + gap) {
            QPointF tri[3];
            if (left) {
                tri[0] = QPointF(x + tw, r.center().y() - th);
                tri[1] = QPointF(x, r.center().y());
                tri[2] = QPointF(x + tw, r.center().y() + th);
            } else {
                tri[0] = QPointF(x, r.center().y() - th);
                tri[1] = QPointF(x + tw, r.center().y());
                tri[2] = QPointF(x, r.center().y() + th);
            }
            p.drawPolygon(tri, 3);
        }
    }

    p.save();
    p.setClipRect(win);
    const double p0 = rulerPos(rs.detents, idx);
    const int span = int(win.width() / 2 / RULER_MAJ) + 2;
    f.setPixelSize(14);
    f.setBold(true);
    p.setFont(f);
    for (int j = int(std::floor(p0)) - span; j <= int(std::ceil(p0)) + span; ++j) {
        if (j < 0 || j >= rs.detents.size())
            continue;
        const double x = cx + (j - p0) * RULER_MAJ;
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0xcf, 0xd2, 0xd8));
        p.drawRect(QRectF(x - 1, win.top() + 6, 2, 24));
        p.setBrush(COL_ACCENT);
        p.drawEllipse(QPointF(x, win.top() + 3), 3, 3);          // здесь отвечает вибромотор
        if (j + 1 < rs.detents.size()) {
            p.setBrush(QColor(0x5a, 0x5d, 0x64));
            for (double fr : {1.0 / 3.0, 2.0 / 3.0})                // две риски между крупными шагами
                p.drawRect(QRectF(x + fr * RULER_MAJ - 1, win.top() + 6, 2, 12));
        }
        // Подпись крупного шага; у указателя не рисуется — значение и так крупно сверху.
        if (std::fabs(x - cx) >= 40) {
            p.setPen(COL_TEXT2);
            p.drawText(QRectF(x - 40, win.top() + 34, 80, 20), Qt::AlignCenter,
                       up(rs.values[rs.detents[j]]));
        }
    }
    p.setPen(Qt::NoPen);
    p.setBrush(COL_ACCENT);
    p.drawRect(QRectF(cx - 1.5, win.top(), 3, win.height()));
    p.restore();
}

void Ui::paintSheet(QPainter& p, const UiState& s) const {
    // Затемняем всё позади: панель модальная, и это должно быть видно.
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 170));
    p.drawRect(QRectF(0, 0, W, H));

    const QRectF r = sheetRect();
    p.setBrush(QColor(0x18, 0x1a, 0x1e));
    p.setPen(QPen(COL_HAIRLINE, 1.0));
    p.drawRoundedRect(r, 18, 18);

    QFont f = p.font();
    f.setPixelSize(24);
    f.setBold(true);
    p.setFont(f);
    p.setPen(COL_TEXT);
    p.drawText(QRectF(r.left() + 20, r.top() + 12, r.width() - 40, 32),
               Qt::AlignVCenter | Qt::AlignLeft, up(s.sheetTitle));

    f.setPixelSize(16);
    f.setBold(false);
    p.setFont(f);
    p.setPen(COL_TEXT2);
    /* С переносом по словам. Без него длинное пояснение уходило за правый край
       панели и обрывалось на полуслове — на снимке экрана 28.07.2026 «pairing is
       needed after each power-o». Обрезанная подсказка хуже отсутствующей:
       оператор видит начало и не знает, что там дальше. Высоты в 42 точки
       хватает на две строки шрифтом в 16. */
    p.drawText(QRectF(r.left() + 20, r.top() + 46, r.width() - 40, 42),
               Qt::AlignTop | Qt::AlignLeft | Qt::TextWordWrap, up(s.sheetNote));

    for (int i = 0; i < s.sheetRows.size() && i < sheetCapacity(s); ++i) {
        const SheetRow& row = s.sheetRows[i];
        const QRectF rr = sheetRowRect(i, s);
        if (rr.isNull())
            break;
        p.setPen(Qt::NoPen);
        p.setBrush(row.highlighted ? QColor(0xff, 0x6a, 0x1a, 45) : COL_SURFACE);
        p.drawRoundedRect(rr, BTN_RADIUS, BTN_RADIUS);
        if (row.highlighted) {
            p.setPen(QPen(COL_ACCENT, 1.5));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(rr, BTN_RADIUS, BTN_RADIUS);
        }
        f.setPixelSize(s.sheetLayout == SheetLayout::Grid ? 18 : 19);
        p.setFont(f);
        p.setPen(row.enabled ? (row.highlighted ? COL_ACCENT : COL_TEXT)
                             : QColor(COL_TEXT2.red(), COL_TEXT2.green(), COL_TEXT2.blue(), 110));
        if (s.sheetLayout == SheetLayout::Grid) {
            if (!row.thumb.isNull()) {
                // Миниатюра сверху, имя под ней.
                const QRectF img = rr.adjusted(4, 4, -4, -22);
                const QImage scaled = row.thumb.scaled(
                    img.size().toSize(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
                p.drawImage(QPointF(img.center().x() - scaled.width() / 2.0,
                                    img.center().y() - scaled.height() / 2.0), scaled);
                f.setPixelSize(13);
                p.setFont(f);
                /* Имена файлов длиннее плитки: без обрезки они наползали на
                   соседние. */
                const QFontMetricsF fmt(p.font());
                p.drawText(QRectF(rr.left(), rr.bottom() - 20, rr.width(), 18),
                           Qt::AlignCenter,
                           fmt.elidedText(up(row.label), Qt::ElideMiddle, rr.width() - 6));
            } else {
                const QFontMetricsF fmv(p.font());
                p.drawText(rr, Qt::AlignCenter,
                           fmv.elidedText(up(row.label), Qt::ElideRight, rr.width() - 8));
            }
        } else {
            /* Подпись обрезается многоточием, а значение — никогда: значение и
               есть то, ради чего оператор сюда смотрит, и «1/4000s», ужатое до
               «1/40…», прочтётся как другая выдержка. Поэтому под подпись
               отдаётся то, что осталось от строки после значения. */
            const QString valueUp = up(row.value);
            const QFontMetricsF fm(p.font());
            const double valueW = valueUp.isEmpty()
                    ? 0.0 : fm.horizontalAdvance(valueUp) + 12.0;
            const QRectF labelRect = rr.adjusted(16, 0, -16 - valueW, 0);
            p.drawText(labelRect, Qt::AlignVCenter | Qt::AlignLeft,
                       fm.elidedText(up(row.label), Qt::ElideRight, labelRect.width()));
            if (!valueUp.isEmpty()) {
                p.setPen(COL_ACCENT);
                p.drawText(rr.adjusted(16, 0, -16, 0), Qt::AlignVCenter | Qt::AlignRight, valueUp);
            }
        }
    }

    auto navButton = [&](const QRectF& rr, const QString& text, bool on) {
        p.setPen(Qt::NoPen);
        p.setBrush(on ? COL_SURFACE : QColor(0x1c, 0x1e, 0x22));
        p.drawRoundedRect(rr, BTN_RADIUS, BTN_RADIUS);
        f.setPixelSize(17);
        p.setFont(f);
        p.setPen(on ? COL_TEXT : QColor(COL_TEXT2.red(), COL_TEXT2.green(), COL_TEXT2.blue(), 110));
        p.drawText(rr, Qt::AlignCenter, text);
    };
    if (s.sheetBack)
        navButton(sheetNavRect(0), "< SETTINGS", true);
    if (s.sheetPages > 1) {
        navButton(sheetNavRect(1), "< PREV", s.sheetPage > 0);
        navButton(sheetNavRect(2),
                  QString("NEXT %1/%2 >").arg(s.sheetPage + 1).arg(s.sheetPages),
                  s.sheetPage + 1 < s.sheetPages);
    }

    f.setPixelSize(15);
    p.setFont(f);
    p.setPen(COL_TEXT2);
    p.drawText(QRectF(r.left(), r.bottom() - 30, r.width(), 24),
               Qt::AlignCenter, "TAP OUTSIDE TO CLOSE");
}

void Ui::paintButton(QPainter& p, const UiButton& b, const UiState& s) const {
    /* Три правых — подписи к сенсорным клавишам аппарата, а не кнопки: рисуются
       узкой полосой с вертикальным текстом, чтобы занимать минимум места. */
    if (b.action == UiAction::Shutter || b.action == UiAction::Settings ||
        b.action == UiAction::Files) {
        const bool rec = (b.action == UiAction::Shutter) && s.recording;
        QColor c = COL_TEXT2;
        if (b.action == UiAction::Shutter)
            c = s.videoMode ? COL_REC : COL_TEXT;
        /* Упирается в правый край без отступа и скруглена только слева: подпись
           продолжает сенсорную клавишу, лежащую сразу за краем экрана. Отступ
           здесь читался бы как «отдельная экранная кнопка». */
        const QPainterPath strip = oneSidedRounded(b.rect, BTN_RADIUS, Qt::RightEdge);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 150));
        p.drawPath(strip);

        /* Обводка несёт РЕЖИМ, а не просто украшает: спуск в фото янтарный, в
           видео красный, служебные клавиши белые. Оператор скользит взглядом по
           краю экрана и видит, что сделает нажатие, не читая слова. */
        QColor border = COL_TEXT;
        if (b.action == UiAction::Shutter)
            border = s.videoMode ? COL_REC : COL_ACCENT;
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(border, rec ? 2.5 : 1.5));
        p.drawPath(openRightOutline(b.rect, BTN_RADIUS));

        /* Насечки у края здесь БЫЛА и убрана намеренно: замкнутая со всех сторон
           полоса читалась как самостоятельная экранная кнопка, а не как
           продолжение клавиши за краем панели. Открытый правый край работает
           лучше — взгляд сам уходит за экран, к железу. */

        QFont f = p.font();
        f.setPixelSize(15);
        f.setBold(rec);
        p.setFont(f);
        p.setPen(c);
        p.save();
        p.translate(b.rect.center());
        p.rotate(-90);          // вдоль края, иначе не помещается
        const QString label = b.action == UiAction::Shutter
                ? (s.videoMode ? (rec ? "STOP" : "REC") : "SHOOT")
                : (b.action == UiAction::Settings ? "SETUP" : "FILES");
        p.drawText(QRectF(-b.rect.height() / 2, -b.rect.width() / 2,
                          b.rect.height(), b.rect.width()),
                   Qt::AlignCenter, label);
        p.restore();
        return;
    }

    const bool on = b.active;
    /* Подложка ПОЛУПРОЗРАЧНАЯ: под кнопками теперь кадр, и глухой прямоугольник
       закрывал бы часть картинки насовсем. Затемнения хватает, чтобы значок
       читался на светлом фоне. */
    QColor fill = on ? QColor(COL_ACCENT.red(), COL_ACCENT.green(), COL_ACCENT.blue(), 60)
                     : QColor(0x18, 0x1a, 0x1e, 150);
    QColor line = on ? COL_ACCENT : COL_HAIRLINE;
    QColor icon = !b.enabled ? QColor(COL_TEXT2.red(), COL_TEXT2.green(), COL_TEXT2.blue(), 90)
                             : (on ? COL_ACCENT : COL_TEXT2);

    if (b.action == UiAction::Shutter) {
        /* В видео кнопка КРАСНАЯ всегда — и до записи, и во время: оператор
           должен видеть, что нажатие начнёт запись, а не снимет кадр. Форма
           показывает состояние: круг — начать, квадрат — остановить. В фото
           кнопка белая и всегда круглая. */
        const bool video = s.videoMode;
        const QColor c = video ? COL_REC : COL_TEXT;
        p.setPen(QPen(c, 2.5));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(b.rect.adjusted(2, 2, -2, -2));
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        if (video && s.recording) {
            p.drawRoundedRect(b.rect.adjusted(26, 26, -26, -26), 3, 3);   // «стоп»
        } else {
            p.drawEllipse(b.rect.adjusted(12, 12, -12, -12));
        }
        return;
    }

    p.setPen(QPen(line, 1.0));
    p.setBrush(fill);
    p.drawRoundedRect(b.rect, BTN_RADIUS, BTN_RADIUS);
    paintIcon(p, b.action, b.rect, icon);
}

void Ui::paintIcon(QPainter& p, UiAction a, const QRectF& r, const QColor& c) const {
    const QRectF g = r.adjusted(26, 26, -26, -26);   // поле значка (при кнопке 92 — 40×40, как раньше было 34×34 при 78)
    p.setPen(QPen(c, 2.0));
    p.setBrush(Qt::NoBrush);

    switch (a) {
        case UiAction::Peaking: {
            // Уголки кадрирования плюс точка — «резкость».
            const double s = g.width() * 0.32;
            p.drawLine(g.topLeft(), g.topLeft() + QPointF(s, 0));
            p.drawLine(g.topLeft(), g.topLeft() + QPointF(0, s));
            p.drawLine(g.topRight(), g.topRight() - QPointF(s, 0));
            p.drawLine(g.topRight(), g.topRight() + QPointF(0, s));
            p.drawLine(g.bottomLeft(), g.bottomLeft() + QPointF(s, 0));
            p.drawLine(g.bottomLeft(), g.bottomLeft() - QPointF(0, s));
            p.drawLine(g.bottomRight(), g.bottomRight() - QPointF(s, 0));
            p.drawLine(g.bottomRight(), g.bottomRight() - QPointF(0, s));
            p.setBrush(c);
            p.drawEllipse(g.center(), 2.5, 2.5);
            break;
        }
        case UiAction::Zebra: {
            // Косые полосы.
            p.setClipRect(g);
            for (double x = g.left() - g.height(); x < g.right(); x += 5.0)
                p.drawLine(QPointF(x, g.bottom()), QPointF(x + g.height(), g.top()));
            p.setClipping(false);
            break;
        }
        case UiAction::FalseColor: {
            // Три полосы разной «температуры».
            const double h = g.height() / 3.0;
            const QColor bands[3] = {QColor(0x33, 0x77, 0xff), QColor(0x3c, 0xc8, 0x50),
                                     QColor(0xe5, 0x39, 0x35)};
            p.setPen(Qt::NoPen);
            for (int i = 0; i < 3; ++i) {
                QColor b = bands[i];
                b.setAlpha(c == COL_ACCENT ? 255 : 150);
                p.setBrush(b);
                p.drawRect(QRectF(g.left(), g.top() + i * h, g.width(), h - 1));
            }
            break;
        }
        case UiAction::Crop: {
            // Рамка внутри рамки — «что попадёт в запись».
            p.drawRect(g);
            p.setPen(QPen(c, 1.4, Qt::DashLine));
            p.drawRect(g.adjusted(0, g.height() * 0.22, 0, -g.height() * 0.22));
            break;
        }
        case UiAction::Thirds: {
            for (int i = 1; i <= 2; ++i) {
                const double x = g.left() + g.width() * i / 3.0;
                const double y = g.top() + g.height() * i / 3.0;
                p.drawLine(QPointF(x, g.top()), QPointF(x, g.bottom()));
                p.drawLine(QPointF(g.left(), y), QPointF(g.right(), y));
            }
            break;
        }
        case UiAction::Diagonals: {
            p.drawLine(g.topLeft(), g.bottomRight());
            p.drawLine(g.topRight(), g.bottomLeft());
            break;
        }
        case UiAction::Settings: {
            p.drawEllipse(g.center(), g.width() * 0.22, g.width() * 0.22);
            for (int i = 0; i < 6; ++i) {
                const double ang = i * M_PI / 3.0;
                const QPointF d(std::cos(ang), std::sin(ang));
                p.drawLine(g.center() + d * (g.width() * 0.30),
                           g.center() + d * (g.width() * 0.48));
            }
            break;
        }
        case UiAction::Files: {
            QRectF f = g.adjusted(0, 2, 0, -2);
            p.drawRect(f);
            p.drawLine(QPointF(f.left(), f.top() + f.height() / 3),
                       QPointF(f.right(), f.top() + f.height() / 3));
            break;
        }
        default:
            break;
    }
}

/* Значки радиомодулей ПРИБОРА. Три состояния читаются формой и цветом:
     выключен  — серый и перечёркнутый;
     включён   — серый контур без заливки: модуль жив, связи нет;
     связь     — белый, заполненный.
   Смысл среднего состояния не косметический: залипшее радио выглядит именно
   так, и по экрану сразу видно, что виноват прибор, а не камера.

   Рисунок центрируется по ЧЕРНИЛАМ на линии BAR_CY, а не по рамке значка: у
   Wi-Fi дуги и точка занимают нижнюю часть рамки, и по рамке он стоял почти на
   2 точки ниже остальных элементов строки. */
double Ui::paintRadio(QPainter& p, double rightX, RadioState st, bool isWifi) const {
    const double w = isWifi ? 23.0 : 12.2;
    const QRectF g(rightX - w, BAR_CY - 10.0, w, 20.0);
    const QColor c = st == RadioState::Linked ? COL_TEXT : COL_TEXT2;

    p.setBrush(Qt::NoBrush);
    if (isWifi) {
        /* Три дуги и точка. При «связь есть» дуги толще — заливкой дуги не
           показать, а разница в толщине заметна и на солнце. Точка стоит так,
           чтобы середина рисунка (от верха внешней дуги до низа точки) легла на
           BAR_CY: внешняя дуга r=14 уходит вверх, точка радиусом 1,8 — вниз. */
        const double pw = st == RadioState::Linked ? 2.4 : 1.4;
        const double dotY = BAR_CY + (14.0 + pw / 2 - 1.8) / 2.0;
        p.setPen(QPen(c, pw));
        for (int i = 0; i < 3; ++i) {
            const double r = 4.0 + i * 5.0;
            p.drawArc(QRectF(g.center().x() - r, dotY - r, r * 2, r * 2),
                      35 * 16, 110 * 16);
        }
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawEllipse(QPointF(g.center().x(), dotY), 1.8, 1.8);
    } else {
        // Руна Bluetooth: два треугольника, сходящиеся на вертикали.
        const double cx = g.center().x(), top = BAR_CY - 9.0, bot = BAR_CY + 9.0;
        const double dx = 5.0;
        p.setPen(QPen(c, st == RadioState::Linked ? 2.2 : 1.4));
        p.drawLine(QPointF(cx, top), QPointF(cx, bot));
        p.drawLine(QPointF(cx, top), QPointF(cx + dx, top + (bot - top) * 0.27));
        p.drawLine(QPointF(cx + dx, top + (bot - top) * 0.27), QPointF(cx - dx, bot - (bot - top) * 0.27));
        p.drawLine(QPointF(cx, bot), QPointF(cx + dx, bot - (bot - top) * 0.27));
        p.drawLine(QPointF(cx + dx, bot - (bot - top) * 0.27), QPointF(cx - dx, top + (bot - top) * 0.27));
    }

    if (st == RadioState::Off) {
        // Перечёркивание — единственный способ показать «выключен» без подписи.
        p.setPen(QPen(COL_TEXT2, 1.6));
        p.drawLine(g.topRight() + QPointF(-2, 2), g.bottomLeft() + QPointF(2, -2));
    }
    return g.left();
}

/* Заряд: значок владельца и ВОСЕМЬ сегментов, числа нет. Камера и прибор рисуются
   одинаково (так строка устойчива), но считаются по-разному: камера отдаёт заряд
   четвертями (по словам владельца; в коде не проверено) — два сегмента на
   четверть, прибор отдаёт точное значение — округление до 1/8.

   Ширина блока (значок 20 + 6 + шкала 54 = 80) от заряда не зависит. Если заряд
   камеры неизвестен (percent < 0), место РЕЗЕРВИРУЕТСЯ и ничего не рисуется:
   иначе соседние элементы прыгали бы при каждом подключении. Возвращает левую
   границу блока. */
double Ui::paintBattery(QPainter& p, double rightX, int percent,
                        bool trusted, bool isCamera) const {
    const double iconW = 20.0, iconGap = 6.0, segW = 5.0, segGap = 2.0, segH = 12.0;
    const int nSeg = 8;
    const double segsW = nSeg * segW + (nSeg - 1) * segGap;
    const double left = rightX - (iconW + iconGap + segsW);
    if (percent < 0)
        return left;

    const int shown = qBound(0, percent, 100);
    int lit = isCamera ? qBound(0, int(std::lround(shown / 25.0)) * 2, nSeg)
                       : qBound(0, int(std::lround(shown / 12.5)), nSeg);
    /* Не пусто, пока заряд не нуль: 8% не должны выглядеть как «села совсем». */
    if (shown > 0 && lit == 0)
        lit = 1;
    /* Полный заряд — БЕЗ цвета (белые сегменты): цвет на кадре тянет взгляд,
       хотя сообщать нечего. Окрашиваем только то, что требует внимания:
       оранжевый до 30%, красный до 15%. */
    const bool low = trusted && shown <= 15;
    const QColor fill = low ? COL_REC : (shown <= 30 ? COL_ACCENT : COL_TEXT);

    p.setPen(Qt::NoPen);
    for (int i = 0; i < nSeg; ++i) {
        p.setBrush(i < lit ? fill : COL_HAIRLINE);
        p.drawRect(QRectF(left + iconW + iconGap + i * (segW + segGap),
                          BAR_CY - segH / 2, segW, segH));
    }

    /* Значок владельца: камера — корпус с объективом, монитор — экран на
       подставке. Линиями, без наклонных (наклонная линия на freedreno
       заливает всю область, см. историю диагоналей). */
    const QRectF box(left, BAR_CY - 8.0, iconW, 16.0);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(COL_TEXT2, 1.6));
    if (isCamera) {
        p.drawRoundedRect(QRectF(box.left() + 1, box.top() + 2, 18, 12), 2, 2);
        p.drawEllipse(QPointF(box.left() + 10, box.top() + 8), 3.4, 3.4);
    } else {
        p.drawRoundedRect(QRectF(box.left() + 1, box.top() + 1, 18, 11), 1.5, 1.5);
        p.drawLine(QPointF(box.left() + 10, box.top() + 12), QPointF(box.left() + 10, box.top() + 15));
        p.drawLine(QPointF(box.left() + 7, box.top() + 15), QPointF(box.left() + 13, box.top() + 15));
    }
    return left;
}

/* Вкладка, прижатая к левому краю: прямой верх и левый край, скруглён только
   правый нижний угол. */
static QPainterPath dockedLeft(const QRectF& r, double radius) {
    QPainterPath path;
    const double d = radius * 2.0;
    path.moveTo(r.topLeft());
    path.lineTo(r.topRight());
    path.lineTo(r.right(), r.bottom() - radius);
    path.arcTo(QRectF(r.right() - d, r.bottom() - d, d, d), 0, -90);
    path.lineTo(r.bottomLeft());
    path.closeSubpath();
    return path;
}

/* Лента потока: максимальный разрыв между кадрами по последним секундам, порог
   100 мс пунктиром, выбросы выше порога оранжевые. При плохой связи рамка
   оранжевая и слева штриховая кромка («опасная» полоса). При записи лента
   тускнеет: камера сама роняет поток до ~8 к/с, это норма, а не тревога.

   Ряд рисуется ЗАЛИВКОЙ тонких четырёхугольников, а не линиями: наклонная линия
   в GL-движке Qt на freedreno заливает всю область (см. историю диагоналей). */
static void paintScope(QPainter& p, const QRectF& r, const QVector<int>& trace,
                       bool recording, bool unstable) {
    /* Порог 100 мс, шкала до 200: на живом потоке 31 к/с (замер 25.10.2026, 60
       секунд журнала) пик разрыва за секунду в норме 46-78 мс, и порог 50 мс
       из прежнего индикатора лежал ровно на этой «норме» — лента была сплошь в
       оранжевых точках. Три кадра подряд (100 мс) — уже настоящий провал. */
    const double maxMs = 200.0, thresholdMs = 100.0;
    const int window = 40;
    p.save();
    p.setOpacity(recording ? 0.35 : 1.0);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x08, 0x08, 0x0a));
    p.drawRect(r);

    const QRectF in = r.adjusted(3, 3, -3, -3);
    auto yOf = [&](double v) { return in.bottom() - qMin(v, maxMs) / maxMs * in.height(); };

    QPen dash(QColor(0xff, 0x6a, 0x1a, 128), 1.0);
    dash.setDashPattern({3.0, 3.0});
    p.setPen(dash);
    p.drawLine(QPointF(in.left(), yOf(thresholdMs)), QPointF(in.right(), yOf(thresholdMs)));

    const int n = qMin(int(trace.size()), window);
    const double step = in.width() / (window - 1);
    QVector<QPointF> pts;
    for (int i = 0; i < n; ++i)
        pts.push_back(QPointF(in.right() - (n - 1 - i) * step,
                              yOf(trace[trace.size() - n + i])));
    p.setPen(Qt::NoPen);
    p.setBrush(COL_TEXT);
    for (int i = 1; i < pts.size(); ++i) {
        const QPointF d = pts[i] - pts[i - 1];
        const double len = std::hypot(d.x(), d.y());
        if (len < 0.01)
            continue;
        const QPointF nrm(-d.y() / len * 0.6, d.x() / len * 0.6);
        const QPointF quad[4] = {pts[i - 1] + nrm, pts[i] + nrm, pts[i] - nrm, pts[i - 1] - nrm};
        p.drawPolygon(quad, 4);
    }
    p.setBrush(COL_ACCENT);
    for (int i = 0; i < n; ++i)
        if (trace[trace.size() - n + i] > thresholdMs)
            p.drawEllipse(pts[i], 1.8, 1.8);

    const bool hazard = unstable && !recording;
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(hazard ? COL_ACCENT : COL_HAIRLINE, 1.0));
    p.drawRect(r.adjusted(0.5, 0.5, -0.5, -0.5));
    if (hazard) {
        p.setClipRect(QRectF(r.left(), r.top(), 8, r.height()));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0));
        p.drawRect(QRectF(r.left(), r.top(), 8, r.height()));
        p.setBrush(COL_ACCENT);
        const double h = r.height();
        for (double c = r.left() - h; c < r.left() + 8; c += 6.0) {
            const QPointF stripe[4] = {QPointF(c, r.bottom()), QPointF(c + 3, r.bottom()),
                                       QPointF(c + 3 + h, r.top()), QPointF(c + h, r.top())};
            p.drawPolygon(stripe, 4);
        }
    }
    p.restore();
}

void Ui::paintTopBar(QPainter& p, const UiState& s) const {
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 150));
    p.drawRect(QRectF(0, 0, W, TOPBAR));

    /* Три вкладки, ОДИН язык: тёмная плашка, а включённое отмечено цветной
       нижней кромкой 4 pt (связь — по состоянию, фото — оранжевая, видео —
       красная); включённый текст белый, выключенный серый. Заливка и обводка у
       разных вкладок раньше различались и путали. Все три прижаты к верхнему
       краю и скруглены только снизу: «свисают» от края — тянуться к кнопке.
       Текст центрируется в теле вкладки (над кромкой), то есть на BAR_CY. */
    auto tab = [&](const QPainterPath& path, const QRectF& rect, const QString& text,
                   bool on, const QColor& edge, bool bold, bool leftAlign) {
        p.setPen(Qt::NoPen);
        p.setBrush(COL_SURFACE);
        p.drawPath(path);
        if (on) {
            p.save();
            p.setClipPath(path);
            p.setBrush(edge);
            p.drawRect(QRectF(rect.left(), TOPBAR - BAR_EDGE, rect.width(), BAR_EDGE));
            p.restore();
        }
        QFont ft = p.font();
        ft.setPixelSize(int(FONT_MODE));
        ft.setBold(bold);
        p.setFont(ft);
        p.setPen(on ? COL_TEXT : COL_TEXT2);
        if (leftAlign)
            p.drawText(QRectF(rect.left() + 20, 0, rect.width() - 30, BAR_BODY),
                       Qt::AlignVCenter | Qt::AlignLeft, text);
        else
            p.drawText(QRectF(rect.left(), 0, rect.width(), BAR_BODY), Qt::AlignCenter, text);
    };

    /* Связь: надпись на вкладке — ДЕЙСТВИЕ, которое по ней случится, цвет кромки
       — СОСТОЯНИЕ. Когда связи нет и не пытались (Off), вкладка выглядит как
       выключенная: серый текст, без кромки. */
    const QColor linkColor = s.link == LinkState::On
            ? QColor(0x3c, 0xc8, 0x50)
            : (s.link == LinkState::Failed ? COL_REC : COL_ACCENT);
    tab(dockedLeft(m_statusChip, BTN_RADIUS), m_statusChip, up(s.statusText),
        s.link != LinkState::Off, linkColor, false, true);
    tab(oneSidedRounded(m_modePhoto, BTN_RADIUS, Qt::TopEdge), m_modePhoto, "PHOTO",
        !s.videoMode, COL_ACCENT, true, false);
    tab(oneSidedRounded(m_modeVideo, BTN_RADIUS, Qt::TopEdge), m_modeVideo, "VIDEO",
        s.videoMode, COL_REC, true, false);

    /* Метка кнопки питания: короткий красный борт, тоже от верхнего края и тоже
       под своей кнопкой. Красный и без подписи намеренно — это не орган
       управления кадром, а предупреждение: здесь выключение. */
    p.setPen(Qt::NoPen);
    p.setBrush(COL_REC);
    p.drawPath(oneSidedRounded(QRectF(PWR_X0, 0, PWR_X1 - PWR_X0, PWR_MARK_H),
                               4, Qt::TopEdge));

    /* Диагностика потока вокруг метки питания, на одной линии с остальным:
       лента — ПОД меткой (x 530…635, y 9…42; сверху её «держит» метка, снизу
       она вровень с телом вкладок), FPS — слева от ленты, проблемы — справа.
       Время декодирования из строки убрано: это диагностика разработчика. */
    if (s.connected) {
        paintScope(p, QRectF(PWR_X0, 9, PWR_X1 - PWR_X0, BAR_BODY - 9), s.gapTrace,
                   s.recording, s.linkUnstable);

        QFont fd = p.font();
        fd.setPixelSize(17);
        fd.setBold(false);
        p.setFont(fd);
        p.setPen(COL_TEXT2);
        p.drawText(QRectF(PWR_X0 - 125, 0, 110, BAR_BODY),
                   Qt::AlignVCenter | Qt::AlignRight, QString("%1 FPS").arg(s.fps));

        /* Потери — только когда они есть, каждая своим цветом: ноль в поле —
           шум, который перестают замечать, а появившееся число должно бросаться
           в глаза. */
        double lx = PWR_X1 + 16;
        const double lgap = 12.0;
        auto loss = [&](const QString& text, const QColor& color) {
            p.setPen(color);
            p.drawText(QRectF(lx, 0, 200, BAR_BODY), Qt::AlignVCenter | Qt::AlignLeft, text);
            lx += p.fontMetrics().horizontalAdvance(text) + lgap;
        };
        if (s.lostNetwork > 0)
            loss(QString("NET %1").arg(s.lostNetwork), COL_ACCENT);
        if (s.lostLocal > 0)
            loss(QString("OURS %1").arg(s.lostLocal), COL_REC);
    }

    /* Правый блок БЕЗ подложки: только расстояния, единица 6 pt. Справа налево:
       поле 12, заряд прибора, 18, заряд камеры, 24 с риской посередине, Bluetooth,
       12, Wi-Fi. Группы «радио» и «заряды» читаются по воздуху и по тонкой риске.
       Заряд камеры, если он неизвестен, оставляет пустое место (ширина блока
       постоянна). */
    double bx = W - MARGIN;
    bx = paintBattery(p, bx, s.monitorBattery, s.monitorBatteryTrusted, false);
    bx = paintBattery(p, bx - 18, s.batteryPercent, true, true);
    p.setPen(Qt::NoPen);
    p.setBrush(COL_HAIRLINE);
    p.drawRect(QRectF(bx - 12 - 0.5, BAR_CY - 11, 1, 22));
    bx = paintRadio(p, bx - 24, s.bluetooth, false);
    bx = paintRadio(p, bx - 12, s.wifi, true);
}

void Ui::paintGuides(QPainter&, const UiState&, const QRectF&) const {
    // Сетки рисуются в MonitorWindow поверх кадра: там известен его точный
    // прямоугольник после вписывания.
}
