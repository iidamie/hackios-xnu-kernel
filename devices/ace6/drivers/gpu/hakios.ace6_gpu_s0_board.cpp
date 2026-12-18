/* Input: hakios/devices/ace6/gpu/Ace6GpuBoard.cpp */
// SPDX-License-Identifier: BSD-2-Clause-Patent
// Board-input mapping follows Shad0w23333/UniXNU-Pagani_SM8750
// package/PaganiGpuBoard.cpp @ 25b110978fec628cc29bf5bd1b5b5ce830156bfd.
// All generated hardware values and firmware hashes are from Ace6 captures.
/* Input: hakios/devices/ace6/gpu/Ace6GpuBoard.h */
// SPDX-License-Identifier: BSD-2-Clause-Patent
/* Input: references/UniXNU-Adreno830/Adreno830Board.h */
/* SPDX-License-Identifier: MIT */
#ifndef ADRENO830_BOARD_H
#define ADRENO830_BOARD_H
#include <IOKit/IOTypes.h>
#include <stddef.h>
#include <stdint.h>
/* Input: references/UniXNU-Adreno830/A830Profile.h */
/* SPDX-License-Identifier: MIT */
#ifndef A830_PROFILE_H
#define A830_PROFILE_H
#include <stdint.h>

/* Bring-up profile, boot-arg pagani-gpu-profile (Adreno830Start sets it before S1):
 *  - A830ProfileAnnibale (1, default): the sequences and values the REDMI K90 (annibale, same SM8750/A830) port
 *    proved on hardware under XNU, where they differ from the design (docs/ARCHITECTURE.md section 11 and
 *    the annibale table); 13T measurements still win (power-up, PLL, host rail and DDR votes, SCM init).
 *  - A830ProfileDesign (0): the design defaults derived from Linux/KGSL.
 * Every module reads it at run time through adreno830_profile(); host tests set adreno830_profile_value. */
enum {A830ProfileDesign = 0, A830ProfileAnnibale = 1, A830ProfileCount = 2};

#ifdef __cplusplus
extern "C" {
#endif
/* Weak so that every translation unit may define it; the linker keeps one. */
__attribute__((weak)) volatile uint32_t adreno830_profile_value = A830ProfileAnnibale;
#ifdef __cplusplus
}
#endif

static __attribute__((unused)) inline uint32_t adreno830_profile(void)
{
    return adreno830_profile_value;
}
static __attribute__((unused)) inline int adreno830_annibale(void)
{
    return adreno830_profile() == A830ProfileAnnibale;
}
#endif

/* Input: references/UniXNU-Adreno830/NativeAdrenoKopt.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_KOPT_H
#define NATIVE_ADRENO_KOPT_H
#include <stdint.h>

/* pagani-gpu-kopt=<bits> (ARCHITECTURE 3.6): one bit per kernel-side latency change of 2026-10-31, all on unless the boot argument says
 * otherwise, so that a change can be turned back off to compare it on the device; 0 is the behaviour before them, meter line included.
 * S0 refuses other bits and stores the value (NativeAdrenoMemory::setKopt) before anything reads it; it never changes afterwards. */
enum : uint32_t {
    NativeAdrenoKoptPoolZero=1u<<0,     /* a pooled BO is zeroed after the Memory lock is dropped, not under it */
    NativeAdrenoKoptContiguous=1u<<1,   /* a BO outside the pool asks for a contiguous run only up to 128 KiB, and backs off after a failure */
    NativeAdrenoKoptAliasOnce=1u<<2,    /* a map that is not exclusive takes preflight's alias pass: the table transaction does not repeat it */
    NativeAdrenoKoptRuns=1u<<3,         /* cache maintenance through a kernel mapping pins the CPU for 64 pages at a time, not the whole range */
    NativeAdrenoKoptMeter=1u<<4,        /* the longest call and lock wait, for the meter line (ARCHITECTURE 8.8) */
    NativeAdrenoKoptVmClock=1u<<5,      /* the VM's phase counters run: native_adreno_vm_now_us is set at publication */
    NativeAdrenoKoptAll=(1u<<6)-1u,
};
extern "C" volatile uint32_t native_adreno_kopt;
static __attribute__((unused)) inline bool NativeAdrenoKoptOn(uint32_t bit) {return (native_adreno_kopt&bit)!=0;}
#endif


/* The only input of the A830 driver: the board fills this structure from its build-time device-tree constants and the
 * boot arguments, then calls adreno830_start(). The driver never reads the ADT or a device repository header; it reads
 * no boot argument itself either (the board passes a getter to Adreno830ParseKnobs below). Every address is physical,
 * every interrupt is a GIC INTID (SPI + 32). */
enum {Adreno830BoardMagic=0x41383342 /* 'A83B' */,Adreno830BoardVersion=1};
/* Adreno830LevelMax: the most GPU levels one table holds, the 11 every bin has plus the speed-bin additions of
 * ARCHITECTURE 4.1.4 (KGSL_MAX_PWRLEVELS); GMU levels run 1..count, 0 is off. */
enum {Adreno830BinCount=6,Adreno830BinSkus=4,Adreno830LevelMax=16};

struct Adreno830Window {uint64_t phys,bytes;};
struct Adreno830Level {             /* one GPU frequency (ascending; GMU level 0 = off is not in the table) */
    uint32_t khz,vlvl;               /* qcom,gpu-freq / qcom,level */
    uint8_t bus_min,bus,bus_max;     /* qcom,bus-min / bus-freq / bus-max */
    uint8_t reserved;
    uint32_t acd;                    /* qcom,acd-level, 0 = none */
};
static_assert(sizeof(Adreno830Level)==16 && offsetof(Adreno830Level,acd)==12,
              "the generated Sm8750GpuLevel tables are handed over as they are");
struct Adreno830Firmware {const uint8_t *bytes;uint64_t length;uint8_t sha256[32];};   /* length: embedded; sha256: pinned */
/* LLCC v6 windows of the runtime DT cache-controller@24800000 (ARCHITECTURE 3.2 B, 4.15), in reg-names order. */
enum Adreno830Llcc : unsigned {Adreno830Llcc0,Adreno830Llcc1,Adreno830Llcc2,Adreno830Llcc3,Adreno830LlccBroadcastOr,
                               Adreno830LlccBroadcastAnd,Adreno830LlccWindows};

/* Boot-argument knobs (ARCHITECTURE 3.6), in this order. Adreno830ParseKnobs sets bit (1 << index) of Adreno830Board::flags
 * for every knob given on the command line, so a stage can tell a default from an explicit value (coherent, perf, ddr). */
enum Adreno830Knob : uint32_t {
    Adreno830KnobStop,Adreno830KnobStatus,Adreno830KnobAsync,Adreno830KnobRails,Adreno830KnobDdrBoot,Adreno830KnobDdrFloor,
    Adreno830KnobActlr,Adreno830KnobCoherent,Adreno830KnobDcvs,Adreno830KnobDcvsMin,Adreno830KnobDcvsMax,Adreno830KnobPerf,
    Adreno830KnobLlcc,Adreno830KnobSpeedbin,Adreno830KnobAcd,Adreno830KnobHfi,Adreno830KnobDiag,Adreno830KnobQmp,
    Adreno830KnobCohtest,Adreno830KnobVa,
    /* M13 single-variable switches the design leaves unnamed (IMPLEMENTATION_PLAN M13 c, e, f; ARCHITECTURE 4.4.2, 4.17):
     * all default to the design's P0 (no slumber, no IFPC, no CX_AHB timeout detection). */
    Adreno830KnobSlumber,Adreno830KnobIfpc,Adreno830KnobAhbTimeout,
    /* The bring-up profile (A830Profile.h): 1 annibale (default), 0 design; S0 checks it and sets adreno830_profile_value
     * before anything reads it. HWSCHED is reserved: 0 only, S0 refuses anything else (reason 24) until the GMU hardware
     * scheduler is built (annibale kernel-sequences section 14 row 1: RB is the main line, HWSCHED the proven fallback). */
    Adreno830KnobProfile,Adreno830KnobHwsched,
    /* The bring-up register trace (A830Trace.h, ARCHITECTURE 8.7): 1 (default while the bring-up runs) every register
     * access and SMC of the bring-up and of the power/recovery operations goes to the ramoops log before it is made, polls
     * and sequential blocks counted; 2 the same with a line for every access; 0 off. Nothing is written while BootProgress's
     * log is off (pagani-ramoops=0) or absent. */
    Adreno830KnobTrace,
    /* Performance switches of the annibale profile (both 0 = the first round as measured, 2026-10-30):
     *  - pagani-gpu-maxlevel=n (0..Adreno830LevelMax): the GMU gets the whole DT-derived level table the design profile
     *    builds (A830Votes, option A830VotesFullTable) instead of annibale's 160/222/342 MHz points, everything else of the
     *    profile kept, and the DCVS ceiling is GMU level n (n beyond the table: its top) instead of 342 MHz, still under the
     *    ACD-off 734 MHz ceiling, an explicit pagani-gpu-dcvs-max and the thermal rule (A830Dcvs). In the design profile
     *    (whose table is already whole) n is only that ceiling.
     *  - pagani-gpu-irq=1: S8 attaches GPU interrupt 332 as the design does and unmasks the ring fence interrupt only
     *    (A830IrqConfig::own_mask), so fence waits wake on it; a refused attach or a fence interrupt that never arrives
     *    leaves the polled fences of the first round (irq_off bit 0), never a failure. No effect in the design profile
     *    (332 is its hard dependency there). */
    Adreno830KnobMaxLevel,Adreno830KnobIrq,
    /* pagani-gpu-ttarget=<C> (50..100, default 95): the target temperature of the design profile's thermal loop (A830Dcvs,
     * ARCHITECTURE 4.16); the annibale profile keeps its 70/60 C rule. */
    Adreno830KnobTtarget,
    /* pagani-screenoff=<bits> (default 0), shared with the board's other drivers (bit 0 the CPU governor, bit 2 the panel):
     * bit 1 lets the GPU slumber while the display is off (A830PowerConfig::screenSlumber, CX kept), bit 3 with the full
     * collapse instead. Other bits are not the GPU's: S0 checks no range. */
    Adreno830KnobScreenOff,
    /* pagani-gpu-kopt=<bits> (default NativeAdrenoKoptAll): the kernel-side latency changes of 2026-10-31, a bit each (NativeAdrenoKopt.h);
     * S0 refuses any other bit. The last knob this board word has room for: the pool flag takes bit 31. */
    Adreno830KnobKopt,Adreno830KnobCount
};
static_assert(uint32_t(Adreno830KnobCount)<=31,"Adreno830Board::flags: a bit per knob, then Adreno830BoardFlagPool");
enum : uint32_t {
    Adreno830StopNever=0xffffffff,   /* knobs.stop when pagani-gpu-stop is absent */
    Adreno830BoardFlagPool=1u<<Adreno830KnobCount,   /* pagani-gpu-pool was given (pool_mib) */
};

struct Adreno830Board {
    uint32_t magic,version;
    Adreno830Window gpu,rscc,cx_dbgc,cx_misc,gmu,gmu_ao,gpucc,gcc,smmu,cmd_db,smem,zap,qfprom,rsc_drv2,
                    aoss_msgram,ipcc,tsens_tm;           /* the last three are optional: the M3 QMP step, M11 thermal */
    Adreno830Window llcc[Adreno830LlccWindows];      /* optional (M11): zero windows leave the LLCC slices untouched */
    uint32_t chip_id,soc_id;                          /* 0x44050001, 618 */
    uint32_t irq_gpu,irq_cx_host,irq_hfi,irq_gmu;    /* 332, 112, 336, 337 */
    uint32_t irq_smmu_global,irq_smmu_cb[4];         /* 706, 710..713 */
    uint32_t irq_scm_waitq;                          /* 994 */
    uint16_t sid_gpu,sid_lpac,sid_gmu;               /* 0, 1, 5 */
    uint8_t slot_gpu,slot_lpac,slot_gmu;             /* preferred 0, 3, 1 */
    uint8_t cb_gpu,cb_gmu;                           /* 0, 2 */
    uint32_t smmu_actlr;                             /* 0x303 */
    uint32_t pool_mib;                               /* 512 */
    uint32_t qfprom_speedbin_offset,speedbin_bits;   /* 0x138, 9 */
    const Adreno830Level *levels[Adreno830BinCount];uint8_t level_count[Adreno830BinCount];uint8_t initial_level[Adreno830BinCount];
    uint32_t bin_speed[Adreno830BinCount],bin_sku_count[Adreno830BinCount],bin_sku[Adreno830BinCount][Adreno830BinSkus];
    uint32_t common_level_count;                     /* 11: the <= 900 MHz levels every bin has */
    const uint32_t *ddr_kbps;uint8_t ddr_levels;     /* 12 levels */
    uint32_t cnoc_levels[2];                         /* {0, 100} */
    uint32_t gmu_khz[2],gmu_vlvl[2];                 /* {500000, 650000}, {0x40, 0x80} */
    uint32_t ubwc_mode,highest_bank_bit,min_access_length;
    Adreno830Firmware gmu_fw,sqe_fw,aqe_fw,zap_fw;
    uint32_t flags;                                  /* Adreno830Knob bits and Adreno830BoardFlag*: boot arguments given */
    struct Adreno830Knobs {uint32_t stop,status,async,rails,ddr_boot,ddr_floor,actlr,coherent,
                           dcvs,dcvs_min_mhz,dcvs_max_mhz,perf,llcc,speedbin,acd,hfi,diag,
                           qmp,cohtest,va,
                           slumber,ifpc,ahbto,          /* slumber 0 off, 1 P1 full, 2 P1 keeping CX; ifpc 0/1 (P2); ahbto 0/1 */
                           profile,hwsched,             /* profile A830Profile* (0/1); hwsched 0 (reserved) */
                           trace,                       /* 0 off, 1 bring-up trace (default), 2 every access */
                           maxlevel,irq,                /* maxlevel 0 or a GMU level (1..16); irq 0/1 (annibale profile) */
                           ttarget,                     /* design thermal loop target, whole degrees C (50..100) */
                           screenoff,                   /* pagani-screenoff bits (the GPU's: 1 slumber while dark, 3 full) */
                           kopt;} knobs;                /* pagani-gpu-kopt bits (NativeAdrenoKopt*) */
    uint32_t system_diag;                            /* pagani-diag: not a knob of this driver (no flag bit, no table row, 0 when absent) */
};
static_assert(sizeof(Adreno830Board::Adreno830Knobs)==Adreno830KnobCount*sizeof(uint32_t),"one word per knob, in Adreno830Knob order");

/* Boot-argument names and fields, in Adreno830Knob order. "pagani-gpu" itself is the board's master switch, not a knob. */
using Adreno830KnobField=uint32_t Adreno830Board::Adreno830Knobs::*;
inline constexpr struct {const char *name;Adreno830KnobField field;} Adreno830KnobTable[Adreno830KnobCount]={
    {"pagani-gpu-stop",&Adreno830Board::Adreno830Knobs::stop},
    {"pagani-gpu-status",&Adreno830Board::Adreno830Knobs::status},
    {"pagani-gpu-async",&Adreno830Board::Adreno830Knobs::async},
    {"pagani-gpu-rails",&Adreno830Board::Adreno830Knobs::rails},
    {"pagani-gpu-ddr",&Adreno830Board::Adreno830Knobs::ddr_boot},
    {"pagani-gpu-ddr-floor",&Adreno830Board::Adreno830Knobs::ddr_floor},
    {"pagani-gpu-actlr",&Adreno830Board::Adreno830Knobs::actlr},
    {"pagani-gpu-coherent",&Adreno830Board::Adreno830Knobs::coherent},
    {"pagani-gpu-dcvs",&Adreno830Board::Adreno830Knobs::dcvs},
    {"pagani-gpu-dcvs-min",&Adreno830Board::Adreno830Knobs::dcvs_min_mhz},
    {"pagani-gpu-dcvs-max",&Adreno830Board::Adreno830Knobs::dcvs_max_mhz},
    {"pagani-gpu-perf",&Adreno830Board::Adreno830Knobs::perf},
    {"pagani-gpu-llcc",&Adreno830Board::Adreno830Knobs::llcc},
    {"pagani-gpu-speedbin",&Adreno830Board::Adreno830Knobs::speedbin},
    {"pagani-gpu-acd",&Adreno830Board::Adreno830Knobs::acd},
    {"pagani-gpu-hfi",&Adreno830Board::Adreno830Knobs::hfi},
    {"pagani-gpu-diag",&Adreno830Board::Adreno830Knobs::diag},
    {"pagani-gpu-qmp",&Adreno830Board::Adreno830Knobs::qmp},
    {"pagani-gpu-cohtest",&Adreno830Board::Adreno830Knobs::cohtest},
    {"pagani-gpu-va",&Adreno830Board::Adreno830Knobs::va},
    {"pagani-gpu-slumber",&Adreno830Board::Adreno830Knobs::slumber},
    {"pagani-gpu-ifpc",&Adreno830Board::Adreno830Knobs::ifpc},
    {"pagani-gpu-ahbto",&Adreno830Board::Adreno830Knobs::ahbto},
    {"pagani-gpu-profile",&Adreno830Board::Adreno830Knobs::profile},
    {"pagani-gpu-hwsched",&Adreno830Board::Adreno830Knobs::hwsched},
    {"pagani-gpu-trace",&Adreno830Board::Adreno830Knobs::trace},
    {"pagani-gpu-maxlevel",&Adreno830Board::Adreno830Knobs::maxlevel},
    {"pagani-gpu-irq",&Adreno830Board::Adreno830Knobs::irq},
    {"pagani-gpu-ttarget",&Adreno830Board::Adreno830Knobs::ttarget},
    {"pagani-screenoff",&Adreno830Board::Adreno830Knobs::screenoff},
    {"pagani-gpu-kopt",&Adreno830Board::Adreno830Knobs::kopt}};
inline constexpr const char *Adreno830PoolKnobName="pagani-gpu-pool";
/* The system's diagnostic switch (BootProgress's stall probe, PaganiDiag): here it turns on the run-time lines of ARCHITECTURE 8.8 and 6.2
 * (adreno830_status_diag). The test images carry it; a default boot, and the loop images that have only the 32 KiB events ring, do not. */
inline constexpr const char *Adreno830SystemDiagName="pagani-diag";

/* Defaults of ARCHITECTURE 3.6: the host rail and DDR votes the author's build was measured with (rails 1, DDR level 11,
 * floor = the boot level), the fixed GMU level 2 (222 MHz) of pagani-gpu-dcvs=0, the 16 GiB CB0 aperture (2026-10-31: 32 client windows;
 * the context falls back to 4 GiB by itself without a 34-bit input or its 32 MiB of tables, pagani-gpu-va=4 asks for it). coherent defaults
 * to the S8 self-test, which a stage tells apart from an explicit 0 by the flag bit. The profile defaults to annibale; the
 * DCVS maximum stays the design's 734 MHz here, and the annibale profile caps the governor at 342 MHz unless
 * pagani-gpu-dcvs-max is given (A830Dcvs; the flag bit tells the two apart). The register trace is on while the bring-up
 * runs on hardware (it writes nothing unless BootProgress's ramoops log runs). pagani-gpu-maxlevel and pagani-gpu-irq
 * default to 0: the first round's three levels and polled fences. The design thermal loop aims at 95 C. */
static __attribute__((unused)) inline void Adreno830KnobDefaults(Adreno830Board::Adreno830Knobs *knobs)
{
    *knobs={};
    knobs->stop=Adreno830StopNever;knobs->status=1;knobs->rails=1;knobs->ddr_boot=11;knobs->ddr_floor=11;knobs->actlr=0x303;
    knobs->dcvs=1;knobs->dcvs_min_mhz=160;knobs->dcvs_max_mhz=734;knobs->perf=2;knobs->va=16;
    knobs->profile=A830ProfileAnnibale;knobs->hwsched=0;knobs->trace=1;knobs->ttarget=95;knobs->kopt=NativeAdrenoKoptAll;
}

/* Fill board->knobs, board->flags and board->pool_mib from a boot-argument getter (PE_parse_boot_argn on the device, a table in
 * the host tests). get returns true and the value when the argument is present. The board's own pool_mib and smmu_actlr are
 * the defaults of pagani-gpu-pool and pagani-gpu-actlr. Values are taken as given; adreno830_start validates them. */
static __attribute__((unused)) inline void Adreno830ParseKnobs(Adreno830Board *board,bool (*get)(void *cookie,const char *name,uint32_t *value),void *cookie)
{
    if(!board || !get)return;
    Adreno830KnobDefaults(&board->knobs);
    if(board->smmu_actlr)board->knobs.actlr=board->smmu_actlr;
    board->flags&=~((1u<<Adreno830KnobCount)-1u|Adreno830BoardFlagPool);
    for(unsigned i=0;i<Adreno830KnobCount;++i) {
        uint32_t value=0;
        if(get(cookie,Adreno830KnobTable[i].name,&value)) {board->knobs.*Adreno830KnobTable[i].field=value;board->flags|=1u<<i;}
    }
    uint32_t pool=0;
    if(get(cookie,Adreno830PoolKnobName,&pool)) {board->pool_mib=pool;board->flags|=Adreno830BoardFlagPool;}
    board->system_diag=0;
    (void)get(cookie,Adreno830SystemDiagName,&board->system_diag);
    /* pagani-gpu-ddr-floor defaults to the boot level, explicit or not: the host DDR vote is not lowered unless asked. */
    if(!(board->flags&(1u<<Adreno830KnobDdrFloor)))board->knobs.ddr_floor=board->knobs.ddr_boot;
}

#ifdef __cplusplus
extern "C" {
#endif
/* Synchronous bring-up of the stages S0..S10 (ARCHITECTURE 3.4); returns once the GPU runs, a stage failed, or the stage
 * selected by pagani-gpu-stop succeeded. Called once per boot; a second call is refused with kIOReturnBusy. */
IOReturn adreno830_start(const Adreno830Board *board);
#ifdef __cplusplus
}
#endif
#endif


struct Ace6GpuFirmwareView {const uint8_t *bytes;uint64_t length;};
struct Ace6GpuFirmwareSet {Ace6GpuFirmwareView gmu,sqe,aqe,zap;};
// Caller-selected bring-up policy, not measured hardware facts. Memory backing,
// context ownership and the effective ACTLR still require on-device validation.
struct Ace6GpuPolicy {uint32_t pool_mib,smmu_actlr;};

// Fill the driver's only board input. No MMIO, SMC, allocation, IRQ attachment,
// firmware execution or startup occurs. Vendor bytes stay owned by the caller.
// The returned board is stopped at S0 by default; later stages are explicit.
bool Ace6GpuFillBoard(Adreno830Board *out,const Ace6GpuFirmwareSet &firmware,const Ace6GpuPolicy &policy);

/* Input: hakios/devices/ace6/gpu/generated/Ace6GpuInputs.h */
// SPDX-License-Identifier: BSD-2-Clause-Patent
// Generated by devices/ace6/gpu/derive-board.py from the PLQ110 live Android FDT.
// Generator interface: Shad0w23333/UniXNU-Pagani_SM8750 @ 25b110978fec628cc29bf5bd1b5b5ce830156bfd.
// Board inputs only; this header performs no register access and allocates no GPU memory.
// ACE6_GPU_BIN_INITIAL is qcom,initial-pwrlevel, the DT index (0 = fastest), as KGSL reads it.
#define ACE6_GPU_INPUTS_DIGEST "1adad66c9eb2f5210fdcfe25ab0a23077c22e52866e4bdf279b9d6b856fa82c1"
#define ACE6_GPU_RUNTIME_DT_DIGEST "52899bfa5c320d960674a46b2437f0efbacca7e97428d33da0b8a0d1fe966cd1"
#define ACE6_GPU_WINDOW_GPU {0x3d00000ULL, 0x40000ULL}  // Ace6 live GPU reg kgsl_3d0_reg_memory
#define ACE6_GPU_WINDOW_RSCC {0x3d50000ULL, 0x10000ULL}  // Ace6 live GPU reg rscc
#define ACE6_GPU_WINDOW_CX_DBGC {0x3d61000ULL, 0x3000ULL}  // Ace6 live GPU reg cx_dbgc
#define ACE6_GPU_WINDOW_CX_MISC {0x3d9e000ULL, 0x2000ULL}  // Ace6 live GPU reg cx_misc
#define ACE6_GPU_WINDOW_GMU {0x3d37000ULL, 0x68000ULL}  // Ace6 live GMU reg gmu
#define ACE6_GPU_WINDOW_GMU_AO {0x3d40000ULL, 0x10000ULL}  // Ace6 live GMU reg gmu_ao_blk_dec0
#define ACE6_GPU_WINDOW_GPUCC {0x3d90000ULL, 0x9800ULL}  // Ace6 live /soc/clock-controller@3d90000
#define ACE6_GPU_WINDOW_GCC {0x100000ULL, 0x1f4200ULL}  // Ace6 live /soc/clock-controller@100000
#define ACE6_GPU_WINDOW_SMMU {0x3da0000ULL, 0x40000ULL}  // Ace6 live /soc/kgsl-smmu@3da0000
#define ACE6_GPU_WINDOW_CMD_DB {0x81c60000ULL, 0x20000ULL}  // Ace6 live /reserved-memory/aop_cmd_db_region@81c60000
#define ACE6_GPU_WINDOW_SMEM {0x81d00000ULL, 0x200000ULL}  // Ace6 live /reserved-memory/smem_region@81d00000
#define ACE6_GPU_WINDOW_ZAP {0x9b09a000ULL, 0x2000ULL}  // Ace6 live /reserved-memory/gpu_microcode_region@9b09a000
#define ACE6_GPU_WINDOW_QFPROM {0x221c8000ULL, 0x1000ULL}  // Ace6 live /soc/qfprom@221c8000
#define ACE6_GPU_WINDOW_LLCC_COUNT 6u
#define ACE6_GPU_WINDOW_LLCC {{0x24800000ULL, 0x200000ULL}, {0x25800000ULL, 0x200000ULL}, {0x24c00000ULL, 0x200000ULL}, {0x25c00000ULL, 0x200000ULL}, {0x26800000ULL, 0x200000ULL}, {0x26c00000ULL, 0x200000ULL}}  // Ace6 live LLCC windows
#define ACE6_GPU_CHIP_ID 0x44050001u  // Ace6 live qcom,chipid
#define ACE6_GPU_IRQ_GPU 332u  // GIC INTID from Ace6 live GPU
#define ACE6_GPU_IRQ_CX_HOST 112u  // GIC INTID from Ace6 live GPU
#define ACE6_GPU_IRQ_HFI 336u  // GIC INTID from Ace6 live GMU
#define ACE6_GPU_IRQ_GMU 337u  // GIC INTID from Ace6 live GMU
#define ACE6_GPU_IRQ_SMMU_GLOBAL 706u  // GIC INTID, not raw SPI
#define ACE6_GPU_IRQ_SMMU_CB_COUNT 4u
#define ACE6_GPU_IRQ_SMMU_CB {710u, 711u, 712u, 713u}  // GIC INTIDs for CB0..CB3
#define ACE6_GPU_SID_GPU 0u  // Ace6 live IOMMU stream
#define ACE6_GPU_SID_LPAC 1u  // Ace6 live IOMMU stream
#define ACE6_GPU_SID_GMU 5u  // Ace6 live IOMMU stream
#define ACE6_GPU_QFPROM_SPEEDBIN_OFFSET 0x138u  // Ace6 live speed-bin cell
#define ACE6_GPU_SPEEDBIN_BITS 9u  // Ace6 live speed-bin width
#define ACE6_GPU_SOC_ID 618u  // SMEM socinfo id measured on PKX110; runtime DT qcom,msm-id 618/639
#define ACE6_GPU_WINDOW_RSC_DRV2 {0x16520000ULL, 0x10000ULL}  // runtime DT apps_rsc reg drv-2
#define ACE6_GPU_WINDOW_AOSS_MSGRAM {0xc300000ULL, 0x400ULL}  // runtime DT aoss_qmp reg (message RAM)
#define ACE6_GPU_WINDOW_IPCC {0x406000ULL, 0x1000ULL}  // runtime DT ipcc_mproc reg
#define ACE6_GPU_WINDOW_TSENS_TM {0xc22a000ULL, 0x1ffULL}  // runtime DT tsens2@c22a000 TM region (sensors of gpuss-0..7)
#define ACE6_GPU_IRQ_SCM_WAITQ 994u  // runtime DT qcom_scm interrupt (INTID, edge)
#define ACE6_GPU_SMMU_ACTLR_DT 0x32bu  // runtime DT kgsl-smmu qcom,actlr value (KGSL); PKX110 keeps only 0x303
#define ACE6_GPU_UBWC_MODE 5u  // runtime DT qcom,ubwc-mode
#define ACE6_GPU_MIN_ACCESS_LENGTH 32u  // runtime DT qcom,min-access-length
#define ACE6_GPU_DDR_KBPS_COUNT 12u
#define ACE6_GPU_DDR_KBPS {0u, 781250u, 2136718u, 5285156u, 6074218u, 6671875u, 8171875u, 10687500u, 12449218u, 14398437u, 16500000u, 18597656u}  // runtime DT qcom,bus-table-ddr
#define ACE6_GPU_CNOC_LEVELS_COUNT 2u
#define ACE6_GPU_CNOC_LEVELS {0u, 100u}  // runtime DT qcom,bus-table-cnoc
#define ACE6_GPU_GMU_KHZ_COUNT 2u
#define ACE6_GPU_GMU_KHZ {500000u, 650000u}  // runtime DT qcom,gmu-freq-table (Hz / 1000)
#define ACE6_GPU_GMU_VLVL_COUNT 2u
#define ACE6_GPU_GMU_VLVL {0x40u, 0x80u}  // runtime DT qcom,gmu-freq-table levels
#define ACE6_GPU_BIN_COUNT 6u  // runtime DT qcom,gpu-pwrlevel-bins, DT order
#define ACE6_GPU_BIN0_COUNT 11u  // qcom,gpu-pwrlevels-0
#define ACE6_GPU_BIN0_LEVELS {{160000u, 0x32u, 2u, 2u, 2u, 0u, 0x00000000u}, {222000u, 0x34u, 2u, 2u, 2u, 0u, 0x00000000u}, {342000u, 0x38u, 2u, 3u, 3u, 0u, 0x00000000u}, {389000u, 0x3cu, 2u, 4u, 6u, 0u, 0xc8285ffdu}, {443000u, 0x40u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {525000u, 0x50u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {607000u, 0x80u, 4u, 6u, 8u, 0u, 0xa82e5ffdu}, {660000u, 0x90u, 4u, 6u, 8u, 0u, 0x882c5ffdu}, {734000u, 0xc0u, 6u, 8u, 10u, 0u, 0xa82a5ffdu}, {832000u, 0xe0u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {900000u, 0x100u, 11u, 11u, 11u, 0u, 0x882a5ffdu}}
#define ACE6_GPU_BIN1_COUNT 14u  // qcom,gpu-pwrlevels-1
#define ACE6_GPU_BIN1_LEVELS {{160000u, 0x32u, 2u, 2u, 2u, 0u, 0x00000000u}, {222000u, 0x34u, 2u, 2u, 2u, 0u, 0x00000000u}, {342000u, 0x38u, 2u, 3u, 3u, 0u, 0x00000000u}, {389000u, 0x3cu, 2u, 4u, 6u, 0u, 0xc8285ffdu}, {443000u, 0x40u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {525000u, 0x50u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {607000u, 0x80u, 4u, 6u, 8u, 0u, 0xa82e5ffdu}, {660000u, 0x90u, 4u, 6u, 8u, 0u, 0x882c5ffdu}, {734000u, 0xc0u, 6u, 8u, 10u, 0u, 0xa82a5ffdu}, {832000u, 0xe0u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {900000u, 0x100u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {967000u, 0x140u, 11u, 11u, 11u, 0u, 0x882a5ffdu}, {1050000u, 0x1a0u, 11u, 11u, 11u, 0u, 0xa8295ffdu}, {1050000u, 0x1a0u, 11u, 11u, 11u, 0u, 0xa8295ffdu}}
#define ACE6_GPU_BIN2_COUNT 14u  // qcom,gpu-pwrlevels-2
#define ACE6_GPU_BIN2_LEVELS {{160000u, 0x32u, 2u, 2u, 2u, 0u, 0x00000000u}, {222000u, 0x34u, 2u, 2u, 2u, 0u, 0x00000000u}, {342000u, 0x38u, 2u, 3u, 3u, 0u, 0x00000000u}, {389000u, 0x3cu, 2u, 4u, 6u, 0u, 0xc8285ffdu}, {443000u, 0x40u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {525000u, 0x50u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {607000u, 0x80u, 4u, 6u, 8u, 0u, 0xa82e5ffdu}, {660000u, 0x90u, 4u, 6u, 8u, 0u, 0x882c5ffdu}, {734000u, 0xc0u, 6u, 8u, 10u, 0u, 0xa82a5ffdu}, {832000u, 0xe0u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {900000u, 0x100u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {967000u, 0x140u, 11u, 11u, 11u, 0u, 0x882a5ffdu}, {1050000u, 0x1a0u, 11u, 11u, 11u, 0u, 0xa8295ffdu}, {1100000u, 0x1c0u, 11u, 11u, 11u, 0u, 0x88295ffdu}}
#define ACE6_GPU_BIN3_COUNT 14u  // qcom,gpu-pwrlevels-3
#define ACE6_GPU_BIN3_LEVELS {{160000u, 0x32u, 2u, 2u, 2u, 0u, 0x00000000u}, {222000u, 0x34u, 2u, 2u, 2u, 0u, 0x00000000u}, {342000u, 0x38u, 2u, 3u, 3u, 0u, 0x00000000u}, {389000u, 0x3cu, 2u, 4u, 6u, 0u, 0xc8285ffdu}, {443000u, 0x40u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {525000u, 0x50u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {607000u, 0x80u, 4u, 6u, 8u, 0u, 0xa82e5ffdu}, {660000u, 0x90u, 4u, 6u, 8u, 0u, 0x882c5ffdu}, {734000u, 0xc0u, 6u, 8u, 10u, 0u, 0xa82a5ffdu}, {832000u, 0xe0u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {900000u, 0x100u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {967000u, 0x140u, 11u, 11u, 11u, 0u, 0x882a5ffdu}, {1050000u, 0x1a0u, 11u, 11u, 11u, 0u, 0xa8295ffdu}, {1100000u, 0x1c0u, 11u, 11u, 11u, 0u, 0x88295ffdu}}
#define ACE6_GPU_BIN4_COUNT 14u  // qcom,gpu-pwrlevels-4
#define ACE6_GPU_BIN4_LEVELS {{160000u, 0x32u, 2u, 2u, 2u, 0u, 0x00000000u}, {222000u, 0x34u, 2u, 2u, 2u, 0u, 0x00000000u}, {342000u, 0x38u, 2u, 3u, 3u, 0u, 0x00000000u}, {389000u, 0x3cu, 2u, 4u, 6u, 0u, 0xc8285ffdu}, {443000u, 0x40u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {525000u, 0x50u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {607000u, 0x80u, 4u, 6u, 8u, 0u, 0xa82e5ffdu}, {660000u, 0x90u, 4u, 6u, 8u, 0u, 0x882c5ffdu}, {734000u, 0xc0u, 6u, 8u, 10u, 0u, 0xa82a5ffdu}, {832000u, 0xe0u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {900000u, 0x100u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {967000u, 0x140u, 11u, 11u, 11u, 0u, 0x882a5ffdu}, {1050000u, 0x1a0u, 11u, 11u, 11u, 0u, 0xa8295ffdu}, {1150000u, 0x1c0u, 11u, 11u, 11u, 0u, 0x88295ffdu}}
#define ACE6_GPU_BIN5_COUNT 15u  // qcom,gpu-pwrlevels-5
#define ACE6_GPU_BIN5_LEVELS {{160000u, 0x32u, 2u, 2u, 2u, 0u, 0x00000000u}, {222000u, 0x34u, 2u, 2u, 2u, 0u, 0x00000000u}, {342000u, 0x38u, 2u, 3u, 3u, 0u, 0x00000000u}, {389000u, 0x3cu, 2u, 4u, 6u, 0u, 0xc8285ffdu}, {443000u, 0x40u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {525000u, 0x50u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {607000u, 0x80u, 4u, 6u, 8u, 0u, 0xa82e5ffdu}, {660000u, 0x90u, 4u, 6u, 8u, 0u, 0x882c5ffdu}, {734000u, 0xc0u, 6u, 8u, 10u, 0u, 0xa82a5ffdu}, {832000u, 0xe0u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {900000u, 0x100u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {967000u, 0x140u, 10u, 10u, 11u, 0u, 0x882a5ffdu}, {1050000u, 0x1a0u, 11u, 11u, 11u, 0u, 0xa8295ffdu}, {1100000u, 0x1c0u, 11u, 11u, 11u, 0u, 0x88295ffdu}, {1200000u, 0x1c4u, 11u, 11u, 11u, 0u, 0x88295ffdu}}
#define ACE6_GPU_BIN_SPEED {0xbeu, 0xddu, 0xe8u, 0x0u, 0xf2u, 0x0u}  // qcom,speed-bin (0: SKU bin)
#define ACE6_GPU_BIN_SKU_COUNT {0u, 0u, 0u, 2u, 0u, 2u}  // qcom,sku-codes count
#define ACE6_GPU_BIN_SKU {{0u, 0u, 0u, 0u}, {0u, 0u, 0u, 0u}, {0u, 0u, 0u, 0u}, {1u, 2u, 0u, 0u}, {0u, 0u, 0u, 0u}, {3u, 0u, 0u, 0u}}  // qcom,sku-codes
#define ACE6_GPU_BIN_INITIAL {9u, 11u, 12u, 12u, 12u, 13u}  // qcom,initial-pwrlevel
#define ACE6_GPU_COMMON_LEVEL_COUNT 11u  // the <= 900 MHz levels every bin shares
#define ACE6_GPU_COMMON_LEVELS {{160000u, 0x32u, 2u, 2u, 2u, 0u, 0x00000000u}, {222000u, 0x34u, 2u, 2u, 2u, 0u, 0x00000000u}, {342000u, 0x38u, 2u, 3u, 3u, 0u, 0x00000000u}, {389000u, 0x3cu, 2u, 4u, 6u, 0u, 0xc8285ffdu}, {443000u, 0x40u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {525000u, 0x50u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {607000u, 0x80u, 4u, 6u, 8u, 0u, 0xa82e5ffdu}, {660000u, 0x90u, 4u, 6u, 8u, 0u, 0x882c5ffdu}, {734000u, 0xc0u, 6u, 8u, 10u, 0u, 0xa82a5ffdu}, {832000u, 0xe0u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {900000u, 0x100u, 7u, 10u, 10u, 0u, 0x882a5ffdu}}

/* Input: hakios/devices/ace6/gpu/generated/Ace6GpuFirmwarePins.h */
// SPDX-License-Identifier: MIT
// Hashes only; vendor firmware stays outside the source repository.
#define ACE6_GPU_FW_GMU_BYTES 88896ULL
#define ACE6_GPU_FW_GMU_SHA256 {0x1a, 0xd8, 0x17, 0x5e, 0x6c, 0xd0, 0x1e, 0xa7, 0x6c, 0x64, 0xd2, 0x0b, 0x83, 0x60, 0x00, 0x38, 0xc5, 0x2d, 0xd2, 0x98, 0x44, 0xb4, 0x8d, 0x57, 0xb1, 0x1b, 0x76, 0x9b, 0x03, 0x88, 0x63, 0xa5}
#define ACE6_GPU_FW_SQE_BYTES 111892ULL
#define ACE6_GPU_FW_SQE_SHA256 {0x9c, 0x8f, 0x00, 0x9b, 0xea, 0x11, 0x2d, 0x7c, 0x06, 0xdd, 0x2c, 0xcb, 0x67, 0xe8, 0x89, 0x99, 0x94, 0x59, 0xe5, 0x3b, 0x92, 0xf0, 0xf4, 0x85, 0x9f, 0x5e, 0xa0, 0xdb, 0x06, 0x7a, 0xd6, 0xb5}
#define ACE6_GPU_FW_AQE_BYTES 25340ULL
#define ACE6_GPU_FW_AQE_SHA256 {0xf0, 0x4c, 0xb9, 0x7e, 0x1e, 0x62, 0x9b, 0x90, 0x03, 0xa2, 0x6c, 0x56, 0x70, 0xb8, 0xf7, 0xe5, 0xb7, 0xbf, 0xec, 0xa9, 0x5d, 0x35, 0xb2, 0xab, 0xd5, 0x81, 0xfd, 0x86, 0x72, 0xef, 0xed, 0x20}
#define ACE6_GPU_FW_ZAP_BYTES 12088ULL
#define ACE6_GPU_FW_ZAP_SHA256 {0xd6, 0x4b, 0xc7, 0xbd, 0x40, 0xd6, 0x21, 0x33, 0xed, 0xde, 0x89, 0x99, 0x1a, 0x6b, 0xd0, 0x3a, 0x53, 0x1c, 0xeb, 0x54, 0xb2, 0x59, 0xa3, 0x4b, 0x02, 0x97, 0xfa, 0x1e, 0x24, 0x40, 0xe0, 0xa3}


namespace {
const uint32_t ddr[]=ACE6_GPU_DDR_KBPS;
const Adreno830Level bin0[]=ACE6_GPU_BIN0_LEVELS,bin1[]=ACE6_GPU_BIN1_LEVELS,bin2[]=ACE6_GPU_BIN2_LEVELS,
    bin3[]=ACE6_GPU_BIN3_LEVELS,bin4[]=ACE6_GPU_BIN4_LEVELS,bin5[]=ACE6_GPU_BIN5_LEVELS;
const Adreno830Level *const bins[]={bin0,bin1,bin2,bin3,bin4,bin5};
const uint8_t counts[]={ACE6_GPU_BIN0_COUNT,ACE6_GPU_BIN1_COUNT,ACE6_GPU_BIN2_COUNT,
    ACE6_GPU_BIN3_COUNT,ACE6_GPU_BIN4_COUNT,ACE6_GPU_BIN5_COUNT};
static_assert(ACE6_GPU_BIN_COUNT==Adreno830BinCount && ACE6_GPU_IRQ_SMMU_CB_COUNT==4 &&
              ACE6_GPU_WINDOW_LLCC_COUNT==Adreno830LlccWindows,"board array sizes");
Adreno830Firmware image(const Ace6GpuFirmwareView &view,const uint8_t (&pin)[32])
{
    Adreno830Firmware result={view.bytes,view.length,{}};
    for(unsigned i=0;i<32;++i)result.sha256[i]=pin[i];
    return result;
}
}

bool Ace6GpuFillBoard(Adreno830Board *b,const Ace6GpuFirmwareSet &fw,const Ace6GpuPolicy &policy)
{
    if(!b)return false;
    *b={};
    if(!fw.gmu.bytes || fw.gmu.length!=ACE6_GPU_FW_GMU_BYTES ||
       !fw.sqe.bytes || fw.sqe.length!=ACE6_GPU_FW_SQE_BYTES ||
       !fw.aqe.bytes || fw.aqe.length!=ACE6_GPU_FW_AQE_BYTES ||
       !fw.zap.bytes || fw.zap.length!=ACE6_GPU_FW_ZAP_BYTES || !policy.pool_mib || !policy.smmu_actlr)return false;
    b->magic=Adreno830BoardMagic;b->version=Adreno830BoardVersion;
    b->gpu=ACE6_GPU_WINDOW_GPU;b->rscc=ACE6_GPU_WINDOW_RSCC;b->cx_dbgc=ACE6_GPU_WINDOW_CX_DBGC;
    b->cx_misc=ACE6_GPU_WINDOW_CX_MISC;b->gmu=ACE6_GPU_WINDOW_GMU;b->gmu_ao=ACE6_GPU_WINDOW_GMU_AO;
    b->gpucc=ACE6_GPU_WINDOW_GPUCC;b->gcc=ACE6_GPU_WINDOW_GCC;b->smmu=ACE6_GPU_WINDOW_SMMU;
    b->cmd_db=ACE6_GPU_WINDOW_CMD_DB;b->smem=ACE6_GPU_WINDOW_SMEM;b->zap=ACE6_GPU_WINDOW_ZAP;
    b->qfprom=ACE6_GPU_WINDOW_QFPROM;b->rsc_drv2=ACE6_GPU_WINDOW_RSC_DRV2;
    b->aoss_msgram=ACE6_GPU_WINDOW_AOSS_MSGRAM;b->ipcc=ACE6_GPU_WINDOW_IPCC;b->tsens_tm=ACE6_GPU_WINDOW_TSENS_TM;
    const Adreno830Window llcc[]=ACE6_GPU_WINDOW_LLCC;
    for(unsigned i=0;i<Adreno830LlccWindows;++i)b->llcc[i]=llcc[i];
    b->chip_id=ACE6_GPU_CHIP_ID;b->soc_id=ACE6_GPU_SOC_ID;
    b->irq_gpu=ACE6_GPU_IRQ_GPU;b->irq_cx_host=ACE6_GPU_IRQ_CX_HOST;b->irq_hfi=ACE6_GPU_IRQ_HFI;b->irq_gmu=ACE6_GPU_IRQ_GMU;
    b->irq_smmu_global=ACE6_GPU_IRQ_SMMU_GLOBAL;
    const uint32_t banks[]=ACE6_GPU_IRQ_SMMU_CB;
    for(unsigned i=0;i<4;++i)b->irq_smmu_cb[i]=banks[i];
    b->irq_scm_waitq=ACE6_GPU_IRQ_SCM_WAITQ;
    b->sid_gpu=ACE6_GPU_SID_GPU;b->sid_lpac=ACE6_GPU_SID_LPAC;b->sid_gmu=ACE6_GPU_SID_GMU;
    // Driver context/slot policy; ownership is checked before any future claim.
    b->slot_gpu=0;b->slot_lpac=3;b->slot_gmu=1;b->cb_gpu=0;b->cb_gmu=2;
    b->smmu_actlr=policy.smmu_actlr;b->pool_mib=policy.pool_mib;
    b->qfprom_speedbin_offset=ACE6_GPU_QFPROM_SPEEDBIN_OFFSET;b->speedbin_bits=ACE6_GPU_SPEEDBIN_BITS;
    const uint32_t speed[]=ACE6_GPU_BIN_SPEED,skuCount[]=ACE6_GPU_BIN_SKU_COUNT,
        sku[][Adreno830BinSkus]=ACE6_GPU_BIN_SKU,initial[]=ACE6_GPU_BIN_INITIAL;
    for(unsigned i=0;i<Adreno830BinCount;++i) {
        b->levels[i]=bins[i];b->level_count[i]=counts[i];b->initial_level[i]=uint8_t(initial[i]);
        b->bin_speed[i]=speed[i];b->bin_sku_count[i]=skuCount[i];
        for(unsigned j=0;j<Adreno830BinSkus;++j)b->bin_sku[i][j]=sku[i][j];
    }
    b->common_level_count=ACE6_GPU_COMMON_LEVEL_COUNT;b->ddr_kbps=ddr;b->ddr_levels=uint8_t(ACE6_GPU_DDR_KBPS_COUNT);
    const uint32_t cnoc[]=ACE6_GPU_CNOC_LEVELS,khz[]=ACE6_GPU_GMU_KHZ,vlvl[]=ACE6_GPU_GMU_VLVL;
    for(unsigned i=0;i<2;++i) {b->cnoc_levels[i]=cnoc[i];b->gmu_khz[i]=khz[i];b->gmu_vlvl[i]=vlvl[i];}
    b->ubwc_mode=ACE6_GPU_UBWC_MODE;b->min_access_length=ACE6_GPU_MIN_ACCESS_LENGTH;b->highest_bank_bit=16;
    b->gmu_fw=image(fw.gmu,ACE6_GPU_FW_GMU_SHA256);b->sqe_fw=image(fw.sqe,ACE6_GPU_FW_SQE_SHA256);
    b->aqe_fw=image(fw.aqe,ACE6_GPU_FW_AQE_SHA256);b->zap_fw=image(fw.zap,ACE6_GPU_FW_ZAP_SHA256);
    Adreno830KnobDefaults(&b->knobs);
    b->knobs.stop=0;b->knobs.actlr=policy.smmu_actlr;
    return true;
}
