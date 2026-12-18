#!/bin/bash
# A root for the kernel in QEMU, made of nothing of Apple's: an APFS image (tools/apfs/mkapfs.py)
# with /dev, where the kernel mounts devfs, /etc/motd, and /sbin/launchd, tools/qemu-init/ built as a static ARM64
# program with clang and ld64.lld (kernel/host/llvm/place-kernel.py --program makes it one a kernel runs
# without dyld).
#
#   tools/qemu-root.sh OUT.img
#   tools/qemu-kernel.sh --ramdisk OUT.img --boot-args rd=md0 KERNEL
#
# XNU_CLANG_DIR: the directory of clang and ld64.lld (default: where clang is found).
# ROOT_ARCH and ROOT_IOS_VERSION select the probe's ABI and deployment target.
# ROOT_LD selects a cctools or Xcode linker for the arm64e PID 1 probe.
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
out=$(cd "$(dirname "${1:?usage: tools/qemu-root.sh OUT.img}")" && pwd -P)/$(basename "$1")   # (no GNU realpath on macOS)
L=${XNU_CLANG_DIR:-$(dirname "$(command -v clang)")}
arch=${ROOT_ARCH:-arm64}
version=${ROOT_IOS_VERSION:-16.5}
if [ "$arch" = arm64e ] && [ ! -x "${ROOT_LD:-}" ]; then
	echo "qemu-root: arm64e requires ROOT_LD to preserve the Mach-O CPU subtype" >&2
	exit 1
fi
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
# (the platform as the kernel's link gives it: 2, the phones')
sources=("$HERE"/tools/qemu-init/*.c)
if [ "$arch" = arm64e ]; then
	sources=("$HERE/tools/ram-init.c")
fi
objects=()
for c in "${sources[@]}"; do
	"$L/clang" -target "$arch-apple-ios$version" -O2 -ffreestanding -fno-builtin \
		-fno-stack-protector -Wall -Wextra -c "$c" -o "$W/$(basename "$c" .c).o"
	objects+=("$W/$(basename "$c" .c).o")
done
mkdir -p "$W/root/sbin" "$W/root/dev" "$W/root/etc" "$W/root/mnt" "$W/root/tmp"
if [ "$arch" = arm64e ]; then
	"$ROOT_LD" -static -arch arm64e -platform_version ios "$version" "$version" -e _start \
		-no_adhoc_codesign -no_fixup_chains -o "$W/root/sbin/launchd" "${objects[@]}"
else
	[ -x "$L/ld64.lld" ] || { echo "qemu-root: no ld64.lld in $L (XNU_CLANG_DIR=DIR)" >&2; exit 1; }
	"$L/ld64.lld" -arch "$arch" -platform_version 2 "$version" "$version" -e _start -no_adhoc_codesign -no_fixup_chains \
		-o "$W/init.lld" "${objects[@]}"
	python3 "$HERE/kernel/host/llvm/place-kernel.py" --program "$W/init.lld" "$W/root/sbin/launchd" > /dev/null
fi
printf '%s\n' "This root was made by tools/qemu-root.sh and contains a project-owned /sbin/launchd and /dev." > "$W/root/etc/motd"
chmod 755 "$W/root/sbin/launchd"
python3 "$HERE/tools/apfs/mkapfs.py" -o "$out" Root="$W/root" | tail -1
