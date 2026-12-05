#!/usr/bin/env python3
"""Собирает интерактивную HTML-карту монтажа rev 0.8 из wiring_rev0.8.json и wiring_template_v08.html."""

import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
JSON_PATH = ROOT / "hardware" / "exports" / "rev0.8" / "wiring_rev0.8.json"
TEMPLATE_PATH = ROOT / "hardware" / "tools" / "wiring_template_v08.html"
OUT_PATH = ROOT / "hardware" / "exports" / "rev0.8" / "wiring_map_rev0.8.html"


def build_html() -> Path:
    data = json.loads(JSON_PATH.read_text(encoding="utf-8"))
    tpl = TEMPLATE_PATH.read_text(encoding="utf-8")
    if "__DATA__" not in tpl:
        raise ValueError("В шаблоне отсутствует маркер __DATA__")
    payload = json.dumps(data, ensure_ascii=False, separators=(",", ":")).replace("</", "<\\/")
    out = tpl.replace("__DATA__", payload, 1)
    OUT_PATH.parent.mkdir(parents=True, exist_ok=True)
    OUT_PATH.write_text(out, encoding="utf-8")
    return OUT_PATH


if __name__ == "__main__":
    p = build_html()
    print(f"Собран {p} ({p.stat().st_size} байт)")
