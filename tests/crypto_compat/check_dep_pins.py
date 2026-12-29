#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Host-runnable strict pin check for the vendored native dependencies.

The Android CMake configure (cmake/MoodboostDependencies.cmake with
MOODBOOST_STRICT_DEP_PINS=ON) enforces the same pins, but needs a
Qt-for-Android kit. This script enforces them anywhere with python3:
it reads the pins from cmake/MoodboostDependencies.cmake and compares
them against the version stamps actually vendored in third_party/:

  OpenSSL  third_party/openssl/include/openssl/opensslv.h
           (vendored arm64 build; host test builds use system OpenSSL
           >= 3.0 like desktop, so only the vendored artifact is pinned)
  cjose    third_party/cjose/CMakeLists.txt project VERSION (1.0.0
           snapshot; commit pin recorded in cmake + NOTICE.md)
  Jansson  third_party/jansson/CMakeLists.txt JANSSON_DISPLAY_VERSION

It also verifies the JWE dep set is complete and exclusive: no
database-engine or second-crypto-library tree may reappear under
third_party/ (the vault is a single JWE file; see
cmake/MoodboostDependencies.cmake), and every shipped arm64 OpenSSL
.so is 16 KB page-aligned (LOAD p_align >= 0x4000) when readelf is
available.

Exit 0 = all pins match. Exit 1 = mismatch (details on stdout).
--pin NAME=VERSION overrides a pin, for negative testing:
  check_dep_pins.py --pin openssl=9.9.9   # must exit 1
"""
import argparse
import pathlib
import re
import shutil
import subprocess
import sys

TREE = pathlib.Path(__file__).resolve().parents[2]
# The complete vendored set (JWE rewrite, 2026-12-27). Anything else
# under third_party/ is a new native dependency and needs a deliberate
# pin + NOTICE entry here first -- in particular a database engine or
# second crypto library must not creep back in.
ALLOWED_TREES = {"cjose", "jansson", "openssl", "tor", "NOTICE.md"}


def read(path):
    return (TREE / path).read_text(errors="replace")


def pins_from_cmake():
    text = read("cmake/MoodboostDependencies.cmake")
    pins = {}
    for name, var in [("openssl", "MOODBOOST_OPENSSL_PIN"),
                      ("cjose", "MOODBOOST_CJOSE_PIN"),
                      ("jansson", "MOODBOOST_JANSSON_PIN")]:
        m = re.search(rf'set\({var}\s+"([^"]+)"', text)
        if not m:
            raise SystemExit(f"pin {var} not found in MoodboostDependencies.cmake")
        pins[name] = m.group(1)
    return pins


def vendored_versions():
    opensslv = read("third_party/openssl/include/openssl/opensslv.h")
    m = re.search(r'^# *define OPENSSL_VERSION_STR "([^"]+)"', opensslv, re.M)
    openssl = m.group(1) if m else "?"

    cjose_cmake = read("third_party/cjose/CMakeLists.txt")
    m = re.search(r"project\(cjose\s+VERSION ([0-9.]+)", cjose_cmake)
    cjose = m.group(1) if m else "?"

    jansson_cmake = read("third_party/jansson/CMakeLists.txt")
    m = re.search(r'set\(JANSSON_DISPLAY_VERSION "([^"]+)"\)', jansson_cmake)
    jansson = m.group(1) if m else "?"

    return {"openssl": openssl, "cjose": cjose, "jansson": jansson}


def check_allowed_trees():
    present = {p.name for p in (TREE / "third_party").iterdir()}
    extra = sorted(present - ALLOWED_TREES)
    missing = sorted(ALLOWED_TREES - present)
    for name in extra:
        print(f"FAIL third_party/{name} present but not in the pinned set")
    for name in missing:
        print(f"FAIL third_party/{name} missing from the pinned set")
    if not extra and not missing:
        print(f"OK   third_party/ == pinned set {sorted(ALLOWED_TREES)}")
    return extra + missing


def check_alignment():
    """Return list of (file, alignments) problems; [] if all 16 KB."""
    readelf = shutil.which("readelf")
    problems = []
    libs = sorted((TREE / "third_party/openssl/arm64-v8a").glob("*.so"))
    if not libs:
        return [("third_party/openssl/arm64-v8a", "no .so files found")]
    if not readelf:
        print("WARN: readelf not found, skipping 16 KB alignment check")
        return problems
    for lib in libs:
        out = subprocess.run([readelf, "-lW", str(lib)],
                             capture_output=True, text=True).stdout
        aligns = [ln.split()[-1] for ln in out.splitlines()
                  if ln.strip().startswith("LOAD")]
        ok = aligns and all(int(a, 16) >= 0x4000 for a in aligns)
        print(f"{'OK  ' if ok else 'FAIL'} {lib.name}: "
              f"LOAD alignment(s) {' '.join(sorted(set(aligns)))}")
        if not ok:
            problems.append((lib.name, aligns))
    return problems


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--pin", action="append", default=[],
                    metavar="NAME=VERSION",
                    help="override a pin (negative testing)")
    args = ap.parse_args()

    pins = pins_from_cmake()
    for override in args.pin:
        name, _, version = override.partition("=")
        if name not in pins:
            raise SystemExit(f"unknown pin name: {name}")
        pins[name] = version

    vendored = vendored_versions()
    failures = 0
    for name in ("openssl", "cjose", "jansson"):
        ok = vendored[name] == pins[name]
        print(f"{'OK  ' if ok else 'FAIL'} {name}: vendored "
              f"{vendored[name]}, pin {pins[name]}")
        failures += 0 if ok else 1

    failures += len(check_allowed_trees())
    failures += len(check_alignment())

    if failures:
        print(f"check_dep_pins: {failures} failure(s)")
        return 1
    print("check_dep_pins: all pins match, shipped .so files 16 KB-aligned")
    return 0


if __name__ == "__main__":
    sys.exit(main())
