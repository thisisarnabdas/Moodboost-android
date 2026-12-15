# Build the Moodboost Android APK locally (Windows).
# Expects the portable toolchain installed by setup (Qt 6.8.3 android +
# desktop host, Android SDK, JDK 17) under the user profile.
$ErrorActionPreference = "Stop"

$Root   = $PSScriptRoot
$QtRoot = "C:\Users\DAS\Qt\6.8.3\android_arm64_v8a"
$Sdk    = "C:\Users\DAS\Android\Sdk"
$Jdk    = "C:\Users\DAS\tools\jdk17"
$Build  = Join-Path $Root "build-android"

# Prefer CLion-bundled CMake/Ninja if they are not on PATH.
$CMake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (-not $CMake) { $CMake = "C:\Users\DAS\AppData\Local\Programs\CLion\bin\cmake\win\x64\bin\cmake.exe" }
$Ninja = (Get-Command ninja -ErrorAction SilentlyContinue).Source
if (-not $Ninja) { $Ninja = "C:\Users\DAS\AppData\Local\Programs\CLion\bin\ninja\win\x64\ninja.exe" }

$env:JAVA_HOME = $Jdk
$env:ANDROID_SDK_ROOT = $Sdk
$env:ANDROID_HOME = $Sdk
$env:ANDROID_NDK_ROOT = "$Sdk\ndk\26.3.11579264"
$env:Path = "$Jdk\bin;$Sdk\platform-tools;$env:Path"
# ggml (llama.cpp) requires a git executable at configure time.
$GitCmd = "C:\Users\DAS\tools\mingit\cmd"
if (Test-Path "$GitCmd\git.exe") { $env:Path = "$GitCmd;$env:Path" }

$Toolchain = Join-Path $QtRoot "lib\cmake\Qt6\qt.toolchain.cmake"
if (-not (Test-Path $Toolchain)) { throw "Qt Android toolchain not found at $Toolchain" }

# Always (re)configure: cheap, and picks up CMakeLists/host-path changes.
if ($true) {
    & $CMake -S $Root -B $Build -G Ninja `
        "-DCMAKE_TOOLCHAIN_FILE=$Toolchain" `
        "-DANDROID_ABI=arm64-v8a" `
        "-DANDROID_SDK_ROOT=$Sdk" `
        "-DANDROID_NDK_ROOT=$env:ANDROID_NDK_ROOT" `
        "-DCMAKE_BUILD_TYPE=Release" `
        "-DQT_HOST_PATH=C:/Users/DAS/Qt/6.8.3/mingw_64" `
        "-DCMAKE_MAKE_PROGRAM=$Ninja"
    if ($LASTEXITCODE -ne 0) { throw "CMake configure failed" }
}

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
# use a proper release keystore for store distribution).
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
$BuildTools = "$Sdk\build-tools\35.0.0"
$Aligned = Join-Path $Build "aligned-unsigned.apk"
& "$BuildTools\zipalign.exe" -f -p 4 $SourceApk $Aligned
if ($LASTEXITCODE -ne 0) { throw "zipalign failed" }
& "$BuildTools\apksigner.bat" sign --ks $Keystore --ks-pass pass:moodboost `
    --key-pass pass:moodboost --ks-key-alias moodboost --out $Out $Aligned
if ($LASTEXITCODE -ne 0) { throw "apksigner sign failed" }
& "$BuildTools\apksigner.bat" verify $Out
if ($LASTEXITCODE -ne 0) { throw "apksigner verify failed" }

$Signed = Get-Item $Out
Write-Host "APK ready (signed): $Out ($([math]::Round($Signed.Length/1MB,2)) MB)"
Write-Host "Install with: adb install -r `"$Out`""
