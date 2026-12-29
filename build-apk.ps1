# Build the Moodboost Android APK locally (Windows).
#
# Exact tooling pins (verified 2026-12-26, sources in NOTES.md):
#   Qt 6.12.0 exactly (android_arm64_v8a + desktop host kit, same version)
#   NDK r30 (30.0.16248370, Clang 21 + lld), JDK 21, SDK platform
#   android-37.0, build-tools 37.0.0, CMake 4.5.2, Ninja 1.13.2.
#   Gradle 9.5.1 / AGP 9.2.1 ship with Qt's androiddeployqt template.
# Override locations with MOODBOOST_QT_ANDROID, MOODBOOST_QT_HOST,
# ANDROID_SDK_ROOT, ANDROID_NDK_ROOT, JAVA_HOME. No deprecated flags:
# deprecation warnings are errors on first-party targets (CMake), and
# this script never passes -Wno-deprecated.
$ErrorActionPreference = "Stop"

$Root = $PSScriptRoot
$QtAndroid = if ($env:MOODBOOST_QT_ANDROID) { $env:MOODBOOST_QT_ANDROID }
             else { Join-Path $env:USERPROFILE "Qt\6.12.0\android_arm64_v8a" }
$QtHost = if ($env:MOODBOOST_QT_HOST) { $env:MOODBOOST_QT_HOST }
          else { Join-Path $env:USERPROFILE "Qt\6.12.0\mingw_64" }
$Sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT }
       else { Join-Path $env:USERPROFILE "Android\Sdk" }
$Ndk = if ($env:ANDROID_NDK_ROOT) { $env:ANDROID_NDK_ROOT }
       else { Join-Path $Sdk "ndk\30.0.16248370" }
$Jdk = if ($env:JAVA_HOME) { $env:JAVA_HOME }
       else { Join-Path $env:USERPROFILE "tools\jdk21" }
$Build = Join-Path $Root "build-android"

$CMake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (-not $CMake) { throw "cmake 4.5.2 not found on PATH" }
$Ninja = (Get-Command ninja -ErrorAction SilentlyContinue).Source
if (-not $Ninja) { throw "ninja 1.13.2 not found on PATH" }
& $CMake --version | Select-Object -First 1
& $Ninja --version

$env:JAVA_HOME = $Jdk
$env:ANDROID_SDK_ROOT = $Sdk
$env:ANDROID_HOME = $Sdk
$env:ANDROID_NDK_ROOT = $Ndk
$env:MOODBOOST_QT_ANDROID = $QtAndroid
$env:MOODBOOST_QT_HOST = $QtHost
$env:Path = "$Jdk\bin;$Sdk\platform-tools;$env:Path"

$Toolchain = Join-Path $QtAndroid "lib\cmake\Qt6\qt.toolchain.cmake"
if (-not (Test-Path $Toolchain)) { throw "Qt 6.12.0 Android toolchain not found at $Toolchain" }
if (-not (Test-Path (Join-Path $Ndk "build\cmake\android.toolchain.cmake"))) {
    throw "NDK r30 (30.0.16248370) not found at $Ndk"
}

# Configure via the shared preset (single source of truth for flags).
& $CMake --preset android-arm64 "-DCMAKE_MAKE_PROGRAM=$Ninja"
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed" }

# Clear stale prepared native libs (e.g. libggml*.so from an earlier
# shared-library build) so they cannot leak into the APK.
$PreparedLibs = Join-Path $Build "android-build\libs\arm64-v8a"
if (Test-Path $PreparedLibs) {
    Get-ChildItem $PreparedLibs -Filter "libggml*.so" -File -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue
    Get-ChildItem $PreparedLibs -Filter "libllama*.so" -File -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue
}

& $CMake --build $Build --target apk --parallel
if ($LASTEXITCODE -ne 0) { throw "APK build failed" }

$Apk = Get-ChildItem -Recurse $Build -Filter "*.apk" |
    Where-Object { $_.FullName -match "android-build" } |
    Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $Apk) { throw "No APK produced under $Build" }

New-Item -ItemType Directory -Force (Join-Path $Root "dist") | Out-Null
$Out = Join-Path $Root "dist\Moodboost-android-arm64-v8a.apk"

# Qt's Release deployment emits an UNSIGNED apk, which Android refuses to
# install. Sign it with a locally generated debug key (testing only --
# use a proper release keystore, outside this script, for distribution).
$UnsignedApk = Get-ChildItem -Recurse $Build -Filter "*unsigned.apk" |
    Where-Object { $_.FullName -match "android-build" } |
    Sort-Object LastWriteTime -Descending | Select-Object -First 1
$SourceApk = if ($UnsignedApk) { $UnsignedApk.FullName } else { $Apk.FullName }

$Keystore = Join-Path $Build "moodboost-debug.keystore"
if (-not (Test-Path $Keystore)) {
    & "$Jdk\bin\keytool.exe" -genkeypair -v -keystore $Keystore -alias moodboost `
        -keyalg RSA -keysize 2048 -validity 10000 -storepass moodboost -keypass moodboost `
        -dname "CN=Moodboost Debug,O=LocalDev,C=IN"
    if ($LASTEXITCODE -ne 0) { throw "keytool failed" }
}
$BuildTools = Join-Path $Sdk "build-tools\37.0.0"
$Aligned = Join-Path $Build "aligned-unsigned.apk"
& "$BuildTools\zipalign.exe" -f -p 4 $SourceApk $Aligned
if ($LASTEXITCODE -ne 0) { throw "zipalign failed" }
& "$BuildTools\apksigner.bat" sign --ks $Keystore --ks-pass pass:moodboost `
    --key-pass pass:moodboost --ks-key-alias moodboost --out $Out $Aligned
if ($LASTEXITCODE -ne 0) { throw "apksigner sign failed" }
& "$BuildTools\apksigner.bat" verify $Out
if ($LASTEXITCODE -ne 0) { throw "apksigner verify failed" }
# Pruned Qt style/tooling libs (CMakeLists.txt qt_import_plugins) must
# not silently reappear.
& python tools\check_apk_pruned.py $Out
if ($LASTEXITCODE -ne 0) { throw "pruned-library check failed" }

$Signed = Get-Item $Out
Write-Host "APK ready (debug-signed): $Out ($([math]::Round($Signed.Length/1MB,2)) MB)"
Write-Host "Install with: adb install -r `"$Out`""
