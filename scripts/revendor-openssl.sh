#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Revendor OpenSSL (pinned 3.5 LTS) as shared arm64-v8a libraries.
#
# Branch choice: 3.5 LTS (supported to 2030), NOT 4.x. Qt's TLS backend
# dlopens libssl_3.so/libcrypto_3.so by name on Android, so a 4.x build
# (libssl_4 naming / different SONAMEs) is not a drop-in. OpenSSL's own
# android-arm64 target already produces the _3-suffixed SONAMEs Qt
# expects (after the one-line shlib_variant patch below -- current
# OpenSSL android targets no longer set it themselves), and cjose /
# mb_vault link the same libcrypto_3.so via DT_NEEDED,
# so ONE pair of files serves both consumers. (The previous vendoring
# shipped plain-named duplicates with plain SONAMEs next to _3 copies:
# 2x payload, and the _3 copies still DT_NEEDED the plain libcrypto.)
#
# Consumers: (1) cjose + mb_vault (EVP AES-256-GCM/KW, PBKDF2-HMAC-
# SHA512, HMAC, RAND, cleanse), (2) Qt Network TLS backend (full
# SSL/X.509/EVP surface via dlopen). Feature trims below are only
# things neither consumer can
# reach; anything TLS-adjacent (DTLS for QDtls, OCSP, CT, PSK, SRP-less
# but otherwise default cipher/KEX set incl. ML-KEM hybrids) stays on.
#   no-comp            TLS compression (CRIME); Qt disables it anyway
#   no-ssl3/no-weak-ssl-ciphers  dead protocols/ciphers
#   no-srp             not exposed by Qt TLS
#   no-engine          deprecated API, unused by Qt 6 / cjose
#   no-async           async job API unused
#   no-module          providers built into libcrypto; no provider .so
#                      files to ship or fail to load on Android
#   no-legacy          legacy provider (RC2/RC4/DES et al.) not loaded
#                      by Qt TLS or cjose; note this also drops
#                      legacy-PKCS#12 import in Qt -- the app imports
#                      no certificates. Revisit if that changes.
#   no-tests/no-docs/no-apps  build-time only, never shipped
#
# 16 KB page alignment is baked in at link time (Play blocks non-16 KB
# updates from 2027-02-01 and app linker flags cannot fix prebuilts);
# verified with readelf below.
#
# Source: official tarball; published .sha256 and PGP signature (OpenSSL
# release key, subkey fingerprint C46E D3F2 CBEF DA1F DAAD A442 64ED
# 7B1D CCE7 1CB2) verified at revendor time; see docs/REVENDOR.md.
source "$(dirname "$0")/revendor-common.sh"

OPENSSL_VERSION="3.5.10"
OPENSSL_TARBALL="openssl-${OPENSSL_VERSION}.tar.gz"
OPENSSL_URL="https://www.openssl.org/source/${OPENSSL_TARBALL}"
OPENSSL_SHA256="809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03"

revendor_fetch "$OPENSSL_URL" "$OPENSSL_TARBALL" "$OPENSSL_SHA256"
NDK_BIN="$(revendor_ndk_bin)"

BUILD="$REVENDOR_CACHE/build-openssl-${OPENSSL_VERSION}-android-arm64"
rm -rf "$BUILD" && mkdir -p "$BUILD"
tar -xzf "$REVENDOR_CACHE/$OPENSSL_TARBALL" -C "$BUILD" --strip-components=1
cd "$BUILD"

export ANDROID_NDK_ROOT
export PATH="$NDK_BIN:$PATH"

# Restore the _3 SONAME variant Qt's Android TLS backend dlopens.
# OpenSSL's build system still honours shlib_variant
# (Configurations/platform/Unix.pm), but the android target template
# stopped setting it, so a stock build produces plain libssl.so /
# libcrypto.so SONAMEs. Without this, Qt cannot find the libraries by
# the names it tries, and the fallback is shipping duplicate plain+_3
# copies. One-line, verified below; fails loudly if upstream changes
# the template shape.
python3 - <<'PYEOF'
import pathlib
conf = pathlib.Path("Configurations/15-android.conf")
text = conf.read_text()
anchor = '        shared_extension => ".so",\n'
assert text.count(anchor) == 1, "android template anchor not found"
conf.write_text(text.replace(
    anchor, anchor + '        shlib_variant    => "_3",\n'))
print("revendor: patched shlib_variant=_3 into android target template")
PYEOF
# -Os: AES/SHA/HMAC hot paths are arm64 assembly regardless; -Os shrinks
# the C bulk (X.509/TLS) that dominates APK size on cheap devices.
./Configure android-arm64 \
    -D__ANDROID_API__="$REVENDOR_ANDROID_API" \
    -Os \
    -Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384 \
    shared \
    no-comp no-ssl3 no-weak-ssl-ciphers no-srp no-engine no-async \
    no-module no-legacy \
    no-tests no-docs no-apps \
    --prefix="$BUILD/stage" --openssldir="$BUILD/stage/ssl"
make -j"$REVENDOR_JOBS" build_libs
make install_sw

DEST="$REVENDOR_TREE/third_party/openssl"
rm -rf "$DEST/arm64-v8a" "$DEST/include"
mkdir -p "$DEST/arm64-v8a" "$DEST/include"
cp "$BUILD/stage/lib/libcrypto_3.so" "$BUILD/stage/lib/libssl_3.so" \
    "$DEST/arm64-v8a/"
cp -r "$BUILD/stage/include/openssl" "$DEST/include/openssl"
cp LICENSE.txt "$DEST/LICENSE.txt"
"$NDK_BIN/llvm-strip" --strip-unneeded \
    "$DEST/arm64-v8a/libcrypto_3.so" "$DEST/arm64-v8a/libssl_3.so"

grep -E "^# *define OPENSSL_VERSION_STR" \
    "$DEST/include/openssl/opensslv.h"
for f in "$DEST/arm64-v8a/"*.so; do
    echo "revendor: $f"
    readelf -d "$f" | grep -E "SONAME|NEEDED"
done
revendor_check_alignment "$DEST/arm64-v8a/libcrypto_3.so" \
    "$DEST/arm64-v8a/libssl_3.so"
revendor_report_sizes "$DEST" "$DEST/arm64-v8a/libcrypto_3.so" \
    "$DEST/arm64-v8a/libssl_3.so"
echo "revendor: OpenSSL $OPENSSL_VERSION installed to third_party/openssl"
