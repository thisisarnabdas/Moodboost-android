# SPDX-License-Identifier: GPL-3.0-or-later
# ChatGuard Stage 1 moderation core. Works stand-alone or via add_subdirectory().
# Canonical pluggable tree: drop in as a host's moderation/ directory.
# See INTEGRATION.md. Do not fork per-host copies; fix here and re-sync.
set(CHATGUARD_VERSION "1.0" CACHE STRING "ChatGuard version (major.minor)")
if(NOT CHATGUARD_VERSION MATCHES "^[0-9]+[.][0-9]$")
    message(FATAL_ERROR "CHATGUARD_VERSION must be major.minor with one minor digit (got '${CHATGUARD_VERSION}')")
endif()
string(REPLACE "." ";" _chatguard_version_parts "${CHATGUARD_VERSION}")
list(GET _chatguard_version_parts 0 CHATGUARD_VERSION_MAJOR)
list(GET _chatguard_version_parts 1 CHATGUARD_VERSION_MINOR)
set(CHATGUARD_VERSION_PATCH 0)
set(CHATGUARD_MODEL_SHA256 "b841ec71cc9f7eee6ec0c97685c85293bb0671a023ff4110c24683b3e4a9cfd4")

cmake_minimum_required(VERSION 3.21)

if(TARGET chatguard_moderation)
    return() # already included by host; double-inclusion guard
endif()

if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    project(chatguard_moderation VERSION ${CHATGUARD_VERSION} LANGUAGES CXX)
    set(CMAKE_AUTOMOC ON)
    enable_testing()
endif()

# QML adapter (ChatModerator/ModerationBanner): desktop/standalone default ON,
# Android core-only default OFF. Hosts need not set this; ANDROID auto-detects.
# Auto core-only when Android, or when the synced profile excluded qml/
# (Android sync profile ships no qml/ adapter).
if(ANDROID OR NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/qml/ChatModerator.h")
    set(_chatguard_qml_default OFF)
else()
    set(_chatguard_qml_default ON)
endif()
option(CHATGUARD_BUILD_QML_ADAPTER "Build ChatModerator QML adapter" ${_chatguard_qml_default})
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/qml/ChatModerator.h")
    set(CHATGUARD_BUILD_QML_ADAPTER OFF CACHE BOOL "" FORCE)
endif()
# Standalone builds default to building the test; in-tree builds follow the root.
if(DEFINED MOODBOOST_BUILD_TESTS)
    set(_chatguard_tests_default ${MOODBOOST_BUILD_TESTS})
elseif(DEFINED BUILD_TESTING)
    set(_chatguard_tests_default ${BUILD_TESTING})
else()
    set(_chatguard_tests_default ON)
endif()
option(CHATGUARD_BUILD_TESTS "Build tst_moderation" ${_chatguard_tests_default})

set(_chatguard_qt_components Core)
if(CHATGUARD_BUILD_QML_ADAPTER)
    list(APPEND _chatguard_qt_components Qml Quick)
endif()
if(CHATGUARD_BUILD_TESTS)
    list(APPEND _chatguard_qt_components Test)
endif()
find_package(Qt6 6.12.0 REQUIRED COMPONENTS ${_chatguard_qt_components})
if(Qt6_VERSION VERSION_LESS 6.12.0 OR NOT Qt6_VERSION VERSION_LESS 6.13.0)
    message(FATAL_ERROR "ChatGuard requires Qt 6.12.x (found ${Qt6_VERSION}).")
endif()

# Shared size policy (function/data sections + linker dead-strip, hidden
# visibility) when building inside the Moodboost tree; a stand-alone copy of
# this directory simply skips it.
if(NOT COMMAND moodboost_apply_size_policy
        AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../cmake/MoodboostCompiler.cmake")
    include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/MoodboostCompiler.cmake")
endif()


function(chatguard_harden_target target)
    target_compile_features(${target} PUBLIC cxx_std_23)
    set_target_properties(${target} PROPERTIES
        CXX_STANDARD 23
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        POSITION_INDEPENDENT_CODE ON
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
    )
    target_compile_definitions(${target} PRIVATE
        QT_DISABLE_DEPRECATED_UP_TO=0x060C00
    )
    if(COMMAND moodboost_apply_size_policy)
        moodboost_apply_size_policy(${target})
    endif()
    # Never the legacy QT_DISABLE_DEPRECATED_*_WARNINGS or *_BEFORE switches.
    if(MSVC)
        target_compile_options(${target} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/we4996>")
    else()
        target_compile_options(${target} PRIVATE
            "$<$<COMPILE_LANGUAGE:CXX>:-Werror=deprecated-declarations>"
            "$<$<COMPILE_LANGUAGE:CXX>:-fvisibility=hidden>"
            "$<$<COMPILE_LANGUAGE:CXX>:-fvisibility-inlines-hidden>"
            "$<$<COMPILE_LANGUAGE:CXX>:-ffunction-sections>"
            "$<$<COMPILE_LANGUAGE:CXX>:-fdata-sections>"
        )
    endif()
    if(MOODBOOST_ENABLE_PCH)
        get_target_property(_cg_type ${target} TYPE)
        if(NOT _cg_type STREQUAL "OBJECT_LIBRARY")
            target_precompile_headers(${target} PRIVATE
                <QObject>
                <QString>
                <QVector>
            )
        endif()
    endif()
endfunction()

set(_chatguard_sources
    core/ChatGuardVersion.h
    core/Types.h
    core/Normalizer.h
    core/Normalizer.cpp
    core/FastRules.h
    core/FastRules.cpp
    core/ContactInfoGuard.h
    core/ContactInfoGuard.cpp
    core/Stage1LinearModel.h
    core/Stage1LinearModel.cpp
    core/ModerationEngine.h
    core/ModerationEngine.cpp
)
add_library(chatguard_moderation STATIC ${_chatguard_sources})
add_library(Moodboost::ChatGuard ALIAS chatguard_moderation)
add_library(ChatGuard::ChatGuard ALIAS chatguard_moderation)
# PIC: linked into the SHARED moodboost_qml_module. AUTOMOC OFF: the core
# headers declare no Q_OBJECT (only qml/ChatModerator.h does, compiled by
# the QML module).
set_target_properties(chatguard_moderation PROPERTIES
    POSITION_INDEPENDENT_CODE ON AUTOMOC OFF)
chatguard_harden_target(chatguard_moderation)
target_include_directories(chatguard_moderation PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(chatguard_moderation PUBLIC Qt6::Core)
target_compile_definitions(chatguard_moderation PUBLIC
    CHATGUARD_VERSION="${CHATGUARD_VERSION}"
    CHATGUARD_VERSION_MAJOR=${CHATGUARD_VERSION_MAJOR}
    CHATGUARD_VERSION_MINOR=${CHATGUARD_VERSION_MINOR}
    CHATGUARD_VERSION_PATCH=${CHATGUARD_VERSION_PATCH}
)

# Bundle assets/chatguard_stage1.bin as :/moderation/chatguard_stage1.bin.
add_library(chatguard_resources OBJECT)
set_target_properties(chatguard_resources PROPERTIES
    POSITION_INDEPENDENT_CODE ON AUTOMOC OFF)
chatguard_harden_target(chatguard_resources)
target_link_libraries(chatguard_resources PRIVATE Qt6::Core)
# rcc default threshold (70) only compresses when >70% is saved, so the
# Stage 1 asset was embedded raw. --threshold 10 stores it
# zstd-compressed; Qt decompresses transparently.
qt_add_resources(chatguard_resources "chatguard_assets"
    PREFIX "/moderation"
    BASE "assets"
    OPTIONS --threshold 10
    FILES
        assets/chatguard_stage1.bin
)
target_sources(chatguard_moderation INTERFACE $<TARGET_OBJECTS:chatguard_resources>)


# QML adapter owned by the moderation module; compiled into the Moodboost QML
# module so QML_ELEMENT registration participates in its type registry.
if(CHATGUARD_BUILD_QML_ADAPTER AND NOT CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    set(CHATGUARD_QML_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/qml/ChatModerator.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/qml/ChatModerator.cpp"
        PARENT_SCOPE
    )
    set(CHATGUARD_QML_FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/qml/ModerationBanner.qml"
        PARENT_SCOPE
    )
endif()
if(CHATGUARD_BUILD_QML_ADAPTER)
    add_library(chatguard_qml INTERFACE)
    add_library(Moodboost::ChatGuardQml ALIAS chatguard_qml)
    add_library(ChatGuard::ChatGuardQml ALIAS chatguard_qml)
    target_include_directories(chatguard_qml INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(chatguard_qml INTERFACE chatguard_moderation Qt6::Qml)
endif()

if(CHATGUARD_BUILD_TESTS AND TARGET Qt6::Test)
    add_executable(tst_moderation tests/tst_moderation.cpp)
    set_target_properties(tst_moderation PROPERTIES AUTOMOC ON)
    chatguard_harden_target(tst_moderation)
    target_link_libraries(tst_moderation PRIVATE chatguard_moderation Qt6::Test)
    target_compile_definitions(tst_moderation PRIVATE
        CHATGUARD_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets"
        CHATGUARD_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests"
    )
    add_test(NAME tst_moderation COMMAND tst_moderation)
endif()
