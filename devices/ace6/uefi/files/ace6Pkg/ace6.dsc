# SPDX-License-Identifier: MIT
# First-stage framebuffer diagnostics only. No BDS, storage, USB or variables.
[Defines]
  PLATFORM_NAME = ace6
  PLATFORM_GUID = 7A0E7E3D-5861-46C7-821A-E6F7868E00C3
  PLATFORM_VERSION = 0.1
  DSC_SPECIFICATION = 0x00010005
  OUTPUT_DIRECTORY = Build/ace6Pkg
  SUPPORTED_ARCHITECTURES = AARCH64
  BUILD_TARGETS = DEBUG
  SKUID_IDENTIFIER = DEFAULT
  FLASH_DEFINITION = ace6Pkg/ace6.fdf
  USE_CUSTOM_DISPLAY_DRIVER = 0
  USE_PHYSICAL_TIMER = 0

# Generated from the pinned upstream include, stopping before [Components].
!include ace6Pkg/Include/Silicium-stage1.dsc.inc

[PcdsFixedAtBuild]
  gArmTokenSpaceGuid.PcdSystemMemoryBase|0x80000000
  gArmPlatformTokenSpaceGuid.PcdCPUCoresStackBase|0xA760D000
  gArmPlatformTokenSpaceGuid.PcdCPUCorePrimaryStackSize|0x40000
  gArmPlatformTokenSpaceGuid.PcdCoreCount|8
  gArmPlatformTokenSpaceGuid.PcdClusterCount|2
  gArmTokenSpaceGuid.PcdGicDistributorBase|0x16000000
  gArmTokenSpaceGuid.PcdGicRedistributorsBase|0x16080000
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferWidth|1272
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferHeight|2800
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferColorDepth|32
  gEfiMdeModulePkgTokenSpaceGuid.PcdFirmwareVendor|L"HakiOS Ace 6 diagnostics"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemManufacturer|"OnePlus"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemModel|"Ace 6 diagnostics"

[LibraryClasses]
  MemoryMapLib|ace6Pkg/Library/MemoryMapLib/MemoryMapLib.inf
  PlatformSecLib|ace6Pkg/Library/PlatformSecLib/PlatformSecLib.inf

[Components]
  SiliciumPkg/Sec/Sec.inf {
    <LibraryClasses>
      NULL|MdeModulePkg/Library/LzmaCustomDecompressLib/LzmaCustomDecompressLib.inf
  }
  MdeModulePkg/Core/Dxe/DxeMain.inf
  MdeModulePkg/Universal/PCD/Dxe/Pcd.inf
  ArmPkg/Drivers/CpuDxe/CpuDxe.inf
  SiliciumPkg/Drivers/SimpleFbDxe/SimpleFbDxe.inf
  ace6Pkg/Diagnostic/Diagnostic.inf
