# SPDX-License-Identifier: GPL-3.0-or-later
# Moodboost for Android — lightweight C++17 + QML port.
# Minimal Qt surface: Core/Gui/Quick/QuickControls2/Network (no Widgets,
# Multimedia, Svg or Charts). Native deps are vendored under third_party/:
# llama.cpp (AI companion), SQLCipher + Botan (desktop-compatible vault),
# libtor.so (Tor chat) and OpenSSL shared libs (Qt TLS backend).
# See README.md and third_party/NOTICE.md.
cmake_minimum_required(VERSION 3.21)

project(MoodboostAndroid
    VERSION 1.1.0
    DESCRIPTION "Private, offline-first mood/journal companion for Android"
    LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS
    Core
    Gui
    Quick
    QuickControls2
    Network
)

qt_standard_project_setup(REQUIRES 6.5)

# ---------------------------------------------------------------------------
# llama.cpp (on-device AI companion) — same pinned tag as the desktop app.
# Fetched as a zip (no git needed). CPU backend only, arm64-v8a.
# ---------------------------------------------------------------------------
include(FetchContent)
set(LLAMA_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_SERVER OFF CACHE BOOL "" FORCE)
set(LLAMA_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(LLAMA_CURL OFF CACHE BOOL "" FORCE)
set(GGML_NATIVE OFF CACHE BOOL "" FORCE)
set(GGML_CPU_ALL_VARIANTS OFF CACHE BOOL "" FORCE)
# Static ggml/llama linked into the app .so: shared ggml builds need
# libomp.so at runtime, which Qt deployment does not package (crash on
# device: UnsatisfiedLinkError libomp.so). GGML_OPENMP=OFF uses ggml's
# own CPU thread pool instead.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(GGML_OPENMP OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    llamacpp
    URL https://github.com/ggml-org/llama.cpp/archive/refs/tags/b13023.zip
)
FetchContent_MakeAvailable(llamacpp)

# --- SQLCipher (vendored amalgamation, OpenSSL provider) -------------------
# Desktop parity: desktop links system SQLCipher built with the OpenSSL
# provider (+ OpenSSL::Crypto) and uses Botan only for Argon2id. The
# earlier custom Botan SQLCipher provider produced files that could not
# be reopened, so Android now uses the same OpenSSL provider.
add_library(openssl_crypto SHARED IMPORTED GLOBAL)
set_target_properties(openssl_crypto PROPERTIES
    IMPORTED_LOCATION ${CMAKE_CURRENT_SOURCE_DIR}/third_party/openssl/arm64-v8a/libcrypto.so
)
add_library(sqlcipher STATIC third_party/sqlcipher/sqlite3.c)
target_include_directories(sqlcipher PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/sqlcipher)
target_include_directories(sqlcipher PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/openssl/include)
target_link_libraries(sqlcipher PUBLIC openssl_crypto)
target_compile_definitions(sqlcipher PRIVATE
    SQLITE_HAS_CODEC=1
    SQLITE_THREADSAFE=0
    SQLITE_OMIT_LOAD_EXTENSION=1
    SQLITE_TEMP_STORE=2
    SQLCIPHER_CRYPTO_OPENSSL=1
)
set_target_properties(sqlcipher PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    COMPILE_OPTIONS "-fvisibility=hidden"
)

# --- Botan (vendored static arm64 build, see third_party/botan) ----------=
add_library(botan STATIC IMPORTED GLOBAL)
set_target_properties(botan PROPERTIES
    IMPORTED_LOCATION ${CMAKE_CURRENT_SOURCE_DIR}/third_party/botan/lib/libbotan-3.a
    INTERFACE_INCLUDE_DIRECTORIES ${CMAKE_CURRENT_SOURCE_DIR}/third_party/botan/include
)

# Botan-facing vault units need C++20 (Botan 3 headers); isolate them
# in their own C++20 static library so the app and llama.cpp stay C++17
# (a global C++20 breaks CMake dependency scanning for llama here).
add_library(moodboost_vault STATIC
    src/Vault.h
    src/Vault.cpp
)
set_target_properties(moodboost_vault PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_include_directories(moodboost_vault PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(moodboost_vault PUBLIC Qt6::Core sqlcipher botan)

qt_add_executable(MoodBoostAndroid
    src/main.cpp
    src/Database.h
    src/Database.cpp
    src/AppController.h
    src/AppController.cpp
    src/TorChat.h
    src/TorChat.cpp
    src/AiCompanion.h
    src/AiCompanion.cpp
    src/CrisisClassifier.h
    src/CrisisClassifier.cpp
    src/SafetyFilter.h
    src/SafetyFilter.cpp
)

# Theme.qml is a pragma Singleton; QML-only singletons must also be
# flagged explicitly or qmldir registers Theme as a plain (non-singleton)
# type and every Theme.* access fails at runtime.
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_qml_module(MoodBoostAndroid
    URI MoodboostAndroid
    VERSION 1.0
    RESOURCE_PREFIX "/qt/qml"
    QML_FILES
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

# Bundled offline content (ported verbatim from the desktop app).
qt_add_resources(MoodBoostAndroid bundled_data
    PREFIX "/"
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

# App logo (same artwork as desktop resources/icons/app_logo.png).
qt_add_resources(MoodBoostAndroid app_logo
    PREFIX "/"
    FILES
        qml/assets/app_logo.png
)

target_link_libraries(MoodBoostAndroid PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::Network
    llama
    moodboost_vault
)

if(ANDROID)
    # dlopen/dlsym for the bundled libtor.so (in-process Tor, see TorChat).
    # OpenSSL: plain names for SQLCipher's DT_NEEDED, plus libssl_3.so /
    # libcrypto_3.so copies because Qt's TLS backend dlopens the
    # "ssl_3"/"crypto_3" suffixed names on Android (and the installer
    # only extracts *.so files, never *.so.3).
    target_link_libraries(MoodBoostAndroid PRIVATE dl)
    set_target_properties(MoodBoostAndroid PROPERTIES
        QT_ANDROID_EXTRA_LIBS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/tor/libtor.so;${CMAKE_CURRENT_SOURCE_DIR}/third_party/openssl/arm64-v8a/libssl.so;${CMAKE_CURRENT_SOURCE_DIR}/third_party/openssl/arm64-v8a/libcrypto.so;${CMAKE_CURRENT_SOURCE_DIR}/third_party/openssl/arm64-v8a/libssl_3.so;${CMAKE_CURRENT_SOURCE_DIR}/third_party/openssl/arm64-v8a/libcrypto_3.so"
        QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android"
        QT_ANDROID_PACKAGE_NAME "io.moodboost.android"
        QT_ANDROID_VERSION_CODE 2
        QT_ANDROID_VERSION_NAME "1.1.0"
        QT_ANDROID_TARGET_SDK_VERSION 35
        QT_ANDROID_MIN_SDK_VERSION 28
        QT_ANDROID_SDK_BUILD_TOOLS_REVISION "35.0.0"
    )
    # Qt >= 6.5 handles deployment settings inside qt_add_executable;
    # the old qt_android_generate_deployment_settings() call is deprecated.
endif()
