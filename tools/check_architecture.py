#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Enforce Moodboost Android module boundaries, pins and lean Qt surface.

Adapted from desktop tools/check_architecture.py for the Android shape:
flat src/ bridges grouped into static feature modules, one shipped app
.so, byte-identical QML UI. Layer model (docs/ADDING_A_FEATURE.md):
dependencies point down only.

    1 vault      mb_vault     src/vault/core/* (sole cjose/OpenSSL owner)
                 mb_data      src/data/repositories/* (over VaultStore)
    2 safety     mb_safety    src/SafetyFilter.*, src/CrisisClassifier.*
               + moderation/  chatguard_moderation (QtCore only)
    3 features   mb_tor       src/TorChat.*
                 mb_companion src/AiCompanion.* (sole MNN owner)
               + ai_companion/ companion_core
    4 app        mb_app       src/AppController.*
    5 executable MoodboostAndroid  src/main.cpp
    6 QML pages  qml/         (byte-identical UI; imports checked only)

Also enforced: Qt 6.12.0 exact pin, C++23, no deprecated-API escape
hatches (QT_DISABLE_DEPRECATED_*_WARNINGS, -Wno-deprecated), no heavy
Qt modules (Widgets/Multimedia/Svg/Charts/...) without a deliberate
decision, no Stage-2/ONNX on Android, no qDebug/console.log in shipped
code (user content must never reach a log), no new god objects.
"""
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parent.parent
SKIP_PARTS = {"build", "build-android", "build-host-tests", ".git",
              "docs", "third_party", "__pycache__"}
SOURCE_EXTS = {".h", ".hpp", ".cpp", ".c", ".qml", ".cmake", ".txt", ".yml", ".xsh", ".json"}

# Flat src/ file -> (module, layer). New src/ files must be registered
# here (and in the root CMakeLists.txt module SOURCES) deliberately.
SRC_MODULES = {
    "SafetyFilter": ("mb_safety", 2),
    "CrisisClassifier": ("mb_safety", 2),
    "TorChat": ("mb_tor", 3),
    "AiCompanion": ("mb_companion", 3),
    "AppController": ("mb_app", 4),
    "main": ("MoodboostAndroid", 5),
}
DIR_MODULES = [
    ("src/vault", "mb_vault", 1),
    ("src/data", "mb_data", 1),
    ("moderation/qml", "chatguard_qml", 4),
    ("ai_companion/qml", "companion_qml_module", 4),
    ("moderation", "chatguard_moderation", 2),
    ("ai_companion", "companion_core", 3),
    ("qml", "qml", 6),
]
TARGET_LAYER = {name: layer for _p, name, layer in DIR_MODULES}
TARGET_LAYER.update({name: layer for name, layer in SRC_MODULES.values()})
TOP_LAYER = 99

# Existing >800-line files (pre-restructure). New ones are an error;
# shrinking/removing entries here is welcome, adding needs justification.
GOD_OBJECT_ALLOWLIST = {
    "src/AppController.cpp",
    "src/AiCompanion.cpp",
    "qml/TasksPage.qml",
    # Coordinator merge: Tor bridge (protocol+moderation+settings, one
    # QML-facing object) and desktop-shared Normalizer (byte-identical
    # to desktop; splitting would fork ChatGuard normalization).
    "src/TorChat.cpp",
    "moderation/core/Normalizer.cpp",
    # Desktop-shared JWE vault service, ported verbatim (2026-12-27);
    # splitting it would fork the vault format code from desktop.
    "src/vault/core/VaultService.cpp",
    # Desktop-shared companion downloader (desktop allowlists it too);
    # splitting would fork the manifest/resume/SHA logic from desktop.
    "ai_companion/core/CompanionDownloader.cpp",
}

# Qt modules that must not enter the Android build: each ships extra
# .so/plugins in the APK and loads at startup on cheap devices.
# Exception: QtConcurrent (qtbase, no plugins) is allowed since the
# desktop-parity vault async save (VaultService QtConcurrent::run keeps
# PBKDF2/AES off the GUI thread); root CMake must find/link it for mb_vault.
FORBIDDEN_QT_MODULES = [
    "Widgets", "Multimedia", "MultimediaWidgets", "Svg", "Charts",
    "WebEngineCore", "WebView", "Location", "Positioning", "Sensors",
    "Bluetooth", "Nfc", "SerialPort", "Sql",
    "LinguistTools", "LabsPlatform", "QuickDialogs2", "QuickLayouts",
]
FORBIDDEN_QML_IMPORTS = [
    "QtMultimedia", "QtCharts", "QtWebEngine", "QtWebView",
    "QtLocation", "QtPositioning", "QtSensors", "QtBluetooth",
]


def module_of(rel: str):
    if rel.startswith("src/") and "/" not in rel[4:]:
        stem = Path(rel).stem
        return SRC_MODULES.get(stem, (None, None))
    for prefix, name, layer in DIR_MODULES:
        if rel == prefix or rel.startswith(prefix + "/"):
            return name, layer
    return None, None


def walk_files():
    for p in ROOT.rglob("*"):
        if not p.is_file() or p.suffix.lower() not in SOURCE_EXTS:
            continue
        if any(part in SKIP_PARTS for part in p.parts):
            continue
        if p.parent == ROOT / "tools":
            continue
        yield p


def read(p: Path) -> str:
    try:
        return p.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return ""


def main() -> int:
    errors: list[str] = []

    for p in walk_files():
        text = read(p)
        rel = p.relative_to(ROOT).as_posix()
        suffix = p.suffix.lower()

        # 1. Legacy Widgets UI / heavy Qt modules must not return.
        if suffix in {".h", ".hpp", ".cpp", ".c", ".qml"}:
            for pat in (r"\bQWidget\b", r"\bQMainWindow\b", r"\bQApplication\b"):
                if re.search(pat, text):
                    errors.append(f"{rel}: forbidden legacy Widgets token /{pat}/")
        if p.name in {"CMakeLists.txt"} or suffix == ".cmake":
            for mod in FORBIDDEN_QT_MODULES:
                if re.search(rf"\bQt6::{mod}\b", text) or re.search(
                        rf"COMPONENTS[^)]*\b{mod}\b", text, re.S):
                    errors.append(
                        f"{rel}: Qt6::{mod} is not allowed on Android "
                        "(APK/startup cost; see docs/ADDING_A_FEATURE.md)")
        if suffix == ".qml":
            for imp in FORBIDDEN_QML_IMPORTS:
                if re.search(rf"^\s*import\s+{imp}\b", text, re.M):
                    errors.append(f"{rel}: forbidden QML import {imp}")

        # 2. No deprecated-API escape hatches anywhere in build files.
        if p.name in {"CMakeLists.txt", "build.yml", "build-apk.xsh"} or suffix in {".cmake", ".json"}:
            code = "\n".join(l for l in text.splitlines()
                             if not l.lstrip().startswith("#"))
            for pat in (r"QT_DISABLE_DEPRECATED_\w*WARNINGS",
                        r"QT_DISABLE_DEPRECATED_BEFORE",
                        r"-Wno-deprecated", r"/wd4996"):
                if re.search(pat, code):
                    errors.append(
                        f"{rel}: deprecated-API escape hatch /{pat}/; "
                        "fix the call site instead (QT_DISABLE_DEPRECATED_UP_TO=0x060C00)")

        # 3. Native dependency ownership.
        if suffix in {".h", ".hpp", ".cpp", ".c"}:
            if re.search(r'#include\s*[<"](?:MNN|llm)/', text):
                if not (rel.startswith("ai_companion/") or rel in
                        {"src/AiCompanion.cpp", "src/AiCompanion.h"}):
                    errors.append(f"{rel}: MNN access belongs only in companion")
            # JWE dep ownership: cjose/OpenSSL headers only inside
            # mb_vault (src/vault/); Jansson is cjose-internal and must
            # never be included by first-party code at all.
            if re.search(r"#include\s*<(?:cjose|openssl)/", text):
                if not rel.startswith("src/vault/"):
                    errors.append(
                        f"{rel}: cjose/OpenSSL include belongs only in "
                        "mb_vault (src/vault/)")
            if re.search(r"#include\s*[<\"]jansson\.h", text):
                errors.append(
                    f"{rel}: Jansson is internal to cjose; first-party "
                    "code must not include it")
            # Pre-JWE storage/crypto headers (removed 2026-12-27) must
            # not return. Patterns are bracket-escaped so this checker
            # itself stays free of the stale names it forbids.
            if re.search(r"#include\s*<bota[n]/", text) or re.search(
                    r'#include\s*[<\"]sqlit[e]3\.h', text):
                errors.append(
                    f"{rel}: pre-JWE crypto/database header; the vault "
                    "is src/vault/core/* over cjose/OpenSSL only")
            if re.search(r"#include.*(onnxruntime|Stage2Onnx)|Stage2OnnxModel\s+\w", text) and rel.startswith("moderation/") and "/tests/" not in rel:
                errors.append(f"{rel}: Stage-2/ONNX must not ship on Android (Stage 1 only)")

        # 4. No debug/info logging in shipped code.
        if suffix in {".h", ".hpp", ".cpp", ".qml"} and "tests" not in p.parts:
            if module_of(rel)[0] is not None:
                for pat in (r"\bqDebug\s*\(", r"\bqInfo\s*\(", r"\bconsole\.log\s*\("):
                    if re.search(pat, text):
                        errors.append(
                            f"{rel}: forbidden logging token /{pat}/ in shipped code")

        # 5. Unregistered flat src/ files: layer decision must be explicit.
        if rel.startswith("src/") and "/" not in rel[4:] and suffix in {".h", ".cpp"}:
            if Path(rel).stem not in SRC_MODULES:
                errors.append(
                    f"{rel}: not registered in SRC_MODULES in "
                    "tools/check_architecture.py (see docs/ADDING_A_FEATURE.md)")

    # 6. Root pins: Qt 6.12.0 exact, C++23, deprecation cutoff.
    root_cmake = read(ROOT / "CMakeLists.txt")
    for needle, why in (
        ("find_package(Qt6 6.12.0 EXACT", "Qt must be pinned 6.12.0 exactly (desktop parity)"),
        ("qt_standard_project_setup(REQUIRES 6.12)", "qt_standard_project_setup must require 6.12"),
        ("CMAKE_CXX_STANDARD 23", "C++23 is required"),
    ):
        if needle not in root_cmake:
            errors.append(f"CMakeLists.txt: missing '{needle}' ({why})")
    compiler_cmake = read(ROOT / "cmake" / "MoodboostCompiler.cmake")
    if "QT_DISABLE_DEPRECATED_UP_TO=0x060C00" not in compiler_cmake:
        errors.append("cmake/MoodboostCompiler.cmake: QT_DISABLE_DEPRECATED_UP_TO=0x060C00 missing")
    if "Werror=deprecated-declarations" not in compiler_cmake:
        errors.append("cmake/MoodboostCompiler.cmake: deprecation warnings must be errors")

    # 7. Layer direction for CMake links (incl. mb_add_feature_module).
    for cmakelists in ROOT.rglob("CMakeLists.txt"):
        if any(part in SKIP_PARTS for part in cmakelists.parts):
            continue
        rel = cmakelists.relative_to(ROOT).as_posix()
        text = "\n".join(line.split("#", 1)[0]
                         for line in read(cmakelists).splitlines())
        defined = {}
        for kind, target in re.findall(
                r"\b(add_library|qt_add_library|add_executable|qt_add_executable)"
                r"\s*\(\s*([A-Za-z0-9_]+)", text):
            defined[target] = TOP_LAYER if "executable" in kind \
                else TARGET_LAYER.get(target, TOP_LAYER)
        calls = re.findall(r"\btarget_link_libraries\s*\(\s*([A-Za-z0-9_]+)([^)]*)\)",
                           text, re.S)
        calls += re.findall(r"\bmb_add_feature_module\s*\(\s*([A-Za-z0-9_]+)([^)]*)\)",
                            text, re.S)
        for target, body in calls:
            source_layer = defined.get(target, TARGET_LAYER.get(target))
            if source_layer is None:
                continue
            for token in re.findall(r"[A-Za-z0-9_]+", body):
                token_layer = TARGET_LAYER.get(token)
                if token_layer is not None and token_layer > source_layer:
                    errors.append(
                        f"{rel}: {target} (layer {source_layer}) links {token} "
                        f"(layer {token_layer}); dependencies must point down")

    # 8. God objects.
    for p in ROOT.rglob("*"):
        if not p.is_file() or p.suffix.lower() not in {".cpp", ".qml"}:
            continue
        if any(part in SKIP_PARTS or part == "tests" for part in p.parts):
            continue
        rel = p.relative_to(ROOT).as_posix()
        lines = len(read(p).splitlines())
        if lines > 800 and rel not in GOD_OBJECT_ALLOWLIST:
            errors.append(f"{rel}: {lines} lines (>800), not in GOD_OBJECT_ALLOWLIST")

    if errors:
        print("Architecture checks FAILED:")
        for err in errors:
            print("  -", err)
        return 1
    print("Architecture checks passed (Android layers, Qt 6.12.0/C++23 pins, "
          "lean Qt surface, dependency ownership, logging, god objects).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
