#!/usr/bin/env bash
# Build an Ace 6 desktop System and the corresponding RAM boot volumes.
set -euo pipefail

repo=$(cd "$(dirname "$0")/../.." && pwd)
port=$repo/common
mkdir -p "${1:?usage: build-23g90-resident.sh OUTPUT_DIR}"
out=$(realpath "$1")
ios=${IOS:-/root/hakios26-23g90}
sdk=${DARWIN_SDK:-/root/hakios26-sdk/iPhoneOS26.5.sdk}
clang=${XNU_CLANG_DIR:-/opt/unixnu-linux/llvm/bin}/clang
ld=${ROOT_LD:-/opt/unixnu-linux/CommandLineTools/usr/bin/ld}
dylib_ld=${DARWIN_DYLIB_LD:-/root/hakios26-tools/darwin-tools-v2.4.0/linux/iphone/bin/ld}
if [[ ${ACE6_LARGE_KERNEL_VA:-0} != 0 ]]; then
    echo 'Ace 6 desktop boot requires the 38-bit kernel with L1 bootstrap tables' >&2
    exit 1
fi
xnu=${XNU_SRC:-/root/hakios26-ace6-xnu}
kernel=${RAMBOOT_KERNEL:-$xnu/BUILD/obj/DEVELOPMENT_ARM64_BCM2837/mach.development.bcm2837}
buttons=${ACE6_BUTTONS:-1}
audio_route=${ACE6_AUDIO_ROUTE:-1}
for setting in "$buttons" "$audio_route"; do
    if [[ $setting != 0 && $setting != 1 ]]; then
        echo 'ACE6_BUTTONS and ACE6_AUDIO_ROUTE must be 0 or 1' >&2
        exit 1
    fi
done
memory_args=
case ${ACE6_RAM_PROFILE:-standard} in
    standard) ;;
    expanded)
        # The resident root occupies static VA. Reserve 3 GiB of compressor
        # buffers (196608 logical 16 KiB pages) and allow 4:1 compression.
        memory_args=' vm_compression_limit=196608 kern.compressor_pool_multiplier=4'
        ;;
    *) echo 'ACE6_RAM_PROFILE must be standard or expanded' >&2; exit 1 ;;
esac
ca_args=
if [[ -n ${CA_EXTRA_ENV:-} ]]; then
    read -r -a ca_settings <<< "$CA_EXTRA_ENV"
    for setting in "${ca_settings[@]}"; do
        if [[ ! $setting =~ ^CA_[A-Z0-9_]+=[^[:space:]]+$ ]]; then
            echo "Invalid CoreAnimation setting: $setting" >&2
            exit 1
        fi
        ca_args+=" caenv=$setting"
    done
fi
test -s "$kernel"
export APFS_WORKERS=${APFS_WORKERS:-4}
export RAM_ROOT_LIMIT=0x138000000
storage=${ACE6_STORAGE:-ram}
case "$storage" in
    ram) image_options=(--prune) ;;
    ufs-ro)
        # Pack the original resource trees and keep common's native boot layout.
        export ACE6_DIRECT_METAL=1
        export ACE6_FULL_UFS=1
        image_options=(--metal)
        ;;
    *) echo 'ACE6_STORAGE must be ram or ufs-ro' >&2; exit 1 ;;
esac
for artifact in system-23g90.apfs boot-23g90.apfs auxiliary.apfs identity.bin ace6-23g90.xnup SHA256SUMS; do
    if [[ -e $out/$artifact ]]; then
        echo "Output already exists: $out/$artifact" >&2
        exit 1
    fi
done
test -f "$ios/cryptex/exclave/.done"
tmp=$(mktemp -d "$(dirname "$ios")/ace6-userland.XXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
export APFS_SPOOL_DIR=${APFS_SPOOL_DIR:-$tmp}
small=$tmp/auxiliary
mkdir -p "$small"/{bin,etc,lib,sbin,share,var}

flags=(-target arm64e-apple-ios26.5 -isysroot "$sdk" -Os -ffreestanding -fno-builtin -fno-stack-protector
       -I"$port/lib/libmini")
"$clang" "${flags[@]}" -c "$port/lib/libmini/mini.c" -o "$tmp/mini.o"
"$clang" "${flags[@]}" -c "$port/lib/libmini/start.S" -o "$tmp/start.o"
for name in init stage0 child; do
    "$clang" "${flags[@]}" -c "$port/init/$name.c" -o "$tmp/$name.o"
    "$ld" -static -arch arm64e -platform_version ios 26.5 26.5 -e _start \
        -adhoc_codesign -no_fixup_chains -pagezero_size 0x100000000 -o "$tmp/$name" \
        "$tmp/$name.o" "$tmp/mini.o" "$tmp/start.o"
done
cp "$tmp/init" "$small/sbin/"
cp "$tmp/child" "$small/bin/"
cp "$port/userland/userland/rc.launchd" "$small/etc/rc"
cp "$ios/var.skel" "$small/etc/var.skel"

dylib_flags=(-target arm64e-apple-ios26.5 -isysroot "$sdk" -Os -fblocks -dynamiclib
             -fuse-ld="$dylib_ld" -Wl,-adhoc_codesign -framework CoreFoundation -lobjc)
"$clang" "${dylib_flags[@]}" -install_name /hakios/lib/libhakios-backlight.dylib \
    "$port/components/brightness/inject_backlight.c" -o "$small/lib/libhakios-backlight.dylib"
"$clang" "${dylib_flags[@]}" -install_name /hakios/lib/libhakios-poster.dylib \
    "$port/components/wallpaper/inject_poster.c" -o "$small/lib/libhakios-poster.dylib"
"$clang" "${dylib_flags[@]}" -framework IOKit -framework IOSurface \
    -install_name /hakios/lib/libhakios26.dylib \
    -Wl,-U,_IOMobileFramebufferSwapBegin -Wl,-U,_IOMobileFramebufferSwapEnd \
    -Wl,-U,_IOMobileFramebufferSwapSetLayer -Wl,-U,_IOMobileFramebufferSwapSetEventWait \
    -Wl,-U,_IOMobileFramebufferSwapSetEventSignal \
    "$port/userland/userland/src/inject26.c" -o "$small/lib/libhakios26.dylib"
"$clang" "${dylib_flags[@]}" -Wno-four-char-constants -DANNIBALE_AVC \
    -iquote "$repo/xnu26/files/bsd/sys" -framework Foundation -framework CoreMedia -framework CoreVideo -framework VideoToolbox -framework IOSurface \
    -install_name /hakios/lib/libhakios-vt.dylib \
    "$port/userland/userland/src/videotoolbox_iris.c" \
    "$port/userland/userland/src/videotoolbox_avc.mm" -o "$small/lib/libhakios-vt.dylib"
printf '%s\n' '/hakios/lib/libhakios-backlight.dylib SpringBoard' \
    '/hakios/lib/libhakios-poster.dylib PosterBoard' \
    '/hakios/lib/libhakios26.dylib backboardd SpringBoard' \
    '/hakios/lib/libhakios-vt.dylib mediaserverd videocodecd com.apple.WebKit.GPU' > "$small/etc/inject.conf"

allowed_jobs=${ALLOW:-}
if [[ $audio_route == 1 ]]; then
    # Match common's Darwin HAL bundle and its audiomxd/Bluetooth dependencies.
    hal=$small/lib/HakiosAudio.driver
    mkdir -p "$hal"
    "$clang" -target arm64e-apple-ios26.5 -isysroot "$sdk" -Os \
        -fuse-ld="$dylib_ld" -bundle -Wl,-adhoc_codesign -framework CoreFoundation \
        -DHAKIOS_IOS27 -DHAKIOS_ACE6_ACTUATOR "$port/components/audio/audio_plugin.c" -o "$hal/HakiosAudio"
    cp "$port/components/audio/audio_plugin.plist" "$hal/Info.plist"
    allowed_jobs="audio bluetooth $allowed_jobs"
fi

tap_args=
if [[ -n ${TAP_SCRIPT:-} ]]; then
    cp -- "$TAP_SCRIPT" "$small/taps.txt"
    tap_args=' taps=1'
fi

python3 - "$small" "$ios" <<'PY'
from datetime import datetime
from pathlib import Path
import plistlib
import sys

small, ios = map(Path, sys.argv[1:])
version = ios / 'rootfs/System/Library/CoreServices/SystemVersion.plist'
build = plistlib.loads(version.read_bytes())['ProductBuildVersion']
if build != '23G90':
    raise SystemExit(f'Expected 23G90, got {build}')
(small / 'etc/motd').write_text(f'Darwin {build} on Ace 6\n')
(small / 'share/pattern.bin').write_bytes(bytes((i * 31 + (i >> 8)) & 0xff for i in range(300_000)))
seed = {
    'keybags/persona.kb': {'UsePersonaManifestVersion': 1, 'UsePersonaGenerationID': 1,
                           'UserPersonaDictionary': {}},
    'mobile/Library/Preferences/com.apple.migration.plist': {
        'LastSystemVersion': build, 'DMLastMigrationResults': {'success': True, 'buildVersion': build},
    },
    'mobile/Library/Preferences/com.apple.purplebuddy.plist': {
        'SetupDone': True, 'SetupFinishedAllSteps': True, 'SetupVersion': 99, 'ForceNoBuddy': True,
        'SetupState': 'SetupUsingAssistant', 'SetupLastExit': datetime(2026, 10, 1),
    },
}
skel = small / 'etc/var.skel'
dirs = {line.split('\t')[4] for line in skel.read_text().splitlines() if line.startswith('d\t')}
with skel.open('a') as manifest:
    for rel, value in seed.items():
        path = small / 'var' / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(plistlib.dumps(value, fmt=plistlib.FMT_BINARY))
        owner = 501 if rel.startswith('mobile/') else 0
        dst = Path('/private/var') / rel
        for directory in reversed(dst.parents):
            if directory.is_relative_to('/private/var') and directory != Path('/private/var') and str(directory) not in dirs:
                mode = '700' if rel.startswith('keybags/') else '755'
                manifest.write(f'd\t{mode}\t{owner}\t{owner}\t{directory}\n')
                dirs.add(str(directory))
        manifest.write(f'f\t600\t{owner}\t{owner}\t{dst}\t/var/{rel}\n')
PY

python3 "$repo/devices/ace6/seed-keyboard-ios26.py" "$small"
jobs=$tmp/jobs
mkdir "$jobs"
ALLOW="$allowed_jobs" OSLOG="${OSLOG:-}" \
    python3 "$port/userland/userland/mkjobs.py" --rest "$ios/rootfs" "$jobs" \
    com.apple.notifyd com.apple.cfprefsd.xpc.daemon com.apple.cfprefsd.xpc.daemon.system com.apple.logd \
    com.apple.syslogd com.apple.distnoted.xpc.daemon com.apple.diagnosticd com.apple.fseventsd \
    com.apple.containermanagerd com.apple.containermanagerd.system com.apple.runningboardd \
    com.apple.backboardd com.apple.mobile.usermanagerd com.apple.mobilegestalt.xpc com.apple.lsd \
    com.apple.powerd com.apple.analyticsd com.apple.logd_helper com.apple.iconservices.iconservicesagent \
    com.apple.pluginkit.pkd com.apple.SpringBoard

if [[ $audio_route == 1 ]]; then
    test -s "$jobs/com.apple.audiomxd.plist"
    test -s "$jobs/com.apple.bluetoothd.plist"
fi

# The RAM profile has no CoreBrightness EDR server. Avoid leaving clients blocked on its port.
python3 - "$jobs/com.apple.backboardd.plist" <<'PY'
from pathlib import Path
import plistlib
import sys

path = Path(sys.argv[1])
job = plistlib.loads(path.read_bytes())
job.get('MachServices', {}).pop('com.apple.libEDR.Notification', None)
path.write_bytes(plistlib.dumps(job, fmt=plistlib.FMT_BINARY))
PY
# The software compositor shares the CPU with these jobs, as on the community RAM port.
rm -f -- "$jobs/com.apple.ScreenTimeAgent.plist" "$jobs/com.apple.PerfPowerServices.plist"
# Match K90 and PLQ110: Apple's UWB power table is unavailable on this board.
rm -f -- "$jobs/com.apple.nearbyd.plist"

root=$out/system-23g90.apfs
if [[ $storage == ufs-ro ]]; then
    unset RAM_ROOT_LIMIT
fi
IOS=$ios WORK=$tmp/system-tree STAGE0=$tmp/stage0 LAUNCHDAEMONS=$jobs WALLPAPER=${WALLPAPER:-yellow} \
    python3 -u "$repo/devices/ace6/mkresident-ios26.py" --native-arm64e "${image_options[@]}" "$root"
if [[ $storage == ufs-ro ]]; then
    export RAM_ROOT_LIMIT=0x138000000
    if (( $(stat -c %s "$root") > 16 * 1024 * 1024 * 1024 )); then
        echo 'System exceeds the 16 GiB Ace 6 darwin partition' >&2
        exit 1
    fi
    root=$out/boot-23g90.apfs
    mkdir -p "$tmp/boot"/{sbin,hakios,dev,flash}
    cp "$tmp/stage0" "$tmp/boot/sbin/launchd"
    python3 "$port/tools/apfs/mkapfs.py" -o "$root" "Boot=$tmp/boot"
fi
python3 - "$root" "$RAM_ROOT_LIMIT" <<'PY'
from pathlib import Path
import os
import sys

image = Path(sys.argv[1])
padded = (image.stat().st_size + 16383) & ~16383
if padded > int(sys.argv[2], 0):
    raise SystemExit('Aligned APFS root does not fit the Ace 6 resident window')
os.truncate(image, padded)
PY
python3 "$port/tools/apfs/mkapfs.py" -z -o "$out/auxiliary.apfs" "Hakios=$small"
python3 "$port/arch/arm64/boot/mkidentity.py" --blob "$out/identity.bin" "$ios/DeviceTree.bin"
if [[ $storage == ufs-ro ]]; then
    (cd "$out" && sha256sum system-23g90.apfs boot-23g90.apfs auxiliary.apfs identity.bin > SHA256SUMS)
    echo 'Host images only. Use direct-metal/package.py --ufs-root with this base.'
    exit 0
fi
python3 "$port/arch/arm64/boot/mkpayload.py" -o "$out/ace6-23g90.xnup" \
    --rdres "$(printf '%x' "$(stat -c %s "$root")")" \
    --cmdline "rd=md0 cpus=8 ufs=0 buttons=$buttons touchscreen=1 gpu=0 launchd_unsecure_cache=1 loader_return_after=${RETURN_AFTER:-120}${tap_args} caenv=CA_DISABLE_BACKDROP_CACHE=1${memory_args}${ca_args}" \
    "kernel=$kernel" "ramdisk=$out/auxiliary.apfs" "identity=$out/identity.bin"
(cd "$out" && sha256sum system-23g90.apfs auxiliary.apfs identity.bin ace6-23g90.xnup > SHA256SUMS)
