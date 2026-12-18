#!/usr/bin/env bash
# K90 package.py build flags, targeting the Ace 6 RAM mount and iPhoneOS SDK.
set -euo pipefail
base=$(cd "$(dirname "$0")/../../../../.." && pwd)
work=${DIRECT_BUILD:-/root/ace6-direct26/k90}
cc=${CC_IOS:-/opt/unixnu-linux/llvm/bin/clang}
sdk=${DARWIN_SDK:-/root/hakios26-sdk/iPhoneOS26.5.sdk}
ld=${DARWIN_DYLIB_LD:-/root/hakios26-tools/darwin-tools-v2.4.0/linux/iphone/bin/ld}
src=$work/metal-src
out=$work/lib
mkdir -p "$src" "$out/AnnibaleMetal.bundle"
user=$base/references/k90-userland/userland/src
cp "$base"/references/k90-metal-reflection/tools/userland-driver/*.{inc,m,h} "$src/"
cp "$user"/inject/sb_metal* "$src/"
cp "$user/gfx/metal_plugin.plist" "$out/AnnibaleMetal.bundle/Info.plist"
cd "$src"
patch --batch --fuzz=0 -p1 < "$base/hakios/devices/ace6/gpu/direct-metal/k90-g46-attachment.patch"
patch --batch --fuzz=0 -p1 < "$base/hakios/devices/ace6/gpu/direct-metal/metal-resource-compat.patch"
patch --batch --fuzz=0 -p1 < "$base/hakios/devices/ace6/gpu/direct-metal/metal-texture-transfer.patch"
patch --batch --fuzz=0 -p1 < "$base/hakios/devices/ace6/gpu/direct-metal/metal-gl-viewport.patch"
patch --batch --fuzz=0 -p1 < "$base/hakios/devices/ace6/gpu/direct-metal/metal-encoder-bindings.patch"
patch --batch --fuzz=0 -p1 < "$base/hakios/devices/ace6/gpu/direct-metal/metal-buffer-completion.patch"
if [[ ${ACE6_PRIVATE_AIR_CACHE:-0} == 1 ]]; then
    patch --batch --fuzz=0 -p1 < "$base/hakios/devices/ace6/gpu/direct-metal/stitched-air-cache.patch"
fi
if [[ ${ACE6_PRIVATE_PIPELINE_CACHE:-0} == 1 ]]; then
    patch --batch --fuzz=0 -p1 < "$base/hakios/devices/ace6/gpu/direct-metal/private-pipeline-cache.patch"
fi
if [[ ${ACE6_PIPELINE_REPLAY_LOG:-0} == 1 ]]; then
    [[ ${ACE6_PRIVATE_PIPELINE_CACHE:-0} == 1 ]]
    patch --batch --fuzz=0 -p1 < "$base/hakios/devices/ace6/gpu/direct-metal/pipeline-replay-log.patch"
fi
sed -i 's|/annibale/lib/|/hakios/lib/|g' *.m *.inc
# The RAM launch jobs already load libhakios26. Never load a second SB baseline.
sed -i 's|"/hakios/lib/libannibale-sb26.dylib"|NULL|' sb_metal_registration_sequence.inc
sed -i 's/getenv("ANNIBALE_SB_METAL")/(getenv("ANNIBALE_SB_METAL") ?: "1")/' sb_metal_experiment.m
# SDK 26.5 exposes two colorAttachments accessors with different results.
sed -i '/MTLRenderPipelineColorAttachmentDescriptor [*]att = descriptor != nil ?/{n;s/descriptor colorAttachments/(MTLRenderPipelineDescriptor *)descriptor colorAttachments/;}' annibalemetal_buffer_pipeline.inc
# Use a single value for the power-of-two log throttle, even on concurrent queues.
sed -i 's/static unsigned long rw_times_;/static unsigned long rw_count_; unsigned long rw_times_ = __atomic_add_fetch(\&rw_count_, 1, __ATOMIC_RELAXED);/;s/++rw_times_/rw_times_/' annibalemetal.m
flags=(-target arm64e-apple-ios26.0 -isysroot "$sdk" -fuse-ld="$ld" -fno-objc-arc -fblocks -Werror=unsequenced -Wl,-adhoc_codesign -framework Foundation -framework IOKit -framework Metal -lobjc)
metal=(-O1 annibalemetal.m annibaledrawable.m)
"$cc" "${flags[@]}" "${metal[@]}" -dynamiclib -install_name /hakios/lib/libannibalemetal.dylib -o "$out/libannibalemetal.dylib"
"$cc" "${flags[@]}" "${metal[@]}" -bundle -o "$out/AnnibaleMetal.bundle/AnnibaleMetal"
"$cc" "${flags[@]}" -Os -framework UIKit sb_metal_experiment.m -dynamiclib -install_name /hakios/lib/libannibale-sbmetal-experiment.dylib -o "$out/libannibale-sbmetal-experiment.dylib"
file "$out"/*.dylib "$out/AnnibaleMetal.bundle/AnnibaleMetal"
