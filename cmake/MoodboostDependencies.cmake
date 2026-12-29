# SPDX-License-Identifier: GPL-3.0-or-later
# Third-party native dependencies (all discovered/declared once at the top
# level). Mirrors desktop cmake/MoodboostDependencies.cmake + vcpkg.json
# for the JWE vault format (moodboost.jwe, PBES2-HS512+A256KW, A256GCM):
#
#   OpenSSL  AES-GCM/AES-KW/PBKDF2/CSPRNG for cjose, plus the CSPRNG and
#            cleanse calls in src/vault/core/CryptoUtils.cpp, plus Qt TLS
#            (dlopens libssl_3.so/libcrypto_3.so on Android). REQUIRED on
#            every platform because cjose links it directly -- desktop
#            vcpkg.json lists exactly this one dependency.
#   cjose    JWE JSON serialization + PBES2-HS512+A256KW (vendored
#            source, static; Moodboost only supplies header/payload
#            policy in src/vault/core/JweVault.cpp).
#   Jansson  JSON parser required internally by cjose (vendored source,
#            static).
#   MNN 3.6.2 on-device AI companion (fetched tarball, CPU-only).
#
# There is deliberately NO database engine and NO second crypto library:
# the vault payload is zlib-compressed JSON (QtCore qCompress/qUncompress,
# no extra zlib dependency) inside the JWE envelope, held in memory by
# VaultStore. Anything else would be pure APK weight on cheap devices.
#
# PIN POLICY (enforced; see docs/REVENDOR.md for the OpenSSL record and
# third_party/NOTICE.md for cjose/Jansson provenance):
#   Qt          6.12.0 exactly        (root CMakeLists.txt, EXACT)
#   OpenSSL     3.5.10 LTS vendored shared arm64 build, 16 KB aligned
#               (Android; supported to 2030; Qt TLS dlopens the
#               libssl_3/libcrypto_3 naming, so 4.x is NOT a drop-in).
#               Host test builds use the system OpenSSL >= 3.0, exactly
#               like desktop find_package(OpenSSL 3.0); the vendored pin
#               is enforced on Android configure and host-side by
#               tests/crypto_compat/check_dep_pins.py.
#   cjose       1.0.0 development snapshot pinned to commit
#               e9938d0989335aa81bb4aec07dae7fc3e97a6e43 (same vendored
#               copy as desktop; one Android guard patch, see
#               third_party/cjose/CMakeLists.txt).
#   Jansson     2.14 vendored (same copy as desktop).
#   MNN         3.6.2 tarball         (same as desktop, SHA-256 pinned)
#   Tor         tor-android 0.4.9.18.1 vendored libtor.so (dlopened;
#               third_party/tor/NOTICE.md)
# MOODBOOST_STRICT_DEP_PINS=ON makes any pin mismatch fatal at configure
# time and must pass. The same check runs host-side without a Qt-Android
# kit: python3 tests/crypto_compat/check_dep_pins.py
include_guard(GLOBAL)

option(MOODBOOST_STRICT_DEP_PINS
    "Fail configure when a vendored dependency differs from its pin" OFF)
set(MOODBOOST_OPENSSL_PIN "3.5.10" CACHE STRING "Required vendored OpenSSL version (latest 3.x LTS)")
set(MOODBOOST_CJOSE_PIN "1.0.0" CACHE STRING "Required vendored cjose version (desktop snapshot)")
set(MOODBOOST_CJOSE_COMMIT "e9938d0989335aa81bb4aec07dae7fc3e97a6e43"
    CACHE STRING "Pinned cjose snapshot commit (desktop parity)")
set(MOODBOOST_JANSSON_PIN "2.14" CACHE STRING "Required vendored Jansson version")
set(MOODBOOST_MNN_PIN "3.6.2" CACHE STRING "Pinned MNN tag (desktop parity)")

function(_moodboost_pin_mismatch what found pin)
    if(MOODBOOST_STRICT_DEP_PINS)
        message(FATAL_ERROR "${what}: vendored ${found}, pin is ${pin}. "
            "Revendor the artifact or update the pin deliberately.")
    else()
        message(WARNING "${what}: vendored ${found}, pin is ${pin}. "
            "Building anyway (MOODBOOST_STRICT_DEP_PINS=OFF); revendor "
            "before claiming pin compliance.")
    endif()
endfunction()

# ---------------------------------------------------------------------------
# 1. OpenSSL.
#    Android: vendored shared libs, arm64-v8a, 16 KB page-aligned. One
#    pair of files serves both consumers: libssl_3.so/libcrypto_3.so with
#    _3 SONAMEs is exactly what Qt's TLS backend dlopens, and cjose /
#    mb_vault link the same libcrypto_3.so via DT_NEEDED through the
#    imported target below. QT_ANDROID_EXTRA_LIBS in the root
#    CMakeLists.txt must list only the _3 pair (plus libtor.so).
#    Host (linux-host-tests): system OpenSSL, desktop-style. The host
#    build exists to prove vault/data/interop logic, and the JWE format
#    does not depend on the OpenSSL patch level.
# ---------------------------------------------------------------------------
if(ANDROID)
    add_library(openssl_crypto SHARED IMPORTED GLOBAL)
    set_target_properties(openssl_crypto PROPERTIES
        IMPORTED_LOCATION
            "${CMAKE_SOURCE_DIR}/third_party/openssl/arm64-v8a/libcrypto_3.so"
        INTERFACE_INCLUDE_DIRECTORIES
            "${CMAKE_SOURCE_DIR}/third_party/openssl/include")
    # Desktop target name, so mb_vault/cjose link lines are identical on
    # both platforms. cjose's CMakeLists skips find_package(OpenSSL)
    # when this target already exists (vendoring patch).
    add_library(OpenSSL::Crypto ALIAS openssl_crypto)

    file(STRINGS "${CMAKE_SOURCE_DIR}/third_party/openssl/include/openssl/opensslv.h"
        _mb_openssl_version_line REGEX "^# *define OPENSSL_VERSION_STR ")
    string(REGEX MATCH "\"([0-9.]+)\"" _mb_openssl_version "${_mb_openssl_version_line}")
    message(STATUS "Moodboost: vendored OpenSSL ${CMAKE_MATCH_1} "
        "(pin ${MOODBOOST_OPENSSL_PIN})")
    if(NOT CMAKE_MATCH_1 VERSION_EQUAL MOODBOOST_OPENSSL_PIN)
        _moodboost_pin_mismatch("OpenSSL" "${CMAKE_MATCH_1}" "${MOODBOOST_OPENSSL_PIN}")
    endif()
else()
    find_package(OpenSSL 3.0 REQUIRED)
    message(STATUS "Moodboost: host OpenSSL ${OPENSSL_VERSION} "
        "(system; vendored Android pin ${MOODBOOST_OPENSSL_PIN})")
endif()

# ---------------------------------------------------------------------------
# 2. Jansson 2.14 (MIT) -- vendored, static, required internally by cjose.
#    Identical settings to desktop. Built from source on host and Android
#    alike (small C library; no prebuilt artifact to revendor per ABI).
# ---------------------------------------------------------------------------
set(JANSSON_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(JANSSON_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(JANSSON_EXAMPLES OFF CACHE BOOL "" FORCE)
set(JANSSON_WITHOUT_TESTS ON CACHE BOOL "" FORCE)
set(JANSSON_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/jansson EXCLUDE_FROM_ALL)
target_include_directories(jansson PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/third_party/jansson/src>
    $<BUILD_INTERFACE:${CMAKE_BINARY_DIR}/third_party/jansson/include>
)
add_library(Jansson::Jansson ALIAS jansson)

file(STRINGS "${CMAKE_SOURCE_DIR}/third_party/jansson/CMakeLists.txt"
    _mb_jansson_version_line REGEX "^set\\(JANSSON_DISPLAY_VERSION ")
string(REGEX MATCH "\"([0-9.]+)\"" _mb_jansson_version "${_mb_jansson_version_line}")
message(STATUS "Moodboost: vendored Jansson ${CMAKE_MATCH_1} "
    "(pin ${MOODBOOST_JANSSON_PIN})")
if(NOT CMAKE_MATCH_1 VERSION_EQUAL MOODBOOST_JANSSON_PIN)
    _moodboost_pin_mismatch("Jansson" "${CMAKE_MATCH_1}" "${MOODBOOST_JANSSON_PIN}")
endif()

# ---------------------------------------------------------------------------
# 3. cjose 1.0.0 development snapshot pinned to commit
#    e9938d0989335aa81bb4aec07dae7fc3e97a6e43 (MIT, vendored, static).
#    PBES2-HS512+A256KW and JWE JSON serialization come from this upstream
#    implementation; Moodboost only supplies the header/payload policy.
#    Identical settings to desktop, including the PBES2 policy compiled
#    into cjose as well as validated by JweVault: never produce below
#    300k, default 600k, never accept below 300k or above 1M.
# ---------------------------------------------------------------------------
set(Jansson_VERSION "${MOODBOOST_JANSSON_PIN}" CACHE STRING "" FORCE)
set(CJOSE_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(CJOSE_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(CJOSE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(CJOSE_ENABLE_RSA1_5 OFF CACHE BOOL "" FORCE)
set(CJOSE_ENABLE_ML_DSA OFF CACHE BOOL "" FORCE)
set(CJOSE_JWE_PBES2_MIN_ITERATIONS 300000 CACHE STRING "" FORCE)
set(CJOSE_JWE_PBES2_MIN_ACCEPTED_ITERATIONS 300000 CACHE STRING "" FORCE)
set(CJOSE_JWE_PBES2_DEFAULT_ITERATIONS 600000 CACHE STRING "" FORCE)
set(CJOSE_JWE_PBES2_MAX_ITERATIONS 1000000 CACHE STRING "" FORCE)
set(MOODBOOST_BUNDLED_CJOSE ON)
add_subdirectory(third_party/cjose EXCLUDE_FROM_ALL)

file(STRINGS "${CMAKE_SOURCE_DIR}/third_party/cjose/CMakeLists.txt"
    _mb_cjose_version_line REGEX "^    VERSION ")
string(REGEX MATCH "VERSION ([0-9.]+)" _mb_cjose_version "${_mb_cjose_version_line}")
message(STATUS "Moodboost: vendored cjose ${CMAKE_MATCH_1} "
    "(pin ${MOODBOOST_CJOSE_PIN}, commit ${MOODBOOST_CJOSE_COMMIT})")
if(NOT CMAKE_MATCH_1 VERSION_EQUAL MOODBOOST_CJOSE_PIN)
    _moodboost_pin_mismatch("cjose" "${CMAKE_MATCH_1}" "${MOODBOOST_CJOSE_PIN}")
endif()

# Third-party isolation (PIC, no AUTOMOC/AUTORCC, no unity, no LTO;
# sections on so unused code dead-strips into the single app .so).
moodboost_isolate_third_party(jansson cjose_objects cjose_static)

# ---------------------------------------------------------------------------
# 4. MNN 3.6.2 (Apache-2.0) -- CPU-only static LLM runtime, desktop parity.
#    Pinned tag archive + SHA-256 (same as desktop). Model downloaded at
#    runtime from official taobao-mnn hosting, never bundled. No GPU/NPU
#    backends, OpenCV, diffusion, audio, converter, demos or tests:
#    text-only inference on CPU. MNN_LOW_MEMORY + transformer fuse for
#    cheap Android devices; ARM82 kernels on arm64 (Helio G99-class and
#    up; runtime dispatch keeps older cores on the generic path).
# ---------------------------------------------------------------------------
include(FetchContent)
foreach(_mb_mnn_on IN ITEMS
        MNN_BUILD_LLM MNN_LOW_MEMORY MNN_SUPPORT_TRANSFORMER_FUSE)
    set(${_mb_mnn_on} ON CACHE BOOL "" FORCE)
endforeach()
foreach(_mb_mnn_off IN ITEMS
        MNN_BUILD_SHARED_LIBS MNN_SEP_BUILD
        MNN_OPENCL MNN_VULKAN MNN_OPENGL MNN_METAL MNN_CUDA
        MNN_COREML MNN_NNAPI MNN_QNN MNN_NPU MNN_TENSORRT
        MNN_BUILD_OPENCV MNN_BUILD_DIFFUSION MNN_BUILD_AUDIO
        MNN_BUILD_LLM_OMNI MNN_BUILD_CONVERTER MNN_BUILD_PROTOBUFFER
        MNN_BUILD_DEMO MNN_BUILD_BENCHMARK MNN_BUILD_TEST MNN_BUILD_TOOLS
        MNN_BUILD_TRAIN MNN_BUILD_QUANTOOLS MNN_EVALUATION
        MNN_JNI MNN_WITH_PLUGIN MNN_BUILD_CODEGEN
        MNN_LLM_BUILD_DEMO MNN_LLM_BUILD_TEST BUILD_MLS
        LLM_SUPPORT_HTTP_RESOURCE)
    set(${_mb_mnn_off} OFF CACHE BOOL "" FORCE)
endforeach()
if(ANDROID)
    set(MNN_ARM82 ON CACHE BOOL "" FORCE)
    # MNN 3.6.2 llm engine adds a POST_BUILD copy on Android, which
    # CMake rejects for the OBJECT llm target in static builds;
    # this upstream flag skips that copy (headers used in-tree).
    set(MNN_BUILD_FOR_ANDROID_COMMAND ON CACHE BOOL "" FORCE)
endif()
FetchContent_Declare(
    mnn
    URL "https://github.com/alibaba/MNN/archive/refs/tags/${MOODBOOST_MNN_PIN}.tar.gz"
    URL_HASH SHA256=3470ee82104c3c2b570ef581030e29956bb38f972c5f6cef51805ba8f41a40e5
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(mnn)
if(NOT TARGET MNN)
    message(FATAL_ERROR "MNN ${MOODBOOST_MNN_PIN} FetchContent did not provide the MNN target")
endif()
set(MOODBOOST_MNN_INCLUDE_DIRS
    "${mnn_SOURCE_DIR}/include"
    "${mnn_SOURCE_DIR}/transformers/llm/engine/include")
if(TARGET apply_template)
    set_target_properties(apply_template PROPERTIES EXCLUDE_FROM_ALL ON)
endif()
moodboost_isolate_third_party(
    MNN llm MNNCore MNNCV MNNMath MNNTransform MNNUtils MNNCPU
    MNN_Express MNN_BF16 MNN_Arm82 apply_template
    MNNX8664 MNNSSE MNNAVX MNNAVXFMA MNNAVX512 MNNAVX512_VNNI
    MNNARM32 MNNARM64 MNNRVV MNNSpacemitIme2 MNNSpacemitIme2Runtime)
