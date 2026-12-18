#!/usr/bin/env bash
# Build the pinned Ace 6 NativeAdreno Turnip driver for the iOS 26 arm64e runtime.
set -euo pipefail

if [[ $# != 2 ]]; then
    echo "Usage: $0 MESA_ARCHIVE BUILD_DIR" >&2
    exit 2
fi
gpu=$(cd "$(dirname "$0")" && pwd)
workspace=$(realpath "$gpu/../../../..")
archive=$(realpath "$1")
mkdir -p "$2"
out=$(realpath "$2")
sdk=${DARWIN_SDK:-/root/hakios26-sdk/iPhoneOS26.5.sdk}
clang_dir=${XNU_CLANG_DIR:-/opt/unixnu-linux/llvm/bin}
ld=${DARWIN_DYLIB_LD:-/root/hakios26-tools/darwin-tools-v2.4.0/linux/iphone/bin/ld}
abi=$workspace/references/UniXNU-Adreno830
meson=${MESON:-meson}

python3 - "$workspace" "$gpu" "$out" "$archive" "$abi" <<'PY'
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

workspace, gpu, out, archive, abi = map(Path, sys.argv[1:])
reference = workspace / "references/UniXNU-main"
pins = json.loads((gpu / "source-pins.json").read_text())
inputs = pins["turnip_ios26"]
upstream = json.loads((reference / "scripts/data/adreno-compiler-inputs.json").read_text())
if upstream["mesa"]["commit"] != inputs["mesa_revision"]:
    raise SystemExit("UniXNU patch list targets a different Mesa revision")
mesa = out / "mesa"

def digest(data):
    return hashlib.sha256(data).hexdigest()

with archive.open("rb") as stream:
    archive_hash = hashlib.file_digest(stream, "sha256").hexdigest()
if archive_hash != inputs["mesa_archive_sha256"]:
    raise SystemExit("Mesa archive differs from the pinned GitHub mirror archive")
abi_hash = digest((abi / "NativeAdrenoABI.h").read_bytes())
if abi_hash != pins["native_abi"]["sha256"]:
    raise SystemExit("NativeAdreno ABI header differs from the recorded input")

patches = []
for name in upstream["patches"]:
    contents = (reference / name).read_bytes()
    if name == "patches/mesa/turnip-frame-diagnostics.patch":
        chunks = re.split(rb"(?=^diff --git )", contents, flags=re.M)
        for index, chunk in enumerate(chunks):
            if b"\n--- /dev/null\n" in chunk and b"\nnew file mode " not in chunk:
                header, body = chunk.split(b"\n", 1)
                chunks[index] = header + b"\nnew file mode 100644\n" + body
        contents = b"".join(chunks)
    patches.append(contents)
patch_hashes = [digest(patch) for patch in patches]
if digest("".join(patch_hashes).encode()) != inputs["reference_patch_hashes_sha256"]:
    raise SystemExit("UniXNU reference patch content or order differs from the pinned set")

for port_name in ("turnip-native-v2-optional-features.patch", "turnip-ios26-direct-iokit.patch",
                  "turnip-ios26-desktop-sysmem.patch", "turnip-ios26-device-loss.patch",
                  "turnip-ios26-substream-allocation.patch", "turnip-ios26-draw-allocation.patch",
                  "turnip-ios26-memory-diagnostics.patch", "turnip-ios26-subpass-allocation.patch",
                  "turnip-ios26-clear-allocation.patch", "turnip-ios26-shader-allocation.patch",
                  "turnip-ios26-bind-allocation.patch"):
    port = (gpu / "patches" / port_name).read_bytes()
    if digest(port) != pins["port_patches"][port_name]:
        raise SystemExit(f"{port_name} differs from the recorded input")
    patches.append(port)
source_record = {
    "mesa_revision": inputs["mesa_revision"],
    "archive_sha256": archive_hash,
    "reference_patch_order": upstream["patches"],
    "patch_sha256": [digest(patch) for patch in patches],
    "native_abi_sha256": abi_hash,
    "target": "arm64e-apple-ios26.0",
}
record = json.dumps(source_record, indent=2) + "\n"
manifest = out / "source-inputs.json"
if mesa.exists():
    if not manifest.is_file() or manifest.read_text() != record:
        raise SystemExit("Use a fresh build directory for different or incomplete source inputs")
else:
    with tempfile.TemporaryDirectory(dir=out) as directory:
        staged = Path(directory)
        subprocess.run(["tar", "-xzf", str(archive), "--strip-components=1", "-C", str(staged)], check=True)
        if (staged / "VERSION").read_text().strip() != inputs["mesa_version"]:
            raise SystemExit("Unexpected Mesa version")
        for patch in patches:
            subprocess.run(["git", "apply", "-"], cwd=staged, input=patch, check=True)
        staged.rename(mesa)
    manifest.write_text(record)
PY

python3 - "$out" "$sdk" "$clang_dir" "$ld" <<'PY'
from pathlib import Path
import shutil
import sys

out, sdk, clang_dir, ld = sys.argv[1:]
target = ["-target", "arm64e-apple-ios26.0"]
flags = ["-isysroot", sdk, "-fstack-protector-strong"]
tools = {
    "c": [clang_dir + "/clang", *target],
    "cpp": [clang_dir + "/clang++", *target],
    "objc": [clang_dir + "/clang", *target],
    "ar": shutil.which("llvm-ar"),
    "strip": shutil.which("llvm-strip"),
    "pkg-config": "/usr/bin/false",
}
cross = "[binaries]\n" + "".join(f"{key} = {value!r}\n" for key, value in tools.items())
cross += """[host_machine]
system = 'darwin'
subsystem = 'ios'
cpu_family = 'aarch64'
cpu = 'arm64e'
endian = 'little'
[properties]
needs_exe_wrapper = true
[built-in options]
"""
for lang in ("c", "cpp", "objc"):
    link = [*flags, "--ld-path=" + ld, "-Wl,-adhoc_codesign"]
    cross += f"{lang}_args = {flags!r}\n{lang}_link_args = {link!r}\n"
path = Path(out) / "ios26.cross"
if path.exists() and path.read_text() != cross:
    raise SystemExit("Use a fresh build directory for a different toolchain")
path.write_text(cross)
PY

build_id=$(sha256sum "$out/source-inputs.json" | cut -c1-40)
if [[ ! -f $out/build/build.ninja ]]; then
    "$meson" setup "$out/build" "$out/mesa" --cross-file "$out/ios26.cross" --wrap-mode=nodownload \
        --prefix=/hakios --libdir=lib -Dgallium-drivers= -Dvulkan-drivers=freedreno \
        -Dfreedreno-kmds=darwin "-Dtu-darwin-abi-dir=$abi" -Dtu-darwin-abi-profile=base-v2 -Dplatforms=macos \
        -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dopengl=false -Dgles1=disabled \
        -Dgles2=disabled -Dllvm=disabled -Dshared-glapi=disabled -Dxmlconfig=disabled \
        -Dshader-cache=enabled -Dtools= -Dbuild-tests=false -Dvideo-codecs= -Dvulkan-layers= \
        -Dlibunwind=disabled -Dlmsensors=disabled -Dvalgrind=disabled -Dexpat=disabled \
        -Dzstd=disabled -Dbuildtype=release -Db_ndebug=true \
        "-Dtu-build-id=$build_id" -Dtu-builtin-source-id=ace6-23g90 -Dtu-builtin-pack-header=
fi
target=src/freedreno/vulkan/libvulkan_freedreno.dylib
ninja -C "$out/build" -j "${JOBS:-6}" "$target"
cp "$out/build/$target" "$out/libvulkan_freedreno.dylib"

flags=(-target arm64e-apple-ios26.0 -isysroot "$sdk" --ld-path="$ld" -Wl,-adhoc_codesign -O2)
"$clang_dir/clang++" "${flags[@]}" -std=c++17 -I"$out/mesa/include" \
    '-DACE6_TURNIP_LIBRARY="/hakios/lib/libvulkan_freedreno.dylib"' \
    '-DACE6_TURNIP_SERVICE="Ace6NativeVmDiagnosticService"' \
    "$gpu/turnip-enum-probe.cpp" -o "$out/turnip-enum-probe"
"$clang_dir/clang" "${flags[@]}" -framework CoreFoundation -framework IOSurface \
    "$gpu/../../../ios26-work/common-ace6/userland/userland/src/surf_test.c" \
    -o "$out/surf_test"
"$clang_dir/clang" "${flags[@]}" -fobjc-arc -framework Foundation -framework Metal \
    "$gpu/metal-abi-probe.m" -o "$out/metal-abi-probe"
