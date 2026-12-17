#!/usr/bin/env python3
"""Замер вертикальных центров элементов верхней строки по ПИКСЕЛЯМ рендера
ui_render (масштаб 1:1). Центр = (первая строка чернил + последняя + 1) / 2.

    python3 tools/measure_topbar.py tools/ui_render/out/99_measure_topbar.png

Цель по спецификации (DESIGN_DECISIONS.md, раздел 10): все элементы на линии
y=21,0; лента потока — блок 9…42 с центром 25,5 (под красной меткой питания).
"""
import statistics
import sys
from PIL import Image

# имя, x0, x1, y0, y1, ожидаемый центр
REGIONS = [
    ("текст «DISCONNECT»", 20, 150, 0, 42, 21.0),
    ("текст «PHOTO»", 190, 280, 0, 42, 21.0),
    ("текст «VIDEO»", 295, 385, 0, 42, 21.0),
    ("текст FPS", 405, 516, 0, 42, 21.0),
    ("текст NET/OURS", 650, 800, 0, 42, 21.0),
    ("лента (рамка)", 530, 636, 7, 46, 25.5),
    ("значок Wi-Fi", 1012, 1046, 0, 42, 21.0),
    ("значок Bluetooth", 1049, 1068, 0, 42, 21.0),
    ("риска-разделитель", 1076, 1082, 0, 46, 21.0, 25),
    ("значок камеры", 1088, 1112, 0, 42, 21.0),
    ("сегменты камеры", 1114, 1171, 0, 42, 21.0),
    ("значок монитора", 1186, 1212, 0, 42, 21.0),
    ("сегменты монитора", 1214, 1269, 0, 42, 21.0),
]
THRESH = 60


def luma(px):
    return 0.299 * px[0] + 0.587 * px[1] + 0.114 * px[2]


def measure(img, x0, x1, y0, y1, thresh=THRESH):
    ref = []
    for x in range(x0, x1):
        ref.append(luma(img.getpixel((x, y0))))
    bg = statistics.median(ref)
    rows = []
    for y in range(y0, y1):
        if any(abs(luma(img.getpixel((x, y))) - bg) > thresh for x in range(x0, x1)):
            rows.append(y)
    if not rows:
        return None
    return (rows[0] + rows[-1] + 1) / 2.0, rows[0], rows[-1]


def main():
    img = Image.open(sys.argv[1]).convert("RGB")
    worst = 0.0
    print(f"{'элемент':24} {'центр':>7} {'цель':>6} {'откл.':>6}   строки")
    for reg in REGIONS:
        name, x0, x1, y0, y1, want = reg[:6]
        m = measure(img, x0, x1, y0, y1, *(reg[6:] or ()))
        if m is None:
            print(f"{name:24} {'нет чернил':>7}")
            continue
        c, a, b = m
        d = c - want
        worst = max(worst, abs(d))
        print(f"{name:24} {c:7.1f} {want:6.1f} {d:+6.1f}   {a}…{b}")
    print(f"наибольшее отклонение: {worst:.1f} pt")


if __name__ == "__main__":
    main()
