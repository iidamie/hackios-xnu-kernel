#!/usr/bin/env bash
set -euo pipefail
out=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$out/.." && pwd)
port=$root/common
device_info=${ACE6_DEVICE_INFO:-$root/../device-info}
mu=${MU_ACE6:-/root/hakios26-ace6-mu}
loader_out=loader-ace6
stage_args=()
if [[ ${ACE6_RAM_PROFILE:-standard} == expanded ]]; then
  loader_out=loader-ace6-expanded
  stage_args+=(--expanded)
  export LOADER_CFLAGS="${LOADER_CFLAGS:-} -DACE6_RAMBOOT_EXPANDED=1"
elif [[ ${ACE6_RAM_PROFILE:-standard} != standard ]]; then
  echo 'ACE6_RAM_PROFILE must be standard or expanded' >&2
  exit 1
fi
if [[ ${ACE6_LARGE_KERNEL_VA:-0} == 1 ]]; then
  loader_out+=-kva42
  export LOADER_CFLAGS="${LOADER_CFLAGS:-} -DACE6_LARGE_KERNEL_VA=1"
elif [[ ${ACE6_LARGE_KERNEL_VA:-0} != 0 ]]; then
  echo 'ACE6_LARGE_KERNEL_VA must be 0 or 1' >&2
  exit 1
fi
cd "$out"
mkdir -p "$loader_out"
env LOADER_OUT="$loader_out" LOADER_BUILD_CONFIG=build.config.loader.ace6 LOADER_CC=clang-20 \
  LOADER_LINK=/usr/lib/llvm-20/bin/lld-link bash "$port/arch/arm64/boot/build.sh"
python3 "$port/arch/arm64/boot/dts/ace6/stage-ram-firmware.py" --workspace "$root" --device-info "$device_info" --mu "$mu" \
  --loader "$out/$loader_out/loader.efi" "${stage_args[@]}"
export WORKSPACE=$mu EDK_TOOLS_PATH=$mu/Mu_Basecore/BaseTools CLANG_BIN=/usr/lib/llvm-18/bin/ PYTHON_COMMAND=python3 CONF_PATH=$mu/Conf
export PACKAGES_PATH=$mu:$mu/Platforms/OnePlus:$mu/Mu_Basecore:$mu/Common/Mu:$mu/Common/Mu_OEM_Sample:$mu/Silicon/Qualcomm:$mu/Silicon/Silicium
export PATH=$EDK_TOOLS_PATH/BinWrappers/PosixLike:$EDK_TOOLS_PATH/Source/C/bin:$PATH
mkdir -p "$CONF_PATH"
for file in build_rule target tools_def; do
  cp "$EDK_TOOLS_PATH/Conf/$file.template" "$CONF_PATH/$file.txt"
done
cd "$mu"
build -p Platforms/OnePlus/ace6UsbPkg/ace6.dsc -a AARCH64 -b DEBUG -t CLANGPDB -n 4 \
  -D FD_BASE=0xa7000000 -D FD_SIZE=0x400000 -D FD_BLOCKS=1024 -D DEVICE_MODEL=0 \
  -D ENABLE_SECUREBOOT=0 -D MEMORY_PROTECTION=TRUE -D SHIP_MODE=FALSE \
  -D BUILDID_STRING=ace6-23g90-ramboot 2>&1 | tee "$out/firmware-build.log"
