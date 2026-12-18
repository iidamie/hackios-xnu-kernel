#!/usr/bin/env bash
# WSL only. This entry point does not invoke any USB or device tools.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
board=$(realpath "$here/../..")
resident=$(realpath "$board/../../ios26-work/ace6-23g90-resident")
export DIRECT_BUILD=${DIRECT_BUILD:-/root/ace6-direct26/k90}
export PYTHONDONTWRITEBYTECODE=1
base=${DIRECT_BASE:-$resident/desktop-expanded-direct-metal-system-02}
out=${1:?build.sh NEW_OUTPUT_DIR}
[[ ! -e "$out" ]] || { echo "Refusing to overwrite $out" >&2; exit 1; }
python3 "$here/sources.py"
mkdir -p "$DIRECT_BUILD"
bash "$here/build-air.sh" >"$DIRECT_BUILD/air.log" 2>&1 || { tail -40 "$DIRECT_BUILD/air.log"; exit 1; }
bash "$here/build-metal.sh" >"$DIRECT_BUILD/metal.log" 2>&1 || { tail -40 "$DIRECT_BUILD/metal.log"; exit 1; }
python3 "$here/build-kernel.py" "$DIRECT_BUILD/kernel"
if [[ ! -e "$base" ]]; then
    ACE6_RAM_PROFILE=expanded ACE6_DIRECT_METAL=1 RETURN_AFTER=180 \
    RAMBOOT_KERNEL="$DIRECT_BUILD/kernel/mach.development.bcm2837" \
        bash "$board/build-23g90-resident.sh" "$base"
fi
stage1=${DIRECT_STAGE1:-$resident/desktop-expanded-a830-keyboard-01}
python3 "$here/package.py" "$out" --base "$base" --stage1 "$stage1" --build "$DIRECT_BUILD" --original "${IOS:-/root/hakios26-23g90}/rootfs"
(cd "$out" && sha256sum -c SHA256SUMS)
