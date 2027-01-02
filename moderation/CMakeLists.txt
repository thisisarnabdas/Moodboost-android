# SPDX-License-Identifier: GPL-3.0-or-later
# ChatGuard Stage 1 moderation core. Works stand-alone or via add_subdirectory().
# Canonical pluggable tree: drop in as a host's moderation/ directory.
# See INTEGRATION.md. Do not fork per-host copies; fix here and re-sync.
cmake_minimum_required(VERSION 3.21)

if(TARGET chatguard_moderation)
    return() # already included by host; double-inclusion guard
endif()

# No version is hard-coded in source. Resolution order:
#   1. explicit -DCHATGUARD_VERSION=X.Y (release CI passes the next tag)
#   2. .chatguard-manifest.json in the synced host copy (written by sync)
#   3. git tags in the canonical checkout (exact tag or next release)
#   4. 0.0 for an unversioned source archive without git metadata
function(_chatguard_parse_version_tags tags out_major out_minor)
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

set(CHATGUARD_VERSION "" CACHE STRING "ChatGuard version (major.minor); empty resolves from manifest or git tags")
if(NOT CHATGUARD_VERSION STREQUAL "")
    if(NOT CHATGUARD_VERSION MATCHES "^[0-9]+[.][0-9]$")
        message(FATAL_ERROR "CHATGUARD_VERSION must be major.minor with one minor digit (got '${CHATGUARD_VERSION}')")
    endif()
else()
    set(_cg_resolved_version "")
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.chatguard-manifest.json")
        file(READ "${CMAKE_CURRENT_SOURCE_DIR}/.chatguard-manifest.json" _cg_manifest)
        string(JSON _cg_manifest_version ERROR_VARIABLE _cg_json_error GET "${_cg_manifest}" chatguard_version)
        if(NOT _cg_json_error AND _cg_manifest_version MATCHES "^[0-9]+[.][0-9]$")
            set(_cg_resolved_version "${_cg_manifest_version}")
        endif()
    endif()
    if(_cg_resolved_version STREQUAL "" AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.git")
        find_package(Git QUIET)
        if(GIT_EXECUTABLE)
            execute_process(
                COMMAND "${GIT_EXECUTABLE}" tag --points-at HEAD --list "v*"
                WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
                OUTPUT_VARIABLE _cg_head_tags
                OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_QUIET)
            _chatguard_parse_version_tags("${_cg_head_tags}" _cg_head_major _cg_head_minor)
            if(_cg_head_major GREATER_EQUAL 0)
                set(_cg_resolved_version "${_cg_head_major}.${_cg_head_minor}")
            else()
                execute_process(
                    COMMAND "${GIT_EXECUTABLE}" tag --list "v*"
                    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
                    OUTPUT_VARIABLE _cg_all_tags
                    OUTPUT_STRIP_TRAILING_WHITESPACE
                    ERROR_QUIET)
                _chatguard_parse_version_tags("${_cg_all_tags}" _cg_major _cg_minor)
                if(_cg_major GREATER_EQUAL 0)
                    if(_cg_minor GREATER_EQUAL 9)
                        math(EXPR _cg_next_major "${_cg_major} + 1")
                        set(_cg_resolved_version "${_cg_next_major}.0")
                    else()
                        math(EXPR _cg_next_minor "${_cg_minor} + 1")
                        set(_cg_resolved_version "${_cg_major}.${_cg_next_minor}")
                    endif()
                endif()
            endif()
        endif()
    endif()
    if(_cg_resolved_version STREQUAL "")
        set(_cg_resolved_version "0.0")
    endif()
    set(CHATGUARD_VERSION "${_cg_resolved_version}")
endif()
if(NOT CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    set(CHATGUARD_VERSION "${CHATGUARD_VERSION}" PARENT_SCOPE)
endif()

string(REPLACE "." ";" _chatguard_version_parts "${CHATGUARD_VERSION}")
list(GET _chatguard_version_parts 0 CHATGUARD_VERSION_MAJOR)
list(GET _chatguard_version_parts 1 CHATGUARD_VERSION_MINOR)
set(CHATGUARD_VERSION_PATCH 0)
set(CHATGUARD_MODEL_SHA256 "b841ec71cc9f7eee6ec0c97685c85293bb0671a023ff4110c24683b3e4a9cfd4")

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
