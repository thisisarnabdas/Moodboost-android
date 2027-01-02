# SPDX-License-Identifier: GPL-3.0-or-later
# Moodboost for Android -- desktop feature parity, Android-first build.
#
# Structure in service of cheap Android devices (APK size, cold startup,
# RAM, battery, storage), not desktop structure for its own sake:
#   * ONE shipped native library (qt_add_executable -> app .so). Feature
#     modules are STATIC+PIC and dead-strip into it; no per-feature .so.
#   * Minimal Qt surface: Core/Gui/Quick/QuickControls2/Network only.
#     No Widgets, Multimedia, Svg, Charts, LinguistTools --
#     each linked Qt module ships its .so + plugins in the APK and is
#     loaded at startup. (QtQuick.Layouts / Controls.Material used by the
#     QML come with Quick/QuickControls2; QJniObject is QtCore on Android;
#     QQml* is Quick's dependency. Nothing in src/ or qml/ needs more --
#     tools/check_architecture.py fails the build if a heavier module is
#     added without a deliberate decision.)
#   * Native deps mirror desktop's JWE set: vendored cjose + Jansson
#     (source, static), vendored OpenSSL + Tor (arm64 .so), fetched
#     MNN -- isolated in cmake/MoodboostDependencies.cmake. No
#     database engine: the vault is one JWE file (moodboost.jwe,
#     PBES2-HS512+A256KW, A256GCM, zlib-compressed JSON payload).
#   * The QML UI (qml/) is byte-identical to the previous Android tree;
#     this file only registers it.
#
# Layer order (dependencies point down only; tools/check_architecture.py):
#   1 vault      mb_vault        (src/vault/core/*; cjose/OpenSSL owner)
#                mb_data         (src/data/repositories/* over VaultStore)
#   2 safety     mb_safety       (SafetyFilter + CrisisClassifier, QtCore)
#   3 features   mb_tor          (TorChat; + chatguard_moderation if present)
#                mb_companion    (AiCompanion; + companion_core if present)
#   4 app        mb_app          (AppController, the QML-facing bridge)
#   5 executable MoodboostAndroid (main.cpp + QML module + resources)
# moderation/ and ai_companion/ are picked up below when present
# (EXISTS-guarded) and linked only if they define the expected targets.
cmake_minimum_required(VERSION 3.21)

# No version is hard-coded in source. An explicit
# -DMOODBOOST_ANDROID_VERSION_NAME=X.Y (release CI passes the next tag)
# wins; otherwise derive it from git tags in this checkout. 0.0 is the
# unversioned source fallback.
function(_moodboost_parse_version_tags tags out_major out_minor)
    set(_best_major -1)
    set(_best_minor -1)
    string(REPLACE "\n" ";" _tag_list "${tags}")
    foreach(_tag IN LISTS _tag_list)
        string(STRIP "${_tag}" _tag)
        if(_tag MATCHES "^v([0-9]+)[.]([0-9])$")
            set(_major "${CMAKE_MATCH_1}")
            set(_minor "${CMAKE_MATCH_2}")
            if(_major GREATER _best_major
               OR (_major EQUAL _best_major AND _minor GREATER _best_minor))
                set(_best_major "${_major}")
                set(_best_minor "${_minor}")
            endif()
        endif()
    endforeach()
    set(${out_major} "${_best_major}" PARENT_SCOPE)
    set(${out_minor} "${_best_minor}" PARENT_SCOPE)
endfunction()

set(MOODBOOST_ANDROID_VERSION_NAME "" CACHE STRING "Moodboost Android version name (major.minor); empty resolves from git tags")
if(NOT MOODBOOST_ANDROID_VERSION_NAME STREQUAL "")
    if(NOT MOODBOOST_ANDROID_VERSION_NAME MATCHES "^[0-9]+[.][0-9]$")
        message(FATAL_ERROR "MOODBOOST_ANDROID_VERSION_NAME must be major.minor with one minor digit (got '${MOODBOOST_ANDROID_VERSION_NAME}')")
    endif()
else()
    set(_mb_resolved_version "")
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.git")
        find_package(Git QUIET)
        if(GIT_EXECUTABLE)
            execute_process(
                COMMAND "${GIT_EXECUTABLE}" tag --points-at HEAD --list "v*"
                WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
                OUTPUT_VARIABLE _mb_head_tags
                OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_QUIET)
            _moodboost_parse_version_tags("${_mb_head_tags}" _mb_head_major _mb_head_minor)
            if(_mb_head_major GREATER_EQUAL 0)
                set(_mb_resolved_version "${_mb_head_major}.${_mb_head_minor}")
            else()
                execute_process(
                    COMMAND "${GIT_EXECUTABLE}" tag --list "v*"
                    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
                    OUTPUT_VARIABLE _mb_all_tags
                    OUTPUT_STRIP_TRAILING_WHITESPACE
                    ERROR_QUIET)
                _moodboost_parse_version_tags("${_mb_all_tags}" _mb_major _mb_minor)
                if(_mb_major GREATER_EQUAL 0)
                    if(_mb_minor GREATER_EQUAL 9)
                        math(EXPR _mb_next_major "${_mb_major} + 1")
                        set(_mb_resolved_version "${_mb_next_major}.0")
                    else()
                        math(EXPR _mb_next_minor "${_mb_minor} + 1")
                        set(_mb_resolved_version "${_mb_major}.${_mb_next_minor}")
                    endif()
                endif()
            endif()
        endif()
    endif()
    if(_mb_resolved_version STREQUAL "")
        set(_mb_resolved_version "0.0")
    endif()
    set(MOODBOOST_ANDROID_VERSION_NAME "${_mb_resolved_version}")
endif()

string(REPLACE "." ";" _mb_version_parts "${MOODBOOST_ANDROID_VERSION_NAME}")
list(GET _mb_version_parts 0 _mb_version_major)
list(GET _mb_version_parts 1 _mb_version_minor)
math(EXPR _mb_version_code_default "${_mb_version_major} * 10 + ${_mb_version_minor}")
if(_mb_version_code_default LESS 1)
    set(_mb_version_code_default 1)
endif()
set(MOODBOOST_ANDROID_VERSION_CODE "${_mb_version_code_default}" CACHE STRING "Moodboost Android version code")

project(MoodboostAndroid
    VERSION ${MOODBOOST_ANDROID_VERSION_NAME}
    DESCRIPTION "Private, offline-first mood/journal companion for Android"
    LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# AUTOMOC on for first-party Q_OBJECT bridges (per-target in
# mb_add_feature_module); AUTORCC/AUTOUIC off globally -- resources are
# added explicitly with qt_add_resources() so compression options and
# asset splits stay visible, and third-party trees are never scanned.
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC OFF)
set(CMAKE_AUTOUIC OFF)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(MoodboostCompiler)
include(MoodboostFeature)
include(MoodboostQml)

option(MOODBOOST_BUILD_TESTS
    "Build host core tests (desktop-host only; ignored on Android)" OFF)
option(MOODBOOST_HOST_CORE_ONLY
    "Configure only QtCore-level modules + tests for the host (vault/data/safety; no app, no MNN, no vendored Android .so)" OFF)

# Clang + lld gate: fails configure on GCC/MSVC. On Android the Qt/NDK
# toolchain provides NDK Clang; CI additionally asserts the compiler ID
# from the cache so a toolchain mix-up cannot silently ship.
moodboost_require_clang()

if(ANDROID AND MOODBOOST_BUILD_TESTS)
    message(WARNING "MOODBOOST_BUILD_TESTS is for desktop-host core tests; "
        "ignoring it in the Android build (tests would bloat the APK).")
    set(MOODBOOST_BUILD_TESTS OFF)
endif()
if(MOODBOOST_BUILD_TESTS)
    enable_testing()
endif()

# Qt 6.12.0 exactly, same pin as desktop. Test is requested only for host
# test builds so it can never leak into the APK.
set(_mb_qt_components Core Concurrent Gui Quick QuickControls2 Network)
if(ANDROID)
    # AppController.cpp includes <QtCore/private/qandroidextras_p.h> for
    # QtAndroidPrivate::startActivity (SAF backup-picker result callback;
    # no public Qt 6.12 equivalent). Private headers are only on the
    # include path when Qt6::CorePrivate is linked. Safe here because Qt
    # is pinned to exactly 6.12.0 above.
    list(APPEND _mb_qt_components CorePrivate)
endif()
if(MOODBOOST_BUILD_TESTS)
    list(APPEND _mb_qt_components Test)
endif()
find_package(Qt6 6.12.0 EXACT REQUIRED COMPONENTS ${_mb_qt_components})

qt_standard_project_setup(REQUIRES 6.12)
set(CMAKE_AUTOUIC OFF)
# qt_standard_project_setup enables AUTOMOC/AUTORCC globally; restore the
# explicit-resource policy (first-party targets opt into AUTOMOC via
# mb_add_feature_module, third-party targets are isolated OFF).
set(CMAKE_AUTORCC OFF)

message(STATUS "Moodboost Android requires Qt 6.12.0 exactly; found Qt ${Qt6_VERSION}")
if(NOT Qt6_VERSION VERSION_EQUAL "6.12.0")
    message(FATAL_ERROR "Qt 6.12.0 is required exactly (found ${Qt6_VERSION}).")
endif()

# Android ABI: arm64-v8a only by default. Every vendored prebuilt
# artifact (OpenSSL/libtor) is arm64; adding armeabi-v7a/x86_64 would need
# those rebuilt per ABI and would multiply APK size unless split per ABI.
# Packaging is split-per-ABI ready: QT_ANDROID_ABIS lists what
# androiddeployqt packages, and the `aab` target produces an app bundle
# that Play splits per ABI/device. Keep this list at one ABI unless the
# vendored deps exist for the added ABI.
if(ANDROID AND NOT DEFINED ANDROID_ABI)
    set(ANDROID_ABI "arm64-v8a")
endif()

include(MoodboostDependencies)

# ---------------------------------------------------------------------------
# Feature modules (STATIC + PIC, dead-stripped into the single app .so).
# ---------------------------------------------------------------------------

# Layer 1: vault. Desktop src/vault/core/* ported verbatim (namespace
# moodboost, same class/API names); sole owner of cjose/OpenSSL
# includes/links. Builds on host too (system OpenSSL) so the
# linux-host-tests preset can run vault/data/interop tests -- the old
# Android-only vault made the storage layer untestable off-device.
# Include roots mirror desktop: src/vault makes "core/VaultStore.h"
# resolve, src/ (added by mb_add_feature_module) makes flat bridge
# headers and a possible src/core/Types.h resolve.
mb_add_feature_module(mb_vault
    ALIAS Moodboost::Vault
    QT_COMPONENTS Core Concurrent
    SOURCES
        src/vault/core/Types.h
        src/vault/core/SecureBuffer.h
        src/vault/core/SecureBuffer.cpp
        src/vault/core/CryptoUtils.h
        src/vault/core/CryptoUtils.cpp
        src/vault/core/JweVault.h
        src/vault/core/JweVault.cpp
        src/vault/core/VaultStore.h
        src/vault/core/VaultStore.cpp
        src/vault/core/VaultService.h
        src/vault/core/VaultService.cpp
    PUBLIC_LIBRARIES
        Qt6::Core
    PRIVATE_LIBRARIES
        cjose::cjose
        OpenSSL::Crypto
        Qt6::Concurrent
)
target_include_directories(mb_vault PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/vault")

# Layer 1: data repositories over the in-memory VaultStore JSON document
# (desktop src/data/repositories/*, same names/APIs). Desktop mb_data
# also carries Qt Gui models; Android ships no models, and the
# repositories use QtCore only, so Gui is deliberately not linked here
# (APK/startup weight). Chat history is NOT persisted (session only),
# matching desktop -- there is no chat repository.
mb_add_feature_module(mb_data
    ALIAS Moodboost::Data
    QT_COMPONENTS Core
    SOURCES
        src/data/JsonHelpers.h
        src/data/repositories/MoodRepository.h
        src/data/repositories/MoodRepository.cpp
        src/data/repositories/TaskRepository.h
        src/data/repositories/TaskRepository.cpp
        src/data/repositories/GratitudeRepository.h
        src/data/repositories/GratitudeRepository.cpp
        src/data/repositories/GameStatsRepository.h
        src/data/repositories/GameStatsRepository.cpp
        src/data/repositories/AchievementRepository.h
        src/data/repositories/AchievementRepository.cpp
        src/data/repositories/ContentRepository.h
        src/data/repositories/ContentRepository.cpp
        src/data/repositories/FeedbackRepository.h
        src/data/repositories/FeedbackRepository.cpp
        src/data/repositories/SettingsRepository.h
        src/data/repositories/SettingsRepository.cpp
    PUBLIC_LIBRARIES
        Qt6::Core
        mb_vault
)
target_include_directories(mb_data PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/data")

# Desktop vault/data headers include "core/Types.h" (desktop
# src/foundation/core/Types.h; Android port places it at
# src/vault/core/Types.h, resolved via the src/vault root above). If a
# foundation layout ever appears, expose that root too.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/foundation/core/Types.h")
    target_include_directories(mb_vault PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src/foundation")
    target_include_directories(mb_data PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src/foundation")
endif()

# Layer 2: safety pipeline (QtCore only; host-testable).
mb_add_feature_module(mb_safety
    ALIAS Moodboost::Safety
    QT_COMPONENTS Core
    SOURCES
        src/SafetyFilter.h
        src/SafetyFilter.cpp
        src/CrisisClassifier.h
        src/CrisisClassifier.cpp
    PUBLIC_LIBRARIES
        Qt6::Core
)

# Optional desktop-parity modules from other slices. Guarded so this
# build file configures before/without them; when present they must
# define chatguard_moderation / companion_core (desktop target names).
# Their own tests follow MOODBOOST_BUILD_TESTS and never build for Android.
set(CHATGUARD_BUILD_TESTS ${MOODBOOST_BUILD_TESTS} CACHE BOOL "" FORCE)
set(COMPANION_BUILD_TESTS ${MOODBOOST_BUILD_TESTS} CACHE BOOL "" FORCE)
set(CHATGUARD_ENABLE_STAGE2 OFF CACHE BOOL
    "Stage 2 ONNX classifier: OFF on Android (APK/RAM; Stage 1 only)" FORCE)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/moderation/CMakeLists.txt")
    add_subdirectory(moderation)
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/ai_companion/CMakeLists.txt")
    add_subdirectory(ai_companion)
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/ai_helpers/CMakeLists.txt")
    add_subdirectory(src/ai_helpers)
endif()
# (No companion storage-migration link: chat history is session-only in
# the JWE design, so there is nothing to migrate or persist.)

if(NOT MOODBOOST_HOST_CORE_ONLY)
    # Layer 3: Tor chat bridge. Links ChatGuard when the moderation
    # module is present; dl for dlopen/dlsym of the bundled libtor.so.
    set(_mb_tor_private_libs Qt6::Core Qt6::Network)
    if(TARGET chatguard_moderation)
        list(APPEND _mb_tor_private_libs chatguard_moderation)
    endif()
    if(ANDROID)
        list(APPEND _mb_tor_private_libs dl)
    endif()
    mb_add_feature_module(mb_tor
        ALIAS Moodboost::Tor
        QT_COMPONENTS Core Network
        SOURCES
            src/TorChat.h
            src/TorChat.cpp
        PUBLIC_LIBRARIES
            Qt6::Core
        PRIVATE_LIBRARIES
            ${_mb_tor_private_libs}
    )

    # Layer 3: AI companion bridge. Sole first-party owner of the MNN
    # link (via companion_core when present, directly otherwise).
    set(_mb_companion_private_libs Qt6::Core Qt6::Gui Qt6::Network mb_safety)
    if(TARGET mb_ai_helpers)
        list(APPEND _mb_companion_private_libs mb_ai_helpers)
    endif()
    mb_add_feature_module(mb_companion
        ALIAS Moodboost::Companion
        QT_COMPONENTS Core Gui Network
        SOURCES
            src/AiCompanion.h
            src/AiCompanion.cpp
        PUBLIC_LIBRARIES
            Qt6::Core
            companion_core
        PRIVATE_LIBRARIES
            ${_mb_companion_private_libs}
    )

    # Layer 4: app bridge exposed to QML as `app`. AppController.h
    # includes the layer-1..3 bridge headers, hence PUBLIC links.
    set(_mb_app_public_libs Qt6::Core mb_vault mb_data mb_safety mb_tor mb_companion)
    set(_mb_app_private_libs Qt6::Gui Qt6::Network)
    if(ANDROID)
        list(APPEND _mb_app_private_libs Qt6::CorePrivate)
    endif()
    mb_add_feature_module(mb_app
        ALIAS Moodboost::App
        QT_COMPONENTS Core Gui Network
        SOURCES
            src/AppController.h
            src/AppController.cpp
        PUBLIC_LIBRARIES
            ${_mb_app_public_libs}
        PRIVATE_LIBRARIES
            ${_mb_app_private_libs}
    )
endif()

# ---------------------------------------------------------------------------
# Host core tests (desktop-host only): vault/data/interop + checkers in
# tests/; moderation/ai_companion tests register via their subdirs.
# ---------------------------------------------------------------------------
if(MOODBOOST_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()

if(MOODBOOST_HOST_CORE_ONLY)
    message(STATUS "Moodboost: host core-only configure done "
        "(no app target; run ctest for core tests).")
    return()
endif()

# ---------------------------------------------------------------------------
# The single shipped native library + QML module.
# ---------------------------------------------------------------------------
# Resource OBJECT libraries from the optional modules (ChatGuard stage-1
# asset, ai_helpers English gate data) are absorbed into their static
# module archives by CMake. Linker archive extraction only pulls members
# that resolve a referenced symbol, and the generated qrc registration
# object exports none -- so link those objects directly into the app
# module or the resources are missing at runtime (moderation/Tor chat
# error, English gate files absent).
set(_mb_bundled_resource_objects)
if(TARGET chatguard_resources)
    list(APPEND _mb_bundled_resource_objects
        $<TARGET_OBJECTS:chatguard_resources>)
endif()
if(TARGET english_gate_resources)
    list(APPEND _mb_bundled_resource_objects
        $<TARGET_OBJECTS:english_gate_resources>)
endif()
qt_add_executable(MoodboostAndroid
    src/main.cpp
    ${_mb_bundled_resource_objects}
)
moodboost_harden_target(MoodboostAndroid)
target_compile_definitions(MoodboostAndroid PRIVATE
    MOODBOOST_APP_VERSION="${PROJECT_VERSION}")
# Qt's Android platform plugin resolves the app entry point with
# dlsym(handle, "main") ("Could not find main method" otherwise), so
# main() must stay exported. The hidden-visibility size policy above
# would otherwise hide it and --gc-sections would drop it entirely.
set_target_properties(MoodboostAndroid PROPERTIES
    CXX_VISIBILITY_PRESET default
    VISIBILITY_INLINES_HIDDEN OFF
    AUTOMOC ON AUTOUIC OFF AUTORCC OFF
    OUTPUT_NAME "MoodboostAndroid"
)

# Theme.qml is a pragma Singleton; QML-only singletons must also be
# flagged explicitly or qmldir registers Theme as a plain (non-singleton)
# type and every Theme.* access fails at runtime.
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

# Explicit QML file list (never globbed): adding a page is a deliberate
# UI change. Aliases are bare file names, matching `import
# MoodboostAndroid` in the QML.
set(_mb_qml_files
    qml/Main.qml
    qml/Theme.qml
    qml/Card.qml
    qml/PageHeader.qml
    qml/HomePage.qml
    qml/JournalPage.qml
    qml/TasksPage.qml
    qml/CalmPage.qml
    qml/InsightsPage.qml
    qml/CompanionPage.qml
    qml/LibraryPage.qml
    qml/MorePage.qml
    qml/SupportPage.qml
    qml/TorChatPage.qml
    qml/AuthPage.qml
    qml/TicTacToePage.qml
    qml/MemoryPage.qml
    qml/Game2048Page.qml
    qml/SnakePage.qml
    qml/MinesweeperPage.qml
    qml/TetrisPage.qml
    qml/AchievementsPage.qml
    qml/BreathingPage.qml
    qml/GratitudePage.qml
)
moodboost_alias_qml_files(${_mb_qml_files})
qt_add_qml_module(MoodboostAndroid
    URI MoodboostAndroid
    VERSION 1.0
    RESOURCE_PREFIX "/qt/qml"
    QML_FILES ${_mb_qml_files}
)

# Split resources by asset class so each rcc array compiles in parallel
# and a data-only change does not recompile the logo (and vice versa).
# JSON is compressed (--threshold 10, see MoodboostQml.cmake); the PNG is
# already compressed and rcc stores it raw when compression cannot pay.
# The ChatGuard asset ships via moderation/'s own qt_add_resources
# (:/moderation/chatguard_stage1.bin, same compression policy) -- it is
# deliberately NOT duplicated here.
# Add any new data/*.json to bundled_data deliberately (APK bytes).
qt_add_resources(MoodboostAndroid bundled_data
    PREFIX "/"
    OPTIONS ${MOODBOOST_RESOURCE_OPTIONS}
    FILES
        data/affirmations.json
        data/gratitude_prompts.json
        data/helplines.json
        data/crisis_phrases.json
        data/ai_models.json
        data/safety_classifier.json
        data/crisis_response.json
        data/approved_responses.json
        data/output_blocklist.json
        data/affirmations_bn.json
)
qt_add_resources(MoodboostAndroid app_logo
    PREFIX "/"
    OPTIONS ${MOODBOOST_RESOURCE_OPTIONS}
    FILES
        qml/assets/app_logo.png
)

# UI translations (bn/es; untranslated strings fall back to English).
# Backend loads :/i18n/moodboost_<code>.qm. .ts sources in translations/.
qt_add_resources(MoodboostAndroid ui_translations
    PREFIX "/i18n"
    OPTIONS ${MOODBOOST_RESOURCE_OPTIONS}
    FILES
        translations/moodboost_bn.qm
        translations/moodboost_es.qm
)

target_link_libraries(MoodboostAndroid PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::Network
    mb_app
)

if(ANDROID)
    # Release strip: drop the symbol table from the shipped .so (smaller
    # APK, faster load). RelWithDebInfo keeps symbols for crash
    # symbolication; ship RelWithDebInfo artifacts only to testers.
    target_link_options(MoodboostAndroid PRIVATE
        "$<$<CONFIG:Release>:-Wl,--strip-all>"
        # 16 KB page-size alignment (Android 15+ devices): without it the
        # app fails to load on 16 KB-page hardware.
        "-Wl,-z,max-page-size=16384"
        "-Wl,-z,common-page-size=16384"
    )
    # OpenSSL 3.5.10: single libssl_3.so/libcrypto_3.so pair (SONAMEs
    # carry the _3 suffix via the revendor shlib_variant patch) serving
    # both Qt TLS dlopen and the cjose/mb_vault DT_NEEDED on
    # libcrypto_3.so -- no duplicate plain copies. libtor.so is dlopened
    # in-process by TorChat. All arm64-v8a, 16 KB aligned; split-per-ABI
    # packaging keeps other ABIs clean. cjose/Jansson are static source
    # builds dead-stripped into the app .so, so they add no extra libs.
    set_target_properties(MoodboostAndroid PROPERTIES
        QT_ANDROID_EXTRA_LIBS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/tor/libtor.so;${CMAKE_CURRENT_SOURCE_DIR}/third_party/openssl/arm64-v8a/libssl_3.so;${CMAKE_CURRENT_SOURCE_DIR}/third_party/openssl/arm64-v8a/libcrypto_3.so"
        QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android"
        QT_ANDROID_PACKAGE_NAME "io.moodboost.android"
        QT_ANDROID_VERSION_CODE ${MOODBOOST_ANDROID_VERSION_CODE}
        QT_ANDROID_VERSION_NAME "${PROJECT_VERSION}"
        QT_ANDROID_TARGET_SDK_VERSION 37
        QT_ANDROID_COMPILE_SDK_VERSION "37.0"
        QT_ANDROID_MIN_SDK_VERSION 28
        QT_ANDROID_SDK_BUILD_TOOLS_REVISION "37.0.0"
        QT_ANDROID_ABIS "arm64-v8a"
    )
    # APK size: the UI style is fixed to Material in src/main.cpp
    # (QT_QUICK_CONTROLS_STYLE) and QML imports only QtQuick,
    # QtQuick.Controls(.Material) and QtQuick.Layouts, so the
    # FluentWinUI3/Imagine/Universal/Fusion styles (pulled in by
    # QtQuick.Controls' optional qmldir imports), QtQuick.Effects
    # (only FluentWinUI3 QML uses it), the offscreen platform plugin
    # and the QML debugging/tooling plugins are never loaded.
    # Material + Basic (Material's dependency and Qt's fallback
    # style) stay.
    #
    # qt_import_plugins excludes the qmltooling plugin type from
    # dynamic-plugin deployment (Qt 6.12 docs, qt-import-plugins).
    # It does NOT stop androiddeployqt's qmlimportscanner from
    # deploying the unused style libraries, so deployment is pinned
    # explicitly with QT_ANDROID_DEPLOYMENT_DEPENDENCIES (Qt docs:
    # overrides automatic detection entirely; paths relative to the
    # Qt install root, in loading order -- order below is the order
    # androiddeployqt itself generated in libs.xml for Qt 6.12.0,
    # minus the pruned libraries). Qt is pinned to exactly 6.12.0,
    # so this list cannot drift silently; tools/check_apk_pruned.py
    # (CI + build-apk.xsh) fails if a pruned library reappears or a
    # required one goes missing. When the Qt pin moves, regenerate
    # this list from a stock build's APK + libs.xml.
    qt_import_plugins(MoodboostAndroid
        EXCLUDE_BY_TYPE qmltooling
    )
    set_property(TARGET MoodboostAndroid PROPERTY
        QT_ANDROID_DEPLOYMENT_DEPENDENCIES
            lib/libQt6Core_arm64-v8a.so
            lib/libQt6Concurrent_arm64-v8a.so
            lib/libQt6Network_arm64-v8a.so
            lib/libQt6Qml_arm64-v8a.so
            lib/libQt6Gui_arm64-v8a.so
            lib/libQt6Svg_arm64-v8a.so
            lib/libQt6OpenGL_arm64-v8a.so
            lib/libQt6QmlModels_arm64-v8a.so
            lib/libQt6QmlWorkerScript_arm64-v8a.so
            lib/libQt6QmlMeta_arm64-v8a.so
            lib/libQt6Quick_arm64-v8a.so
            lib/libQt6QuickTemplates2_arm64-v8a.so
            lib/libQt6QuickControls2Impl_arm64-v8a.so
            lib/libQt6QuickControls2_arm64-v8a.so
            lib/libQt6QuickControls2BasicStyleImpl_arm64-v8a.so
            lib/libQt6QuickControls2Basic_arm64-v8a.so
            lib/libQt6QuickControls2MaterialStyleImpl_arm64-v8a.so
            lib/libQt6QuickControls2Material_arm64-v8a.so
            lib/libQt6QuickLayouts_arm64-v8a.so
            lib/libQt6QuickShapes_arm64-v8a.so
            plugins/platforms/libplugins_platforms_qtforandroid_arm64-v8a.so
            plugins/tls/libplugins_tls_qopensslbackend_arm64-v8a.so
            plugins/networkinformation/libplugins_networkinformation_qandroidnetworkinformation_arm64-v8a.so
            plugins/imageformats/libplugins_imageformats_qjpeg_arm64-v8a.so
            plugins/imageformats/libplugins_imageformats_qgif_arm64-v8a.so
            plugins/imageformats/libplugins_imageformats_qico_arm64-v8a.so
            plugins/imageformats/libplugins_imageformats_qsvg_arm64-v8a.so
            plugins/iconengines/libplugins_iconengines_qsvgicon_arm64-v8a.so
            qml/QtQml/libqml_QtQml_qmlplugin_arm64-v8a.so
            qml/QtQml/Models/libqml_QtQml_Models_modelsplugin_arm64-v8a.so
            qml/QtQml/WorkerScript/libqml_QtQml_WorkerScript_workerscriptplugin_arm64-v8a.so
            qml/QtQuick/libqml_QtQuick_qtquick2plugin_arm64-v8a.so
            qml/QtQuick/Window/libqml_QtQuick_Window_quickwindowplugin_arm64-v8a.so
            qml/QtQuick/Layouts/libqml_QtQuick_Layouts_qquicklayoutsplugin_arm64-v8a.so
            qml/QtQuick/Shapes/libqml_QtQuick_Shapes_qmlshapesplugin_arm64-v8a.so
            qml/QtQuick/Templates/libqml_QtQuick_Templates_qtquicktemplates2plugin_arm64-v8a.so
            qml/QtQuick/Controls/libqml_QtQuick_Controls_qtquickcontrols2plugin_arm64-v8a.so
            qml/QtQuick/Controls/impl/libqml_QtQuick_Controls_impl_qtquickcontrols2implplugin_arm64-v8a.so
            qml/QtQuick/Controls/Basic/libqml_QtQuick_Controls_Basic_qtquickcontrols2basicstyleplugin_arm64-v8a.so
            qml/QtQuick/Controls/Basic/impl/libqml_QtQuick_Controls_Basic_impl_qtquickcontrols2basicstyleimplplugin_arm64-v8a.so
            qml/QtQuick/Controls/Material/libqml_QtQuick_Controls_Material_qtquickcontrols2materialstyleplugin_arm64-v8a.so
            qml/QtQuick/Controls/Material/impl/libqml_QtQuick_Controls_Material_impl_qtquickcontrols2materialstyleimplplugin_arm64-v8a.so
            jar/Qt6Android.jar
            jar/Qt6AndroidNetwork.jar
            jar/Qt6AndroidNetworkInformationBackend.jar
            jar/Qt6AndroidQuick.jar
            # qmldir files for the kept QML modules: with
            # deployment-dependencies set, androiddeployqt skips
            # createRCC, so the module qmldirs must be listed
            # explicitly or QML imports cannot resolve at runtime.
            qml/QtQml/qmldir
            qml/QtQml/Models/qmldir
            qml/QtQml/WorkerScript/qmldir
            qml/QtQuick/qmldir
            qml/QtQuick/Window/qmldir
            qml/QtQuick/Layouts/qmldir
            qml/QtQuick/Shapes/qmldir
            qml/QtQuick/Templates/qmldir
            qml/QtQuick/Controls/qmldir
            qml/QtQuick/Controls/impl/qmldir
            qml/QtQuick/Controls/Basic/qmldir
            qml/QtQuick/Controls/Basic/impl/qmldir
            qml/QtQuick/Controls/Material/qmldir
            qml/QtQuick/Controls/Material/impl/qmldir
    )
endif()
