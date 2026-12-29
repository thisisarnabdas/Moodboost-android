# SPDX-License-Identifier: GPL-3.0-or-later
# Compiler policy shared by every first-party target (Android port of the
# desktop cmake/MoodboostCompiler.cmake; MSVC/clang-cl branches dropped --
# Android is NDK Clang and host tests are Linux Clang, both ELF + lld).
#
# Android size rationale (cheap devices first): every byte of the single
# app .so is downloaded, stored, page-faulted at cold start and held in RAM.
# Function/data sections + --gc-sections + --icf=safe + hidden visibility
# shrink that .so without changing behavior; Release additionally strips
# the symbol table (see root CMakeLists.txt). No -march=native (the APK
# must run on the cheapest arm64 SoC, not the build machine), no fast-math
# (crypto/moderation numerics), no -fno-exceptions/-fno-rtti (MNN
# throws; catch matching needs typeinfo).
include_guard(GLOBAL)

function(moodboost_require_clang)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR
            "Moodboost requires Clang (found ${CMAKE_CXX_COMPILER_ID}: "
            "${CMAKE_CXX_COMPILER}). On Android use the Qt/NDK toolchain "
            "file (NDK Clang); for host tests use the linux-host-tests "
            "preset. GCC/MSVC are not supported.")
    endif()
    # lld everywhere: the NDK ships ld.lld and uses it by default, host
    # presets install it explicitly. --icf=safe below is lld-only.
    add_link_options(-fuse-ld=lld)
    set_property(GLOBAL PROPERTY MOODBOOST_USING_LLD ON)
    set(CMAKE_CXX_STANDARD 23 PARENT_SCOPE)
    set(CMAKE_CXX_STANDARD_REQUIRED ON PARENT_SCOPE)
    set(CMAKE_CXX_EXTENSIONS OFF PARENT_SCOPE)
endfunction()

# Dead-strip policy: own section per function/data object in optimized
# configs so lld can drop unreferenced code at the final app-.so link.
# Static/object targets only get compile flags. Debug is excluded so dev
# links/backtraces stay untouched. No -O override: Release keeps -O3,
# which the crypto/moderation/MNN-adjacent code wants.
function(moodboost_apply_dead_strip target)
    target_compile_options(${target} PRIVATE
        "$<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<CONFIG:Release,RelWithDebInfo,MinSizeRel>>:-ffunction-sections>"
        "$<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<CONFIG:Release,RelWithDebInfo,MinSizeRel>>:-fdata-sections>"
    )
    get_target_property(_mb_type ${target} TYPE)
    if(_mb_type STREQUAL "EXECUTABLE"
            OR _mb_type STREQUAL "SHARED_LIBRARY"
            OR _mb_type STREQUAL "MODULE_LIBRARY")
        # --gc-sections drops unreferenced sections; --icf=safe folds
        # identical functions whose address is never taken (pointer
        # identity preserved). --as-needed keeps DT_NEEDED minimal so the
        # Android linker loads fewer libraries at cold start.
        target_link_options(${target} PRIVATE
            "$<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:-Wl,--gc-sections>"
            "$<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:-Wl,--as-needed>"
        )
        get_property(_mb_using_lld GLOBAL PROPERTY MOODBOOST_USING_LLD)
        if(_mb_using_lld)
            target_link_options(${target} PRIVATE
                "$<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:-Wl,--icf=safe>"
            )
        endif()
    endif()
endfunction()

# Size policy for first-party targets: dead-strip + hidden visibility.
# Hidden visibility shrinks the dynamic symbol table of the app .so and
# avoids PLT interposition on hot paths. Not applied to third-party
# targets (MNN/MNN/cjose/jansson), whose exception typeinfo and backend
# entry points stay as upstream set them.
function(moodboost_apply_size_policy target)
    set_target_properties(${target} PROPERTIES
        C_VISIBILITY_PRESET hidden
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
    )
    moodboost_apply_dead_strip(${target})
endfunction()

function(moodboost_harden_target target)
    set_target_properties(${target} PROPERTIES
        CXX_STANDARD 23
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        # Static first-party modules are linked into the single Android
        # app .so (a MODULE_LIBRARY); PIC is mandatory, and harmless for
        # host test executables.
        POSITION_INDEPENDENT_CODE ON
    )
    moodboost_apply_size_policy(${target})
    target_compile_definitions(${target} PUBLIC QT_DISABLE_DEPRECATED_UP_TO=0x060C00)
    target_compile_options(${target} PRIVATE
        "$<$<COMPILE_LANGUAGE:CXX>:-Werror=deprecated-declarations>"
    )
endfunction()

# Third-party isolation: vendored/fetched targets never inherit first-party
# build experiments. AUTOMOC/AUTORCC scanning of MNN/cjose is
# pure configure/build cost; unity builds collide in MNN; LTO bitcode for
# MNN costs link time and RAM on the build machine for no measured APK
# win. PIC stays ON (linked into the app .so), sections stay ON so unused
# third-party code still dead-strips at the final link.
function(moodboost_isolate_third_party)
    foreach(_mb_third_party IN LISTS ARGN)
        if(TARGET ${_mb_third_party})
            set_target_properties(${_mb_third_party} PROPERTIES
                POSITION_INDEPENDENT_CODE ON
                AUTOMOC OFF AUTOUIC OFF AUTORCC OFF
                UNITY_BUILD OFF
                INTERPROCEDURAL_OPTIMIZATION OFF
                INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF
                INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO OFF)
            moodboost_apply_dead_strip(${_mb_third_party})
        endif()
    endforeach()
endfunction()
