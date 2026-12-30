#!/usr/bin/env bash
# Reproducibly cross-compile the five FairPlay reference tools used by Ace 6.
#
# Inputs stay in the caller's ignored work directory. This script does not
# download Apple firmware, embed device credentials, or deploy anything.
set -euo pipefail

REFERENCE_COMMIT=f8cc66343be075d99d8eba204110374ce1972001
SDK_COMMIT=e006ed40fc54e646622695c057bf430cc4babd57
UNICORN_COMMIT=d568885d64c89db5b9a722f0c1bef05aa92f84ca
IOSSTORE_COMMIT=9883225cbacb7af257477d009eaa2ef1dda2abba
APPLE_AUTH_COMMIT=e8d4002c6eb51944d5aa05b0f45d035205939e0b
MBEDTLS_COMMIT=107ea89daaefb9867ea9121002fbbdf926780e98
MBEDTLS_FRAMEWORK_COMMIT=94599c0e3b5036e086446a51a3f79640f70f22f6
LDID_SHA256=d7d8c8b06ec913b2778e3e2e0306b5383e83fafe994a3f8acf25f4a525e2a9e9

usage() {
    cat <<'EOF'
Usage: build-fairplay-reference.sh --reference DIR --work DIR --output DIR [--sdk DIR]

DIRs are absolute host paths. The reference checkout must be at the pinned
commit. Missing pinned public sources and host-only ldid are fetched into WORK;
existing verified dependencies are reused. OUTPUT receives the five tools and
a suite.json accepted by fairplay_services.py.

Tool overrides:
  CLANG20, CLANGXX20       arm64e/arm64 tool compilation (default clang-20)
  APPLE_LD                 final ld64 with arm64e PAC support
  LLD23                    ld64.lld able to read SDK .tbd files
  UNIXNU_CROSS_CLANG       UniXNU Darwin clang wrapper for Unicorn CMake
  LINUX_LLD20              linker used by the UniXNU compiler probe
  IOSSTORE_CXX             compiler for the arm64 iOSStore static subset
  LLVM_AR, LLVM_RANLIB     static archive tools
EOF
}

die() {
    printf 'error: %s\n' "$*" >&2
    exit 1
}

require_tool() {
    if [[ "$1" == */* ]]; then
        test -x "$1" || die "required executable is missing: $1"
    else
        command -v "$1" >/dev/null || die "required executable is missing: $1"
    fi
}

while test "$#" -gt 0; do
    case "$1" in
        --reference|--work|--output|--sdk)
            test "$#" -ge 2 || die "missing value for $1"
            case "$1" in
                --reference) REFERENCE=$2 ;;
                --work) WORK=$2 ;;
                --output) OUTPUT=$2 ;;
                --sdk) SDK=$2 ;;
            esac
            shift 2
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            usage >&2
            die "unknown argument: $1"
            ;;
    esac
done

test -n "${REFERENCE:-}" || die "--reference is required"
test -n "${WORK:-}" || die "--work is required"
test -n "${OUTPUT:-}" || die "--output is required"
test -d "$REFERENCE/userland" || die "reference checkout is missing userland/: $REFERENCE"
test "$(git -C "$REFERENCE" rev-parse HEAD)" = "$REFERENCE_COMMIT" ||
    die "reference checkout is not at $REFERENCE_COMMIT"

mkdir -p "$WORK/sources" "$WORK/build" "$WORK/deps" "$WORK/logs" "$WORK/tools" "$OUTPUT"
SOURCES="$WORK/sources"
SDK=${SDK:-"$SOURCES/iOS-SDKs/iPhoneOS26.5.sdk"}
test -d "$SDK/usr/include" || die "missing iPhoneOS 26.5 SDK: $SDK"

CLANG20=${CLANG20:-/usr/bin/clang-20}
CLANGXX20=${CLANGXX20:-/usr/bin/clang++-20}
APPLE_LD=${APPLE_LD:-/opt/unixnu-linux/CommandLineTools/usr/bin/ld}
LLD23=${LLD23:-/usr/lib/llvm-23/bin/ld64.lld}
UNIXNU_CROSS_CLANG=${UNIXNU_CROSS_CLANG:-/opt/unixnu-linux/CommandLineTools/usr/bin/clang}
UNIXNU_CROSS_CXX=${UNIXNU_CROSS_CXX:-/opt/unixnu-linux/CommandLineTools/usr/bin/clang++}
LINUX_LLD20=${LINUX_LLD20:-/usr/lib/llvm-20/bin/ld64.lld}
IOSSTORE_CXX=${IOSSTORE_CXX:-/opt/unixnu-linux/llvm/bin/clang++}
LLVM_AR=${LLVM_AR:-/usr/lib/llvm-20/bin/llvm-ar}
LLVM_RANLIB=${LLVM_RANLIB:-/usr/lib/llvm-20/bin/llvm-ranlib}
JOBS=${JOBS:-"$(nproc)"}

for tool in "$CLANG20" "$CLANGXX20" "$APPLE_LD" "$LLD23" \
            "$UNIXNU_CROSS_CLANG" "$UNIXNU_CROSS_CXX" \
            "$LINUX_LLD20" "$IOSSTORE_CXX" "$LLVM_AR" "$LLVM_RANLIB" \
            cmake ninja git python3; do
    require_tool "$tool"
done

check_pin() {
    local directory=$1 commit=$2
    test "$(git -C "$directory" rev-parse HEAD)" = "$commit" ||
        die "unexpected commit in $directory (expected $commit)"
}

ensure_pin() {
    local directory=$1 url=$2 commit=$3
    mkdir -p "$directory"
    if ! test -d "$directory/.git"; then
        git -C "$directory" init -q
        git -C "$directory" remote add origin "$url"
    fi
    if ! git -C "$directory" cat-file -e "$commit^{commit}" 2>/dev/null; then
        git -C "$directory" fetch --depth 1 origin "$commit"
    fi
    git -C "$directory" checkout --force "$commit"
    check_pin "$directory" "$commit"
}

# Fetch only the public, pinned build inputs needed by the five tools.
ensure_pin "$SOURCES/unicorn" \
    https://github.com/unicorn-engine/unicorn.git "$UNICORN_COMMIT"
ensure_pin "$SOURCES/iOSStore" \
    https://github.com/WindySha/iOSStore.git "$IOSSTORE_COMMIT"
ensure_pin "$SOURCES/apple-auth" \
    https://github.com/apple-auth/apple-auth.git "$APPLE_AUTH_COMMIT"
ensure_pin "$SOURCES/mbedtls" \
    https://github.com/Mbed-TLS/mbedtls.git "$MBEDTLS_COMMIT"
if ! git -C "$SOURCES/mbedtls/framework" rev-parse --git-dir >/dev/null 2>&1; then
    git -C "$SOURCES/mbedtls" submodule update --init --depth 1
fi
check_pin "$SOURCES/mbedtls/framework" "$MBEDTLS_FRAMEWORK_COMMIT"

if ! git -C "$SOURCES/iOS-SDKs" rev-parse --git-dir >/dev/null 2>&1; then
    mkdir -p "$SOURCES/iOS-SDKs"
    git -C "$SOURCES/iOS-SDKs" init -q
    git -C "$SOURCES/iOS-SDKs" remote add origin https://github.com/xybp888/iOS-SDKs.git
    git -C "$SOURCES/iOS-SDKs" sparse-checkout init --no-cone
    printf '/iPhoneOS26.5.sdk/\n' > "$SOURCES/iOS-SDKs/.git/info/sparse-checkout"
fi
if ! git -C "$SOURCES/iOS-SDKs" cat-file -e "$SDK_COMMIT^{commit}" 2>/dev/null; then
    git -C "$SOURCES/iOS-SDKs" fetch --depth 1 origin "$SDK_COMMIT"
fi
git -C "$SOURCES/iOS-SDKs" checkout --force "$SDK_COMMIT"
check_pin "$SOURCES/iOS-SDKs" "$SDK_COMMIT"
test "$SDK" = "$SOURCES/iOS-SDKs/iPhoneOS26.5.sdk" || test -d "$SDK/usr/include" ||
    die "custom SDK directory is not the pinned sparse checkout"

LDID="$WORK/tools/ldid"
if ! test -x "$LDID"; then
    url=https://github.com/ProcursusTeam/ldid/releases/download/v2.1.5-procursus8/ldid_linux_x86_64
    curl -fL --retry 3 --connect-timeout 20 "$url" -o "$LDID.part"
    printf '%s  %s\n' "$LDID_SHA256" "$LDID.part" | sha256sum -c -
    mv "$LDID.part" "$LDID"
    chmod 0755 "$LDID"
fi
printf '%s  %s\n' "$LDID_SHA256" "$LDID" | sha256sum -c - >/dev/null

# MbedTLS 3.6.2 predates Clang 24's unterminated-string diagnostic. Keep the
# upstream warnings and -Werror intact by compiling this pinned input with
# Clang 20. Only crypto and X.509 objects are needed by apple-auth.
MBED_TREE="$SOURCES/mbedtls"
MBED_BUILD="$WORK/build/mbedtls-arm64e-clang20"
MBED_PREFIX="$WORK/deps/arm64e/mbedtls"
MBED_ARCHIVE="$WORK/deps/arm64e/libmbedcrypto_arm64e.a"
if ! test -s "$MBED_ARCHIVE"; then
    cmake -S "$MBED_TREE" -B "$MBED_BUILD" -G Ninja \
        -DCMAKE_SYSTEM_NAME=iOS \
        -DCMAKE_OSX_SYSROOT="$SDK" \
        -DCMAKE_OSX_ARCHITECTURES=arm64e \
        -DCMAKE_OSX_DEPLOYMENT_TARGET=26.0 \
        -DCMAKE_C_COMPILER="$CLANG20" \
        -DCMAKE_CXX_COMPILER="$CLANGXX20" \
        -DCMAKE_AR="$LLVM_AR" -DCMAKE_RANLIB="$LLVM_RANLIB" \
        -DCMAKE_C_FLAGS="-target arm64e-apple-ios26.0 -O2" \
        -DCMAKE_CXX_FLAGS="-target arm64e-apple-ios26.0 -O2" \
        -DCMAKE_BUILD_TYPE=Release \
        -DENABLE_TESTING=OFF -DENABLE_PROGRAMS=OFF \
        -DUSE_SHARED_MBEDTLS_LIBRARY=OFF -DUSE_STATIC_MBEDTLS_LIBRARY=ON \
        -DCMAKE_INSTALL_PREFIX="$MBED_PREFIX"
    cmake --build "$MBED_BUILD" --parallel "$JOBS"
    cmake --install "$MBED_BUILD"
    mkdir -p "$WORK/build/mbed-merge"
    rm -f "$WORK/build/mbed-merge/"*.o "$MBED_ARCHIVE"
    (
        cd "$WORK/build/mbed-merge"
        "$LLVM_AR" x "$MBED_PREFIX/lib/libmbedcrypto.a"
        "$LLVM_AR" x "$MBED_PREFIX/lib/libmbedx509.a"
        "$LLVM_AR" rcs "$MBED_ARCHIVE" ./*.o
    )
fi

# The reference Store V1 patch contains CRLF line endings while apple-auth
# v0.1.6 uses LF. Normalize only a temporary build copy, then apply it to the
# pinned source. The four pre-patch blob hashes already match the patch.
APPLE_AUTH_TREE="$SOURCES/apple-auth"
APPLE_AUTH_PATCH="$WORK/build/apple-auth-store-v1-md.patch.lf"
tr -d '\r' < "$REFERENCE/patches/apple-auth-store-v1-md.patch" > "$APPLE_AUTH_PATCH"
if git -C "$APPLE_AUTH_TREE" diff --quiet; then
    git -C "$APPLE_AUTH_TREE" apply --check "$APPLE_AUTH_PATCH"
    git -C "$APPLE_AUTH_TREE" apply "$APPLE_AUTH_PATCH"
else
    git -C "$APPLE_AUTH_TREE" apply --reverse --check "$APPLE_AUTH_PATCH"
fi
APPLE_AUTH_BUILD="$WORK/build/apple-auth-arm64e"
APPLE_AUTH_PREFIX="$WORK/deps/arm64e/apple-auth"
APPLE_AUTH_ARCHIVE="$WORK/deps/arm64e/libapple_auth_adi_arm64e.a"
if ! test -s "$APPLE_AUTH_ARCHIVE"; then
    cmake -S "$APPLE_AUTH_TREE" -B "$APPLE_AUTH_BUILD" -G Ninja \
        -DCMAKE_SYSTEM_NAME=iOS \
        -DCMAKE_OSX_SYSROOT="$SDK" \
        -DCMAKE_OSX_ARCHITECTURES=arm64e \
        -DCMAKE_OSX_DEPLOYMENT_TARGET=26.0 \
        -DCMAKE_C_COMPILER="$CLANG20" \
        -DCMAKE_CXX_COMPILER="$CLANGXX20" \
        -DCMAKE_AR="$LLVM_AR" -DCMAKE_RANLIB="$LLVM_RANLIB" \
        -DCMAKE_C_FLAGS="-target arm64e-apple-ios26.0 -O2" \
        -DCMAKE_CXX_FLAGS="-target arm64e-apple-ios26.0 -O2" \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_PREFIX_PATH="$MBED_PREFIX" -DCMAKE_FIND_ROOT_PATH="$MBED_PREFIX" \
        -DAPPLE_AUTH_WITH_CLIENT=OFF -DAPPLE_AUTH_WITH_CURL=OFF \
        -DAPPLE_AUTH_WITH_DOWNLOADS=OFF -DAPPLE_AUTH_BUILD_EXAMPLES=OFF \
        -DBUILD_SHARED_LIBS=OFF \
        -DCMAKE_INSTALL_PREFIX="$APPLE_AUTH_PREFIX"
    cmake --build "$APPLE_AUTH_BUILD" --parallel "$JOBS"
    cmake --install "$APPLE_AUTH_BUILD"
    cp -f "$APPLE_AUTH_PREFIX/lib/libapple_auth.a" "$APPLE_AUTH_ARCHIVE"
    mkdir -p "$WORK/deps/arm64e/aa_inc"
    cp -a "$APPLE_AUTH_PREFIX/include/." "$WORK/deps/arm64e/aa_inc/"
fi

# Unicorn 2.1.1 initially maps generated code RWX on iOS. The reference's W^X
# intent is achieved by omitting PROT_EXEC from that first mapping; the existing
# mprotect transitions retain executable permission only when needed. The
# checked-in builder searched a different operand order, and its CMake target
# name was also stale, so this script targets the actual pinned source.
python3 - "$SOURCES/unicorn" <<'PY'
from pathlib import Path
import sys

path = Path(sys.argv[1]) / "qemu/accel/tcg/translate-all.c"
text = path.read_text(encoding="utf-8")
if "RW_IOS_STRICT_WX_PATCHED" not in text:
    old = "PROT_WRITE | PROT_READ | PROT_EXEC"
    if old not in text:
        raise SystemExit("unexpected Unicorn translate-all.c layout")
    path.write_text(
        text.replace(old, "PROT_WRITE | PROT_READ /* RW_IOS_STRICT_WX_PATCHED */"),
        encoding="utf-8",
    )
PY
UNICORN_BUILD="$WORK/build/unicorn-arm64"
UNICORN_ARCHIVE="$WORK/deps/arm64/lib/libunicorn_arm64.a"
if ! test -s "$UNICORN_ARCHIVE"; then
    export DARWIN_TRIPLE=arm64-apple-ios26.0
    export CROSS_CLANG="$UNIXNU_CROSS_CLANG"
    export CROSS_EXTRA_FLAGS="--ld-path=$LINUX_LLD20 -Wl,-platform_version,ios,26.0,26.0"
    cmake -S "$SOURCES/unicorn" -B "$UNICORN_BUILD" -G Ninja \
        -DCMAKE_SYSTEM_NAME=Darwin \
        -DCMAKE_OSX_ARCHITECTURES=arm64 \
        -DCMAKE_OSX_SYSROOT="$SDK" \
        -DCMAKE_C_COMPILER="$UNIXNU_CROSS_CLANG" \
        -DCMAKE_CXX_COMPILER="$UNIXNU_CROSS_CXX" \
        -DCMAKE_PROGRAM_PATH="$(dirname "$UNIXNU_CROSS_CLANG")" \
        -DCMAKE_AR="$LLVM_AR" -DCMAKE_RANLIB="$LLVM_RANLIB" \
        -DCMAKE_C_FLAGS="-target arm64-apple-ios26.0 -O2" \
        -DCMAKE_CXX_FLAGS="-target arm64-apple-ios26.0 -O2" \
        -DCMAKE_EXE_LINKER_FLAGS="--ld-path=$LINUX_LLD20 -Wl,-platform_version,ios,26.0,26.0" \
        -DCMAKE_SHARED_LINKER_FLAGS="--ld-path=$LINUX_LLD20 -Wl,-platform_version,ios,26.0,26.0" \
        -DCMAKE_MODULE_LINKER_FLAGS="--ld-path=$LINUX_LLD20 -Wl,-platform_version,ios,26.0,26.0" \
        -DUNICORN_ARCH=aarch64 \
        -DBUILD_SHARED_LIBS=OFF -DUNICORN_BUILD_TESTS=OFF -DUNICORN_INSTALL=OFF
    cmake --build "$UNICORN_BUILD" --target bundling_target --parallel "$JOBS"
    mkdir -p "$WORK/deps/arm64/lib"
    cp -f "$UNICORN_BUILD/libunicorn.a" "$UNICORN_ARCHIVE"
    rm -rf "$WORK/deps/arm64/include/unicorn"
    cp -R "$SOURCES/unicorn/include/unicorn" "$WORK/deps/arm64/include/"
fi

IOSSTORE_CPP="$SOURCES/iOSStore/app/src/main/cpp"
IOSSTORE_ARCHIVE="$WORK/deps/arm64/lib/libipa_nac_ios.a"
if ! test -s "$IOSSTORE_ARCHIVE"; then
    NAC_SOURCES=(
        assets/apfs.cpp assets/decmpfs.cpp assets/dyld_cache.cpp assets/dyld_export.cpp
        assets/lzbitmap.cpp assets/lzfse.cpp assets/sap_aea.cpp assets/sap_archive.cpp
        assets/sap_remote.cpp assets/sap_system_os.cpp
        core/bytes.cpp core/compress.cpp core/crypto.cpp core/crypto_aes.cpp
        core/crypto_p256.cpp core/crypto_rsa.cpp core/der.cpp core/error.cpp
        core/fmt.cpp core/fs.cpp core/http.cpp core/io.cpp core/json.cpp
        core/log.cpp core/operation.cpp core/strings.cpp core/timeutil.cpp
        core/url.cpp core/zip.cpp
        emu/unicorn_engine.cpp
        sap/arm64_compat.cpp sap/machfixups.cpp sap/machimage.cpp
        sap/sap_images.cpp sap/sap_machine.cpp sap/sap_prelinked.cpp
        sap/sap_shims.cpp sap/sap_util.cpp
    )
    mkdir -p "$WORK/deps/arm64/obj/ipa_nac" "$WORK/deps/arm64/lib" "$WORK/deps/arm64/include"
    objects=()
    for relative in "${NAC_SOURCES[@]}"; do
        object="$WORK/deps/arm64/obj/ipa_nac/${relative//\//_}"
        object=${object%.cpp}.o
        objects+=("$object")
        "$IOSSTORE_CXX" -target arm64-apple-ios26.0 -isysroot "$SDK" \
            -std=c++20 -O2 -I"$IOSSTORE_CPP" -isystem "$WORK/deps/arm64/include" \
            -c "$IOSSTORE_CPP/$relative" -o "$object"
    done
    rm -f "$IOSSTORE_ARCHIVE"
    "$LLVM_AR" rcs "$IOSSTORE_ARCHIVE" "${objects[@]}"
    "$LLVM_RANLIB" "$IOSSTORE_ARCHIVE"
fi

test -s "$MBED_ARCHIVE" && test -s "$APPLE_AUTH_ARCHIVE" &&
    test -s "$UNICORN_ARCHIVE" && test -s "$IOSSTORE_ARCHIVE" ||
    die "one or more static dependencies are missing"

TOOL_BUILD="$WORK/build/fairplay-tools"
mkdir -p "$TOOL_BUILD/objects"
USR="$REFERENCE/userland"

# Keep the pinned reference sources intact in the input checkout. The Ace 6
# copies only redirect the helper path and preserve native APFS clone behavior;
# HFSX could force copies in the reference NX789J tree, which this project does
# not need. Every substitution is exact-count checked so an upstream edit
# cannot silently change this adaptation.
ADAPTED="$TOOL_BUILD/adapted"
mkdir -p "$ADAPTED"
python3 - "$USR" "$ADAPTED" <<'PY'
from pathlib import Path
import re
import sys

source = Path(sys.argv[1])
output = Path(sys.argv[2])

anisette_original = (source / "redwood_anisetted.mm").read_text(encoding="utf-8")
anisette, count = re.subn(
    r'(#define RW_FPDEC_BIN_DEFAULT\s+)"[^"]+"',
    r'\1"/fairplay/bin/fairplay/redwood_fpdec"',
    anisette_original,
    count=1,
)
if count != 1 or "/redwood/bin/redwood_fpdec" in anisette:
    raise SystemExit("unexpected redwood_fpdec path in reference Anisette source")
(output / "redwood_anisetted.mm").write_text(anisette, encoding="utf-8")

installer = (source / "inject_fp26.c").read_text(encoding="utf-8")

old_staging = """static inline int
rw_fp_mi_map_staging_mode(int staging_mode)
{
\treturn staging_mode == 2 ? 1 : staging_mode;
}"""
new_staging = """/*
 * Ace 6 Data is native APFS. Preserve the caller's staging mode instead of the
 * reference NX789J HFSX copy fallback.
 */
__attribute__((used)) static const char rw_fp_ace6_native_apfs_marker[] =
    "ace6-native-apfs-preserve-clones";

static inline int
rw_fp_mi_map_staging_mode(int staging_mode)
{
\treturn staging_mode;
}"""
if installer.count(old_staging) != 1:
    raise SystemExit("unexpected reference staging-mode helper")
installer = installer.replace(old_staging, new_staging, 1)

old_copy = """\t(void)always_clone;
\tif (orig == NULL) {
\t\treturn NO;
\t}
\treturn orig(self, _cmd, src, dst, fail_if_missing, NO, ignore_errors, err);"""
new_copy = """\tif (orig == NULL) {
\t\treturn NO;
\t}
\t/* Native APFS keeps the caller's clone request. */
\treturn orig(self, _cmd, src, dst, fail_if_missing, always_clone, ignore_errors, err);"""
if installer.count(old_copy) != 1:
    raise SystemExit("unexpected reference MIFileManager copy hook")
installer = installer.replace(old_copy, new_copy, 1)

old_clone_install = """\tif (opt != Nil && __atomic_load_n(&g_mi_apfs_opt_hooked, __ATOMIC_ACQUIRE) == 0) {
\t\tMethod m = class_getInstanceMethod(opt, sel_registerName("performAPFSClone"));
\t\tif (m != NULL) {
\t\t\tint expect = 0;
\t\t\tif (__atomic_compare_exchange_n(&g_mi_apfs_opt_hooked, &expect, 1, false,
\t\t\t    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
\t\t\t\t(void)method_setImplementation(m, (IMP)rw_fp_hook_mi_perform_apfs_clone);
\t\t\t}
\t\t}
\t}"""
new_clone_install = """\t/*
\t * Ace 6 Data is native APFS. Leave the system hook untouched instead of
\t * installing the reference HFSX compatibility implementation that
\t * unconditionally answers NO.
\t */
\t(void)opt;"""
if installer.count(old_clone_install) != 1:
    raise SystemExit("unexpected reference performAPFSClone installation")
installer = installer.replace(old_clone_install, new_clone_install, 1)
(output / "inject_fp26_ace6.c").write_text(installer, encoding="utf-8")
PY

# Apple ld64 956 on the reference host builds arm64e PAC binaries but lacks
# TAPI support. LLD 23 can consume the SDK's .tbd files but emits arm64 when
# given arm64e. It therefore creates correctly named empty binary stubs, and
# Apple ld64 performs the final link; no host stub path enters a load command.
cat > "$TOOL_BUILD/stub.c" <<'EOF'
int redwood_link_stub_anchor(void) { return 0; }
EOF
make_stub() {
    local arch=$1 name=$2 install_name=$3
    local folder="$TOOL_BUILD/stubs/$arch"
    local object="$TOOL_BUILD/stub-$arch.o"
    local output="$folder/$name"
    mkdir -p "$folder"
    if ! test -f "$object"; then
        "$CLANG20" -target "$arch-apple-ios26.0" -isysroot "$SDK" \
            -c "$TOOL_BUILD/stub.c" -o "$object"
    fi
    "$LLD23" -arch "$arch" -platform_version ios 26.0 26.0 -dylib \
        -install_name "$install_name" -undefined dynamic_lookup \
        -o "$output" "$object"
    if test "$arch" = arm64e; then
        python3 - "$output" <<'PY'
from pathlib import Path
import struct
import sys

path = Path(sys.argv[1])
data = bytearray(path.read_bytes())
if data[:4] != b"\xcf\xfa\xed\xfe":
    raise SystemExit("stub is not a 64-bit little-endian Mach-O")
if struct.unpack_from("<I", data, 4)[0] != 0x0100000c:
    raise SystemExit("stub is not arm64")
struct.pack_into("<I", data, 8, 0x80000002)
path.write_bytes(data)
PY
    fi
}

make_system_stubs() {
    local arch=$1
    make_stub "$arch" libSystem.B.dylib /usr/lib/libSystem.B.dylib
    make_stub "$arch" libc++.1.dylib /usr/lib/libc++.1.dylib
    make_stub "$arch" libc++abi.dylib /usr/lib/libc++abi.dylib
    make_stub "$arch" libobjc.A.dylib /usr/lib/libobjc.A.dylib
    make_stub "$arch" libz.1.dylib /usr/lib/libz.1.dylib
    make_stub "$arch" libcompression.dylib /usr/lib/libcompression.dylib
    make_stub "$arch" libcommonCrypto.dylib \
        /usr/lib/system/libcommonCrypto.dylib
    make_stub "$arch" Foundation.framework \
        /System/Library/Frameworks/Foundation.framework/Foundation
    make_stub "$arch" CoreFoundation.framework \
        /System/Library/Frameworks/CoreFoundation.framework/CoreFoundation
    make_stub "$arch" Security.framework \
        /System/Library/Frameworks/Security.framework/Security
}

make_system_stubs arm64
make_system_stubs arm64e
STUBS64="$TOOL_BUILD/stubs/arm64"
STUBS64E="$TOOL_BUILD/stubs/arm64e"

"$CLANGXX20" -target arm64e-apple-ios26.0 -isysroot "$SDK" \
    -std=c++20 -Os -fobjc-arc -Wall -Wextra -Werror \
    -Wno-deprecated-anon-enum-enum-conversion \
    -I"$USR" -I"$APPLE_AUTH_PREFIX/include" -I"$WORK/deps/arm64e/aa_inc" \
    -I"$MBED_PREFIX/include" \
    -c "$ADAPTED/redwood_anisetted.mm" -o "$TOOL_BUILD/objects/redwood_anisetted.mm.o"
"$CLANGXX20" -target arm64e-apple-ios26.0 -isysroot "$SDK" \
    -std=c++20 -Os -fobjc-arc -Wall -Wextra -Werror \
    -I"$USR" -I"$MBED_PREFIX/include" \
    -c "$USR/redwood_fp_enroll.cpp" -o "$TOOL_BUILD/objects/redwood_fp_enroll.cpp.o"
"$APPLE_LD" -arch arm64e -platform_version ios 26.0 26.0 -undefined dynamic_lookup \
    -o "$OUTPUT/redwood_anisetted" \
    "$TOOL_BUILD/objects/redwood_anisetted.mm.o" \
    "$TOOL_BUILD/objects/redwood_fp_enroll.cpp.o" \
    "$APPLE_AUTH_ARCHIVE" "$MBED_ARCHIVE" \
    "$STUBS64E/libSystem.B.dylib" "$STUBS64E/libc++.1.dylib" \
    "$STUBS64E/libc++abi.dylib" "$STUBS64E/libobjc.A.dylib" \
    "$STUBS64E/Foundation.framework" "$STUBS64E/Security.framework"

"$CLANGXX20" -target arm64-apple-ios26.0 -isysroot "$SDK" \
    -std=c++20 -O2 -fobjc-arc -Wall -Wextra -Werror -Wno-deprecated-declarations \
    -I"$USR" -I"$IOSSTORE_CPP" -isystem "$WORK/deps/arm64/include" \
    -c "$USR/redwood_nacd.mm" -o "$TOOL_BUILD/objects/redwood_nacd.mm.o"
"$APPLE_LD" -arch arm64 -platform_version ios 26.0 26.0 -undefined dynamic_lookup \
    -o "$OUTPUT/redwood_nacd" "$TOOL_BUILD/objects/redwood_nacd.mm.o" \
    "$IOSSTORE_ARCHIVE" "$UNICORN_ARCHIVE" \
    "$STUBS64/libSystem.B.dylib" "$STUBS64/libc++.1.dylib" \
    "$STUBS64/libc++abi.dylib" "$STUBS64/libobjc.A.dylib" \
    "$STUBS64/libz.1.dylib" "$STUBS64/libcompression.dylib" \
    "$STUBS64/Foundation.framework" "$STUBS64/Security.framework"

"$CLANG20" -target arm64e-apple-ios26.0 -isysroot "$SDK" \
    -Os -fobjc-arc -fblocks -Wall -Wextra -Werror \
    -Wno-deprecated-declarations -Wno-unused-function \
    -I"$USR" -c "$USR/inject_store26.m" \
    -o "$TOOL_BUILD/objects/inject_store26.m.o"
"$APPLE_LD" -arch arm64e -platform_version ios 26.0 26.0 -dylib \
    -install_name /redwood/lib/libredwood26_store.dylib -undefined dynamic_lookup \
    -o "$OUTPUT/libredwood26_store.dylib" \
    "$TOOL_BUILD/objects/inject_store26.m.o" \
    "$STUBS64E/libSystem.B.dylib" "$STUBS64E/libobjc.A.dylib" \
    "$STUBS64E/Foundation.framework" "$STUBS64E/CoreFoundation.framework" \
    "$STUBS64E/Security.framework"

"$CLANG20" -target arm64e-apple-ios26.0 -isysroot "$SDK" \
    -Os -Wall -Wextra -Werror -I"$USR" \
    -c "$USR/redwood_fpdec.c" -o "$TOOL_BUILD/objects/redwood_fpdec.c.o"
"$APPLE_LD" -arch arm64e -platform_version ios 26.0 26.0 -undefined dynamic_lookup \
    -o "$OUTPUT/redwood_fpdec" \
    "$TOOL_BUILD/objects/redwood_fpdec.c.o" \
    "$STUBS64E/libSystem.B.dylib" "$STUBS64E/libcommonCrypto.dylib"

"$CLANG20" -target arm64e-apple-ios26.0 -isysroot "$SDK" \
    -Os -Wall -Wextra -Werror -Wno-unused-function -I"$USR" \
    -c "$ADAPTED/inject_fp26_ace6.c" \
    -o "$TOOL_BUILD/objects/inject_fp26_ace6.c.o"
"$APPLE_LD" -arch arm64e -platform_version ios 26.0 26.0 -dylib \
    -install_name /redwood/lib/libredwood26_fp.dylib -undefined dynamic_lookup \
    -o "$OUTPUT/libredwood26_fp.dylib" \
    "$TOOL_BUILD/objects/inject_fp26_ace6.c.o" \
    "$STUBS64E/libSystem.B.dylib" "$STUBS64E/libobjc.A.dylib"

for path in "$OUTPUT/redwood_anisetted" "$OUTPUT/redwood_nacd" \
            "$OUTPUT/libredwood26_store.dylib" "$OUTPUT/redwood_fpdec" \
            "$OUTPUT/libredwood26_fp.dylib"; do
    "$LDID" -S "$path"
    "$LDID" -h "$path" >/dev/null
done
chmod 0755 "$OUTPUT/redwood_anisetted" "$OUTPUT/redwood_nacd" \
    "$OUTPUT/libredwood26_store.dylib" "$OUTPUT/redwood_fpdec" \
    "$OUTPUT/libredwood26_fp.dylib"

python3 -B "$(dirname "$0")/fairplay_services.py" manifest "$OUTPUT" "$OUTPUT/suite.json"
printf 'FairPlay reference tools and suite.json written to %s\n' "$OUTPUT"
