#!/usr/bin/env bash
# PLQ110 tools/k90auto/setup-mesa-arm64e.py and mk-mesa.sh, WSL cross build.
set -euo pipefail
export LC_ALL=C PYTHONHASHSEED=0
base=$(cd "$(dirname "$0")/../../../../.." && pwd)
ref=$base/references/k90-board
work=${DIRECT_BUILD:-/root/ace6-direct26/k90}
here=$(cd "$(dirname "$0")" && pwd)
export PATH="${AIR_VENV:-/root/ace6-turnip26-venv/bin}:$PATH"
mkdir -p "$work"
cd "$work"
version=26.2.5
pkg=mesa-$version
sha=794b3d1729075dae7ebd47c7283b7ca0cdb5dec668f7f11cc0a5d82f6138a0a5
src=$base/references/k90-userland/tools/mesa
[[ -f $pkg.tar.xz ]] || curl -fSL --retry 3 -o "$pkg.tar.xz" "https://archive.mesa3d.org/$pkg.tar.xz"
echo "$sha  $pkg.tar.xz" | sha256sum -c
patches=("$src"/*.patch "$src"/rebase-26/*.patch "$here/k90-g45-ir3-uclz.patch")
hash=$(cat "${patches[@]}" | sha256sum | cut -d' ' -f1)
if [[ ! -e $pkg ]]; then
    tar xJf "$pkg.tar.xz"
    for p in "${patches[@]}"; do
        patch -s --fuzz=0 --batch --no-backup-if-mismatch -d "$pkg" -p1 < "$p"
    done
    echo "$hash" > "$pkg/.annibale-patches"
fi
[[ $(cat "$pkg/.annibale-patches") == "$hash" ]]
cp -r "$base/references/k90-air-reflection/tools/mesa/air"/. "$pkg/src/compiler/air/"
# G44 adds this file outside the pinned AIR tree. Recreate it on incremental builds.
rm -f "$pkg/src/compiler/air/air_metal_texture_shape.inc"
patch --batch --fuzz=0 -d "$pkg/src/compiler/air" -p1 < "$here/k90-g44-texture-shape.patch"
patch --batch --fuzz=0 -d "$pkg/src/compiler/air" -p1 < "$here/k90-g46-texture.patch"
patch --batch --fuzz=0 -d "$pkg/src/compiler/air" -p1 < "$here/astc-hdr.patch"
patch --batch --fuzz=0 -d "$pkg/src/compiler/air" -p1 < "$here/air-texture-transfer.patch"
patch --batch --fuzz=0 -d "$pkg/src/compiler/air" -p1 < "$here/air-legacy-store.patch"
cp -r "$src/annibale-drm"/. "$pkg/src/annibale-drm/"
sed -i 's|/annibale/lib/libannibaleair|/hakios/lib/libannibaleair|g' "$pkg/src/gallium/drivers/freedreno/meson.build"
python3 - "$ref" "${AIR_CROSS:-$here/ios26.cross}" <<'PY'
from pathlib import Path
import runpy,sys,subprocess
ref=Path(sys.argv[1]);cross=Path(sys.argv[2]).read_text()
opts=runpy.run_path(str(ref/'tools/k90auto/setup-mesa-arm64e.py'))['OPTIONS']
assert '-Dvulkan-drivers=' in opts
Path('direct.cross').write_text(cross.replace("'arm64e-apple-ios26.0']\nobjc", "'arm64e-apple-ios26.0', '-fuse-cxa-atexit']\nobjc"))
if not Path('build/build.ninja').exists():
    subprocess.run(['meson','setup','build','mesa-26.2.5','--cross-file','direct.cross',*opts],check=True)
PY
ninja -j "${JOBS:-6}" -C build src/gallium/drivers/freedreno/libannibaleair.dylib
mkdir -p lib
cp build/src/gallium/drivers/freedreno/libannibaleair.dylib lib/
