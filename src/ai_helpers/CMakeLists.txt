# SPDX-License-Identifier: GPL-3.0-or-later
# Desktop src/ai_helpers ported for Android: EnglishGate (3-layer),
# PromptBuilder (ChatML + suggestions JSON), ModelManager (installed
# state), AIService (helper-lane tasks on the shared model manager).
# No SafetyFilter here: Android's deterministic safety pipeline lives
# in src/SafetyFilter.* (mb_safety) and crisis/output filtering stay
# with the caller. Root must add_subdirectory(src/ai_helpers) AFTER
# ai_companion (companion_core) and link mb_ai_helpers into
# mb_companion (src/AiCompanion.cpp includes ai/EnglishGate.h).
find_package(Qt6 6.12.0 EXACT REQUIRED COMPONENTS Core Network)

add_library(mb_ai_helpers STATIC
    ai/EnglishGate.h
    ai/EnglishGate.cpp
    ai/PromptBuilder.h
    ai/PromptBuilder.cpp
    ai/ModelManager.h
    ai/ModelManager.cpp
    ai/AIService.h
    ai/AIService.cpp
)
add_library(Moodboost::AiHelpers ALIAS mb_ai_helpers)
set_target_properties(mb_ai_helpers PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    AUTOMOC ON
    AUTOUIC OFF
    AUTORCC OFF
)
if(COMMAND moodboost_harden_target)
    moodboost_harden_target(mb_ai_helpers)
else()
    set_target_properties(mb_ai_helpers PROPERTIES
        CXX_STANDARD 23
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_compile_definitions(mb_ai_helpers PRIVATE
        QT_DISABLE_DEPRECATED_UP_TO=0x060C00)
    if(NOT MSVC)
        target_compile_options(mb_ai_helpers PRIVATE
            "$<$<COMPILE_LANGUAGE:CXX>:-Werror=deprecated-declarations>")
    endif()
endif()
# Include roots: this dir resolves "ai/EnglishGate.h" etc.; ../vault
# resolves "core/Types.h" (AIMessage, desktop src/foundation layout
# placed at src/vault/core/Types.h on Android).
target_include_directories(mb_ai_helpers PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../vault"
)
target_link_libraries(mb_ai_helpers
    PUBLIC
        Qt6::Core
        Qt6::Network
    PRIVATE
        companion_core
)

# English gate assets (dictionary + CGM1 model) embedded as
# :/ai_helpers/english_dictionary.txt and :/ai_helpers/english_gate.bin.
# OBJECT library + INTERFACE target objects, mirroring desktop, so
# static-archive linking never strips the qrc registration.
# Regenerate with tools/train_english_gate.py (provenance in
# tools/english_gate_data/README.md).
add_library(english_gate_resources OBJECT)
set_target_properties(english_gate_resources PROPERTIES
    POSITION_INDEPENDENT_CODE ON AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
if(COMMAND moodboost_harden_target)
    moodboost_harden_target(english_gate_resources)
endif()
target_link_libraries(english_gate_resources PRIVATE Qt6::Core)
qt_add_resources(english_gate_resources "english_gate_assets"
    PREFIX "/ai_helpers"
    BASE "assets"
    OPTIONS --threshold 10
    FILES
        assets/english_gate.bin
        assets/english_dictionary.txt
)
target_sources(mb_ai_helpers INTERFACE $<TARGET_OBJECTS:english_gate_resources>)

if(COMPANION_BUILD_TESTS AND NOT ANDROID)
    find_package(Qt6 6.12.0 EXACT REQUIRED COMPONENTS Test Gui)
    add_executable(tst_companion_android
        "${CMAKE_CURRENT_SOURCE_DIR}/../../ai_companion/tests/tst_companion_android.cpp")
    set_target_properties(tst_companion_android PROPERTIES AUTOMOC ON)
    if(COMMAND moodboost_harden_target)
        moodboost_harden_target(tst_companion_android)
    endif()
    target_link_libraries(tst_companion_android PRIVATE
        companion_core
        mb_ai_helpers
        Qt6::Test
        Qt6::Gui
    )
    add_test(NAME tst_companion_android COMMAND tst_companion_android)
    set_tests_properties(tst_companion_android PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
