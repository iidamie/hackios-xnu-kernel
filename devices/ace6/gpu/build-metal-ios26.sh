#!/usr/bin/env bash
# Cross-build dada's Metal bridge and the Ace 6 offscreen probe on Linux.
set -euo pipefail

if [[ $# != 2 ]]; then
    echo "Usage: $0 BRIDGE_BUILD_DIR TURNIP_BUILD_DIR" >&2
    exit 2
fi
gpu=$(cd "$(dirname "$0")" && pwd)
workspace=$(realpath "$gpu/../../../..")
ref=$workspace/references/hakios-arm64e-dada
turnip=$(realpath "$2")
mkdir -p "$1"
cd "$1"
out=$PWD
sdk=${DARWIN_SDK:-/root/hakios26-sdk/iPhoneOS26.5.sdk}
clang_dir=${XNU_CLANG_DIR:-/opt/unixnu-linux/llvm/bin}
ld=${DARWIN_DYLIB_LD:-/root/hakios26-tools/darwin-tools-v2.4.0/linux/iphone/bin/ld}
llvm_as=${LLVM_AS:-llvm-as-20}
rust=${RUST_TOOLCHAIN:-nightly-2026-12-12}
translator=720ef1ce9ae2a2068999a8675717418b9416283e
frontend=c6d29caad6d880cc8204ebe3bc34d77479a3255d
dada=f1ae906fcc43ba8f763663257724ba938fb820ab
translator_patch_sha=57f3951140f8c42d6f1f3b7d26aaf3df808f601795f1b0a659c4b85f868a506e
heap_alignment_patch=$gpu/patches/metal2vulkan-ios26-heap-texture-alignment.patch
heap_alignment_patch_sha=$(sha256sum "$heap_alignment_patch" | cut -d ' ' -f1)
heap_alignment_reference=https://github.com/UniXNU/AdrenoMetal.git
heap_alignment_reference_revision=da7aedd827dfdb581eac041615c45cc1cd5e71db
heap_alignment_reference_patch=$workspace/references/UniXNU-AdrenoMetal/bridge/patches/0017-heap-texture-size-a-multiple-of-its-alignment.patch
heap_alignment_reference_patch_sha=b43d77d312fb9326323110872a6dcbe4c5b83ba7d3a2787c3133893c1e974038
frontend_patch_sha=deb9d4adb94bb3dc565db290303b82bcaf1de3f63540ea5aff52ddb6f6cbd65d
handoff_patch=$gpu/patches/metal-ios26-frame-handoff.patch
handoff_patch_sha=$(sha256sum "$handoff_patch" | cut -d ' ' -f1)
archive_patch=$gpu/patches/nativemetal-ios26-default-metallib-archive.patch
archive_patch_sha=$(sha256sum "$archive_patch" | cut -d ' ' -f1)
callback_patch=$gpu/patches/metal-ios26-command-buffer-callbacks.patch
callback_patch_sha=$(sha256sum "$callback_patch" | cut -d ' ' -f1)

if [[ $(git -C "$ref" rev-parse HEAD) != "$dada" ]]; then
    echo "Expected the recorded dada GPU reference revision $dada" >&2
    exit 1
fi
printf '%s  %s\n' "$heap_alignment_reference_patch_sha" "$heap_alignment_reference_patch" | sha256sum -c -

prepare_source() (
    local directory=$1 repository=$2 revision=$3 patch=$4
    local patch_hash=$5 overlay=${6:-} overlay_hash=${7:-} base_tree patched_tree current_tree scratch
    local dada_tree handoff_tree archive_tree
    printf '%s  %s\n' "$patch_hash" "$patch" | sha256sum -c -
    if [[ -n $overlay ]]; then
        printf '%s  %s\n' "$overlay_hash" "$overlay" | sha256sum -c -
    fi
    if [[ ! -e $directory/.git ]]; then
        git init -q "$directory"
    fi
    if ! git -C "$directory" rev-parse --verify HEAD >/dev/null 2>&1; then
        git -C "$directory" fetch --depth=1 "$repository" "$revision"
        git -C "$directory" switch --detach FETCH_HEAD
    fi
    cd "$directory"
    [[ $(git rev-parse HEAD) == "$revision" ]]
    scratch=$(mktemp -d)
    export GIT_INDEX_FILE=$scratch/index
    trap 'rm -f -- "$GIT_INDEX_FILE"; rmdir -- "$scratch"' EXIT
    git read-tree HEAD
    base_tree=$(git write-tree)
    git apply --cached "$patch"
    if [[ $1 == metal2vulkan ]]; then
        git apply --cached "$heap_alignment_patch"
    fi
    if [[ $1 == nativemetal ]]; then
        dada_tree=$(git write-tree)
        git apply --cached "$handoff_patch"
        handoff_tree=$(git write-tree)
        git apply --cached "$overlay"
        archive_tree=$(git write-tree)
        git apply --cached "$callback_patch"
    fi
    patched_tree=$(git write-tree)
    git add -A
    current_tree=$(git write-tree)
    if [[ $1 == metal2vulkan ]]; then
        if ! git apply --reverse --check "$patch" >/dev/null 2>&1; then
            git apply "$patch"
        fi
        if ! git apply --reverse --check "$heap_alignment_patch" >/dev/null 2>&1; then
            git apply "$heap_alignment_patch"
        fi
        git add -A
        current_tree=$(git write-tree)
    elif [[ $current_tree == "$base_tree" ]]; then
        git apply "$patch"
        git add -A
        current_tree=$(git write-tree)
    fi
    if [[ $1 == nativemetal && $current_tree != "$patched_tree" ]]; then
        # Upgrade an exact earlier stage only. Leave unrelated local edits intact.
        case "$current_tree" in
            "$dada_tree") git apply "$handoff_patch" "$overlay" "$callback_patch" ;;
            "$handoff_tree") git apply "$overlay" "$callback_patch" ;;
            "$archive_tree") git apply "$callback_patch" ;;
            *) echo 'Unrecognized AdrenoMetal source tree' >&2; exit 1 ;;
        esac
    fi
    git add -A
    [[ $(git write-tree) == "$patched_tree" ]]
    printf '%s\n' "$patched_tree" > "$out/build/$1.tree"
)

mkdir -p build
prepare_source metal2vulkan https://github.com/steelbrain/metal2vulkan.git "$translator" \
    "$ref/gpu2/patches/metal2vulkan-720ef1c-dada.patch" "$translator_patch_sha" \
    "$heap_alignment_patch" "$heap_alignment_patch_sha"
prepare_source nativemetal https://github.com/UniXNU/AdrenoMetal.git "$frontend" \
    "$ref/gpu2/patches/nativemetal-dada.patch" "$frontend_patch_sha" "$archive_patch" "$archive_patch_sha"

# Generate the current rustc schema and carry over dada's two PAC ABI fields.
target=$out/build/arm64e-apple-ios-pauth.json
rustc "+$rust" -Zunstable-options --print target-spec-json --target arm64e-apple-ios |
    python3 -c '
import json
import sys

target = json.load(sys.stdin)
reference = json.load(open(sys.argv[1]))
for key in ("abi", "llvm-abiname"):
    target[key] = reference[key]
json.dump(target, sys.stdout, indent=2)
' "$ref/gpu2/rust/arm64e-apple-ios-pauth.json" > "$target"

fixtures=metal2vulkan/crates/metal2vulkan-validation/fixtures/public
"$llvm_as" "$fixtures/examples/runtime_examples.ll" -o build/runtime_examples.air
"$llvm_as" "$fixtures/kernel_function_constant_gate_fold.ll" -o build/function_constant.air
export NMB_FIXTURE_AIR=$out/build/runtime_examples.air NMB_FC_AIR=$out/build/function_constant.air
export NMB_RUNTIME_ID=$( (printf '%s\n' "$translator"; cat build/metal2vulkan.tree) | sha256sum | cut -c1-32)
export IPHONEOS_DEPLOYMENT_TARGET=26.0 SDKROOT=$sdk PAUTHTEST_SYSROOT=$sdk
export CC_arm64e_apple_ios_pauth=$clang_dir/clang
export CFLAGS_arm64e_apple_ios_pauth="-target arm64e-apple-ios26.0 -isysroot $sdk"
export RUSTFLAGS='-Zpointer-authentication=+calls,+return-addresses,+auth-traps,+intrinsics'
cat > build/Cargo.toml <<'EOF'
[package]
name = "native-metal-bridge"
version = "0.1.0"
edition = "2024"
rust-version = "1.98"
[workspace]
[lib]
crate-type = ["staticlib"]
path = "../nativemetal/bridge/NativeMetalBridge.rs"
[dependencies]
metal2vulkan = { path = "../metal2vulkan/crates/metal2vulkan", features = ["ash"] }
metal2vulkan-runtime = { path = "../metal2vulkan/crates/metal2vulkan-runtime" }
libc = "0.2"
sha2 = "0.10"
[profile.release]
panic = "unwind"
debug = 1
EOF
cargo "+$rust" build --release --manifest-path build/Cargo.toml --target "$target" \
    -Zjson-target-spec -Zbuild-std=std,panic_unwind --target-dir build/target 2>&1 | tee build/bridge.log

compiler=$clang_dir/clang++
flags=(-target arm64e-apple-ios26.0 -isysroot "$sdk" -std=c++17 -fobjc-arc -O2 -I nativemetal)
link=(--ld-path="$ld" -Wl,-adhoc_codesign -Wl,-dead_strip -Wl,-S)
frameworks=(-framework Foundation -framework Metal -framework IOSurface -framework IOKit -framework CoreFoundation -lobjc)
bridge=build/target/arm64e-apple-ios-pauth/release/libnative_metal_bridge.a
"$compiler" "${flags[@]}" -I "$turnip/mesa/include" -Wno-deprecated-declarations \
    -c nativemetal/NativeBridgeMetalFrontend.mm -o build/NativeBridgeMetalFrontend.o
"$compiler" "${flags[@]}" -Wall -Wextra -Werror \
    -c "$gpu/metal-blit-probe.mm" -o build/metal-blit-probe.o
"$compiler" "${flags[@]}" -Wall -Wextra -Werror -Wno-deprecated-declarations \
    -DACE6_SYSTEM_METAL_PROBE=1 -c "$gpu/metal-blit-probe.mm" -o build/ace6-metal-system-probe.o
"$compiler" "${flags[@]}" "${link[@]}" build/ace6-metal-system-probe.o \
    "${frameworks[@]}" -o ace6-metal-system-probe
"$compiler" "${flags[@]}" -c "$gpu/NativeMetalDiscoveryPlugin.mm" -o build/NativeMetalDiscoveryPlugin.o
"$compiler" "${flags[@]}" "${link[@]}" build/metal-blit-probe.o build/NativeBridgeMetalFrontend.o \
    "$bridge" "${frameworks[@]}" -o metal-blit-probe
bundle=NativeAdrenoMetal.bundle
mkdir -p "$bundle"
"$compiler" "${flags[@]}" "${link[@]}" -bundle build/NativeMetalDiscoveryPlugin.o build/NativeBridgeMetalFrontend.o \
    "$bridge" "${frameworks[@]}" -o "$bundle/NativeAdrenoMetal"
python3 - "$bundle/Info.plist" <<'PY'
import plistlib
import sys

with open(sys.argv[1], "wb") as stream:
    plistlib.dump({
        "CFBundleExecutable": "NativeAdrenoMetal",
        "CFBundleIdentifier": "org.hakios.ace6.NativeAdrenoMetal",
        "CFBundlePackageType": "BNDL",
        "CFBundleVersion": "1",
        "MinimumOSVersion": "26.0",
        "NSPrincipalClass": "NativeAdrenoMetalDevice",
    }, stream)
PY
sha256sum "$bridge" metal-blit-probe ace6-metal-system-probe "$bundle/NativeAdrenoMetal" "$bundle/Info.plist" \
    build/Cargo.lock build/metal2vulkan.tree build/nativemetal.tree build/arm64e-apple-ios-pauth.json \
    > build/SHA256SUMS
python3 - "$dada" "$translator" "$translator_patch_sha" "$heap_alignment_patch_sha" \
    "$heap_alignment_reference" "$heap_alignment_reference_revision" "$heap_alignment_reference_patch_sha" \
    "$frontend" "$frontend_patch_sha" "$handoff_patch_sha" "$archive_patch_sha" "$callback_patch_sha" \
    "$(rustc "+$rust" --version)" "$("$compiler" --version)" "$(basename "$sdk")" <<'PY'
import json
import os
from pathlib import Path
import sys

dada, translator, translator_patch, heap_alignment_patch, heap_alignment_reference, heap_alignment_revision, heap_alignment_reference_patch, frontend, frontend_patch, handoff_patch, archive_patch, callback_patch, rustc, clang, sdk = sys.argv[1:]
target_path = Path("build/arm64e-apple-ios-pauth.json")
target = json.loads(target_path.read_text())
artifacts = {}
for line in Path("build/SHA256SUMS").read_text().splitlines():
    checksum, name = line.split("  ", 1)
    artifacts[name] = checksum
metadata = {
    "reference_dada_revision": dada,
    "metal2vulkan": {
        "revision": translator,
        "patch_sha256": translator_patch,
        "heap_texture_alignment_patch_sha256": heap_alignment_patch,
        "heap_texture_alignment_reference": heap_alignment_reference,
        "heap_texture_alignment_reference_revision": heap_alignment_revision,
        "heap_texture_alignment_reference_patch_sha256": heap_alignment_reference_patch,
        "patched_tree": Path("build/metal2vulkan.tree").read_text().strip(),
    },
    "adrenometal": {
        "revision": frontend,
        "patch_sha256": frontend_patch,
        "desktop_handoff_patch_sha256": handoff_patch,
        "ios26_default_metallib_archive_patch_sha256": archive_patch,
        "command_buffer_callbacks_patch_sha256": callback_patch,
        "callback_revisions": ["e14b5d02e8155cc1e16d2bdd83f1619ba18fcbba", "545f65bf3395ad80407faffc13aec7bf98e458d9"],
        "patched_tree": Path("build/nativemetal.tree").read_text().strip(),
    },
    "rustc": rustc,
    "clang": clang.splitlines()[0],
    "sdk": sdk,
    "deployment_target": os.environ["IPHONEOS_DEPLOYMENT_TARGET"],
    "abi": {key: target[key] for key in ("abi", "llvm-abiname")},
    "rustflags": os.environ["RUSTFLAGS"],
    "artifacts_sha256": artifacts,
}
Path("build/metal-source-inputs.json").write_text(json.dumps(metadata, indent=2) + "\n")
PY
sha256sum build/metal-source-inputs.json >> build/SHA256SUMS
