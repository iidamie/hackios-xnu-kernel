#!/usr/bin/env bash
set -euo pipefail
cd /root/ace6-turnip26/metal-dada
rust=/root/ace6-turnip26/rust-toolchain
export RUSTUP_HOME="$rust/rustup" CARGO_HOME="$rust/cargo"
export PATH="$CARGO_HOME/bin:/usr/local/bin:/usr/bin:/bin"
sdk=/root/hakios26-sdk/iPhoneOS26.5.sdk
clang=/opt/unixnu-linux/llvm/bin/clang
export IPHONEOS_DEPLOYMENT_TARGET=26.0 SDKROOT="$sdk" PAUTHTEST_SYSROOT="$sdk"
export CC_arm64e_apple_ios_pauth="$clang"
export CFLAGS_arm64e_apple_ios_pauth="-target arm64e-apple-ios26.0 -isysroot $sdk"
export RUSTFLAGS='-Zpointer-authentication=+calls,+return-addresses,+auth-traps,+intrinsics'
mkdir -p build
rustc -Zunstable-options --print target-spec-json --target arm64e-apple-ios >build/builtin-arm64e.json
python3 -c 'import json,sys; t=json.load(sys.stdin); t.update(abi="pauthtest", **{"llvm-abiname": "pauthtest"}); json.dump(t,sys.stdout,indent=2)' <build/builtin-arm64e.json >build/arm64e-apple-ios-pauth.json
target="$PWD/build/arm64e-apple-ios-pauth.json"
rustc --print cfg -Zunstable-options --target "$target" >build/target-config.txt
llvm-as-20 -o build/runtime_examples.air metal2vulkan/crates/metal2vulkan-validation/fixtures/public/examples/runtime_examples.ll
llvm-as-20 -o build/function_constant.air metal2vulkan/crates/metal2vulkan-validation/fixtures/public/kernel_function_constant_gate_fold.ll
export NMB_FIXTURE_AIR="$PWD/build/runtime_examples.air" NMB_FC_AIR="$PWD/build/function_constant.air"
export NMB_RUNTIME_ID=$( (git -C metal2vulkan rev-parse HEAD; git -C metal2vulkan add -N -- .; git -C metal2vulkan diff HEAD) | sha256sum | cut -c1-32)
cat >build/Cargo.toml <<'EOF'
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
export CARGO_HTTP_TIMEOUT=20 CARGO_NET_RETRY=2
cargo build --release --manifest-path build/Cargo.toml --target "$target" -Zjson-target-spec -Zbuild-std=std,panic_unwind --target-dir build/target 2>&1 | tee build/bridge.log