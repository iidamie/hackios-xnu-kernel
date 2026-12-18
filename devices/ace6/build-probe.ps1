param([string]$LlvmBin = "$PSScriptRoot\..\..\..\toolchains\llvm-mingw-20261104-ucrt-x86_64\bin")
$ErrorActionPreference = 'Stop'
$taskClang = Join-Path $LlvmBin 'clang.exe'
$taskLink = Join-Path $LlvmBin 'lld-link.exe'
$taskLinkArgs = @()
if (!(Test-Path -LiteralPath $taskLink)) {
    $taskLink = Join-Path $LlvmBin 'ld.lld.exe'
    $taskLinkArgs = @('-flavor', 'link')
}
$taskOutput = Join-Path $PSScriptRoot 'build'
if (!(Test-Path -LiteralPath $taskClang) -or !(Test-Path -LiteralPath $taskLink)) {
    throw 'Set -LlvmBin to a Windows LLVM bin directory containing clang.exe and lld-link.exe.'
}
New-Item -ItemType Directory -Force -Path $taskOutput | Out-Null
& $taskClang --target=aarch64-unknown-windows -ffreestanding -fno-builtin -fno-stack-protector -fshort-wchar -mgeneral-regs-only -O1 -Wall -Wextra -Werror -c "$PSScriptRoot\uefi\probe.c" -o "$taskOutput\ace6-probe.obj"
if ($LASTEXITCODE -ne 0) { throw 'UEFI probe compilation failed' }
& $taskLink @taskLinkArgs /subsystem:efi_application /entry:efi_main /nodefaultlib /base:0 /dynamicbase "/out:$taskOutput\ace6-probe.efi" "$taskOutput\ace6-probe.obj"
if ($LASTEXITCODE -ne 0) { throw 'UEFI probe link failed' }
Get-FileHash -Algorithm SHA256 -LiteralPath "$taskOutput\ace6-probe.efi"
