# SPDX-License-Identifier: GPL-3.0-or-later
# Shared helpers for scripts/revendor-*.sh. Sourced, not executed.
# Each revendor script is one-command reproducible:
#   ANDROID_NDK_ROOT=/path/to/android-ndk-r30 scripts/revendor-openssl.sh
# (cjose/Jansson are vendored source copies shared with desktop --
# see third_party/NOTICE.md; only OpenSSL is a prebuilt artifact.)
# Downloads go to $MOODBOOST_REVENDOR_CACHE (default
# ~/.cache/moodboost-revendor); builds happen under $CACHE/build-* and
# only the finished artifacts are installed into third_party/.
set -euo pipefail

REVENDOR_SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REVENDOR_TREE="$(cd "$REVENDOR_SCRIPT_DIR/.." && pwd)"
REVENDOR_CACHE="${MOODBOOST_REVENDOR_CACHE:-$HOME/.cache/moodboost-revendor}"
REVENDOR_JOBS="${JOBS:-$(nproc 2>/dev/null || echo 4)}"
# Android minSdk is 28 (root CMakeLists.txt QT_ANDROID_MIN_SDK_VERSION and
# android/AndroidManifest.xml). Build every vendored binary against
# android-28 so no newer libc symbol can sneak in.
REVENDOR_ANDROID_API=28
mkdir -p "$REVENDOR_CACHE"

revendor_die() { echo "revendor: ERROR: $*" >&2; exit 1; }

# revendor_fetch <url> <filename> <sha256>
# Downloads (if absent) into the cache and always verifies the pinned
# SHA-256. A hash mismatch is fatal: never build unverified source.
revendor_fetch() {
    local url="$1" file="$2" sha="$3"
    if [ ! -f "$REVENDOR_CACHE/$file" ]; then
        echo "revendor: downloading $url"
        curl -fL --retry 3 -o "$REVENDOR_CACHE/$file.part" "$url"
        mv "$REVENDOR_CACHE/$file.part" "$REVENDOR_CACHE/$file"
    fi
    echo "$sha  $REVENDOR_CACHE/$file" | sha256sum -c - \
        || revendor_die "SHA-256 mismatch for $file (expected $sha)"
}

# revendor_ndk_bin -> echoes NDK llvm bin dir; fatal if NDK unset/absent.
revendor_ndk_bin() {
    [ -n "${ANDROID_NDK_ROOT:-}" ] \
        || revendor_die "set ANDROID_NDK_ROOT (NDK r30: https://dl.google.com/android/repository/android-ndk-r30-linux.zip)"
    local bin="$ANDROID_NDK_ROOT/toolchains/llvm/prebuilt/linux-x86_64/bin"
    [ -x "$bin/aarch64-linux-android${REVENDOR_ANDROID_API}-clang" ] \
        || revendor_die "NDK clang for android-$REVENDOR_ANDROID_API not found under $bin"
    echo "$bin"
}

# revendor_check_alignment <file.so>...
# Every shipped arm64 .so must be 16 KB page-aligned (Play blocks
# non-16 KB updates from 2027-02-01; app linker flags cannot fix
# prebuilts). Verifies every LOAD segment reports p_align >= 0x4000.
revendor_check_alignment() {
    local f align
    for f in "$@"; do
        align="$(readelf -lW "$f" | awk '$1=="LOAD"{print $NF}' | sort -u)"
        echo "revendor: $f LOAD alignment(s): $(echo "$align" | tr '\n' ' ')"
        for a in $align; do
            [ "$a" = "0x4000" ] || [ "$a" = "0x10000" ] \
                || revendor_die "$f has LOAD alignment $a, need >= 0x4000 (16 KB pages)"
        done
    done
}

revendor_report_sizes() {
    local d
    for d in "$@"; do
        du -sb "$d" | awk -v d="$d" '{printf "revendor: %s = %d bytes\n", d, $1}'
    done
}
