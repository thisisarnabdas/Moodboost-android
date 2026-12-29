# SPDX-License-Identifier: GPL-3.0-or-later
# Android companion core: desktop ai_companion/core ported (multi-file
# MNN-Pocket manifest download + MNN engine + shared model manager).
# The QML bridge stays in src/AiCompanion.* (root mb_companion target,
# single app .so on Android; no SHARED QML module, no Qt6::Concurrent:
# SHA verification uses std::thread). Qt is pinned to 6.12.0 exactly;
# the root CMakeLists.txt already found it, this file only re-requests
# the components it links so the module also configures standalone.
find_package(Qt6 6.12.0 EXACT REQUIRED COMPONENTS Core Network)

option(COMPANION_BUILD_TESTS "Build companion host tests" OFF)

add_library(companion_core STATIC
    core/CompanionConfig.h
    core/CompanionTypes.h
    core/CompanionDownloader.h
    core/CompanionDownloader.cpp
    core/CompanionEngine.h
    core/CompanionEngine.cpp
    core/CompanionModelManager.h
    core/CompanionModelManager.cpp
)
add_library(Moodboost::CompanionCore ALIAS companion_core)
set_target_properties(companion_core PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    AUTOMOC ON
    AUTOUIC OFF
    AUTORCC OFF
)
if(COMMAND moodboost_harden_target)
    # Root policy: C++23, hidden visibility, dead-strip sections,
    # QT_DISABLE_DEPRECATED_UP_TO=0x060C00 + -Werror=deprecated-declarations.
    moodboost_harden_target(companion_core)
else()
    set_target_properties(companion_core PROPERTIES
        CXX_STANDARD 23
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_compile_definitions(companion_core PRIVATE
        QT_DISABLE_DEPRECATED_UP_TO=0x060C00)
    if(NOT MSVC)
        target_compile_options(companion_core PRIVATE
            "$<$<COMPILE_LANGUAGE:CXX>:-Werror=deprecated-declarations>")
    endif()
endif()
target_include_directories(companion_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/core"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_link_libraries(companion_core PUBLIC
    Qt6::Core
    Qt6::Network
)
# MNN 3.6.2 is PRIVATE: its headers are included only by
# CompanionEngine.cpp and must not leak to companion_core consumers.
# Fail at configure time, not at final link, if the pinned MNN
# FetchContent in cmake/MoodboostDependencies.cmake did not run.
if(NOT TARGET MNN)
    message(FATAL_ERROR
        "companion_core requires the MNN target (3.6.2) from MoodboostDependencies")
endif()
target_link_libraries(companion_core PRIVATE MNN)
if(DEFINED MOODBOOST_MNN_INCLUDE_DIRS)
    target_include_directories(companion_core PRIVATE ${MOODBOOST_MNN_INCLUDE_DIRS})
endif()

# Host test target (tst_companion_android) is defined in
# src/ai_helpers/CMakeLists.txt: it needs both companion_core and
# mb_ai_helpers, and ai_helpers is added after this directory.
