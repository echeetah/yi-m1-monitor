#!/usr/bin/env python3
"""
Разбирает каталог настроек (app/monitor/Settings.h) и по ЗНАЧЕНИЯМ камеры
предлагает, где у каждой настройки стоят «крупные шаги» (фиксации), на которых
вибромотор может отдавать щелчок, и какой тип выбора подходит.

Ничего не придумывает сверх списка значений: правило фиксации выводится из
самих чисел (полные ступени экспозиции, целые EV, кратные 500 К и т. п.).

    python3 tools/detents.py > design/DETENTS.md
"""
import math
import re
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent / "app/monitor/Settings.h"
ITEM = re.compile(r'\{"(\w+)",\s*"([^"]+)",\s*"(\w+)",\s*"(\w+)",\s*\{([^}]*)\}\}')


def load():
    items = []
    for m in ITEM.finditer(SRC.read_text(encoding="utf-8")):
        key, label, _cmd, _meta, vals = m.groups()
        items.append((key, label, re.findall(r'"([^"]*)"', vals)))
    return items


def shutter_seconds(v):
    if v in ("TIME", "BULB"):
        return None
    v = v.rstrip("s")
    if v.startswith("1/"):
        return 1.0 / float(v[2:])
    return float(v)


def near_int(x, tol=0.17):
    return abs(x - round(x)) <= tol


def detents(key, vals):
    """Возвращает (тип выбора, правило, индексы фиксаций)."""
    n = len(vals)
    if key == "ShutterSpeed":
        idx = []
        for i, v in enumerate(vals):
            t = shutter_seconds(v)
            if t and near_int(math.log2(t)):
                idx.append(i)
        return "линейка", "полная ступень выдержки (кратно 2 по времени), между ними треть ступени", idx
    if key == "Fnumber":
        idx = [i for i, v in enumerate(vals) if near_int(2 * math.log2(float(v)))]
        return "линейка", "полная ступень диафрагмы (кратно √2), между ними треть ступени", idx
    if key == "EV":
        idx = [i for i, v in enumerate(vals) if abs(float(v) - round(float(v))) < 1e-9]
        return "линейка", "целое значение EV, между ними треть ступени", idx
    if key == "ISOSetting":
        idx = [i for i, v in enumerate(vals) if v != "Auto"]
        return "линейка", "каждое значение — уже полная ступень; Auto отдельно слева", idx
    if key == "WB":
        k = [(i, int(v)) for i, v in enumerate(vals) if v.isdigit()]
        lo, hi = k[0][1], k[-1][1]
        idx = []
        for target in range((lo + 499) // 500 * 500, hi + 1, 500):
            idx.append(min(k, key=lambda iv: abs(iv[1] - target))[0])
        idx = sorted(set(idx))
        return "пресеты плитками + линейка кельвинов", "ближайшее значение к каждым 500 К; шаг линейки меняется (50/100/200/500)", idx
    if key == "VAVol":
        return "линейка", "каждое значение", list(range(n))
    if n <= 9:
        return "плитки на одном экране", "фиксаций нет, выбор касанием", []
    return "сетка со страницами", "как сейчас", []


def wb_steps(vals):
    k = [int(v) for v in vals if v.isdigit()]
    steps = {}
    for a, b in zip(k, k[1:]):
        steps.setdefault(b - a, []).append(a)
    return steps


def main():
    items = load()
    if not items:
        sys.exit("каталог настроек не разобран")
    print("# Фиксации и тип выбора по значениям камеры\n")
    print("Построено скриптом `tools/detents.py` из `app/monitor/Settings.h`: число значений и")
    print("правила берутся из самих списков. `Крупный шаг` = переход к следующей фиксации.\n")
    print("| параметр | значений | тип выбора | правило фиксации | фиксаций | касаний «+1» от края до края | касаний крупными шагами |")
    print("|---|---|---|---|---|---|---|")
    for key, label, vals in items:
        kind, rule, idx = detents(key, vals)
        n = len(vals)
        big = (len(idx) - 1) if idx else 0
        print(f"| {label} ({key}) | {n} | {kind} | {rule} | {len(idx)} | {n - 1} | {big if idx else '-'} |")
    for key, label, vals in items:
        if key == "WB":
            print("\n## Баланс белого: шаг по кельвинам неравномерный\n")
            print("| шаг, К | с какого значения (К) | сколько значений подряд |")
            print("|---|---|---|")
            steps = wb_steps(vals)
            for st in sorted(steps):
                print(f"| {st} | {min(steps[st])} … {max(steps[st])} | {len(steps[st])} |")
    print("\n## Допущения\n")
    print("- Допуск «полной ступени» 0,17 ступени: в списках камеры значения округлены")
    print("  (например, 1/1.3s, 1/1.6s), точного равенства степеням двойки нет.")
    print("- Вибромотор аппарата — вращающийся, не линейный: форма отклика не меняется,")
    print("  регулируется только длительность (20–50 мс). Подробнее — `Haptics.cpp`.")


if __name__ == "__main__":
    main()
