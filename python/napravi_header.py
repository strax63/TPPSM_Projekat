#!/usr/bin/env python3
"""Pretvara dashboard.html u arduino/gateway/dashboard.h.

Pokreni posle svake izmene stranice, pa ponovo ubaci gateway na ploču:
    python python/napravi_header.py
"""
from pathlib import Path

OVDE = Path(__file__).resolve().parent
IZLAZ = OVDE.parent / "arduino" / "gateway" / "dashboard.h"

html = (OVDE / "dashboard.html").read_text(encoding="utf-8")
if ')HTML"' in html:
    raise SystemExit('dashboard.html ne sme da sadrži )HTML"')
IZLAZ.write_text(
    "// NE MENJATI RUČNO: pravi ga python/napravi_header.py iz python/dashboard.html\n"
    "#pragma once\n#include <Arduino.h>\n\n"
    f'const char DASHBOARD_HTML[] PROGMEM = R"HTML({html})HTML";\n', encoding="utf-8", newline="\n")
print(f"{IZLAZ.name}: {len(html.encode())} bajtova HTML-a")
