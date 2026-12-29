# Crypto revendor record (2026-12-26)

> **Superseded 2026-12-27 (JWE DB rewrite):** storage is now desktop's
> single-file JWE vault (`moodboost.jwe`, PBES2-HS512+A256KW, A256GCM)
> via vendored cjose/Jansson + OpenSSL; the pre-JWE database/crypto
> dependencies and their revendor scripts/tests were removed. This
> file is kept as the dated record of the earlier state; current pins
> live in `cmake/MoodboostDependencies.cmake` and
> `third_party/NOTICE.md`.

Botan, OpenSSL and SQLCipher revendored to their pins. This file is the
record: sources, hashes, verification, build configs, sizes, and the
compatibility evidence. Rerun everything with `scripts/revendor-*.sh`
(builds) and `tests/crypto_compat/run.sh` (host tests).

## Approach: in-tree revendor + reproducible scripts

Chosen over FetchContent source builds at app-configure time:

- **Android CI / offline**: CI builds the app from the tree as-is; no
  network fetch and no cross-compiling three non-CMake build systems
  (Botan `configure.py`, OpenSSL `Configure`, SQLCipher amalgamation
  generation with Tcl) inside every app build.
- **Reproducibility**: each `scripts/revendor-<lib>.sh` is one command:
  download the pinned official tarball, verify its pinned SHA-256,
  build with the documented config, install into `third_party/`, print
  versions/sizes/alignment. Pins live in the scripts and in
  `cmake/MoodboostDependencies.cmake`; `MOODBOOST_STRICT_DEP_PINS=ON`
  (Android configure) and `tests/crypto_compat/check_dep_pins.py`
  (host, no Qt-Android kit needed) both enforce them.
- **APK size / cheap devices**: minimal feature sets are baked into the
  vendored artifacts (below), so the app link only dead-strips what is
  already small.
- **Host testability**: `tests/crypto_compat/run.sh` rebuilds host
  versions from the same pinned tarballs/configs and proves
  algorithm/format compatibility (see Evidence).

Toolchain for the vendored arm64 builds: Android NDK r30
(`android-ndk-r30-linux.zip`, SHA-256
`753611f410d002cfcd3f3dc2ef49aad532089d3180b436c060a90bf0fcb64df2`),
Clang/lld, target `aarch64-linux-android28` (minSdk 28), PIC,
function/data sections where applicable. Every shipped `.so` is
16 KB page-aligned (`-Wl,-z,max-page-size=16384
-Wl,-z,common-page-size=16384`), verified with `readelf` LOAD
`p_align = 0x4000` for both OpenSSL libraries (the previous prebuilts
were `0x1000`; Play blocks non-16 KB updates from 2027-02-01 and app
linker flags cannot fix prebuilts).

## Botan 3.9.0 -> 3.14.1

- Source: `https://botan.randombit.net/releases/Botan-3.14.1.tar.xz`
  (latest Botan 3, 2026-11-06)
- SHA-256: `5b85cba0f014d344eb8e9919aee0a3bdc31e16acb05816410025be9bee1e0930`
- Verification: PGP signature `Botan-3.14.1.tar.xz.asc` — **good
  signature** from Botan Distribution Key, fingerprint
  `621D AF64 11E1 851C 4CF9 A2E1 6211 EBF1 EFBA DFBC` (key published at
  `https://botan.randombit.net/pgpkey.txt`; signature made 2026-11-06).
- Build (`scripts/revendor-botan.sh`): `--os=android --cpu=arm64
  --minimized-build --enable-modules=argon2,system_rng
  --disable-shared-library`, `-O2 -fPIC -ffunction-sections
  -fdata-sections`. The app uses only `botan/pwdhash.h` (Argon2id) and
  `botan/system_rng.h` (`src/Vault.cpp`); configure pulls their
  dependencies (blake2, pwdhash/rng bases, secmem) and nothing else —
  no TLS/X.509/pubkey code. Static, dead-stripped into the app `.so`;
  a link test of the Vault API surface against the `.a` with
  `--gc-sections` produced a 157,328-byte stripped `.so` (host-cross
  measurement, includes libc++ bits).
- License: BSD-2-Clause, `third_party/botan/LICENSE.txt`.

## OpenSSL 3.3.2 (EOL) -> 3.5.10 LTS

- Branch: 3.5 LTS (supported to 2030), **not** 4.x — Qt's TLS backend
  dlopens `libssl_3.so`/`libcrypto_3.so` by name on Android, so 4.x
  naming/SONAMEs are not a drop-in.
- Source: `https://www.openssl.org/source/openssl-3.5.10.tar.gz`
  (2026-12-01)
- SHA-256: `809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03`
- Verification: published `.sha256` — **OK**; PGP signature
  `openssl-3.5.10.tar.gz.asc` — **good signature** from
  `OpenSSL <openssl@openssl.org>`, signing subkey fingerprint
  `C46E D3F2 CBEF DA1F DAAD A442 64ED 7B1D CCE7 1CB2` (primary
  `B146 647E 45A7 B339 47AB 226B 2A2C 87D1 6169 2D40`; signature made
  2026-12-01).
- Build (`scripts/revendor-openssl.sh`): `Configure android-arm64
  -D__ANDROID_API__=28 -Os shared` + 16 KB page-size linker flags.
  Consumers are SQLCipher's provider (EVP AES-256-CBC, HMAC, PBKDF2,
  RAND) and Qt Network TLS via dlopen (full SSL/X.509/EVP surface), so
  trims are only what neither can reach: `no-comp` (TLS compression),
  `no-ssl3`, `no-weak-ssl-ciphers`, `no-srp`, `no-engine` (deprecated,
  unused by Qt 6/SQLCipher), `no-async`, `no-module` (providers built
  into libcrypto; no provider `.so` files to ship/load), `no-legacy`
  (legacy provider not loaded by Qt TLS or SQLCipher; note this drops
  legacy-PKCS#12 import in Qt — the app imports no certificates;
  revisit if that changes), `no-tests no-docs no-apps`. DTLS (QDtls),
  OCSP, CT, PSK and the default cipher/KEX set including ML-KEM
  hybrids stay enabled.
- SONAME unification: current OpenSSL android targets no longer set
  `shlib_variant`, so a stock build produces plain
  `libssl.so`/`libcrypto.so` SONAMEs that Qt will not find by the
  names it tries. The script applies a verified one-line patch to
  `Configurations/15-android.conf` (`shlib_variant => "_3"` in the
  android template; the build system still honours it). Result:
  `libssl_3.so` (SONAME `libssl_3.so`, DT_NEEDED `libcrypto_3.so`) and
  `libcrypto_3.so` (SONAME `libcrypto_3.so`) — one pair serves Qt TLS
  (dlopen) and SQLCipher (DT_NEEDED via the imported CMake target).
  The previous vendoring shipped plain + `_3` duplicates (2x payload)
  and its `_3` copies still DT_NEEDED the plain `libcrypto.so`.
  **Coordinator action**: `QT_ANDROID_EXTRA_LIBS` in the root
  `CMakeLists.txt` must list only the `_3` pair (plain names no longer
  exist in the tree).
- License: Apache-2.0, `third_party/openssl/LICENSE.txt`.

## SQLCipher (SQLite 3.46.1 base, cipher 4.6.1) -> 4.20.0

- The old amalgamation was unstamped in-tree; host test shows it
  reports `cipher_version = 4.6.1 community`, SQLite 3.46.1.
- Source: `https://github.com/sqlcipher/sqlcipher/archive/refs/tags/v4.20.0.tar.gz`
  (tag v4.20.0; SQLite baseline 3.54.1). SQLCipher publishes no
  amalgamation asset and no signed tarball, so the amalgamation is
  generated locally from the official tag source.
  **Flag**: 4.22.0 exists upstream; the pin stays 4.20.0 until the
  user/coordinator decides to bump.
- SHA-256: `38705f51b61ac0636a5fd064f9a77fafabc7227b2aa2513f1b14c8bb1102affc`
  (recorded at revendor time; GitHub tag archives are regenerated by
  codeload — if this hash ever mismatches, stop and re-verify the tag
  contents deliberately rather than just updating it.)
- Build (`scripts/revendor-sqlcipher.sh`): `./configure
  --with-tempstore=yes`, `make sqlite3.c sqlite3.h`. Amalgamation
  generation needs Tcl; with no system `tclsh` the script builds a
  pinned Tcl 8.6.16 host-side into the cache
  (`https://github.com/tcltk/tcl/archive/refs/tags/core-8-6-16.tar.gz`,
  SHA-256 `05c061cca79a17efc61ef7c1cd873227a02a7c1fdc114aa6a4ecdd33ecf167f4`;
  build tool only, nothing Tcl ships).
- Stamp: `third_party/sqlcipher/VERSION` records release, SQLite
  baseline, source URL and hash (the amalgamation header only stamps
  the baseline). CMake cross-checks stamp vs header; runtime proof is
  `PRAGMA cipher_version` in the host tests.
- Compile defines (in `cmake/MoodboostDependencies.cmake`) changed
  because 4.20.0 **hard-requires** them (`#error` otherwise; the old
  amalgamation silently accepted the old set):
  `SQLITE_EXTRA_INIT=sqlcipher_extra_init` and
  `SQLITE_EXTRA_SHUTDOWN=sqlcipher_extra_shutdown` added;
  `SQLITE_THREADSAFE` 0 -> 2 (upstream requires 1 or 2; =2 multi-thread
  matches the app's serialized vault access without =1's serialized
  mutex layer). Unchanged: `SQLITE_HAS_CODEC=1`,
  `SQLITE_OMIT_LOAD_EXTENSION=1`, `SQLITE_TEMP_STORE=2`,
  `SQLCIPHER_CRYPTO_OPENSSL=1`. Static + PIC + dead-strip isolation
  preserved. An arm64 cross-compile of the amalgamation with these
  defines linked against `libcrypto_3.so` succeeds (DT_NEEDED
  `libcrypto_3.so`, LOAD `0x4000` with app page-size flags).
- Licenses: `third_party/sqlcipher/LICENSE.txt` (Zetetic BSD-style),
  `SQLITE_LICENSE.md` (SQLite public domain).

## Sizes (bytes)

| Tree | Before | After |
|---|---|---|
| `third_party/botan` | 9,820,832 | 1,079,445 |
| `third_party/openssl` | 23,236,691 | 7,352,940 |
| `third_party/sqlcipher` | 9,987,412 | 10,565,717 |

Shipped payload:

| Artifact | Before | After |
|---|---|---|
| Botan `libbotan-3.a` (static, dead-stripped into app `.so`) | 9,190,518 | 857,120 |
| OpenSSL shipped `.so` files | 13,742,448 (4 files: plain + `_3` duplicates of 5,726,408 + 1,144,816) | 5,341,424 (2 files: `libcrypto_3.so` 4,517,008 + `libssl_3.so` 824,416) |
| SQLCipher `sqlite3.c` (static, dead-stripped into app `.so`) | 9,301,786 | 9,822,707 |

OpenSSL shipped payload drops by 8,401,024 bytes (~61%): duplicate
naming eliminated and the 3.5.10 `-Os` build is smaller per library.
SQLCipher amalgamation grows with the SQLite 3.46.1 -> 3.54.1 baseline;
it dead-strips into the app `.so` either way.

## Evidence (host, 2026-12-26)

`tests/crypto_compat/run.sh` — **ALL OK**. Host x86_64 builds from the
same pinned tarballs/configs; this proves algorithm/format
compatibility, **not** device behaviour.

1. Pins: `check_dep_pins.py` OK (botan/openssl/sqlcipher + baseline +
   16 KB alignment); negative test `--pin botan=9.9.9` correctly
   exits 1.
2. Strict CMake: `MoodboostDependencies.cmake` configured with
   `MOODBOOST_STRICT_DEP_PINS=ON` on a simulated Android path (only
   dead-strip helpers and the llama.cpp fetch stubbed) — passes,
   reporting OpenSSL 3.5.10 / SQLCipher 4.20.0 (SQLite 3.54.1) /
   Botan 3.14.1; with `-DMOODBOOST_BOTAN_PIN=9.9.9` it fails fatally
   as designed. Full Qt-Android configure remains a CI gate.
3. Argon2id KAT (`argon2_kat.cpp`): new Botan 3.14.1 vs OpenSSL
   EVP_KDF Argon2id, byte-identical at app parameters
   (m=131072 KiB, t=3, p=1, salt 16 B, out 32 B:
   `04bcda12921de9eb356711dc2c45129dc5f56b330f232cbbb683f5dd83a0736c`
   for the test passphrase/salt), at the 64 MiB floor, at p=4, and for
   a Bangla UTF-8 passphrase. `system_rng` draws differ.
4. SQLCipher (`sqlcipher_compat.c`, app profile:
   `cipher_compatibility=4` before raw key `x'<64 hex>'`,
   `cipher_memory_security=ON`; old binary built with the old defines,
   new with the new defines; both linked against new OpenSSL 3.5.10
   host build):
   - new (cipher 4.20.0, SQLite 3.54.1) opens old-created fixture
     vault (cipher 4.6.1, SQLite 3.46.1): row read, integrity ok;
   - wrong key rejected (HMAC check failed);
   - new creates/reads round trip; profile reports page_size 4096,
     PBKDF2_HMAC_SHA512, HMAC_SHA512 (same as old);
   - bidirectional: old reads new-created vault; old rejects wrong key.
5. OpenSSL host build: `OpenSSL 3.5.10 1 Dec 2026`, default provider
   active (only provider, per `no-module`/`no-legacy`); SQLCipher
   binaries link it and report it via `OpenSSL_version`.
6. Arm64 cross link tests (NDK r30, android-28): Vault Botan API
   surface links against vendored `.a`; SQLCipher amalgamation
   compiles/links against vendored `libcrypto_3.so`; resulting LOAD
   alignment `0x4000` with app page-size flags. Shipped OpenSSL `.so`
   LOAD alignment `0x4000` each (was `0x1000`).

## Remaining risks / CI + device gates

- **Device**: Qt TLS actually dlopening `libssl_3.so`/`libcrypto_3.so`
  and completing a TLS handshake; vault create/open/upgrade on
  hardware (including an existing 4.6.1-created vault); load on a
  16 KB-page device. None of these were run here — no APK/device
  results are claimed.
- **CI**: full Qt-Android configure with
  `MOODBOOST_STRICT_DEP_PINS=ON`; root `CMakeLists.txt`
  `QT_ANDROID_EXTRA_LIBS` updated to the `_3` pair only.
- SQLCipher pin decision: 4.22.0 exists; staying on 4.20.0 per pin
  until decided. Bumping is: update pin + script constants, rerun
  `scripts/revendor-sqlcipher.sh` and `tests/crypto_compat/run.sh`.
- `no-legacy` OpenSSL: legacy-PKCS#12 import in Qt would fail; the app
  imports no certificates today.
- Botan minimal modules: any future Botan API use beyond Argon2id /
  System_RNG requires adding the module in
  `scripts/revendor-botan.sh` and revendoring (headers for other
  modules are intentionally absent, so misuse fails at compile time).
