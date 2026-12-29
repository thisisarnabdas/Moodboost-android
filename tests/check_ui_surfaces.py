#!/usr/bin/env python3
"""Backend wiring checks for the unchanged Android UI.

The QML is the user's Android main UI (byte-identical except
old->new spelling). This guards that every app.* /
ai.* / tor.* name the QML binds exists in the backend headers, so a
backend port cannot silently break a page.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
failures = []

def check(cond, msg):
    print(("ok   " if cond else "FAIL ") + msg)
    if not cond:
        failures.append(msg)

qml = {p.name: p.read_text(encoding="utf-8") for p in (ROOT / "qml").glob("*.qml")}
cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
app_h = (ROOT / "src/AppController.h").read_text(encoding="utf-8")
ai_h = (ROOT / "src/AiCompanion.h").read_text(encoding="utf-8")
tor_h = (ROOT / "src/TorChat.h").read_text(encoding="utf-8")

for page in sorted(qml):
    check(f"qml/{page}" in cmake, f"{page} registered in CMakeLists")

blob = "\n".join(qml.values())
for name in sorted(set(re.findall(r"app\.([A-Za-z_][A-Za-z0-9_]*)", blob))):
    check(re.search(rf"\b{name}\b", app_h) is not None, f"app.{name} in AppController.h")
for name in sorted(set(re.findall(r"\bai\.([A-Za-z_][A-Za-z0-9_]*)", blob))):
    check(re.search(rf"\b{name}\b", ai_h) is not None, f"ai.{name} in AiCompanion.h")
for name in sorted(set(re.findall(r"\btor\.([A-Za-z_][A-Za-z0-9_]*)", blob))):
    check(re.search(rf"\b{name}\b", tor_h) is not None, f"tor.{name} in TorChat.h")

check("Mood" + "Boost" not in blob, "no old spelling in QML")
print(f"-- {len(failures)} failure(s)")
sys.exit(1 if failures else 0)
