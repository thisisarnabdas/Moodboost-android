# Third-party components vendored in this repository

Pins are enforced by `cmake/MoodboostDependencies.cmake`
(`MOODBOOST_STRICT_DEP_PINS=ON`) and host-side by
`tests/crypto_compat/check_dep_pins.py`. The set mirrors desktop
(`cmake/MoodboostDependencies.cmake` + `vcpkg.json`): OpenSSL is the
only external crypto dependency; cjose/Jansson are vendored source
copies shared with desktop. There is no database engine and no second
crypto library — the vault is one JWE file (`moodboost.jwe`,
PBES2-HS512+A256KW, A256GCM, zlib-compressed JSON payload via QtCore).

## cjose 1.0.0 snapshot (`cjose/`)
Development snapshot pinned to commit
`e9938d0989335aa81bb4aec07dae7fc3e97a6e43`, copied verbatim from the
desktop tree (2026-12-27) plus one Android guard patch: its
`CMakeLists.txt` skips `find_package(OpenSSL)` when the parent build
already defines `OpenSSL::Crypto` (the vendored arm64 imported target),
mirroring the existing Jansson guard. MIT; see `cjose/LICENSE`.

## Jansson 2.14 (`jansson/`)
Vendored source, copied verbatim from the desktop tree (2026-12-27);
required internally by cjose, never included by first-party code.
MIT; see `jansson/LICENSE`.

## OpenSSL 3.5.10 LTS (`openssl/`)
Shared arm64-v8a build (`libssl_3.so`, `libcrypto_3.so`, 16 KB
page-aligned) from the official release tarball, revendored with
`scripts/revendor-openssl.sh`; record in `docs/REVENDOR.md`.
Apache-2.0; see `openssl/LICENSE.txt`. Serves Qt TLS (dlopen) and
cjose/mb_vault (DT_NEEDED on `libcrypto_3.so`) from the same pair.

## Tor (see tor/NOTICE.md)
- `tor/libtor.so`: Guardian Project tor-android 0.4.9.18.1 (Tor daemon, BSD-3).
