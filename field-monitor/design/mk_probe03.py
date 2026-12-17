#!/usr/bin/env python3
"""Собирает design/probe-03.html: подставляет в шаблон НАСТОЯЩИЕ списки значений
камеры из app/monitor/Settings.h (выдержка, кельвины, ISO) и фиксации из
tools/detents.py."""
import json, re, sys
from pathlib import Path
root = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(root / "tools"))
import detents as D

items = {k: (l, v) for k, l, v in D.load()}
data = {}
for key in ("ShutterSpeed", "WB", "ISOSetting"):
    label, vals = items[key]
    _, _, idx = D.detents(key, vals)
    data[key] = {"label": label, "vals": vals, "det": idx}
tpl = (root / "design" / "probe-03.tpl.html").read_text(encoding="utf-8")
out = tpl.replace("/*__DATA__*/null", json.dumps(data, ensure_ascii=False))
(root / "design" / "probe-03.html").write_text(out, encoding="utf-8")
print("ok", {k: (len(v["vals"]), len(v["det"])) for k, v in data.items()})
