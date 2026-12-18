#define NATIVE_ADRENO_XNU16K 1
#define HAKIOS_ACE6_GPU_NATIVE_VM 1
#define HAKIOS_ACE6_GPU_NATIVE_CLIENT 1
/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoTimer.cpp */
/* SPDX-License-Identifier: MIT */
/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoTimer.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_TIMER_H
#define NATIVE_ADRENO_TIMER_H
#include <IOKit/IOTypes.h>
#include <stdint.h>

/* GPU always-on counter reader for the user-visible timestamp (GetTimestamp, ARCHITECTURE 1.3 #5 and 4.13.3). Two sources
 * are distinguished because their address spaces differ:
 *  - GMU window (default): byte offsets inside the bound gmu@3d37000 window. A830 reads the GMUCX AO counter, dword
 *    0x1F840 (low) and 0x1F841 (high) of the GPU space, as KGSL gen8_read_alwayson does: byte offset
 *    (0x1F840 << 2) - (0x03D37000 - 0x03D00000) = 0x47100 for the low word, 0x47104 for the high word (physical
 *    0x3D7E100/0x3D7E104). It is in CX, so it stays readable with GX off (IFPC, slumber with CX kept).
 *  - CP window: dword register indices in the GPU register window, Gen8 CP_ALWAYS_ON_COUNTER at 0x8E7 (high 0x8E8), a GX
 *    register: only under OOB_GPU, used by S8 to compare both counters (ARCHITECTURE 9.2 #5).
 * Both count at 19.2 MHz. The caller binds exactly one already powered window; this object performs no power, reset or
 * window discovery. A read is high, low, high: when the high word moved, the low word is read again and paired with the
 * second high word (a rollover then cannot tear the value). A failed access reports an I/O error and never fabricates
 * ticks. */
enum NativeAdrenoTimeSource { NativeAdrenoTimeGmu = 0, NativeAdrenoTimeCp = 1 };
struct NativeAdrenoTimeIo {
    void *cookie;
    int (*read32)(void *,uint32_t address,uint32_t *value);
};
class NativeAdrenoTimer final {
    NativeAdrenoTimeIo io_{};
    uint32_t source_=NativeAdrenoTimeGmu;
    bool attached_=false;
public:
    NativeAdrenoTimer()=default;
    ~NativeAdrenoTimer()=default;
    NativeAdrenoTimer(const NativeAdrenoTimer &)=delete;
    NativeAdrenoTimer &operator=(const NativeAdrenoTimer &)=delete;
    /* Source is a numeric ABI boundary value and is range-checked. */
    IOReturn attach(const NativeAdrenoTimeIo *,uint32_t source);
    IOReturn detach();
    IOReturn read(uint64_t *ticks) const;
    bool attached() const {return attached_;}
    uint32_t source() const {return source_;}
    static uint32_t gmuLowOffset();      /* 0x47100 */
    static uint32_t gmuHighOffset();     /* 0x47104 */
    static uint32_t cpLowRegister();     /* 0x8E7 */
    static uint32_t cpHighRegister();    /* 0x8E8 */
    static uint64_t frequencyHz() {return 19200000;}
};
#endif

#include <IOKit/IOLib.h>

/* Derivation, not a guess:
 *   KGSL gen8_reg.h / A830Regs.h  GEN8_GMUCX_AO_COUNTER_LO 0x1F840, _HI 0x1F841 (GPU-space dwords)
 *   SM8750 DT                     gpu@3d00000, gmu@3d37000 (the gmu window starts 0x37000 bytes into the GPU space)
 *   byte offset in the gmu window = (dword << 2) - 0x37000 = 0x47100 (low), 0x47104 (high)
 *   Mesa a6xx.xml A8XX            CP_ALWAYS_ON_COUNTER 0x08E7 (64-bit: low 0x8E7, high 0x8E8)
 * The read order is KGSL gen8_read_alwayson: high, low, high; when the two high words differ the low word is read again
 * and paired with the second high word. */
enum : uint32_t {
    TimerGmuLow=0x47100,
    TimerGmuHigh=0x47104,
    TimerCpLow=0x08E7,
    TimerCpHigh=0x08E8,
};
static_assert(TimerGmuLow==(0x1F840u<<2)-0x37000u && TimerGmuHigh==TimerGmuLow+4,"GMUCX AO counter in the gmu window");
uint32_t NativeAdrenoTimer::gmuLowOffset(){return TimerGmuLow;}
uint32_t NativeAdrenoTimer::gmuHighOffset(){return TimerGmuHigh;}
uint32_t NativeAdrenoTimer::cpLowRegister(){return TimerCpLow;}
uint32_t NativeAdrenoTimer::cpHighRegister(){return TimerCpHigh;}
IOReturn NativeAdrenoTimer::attach(const NativeAdrenoTimeIo *io,uint32_t source)
{
    if(attached_)return kIOReturnBusy;
    if(!io || !io->read32)return kIOReturnBadArgument;
    if(source!=NativeAdrenoTimeGmu && source!=NativeAdrenoTimeCp)return kIOReturnBadArgument;
    io_=*io;source_=source;attached_=true;
    return kIOReturnSuccess;
}
IOReturn NativeAdrenoTimer::detach()
{
    if(!attached_)return kIOReturnNotReady;
    attached_=false;io_={};
    return kIOReturnSuccess;
}
IOReturn NativeAdrenoTimer::read(uint64_t *ticks) const
{
    if(!ticks)return kIOReturnBadArgument;*ticks=0;
    if(!attached_)return kIOReturnNotReady;
    const uint32_t low=source_==NativeAdrenoTimeGmu?TimerGmuLow:TimerCpLow;
    const uint32_t high=source_==NativeAdrenoTimeGmu?TimerGmuHigh:TimerCpHigh;
    uint32_t first=0,low_word=0,second=0;
    if(io_.read32(io_.cookie,high,&first) || io_.read32(io_.cookie,low,&low_word) || io_.read32(io_.cookie,high,&second))
        return kIOReturnIOError;
    /* The low word wrapped between the two high reads: it belongs to the second high word only if read after it. */
    if(first!=second && io_.read32(io_.cookie,low,&low_word))return kIOReturnIOError;
    *ticks=(uint64_t(second)<<32)|low_word;
    return kIOReturnSuccess;
}
