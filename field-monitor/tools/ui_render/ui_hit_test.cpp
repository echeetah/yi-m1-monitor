/* Проверка Ui::hit без прибора: недоступная строка панели не должна закрывать
   панель (дефект D15 из отчёта DeepSeek). Сканирует экран и считает, какие
   действия возвращает hit().

   Сборка рядом с ui_render (см. README.md):
       g++ -std=c++17 -fPIC ui_hit_test.cpp Ui.cpp -o ui_hit_test $(pkg-config --cflags --libs Qt6Gui) */
#include <QGuiApplication>
#include <QMap>
#include <cstdio>
#include "Ui.h"
#include "Settings.h"
#include "Detents.h"

static QMap<int, int> scan(const Ui& ui, const UiState& s) {
    QMap<int, int> counts;
    for (int y = 0; y < int(Ui::H); y += 2)
        for (int x = 0; x < int(Ui::W); x += 2)
            counts[int(ui.hit(QPointF(x, y), s))]++;
    return counts;
}

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    Ui ui;
    int fails = 0;
    auto check = [&](bool ok, const char* what) {
        std::printf("%s  %s\n", ok ? "OK  " : "FAIL", what);
        if (!ok) ++fails;
    };

    UiState s;
    s.sheet = UiSheet::Settings;
    s.sheetRows = {{"a", "1", true, false}, {"b", "2", false, false}, {"c", "3", true, false}};
    const auto withDisabled = scan(ui, s);
    check(withDisabled.value(int(UiAction::SheetRow0)) > 0, "включённая строка 0 попадается");
    check(withDisabled.value(int(UiAction::SheetRow2)) > 0, "включённая строка 2 попадается");
    check(withDisabled.value(int(UiAction::SheetRow1)) == 0, "недоступная строка 1 не возвращает действие");
    check(withDisabled.value(int(UiAction::None)) > 0,
          "касание по недоступной строке возвращает None, а не закрывает панель");

    s.sheetRows[1].enabled = true;
    const auto allEnabled = scan(ui, s);
    check(allEnabled.value(int(UiAction::SheetRow1)) > 0, "строка 1 после включения попадается");

    /* Закрытие — только за пределами панели: точка между строками внутри панели
       не закрывает, точка вне панели закрывает. */
    {
        UiState c;
        c.sheet = UiSheet::Settings;
        c.sheetRows = {{"a", "1", true, false}, {"b", "2", true, false}};
        const auto counts = scan(ui, c);
        check(counts.value(int(UiAction::SheetClose)) > 0, "за пределами панели панель закрывается");
        check(counts.value(int(UiAction::None)) > 0, "между строками внутри панели ничего не происходит");
        check(ui.hit(QPointF(5, 5), c) == UiAction::SheetClose, "угол экрана (вне панели) закрывает");
        check(ui.hit(QPointF(640, 640), c) != UiAction::SheetClose,
              "нижняя часть панели (подсказка) не закрывает");
    }

    /* Фиксации линейки: число совпадает с tools/detents.py / design/DETENTS.md. */
    {
        auto count = [](const char* f) {
            return Detents::indices(f, Settings::find(f)->values).size();
        };
        check(count("ShutterSpeed") == 19, "выдержка: 19 крупных шагов");
        check(count("Fnumber") == 11, "диафрагма: 11 крупных шагов");
        check(count("EV") == 11, "EV: 11 крупных шагов");
        check(count("ISOSetting") == 9, "ISO: 9 крупных шагов");
        check(count("WB") == 20, "баланс белого: 20 крупных шагов");
        check(count("VAVol") == 5, "громкость микрофона: 5 крупных шагов");
        const auto d = Detents::indices("ShutterSpeed", Settings::find("ShutterSpeed")->values);
        const QStringList& v = Settings::find("ShutterSpeed")->values;
        check(d.size() > 2 && v[d.first()] == "60s" && v[d.last()] == "1/4000s",
              "выдержка: фиксации от 60s до 1/4000s");
    }

    /* Линейка: кнопки шага, панель ничего не делает, нажатие выше неё закрывает. */
    {
        UiState r;
        r.sheet = UiSheet::Settings;
        r.ruler.active = true;
        r.ruler.values = {"a", "b", "c"};
        r.ruler.detents = {0, 2};
        const auto counts = scan(ui, r);
        check(counts.value(int(UiAction::RulerBigPrev)) > 0 && counts.value(int(UiAction::RulerPrev)) > 0 &&
              counts.value(int(UiAction::RulerNext)) > 0 && counts.value(int(UiAction::RulerBigNext)) > 0,
              "линейка: четыре кнопки шага попадаются");
        check(ui.hit(QPointF(640, 300), r) == UiAction::SheetClose, "линейка: нажатие по кадру выше панели закрывает");
        check(ui.hit(QPointF(640, 640), r) == UiAction::RulerDrag, "линейка: касание в окне шкалы начинает смахивание");
        check(ui.hit(QPointF(640, 580), r) == UiAction::None, "линейка: нажатие на заголовке панели ничего не делает");
    }

    /* Смахивание: положение значения на шкале монотонно, и обратное отображение
       возвращает то же значение — иначе палец «пропускал» бы значения. */
    for (const char* f : {"ShutterSpeed", "WB", "ISOSetting", "Fnumber", "EV"}) {
        const Settings::Item* it = Settings::find(f);
        RulerState rs;
        rs.active = true;
        rs.values = it->values;
        rs.detents = Detents::indices(f, it->values);
        bool mono = true, roundTrip = true;
        for (int i = 0; i < rs.values.size(); ++i) {
            if (i > 0 && !(Ui::rulerPos(rs.detents, i) > Ui::rulerPos(rs.detents, i - 1)))
                mono = false;
            if (Ui::rulerIndexAt(rs, Ui::rulerPos(rs.detents, i)) != i)
                roundTrip = false;
        }
        char msg[96];
        std::snprintf(msg, sizeof msg, "%s: положения значений монотонны", f);
        check(mono, msg);
        std::snprintf(msg, sizeof msg, "%s: положение → значение возвращает то же значение", f);
        check(roundTrip, msg);
    }

    /* Просмотр файла: четыре кнопки; касание по картинке ничего не делает и не закрывает. */
    {
        UiState v;
        v.sheet = UiSheet::Files;
        v.view.active = true;
        v.view.index = 1;
        v.view.count = 3;
        const auto counts = scan(ui, v);
        check(counts.value(int(UiAction::FileViewPrev)) > 0 && counts.value(int(UiAction::FileViewNext)) > 0 &&
              counts.value(int(UiAction::FileViewDelete)) > 0 && counts.value(int(UiAction::FileViewClose)) > 0,
              "просмотр: четыре кнопки попадаются");
        check(ui.hit(QPointF(640, 300), v) == UiAction::None, "просмотр: касание по картинке ничего не делает");
        check(counts.value(int(UiAction::SheetClose)) == 0, "просмотр: нажатие мимо не закрывает панель");
    }

    /* Зоны нажатия шире видимого: касание чуть за краем плашки попадает в неё. */
    {
        UiState q;
        q.connected = true;
        // Быстрые настройки: 136×54 у нижнего края, центр ряда на x=640; ISO левее.
        check(ui.hit(QPointF(500, 660), q) == UiAction::QuickIso, "быстрая настройка ISO: касание внутри плашки");
        check(ui.hit(QPointF(500, 650), q) == UiAction::QuickIso, "быстрая настройка ISO: касание выше плашки на 6 pt");
        check(ui.hit(QPointF(500, 718), q) == UiAction::QuickIso, "быстрая настройка ISO: касание ниже плашки у самого края");
        check(ui.hit(QPointF(80, 54), q) == UiAction::OpenConnection, "вкладка связи: касание на 8 pt ниже неё");
        check(ui.hit(QPointF(230, 54), q) == UiAction::ModePhoto, "вкладка PHOTO: касание на 8 pt ниже неё");
        check(ui.hit(QPointF(340, 54), q) == UiAction::ModeVideo, "вкладка VIDEO: касание на 8 pt ниже неё");
    }

    std::printf(fails ? "\nПРОВАЛЕНО: %d\n" : "\nвсе проверки пройдены\n", fails);
    return fails ? 1 : 0;
}
