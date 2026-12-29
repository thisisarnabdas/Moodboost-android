#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fail if pruned Qt style/tooling libraries reappear in the APK.

The UI style is fixed to Material (src/main.cpp
QT_QUICK_CONTROLS_STYLE, QML imports QtQuick.Controls.Material), so
FluentWinUI3/Imagine/Universal/Fusion style libraries and the QML
debugging/tooling plugins are excluded from Android deployment in
CMakeLists.txt (qt_import_plugins). This check guards that exclusion
against Qt deployment changes silently re-adding them.

Usage: check_apk_pruned.py <apk>
"""
import sys
import zipfile

FORBIDDEN = (
    "QuickControls2FluentWinUI3",
    "QuickControls2Imagine",
    "QuickControls2Universal",
    "QuickControls2Fusion",
    "qtquickcontrols2fluentwinui3style",
    "qtquickcontrols2imaginestyle",
    "qtquickcontrols2universalstyle",
    "qtquickcontrols2fusionstyle",
    "plugins_qmltooling_",
    "libQt6QuickEffects_",
    "QtQuick_Effects_effectsplugin",
    "plugins_platforms_qoffscreen",
)
REQUIRED = (
    "libQt6QuickControls2Material_",
    "libQt6QuickControls2Basic_",
    "libplugins_platforms_qtforandroid_",
)


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    with zipfile.ZipFile(sys.argv[1]) as apk:
        names = apk.namelist()
    bad = [n for n in names if any(f in n for f in FORBIDDEN)]
    missing = [r for r in REQUIRED if not any(r in n for n in names)]
    for n in bad:
        print(f"FAIL pruned library present in APK: {n}")
    for r in missing:
        print(f"FAIL required library missing from APK: {r}*")
    if bad or missing:
        return 1
    print(f"OK {sys.argv[1]}: no pruned style/tooling libs, "
          "Material + Basic + Android platform plugin present")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
