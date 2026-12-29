# SPDX-License-Identifier: GPL-3.0-or-later
# Host-only tests (never built for Android; root guards this with
# MOODBOOST_BUILD_TESTS). The linux-host-tests preset builds mb_vault +
# mb_data against vendored cjose/Jansson + system OpenSSL, so
# vault/data/interop behavior is proven on the host with the exact
# format code that ships in the APK.
find_package(Qt6 6.12.0 EXACT REQUIRED COMPONENTS Core Test)
find_package(Python3 COMPONENTS Interpreter QUIET)

# --- JWE interop tests (tests/interop/) -----------------------------------
# Preferred contract: tests/interop/CMakeLists.txt defines its own test
# targets (linking mb_vault/mb_data/Qt6::Test) and registers them with
# add_test(). Fallback, so plain QtTest sources also just work: every
# tst_*.cpp / *_test.cpp directly under tests/interop/ becomes one test
# executable linked against mb_vault + mb_data + Qt6::Test. Fixtures
# (e.g. a desktop-produced moodboost.jwe) are the test's own concern;
# pass paths relative to CMAKE_CURRENT_SOURCE_DIR from its CMakeLists.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/interop/CMakeLists.txt")
    add_subdirectory(interop)
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/interop")
    # No CONFIGURE_DEPENDS: glob verification re-runs CMake whenever
    # the directory changes, which loops while fixtures are being
    # added. Re-run cmake manually after adding an interop test.
    file(GLOB _mb_interop_sources
        "${CMAKE_CURRENT_SOURCE_DIR}/interop/tst_*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/interop/*_test.cpp")
    foreach(_mb_src IN LISTS _mb_interop_sources)
        get_filename_component(_mb_name "${_mb_src}" NAME_WE)
        add_executable(${_mb_name} "${_mb_src}")
        moodboost_harden_target(${_mb_name})
        set_target_properties(${_mb_name} PROPERTIES AUTOMOC ON)
        target_link_libraries(${_mb_name} PRIVATE
            mb_vault mb_data Qt6::Core Qt6::Test)
        add_test(NAME ${_mb_name} COMMAND ${_mb_name})
    endforeach()
endif()

# --- Python checkers --------------------------------------------------------
if(Python3_Interpreter_FOUND)
    add_test(NAME dep_pins_py
        COMMAND Python3::Interpreter
            "${CMAKE_CURRENT_SOURCE_DIR}/crypto_compat/check_dep_pins.py")
    add_test(NAME interop_constants_py
        COMMAND Python3::Interpreter
            "${CMAKE_CURRENT_SOURCE_DIR}/check_interop_constants.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/..")
    add_test(NAME ui_surfaces_py
        COMMAND Python3::Interpreter
            "${CMAKE_CURRENT_SOURCE_DIR}/check_ui_surfaces.py")
    add_test(NAME ui_hashes_py
        COMMAND Python3::Interpreter
            "${CMAKE_CURRENT_SOURCE_DIR}/check_ui_hashes.py"
            --tree "${CMAKE_CURRENT_SOURCE_DIR}/.."
            --manifest "${CMAKE_CURRENT_SOURCE_DIR}/ui-hashes.txt"
            --qml-only)
endif()
