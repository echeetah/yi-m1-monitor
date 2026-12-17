#!/usr/bin/env python3
"""Отчёт по журналу действий оператора YI M1.

Читает JSON Lines из /var/log/yi-usage.log (или из путей, переданных
аргументами) и печатает:

  1. число касаний по действиям;
  2. смены настроек и число касаний на смену по каждому параметру;
  3. время на панелях;
  4. частоту событий записи;
  5. сколько раз плашка warning висела дольше 10 секунд.

Внешних библиотек не нужно: только стандартная библиотека Python 3.

Если журнал уже ротировался, передайте оба файла — отчёт сшивает их по
порядку аргументов:

    usage_report.py /var/log/yi-usage.log.1 /var/log/yi-usage.log
"""

import json
import sys
from collections import Counter, defaultdict

DEFAULT_LOG = "/var/log/yi-usage.log"
WARNING_LONG_MS = 10_000.0


def read_events(paths):
    """Читает все файлы подряд. Битую строку пропускает и считает."""
    events = []
    bad = 0
    for path in paths:
        try:
            with open(path, "r", encoding="utf-8", errors="replace") as f:
                for line in f:
                    line = line.strip()
                    if not line:
                        continue
                    try:
                        event = json.loads(line)
                    except json.JSONDecodeError:
                        bad += 1
                        continue
                    if isinstance(event, dict):
                        events.append(event)
                    else:
                        bad += 1
        except OSError as exc:
            print("не удалось прочитать %s: %s" % (path, exc), file=sys.stderr)
    return events, bad


def num(value, default=0.0):
    if isinstance(value, bool):
        return default
    if isinstance(value, (int, float)):
        return float(value)
    return default


def secs(ms):
    return "%.1f" % (num(ms) / 1000.0)


def main(argv):
    paths = argv[1:] or [DEFAULT_LOG]
    events, bad = read_events(paths)
    if not events:
        print("В журнале нет ни одной строки: " + ", ".join(paths))
        return 2

    t_values = [num(e.get("t")) for e in events if "t" in e]
    sessions = [e for e in events if e.get("ev") == "session"]

    print("Журнал действий оператора YI M1")
    print("=" * 62)
    print("Файлы: " + ", ".join(paths))
    print("Строк: %d, не разобрано: %d" % (len(events), bad))
    if t_values:
        print("Период по монотонным часам: %.1f с" % ((max(t_values) - min(t_values)) / 1000.0))
    for event in sessions:
        what = event.get("what", "?")
        if what == "start":
            print("Сеанс, старт: версия=%r сборка=%r"
                  % (event.get("version", ""), event.get("build", "")))
        elif what == "stop":
            line = "Сеанс, конец: %.1f с" % (num(event.get("uptime_ms")) / 1000.0)
            if "dropped" in event:
                line += ", потеряно строк: %d" % int(num(event.get("dropped")))
            print(line)

    # ── 1. Касания по действиям ───────────────────────────────────────────────
    touches = [e for e in events if e.get("ev") == "touch"]
    by_action = Counter(str(e.get("action") or "none") for e in touches)
    print("\n1. Касания по действиям")
    print("   %-24s %8s" % ("действие", "касаний"))
    for action, count in by_action.most_common():
        print("   %-24s %8d" % (action, count))
    print("   %-24s %8d" % ("ВСЕГО", len(touches)))
    misses = by_action.get("none", 0)
    if touches:
        print("   промахов (none): %d (%.0f%%)"
              % (misses, 100.0 * misses / len(touches)))
    by_note = Counter(str(e.get("note")) for e in touches if e.get("note"))
    for note, count in by_note.most_common():
        print("   с пометкой %r: %d" % (note, count))

    # ── 2. Настройки и касания на смену ──────────────────────────────────────
    settings = [e for e in events if e.get("ev") == "setting"]
    print("\n2. Смены настроек")
    groups = defaultdict(list)
    for event in settings:
        groups[str(event.get("key") or "?")].append(event)
    print("   %-18s %7s %7s %7s %7s %7s" %
          ("параметр", "смен", "ok", "отказ", "кас/см", "касаний"))
    total_touches = 0
    for key in sorted(groups, key=lambda k: (-len(groups[k]), k)):
        rows = groups[key]
        counts = [int(num(e.get("touches"))) for e in rows]
        ok = sum(1 for e in rows if e.get("ok") is True)
        rejected = len(rows) - ok
        total_touches += sum(counts)
        average = (sum(counts) / len(counts)) if counts else 0.0
        print("   %-18s %7d %7d %7d %7.1f %7d" %
              (key, len(rows), ok, rejected, average, sum(counts)))
    if settings:
        print("   %-18s %7d %7s %7s %7.1f %7d" %
              ("ВСЕГО", len(settings), "", "",
               total_touches / len(settings), total_touches))

    # ── 3. Время на панелях ──────────────────────────────────────────────────
    sheets = [e for e in events if e.get("ev") == "sheet"]
    opens = [e for e in sheets if e.get("what") == "open"]
    closes = [e for e in sheets if e.get("what") == "close"]
    print("\n3. Время на панелях")
    print("   открытий: %d, закрытий: %d" % (len(opens), len(closes)))
    by_panel = defaultdict(list)
    for event in closes:
        by_panel[str(event.get("name") or "?")].append(num(event.get("dur_ms")))
    print("   %-18s %7s %8s %8s %8s" %
          ("панель", "раз", "всего,с", "средн,с", "макс,с"))
    for name in sorted(by_panel, key=lambda k: -sum(by_panel[k])):
        durations = by_panel[name]
        print("   %-18s %7d %8s %8s %8s" %
              (name, len(durations), secs(sum(durations)),
               secs(sum(durations) / len(durations)), secs(max(durations))))
    by_field = defaultdict(list)
    for event in closes:
        if event.get("field"):
            by_field[str(event.get("field"))].append(num(event.get("dur_ms")))
    if by_field:
        print("   выбор значения (по параметрам):")
        for field in sorted(by_field, key=lambda k: -sum(by_field[k])):
            durations = by_field[field]
            print("   %-18s %7d %8s %8s" %
                  (field, len(durations), secs(sum(durations)),
                   secs(sum(durations) / len(durations))))
    if len(closes) < len(opens):
        print("   ВНИМАНИЕ: открытий больше, чем закрытий — "
              "часть панелей осталась открытой на конце журнала.")

    # ── 4. Частота событий записи ────────────────────────────────────────────
    records = [e for e in events if e.get("ev") == "record"]
    print("\n4. События записи")
    span_ms = 0.0
    for event in sessions:
        if event.get("what") == "stop":
            span_ms = max(span_ms, num(event.get("uptime_ms")))
    if span_ms <= 0 and t_values:
        span_ms = max(t_values) - min(t_values)
    by_record = Counter(str(e.get("what") or "?") for e in records)
    print("   %-20s %7s %10s" % ("событие", "раз", "в час"))
    for what in sorted(by_record, key=lambda k: (-by_record[k], k)):
        count = by_record[what]
        rate = (count * 3_600_000.0 / span_ms) if span_ms > 0 else 0.0
        print("   %-20s %7d %10.1f" % (what, count, rate))
    print("   %-20s %7d" % ("ВСЕГО", len(records)))
    if span_ms <= 0:
        print("   длительность сеанса неизвестна — частота в час не считается")

    # ── 5. Плашка warning ────────────────────────────────────────────────────
    warnings = [e for e in events if e.get("ev") == "warning"]
    print("\n5. Плашка warning")
    shown = 0
    long_count = 0
    longest = (0.0, "")
    pending = False
    for event in warnings:
        what = event.get("what")
        if what == "show":
            shown += 1
            pending = True
        elif what == "hide":
            duration = num(event.get("dur_ms"))
            text = str(event.get("text") or "")
            if duration > WARNING_LONG_MS:
                long_count += 1
                print("   %8s с  %s" % (secs(duration), text))
            if duration > longest[0]:
                longest = (duration, text)
            pending = False
    print("   показов: %d" % shown)
    print("   дольше 10 с: %d" % long_count)
    if longest[1]:
        print("   дольше всех: %s с — %s" % (secs(longest[0]), longest[1]))
    if pending:
        print("   одна плашка не снята до конца журнала — её длительность неизвестна")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
