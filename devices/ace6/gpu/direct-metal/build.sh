#!/usr/bin/env bash
# Compile and package an Ace 6 RAM boot without opening a device connection.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
board=$(realpath "$here/../..")
kernel=$(realpath "$board/../..")
userland=$kernel/../hackios-xnu-userland
resident=$kernel/ios26-work/ace6-23g90-resident
export DIRECT_BUILD=$(realpath -m "${DIRECT_BUILD:-/root/ace6-direct26/k90}")
export PYTHONDONTWRITEBYTECODE=1
base=${DIRECT_BASE:-$resident/desktop-expanded-direct-metal-system-02}
stage1=${DIRECT_STAGE1:-$resident/desktop-expanded-a830-keyboard-01}
out=${1:?usage: build.sh NEW_OUTPUT_DIR [package options]}
shift
[[ ! -e "$out" ]] || { echo "Refusing to overwrite $out" >&2; exit 1; }
kernel_args=()
if [[ ${ACE6_FULL_PERFORMANCE:-0} == 1 ]]; then
    kernel_args+=(--full-performance)
fi
if [[ ${ACE6_WIFI:-0} == 1 ]]; then
    bash "$kernel/tools/mk-ath12k-ace6.sh"
    kernel_args+=(--wifi-source "$kernel")
fi
mkdir -p "$DIRECT_BUILD"
bash "$userland/tools/build-air.sh" >"$DIRECT_BUILD/air.log" 2>&1 ||
    { tail -40 "$DIRECT_BUILD/air.log"; exit 1; }
bash "$userland/tools/build-metal.sh" >"$DIRECT_BUILD/metal.log" 2>&1 ||
    { tail -40 "$DIRECT_BUILD/metal.log"; exit 1; }
python3 "$here/build-kernel.py" "$DIRECT_BUILD/kernel" "${kernel_args[@]}"
if [[ ! -d "$base" ]]; then
    ACE6_RAM_PROFILE=expanded ACE6_DIRECT_METAL=1 RETURN_AFTER=180 \
        RAMBOOT_KERNEL="$DIRECT_BUILD/kernel/mach.development.bcm2837" \
        bash "$board/build-23g90-resident.sh" "$base"
fi
python3 "$here/package.py" "$out" --base "$base" --stage1 "$stage1" --build "$DIRECT_BUILD" \
    --original "${IOS:-/root/hakios26-23g90}/rootfs" "$@"
(cd "$out" && sha256sum -c SHA256SUMS)
