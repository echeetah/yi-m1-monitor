#!/usr/bin/env python3
"""
Измеряет РЕАЛЬНУЮ ёмкость аккумулятора Lenovo S60-A интегрированием зарядного тока.

Зачем: телефон не может сообщить свою ёмкость. Топливомер MAX17058 — вольтметрический
(ModelGauge), он оценивает заряд по напряжению и в принципе не считает кулоны, поэтому
charge_full_design/cycle_count у него отсутствуют. Единственное число о ёмкости в системе —
`qcom,fcc-mah = 1500` из профиля `palladium_1500mah`, но "palladium" это имя эталонной
батареи с отладочной платы Qualcomm, то есть запасной профиль, а не паспорт этого аппарата.

Метод: пока телефон заряжается, раз в 30 с читаем ток и уровень заряда, накапливаем
ампер-часы. Пройдя от текущего процента до 100%, получаем заряд, влитый в этот интервал;
делим на долю интервала — выходит полная ёмкость.

Точность: оценочная, ±20%. Драйвер может отдавать ток на входе зарядника, а не в батарее,
и часть уходит в тепло и на питание самого телефона. Число нужно как порядок величины —
"примерно паспортные 2000+ мАч" против "осталась половина", а для этого точности хватает.

Ничего не пишет на устройство: только чтение sysfs.
"""

import os
import subprocess
import time
from datetime import datetime

INTERVAL = 30.0            # период опроса, с
MAX_HOURS = 8.0            # предохранитель, чтобы не крутиться вечно
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                   "..", "device", "lenovo-sisleylr", "logs", "battery_charge_curve.csv")
OUT = os.path.abspath(OUT)


def read(path):
    """Читает один файл sysfs на устройстве. None, если телефон отвалился."""
    try:
        r = subprocess.run(["adb", "shell", "cat %s 2>/dev/null" % path],
                           capture_output=True, text=True, timeout=15)
        v = r.stdout.strip()
        return v if v else None
    except Exception:
        return None


def as_int(v):
    try:
        return int(v)
    except (TypeError, ValueError):
        return None


def main():
    print("Измерение ёмкости. Опрос раз в %.0f с, лог: %s" % (INTERVAL, OUT))
    print("Прервать можно в любой момент — накопленное сохраняется на каждом шаге.\n")

    with open(OUT, "w", encoding="utf-8") as fh:
        fh.write("timestamp,elapsed_s,capacity_pct,voltage_uv,current_ua,status,mah_accum\n")

    mah = 0.0                 # накопленный заряд, мА·ч
    start_pct = None
    t0 = time.time()
    last_t = None
    misses = 0

    while time.time() - t0 < MAX_HOURS * 3600:
        pct = as_int(read("/sys/class/power_supply/battery/capacity"))
        cur = as_int(read("/sys/class/power_supply/battery/current_now"))
        vol = as_int(read("/sys/class/power_supply/battery/voltage_now"))
        st = read("/sys/class/power_supply/battery/status")

        now = time.time()
        if pct is None or cur is None:
            misses += 1
            print("  [%s] телефон не отвечает (%d подряд)" % (
                datetime.now().strftime("%H:%M:%S"), misses))
            if misses >= 20:
                print("Устройство пропало надолго — останавливаюсь.")
                break
            last_t = None          # разрыв: не интегрируем через дыру
            time.sleep(INTERVAL)
            continue
        misses = 0

        if start_pct is None:
            start_pct = pct
            print("Старт с %d%%. Ждём 100%%." % pct)

        # Интегрируем только по фактически измеренному интервалу.
        if last_t is not None:
            dt_h = (now - last_t) / 3600.0
            mah += abs(cur) / 1000.0 * dt_h      # мкА → мА, × часы
        last_t = now

        with open(OUT, "a", encoding="utf-8") as fh:
            fh.write("%s,%.0f,%d,%s,%d,%s,%.1f\n" % (
                datetime.now().isoformat(timespec="seconds"), now - t0,
                pct, vol, cur, st, mah))

        print("  [%s] %3d%%  %.3f В  %.0f мА  %-9s  накоплено %.0f мА·ч" % (
            datetime.now().strftime("%H:%M:%S"), pct,
            (vol or 0) / 1e6, abs(cur) / 1000.0, st or "?", mah))

        if pct >= 100:
            span = 100 - start_pct
            print("\n=== ЗАРЯД ЗАВЕРШЁН ===")
            print("Влито %.0f мА·ч за %d%% (с %d%% до 100%%)" % (mah, span, start_pct))
            if span >= 30:
                est = mah / (span / 100.0)
                print("Оценка полной ёмкости: **%.0f мА·ч** (±20%%)" % est)
                print("Профиль в прошивке заявляет 1500 мА·ч, но это эталон Qualcomm,")
                print("а не паспорт S60 — сравнивайте с надписью на самой батарее.")
            else:
                print("Интервал %d%% слишком мал для оценки — нужно от 30%%." % span)
            break

        time.sleep(INTERVAL)

    print("\nЛог: %s" % OUT)


if __name__ == "__main__":
    main()
