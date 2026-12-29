#!/usr/bin/env xonsh
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build, sign and verify the Moodboost Android APK using xonsh.

This is the xonsh-native counterpart of build-apk.ps1 (same steps and
artifacts, no PowerShell). Run from anywhere:

    xonsh build-apk.xsh

Exact tooling pins:
  Qt 6.12.0 exactly (android_arm64_v8a + desktop host kit, same version)
  NDK r30 (30.0.16248370, Clang 21 + lld), JDK 21, SDK platform
  android-37.0, build-tools 37.0.0, CMake 4.5.2, Ninja 1.13.2.
  Gradle 9.5.1 / AGP 9.2.1 ship with Qt's androiddeployqt template.

Overrides via environment variables: MOODBOOST_QT_ANDROID,
MOODBOOST_QT_HOST, ANDROID_SDK_ROOT, ANDROID_NDK_ROOT, JAVA_HOME.
"""
import os
import pathlib
import shutil
import subprocess
import sys

sys.stdout.reconfigure(line_buffering=True)
$XONSH_SUBPROC_CMD_RAISE_ERROR = True

root = pathlib.Path(__file__).resolve().parent
home = pathlib.Path.home()


def pick_dir(env_name, candidates):
    """Prefer an explicit environment override, else the first existing path."""
    override = os.environ.get(env_name)
    if override:
        return pathlib.Path(override)
    for candidate in candidates:
        path = pathlib.Path(os.path.expandvars(os.path.expanduser(candidate)))
        if path.exists():
            return path
    return pathlib.Path(os.path.expandvars(os.path.expanduser(candidates[0])))


def find_tool(name, fallback_paths):
    found = shutil.which(name)
    if found:
        return found
    for candidate in fallback_paths:
        if pathlib.Path(candidate).is_file():
            return candidate
    return None


qt_android = pick_dir(
    "MOODBOOST_QT_ANDROID",
    [str(home / "Qt/6.12.0/android_arm64_v8a"), "C:/Qt/6.12.0/android_arm64_v8a"],
)
qt_host = pick_dir(
    "MOODBOOST_QT_HOST",
    [
        str(home / "Qt/6.12.0/mingw_64"),
        "C:/Qt/6.12.0/msvc2022_64",
        "C:/Qt/6.12.0/mingw_64",
    ],
)
sdk = pick_dir("ANDROID_SDK_ROOT", [str(home / "Android/Sdk")])
ndk = pick_dir("ANDROID_NDK_ROOT", [str(sdk / "ndk/30.0.16248370")])
jdk = pick_dir("JAVA_HOME", [str(home / "tools/jdk21")])
build = root / "build-android"

cmake = find_tool(
    "cmake",
    [r"C:\msys64\clang64\bin\cmake.exe", r"C:\Program Files\CMake\bin\cmake.exe"],
)
if not cmake:
    raise SystemExit("cmake 4.5.2 not found on PATH")
ninja = find_tool(
    "ninja",
    [r"C:\msys64\clang64\bin\ninja.exe", r"C:\Program Files\Ninja\ninja.exe"],
)
if not ninja:
    raise SystemExit("ninja 1.13.2 not found on PATH")

$JAVA_HOME = str(jdk)
$ANDROID_SDK_ROOT = str(sdk)
$ANDROID_HOME = str(sdk)
$ANDROID_NDK_ROOT = str(ndk)
$MOODBOOST_QT_ANDROID = str(qt_android)
$MOODBOOST_QT_HOST = str(qt_host)
$PATH.insert(0, str(jdk / "bin"))
$PATH.insert(0, str(sdk / "platform-tools"))
$PATH.insert(0, str(pathlib.Path(cmake).parent))
$PATH.insert(0, str(pathlib.Path(ninja).parent))

cmake_version = $(@(cmake) --version).strip().splitlines()[0]
ninja_version = $(@(ninja) --version).strip()
print(f"CMake: {cmake_version}")
print(f"Ninja: {ninja_version}")
print(f"Qt Android kit: {qt_android}")
print(f"Qt host kit:    {qt_host}")
print(f"Android SDK:    {sdk}")
print(f"NDK:            {ndk}")
print(f"JDK:            {jdk}")

toolchain = qt_android / "lib/cmake/Qt6/qt.toolchain.cmake"
if not toolchain.is_file():
    raise SystemExit(f"Qt 6.12.0 Android toolchain not found at {toolchain}")
if not (qt_host / "lib/cmake/Qt6/Qt6Config.cmake").is_file():
    raise SystemExit(f"Qt 6.12.0 host kit not found at {qt_host}")
if not (ndk / "build/cmake/android.toolchain.cmake").is_file():
    raise SystemExit(f"NDK r30 (30.0.16248370) not found at {ndk}")

print("Configuring (preset: android-arm64)...")
try:
    @(cmake) --preset android-arm64 @("-DCMAKE_MAKE_PROGRAM=" + str(ninja))
except subprocess.CalledProcessError:
    raise SystemExit("CMake configure failed")

# Clear stale prepared native libs (e.g. libggml*.so from an earlier
# shared-library build) so they cannot leak into the APK.
prepared_libs = build / "android-build/libs/arm64-v8a"
if prepared_libs.is_dir():
    for pattern in ("libggml*.so", "libllama*.so"):
        for stale in prepared_libs.glob(pattern):
            stale.unlink(missing_ok=True)

print("Building APK (target: apk)...")
try:
    @(cmake) --build @(str(build)) --target apk --parallel
except subprocess.CalledProcessError:
    raise SystemExit("APK build failed")

android_build = build / "android-build"
apks = sorted(
    android_build.rglob("*.apk"),
    key=lambda p: p.stat().st_mtime,
    reverse=True,
)
if not apks:
    raise SystemExit(f"No APK produced under {android_build}")
unsigned_apks = [p for p in apks if "unsigned" in p.name]
source_apk = unsigned_apks[0] if unsigned_apks else apks[0]
print(f"Input APK: {source_apk}")

dist = root / "dist"
dist.mkdir(parents=True, exist_ok=True)
out_apk = dist / "Moodboost-android-arm64-v8a.apk"

keystore = build / "moodboost-debug.keystore"
keytool_name = "keytool.exe" if os.name == "nt" else "keytool"
keytool = jdk / "bin" / keytool_name
if not keystore.is_file():
    try:
        @(str(keytool)) -genkeypair -v -keystore @(str(keystore)) -alias moodboost -keyalg RSA -keysize 2048 -validity 10000 -storepass moodboost -keypass moodboost -dname @("CN=Moodboost Debug,O=LocalDev,C=IN")
    except subprocess.CalledProcessError:
        raise SystemExit("keytool failed")

build_tools = sdk / "build-tools/37.0.0"
if os.name == "nt":
    zipalign = build_tools / "zipalign.exe"
    apksigner = build_tools / "apksigner.bat"
else:
    zipalign = build_tools / "zipalign"
    apksigner = build_tools / "apksigner"

aligned = build / "aligned-unsigned.apk"
try:
    @(str(zipalign)) -f -p 4 @(str(source_apk)) @(str(aligned))
except subprocess.CalledProcessError:
    raise SystemExit("zipalign failed")

try:
    @(str(apksigner)) sign --ks @(str(keystore)) --ks-pass pass:moodboost --key-pass pass:moodboost --ks-key-alias moodboost --out @(str(out_apk)) @(str(aligned))
except subprocess.CalledProcessError:
    raise SystemExit("apksigner sign failed")

try:
    @(str(apksigner)) verify @(str(out_apk))
except subprocess.CalledProcessError:
    raise SystemExit("apksigner verify failed")

pruned_check = root / "tools" / "check_apk_pruned.py"
if pruned_check.is_file():
    try:
        @(sys.executable) @(str(pruned_check)) @(str(out_apk))
    except subprocess.CalledProcessError:
        raise SystemExit("pruned-library check failed")

size_mb = out_apk.stat().st_size / (1024 * 1024)
print(f"APK ready (debug-signed): {out_apk} ({size_mb:.2f} MB)")
print(f'Install with: adb install -r "{out_apk}"')
