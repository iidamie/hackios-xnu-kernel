/* SPDX-License-Identifier: MIT */
#ifndef ACE6_DEVICE_INFO_H
#define ACE6_DEVICE_INFO_H
#include "NativeAdrenoABI.h"
#include "A830Regs.h"
#include "generated/Ace6GpuInputs.h"
#include "NativeVmGeometry.h"
/* Board/catalog facts, not a report that the renderer or cached coherency is
 * qualified. VA exactly matches the mounted 8 MiB diagnostic client scope. */
static constexpr NativeAdrenoAbiDeviceInfo Ace6DiagnosticDeviceInfo(){
 NativeAdrenoAbiDeviceInfo info{};
 info.chip_id=ACE6_GPU_CHIP_ID;info.gmem_bytes=A830_GMEM_BYTES;
 info.gmem_base=A830_GMEM_BASE;info.uche_trap_base=A830_UCHE_TRAP_ADDR;
 info.va_start=0x800000;info.va_size=0x800000;info.highest_bank_bit=16;
 info.ubwc_swizzle=A830_UBWC_SWIZZLE;info.macrotile_mode=A830_UBWC_MACROTILE_MODE;
 info.ubwc_version=ACE6_GPU_UBWC_MODE;info.flags=NativeAdrenoDeviceClientIova;return info;
}
static constexpr NativeAdrenoAbiDeviceInfo Ace6AutomaticDeviceInfo(){auto info=Ace6DiagnosticDeviceInfo();info.va_size=0x400000;return info;}
static constexpr NativeAdrenoAbiDeviceInfo Ace6WideDeviceInfo(){auto info=Ace6DiagnosticDeviceInfo();info.va_start=Ace6WideClientStart;info.va_size=Ace6WideClientBytes;return info;}
static constexpr NativeAdrenoAbiDeviceInfo Ace6WideAutomaticDeviceInfo(){auto info=Ace6WideDeviceInfo();info.va_size=Ace6WideAutoBytes;return info;}
#endif
