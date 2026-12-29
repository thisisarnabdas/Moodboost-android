# SPDX-License-Identifier: GPL-3.0-or-later
# Helper for first-party feature modules on Android.
#
# Adapted from desktop cmake/MoodboostFeature.cmake for the Android shape:
# there is exactly ONE shipped native library (libMoodboostAndroid_<abi>.so
# from qt_add_executable), so every feature module is a STATIC library with
# PIC that dead-strips into that .so. No per-feature .so files: each extra
# .so would cost APK bytes, a DT_NEEDED entry and cold-start linker work
# on cheap devices, for zero user benefit.
#
# mb_add_feature_module() conventions:
#   * STATIC, POSITION_INDEPENDENT_CODE ON, moodboost_harden_target()
#     (C++23, hidden visibility, dead-strip sections, deprecation errors),
#   * AUTOMOC ON (the flat src/ bridges declare Q_OBJECT; AiCompanion.cpp
#     even #includes its .moc), AUTORCC/AUTOUIC OFF (resources are added
#     explicitly in the root CMakeLists.txt),
#   * the source root on the PUBLIC include path (flat src/ headers are
#     included by bare name; mb_vault/mb_data also expose src/vault
#     and src/data so desktop include paths resolve verbatim),
#   * optional Moodboost::<Name> ALIAS target.
#
# It deliberately does NOT add implicit link libraries: PUBLIC_LIBRARIES
# and PRIVATE_LIBRARIES are linked verbatim. Keep them minimal and
# layer-correct (docs/ADDING_A_FEATURE.md): PUBLIC only when public
# headers include the dependency's headers. tools/check_architecture.py
# enforces the layer direction and native-dependency ownership
# (MNN -> companion, cjose/OpenSSL -> vault).
include_guard(GLOBAL)

function(mb_add_feature_module target)
    set(options)
    set(oneValueArgs ALIAS)
    set(multiValueArgs SOURCES QT_COMPONENTS PUBLIC_LIBRARIES PRIVATE_LIBRARIES)
    cmake_parse_arguments(MBF "${options}" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})

    if(MBF_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR
            "mb_add_feature_module(${target}): unknown arguments: ${MBF_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT MBF_SOURCES)
        message(FATAL_ERROR "mb_add_feature_module(${target}): SOURCES is required")
    endif()

    if(MBF_QT_COMPONENTS)
        # Each module requests exactly the Qt components it uses; the pin
        # matches the root CMakeLists.txt (Qt 6.12.0 exactly). Requesting
        # a component here does not by itself ship it -- but linking it
        # does, so keep the list honest (APK size).
        find_package(Qt6 6.12.0 EXACT REQUIRED COMPONENTS ${MBF_QT_COMPONENTS})
    endif()

    add_library(${target} STATIC ${MBF_SOURCES})
    if(MBF_ALIAS)
        add_library(${MBF_ALIAS} ALIAS ${target})
    endif()
    set_target_properties(${target} PROPERTIES
        POSITION_INDEPENDENT_CODE ON
        AUTOMOC ON
        AUTOUIC OFF
        AUTORCC OFF
    )
    moodboost_harden_target(${target})
    target_include_directories(${target} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")

    if(MBF_PUBLIC_LIBRARIES)
        target_link_libraries(${target} PUBLIC ${MBF_PUBLIC_LIBRARIES})
    endif()
    if(MBF_PRIVATE_LIBRARIES)
        target_link_libraries(${target} PRIVATE ${MBF_PRIVATE_LIBRARIES})
    endif()
endfunction()
