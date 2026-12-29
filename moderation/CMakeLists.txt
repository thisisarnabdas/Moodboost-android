# SPDX-License-Identifier: GPL-3.0-or-later
# ChatGuard Stage 1 moderation core (Android port). Works stand-alone or
# via add_subdirectory() from the Android app CMakeLists.
#
# Android differences from the desktop moderation/CMakeLists.txt:
#  - QtCore only (no Qml/Quick): the core has no Q_OBJECT; TorChat calls it
#    directly, there is no ChatModerator QML adapter and no ModerationBanner.
#  - No Stage 2 / ONNX option, sources, or runtime dependency at all.
#  - Hidden visibility + PIC + function/data sections set here (not only via
#    the desktop size-policy helper) so the static lib dead-strips cleanly
#    into the Android app .so on cheap devices.
# Coordinator wiring (app CMakeLists): add_subdirectory(moderation) BEFORE
# the app target, then target_link_libraries(<app> PRIVATE Moodboost::ChatGuard).
# That also links the chatguard_resources OBJECT library (INTERFACE), which
# embeds assets/chatguard_stage1.bin as :/moderation/chatguard_stage1.bin.
# Fallback if the coordinator prefers to own resources: drop the OBJECT lib
# below and qt_add_resources(<app> ... PREFIX "/moderation" BASE
# "moderation/assets" OPTIONS --threshold 10 FILES
# moderation/assets/chatguard_stage1.bin) -- TorChat only needs the
# :/moderation/chatguard_stage1.bin resource path to exist.

cmake_minimum_required(VERSION 3.21)

if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    project(chatguard_moderation LANGUAGES CXX)
    set(CMAKE_AUTOMOC ON)
    enable_testing()
endif()

# Exact Qt to match the desktop/Android 6.12.0 pin. Test is only needed for
# tst_moderation; request it lazily below so app builds stay Core-only.
find_package(Qt6 6.12.0 EXACT REQUIRED COMPONENTS Core)

# Standalone builds default to building the test; in-tree builds follow the root.
if(DEFINED MOODBOOST_BUILD_TESTS)
    set(_chatguard_tests_default ${MOODBOOST_BUILD_TESTS})
else()
    set(_chatguard_tests_default ON)
endif()
option(CHATGUARD_BUILD_TESTS "Build tst_moderation" ${_chatguard_tests_default})

# Shared size policy when building inside a tree that provides it; the
# explicit flags in chatguard_harden_target() cover Android either way.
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
endfunction()

add_library(chatguard_moderation STATIC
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
add_library(Moodboost::ChatGuard ALIAS chatguard_moderation)
# PIC: linked into the shared Android app library. AUTOMOC OFF: the core
# headers declare no Q_OBJECT.
set_target_properties(chatguard_moderation PROPERTIES AUTOMOC OFF)
chatguard_harden_target(chatguard_moderation)
target_include_directories(chatguard_moderation PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(chatguard_moderation PUBLIC Qt6::Core)
# Kept (always 0) so any shared code/tests testing the macro still compile.
target_compile_definitions(chatguard_moderation PUBLIC CHATGUARD_ENABLE_STAGE2=0)

# Bundle assets/chatguard_stage1.bin as :/moderation/chatguard_stage1.bin.
add_library(chatguard_resources OBJECT)
set_target_properties(chatguard_resources PROPERTIES AUTOMOC OFF)
chatguard_harden_target(chatguard_resources)
target_link_libraries(chatguard_resources PRIVATE Qt6::Core)
# rcc default threshold (70) only compresses when >70% is saved, so the
# 1,280,056 B Stage 1 asset would be embedded raw. --threshold 10 stores it
# zstd-compressed (desktop measured 898,290 B); Qt decompresses transparently.
qt_add_resources(chatguard_resources "chatguard_assets"
    PREFIX "/moderation"
    BASE "assets"
    OPTIONS --threshold 10
    FILES
        assets/chatguard_stage1.bin
)
target_sources(chatguard_moderation INTERFACE $<TARGET_OBJECTS:chatguard_resources>)

if(CHATGUARD_BUILD_TESTS)
    find_package(Qt6 6.12.0 EXACT REQUIRED COMPONENTS Test)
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
