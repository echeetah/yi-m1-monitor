#pragma once
#include <QString>
#include <QStringList>
#include <QVector>
#include <algorithm>
#include <cmath>

/*
 * Фиксации («крупные шаги») линейки выбора значения.
 *
 * Линейка заменяет постраничную сетку для упорядоченных настроек. Между
 * соседними крупными шагами рисуются две короткие риски; крупные — длинные
 * метки с подписью, и на них вибромотор отвечает щелчком.
 *
 * Правила выведены из САМИХ списков значений камеры (Settings.h), а не из
 * вкуса, и совпадают со скриптом tools/detents.py (его же таблица —
 * design/DETENTS.md):
 *   выдержка — полная ступень (время кратно 2); TIME и BULB фиксаций не имеют;
 *   диафрагма — полная ступень (кратно √2);
 *   EV — целые значения;
 *   ISO — каждое значение, кроме Auto;
 *   баланс белого — ближайшее значение к каждым 500 К;
 *   громкость микрофона — каждое значение.
 * Допуск «полной ступени» 0,17 ступени: в списках камеры значения округлены
 * (1/1.3s, 1/1.6s), точного равенства степеням двойки нет.
 */
namespace Detents {

inline bool usesRuler(const QString& field) {
    return field == "ShutterSpeed" || field == "Fnumber" || field == "EV" ||
           field == "ISOSetting" || field == "WB" || field == "VAVol";
}

inline bool nearInt(double x, double tol = 0.17) {
    return std::fabs(x - std::round(x)) <= tol;
}

/* Индексы фиксаций в списке значений, по возрастанию. */
inline QVector<int> indices(const QString& field, const QStringList& vals) {
    QVector<int> out;
    const int n = vals.size();
    if (field == "ShutterSpeed") {
        for (int i = 0; i < n; ++i) {
            QString v = vals[i];
            if (v == "TIME" || v == "BULB")
                continue;
            if (v.endsWith('s'))
                v.chop(1);
            double t = 0;
            if (v.startsWith("1/")) {
                const double d = v.mid(2).toDouble();
                if (d <= 0) continue;
                t = 1.0 / d;
            } else {
                t = v.toDouble();
            }
            if (t > 0 && nearInt(std::log2(t)))
                out.push_back(i);
        }
    } else if (field == "Fnumber") {
        for (int i = 0; i < n; ++i) {
            const double f = vals[i].toDouble();
            if (f > 0 && nearInt(2.0 * std::log2(f)))
                out.push_back(i);
        }
    } else if (field == "EV") {
        for (int i = 0; i < n; ++i) {
            const double v = vals[i].toDouble();
            if (std::fabs(v - std::round(v)) < 1e-9)
                out.push_back(i);
        }
    } else if (field == "ISOSetting") {
        for (int i = 0; i < n; ++i)
            if (vals[i] != "Auto")
                out.push_back(i);
    } else if (field == "WB") {
        QVector<QPair<int, int>> k;        // (индекс, кельвины)
        for (int i = 0; i < n; ++i) {
            bool ok = false;
            const int kelvin = vals[i].toInt(&ok);
            if (ok)
                k.push_back({i, kelvin});
        }
        if (!k.isEmpty()) {
            const int lo = k.first().second, hi = k.last().second;
            for (int target = (lo + 499) / 500 * 500; target <= hi; target += 500) {
                int best = k.first().first, bestD = 1 << 30;
                for (const auto& e : k) {
                    const int d = std::abs(e.second - target);
                    if (d < bestD) { bestD = d; best = e.first; }
                }
                out.push_back(best);
            }
            std::sort(out.begin(), out.end());
            out.erase(std::unique(out.begin(), out.end()), out.end());
        }
    } else if (field == "VAVol") {
        for (int i = 0; i < n; ++i)
            out.push_back(i);
    }
    return out;
}

} // namespace Detents
