#!/usr/bin/env bash
set -euo pipefail

work=$(cd "$(dirname "$0")" && pwd)
port=$(realpath "$work/../common")
export BUILD_CONFIG=build.config.ace6
python3 "$work/../devices/ace6/usb/GenerateRuntime26.py" \
    "$port/drivers/board/ace6/usb_runtime_generated.inc"
export XNUDEPS=${XNUDEPS:-/root/hakios26-xnudeps}
export XNU_CLANG_DIR=${XNU_CLANG_DIR:-/opt/unixnu-linux/llvm/bin}
export DARWIN_SDK=${DARWIN_SDK:-/root/hakios26-sdk/iPhoneOS26.5.sdk}
export CCTOOLS=${CCTOOLS:-/opt/unixnu-linux/CommandLineTools/usr/bin}
export TOOLCHAIN=cctools
export JOBS=${JOBS:-8}
make_args=()
if [[ ${ACE6_LARGE_KERNEL_VA:-0} == 1 ]]; then
    # MakeInc.def only switches the link addresses automatically for macOS.
    # Keep objects compiled with a different VM_KERNEL_LINK_ADDRESS separate.
    export XNU_SRC=${XNU_SRC:-/root/hakios26-ace6-xnu-kva42}
    make_args+=(ARM64_LARGE_MEMORY=1 ARM64_PLKSEG_ADDR=0xfffffe0004004000 ARM64_LINK_ADDR=0xfffffe0007004000)
elif [[ ${ACE6_LARGE_KERNEL_VA:-0} != 0 ]]; then
    echo 'ACE6_LARGE_KERNEL_VA must be 0 or 1' >&2
    exit 1
fi
export XNU_SRC=${XNU_SRC:-/root/hakios26-ace6-xnu}

if [[ -n ${ACE6_GMU_FIRMWARE:-} ]]; then
    gmu_inc=$(mktemp)
    trap 'rm -f -- "$gmu_inc"' EXIT
    firmware_args=()
    if [[ -n ${ACE6_CP_FIRMWARE_DIR:-} ]]; then
        firmware_args+=(--cp-firmware-dir "$ACE6_CP_FIRMWARE_DIR")
    fi
    python3 "$work/../devices/ace6/gpu/GenerateGmuProbe26.py" \
        "$ACE6_GMU_FIRMWARE" "$gmu_inc" "${firmware_args[@]}"
    export ACE6_GMU_PROBE_INCLUDE=$gmu_inc
elif [[ -n ${ACE6_CP_FIRMWARE_DIR:-} ]]; then
    echo 'ACE6_CP_FIRMWARE_DIR requires ACE6_GMU_FIRMWARE' >&2
    exit 1
fi

"$XNU_CLANG_DIR/clang" -target arm64e-apple-ios26.5 -mkernel \
    -fptrauth-intrinsics -fptrauth-calls -fptrauth-returns -x c -fsyntax-only - <<'C'
#if !__has_feature(ptrauth_calls)
#error Ace 6 requires pointer authentication for indirect calls
#endif
void *__ptrauth(2, 1, 0) tagged_pointer;
C

cd "$port"
bash kernel/build.sh "-j$JOBS" "${make_args[@]}" "$@" 2>&1 | tee "$work/kernel-ace6-clang24.log"
