#!/usr/bin/env bash
# Prerequisites only; no phone operations and no kernel/firmware downloads.
set -euo pipefail
command -v apt-get >/dev/null || { echo 'Expected Ubuntu/Debian with apt-get.' >&2; exit 1; }
task_sudo=()
if [ "$(id -u)" -ne 0 ]; then task_sudo=(sudo); fi
"${task_sudo[@]}" apt-get update
"${task_sudo[@]}" apt-get install -y build-essential git curl ca-certificates clang lld llvm \
  nasm gcc-aarch64-linux-gnu binutils-aarch64-linux-gnu device-tree-compiler \
  python3 python3-venv python3-pip uuid-dev libssl-dev zlib1g-dev liblzma-dev \
  bison flex libncurses-dev mtools unzip zip 7zip acpica-tools \
  autoconf automake gettext locales gnupg python3-git mono-devel cmake ninja-build \
  dotnet-sdk-8.0
echo 'Host prerequisites installed. UEFI submodules, vendor inputs and the XNU cross-toolchain still need preparation.'
