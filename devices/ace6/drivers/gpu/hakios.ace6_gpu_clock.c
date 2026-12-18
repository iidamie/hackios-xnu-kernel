#include <libkern/libkern.h>
/* SPDX-License-Identifier: MIT */
#ifndef SM8750_GPU_POWER_H
#define SM8750_GPU_POWER_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Cold power-up of the SM8750 (A830) GPU clock tree up to the point where the GMU
 * can be loaded: GCC GPU clocks, GPU_CC CX GDSC, GPU_CC_PLL0, the GMU and hub
 * RCGs and the GMU-side branches. GX power is left to the GMU.
 *
 * Register semantics follow Linux drivers/clk/qcom/gpucc-sm8750.c and
 * gcc-sm8750.c, as observed on PKX110 hardware:
 *  - critical CBCRs are only set, never read back (GPU_CC_CXO_AON_CLK reads
 *    0x80000000 after its enable bit is written);
 *  - a branch counts as on when CLK_OFF clears, when its NOC FSM reports ON
 *    (bits 30:28 == 2), or while it is in hardware clock gating (HW_CTL), e.g.
 *    gcc_gpu_gemnoc_gfx_clk reads 0x80000003 (clk_branch2_check_halt);
 *  - PLL and RCG state is read, but no step requires a write to read back
 *    except where Linux waits for the same bit.
 * The caller must already hold the cx.lvl and mx.lvl votes (>= LOW_SVS, the gpucc
 * required-opps) and map both blocks; GX belongs to the GMU. write32 must not
 * return before the store has completed (str + dsb sy on the Device mapping): the
 * sequence relies on it when it moves between GCC and GPU_CC. */

enum {Sm8750GpuGcc, Sm8750GpuGpuCc, Sm8750GpuBlocks};

typedef struct {
    void *cookie;
    int (*read32)(void *cookie, unsigned block, uint32_t offset, uint32_t *value);
    int (*write32)(void *cookie, unsigned block, uint32_t offset, uint32_t value);
    int (*delay_us)(void *cookie, unsigned microseconds);
} Sm8750GpuPowerIo;

typedef enum {
    Sm8750GpuPowerOk,
    Sm8750GpuPowerArgument,
    Sm8750GpuPowerIoError,
    Sm8750GpuPowerTimeout,
    Sm8750GpuPowerUnexpectedState,
} Sm8750GpuPowerStatus;

/* Steps, in order. The trace keeps the step and the last register touched, so a
 * failure can be shown as "step/block/offset/value" without any logging: on
 * UnexpectedState that is the first register found wrong, on IoError value is
 * 0xffffffff for a failed read. */
typedef enum {
    Sm8750GpuStepNone,
    Sm8750GpuStepGccAhb,
    Sm8750GpuStepResets,
    Sm8750GpuStepCxGdsc,
    Sm8750GpuStepGpll0,
    Sm8750GpuStepPll0,
    Sm8750GpuStepRcg,
    Sm8750GpuStepBranches,
    Sm8750GpuStepDone,
    Sm8750GpuStepOffBranches,
    Sm8750GpuStepOffRcg,
    Sm8750GpuStepOffPll0,
    Sm8750GpuStepOffGpll0,
    Sm8750GpuStepOffGdsc,
    Sm8750GpuStepOffDone,
} Sm8750GpuPowerStep;

/* Sm8750GpuPowerOff findings that do not stop the sequence (Linux only warns). */
enum {
    Sm8750GpuOffCxoStillOn = 1u << 0,       /* gpu_cc_cxo_clk kept CLK_OFF clear for 200 us */
    Sm8750GpuOffGmuRcgNotParked = 1u << 1,  /* UPDATE to XO did not latch within 500 us */
    Sm8750GpuOffHubRcgNotParked = 1u << 2,
    Sm8750GpuOffCxStillOn = 1u << 3,        /* CFG_GDSCR POWER_DOWN_COMPLETE clear: another voter keeps CX */
};

typedef struct {
    uint32_t step;
    uint32_t block;
    uint32_t offset;
    uint32_t value;
    uint32_t reads;
    uint32_t writes;
    uint32_t warnings;                      /* Sm8750GpuOff* bits */
} Sm8750GpuPowerTrace;

Sm8750GpuPowerStatus Sm8750GpuPowerOn(const Sm8750GpuPowerIo *io, Sm8750GpuPowerTrace *trace);

/* Reverse of Sm8750GpuPowerOn for slumber (design 4.2.3): branches off, both RCGs
 * parked on XO, PLL0 in standby with its configuration kept, the GPLL0 votes
 * dropped and the CX GDSC collapse requested. Votes are left to the caller, who
 * keeps them. Only register access failures stop it; see trace->warnings. A later
 * Sm8750GpuPowerOn brings everything back. */
Sm8750GpuPowerStatus Sm8750GpuPowerOff(const Sm8750GpuPowerIo *io, Sm8750GpuPowerTrace *trace);

#ifdef __cplusplus
}
#endif
#endif

/* SPDX-License-Identifier: MIT */
#ifndef ARM_SMMU_4K_H
#define ARM_SMMU_4K_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ArmSmmu4KSuccess = 0, ArmSmmu4KArgument, ArmSmmu4KBadRange,
    ArmSmmu4KOverlap, ArmSmmu4KCapacity, ArmSmmu4KBudget,
    ArmSmmu4KUnsupported, ArmSmmu4KStateMismatch,
    ArmSmmu4KIoError, ArmSmmu4KTimeout, ArmSmmu4KBusy, ArmSmmu4KFault
} ArmSmmu4KStatus;
typedef struct {
    unsigned input_bits;           /* 32..48, low-address TTBR0 profile. */
    unsigned output_bits;          /* 32,36,40,42,44,48. */
    uint64_t table_physical;        /* Caller-owned contiguous pool, aligned 4K. */
    size_t leaf_budget;            /* Explicit upper bound on mapping work. */
} ArmSmmu4KConfig;
enum {ArmSmmu4KRead=1,ArmSmmu4KWrite=2,ArmSmmu4KExecute=4,ArmSmmu4KPrivileged=8};
typedef struct {
    uint64_t iova, physical, bytes;
    unsigned permissions;          /* Read required; optional Write/Execute/Privileged. */
    unsigned writeback;            /* 0=normal NC, 1=normal WB/WA. */
    unsigned shareability;         /* 2=outer, 3=inner; explicit, no default. */
} ArmSmmu4KRange;
typedef struct {
    uint64_t root_physical;
    uint64_t mair;                 /* NC at index 0, WB/WA at index 1. */
    size_t table_pages, leaf_pages;
    unsigned start_level;
    unsigned upper_region;        /* 0=Build TTBR0, 1=BuildUpper TTBR1. */
} ArmSmmu4KResult;

/* Build inactive ARM LPAE stage-1 tables with ONLY 4K level-3 leaves.
 * Sorted disjoint low IOVA ranges; no sign extension or input conversion.
 * No resource may map the table pool. Conflicting cache/shareability/privilege
 * aliases refuse. Default 1/3 retains unprivileged PXN/UXN behavior. Execute
 * and Privileged explicitly describe DEVICE-stage1 accesses (e.g. firmware),
 * never CPU permissions or authorization to execute unauthenticated images.
 * All validation/capacity checks precede table writes. Failure zeros result
 * and leaves tables untouched. Success writes only result.table_pages pages.
 * Caller guarantees real accessible, disjoint storage, immutable inputs,
 * native-endian uint64_t table storage aligned to at least 8 bytes, actual
 * physical ownership and matching CPU attributes/cache maintenance.
 * NO MMIO, allocation, barriers, TLB operations or activation. This does NOT
 * prove hardware support, coherent walks or a live isolated GPU context. */
ArmSmmu4KStatus ArmSmmu4KBuild(const ArmSmmu4KConfig *config,
    const ArmSmmu4KRange *ranges, size_t range_count, uint64_t *tables,
    size_t table_capacity_pages, ArmSmmu4KResult *result);
/* Same native 4K format for TTBR1's upper, sign-extended address region.
 * IOVAs must already be in [2^64-2^input_bits,2^64); truncated low addresses
 * refuse. Uses the architectural partial-root index width. No lower-region
 * remapping, page-size conversion, MMIO or translation activation occurs. */
ArmSmmu4KStatus ArmSmmu4KBuildUpper(const ArmSmmu4KConfig *config,
    const ArmSmmu4KRange *ranges, size_t range_count, uint64_t *tables,
    size_t table_capacity_pages, ArmSmmu4KResult *result);
#ifdef __cplusplus
}
#endif
#endif

/* SPDX-License-Identifier: MIT */
#ifndef ARM_SMMU_4K_CONTEXT_H
#define ARM_SMMU_4K_CONTEXT_H
/* Native4K header inlined. */
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    /* A config/result pair from Build, BuildUpper or LivePrepare; NULL pair disables it.
     * A live arena may have zero mapped leaves while retaining its table topology.
     * Both enabled regions need distinct physical pools and equal OAS/MAIR.
     * The trusted caller retains actual pool ownership and immutable results. */
    const ArmSmmu4KConfig *lower, *upper;
    const ArmSmmu4KResult *lower_tables, *upper_tables;
    uint32_t id0, id2;       /* Raw SMMUv2 identification register values. */
    unsigned asid;          /* 0..65535, ownership managed by the caller. */
    unsigned coherent_walk; /* Explicit: 1=inner WBWA, 0=outer NC. */
    unsigned stall_on_fault, continue_after_fault; /* Each 0 or 1. */
} ArmSmmu4KContextConfig;
typedef struct {
    uint32_t cbar, cba2r, tcr, tcr2, mair0, mair1, sctlr, reserved_zero;
    uint64_t ttbr0, ttbr1;
} ArmSmmu4KContextImage;

/* Encode AArch64 stage1, stage2-bypass native4K SMMUv2 context registers.
 * Capability/width/result/refusal checks precede publishing an image. Failure
 * zeros it. Both TG0/TG1 select 4K even for a disabled region. No MMIO, power,
 * stream/context assignment, cache barriers, TLB operations or activation.
 * ID inputs are not proof that the caller read actual hardware. Inputs,
 * their pointed-to configs/results, and output must be disjoint and immutable
 * throughout the call; this is a trusted kernel integration boundary. */
ArmSmmu4KStatus ArmSmmu4KEncodeContext(const ArmSmmu4KContextConfig *,
    ArmSmmu4KContextImage *);
/* Compare all supplied readback fields with the freshly encoded expected
 * image. Caller must read real hardware and independently walk its actual
 * TTBR tables, verify ownership/coherency and handle faults/TLB lifetime.
 * Matching caller-supplied values alone never qualify an active GPU mapping. */
ArmSmmu4KStatus ArmSmmu4KValidateContextReadback(const ArmSmmu4KContextConfig *,
    const ArmSmmu4KContextImage *);
#ifdef __cplusplus
}
#endif
#endif

/* SPDX-License-Identifier: MIT */
#ifndef SM8750_SCM_H
#define SM8750_SCM_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Qualcomm secure channel manager (SCM) calls made by XNU at EL1, as Linux
 * drivers/firmware/qcom/qcom_scm-smc.c and qcom_scm.c make them (SMCCC, SMC64, SiP owner):
 *   x0 = function id, x1 = arginfo, x2..x5 = arguments; SMC #0; x0 = status, x1..x3 = results.
 *
 *  - INTERRUPTED (x0 = 1): reissue with x0 = 1, x1..x5 and x7 unchanged and x6 as returned
 *    (ARM_SMCCC_QUIRK_QCOM_A6 carries the session in x6).
 *  - WAITQ_SLEEP (x0 = 2, yielding calls): x1 = wait-queue context, x2 = call context. Wait until the
 *    TZ wait-queue interrupt (SPI 962 / INTID 994, edge) reports that context through the fast call
 *    GET_WQ_CTX, then continue with WAITQ_RESUME(call context). Without the interrupt, GET_WQ_CTX is
 *    polled every millisecond; with it, polling also starts once a wait has gone Sm8750ScmWaitqIrqGraceUs
 *    without our wake (an attached interrupt that is never delivered must not turn every wait into a
 *    timeout).
 *  - EBUSY (x0 = -12): release the lock, sleep 30 ms, reissue the request; at most 20 times.
 *  - Any other non-zero x0 is the request's error; x1 is the result of calls that return one (PAS).
 *    As in Linux, INTERRUPTED/WAITQ_SLEEP/EBUSY are compared as 64-bit values, but the final error code
 *    is the low 32 bits of x0 (qcom_scm_remap_error takes an int) and a PAS result is the low 32 bits
 *    of x1 (the PAS helpers return res.result[0] as an int).
 *
 * Yielding (standard) calls are serialised by the caller's lock and may sleep; interrupts stay enabled.
 * Fast calls take no lock and never sleep (usable from the interrupt handler). Every yielding request is
 * bounded by budget_us (default 1 s) and 10000 SMC instructions. The SMC instruction itself is an
 * injectable function, so the host tests drive every sequence; Sm8750ScmSmcInstruction is the real one. */

/* Function ids: ARM_SMCCC_CALL_VAL(type, SMC_64, OWNER_SIP, svc << 8 | cmd). */
#define SM8750_SCM_FID(fast, svc, cmd) \
    ((uint32_t)(((fast) ? 0x80000000u : 0u) | 0x40000000u | 0x02000000u | (((svc) & 0xffu) << 8) | ((cmd) & 0xffu)))
/* QCOM_SCM_ARGS: argument count in [3:0], the type of argument i in bits [5 + 2i : 4 + 2i]. */
#define SM8750_SCM_ARGS(count, t0, t1, t2, t3) \
    ((uint32_t)(((count) & 0xfu) | ((t0) & 3u) << 4 | ((t1) & 3u) << 6 | ((t2) & 3u) << 8 | ((t3) & 3u) << 10))

enum {
    Sm8750ScmVal = 0, Sm8750ScmRo = 1, Sm8750ScmRw = 2, Sm8750ScmBufVal = 3,       /* argument types */
    Sm8750ScmSvcBoot = 0x01, Sm8750ScmSvcPil = 0x02, Sm8750ScmSvcInfo = 0x06, Sm8750ScmSvcMp = 0x0c,
    Sm8750ScmSvcWaitq = 0x24, Sm8750ScmSvcGpu = 0x28,
    Sm8750ScmBootSetRemoteStateCmd = 0x0a,
    Sm8750ScmPasInitImageCmd = 0x01, Sm8750ScmPasMemSetupCmd = 0x02, Sm8750ScmPasAuthAndResetCmd = 0x05,
    Sm8750ScmPasIsSupportedCmd = 0x07, Sm8750ScmIsCallAvailCmd = 0x01, Sm8750ScmCpSmmuApertureCmd = 0x1b,
    Sm8750ScmWaitqResumeCmd = 0x02, Sm8750ScmWaitqGetWqCtxCmd = 0x03, Sm8750ScmWaitqGetInfoCmd = 0x04,
    Sm8750ScmGpuInitRegsCmd = 0x01,
    Sm8750ScmGpuPasId = 13,                                   /* GPU_PAS_ID (the ZAP shader) */
    Sm8750ScmZapShaderResume = 0,                             /* SCM_GPU_ZAP_SHADER_RESUME: SET_REMOTE_STATE state */
    /* gpu_req bits of GPU_INIT_REGS (include/linux/firmware/qcom/qcom_scm.h) */
    Sm8750ScmGpuAlwaysEn = 1u << 0, Sm8750ScmGpuBclEn = 1u << 1, Sm8750ScmGpuClxEn = 1u << 2,
    Sm8750ScmGpuTsenseEn = 1u << 3,
};
#define SM8750_SCM_GPU_INIT_REGS SM8750_SCM_FID(0, Sm8750ScmSvcGpu, Sm8750ScmGpuInitRegsCmd)          /* 0x42002801 */
#define SM8750_SCM_IS_CALL_AVAIL SM8750_SCM_FID(0, Sm8750ScmSvcInfo, Sm8750ScmIsCallAvailCmd)         /* 0x42000601 */
#define SM8750_SCM_CP_SMMU_APERTURE SM8750_SCM_FID(0, Sm8750ScmSvcMp, Sm8750ScmCpSmmuApertureCmd)     /* 0x42000c1b */
#define SM8750_SCM_PAS_INIT_IMAGE SM8750_SCM_FID(0, Sm8750ScmSvcPil, Sm8750ScmPasInitImageCmd)        /* 0x42000201 */
#define SM8750_SCM_PAS_MEM_SETUP SM8750_SCM_FID(0, Sm8750ScmSvcPil, Sm8750ScmPasMemSetupCmd)          /* 0x42000202 */
#define SM8750_SCM_PAS_AUTH_AND_RESET SM8750_SCM_FID(0, Sm8750ScmSvcPil, Sm8750ScmPasAuthAndResetCmd) /* 0x42000205 */
#define SM8750_SCM_PAS_IS_SUPPORTED SM8750_SCM_FID(0, Sm8750ScmSvcPil, Sm8750ScmPasIsSupportedCmd)    /* 0x42000207 */
#define SM8750_SCM_SET_REMOTE_STATE SM8750_SCM_FID(0, Sm8750ScmSvcBoot, Sm8750ScmBootSetRemoteStateCmd) /* 0x4200010a */
#define SM8750_SCM_WAITQ_RESUME SM8750_SCM_FID(0, Sm8750ScmSvcWaitq, Sm8750ScmWaitqResumeCmd)         /* 0x42002402 */
#define SM8750_SCM_WAITQ_GET_WQ_CTX SM8750_SCM_FID(1, Sm8750ScmSvcWaitq, Sm8750ScmWaitqGetWqCtxCmd)   /* 0xc2002403 */
#define SM8750_SCM_WAITQ_GET_INFO SM8750_SCM_FID(1, Sm8750ScmSvcWaitq, Sm8750ScmWaitqGetInfoCmd)      /* 0xc2002404 */

/* x0 values of the secure world (drivers/firmware/qcom/qcom_scm.h). */
enum {
    Sm8750ScmX0Ok = 0,
    Sm8750ScmX0Interrupted = 1,
    Sm8750ScmX0WaitqSleep = 2,
    Sm8750ScmX0Error = -1,
    Sm8750ScmX0InvalidArg = -2,
    Sm8750ScmX0InvalidAddr = -3,
    Sm8750ScmX0NotSupported = -4,
    Sm8750ScmX0NoMemory = -5,
    Sm8750ScmX0Busy = -12,
};
/* GET_WQ_CTX flags (QCOM_SMC_WAITQ_FLAG_WAKE_ONE / _WAKE_ALL). */
enum { Sm8750ScmWakeOne = 1u << 0, Sm8750ScmWakeAll = 1u << 1 };

enum {
    Sm8750ScmDefaultBudgetUs = 1000000,     /* per yielding request, EBUSY sleeps included */
    Sm8750ScmBusyRetries = 20,
    Sm8750ScmBusySleepUs = 30000,
    Sm8750ScmWaitqPollUs = 1000,
    Sm8750ScmWaitqIrqGraceUs = 10000,       /* interrupt mode: poll GET_WQ_CTX too once a wait is this old */
    Sm8750ScmMaxCalls = 10000,              /* SMC instructions per request */
    Sm8750ScmFastMaxCalls = 64,             /* fast calls: INTERRUPTED resumes are not expected */
    Sm8750ScmWaitqContexts = 16,            /* DT qcom,max-queues = 2 on PKX110 */
    Sm8750ScmIrqMaxContexts = 16,           /* GET_WQ_CTX rounds per interrupt (more_pending) */
    Sm8750ScmHistoryDepth = 8,
};

typedef struct {
    void *cookie;
    /* One SMC: regs[0..7] hold x0..x7 on entry and on return. Nonzero only if the call could not be issued
     * at all (host models); the kernel passes Sm8750ScmSmcInstruction. */
    int (*smc)(void *cookie, uint64_t regs[8]);
    uint64_t (*now_us)(void *cookie);                       /* monotonic */
    void (*sleep_us)(void *cookie, uint32_t microseconds);  /* blocks; WAITQ polling calls it with the lock held */
    /* Optional mutex around yielding calls (NULL: the caller serialises all SCM use). The holder may sleep
     * (WAITQ). */
    void (*lock)(void *cookie);
    void (*unlock)(void *cookie);
    /* Optional, needed once the wait-queue interrupt is attached: block until wake(event) or timeout
     * (assert_wait_timeout + thread_block / thread_wakeup). A lost wakeup only costs one timeout slice. */
    void (*wait)(void *cookie, const void *event, uint32_t timeout_us);
    void (*wake)(void *cookie, const void *event);
} Sm8750ScmOps;

typedef enum {
    Sm8750ScmOk,
    Sm8750ScmArgument,        /* bad parameters, missing ops, wrong call type for the entry point */
    Sm8750ScmIoError,         /* the smc op refused (host models only) */
    Sm8750ScmError,           /* the secure world returned an error in x0 (see x0) */
    Sm8750ScmBusy,            /* still EBUSY after the retries or the budget */
    Sm8750ScmTimeout,         /* budget or call limit reached while INTERRUPTED or in WAITQ */
    Sm8750ScmResultError,     /* x0 == 0 but the call's result in x1 is not (PAS) */
    Sm8750ScmWaitqError,      /* WAITQ_SLEEP with a bad context, or WAITQ_SLEEP from a fast call */
} Sm8750ScmStatus;

/* Outcome of one request; kept for the status block (x0/x1/calls/wq of the S2 and S7 rows). */
typedef struct {
    uint32_t fid, arginfo;
    uint64_t args[4];
    int64_t x0;                 /* final status from the secure world */
    uint64_t x1, x2, x3;        /* final results */
    uint32_t calls;             /* SMC instructions: resumes, WAITQ resumes and GET_WQ_CTX polls included */
    uint32_t interrupted;       /* INTERRUPTED continuations */
    uint32_t waitq;             /* WAITQ_SLEEP returns */
    uint32_t busy;              /* EBUSY retries (sleeps) */
    uint32_t wq_ctx, call_ctx;  /* the last WAITQ_SLEEP's contexts */
    uint32_t elapsed_us;
    int32_t status;             /* Sm8750ScmStatus */
} Sm8750SmcResult;

/* Probe bits (Sm8750ScmProbeGpu). */
enum {
    Sm8750ScmHasGpuInitRegs = 1u << 0,      /* 0x2801 */
    Sm8750ScmHasCpAperture = 1u << 1,       /* 0x0c1b */
    Sm8750ScmHasPasIsSupported = 1u << 2,   /* 0x0207 */
    Sm8750ScmProbed = 1u << 8,              /* every probe got an answer (x0 == 0) */
};

typedef struct {
    const Sm8750ScmOps *ops;
    uint32_t budget_us;                     /* per yielding request; 0 = Sm8750ScmDefaultBudgetUs */
    uint32_t irq_attached;                  /* Sm8750ScmSetIrqAttached */
    /* Wait-queue bookkeeping, updated with atomics by the interrupt handler or by GET_WQ_CTX polls. */
    uint32_t wakes[Sm8750ScmWaitqContexts];  /* wakes reported per wait-queue context */
    uint32_t irqs;                           /* wait-queue interrupts taken */
    uint32_t wq_errors, wq_bad_flags, wq_bad_ctx;
    int64_t wq_last_x0;                      /* last failing GET_WQ_CTX status */
    /* Written with the lock held. polls: GET_WQ_CTX polls of waiting threads; irq_fallbacks: interrupt-mode
     * waits that reached Sm8750ScmWaitqIrqGraceUs and polled as well (994 did not wake them in time: either
     * a long wait or an interrupt that is not delivered; irqs tells which). */
    uint32_t requests, smcs, polls, irq_fallbacks;
    uint32_t available;                     /* Sm8750ScmHas* | Sm8750ScmProbed from the last Sm8750ScmProbeGpu */
    Sm8750SmcResult last;
    Sm8750SmcResult history[Sm8750ScmHistoryDepth];
    uint32_t history_count;                 /* entries ever recorded; history[(n - 1) % depth] is the latest */
} Sm8750Scm;

void Sm8750ScmInit(Sm8750Scm *scm, const Sm8750ScmOps *ops);
/* Call once armcpu_spi_attach(994, edge, Sm8750ScmWaitqIrq, scm, ...) succeeded. */
void Sm8750ScmSetIrqAttached(Sm8750Scm *scm, int attached);

/* A yielding (standard) call: fid bit 31 clear, at most 4 arguments. Ok means x0 == 0; out may be NULL.
 * Busy: x0[31:0] is EBUSY after the retries; Error: any other nonzero x0. */
Sm8750ScmStatus Sm8750ScmCall(Sm8750Scm *scm, uint32_t fid, uint32_t arginfo, const uint64_t args[4],
                              Sm8750SmcResult *out);
/* A fast (atomic) call: fid bit 31 set. No lock, no sleep, not recorded in the history. */
Sm8750ScmStatus Sm8750ScmFastCall(Sm8750Scm *scm, uint32_t fid, uint32_t arginfo, const uint64_t args[4],
                                  Sm8750SmcResult *out);

/* INFO_IS_CALL_AVAIL(svc, cmd): *available = x0 == 0 && x1 != 0. */
Sm8750ScmStatus Sm8750ScmIsAvailable(Sm8750Scm *scm, uint32_t svc, uint32_t cmd, int *available, Sm8750SmcResult *out);
/* Probes GPU_INIT_REGS, CP_SMMU_APERTURE_ID and PAS_IS_SUPPORTED; *mask = Sm8750ScmHas* | Sm8750ScmProbed. */
Sm8750ScmStatus Sm8750ScmProbeGpu(Sm8750Scm *scm, uint32_t *mask);
/* WAITQ_GET_INFO (fast): queue count (x1[7:0]) and the wait-queue interrupt as a GIC INTID (x2[15:0]). */
Sm8750ScmStatus Sm8750ScmWaitqInfo(Sm8750Scm *scm, uint32_t *queues, uint32_t *intid, Sm8750SmcResult *out);

/* GPU_INIT_REGS(gpu_req), PKX110: ALWAYS_EN | TSENSE_EN. Ok for x0 == 0 and, as KGSL
 * gen8_scm_gpu_init_cx_regs does, for x0[31:0] == -4 (-EOPNOTSUPP after qcom_scm_remap_error); x1 is not
 * looked at. */
Sm8750ScmStatus Sm8750ScmGpuInitRegs(Sm8750Scm *scm, uint32_t gpu_req, Sm8750SmcResult *out);
/* CP_SMMU_APERTURE_ID for a context bank (qcom_scm_set_gpu_smmu_aperture): Ok for x0 == 0. */
Sm8750ScmStatus Sm8750ScmSetGpuSmmuAperture(Sm8750Scm *scm, uint32_t context_bank, Sm8750SmcResult *out);
/* PAS_IS_SUPPORTED(pas_id): *supported = x0 == 0 && x1 != 0. */
Sm8750ScmStatus Sm8750ScmPasIsSupported(Sm8750Scm *scm, uint32_t pas_id, int *supported, Sm8750SmcResult *out);
/* Peripheral authentication service as the ZAP loader (pas_id 13) needs it: metadata (4 KiB aligned,
 * physically contiguous), the relocatable region (0x9B09A000, 0x1000), authenticate and reset.
 * Ok only for x0 == 0 && x1[31:0] == 0 (Linux "ret ? : res.result[0]", returned as an int). */
Sm8750ScmStatus Sm8750ScmPasInitImage(Sm8750Scm *scm, uint32_t pas_id, uint64_t metadata_phys, Sm8750SmcResult *out);
Sm8750ScmStatus Sm8750ScmPasMemSetup(Sm8750Scm *scm, uint32_t pas_id, uint64_t phys, uint64_t bytes,
                                     Sm8750SmcResult *out);
Sm8750ScmStatus Sm8750ScmPasAuthAndReset(Sm8750Scm *scm, uint32_t pas_id, Sm8750SmcResult *out);
/* qcom_scm_set_remote_state(state, pas_id): BOOT_SET_REMOTE_STATE, ARGS(2) = {state, pas_id}; Ok only for x0 == 0 &&
 * x1[31:0] == 0 (Linux "ret ? : res.result[0]"). State Sm8750ScmZapShaderResume (0) re-initialises an already
 * authenticated ZAP shader (Linux a5xx_zap_shader_resume); the A830 driver uses it only to resume the ZAP after a
 * power collapse that lost its state (ARCHITECTURE 4.17 P1), never for the first load. */
Sm8750ScmStatus Sm8750ScmPasSetRemoteState(Sm8750Scm *scm, uint32_t state, uint32_t pas_id, Sm8750SmcResult *out);

/* The wait-queue interrupt handler (context = the Sm8750Scm). Primary interrupt context: GET_WQ_CTX fast
 * calls until no wake is pending, then one wake(). Edge-triggered, nothing to clear. */
void Sm8750ScmWaitqIrq(void *context);

#if defined(__aarch64__)
/* SMC #0 with x0..x7 in and out; x8..x17 clobbered (SMCCC). */
int Sm8750ScmSmcInstruction(void *cookie, uint64_t regs[8]);
#endif

#ifdef __cplusplus
}
#endif
#endif

/* SPDX-License-Identifier: MIT */

#include <stdint.h>
enum {Ace6GccMask=0x18000u,Ace6GccLockTries=5000,Ace6GccReadbackTries=100};
enum {Ace6GccOk,Ace6GccArgument=-1,Ace6GccBusy=-2,Ace6GccIo=-3,Ace6GccReadback=-4,
      Ace6GccQuarantined=-5,Ace6GccClosed=-6,Ace6GccContext=-7,Ace6GccOwnerLost=-8};
typedef struct {
    void *cookie;uintptr_t domain;
    int (*thread_ok)(void *);
    int (*try_lock)(void *);
    int (*unlock)(void *);
    int (*read)(void *,uint32_t *);
    int (*write)(void *,uint32_t);
    int (*wait)(void *,unsigned);
} Ace6GccVoteOps;
typedef struct {
    uint32_t phase,sequence,closing,active,owned,borrowed,last_owned,last_borrowed;
    uint32_t before,on,after,valid,last_read,reads,writes,locks,busy,waits,quarantines,unrelated_changes;
    int last;
    uintptr_t domain; /* operation-owned, never exposed by the status query */
} Ace6GccVoteLease;
#define A6G_GET(s,f) __atomic_load_n(&(s)->f,__ATOMIC_ACQUIRE)
#define A6G_SET(s,f,v) __atomic_store_n(&(s)->f,(v),__ATOMIC_RELEASE)
#define A6G_INC(s,f) __atomic_fetch_add(&(s)->f,1,__ATOMIC_RELAXED)
static __attribute__((unused)) inline int Ace6GccCanReturn(const Ace6GccVoteLease *s){return !A6G_GET(s,phase)&&!A6G_GET(s,active);}
static __attribute__((unused)) inline int Ace6GccPrepareReturn(Ace6GccVoteLease *s){A6G_SET(s,closing,1);return Ace6GccCanReturn(s);}
static __attribute__((unused)) inline int Ace6GccObserve(Ace6GccVoteLease *s,const Ace6GccVoteOps *ops,uint32_t *value)
{
    A6G_INC(s,reads);if(ops->read(ops->cookie,value))return Ace6GccIo;
    A6G_SET(s,last_read,*value);return *value==UINT32_MAX?Ace6GccIo:Ace6GccOk;
}
static __attribute__((unused)) inline int Ace6GccVerify(Ace6GccVoteLease *s,const Ace6GccVoteOps *ops,uint32_t mask,uint32_t desired,uint32_t *seen)
{
    for(unsigned n=0;n<Ace6GccReadbackTries;++n){
        const int rc=Ace6GccObserve(s,ops,seen);if(rc)return rc;
        if((*seen&mask)==desired)return Ace6GccOk;
        if(ops->wait(ops->cookie,1))return Ace6GccIo;
    }return Ace6GccReadback;
}
static __attribute__((unused)) inline int Ace6GccVote(Ace6GccVoteLease *s,const Ace6GccVoteOps *ops,uint32_t requested)
{
    if(!s||!ops||!ops->domain||!ops->thread_ok||!ops->try_lock||!ops->unlock||!ops->read||!ops->write||!ops->wait||
       (requested&&requested!=Ace6GccMask))return Ace6GccArgument;
    if(!ops->thread_ok(ops->cookie))return Ace6GccContext;
    if(requested&&A6G_GET(s,closing))return Ace6GccClosed;
    uint32_t idle=0;
    if(!__atomic_compare_exchange_n(&s->phase,&idle,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
        return idle==2?Ace6GccQuarantined:Ace6GccBusy;
    A6G_INC(s,sequence);
    int rc=Ace6GccOk,locked=0,retain=0;uint32_t current=0,seen=0;
    if(requested&&A6G_GET(s,closing)){rc=Ace6GccClosed;goto done;}
    if(A6G_GET(s,active)&&s->domain!=ops->domain){rc=Ace6GccArgument;goto done;}
    if(!requested&&!A6G_GET(s,active))goto done;
    for(unsigned n=0;n<Ace6GccLockTries;++n){
        if(ops->try_lock(ops->cookie)){locked=1;A6G_INC(s,locks);break;}
        A6G_INC(s,waits);if(ops->wait(ops->cookie,10)){rc=Ace6GccIo;retain=A6G_GET(s,active)!=0;goto done;}
    }
    if(!locked){A6G_INC(s,busy);rc=Ace6GccBusy;goto done;}
    if(requested&&A6G_GET(s,closing)){rc=Ace6GccClosed;goto done;}
    rc=Ace6GccObserve(s,ops,&current);
    if(rc){retain=A6G_GET(s,active)!=0;goto done;}
    if(requested){
        if(A6G_GET(s,active)){
            if((current&Ace6GccMask)!=Ace6GccMask){rc=Ace6GccReadback;retain=1;}
            goto done; /* idempotent while this session owns the request */
        }
        A6G_SET(s,before,current);A6G_SET(s,valid,1);
        A6G_SET(s,owned,Ace6GccMask&~current);A6G_SET(s,borrowed,current&Ace6GccMask);
        A6G_SET(s,last_owned,A6G_GET(s,owned));A6G_SET(s,last_borrowed,A6G_GET(s,borrowed));
        s->domain=ops->domain;A6G_SET(s,active,1);
        seen=current;
        if(A6G_GET(s,owned)){
            A6G_INC(s,writes);
            if(ops->write(ops->cookie,current|Ace6GccMask)){rc=Ace6GccIo;retain=1;goto done;}
            rc=Ace6GccVerify(s,ops,Ace6GccMask,Ace6GccMask,&seen);
            if(rc){retain=1;goto done;}
        }
        A6G_SET(s,on,seen);__atomic_fetch_or(&s->valid,2,__ATOMIC_RELEASE);
    }else{
        const uint32_t owned=A6G_GET(s,owned);
        seen=current;
        if(current&owned){
            A6G_INC(s,writes);
            if(ops->write(ops->cookie,current&~owned)){rc=Ace6GccIo;retain=1;goto done;}
            rc=Ace6GccVerify(s,ops,owned,0,&seen);
            if(rc){retain=1;goto done;}
        }
        A6G_SET(s,after,seen);__atomic_fetch_or(&s->valid,4,__ATOMIC_RELEASE);
        A6G_SET(s,active,0);A6G_SET(s,owned,0);A6G_SET(s,borrowed,0);s->domain=0;
    }
    if((seen^current)&~Ace6GccMask)A6G_INC(s,unrelated_changes);
done:
    if(locked&&!ops->unlock(ops->cookie)){rc=Ace6GccOwnerLost;retain=1;}
    if(retain)A6G_INC(s,quarantines);
    A6G_SET(s,last,rc);A6G_SET(s,phase,retain?2u:0u);A6G_INC(s,sequence);
    return rc;
}
/* Atomic fields plus the sequence exclude mixed USB snapshots without
 * taking the operation lease or temporarily blocking loader return. */
static __attribute__((unused)) inline int Ace6GccSnapshot(const Ace6GccVoteLease *s,unsigned page,uint32_t out[7])
{
    if(!s||!out||page>3)return 0;
    uint32_t seq=A6G_GET(s,sequence);if((seq&1)||A6G_GET(s,phase)==1)return 0;
    if(page==0){out[0]=A6G_GET(s,phase);out[1]=A6G_GET(s,active);out[2]=A6G_GET(s,owned);out[3]=A6G_GET(s,borrowed);out[4]=(uint32_t)A6G_GET(s,last);out[5]=A6G_GET(s,closing);out[6]=0;}
    if(page==1){out[0]=A6G_GET(s,before);out[1]=A6G_GET(s,on);out[2]=A6G_GET(s,after);out[3]=A6G_GET(s,valid);out[4]=A6G_GET(s,writes);out[5]=A6G_GET(s,reads);out[6]=0;}
    if(page==2){out[0]=A6G_GET(s,last_owned);out[1]=A6G_GET(s,last_borrowed);out[2]=A6G_GET(s,locks);out[3]=A6G_GET(s,busy);out[4]=A6G_GET(s,quarantines);out[5]=A6G_GET(s,unrelated_changes);out[6]=0;}
    if(page==3){out[0]=A6G_GET(s,waits);out[1]=seq;out[2]=A6G_GET(s,last_read);out[3]=A6G_GET(s,valid);out[4]=0;out[5]=0;out[6]=0;}
    return seq==A6G_GET(s,sequence);
}

/* SPDX-License-Identifier: MIT */

#include <stdint.h>
#ifdef KERNEL
#include <libkern/libkern.h>
#else
#include <stdio.h>
#endif
static __attribute__((unused)) inline int Ace6GccQueryFormat(unsigned page,const uint32_t v[7],char *out,unsigned bytes)
{
    if(!v||!out||!bytes||bytes>56||page>3)return 0;
    int n=-1;
    if(page==0)n=snprintf(out,bytes,"p=%u h=%u own=%x bor=%x rc=%d c=%u",v[0],v[1],v[2],v[3],(int32_t)v[4],v[5]);
    if(page==1)n=snprintf(out,bytes,"b=%x on=%x off=%x v=%x w=%x",v[0],v[1],v[2],v[3],v[4]);
    if(page==2)n=snprintf(out,bytes,"add=%x bor=%x l=%x b=%x q=%x",v[0],v[1],v[2],v[3],v[4]);
    if(page==3)n=snprintf(out,bytes,"peer=%x waits=%x seq=%x r=%x",v[4],v[0],v[1],v[2]);
    return n>=0&&(unsigned)n<bytes;
}

/* SPDX-License-Identifier: MIT */

#include <stdint.h>
#include <stddef.h>
#include <string.h>
/* ml_io_map rounds its allocation to PAGE_SIZE; ml_io_unmap does not.
 * Keep allocator coordinates separate from the logical register window. */
typedef struct {
    uint64_t physical_base,span,offset,logical_bytes,page_bytes;
    uintptr_t base,address;
    uint32_t active,maps,releases,errors;
} Ace6IoWindow;
typedef struct {
    void *cookie;
    uintptr_t (*allocate)(void *,uint64_t,uint64_t);
    int (*release)(void *,uintptr_t,uint64_t);
} Ace6IoWindowOps;
static __attribute__((unused)) inline uintptr_t Ace6IoWindowOpen(Ace6IoWindow *w,const Ace6IoWindowOps *ops,
                                       uint64_t physical,uint64_t bytes,uint64_t page)
{
    if(!w)return 0;
    if(w->active||!ops||!ops->allocate||!ops->release||!physical||!bytes||page<4096||(page&(page-1))||
       physical>UINT64_MAX-bytes){w->errors++;return 0;}
    const uint64_t mask=page-1,offset=physical&mask;
    if(bytes>UINT64_MAX-offset||bytes+offset>UINT64_MAX-mask){w->errors++;return 0;}
    const uint64_t span=(bytes+offset+mask)&~mask,base=physical&~mask;
    if(!span||base>UINT64_MAX-span){w->errors++;return 0;}
    w->physical_base=base;w->span=span;w->offset=offset;w->logical_bytes=bytes;w->page_bytes=page;
    w->base=ops->allocate(ops->cookie,base,span);
    if(!w->base)return 0;
    w->active=1;w->maps++;
    if((w->base&mask)||offset>UINTPTR_MAX-w->base){w->errors++;return 0;}
    w->address=w->base+(uintptr_t)offset;
    return w->address;
}
static __attribute__((unused)) inline int Ace6IoWindowClose(Ace6IoWindow *w,const Ace6IoWindowOps *ops,uintptr_t address,uint64_t logical_bytes)
{
    if(!w)return 0;
    if(!ops||!ops->release||!w->active||address!=w->address||logical_bytes!=w->logical_bytes||
       (w->base&(w->page_bytes-1))||(w->span&(w->page_bytes-1))){w->errors++;return 0;}
    if(ops->release(ops->cookie,w->base,w->span)){w->errors++;return 0;}
    w->active=0;w->releases++;return 1;
}

/* SPDX-License-Identifier: MIT */

#include <stdint.h>
/* Cold CX-domain substage. Register facts/ordering: pinned MIT
 * Sm8750GpuPower.c. This interface cannot change a reset, PLL, RCG or branch.
 * Phase 1 is a live request lease, 2 quarantined, 3 an operation in progress. */
enum {Ace6CxOk,Ace6CxArgument=-1,Ace6CxBusy=-2,Ace6CxIo=-3,
      Ace6CxPrerequisite=-4,Ace6CxTimeout=-5,Ace6CxRestore=-6,Ace6CxClosed=-7,Ace6CxQuarantine=-8};
enum {Ace6CxGcc, Ace6CxGpuCc, Ace6CxMask=0xfff807u,Ace6CxOnMask=0xfff007u,
      Ace6CxOnValue=0x228000u,Ace6CxPollUs=2000};
typedef struct {
    void *cookie;uintptr_t domain;
    int (*thread_ok)(void *);
    int (*read)(void *,unsigned,uint32_t,uint32_t *);
    int (*write)(void *,unsigned,uint32_t,uint32_t,uint32_t);
    int (*delay)(void *,unsigned);
} Ace6CxOps;
typedef struct {
    uint32_t phase,closing,owned,last_owned,borrowed,valid,restored;
    uint32_t before,on,after,hw_before,hw_on,cfg_after,ahb,cx_reset,gmu_reset,pll_mode,pll_opmode;
    uint32_t reads,writes,polls,delays,power_on_seen,quarantines;
    int last;uintptr_t domain;
} Ace6CxLease;
static __attribute__((unused)) inline int Ace6CxCanReturn(const Ace6CxLease *s){return !__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);}
static __attribute__((unused)) inline int Ace6CxPrepareReturn(Ace6CxLease *s){__atomic_store_n(&s->closing,1,__ATOMIC_RELEASE);return Ace6CxCanReturn(s);}
static __attribute__((unused)) inline int Ace6CxOpsValid(const Ace6CxOps *o){return o&&o->domain&&o->thread_ok&&o->read&&o->write&&o->delay;}
static __attribute__((unused)) inline int Ace6CxRead(Ace6CxLease *s,const Ace6CxOps *o,unsigned b,uint32_t off,uint32_t *v)
{
    s->reads++;if(o->read(o->cookie,b,off,v)||*v==UINT32_MAX)return Ace6CxIo;return 0;
}
static __attribute__((unused)) inline int Ace6CxDelay(Ace6CxLease *s,const Ace6CxOps *o,unsigned us)
{s->delays++;return o->delay(o->cookie,us)?Ace6CxIo:0;}
static __attribute__((unused)) inline int Ace6CxChange(Ace6CxLease *s,const Ace6CxOps *o,uint32_t mask,uint32_t value)
{
    uint32_t current;int rc=Ace6CxRead(s,o,Ace6CxGpuCc,0x9080,&current);if(rc)return rc;
    const uint32_t desired=(current&~mask)|(value&mask),changed=(current^desired)&mask;
    if(!changed)return 0;
    /* Journal before a possibly effective failed write. Only changed request
     * fields are ours to restore; all effective/status and unrelated bits stay live. */
    s->owned|=changed;s->last_owned=s->owned;s->writes++;
    return o->write(o->cookie,Ace6CxGpuCc,0x9080,changed,desired)?Ace6CxIo:0;
}
static __attribute__((unused)) inline int Ace6CxAcquire(Ace6CxLease *s,const Ace6CxOps *o,int rails_ready)
{
    if(!s||!Ace6CxOpsValid(o))return Ace6CxArgument;
    if(!rails_ready||!o->thread_ok(o->cookie))return Ace6CxPrerequisite;
    if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE))return Ace6CxClosed;
    uint32_t idle=0;
    if(!__atomic_compare_exchange_n(&s->phase,&idle,3,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return idle==2?Ace6CxQuarantine:Ace6CxBusy;
    int rc=Ace6CxOk;
    s->domain=0;s->owned=0;s->last_owned=0;s->borrowed=0;s->valid=0;s->restored=0;
    s->before=s->on=s->after=s->hw_before=s->hw_on=s->cfg_after=s->power_on_seen=0;
    if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE)){rc=Ace6CxClosed;goto done;}
    if((rc=Ace6CxRead(s,o,Ace6CxGcc,0x71004,&s->ahb)))goto done;
    if(!(s->ahb&1u)){rc=Ace6CxPrerequisite;goto done;}
    if((rc=Ace6CxRead(s,o,Ace6CxGpuCc,0x907c,&s->cx_reset))||
       (rc=Ace6CxRead(s,o,Ace6CxGpuCc,0x9314,&s->gmu_reset))||
       (rc=Ace6CxRead(s,o,Ace6CxGpuCc,0,&s->pll_mode))||
       (rc=Ace6CxRead(s,o,Ace6CxGpuCc,4,&s->pll_opmode)))goto done;
    /* A cold diagnostic must not disturb a running PLL or assert/deassert
     * inherited resets. A later complete clock stage owns those separately. */
    if((s->cx_reset&1u)||(s->gmu_reset&1u)||(s->pll_mode&1u)||s->pll_opmode){rc=Ace6CxPrerequisite;goto done;}
    if((rc=Ace6CxRead(s,o,Ace6CxGpuCc,0x9080,&s->before))||
       (rc=Ace6CxRead(s,o,Ace6CxGpuCc,0x9094,&s->hw_before)))goto done;
    s->valid=1;s->domain=o->domain;s->borrowed=!(s->before&1u);
    if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE)){rc=Ace6CxClosed;s->domain=0;goto done;}
    if(!s->borrowed&&(rc=Ace6CxChange(s,o,Ace6CxOnMask,Ace6CxOnValue)))goto done;
    if((rc=Ace6CxDelay(s,o,1)))goto done;
    for(unsigned spent=0;;++spent){
        s->polls++;if((rc=Ace6CxRead(s,o,Ace6CxGpuCc,0x9094,&s->hw_on)))goto done;
        if(s->hw_on&0x80000000u){s->power_on_seen=1;break;}
        if(spent==Ace6CxPollUs){rc=Ace6CxTimeout;goto done;}
        if((rc=Ace6CxDelay(s,o,1)))goto done;
    }
    if((rc=Ace6CxDelay(s,o,1)))goto done;
    if(!s->borrowed&&(rc=Ace6CxChange(s,o,0x800,0x800)))goto done;
    if((rc=Ace6CxRead(s,o,Ace6CxGpuCc,0x9080,&s->on)))goto done;
    s->valid|=2;
done:
    s->last=rc;
    __atomic_store_n(&s->phase,s->domain?1u:0u,__ATOMIC_RELEASE);return rc;
}
static __attribute__((unused)) inline int Ace6CxRelease(Ace6CxLease *s,const Ace6CxOps *o)
{
    if(!s||!Ace6CxOpsValid(o)||!o->thread_ok(o->cookie))return Ace6CxArgument;
    uint32_t phase=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);
    if(!phase)return 0;
    if(phase==2)return Ace6CxQuarantine;
    if(phase!=1)return Ace6CxBusy;
    if(!__atomic_compare_exchange_n(&s->phase,&phase,3,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return Ace6CxBusy;
    if(s->domain!=o->domain){__atomic_store_n(&s->phase,1,__ATOMIC_RELEASE);return Ace6CxBusy;}
    int rc=0;uint32_t current=0;
    if(s->owned){
        if((rc=Ace6CxRead(s,o,Ace6CxGpuCc,0x9080,&current)))goto done;
        const uint32_t desired=(current&~s->owned)|(s->before&s->owned);
        if(current!=desired){s->writes++;if(o->write(o->cookie,Ace6CxGpuCc,0x9080,s->owned,desired)){rc=Ace6CxIo;goto done;}}
        /* A votable domain need not turn physically off if another voter
         * keeps it on. Restore our request and delay, never demand OFF. */
        if((rc=Ace6CxDelay(s,o,500)))goto done;
    }
    if((rc=Ace6CxRead(s,o,Ace6CxGpuCc,0x9080,&s->after)))goto done;
    if(((s->after^s->before)&s->owned)){rc=Ace6CxRestore;goto done;}
    if((rc=Ace6CxRead(s,o,Ace6CxGpuCc,0x9084,&s->cfg_after)))goto done;
    s->valid|=4;s->restored=1;s->owned=0;s->domain=0;
done:
    s->last=rc;if(rc)s->quarantines++;
    __atomic_store_n(&s->phase,rc?2u:0u,__ATOMIC_RELEASE);return rc;
}

/* SPDX-License-Identifier: MIT */

#include <stdint.h>
#include <string.h>
/* Include Sm8750GpuPower.h first. The pinned PowerOn/PowerOff bodies run
 * through this ownership adapter; CX stays leased by the caller throughout. */
enum {A6TreePll,A6TreeCmd,A6TreeCfg,A6TreeBranch,A6TreeCritical};
typedef struct {unsigned block;uint32_t offset,mask,kind;} Ace6TreeField;
static const Ace6TreeField Ace6TreeFields[]={
 {1,0,5,A6TreePll},{1,4,UINT32_MAX,A6TreePll},
 {1,0x10,UINT32_MAX,A6TreePll},{1,0x14,UINT32_MAX,A6TreePll},
 {1,0x18,UINT32_MAX,A6TreePll},{1,0x1c,UINT32_MAX,A6TreePll},
 {1,0x20,UINT32_MAX,A6TreePll},{1,0x24,UINT32_MAX,A6TreePll},{1,0x28,UINT32_MAX,A6TreePll},
 {1,0x9318,3,A6TreeCmd},{1,0x931c,0x10371f,A6TreeCfg},
 {1,0x93ec,3,A6TreeCmd},{1,0x93f0,0x10371f,A6TreeCfg},
 {1,0x9004,1,A6TreeCritical},{1,0x9008,1,A6TreeCritical},{1,0x9064,1,A6TreeCritical},
 {1,0x90cc,1,A6TreeCritical},{1,0x93a4,1,A6TreeCritical},{1,0x93a8,1,A6TreeCritical},
 {1,0x90bc,1,A6TreeBranch},{1,0x9010,1,A6TreeBranch},{1,0x90d4,1,A6TreeBranch},
 {1,0x90e4,1,A6TreeBranch},{1,0x93e8,1,A6TreeBranch},{1,0x90e8,1,A6TreeBranch},
 {1,0x7000,1,A6TreeBranch},{0,0x71150,1,A6TreeBranch},{0,0x71010,1,A6TreeBranch}
};
enum {Ace6TreeCount=sizeof Ace6TreeFields/sizeof Ace6TreeFields[0],Ace6TreeArgument=-1,
 Ace6TreeBusy=-2,Ace6TreeIo=-3,Ace6TreePrerequisite=-4,Ace6TreeRestore=-5,Ace6TreeQuarantine=-6,Ace6TreeClosed=-7};
typedef struct {
 void *cookie;uintptr_t domain;const Sm8750GpuPowerIo *base;
 int (*thread_ok)(void *);int (*gpll_idle)(void *);
 Sm8750GpuPowerStatus (*power_on)(const Sm8750GpuPowerIo *,Sm8750GpuPowerTrace *);
 Sm8750GpuPowerStatus (*power_off)(const Sm8750GpuPowerIo *,Sm8750GpuPowerTrace *);
} Ace6TreeOps;
typedef struct {
 uint32_t phase,closing,cleaning,started,dirty,borrowed_branches,retained_critical,parked,pending;
 uint32_t before[Ace6TreeCount],cfg_seen[2],reads,writes,denied,polls,restored,quarantines,cx_delegated;
 uint32_t last_block,last_offset,last_value,on_pll_mode,on_pll_opmode,on_gmu_cfg,on_hub_cfg;
 int last,on_status,off_status;uintptr_t domain;const Ace6TreeOps *ops;Sm8750GpuPowerIo io;
 Sm8750GpuPowerTrace on_trace,off_trace;
} Ace6TreeLease;
static __attribute__((unused)) inline int Ace6TreeCanReturn(const Ace6TreeLease *s){return !__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);}
static __attribute__((unused)) inline int Ace6TreePrepareReturn(Ace6TreeLease *s){__atomic_store_n(&s->closing,1,__ATOMIC_RELEASE);return Ace6TreeCanReturn(s);}
static __attribute__((unused)) inline int Ace6TreeIndex(unsigned b,uint32_t off)
{for(unsigned n=0;n<Ace6TreeCount;++n)if(Ace6TreeFields[n].block==b&&Ace6TreeFields[n].offset==off)return (int)n;return -1;}
static __attribute__((unused)) inline int Ace6TreeReadAllowed(unsigned b,uint32_t off)
{
 if(Ace6TreeIndex(b,off)>=0)return 1;
 if(b==0)return off==0||off==0x10||off==0x14||off==0x52000||off==0x71004;
 return b==1&&(off==0x907c||off==0x9314||off==0x9080||off==0x9084||off==0x9094);
}
static int Ace6TreeRead(void *cookie,unsigned b,uint32_t off,uint32_t *value)
{
 Ace6TreeLease *s=cookie;s->last_block=b;s->last_offset=off;s->reads++;
 if(!value||!Ace6TreeReadAllowed(b,off)){s->denied++;return -1;}
 if(s->ops->base->read32(s->ops->base->cookie,b,off,value)||*value==UINT32_MAX)return -1;
 s->last_value=*value;
 if(b==1){
  int k=(off==0x931c||off==0x9318)?0:(off==0x93f0||off==0x93ec)?1:-1;
  if(k>=0&&(off==0x931c||off==0x93f0))s->cfg_seen[k]=*value;
  if(k>=0&&(off==0x9318||off==0x93ec)&&(s->pending&(1u<<k))&&
     !(*value&0x80000001u)&&!(s->cfg_seen[k]&0x700)){s->parked|=1u<<k;s->pending&=~(1u<<k);}
 }return 0;
}
static int Ace6TreeDelay(void *cookie,unsigned us)
{Ace6TreeLease *s=cookie;return s->ops->base->delay_us(s->ops->base->cookie,us);}
static int Ace6TreeWrite(void *cookie,unsigned b,uint32_t off,uint32_t value)
{
 Ace6TreeLease *s=cookie;uint32_t current;
 if(Ace6TreeRead(s,b,off,&current))return -1;
 if(b==1&&off==0x9080){
  if(s->cleaning){s->cx_delegated++;return 0;}
  if(!((current^value)&0xfff807u))return 0;
  s->denied++;return -1;
 }
 const int n=Ace6TreeIndex(b,off);
 const uint32_t mask=n>=0?Ace6TreeFields[n].mask:(b==0&&off==0x52000)?0x18000u:0;
 if(!mask){s->denied++;return -1;}
 if(s->cleaning&&n>=0&&Ace6TreeFields[n].kind==A6TreeBranch&&(s->before[n]&1)&&!(value&1))return 0;
 if(n>=0&&Ace6TreeFields[n].kind==A6TreeCritical&&!(value&1)){s->denied++;return -1;}
 value=(current&~mask)|(value&mask);
 const int stop=(b==0&&off==0x52000&&((current&0x18000u)&~value))||
  (b==1&&((off==0&&(current&1)&&!(value&1))||(off==4&&(current&1)&&!(value&1))||
   (off==0x18&&(current&2)&&!(value&2))));
 if(s->cleaning&&stop&&s->parked!=3){s->denied++;return -1;}
 if(n>=0){
  s->dirty|=1u<<n;
  if(Ace6TreeFields[n].kind==A6TreeCritical&&!(s->before[n]&1))s->retained_critical|=1u<<n;
 }
 s->writes++;
 if(s->ops->base->write32(s->ops->base->cookie,b,off,value))return -1;
 if(b==1&&(off==0x931c||off==0x93f0))s->cfg_seen[off==0x931c?0:1]=value;
 if(b==1&&(off==0x9318||off==0x93ec)&&(value&1)){
  const unsigned k=off==0x9318?0:1;s->parked&=~(1u<<k);
  if(s->cleaning&&!(s->cfg_seen[k]&0x700))s->pending|=1u<<k;
 }return 0;
}
static __attribute__((unused)) inline int Ace6TreeChange(Ace6TreeLease *s,unsigned b,uint32_t off,uint32_t mask,uint32_t want)
{
 uint32_t value;if(Ace6TreeRead(s,b,off,&value))return Ace6TreeIo;
 const uint32_t next=(value&~mask)|(want&mask);
 return value==next?0:Ace6TreeWrite(s,b,off,next)?Ace6TreeIo:0;
}
static __attribute__((unused)) inline int Ace6TreePoll(Ace6TreeLease *s,uint32_t off,uint32_t mask,uint32_t want)
{
 for(unsigned n=0;n<=500;++n){uint32_t v;s->polls++;if(Ace6TreeRead(s,1,off,&v))return Ace6TreeIo;
  if((v&mask)==want)return 0;if(n==500)return Ace6TreeRestore;if(Ace6TreeDelay(s,1))return Ace6TreeIo;
 }return Ace6TreeRestore;
}
static __attribute__((unused)) inline int Ace6TreeOpsValid(const Ace6TreeOps *o)
{return o&&o->domain&&o->base&&o->base->read32&&o->base->write32&&o->base->delay_us&&o->thread_ok&&o->gpll_idle&&o->power_on&&o->power_off;}
static __attribute__((unused)) inline int Ace6TreeAcquire(Ace6TreeLease *s,const Ace6TreeOps *o,int cx_ready)
{
 if(!s||!Ace6TreeOpsValid(o))return Ace6TreeArgument;
 if(!cx_ready||!o->thread_ok(o->cookie))return Ace6TreePrerequisite;
 if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE))return Ace6TreeClosed;
 uint32_t idle=0;if(!__atomic_compare_exchange_n(&s->phase,&idle,3,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return idle==2?Ace6TreeQuarantine:Ace6TreeBusy;
 s->ops=o;s->domain=0;s->cleaning=s->started=s->dirty=s->borrowed_branches=s->retained_critical=s->parked=s->pending=s->restored=0;
 s->io=(Sm8750GpuPowerIo){s,Ace6TreeRead,Ace6TreeWrite,Ace6TreeDelay};
 int rc=0;uint32_t ahb,cx_reset,gmu_reset,mode,l,alpha;
 if(Ace6TreeRead(s,0,0x71004,&ahb)||!(ahb&1)){rc=Ace6TreePrerequisite;goto done;}
 if(Ace6TreeRead(s,1,0x907c,&cx_reset)||Ace6TreeRead(s,1,0x9314,&gmu_reset)||(cx_reset&1)||(gmu_reset&1)){rc=Ace6TreePrerequisite;goto done;}
 for(unsigned n=0;n<Ace6TreeCount;++n){
  const Ace6TreeField *f=&Ace6TreeFields[n];
  if(Ace6TreeRead(s,f->block,f->offset,&s->before[n])){rc=Ace6TreeIo;goto done;}
  if(f->kind==A6TreeBranch&&(s->before[n]&1))s->borrowed_branches|=1u<<n;
 }
 if((s->before[0]&1)||s->before[1]||(s->before[9]&3)||(s->before[11]&3)||
    (s->before[10]&0x700)||(s->before[12]&0x700)){rc=Ace6TreePrerequisite;goto done;}
 if(Ace6TreeRead(s,0,0,&mode)||Ace6TreeRead(s,0,0x10,&l)||Ace6TreeRead(s,0,0x14,&alpha)||
    !(mode&0x80000000u)||(l&0xffff)!=0x1f||(alpha&0xffff)!=0x4000){rc=Ace6TreePrerequisite;goto done;}
 if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE)){rc=Ace6TreeClosed;goto done;}
 s->domain=o->domain;s->started=1;
 s->on_status=o->power_on(&s->io,&s->on_trace);rc=s->on_status;
 if(!rc&&(Ace6TreeRead(s,1,0,&s->on_pll_mode)||Ace6TreeRead(s,1,4,&s->on_pll_opmode)||
    Ace6TreeRead(s,1,0x931c,&s->on_gmu_cfg)||Ace6TreeRead(s,1,0x93f0,&s->on_hub_cfg)))rc=Ace6TreeIo;
done:
 s->last=rc;__atomic_store_n(&s->phase,s->started?1u:0u,__ATOMIC_RELEASE);return rc;
}
static __attribute__((unused)) inline int Ace6TreeRelease(Ace6TreeLease *s,const Ace6TreeOps *o)
{
 if(!s||!Ace6TreeOpsValid(o)||!o->thread_ok(o->cookie))return Ace6TreeArgument;
 uint32_t p=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);if(!p)return 0;if(p==2)return Ace6TreeQuarantine;if(p!=1)return Ace6TreeBusy;
 if(!__atomic_compare_exchange_n(&s->phase,&p,3,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return Ace6TreeBusy;
 if(s->domain!=o->domain||s->ops!=o){__atomic_store_n(&s->phase,1,__ATOMIC_RELEASE);return Ace6TreeArgument;}
 s->cleaning=1;s->parked=s->pending=0;int rc=0;
 s->off_status=o->power_off(&s->io,&s->off_trace);rc=s->off_status;if(rc)goto done;
 if(s->parked!=3||!o->gpll_idle(o->cookie)){rc=Ace6TreeRestore;goto done;}
 /* Sources are stopped only after proven XO latches. Restore the captured
  * cold PLL configuration while in standby; critical enables stay requested. */
 for(unsigned n=2;n<9;++n)if(s->dirty&(1u<<n)){
  const Ace6TreeField *f=&Ace6TreeFields[n];if((rc=Ace6TreeChange(s,1,f->offset,f->mask,s->before[n])))goto done;
 }
 if((rc=Ace6TreeChange(s,1,0,5,s->before[0])))goto done;
 /* Restore and latch the original visible XO configuration, including its
  * hardware-control policy, rather than replaying an unknown running source. */
 for(unsigned k=2;k>0;--k){
  const unsigned cmd_index=k==2?11:9,cfg_index=cmd_index+1;const uint32_t cmd=Ace6TreeFields[cmd_index].offset;
  if((rc=Ace6TreeChange(s,1,cmd,2,2))||(rc=Ace6TreePoll(s,cmd,0x80000000u,0))||
     (rc=Ace6TreeChange(s,1,cmd+4,0x10371f,s->before[cfg_index]))||
     (rc=Ace6TreeChange(s,1,cmd,1,1))||(rc=Ace6TreePoll(s,cmd,1,0))||
     (rc=Ace6TreeChange(s,1,cmd,2,0)))goto done;
 }
 for(unsigned n=0;n<Ace6TreeCount;++n){
  const Ace6TreeField *f=&Ace6TreeFields[n];uint32_t v;
  if(f->kind==A6TreeCritical)continue;
  if(Ace6TreeRead(s,f->block,f->offset,&v)){rc=Ace6TreeIo;goto done;}
  if(((v^s->before[n])&f->mask)){rc=Ace6TreeRestore;goto done;}
  s->restored++;
 }
 s->domain=0;
done:
 s->last=rc;if(rc)s->quarantines++;
 __atomic_store_n(&s->phase,rc?2u:0u,__ATOMIC_RELEASE);return rc;
}

/* SPDX-License-Identifier: MIT */

#include <stdint.h>
#include <string.h>
/* Sm8750Scm.h first. Restrict this bring-up to capability queries, PAS13
 * support and GPU_INIT_REGS(9). No PAS start, memory argument or aperture grant. */
typedef struct {
 uint32_t phase,closing,pending_wait,interrupted,call_ctx,wq_ctx,calls,denied,init_issued;
 uint64_t request[8],session;
} Ace6ScmGate;
static __attribute__((unused)) inline int Ace6ScmCanReturn(const Ace6ScmGate *s){return !__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);}
static __attribute__((unused)) inline int Ace6ScmPrepareReturn(Ace6ScmGate *s){__atomic_store_n(&s->closing,1,__ATOMIC_RELEASE);return Ace6ScmCanReturn(s);}
static __attribute__((unused)) inline int Ace6ScmBegin(Ace6ScmGate *s,int clocks,int thread_ok)
{
 if(!clocks||!thread_ok||__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE))return 0;
 uint32_t zero=0;if(!__atomic_compare_exchange_n(&s->phase,&zero,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return 0;
 if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE)){__atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return 0;}
 s->pending_wait=s->interrupted=0;return 1;
}
static __attribute__((unused)) inline int Ace6ScmAuthorize(Ace6ScmGate *s,const uint64_t r[8])
{
 if(__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE)!=1)goto deny;
 if(r[0]==1){
  if(!s->interrupted||r[6]!=s->session)goto deny;
  for(unsigned n=1;n<8;++n)if(n!=6&&r[n]!=s->request[n])goto deny;
  s->calls++;return 1;
 }
 if(s->interrupted||r[5]||r[6]||r[7])goto deny;
 if(s->pending_wait&&r[0]!=SM8750_SCM_WAITQ_GET_WQ_CTX&&r[0]!=SM8750_SCM_WAITQ_RESUME)goto deny;
 if(r[0]==SM8750_SCM_WAITQ_GET_INFO||r[0]==SM8750_SCM_WAITQ_GET_WQ_CTX){
  if(r[1]||r[2]||r[3]||r[4])goto deny;
 }else if(r[0]==SM8750_SCM_WAITQ_RESUME){
  if(!s->pending_wait||r[1]!=1||r[2]!=s->call_ctx||r[3]||r[4])goto deny;
 }else if(r[0]==SM8750_SCM_IS_CALL_AVAIL){
  if(r[1]!=1||r[3]||r[4]||(r[2]!=0x02002801&&r[2]!=0x02000c1b&&r[2]!=0x02000207))goto deny;
 }else if(r[0]==SM8750_SCM_PAS_IS_SUPPORTED){
  if(r[1]!=1||r[2]!=13||r[3]||r[4])goto deny;
 }else if(r[0]==SM8750_SCM_GPU_INIT_REGS){
  if(r[1]!=1||r[2]!=9||r[3]||r[4])goto deny;
  s->init_issued++;
 }else goto deny;
 memcpy(s->request,r,sizeof s->request);s->calls++;return 1;
deny:
 s->denied++;return 0;
}
static __attribute__((unused)) inline void Ace6ScmObserve(Ace6ScmGate *s,const uint64_t r[8])
{
 if((int64_t)r[0]==Sm8750ScmX0Interrupted){s->interrupted=1;s->session=r[6];return;}
 s->interrupted=0;
 if((int64_t)r[0]==Sm8750ScmX0WaitqSleep){
  s->pending_wait=1;s->wq_ctx=(uint32_t)r[1];s->call_ctx=(uint32_t)r[2];return;
 }
 if(s->request[0]==SM8750_SCM_WAITQ_RESUME)s->pending_wait=0;
}
static __attribute__((unused)) inline int Ace6ScmFinish(Ace6ScmGate *s,int retain)
{
 const int unsafe=retain||s->pending_wait||s->interrupted;
 __atomic_store_n(&s->phase,unsafe?2u:0u,__ATOMIC_RELEASE);return !unsafe;
}

/* SPDX-License-Identifier: MIT */

#include <stdint.h>
#include <string.h>
/* Register/layout facts: pinned A830Regs.h / A830Smmu.cpp. Observations only;
 * no write, fault clear, stream claim, bank reset or translation exists here. */
enum {Ace6SmmuReadMax=256};
enum {Ace6SmmuReadOk,Ace6SmmuReadArgument,Ace6SmmuReadLayout,Ace6SmmuReadIo};
static const uint32_t Ace6SmmuCbRegs[]={0,4,0x10,0x20,0x24,0x28,0x2c,0x30,0x38,0x3c,0x58};
enum {Ace6SmmuCbWords=sizeof Ace6SmmuCbRegs/sizeof Ace6SmmuCbRegs[0]};
typedef struct {uint32_t words[Ace6SmmuCbWords],cbar,cba2r;} Ace6SmmuBankRead;
typedef struct {
 uint32_t idr0,idr1,idr2,scr0,sacr,gfsr,groups,banks,global_pages,output_bits,layout;
 uint32_t reads,groups_read,banks_read,valid_streams,sid_matches[3],bank_matches[2],last_offset,code;
 uint32_t smr[Ace6SmmuReadMax],s2cr[Ace6SmmuReadMax];Ace6SmmuBankRead cb[Ace6SmmuReadMax];
} Ace6SmmuReadReport;
typedef struct {void *cookie;uint32_t bytes;int (*read)(void *,uint32_t,uint32_t *);} Ace6SmmuReadOps;
static __attribute__((unused)) inline int Ace6SmmuReadAllowed(const Ace6SmmuReadReport *r,uint32_t off)
{
 if(off&3)return 0;
 if(off==0x20||off==0x24||off==0x28)return 1;
 if(!r->layout)return 0;
 if(off==0||off==0x10||off==0x48)return 1;
 if(off>=0x800&&off<0x800+4*r->groups)return 1;
 if(off>=0xc00&&off<0xc00+4*r->groups)return 1;
 if(off>=0x1000&&off<0x1000+4*r->banks)return 1;
 if(off>=0x1800&&off<0x1800+4*r->banks)return 1;
 const uint32_t base=r->global_pages<<12;
 if(off<base||(off-base)/4096>=r->banks)return 0;
 const uint32_t reg=(off-base)&4095;
 for(unsigned n=0;n<Ace6SmmuCbWords;++n)if(reg==Ace6SmmuCbRegs[n])return 1;
 return 0;
}
static __attribute__((unused)) inline int Ace6SmmuReadWord(const Ace6SmmuReadOps *o,Ace6SmmuReadReport *r,uint32_t off,uint32_t *v)
{
 r->last_offset=off;
 if(off>o->bytes||o->bytes-off<4||!Ace6SmmuReadAllowed(r,off))return Ace6SmmuReadArgument;
 r->reads++;return o->read(o->cookie,off,v)?Ace6SmmuReadIo:0;
}
static __attribute__((unused)) inline int Ace6SmmuReadRun(const Ace6SmmuReadOps *o,Ace6SmmuReadReport *r)
{
 if(!o||!o->read||!r||o->bytes<0x2000)return Ace6SmmuReadArgument;
 memset(r,0,sizeof *r);int rc=0;
 if((rc=Ace6SmmuReadWord(o,r,0x20,&r->idr0))||(rc=Ace6SmmuReadWord(o,r,0x24,&r->idr1))||(rc=Ace6SmmuReadWord(o,r,0x28,&r->idr2)))goto done;
 r->groups=r->idr0&255;r->banks=r->idr1&255;r->global_pages=2u<<((r->idr1>>28)&7);
 const uint32_t oas=(r->idr2>>4)&15;
 if((r->idr0&0x48000000u)!=0x48000000u||(r->idr1&0x80000000u)||!(r->idr2&0x1000)||oas<1||oas>5||
    !r->groups||!r->banks||r->banks>r->global_pages||(uint64_t)(r->global_pages+r->banks)*4096>o->bytes){rc=Ace6SmmuReadLayout;goto done;}
 r->output_bits=(uint32_t[]){32,36,40,42,44,48}[oas];r->layout=1;
 if((rc=Ace6SmmuReadWord(o,r,0,&r->scr0))||(rc=Ace6SmmuReadWord(o,r,0x10,&r->sacr))||(rc=Ace6SmmuReadWord(o,r,0x48,&r->gfsr)))goto done;
 for(unsigned n=0;n<r->groups;++n){
  if((rc=Ace6SmmuReadWord(o,r,0x800+4*n,&r->smr[n]))||(rc=Ace6SmmuReadWord(o,r,0xc00+4*n,&r->s2cr[n])))goto done;
  r->groups_read++;if(!(r->smr[n]&0x80000000u))continue;r->valid_streams++;
  const uint32_t sid=r->smr[n]&0x7fff,mask=(r->smr[n]>>16)&0x7fff;
  const uint32_t targets[3]={0,1,5};
  for(unsigned k=0;k<3;++k)if(!((sid^targets[k])&~mask))r->sid_matches[k]++;
  if(((r->s2cr[n]>>16)&3)==0){if((r->s2cr[n]&255)==0)r->bank_matches[0]++;if((r->s2cr[n]&255)==2)r->bank_matches[1]++;}
 }
 for(unsigned n=0;n<r->banks;++n){
  const uint32_t base=(r->global_pages+n)*4096;
  for(unsigned k=0;k<Ace6SmmuCbWords;++k)if((rc=Ace6SmmuReadWord(o,r,base+Ace6SmmuCbRegs[k],&r->cb[n].words[k])))goto done;
  if((rc=Ace6SmmuReadWord(o,r,0x1000+4*n,&r->cb[n].cbar))||(rc=Ace6SmmuReadWord(o,r,0x1800+4*n,&r->cb[n].cba2r)))goto done;
  r->banks_read++;
 }
done:
 r->code=rc;return rc;
}

/* SPDX-License-Identifier: MIT */

#include <stdint.h>
#include <stddef.h>
#include <string.h>
enum {Ace6GmuMaxBlocks=64,Ace6GmuMaxRegions=16};
typedef struct {uint32_t addr,bytes,offset,target;} Ace6GmuBlock;
typedef struct {uint32_t iova,bytes,offset,permissions,kind;} Ace6GmuRegion;
typedef struct {
 const uint8_t *image;uint32_t bytes,count,metadata,data,regions,data_bytes,table_bytes,core,pwr,hfi;
 Ace6GmuBlock block[Ace6GmuMaxBlocks];Ace6GmuRegion region[Ace6GmuMaxRegions];
} Ace6GmuImage;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_gmu_image(const Ace6GmuImage **);
int hakios_ace6_gpu_gmu_memory_enable(void);
const Ace6GmuImage *hakios_ace6_gpu_gmu_memory_profile(void);
#ifdef __cplusplus
}
#endif
static __attribute__((unused)) inline uint32_t Ace6GmuLe32(const uint8_t *p)
{return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static __attribute__((unused)) inline int Ace6GmuOffset(const Ace6GmuImage *g,uint32_t addr,uint32_t bytes,uint32_t *out)
{
 for(unsigned n=0;n<g->regions;++n){const Ace6GmuRegion *r=&g->region[n];
  if(addr>=r->iova&&addr-r->iova<=r->bytes&&bytes<=r->bytes-(addr-r->iova)){*out=r->offset+addr-r->iova;return 1;}
 }return 0;
}
static __attribute__((unused)) inline int Ace6GmuImageValid(const Ace6GmuImage *g)
{
 if(!g||!g->image||!g->bytes||g->bytes>1048576||!g->count||g->count>Ace6GmuMaxBlocks||
    !g->regions||g->regions>Ace6GmuMaxRegions||!g->data_bytes||g->data_bytes>1048576||
    (g->data_bytes&16383)||g->table_bytes!=65536)return 0;
 uint64_t end=0,offset=0;
 for(unsigned n=0;n<g->regions;++n){const Ace6GmuRegion *r=&g->region[n];
  if(!r->bytes||((r->iova|r->bytes|r->offset)&4095)||r->iova<end||r->offset!=offset||r->offset>g->data_bytes||r->bytes>g->data_bytes-r->offset||
     (r->permissions!=15&&r->permissions!=11)||r->kind>3)return 0;
  end=(uint64_t)r->iova+r->bytes;offset+=r->bytes;if(end>UINT64_C(0x100000000))return 0;
 }
 if((offset+16383u)/16384u*16384u!=g->data_bytes)return 0;
 unsigned data=0;
 for(unsigned n=0;n<g->count;++n){const Ace6GmuBlock *b=&g->block[n];if(!b->bytes)continue;data++;
  if(b->offset>g->bytes||b->bytes>g->bytes-b->offset||b->target>2)return 0;
  const uint64_t endb=(uint64_t)b->addr+b->bytes;
  if(b->target<2){const uint32_t base=b->target?0x10004000:0;if(((b->addr|b->bytes)&3)||b->addr<base||endb>(uint64_t)base+16384)return 0;}
  else {uint32_t at;if(!Ace6GmuOffset(g,b->addr,b->bytes,&at))return 0;}
  for(unsigned k=0;k<n;++k){const Ace6GmuBlock *a=&g->block[k];if(a->bytes&&b->addr<(uint64_t)a->addr+a->bytes&&a->addr<endb)return 0;}
 }return data==g->data&&data>0;
}
static __attribute__((unused)) inline int Ace6GmuFillDdr(const Ace6GmuImage *g,uint8_t *data,uint32_t bytes,uint32_t *copied)
{
 if(!data||!copied||!Ace6GmuImageValid(g)||bytes!=g->data_bytes)return -1;
 memset(data,0,bytes);*copied=0;
 for(unsigned n=0;n<g->count;++n){const Ace6GmuBlock *b=&g->block[n];if(!b->bytes||b->target!=2)continue;uint32_t at=0;
  if(!Ace6GmuOffset(g,b->addr,b->bytes,&at))return -1;memcpy(data+at,g->image+b->offset,b->bytes);*copied+=b->bytes;
 }return 0;
}
static __attribute__((unused)) inline int Ace6GmuCheckDdr(const Ace6GmuImage *g,const uint8_t *data,uint32_t bytes,uint32_t *checked)
{
 if(!data||!checked||!Ace6GmuImageValid(g)||bytes!=g->data_bytes)return -1;*checked=0;
 struct {uint32_t at,source,bytes;} spans[Ace6GmuMaxBlocks];unsigned count=0;
 for(unsigned n=0;n<g->count;++n){const Ace6GmuBlock *b=&g->block[n];if(!b->bytes||b->target!=2)continue;uint32_t at=0;
  if(!Ace6GmuOffset(g,b->addr,b->bytes,&at))return -1;spans[count].at=at;spans[count].source=b->offset;spans[count].bytes=b->bytes;count++;
 }
 for(unsigned n=1;n<count;++n)for(unsigned k=n;k>0&&spans[k].at<spans[k-1].at;--k){uint32_t at=spans[k].at,source=spans[k].source,size=spans[k].bytes;spans[k]=spans[k-1];spans[k-1].at=at;spans[k-1].source=source;spans[k-1].bytes=size;}
 uint32_t cursor=0;for(unsigned n=0;n<count;++n){if(spans[n].at<cursor)return -1;for(;cursor<spans[n].at;++cursor)if(data[cursor])return -1;
  if(memcmp(data+cursor,g->image+spans[n].source,spans[n].bytes))return -1;cursor+=spans[n].bytes;
 }for(;cursor<bytes;++cursor)if(data[cursor])return -1;*checked=bytes;return 0;
}
typedef struct {
 uint32_t phase,code,step,block_index,armed,offset,value,writes,reads,verified,blocks,idle_checks,ddr_checked;
 uint32_t last_offset,got,expected,quarantines,denied,core,pwr,hfi;
 const Ace6GmuImage *image;
} Ace6GmuStageLease;
typedef struct {void *cookie;int (*idle)(void *);int (*read)(void *,uint32_t,uint32_t *);int (*write)(void *,uint32_t,uint32_t);} Ace6GmuStageOps;
static __attribute__((unused)) inline int Ace6GmuStageCanReturn(const Ace6GmuStageLease *s)
{uint32_t p=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);return (p==0||p==2)&&!s->armed;}
static __attribute__((unused)) inline int Ace6GmuStagePrepareReturn(Ace6GmuStageLease *s)
{uint32_t p=0;return (__atomic_compare_exchange_n(&s->phase,&p,2,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)||p==2)&&!s->armed;}
static __attribute__((unused)) inline uint32_t Ace6GmuTcmPhysical(const Ace6GmuBlock *b)
{return b->target?0x3d71000u+b->addr-0x10004000u:0x3d6d000u+b->addr;}
static __attribute__((unused)) inline int Ace6GmuStageWriteAllowed(const Ace6GmuStageLease *s,uint32_t at,uint32_t value)
{
 if(__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE)!=1||!s->armed||!s->image||s->block_index>=s->image->count||at!=s->offset||value!=s->value)return 0;
 const Ace6GmuBlock *b=&s->image->block[s->block_index];const uint32_t base=Ace6GmuTcmPhysical(b);
 return b->bytes&&b->target<2&&!(at&3)&&at>=base&&at-base<=b->bytes-4&&value==Ace6GmuLe32(s->image->image+b->offset+at-base);
}
static __attribute__((unused)) inline int Ace6GmuStageRun(const Ace6GmuStageOps *o,Ace6GmuStageLease *s,const Ace6GmuImage *g,const uint8_t *data,uint32_t bytes)
{
 if(!o||!o->idle||!o->read||!o->write||!s||!Ace6GmuImageValid(g))return -1;
 uint32_t p=0;if(!__atomic_compare_exchange_n(&s->phase,&p,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
 s->image=g;s->step=1;s->idle_checks++;int rc=-1;
 if(o->idle(o->cookie)!=1||Ace6GmuCheckDdr(g,data,bytes,&s->ddr_checked))goto failed;
 for(unsigned n=0;n<g->count;++n){const Ace6GmuBlock *b=&g->block[n];if(!b->bytes||b->target==2)continue;
  s->block_index=n;s->step=2;s->idle_checks++;if(o->idle(o->cookie)!=1)goto failed;
  for(uint32_t at=0;at<b->bytes;at+=4){uint32_t got=0;s->offset=Ace6GmuTcmPhysical(b)+at;s->value=Ace6GmuLe32(g->image+b->offset+at);s->expected=s->value;s->last_offset=s->offset;s->armed=1;
   if(!Ace6GmuStageWriteAllowed(s,s->offset,s->value)){s->denied++;s->armed=0;goto failed;}
   s->writes++;rc=o->write(o->cookie,s->offset,s->value);s->armed=0;if(rc)goto failed;
   s->reads++;if(o->read(o->cookie,s->offset,&got))goto failed;s->got=got;if(got!=s->expected)goto failed;s->verified++;
   if(s->offset==0x3d74fe0)s->core=got;else if(s->offset==0x3d74fe8)s->pwr=got;else if(s->offset==0x3d74ff0)s->hfi=got;
  }s->blocks++;
 }
 s->step=3;s->idle_checks++;if(o->idle(o->cookie)!=1||Ace6GmuCheckDdr(g,data,bytes,&s->ddr_checked))goto failed;
 s->step=4;s->code=0;__atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return 0;
failed:
 s->armed=0;s->code=1;if(s->writes){s->quarantines++;__atomic_store_n(&s->phase,4,__ATOMIC_RELEASE);}else __atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return -1;
}

/* SPDX-License-Identifier: MIT */

#ifndef ACE6_SMMU_CONTEXT_MEMORY_H
#define ACE6_SMMU_CONTEXT_MEMORY_H
#include <stdint.h>
typedef struct {
 uintptr_t tables,data;
 uint64_t table_physical,data_physical;
 uint32_t table_bytes,data_bytes;
} Ace6SmmuBacking;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_smmu_memory_prepare(unsigned,unsigned,Ace6SmmuBacking *);
int hakios_ace6_gpu_smmu_memory_publish(unsigned);
int hakios_ace6_gpu_smmu_memory_release(unsigned);
unsigned hakios_ace6_gpu_smmu_memory_active(void);
#ifdef __cplusplus
}
#endif
#endif

/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_VM_GEOMETRY_H
#define ACE6_NATIVE_VM_GEOMETRY_H
#include <stdint.h>
/* Board-owned VA geometry, independent of the RAM allocation window. The wide
 * client area avoids the CP slices and 12 MiB GMEM aperture. A separate upper
 * range is left for future private command snapshots; no mapping is implied. */
enum {Ace6WideVmAperture=0x80000000u,Ace6WideClientStart=0x10000000u,
 Ace6WideClientBytes=0x20000000u,Ace6WideTableBytes=0x404000u,
 Ace6WideTablePages=1027u,Ace6WideSpanCapacity=65536u,Ace6WideAutoBytes=0x10000000u,
 Ace6WidePrivateStart=0x30000000u,Ace6WidePrivateDelta=0x20000000u};
#ifdef __cplusplus
struct Ace6ClientCommandWindow {uint32_t user_start=0,bytes=0,private_start=0;};
static __attribute__((unused)) inline bool Ace6ClientCommandWindowValid(const Ace6ClientCommandWindow &w){
 return w.bytes&&!((w.user_start|w.bytes|w.private_start)&16383u)&&
  w.user_start>=Ace6WideClientStart&&w.private_start>=Ace6WideClientStart&&
  uint64_t(w.user_start)+w.bytes<=w.private_start&&
  uint64_t(w.private_start)+w.bytes<=Ace6WideVmAperture;
}
#endif
static __attribute__((unused)) inline int Ace6NativeVmGeometry(uint64_t leaves,uint32_t bytes,unsigned *l2,unsigned *l3){
 if(!l2||!l3||!((leaves==4096&&bytes==49152)||
   (leaves==Ace6WideVmAperture/4096&&bytes==Ace6WideTableBytes)))return 0;
 *l3=(unsigned)((leaves+511)/512);*l2=(*l3+511)/512;return 1;
}
#endif

/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_CLIENT_BOOT_H
#define ACE6_NATIVE_CLIENT_BOOT_H
#ifdef __cplusplus
extern "C" {
#endif
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
int hakios_ace6_gpu_client_bootstrap(void);
int hakios_ace6_gpu_client_profile(void);
int hakios_ace6_gpu_client_enum_profile(void);
int hakios_ace6_gpu_client_device_profile(void);
int hakios_ace6_gpu_client_wide_profile(void);
int hakios_ace6_gpu_client_capture_profile(void);
int hakios_ace6_gpu_client_backing_profile(void);
unsigned hakios_ace6_gpu_client_capture_limit(void);
int hakios_ace6_gpu_client_render_profile(void);
int hakios_ace6_gpu_client_automatic_profile(void);
int hakios_ace6_gpu_client_fixed_profile(void);
int hakios_ace6_gpu_client_write_profile(void);
int hakios_ace6_gpu_client_cross_profile(void);
int hakios_ace6_gpu_client_repeat_profile(void);
int hakios_ace6_gpu_client_stop_requested(void);
int hakios_ace6_gpu_client_prepare_return(void);
int hakios_ace6_gpu_client_can_return(void);
int hakios_ace6_gpu_client_timed_return_ready(void);
#else
static __attribute__((unused)) inline int hakios_ace6_gpu_client_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_enum_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_device_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_wide_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_capture_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_backing_profile(void){return 0;}
static __attribute__((unused)) inline unsigned hakios_ace6_gpu_client_capture_limit(void){return 262144;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_render_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_fixed_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_write_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_cross_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_repeat_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_stop_requested(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_prepare_return(void){return 1;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_can_return(void){return 1;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_timed_return_ready(void){return 1;}
#endif
#ifdef __cplusplus
}
#endif
#endif

/* SPDX-License-Identifier: MIT */

/* Native VA geometry inlined. */
#include <stdint.h>
#include <string.h>
/* Context header inlined. */
/* Survey inlined. */
/* Memory ABI inlined. */
/* Isolated cold diagnostic: never writes an SMR, S2CR, global control,
 * ACTLR or fault register. USFCFG must fault unmatched streams, and a fresh
 * complete scan must find no route to either bank or our three master SIDs.
 * Resources stay pinned after ANY uncertain operation following a write. */
enum {Ace6ContextOk,Ace6ContextArgument,Ace6ContextBusy,Ace6ContextPrerequisite,
 Ace6ContextIo,Ace6ContextForeign,Ace6ContextMemory,Ace6ContextTables,
 Ace6ContextMismatch,Ace6ContextTimeout};
typedef struct {
 Ace6SmmuBacking backing;ArmSmmu4KConfig config;ArmSmmu4KResult tables;
 ArmSmmu4KContextImage want,seen;
 uint64_t iova;uint32_t bank,asid,base,fsr,actlr,mismatch,walked,cleared,range_count,native_live;
 ArmSmmu4KRange range[16];
} Ace6SmmuContextBank;
typedef struct {
 uint32_t phase,code,step,last_offset,last_value,expected,reads,writes32,writes64;
 uint32_t polls,syncs,prepared,mutated,enabled,completed,released,denied,quarantines;
 Ace6SmmuContextBank bank[2];
} Ace6SmmuContextLease;
typedef struct {
 void *cookie;uint32_t bytes;
 int (*thread)(void *);int (*read32)(void *,uint32_t,uint32_t *);
 int (*write32)(void *,uint32_t,uint32_t);int (*write64)(void *,uint32_t,uint64_t);
 uint64_t (*now_us)(void *);int (*delay_us)(void *,unsigned);
 int (*prepare)(void *,unsigned,unsigned,Ace6SmmuBacking *);
 int (*publish)(void *,unsigned);int (*release)(void *,unsigned);
 int (*describe)(void *,unsigned,const Ace6SmmuBacking *,ArmSmmu4KRange *,unsigned,unsigned *);
 /* Optional independently pinned owner for an external described range.
  * Positive result authorizes only this exact span, not allocation release. */
 int (*owns_range)(void *,unsigned,const ArmSmmu4KRange *);
 /* 0: fixed diagnostic path; 1: separately owned empty native topology. */
 int (*live_topology)(void *,unsigned,Ace6SmmuContextBank *,const Ace6SmmuReadReport *);
} Ace6SmmuContextOps;
typedef struct {void *cookie;int (*cycle)(void *,const Ace6SmmuContextOps *,Ace6SmmuContextLease *,const Ace6SmmuReadReport *);} Ace6ContextStage;
static __attribute__((unused)) inline int Ace6ContextCanReturn(const Ace6SmmuContextLease *s)
{uint32_t p=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);return (p==0||p==2)&&!s->prepared;}
static __attribute__((unused)) inline int Ace6ContextPrepareReturn(Ace6SmmuContextLease *s)
{uint32_t p=0;return (__atomic_compare_exchange_n(&s->phase,&p,2,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)||p==2)&&!s->prepared;}
static __attribute__((unused)) inline int Ace6ContextRead(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,uint32_t off,uint32_t *v)
{s->last_offset=off;s->reads++;return o->read32(o->cookie,off,v)?Ace6ContextIo:0;}
static __attribute__((unused)) inline int Ace6ContextWriteAllowed(const Ace6SmmuContextLease *s,uint32_t off,unsigned width,uint64_t value)
{
 if(__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE)!=1)return 0;
 for(unsigned n=0;n<2;++n){const Ace6SmmuContextBank *b=&s->bank[n];
  if(!(s->prepared&(1u<<n)))continue;
  if(width==4&&off==0x1000+4*b->bank)return value==b->want.cbar;
  if(width==4&&off==0x1800+4*b->bank)return value==b->want.cba2r;
  if(off<b->base||off-b->base>=4096)continue;
  const uint32_t r=off-b->base;
  if(width==8)return (r==0x20&&(value==b->want.ttbr0||value==0))||(r==0x28&&value==0);
  if(width!=4)return 0;
  switch(r){case 0:return value==0||value==b->want.sctlr;
   case 0x10:return value==b->want.tcr2;case 0x30:return value==b->want.tcr;
   case 0x38:return value==b->want.mair0;case 0x3c:return value==0;
   case 0x610:return value==b->asid;case 0x7f0:return value==1;default:return 0;}
 }return 0;
}
static __attribute__((unused)) inline int Ace6ContextWrite(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,unsigned n,uint32_t off,unsigned width,uint64_t v)
{
 s->last_offset=off;
 if(!Ace6ContextWriteAllowed(s,off,width,v)){s->denied++;return Ace6ContextArgument;}
 s->mutated|=1u<<n;
 if(width==8){s->writes64++;return o->write64(o->cookie,off,v)?Ace6ContextIo:0;}
 s->writes32++;return o->write32(o->cookie,off,(uint32_t)v)?Ace6ContextIo:0;
}
static __attribute__((unused)) inline int Ace6ContextExpect(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,uint32_t off,uint32_t mask,uint32_t want)
{
 uint32_t v=0;int rc=Ace6ContextRead(o,s,off,&v);s->last_value=v;s->expected=want;
 return rc?rc:((v&mask)==want?0:Ace6ContextMismatch);
}
static __attribute__((unused)) inline int Ace6ContextRoutesFree(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,const Ace6SmmuReadReport *r)
{
 for(unsigned n=0;n<r->groups;++n){uint32_t smr=0,s2cr=0;int rc;
  if((rc=Ace6ContextRead(o,s,0x800+4*n,&smr))||(rc=Ace6ContextRead(o,s,0xc00+4*n,&s2cr)))return rc;
  if(!(smr&0x80000000u))continue;
  const uint32_t sid=smr&0x7fff,mask=(smr>>16)&0x7fff;
  if(!((sid^0u)&~mask)||!((sid^1u)&~mask)||!((sid^5u)&~mask)||
     ((((s2cr>>16)&3u)==0)&&((s2cr&255u)==0||(s2cr&255u)==2)))return Ace6ContextForeign;
 }return Ace6ContextExpect(o,s,0,0x401,0x400);
}
static __attribute__((unused)) inline int Ace6ContextSync(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,unsigned n)
{
 Ace6SmmuContextBank *b=&s->bank[n];int rc;uint32_t v=1;
 if((rc=Ace6ContextWrite(o,s,n,b->base+0x610,4,b->asid))||
    (rc=Ace6ContextWrite(o,s,n,b->base+0x7f0,4,1)))return rc;
 const uint64_t start=o->now_us(o->cookie);
 for(unsigned count=0;count<1024;++count){
  s->polls++;if((rc=Ace6ContextRead(o,s,b->base+0x7f4,&v)))return rc;
  if(!(v&1)){s->syncs++;return 0;}
  if(o->now_us(o->cookie)-start>=10000)return Ace6ContextTimeout;
  if(o->delay_us(o->cookie,count<10?1:16))return Ace6ContextIo;
 }return Ace6ContextTimeout;
}
static __attribute__((unused)) inline int Ace6ContextImage(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,unsigned n,unsigned enabled)
{
 Ace6SmmuContextBank *b=&s->bank[n];ArmSmmu4KContextImage *v=&b->seen;uint32_t lo,hi;int rc;
 if((rc=Ace6ContextRead(o,s,0x1000+4*b->bank,&v->cbar))||
    (rc=Ace6ContextRead(o,s,0x1800+4*b->bank,&v->cba2r))||
    (rc=Ace6ContextRead(o,s,b->base,&v->sctlr))||
    (rc=Ace6ContextRead(o,s,b->base+4,&b->actlr))||
    (rc=Ace6ContextRead(o,s,b->base+0x10,&v->tcr2))||
    (rc=Ace6ContextRead(o,s,b->base+0x30,&v->tcr))||
    (rc=Ace6ContextRead(o,s,b->base+0x38,&v->mair0))||
    (rc=Ace6ContextRead(o,s,b->base+0x3c,&v->mair1))||
    (rc=Ace6ContextRead(o,s,b->base+0x58,&b->fsr)))return rc;
 if((rc=Ace6ContextRead(o,s,b->base+0x20,&lo))||(rc=Ace6ContextRead(o,s,b->base+0x24,&hi)))return rc;
 v->ttbr0=(uint64_t)hi<<32|lo;
 if((rc=Ace6ContextRead(o,s,b->base+0x28,&lo))||(rc=Ace6ContextRead(o,s,b->base+0x2c,&hi)))return rc;
 v->ttbr1=(uint64_t)hi<<32|lo;
 const ArmSmmu4KContextImage *w=&b->want;
 b->mismatch=(v->cbar!=w->cbar)|(v->cba2r!=w->cba2r)<<1|(v->tcr!=w->tcr)<<2|
  (((v->tcr2^w->tcr2)&~(v->tcr2&~w->tcr2&0x60u))!=0)<<3|
  (v->mair0!=w->mair0)<<4|(v->mair1!=w->mair1)<<5|
  (v->ttbr0!=w->ttbr0)<<6|(v->ttbr1!=0)<<7|(v->sctlr!=(enabled?w->sctlr:0))<<8;
 /* FSR and ACTLR are raw observations: no status clearing and no value gate. */
 return b->mismatch?Ace6ContextMismatch:0;
}
static __attribute__((unused)) inline int Ace6ContextWalk(Ace6SmmuContextBank *b)
{
 const uint64_t mask=UINT64_C(0x0000fffffffff000),limit=UINT64_C(1)<<b->config.output_bits;
 const uint64_t *p=(const uint64_t *)b->backing.tables;
 for(unsigned range=0;range<b->range_count;++range){
 for(uint64_t at=0;at<b->range[range].bytes;at+=4096){uint64_t pa=b->tables.root_physical,va=b->range[range].iova+at,leaf=0;
  for(unsigned level=b->tables.start_level;level<4;++level){
   if(pa<b->backing.table_physical||pa-b->backing.table_physical>=b->backing.table_bytes||pa>=limit)return 0;
   const uint64_t index=(pa-b->backing.table_physical)/8+((va>>(12+9*(3-level)))&511);
   leaf=p[index];if((leaf&3)!=3)return 0;pa=leaf&mask;
  }if(pa!=b->range[range].physical+at)return 0;b->walked++;
 }
 }
 return 1;
}
static __attribute__((unused)) inline int Ace6ContextPrepareBank(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,const Ace6SmmuReadReport *r,unsigned n)
{
 Ace6SmmuContextBank *b=&s->bank[n];b->bank=n?2:0;b->asid=b->bank+1;
 b->base=(r->global_pages+b->bank)*4096;b->iova=n?0x4000:0x1000000;
 /* prepare must unwind its own partial allocation on failure. */
 if(o->prepare(o->cookie,n,r->output_bits,&b->backing))return Ace6ContextMemory;
 s->prepared|=1u<<n;
 const Ace6SmmuBacking *m=&b->backing;
 if(!m->tables||!m->data||(m->tables&7)||!m->table_bytes||m->table_bytes>Ace6WideTableBytes||!m->data_bytes||m->data_bytes>1048576||((m->table_bytes|m->data_bytes)&16383)||
    ((m->table_physical|m->data_physical)&16383)||
    m->table_physical>(UINT64_C(1)<<r->output_bits)-m->table_bytes||
    m->data_physical>(UINT64_C(1)<<r->output_bits)-m->data_bytes||
    (m->table_physical<m->data_physical+m->data_bytes&&m->data_physical<m->table_physical+m->table_bytes))return Ace6ContextMemory;
 int native=o->live_topology?o->live_topology(o->cookie,n,b,r):0;
 if(native<0||native>1)return Ace6ContextTables;
 if(native){
  /* Independent root/L2/L3 and padding audit for both native geometries. */
  unsigned l2=0,l3=0;
  if(n||r->output_bits!=36||!Ace6NativeVmGeometry(b->config.leaf_budget,m->table_bytes,&l2,&l3)||m->data_bytes!=0x38000||
   b->config.input_bits!=39||b->config.output_bits!=36||b->config.table_physical!=m->table_physical||
   b->tables.root_physical!=m->table_physical||b->tables.mair!=0xff44||b->tables.table_pages!=1+l2+l3||
   b->tables.leaf_pages||b->tables.start_level!=1||b->tables.upper_region||b->range_count)return Ace6ContextTables;
  const uint64_t *pool=(const uint64_t *)m->tables;
  for(unsigned index=0;index<m->table_bytes/8;++index){uint64_t want=0;
   if(index<l2)want=(m->table_physical+(1+index*513)*4096)|3;
   for(unsigned part=0;part<l2;++part){const unsigned page=1+part*513,children=l3-part*512<512?l3-part*512:512;
    if(index>=page*512&&index-page*512<children)want=(m->table_physical+(page+1+index-page*512)*4096)|3;
   }
   if(pool[index]!=want)return Ace6ContextTables;
  }b->native_live=1;b->iova=0;
 }else{
 if(m->table_bytes>65536)return Ace6ContextMemory;
 b->config=(ArmSmmu4KConfig){39,r->output_bits,m->table_physical,m->data_bytes/4096};
 if(o->describe){if(o->describe(o->cookie,n,m,b->range,16,&b->range_count))return Ace6ContextTables;}
 else {b->range_count=1;b->range[0]=(ArmSmmu4KRange){b->iova,m->data_physical,m->data_bytes,ArmSmmu4KRead|ArmSmmu4KWrite|ArmSmmu4KPrivileged,0,2};}
 if(!b->range_count||b->range_count>16)return Ace6ContextTables;
 for(unsigned k=0;k<b->range_count;++k){const ArmSmmu4KRange *q=&b->range[k];
  if(!q->bytes||((q->physical|q->bytes)&4095)||q->bytes>(UINT64_C(1)<<r->output_bits)||
   q->physical>(UINT64_C(1)<<r->output_bits)-q->bytes||
   (q->physical<m->table_physical+m->table_bytes&&m->table_physical<q->physical+q->bytes))return Ace6ContextTables;
  const int internal=q->physical>=m->data_physical&&q->physical-m->data_physical<=m->data_bytes&&
   q->bytes<=m->data_bytes-(q->physical-m->data_physical);
  if(!internal&&(!o->owns_range||o->owns_range(o->cookie,n,q)!=1))return Ace6ContextTables;
 }
 b->iova=b->range[0].iova;
 if(ArmSmmu4KBuild(&b->config,b->range,b->range_count,(uint64_t *)m->tables,m->table_bytes/4096,&b->tables)||!Ace6ContextWalk(b))return Ace6ContextTables;
 }
 const ArmSmmu4KContextConfig c={&b->config,NULL,&b->tables,NULL,r->idr0,r->idr2,b->asid,0,0,0};
 if(ArmSmmu4KEncodeContext(&c,&b->want))return Ace6ContextTables;
 /* Polled cold profile: no fault IRQ and no upper-region walk. Coherency is
  * unqualified: walks are outer NC and real table memory is cleaned to PoC. */
 b->want.tcr&=~(3u<<30);b->want.ttbr1=0;b->want.sctlr=0x27;b->want.mair0=0xf404ff44;
 return o->publish(o->cookie,n)?Ace6ContextMemory:0;
}
static __attribute__((unused)) inline int Ace6ContextProgram(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,unsigned n)
{
 Ace6SmmuContextBank *b=&s->bank[n];int rc;const ArmSmmu4KContextImage *v=&b->want;
 if((rc=Ace6ContextWrite(o,s,n,b->base,4,0))||(rc=Ace6ContextExpect(o,s,b->base,UINT32_MAX,0)))return rc;
 const uint32_t offsets[]={0x1800+4*b->bank,0x1000+4*b->bank,b->base+0x10,b->base+0x30,b->base+0x38,b->base+0x3c};
 const uint32_t values[]={v->cba2r,v->cbar,v->tcr2,v->tcr,v->mair0,v->mair1};
 for(unsigned k=0;k<6;++k)if((rc=Ace6ContextWrite(o,s,n,offsets[k],4,values[k])))return rc;
 if((rc=Ace6ContextWrite(o,s,n,b->base+0x20,8,v->ttbr0))||
    (rc=Ace6ContextWrite(o,s,n,b->base+0x28,8,0))||(rc=Ace6ContextSync(o,s,n))||
    (rc=Ace6ContextImage(o,s,n,0)))return rc;
 if((rc=Ace6ContextWrite(o,s,n,b->base,4,v->sctlr)))return rc;
 s->enabled|=1u<<n;return Ace6ContextImage(o,s,n,1);
}
static __attribute__((unused)) inline int Ace6ContextStop(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,unsigned n)
{
 Ace6SmmuContextBank *b=&s->bank[n];int rc;
 if((rc=Ace6ContextImage(o,s,n,1))||
    (rc=Ace6ContextWrite(o,s,n,b->base,4,0))||(rc=Ace6ContextExpect(o,s,b->base,UINT32_MAX,0))||
    (rc=Ace6ContextSync(o,s,n))||(rc=Ace6ContextWrite(o,s,n,b->base+0x20,8,0))||
    (rc=Ace6ContextWrite(o,s,n,b->base+0x28,8,0)))return rc;
 for(unsigned off=0x20;off<=0x2c;off+=4)if((rc=Ace6ContextExpect(o,s,b->base+off,UINT32_MAX,0)))return rc;
 s->enabled&=~(1u<<n);b->cleared=1;return 0;
}
static __attribute__((unused)) inline int Ace6ContextRunStages(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,Ace6SmmuReadReport *r,int powered,const Ace6ContextStage *stage)
{
 if(!o||!s||!r||!o->thread||!o->read32||!o->write32||!o->write64||!o->now_us||!o->delay_us||
    !o->prepare||!o->publish||!o->release||o->bytes<0x40000||!o->thread(o->cookie)||!powered||(stage&&!stage->cycle))return Ace6ContextArgument;
 uint32_t phase=0;if(!__atomic_compare_exchange_n(&s->phase,&phase,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return Ace6ContextBusy;
 s->step=1;int rc;
 const Ace6SmmuReadOps rd={o->cookie,o->bytes,o->read32};
 rc=Ace6SmmuReadRun(&rd,r);
 if(rc){rc=Ace6ContextPrerequisite;goto failed;}
 if(r->banks<3||((r->idr1>>16)&255)>0||r->output_bits<36||(stage&&(r->idr0&0x100))){rc=Ace6ContextPrerequisite;goto failed;}
 s->step=2;if((rc=Ace6ContextRoutesFree(o,s,r)))goto failed;
 for(unsigned n=0;n<2;++n){s->step=3+n;if((rc=Ace6ContextPrepareBank(o,s,r,n)))goto failed;}
 /* Four allocations must be disjoint even when a platform callback is wrong. */
 for(unsigned i=0;i<2;++i)for(unsigned j=0;j<2;++j){
  const uint64_t a=i?s->bank[0].backing.data_physical:s->bank[0].backing.table_physical;
  const uint64_t b=j?s->bank[1].backing.data_physical:s->bank[1].backing.table_physical;
  const uint32_t ab=i?s->bank[0].backing.data_bytes:s->bank[0].backing.table_bytes,bb=j?s->bank[1].backing.data_bytes:s->bank[1].backing.table_bytes;
  if(a<b+bb&&b<a+ab){rc=Ace6ContextMemory;goto failed;}
 }
 /* An external owner must not alias the other bank's backing or ranges. */
 for(unsigned i=0;i<2;++i)for(unsigned k=0;k<s->bank[i].range_count;++k){
  const ArmSmmu4KRange *a=&s->bank[i].range[k];const Ace6SmmuContextBank *other=&s->bank[1-i];
  if((a->physical<other->backing.table_physical+other->backing.table_bytes&&
      other->backing.table_physical<a->physical+a->bytes)||
     (a->physical<other->backing.data_physical+other->backing.data_bytes&&
      other->backing.data_physical<a->physical+a->bytes)){rc=Ace6ContextMemory;goto failed;}
  for(unsigned j=0;j<other->range_count;++j){const ArmSmmu4KRange *b=&other->range[j];
   if(a->physical<b->physical+b->bytes&&b->physical<a->physical+a->bytes){rc=Ace6ContextMemory;goto failed;}
  }
 }
 s->step=5;if((rc=Ace6ContextRoutesFree(o,s,r)))goto failed;
 for(unsigned n=0;n<2;++n){s->step=10+n;if((rc=Ace6ContextProgram(o,s,n)))goto failed;s->completed|=1u<<n;}
 if(stage){s->step=19;if((rc=stage->cycle(stage->cookie,o,s,r)))goto failed;}
 s->step=20;if((rc=Ace6ContextRoutesFree(o,s,r)))goto failed;
 for(unsigned n=2;n>0;--n){s->step=21+2-n;if((rc=Ace6ContextStop(o,s,n-1)))goto failed;}
 s->step=24;if((rc=Ace6ContextRoutesFree(o,s,r)))goto failed;
 for(unsigned n=2;n>0;--n){if(o->release(o->cookie,n-1)){rc=Ace6ContextMemory;goto failed;}s->prepared&=~(1u<<(n-1));s->released++;}
 s->step=30;s->code=0;__atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return 0;
failed:
 s->code=rc;
 if(!s->mutated){for(unsigned n=2;n>0;--n)if(s->prepared&(1u<<(n-1))){
   if(o->release(o->cookie,n-1))break;s->prepared&=~(1u<<(n-1));s->released++;
 }}
 if(s->mutated||s->prepared){s->quarantines++;__atomic_store_n(&s->phase,4,__ATOMIC_RELEASE);}
 else __atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);
 return rc;
}
static __attribute__((unused)) inline int Ace6ContextRun(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,Ace6SmmuReadReport *r,int powered)
{return Ace6ContextRunStages(o,s,r,powered,NULL);}

/* SPDX-License-Identifier: MIT */

/* Context lease inlined. */
/* Legacy exact-SID layout only. Target slots are chosen from a fresh full
 * scan, never reserved slot 2. Every SMR is published while S2CR is FAULT.
 * Detach restores the original invalid SMR but retains known FAULT S2CR,
 * rather than replaying unowned reset/firmware values. Unmatched SIDs fault. */
enum {Ace6StreamOk,Ace6StreamArgument,Ace6StreamBusy,Ace6StreamPrerequisite,
 Ace6StreamIo,Ace6StreamForeign,Ace6StreamSlots,Ace6StreamMismatch};
typedef struct {
 uint32_t slot,sid,bank,before_smr,before_s2cr,claimed_smr,claimed_s2cr;
 uint32_t live_smr,live_s2cr,fault_s2cr,detached_smr,detached_s2cr;
} Ace6SmmuStream;
typedef struct {
 uint32_t phase,code,step,groups,selected,touched,claimed,routed,faulted,detached;
 uint32_t reads,writes,denied,quarantines,master_checks,armed,planned_offset,planned_value;
 uint32_t last_offset,last_value,expected;
 uint32_t smr[Ace6SmmuReadMax],s2cr[Ace6SmmuReadMax];
 Ace6SmmuStream stream[3];
} Ace6SmmuStreamLease;
typedef struct {void *cookie;int (*idle)(void *);} Ace6StreamMasterOps;
static __attribute__((unused)) inline int Ace6StreamCanReturn(const Ace6SmmuStreamLease *s)
{unsigned p=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);return (p==0||p==2)&&!s->armed&&s->touched==s->detached;}
static __attribute__((unused)) inline int Ace6StreamPrepareReturn(Ace6SmmuStreamLease *s)
{uint32_t p=0;return (__atomic_compare_exchange_n(&s->phase,&p,2,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)||p==2)&&!s->armed&&s->touched==s->detached;}
static __attribute__((unused)) inline int Ace6StreamWriteAllowed(const Ace6SmmuStreamLease *s,uint32_t at,uint32_t v)
{
 if(__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE)!=1||!s->armed||s->planned_offset!=at||s->planned_value!=v)return 0;
 for(unsigned n=0;n<3;++n){const Ace6SmmuStream *x=&s->stream[n];
  if(!(s->selected&(1u<<n))||x->slot==2||x->slot>=s->groups)continue;
  if(at==0x800+4*x->slot)return v==(0x80000000u|x->sid)||(!(x->before_smr&0x80000000u)&&v==x->before_smr);
  if(at==0xc00+4*x->slot)return v==0x20300||v==(0x300|x->bank);
 }return 0;
}
static __attribute__((unused)) inline int Ace6StreamRead(const Ace6SmmuContextOps *o,Ace6SmmuStreamLease *s,uint32_t at,uint32_t *v)
{s->last_offset=at;s->reads++;if(o->read32(o->cookie,at,v))return Ace6StreamIo;s->last_value=*v;return 0;}
static __attribute__((unused)) inline int Ace6StreamWrite(const Ace6SmmuContextOps *o,Ace6SmmuStreamLease *s,unsigned n,uint32_t at,uint32_t v)
{
 s->planned_offset=at;s->planned_value=v;s->armed=1;s->last_offset=at;
 if(!Ace6StreamWriteAllowed(s,at,v)){s->denied++;s->armed=0;return Ace6StreamArgument;}
 s->touched|=1u<<n;s->writes++;int rc=o->write32(o->cookie,at,v);s->armed=0;return rc?Ace6StreamIo:0;
}
static __attribute__((unused)) inline int Ace6StreamExpect(const Ace6SmmuContextOps *o,Ace6SmmuStreamLease *s,uint32_t at,uint32_t mask,uint32_t want,uint32_t *record)
{uint32_t v=0;int rc=Ace6StreamRead(o,s,at,&v);s->expected=want;if(record)*record=v;return rc?rc:((v&mask)==want?0:Ace6StreamMismatch);}
static __attribute__((unused)) inline int Ace6StreamIdle(const Ace6StreamMasterOps *m,Ace6SmmuStreamLease *s)
{s->master_checks++;return m->idle(m->cookie)==1?0:Ace6StreamPrerequisite;}
static __attribute__((unused)) inline int Ace6StreamScan(const Ace6SmmuContextOps *o,Ace6SmmuStreamLease *s,unsigned kind)
{
 uint32_t id=0,control=0;int rc;
 if((rc=Ace6StreamRead(o,s,0x20,&id))||(rc=Ace6StreamRead(o,s,0,&control)))return rc;
 if((id&255)!=s->groups||(id&0x08000100u)!=0x08000000u||(control&0x407)!=0x406)return Ace6StreamPrerequisite;
 for(unsigned slot=0;slot<s->groups;++slot){uint32_t smr=0,s2cr=0;
  if((rc=Ace6StreamRead(o,s,0x800+4*slot,&smr))||(rc=Ace6StreamRead(o,s,0xc00+4*slot,&s2cr)))return rc;
  unsigned own=3;for(unsigned n=0;n<3;++n)if((s->selected&(1u<<n))&&s->stream[n].slot==slot)own=n;
  if(!kind&&own<3){const Ace6SmmuStream *x=&s->stream[own];if(smr!=x->before_smr||s2cr!=x->before_s2cr||(smr&0x80000000u))return Ace6StreamForeign;}
  if(kind&&own<3){
   const Ace6SmmuStream *x=&s->stream[own];
   const uint32_t match=kind==3?x->before_smr:(0x80000000u|x->sid),route=kind==2?(0x300|x->bank):0x20300;
   if(smr!=match||(s2cr&0x030303ffu)!=route)return Ace6StreamMismatch;
   continue;
  }
  if(!kind){s->smr[slot]=smr;s->s2cr[slot]=s2cr;}
  if(!(smr&0x80000000u))continue;
  const uint32_t sid=smr&0x7fff,mask=(smr>>16)&0x7fff;
  if(!((sid^0u)&~mask)||!((sid^1u)&~mask)||!((sid^5u)&~mask)||
     (((s2cr>>16)&3u)==0&&((s2cr&255u)==0||(s2cr&255u)==2)))return Ace6StreamForeign;
 }return 0;
}
static __attribute__((unused)) inline int Ace6StreamChoose(Ace6SmmuStreamLease *s)
{
 const unsigned preferred[]={0,3,1},sid[]={0,1,5},bank[]={0,0,2};
 for(unsigned n=0;n<3;++n){s->stream[n].slot=UINT32_MAX;s->stream[n].sid=sid[n];s->stream[n].bank=bank[n];}
 for(unsigned n=0;n<3;++n)if(preferred[n]<s->groups&&!(s->smr[preferred[n]]&0x80000000u)){s->stream[n].slot=preferred[n];s->selected|=1u<<n;}
 for(unsigned n=0;n<3;++n){
  if(s->selected&(1u<<n))continue;
  for(unsigned slot=0;slot<s->groups;++slot){
   if(slot==2||(s->smr[slot]&0x80000000u))continue;
   unsigned used=0;for(unsigned k=0;k<3;++k)if((s->selected&(1u<<k))&&s->stream[k].slot==slot)used=1;
   if(!used){s->stream[n].slot=slot;s->selected|=1u<<n;break;}
  }if(!(s->selected&(1u<<n)))return Ace6StreamSlots;
 }
 for(unsigned n=0;n<3;++n){Ace6SmmuStream *x=&s->stream[n];x->before_smr=s->smr[x->slot];x->before_s2cr=s->s2cr[x->slot];}
 return 0;
}
static __attribute__((unused)) inline int Ace6StreamRunWithBody(const Ace6SmmuContextOps *o,const Ace6StreamMasterOps *m,Ace6SmmuStreamLease *s,Ace6SmmuContextLease *c,const Ace6SmmuReadReport *r,int (*body)(void *),void *cookie)
{
 if(!o||!o->thread||!o->read32||!o->write32||!m||!m->idle||!s||!c||!r||!r->layout||r->groups>=Ace6SmmuReadMax||!o->thread(o->cookie)||c->phase!=1||c->prepared!=3||c->enabled!=3||c->completed!=3)return Ace6StreamArgument;
 uint32_t p=0;if(!__atomic_compare_exchange_n(&s->phase,&p,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return Ace6StreamBusy;
 s->groups=r->groups;s->step=1;int rc;
 if((r->idr0&0x100)||((r->idr0>>9)&15)<3){rc=Ace6StreamPrerequisite;goto failed;}
 if((rc=Ace6StreamIdle(m,s))||(rc=Ace6StreamScan(o,s,0))||(rc=Ace6StreamChoose(s)))goto failed;
 s->step=2;if((rc=Ace6StreamIdle(m,s))||(rc=Ace6StreamScan(o,s,0)))goto failed;
 for(unsigned n=0;n<3;++n){Ace6SmmuStream *x=&s->stream[n];
  s->step=10+n;
  if((rc=Ace6StreamWrite(o,s,n,0xc00+4*x->slot,0x20300))||
     (rc=Ace6StreamExpect(o,s,0xc00+4*x->slot,0x030303ff,0x20300,&x->claimed_s2cr))||
     (rc=Ace6StreamWrite(o,s,n,0x800+4*x->slot,0x80000000u|x->sid))||
     (rc=Ace6StreamExpect(o,s,0x800+4*x->slot,UINT32_MAX,0x80000000u|x->sid,&x->claimed_smr)))goto failed;
  s->claimed|=1u<<n;
 }
 s->step=20;if((rc=Ace6StreamIdle(m,s))||(rc=Ace6StreamScan(o,s,1)))goto failed;
 if(Ace6ContextImage(o,c,0,1)||Ace6ContextImage(o,c,1,1)){rc=Ace6StreamMismatch;goto failed;}
 for(unsigned n=0;n<3;++n){Ace6SmmuStream *x=&s->stream[n];s->step=21+n;
  if((rc=Ace6StreamWrite(o,s,n,0xc00+4*x->slot,0x300|x->bank))||
     (rc=Ace6StreamExpect(o,s,0xc00+4*x->slot,0x030303ff,0x300|x->bank,&x->live_s2cr))||
     (rc=Ace6StreamExpect(o,s,0x800+4*x->slot,UINT32_MAX,0x80000000u|x->sid,&x->live_smr)))goto failed;
  s->routed|=1u<<n;
 }
 s->step=30;if((rc=Ace6StreamIdle(m,s))||(rc=Ace6StreamScan(o,s,2)))goto failed;
 if(body){if(body(cookie)){rc=Ace6StreamPrerequisite;goto failed;}if((rc=Ace6StreamIdle(m,s)))goto failed;}
 for(unsigned n=0;n<3;++n){Ace6SmmuStream *x=&s->stream[n];s->step=31+n;
  if((rc=Ace6StreamWrite(o,s,n,0xc00+4*x->slot,0x20300))||
     (rc=Ace6StreamExpect(o,s,0xc00+4*x->slot,0x030303ff,0x20300,&x->fault_s2cr)))goto failed;
  s->faulted|=1u<<n;
 }
 s->step=40;if((rc=Ace6StreamIdle(m,s))||(rc=Ace6StreamScan(o,s,1)))goto failed;
 for(unsigned n=0;n<3;++n){Ace6SmmuStream *x=&s->stream[n];s->step=41+n;
  if((rc=Ace6StreamWrite(o,s,n,0x800+4*x->slot,x->before_smr))||
     (rc=Ace6StreamExpect(o,s,0x800+4*x->slot,UINT32_MAX,x->before_smr,&x->detached_smr))||
     (rc=Ace6StreamExpect(o,s,0xc00+4*x->slot,0x030303ff,0x20300,&x->detached_s2cr)))goto failed;
  s->detached|=1u<<n;
 }
 s->step=50;if((rc=Ace6StreamIdle(m,s))||(rc=Ace6StreamScan(o,s,3)))goto failed;
 s->step=60;s->code=0;__atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return 0;
failed:
 s->code=rc;s->armed=0;
 if(s->touched){s->quarantines++;__atomic_store_n(&s->phase,4,__ATOMIC_RELEASE);}
 else __atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return rc;
}
static __attribute__((unused)) inline int Ace6StreamRun(const Ace6SmmuContextOps *o,const Ace6StreamMasterOps *m,Ace6SmmuStreamLease *s,Ace6SmmuContextLease *c,const Ace6SmmuReadReport *r)
{return Ace6StreamRunWithBody(o,m,s,c,r,NULL,NULL);}

/* SPDX-License-Identifier: MIT */
/*
 * A830Regs.h：A830（Gen8，chip id 0x44050001，DT "qcom,adreno-gpu-gen8-0-1"）/ SM8750 / 一加 13T PKX110
 * 的唯一寄存器头文件。驱动的每个模块（A830Smmu、A830Gmu、A830Hfi、A830Votes、A830Cp、A830Zap、A830Irq、
 * A830Fence、A830Dcvs、Adreno830Start、参数化后的 NativeAdreno* 与主机测试）都从这里取硬件事实。
 *
 * 由下列输入合并、去重、统一命名而来（docs/ARCHITECTURE.md 0.4、2.2；IMPLEMENTATION_PLAN M0）：
 *   docs/inputs/power-gmu/A830PowerGmuRegs.h  电源、时钟、GMU、HFI、RSCC、CX_MISC、RPMh 编码、超时
 *   docs/inputs/perf/a830_perf_regs.h         中断、忙计数、LLCC、DPU、面板
 *   docs/inputs/regs/a8xx_regs.txt、a8xx_gmu_regs.txt（Mesa 寄存器 XML 导出）与 ARCHITECTURE 第 4 节用到的
 *   CP/RBBM/UCHE/GBIF/SMMU/GMU 偏移和取值。
 * 只放硬件事实（地址、偏移、位、取值、编码、超时上限），不含流程代码；流程见 ARCHITECTURE 第 4 节。
 *
 * 来源标注（每组注释里写明）：
 *   [MESA] freedreno 寄存器 XML（MIT）：a6xx.xml、a6xx_gmu.xml、adreno_pm4.xml 的 A8XX 变体
 *   [KGSL] 本机型 KGSL gen8：gen8_reg.h、adreno_gen8*.c、adreno_hfi.h、kgsl_gmu_core.h、adreno-gpulist.h（gen8_0_1）
 *   [LNX]  Linux drm/msm a8xx_gpu.c、a6xx_gmu.c、a6xx_gpu.c、a8xx_catalog.c；iommu/arm-smmu.h；soc/qcom/llcc-qcom.c；dpu1
 *   [CLK]  Linux clk/qcom gpucc-sm8750.c、gcc-sm8750.c、gxclkctl-kaanapali.c
 *   [DT]   本机运行时设备树（live.dts）
 *   [HW]   本机实测（PKX110）；[SOC] 同 SoC 实测（annibale、hummer）
 *   [ARCH] docs/ARCHITECTURE.md 的取值（括号内为节号）；两个来源冲突时注释写明取哪个、为什么
 *   GPL 源码（KGSL、Linux）只用来核对事实，这里的名字、组织和注释都是自写的。
 *
 * 命名与约定：
 *   A8XX_<名>         GPU 地址空间的 dword 偏移（物理地址 = 0x03D00000 + 4×dword，ARCH 0.3）。GPU 块用 Mesa A8XX
 *                     的名字；GMU 块用 KGSL gen8 的 GMUCX_/GMUAO_ 写法（Mesa 的 GMU 名字按代际混用，A8XX 版本不全）；
 *                     CX_MISC 用 KGSL 的 GPU 空间偏移（0x27800 起）。名字带 _PIPE 的寄存器按管线分组，访问前先写
 *                     A8XX_CP_APERTURE_CNTL_HOST 选管线（ARCH 4.8），用完写回 0。
 *   reg64             <名> 是低 32 位，<名>_HI 是高 32 位（低地址 +1）；SMMU 的 64 位寄存器同理（字节 +4）。
 *   A8XX_RSCC_*       GPU RSCC 块内 dword 偏移（相对 0x03D50000）。
 *   A830_SMMU_*       GPU SMMU（MMU-500，0x03DA0000）块内字节偏移、位与取值。
 *   SM8750_GCC_*、SM8750_GPUCC_*  时钟控制器块内字节偏移。
 *   A830_*            本机/本驱动专有的取值、地址布局、编码、超时；SM8750_* 为 SoC 级窗口与非 GPU 块。
 *   位字段宏           <寄存器宏名>_<字段名>；取值宏 A830_<寄存器>_VALUE 或按用途命名。
 * 电源域：A8XX_RBBM_*、A8XX_CP_*、A8XX_UCHE_*、GRAS/RB/SP/TPL1 属 GX，只能在 OOB_GPU 应答且
 *   GMUCX_GFX_PWR_CLK_STATUS[1:0]==0 之后访问（ARCH 4.7.8），否则同步外部中止；GBIF（0x3C00 起）、GMU、RSCC、
 *   CX_MISC 属 CX，S1 第 9 步之后可访问（ARCH 4.2.2）。
 * 访问宽度：全部 32 位，唯一例外是 SMMU 的 TLBIVA/TLBIVAA/TLBIVAL/TLBIVAAL，必须单条 64 位存储（ARCH 4.5.2）。
 * 只记录、不作判据（ARCH 第 10 节）：sGFSR、CB FSR、CP_RB_RPTR/WPTR 初值、CP_SQE_CNTL 读回、GMU AO bit3/bit5、
 *   GMU2HOST bit23、GPU_CX_BUSY_STATUS、CX_MISC_GFX_PWR_CLK_STATUS、SW_FUSE_VALUE；这些宏的注释里标“只记录”。
 *
 * 不在这里的东西：非上下文表、保护表、GBIF CX 表、AO HWCG 表、双三次权重、pwrup/ifpc/dyn 表在生成的 A830HwInit.h；
 *   各 bin 档位表、DDR/CNOC/GMU 档表在 platform/sm8750/Sm8750GpuLevels.h（生成，经 Adreno830Board 传入）；
 *   SMC 功能号在 platform/sm8750/Sm8750Scm.h（SM8750_SCM_*）；apps DRV-2 的 TCS 布局在 platform/sm8750/Sm8750Rpmh.h。
 *
 * 本文件可独立用 C11 与 C++17（及内核的 gnu17、gnu++2b）编译，只依赖 <stdint.h>，不定义任何对象或函数。
 */
#ifndef A830_REGS_H
#define A830_REGS_H
#include <stdint.h>

#if defined(__cplusplus)
#define A830_STATIC_ASSERT(expr, why) static_assert((expr), why)
#else
#define A830_STATIC_ASSERT(expr, why) _Static_assert((expr), why)
#endif

/* ===================================================================================================================
 * 1. 物理窗口与地址换算 [DT][ARCH 0.3、3.2]
 *    运行期一律用 Adreno830Board 传入的窗口；这里的值是生成器与主机测试比对用的期望值，也是换算宏的基准。
 * =================================================================================================================== */
#define A830_GPU_PHYS                   0x03D00000ull  /* kgsl_3d0_reg_memory：GX 寄存器与 CX 侧 GBIF */
#define A830_GPU_BYTES                  0x00040000u
#define A830_GMU_PHYS                   0x03D37000ull  /* gmu@3d37000 "gmu"：GMU CX、GMU AO（经 dword 偏移换算） */
#define A830_GMU_BYTES                  0x00068000u
#define A830_GMU_AO_PHYS                0x03D40000ull  /* "gmu_ao_blk_dec0"（KGSL 单独映射；本驱动经 gmu 窗口访问 GMUAO） */
#define A830_GMU_AO_BYTES               0x00010000u
#define A830_RSCC_PHYS                  0x03D50000ull  /* GPU 节点 "rscc" */
#define A830_RSCC_BYTES                 0x00010000u
#define A830_CX_DBGC_PHYS               0x03D61000ull  /* "cx_dbgc" */
#define A830_CX_DBGC_BYTES              0x00003000u
#define A830_GX_GDSCR_PHYS              0x03D68024ull  /* gx_clkctl_gx_gdsc 的 GDSCR [DT][CLK] */
#define A830_GX_CFG_GDSCR_PHYS          0x03D68028ull  /* CFG_GDSCR = GDSCR + 4 */
#define A830_GPUCC_PHYS                 0x03D90000ull  /* clock-controller@3d90000 */
#define A830_GPUCC_BYTES                0x00009800u
#define A830_CX_MISC_PHYS               0x03D9E000ull  /* GPU 节点 "cx_misc" */
#define A830_CX_MISC_BYTES              0x00002000u
#define A830_SMMU_PHYS                  0x03DA0000ull  /* kgsl-smmu@3da0000 */
#define A830_SMMU_BYTES                 0x00040000u
#define A830_ZAP_PHYS                   0x9B09A000ull  /* gpu-microcode@9b09a000，no-map */
#define A830_ZAP_BYTES                  0x00002000u
#define SM8750_GCC_PHYS                 0x00100000ull
#define SM8750_GCC_BYTES                0x001F4200u
#define SM8750_RSC_DRV2_PHYS            0x16520000ull  /* apps_rsc "drv-2"：tcs-offset 0xD00、tcs-distance 0x2A0 [DT][HW] */
#define SM8750_RSC_DRV2_BYTES           0x00010000u
#define SM8750_CMD_DB_PHYS              0x81C60000ull  /* aop_cmd_db_region */
#define SM8750_CMD_DB_BYTES             0x00020000u
#define SM8750_SMEM_PHYS                0x81D00000ull  /* 只允许读 [0x1000,0x9E000) 与 [0x1FF000,0x200000) [HW] */
#define SM8750_SMEM_BYTES               0x00200000u
#define SM8750_QFPROM_PHYS              0x221C8000ull  /* qfprom 中含 GPU 速度档的页 */
#define SM8750_QFPROM_BYTES             0x00001000u
#define SM8750_QFPROM_GPU_SPEED_BIN     0x00000138u    /* gpu_speed_bin@138：reg <0x138 2>，bits [8:0] */
#define SM8750_GPU_SPEED_BIN_MASK       0x000001FFu
#define SM8750_AOSS_QMP_PHYS            0x0C300000ull  /* aoss_qmp 消息区 */
#define SM8750_AOSS_QMP_BYTES           0x00000400u
#define SM8750_IPCC_PHYS                0x00406000ull  /* ipcc_mproc */
#define SM8750_IPCC_BYTES               0x00001000u
#define SM8750_TSENS2_TM_PHYS           0x0C22A000ull  /* tsens2 第一段（TM） */
#define SM8750_TSENS2_TM_BYTES          0x000001FFu

/* GPU 空间 dword 偏移的换算。GMU 与 CX_MISC 的寄存器沿用 KGSL 的 GPU 空间偏移，经各自窗口访问。 */
#define A830_GPU_REG_BYTE(dw)           (4u * (uint32_t)(dw))                              /* GPU 窗口内字节偏移 */
#define A830_GPU_REG_PHYS(dw)           (A830_GPU_PHYS + 4ull * (uint64_t)(dw))            /* 物理地址 */
#define A830_GMU_WIN_DELTA              0x00037000u    /* A830_GMU_PHYS - A830_GPU_PHYS */
#define A830_GMU_REG_BYTE(dw)           (4u * (uint32_t)(dw) - A830_GMU_WIN_DELTA)         /* gmu 窗口内字节偏移 */
#define A830_CX_MISC_WIN_DELTA          0x0009E000u    /* A830_CX_MISC_PHYS - A830_GPU_PHYS */
#define A830_CX_MISC_REG_BYTE(dw)       (4u * (uint32_t)(dw) - A830_CX_MISC_WIN_DELTA)     /* cx_misc 窗口内字节偏移 */
#define A830_RSCC_REG_BYTE(dw)          (4u * (uint32_t)(dw))                              /* rscc 窗口内字节偏移 */
#define A830_RSCC_REG_PHYS(dw)          (A830_RSCC_PHYS + 4ull * (uint64_t)(dw))
#define A830_GPU_REG_IN_WINDOW(dw)      ((uint32_t)(dw) < A830_GPU_BYTES / 4u)
#define A830_GMU_REG_IN_WINDOW(dw)      ((uint32_t)(dw) >= A830_GMU_WIN_DELTA / 4u && \
                                         (uint32_t)(dw) < (A830_GMU_WIN_DELTA + A830_GMU_BYTES) / 4u)
#define A830_CX_MISC_REG_IN_WINDOW(dw)  ((uint32_t)(dw) >= A830_CX_MISC_WIN_DELTA / 4u && \
                                         (uint32_t)(dw) < (A830_CX_MISC_WIN_DELTA + A830_CX_MISC_BYTES) / 4u)

/* ===================================================================================================================
 * 2. RBBM [MESA][KGSL gen8_reg.h]（GX 域）
 * =================================================================================================================== */
#define A8XX_RBBM_GBIF_HALT             0x0000Au       /* GX 侧 GBIF 停机；bit0 = 停 GX 客户端 */
#define A8XX_RBBM_GBIF_HALT_ACK         0x0000Bu
#define A8XX_RBBM_STATUS                0x00012u
#define A8XX_RBBM_STATUS1               0x00013u       /* 超时转储 */
#define A8XX_RBBM_GFX_STATUS            0x00015u       /* 超时转储 */
#define A8XX_RBBM_INTERFACE_HANG_INT_CNTL 0x0002Fu
#define A8XX_RBBM_INT_CLEAR_CMD         0x00061u       /* 写 1 清 */
#define A8XX_RBBM_INT_0_MASK            0x00062u
#define A8XX_RBBM_INT_0_STATUS          0x0006Au       /* 屏蔽后的状态；未屏蔽影子见 A8XX_GMUAO_RBBM_INT_UNMASKED_STATUS_SHADOW */
#define A8XX_RBBM_SW_FUSE_INT_STATUS    0x00071u
#define A8XX_RBBM_SW_FUSE_INT_MASK      0x00072u
#define A8XX_RBBM_CLOCK_CNTL_GLOBAL     0x0009Au
#define A8XX_RBBM_CGC_GLOBAL_LOAD_CMD   0x0009Bu
#define A8XX_RBBM_CGC_P2S_TRIG_CMD      0x0009Cu
#define A8XX_RBBM_CGC_P2S_STATUS        0x0009Fu
#define A8XX_RBBM_CGC_0_PC              0x0010Bu
#define A8XX_RBBM_PERFCTR_GPU_BUSY_MASKED 0x0019Eu
#define A8XX_RBBM_PERFCTR_SRAM_INIT_STATUS 0x0019Fu    /* A7XX 是 0x50F */
#define A8XX_RBBM_PERFCTR_CP(i)         (0x001B0u + 2u * (uint32_t)(i))   /* reg64 数组，14 个；CP0 由 CP_PERFCTR_CP_SEL[0]=1 计周期 */
#define A8XX_RBBM_PERFCTR_CP_COUNT      14u
#define A8XX_RBBM_PERFCTR_SRAM_INIT_CMD 0x00449u       /* A7XX 是 0x50E */
#define A8XX_RBBM_PERFCTR_CNTL          0x00460u
#define A8XX_RBBM_SLICE_PERFCTR_CNTL    0x00500u
#define A8XX_RBBM_SLICE_INTERFACE_HANG_INT_CNTL 0x0058Fu
#define A8XX_RBBM_SLICE_PERFCTR_SRAM_INIT_CMD 0x005E8u
#define A8XX_RBBM_SECVID_TRUST_CNTL     0x0F400u       /* 决不直接写：ZAP 可用时受安全保护，写即 XPU 违规（ARCH 4.11） */
#define A8XX_RBBM_SECVID_TSB_TRUSTED_BASE 0x0F800u     /* reg64 */
#define A8XX_RBBM_SECVID_TSB_TRUSTED_BASE_HI 0x0F801u
#define A8XX_RBBM_SECVID_TSB_TRUSTED_SIZE 0x0F802u
#define A8XX_RBBM_SECVID_TSB_CNTL       0x0F803u

/* RBBM_INT_0_STATUS / _MASK / INT_CLEAR_CMD 的位 [MESA A6XX_RBBM_INT_0_MASK][KGSL GEN8_INT_*] */
#define A8XX_RBBM_INT_0_GPU_IDLE        (1u << 0)
#define A8XX_RBBM_INT_0_CP_AHB_ERROR    (1u << 1)
#define A8XX_RBBM_INT_0_ATB_ASYNCFIFO_OVERFLOW (1u << 6)
#define A8XX_RBBM_INT_0_GPC_ERROR       (1u << 7)
#define A8XX_RBBM_INT_0_CP_SW           (1u << 8)
#define A8XX_RBBM_INT_0_CP_HW_ERROR     (1u << 9)
#define A8XX_RBBM_INT_0_PM4CPINTERRUPT  (1u << 15)     /* 正常事件，只计数 */
#define A8XX_RBBM_INT_0_CP_RB_DONE_TS   (1u << 17)     /* 正常事件，只计数 */
#define A8XX_RBBM_INT_0_CP_CACHE_FLUSH_TS (1u << 20)   /* 环栅栏 CP_EVENT_WRITE7(CACHE_CLEAN|IRQ) 完成 */
#define A8XX_RBBM_INT_0_ATB_BUS_OVERFLOW (1u << 22)
#define A8XX_RBBM_INT_0_HANG_DETECT     (1u << 23)
#define A8XX_RBBM_INT_0_UCHE_OOB_ACCESS (1u << 24)
#define A8XX_RBBM_INT_0_UCHE_TRAP       (1u << 25)
#define A8XX_RBBM_INT_0_TSB_WRITE_ERROR (1u << 28)
#define A8XX_RBBM_INT_0_SW_FUSE_VIOLATION (1u << 29)
/* A8XX_INT_MASK = Linux A8XX_INT_MASK = KGSL GEN8_INT_MASK（ARCH 4.8 第 16 步）：位 1,6,7,8,9,15,17,20,22,23,24,25,28,29 */
#define A8XX_INT_MASK                   0x33D283C2u
/* 错误位：INT_MASK 去掉 bit15、bit17 两个正常事件与 bit20 栅栏（ARCH 4.12.3 第 4 步，含 bit8 CP_SW；
 * docs/inputs/perf 的 A8XX_INT_ERRORS 漏了 bit8，以 ARCH 为准） */
#define A8XX_INT_ERRORS                 0x33C003C2u
#define A8XX_INT_FATAL                  (A8XX_RBBM_INT_0_CP_HW_ERROR | A8XX_RBBM_INT_0_HANG_DETECT)  /* 上半部立即降掩码 */
#define A830_INT_MASK_FENCE_ONLY        A8XX_RBBM_INT_0_CP_CACHE_FLUSH_TS   /* 致命错误后只留栅栏中断：0x00100000 */

/* RBBM_STATUS [MESA A8XX]：空闲判据 = 除 bit0 外全 0，且 RBBM_INT_0_STATUS 的 HANG_DETECT 为 0（ARCH 4.9） */
#define A8XX_RBBM_STATUS_CP_AHB_BUSY_CX_MASTER (1u << 0)
#define A8XX_RBBM_STATUS_CP_BUSY        (1u << 2)
#define A8XX_RBBM_STATUS_GPU_BUSY_IGN_AHB (1u << 23)
#define A8XX_RBBM_STATUS_BUSY_MASK      (~A8XX_RBBM_STATUS_CP_AHB_BUSY_CX_MASTER)
#define A8XX_RBBM_CGC_P2S_STATUS_TXDONE (1u << 0)      /* 轮询上限 10 µs，超时只记录（ARCH 4.11 第 11 步） */
#define A8XX_RBBM_PERFCTR_SRAM_INIT_STATUS_DONE (1u << 0)
#define A8XX_RBBM_GBIF_HALT_GX          (1u << 0)

/* hw_init 取值（ARCH 4.8）[LNX a8xx hw_init][KGSL gen8_start] */
#define A8XX_RBBM_INTERFACE_HANG_INT_CNTL_EN (1u << 30)
#define A830_HANG_DETECT_CYCLES         0x00CFFFFFu    /* KGSL gen8_0_1 hang_detect_cycles */
#define A830_RBBM_INTERFACE_HANG_INT_CNTL_VALUE 0x40CFFFFFu
#define A830_RBBM_SLICE_INTERFACE_HANG_INT_CNTL_VALUE 0x40000000u
#define A830_RBBM_PERFCTR_GPU_BUSY_MASKED_VALUE 0xFFFFFFFFu
#define A830_RBBM_PERFCTR_CNTL_VALUE    0x00000001u    /* RBBM_PERFCTR_CNTL 与 RBBM_SLICE_PERFCTR_CNTL 都写 1 */
/* HWCG（ARCH 4.11 第 11 步） */
#define A830_RBBM_CGC_0_PC_VALUE        0x00000702u

/* ===================================================================================================================
 * 3. CP [MESA][KGSL gen8_reg.h]（GX 域）
 *    注意：Gen8 的 CP_SQE_CNTL 是 0x815，0x808 在 Gen8 上是 CP_RB_RPTR_ADDR_BV（A7XX 的 0x808 才是 SQE_CNTL），决不能写 0x808
 *    当作启动 SQE（ARCH 2.2、4.9）。
 * =================================================================================================================== */
#define A8XX_CP_RB_BASE                 0x00800u       /* reg64 */
#define A8XX_CP_RB_BASE_HI              0x00801u
#define A8XX_CP_RB_CNTL                 0x00802u
#define A8XX_CP_RB_RPTR_WR              0x00803u
#define A8XX_CP_RB_RPTR_ADDR            0x00804u       /* reg64：BR 的 RPTR 影子 = memptrs+0 */
#define A8XX_CP_RB_RPTR_ADDR_HI         0x00805u
#define A8XX_CP_RB_RPTR                 0x00806u       /* 启动前读到的值只记录 */
#define A8XX_CP_RB_WPTR                 0x00807u       /* 只用围栏写（ARCH 4.13.2） */
#define A8XX_CP_RB_RPTR_ADDR_BV         0x00808u       /* reg64：BV 的 RPTR 影子 = memptrs+8 */
#define A8XX_CP_RB_RPTR_ADDR_BV_HI      0x00809u
#define A8XX_CP_RB_RPTR_BV              0x0080Au
#define A8XX_CP_SMMU_STREAM_ID_LPAC     0x00814u       /* 非上下文表第一项，写 0x101：LPAC 用 SID1 取微码（ARCH 4.5.5） */
#define A8XX_CP_SQE_CNTL                0x00815u       /* 写 1 启动 SQE；读回只记录 */
#define A8XX_CP_SQE_INSTR_BASE          0x00816u       /* reg64 */
#define A8XX_CP_SQE_INSTR_BASE_HI       0x00817u
#define A8XX_CP_AQE_INSTR_BASE_0        0x00818u       /* reg64 */
#define A8XX_CP_AQE_INSTR_BASE_0_HI     0x00819u
#define A8XX_CP_AQE_INSTR_BASE_1        0x0081Au       /* reg64：只在开 LPAC 时写，首版不写 */
#define A8XX_CP_AQE_INSTR_BASE_1_HI     0x0081Bu
#define A8XX_CP_APERTURE_CNTL_HOST      0x0081Cu       /* 主机访问 _PIPE 寄存器前选管线；中断上半部从不碰 */
#define A8XX_CP_APERTURE_CNTL_GMU       0x0081Du
#define A8XX_CP_APERTURE_CNTL_CD        0x0081Eu
#define A8XX_CP_CP2GMU_STATUS           0x00822u       /* 超时转储；bit0 IFPC */
#define A8XX_CP_SCRATCH_GLOBAL(i)       (0x0082Au + (uint32_t)(i))        /* 4 个；[2] = 0x82C 存栅栏序号（A7XX 是 0x885） */
#define A8XX_CP_SCRATCH_GLOBAL_COUNT    4u
#define A8XX_CP_SCRATCH_PIPE(i)         (0x00830u + (uint32_t)(i))        /* 5 个，按管线 */
#define A8XX_CP_SCRATCH_PIPE_COUNT      5u
#define A8XX_CP_RL_ERROR_DETAILS_0      0x00840u       /* 超时转储 */
#define A8XX_CP_RL_ERROR_DETAILS_1      0x00841u
#define A8XX_CP_APRIV_CNTL_PIPE         0x0084Du
#define A8XX_CP_PROTECT_CNTL_PIPE       0x0084Eu       /* BR、BV 各写一次 */
#define A8XX_CP_PROTECT_STATUS_PIPE     0x0084Fu
#define A8XX_CP_PROTECT_GLOBAL(i)       (0x00850u + (uint32_t)(i))        /* 64 个；表来自 A830HwInit.h */
#define A8XX_CP_PROTECT_GLOBAL_COUNT    64u
#define A8XX_CP_PROTECT_PIPE(i)         (0x008A0u + (uint32_t)(i))        /* 16 个；只写 [15]（last span，BR、BV） */
#define A8XX_CP_PROTECT_PIPE_COUNT      16u
#define A8XX_CP_HW_FAULT_STATUS_PIPE    0x008B3u
#define A8XX_CP_HW_FAULT_STATUS_MASK_PIPE 0x008B4u
#define A8XX_CP_INTERRUPT_STATUS_GLOBAL 0x008B5u
#define A8XX_CP_INTERRUPT_STATUS_MASK_GLOBAL 0x008B6u
#define A8XX_CP_INTERRUPT_STATUS_PIPE   0x008B7u
#define A8XX_CP_INTERRUPT_STATUS_MASK_PIPE 0x008B8u
#define A8XX_CP_PIPE_STATUS_PIPE        0x008B9u
#define A8XX_CP_SQE_STATUS_PIPE         0x008BBu
#define A8XX_CP_PERFCTR_CP_SEL(i)       (0x008D0u + (uint32_t)(i))        /* 21 个 */
#define A8XX_CP_PERFCTR_CP_SEL_COUNT    21u
#define A8XX_CP_ALWAYS_ON_COUNTER       0x008E7u       /* reg64；S8 与 GMU AO 计数器比对（ARCH 1.3 第 5 条） */
#define A8XX_CP_ALWAYS_ON_COUNTER_HI    0x008E8u
#define A8XX_CP_SQE_STAT_ADDR_PIPE      0x008F0u       /* 超时转储 0–15 号 */
#define A8XX_CP_SQE_STAT_DATA_PIPE      0x008F1u
#define A8XX_CP_IB1_BASE                0x00900u       /* reg64，按管线（KGSL 名 CP_IB1_BASE_LO_PIPE）；看门狗读 BR */
#define A8XX_CP_IB1_BASE_HI             0x00901u
#define A8XX_CP_IB1_REM_SIZE            0x00902u
#define A8XX_CP_IB2_BASE                0x00904u       /* reg64，按管线 */
#define A8XX_CP_IB2_BASE_HI             0x00905u
#define A8XX_CP_IB2_REM_SIZE            0x00906u

/* CP_RB_CNTL [MESA AXXX_CP_RB_CNTL]：BUFSZ = log2(环字节/8)，BLKSZ = log2(块字节/8) */
#define A8XX_CP_RB_CNTL_BUFSZ(log2_qw)  ((uint32_t)(log2_qw) & 0x3Fu)
#define A8XX_CP_RB_CNTL_BLKSZ(log2_qw)  (((uint32_t)(log2_qw) & 0x3Fu) << 8)
#define A8XX_CP_RB_CNTL_NO_UPDATE       (1u << 27)     /* 不写 RPTR 影子；本驱动不用 */
#define A830_RING_BYTES                 0x00008000u    /* 32 KiB = 8192 dword */
#define A830_RING_DWORDS                (A830_RING_BYTES / 4u)
#define A830_RING_BLOCK_BYTES           32u
#define A830_CP_RB_CNTL_VALUE           0x0000020Cu    /* BUFSZ 12、BLKSZ 2（ARCH 4.9；KGSL GEN8_CP_RB_CNTL_DEFAULT） */
#define A830_CP_SQE_CNTL_START          0x00000001u

/* CP_APERTURE_CNTL_HOST [MESA a8xx_aperture_cntl]：PIPEID [15:12]、SLICEID [18:16]、USESLICEID bit23 */
#define A8XX_CP_APERTURE_CNTL_HOST_PIPE(p) (((uint32_t)(p) & 0xFu) << 12)
#define A8XX_PIPE_NONE                  0u             /* 写 0 即清 aperture */
#define A8XX_PIPE_BR                    1u
#define A8XX_PIPE_BV                    2u
#define A8XX_PIPE_LPAC                  3u             /* hw_init 跳过 */
#define A8XX_PIPE_AQE0                  4u
#define A8XX_PIPE_AQE1                  5u
#define A8XX_PIPE_DDE_BR                6u
#define A8XX_PIPE_DDE_BV                7u

/* CP_APRIV_CNTL_PIPE [MESA a6xx_cp_apriv_cntl] */
#define A8XX_CP_APRIV_ICACHE            (1u << 0)
#define A8XX_CP_APRIV_RBFETCH           (1u << 1)
#define A8XX_CP_APRIV_RBPRIVLEVEL       (1u << 2)
#define A8XX_CP_APRIV_RBRPWB            (1u << 3)
#define A8XX_CP_APRIV_SCRATCHWT         (1u << 4)
#define A8XX_CP_APRIV_CDREAD            (1u << 5)
#define A8XX_CP_APRIV_CDWRITE           (1u << 6)
#define A830_CP_APRIV_BR_VALUE          0x0000006Fu    /* BR：ICACHE|RBFETCH|RBPRIVLEVEL|RBRPWB|CDREAD|CDWRITE */
#define A830_CP_APRIV_VALUE             0x0000000Fu    /* BV、AQE0/1、DDE_BR/BV */

/* CP_PROTECT_CNTL_PIPE [MESA a8xx_cp_protect_cntl] 与保护表项编码 [LNX A6XX_PROTECT_*] */
#define A8XX_CP_PROTECT_CNTL_ACCESS_PROT_EN (1u << 0)
#define A8XX_CP_PROTECT_CNTL_ACCESS_FAULT_ON_VIOL_EN (1u << 1)
#define A8XX_CP_PROTECT_CNTL_LAST_SPAN_INF_RANGE (1u << 3)
#define A8XX_CP_PROTECT_CNTL_HALT_SQE_RANGE 0xFFFF0000u
#define A830_CP_PROTECT_CNTL_VALUE      0xFFFF000Bu
/* 表项：起始 dword [17:0]、长度（end-start）[30:18]、bit31 = 读写都禁止（0 = 允许读） */
#define A8XX_CP_PROTECT_REG(start, len, noaccess) \
    (((uint32_t)(start) & 0x3FFFFu) | (((uint32_t)(len) & 0x1FFFu) << 18) | ((noaccess) ? (1u << 31) : 0u))
#define A830_CP_PROTECT_LAST_VALUE      0x80027C02u    /* KGSL gen8_0_0 第 63 项，同时写 CP_PROTECT_PIPE[15] */

/* 中断掩码（ARCH 4.8 第 15、16 步）[MESA A8XX_CP_GLOBAL_INT_MASK 等] */
#define A8XX_CP_GLOBAL_INT_HWFAULT(p)   (1u << ((uint32_t)(p) - 1u))       /* p = A8XX_PIPE_BR..DDE_BV */
#define A8XX_CP_GLOBAL_INT_SWFAULT(p)   (1u << ((uint32_t)(p) + 15u))
#define A830_CP_INTERRUPT_STATUS_MASK_GLOBAL_VALUE 0x007F007Fu
#define A830_CP_INTERRUPT_STATUS_MASK_PIPE_VALUE   0x07E83F7Fu   /* CSF*WRAP、OPCODE/VSD/REGPROT/ILLEGAL/SMMU/VBIF、RTWROVF、LRZ* */
#define A830_CP_HW_FAULT_STATUS_MASK_PIPE_VALUE    0x0000077Fu   /* CSF*FAULT、SQEREADBURSTOVF、EVENTENGINEOVF、UCODEERROR */
#define A830_CP_SMMU_STREAM_ID_LPAC_VALUE 0x00000101u
#define A830_CP_PERFCTR_CP_SEL0_VALUE   0x00000001u    /* CP0 恒计周期 */

/* PM4 操作码与事件 [MESA adreno_pm4.xml，A7XX- 变体；A8XX 未改] */
#define A8XX_PM4_CP_NOP                 0x10u
#define A8XX_PM4_CP_WAIT_TIMESTAMP      0x14u
#define A8XX_PM4_CP_THREAD_CONTROL      0x17u
#define A8XX_PM4_CP_RESET_CONTEXT_STATE 0x1Fu
#define A8XX_PM4_CP_WAIT_FOR_IDLE       0x26u
#define A8XX_PM4_CP_WAIT_REG_MEM        0x3Cu
#define A8XX_PM4_CP_MEM_WRITE           0x3Du
#define A8XX_PM4_CP_INDIRECT_BUFFER     0x3Fu
#define A8XX_PM4_CP_EVENT_WRITE7        0x46u
#define A8XX_PM4_CP_ME_INIT             0x48u
#define A8XX_PM4_CP_SMMU_TABLE_UPDATE   0x53u          /* 按进程页表，M14 */
#define A8XX_PM4_CP_SET_MARKER          0x65u
#define A8XX_PM4_CP_SET_SECURE_MODE     0x66u
#define A8XX_PM4_CP_MEM_TO_MEM          0x73u
#define A8XX_EVENT_CCU_INVALIDATE_DEPTH 0x18u
#define A8XX_EVENT_CCU_INVALIDATE_COLOR 0x19u
#define A8XX_EVENT_LRZ_CACHE_FLUSH      0x26u          /* A5XX/A6XX 的 LRZ_FLUSH_INVALIDATE 同号 */
#define A8XX_EVENT_CACHE_CLEAN          0x31u          /* A6XX 的 0x31 是 CACHE_INVALIDATE */
#define A8XX_EVENT_CACHE_FLUSH7         0x32u
#define A8XX_EVENT_CACHE_INVALIDATE7    0x33u
#define A8XX_CP_EVENT_WRITE7_WRITE_SRC(v) (((uint32_t)(v) & 7u) << 20)
#define A8XX_CP_EVENT_WRITE7_WRITE_DST_ONCHIP (1u << 24)
#define A8XX_CP_EVENT_WRITE7_WRITE_ENABLED (1u << 27)
#define A8XX_CP_EVENT_WRITE7_IRQ        (1u << 31)
#define A8XX_CP_THREAD_BR               1u
#define A8XX_CP_THREAD_BV               2u
#define A8XX_CP_THREAD_BOTH             3u
#define A8XX_CP_THREAD_CONCURRENT_BIN_DISABLE (1u << 27)
#define A8XX_CP_THREAD_SYNC             (1u << 31)
#define A830_CP_SET_MARKER_IFPC_ENABLE  0x00000100u    /* 每次提交末尾（Linux a7xx_submit） */
#define A830_CP_SET_MARKER_IFPC_DISABLE 0x00000101u
#define A830_FENCE_EVENT                0x08000031u    /* CACHE_CLEAN|WRITE_ENABLED：BV 栅栏（ARCH 4.10） */
#define A830_FENCE_EVENT_IRQ            0x88000031u    /* 再加 IRQ：BR 栅栏，完成后 RBBM_INT_0 bit20 */

/* CP_INIT（ARCH 4.9）：环里一次写入 10 个 dword，完成判据 CP_RB_RPTR == 10 [LNX a8xx_cp_init][KGSL] */
#define A830_CP_THREAD_CONTROL_INIT     A8XX_CP_THREAD_CONCURRENT_BIN_DISABLE   /* 0x08000000 */
#define A830_CP_ME_INIT_DWORDS          7u
#define A830_CP_ME_INIT_MULTI_CONTEXT   (1u << 0)
#define A830_CP_ME_INIT_ERROR_DETECTION (1u << 1)
#define A830_CP_ME_INIT_DEFAULT_RESET   (1u << 3)
#define A830_CP_ME_INIT_NO_PERFCTR_SAVE (1u << 6)
#define A830_CP_ME_INIT_PWRUP_LIST      (1u << 8)
#define A830_CP_ME_INIT_FEATURES        0x0000014Bu
#define A830_CP_ME_INIT_HW_CONTEXTS     0x00000003u
#define A830_CP_ME_INIT_ERROR_DETECT    0x20000000u
#define A830_CP_ME_INIT_OPERATION_MODE  0x00000002u
#define A830_CP_ME_INIT_DYN_TRIPLETS    0x80000000u    /* 动态上电表是 {偏移, 值, 管线} 三元组 */
#define A830_CP_INIT_RING_DWORDS        10u            /* THREAD_CONTROL 2 + ME_INIT 8 */

/* ===================================================================================================================
 * 4. UCHE、GMEM、UBWC（ARCH 4.8 第 4–9 步、4.14.3–4.14.4）[MESA][LNX a8xx_set_ubwc_config][KGSL]
 * =================================================================================================================== */
#define A8XX_UCHE_WRITE_THRU_BASE       0x00E06u       /* reg64 */
#define A8XX_UCHE_WRITE_THRU_BASE_HI    0x00E07u
#define A8XX_UCHE_TRAP_BASE             0x00E08u       /* reg64 */
#define A8XX_UCHE_TRAP_BASE_HI          0x00E09u
#define A8XX_UCHE_CLIENT_PF             0x00E11u
#define A8XX_UCHE_CCHE_WRITE_THRU_BASE  0x00F04u       /* reg64 */
#define A8XX_UCHE_CCHE_WRITE_THRU_BASE_HI 0x00F05u
#define A8XX_UCHE_CCHE_TRAP_BASE        0x00F06u       /* reg64 */
#define A8XX_UCHE_CCHE_TRAP_BASE_HI     0x00F07u
#define A8XX_UCHE_CCHE_GC_GMEM_RANGE_MIN 0x00F08u      /* reg64 */
#define A8XX_UCHE_CCHE_GC_GMEM_RANGE_MIN_HI 0x00F09u
#define A8XX_SP_HLSQ_GC_GMEM_RANGE_MIN  0x0AE10u       /* reg64 */
#define A8XX_SP_HLSQ_GC_GMEM_RANGE_MIN_HI 0x0AE11u
#define A8XX_GRAS_NC_MODE_CNTL          0x08700u       /* BR、BV 各写 */
#define A8XX_RB_CCU_NC_MODE_CNTL        0x08E08u       /* BR */
#define A8XX_RB_GC_GMEM_PROTECT         0x08E09u       /* BR；退出安全模式后再写一次（ARCH 4.11 第 9 步） */
#define A8XX_RB_CONTEXT_SWITCH_GMEM_SAVE_RESTORE_ENABLE 0x08E50u   /* BR */
#define A8XX_RB_CMP_NC_MODE_CNTL        0x08F00u       /* BR */
#define A8XX_SP_NC_MODE_CNTL            0x0AE02u
#define A8XX_TPL1_NC_MODE_CNTL          0x0B604u
#define A8XX_TPL1_BICUBIC_WEIGHTS_TABLE(i) (0x0B606u + (uint32_t)(i))     /* 硬件 25 个，写前 20 个；值在 A830HwInit.h */
#define A8XX_TPL1_BICUBIC_WEIGHTS_TABLE_COUNT 25u
#define A830_TPL1_BICUBIC_WEIGHTS_WRITTEN 20u

#define A830_GMEM_BASE                  0x0000000004000000ull   /* uche_gmem_alignment 64 MiB；DeviceInfo.gmem_base */
#define A830_GMEM_BYTES                 0x00C00000u    /* 12 MiB */
#define A830_UCHE_TRAP_ADDR             0x0001FFFFFFFFF000ull   /* 超出 32 位输入，天然不可映射 */
#define A830_UCHE_CLIENT_PF_VALUE       0x00000081u    /* BIT(7) | 1 */
#define A830_RB_GC_GMEM_PROTECT_VALUE   0x0C000000u
#define A830_RB_CONTEXT_SWITCH_GMEM_SAVE_RESTORE_VALUE 0x00000001u

/* UBWC 5.0（DT qcom,ubwc-mode=5；ubwc_5_0_hbb16）：DeviceInfo 必须报同一组（ARCH 4.14.3） */
#define A830_UBWC_VERSION               5u
#define A830_HIGHEST_BANK_BIT           16u
#define A830_MIN_ACCESS_LENGTH          32u            /* 所以 min_acc_len_64b = 0 */
#define A830_UBWC_SWIZZLE               6u             /* 二级、三级 swizzle 都开（bit1|bit2） */
#define A830_UBWC_MACROTILE_MODE        1u
#define A830_UBWC_HBB                   (A830_HIGHEST_BANK_BIT - 13u)   /* 3 */
#define A830_UBWC_HBB_LO                (A830_UBWC_HBB & 3u)
#define A830_UBWC_HBB_HI                (A830_UBWC_HBB >> 2)
#define A830_UBWC_MODE_TAG              4u             /* qcom_ubwc_version_tag */
#define A830_UBWC_UAVFLAGPRD_INV        2u
#define A830_UBWC_AMSBC                 1u
#define A830_UBWC_RGB565_PREDICATOR     1u
#define A830_GRAS_NC_MODE_CNTL_VALUE    0x00000060u    /* hbb<<5 */
#define A830_RB_CCU_NC_MODE_CNTL_VALUE  0x00000006u    /* hbb_hi<<3 | hbb_lo<<1 */
#define A830_RB_CMP_NC_MODE_CNTL_VALUE  0x00020006u    /* mode<<15 | rgb565<<2 | amsbc<<1 */
#define A830_SP_NC_MODE_CNTL_VALUE      0x00000026u    /* uavflagprd_inv<<4 | hbb_lo<<1 */
#define A830_TPL1_NC_MODE_CNTL_VALUE    0x00000006u    /* hbb_lo<<1 */

/* ===================================================================================================================
 * 5. GBIF（CX 侧，GPU 空间）[MESA][KGSL gen8_0_0_gbif_cx_regs]
 * =================================================================================================================== */
#define A8XX_GBIF_CX_CONFIG             0x03C00u
#define A8XX_GBIF_SCACHE_CNTL0          0x03C01u
#define A8XX_GBIF_SCACHE_CNTL1          0x03C02u
#define A8XX_GBIF_QSB_SIDE(i)           (0x03C03u + (uint32_t)(i))        /* SIDE0..3 */
#define A8XX_GBIF_QSB_SIDE0             0x03C03u
#define A8XX_GBIF_QSB_SIDE3             0x03C06u
#define A8XX_GBIF_HALT                  0x03C45u
#define A8XX_GBIF_HALT_ACK              0x03C46u
#define A8XX_GBIF_HALT_CLIENT           (1u << 0)
#define A8XX_GBIF_HALT_ARB              (1u << 1)
#define A830_GBIF_HALT_BOOT_VALUE       (1u << 3)      /* GMU 启动前写 BIT(3)（KGSL gen8_gmu_register_config） */
#define A830_GBIF_CX_CONFIG_VALUE       0x20023000u
#define A830_GBIF_QSB_SIDE_VALUE        0x00071E20u
#define A830_GMU_MRC_GBIF_QOS_VALUE     0x00000033u
/* GBIF_SCACHE：GPU 用 LLCC 切片 SCID（M11）。CNTL1 = 5 个 6 位字段；CNTL0 = [15:10]、[21:16]、[27:22] 三个字段 | BIT(8)
 * [KGSL _llc_configure_gpu_scid] */
#define A8XX_GBIF_SCACHE_CNTL1_SCID(s) \
    ((((uint32_t)(s) & 0x3Fu) << 24) | (((uint32_t)(s) & 0x3Fu) << 18) | (((uint32_t)(s) & 0x3Fu) << 12) | \
     (((uint32_t)(s) & 0x3Fu) << 6) | ((uint32_t)(s) & 0x3Fu))
#define A8XX_GBIF_SCACHE_CNTL0_SCID(s) \
    ((((uint32_t)(s) & 0x3Fu) << 10) | (((uint32_t)(s) & 0x3Fu) << 16) | (((uint32_t)(s) & 0x3Fu) << 22) | (1u << 8))
#define A830_GBIF_SCACHE_CNTL1_SCID9    0x09249249u
#define A830_GBIF_SCACHE_CNTL0_SCID9    0x02492500u

/* ===================================================================================================================
 * 6. GMU（GPU 空间 dword，经 gmu 窗口：字节偏移 = 4×dword − 0x37000）[KGSL gen8_reg.h][MESA a6xx_gmu.xml A8XX][BIN]
 * =================================================================================================================== */
#define A8XX_GMU_CM3_ITCM_START         0x1B400u       /* 物理 0x3D6D000；GMU VA [0x0,0x4000) */
#define A8XX_GMU_CM3_DTCM_START         0x1C400u       /* 物理 0x3D71000；GMU VA [0x10004000,0x10008000) */
#define A8XX_GMU_TCM_DWORDS             0x01000u       /* ITCM、DTCM 各 16 KiB */
#define A8XX_GMU_DTCM_CORE_FW_VERSION   (A8XX_GMU_CM3_DTCM_START + 0xFF8u)   /* 0x1D3F8；本机 0x50010019 */
#define A8XX_GMU_DTCM_PWR_FW_VERSION    (A8XX_GMU_CM3_DTCM_START + 0xFFAu)   /* 本机 0x50000112 */
#define A8XX_GMU_DTCM_HFI_VERSION       (A8XX_GMU_CM3_DTCM_START + 0xFFCu)   /* 本机 0x20070001 = HFI 2.7.1 */
#define A8XX_GMUCX_ICACHE_CONFIG        0x1F400u
#define A8XX_GMUCX_DCACHE_CONFIG        0x1F401u
#define A8XX_GMUCX_SYS_BUS_CONFIG       0x1F40Fu
#define A8XX_GMUCX_MRC_GBIF_QOS_CTRL    0x1F50Bu
#define A8XX_GMUCX_PWR_COL_KEEPALIVE    0x1F7E4u
#define A8XX_GMUCX_PWR_COL_PREEMPTION_KEEPALIVE 0x1F7E5u
#define A8XX_GMUCX_GFX_PWR_CLK_STATUS   0x1F7E8u       /* GX 上电确认的门槛（ARCH 4.7.8） */
#define A8XX_GMUCX_RPMH_POWER_STATE     0x1F7E9u
#define A8XX_GMUCX_CX_FAL_INTF          0x1F7ECu
#define A8XX_GMUCX_CX_FALNEXT_INTF      0x1F7EDu
#define A8XX_GMUCX_CM3_SYSRESET         0x1F800u       /* 物理 0x3D7E000，gmu 窗口 +0x47000；1 = 复位 */
#define A8XX_GMUCX_CM3_BOOT_CONFIG      0x1F801u
#define A8XX_GMUCX_WDOG_CTRL            0x1F813u
#define A8XX_GMUCX_CM3_FW_INIT_RESULT   0x1F81Cu
#define A8XX_GMUCX_CM3_CFG              0x1F82Du
#define A8XX_GMUCX_AO_COUNTER_LO        0x1F840u       /* GetTimestamp：19.2 MHz，高-低-高读（ARCH 1.3 第 5 条） */
#define A8XX_GMUCX_AO_COUNTER_HI        0x1F841u
#define A8XX_GMUCX_HFI_CTRL_STATUS      0x1F980u
#define A8XX_GMUCX_HFI_QTBL_INFO        0x1F984u
#define A8XX_GMUCX_HFI_QTBL_ADDR        0x1F985u
#define A8XX_GMUCX_HFI_CTRL_INIT        0x1F986u
#define A8XX_GMUCX_GMU2HOST_INTR_SET    0x1F990u
#define A8XX_GMUCX_GMU2HOST_INTR_CLR    0x1F991u       /* 写 1 清 */
#define A8XX_GMUCX_GMU2HOST_INTR_INFO   0x1F992u       /* 原始状态，不受 MASK 影响 */
#define A8XX_GMUCX_GMU2HOST_INTR_MASK   0x1F993u       /* 1 = 屏蔽 */
#define A8XX_GMUCX_HOST2GMU_INTR_SET    0x1F994u       /* 只写：bit0 HFI 门铃，bit28..31 OOB */
#define A8XX_GMUCX_HOST2GMU_INTR_CLR    0x1F995u
#define A8XX_GMUCX_HOST2GMU_INTR_RAW_INFO 0x1F996u
#define A8XX_GMUCX_GENERAL_8            0x1F9C8u       /* 日志：GMU VA[31:12] | (字节/4K − 1) */
#define A8XX_GMUCX_GENERAL_9            0x1F9C9u       /* 日志写指针保留值，冷启动 0 */
#define A8XX_GMUCX_GENERAL_10           0x1F9CAu       /* GMU chip id */
#define A8XX_GMUCX_GENERAL_11           0x1F9CBu       /* VRB 地址（RB 模式不用） */
#define A8XX_GMUCX_POWER_COUNTER_ENABLE 0x1FC10u       /* A7XX 的 0x1F840 在 A8XX 上是 AO 计数器，不能照搬 */
#define A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_0 0x1FC40u
#define A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_1 0x1FC41u
#define A8XX_GMUCX_POWER_COUNTER_XOCLK_L_0 0x1FCA0u    /* DCVS 忙计数：19.2 MHz tick，先 H 再 L 再 H */
#define A8XX_GMUCX_POWER_COUNTER_XOCLK_H_0 0x1FCA1u
#define A8XX_GMUAO_AO_INTERRUPT_EN      0x23B03u
#define A8XX_GMUAO_AO_HOST_INTERRUPT_CLR 0x23B04u
#define A8XX_GMUAO_AO_HOST_INTERRUPT_STATUS 0x23B05u
#define A8XX_GMUAO_AO_HOST_INTERRUPT_MASK 0x23B06u
#define A8XX_GMUAO_RSCC_CONTROL_REQ     0x23B07u
#define A8XX_GMUAO_RSCC_CONTROL_ACK     0x23B08u
#define A8XX_GMUAO_CGC_MODE_CNTL        0x23B09u
#define A8XX_GMUAO_CGC_DELAY_CNTL       0x23B0Au
#define A8XX_GMUAO_CGC_HYST_CNTL        0x23B0Bu
#define A8XX_GMUAO_GPU_CX_BUSY_STATUS   0x23B0Cu       /* 只记录：bit30（KGSL gen8）与 bit23（Linux）【分歧】 */
#define A8XX_GMUAO_GPU_CX_BUSY_STATUS2  0x23B0Du
#define A8XX_GMUAO_GPU_CX_BUSY_MASK     0x23B0Eu
#define A8XX_GMUAO_AHB_FENCE_CTRL       0x23B10u
#define A8XX_GMUAO_AHB_FENCE_RANGE_0    0x23B11u
#define A8XX_GMUAO_AHB_FENCE_STATUS     0x23B13u       /* WPTR 围栏写检查：gmu 窗口 +0x57C4C */
#define A8XX_GMUAO_AHB_FENCE_STATUS_CLR 0x23B14u
#define A8XX_GMUAO_RBBM_INT_UNMASKED_STATUS_SHADOW 0x23B15u   /* 诊断看它，不看屏蔽后的 RBBM_INT_0_STATUS */

/* 位与取值 */
#define A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_GDSC_OFF (1u << 0)
#define A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_CLK_OFF  (1u << 1)
#define A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_OFF      0x00000003u   /* [1:0]==0 才算 GX 开 */
#define A830_GMU_RPMH_POWER_STATE_ACTIVE 0x0u
#define A830_GMU_RPMH_POWER_STATE_IFPC  0x3u
#define A830_GMU_RPMH_POWER_STATE_SLUMBER 0xFu          /* B6 先写 0xF */
#define A830_GMU_CX_FAL_VETO            0x1u            /* CX_FAL_INTF、CX_FALNEXT_INTF 写 1 */
#define A830_GMU_CM3_SYSRESET_ASSERT    0x1u
#define A830_GMU_CM3_SYSRESET_RELEASE   0x0u
#define A830_GMU_CM3_BOOT_CONFIG_VALUE  0x00000002u
#define A830_GMU_CM3_CFG_VALUE          0x00004052u
#define A830_GMU_CM3_CFG_NMI            (1u << 9)       /* 必须为 0 */
#define A830_GMU_FW_INIT_MASK           0x000001FFu     /* core 版本 > 0x20010004 的判据 */
#define A830_GMU_FW_INIT_READY          0x00000100u
#define A830_GMU_FW_INIT_NMI_MASK       0x00000E00u     /* 非 0 = GMU 复位/NMI 中，立即失败 */
#define A830_GMU_HFI_CTRL_STATUS_READY  (1u << 0)
#define A830_GMU_HFI_QTBL_INFO_VALUE    0x00000001u
#define A830_GMU_HFI_CTRL_INIT_VALUE    0x00000001u
#define A830_GMU_CACHE_CONFIG_VALUE     0x00000001u     /* ICACHE、DCACHE、SYS_BUS_CONFIG 都写 1 */
#define A830_GMU_CHIPID                 0x08000100u     /* GENERAL_10：ADRENO_GMU_REV(8.0.1) [KGSL] = gmu_chipid [LNX] = [BIN] */
#define A830_GMU_LOG_CFG(va, bytes)     (((uint32_t)(va) & 0xFFFFF000u) | (((uint32_t)(bytes) / 0x1000u - 1u) & 0xFFu))
#define A830_GMU_PWRCNT_XOCLK0_GPU_BUSY 0x00000020u     /* SELECT_XOCLK_0 [7:0] |= 0x20 */
#define A830_GMU_PWRCNT_XOCLK1_IFPC     0x00000004u     /* SELECT_XOCLK_1 [7:0] = 0x04 */
#define A830_GMU_PWRCNT_SELECT_MASK     0x000000FFu
#define A830_GMU_POWER_COUNTER_ENABLE_VALUE 0x00000001u
#define A830_GMU_CX_BUSY_MASK_VALUE     0xFF000000u
#define A830_GMU_CX_BUSY_KGSL           (1u << 30)      /* CXGXCPUBUSYIGNAHB [KGSL gen8] */
#define A830_GMU_CX_BUSY_LINUX          (1u << 23)      /* GPUBUSYIGNAHB [LNX] */
#define A830_GMU_CGC_MODE_VALUE         0x00020000u     /* KGSL gen8_ao_hwcg_regs */
#define A830_GMU_CGC_DELAY_VALUE        0x00010111u
#define A830_GMU_CGC_HYST_VALUE         0x00005555u
#define A830_GMU_RSCC_CONTROL_SLEEP     (1u << 0)
#define A830_GMU_RSCC_CONTROL_WAKE      (1u << 1)       /* ACK 也看 bit1 */

/* GMU2HOST_INTR_*（HFI 中断 336）[KGSL adreno_hfi.h][LNX] */
#define A830_GMU2HOST_MSGQ              (1u << 0)       /* HFI 消息到达；默认不开中断，HFI 等待用睡眠轮询 */
#define A830_GMU2HOST_SIDEMSGQ          (1u << 1)
#define A830_GMU2HOST_DBGQ              (1u << 2)
#define A830_GMU2HOST_CM3_FAULT         (1u << 15)      /* KGSL：致命 */
#define A830_GMU2HOST_CM3_FAULT_LINUX   (1u << 23)      /* Linux 定义：只记录（ARCH 1.3 第 13 条） */
#define A830_GMU2HOST_OOB_MASK          0xFFFF0000u     /* bit16..31 是 OOB 应答区 */
#define A830_GMU2HOST_MASK_RUN          0xFF7F7FF9u     /* 开放 bit1、bit2、bit15、bit23 */
#define A830_GMU2HOST_IRQ_CLEAR         0x00808006u     /* 336 上半部无条件写 CLR（ARCH 4.12.3） */
#define A830_HOST2GMU_HFI_DOORBELL      (1u << 0)

/* AO_HOST_INTERRUPT_*（GMU 中断 337）[KGSL kgsl_gmu_core.h] */
#define A830_GMU_AO_WDOG_BITE           (1u << 0)       /* 致命 */
#define A830_GMU_AO_RSCC_COMP           (1u << 1)
#define A830_GMU_AO_FENCE_ERR           (1u << 3)       /* 只记录 */
#define A830_GMU_AO_DBD_WAKEUP          (1u << 4)
#define A830_GMU_AO_HOST_AHB_BUS_ERR    (1u << 5)       /* 只记录 */
#define A830_GMU_AO_MASK_RUN            0xFFFFFFD6u     /* 开放 bit0、bit3、bit5 */

/* AHB 围栏（ARCH 1.3 第 12 条：默认 KGSL 下界 0x8A0，IFPC 关时不生效） */
#define A830_AHB_FENCE_RANGE(lo)        ((1u << 31) | (0x32u << 18) | ((uint32_t)(lo) & 0x3FFFFu))
#define A830_AHB_FENCE_RANGE_KGSL       0x80C808A0u
#define A830_AHB_FENCE_RANGE_LINUX      0x80C808C0u     /* Linux a8xx = [BIN] */
#define A830_AHB_FENCE_CTRL_ALLOW       0x0u
#define A830_AHB_FENCE_STATUS_WRITEDROPPED0 (1u << 0)
#define A830_AHB_FENCE_STATUS_WRITEDROPPED1 (1u << 1)
#define A830_AHB_FENCE_STATUS_CLR_VALUE 0x00000007u

/* OOB（gen8 非 legacy 位：set = BIT(30 − 2·req)，ack = BIT(31 − req)，clear = BIT(31 − 2·req)）[KGSL][LNX][BIN]
 * req 0 = GPU，1 = perfcounter；gen8 不支持 boot_slumber、dcvs（req ≥ 6）。set/clear 写 HOST2GMU_INTR_SET，
 * ack 在 GMU2HOST_INTR_INFO，处理完写 GMU2HOST_INTR_CLR 清除。 */
#define A830_OOB_REQ_GPU                0u
#define A830_OOB_REQ_PERFCNTR           1u
#define A830_OOB_SET(req)               (1u << (30u - 2u * (uint32_t)(req)))
#define A830_OOB_ACK(req)               (1u << (31u - (uint32_t)(req)))
#define A830_OOB_CLEAR(req)             (1u << (31u - 2u * (uint32_t)(req)))
#define A830_OOB_GPU_SET                (1u << 30)
#define A830_OOB_GPU_ACK                (1u << 31)
#define A830_OOB_GPU_CLEAR              (1u << 31)
#define A830_OOB_PERFCNTR_SET           (1u << 28)
#define A830_OOB_PERFCNTR_ACK           (1u << 30)
#define A830_OOB_PERFCNTR_CLEAR         (1u << 29)

/* ===================================================================================================================
 * 7. GPU RSCC（相对 0x03D50000 的 dword）[KGSL gen8_reg.h]
 *    主机不编程 RSCC 序列器与 PDC（ARCH 4.7）；只在强制关断、slumber、RSCC 唤醒时读这些状态。
 * =================================================================================================================== */
#define A8XX_RSCC_RSC_STATUS0_DRV0      0x00004u       /* 物理 0x3D50010 */
#define A8XX_RSCC_SEQ_BUSY_DRV0         0x00101u       /* 物理 0x3D50404 */
#define A8XX_RSCC_TCS0_DRV0_STATUS      0x0034Au       /* 物理 0x3D50D28 */
#define A8XX_RSCC_TCS_STRIDE            0x000A8u
#define A8XX_RSCC_TCS_COUNT             10u
#define A8XX_RSCC_TCS_DRV0_STATUS(n)    (A8XX_RSCC_TCS0_DRV0_STATUS + A8XX_RSCC_TCS_STRIDE * (uint32_t)(n))
#define A8XX_RSCC_TCS_IDLE              (1u << 0)
/* Mesa 表（docs/inputs/regs/a8xx_gmu_regs.txt）写的是 0x346 起，那是 A6XX/A7XX 第一版的位置；A740 族与 A8XX 要再加
 * 4（Linux a6xx_gmu_rpmh_off 的 seqmem_off），等于 KGSL gen8 的 0x34A。 */
#define A8XX_RSCC_MESA_TCS_DELTA        4u
#define A830_RSCC_SLEEP_DONE            (1u << 16)      /* RSC_STATUS0_DRV0：A830 用 bit16，A840/A850 族用 bit30 [LNX] */

/* ===================================================================================================================
 * 8. CX_MISC（KGSL 的 GPU 空间 dword；经 cx_misc 窗口：字节偏移 = 4×dword − 0x9E000）[KGSL][MESA A6XX_CX_MISC]
 * =================================================================================================================== */
#define A8XX_CX_MISC_CX_AHB_AON_CNTL    0x27810u       /* 物理 0x3D9E040；..0x27814 依次 AON/GMU/CP/VBIF_SMMU/HOST（M13） */
#define A8XX_CX_MISC_CX_AHB_GMU_CNTL    0x27811u
#define A8XX_CX_MISC_CX_AHB_CP_CNTL     0x27812u
#define A8XX_CX_MISC_CX_AHB_VBIF_SMMU_CNTL 0x27813u
#define A8XX_CX_MISC_CX_AHB_HOST_CNTL   0x27814u
#define A8XX_CX_MISC_INT_CLEAR_CMD      0x27831u       /* 可选：写全 1 */
#define A8XX_CX_MISC_INT_0_MASK         0x27833u       /* 可选：只开 bit31 GPU_CC 限频事件（INTID 112） */
#define A8XX_CX_MISC_INT_0_STATUS       0x27834u
#define A8XX_CX_MISC_TCM_RET_CNTL       0x27839u       /* 只读（A830 由 AOP 管），不写 */
#define A8XX_CX_MISC_AO_COUNTER_LO      0x27880u       /* S4 第一步用 CNTVCT 播种，每次开机一次（ARCH 4.4.2） */
#define A8XX_CX_MISC_AO_COUNTER_HI      0x27881u
#define A8XX_CX_MISC_GFX_PWR_CLK_STATUS 0x27883u       /* 只记录：bit3 GX_GDSC_POWER_OFF，bit4 GX_CLK_OFF；不作门槛 */
#define A8XX_CX_MISC_SW_FUSE_VALUE      0x27C00u       /* 只记录：SCM 之后读 */
#define A8XX_CX_MISC_SW_FUSE_FREQ_LIMIT_STATUS 0x27C05u /* 只记录：[8:0] FINALFREQLIMIT，bit24 SOFTSKUDISABLED */
#define A8XX_CX_MISC_INT_GPU_CC_IRQ     (1u << 31)
#define A8XX_CX_MISC_SW_FUSE_FASTBLEND  (1u << 0)
#define A8XX_CX_MISC_SW_FUSE_LPAC       (1u << 1)
#define A8XX_CX_MISC_SW_FUSE_RAYTRACING (1u << 2)
#define A8XX_CX_MISC_GFX_PWR_CLK_STATUS_GX_GDSC_OFF (1u << 3)
#define A8XX_CX_MISC_GFX_PWR_CLK_STATUS_GX_CLK_OFF  (1u << 4)
#define A8XX_CX_MISC_FREQ_LIMIT_MASK    0x000001FFu
#define A8XX_CX_MISC_SOFT_SKU_DISABLED  (1u << 24)
/* CX_AHB_*_CNTL = ADRENO_AHB_CNTL_DEFAULT（bit8/9/11/12）| 超时 log2(周期) [4:0]。ARCH 4.4.2 写 0x1B12（超时 2^18 周期）；
 * KGSL 对 gen8_0_1（hub 200 MHz、NOC 超时 3410 µs）按公式算出 19，即 0x1B13。两者都短于 NOC 超时、长于 1 ms 下限，
 * 这里按 ARCH 取 0x1B12，M13 实现时再定（见报告的未决问题）。 */
#define A8XX_CX_MISC_CX_AHB_CNTL_DEFAULT 0x00001B00u
#define A8XX_CX_MISC_CX_AHB_CNTL_TIMEOUT(log2_cycles) ((uint32_t)(log2_cycles) & 0x1Fu)
#define A830_CX_AHB_CNTL_VALUE          0x00001B12u

/* ===================================================================================================================
 * 9. 时钟与电源：GCC（相对 0x00100000）、GPUCC（相对 0x03D90000）、GX clkctl [CLK][HW]
 *    上电序列在 platform/sm8750/Sm8750GpuPower.c（其内部常量与此一致）；这里供断电、强制关断与主机测试引用。
 * =================================================================================================================== */
#define SM8750_GCC_GPLL0_MODE           0x00000u       /* bit31 LOCK_DET；本机 L[15:0]=0x1F、ALPHA[15:0]=0x4000 = 600 MHz */
#define SM8750_GCC_GPLL0_L_VAL          0x00010u
#define SM8750_GCC_GPLL0_ALPHA_VAL      0x00014u
#define SM8750_GCC_APCS_CLOCK_BRANCH_ENA_VOTE 0x52000u /* bit15 gcc_gpu_gpll0_clk_src，bit16 gcc_gpu_gpll0_div_clk_src */
#define SM8750_GCC_APCS_GPLL_ENA_VOTE   0x52020u       /* bit0 GPLL0 投票（系统持有，不碰） */
#define SM8750_GCC_GPU_CFG_AHB_CBCR     0x71004u       /* 关键常开，只置位；带 hwcg，CLK_OFF 不可作判据 */
#define SM8750_GCC_GPU_GEMNOC_GFX_CBCR  0x71010u       /* HALT_VOTED + hwcg；本机读到 0x80000003，因 HW_CTL 放行 [HW] */
#define SM8750_GCC_DDRSS_GPU_AXI_CBCR   0x71150u       /* HALT_SKIP，只置位 */
#define SM8750_GCC_GPLL0_VOTE_GPU       ((1u << 15) | (1u << 16))
#define SM8750_GPUCC_PLL0_MODE          0x0000u        /* bit0 OUTCTRL，bit2 RESET_N，bit31 LOCK_DET */
#define SM8750_GPUCC_PLL0_OPMODE        0x0004u        /* 0 STANDBY，1 RUN */
#define SM8750_GPUCC_PLL0_L_VAL         0x0010u
#define SM8750_GPUCC_PLL0_ALPHA_VAL     0x0014u
#define SM8750_GPUCC_PLL0_USER_CTL      0x0018u        /* 使能后 |= 0x7 */
#define SM8750_GPUCC_PLL0_USER_CTL_U    0x001Cu
#define SM8750_GPUCC_PLL0_CONFIG_CTL    0x0020u
#define SM8750_GPUCC_PLL0_CONFIG_CTL_U  0x0024u
#define SM8750_GPUCC_PLL0_CONFIG_CTL_U1 0x0028u
#define SM8750_GPUCC_HLOS1_VOTE_SMMU_CBCR 0x7000u      /* HALT_VOTED */
#define SM8750_GPUCC_XO_BCR             0x9000u
#define SM8750_GPUCC_RSCC_XO_AON_CBCR   0x9004u        /* 关键：只置位，不回读 */
#define SM8750_GPUCC_CXO_AON_CBCR       0x9008u        /* 关键：只置位，置位后读到 0x80000000 [HW] */
#define SM8750_GPUCC_DEMET_CBCR         0x9010u        /* HALT_VOTED；Linux/KGSL 不开，首版沿用实测（ARCH 1.3 第 14 条） */
#define SM8750_GPUCC_GX_BCR             0x905Cu
#define SM8750_GPUCC_GX_AHB_FF_CBCR     0x9064u        /* 关键：只置位 */
#define SM8750_GPUCC_CX_BCR             0x907Cu        /* bit0=1 表示处于复位 */
#define SM8750_GPUCC_CX_GDSCR           0x9080u
#define SM8750_GPUCC_CX_CFG_GDSCR       0x9084u        /* bit16 POWER_UP_COMPLETE，bit15 POWER_DOWN_COMPLETE */
#define SM8750_GPUCC_CX_GDS_HW_CTRL     0x9094u        /* bit31 PWR_ON：上电轮询只看这里 [HW] */
#define SM8750_GPUCC_AHB_CBCR           0x90BCu        /* HALT_DELAY：置位后延时 10 µs，不轮询 */
#define SM8750_GPUCC_SLEEP_CBCR         0x90CCu        /* 关键：只置位 */
#define SM8750_GPUCC_CX_GMU_CBCR        0x90D4u
#define SM8750_GPUCC_CXO_CBCR           0x90E4u
#define SM8750_GPUCC_HUB_CX_INT_CBCR    0x90E8u
#define SM8750_GPUCC_GMU_BCR            0x9314u
#define SM8750_GPUCC_GMU_CMD_RCGR       0x9318u        /* CFG = +4；500 MHz：CFG=0x201（源 2 = PLL0_OUT_EVEN，/1） */
#define SM8750_GPUCC_CB_BCR             0x93A0u
#define SM8750_GPUCC_CB_CBCR            0x93A4u        /* 关键：只置位 */
#define SM8750_GPUCC_RSCC_HUB_AON_CBCR  0x93A8u        /* 关键：只置位 */
#define SM8750_GPUCC_FAST_HUB_BCR       0x93E4u
#define SM8750_GPUCC_HUB_AON_CBCR       0x93E8u        /* HALT_VOTED（可选，同 demet） */
#define SM8750_GPUCC_HUB_CMD_RCGR       0x93ECu        /* CFG = +4；200 MHz：CFG=0x505（源 5 = GPLL0，/3） */
#define SM8750_RCG_CFG_OFFSET           0x0004u        /* CFG_RCGR = CMD_RCGR + 4 */
#define SM8750_GPUCC_PLL0_L_VALUE       0x00440034u    /* L=0x34、CAL_L=0x44：VCO 1000 MHz，EVEN 500 MHz */
#define SM8750_GPUCC_PLL0_ALPHA_VALUE   0x00001555u
#define SM8750_GPUCC_PLL0_USER_CTL_VALUE 0x00000400u   /* EVEN 后分频 /2 */
#define SM8750_GPUCC_PLL0_USER_CTL_U_VALUE 0x00000002u
#define SM8750_GPUCC_PLL0_CONFIG_CTL_VALUE 0x19660387u
#define SM8750_GPUCC_PLL0_CONFIG_CTL_U_VALUE 0x098060A0u
#define SM8750_GPUCC_PLL0_CONFIG_CTL_U1_VALUE 0xB416CB20u
#define SM8750_GPUCC_PLL0_OUTPUTS       0x00000007u    /* USER_CTL |= 0x7 */
#define SM8750_GPUCC_GMU_RCG_CFG_500MHZ 0x00000201u
#define SM8750_GPUCC_HUB_RCG_CFG_200MHZ 0x00000505u
#define SM8750_CBCR_ENABLE              (1u << 0)
#define SM8750_CBCR_HW_CTL              (1u << 1)      /* hwcg 开：跳过 halt 检查 */
#define SM8750_CBCR_NOC_FSM_STATUS(v)   (((uint32_t)(v) >> 28) & 7u)   /* == SM8750_CBCR_NOC_FSM_ON 视为已开 */
#define SM8750_CBCR_NOC_FSM_ON          2u
#define SM8750_CBCR_CLK_OFF             (1u << 31)
#define SM8750_RCG_CMD_UPDATE           (1u << 0)
#define SM8750_RCG_CMD_ROOT_EN          (1u << 1)
#define SM8750_RCG_CMD_ROOT_OFF         (1u << 31)
#define SM8750_RCG_CFG_MASK             0x0010371Fu    /* SRC_DIV[4:0] | SRC_SEL[10:8] | MODE[13:12] | HW_CLK_CTRL[20] */
#define SM8750_GDSC_SW_COLLAPSE         (1u << 0)
#define SM8750_GDSC_HW_CONTROL          (1u << 1)
#define SM8750_GDSC_SW_OVERRIDE         (1u << 2)
#define SM8750_GDSC_RETAIN_FF_ENABLE    (1u << 11)
#define SM8750_GDSC_WAIT_FIELDS_MASK    0x00FFF000u
#define SM8750_GDSC_CX_WAIT_VALUES      0x00228000u    /* EN_REST=2、EN_FEW=2、CLK_DIS=8（gpu_cc_cx_gdsc）[CLK][HW] */
#define SM8750_GDSC_CX_WRITE_MASK       0x00FFF007u    /* 写 CX GDSCR 时的掩码（ARCH 4.2.1 第 4 步） */
#define SM8750_GDSC_PWR_ON              (1u << 31)
#define SM8750_GDSC_CFG_POWER_UP_COMPLETE (1u << 16)
#define SM8750_GDSC_CFG_POWER_DOWN_COMPLETE (1u << 15)   /* GX 强制关断时轮询 CFG_GDSCR 的这一位（ARCH 4.7.9 第 6 步） */
#define SM8750_PLL_MODE_OUTCTRL         (1u << 0)
#define SM8750_PLL_MODE_RESET_N         (1u << 2)
#define SM8750_PLL_MODE_LOCK_DET        (1u << 31)
#define SM8750_PLL_OPMODE_RUN           1u

/* ===================================================================================================================
 * 10. GPU SMMU（ARM MMU-500，0x03DA0000，块内字节偏移）[LNX arm-smmu.h][SOC][ARCH 4.5]
 *     全局空间由 Gunyah 仿真：写可能被忽略、回读只记录；SMR/S2CR 路由与 CB 的 SCTLR.M 才是功能门槛。
 * =================================================================================================================== */
#define A830_SMMU_PAGE_BYTES            0x1000u
#define A830_SMMU_GR0_SCR0              0x000u
#define A830_SMMU_GR0_SACR              0x010u
#define A830_SMMU_GR0_IDR0              0x020u
#define A830_SMMU_GR0_IDR1              0x024u
#define A830_SMMU_GR0_IDR2              0x028u
#define A830_SMMU_GR0_SGFAR             0x040u         /* 64 位：低 +0x40，高 +0x44 */
#define A830_SMMU_GR0_SGFAR_HI          0x044u
#define A830_SMMU_GR0_SGFSR             0x048u         /* 只记录：读到的值写回清除，复读也只记录 */
#define A830_SMMU_GR0_SGFSRRESTORE      0x04Cu
#define A830_SMMU_GR0_SGFSYNR0          0x050u
#define A830_SMMU_GR0_SGFSYNR1          0x054u
#define A830_SMMU_GR0_SGFSYNR2          0x058u
#define A830_SMMU_GR0_STLBGSYNC         0x070u
#define A830_SMMU_GR0_STLBGSTATUS       0x074u
#define A830_SMMU_GR0_SMR(n)            (0x800u + 4u * (uint32_t)(n))       /* 物理 0x3DA0800 + 4n */
#define A830_SMMU_GR0_S2CR(n)           (0xC00u + 4u * (uint32_t)(n))       /* 物理 0x3DA0C00 + 4n */
#define A830_SMMU_GR1                   0x1000u                              /* 物理 0x3DA1000 */
#define A830_SMMU_GR1_CBAR(n)           (A830_SMMU_GR1 + 4u * (uint32_t)(n))
#define A830_SMMU_GR1_CBFRSYNRA(n)      (A830_SMMU_GR1 + 0x400u + 4u * (uint32_t)(n))   /* 低 16 位 = 故障 SID */
#define A830_SMMU_GR1_CBA2R(n)          (A830_SMMU_GR1 + 0x800u + 4u * (uint32_t)(n))
/* 上下文 bank：CBn = (全局页数 + n) × 4 KiB，全局页数 = 2 << IDR1[30:28]；SM8750 为 32 页，CB0 0x3DC0000、CB2 0x3DC2000 */
#define A830_SMMU_GLOBAL_PAGES(idr1)    (2u << (((uint32_t)(idr1) >> 28) & 7u))
#define A830_SMMU_CB_OFF(global_pages, n) (((uint32_t)(global_pages) + (uint32_t)(n)) * A830_SMMU_PAGE_BYTES)
#define A830_SMMU_CB_SCTLR              0x000u
#define A830_SMMU_CB_ACTLR              0x004u
#define A830_SMMU_CB_RESUME             0x008u
#define A830_SMMU_CB_TCR2               0x010u
#define A830_SMMU_CB_TTBR0              0x020u         /* 64 位；SCTLR.M=0 时可拆两次 32 位写 */
#define A830_SMMU_CB_TTBR0_HI           0x024u
#define A830_SMMU_CB_TTBR1              0x028u
#define A830_SMMU_CB_TTBR1_HI           0x02Cu
#define A830_SMMU_CB_TCR                0x030u         /* 先于 TTBR 写 */
#define A830_SMMU_CB_CONTEXTIDR         0x034u
#define A830_SMMU_CB_MAIR0              0x038u
#define A830_SMMU_CB_MAIR1              0x03Cu
#define A830_SMMU_CB_PAR                0x050u
#define A830_SMMU_CB_FSR                0x058u         /* 只记录（复位时写 1 清）；中断处理按 FAULT 掩码判断 */
#define A830_SMMU_CB_FSRRESTORE         0x05Cu
#define A830_SMMU_CB_FAR                0x060u         /* 64 位 */
#define A830_SMMU_CB_FAR_HI             0x064u
#define A830_SMMU_CB_FSYNR0             0x068u
#define A830_SMMU_CB_FSYNR1             0x06Cu
#define A830_SMMU_CB_TLBIVA             0x600u         /* 64 位：必须单条 64 位存储（写即失效） */
#define A830_SMMU_CB_TLBIVAA            0x608u         /* 64 位：同上 */
#define A830_SMMU_CB_TLBIASID           0x610u         /* 32 位 */
#define A830_SMMU_CB_TLBIALL            0x618u         /* 32 位 */
#define A830_SMMU_CB_TLBIVAL            0x620u         /* 64 位：必须单条 64 位存储 */
#define A830_SMMU_CB_TLBIVAAL           0x628u         /* 64 位：同上 */
#define A830_SMMU_CB_TLBSYNC            0x7F0u
#define A830_SMMU_CB_TLBSTATUS          0x7F4u

/* sCR0 / sACR / IDR [LNX][SOC 实测值] */
#define A830_SMMU_SCR0_CLIENTPD         (1u << 0)      /* = 1 时拒绝启动（所有流旁路） */
#define A830_SMMU_SCR0_GFRE             (1u << 1)
#define A830_SMMU_SCR0_GFIE             (1u << 2)
#define A830_SMMU_SCR0_USFCFG           (1u << 10)     /* = 0 时记录警告 */
#define A830_SMMU_SACR_CACHE_LOCK       (1u << 26)     /* MMU-500：= 1 时写回清零后的值，回读只记录 */
#define A830_SMMU_IDR0_S1TS             (1u << 30)
#define A830_SMMU_IDR0_SMS              (1u << 27)
#define A830_SMMU_IDR0_CTTW             (1u << 14)
#define A830_SMMU_IDR0_NUMSMRG(v)       ((uint32_t)(v) & 0xFFu)
#define A830_SMMU_IDR1_PAGESIZE_64K     (1u << 31)     /* 必须为 0（4K 页） */
#define A830_SMMU_IDR1_NUMPAGENDXB(v)   (((uint32_t)(v) >> 28) & 7u)
#define A830_SMMU_IDR1_NUMS2CB(v)       (((uint32_t)(v) >> 16) & 0xFFu)
#define A830_SMMU_IDR1_NUMCB(v)         ((uint32_t)(v) & 0xFFu)
#define A830_SMMU_IDR2_PTFS_4K          (1u << 12)
#define A830_SMMU_IDR2_OAS(v)           (((uint32_t)(v) >> 4) & 0xFu)
#define A830_SMMU_IDR2_IAS(v)           ((uint32_t)(v) & 0xFu)            /* 第二级输入（IPA）位数，不约束第一级上下文 */
#define A830_SMMU_IDR2_UBS(v)           (((uint32_t)(v) >> 8) & 0xFu)     /* 上游总线位数 = 第一级上下文输入上限（套件按它检查） */
#define A830_SMMU_OAS_BITS(enc)         ((enc) == 0u ? 32u : (enc) == 1u ? 36u : (enc) == 2u ? 40u : \
                                         (enc) == 3u ? 42u : (enc) == 4u ? 44u : 48u)
#define A830_SMMU_OUTPUT_BITS_MAX       40u            /* NativeAdrenoGpuContext 的上限；SM8750 实际 36 */
#define A830_SMMU_SCR0_SM8750           0x002E0406u    /* [SOC] 开机值 */
#define A830_SMMU_IDR0_SM8750           0x4C017E18u    /* [SOC] S1TS、SMS、CTTW，NUMSMRG 24，无硬件 ATOS */
#define A830_SMMU_IDR1_SM8750           0x40000015u    /* [SOC] 4K 页，NUMPAGENDXB 4，NUMCB 21，NUMS2CB 0 */
#define A830_SMMU_IDR2_SM8750           0x00005511u    /* [SOC] IAS = OAS = 36 位，UBS = 48 位 */
#define A830_SMMU_SGFSR_USF             (1u << 1)      /* 未识别流（例如漏了 SID1）；结合 CP 是否挂住判断 */

/* SMR / S2CR（15 位流 ID）[LNX][ARCH 4.5.3–4.5.5] */
#define A830_SMMU_SMR_VALID             (1u << 31)
#define A830_SMMU_SMR_ID_MASK           0x00007FFFu
#define A830_SMMU_SMR(sid, mask)        (A830_SMMU_SMR_VALID | (((uint32_t)(mask) & 0x7FFFu) << 16) | ((uint32_t)(sid) & 0x7FFFu))
#define A830_SMMU_SMR_MASK_OF(smr)      (((uint32_t)(smr) >> 16) & 0x7FFFu)
#define A830_SMMU_SMR_COVERS(smr, sid)  ((((uint32_t)(smr) & A830_SMMU_SMR_VALID) != 0u) && \
    (((((uint32_t)(smr) ^ (uint32_t)(sid)) & 0x7FFFu) & ~A830_SMMU_SMR_MASK_OF(smr)) == 0u))
#define A830_SMMU_S2CR_CBNDX(v)         ((uint32_t)(v) & 0xFFu)
#define A830_SMMU_S2CR_SHCFG_NSH        (3u << 8)
#define A830_SMMU_S2CR_TYPE(v)          (((uint32_t)(v) >> 16) & 3u)
#define A830_SMMU_S2CR_TYPE_TRANS       0u
#define A830_SMMU_S2CR_TYPE_BYPASS      1u
#define A830_SMMU_S2CR_TYPE_FAULT       2u
#define A830_SMMU_S2CR_TYPE_MASK        0x00030000u
#define A830_SMMU_S2CR_PRIVCFG(v)       (((uint32_t)(v) >> 24) & 3u)
#define A830_SMMU_S2CR_FAULT_NSH        0x00020300u    /* 认领：FAULT|SHCFG=NSH；读回 (v & TYPE_MASK) == 0x20000 */
#define A830_SMMU_S2CR_TRANS_NSH(cb)    (0x00000300u | ((uint32_t)(cb) & 0xFFu))   /* 路由：translate|NSH|cb */
#define A830_SMMU_S2CR_CHECK_MASK       0x030303FFu    /* PRIVCFG|TYPE|SHCFG|CBNDX：读回按它比 */
#define A830_SMMU_S2CR_BOOT_SM8750      0x03000018u    /* [SOC][HW] 开机 24 个 S2CR 都是它（因 SMR 无效而不生效） */

/* CBAR / CBA2R / SCTLR / TCR2 / TCR / MAIR / FSR（ARCH 4.5.4 表） */
#define A830_SMMU_CBAR_TYPE_S1_TRANS_S2_BYPASS (1u << 16)
#define A830_SMMU_CBAR_S1_MEMATTR_WB    (0xFu << 12)
#define A830_SMMU_CBAR_S1_BPSHCFG_NSH   (3u << 8)
#define A830_SMMU_CBAR_VALUE            0x0001F300u    /* S1 翻译 S2 旁路、MEMATTR=WB、BPSHCFG=NSH、VMID 0 */
#define A830_SMMU_CBA2R_VA64            (1u << 0)
#define A830_SMMU_SCTLR_M               (1u << 0)
#define A830_SMMU_SCTLR_TRE             (1u << 1)
#define A830_SMMU_SCTLR_AFE             (1u << 2)
#define A830_SMMU_SCTLR_CFRE            (1u << 5)
#define A830_SMMU_SCTLR_CFIE            (1u << 6)
#define A830_SMMU_SCTLR_HUPCF           (1u << 8)
#define A830_SMMU_SCTLR_ASIDPNE         (1u << 12)     /* [SOC] 不保留 */
#define A830_SMMU_SCTLR_ENABLE          0x00001167u    /* 终止模式；中断前提 CFIE */
#define A830_SMMU_SCTLR_READBACK        0x00000167u    /* 读回容忍 bit12 为 0 */
#define A830_SMMU_TCR2_PASIZE_36        1u
#define A830_SMMU_TCR2_AS               (1u << 4)      /* 16 位 ASID */
#define A830_SMMU_TCR2_TBI0             (1u << 5)      /* [SOC] 只读为 1：读回容忍 bit5/6 */
#define A830_SMMU_TCR2_TBI1             (1u << 6)
#define A830_SMMU_TCR2_SEP_UPSTREAM     (7u << 15)
#define A830_SMMU_TCR2_VALUE            0x00038011u
#define A830_SMMU_TCR_T0SZ(n)           ((uint32_t)(n) & 0x3Fu)
#define A830_SMMU_TCR_EPD0              (1u << 7)
#define A830_SMMU_TCR_IRGN0(v)          (((uint32_t)(v) & 3u) << 8)
#define A830_SMMU_TCR_ORGN0(v)          (((uint32_t)(v) & 3u) << 10)
#define A830_SMMU_TCR_SH0(v)            (((uint32_t)(v) & 3u) << 12)
#define A830_SMMU_TCR_TG0_4K            (0u << 14)
#define A830_SMMU_TCR_T1SZ(n)           (((uint32_t)(n) & 0x3Fu) << 16)
#define A830_SMMU_TCR_A1                (1u << 22)
#define A830_SMMU_TCR_EPD1              (1u << 23)     /* GPU 运行后 CB0 的 EPD1 会被清（推测 SQE 经 aperture 写），巡检容忍 */
#define A830_SMMU_TCR_IRGN1(v)          (((uint32_t)(v) & 3u) << 24)
#define A830_SMMU_TCR_ORGN1(v)          (((uint32_t)(v) & 3u) << 26)
#define A830_SMMU_TCR_SH1(v)            (((uint32_t)(v) & 3u) << 28)
#define A830_SMMU_TCR_TG1_4K            (2u << 30)
#define A830_SMMU_RGN_WBWA              1u
#define A830_SMMU_SH_IS                 3u
#define A830_SMMU_TCR_CB0_VALUE         0xB5A03520u    /* T0SZ=T1SZ=32、WBWA、IS、4K/4K、EPD1=1（上半区空表保护） */
#define A830_SMMU_TCR_CB2_VALUE         0x80803520u    /* T0SZ=32、WBWA、IS、TG1=4K、EPD1=1 */
#define A830_SMMU_MAIR_IDX_NC           0u             /* 0x44 */
#define A830_SMMU_MAIR_IDX_WB           1u             /* 0xFF */
#define A830_SMMU_MAIR0_VALUE           0x0000FF44u    /* 与套件 ArmSmmu4KResult.mair 一致 */
#define A830_SMMU_FSR_TF                (1u << 1)
#define A830_SMMU_FSR_AFF               (1u << 2)
#define A830_SMMU_FSR_PF                (1u << 3)
#define A830_SMMU_FSR_EF                (1u << 4)
#define A830_SMMU_FSR_TLBMCF            (1u << 5)
#define A830_SMMU_FSR_TLBLKF            (1u << 6)
#define A830_SMMU_FSR_ASF               (1u << 7)
#define A830_SMMU_FSR_UUT               (1u << 8)
#define A830_SMMU_FSR_FORMAT_MASK       (3u << 9)      /* 读到 0x400 是格式字段，不是故障 */
#define A830_SMMU_FSR_SS                (1u << 30)     /* 仅 stall 模式：写 RESUME=1 终止事务 */
#define A830_SMMU_FSR_MULTI             (1u << 31)
#define A830_SMMU_FSR_FAULT_MASK        0xC00001FEu    /* 有效故障位，也是复位时写 1 清的值 */
#define A830_SMMU_RESUME_TERMINATE      1u
#define A830_SMMU_TLBSTATUS_SACTIVE     (1u << 0)
#define A830_SMMU_TLBI_ALL_VALUE        0xFFFFFFFFu    /* TLBIALL 写入值（ARCH 4.5.4 第 12 步） */
#define A830_SMMU_TLBI_PAGE_LIMIT       512u           /* ≤512 页逐页 TLBIVAL，更多用 TLBIASID（ARCH 4.6.4） */
#define A830_SMMU_TTBR(asid, pa)        ((((uint64_t)(asid) & 0xFFFFull) << 48) | ((uint64_t)(pa) & 0x0000FFFFFFFFFFFFull))
#define A830_SMMU_TLBIVA_VALUE(iova, asid) ((((uint64_t)(iova) >> 12) & 0x00000FFFFFFFFFFFull) | \
                                            (((uint64_t)(asid) & 0xFFFFull) << 48))
#define A830_SMMU_ACTLR_DEFAULT         0x00000303u    /* [SOC] 可写回；pagani-gpu-actlr 可改 */
#define A830_SMMU_ACTLR_DT              0x0000032Bu    /* DT qcom,actlr；作者写它并要求原样读回而失败 */
#define A830_SMMU_APERTURE_ARG(cb)      (0xFFFF0000u | ((uint32_t)(cb) & 0xFFFFu))   /* CP_SMMU_APERTURE 的 x2；x3..x5 = 0xFFFFFFFF */
/* 流与 bank（板级输入的期望值，ARCH 1.3 第 1、3 条）：ASID = CB 号 + 1 */
#define A830_SID_GPU                    0u             /* gfx3d_user */
#define A830_SID_LPAC                   1u             /* gfx3d_lpac：必须路由到 CB0，否则 BR/BV 卡在 PC 0xE3/0x4A */
#define A830_SID_GMU                    5u
#define A830_SMMU_SLOT_GPU              0u
#define A830_SMMU_SLOT_LPAC             3u
#define A830_SMMU_SLOT_GMU              1u
#define A830_SMMU_SLOT_RESERVED         2u             /* 留给 TZ 的安全流，顺延时跳过 */
#define A830_SMMU_CB_GPU                0u
#define A830_SMMU_CB_GMU                2u             /* 避开 CB1（annibale 写 CB1 触发同步外部中止） */
#define A830_SMMU_ASID(cb)              ((uint32_t)(cb) + 1u)

/* ===================================================================================================================
 * 11. GPU 地址空间（CB0）、PTE 与 memptrs（ARCH 4.6、4.13.1）
 * =================================================================================================================== */
#define A830_GPU_VA_SQE                 0x0000000000100000ull  /* 0x0–0xFFFFF 不映射（空指针保护） */
#define A830_GPU_VA_SQE_BYTES           0x0001C000u
#define A830_GPU_VA_AQE                 0x0000000000180000ull
#define A830_GPU_VA_AQE_BYTES           0x00007000u
#define A830_GPU_VA_RING                0x0000000000200000ull  /* 按大小对齐 */
#define A830_GPU_VA_RING_BYTES          A830_RING_BYTES
#define A830_GPU_VA_MEMPTRS             0x0000000000300000ull
#define A830_GPU_VA_PWRUP               0x0000000000301000ull
#define A830_GPU_VA_SCRATCH             0x0000000000302000ull
#define A830_GPU_VA_KERNEL_PAGE_BYTES   0x00001000u            /* memptrs、pwrup、scratch 各一页 */
#define A830_GPU_VA_GMEM                A830_GMEM_BASE         /* 0x0400_0000–0x04BF_FFFF：严禁映射 */
#define A830_GPU_VA_CLIENT_BASE         0x0000000020000000ull
#define A830_GPU_VA_CLIENT_END_4G       0x0000000100000000ull  /* pagani-gpu-va=4 与默认的退路：4 GiB 光圈（不含） */
#define A830_GPU_VA_CLIENT_END_2G       0x0000000080000000ull  /* pagani-gpu-va=2 回退 */
#define A830_GPU_VA_CLIENT_END_16G      0x0000000400000000ull  /* 默认（pagani-gpu-va=16）：34 位输入（须 IDR2.UBS ≥ 34 位，SM8750 为 48），32 个客户端窗口 */
#define A830_GPU_VA_UCHE_TRAP           A830_UCHE_TRAP_ADDR
/* PTE（4K 页描述符；ARCH 4.6.3） */
#define A830_PTE_PAGE                   0x3ull                 /* bits[1:0] = 0b11 */
#define A830_PTE_ATTRINDX(i)            (((uint64_t)(i) & 7ull) << 2)
#define A830_PTE_AP_EL0                 (1ull << 6)            /* AP[1]：非特权可访问 */
#define A830_PTE_AP_RDONLY              (1ull << 7)            /* AP[2] */
#define A830_PTE_SH_OUTER               (2ull << 8)
#define A830_PTE_SH_INNER               (3ull << 8)
#define A830_PTE_AF                     (1ull << 10)
#define A830_PTE_NG                     (1ull << 11)           /* 必须置 1 */
#define A830_PTE_PXN                    (1ull << 53)
#define A830_PTE_XN                     (1ull << 54)
#define A830_PTE_USER_RW_NC             0x0060000000000E43ull  /* WC 缓冲、GPU 写的导入页 */
#define A830_PTE_USER_RO_NC             0x0060000000000EC3ull
#define A830_PTE_KERNEL_RW_NC           0x0060000000000E03ull  /* memptrs、pwrup、scratch */
#define A830_PTE_KERNEL_RO_NC           0x0060000000000E83ull  /* ring */
#define A830_PTE_UCODE                  0x0000000000000EC3ull  /* 只读、可执行、非特权可读 */
#define A830_PTE_COHERENT_RO            0x0060000000000FC7ull  /* WB+IS */
#define A830_PTE_COHERENT_RW            0x0060000000000F47ull
/* memptrs 页（Linux struct msm_rbmemptrs 布局） */
#define A830_MEMPTRS_RPTR               0x00u                  /* BR RPTR 影子 */
#define A830_MEMPTRS_FENCE              0x04u                  /* BR 完成序号 */
#define A830_MEMPTRS_BV_RPTR            0x08u
#define A830_MEMPTRS_BV_FENCE           0x0Cu
#define A830_MEMPTRS_STATS              0x10u
/* 本机钉选固件的尺寸（只供校验与测试；哈希在 DEV/scripts/data/sm8750-gpu-inputs.json） */
#define A830_FW_HEADER_BYTES            4u                     /* SQE/AQE 文件去掉首 4 字节再拷 */
#define A830_SQE_FW_FILE_BYTES          111892u                /* gen80000_sqe.fw */
#define A830_SQE_IMAGE_BYTES            (A830_SQE_FW_FILE_BYTES - A830_FW_HEADER_BYTES)   /* 0x1B510 */
#define A830_AQE_FW_FILE_BYTES          25340u                 /* gen80000_aqe.fw */
#define A830_AQE_IMAGE_BYTES            (A830_AQE_FW_FILE_BYTES - A830_FW_HEADER_BYTES)   /* 0x62F8 */
#define A830_GMU_FW_FILE_BYTES          88896u                 /* gen80000_gmu.bin */
#define A830_ZAP_FW_FILE_BYTES          12088u                 /* gen80000_zap.mbn = 0x2F38 */
#define A830_ZAP_PAS_ID                 13u
#define A830_ZAP_MEM_SETUP_BYTES        0x00001000u            /* PAS_MEM_SETUP(13, 0x9B09A000, 0x1000) */
#define A830_ZAP_METADATA_BYTES         0x00000FCCu            /* [0,0x94) + [0x2000,0x2F38) */

/* ===================================================================================================================
 * 12. GMU 地址空间（CB2，经 SID5）与固件格式（ARCH 4.7.1–4.7.2）[KGSL gen8_gmu_parse_fw]
 * =================================================================================================================== */
#define A830_GMU_VA_ITCM                0x00000000u            /* TCM，寄存器写入，不映射 */
#define A830_GMU_ITCM_BYTES             0x00004000u
#define A830_GMU_VA_DTCM                0x10004000u            /* TCM，寄存器写入，不映射 */
#define A830_GMU_DTCM_BYTES             0x00004000u
#define A830_GMU_VA_PERSIST             0x60000000u            /* 覆盖两块 PERSIST（各 4K），只在首次分配时清零 */
#define A830_GMU_PERSIST_BYTES          0x00004000u
#define A830_GMU_VA_LOG                 0x60004000u            /* 16 KiB（Linux/作者）；KGSL 用 64 KiB */
#define A830_GMU_LOG_BYTES              0x00004000u
#define A830_GMU_VA_HFI                 0x60008000u            /* 队列表 + 3 个队列 */
#define A830_GMU_HFI_BYTES              0x00004000u
#define A830_GMU_VA_DEBUG               0x60400000u            /* 28 KiB，固件不要求，不分配 */
#define A830_GMU_FW_BLOCK_HDR_BYTES     16u                    /* {u32 addr, size, type, value} */
#define A830_GMU_FW_TYPE_PREALLOC       1u                     /* size==0 的元数据块：GMU VA addr 处要 value 字节 */
#define A830_GMU_FW_TYPE_PREALLOC_PERSIST 7u
#define A830_GMU_FW_PAD_VALUE           0xEFBEADDEu            /* 数据块的 type/value 填充值，忽略 */
#define A830_GMU_ITCM_BOOT_WORD0        0x10007F80u            /* 引导桩初始 SP；ITCM 前 4 字 0x10007F80 0x105 0x145 0x159 */
#define A830_GMU_ITCM_BOOT_WORD1        0x00000105u            /* 复位向量 */
#define A830_GMU_CORE_FW_VERSION        0x50010019u            /* 5.1.25 */
#define A830_GMU_PWR_FW_VERSION         0x50000112u
#define A830_GMU_HFI_VERSION            0x20070001u            /* HFI 2.7.1 */
#define A830_GMU_VER_MAJOR(v)           (((uint32_t)(v) >> 28) & 0xFu)
#define A830_GMU_VER_MINOR(v)           (((uint32_t)(v) >> 16) & 0xFFFu)
#define A830_GMU_VER_STEP(v)            ((uint32_t)(v) & 0xFFFFu)
#define A830_GMU_CORE_NEW_INIT_AFTER    0x20010004u            /* core 大于它：FW_INIT_RESULT 用 (v & 0x1FF) == 0x100 */
#define A830_GMU_HFI_TABLE_FORMAT_MIN   0x20060001u            /* HFI ≥ 它：H2F_MSG_TABLE 表格式 */
#define A830_GMU_HFI_V5_MINOR_ABOVE     4u                     /* HFI 小版本 > 4：FEATURE/GET/SET 应答为 v5 格式 */

/* ===================================================================================================================
 * 13. HFI（共享内存在 GMU VA 0x60008000，16 KiB）[KGSL adreno_hfi.h、adreno_gen8_hfi.c][LNX a6xx_hfi.*][ARCH 4.7.5–4.7.6]
 * =================================================================================================================== */
#define A830_HFI_HDR(id, type, dwords, seq) \
    ((((uint32_t)(seq) & 0xFFFu) << 20) | (((uint32_t)(type) & 0xFu) << 16) | \
     (((uint32_t)(dwords) & 0xFFu) << 8) | ((uint32_t)(id) & 0xFFu))
#define A830_HFI_HDR_ID(h)              ((uint32_t)(h) & 0xFFu)
#define A830_HFI_HDR_DWORDS(h)          (((uint32_t)(h) >> 8) & 0xFFu)     /* 含头，最大 255 */
#define A830_HFI_HDR_TYPE(h)            (((uint32_t)(h) >> 16) & 0xFu)
#define A830_HFI_HDR_SEQ(h)             (((uint32_t)(h) >> 20) & 0xFFFu)
#define A830_HFI_HDR_RECORD             (1u << 19)              /* 比较 ACK 头前两边都先清掉 */
#define A830_HFI_MSG_CMD                0u
#define A830_HFI_MSG_ACK                1u
/* 消息号（H2F 主机发，F2H 固件发）。不发 INIT(0)、FW_VER(1)、PERF_TBL(4)（只属 legacy 或 HFI < 2.6.1） */
#define A830_HFI_H2F_BW_VOTE_TBL        3u
#define A830_HFI_H2F_ACD_TBL            7u
#define A830_HFI_H2F_CLX_TBL            8u
#define A830_HFI_H2F_START              10u
#define A830_HFI_H2F_FEATURE_CTRL       11u
#define A830_HFI_H2F_GET_VALUE          12u
#define A830_HFI_H2F_SET_VALUE          13u
#define A830_HFI_H2F_CORE_FW_START      14u
#define A830_HFI_H2F_TABLE              15u
#define A830_HFI_H2F_GX_BW_PERF_VOTE    30u
#define A830_HFI_H2F_FW_HALT            32u
#define A830_HFI_H2F_PREPARE_SLUMBER    33u
#define A830_HFI_F2H_MEM_ALLOC          20u             /* RB 模式不支持：收到即以原因码 22 失败 */
#define A830_HFI_F2H_ERR                100u            /* {hdr, code, data[16]}，致命 */
#define A830_HFI_F2H_DEBUG              101u
#define A830_HFI_F2H_LOG_BLOCK          102u
#define A830_HFI_F2H_GMU_CNTR_REGISTER  110u            /* RB 模式不支持：同 MEM_ALLOC */
#define A830_HFI_F2H_GMU_CNTR_RELEASE   111u
#define A830_HFI_TABLE_BW_VOTE          0u
#define A830_HFI_TABLE_GPU_PERF         1u
#define A830_HFI_TABLE_ACD              3u
#define A830_HFI_FEATURE_IFPC           9u
#define A830_HFI_FEATURE_BCL            11u
#define A830_HFI_FEATURE_ACD            12u
#define A830_HFI_FEATURE_CLX            21u
#define A830_HFI_VALUE_LOG_EVENT_ON     112u
#define A830_HFI_VALUE_GMU_AB_VOTE      122u            /* GET_VALUE：v5 word2==1 表示支持 AB 投票 */
/* v5 应答（FEATURE_CTRL/GET_VALUE/SET_VALUE，HFI 小版本 > 4）：word2 返回值、word3 错误码；其他消息 word2 是错误码 */
#define A830_HFI_V5_SUCCESS             0u
#define A830_HFI_V5_ERROR_TIMEOUT       6u
#define A830_HFI_V5_ERROR_NOT_SUPPORTED 7u
#define A830_HFI_V5_ERROR_NO_ENTRY      8u              /* 未定义的消息（ARCH 4.7.5 说的“8 不支持”即此值） */
#define A830_HFI_IFPC_HYSTERESIS        0x00001680u     /* 5760 XO = 300 µs（P2 才开 IFPC） */
#define A830_HFI_INVALID_DCVS_IDX       0xFFu           /* freq = 0xFF 表示不变 */
#define A830_HFI_BW_NO_AB               0xFFFF0000u     /* bw 字段高 16 位：AB 无效 */
#define A830_HFI_BW_UNCHANGED           0xFFFF00FFu     /* bw = 它表示不变 */
#define A830_HFI_GX_BW_PERF_ACK_BLOCK   1u              /* GX_BW_PERF_VOTE 的 ack_type */
/* 消息长度（dword，含头）与设计给出的头（ARCH 4.7.6） */
#define A830_HFI_PERF_TABLE_DWORDS(n_gx, n_cx) (3u + 2u + 3u * (uint32_t)(n_gx) + 2u + 2u * (uint32_t)(n_cx))  /* 12 档 + CX 3 档 = 49 */
#define A830_HFI_BW_TABLE_DWORDS        160u            /* 1 + 5 + 6 + 2×6 + 8 + 16×8 */
#define A830_HFI_BW_MAX_CNOC_CMDS       6u
#define A830_HFI_BW_MAX_CNOC_LEVELS     2u
#define A830_HFI_BW_MAX_DDR_CMDS        8u
#define A830_HFI_BW_MAX_LEVELS          16u
#define A830_HFI_ACD_TABLE_DWORDS       37u             /* {hdr, version=1, enable_by_level, stride=1, num_levels, data[32]} */
#define A830_HFI_ACD_ENABLE_BY_LEVEL    0x00000FF0u     /* 11 档表：GMU 档 4..11 有 ACD 值 */
#define A830_HFI_FEATURE_CTRL_DWORDS    4u
#define A830_HFI_GET_VALUE_DWORDS       3u
#define A830_HFI_CORE_FW_START_DWORDS   2u
#define A830_HFI_START_DWORDS           1u
#define A830_HFI_GX_BW_PERF_VOTE_DWORDS 4u              /* {hdr, ack_type, freq, bw} */
/* 队列表（本驱动默认布局；只在首个 ACK 都收不到时改试 KGSL 布局） */
#define A830_HFI_QTBL_HDR_DWORDS        6u              /* version 0, size, qhdr0_offset 6, qhdr_size 12, num_q 3, num_active_q 3 */
#define A830_HFI_QTBL_SIZE_BYTES        168u            /* Linux 写字节数：(6 + 3×12)×4；固件不依赖 */
#define A830_HFI_QHDR_DWORDS            12u
#define A830_HFI_QHDR_STATUS            0u              /* 队列头字段下标 */
#define A830_HFI_QHDR_START_ADDR        1u
#define A830_HFI_QHDR_TYPE              2u
#define A830_HFI_QHDR_QUEUE_SIZE        3u
#define A830_HFI_QHDR_MSG_SIZE          4u
#define A830_HFI_QHDR_DROPPED           5u
#define A830_HFI_QHDR_RX_WATERMARK      6u
#define A830_HFI_QHDR_TX_WATERMARK      7u
#define A830_HFI_QHDR_RX_REQUEST        8u
#define A830_HFI_QHDR_TX_REQUEST        9u
#define A830_HFI_QHDR_READ_INDEX        10u
#define A830_HFI_QHDR_WRITE_INDEX       11u
#define A830_HFI_QUEUE_COUNT            3u
#define A830_HFI_QUEUE_DWORDS           1024u           /* 4 KiB */
#define A830_HFI_QUEUE_ID_CMD           0u
#define A830_HFI_QUEUE_ID_MSG           1u
#define A830_HFI_QUEUE_ID_DBG           2u
#define A830_HFI_QUEUE_PRIORITY         10u
#define A830_HFI_QUEUE_TYPE(prio, id)   ((((uint32_t)(prio) & 0xFFu) << 8) | ((uint32_t)(id) & 0xFFu))   /* 0xA00/0xA01/0xA02 */
#define A830_HFI_QUEUE_OFFSET(id)       (0x1000u + 0x1000u * (uint32_t)(id))     /* cmd +0x1000、msg +0x2000、dbg +0x3000 */
#define A830_HFI_KGSL_QUEUE_OFFSET(id)  (848u + 4096u * (uint32_t)(id))          /* 备选布局（KGSL） */
#define A830_HFI_QUEUE_ENABLED          1u
#define A830_HFI_FILL_WORD              0xFAFAFAFAu     /* 不足 4 dword 的倍数时填充 */

/* ===================================================================================================================
 * 14. RPMh 票的编码与 DDR 档（ARCH 4.3.2、4.7.7）[LNX tcs.h、bcm-voter.c、sm8750.c][KGSL adreno_rpmh.c、adreno_gen8_rpmh.c]
 *     发送与 cmd-db 解析在 platform/sm8750/Sm8750Rpmh.*；两种 BCM 用途（GMU 带宽表、主机票）不能混用。
 * =================================================================================================================== */
#define A830_BCM_TCS_CMD(commit, valid, x, y) \
    ((((uint32_t)(commit) & 1u) << 30) | (((uint32_t)(valid) & 1u) << 29) | \
     (((uint32_t)(x) & 0x3FFFu) << 14) | ((uint32_t)(y) & 0x3FFFu))
#define A830_BCM_VOTE_MAX               0x00003FFFu
#define A830_ARC_VOTE(pri_idx, sec_idx, vlvl) \
    ((((uint32_t)(vlvl) & 0xFFFFu) << 16) | (((uint32_t)(sec_idx) & 0xFFu) << 8) | ((uint32_t)(pri_idx) & 0xFFu))
#define A830_DEP_VOTE(cx_idx, mx_idx)   (0xFFFFC000u | (((uint32_t)(mx_idx) & 0x3Fu) << 8) | ((uint32_t)(cx_idx) & 0xFFu))  /* KGSL，默认 */
#define A830_DEP_VOTE_LINUX(cx_idx, mx_idx) (0x0FFFC000u | (((uint32_t)(mx_idx) & 0x3Fu) << 8) | ((uint32_t)(cx_idx) & 0xFFu))  /* pagani-gpu-hfi bit0 */
#define A830_DEP_VOTE_OFF               0xFFFFFFFFu     /* GMU 档 0（关）的依赖票 */
#define A830_DEP_CX_NONE                0xFFu           /* 本机 DT 没有 qcom,cx-level */
#define A830_ARC_LOW_SVS                0x40u           /* pagani-gpu-rails=0 时取首个 vlvl ≥ 它的 hlvl */
#define A830_ACV_GPU_PERFMODE           (1u << 2)       /* 只用于 GMU 带宽表（第 7 级起） */
#define A830_ACV_HLOS_ENABLE            (1u << 0)       /* 只用于主机票（Linux sm8750 bcm_acv.enable_mask） */
#define A830_ACV_PERFMODE_KBPS          10687500u       /* MHZ_TO_KBPS(2736, 4) = DDR 第 7 级 */
#define A830_CN0_VOTE_ON                0x60000001u     /* 主机 CN0 票 = GMU CNOC 表第 1 级 */
#define A830_CN0_VOTE_OFF               0x40000000u     /* 只出现在 GMU CNOC 表第 0 级，主机票里永不出现 */
#define A830_SH0_BUSWIDTH               16u             /* Linux a8xx_catalog A830 bcms */
#define A830_MC0_BUSWIDTH               4u
#define A830_DDR_LEVELS                 12u
#define A830_DDR_BOOT_LEVEL             11u             /* pagani-gpu-ddr 默认（作者实测）；底线默认等于它 */
#define A830_DDR_TOP_KBPS               18597656u       /* 第 11 级 */
#define A830_DDR_CHANNELS               4u              /* KGSL num_ddr_channels：AB 量化用 */
#define A830_GMU_COMMON_LEVELS          11u             /* 各 bin 共有的 ≤900 MHz 档 */
#define A830_GMU_INITIAL_LEVEL          2u              /* 222 MHz；GMU 档 = 11 − DT 序号，档 0 = 关 */
#define A830_GMU_INITIAL_BUS            2u
#define A830_XO_HZ                      19200000u

/* ===================================================================================================================
 * 15. SCM 取值（ARCH 4.4.1；SMC 功能号与调用层在 platform/sm8750/Sm8750Scm.h）
 * =================================================================================================================== */
#define A830_SCM_GPU_REQ_ALWAYS_EN      (1u << 0)
#define A830_SCM_GPU_REQ_BCL_EN         (1u << 1)       /* 先不请求（需要配套 HFI 表） */
#define A830_SCM_GPU_REQ_CLX_EN         (1u << 2)       /* 先不请求 */
#define A830_SCM_GPU_REQ_TSENSE_EN      (1u << 3)
#define A830_SCM_GPU_INIT_REQ           0x00000009u     /* ALWAYS_EN|TSENSE_EN；成功 x0 ∈ {0, −4}，不看 x1 [HW] */

/* ===================================================================================================================
 * 16. 中断（GIC INTID = SPI + 32；板级输入的期望值）[DT][ARCH 4.12.2]
 * =================================================================================================================== */
#define A830_IRQ_GPU                    332u            /* kgsl_3d0_irq，电平；唯一硬依赖 */
#define A830_IRQ_CX_HOST                112u            /* cx_host_irq，电平，可选 */
#define A830_IRQ_GMU_HFI                336u            /* 电平，可选 */
#define A830_IRQ_GMU                    337u            /* 电平，可选 */
#define A830_IRQ_SMMU_GLOBAL            706u            /* 首版不挂 */
#define A830_IRQ_SMMU_CB(n)             (710u + (uint32_t)(n))   /* CB0..CB3 = 710..713，电平，可选 */
#define A830_IRQ_SCM_WAITQ              994u            /* 边沿，可选 */
#define A830_IRQ_MDSS                   115u            /* 显示 TE（M12，显示侧） */
#define A830_IRQ_STORM_GPU              1000u           /* 连续无进展次数阈值：332 */
#define A830_IRQ_STORM_OTHER            64u             /* 其余电平中断 */

/* ===================================================================================================================
 * 17. 等待上限与步进（微秒）[ARCH 3.4、4.x][KGSL][LNX]；全部为睡眠轮询，启动期之外不忙等
 * =================================================================================================================== */
#define A830_T_GDSC_US                  2000u
#define A830_T_PLL_LOCK_US              1500u
#define A830_T_RCG_US                   500u
#define A830_T_BRANCH_US                500u
#define A830_T_RPMH_TCS_POLL_US         1000u           /* apps DRV-2 TCS：每 1 ms 一次，最多 2000 次 */
#define A830_T_RPMH_TCS_POLLS           2000u
#define A830_T_SCM_US                   1000000u        /* 每个 SMC 请求总预算 */
#define A830_T_SCM_EBUSY_SLEEP_US       30000u
#define A830_SCM_EBUSY_RETRIES          20u
#define A830_T_SMMU_TLBSYNC_US          10000u          /* 先自旋 10 次，再 1/2/4… µs 退避 */
#define A830_SMMU_TLBSYNC_SPINS         10u
#define A830_T_FW_INIT_US               100000u         /* B7 */
#define A830_T_HFI_INIT_US              100000u         /* B8，设计档 */
#define A830_T_HFI_INIT_ANNIBALE_US     500000u         /* B8，annibale 档（kernel-sequences 5.2 第 4 步、第 14 节第 22 行，K/adreno8_hfi.c:345） */
#define A830_T_HFI_ACK_US               1000000u        /* 每条 HFI（KGSL HFI_RSP_TIMEOUT） */
#define A830_T_OOB_US                   100000u
#define A830_T_GX_ON_US                 1000u           /* OOB 后 GX 上电确认，10 µs 步进 */
#define A830_T_GX_ON_STEP_US            10u
#define A830_T_RSCC_US                  100000u         /* RSCC 睡眠/唤醒各步 */
#define A830_T_RSCC_TCS_FORCE_OFF_US    1000u           /* 强制关断：TCS0..9 各等 ≤1 ms，超时不判失败 */
#define A830_T_RSCC_TCS_SLUMBER_US      2000u           /* slumber（P1）：各 2 ms */
#define A830_T_GX_GDSC_OFF_US           2000u           /* 强制关断第 6 步轮询 CFG_GDSCR bit15 */
#define A830_T_GBIF_HALT_US             100000u
#define A830_T_LOWEST_IDLE_US           100000u
#define A830_T_CX_IDLE_US               100000u
#define A830_T_CP_IDLE_US               2000000u        /* CP_ME_INIT、SET_SECURE_MODE 后的空闲判据 */
#define A830_T_CGC_P2S_US               10u
#define A830_T_SELFTEST_US              100000u         /* S8 栅栏中断自检、V9b/V9c 各项 */
#define A830_T_LLCC_US                  100u            /* LLCC_STATUS_READ_DELAY */
#define A830_WPTR_FENCE_RETRY_US        10u             /* WPTR 围栏写：WRITEDROPPED0 置位就 10 µs 后重写 */
#define A830_WPTR_FENCE_RETRIES         200u            /* 200 次仍失败返回错误并进入恢复 */
#define A830_WPTR_FENCE_LOG_AFTER       100u
#define A830_POLL_STEP_US               100u            /* 通用睡眠轮询步进 */
#define A830_FENCE_WAIT_SLICE_US        16000u          /* 栅栏等待的保险时钟，只防丢中断 */
#define A830_FENCE_POLL_SLICE_US        1000u           /* 332 未挂、被风暴保护关掉或退回轮询时，栅栏等待按此间隔轮询 */

/* ===================================================================================================================
 * 18. 其他 SoC 块：LLCC v6（M11）、TSENS（M11）、AOSS QMP（M3 可选）[LNX llcc-qcom.c、tsens-v2.c、qcom_aoss.c][DT][ARCH 4.15–4.17]
 *     平台层（platform/sm8750）保持自包含，可以不包含本文件；这里的值是同一组事实的唯一记录。
 * =================================================================================================================== */
#define SM8750_LLCC0_PHYS               0x24800000ull   /* 4 个通道：0x24800000、0x25800000、0x24C00000、0x25C00000，各 2 MiB */
#define SM8750_LLCC_BCAST_OR_PHYS       0x26800000ull
#define SM8750_LLCC_BCAST_AND_PHYS      0x26C00000ull
#define SM8750_LLCC_WINDOW_BYTES        0x00200000u
#define SM8750_LLCC_V6_COMMON_HW_INFO   0x64000u        /* 广播 OR 上读，期望 ≥ 0x06000000 */
#define SM8750_LLCC_V6_COMMON_STATUS0   0x6400Cu        /* llcc0 上读，[31:28] = bank 数（期望 4） */
#define SM8750_LLCC_VERSION_6           0x06000000u
#define SM8750_LLCC_NUM_BANKS(status0)  (((uint32_t)(status0) >> 28) & 0xFu)
#define SM8750_LLCC_V6_ATTR0(s)         (0x41000u + 64u * (uint32_t)(s))   /* res_ways */
#define SM8750_LLCC_V6_ATTR1(s)         (0x41008u + 64u * (uint32_t)(s))   /* bonus_ways */
#define SM8750_LLCC_V6_ATTR2(s)         (0x41010u + 64u * (uint32_t)(s))   /* cache_mode | probe<<4 | fixed<<8 | prio<<12 */
#define SM8750_LLCC_V6_ATTR3(s)         (0x41014u + 64u * (uint32_t)(s))   /* max_cap 字节 / bank 数 >> 6 */
#define SM8750_LLCC_V6_WRS_EN           0x42080u        /* 位 = 切片号 */
#define SM8750_LLCC_V6_WRS_CACHEABLE_EN 0x42088u
#define SM8750_LLCC_TRP_ACT_CTRL(s)     (0x1000u * (uint32_t)(s))          /* 写 0x3（ACTIVATE<<1|TRIG），再写 0x2 */
#define SM8750_LLCC_TRP_STATUS(s)       (0x1000u * (uint32_t)(s) + 4u)     /* AND 基址 bit4 ACT_COMPLETE；OR 基址 bit1 DEACTIVATE 清零 */
#define SM8750_LLCC_TRP_ACT_CLEAR(s)    (0x1000u * (uint32_t)(s) + 8u)     /* 写 1 */
#define SM8750_LLCC_ACT_TRIG            (1u << 0)
#define SM8750_LLCC_ACT_OPCODE_ACTIVATE (1u << 1)       /* opcode 1 << 1 */
#define SM8750_LLCC_STATUS_ACT_COMPLETE (1u << 4)
#define SM8750_LLCC_STATUS_DEACTIVATE   (1u << 1)
#define SM8750_LLCC_ATTR2_FIXED_SIZE    (1u << 8)
#define SM8750_LLCC_ATTR2_PRIORITY(p)   (((uint32_t)(p) & 7u) << 12)
#define SM8750_LLCC_ATTR3_MAX_CAP(kib, banks) (((uint32_t)(kib) * 1024u / (uint32_t)(banks)) >> 6)
#define SM8750_LLCC_SCID_CPUSS          1u              /* 5120 KiB，固件 activate_on_init（只读看状态） */
#define SM8750_LLCC_SCID_GPU            9u              /* 5632 KiB，prio 1，fixed，bonus 全开，write_scid(_cacheable)_en */
#define SM8750_LLCC_SCID_GPUHTW         11u             /* 512 KiB，prio 1，fixed，bonus 全开 */
#define SM8750_LLCC_SCID_WRCACHE        31u
#define SM8750_LLCC_GPU_MAX_CAP_KIB     5632u
#define SM8750_LLCC_GPUHTW_MAX_CAP_KIB  512u
#define SM8750_LLCC_ATTR2_GPU_VALUE     0x00001100u     /* fixed<<8 | prio(1)<<12 */
#define SM8750_LLCC_ATTR3_GPU_VALUE     0x00005800u     /* 5632 KiB / 4 bank */
#define SM8750_LLCC_ATTR3_GPUHTW_VALUE  0x00000800u
#define SM8750_TSENS_TM_SN_STATUS(n)    (0xA0u + 4u * (uint32_t)(n))       /* gpuss-0..7 = tsens2 传感器 1..8 */
#define SM8750_TSENS_STATUS_VALID       (1u << 21)
#define SM8750_TSENS_STATUS_TEMP_MASK   0x00000FFFu     /* 有符号 12 位，单位 0.1 °C */
#define SM8750_TSENS_GPU_SENSOR_FIRST   1u
#define SM8750_TSENS_GPU_SENSOR_LAST    8u
#define SM8750_AOSS_QMP_MAGIC           0x4D41494Cu     /* 描述符 +0x00 */
#define SM8750_AOSS_QMP_VERSION         1u              /* 描述符 +0x04 */
#define SM8750_AOSS_QMP_MCORE_MBOX_SIZE 0x34u           /* 描述符内字节偏移 */
#define SM8750_AOSS_QMP_MCORE_MBOX_OFFSET 0x38u
#define SM8750_AOSS_QMP_MSG_BYTES       64u             /* 零填充字符串写到 mbox+4，长度写 mbox+0（Linux QMP_MSG_LEN） */
#define SM8750_IPCC_SEND_ID             0x0Cu           /* AOSS 门铃：写 client 0 / signal 0 = 0 */

/* ===================================================================================================================
 * 19. 显示（DPU 12.0）与 PKX110 面板：本驱动不访问；供 PD 的 DpuProbe、D0/D2 翻页参考 [DPU][DT][ARCH 5.3]
 *     LDT 的 qcom,sde-kms 以 0xAE00000 为基，Linux 目录以 0xAE01000 为基，二者绝对地址一致。
 * =================================================================================================================== */
#define SM8750_MDSS_PHYS                0x0AE00000ull
#define SM8750_MDSS_HW_INTR_STATUS      0x010u          /* bit0 = MDP */
#define SM8750_MDP_PHYS                 0x0AE01000ull
#define SM8750_MDP_INTR_EN              0x010u
#define SM8750_MDP_INTR_STATUS          0x014u
#define SM8750_MDP_INTR_CLEAR           0x018u
#define SM8750_MDP_INTR_INTF1_UNDERRUN  (1u << 26)
#define SM8750_MDP_INTR_INTF1_VSYNC     (1u << 27)
#define SM8750_MDP_SSPP_VIG(n)          (0x04000u + 0x2000u * (uint32_t)(n))   /* MDP 内偏移；n=0..3：0xAE05000.. */
#define SM8750_MDP_SSPP_DMA(n)          (0x24000u + 0x2000u * (uint32_t)(n))   /* n=0..5：0xAE25000.. */
#define SM8750_SSPP_SRC_SIZE            0x000u
#define SM8750_SSPP_SRC_XY              0x008u
#define SM8750_SSPP_OUT_SIZE            0x00Cu
#define SM8750_SSPP_SRC0_ADDR           0x014u
#define SM8750_SSPP_SRC1_ADDR           0x018u
#define SM8750_SSPP_SRC_YSTRIDE0        0x024u
#define SM8750_SSPP_SRC_FORMAT          0x030u
#define SM8750_SSPP_SRC_OP_MODE         0x038u
#define SM8750_SSPP_FETCH_CONFIG        0x048u
#define SM8750_SSPP_SRC_ADDR_SW_STATUS  0x070u
#define SM8750_SSPP_SRC_XY_REC1         0x168u
#define SM8750_SSPP_SRC_SIZE_REC1       0x16Cu
#define SM8750_SSPP_MULTIRECT_OPMODE    0x170u
#define SM8750_MDP_CTL(n)               (0x15000u + 0x1000u * (uint32_t)(n))   /* CTL0 = 0xAE16000 */
#define SM8750_CTL_TOP                  0x014u
#define SM8750_CTL_FLUSH                0x018u
#define SM8750_CTL_START                0x01Cu
#define SM8750_CTL_INTF_ACTIVE          0x0F4u
#define SM8750_CTL_FETCH_PIPE_ACTIVE    0x0FCu
#define SM8750_CTL_PIPE_ACTIVE          0x12Cu          /* DPU ≥ 12 */
#define SM8750_CTL_LAYER_ACTIVE         0x130u          /* DPU ≥ 12 */
#define SM8750_CTL_FLUSH_VIG0           (1u << 0)
#define SM8750_CTL_FLUSH_VIG1           (1u << 1)
#define SM8750_CTL_FLUSH_VIG2           (1u << 2)
#define SM8750_CTL_FLUSH_VIG3           (1u << 18)
#define SM8750_CTL_FLUSH_DMA0           (1u << 11)
#define SM8750_CTL_FLUSH_DMA1           (1u << 12)
#define SM8750_CTL_FLUSH_DMA2           (1u << 24)
#define SM8750_CTL_FLUSH_DMA3           (1u << 25)
#define SM8750_CTL_FLUSH_DMA4           (1u << 13)
#define SM8750_CTL_FLUSH_DMA5           (1u << 14)
#define SM8750_MDP_INTF1                0x35000u        /* = 0xAE36000，DSI0（sde-intf-off 0x36000） */
#define SM8750_INTF_TIMING_ENGINE_EN    0x000u
#define SM8750_INTF_CONFIG              0x004u
#define SM8750_INTF_FRAME_LINE_COUNT_EN 0x0A8u
#define SM8750_INTF_FRAME_COUNT         0x0ACu
#define SM8750_INTF_LINE_COUNT          0x0B0u
#define SM8750_INTF_STATUS              0x26Cu
#define SM8750_INTF_TEAR_MDP_VSYNC_SEL  0x280u
#define SM8750_INTF_TEAR_TEAR_CHECK_EN  0x284u
#define SM8750_INTF_TEAR_SYNC_CONFIG_VSYNC 0x288u       /* [18:0] vsync_count，bit19 计数使能，bit20 外部 TE */
#define SM8750_INTF_TEAR_SYNC_CONFIG_HEIGHT 0x28Cu
#define SM8750_INTF_TEAR_VSYNC_INIT_VAL 0x294u
#define SM8750_INTF_TEAR_INT_COUNT_VAL  0x298u          /* [31:16] 读指针帧计数（每个 TE +1），[15:0] 行计数 */
#define SM8750_INTF_TEAR_START_POS      0x2A0u
#define SM8750_INTF_TEAR_RD_PTR_IRQ     0x2A4u
#define SM8750_INTF_TEAR_LINE_COUNT     0x2B0u          /* 写指针行计数 */
#define SM8750_INTF_TEAR_AUTOREFRESH_CONFIG 0x2B4u      /* bit31 使能，[15:0] 每几个 TE 传一帧 */
#define SM8750_MDP_INTF1_INTR_EN        0x351C0u        /* = 0xAE361C0 */
#define SM8750_MDP_INTF1_TEAR_INTR_EN   0x35800u        /* = 0xAE36800 */
#define SM8750_MDP_INTF1_TEAR_INTR_STATUS 0x35804u
#define SM8750_MDP_INTF1_TEAR_INTR_CLEAR 0x35808u
#define SM8750_TEAR_INTR_RD_PTR         (1u << 2)
#define SM8750_DSI0_PHYS                0x0AE94000ull
#define SM8750_DSI_INT_CTRL             0x110u          /* 状态 W1C + 使能位 */
#define PKX110_PANEL_WIDTH              1216u
#define PKX110_PANEL_HEIGHT             2640u
#define PKX110_PANEL_STRIDE             (PKX110_PANEL_WIDTH * 4u)          /* 4864；以 PE_Video.v_rowBytes 为准 */
#define PKX110_PANEL_FRAME_BYTES        (PKX110_PANEL_STRIDE * PKX110_PANEL_HEIGHT)   /* 0xC3F000 */
#define PKX110_PANEL_TRANSFER_US_120    6800u           /* qcom,mdss-mdp-transfer-time-us */
#define PKX110_SPLASH_PHYS              0xFC800000ull   /* GOP 帧缓冲 */
#define PKX110_SPLASH_BYTES             0x02B00000u     /* splash_region，可放 3 帧 */
#define PKX110_SCANOUT_BUF(k)           (PKX110_SPLASH_PHYS + (uint64_t)(k) * PKX110_PANEL_FRAME_BYTES)   /* k = 0,1,2 */

/* ===================================================================================================================
 * 20. 编译期断言：设计（ARCHITECTURE/IMPLEMENTATION_PLAN）点名的取值，以及合成值与位字段的一致性
 * =================================================================================================================== */
/* 任务与设计点名的偏移 */
A830_STATIC_ASSERT(A8XX_CP_SQE_CNTL == 0x815u, "Gen8 CP_SQE_CNTL is 0x815 (ARCH 2.2, 4.9)");
A830_STATIC_ASSERT(A8XX_CP_RB_RPTR_ADDR_BV == 0x808u, "0x808 is CP_RB_RPTR_ADDR_BV on Gen8, never SQE_CNTL");
A830_STATIC_ASSERT(A8XX_CP_SCRATCH_GLOBAL(2) == 0x82Cu, "fence scratch CP_SCRATCH_GLOBAL[2] (ARCH 4.10)");
A830_STATIC_ASSERT(A8XX_RBBM_INT_0_STATUS == 0x6Au, "RBBM_INT_0_STATUS (ARCH 4.12.3)");
A830_STATIC_ASSERT(A8XX_RBBM_INT_CLEAR_CMD == 0x61u, "RBBM_INT_CLEAR_CMD (ARCH 4.12.3)");
A830_STATIC_ASSERT(A8XX_RBBM_INT_0_MASK == 0x62u, "RBBM_INT_0_MASK (ARCH 4.12.3)");
A830_STATIC_ASSERT(A8XX_GMUCX_AO_COUNTER_LO == 0x1F840u && A8XX_GMUCX_AO_COUNTER_HI == 0x1F841u, "GMU AO counter (ARCH 1.3 #5)");
A830_STATIC_ASSERT(A8XX_GMUCX_CM3_SYSRESET == 0x1F800u, "CM3_SYSRESET (ARCH 0.3)");
A830_STATIC_ASSERT(A8XX_RBBM_PERFCTR_SRAM_INIT_CMD == 0x449u && A8XX_RBBM_SLICE_PERFCTR_SRAM_INIT_CMD == 0x5E8u &&
                   A8XX_RBBM_PERFCTR_SRAM_INIT_STATUS == 0x19Fu, "SRAM init registers (ARCH 2.2, 4.10)");
A830_STATIC_ASSERT(A8XX_CP_SQE_INSTR_BASE == 0x816u && A8XX_CP_AQE_INSTR_BASE_0 == 0x818u && A8XX_CP_AQE_INSTR_BASE_1 == 0x81Au,
                   "microcode bases (ARCH 4.9)");
A830_STATIC_ASSERT(A8XX_CP_RB_BASE == 0x800u && A8XX_CP_RB_CNTL == 0x802u && A8XX_CP_RB_RPTR_ADDR == 0x804u &&
                   A8XX_CP_RB_RPTR == 0x806u && A8XX_CP_RB_WPTR == 0x807u, "ring registers (ARCH 4.9)");
A830_STATIC_ASSERT(A8XX_CP_APERTURE_CNTL_HOST == 0x81Cu && A8XX_RBBM_GBIF_HALT == 0x0Au && A8XX_GBIF_HALT == 0x3C45u,
                   "first GX writes of hw_init (ARCH 4.7.8, 4.8 step 1)");
A830_STATIC_ASSERT(A8XX_CP_SMMU_STREAM_ID_LPAC == 0x814u && A830_CP_SMMU_STREAM_ID_LPAC_VALUE == 0x101u, "LPAC stream (ARCH 4.5.5)");
A830_STATIC_ASSERT(A8XX_RB_GC_GMEM_PROTECT == 0x8E09u && A8XX_RBBM_SECVID_TRUST_CNTL == 0xF400u, "ARCH 4.11");
A830_STATIC_ASSERT(A8XX_CP_PROTECT_GLOBAL(63) == 0x88Fu && A8XX_CP_PROTECT_PIPE(15) == 0x8AFu, "protect slots (ARCH 4.8 step 13)");
A830_STATIC_ASSERT(A8XX_TPL1_BICUBIC_WEIGHTS_TABLE(0) == 0xB606u && A8XX_CP_PERFCTR_CP_SEL(0) == 0x8D0u, "ARCH 4.8 steps 6, 8");
A830_STATIC_ASSERT(A8XX_GMUAO_AHB_FENCE_STATUS == 0x23B13u && A8XX_GMUAO_RBBM_INT_UNMASKED_STATUS_SHADOW == 0x23B15u,
                   "ARCH 4.9, 4.13.2");
A830_STATIC_ASSERT(A8XX_GMUCX_POWER_COUNTER_ENABLE == 0x1FC10u && A8XX_GMUCX_POWER_COUNTER_XOCLK_L_0 == 0x1FCA0u, "ARCH 4.16");
A830_STATIC_ASSERT(A8XX_GMU_DTCM_CORE_FW_VERSION == 0x1D3F8u, "Mesa GMU_CORE_FW_VERSION");

/* 窗口与换算（ARCH 0.3） */
A830_STATIC_ASSERT(A830_GMU_PHYS - A830_GPU_PHYS == A830_GMU_WIN_DELTA, "GMU window delta");
A830_STATIC_ASSERT(A830_CX_MISC_PHYS - A830_GPU_PHYS == A830_CX_MISC_WIN_DELTA, "CX_MISC window delta");
A830_STATIC_ASSERT(A830_GMU_REG_BYTE(A8XX_GMUCX_CM3_SYSRESET) == 0x47000u, "CM3_SYSRESET at gmu window +0x47000");
A830_STATIC_ASSERT(A830_GMU_REG_BYTE(A8XX_GMUCX_AO_COUNTER_LO) == 0x47100u &&
                   A830_GMU_REG_BYTE(A8XX_GMUCX_AO_COUNTER_HI) == 0x47104u, "AO counter at gmu window +0x47100/+0x47104");
A830_STATIC_ASSERT(A830_GMU_REG_BYTE(A8XX_GMUAO_AHB_FENCE_STATUS) == 0x57C4Cu, "AHB fence status at gmu window +0x57C4C");
A830_STATIC_ASSERT(A830_GMU_REG_IN_WINDOW(A8XX_GMU_CM3_ITCM_START) && A830_GMU_REG_IN_WINDOW(A8XX_GMUAO_RBBM_INT_UNMASKED_STATUS_SHADOW),
                   "GMU registers inside the gmu window");
A830_STATIC_ASSERT(A830_CX_MISC_REG_IN_WINDOW(A8XX_CX_MISC_CX_AHB_AON_CNTL) && A830_CX_MISC_REG_IN_WINDOW(A8XX_CX_MISC_SW_FUSE_FREQ_LIMIT_STATUS),
                   "CX_MISC registers inside the cx_misc window");
A830_STATIC_ASSERT(A830_GPU_REG_IN_WINDOW(A8XX_RBBM_SECVID_TSB_CNTL) && A830_GPU_REG_IN_WINDOW(A8XX_GBIF_HALT_ACK), "GPU window");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_RBBM_INT_0_STATUS) == 0x03D001A8ull && A830_GPU_REG_PHYS(A8XX_RBBM_INT_CLEAR_CMD) == 0x03D00184ull &&
                   A830_GPU_REG_PHYS(A8XX_RBBM_INT_0_MASK) == 0x03D00188ull, "RBBM interrupt registers (perf input)");
/* B1–B8、OOB、强制关断里出现的物理地址（ARCH 4.7.3、4.7.8、4.7.9） */
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_CM3_SYSRESET) == 0x03D7E000ull, "B1");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_GMU2HOST_INTR_CLR) == 0x03D7E644ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AO_HOST_INTERRUPT_CLR) == 0x03D8EC10ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_GMU2HOST_INTR_MASK) == 0x03D7E64Cull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AO_HOST_INTERRUPT_MASK) == 0x03D8EC18ull, "B2");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUAO_RSCC_CONTROL_REQ) == 0x03D8EC1Cull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_RSCC_CONTROL_ACK) == 0x03D8EC20ull &&
                   A830_RSCC_REG_PHYS(A8XX_RSCC_SEQ_BUSY_DRV0) == 0x03D50404ull, "B3");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMU_CM3_ITCM_START) == 0x03D6D000ull &&
                   A830_GPU_REG_PHYS(A8XX_GMU_CM3_DTCM_START) == 0x03D71000ull, "B4");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMU_DTCM_CORE_FW_VERSION) == 0x03D74FE0ull &&
                   A830_GPU_REG_PHYS(A8XX_GMU_DTCM_HFI_VERSION) == 0x03D74FF0ull, "B5");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_RPMH_POWER_STATE) == 0x03D7DFA4ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_CX_FALNEXT_INTF) == 0x03D7DFB4ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_CX_FAL_INTF) == 0x03D7DFB0ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_CM3_FW_INIT_RESULT) == 0x03D7E070ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_CM3_BOOT_CONFIG) == 0x03D7E004ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_HFI_QTBL_ADDR) == 0x03D7E614ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_HFI_QTBL_INFO) == 0x03D7E610ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AHB_FENCE_RANGE_0) == 0x03D8EC44ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_CM3_CFG) == 0x03D7E0B4ull, "B6 (1)");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GBIF_QSB_SIDE0) == 0x03D0F00Cull && A830_GPU_REG_PHYS(A8XX_GBIF_QSB_SIDE3) == 0x03D0F018ull &&
                   A830_GPU_REG_PHYS(A8XX_GBIF_CX_CONFIG) == 0x03D0F000ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_MRC_GBIF_QOS_CTRL) == 0x03D7D42Cull &&
                   A830_GPU_REG_PHYS(A8XX_GBIF_HALT) == 0x03D0F114ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_GENERAL_9) == 0x03D7E724ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_GENERAL_10) == 0x03D7E728ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_GENERAL_8) == 0x03D7E720ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_SYS_BUS_CONFIG) == 0x03D7D03Cull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_ICACHE_CONFIG) == 0x03D7D000ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_DCACHE_CONFIG) == 0x03D7D004ull, "B6 (2)");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_GMU2HOST_INTR_INFO) == 0x03D7E648ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AO_HOST_INTERRUPT_STATUS) == 0x03D8EC14ull, "B7");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_HFI_CTRL_INIT) == 0x03D7E618ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_HFI_CTRL_STATUS) == 0x03D7E600ull, "B8");
A830_STATIC_ASSERT(A830_RSCC_REG_PHYS(A8XX_RSCC_RSC_STATUS0_DRV0) == 0x03D50010ull, "RSCC sleep (ARCH 4.7.4)");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_HOST2GMU_INTR_SET) == 0x03D7E650ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_GFX_PWR_CLK_STATUS) == 0x03D7DFA0ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_GPU_CX_BUSY_MASK) == 0x03D8EC38ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_0) == 0x03D7F100ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_1) == 0x03D7F104ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_POWER_COUNTER_ENABLE) == 0x03D7F040ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_CGC_MODE_CNTL) == 0x03D8EC24ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_CGC_DELAY_CNTL) == 0x03D8EC28ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_CGC_HYST_CNTL) == 0x03D8EC2Cull, "OOB and GX confirmation (ARCH 4.7.8)");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_PWR_COL_KEEPALIVE) == 0x03D7DF90ull &&
                   A830_RSCC_REG_PHYS(A8XX_RSCC_TCS_DRV0_STATUS(0)) == 0x03D50D28ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AHB_FENCE_STATUS_CLR) == 0x03D8EC50ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AHB_FENCE_CTRL) == 0x03D8EC40ull &&
                   A830_GPU_REG_PHYS(A8XX_GBIF_HALT_ACK) == 0x03D0F118ull, "force off (ARCH 4.7.9)");
A830_STATIC_ASSERT(A8XX_RSCC_TCS_DRV0_STATUS(9) == 0x932u, "KGSL GEN8_RSCC_TCS9_DRV0_STATUS");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUAO_GPU_CX_BUSY_STATUS) == 0x03D8EC30ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_POWER_COUNTER_XOCLK_L_0) == 0x03D7F280ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_POWER_COUNTER_XOCLK_H_0) == 0x03D7F284ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AHB_FENCE_STATUS) == 0x03D8EC4Cull, "ARCH 4.9, 4.16");
/* CX_MISC（ARCH 4.4.2、4.7.8） */
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_CX_MISC_SW_FUSE_VALUE) == 0x03D9F000ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_SW_FUSE_FREQ_LIMIT_STATUS) == 0x03D9F014ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_TCM_RET_CNTL) == 0x03D9E0E4ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_AO_COUNTER_LO) == 0x03D9E200ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_AO_COUNTER_HI) == 0x03D9E204ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_CX_AHB_AON_CNTL) == 0x03D9E040ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_CX_AHB_HOST_CNTL) == 0x03D9E050ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_INT_CLEAR_CMD) == 0x03D9E0C4ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_INT_0_MASK) == 0x03D9E0CCull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_GFX_PWR_CLK_STATUS) == 0x03D9E20Cull, "CX_MISC physical addresses");
A830_STATIC_ASSERT(A830_CX_MISC_REG_BYTE(A8XX_CX_MISC_SW_FUSE_VALUE) == 0x1000u &&
                   A830_CX_MISC_REG_BYTE(A8XX_CX_MISC_TCM_RET_CNTL) == 0x0E4u, "Linux cx_mem offsets 0x400 and 0x39");
A830_STATIC_ASSERT(A830_GX_CFG_GDSCR_PHYS == A830_GX_GDSCR_PHYS + 4u, "GX CFG_GDSCR = GDSCR + 4 (ARCH 4.7.9 step 6)");
/* SMMU 地址（ARCH 4.5.2） */
A830_STATIC_ASSERT(A830_SMMU_PHYS + A830_SMMU_GR1 == 0x03DA1000ull && A830_SMMU_PHYS + A830_SMMU_GR0_SMR(0) == 0x03DA0800ull &&
                   A830_SMMU_PHYS + A830_SMMU_GR0_S2CR(0) == 0x03DA0C00ull, "SMMU global addresses");
A830_STATIC_ASSERT(A830_SMMU_GLOBAL_PAGES(A830_SMMU_IDR1_SM8750) == 32u &&
                   A830_SMMU_PHYS + A830_SMMU_CB_OFF(A830_SMMU_GLOBAL_PAGES(A830_SMMU_IDR1_SM8750), 0) == 0x03DC0000ull &&
                   A830_SMMU_PHYS + A830_SMMU_CB_OFF(A830_SMMU_GLOBAL_PAGES(A830_SMMU_IDR1_SM8750), 2) == 0x03DC2000ull,
                   "CB0 0x3DC0000, CB2 0x3DC2000");
A830_STATIC_ASSERT(A830_SMMU_IDR1_NUMCB(A830_SMMU_IDR1_SM8750) == 21u && A830_SMMU_IDR0_NUMSMRG(A830_SMMU_IDR0_SM8750) == 24u &&
                   (A830_SMMU_IDR0_SM8750 & (A830_SMMU_IDR0_S1TS | A830_SMMU_IDR0_SMS | A830_SMMU_IDR0_CTTW)) ==
                   (A830_SMMU_IDR0_S1TS | A830_SMMU_IDR0_SMS | A830_SMMU_IDR0_CTTW) &&
                   A830_SMMU_OAS_BITS(A830_SMMU_IDR2_OAS(A830_SMMU_IDR2_SM8750)) == 36u &&
                   A830_SMMU_OAS_BITS(A830_SMMU_IDR2_UBS(A830_SMMU_IDR2_SM8750)) == 48u &&
                   (A830_SMMU_IDR2_SM8750 & A830_SMMU_IDR2_PTFS_4K) != 0u &&
                   (A830_SMMU_IDR1_SM8750 & A830_SMMU_IDR1_PAGESIZE_64K) == 0u, "SM8750 SMMU ID registers (ARCH 4.5.1)");
/* SMMU 取值（ARCH 4.5.4） */
A830_STATIC_ASSERT(A830_SMMU_S2CR_FAULT_NSH == ((A830_SMMU_S2CR_TYPE_FAULT << 16) | A830_SMMU_S2CR_SHCFG_NSH), "S2CR fault");
A830_STATIC_ASSERT(A830_SMMU_S2CR_TRANS_NSH(2) == 0x302u && A830_SMMU_S2CR_TRANS_NSH(0) == 0x300u, "S2CR routes read back 0x302/0x300");
A830_STATIC_ASSERT(A830_SMMU_S2CR_TYPE(A830_SMMU_S2CR_BOOT_SM8750) == A830_SMMU_S2CR_TYPE_TRANS &&
                   A830_SMMU_S2CR_CBNDX(A830_SMMU_S2CR_BOOT_SM8750) == 24u &&
                   A830_SMMU_S2CR_PRIVCFG(A830_SMMU_S2CR_BOOT_SM8750) == 3u, "boot S2CR translate->CB24, PRIVCFG 3");
A830_STATIC_ASSERT(A830_SMMU_SMR(A830_SID_GMU, 0) == 0x80000005u && A830_SMMU_SMR(A830_SID_LPAC, 0) == 0x80000001u &&
                   A830_SMMU_SMR_COVERS(0x80000005u, 5u) && !A830_SMMU_SMR_COVERS(0x80000005u, 1u) &&
                   A830_SMMU_SMR_COVERS(A830_SMMU_SMR(0, 7), 5u) && !A830_SMMU_SMR_COVERS(0x00000005u, 5u), "SMR encoding and match");
A830_STATIC_ASSERT(A830_SMMU_CBAR_VALUE == (A830_SMMU_CBAR_TYPE_S1_TRANS_S2_BYPASS | A830_SMMU_CBAR_S1_MEMATTR_WB |
                                            A830_SMMU_CBAR_S1_BPSHCFG_NSH), "CBAR 0x1F300");
A830_STATIC_ASSERT(A830_SMMU_SCTLR_ENABLE == (A830_SMMU_SCTLR_M | A830_SMMU_SCTLR_TRE | A830_SMMU_SCTLR_AFE | A830_SMMU_SCTLR_CFRE |
                                              A830_SMMU_SCTLR_CFIE | A830_SMMU_SCTLR_HUPCF | A830_SMMU_SCTLR_ASIDPNE) &&
                   A830_SMMU_SCTLR_READBACK == (A830_SMMU_SCTLR_ENABLE & ~A830_SMMU_SCTLR_ASIDPNE), "SCTLR 0x1167, reads 0x167");
A830_STATIC_ASSERT(A830_SMMU_TCR2_VALUE == (A830_SMMU_TCR2_SEP_UPSTREAM | A830_SMMU_TCR2_AS | A830_SMMU_TCR2_PASIZE_36) &&
                   (A830_SMMU_TCR2_VALUE | A830_SMMU_TCR2_TBI0 | A830_SMMU_TCR2_TBI1) == 0x00038071u, "TCR2 0x38011, reads 0x38071");
A830_STATIC_ASSERT(A830_SMMU_TCR_CB0_VALUE == (A830_SMMU_TCR_T0SZ(32) | A830_SMMU_TCR_IRGN0(A830_SMMU_RGN_WBWA) |
                   A830_SMMU_TCR_ORGN0(A830_SMMU_RGN_WBWA) | A830_SMMU_TCR_SH0(A830_SMMU_SH_IS) | A830_SMMU_TCR_TG0_4K |
                   A830_SMMU_TCR_T1SZ(32) | A830_SMMU_TCR_EPD1 | A830_SMMU_TCR_IRGN1(A830_SMMU_RGN_WBWA) |
                   A830_SMMU_TCR_ORGN1(A830_SMMU_RGN_WBWA) | A830_SMMU_TCR_SH1(A830_SMMU_SH_IS) | A830_SMMU_TCR_TG1_4K),
                   "CB0 TCR 0xB5A03520");
A830_STATIC_ASSERT(A830_SMMU_TCR_CB2_VALUE == (A830_SMMU_TCR_T0SZ(32) | A830_SMMU_TCR_IRGN0(A830_SMMU_RGN_WBWA) |
                   A830_SMMU_TCR_ORGN0(A830_SMMU_RGN_WBWA) | A830_SMMU_TCR_SH0(A830_SMMU_SH_IS) | A830_SMMU_TCR_EPD1 |
                   A830_SMMU_TCR_TG1_4K), "CB2 TCR 0x80803520");
A830_STATIC_ASSERT(A830_SMMU_FSR_FAULT_MASK == (A830_SMMU_FSR_MULTI | A830_SMMU_FSR_SS | A830_SMMU_FSR_UUT | A830_SMMU_FSR_ASF |
                   A830_SMMU_FSR_TLBLKF | A830_SMMU_FSR_TLBMCF | A830_SMMU_FSR_EF | A830_SMMU_FSR_PF | A830_SMMU_FSR_AFF |
                   A830_SMMU_FSR_TF) && (0x400u & A830_SMMU_FSR_FAULT_MASK) == 0u, "FSR fault mask 0xC00001FE; 0x400 is format");
A830_STATIC_ASSERT(A830_SMMU_TTBR(A830_SMMU_ASID(A830_SMMU_CB_GPU), 0x987654000ull) == 0x0001000987654000ull &&
                   A830_SMMU_ASID(A830_SMMU_CB_GMU) == 3u, "TTBR = ASID<<48 | root; GPU ASID 1, GMU ASID 3");
A830_STATIC_ASSERT(A830_SMMU_TLBIVA_VALUE(0x20001000ull, 1u) == 0x0001000000020001ull, "TLBIVAL value = iova>>12 | ASID<<48");
A830_STATIC_ASSERT(A830_SMMU_APERTURE_ARG(0) == 0xFFFF0000u, "CP_SMMU_APERTURE x2 for CB0 (ARCH 4.4.1)");
/* PTE（ARCH 4.6.3） */
A830_STATIC_ASSERT(A830_PTE_USER_RW_NC == (A830_PTE_PAGE | A830_PTE_ATTRINDX(A830_SMMU_MAIR_IDX_NC) | A830_PTE_AP_EL0 | A830_PTE_SH_OUTER |
                   A830_PTE_AF | A830_PTE_NG | A830_PTE_PXN | A830_PTE_XN), "user RW NC");
A830_STATIC_ASSERT(A830_PTE_USER_RO_NC == (A830_PTE_USER_RW_NC | A830_PTE_AP_RDONLY), "user RO NC");
A830_STATIC_ASSERT(A830_PTE_KERNEL_RW_NC == (A830_PTE_USER_RW_NC & ~A830_PTE_AP_EL0) &&
                   A830_PTE_KERNEL_RO_NC == (A830_PTE_KERNEL_RW_NC | A830_PTE_AP_RDONLY), "kernel privileged NC");
A830_STATIC_ASSERT(A830_PTE_UCODE == (A830_PTE_USER_RO_NC & ~(A830_PTE_PXN | A830_PTE_XN)), "microcode: executable");
A830_STATIC_ASSERT(A830_PTE_COHERENT_RW == (A830_PTE_PAGE | A830_PTE_ATTRINDX(A830_SMMU_MAIR_IDX_WB) | A830_PTE_AP_EL0 |
                   A830_PTE_SH_INNER | A830_PTE_AF | A830_PTE_NG | A830_PTE_PXN | A830_PTE_XN) &&
                   A830_PTE_COHERENT_RO == (A830_PTE_COHERENT_RW | A830_PTE_AP_RDONLY), "coherent WB+IS");
/* 中断与 CP 取值（ARCH 4.8、4.12） */
A830_STATIC_ASSERT(A8XX_INT_MASK == (A8XX_RBBM_INT_0_CP_AHB_ERROR | A8XX_RBBM_INT_0_ATB_ASYNCFIFO_OVERFLOW | A8XX_RBBM_INT_0_GPC_ERROR |
                   A8XX_RBBM_INT_0_CP_SW | A8XX_RBBM_INT_0_CP_HW_ERROR | A8XX_RBBM_INT_0_PM4CPINTERRUPT |
                   A8XX_RBBM_INT_0_CP_RB_DONE_TS | A8XX_RBBM_INT_0_CP_CACHE_FLUSH_TS | A8XX_RBBM_INT_0_ATB_BUS_OVERFLOW |
                   A8XX_RBBM_INT_0_HANG_DETECT | A8XX_RBBM_INT_0_UCHE_OOB_ACCESS | A8XX_RBBM_INT_0_UCHE_TRAP |
                   A8XX_RBBM_INT_0_TSB_WRITE_ERROR | A8XX_RBBM_INT_0_SW_FUSE_VIOLATION), "A8XX_INT_MASK 0x33D283C2");
A830_STATIC_ASSERT(A8XX_INT_ERRORS == (A8XX_INT_MASK & ~(A8XX_RBBM_INT_0_PM4CPINTERRUPT | A8XX_RBBM_INT_0_CP_RB_DONE_TS |
                   A8XX_RBBM_INT_0_CP_CACHE_FLUSH_TS)), "error bits = mask minus normal events and the fence");
A830_STATIC_ASSERT(A830_INT_MASK_FENCE_ONLY == 0x00100000u && (A8XX_INT_FATAL & A8XX_INT_ERRORS) == A8XX_INT_FATAL, "ARCH 4.12.3");
A830_STATIC_ASSERT(A8XX_CP_GLOBAL_INT_HWFAULT(A8XX_PIPE_BR) == (1u << 0) && A8XX_CP_GLOBAL_INT_HWFAULT(A8XX_PIPE_DDE_BV) == (1u << 6) &&
                   A8XX_CP_GLOBAL_INT_SWFAULT(A8XX_PIPE_BR) == (1u << 16) && A8XX_CP_GLOBAL_INT_SWFAULT(A8XX_PIPE_DDE_BV) == (1u << 22) &&
                   A830_CP_INTERRUPT_STATUS_MASK_GLOBAL_VALUE == (0x7Fu | (0x7Fu << 16)), "HW and SW fault bits of BR..DDE_BV");
A830_STATIC_ASSERT(A830_CP_INTERRUPT_STATUS_MASK_PIPE_VALUE == (0x7Fu | (0x3Fu << 8) | (1u << 19) | (0x3Fu << 21)),
                   "pipe interrupt mask 0x07E83F7F");
A830_STATIC_ASSERT(A830_CP_HW_FAULT_STATUS_MASK_PIPE_VALUE == (0x7Fu | (7u << 8)), "pipe HW fault mask 0x77F");
A830_STATIC_ASSERT(A830_CP_APRIV_VALUE == (A8XX_CP_APRIV_ICACHE | A8XX_CP_APRIV_RBFETCH | A8XX_CP_APRIV_RBPRIVLEVEL |
                   A8XX_CP_APRIV_RBRPWB) && A830_CP_APRIV_BR_VALUE == (A830_CP_APRIV_VALUE | A8XX_CP_APRIV_CDREAD |
                   A8XX_CP_APRIV_CDWRITE), "APRIV BR 0x6F, others 0x0F (ARCH 4.6.2, 4.8 step 15)");
A830_STATIC_ASSERT(A830_CP_PROTECT_CNTL_VALUE == (A8XX_CP_PROTECT_CNTL_ACCESS_PROT_EN | A8XX_CP_PROTECT_CNTL_ACCESS_FAULT_ON_VIOL_EN |
                   A8XX_CP_PROTECT_CNTL_LAST_SPAN_INF_RANGE | A8XX_CP_PROTECT_CNTL_HALT_SQE_RANGE), "CP_PROTECT_CNTL 0xFFFF000B");
A830_STATIC_ASSERT(A8XX_CP_PROTECT_REG(0x27C02u, 0u, 1) == A830_CP_PROTECT_LAST_VALUE, "last protect entry 0x80027C02");
A830_STATIC_ASSERT(A8XX_CP_APERTURE_CNTL_HOST_PIPE(A8XX_PIPE_BR) == 0x1000u && A8XX_CP_APERTURE_CNTL_HOST_PIPE(A8XX_PIPE_DDE_BV) == 0x7000u,
                   "aperture = pipe << 12 (ARCH 4.8)");
A830_STATIC_ASSERT(A830_CP_RB_CNTL_VALUE == (A8XX_CP_RB_CNTL_BUFSZ(12) | A8XX_CP_RB_CNTL_BLKSZ(2)) &&
                   (1u << 12) * 8u == A830_RING_BYTES && (1u << 2) * 8u == A830_RING_BLOCK_BYTES, "CP_RB_CNTL 0x20C for 32 KiB");
A830_STATIC_ASSERT(A830_CP_ME_INIT_FEATURES == (A830_CP_ME_INIT_MULTI_CONTEXT | A830_CP_ME_INIT_ERROR_DETECTION |
                   A830_CP_ME_INIT_DEFAULT_RESET | A830_CP_ME_INIT_NO_PERFCTR_SAVE | A830_CP_ME_INIT_PWRUP_LIST) &&
                   A830_CP_THREAD_CONTROL_INIT == 0x08000000u && A830_CP_INIT_RING_DWORDS == 2u + 1u + A830_CP_ME_INIT_DWORDS,
                   "CP_ME_INIT payload (ARCH 4.9)");
A830_STATIC_ASSERT(A830_FENCE_EVENT == (A8XX_EVENT_CACHE_CLEAN | A8XX_CP_EVENT_WRITE7_WRITE_ENABLED) &&
                   A830_FENCE_EVENT_IRQ == (A830_FENCE_EVENT | A8XX_CP_EVENT_WRITE7_IRQ), "fence events (ARCH 4.10)");
A830_STATIC_ASSERT(A830_RBBM_INTERFACE_HANG_INT_CNTL_VALUE == (A8XX_RBBM_INTERFACE_HANG_INT_CNTL_EN | A830_HANG_DETECT_CYCLES) &&
                   A830_RBBM_SLICE_INTERFACE_HANG_INT_CNTL_VALUE == A8XX_RBBM_INTERFACE_HANG_INT_CNTL_EN, "hang detect (ARCH 4.8 step 11)");
/* UCHE/UBWC/GBIF（ARCH 4.8、4.14、4.15） */
A830_STATIC_ASSERT(A830_GMEM_BASE == 0x4000000ull && A830_GMEM_BASE % 0x4000000ull == 0u &&
                   A830_GMEM_BASE + A830_GMEM_BYTES <= A830_GPU_VA_CLIENT_BASE, "GMEM window 0x4000000, 12 MiB");
A830_STATIC_ASSERT(A830_UCHE_CLIENT_PF_VALUE == ((1u << 7) | 1u), "UCHE_CLIENT_PF 0x81");
A830_STATIC_ASSERT(A830_UBWC_HBB == 3u && A830_GRAS_NC_MODE_CNTL_VALUE == (A830_UBWC_HBB << 5) &&
                   A830_RB_CCU_NC_MODE_CNTL_VALUE == ((A830_UBWC_HBB_HI << 3) | (A830_UBWC_HBB_LO << 1)) &&
                   A830_RB_CMP_NC_MODE_CNTL_VALUE == ((A830_UBWC_MODE_TAG << 15) | (A830_UBWC_RGB565_PREDICATOR << 2) |
                                                      (A830_UBWC_AMSBC << 1)) &&
                   A830_SP_NC_MODE_CNTL_VALUE == ((A830_UBWC_HBB_HI << 10) | (A830_UBWC_UAVFLAGPRD_INV << 4) | (A830_UBWC_HBB_LO << 1)) &&
                   A830_TPL1_NC_MODE_CNTL_VALUE == ((A830_UBWC_HBB_HI << 4) | (A830_UBWC_HBB_LO << 1)), "UBWC NC_MODE values (ARCH 4.8 step 7)");
A830_STATIC_ASSERT(A8XX_GBIF_SCACHE_CNTL1_SCID(SM8750_LLCC_SCID_GPU) == A830_GBIF_SCACHE_CNTL1_SCID9 &&
                   A8XX_GBIF_SCACHE_CNTL0_SCID(SM8750_LLCC_SCID_GPU) == A830_GBIF_SCACHE_CNTL0_SCID9, "GBIF_SCACHE for SCID 9 (ARCH 4.8 step 9a)");
A830_STATIC_ASSERT(SM8750_LLCC_ATTR3_MAX_CAP(SM8750_LLCC_GPU_MAX_CAP_KIB, 4u) == SM8750_LLCC_ATTR3_GPU_VALUE &&
                   SM8750_LLCC_ATTR3_MAX_CAP(SM8750_LLCC_GPUHTW_MAX_CAP_KIB, 4u) == SM8750_LLCC_ATTR3_GPUHTW_VALUE &&
                   SM8750_LLCC_ATTR2_GPU_VALUE == (SM8750_LLCC_ATTR2_FIXED_SIZE | SM8750_LLCC_ATTR2_PRIORITY(1)) &&
                   SM8750_LLCC_BCAST_OR_PHYS + SM8750_LLCC_V6_ATTR0(SM8750_LLCC_SCID_GPU) == 0x26841240ull,
                   "LLCC slice attributes (ARCH 4.15)");
/* GMU 取值（ARCH 4.7） */
A830_STATIC_ASSERT(A830_GMU2HOST_IRQ_CLEAR == (A830_GMU2HOST_SIDEMSGQ | A830_GMU2HOST_DBGQ | A830_GMU2HOST_CM3_FAULT |
                   A830_GMU2HOST_CM3_FAULT_LINUX) && A830_GMU2HOST_MASK_RUN == (uint32_t)~A830_GMU2HOST_IRQ_CLEAR,
                   "GMU2HOST mask 0xFF7F7FF9 opens exactly the bits 336 clears (ARCH 4.7.3 B2, 4.12.3)");
A830_STATIC_ASSERT((A830_GMU2HOST_IRQ_CLEAR & A830_GMU2HOST_OOB_MASK) == A830_GMU2HOST_CM3_FAULT_LINUX &&
                   (A830_GMU2HOST_IRQ_CLEAR & A830_OOB_GPU_ACK) == 0u, "336 never clears the OOB ack bit31");
A830_STATIC_ASSERT(A830_GMU_AO_MASK_RUN == (uint32_t)~(A830_GMU_AO_WDOG_BITE | A830_GMU_AO_FENCE_ERR | A830_GMU_AO_HOST_AHB_BUS_ERR),
                   "AO mask 0xFFFFFFD6");
A830_STATIC_ASSERT(A830_OOB_SET(A830_OOB_REQ_GPU) == A830_OOB_GPU_SET && A830_OOB_ACK(A830_OOB_REQ_GPU) == A830_OOB_GPU_ACK &&
                   A830_OOB_CLEAR(A830_OOB_REQ_GPU) == A830_OOB_GPU_CLEAR && A830_OOB_SET(A830_OOB_REQ_PERFCNTR) == A830_OOB_PERFCNTR_SET &&
                   A830_OOB_ACK(A830_OOB_REQ_PERFCNTR) == A830_OOB_PERFCNTR_ACK &&
                   A830_OOB_CLEAR(A830_OOB_REQ_PERFCNTR) == A830_OOB_PERFCNTR_CLEAR, "OOB bits (ARCH 4.7.8)");
A830_STATIC_ASSERT(A830_AHB_FENCE_RANGE(0x8A0u) == A830_AHB_FENCE_RANGE_KGSL && A830_AHB_FENCE_RANGE(0x8C0u) == A830_AHB_FENCE_RANGE_LINUX,
                   "AHB fence range (ARCH 1.3 #12)");
A830_STATIC_ASSERT(A830_GMU_LOG_CFG(A830_GMU_VA_LOG, A830_GMU_LOG_BYTES) == 0x60004003u, "GENERAL_8 = 0x60004003 (ARCH 4.7.2)");
A830_STATIC_ASSERT(A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_OFF == (A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_GDSC_OFF |
                   A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_CLK_OFF), "GX on = [1:0] == 0");
A830_STATIC_ASSERT((A830_GMU_FW_INIT_READY & ~A830_GMU_FW_INIT_MASK) == 0u && (A830_GMU_FW_INIT_NMI_MASK & A830_GMU_FW_INIT_MASK) == 0u &&
                   (A830_GMU_CM3_CFG_VALUE & A830_GMU_CM3_CFG_NMI) == 0u, "init result fields; CM3_CFG NMI bit clear");
A830_STATIC_ASSERT(A830_GMU_VER_MAJOR(A830_GMU_HFI_VERSION) == 2u && A830_GMU_VER_MINOR(A830_GMU_HFI_VERSION) == 7u &&
                   A830_GMU_VER_STEP(A830_GMU_HFI_VERSION) == 1u && A830_GMU_VER_MINOR(A830_GMU_CORE_FW_VERSION) == 1u &&
                   A830_GMU_VER_STEP(A830_GMU_CORE_FW_VERSION) == 25u && A830_GMU_CORE_FW_VERSION > A830_GMU_CORE_NEW_INIT_AFTER &&
                   A830_GMU_HFI_VERSION >= A830_GMU_HFI_TABLE_FORMAT_MIN &&
                   A830_GMU_VER_MINOR(A830_GMU_HFI_VERSION) > A830_GMU_HFI_V5_MINOR_ABOVE, "firmware versions (ARCH 4.7.3 B5)");
A830_STATIC_ASSERT(A830_GMU_VA_ITCM + A830_GMU_ITCM_BYTES == 0x4000u && A830_GMU_VA_DTCM + A830_GMU_DTCM_BYTES == 0x10008000u &&
                   A830_GMU_ITCM_BYTES == A8XX_GMU_TCM_DWORDS * 4u && A8XX_GMU_CM3_DTCM_START - A8XX_GMU_CM3_ITCM_START == A8XX_GMU_TCM_DWORDS &&
                   A830_GMU_VA_PERSIST + A830_GMU_PERSIST_BYTES == A830_GMU_VA_LOG &&
                   A830_GMU_VA_LOG + A830_GMU_LOG_BYTES == A830_GMU_VA_HFI, "GMU VA layout (ARCH 4.7.2)");
/* HFI（ARCH 4.7.5–4.7.6） */
A830_STATIC_ASSERT(A830_HFI_PERF_TABLE_DWORDS(12u, 3u) == 49u &&
                   A830_HFI_HDR(A830_HFI_H2F_TABLE, A830_HFI_MSG_CMD, 49u, 1u) == 0x0010310Fu, "M1 header 0x0010310F");
A830_STATIC_ASSERT(A830_HFI_BW_TABLE_DWORDS == 1u + 5u + A830_HFI_BW_MAX_CNOC_CMDS + A830_HFI_BW_MAX_CNOC_LEVELS * A830_HFI_BW_MAX_CNOC_CMDS +
                   A830_HFI_BW_MAX_DDR_CMDS + A830_HFI_BW_MAX_LEVELS * A830_HFI_BW_MAX_DDR_CMDS &&
                   A830_HFI_HDR(A830_HFI_H2F_BW_VOTE_TBL, A830_HFI_MSG_CMD, A830_HFI_BW_TABLE_DWORDS, 2u) == 0x0020A003u,
                   "M2 header 0x0020A003");
A830_STATIC_ASSERT((A830_HFI_HDR(A830_HFI_H2F_FEATURE_CTRL, 0u, A830_HFI_FEATURE_CTRL_DWORDS, 0u) == 0x40Bu) &&
                   (A830_HFI_HDR(A830_HFI_H2F_CORE_FW_START, 0u, A830_HFI_CORE_FW_START_DWORDS, 0u) == 0x20Eu) &&
                   (A830_HFI_HDR(A830_HFI_H2F_GET_VALUE, 0u, A830_HFI_GET_VALUE_DWORDS, 0u) == 0x30Cu) &&
                   (A830_HFI_HDR(A830_HFI_H2F_START, 0u, A830_HFI_START_DWORDS, 0u) == 0x10Au) &&
                   (A830_HFI_HDR(A830_HFI_H2F_GX_BW_PERF_VOTE, 0u, A830_HFI_GX_BW_PERF_VOTE_DWORDS, 0u) == 0x41Eu),
                   "M5/M6/M7/M8/M9 headers");
A830_STATIC_ASSERT(A830_HFI_ACD_TABLE_DWORDS == 5u + 32u && A830_HFI_ACD_ENABLE_BY_LEVEL == (((1u << 12) - 1u) & ~((1u << 4) - 1u)),
                   "ACD table 37 dwords, levels 4..11");
A830_STATIC_ASSERT(A830_HFI_QTBL_SIZE_BYTES == (A830_HFI_QTBL_HDR_DWORDS + A830_HFI_QUEUE_COUNT * A830_HFI_QHDR_DWORDS) * 4u &&
                   A830_HFI_QUEUE_TYPE(A830_HFI_QUEUE_PRIORITY, A830_HFI_QUEUE_ID_DBG) == 0xA02u &&
                   A830_HFI_QUEUE_OFFSET(A830_HFI_QUEUE_ID_DBG) + A830_HFI_QUEUE_DWORDS * 4u == A830_GMU_HFI_BYTES,
                   "HFI queue table fits the 16 KiB HFI region");
A830_STATIC_ASSERT(A830_HFI_IFPC_HYSTERESIS == A830_XO_HZ / 1000u * 300u / 1000u, "IFPC hysteresis = 300 us of XO");
/* RPMh 与 SCM（ARCH 4.3.2、4.4.1、4.7.7） */
A830_STATIC_ASSERT(A830_CN0_VOTE_ON == A830_BCM_TCS_CMD(1, 1, 0, 1) && A830_CN0_VOTE_OFF == A830_BCM_TCS_CMD(1, 0, 0, 0),
                   "CN0 votes 0x60000001 / 0x40000000");
A830_STATIC_ASSERT(A830_DEP_VOTE(A830_DEP_CX_NONE, 3u) == 0xFFFFC3FFu && A830_DEP_VOTE_LINUX(A830_DEP_CX_NONE, 3u) == 0x0FFFC3FFu,
                   "dependency vote, KGSL and Linux forms");
A830_STATIC_ASSERT(A830_ARC_VOTE(2u, 1u, 0x80u) == 0x00800102u, "ARC vote = vlvl<<16 | sec<<8 | pri");
A830_STATIC_ASSERT(A830_SCM_GPU_INIT_REQ == (A830_SCM_GPU_REQ_ALWAYS_EN | A830_SCM_GPU_REQ_TSENSE_EN), "GPU_INIT_REGS x2 = 0x9");
/* GPU VA 与固件（ARCH 4.6.2、4.9、4.11） */
A830_STATIC_ASSERT(A830_SQE_IMAGE_BYTES == 0x1B510u && A830_SQE_IMAGE_BYTES <= A830_GPU_VA_SQE_BYTES &&
                   A830_AQE_IMAGE_BYTES == 0x62F8u && A830_AQE_IMAGE_BYTES <= A830_GPU_VA_AQE_BYTES, "microcode fits its VA");
A830_STATIC_ASSERT(A830_GPU_VA_SQE + A830_GPU_VA_SQE_BYTES <= A830_GPU_VA_AQE && A830_GPU_VA_AQE + A830_GPU_VA_AQE_BYTES <= A830_GPU_VA_RING &&
                   A830_GPU_VA_RING % A830_GPU_VA_RING_BYTES == 0u && A830_GPU_VA_RING + A830_GPU_VA_RING_BYTES <= A830_GPU_VA_MEMPTRS &&
                   A830_GPU_VA_PWRUP == A830_GPU_VA_MEMPTRS + A830_GPU_VA_KERNEL_PAGE_BYTES &&
                   A830_GPU_VA_SCRATCH == A830_GPU_VA_PWRUP + A830_GPU_VA_KERNEL_PAGE_BYTES &&
                   A830_GPU_VA_SCRATCH + A830_GPU_VA_KERNEL_PAGE_BYTES <= A830_GPU_VA_GMEM, "CB0 kernel layout");
A830_STATIC_ASSERT(A830_GPU_VA_UCHE_TRAP >= 0x100000000ull && A830_GPU_VA_CLIENT_END_4G == 0x100000000ull, "trap beyond 32-bit input");
A830_STATIC_ASSERT(A830_GPU_VA_UCHE_TRAP >= A830_GPU_VA_CLIENT_END_16G && A830_GPU_VA_CLIENT_END_16G == 0x400000000ull,
                   "trap beyond the 34-bit input of pagani-gpu-va=16");
A830_STATIC_ASSERT(A830_ZAP_FW_FILE_BYTES == 0x2F38u && A830_ZAP_METADATA_BYTES == 0x94u + (0x2F38u - 0x2000u) &&
                   A830_ZAP_METADATA_BYTES <= 0x1000u && A830_ZAP_MEM_SETUP_BYTES <= A830_ZAP_BYTES, "ZAP image (ARCH 4.11)");
A830_STATIC_ASSERT(A830_MEMPTRS_BV_RPTR == 8u && A830_MEMPTRS_BV_FENCE == 12u, "memptrs layout (ARCH 4.13.1)");
/* DPU 与面板（ARCH 5.3.3–5.3.4） */
A830_STATIC_ASSERT(SM8750_MDP_PHYS + SM8750_MDP_INTF1 == 0x0AE36000ull && SM8750_MDP_PHYS + SM8750_MDP_CTL(0) == 0x0AE16000ull &&
                   SM8750_MDP_PHYS + SM8750_MDP_SSPP_VIG(0) == 0x0AE05000ull && SM8750_MDP_PHYS + SM8750_MDP_SSPP_DMA(5) == 0x0AE2F000ull &&
                   SM8750_MDP_PHYS + SM8750_MDP_INTF1_INTR_EN == 0x0AE361C0ull &&
                   SM8750_MDP_PHYS + SM8750_MDP_INTF1_TEAR_INTR_CLEAR == 0x0AE36808ull, "DPU addresses");
A830_STATIC_ASSERT(PKX110_PANEL_FRAME_BYTES == 0xC3F000u && PKX110_SCANOUT_BUF(2) == 0xFE07E000ull &&
                   PKX110_SCANOUT_BUF(3) <= PKX110_SPLASH_PHYS + PKX110_SPLASH_BYTES, "three scanout buffers fit the splash region");

/* ===================================================================================================================
 * 21. 集成时并入的补充（各模块实现时在本地“A830Regs.h additions”块里补的事实，集成步骤统一移到这里）
 *     来源同上：[MESA] a8xx_regs.txt / adreno_pm4.xml / a6xx_enums.xml，[KGSL] gen8_reg.h、adreno_hfi.h，
 *     [LNX] a8xx_gpu.c、a6xx_gmu.c、qcom_aoss.c。寄存器偏移已加进 tests/test_a830regs.c 的 Mesa 逐项比对。
 * =================================================================================================================== */
/* RBBM 状态与 SECVID（GX）[MESA][KGSL GEN8_RBBM_SECVID_TSB_STATUS_LO/HI] */
#define A8XX_RBBM_GFX_STATUS1           0x00016u
#define A8XX_RBBM_LPAC_STATUS           0x00018u
#define A8XX_RBBM_GFX_BR_STATUS         0x0001Au
#define A8XX_RBBM_GFX_BV_STATUS         0x0001Cu
#define A8XX_RBBM_MISC_STATUS           0x0001Eu
#define A8XX_RBBM_MISC_STATUS_SMMU_STALLED_ON_FAULT (1u << 0)   /* 挂死时 SMMU 正 stall：不判挂死（Linux） */
#define A8XX_RBBM_SECVID_TSB_STATUS     0x0FC00u       /* reg64：TSB 写错误地址 */
#define A8XX_RBBM_SECVID_TSB_STATUS_HI  0x0FC01u       /* [16:0] 地址 48:32，[31:23] MID */
/* CP 故障与恢复 [LNX a8xx_recover、a8xx_cp_hw_err_irq][KGSL CP_SW_*] */
#define A830_CP_SQE_CNTL_HALT           0x00000003u    /* 恢复：GX 在电时停 SQE */
#define A8XX_CP_SQE_STAT_PC             0u             /* CP_SQE_STAT_ADDR_PIPE 下标 0：SQE PC */
#define A8XX_CP_SQE_STAT_OPCODE         1u             /* 下标 1：出错的操作码 */
#define A8XX_CP_SW_FAULT_OPCODE_ERROR   (1u << 8)      /* CP_INTERRUPT_STATUS_PIPE */
#define A8XX_CP_SW_FAULT_REG_PROTECTION (1u << 10)
#define A8XX_GBIF_CX_CONFIG_CLOCK_GATING (1u << 0)     /* GMU 启动时置位；HWCG 关时清（Linux） */
/* GMU 冷启动与中断接线 [LNX a6xx_gmu_start][ARCH 4.7.9、4.12.1] */
#define A830_GMU_LEGACY_INIT_DONE       0xBABEFACEu    /* 核版本 ≤ 0x20010004 的 CM3_FW_INIT_RESULT */
#define A830_SPI_LEVEL_READBACK         0xA003u        /* armcpu_spi_attach 读回：电平、Group1、使能、优先级 0xA0 */
#define A830_SPI_READBACK_MASK          0xFF07u
#define A830_AHB_FENCE_POLLS            100u           /* IFPC：AHB_FENCE_CTRL 轮询次数，间隔 1 µs [KGSL gen8_irq_poll_fence] */
/* HFI 布局 [KGSL adreno_hfi.h][ARCH 0.3、4.7.5] */
#define A830_HFI_KGSL_QTBL_HEADERS      17u            /* KGSL HFI_QUEUE_HDR_MAX：848 = ALIGN(24 + 17×48, 16) */
#define A830_HFI_KGSL_DBG_PRIORITY      40u            /* KGSL HFI_DBG_PRI（Linux 布局三条队列都是 10） */
#define A830_HFI_MAX_PAYLOAD            254u           /* 头的 size 字段 8 位：含头 255 dword */
/* hfi_bwtable_cmd 的 dword 下标（头 = 0）与 ACD 表 [KGSL adreno_hfi.h、gen8_gmu_acd_probe] */
#define A830_HFI_BW_LEVEL_NUM           1u
#define A830_HFI_BW_CNOC_CMDS           2u
#define A830_HFI_BW_DDR_CMDS            3u
#define A830_HFI_BW_CNOC_WAIT           4u
#define A830_HFI_BW_DDR_WAIT            5u
#define A830_HFI_BW_CNOC_ADDRS          6u                                                        /* [6] */
#define A830_HFI_BW_CNOC_DATA           (A830_HFI_BW_CNOC_ADDRS + A830_HFI_BW_MAX_CNOC_CMDS)      /* [2][6] */
#define A830_HFI_BW_DDR_ADDRS           (A830_HFI_BW_CNOC_DATA + A830_HFI_BW_MAX_CNOC_LEVELS * A830_HFI_BW_MAX_CNOC_CMDS)  /* [8] */
#define A830_HFI_BW_DDR_DATA            (A830_HFI_BW_DDR_ADDRS + A830_HFI_BW_MAX_DDR_CMDS)        /* [16][8] */
#define A830_HFI_ACD_VERSION_IDX        1u
#define A830_HFI_ACD_ENABLE_IDX         2u
#define A830_HFI_ACD_STRIDE_IDX         3u
#define A830_HFI_ACD_LEVELS_IDX         4u
#define A830_HFI_ACD_DATA_IDX           5u
#define A830_HFI_ACD_TABLE_VERSION      1u
#define A830_HFI_ACD_TABLE_STRIDE       1u
/* AOSS QMP 描述符的其余偏移与链路状态 [LNX qcom_aoss.c]；平台层 Sm8750AossQmp.h 自带同值枚举，测试逐项比对 */
#define SM8750_AOSS_QMP_DESC_FEATURES   0x08u
#define SM8750_AOSS_QMP_UCORE_LINK_STATE 0x0Cu
#define SM8750_AOSS_QMP_UCORE_LINK_STATE_ACK 0x10u
#define SM8750_AOSS_QMP_UCORE_CH_STATE  0x14u
#define SM8750_AOSS_QMP_UCORE_CH_STATE_ACK 0x18u
#define SM8750_AOSS_QMP_UCORE_MBOX_SIZE 0x1Cu
#define SM8750_AOSS_QMP_UCORE_MBOX_OFFSET 0x20u
#define SM8750_AOSS_QMP_MCORE_LINK_STATE 0x24u
#define SM8750_AOSS_QMP_MCORE_LINK_STATE_ACK 0x28u
#define SM8750_AOSS_QMP_MCORE_CH_STATE  0x2Cu
#define SM8750_AOSS_QMP_MCORE_CH_STATE_ACK 0x30u
#define SM8750_AOSS_QMP_STATE_UP        0x0000FFFFu
#define SM8750_AOSS_QMP_STATE_DOWN      0xFFFF0000u
/* S8 V9c：A8XX 2D 引擎（A2D）实心填充，照 Turnip r2d 路径（tu_clear_blit.cc）[MESA a8xx_regs.txt、adreno_pm4.xml] */
#define A8XX_PM4_CP_WAIT_MEM_WRITES     0x12u
#define A8XX_PM4_CP_BLIT                0x2Cu          /* 负载：OP [3:0] */
#define A8XX_CP_BLIT_OP_SCALE           3u
#define A8XX_EVENT_CCU_CLEAN_COLOR      0x21u          /* vgt_event_type（A7XX 起） */
#define A8XX_GRAS_A2D_BLT_CNTL          0x08500u
#define A8XX_GRAS_A2D_DEST_TL           0x08505u       /* a6xx_reg_xy：X [13:0]，Y [29:16] */
#define A8XX_GRAS_A2D_DEST_BR           0x08506u
#define A8XX_RB_CCU_CACHE_CNTL          0x088E5u       /* COLOR_OFFSET [13:0]>>12、COLOR_CACHE_SIZE [15:14]、DEPTH_OFFSET [29:16]>>12、DEPTH_CACHE_SIZE [31:30] */
#define A8XX_RB_A2D_BLT_CNTL            0x08C00u
#define A8XX_RB_A2D_PIXEL_CNTL          0x08C01u
#define A8XX_RB_A2D_DEST_BUFFER_INFO    0x08C17u       /* COLOR_FORMAT [7:0]、TILE_MODE [9:8]、COLOR_SWAP [11:10] */
#define A8XX_RB_A2D_DEST_BUFFER_BASE    0x08C18u       /* reg64，64 字节对齐 */
#define A8XX_RB_A2D_DEST_BUFFER_PITCH   0x08C1Au       /* 字节 >> 6；单行缓冲为 0 */
#define A8XX_RB_A2D_CLEAR_COLOR_DW0     0x08C2Cu       /* DW0..DW3 */
#define A8XX_SP_A2D_OUTPUT_INFO         0x0A9BFu       /* HALF [0]、IFMT_TYPE [2:1]、COLOR_FORMAT [10:3]、SRGB [11]、MASK [15:12] */
#define A8XX_TPL1_A2D_BLT_CNTL          0x0B2D2u       /* RAW_COPY [0]、TYPE [31:29] */
#define A8XX_FMT6_32_UINT               0x4Bu          /* a6xx_enums.xml */
#define A8XX_R2D_INT32                  7u
#define A8XX_OUTPUT_IFMT_2D_UINT        2u
#define A8XX_TEX_2D                     1u
#define A8XX_A2D_BLT_CNTL(fmt, ifmt)    ((1u << 7) | (((uint32_t)(fmt) & 0xFFu) << 8) | (0xFu << 20) | (((uint32_t)(ifmt) & 7u) << 24))
#define A8XX_SP_A2D_OUTPUT_INFO_VALUE(type, fmt) ((((uint32_t)(type) & 3u) << 1) | (((uint32_t)(fmt) & 0xFFu) << 3) | (0xFu << 12))
#define A8XX_TPL1_A2D_BLT_CNTL_TYPE(t)  (((uint32_t)(t) & 7u) << 29)
#define A8XX_REG_XY(x, y)               (((uint32_t)(x) & 0x3FFFu) | (((uint32_t)(y) & 0x3FFFu) << 16))
/* A830 sysmem 的 CCU 布局（Mesa fd6_calc_gmem_cache_offsets，A830：6 个 CCU、12 MiB GMEM）：深度 0x870000、颜色 0x9F0000 */
#define A830_CCU_SYSMEM_DEPTH_OFFSET    0x00870000u
#define A830_CCU_SYSMEM_COLOR_OFFSET    0x009F0000u
#define A830_RB_CCU_CACHE_CNTL_SYSMEM   ((A830_CCU_SYSMEM_COLOR_OFFSET >> 12) | ((A830_CCU_SYSMEM_DEPTH_OFFSET >> 12) << 16))

A830_STATIC_ASSERT(A830_RB_CCU_CACHE_CNTL_SYSMEM == 0x087009F0u, "A8XX RB_CCU_CACHE_CNTL for sysmem");
A830_STATIC_ASSERT(A8XX_A2D_BLT_CNTL(A8XX_FMT6_32_UINT, A8XX_R2D_INT32) == 0x07F04B80u, "A2D_BLT_CNTL: solid R32_UINT, mask 0xf");
A830_STATIC_ASSERT(A830_HFI_BW_DDR_DATA + A830_HFI_BW_MAX_LEVELS * A830_HFI_BW_MAX_DDR_CMDS == A830_HFI_BW_TABLE_DWORDS,
                   "hfi_bwtable_cmd field indexes span the 160-dword table");
A830_STATIC_ASSERT(A830_HFI_KGSL_QUEUE_OFFSET(0) == ((24u + A830_HFI_KGSL_QTBL_HEADERS * 48u + 15u) & ~15u),
                   "KGSL queue table: 17 headers before the first queue");
A830_STATIC_ASSERT(A8XX_CP_SW_FAULT_OPCODE_ERROR == (1u << 8) && A8XX_RBBM_MISC_STATUS == 0x1Eu, "CP/RBBM fault bits");

#endif /* A830_REGS_H */

/* SPDX-License-Identifier: MIT */

#include <stdint.h>
/* Pinned registers inlined above. */
/* Diagnostic-only state machine, not yet bound to the running kernel.
 * Pinned MIT A830Gmu::oobSet/oobClear/waitGxOn/forceOff supply the ordering.
 * A ready hook must prove HFI six-ACK readiness, owned streams/backing and
 * thread admission. A quiet hook must prove CM3 reset, GBIF halt and TCS idle.
 * retain_rails requests safe shared top gfx/gmxc votes through the common
 * RPMh journal. Its effective requests remain until reset: there is no
 * guessed "off"/previous-vote replay. It must not free a failed transaction.
 * Any uncertainty after admission permanently retains this lease.
 * Caller must close mappings only after Stopped, then call Finish.
 */
#define A6GX_AT(dw) (0x3d00000u+4u*(uint32_t)(dw))
typedef struct {
 uint32_t phase,step,code,armed,offset,value,denied,reads,writes,polls;
 uint32_t before_info,ack,ack_us,gx_status,gx_on_us,requested,request_cleared;
 uint32_t ready,quiet,rails_retained,gdscr_before,gdscr_after,cfg_after;
 uint32_t collapse_us,stopped,finished,quarantines;
 uint32_t ack_received;
 uint32_t hold_oob,held_oob;
} Ace6GxLease;
typedef struct {
 void *cookie;
 int (*ready)(void *);int (*quiet)(void *);int (*retain_rails)(void *);
 int (*read)(void *,uint32_t,uint32_t *);
 int (*write)(void *,uint32_t,uint32_t);
 uint64_t (*now)(void *);int (*delay)(void *,uint32_t);
} Ace6GxOps;
static __attribute__((unused)) inline int Ace6GxCanReturn(const Ace6GxLease *s)
{uint32_t p=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);return (p==0||p==2)&&!s->armed;}
static __attribute__((unused)) inline int Ace6GxPrepareReturn(Ace6GxLease *s)
{uint32_t p=0;return (__atomic_compare_exchange_n(&s->phase,&p,2,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)||p==2)&&!s->armed;}
static __attribute__((unused)) inline int Ace6GxReadAllowed(uint32_t at)
{return at==A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_INFO)||at==A6GX_AT(A8XX_GMUCX_GFX_PWR_CLK_STATUS)||
 at==A830_GX_GDSCR_PHYS||at==A830_GX_CFG_GDSCR_PHYS;}
static __attribute__((unused)) inline int Ace6GxWriteAllowed(const Ace6GxLease *s,uint32_t at,uint32_t value)
{
 if(s->phase!=1||!s->armed||at!=s->offset||value!=s->value)return 0;
 if(at==A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_CLR))
  return value==A830_OOB_GPU_ACK&&(s->step==10||s->step==13);
 if(at==A6GX_AT(A8XX_GMUCX_HOST2GMU_INTR_SET))
  return (s->step==11&&value==A830_OOB_GPU_SET&&s->ready)||
         (s->step==15&&value==A830_OOB_GPU_CLEAR&&s->requested);
 return at==A830_GX_GDSCR_PHYS&&s->step==22&&s->quiet&&s->rails_retained&&
  s->gdscr_before!=UINT32_MAX&&value==(s->gdscr_before|SM8750_GDSC_SW_COLLAPSE);
}
static __attribute__((unused)) inline int Ace6GxBad(Ace6GxLease *s,uint32_t code)
{s->code=code;s->quarantines++;__atomic_store_n(&s->phase,4,__ATOMIC_RELEASE);return -1;}
static __attribute__((unused)) inline int Ace6GxRead(const Ace6GxOps *o,Ace6GxLease *s,uint32_t at,uint32_t *v)
{if(!Ace6GxReadAllowed(at)){s->denied++;return -1;}s->reads++;*v=UINT32_MAX;return o->read(o->cookie,at,v)||*v==UINT32_MAX?-1:0;}
static __attribute__((unused)) inline int Ace6GxPut(const Ace6GxOps *o,Ace6GxLease *s,uint32_t at,uint32_t v)
{s->offset=at;s->value=v;s->armed=1;int rc=-1;if(!Ace6GxWriteAllowed(s,at,v))s->denied++;else{s->writes++;rc=o->write(o->cookie,at,v);}s->armed=0;return rc;}
static __attribute__((unused)) inline int Ace6GxPoll(const Ace6GxOps *o,Ace6GxLease *s,uint32_t at,uint32_t mask,uint32_t want,uint32_t timeout,uint32_t *v,uint32_t *elapsed)
{
 const uint64_t begin=o->now(o->cookie);
 for(unsigned n=0;n<=10000;++n){s->polls++;if(Ace6GxRead(o,s,at,v))return -1;
  const uint64_t us=o->now(o->cookie)-begin;if(elapsed)*elapsed=us>UINT32_MAX?UINT32_MAX:(uint32_t)us;
  if((*v&mask)==want)return 0;if(us>=timeout||o->delay(o->cookie,A830_T_GX_ON_STEP_US))return -1;}
 return -1;
}
static __attribute__((unused)) inline int Ace6GxStart(const Ace6GxOps *o,Ace6GxLease *s)
{
 if(!o||!s||!o->ready||!o->quiet||!o->retain_rails||!o->read||!o->write||!o->now||!o->delay||s->hold_oob>1)return -1;
 uint32_t p=0;if(!__atomic_compare_exchange_n(&s->phase,&p,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
 s->step=1;if(o->ready(o->cookie)!=1)return Ace6GxBad(s,1);s->ready=1;
 s->step=10;if(Ace6GxRead(o,s,A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_INFO),&s->before_info))return Ace6GxBad(s,2);
 if((s->before_info&A830_OOB_GPU_ACK)&&Ace6GxPut(o,s,A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_CLR),A830_OOB_GPU_ACK))return Ace6GxBad(s,3);
 /* Re-read prevents a stale ACK (or an ineffective W1C) qualifying the request. */
 if(Ace6GxRead(o,s,A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_INFO),&s->ack)||(s->ack&A830_OOB_GPU_ACK))return Ace6GxBad(s,4);
 s->step=11;s->requested=1;
 if(Ace6GxPut(o,s,A6GX_AT(A8XX_GMUCX_HOST2GMU_INTR_SET),A830_OOB_GPU_SET))return Ace6GxBad(s,5);
 s->step=12;if(Ace6GxPoll(o,s,A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_INFO),A830_OOB_GPU_ACK,A830_OOB_GPU_ACK,A830_T_OOB_US,&s->ack,&s->ack_us))return Ace6GxBad(s,6);
 s->ack_received=s->ack;
 s->step=13;if(Ace6GxPut(o,s,A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_CLR),A830_OOB_GPU_ACK))return Ace6GxBad(s,7);
 if(Ace6GxRead(o,s,A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_INFO),&s->ack)||(s->ack&A830_OOB_GPU_ACK))return Ace6GxBad(s,7);
 s->step=14;if(Ace6GxPoll(o,s,A6GX_AT(A8XX_GMUCX_GFX_PWR_CLK_STATUS),A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_OFF,0,A830_T_GX_ON_US,&s->gx_status,&s->gx_on_us))return Ace6GxBad(s,8);
 if(s->hold_oob){s->held_oob=1;s->step=16;return 0;}
 s->step=15;if(Ace6GxPut(o,s,A6GX_AT(A8XX_GMUCX_HOST2GMU_INTR_SET),A830_OOB_GPU_CLEAR))return Ace6GxBad(s,9);
 s->request_cleared=1;s->step=16;return 0;
}
/* Only the owning CP diagnostic may release after its strict stop proof.
 * A failed clear is never retried: all dependent ownership remains held. */
static __attribute__((unused)) inline int Ace6GxReleaseHeldOob(const Ace6GxOps *o,Ace6GxLease *s,int cp_stopped)
{
 if(!o||!s||!o->write||s->phase!=1||s->step!=16||!s->hold_oob||
  !s->held_oob||!s->requested||s->request_cleared||!cp_stopped)return -1;
 s->step=15;if(Ace6GxPut(o,s,A6GX_AT(A8XX_GMUCX_HOST2GMU_INTR_SET),A830_OOB_GPU_CLEAR))return Ace6GxBad(s,15);
 s->held_oob=0;s->request_cleared=1;s->step=16;return 0;
}
static __attribute__((unused)) inline int Ace6GxStop(const Ace6GxOps *o,Ace6GxLease *s)
{
 if(!o||!s||!o->quiet||!o->retain_rails||!o->read||!o->write||!o->now||!o->delay||s->phase!=1||s->step!=16||!s->request_cleared||s->held_oob)return -1;
 s->step=20;if(o->quiet(o->cookie)!=1)return Ace6GxBad(s,10);s->quiet=1;
 /* The common-journal callback retains shared requests even if collapse fails. */
 s->step=21;if(o->retain_rails(o->cookie)!=1)return Ace6GxBad(s,11);s->rails_retained=1;
 s->step=22;if(Ace6GxRead(o,s,(uint32_t)A830_GX_GDSCR_PHYS,&s->gdscr_before)||
  Ace6GxPut(o,s,(uint32_t)A830_GX_GDSCR_PHYS,s->gdscr_before|SM8750_GDSC_SW_COLLAPSE))return Ace6GxBad(s,12);
 s->step=23;if(Ace6GxPoll(o,s,(uint32_t)A830_GX_CFG_GDSCR_PHYS,SM8750_GDSC_CFG_POWER_DOWN_COMPLETE,
  SM8750_GDSC_CFG_POWER_DOWN_COMPLETE,A830_T_GX_GDSC_OFF_US,&s->cfg_after,&s->collapse_us))return Ace6GxBad(s,13);
 s->step=24;if(Ace6GxRead(o,s,(uint32_t)A830_GX_GDSCR_PHYS,&s->gdscr_after)||
  !(s->gdscr_after&SM8750_GDSC_SW_COLLAPSE)||(s->gdscr_after&SM8750_GDSC_PWR_ON)||
  Ace6GxRead(o,s,A6GX_AT(A8XX_GMUCX_GFX_PWR_CLK_STATUS),&s->gx_status)||
  (s->gx_status&A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_OFF)!=A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_OFF)return Ace6GxBad(s,14);
 s->stopped=1;s->step=30;__atomic_store_n(&s->phase,3,__ATOMIC_RELEASE);return 0;
}
static __attribute__((unused)) inline int Ace6GxFinish(Ace6GxLease *s)
{
 if(!s||s->phase!=3||!s->stopped||s->armed||!s->rails_retained)return -1;
 s->finished=1;s->step=40;__atomic_store_n(&s->phase,2,__ATOMIC_RELEASE);return 0;
}

/* SPDX-License-Identifier: MIT */

#include <stdint.h>
#include <stddef.h>
/* Pinned registers inlined above. */
/* Private Ace6 cold diagnostic. Constants are the pinned UniXNU register ABI.
 * Mode 9 additionally permits the bounded pinned HFI protocol.
 * Mode 11 adds one HFI initial vote. No OOB, direct GX rail/control write,
 * CP, sequencer or PDC programming. */
#define A6GB_REG(dw) (0x3d00000u+4u*(uint32_t)(dw))
typedef struct {uint32_t at,value;} Ace6GmuBootWord;
static const Ace6GmuBootWord Ace6GmuBootConfig[]={
 {A6GB_REG(A8XX_GMUCX_RPMH_POWER_STATE),A830_GMU_RPMH_POWER_STATE_SLUMBER},
 {A6GB_REG(A8XX_GMUCX_CX_FALNEXT_INTF),A830_GMU_CX_FAL_VETO},
 {A6GB_REG(A8XX_GMUCX_CX_FAL_INTF),A830_GMU_CX_FAL_VETO},
 {A6GB_REG(A8XX_GMUCX_CM3_FW_INIT_RESULT),0},
 {A6GB_REG(A8XX_GMUCX_CM3_BOOT_CONFIG),A830_GMU_CM3_BOOT_CONFIG_VALUE},
 {A6GB_REG(A8XX_GMUCX_HFI_QTBL_ADDR),A830_GMU_VA_HFI},
 {A6GB_REG(A8XX_GMUCX_HFI_QTBL_INFO),A830_GMU_HFI_QTBL_INFO_VALUE},
 {A6GB_REG(A8XX_GMUAO_AHB_FENCE_RANGE_0),A830_AHB_FENCE_RANGE_LINUX},
 {A6GB_REG(A8XX_GMUCX_CM3_CFG),A830_GMU_CM3_CFG_VALUE},
 {A6GB_REG(A8XX_GBIF_QSB_SIDE(0)),A830_GBIF_QSB_SIDE_VALUE},
 {A6GB_REG(A8XX_GBIF_QSB_SIDE(1)),A830_GBIF_QSB_SIDE_VALUE},
 {A6GB_REG(A8XX_GBIF_QSB_SIDE(2)),A830_GBIF_QSB_SIDE_VALUE},
 {A6GB_REG(A8XX_GBIF_QSB_SIDE(3)),A830_GBIF_QSB_SIDE_VALUE},
 {A6GB_REG(A8XX_GBIF_CX_CONFIG),A830_GBIF_CX_CONFIG_VALUE},
 {A6GB_REG(A8XX_GMUCX_MRC_GBIF_QOS_CTRL),A830_GMU_MRC_GBIF_QOS_VALUE},
 {A6GB_REG(A8XX_GBIF_HALT),A830_GBIF_HALT_BOOT_VALUE},
 {A6GB_REG(A8XX_GMUCX_GENERAL_9),0},
 {A6GB_REG(A8XX_GMUCX_GENERAL_10),A830_GMU_CHIPID},
 {A6GB_REG(A8XX_GMUCX_GENERAL_8),A830_GMU_LOG_CFG(A830_GMU_VA_LOG,A830_GMU_LOG_BYTES)},
 {A6GB_REG(A8XX_GMUCX_SYS_BUS_CONFIG),A830_GMU_CACHE_CONFIG_VALUE},
 {A6GB_REG(A8XX_GMUCX_ICACHE_CONFIG),A830_GMU_CACHE_CONFIG_VALUE},
 {A6GB_REG(A8XX_GMUCX_DCACHE_CONFIG),A830_GMU_CACHE_CONFIG_VALUE}
};
enum {Ace6GmuBootConfigCount=sizeof Ace6GmuBootConfig/sizeof Ace6GmuBootConfig[0]};
typedef struct {
 uint32_t phase,step,code,stop_code,armed,offset,value,denied,quarantines,reads,writes;
 uint32_t configs,release_attempted,init_done,hfi_done,stopped,memory_armed,memory_quiesced,completed;
 uint32_t init_result,init_us,hfi_status,hfi_us,info,ao,reset,gx,halt_ack;
 uint32_t rsc_before,rsc_after,request_before,request_sleep,tcs_idle,seq_busy,polls;
 uint32_t last_offset,last_value,expected;
 uint32_t request_echo,ack_echo,request_after,ack_after,seq_after,gx_after,rscc_us,rscc_diag_valid;
 uint32_t platform_after[16],platform_valid,tcs_after_idle;
 uint32_t protocol_enabled,protocol_done;
 uint32_t cycle_enabled,cycle_phase,cycle_request_before,cycle_sleep_before;
 uint32_t cycle_first_seq,cycle_wake_ack,cycle_awake_seq,cycle_wake_status;
 uint32_t cycle_resleep_status,cycle_final_seq,cycle_final_status,cycle_reset;
 uint32_t cycle_wake_us,cycle_resleep_us,cycle_completed,cycle_denied;
 uint32_t gx_enabled,gx_attempted,gx_done,gx_stopped;
} Ace6GmuBootLease;
typedef struct {
 void *cookie;int (*cold)(void *);int (*read)(void *,uint32_t,uint32_t *);
 int (*write)(void *,uint32_t,uint32_t);uint64_t (*now)(void *);
 int (*delay)(void *,uint32_t);int (*memory)(void *,unsigned);
} Ace6GmuBootOps;
static __attribute__((unused)) inline int Ace6GmuBootCanReturn(const Ace6GmuBootLease *s)
{uint32_t p=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);return (p==0||p==2)&&!s->armed;}
static __attribute__((unused)) inline int Ace6GmuBootPrepareReturn(Ace6GmuBootLease *s)
{uint32_t p=0;return (__atomic_compare_exchange_n(&s->phase,&p,2,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)||p==2)&&!s->armed;}
static __attribute__((unused)) inline int Ace6GmuBootStopped(const Ace6GmuBootLease *s)
{return s->phase==3&&s->stopped&&s->memory_quiesced&&!s->armed&&(!s->cycle_enabled||s->cycle_completed);}
static __attribute__((unused)) inline int Ace6GmuBootReadAllowed(uint32_t at)
{
 if(at&3)return 0;
 /* Pinned SM8750 GPUCC offsets: RSCC XO/HUB, CX request/HW/config, AHB. */
 const uint32_t clock_status[]={0x3d99004,0x3d993a8,0x3d99080,0x3d99084,0x3d99094,0x3d990bc};
 for(unsigned n=0;n<6;++n)if(at==clock_status[n])return 1;
 for(unsigned n=0;n<Ace6GmuBootConfigCount;++n)if(Ace6GmuBootConfig[n].at==at)return 1;
 const uint32_t regs[]={A8XX_GMUCX_CM3_SYSRESET,A8XX_GMUCX_CM3_FW_INIT_RESULT,A8XX_GMUCX_HFI_CTRL_STATUS,
  A8XX_GMUCX_GMU2HOST_INTR_INFO,A8XX_GMUAO_AO_HOST_INTERRUPT_STATUS,A8XX_GMUCX_GFX_PWR_CLK_STATUS,
  A8XX_GMUAO_RSCC_CONTROL_REQ,A8XX_GMUAO_RSCC_CONTROL_ACK,A8XX_GBIF_HALT_ACK};
 for(unsigned n=0;n<sizeof regs/sizeof regs[0];++n)if(at==A6GB_REG(regs[n]))return 1;
 if(at==0x3d68024||at==0x3d50010||at==0x3d50404)return 1;
 for(unsigned n=0;n<10;++n)if(at==0x3d50000u+4*A8XX_RSCC_TCS_DRV0_STATUS(n))return 1;return 0;
}
static __attribute__((unused)) inline int Ace6GmuBootWriteAllowed(const Ace6GmuBootLease *s,uint32_t at,uint32_t value)
{
 if((s->phase!=1&&s->phase!=3)||!s->armed||at!=s->offset||value!=s->value)return 0;
 if(s->step==10)for(unsigned n=0;n<Ace6GmuBootConfigCount;++n)
  if(at==Ace6GmuBootConfig[n].at&&value==Ace6GmuBootConfig[n].value)return 1;
 if(at==A6GB_REG(A8XX_GMUCX_CM3_SYSRESET))
  return (value==1&&(s->step==1||s->step==43))||(value==0&&s->step==20&&s->memory_armed&&s->configs==Ace6GmuBootConfigCount);
 if(s->step==2||s->step==40){
  if(value==UINT32_MAX&&(at==A6GB_REG(A8XX_GMUAO_AO_HOST_INTERRUPT_MASK)||at==A6GB_REG(A8XX_GMUCX_GMU2HOST_INTR_MASK)||
   at==A6GB_REG(A8XX_GMUAO_AO_HOST_INTERRUPT_CLR)||at==A6GB_REG(A8XX_GMUCX_GMU2HOST_INTR_CLR)))return 1;
 }
 if(s->step==41)return (at==A6GB_REG(A8XX_GMUCX_CX_FALNEXT_INTF)&&value==1)||(at==A6GB_REG(A8XX_GMUCX_PWR_COL_KEEPALIVE)&&value==0);
 if(s->step==42)return (at==A6GB_REG(A8XX_GMUAO_AHB_FENCE_CTRL)&&value==0)||(at==A6GB_REG(A8XX_GMUAO_AHB_FENCE_STATUS_CLR)&&value==7);
 if(at==A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ)){
  if(s->step==5)return value==(s->request_before|2u)||value==s->request_before;
  if(s->step==46)return value==(s->request_sleep|1u)||value==s->request_sleep;
  if(s->cycle_enabled&&s->step==48)return value==(s->cycle_request_before|2u)||value==s->cycle_request_before;
  if(s->cycle_enabled&&s->step==49)return value==(s->cycle_sleep_before|1u)||value==s->cycle_sleep_before;
 }
 if(s->step==25&&at==A6GB_REG(A8XX_GMUCX_HFI_CTRL_INIT)&&value==1)return 1;
 if(s->protocol_enabled&&s->step==26)return (at==A6GB_REG(A8XX_GMUCX_HOST2GMU_INTR_SET)&&value==1)||(at==A6GB_REG(A8XX_GMUCX_GMU2HOST_INTR_CLR)&&!(value&~5u));
 if(at==A6GB_REG(A8XX_GBIF_HALT))return (s->step==44&&value==2)||(s->step==60&&value==0&&s->stopped)||
  (s->gx_enabled&&s->step==52&&value==0);
 return 0;
}
static __attribute__((unused)) inline int Ace6GmuBootRead(const Ace6GmuBootOps *o,Ace6GmuBootLease *s,uint32_t at,uint32_t *v)
{s->last_offset=at;if(!Ace6GmuBootReadAllowed(at)){s->denied++;return -1;}s->reads++;int rc=o->read(o->cookie,at,v);s->last_value=*v;return rc;}
static __attribute__((unused)) inline int Ace6GmuBootPut(const Ace6GmuBootOps *o,Ace6GmuBootLease *s,uint32_t at,uint32_t v)
{s->offset=at;s->value=v;s->armed=1;s->last_offset=at;s->expected=v;int rc=-1;
 if(!Ace6GmuBootWriteAllowed(s,at,v))s->denied++;else{s->writes++;rc=o->write(o->cookie,at,v);}s->armed=0;return rc;}
static __attribute__((unused)) inline int Ace6GmuBootPoll(const Ace6GmuBootOps *o,Ace6GmuBootLease *s,uint32_t at,uint32_t mask,uint32_t want,uint32_t timeout,uint32_t *v)
{
 uint64_t start=o->now(o->cookie);for(unsigned n=0;n<10002;++n){s->polls++;
  if(Ace6GmuBootRead(o,s,at,v)||*v==UINT32_MAX)return 1;if((*v&mask)==want)return 0;
  if(o->now(o->cookie)-start>=timeout||o->delay(o->cookie,100))return 2;
 }return 2;
}
static __attribute__((unused)) inline int Ace6GmuBootInterruptMask(const Ace6GmuBootOps *o,Ace6GmuBootLease *s)
{const uint32_t dw[]={A8XX_GMUAO_AO_HOST_INTERRUPT_MASK,A8XX_GMUCX_GMU2HOST_INTR_MASK,A8XX_GMUAO_AO_HOST_INTERRUPT_CLR,A8XX_GMUCX_GMU2HOST_INTR_CLR};
 for(unsigned n=0;n<4;++n)if(Ace6GmuBootPut(o,s,A6GB_REG(dw[n]),UINT32_MAX))return 1;return 0;}
static __attribute__((unused)) inline int Ace6GmuBootTcsIdle(const Ace6GmuBootOps *o,Ace6GmuBootLease *s)
{
 s->tcs_idle=0;for(unsigned n=0;n<10;++n){uint32_t v=0;
  if(Ace6GmuBootPoll(o,s,0x3d50000+4*A8XX_RSCC_TCS_DRV0_STATUS(n),1,1,2000,&v))return 1;s->tcs_idle|=1u<<n;
 }return 0;
}
/* Telemetry only: failed observations never change a handshake or cleanup gate. */
static __attribute__((unused)) inline void Ace6GmuBootObserve(const Ace6GmuBootOps *o,Ace6GmuBootLease *s,uint32_t at,uint32_t *out,uint32_t bit)
{*out=UINT32_MAX;if(!Ace6GmuBootRead(o,s,at,out)&&*out!=UINT32_MAX)s->rscc_diag_valid|=bit;}
static __attribute__((unused)) inline void Ace6GmuBootRsccFailure(const Ace6GmuBootOps *o,Ace6GmuBootLease *s)
{
 const uint32_t at=s->last_offset,value=s->last_value;
 Ace6GmuBootObserve(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),&s->request_after,4);
 Ace6GmuBootObserve(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_ACK),&s->ack_after,8);
 Ace6GmuBootObserve(o,s,0x3d50404,&s->seq_after,16);
 Ace6GmuBootObserve(o,s,0x3d68024,&s->gx_after,32);
 s->platform_valid=s->tcs_after_idle=0;
 for(unsigned n=0;n<16;++n){
  const uint32_t clock_status[]={0x3d99004,0x3d993a8,0x3d99080,0x3d99084,0x3d99094,0x3d990bc};
  const uint32_t addr=n<10?0x3d50000+4*A8XX_RSCC_TCS_DRV0_STATUS(n):clock_status[n-10];
  uint32_t valid=0;s->platform_after[n]=UINT32_MAX;
  if(!Ace6GmuBootRead(o,s,addr,&s->platform_after[n])&&s->platform_after[n]!=UINT32_MAX)valid=1;
  if(valid){s->platform_valid|=1u<<n;if(n<10&&(s->platform_after[n]&1))s->tcs_after_idle|=1u<<n;}
 }
 s->last_offset=at;s->last_value=value;
}
/* State-specific RSCC audit. The pinned MIT A830Gmu::wakeRscc waits for
 * SEQ_BUSY=0 on wake; rsccSleep waits for SLEEP_DONE, not SEQ_BUSY=0.
 * CM3 remains reset throughout this additional sleep/wake/sleep cycle. */
static __attribute__((unused)) inline int Ace6GmuBootRsccCycle(const Ace6GmuBootOps *o,Ace6GmuBootLease *s)
{
 if(!s->cycle_enabled||s->cycle_phase)return 1;s->cycle_phase=1;s->step=48;
 if(Ace6GmuBootRead(o,s,0x3d50404,&s->cycle_first_seq)||s->cycle_first_seq==UINT32_MAX||
  Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUCX_CM3_SYSRESET),&s->cycle_reset)||s->cycle_reset!=1||
  Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),&s->cycle_request_before)||(s->cycle_request_before&3u))return 1;
 {const uint64_t begin=o->now(o->cookie);
  if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),s->cycle_request_before|2u))return 1;
  const int ack=Ace6GmuBootPoll(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_ACK),2,2,100000,&s->cycle_wake_ack);
  s->cycle_wake_us=(uint32_t)(o->now(o->cookie)-begin);if(ack)return 1;s->cycle_phase=2;
  const int idle=Ace6GmuBootPoll(o,s,0x3d50404,UINT32_MAX,0,100000,&s->cycle_awake_seq);
  s->cycle_wake_us=(uint32_t)(o->now(o->cookie)-begin);if(idle)return 1;
 }
 if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),s->cycle_request_before)||
  Ace6GmuBootRead(o,s,0x3d50010,&s->cycle_wake_status)||s->cycle_wake_status==UINT32_MAX)return 1;
 s->cycle_phase=3;s->step=49;
 if(Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUCX_CM3_SYSRESET),&s->cycle_reset)||s->cycle_reset!=1||
  Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),&s->cycle_sleep_before)||(s->cycle_sleep_before&3u))return 1;
 {const uint64_t begin=o->now(o->cookie);
  if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),s->cycle_sleep_before|1u))return 1;
  const int sleep=Ace6GmuBootPoll(o,s,0x3d50010,0x10000,0x10000,100000,&s->cycle_resleep_status);
  s->cycle_resleep_us=(uint32_t)(o->now(o->cookie)-begin);if(sleep)return 1;
 }
 if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),s->cycle_sleep_before))return 1;
 s->cycle_phase=4;return 0;
}
static __attribute__((unused)) inline int Ace6GmuBootStop(const Ace6GmuBootOps *o,Ace6GmuBootLease *s)
{
 int rc=1;s->step=40;if(Ace6GmuBootInterruptMask(o,s))goto bad;
 s->step=41;if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUCX_CX_FALNEXT_INTF),1)||Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUCX_PWR_COL_KEEPALIVE),0))goto bad;
 s->step=42;if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUAO_AHB_FENCE_STATUS_CLR),7)||Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUAO_AHB_FENCE_CTRL),0))goto bad;
 s->step=43;if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUCX_CM3_SYSRESET),1)||Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUCX_CM3_SYSRESET),&s->reset)||s->reset!=1)goto bad;
 if(s->gx_attempted){s->step=51;if(o->memory(o->cookie,5))goto bad;s->gx_stopped=1;}
 s->step=45;if(Ace6GmuBootTcsIdle(o,s))goto bad;
 s->step=46;if(Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),&s->request_sleep)||s->request_sleep&3u)goto bad;
 if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),s->request_sleep|1u))goto bad;
 Ace6GmuBootObserve(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),&s->request_echo,1);
 Ace6GmuBootObserve(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_ACK),&s->ack_echo,2);
 {const uint64_t start=o->now(o->cookie);const int poll=Ace6GmuBootPoll(o,s,0x3d50010,0x10000,0x10000,100000,&s->rsc_after);
  s->rscc_us=(uint32_t)(o->now(o->cookie)-start);if(poll)goto bad;}
 if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),s->request_sleep))goto bad;
 if(s->cycle_enabled&&Ace6GmuBootRsccCycle(o,s))goto bad;
 /* Keep the fabric available for the sleep transaction. The normal slumber
  * path halts GBIF only after RSCC sleep; every quiescence gate remains. */
 s->step=44;if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GBIF_HALT),2)||Ace6GmuBootPoll(o,s,A6GB_REG(A8XX_GBIF_HALT_ACK),2,2,100000,&s->halt_ack))goto bad;
 s->step=47;
 if(s->cycle_enabled){
  if(s->cycle_phase!=4||Ace6GmuBootRead(o,s,0x3d50404,&s->cycle_final_seq)||s->cycle_final_seq==UINT32_MAX||
   Ace6GmuBootRead(o,s,0x3d50010,&s->cycle_final_status)||s->cycle_final_status==UINT32_MAX||!(s->cycle_final_status&0x10000)||
   Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUCX_CM3_SYSRESET),&s->cycle_reset)||s->cycle_reset!=1)goto bad;
  s->seq_busy=s->cycle_final_seq;
 }else if(Ace6GmuBootPoll(o,s,0x3d50404,UINT32_MAX,0,100000,&s->seq_busy))goto bad;
 if(Ace6GmuBootTcsIdle(o,s)||
  Ace6GmuBootRead(o,s,0x3d68024,&s->gx)||s->gx==UINT32_MAX||(s->gx&0x80000000u))goto bad;
 if(s->cycle_enabled){s->cycle_phase=5;s->cycle_completed=1;}
 if(s->memory_armed&&o->memory(o->cookie,2))goto bad;s->memory_quiesced=1;s->stopped=1;
 s->step=50;s->stop_code=0;__atomic_store_n(&s->phase,3,__ATOMIC_RELEASE);return 0;
bad:if(s->step==46)Ace6GmuBootRsccFailure(o,s);s->stop_code=rc;s->quarantines++;__atomic_store_n(&s->phase,4,__ATOMIC_RELEASE);return rc;
}
static __attribute__((unused)) inline int Ace6GmuBootRun(const Ace6GmuBootOps *o,Ace6GmuBootLease *s)
{
 if(!o||!s||!o->cold||!o->read||!o->write||!o->now||!o->delay||!o->memory)return -1;
 if(s->cycle_enabled&&!s->protocol_enabled){s->cycle_denied++;return -1;}
 if(s->gx_enabled&&(!s->protocol_enabled||!s->cycle_enabled))return -1;
 uint32_t p=0;if(!__atomic_compare_exchange_n(&s->phase,&p,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
 if(o->cold(o->cookie)!=1){s->code=1;__atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return -1;}
 s->step=1;int rc=1;if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUCX_CM3_SYSRESET),1))goto failed;
 s->step=2;if(Ace6GmuBootInterruptMask(o,s))goto failed;
 s->step=3;if(Ace6GmuBootRead(o,s,0x3d50010,&s->rsc_before))goto failed;
 if(s->rsc_before&0x10000){s->step=5;uint32_t v=0;
  if(Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),&s->request_before)||(s->request_before&3u)||
   Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),s->request_before|2u)||
   Ace6GmuBootPoll(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_ACK),2,2,100000,&v)||
   Ace6GmuBootPoll(o,s,0x3d50404,UINT32_MAX,0,100000,&v)||
   Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUAO_RSCC_CONTROL_REQ),s->request_before))goto failed;
 }
 s->step=6;s->memory_armed=1;if(o->memory(o->cookie,1))goto failed;
 s->step=10;for(unsigned n=0;n<Ace6GmuBootConfigCount;++n){
  if(Ace6GmuBootPut(o,s,Ace6GmuBootConfig[n].at,Ace6GmuBootConfig[n].value))goto failed;s->configs++;
 }
 s->step=20;s->release_attempted=1;if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUCX_CM3_SYSRESET),0))goto failed;
 {uint64_t start=o->now(o->cookie);for(unsigned n=0;;++n){s->polls++;
  if(Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUCX_CM3_FW_INIT_RESULT),&s->init_result)||
   Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUCX_GMU2HOST_INTR_INFO),&s->info)||
   Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUAO_AO_HOST_INTERRUPT_STATUS),&s->ao))goto failed;
  s->init_us=(uint32_t)(o->now(o->cookie)-start);
  if((s->init_result&0xe00)||(s->info&0x8000)||(s->ao&1))goto failed;
  if((s->init_result&0x1ff)==0x100){s->init_done=1;break;}
  if(s->init_us>=100000||n>=1002||o->delay(o->cookie,100))goto failed;
 }}
 s->step=25;if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GMUCX_HFI_CTRL_INIT),1))goto failed;
 {uint64_t start=o->now(o->cookie);for(unsigned n=0;;++n){s->polls++;
  if(Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUCX_HFI_CTRL_STATUS),&s->hfi_status)||
   Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUCX_GMU2HOST_INTR_INFO),&s->info)||
   Ace6GmuBootRead(o,s,A6GB_REG(A8XX_GMUAO_AO_HOST_INTERRUPT_STATUS),&s->ao))goto failed;
  s->hfi_us=(uint32_t)(o->now(o->cookie)-start);if((s->info&0x8000)||(s->ao&1))goto failed;
  if(s->hfi_status&1){s->hfi_done=1;break;}if(s->hfi_us>=500000||n>=5002||o->delay(o->cookie,100))goto failed;
 }}
 if(s->protocol_enabled){s->step=26;if(o->memory(o->cookie,3))goto failed;s->protocol_done=1;}
 if(s->gx_enabled){s->step=27;s->gx_attempted=1;if(o->memory(o->cookie,4))goto failed;s->gx_done=1;}
 s->code=0;return Ace6GmuBootStop(o,s);
failed:s->code=rc;(void)Ace6GmuBootStop(o,s);return -1;
}
static __attribute__((unused)) inline int Ace6GmuBootFinish(const Ace6GmuBootOps *o,Ace6GmuBootLease *s)
{
 if(!Ace6GmuBootStopped(s))return -1;s->step=60;
 if(Ace6GmuBootPut(o,s,A6GB_REG(A8XX_GBIF_HALT),0)){s->quarantines++;__atomic_store_n(&s->phase,4,__ATOMIC_RELEASE);return -1;}
 s->completed=1;return 0; /* caller closes maps before publishing phase zero */
}

/* SPDX-License-Identifier: MIT */

/* GMU view inlined above. */
typedef struct {uint32_t armed,quiesced,changed,padding_checked,before[16],after[16];} Ace6GmuLiveMemory;
static __attribute__((unused)) inline uint32_t Ace6GmuMemoryCrc(const uint8_t *p,uint32_t bytes)
{uint32_t c=UINT32_MAX;for(uint32_t n=0;n<bytes;++n){c^=p[n];for(unsigned b=0;b<8;++b)c=(c>>1)^((c&1)?0xedb88320u:0u);}return ~c;}
static __attribute__((unused)) inline int Ace6GmuHfiInitialize(const Ace6GmuImage *g,uint8_t *data,uint32_t bytes)
{
 uint32_t at=0;if(!data||!Ace6GmuImageValid(g)||bytes!=g->data_bytes||!Ace6GmuOffset(g,0x60008000,16384,&at))return -1;
 uint32_t *h=(uint32_t *)(data+at);if((uintptr_t)h&3)return -1;memset(h,0,16384);
 h[1]=168;h[2]=6;h[3]=12;h[4]=3;h[5]=3;
 for(unsigned n=0;n<3;++n){uint32_t *q=h+6+12*n;
  q[0]=1;q[1]=0x60009000+0x1000*n;q[2]=0xa00|n;q[3]=1024;q[6]=1;q[7]=1;q[8]=1;
 }return 0;
}
static __attribute__((unused)) inline int Ace6GmuPaddingCheck(const Ace6GmuImage *g,const uint8_t *data,uint32_t bytes,uint32_t *checked)
{
 if(!data||!checked||!Ace6GmuImageValid(g)||bytes!=g->data_bytes)return -1;
 const Ace6GmuRegion *r=&g->region[g->regions-1];uint32_t start=r->offset+r->bytes;
 for(uint32_t n=start;n<bytes;++n)if(data[n])return -1;*checked=bytes-start;return 0;
}
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_gmu_memory_boot(unsigned);
const Ace6GmuLiveMemory *hakios_ace6_gpu_gmu_memory_live(void);
#ifdef __cplusplus
}
#endif

/* SPDX-License-Identifier: MIT */

#include <stdint.h>
#ifdef KERNEL
#include <libkern/libkern.h>
#else
#include <stdio.h>
#endif
/* Best-effort saved-state observations only. No cross-field atomicity or
 * hardware completion is implied; these values never authorize cleanup. */
static __attribute__((unused)) inline int Ace6GpuDiagnosticFormat(unsigned page,const uint32_t v[4],char *out,unsigned bytes)
{
 if(page<4||page>158||!v||!out||!bytes||bytes>56)return 0;
 int n=snprintf(out,bytes,"a=%x b=%x c=%x d=%x",v[0],v[1],v[2],v[3]);
 return n>=0&&(unsigned)n<bytes;
}

/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_VM_SERVICE_H
#define ACE6_NATIVE_VM_SERVICE_H
/* Memory ABI inlined. */
/* Context header inlined. */
typedef struct {
 void *cookie;
 int (*thread)(void *);int (*owned)(void *,uint64_t,size_t);
 int (*inactive)(void *,uint64_t,size_t);int (*stopped)(void *);
 int (*retired)(void *,uint64_t);
 int (*read32)(void *,uint32_t,uint32_t *);
 int (*write32)(void *,uint32_t,uint32_t);int (*write64)(void *,uint32_t,uint64_t);
 int (*barrier)(void *);
} Ace6NativeVmPlatform;
typedef struct {
 uint32_t enabled,phase,code,prepared,attached,detached,retired;
 uint32_t kernel_objects,kernel_leaves,table_pages,holds,clients,client_bytes,cpu_bytes;
 uint32_t live_checks,reads,writes32,writes64,denied,fault_calls,faulted;
 uint64_t table_pa,data_pa;
} Ace6NativeVmDeviceReport;
#ifdef __cplusplus
extern "C" {
#endif
#ifdef HAKIOS_ACE6_GPU_NATIVE_VM
int hakios_ace6_gpu_native_vm_enable(void);
int hakios_ace6_gpu_native_vm_enabled(void);
int hakios_ace6_gpu_native_vm_prepare(const Ace6NativeVmPlatform *,uint32_t,uint32_t,uint32_t,const Ace6SmmuBacking *,ArmSmmu4KConfig *,ArmSmmu4KResult *);
int hakios_ace6_gpu_native_vm_run(void);
/* Split lifecycle for a CP owner: attach before starting masters, drain the
 * service and prove full master stop before detach, clear roots before retire. */
int hakios_ace6_gpu_native_vm_attach(void);
int hakios_ace6_gpu_native_vm_detach_stopped(void);
void *hakios_ace6_gpu_native_vm_live(void);
int hakios_ace6_gpu_native_vm_retire(void);
int hakios_ace6_gpu_native_vm_can_return(void);
int hakios_ace6_gpu_native_vm_prepare_return(void);
const Ace6NativeVmDeviceReport *hakios_ace6_gpu_native_vm_report(void);
void *hakios_ace6_gpu_cp_native_owner(unsigned);
#else
static __attribute__((unused)) inline int hakios_ace6_gpu_native_vm_enabled(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_native_vm_can_return(void){return 1;}
static __attribute__((unused)) inline int hakios_ace6_gpu_native_vm_prepare_return(void){return 1;}
#endif
#ifdef __cplusplus
}
#endif
#endif

/* SPDX-License-Identifier: MIT */
#ifndef ACE6_FIXED_NOP_RUNTIME_H
#define ACE6_FIXED_NOP_RUNTIME_H
#include <stdint.h>
typedef struct {
 void *cookie;int (*owner)(void *);int (*masters_stopped)(void *);
 int (*roots_cleared)(void *);int (*resident)(void *);int (*cp_stopped)(void *);
} Ace6FixedNopRuntimeOps;
#ifdef __cplusplus
extern "C" {
#endif
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
int hakios_ace6_gpu_client_fixed_profile(void);
int hakios_ace6_gpu_client_fill_profile(void);
int hakios_ace6_gpu_client_copy_profile(void);
int hakios_ace6_gpu_client_render_profile(void);
int hakios_ace6_gpu_client_automatic_profile(void);
int hakios_ace6_gpu_client_wide_profile(void);
int hakios_ace6_gpu_client_exit_profile(void);
int hakios_ace6_gpu_client_write_profile(void);
int hakios_ace6_gpu_client_cross_profile(void);
int hakios_ace6_gpu_client_repeat_profile(void);
static __attribute__((unused)) inline int Ace6WideAutomaticProfile(void){return hakios_ace6_gpu_client_automatic_profile()&&hakios_ace6_gpu_client_wide_profile();}
static __attribute__((unused)) inline int Ace6AutomaticProfile(void){return hakios_ace6_gpu_client_automatic_profile();}
static __attribute__((unused)) inline int Ace6TurnipRenderProfile(void){return hakios_ace6_gpu_client_render_profile();}
static __attribute__((unused)) inline int Ace6TurnipCopyProfile(void){return hakios_ace6_gpu_client_copy_profile();}
static __attribute__((unused)) inline int Ace6TurnipFillProfile(void){return hakios_ace6_gpu_client_fill_profile();}
static __attribute__((unused)) inline int Ace6FixedNopProfile(void){return hakios_ace6_gpu_client_fixed_profile();}
static __attribute__((unused)) inline int Ace6FixedWriteProfile(void){return hakios_ace6_gpu_client_write_profile();}
static __attribute__((unused)) inline int Ace6FixedCrossProfile(void){return hakios_ace6_gpu_client_cross_profile();}
static __attribute__((unused)) inline int Ace6FixedRepeatProfile(void){return hakios_ace6_gpu_client_repeat_profile();}
#else
static __attribute__((unused)) inline int Ace6WideAutomaticProfile(void){return 0;}
static __attribute__((unused)) inline int Ace6AutomaticProfile(void){return 0;}
static __attribute__((unused)) inline int Ace6TurnipRenderProfile(void){return 0;}
static __attribute__((unused)) inline int Ace6TurnipCopyProfile(void){return 0;}
static __attribute__((unused)) inline int Ace6TurnipFillProfile(void){return 0;}
static __attribute__((unused)) inline int Ace6FixedNopProfile(void){return 0;}
static __attribute__((unused)) inline int Ace6FixedWriteProfile(void){return 0;}
static __attribute__((unused)) inline int Ace6FixedCrossProfile(void){return 0;}
static __attribute__((unused)) inline int Ace6FixedRepeatProfile(void){return 0;}
#endif
int hakios_ace6_gpu_fixed_prepare(const Ace6FixedNopRuntimeOps *);
int hakios_ace6_gpu_fixed_work(void);
int hakios_ace6_gpu_cp_commands_idle(void);
int hakios_ace6_gpu_fixed_retire(void);
void hakios_ace6_gpu_fixed_report(void);
int hakios_ace6_gpu_fill_diagnostic(unsigned,uint32_t [4]);
#ifdef __cplusplus
}
#endif
#endif

/* SPDX-License-Identifier: MIT */

#include <stdint.h>
typedef struct {void *cookie;int (*read)(void *,uint32_t,uint32_t *);int (*write)(void *,uint32_t,uint32_t);uint64_t (*now)(void *);int (*delay)(void *,uint32_t);} Ace6HfiOps;
typedef struct {uint32_t phase,rc,sent,acks,step,reason,hdr,value,expected,io_failed,locks,timeouts,status[10],raw_acks,stale_acks;
 uint32_t vote_enabled,vote_level,vote_bus,vote_khz,votes,vote_header,gx_vote,dep_vote;} Ace6HfiReport;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_hfi_tables_prepare(void);
const void *hakios_ace6_gpu_hfi_tables(void);
int hakios_ace6_gpu_hfi_memory_enable(void);
int hakios_ace6_gpu_hfi_initial_vote_enable(void);
int hakios_ace6_gpu_hfi_bind(const Ace6HfiOps *);
int hakios_ace6_gpu_hfi_can_return(void);
int hakios_ace6_gpu_hfi_prepare_return(void);
int hakios_ace6_gpu_hfi_initialize(void *,uint32_t);
int hakios_ace6_gpu_hfi_run(void);
void hakios_ace6_gpu_hfi_stop(void);
const Ace6HfiReport *hakios_ace6_gpu_hfi_report(void);
#ifdef __cplusplus
}
#endif

/* SPDX-License-Identifier: MIT */
#ifndef ACE6_EXACT_ZAP_WINDOW_H
#define ACE6_EXACT_ZAP_WINDOW_H
#include <stdint.h>
typedef struct {
 uint32_t phase,step,code,allocated,expanded,mapped,unmapped,freed,stores,flushes;
 uint32_t va_lo,va_hi,pte_lo,pte_hi;
 uint32_t before_lo[4],before_hi[4],live_lo[4],live_hi[4],after_lo[4],after_hi[4];
 uint64_t va,expected,before[4],live[4],after[4];
} Ace6ExactZapReport;
#ifdef __cplusplus
extern "C" {
#endif
/* Fixed PA 0x9b09a000, length 4096, WC RW/NX. No caller-supplied physical
 * address, PTE pointer or protection bits. One lease per boot. */
int hakios_ace6_zap_window_open(uint64_t *);
int hakios_ace6_zap_window_close(void);
int hakios_ace6_zap_window_can_return(void);
int hakios_ace6_zap_window_prepare_return(void);
const Ace6ExactZapReport *hakios_ace6_zap_window_report(void);
#ifdef __cplusplus
}
#endif
#endif

/* SPDX-License-Identifier: MIT */
#ifndef ACE6_ZAP_MAP_PROBE_H
#define ACE6_ZAP_MAP_PROBE_H
#include <stdint.h>
typedef struct {
 uint32_t phase,step,code,mapped,unmapped,rw_mask,fault_mask,page_bytes,length,offset;
 uint64_t va,base,tcr,par[4],after[4];
 uint32_t va_lo,va_hi,base_lo,base_hi,tcr_lo,tcr_hi;
 uint32_t par_lo[4],par_hi[4],after_lo[4],after_hi[4];
} Ace6ZapMapReport;
typedef struct {
 void *cookie;int (*cpu)(void *,uint64_t *);
 int (*map)(void *,uint64_t,uint32_t,uint64_t *,uint32_t *);
 int (*translate_write)(void *,uint64_t,uint64_t *);
 int (*unmap)(void *);
} Ace6ZapMapOps;
static __attribute__((unused)) inline int Ace6ZapMapCanReturn(const Ace6ZapMapReport *r)
{uint32_t p=__atomic_load_n(&r->phase,__ATOMIC_ACQUIRE);return p==0||p==2;}
static __attribute__((unused)) inline int Ace6ZapMapPrepareReturn(Ace6ZapMapReport *r)
{uint32_t p=0;(void)__atomic_compare_exchange_n(&r->phase,&p,2,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);return Ace6ZapMapCanReturn(r);}
/* This interface has no physical load/store callback. AT/PAR inspects CPU
 * translation only. The map intentionally observes the native-page cover,
 * including its adjacent IPA aliases; it never grants ownership of them. */
static __attribute__((unused)) inline int Ace6ZapMapRun(const Ace6ZapMapOps *o,Ace6ZapMapReport *r)
{
 if(!o||!r||!o->cpu||!o->map||!o->translate_write||!o->unmap)return -1;
 uint32_t p=0;if(!__atomic_compare_exchange_n(&r->phase,&p,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
 r->step=1;
 if(o->cpu(o->cookie,&r->tcr)){r->code=1;__atomic_store_n(&r->phase,2,__ATOMIC_RELEASE);return -1;}
 const uint32_t tg=(uint32_t)((r->tcr>>30)&3);
 r->tcr_lo=(uint32_t)r->tcr;r->tcr_hi=(uint32_t)(r->tcr>>32);
 r->page_bytes=tg==2?4096:(tg==1?16384:0);
 if(!r->page_bytes){r->code=2;__atomic_store_n(&r->phase,2,__ATOMIC_RELEASE);return -1;}
 r->step=10;r->offset=8192;
 if(o->map(o->cookie,UINT64_C(0x9b09a000),4096,&r->va,&r->length)){
  r->code=3;__atomic_store_n(&r->phase,4,__ATOMIC_RELEASE);return -1;
 }
 r->mapped=1;
 r->va_lo=(uint32_t)r->va;r->va_hi=(uint32_t)(r->va>>32);
 if(r->va<r->offset||((r->va-r->offset)&16383)||r->length!=4096){r->code=4;}
 else{
  r->base=r->va-r->offset;r->base_lo=(uint32_t)r->base;r->base_hi=(uint32_t)(r->base>>32);r->step=20;
  for(unsigned n=0;n<4;++n){
   r->par[n]=UINT64_MAX;
   if(o->translate_write(o->cookie,r->base+4096u*n,&r->par[n])){if(!r->code)r->code=5;continue;}
   r->par_lo[n]=(uint32_t)r->par[n];r->par_hi[n]=(uint32_t)(r->par[n]>>32);
   if(!(r->par[n]&1)&&((r->par[n]>>56)&255)==0x44&&
    (r->par[n]&UINT64_C(0x0000fffffffff000))==UINT64_C(0x9b098000)+4096u*n)r->rw_mask|=1u<<n;
  }
  if(r->rw_mask!=15&&!r->code)r->code=6;
 }
 r->step=30;
 if(o->unmap(o->cookie)){r->code=7;__atomic_store_n(&r->phase,4,__ATOMIC_RELEASE);return -1;}
 r->unmapped=1;
 /* A late VA reuse can make this observation fail. Never remove or touch
  * the new mapping: this is evidence only and does not authorize cleanup. */
 if(r->base)for(unsigned n=0;n<4;++n){
  r->after[n]=0;
  if(!o->translate_write(o->cookie,r->base+4096u*n,&r->after[n])&&(r->after[n]&1))r->fault_mask|=1u<<n;
  r->after_lo[n]=(uint32_t)r->after[n];r->after_hi[n]=(uint32_t)(r->after[n]>>32);
 }
 if(r->fault_mask!=15&&!r->code)r->code=8;
 r->step=40;__atomic_store_n(&r->phase,2,__ATOMIC_RELEASE);return r->code?-1:0;
}
#endif

/* SPDX-License-Identifier: MIT */
#ifndef ACE6_ZAP_SERVICE_H
#define ACE6_ZAP_SERVICE_H
/* SCM header inlined above. */
#include <stdint.h>
#include <stddef.h>
/* Translation probe ABI inlined above. */
/* Fixed window ABI inlined above. */
typedef struct {
 uint32_t phase,step,code,metadata_phase,gate_stage,gate_phase,attempted,completed,denied;
 uint32_t region_active,mapped,unmapped,metadata_bytes,span,loaded_bytes;
 uint32_t padding_checked,calls,waitq,interrupted,busy,elapsed_us;
 uint64_t metadata_phys;
 Sm8750SmcResult result[4];
 uint32_t meta_lo,meta_hi,fid[4],status[4],x0_lo[4],x0_hi[4],x1_lo[4],x1_hi[4],n_calls[4];
 uint32_t hold_for_cp,authenticated,cp_stop_proven,shutdown_completed;
} Ace6ZapSessionReport;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_zap_image(const uint8_t **,size_t *);
int hakios_ace6_gpu_zap_run(const Sm8750ScmOps *,int);
int hakios_ace6_gpu_zap_authenticate(const Sm8750ScmOps *,int);
int hakios_ace6_gpu_zap_resident(void);
int hakios_ace6_gpu_zap_shutdown(const Sm8750ScmOps *,int);
int hakios_ace6_gpu_zap_can_return(void);
int hakios_ace6_gpu_zap_prepare_return(void);
int hakios_ace6_gpu_zap_authorize(const uint64_t [8]);
void hakios_ace6_gpu_zap_observe(const uint64_t [8]);
const Ace6ZapSessionReport *hakios_ace6_gpu_zap_report(void);
int hakios_ace6_gpu_zap_mapping_probe(void);
const Ace6ZapMapReport *hakios_ace6_gpu_zap_mapping_report(void);
int hakios_ace6_gpu_zap_exact_mapping_probe(void);
#ifdef __cplusplus
}
#endif
#endif

/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_BUFFER_LAYOUT_H
#define ACE6_CP_BUFFER_LAYOUT_H
#include <stdint.h>
/* Pinned registers inlined above. */
/* IOVAs and permissions follow pinned NativeAdrenoGpuContext. Each CPU
 * backing offset starts at a native16 boundary; holes are not GPU-mapped. */
typedef struct {uint64_t iova;uint32_t bytes,offset,permissions;} Ace6CpRange;
static const Ace6CpRange Ace6CpRanges[6]={
 {A830_GPU_VA_SQE,A830_GPU_VA_SQE_BYTES,0,5},
 {A830_GPU_VA_AQE,A830_GPU_VA_AQE_BYTES,0x1c000,5},
 {A830_GPU_VA_RING,A830_GPU_VA_RING_BYTES,0x24000,9},
 {A830_GPU_VA_MEMPTRS,A830_GPU_VA_KERNEL_PAGE_BYTES,0x2c000,11},
 {A830_GPU_VA_PWRUP,A830_GPU_VA_KERNEL_PAGE_BYTES,0x30000,11},
 {A830_GPU_VA_SCRATCH,A830_GPU_VA_KERNEL_PAGE_BYTES,0x34000,11}
};
enum {Ace6CpBackingBytes=0x38000,Ace6CpTableBytes=0x4000};
#endif

/* SPDX-License-Identifier: MIT */
#ifndef ACE6_COHERENCE_SERVICE_H
#define ACE6_COHERENCE_SERVICE_H
#include <stdint.h>
typedef struct {
 uint32_t phase,enabled,operation,code,active,cpu_checked,leaf_phase,leaf_step,leaf_code;
 uint32_t leaf_stores,leaf_cleans,leaf_syncs,leaf_polls,rounds,read_phase,padding_checked;
 uint64_t table_pa,v4_pa,v9_pa,par[16];
 uint32_t leaf_index;
 uint64_t leaf_value;
} Ace6CoherenceReport;
typedef struct {
 void *cookie;int (*ready)(void *);
 int (*read32)(void *,uint32_t,uint32_t *);int (*write32)(void *,uint32_t,uint32_t);
 uint64_t (*now_us)(void *);int (*delay_us)(void *,unsigned);
} Ace6CoherencePlatform;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_coherence_enable(void);
int hakios_ace6_gpu_coherence_enabled(void);
unsigned hakios_ace6_gpu_coherence_active(void);
int hakios_ace6_gpu_coherence_can_return(void);
int hakios_ace6_gpu_coherence_prepare_return(void);
int hakios_ace6_gpu_coherence_sources_check(void);
int hakios_ace6_gpu_coherence_v9_range(uint64_t *);
int hakios_ace6_gpu_coherence_leaf_insert(void);
int hakios_ace6_gpu_coherence_leaf_remove(int);
int hakios_ace6_gpu_coherence_observe_v4(unsigned,unsigned,int);
int hakios_ace6_gpu_coherence_dirty_v9(unsigned);
int hakios_ace6_gpu_coherence_observe_v9(unsigned,unsigned,unsigned,int);
const Ace6CoherenceReport *hakios_ace6_gpu_coherence_report(void);
const Ace6CoherencePlatform *hakios_ace6_gpu_coherence_platform(void);
#ifdef __cplusplus
}
#endif
#endif

/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_MEMORY_SERVICE_H
#define ACE6_CP_MEMORY_SERVICE_H
#include <stdint.h>
#include <stddef.h>
/* Coherence private ABI inlined above. */
typedef struct {
 uint32_t phase,enabled,prepared,published,checked,released,code,active;
 uint32_t bytes,table_bytes,sqe_bytes,aqe_bytes,table_lo,table_hi,data_lo,data_hi;
 uint32_t execution_armed,execution_stopped,immutable_checked,mutable_bytes;
 uint32_t secure_armed,secure_completed;
 uint32_t post_armed,post_committed,post_checked,post_hash,post_retired,post_retire_hash;
 uint32_t memwrite_armed,memwrite_stopped,memwrite_fence,memwrite_scratch,memwrite_rptr,memwrite_shadow,memwrite_bv;
 uint32_t coherence_armed,coherence_retired;
 uint32_t nop_armed,nop_stopped,nop_checked;
} Ace6CpMemoryReport;
/* Private fixed-buffer view; native ABI remains unchanged. Available only
 * while the published backing is pinned; no allocation or mapping occurs. */
typedef struct {uintptr_t ring,memptrs;uint32_t ring_bytes,memptrs_bytes;uintptr_t pwrup;uint32_t pwrup_bytes;uintptr_t scratch;uint32_t scratch_bytes;} Ace6CpSetupView;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_cp_images(const uint8_t **,size_t *,const uint8_t **,size_t *);
int hakios_ace6_gpu_cp_memory_enable(void);
int hakios_ace6_gpu_cp_memory_enabled(void);
unsigned hakios_ace6_gpu_cp_memory_active(void);
int hakios_ace6_gpu_cp_memory_prepare(void *,unsigned);
int hakios_ace6_gpu_cp_memory_publish(void);
int hakios_ace6_gpu_cp_memory_release(int);
int hakios_ace6_gpu_cp_memory_can_return(void);
int hakios_ace6_gpu_cp_memory_prepare_return(void);
const Ace6CpMemoryReport *hakios_ace6_gpu_cp_memory_report(void);
int hakios_ace6_gpu_cp_memory_setup_view(Ace6CpSetupView *);
int hakios_ace6_gpu_cp_memory_execution_begin(void);
int hakios_ace6_gpu_cp_memory_execution_stopped(int,int);
int hakios_ace6_gpu_cp_memory_secure_begin(void);
int hakios_ace6_gpu_cp_memory_secure_stopped(int,int);
int hakios_ace6_gpu_cp_memory_post_begin(int);
int hakios_ace6_gpu_cp_memory_post_commit(const void *,unsigned);
int hakios_ace6_gpu_cp_memory_memwrite_begin(int,int);
int hakios_ace6_gpu_cp_memory_memwrite_stopped(unsigned,unsigned,int,unsigned,unsigned,unsigned,int);
int hakios_ace6_gpu_cp_memory_coherence_begin(void);
int hakios_ace6_gpu_cp_memory_coherence_retired(int);
int hakios_ace6_gpu_cp_memory_coherence_stopped(unsigned,unsigned,int,unsigned,unsigned,unsigned,int);
#ifdef __cplusplus
}
#endif
#endif

/* SPDX-License-Identifier: MIT */
/* Generated from unchanged A830Cp::hwInit, Annibale 5/16/32, LLCC off. */
#ifndef ACE6_CP_INIT_WORDS_H
#define ACE6_CP_INIT_WORDS_H
#include <stdint.h>
typedef struct {uint32_t reg,value;} Ace6CpInitWord;
static const Ace6CpInitWord Ace6CpInitWords[]={
 {0x81cu,0x0u},
 {0x3c45u,0x0u},
 {0xau,0x0u},
 {0x62u,0x0u},
 {0x19eu,0xffffffffu},
 {0xf08u,0x4000000u},
 {0xf09u,0x0u},
 {0xae10u,0x4000000u},
 {0xae11u,0x0u},
 {0xe08u,0xfffff000u},
 {0xe09u,0x1ffffu},
 {0xe06u,0xfffff000u},
 {0xe07u,0x1ffffu},
 {0x1fc41u,0x4u},
 {0x81cu,0x2000u},
 {0x8700u,0x60u},
 {0x81cu,0x1000u},
 {0x8700u,0x60u},
 {0x8e08u,0x6u},
 {0x8f00u,0x20006u},
 {0x81cu,0x0u},
 {0xae02u,0x26u},
 {0xb604u,0x6u},
 {0xb607u,0x3fe05ff4u},
 {0xb608u,0x3fa0ebeeu},
 {0xb609u,0x3f5193edu},
 {0xb60au,0x3f0243f0u},
 {0xb60bu,0x0u},
 {0xb60cu,0x3fd093e8u},
 {0xb60du,0x3f4133dcu},
 {0xb60eu,0x3ea1dfdbu},
 {0xb60fu,0x3e0283e0u},
 {0xb610u,0xac2bu},
 {0xb611u,0xf01du},
 {0xb612u,0x114412u},
 {0xb613u,0x21980au},
 {0xb614u,0x51ec05u},
 {0xb615u,0x380eu},
 {0xb616u,0x3ff09001u},
 {0xb617u,0x3fc10bfau},
 {0xb618u,0x3f9193f7u},
 {0xb619u,0x3f7227f7u},
 {0xe11u,0x81u},
 {0x814u,0x101u},
 {0xe12u,0x10240e0u},
 {0x8u,0x22122212u},
 {0x440u,0x1u},
 {0x5ecu,0x1u},
 {0x10u,0x30u},
 {0x11u,0x30u},
 {0x9du,0x40u},
 {0xae0fu,0x3fu},
 {0xae08u,0x44000000u},
 {0xae09u,0xc00000u},
 {0xae0au,0x300000u},
 {0xae6bu,0x80u},
 {0xb600u,0x10100000u},
 {0xb602u,0x724u},
 {0xe01u,0x80000u},
 {0xf01u,0x1000u},
 {0xf02u,0x800u},
 {0xe04u,0x80000u},
 {0xe16u,0x100u},
 {0xe10u,0x20u},
 {0xdf0u,0x800u},
 {0x81cu,0x1000u},
 {0x8702u,0x800u},
 {0x9e0au,0x1u},
 {0x9e0du,0x10010000u},
 {0x9e64u,0x2u},
 {0x9e50u,0x3u},
 {0x9f20u,0x200u},
 {0x9e22u,0x400000u},
 {0x9e23u,0x500050u},
 {0x8e07u,0x68u},
 {0x8e09u,0xc000000u},
 {0x8f01u,0x7u},
 {0x8f02u,0x4000u},
 {0xa600u,0x8000u},
 {0xa639u,0x500050u},
 {0xa63au,0x600060u},
 {0xa63bu,0x200020u},
 {0xa63cu,0x100020u},
 {0x9741u,0x1u},
 {0x81cu,0x2000u},
 {0x8702u,0x800u},
 {0x9e0au,0x1u},
 {0x9e0du,0x10010000u},
 {0x9e64u,0x2u},
 {0x9e50u,0x3u},
 {0x9f20u,0x200u},
 {0x9e22u,0x400000u},
 {0x9e23u,0x500050u},
 {0xa600u,0x8000u},
 {0xa639u,0x500050u},
 {0xa63au,0x600060u},
 {0xa63bu,0x200020u},
 {0xa63cu,0x100020u},
 {0x9741u,0x1u},
 {0x81cu,0x0u},
 {0x2fu,0x40cfffffu},
 {0x58fu,0x40000000u},
 {0x23b0eu,0xff000000u},
 {0x1fc40u,0x20u},
 {0x1fc10u,0x1u},
 {0x81cu,0x1000u},
 {0x84eu,0xffff000bu},
 {0x81cu,0x2000u},
 {0x84eu,0xffff000bu},
 {0x81cu,0x0u},
 {0x850u,0xe8c0000u},
 {0x851u,0x22c03b4u},
 {0x852u,0x807c0440u},
 {0x853u,0x17c0580u},
 {0x854u,0x847c05e0u},
 {0x855u,0x14074au},
 {0x856u,0x980759u},
 {0x857u,0x789u},
 {0x858u,0x4c078cu},
 {0x859u,0x80a40800u},
 {0x85au,0x82bc0837u},
 {0x85bu,0x32408e7u},
 {0x85cu,0x830c08ecu},
 {0x85du,0x894009b1u},
 {0x85eu,0x40ce0u},
 {0x85fu,0xdf0u},
 {0x860u,0x80000df1u},
 {0x861u,0x80000e01u},
 {0x862u,0xfffc0e03u},
 {0x863u,0x83143c00u},
 {0x864u,0x7ffc3cc6u},
 {0x865u,0x87fc8600u},
 {0x866u,0x83fc8e00u},
 {0x867u,0x8f00u},
 {0x868u,0x86f88f01u},
 {0x869u,0x87fc9600u},
 {0x86au,0xb94981au},
 {0x86bu,0x87fc9e00u},
 {0x86cu,0x87fca600u},
 {0x86du,0x8000ae00u},
 {0x86eu,0x8010ae02u},
 {0x86fu,0x8018ae08u},
 {0x870u,0x8dbcae10u},
 {0x871u,0xfffcb600u},
 {0x872u,0xfffcdc00u},
 {0x873u,0x7ffcfc00u},
 {0x874u,0x80fd8400u},
 {0x875u,0x4fd8440u},
 {0x876u,0xfffd8580u},
 {0x877u,0xfffdb400u},
 {0x878u,0x91ddf400u},
 {0x879u,0x1e1df878u},
 {0x87au,0x8ca5f930u},
 {0x87bu,0xfffe0000u},
 {0x87cu,0x81fe7800u},
 {0x87du,0xe067880u},
 {0x87eu,0x80067882u},
 {0x88fu,0x80027c02u},
 {0x81cu,0x1000u},
 {0x8afu,0x80027c02u},
 {0x81cu,0x2000u},
 {0x8afu,0x80027c02u},
 {0x81cu,0x0u},
 {0x81cu,0x1000u},
 {0x84du,0x6fu},
 {0x8b8u,0x7e83f7fu},
 {0x8b4u,0x77fu},
 {0x81cu,0x2000u},
 {0x84du,0xfu},
 {0x8b8u,0x7e83f7fu},
 {0x8b4u,0x77fu},
 {0x81cu,0x4000u},
 {0x84du,0xfu},
 {0x8b8u,0x7e83f7fu},
 {0x8b4u,0x77fu},
 {0x81cu,0x5000u},
 {0x84du,0xfu},
 {0x8b8u,0x7e83f7fu},
 {0x8b4u,0x77fu},
 {0x81cu,0x6000u},
 {0x84du,0xfu},
 {0x8b8u,0x7e83f7fu},
 {0x8b4u,0x77fu},
 {0x81cu,0x7000u},
 {0x84du,0xfu},
 {0x8b8u,0x7e83f7fu},
 {0x8b4u,0x77fu},
 {0x81cu,0x0u},
 {0x8b6u,0x7f007fu},
 {0xf803u,0x0u},
 {0xf800u,0x0u},
 {0xf801u,0x0u},
 {0xf802u,0x0u},
};
static const uint32_t Ace6CpInitReads[]={
 0xau,
 0x6au,
 0x81cu,
 0x8b5u,
 0x3c45u,
 0x1fc40u,
};
enum {Ace6CpInitWordCount=sizeof Ace6CpInitWords/sizeof Ace6CpInitWords[0],Ace6CpInitReadCount=sizeof Ace6CpInitReads/sizeof Ace6CpInitReads[0]};
#endif

/* SPDX-License-Identifier: MIT */
/* Generated from pinned programGmemProtect/patchPwrup and explicit readback. */
#ifndef ACE6_CP_POST_WORDS_H
#define ACE6_CP_POST_WORDS_H
#include <stdint.h>
typedef struct {uint32_t kind,reg,value,aperture,capture;} Ace6CpPostOp;
static const Ace6CpPostOp Ace6CpPostOps[]={
 {1,0x81cu,0x1000u,0x0u,0},
 {3,0x0u,0x0u,0x1000u,0},
 {2,0x81cu,0x0u,0x1000u,0},
 {1,0x8e09u,0xc000000u,0x1000u,0},
 {1,0x81cu,0x0u,0x1000u,0},
 {3,0x0u,0x0u,0x0u,0},
 {2,0x81cu,0x0u,0x0u,0},
 {1,0x81cu,0x1000u,0x0u,0},
 {3,0x0u,0x0u,0x1000u,0},
 {2,0x81cu,0x0u,0x1000u,0},
 {2,0x8e09u,0x0u,0x1000u,0},
 {1,0x81cu,0x0u,0x1000u,0},
 {3,0x0u,0x0u,0x0u,0},
 {2,0x81cu,0x0u,0x0u,0},
 {1,0x81cu,0x0u,0x0u,0},
 {3,0x0u,0x0u,0x0u,0},
 {2,0x81cu,0x0u,0x0u,0},
 {2,0x440u,0x0u,0x0u,1},
 {2,0x58fu,0x0u,0x0u,2},
 {2,0x5ecu,0x0u,0x0u,3},
 {2,0xae02u,0x0u,0x0u,4},
 {2,0xae12u,0x0u,0x0u,5},
 {2,0xae13u,0x0u,0x0u,6},
 {2,0xae08u,0x0u,0x0u,7},
 {2,0xae09u,0x0u,0x0u,8},
 {2,0xae0au,0x0u,0x0u,9},
 {2,0xae0fu,0x0u,0x0u,10},
 {2,0xae6cu,0x0u,0x0u,11},
 {2,0x8b6u,0x0u,0x0u,12},
 {2,0x460u,0x0u,0x0u,13},
 {2,0x850u,0x0u,0x0u,14},
 {2,0x851u,0x0u,0x0u,15},
 {2,0x852u,0x0u,0x0u,16},
 {2,0x853u,0x0u,0x0u,17},
 {2,0x854u,0x0u,0x0u,18},
 {2,0x855u,0x0u,0x0u,19},
 {2,0x856u,0x0u,0x0u,20},
 {2,0x857u,0x0u,0x0u,21},
 {2,0x858u,0x0u,0x0u,22},
 {2,0x859u,0x0u,0x0u,23},
 {2,0x85au,0x0u,0x0u,24},
 {2,0x85bu,0x0u,0x0u,25},
 {2,0x85cu,0x0u,0x0u,26},
 {2,0x85du,0x0u,0x0u,27},
 {2,0x85eu,0x0u,0x0u,28},
 {2,0x85fu,0x0u,0x0u,29},
 {2,0x860u,0x0u,0x0u,30},
 {2,0x861u,0x0u,0x0u,31},
 {2,0x862u,0x0u,0x0u,32},
 {2,0x863u,0x0u,0x0u,33},
 {2,0x864u,0x0u,0x0u,34},
 {2,0x865u,0x0u,0x0u,35},
 {2,0x866u,0x0u,0x0u,36},
 {2,0x867u,0x0u,0x0u,37},
 {2,0x868u,0x0u,0x0u,38},
 {2,0x869u,0x0u,0x0u,39},
 {2,0x86au,0x0u,0x0u,40},
 {2,0x86bu,0x0u,0x0u,41},
 {2,0x86cu,0x0u,0x0u,42},
 {2,0x86du,0x0u,0x0u,43},
 {2,0x86eu,0x0u,0x0u,44},
 {2,0x86fu,0x0u,0x0u,45},
 {2,0x870u,0x0u,0x0u,46},
 {2,0x871u,0x0u,0x0u,47},
 {2,0x872u,0x0u,0x0u,48},
 {2,0x873u,0x0u,0x0u,49},
 {2,0x874u,0x0u,0x0u,50},
 {2,0x875u,0x0u,0x0u,51},
 {2,0x876u,0x0u,0x0u,52},
 {2,0x877u,0x0u,0x0u,53},
 {2,0x878u,0x0u,0x0u,54},
 {2,0x879u,0x0u,0x0u,55},
 {2,0x87au,0x0u,0x0u,56},
 {2,0x87bu,0x0u,0x0u,57},
 {2,0x87cu,0x0u,0x0u,58},
 {2,0x87du,0x0u,0x0u,59},
 {2,0x87eu,0x0u,0x0u,60},
 {2,0x87fu,0x0u,0x0u,61},
 {2,0x880u,0x0u,0x0u,62},
 {2,0x881u,0x0u,0x0u,63},
 {2,0x882u,0x0u,0x0u,64},
 {2,0x883u,0x0u,0x0u,65},
 {2,0x884u,0x0u,0x0u,66},
 {2,0x885u,0x0u,0x0u,67},
 {2,0x886u,0x0u,0x0u,68},
 {2,0x887u,0x0u,0x0u,69},
 {2,0x888u,0x0u,0x0u,70},
 {2,0x889u,0x0u,0x0u,71},
 {2,0x88au,0x0u,0x0u,72},
 {2,0x88bu,0x0u,0x0u,73},
 {2,0x88cu,0x0u,0x0u,74},
 {2,0x88du,0x0u,0x0u,75},
 {2,0x88eu,0x0u,0x0u,76},
 {2,0x88fu,0x0u,0x0u,77},
 {2,0xe01u,0x0u,0x0u,78},
 {2,0xe10u,0x0u,0x0u,79},
 {2,0xe12u,0x0u,0x0u,80},
 {2,0xe04u,0x0u,0x0u,81},
 {2,0xf01u,0x0u,0x0u,82},
 {2,0xf02u,0x0u,0x0u,83},
 {2,0xf08u,0x0u,0x0u,84},
 {2,0xf09u,0x0u,0x0u,85},
 {2,0xf0au,0x0u,0x0u,86},
 {2,0xf0bu,0x0u,0x0u,87},
 {2,0xf06u,0x0u,0x0u,88},
 {2,0xf07u,0x0u,0x0u,89},
 {2,0xf04u,0x0u,0x0u,90},
 {2,0xf05u,0x0u,0x0u,91},
 {2,0xe16u,0x0u,0x0u,92},
 {2,0xe06u,0x0u,0x0u,93},
 {2,0xe07u,0x0u,0x0u,94},
 {2,0xe08u,0x0u,0x0u,95},
 {2,0xe09u,0x0u,0x0u,96},
 {2,0xe11u,0x0u,0x0u,97},
 {2,0xdf0u,0x0u,0x0u,98},
 {2,0x8f00u,0x0u,0x0u,99},
 {2,0xae6bu,0x0u,0x0u,100},
 {2,0xae10u,0x0u,0x0u,101},
 {2,0xae11u,0x0u,0x0u,102},
 {2,0xae6du,0x0u,0x0u,103},
 {2,0xb604u,0x0u,0x0u,104},
 {2,0xb600u,0x0u,0x0u,105},
 {2,0xb602u,0x0u,0x0u,106},
 {2,0xb606u,0x0u,0x0u,107},
 {2,0xb607u,0x0u,0x0u,108},
 {2,0xb608u,0x0u,0x0u,109},
 {2,0xb609u,0x0u,0x0u,110},
 {2,0xb60au,0x0u,0x0u,111},
 {2,0xb60bu,0x0u,0x0u,112},
 {2,0xb60cu,0x0u,0x0u,113},
 {2,0xb60du,0x0u,0x0u,114},
 {2,0xb60eu,0x0u,0x0u,115},
 {2,0xb60fu,0x0u,0x0u,116},
 {2,0xb610u,0x0u,0x0u,117},
 {2,0xb611u,0x0u,0x0u,118},
 {2,0xb612u,0x0u,0x0u,119},
 {2,0xb613u,0x0u,0x0u,120},
 {2,0xb614u,0x0u,0x0u,121},
 {2,0xb615u,0x0u,0x0u,122},
 {2,0xb616u,0x0u,0x0u,123},
 {2,0xb617u,0x0u,0x0u,124},
 {2,0xb618u,0x0u,0x0u,125},
 {2,0xb619u,0x0u,0x0u,126},
 {1,0x81cu,0x1000u,0x0u,0},
 {3,0x0u,0x0u,0x1000u,0},
 {2,0x81cu,0x0u,0x1000u,0},
 {2,0x8b4u,0x0u,0x1000u,127},
 {2,0x8b8u,0x0u,0x1000u,128},
 {2,0x84eu,0x0u,0x1000u,129},
 {2,0x8afu,0x0u,0x1000u,130},
 {2,0x8600u,0x0u,0x1000u,131},
 {2,0x8700u,0x0u,0x1000u,132},
 {2,0x8702u,0x0u,0x1000u,133},
 {2,0x8e07u,0x0u,0x1000u,134},
 {2,0x8e06u,0x0u,0x1000u,135},
 {2,0x8e08u,0x0u,0x1000u,136},
 {2,0x8f00u,0x0u,0x1000u,137},
 {2,0x8f01u,0x0u,0x1000u,138},
 {2,0x8f02u,0x0u,0x1000u,139},
 {2,0x8e09u,0x0u,0x1000u,140},
 {2,0x8e50u,0x0u,0x1000u,141},
 {2,0x9741u,0x0u,0x1000u,142},
 {2,0x9e50u,0x0u,0x1000u,143},
 {2,0x9f20u,0x0u,0x1000u,144},
 {2,0x9e22u,0x0u,0x1000u,145},
 {2,0x9e23u,0x0u,0x1000u,146},
 {2,0x9e0au,0x0u,0x1000u,147},
 {2,0x9e0du,0x0u,0x1000u,148},
 {2,0x9e64u,0x0u,0x1000u,149},
 {2,0xa639u,0x0u,0x1000u,150},
 {2,0xa63au,0x0u,0x1000u,151},
 {2,0xa63bu,0x0u,0x1000u,152},
 {2,0xa63cu,0x0u,0x1000u,153},
 {2,0xa600u,0x0u,0x1000u,154},
 {1,0x81cu,0x2000u,0x1000u,0},
 {3,0x0u,0x0u,0x2000u,0},
 {2,0x81cu,0x0u,0x2000u,0},
 {2,0x8b4u,0x0u,0x2000u,155},
 {2,0x8b8u,0x0u,0x2000u,156},
 {2,0x84eu,0x0u,0x2000u,157},
 {2,0x8afu,0x0u,0x2000u,158},
 {2,0x8600u,0x0u,0x2000u,159},
 {2,0x8700u,0x0u,0x2000u,160},
 {2,0x8702u,0x0u,0x2000u,161},
 {2,0x9741u,0x0u,0x2000u,162},
 {2,0x9e50u,0x0u,0x2000u,163},
 {2,0x9f20u,0x0u,0x2000u,164},
 {2,0x9e22u,0x0u,0x2000u,165},
 {2,0x9e23u,0x0u,0x2000u,166},
 {2,0x9e0au,0x0u,0x2000u,167},
 {2,0x9e0du,0x0u,0x2000u,168},
 {2,0x9e64u,0x0u,0x2000u,169},
 {2,0xa639u,0x0u,0x2000u,170},
 {2,0xa63au,0x0u,0x2000u,171},
 {2,0xa63bu,0x0u,0x2000u,172},
 {2,0xa63cu,0x0u,0x2000u,173},
 {2,0xa600u,0x0u,0x2000u,174},
 {1,0x81cu,0x3000u,0x2000u,0},
 {3,0x0u,0x0u,0x3000u,0},
 {2,0x81cu,0x0u,0x3000u,0},
 {2,0x8b4u,0x0u,0x3000u,175},
 {2,0x8b8u,0x0u,0x3000u,176},
 {2,0x84eu,0x0u,0x3000u,177},
 {2,0x8afu,0x0u,0x3000u,178},
 {1,0x81cu,0x4000u,0x3000u,0},
 {3,0x0u,0x0u,0x4000u,0},
 {2,0x81cu,0x0u,0x4000u,0},
 {2,0x8b4u,0x0u,0x4000u,179},
 {2,0x8b8u,0x0u,0x4000u,180},
 {1,0x81cu,0x5000u,0x4000u,0},
 {3,0x0u,0x0u,0x5000u,0},
 {2,0x81cu,0x0u,0x5000u,0},
 {2,0x8b4u,0x0u,0x5000u,181},
 {2,0x8b8u,0x0u,0x5000u,182},
 {1,0x81cu,0x6000u,0x5000u,0},
 {3,0x0u,0x0u,0x6000u,0},
 {2,0x81cu,0x0u,0x6000u,0},
 {2,0x8b4u,0x0u,0x6000u,183},
 {2,0x8b8u,0x0u,0x6000u,184},
 {1,0x81cu,0x7000u,0x6000u,0},
 {3,0x0u,0x0u,0x7000u,0},
 {2,0x81cu,0x0u,0x7000u,0},
 {2,0x8b4u,0x0u,0x7000u,185},
 {2,0x8b8u,0x0u,0x7000u,186},
 {1,0x81cu,0x0u,0x7000u,0},
 {3,0x0u,0x0u,0x0u,0},
 {2,0x81cu,0x0u,0x0u,0},
 {3,0x0u,0x0u,0x0u,0},
};
typedef struct {uint32_t value,capture;} Ace6CpPostImageWord;
static const Ace6CpPostImageWord Ace6CpPostImage[]={
 {0x0u,0},
 {0x0u,0},
 {0x0u,0},
 {0x3c314du,0},
 {0x440u,0},
 {0x0u,1},
 {0x58fu,0},
 {0x0u,2},
 {0x5ecu,0},
 {0x0u,3},
 {0xae02u,0},
 {0x0u,4},
 {0xae12u,0},
 {0x0u,5},
 {0xae13u,0},
 {0x0u,6},
 {0xae08u,0},
 {0x0u,7},
 {0xae09u,0},
 {0x0u,8},
 {0xae0au,0},
 {0x0u,9},
 {0xae0fu,0},
 {0x0u,10},
 {0xae6cu,0},
 {0x0u,11},
 {0x8b6u,0},
 {0x0u,12},
 {0x460u,0},
 {0x0u,13},
 {0x850u,0},
 {0x0u,14},
 {0x851u,0},
 {0x0u,15},
 {0x852u,0},
 {0x0u,16},
 {0x853u,0},
 {0x0u,17},
 {0x854u,0},
 {0x0u,18},
 {0x855u,0},
 {0x0u,19},
 {0x856u,0},
 {0x0u,20},
 {0x857u,0},
 {0x0u,21},
 {0x858u,0},
 {0x0u,22},
 {0x859u,0},
 {0x0u,23},
 {0x85au,0},
 {0x0u,24},
 {0x85bu,0},
 {0x0u,25},
 {0x85cu,0},
 {0x0u,26},
 {0x85du,0},
 {0x0u,27},
 {0x85eu,0},
 {0x0u,28},
 {0x85fu,0},
 {0x0u,29},
 {0x860u,0},
 {0x0u,30},
 {0x861u,0},
 {0x0u,31},
 {0x862u,0},
 {0x0u,32},
 {0x863u,0},
 {0x0u,33},
 {0x864u,0},
 {0x0u,34},
 {0x865u,0},
 {0x0u,35},
 {0x866u,0},
 {0x0u,36},
 {0x867u,0},
 {0x0u,37},
 {0x868u,0},
 {0x0u,38},
 {0x869u,0},
 {0x0u,39},
 {0x86au,0},
 {0x0u,40},
 {0x86bu,0},
 {0x0u,41},
 {0x86cu,0},
 {0x0u,42},
 {0x86du,0},
 {0x0u,43},
 {0x86eu,0},
 {0x0u,44},
 {0x86fu,0},
 {0x0u,45},
 {0x870u,0},
 {0x0u,46},
 {0x871u,0},
 {0x0u,47},
 {0x872u,0},
 {0x0u,48},
 {0x873u,0},
 {0x0u,49},
 {0x874u,0},
 {0x0u,50},
 {0x875u,0},
 {0x0u,51},
 {0x876u,0},
 {0x0u,52},
 {0x877u,0},
 {0x0u,53},
 {0x878u,0},
 {0x0u,54},
 {0x879u,0},
 {0x0u,55},
 {0x87au,0},
 {0x0u,56},
 {0x87bu,0},
 {0x0u,57},
 {0x87cu,0},
 {0x0u,58},
 {0x87du,0},
 {0x0u,59},
 {0x87eu,0},
 {0x0u,60},
 {0x87fu,0},
 {0x0u,61},
 {0x880u,0},
 {0x0u,62},
 {0x881u,0},
 {0x0u,63},
 {0x882u,0},
 {0x0u,64},
 {0x883u,0},
 {0x0u,65},
 {0x884u,0},
 {0x0u,66},
 {0x885u,0},
 {0x0u,67},
 {0x886u,0},
 {0x0u,68},
 {0x887u,0},
 {0x0u,69},
 {0x888u,0},
 {0x0u,70},
 {0x889u,0},
 {0x0u,71},
 {0x88au,0},
 {0x0u,72},
 {0x88bu,0},
 {0x0u,73},
 {0x88cu,0},
 {0x0u,74},
 {0x88du,0},
 {0x0u,75},
 {0x88eu,0},
 {0x0u,76},
 {0x88fu,0},
 {0x0u,77},
 {0xe01u,0},
 {0x0u,78},
 {0xe10u,0},
 {0x0u,79},
 {0xe12u,0},
 {0x0u,80},
 {0xe04u,0},
 {0x0u,81},
 {0xf01u,0},
 {0x0u,82},
 {0xf02u,0},
 {0x0u,83},
 {0xf08u,0},
 {0x0u,84},
 {0xf09u,0},
 {0x0u,85},
 {0xf0au,0},
 {0x0u,86},
 {0xf0bu,0},
 {0x0u,87},
 {0xf06u,0},
 {0x0u,88},
 {0xf07u,0},
 {0x0u,89},
 {0xf04u,0},
 {0x0u,90},
 {0xf05u,0},
 {0x0u,91},
 {0xe16u,0},
 {0x0u,92},
 {0xe06u,0},
 {0x0u,93},
 {0xe07u,0},
 {0x0u,94},
 {0xe08u,0},
 {0x0u,95},
 {0xe09u,0},
 {0x0u,96},
 {0xe11u,0},
 {0x0u,97},
 {0xdf0u,0},
 {0x0u,98},
 {0x8f00u,0},
 {0x0u,99},
 {0xae6bu,0},
 {0x0u,100},
 {0xae10u,0},
 {0x0u,101},
 {0xae11u,0},
 {0x0u,102},
 {0xae6du,0},
 {0x0u,103},
 {0xb604u,0},
 {0x0u,104},
 {0xb600u,0},
 {0x0u,105},
 {0xb602u,0},
 {0x0u,106},
 {0xb606u,0},
 {0x0u,107},
 {0xb607u,0},
 {0x0u,108},
 {0xb608u,0},
 {0x0u,109},
 {0xb609u,0},
 {0x0u,110},
 {0xb60au,0},
 {0x0u,111},
 {0xb60bu,0},
 {0x0u,112},
 {0xb60cu,0},
 {0x0u,113},
 {0xb60du,0},
 {0x0u,114},
 {0xb60eu,0},
 {0x0u,115},
 {0xb60fu,0},
 {0x0u,116},
 {0xb610u,0},
 {0x0u,117},
 {0xb611u,0},
 {0x0u,118},
 {0xb612u,0},
 {0x0u,119},
 {0xb613u,0},
 {0x0u,120},
 {0xb614u,0},
 {0x0u,121},
 {0xb615u,0},
 {0x0u,122},
 {0xb616u,0},
 {0x0u,123},
 {0xb617u,0},
 {0x0u,124},
 {0xb618u,0},
 {0x0u,125},
 {0xb619u,0},
 {0x0u,126},
 {0x1000u,0},
 {0x8b4u,0},
 {0x0u,127},
 {0x1000u,0},
 {0x8b8u,0},
 {0x0u,128},
 {0x1000u,0},
 {0x84eu,0},
 {0x0u,129},
 {0x1000u,0},
 {0x8afu,0},
 {0x0u,130},
 {0x1000u,0},
 {0x8600u,0},
 {0x0u,131},
 {0x1000u,0},
 {0x8700u,0},
 {0x0u,132},
 {0x1000u,0},
 {0x8702u,0},
 {0x0u,133},
 {0x1000u,0},
 {0x8e07u,0},
 {0x0u,134},
 {0x1000u,0},
 {0x8e06u,0},
 {0x0u,135},
 {0x1000u,0},
 {0x8e08u,0},
 {0x0u,136},
 {0x1000u,0},
 {0x8f00u,0},
 {0x0u,137},
 {0x1000u,0},
 {0x8f01u,0},
 {0x0u,138},
 {0x1000u,0},
 {0x8f02u,0},
 {0x0u,139},
 {0x1000u,0},
 {0x8e09u,0},
 {0x0u,140},
 {0x1000u,0},
 {0x8e50u,0},
 {0x0u,141},
 {0x1000u,0},
 {0x9741u,0},
 {0x0u,142},
 {0x1000u,0},
 {0x9e50u,0},
 {0x0u,143},
 {0x1000u,0},
 {0x9f20u,0},
 {0x0u,144},
 {0x1000u,0},
 {0x9e22u,0},
 {0x0u,145},
 {0x1000u,0},
 {0x9e23u,0},
 {0x0u,146},
 {0x1000u,0},
 {0x9e0au,0},
 {0x0u,147},
 {0x1000u,0},
 {0x9e0du,0},
 {0x0u,148},
 {0x1000u,0},
 {0x9e64u,0},
 {0x0u,149},
 {0x1000u,0},
 {0xa639u,0},
 {0x0u,150},
 {0x1000u,0},
 {0xa63au,0},
 {0x0u,151},
 {0x1000u,0},
 {0xa63bu,0},
 {0x0u,152},
 {0x1000u,0},
 {0xa63cu,0},
 {0x0u,153},
 {0x1000u,0},
 {0xa600u,0},
 {0x0u,154},
 {0x2000u,0},
 {0x8b4u,0},
 {0x0u,155},
 {0x2000u,0},
 {0x8b8u,0},
 {0x0u,156},
 {0x2000u,0},
 {0x84eu,0},
 {0x0u,157},
 {0x2000u,0},
 {0x8afu,0},
 {0x0u,158},
 {0x2000u,0},
 {0x8600u,0},
 {0x0u,159},
 {0x2000u,0},
 {0x8700u,0},
 {0x0u,160},
 {0x2000u,0},
 {0x8702u,0},
 {0x0u,161},
 {0x2000u,0},
 {0x9741u,0},
 {0x0u,162},
 {0x2000u,0},
 {0x9e50u,0},
 {0x0u,163},
 {0x2000u,0},
 {0x9f20u,0},
 {0x0u,164},
 {0x2000u,0},
 {0x9e22u,0},
 {0x0u,165},
 {0x2000u,0},
 {0x9e23u,0},
 {0x0u,166},
 {0x2000u,0},
 {0x9e0au,0},
 {0x0u,167},
 {0x2000u,0},
 {0x9e0du,0},
 {0x0u,168},
 {0x2000u,0},
 {0x9e64u,0},
 {0x0u,169},
 {0x2000u,0},
 {0xa639u,0},
 {0x0u,170},
 {0x2000u,0},
 {0xa63au,0},
 {0x0u,171},
 {0x2000u,0},
 {0xa63bu,0},
 {0x0u,172},
 {0x2000u,0},
 {0xa63cu,0},
 {0x0u,173},
 {0x2000u,0},
 {0xa600u,0},
 {0x0u,174},
 {0x3000u,0},
 {0x8b4u,0},
 {0x0u,175},
 {0x3000u,0},
 {0x8b8u,0},
 {0x0u,176},
 {0x3000u,0},
 {0x84eu,0},
 {0x0u,177},
 {0x3000u,0},
 {0x8afu,0},
 {0x0u,178},
 {0x4000u,0},
 {0x8b4u,0},
 {0x0u,179},
 {0x4000u,0},
 {0x8b8u,0},
 {0x0u,180},
 {0x5000u,0},
 {0x8b4u,0},
 {0x0u,181},
 {0x5000u,0},
 {0x8b8u,0},
 {0x0u,182},
 {0x6000u,0},
 {0x8b4u,0},
 {0x0u,183},
 {0x6000u,0},
 {0x8b8u,0},
 {0x0u,184},
 {0x7000u,0},
 {0x8b4u,0},
 {0x0u,185},
 {0x7000u,0},
 {0x8b8u,0},
 {0x0u,186},
};
enum {Ace6CpPostOpCount=228,Ace6CpPostVerifyEnd=14,Ace6CpPostSampleCount=186,Ace6CpPostImageBytes=1744,Ace6CpPostPageBytes=4096};
#endif

/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_POST_LEASE_H
#define ACE6_CP_POST_LEASE_H
#include <stdint.h>
/* Pinned registers inlined above. */
/* Post transcript inlined. */
typedef struct {
 uint32_t required,done,index,samples,aperture,gmem,reads,writes,barriers,all_ones;
 uint32_t checked,page_hash;
 uint32_t values[Ace6CpPostSampleCount];
} Ace6CpPostState;
static __attribute__((unused)) inline int Ace6CpPostAllowed(const Ace6CpPostState *p,unsigned kind,uint32_t reg,uint32_t value)
{
 if(!p->required||p->done||p->index>=Ace6CpPostOpCount)return 0;
 const Ace6CpPostOp *op=&Ace6CpPostOps[p->index];
 return op->kind==kind&&op->reg==reg&&op->aperture==p->aperture&&(kind!=1||op->value==value);
}
static __attribute__((unused)) inline int Ace6CpPostDataRead(const Ace6CpPostState *p,uint32_t reg)
{return Ace6CpPostAllowed(p,2,reg,0)&&Ace6CpPostOps[p->index].capture!=0;}
static __attribute__((unused)) inline int Ace6CpPostRead(Ace6CpPostState *p,uint32_t reg,uint32_t value)
{
 if(!Ace6CpPostAllowed(p,2,reg,0))return -1;
 const unsigned capture=Ace6CpPostOps[p->index].capture;
 if(capture){if(capture!=p->samples+1||capture>Ace6CpPostSampleCount)return -1;p->values[p->samples++]=value;if(value==UINT32_MAX)p->all_ones++;}
 else if(reg==A8XX_RB_GC_GMEM_PROTECT)p->gmem=value;
 p->reads++;p->index++;return 0;
}
static __attribute__((unused)) inline int Ace6CpPostWrite(Ace6CpPostState *p,uint32_t reg,uint32_t value)
{
 if(!Ace6CpPostAllowed(p,1,reg,value))return -1;
 if(reg==A8XX_CP_APERTURE_CNTL_HOST)p->aperture=value;
 p->writes++;p->index++;return 0;
}
static __attribute__((unused)) inline int Ace6CpPostBarrier(Ace6CpPostState *p)
{if(!Ace6CpPostAllowed(p,3,0,0))return -1;p->barriers++;p->index++;return 0;}
static __attribute__((unused)) inline uint32_t Ace6CpPostHash(const uint8_t *p,unsigned bytes)
{uint32_t h=2166136261u;for(unsigned n=0;n<bytes;++n){h^=p[n];h*=16777619u;}return h;}
static __attribute__((unused)) inline int Ace6CpPostExpected(const Ace6CpPostState *p,uint32_t page[1024])
{
 if(!p||!page||p->index!=Ace6CpPostOpCount||p->samples!=Ace6CpPostSampleCount||p->aperture||p->gmem!=0x0c000000)return -1;
 for(unsigned n=0;n<1024;++n)page[n]=0;
 for(unsigned n=0;n<Ace6CpPostImageBytes/4;++n){
  const Ace6CpPostImageWord *w=&Ace6CpPostImage[n];
  if(w->capture>Ace6CpPostSampleCount)return -1;
  page[n]=w->capture?p->values[w->capture-1]:w->value;
 }return 0;
}
#endif

/* SPDX-License-Identifier: MIT */
#ifndef ADRENO_PM4_H
#define ADRENO_PM4_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    AdrenoPM4Success = 0,
    AdrenoPM4InvalidArgument,
    AdrenoPM4InvalidHeader,
    AdrenoPM4Truncated,
    AdrenoPM4Capacity
} AdrenoPM4Status;

typedef struct {
    size_t header_word;
    uint32_t type;          /* 4 (register sequence) or 7 (opcode). */
    uint32_t identifier;    /* Register index or opcode; NOT authorization. */
    uint32_t payload_words;
} AdrenoPM4Packet;

/* Supported emission profile: 18-bit registers, 1..127 values; 7-bit
 * opcodes, 0..16383 values. No silent masking. Failure preserves *header. */
AdrenoPM4Status AdrenoPM4Type4(uint32_t reg, uint32_t count, uint32_t *header);
AdrenoPM4Status AdrenoPM4Type7(uint32_t opcode, uint32_t count, uint32_t *header);

/* Structural decoding only. A successful plan DOES NOT authorize register
 * writes, addresses, opcodes, indirect buffers or hardware submission.
 * Input is an immutable array of logical 32-bit words (little-endian on
 * the target). All extents must be real caller-owned accessible storage.
 * Input, output and count must not alias; input must remain immutable.
 * Validate the whole input and capacity before writing any packet record.
 * On failure, *count=0 and output is untouched. Empty input succeeds.
 * No allocation, recursion, payload interpretation, MMIO or completion. */
AdrenoPM4Status AdrenoPM4Plan(const uint32_t *words, size_t word_count,
    AdrenoPM4Packet *output, size_t capacity, size_t *count);
#ifdef __cplusplus
}
#endif
#endif

/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_EXECUTION_MEMORY_H
#define ACE6_CP_EXECUTION_MEMORY_H
/* Pinned registers inlined above. */
/* Pinned PM4 declarations inlined. */
/* This one-shot experiment has exactly THREAD_CONTROL + CP_ME_INIT.
 * Compare CPU-produced ring words independently of the ring implementation.
 * Only two pointer shadows and the mapped 4 KiB pwrup page may be written
 * by the device. Every firmware byte, gap, scratch byte and other ring word
 * remains immutable. Acceptance is meaningful only after true DMA halt. */
static __attribute__((unused)) inline int Ace6CpExecutionPacket(uint32_t words[10])
{
 if(!words||AdrenoPM4Type7(A8XX_PM4_CP_THREAD_CONTROL,1,&words[0])!=AdrenoPM4Success||
  AdrenoPM4Type7(A8XX_PM4_CP_ME_INIT,A830_CP_ME_INIT_DWORDS,&words[2])!=AdrenoPM4Success)return -1;
 words[1]=A830_CP_THREAD_CONTROL_INIT;words[3]=A830_CP_ME_INIT_FEATURES;
 words[4]=A830_CP_ME_INIT_HW_CONTEXTS;words[5]=A830_CP_ME_INIT_ERROR_DETECT;
 words[6]=A830_CP_ME_INIT_OPERATION_MODE;words[7]=(uint32_t)A830_GPU_VA_PWRUP;
 words[8]=0;words[9]=A830_CP_ME_INIT_DYN_TRIPLETS;return 0;
}
static __attribute__((unused)) inline int Ace6CpExecutionMutable(uint32_t offset)
{
 return (offset>=0x30000&&offset<0x31000)||
  (offset>=0x2c000&&offset<0x2c004)||(offset>=0x2c008&&offset<0x2c00c);
}
static __attribute__((unused)) inline int Ace6CpSecurePacket(uint32_t words[12])
{
 if(!words||Ace6CpExecutionPacket(words)||
  AdrenoPM4Type7(A8XX_PM4_CP_SET_SECURE_MODE,1,&words[10])!=AdrenoPM4Success)return -1;
 words[11]=0;return 0;
}
#endif

/* SPDX-License-Identifier: MIT */
#ifndef ACE6_MEM_WRITE_CONTRACT_H
#define ACE6_MEM_WRITE_CONTRACT_H
/* Packet contract inlined. */
/* Preparation only: no production callback binds this contract yet.
 * Fixed raw prefix 10+2, then CP_MEM_WRITE plus the pinned ring's 7-word
 * timestamp fence. No shader, IB, framed submission or arbitrary address.
 * IRQ-request bit stays in the upstream packet; GPU INT mask stays zero.
 * A polled completion is not proof of GPU-origin interrupt delivery. */
enum {Ace6MemWriteValue=0x08750830,Ace6MemWriteWords=23,Ace6MemWriteFence=1};
typedef struct {
 uint32_t phase,kicks,submitted,completed,stopped,retired,code;
} Ace6MemWriteLease;
static __attribute__((unused)) inline int Ace6MemWriteBad(Ace6MemWriteLease *s,unsigned code)
{if(!s->code)s->code=code;s->phase=5;return -1;}
static __attribute__((unused)) inline int Ace6MemWriteCanReturn(const Ace6MemWriteLease *s)
{return (s->phase==0||s->phase==4)&&!s->code;}
static __attribute__((unused)) inline int Ace6MemWriteExpected(uint32_t w[23])
{
 if(!w||Ace6CpSecurePacket(w)||AdrenoPM4Type7(A8XX_PM4_CP_MEM_WRITE,3,&w[12])!=AdrenoPM4Success||
  AdrenoPM4Type4(A8XX_CP_SCRATCH_GLOBAL(2),1,&w[16])!=AdrenoPM4Success||
  AdrenoPM4Type7(A8XX_PM4_CP_EVENT_WRITE7,4,&w[18])!=AdrenoPM4Success)return -1;
 w[13]=(uint32_t)A830_GPU_VA_SCRATCH;w[14]=0;w[15]=Ace6MemWriteValue;
 w[17]=1;w[19]=A8XX_EVENT_CACHE_CLEAN|A8XX_CP_EVENT_WRITE7_WRITE_ENABLED|A8XX_CP_EVENT_WRITE7_IRQ;
 w[20]=(uint32_t)A830_GPU_VA_MEMPTRS+4;w[21]=0;w[22]=1;return 0;
}
static __attribute__((unused)) inline int Ace6MemWriteBegin(Ace6MemWriteLease *s,int post_ready,int resident,int pinned)
{if(!s||s->phase||!post_ready||!resident||!pinned)return -1;s->phase=1;return 0;}
static __attribute__((unused)) inline int Ace6MemWriteCheckRing(const volatile uint32_t *ring,unsigned words)
{
 uint32_t expected[23]={};if(!ring||words!=8192||Ace6MemWriteExpected(expected))return -1;
 for(unsigned n=0;n<words;++n)if(ring[n]!=(n<23?expected[n]:0u))return -1;return 0;
}
static __attribute__((unused)) inline int Ace6MemWriteKick(Ace6MemWriteLease *s,const volatile uint32_t *ring,unsigned words,uint32_t wptr)
{
 if(s->phase!=1||s->kicks>=200||wptr!=23||Ace6MemWriteCheckRing(ring,words))return Ace6MemWriteBad(s,1);
 s->kicks++;return 0; /* Before I/O: a failed write may already be effective. */
}
static __attribute__((unused)) inline int Ace6MemWriteKickResult(Ace6MemWriteLease *s,int rc)
{return s->phase!=1?-1:(rc?Ace6MemWriteBad(s,2):0);}
static __attribute__((unused)) inline int Ace6MemWriteSubmitted(Ace6MemWriteLease *s,int rc,unsigned fence,unsigned submissions,unsigned wptr)
{
 if(s->phase!=1)return -1;
 if(rc||!s->kicks||fence!=1||submissions!=3||wptr!=23)return Ace6MemWriteBad(s,3);
 s->submitted=1;s->phase=2;return 0;
}
static __attribute__((unused)) inline int Ace6MemWriteCompleted(Ace6MemWriteLease *s,int wait_ok,unsigned retired_fence,unsigned observed,
 unsigned rptr,unsigned shadow,unsigned bv_shadow,unsigned scratch)
{
 if(s->phase!=2)return -1;
 if(!wait_ok||retired_fence!=1||observed!=1||rptr!=23||shadow!=23||bv_shadow>=8192||scratch!=Ace6MemWriteValue)
  return Ace6MemWriteBad(s,4);
 s->completed=1;return 0;
}
static __attribute__((unused)) inline int Ace6MemWriteStopped(Ace6MemWriteLease *s,int idle,int halt_written,unsigned gx,unsigned client,unsigned arb,int irq_mask_zero)
{
 if(s->phase!=2||!s->completed)return -1;
 if(!idle||!halt_written||!(gx&1)||!(client&1)||!(arb&2)||!irq_mask_zero)return Ace6MemWriteBad(s,5);
 s->stopped=1;s->phase=3;return 0;
}
static __attribute__((unused)) inline int Ace6MemWriteRetired(Ace6MemWriteLease *s,int roots_cleared,int data_checked,int resources_released)
{
 if(s->phase!=3||!s->stopped)return -1;
 if(!roots_cleared||!data_checked||!resources_released)return Ace6MemWriteBad(s,6);
 s->retired=1;s->phase=4;return 0;
}
/* Native16 packed offsets. All other bytes, including timestamp BV fence
 * +12, scratch padding and the committed power-up page, remain immutable. */
static __attribute__((unused)) inline int Ace6MemWriteMutableByte(unsigned off)
{return (off>=0x2c000&&off<0x2c00c)||(off>=0x34000&&off<0x34004);}
#endif

/* SPDX-License-Identifier: MIT */
#ifndef ACE6_COHERENCE_READ_PLAN_H
#define ACE6_COHERENCE_READ_PLAN_H
/* Memory-write contract inlined. */
/* Native4K header inlined above. */
#include <string.h>
/* Preparation only. V4 needs a live-leaf transaction, barrier-only visibility
 * and bounded TLB maintenance; building an inactive table does not test V4.
 * V9a needs eight dirty CPU writes with NO clean during its readback rounds.
 * This contract never grants write-coherent mappings or a coherence level. */
enum {
 Ace6CoherenceNativeBytes=16384,Ace6CoherenceGpuBytes=4096,
 Ace6CoherenceV4Iova=0x400000,Ace6CoherenceV9Iova=0x404000,
 Ace6CoherenceV4Words=16,Ace6CoherenceLines=64,Ace6CoherenceRounds=8,
 Ace6CoherenceV4CopyWords=97,Ace6CoherenceV9CopyWords=387,
 Ace6CoherenceV4End=127,Ace6CoherenceFinalEnd=3279
};
static __attribute__((unused)) inline uint32_t Ace6CoherenceV4Pattern(unsigned);
static __attribute__((unused)) inline uint32_t Ace6CoherenceV9Pattern(unsigned,unsigned,unsigned);
static __attribute__((unused)) inline int Ace6CoherenceCopy(unsigned,uint32_t *,unsigned);
static __attribute__((unused)) inline unsigned Ace6CoherenceCopyWords(unsigned);
/* XNU's default WB CPU mapping is SH=2 (outer shareable); SH=3 is also
 * shareable. Neither CPU attribute is proof of GPU coherence. The device
 * V9a leaf remains WB+IS, and only the measured copies can qualify reads. */
static __attribute__((unused)) inline int Ace6CoherenceCpuParMatches(uint64_t par,uint64_t physical)
{
 const unsigned sh=(unsigned)((par>>7)&3);
 return !(par&1)&&(par>>56)==0xff&&(sh==2||sh==3)&&
  (par&UINT64_C(0x0000000ffffff000))==physical;
}
static __attribute__((unused)) inline int Ace6CoherenceAppendFence(uint32_t *ring,unsigned *at,unsigned sequence)
{
 if(!ring||!at||*at>8192-7||AdrenoPM4Type4(A8XX_CP_SCRATCH_GLOBAL(2),1,&ring[*at])!=AdrenoPM4Success)return -1;
 ring[*at+1]=sequence;
 if(AdrenoPM4Type7(A8XX_PM4_CP_EVENT_WRITE7,4,&ring[*at+2])!=AdrenoPM4Success)return -1;
 ring[*at+3]=A830_FENCE_EVENT_IRQ;ring[*at+4]=(uint32_t)A830_GPU_VA_MEMPTRS+A830_MEMPTRS_FENCE;
 ring[*at+5]=0;ring[*at+6]=sequence;*at+=7;return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceExpectedRing(uint32_t *ring,unsigned capacity,unsigned *end)
{
 if(!ring||!end||capacity<8192)return -1;for(unsigned n=0;n<8192;++n)ring[n]=0;
 uint32_t mem[23]={};if(Ace6MemWriteExpected(mem))return -1;
 for(unsigned n=0;n<23;++n)ring[n]=mem[n];unsigned at=23;
 for(unsigned submission=0;submission<9;++submission){
  uint32_t words[Ace6CoherenceV9CopyWords]={};const unsigned which=submission?1:0;
  const int count=Ace6CoherenceCopy(which,words,Ace6CoherenceV9CopyWords);if(count<0||(unsigned)count!=Ace6CoherenceCopyWords(which))return -1;
  if(at+(unsigned)count+7>8192)return -1;memcpy(ring+at,words,(unsigned)count*4);at+=(unsigned)count;
  if(Ace6CoherenceAppendFence(ring,&at,submission+2))return -1;
 }
 *end=at;return at==Ace6CoherenceFinalEnd?0:-1;
}
static __attribute__((unused)) inline int Ace6CoherenceExpectedScratch(uint32_t *out,unsigned capacity,int complete)
{
 if(!out||capacity<1024)return -1;for(unsigned n=0;n<1024;++n)out[n]=0;
 out[0]=Ace6MemWriteValue;if(!complete)return 0;
 for(unsigned n=0;n<16;++n)out[0x100/4+n]=Ace6CoherenceV4Pattern(n);
 for(unsigned n=0;n<64;++n)out[0x200/4+n]=Ace6CoherenceV9Pattern(7,n,0);
 return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceCheckRingThrough(const volatile uint32_t *ring,unsigned capacity,unsigned submissions)
{
 if(!ring||capacity!=8192||submissions>9)return -1;uint32_t prefix[23]={};if(Ace6MemWriteExpected(prefix))return -1;
 for(unsigned n=0;n<23;++n)if(ring[n]!=prefix[n])return -1;unsigned at=23;
 for(unsigned submission=0;submission<submissions;++submission){
  uint32_t words[394]={};const int count=Ace6CoherenceCopy(submission?1:0,words,387);if(count<0)return -1;
  unsigned end=(unsigned)count;if(Ace6CoherenceAppendFence(words,&end,submission+2))return -1;
  for(unsigned n=0;n<end;++n)if(ring[at+n]!=words[n])return -1;at+=end;
 }
 if(at!=(submissions?127+394*(submissions-1):23))return -1;
 for(;at<8192;++at)if(ring[at])return -1;return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceCheckRing(const volatile uint32_t *ring,unsigned capacity)
{return Ace6CoherenceCheckRingThrough(ring,capacity,9);}
static __attribute__((unused)) inline uint32_t Ace6CoherenceScratchWord(unsigned n)
{
 if(n==0)return Ace6MemWriteValue;
 if(n>=0x100/4&&n<0x100/4+16)return Ace6CoherenceV4Pattern(n-0x100/4);
 if(n>=0x200/4&&n<0x200/4+64)return Ace6CoherenceV9Pattern(7,n-0x200/4,0);
 return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceMutableByte(unsigned off)
{return (off>=0x2c000&&off<0x2c00c)||(off>=0x34000&&off<0x34004)||(off>=0x34100&&off<0x34140)||(off>=0x34200&&off<0x34300);}
static __attribute__((unused)) inline uint32_t Ace6CoherenceV4Pattern(unsigned word)
{return 0x4f4f0000u|word*0x111u;}
static __attribute__((unused)) inline uint32_t Ace6CoherenceV9Pattern(unsigned round,unsigned line,unsigned word)
{return 0xa9000000u|(round<<20)|(line<<8)|word;}
static __attribute__((unused)) inline ArmSmmu4KRange Ace6CoherenceRange(unsigned which,uint64_t physical)
{
 ArmSmmu4KRange r={which?Ace6CoherenceV9Iova:Ace6CoherenceV4Iova,physical,4096,
  ArmSmmu4KRead|ArmSmmu4KPrivileged,which?1u:0u,which?3u:2u};return r;
}
static __attribute__((unused)) inline int Ace6CoherenceAllocationPair(uint64_t a,uint64_t b,unsigned bits)
{
 if(bits!=36||!a||!b||((a|b)&16383)||a>((UINT64_C(1)<<36)-16384)||b>((UINT64_C(1)<<36)-16384))return 0;
 return a+16384<=b||b+16384<=a;
}
static __attribute__((unused)) inline unsigned Ace6CoherenceCopyWords(unsigned which)
{return which?387:97;}
static __attribute__((unused)) inline int Ace6CoherenceCopy(unsigned which,uint32_t *out,unsigned capacity)
{
 if(which>1||!out||capacity<Ace6CoherenceCopyWords(which))return -1;
 unsigned at=0;
 if(which){if(AdrenoPM4Type7(A8XX_PM4_CP_EVENT_WRITE7,1,&out[at++])!=AdrenoPM4Success)return -1;out[at++]=A8XX_EVENT_CACHE_INVALIDATE7;}
 const unsigned count=which?64:16,stride=which?64:4,source=which?0x404000:0x400000,dest=which?0x302200:0x302100;
 for(unsigned n=0;n<count;++n){
  if(AdrenoPM4Type7(A8XX_PM4_CP_MEM_TO_MEM,5,&out[at++])!=AdrenoPM4Success)return -1;
  out[at++]=0;out[at++]=dest+4*n;out[at++]=0;out[at++]=source+stride*n;out[at++]=0;
 }
 if(AdrenoPM4Type7(A8XX_PM4_CP_WAIT_MEM_WRITES,0,&out[at++])!=AdrenoPM4Success)return -1;
 return at==Ace6CoherenceCopyWords(which)?(int)at:-1;
}
typedef struct {
 unsigned phase,rounds,v4_checked,v9_checked,code;
} Ace6CoherenceReadLease;
static __attribute__((unused)) inline int Ace6CoherenceReadBad(Ace6CoherenceReadLease *s,unsigned code)
{if(!s->code)s->code=code;s->phase=5;return -1;}
static __attribute__((unused)) inline int Ace6CoherenceReadBegin(Ace6CoherenceReadLease *s,int native_pinned,int live_leaf_owner,int resident)
{if(!s||s->phase||!native_pinned||!live_leaf_owner||!resident)return -1;s->phase=1;return 0;}
static __attribute__((unused)) inline int Ace6CoherenceV4Observed(Ace6CoherenceReadLease *s,const volatile uint32_t *out,
 unsigned fence,unsigned target,int wait_ok,int table_cleaned)
{
 if(s->phase!=1)return -1;
 if(!out||!wait_ok||fence!=2||target!=127||table_cleaned)return Ace6CoherenceReadBad(s,1);
 for(unsigned n=0;n<16;++n)if(out[n]!=Ace6CoherenceV4Pattern(n))return Ace6CoherenceReadBad(s,2);
 s->v4_checked=16;s->phase=2;return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceV9Observed(Ace6CoherenceReadLease *s,unsigned round,
 const volatile uint32_t *out,unsigned fence,unsigned target,int wait_ok,int cpu_cleaned)
{
 if(s->phase!=2||round!=s->rounds||round>=8)return Ace6CoherenceReadBad(s,3);
 if(!out||!wait_ok||fence!=3+round||target!=127+394*(round+1)||cpu_cleaned)return Ace6CoherenceReadBad(s,4);
 for(unsigned n=0;n<64;++n)if(out[n]!=Ace6CoherenceV9Pattern(round,n,0))return Ace6CoherenceReadBad(s,5);
 s->v9_checked+=64;s->rounds++;if(s->rounds==8)s->phase=3;return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceReadRetired(Ace6CoherenceReadLease *s,int halted,int unmapped,int tlb_synced,int backing_released)
{
 if(s->phase!=3||!s->v4_checked||s->rounds!=8)return -1;
 if(!halted||!unmapped||!tlb_synced||!backing_released)return Ace6CoherenceReadBad(s,6);
 s->phase=4;return 0;
}
#endif

/* SPDX-License-Identifier: MIT */
#ifndef ACE6_COHERENCE_COMMANDS_H
#define ACE6_COHERENCE_COMMANDS_H
/* Coherence packet contract inlined above. */
/* Fixed sequential diagnostic. One V4 read and eight dirty V9a reads.
 * Never admits arbitrary addresses, ring wrap, interrupts or a failed retry.
 * Stage the journal BEFORE the first possible effective WPTR write. */
typedef struct {
 uint32_t sequence,target,observed,retired,rptr,shadow,bv,mask,scratch,hash,words,idle;
} Ace6CoherenceSample;
typedef struct {
 uint32_t phase,code,pending,done,kicks,total_kicks,stopped,retired;
 uint32_t rptr,bv,mask,scratch,rbbm,irq,global,cx;
 Ace6CoherenceSample sample[9];
} Ace6CoherenceCommands;
static __attribute__((unused)) inline int Ace6CoherenceCommandsBad(Ace6CoherenceCommands *s,unsigned code)
{if(!s->code)s->code=code;s->phase=5;return -1;}
static __attribute__((unused)) inline int Ace6CoherenceCommandsCanReturn(const Ace6CoherenceCommands *s)
{return (s->phase==0||s->phase==4)&&!s->code;}
static __attribute__((unused)) inline unsigned Ace6CoherenceCommandEnd(unsigned n)
{return n?127+394*n:127;}
static __attribute__((unused)) inline int Ace6CoherenceCommandsBegin(Ace6CoherenceCommands *s,int prior_complete,int resident,int pinned)
{
 if(!s||s->phase||!prior_complete||!resident||!pinned)return -1;
 s->phase=1;return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceCommandPrepare(Ace6CoherenceCommands *s,unsigned n)
{
 if(s->phase!=1||s->pending||n!=s->done||n>=9)return Ace6CoherenceCommandsBad(s,1);
 s->pending=1;s->kicks=0;return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceCommandKick(Ace6CoherenceCommands *s,const volatile uint32_t *ring,unsigned capacity,unsigned wptr)
{
 if(s->phase!=1||s->pending!=1||s->done>=9||s->kicks>=200||
  wptr!=Ace6CoherenceCommandEnd(s->done)||Ace6CoherenceCheckRingThrough(ring,capacity,s->done+1))
  return Ace6CoherenceCommandsBad(s,2);
 s->kicks++;s->total_kicks++;return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceCommandKickResult(Ace6CoherenceCommands *s,int rc)
{return s->phase!=1||s->pending!=1?-1:(rc?Ace6CoherenceCommandsBad(s,3):0);}
static __attribute__((unused)) inline int Ace6CoherenceCommandSubmitted(Ace6CoherenceCommands *s,int rc,unsigned sequence,unsigned submissions,unsigned target)
{
 if(s->phase!=1||s->pending!=1)return -1;
 if(rc||!s->kicks||sequence!=s->done+2||submissions!=s->done+4||target!=Ace6CoherenceCommandEnd(s->done))
  return Ace6CoherenceCommandsBad(s,4);
 s->pending=2;return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceCommandCompleted(Ace6CoherenceCommands *s,int wait_ok,unsigned sequence,
 unsigned observed,unsigned retired,unsigned target,unsigned shadow,unsigned bv,int idle,
 const volatile uint32_t *output,unsigned words)
{
 if(s->phase!=1||s->pending!=2||s->done>=9)return -1;
 const unsigned n=s->done,count=n?64:16;
 if(!wait_ok||sequence!=n+2||observed!=sequence||retired!=sequence||
  target!=Ace6CoherenceCommandEnd(n)||s->rptr!=target||shadow!=target||bv>=8192||
  !idle||s->mask||s->scratch!=sequence||!output||words!=count)return Ace6CoherenceCommandsBad(s,5);
 uint32_t hash=2166136261u;
 for(unsigned i=0;i<count;++i){
  const uint32_t want=n?Ace6CoherenceV9Pattern(n-1,i,0):Ace6CoherenceV4Pattern(i);
  if(output[i]!=want)return Ace6CoherenceCommandsBad(s,6);
  hash=(hash^output[i])*16777619u;
 }
 s->sample[n]=(Ace6CoherenceSample){sequence,target,observed,retired,s->rptr,shadow,bv,s->mask,s->scratch,hash,count,1};
 s->done++;s->pending=0;if(s->done==9)s->phase=2;return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceCommandsStopped(Ace6CoherenceCommands *s,int halted,unsigned gx,unsigned client,unsigned arb,int leaf_removed)
{
 if(s->phase!=2||s->done!=9||s->pending)return -1;
 if(!halted||gx==UINT32_MAX||client==UINT32_MAX||arb==UINT32_MAX||
  !(gx&1)||!(client&1)||!(arb&2)||!leaf_removed)return Ace6CoherenceCommandsBad(s,7);
 s->stopped=1;s->phase=3;return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceCommandsRetired(Ace6CoherenceCommands *s,int root_detached,int memory_checked,int released)
{
 if(s->phase!=3||!s->stopped)return -1;
 if(!root_detached||!memory_checked||!released)return Ace6CoherenceCommandsBad(s,8);
 s->retired=1;s->phase=4;return 0;
}
#endif

/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_INIT_LEASE_H
#define ACE6_CP_INIT_LEASE_H
#include <stdint.h>
/* Pinned registers inlined above. */
/* CP init words inlined above. */
/* Post ownership inlined. */
/* Memory-write contract inlined. */
/* Coherence execution journal inlined above. */
/* Exact staged admission. Steps 10-12 configure the fixed hardware/ring;
 * step 20 admits one SQE start and WPTR=10. Optional step 21 admits only
 * WPTR=12, after the owner proves resident ZAP authentication. Optional
 * step 22 admits only the generated GMEM/readback/power-up transcript.
 * No generic submission, interrupt enable, HWCG or aperture SMC is admitted.
 * The owning diagnostic must prove a fresh held OOB, GX on, six-ACK HFI and
 * pinned/mapped CB0 backing before Begin. This guard is not that proof.
 * Failed access, comparison or barrier never grants teardown authorization.
 */
typedef struct {
 uint32_t phase,step,code,init_index,init_done,stop_done,quarantines,denied;
 uint32_t reads,writes,barriers,polls,armed,offset,value,select_valid,select_before;
 uint32_t sqe_after,gx_ack,client_ack,arb_ack,aperture_after;
 uint32_t setup_required,setup_index,microcode_done,ring_done;
 uint32_t exec_required,exec_sqe_writes,exec_wptr_writes,exec_done;
 uint32_t exec_sqe,exec_rptr,exec_bv,exec_rbbm,exec_irq,exec_global,exec_cx,exec_fence;
 uint32_t secure_required,secure_wptr_writes,secure_done;
 uint32_t secure_rptr,secure_bv,secure_rbbm,secure_irq,secure_global,secure_cx,secure_fence;
 Ace6CpPostState post;
 Ace6MemWriteLease memwrite;
 uint32_t mw_rptr,mw_irq_mask,mw_scratch_reg,mw_rbbm,mw_irq,mw_global,mw_cx;
 Ace6CoherenceCommands coherence;
 /* Explicit diagnostic command gate: 0 unused, 1 live, 2 stopped, 3 retired. */
 uint32_t command_phase,command_target,command_armed,command_drained;
 uint32_t command_goal_fence,command_goal_wptr,command_dynamic_goal;
} Ace6CpInitLease;
typedef struct {uint32_t reg,value;} Ace6CpSetupWord;
static const Ace6CpSetupWord Ace6CpSetupWords[11]={
 {A8XX_CP_SQE_INSTR_BASE,A830_GPU_VA_SQE},{A8XX_CP_SQE_INSTR_BASE+1,0},
 {A8XX_CP_AQE_INSTR_BASE_0,A830_GPU_VA_AQE},{A8XX_CP_AQE_INSTR_BASE_0+1,0},
 {A8XX_CP_RB_BASE,A830_GPU_VA_RING},{A8XX_CP_RB_BASE+1,0},{A8XX_CP_RB_CNTL,0x20c},
 {A8XX_CP_RB_RPTR_ADDR,A830_GPU_VA_MEMPTRS},{A8XX_CP_RB_RPTR_ADDR+1,0},
 {A8XX_CP_RB_RPTR_ADDR_BV,A830_GPU_VA_MEMPTRS+8},{A8XX_CP_RB_RPTR_ADDR_BV+1,0}
};
typedef struct {
 void *cookie;
 int (*read)(void *,uint32_t,uint32_t *);
 int (*write)(void *,uint32_t,uint32_t);
 int (*barrier)(void *);
 uint64_t (*now)(void *);
 int (*delay)(void *,uint32_t);
} Ace6CpControlOps;
static __attribute__((unused)) inline int Ace6CpInitCanReturn(const Ace6CpInitLease *s)
{uint32_t p=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);return (p==0||p==2)&&!s->armed&&
 (!s->command_phase||s->command_phase==3)&&Ace6CoherenceCommandsCanReturn(&s->coherence);}
/* Intermediate power-down proof, NOT permission to return/free memory.
 * GX/GMU must stop before context roots and the retained sources retire.
 * Whole-kernel returns continue to require the stricter predicate above. */
static __attribute__((unused)) inline int Ace6CpInitCanPowerDown(const Ace6CpInitLease *s)
{
 const uint32_t p=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);
 if(s->command_phase&&s->command_phase!=2&&s->command_phase!=3)return 0;
 if(p==0)return !s->armed&&!s->coherence.phase&&!s->code;
 if(p!=2||s->step!=60||!s->init_done||!s->stop_done||s->armed||s->code||s->quarantines||s->denied)return 0;
 const Ace6CoherenceCommands *c=&s->coherence;
 return Ace6CoherenceCommandsCanReturn(c)||(c->phase==3&&!c->code&&!c->pending&&c->done==9&&c->stopped);
}
static __attribute__((unused)) inline int Ace6CpInitPrepareReturn(Ace6CpInitLease *s)
{uint32_t p=0;(void)__atomic_compare_exchange_n(&s->phase,&p,2,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);return Ace6CpInitCanReturn(s);}
static __attribute__((unused)) inline int Ace6CpInitBad(Ace6CpInitLease *s,unsigned code)
{if(!s->code)s->code=code;s->quarantines++;__atomic_store_n(&s->phase,4,__ATOMIC_RELEASE);return -1;}
static __attribute__((unused)) inline int Ace6CpInitBegin(Ace6CpInitLease *s,int ready)
{if(!s||!ready)return -1;uint32_t p=0;if(!__atomic_compare_exchange_n(&s->phase,&p,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;s->step=10;return 0;}
static __attribute__((unused)) inline int Ace6CpInitReadAllowed(const Ace6CpInitLease *s,uint32_t reg)
{
 if(s->phase!=1&&s->phase!=3)return 0;
 if(s->phase==1&&s->command_phase==1&&(s->step==25||s->step==30))return
  reg==A8XX_CP_SQE_CNTL||reg==A8XX_CP_RB_RPTR||reg==A8XX_CP_RB_RPTR_BV||reg==A8XX_RBBM_STATUS||
  reg==A8XX_RBBM_INT_0_STATUS||reg==A8XX_CP_INTERRUPT_STATUS_GLOBAL||reg==A8XX_GMUAO_GPU_CX_BUSY_STATUS||
  reg==A8XX_GMUAO_AHB_FENCE_STATUS||reg==A8XX_GMUCX_GMU2HOST_INTR_INFO||reg==A8XX_GMUCX_CM3_FW_INIT_RESULT||
  reg==A8XX_RBBM_INT_0_MASK||reg==A8XX_CP_SCRATCH_GLOBAL(2);
 if(s->phase==1&&s->step==10)for(unsigned n=0;n<Ace6CpInitReadCount;++n)if(reg==Ace6CpInitReads[n])return 1;
 if(s->phase==1&&s->step==11)for(unsigned n=0;n<4;++n)if(reg==Ace6CpSetupWords[n].reg)return 1;
 if(s->phase==1&&s->step==12){
  if(reg==A8XX_CP_RB_RPTR||reg==A8XX_CP_RB_WPTR)return 1;
  for(unsigned n=4;n<11;++n)if(reg==Ace6CpSetupWords[n].reg)return 1;
 }
 if(s->phase==1&&s->step==22)return Ace6CpPostAllowed(&s->post,2,reg,0);
 if(s->phase==1&&s->step==25)return reg==A8XX_CP_RB_RPTR||reg==A8XX_CP_RB_RPTR_BV||
  reg==A8XX_RBBM_STATUS||reg==A8XX_RBBM_INT_0_STATUS||reg==A8XX_RBBM_INT_0_MASK||
  reg==A8XX_CP_SCRATCH_GLOBAL(2)||reg==A8XX_GMUAO_AHB_FENCE_STATUS;
 if(s->phase==1&&(s->step==23||s->step==24)&&(reg==A8XX_RBBM_INT_0_MASK||reg==A8XX_CP_SCRATCH_GLOBAL(2)))return 1;
 if(s->phase==1&&(s->step==20||s->step==21||s->step==23||s->step==24))return reg==A8XX_CP_SQE_CNTL||reg==A8XX_CP_RB_RPTR||
  reg==A8XX_CP_RB_RPTR_BV||reg==A8XX_RBBM_STATUS||reg==A8XX_RBBM_INT_0_STATUS||
  reg==A8XX_CP_INTERRUPT_STATUS_GLOBAL||reg==A8XX_GMUAO_GPU_CX_BUSY_STATUS||
  reg==A8XX_GMUAO_AHB_FENCE_STATUS||reg==A8XX_GMUCX_GMU2HOST_INTR_INFO||
  reg==A8XX_GMUCX_CM3_FW_INIT_RESULT;
 if(s->phase==3)return reg==A8XX_CP_SQE_CNTL||reg==A8XX_RBBM_GBIF_HALT_ACK||
  reg==A8XX_GBIF_HALT_ACK||reg==A8XX_CP_APERTURE_CNTL_HOST;
 return 0;
}
static __attribute__((unused)) inline int Ace6CpInitWriteAllowed(const Ace6CpInitLease *s,uint32_t reg,uint32_t value)
{
 if(!s->armed||reg!=s->offset||value!=s->value)return 0;
 if(s->phase==1&&s->step==25)return s->command_phase==1&&s->command_armed&&
  !s->command_drained&&reg==A8XX_CP_RB_WPTR&&value==s->command_target;
 if(s->phase==1&&s->step==10&&s->init_index<Ace6CpInitWordCount){
  const Ace6CpInitWord *w=&Ace6CpInitWords[s->init_index];
  if(reg!=w->reg)return 0;
  if(reg==A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_0)
   return s->select_valid&&value==((s->select_before&~A830_GMU_PWRCNT_SELECT_MASK)|A830_GMU_PWRCNT_XOCLK0_GPU_BUSY);
  return value==w->value;
 }
 if(s->phase==1&&s->setup_required&&s->setup_index<11&&
  ((s->step==11&&s->setup_index<4)||(s->step==12&&s->setup_index>=4))){
  const Ace6CpSetupWord *w=&Ace6CpSetupWords[s->setup_index];return reg==w->reg&&value==w->value;
 }
 if(s->phase==3){
  if(s->step==40)return reg==A8XX_CP_SQE_CNTL&&value==A830_CP_SQE_CNTL_HALT;
  if(s->step==41)return reg==A8XX_RBBM_GBIF_HALT&&value==A8XX_RBBM_GBIF_HALT_GX;
  if(s->step==42)return reg==A8XX_GBIF_HALT&&value==A8XX_GBIF_HALT_CLIENT;
  if(s->step==43)return reg==A8XX_GBIF_HALT&&value==A8XX_GBIF_HALT_ARB;
  if(s->step==44)return reg==A8XX_GBIF_HALT&&value==0&&
   (s->gx_ack&A8XX_RBBM_GBIF_HALT_GX)&&(s->client_ack&A8XX_GBIF_HALT_CLIENT)&&(s->arb_ack&A8XX_GBIF_HALT_ARB);
 }
 if(s->phase==1&&s->step==20&&s->exec_required&&!s->exec_done){
  if(reg==A8XX_CP_SQE_CNTL)return value==A830_CP_SQE_CNTL_START&&!s->exec_sqe_writes;
  if(reg==A8XX_CP_RB_WPTR)return value==10&&s->exec_sqe_writes==1&&s->exec_wptr_writes<200;
 }
 if(s->phase==1&&s->step==21&&s->secure_required&&s->exec_done&&!s->secure_done)
  return reg==A8XX_CP_RB_WPTR&&value==12&&s->secure_wptr_writes<200;
 if(s->phase==1&&s->step==22)return Ace6CpPostAllowed(&s->post,1,reg,value);
 if(s->phase==1&&s->step==23)return reg==A8XX_CP_RB_WPTR&&value==23&&s->memwrite.phase==1&&s->memwrite.kicks>0&&s->memwrite.kicks<=200;
 if(s->phase==1&&s->step==24)return reg==A8XX_CP_RB_WPTR&&s->coherence.phase==1&&
  s->coherence.pending==1&&s->coherence.done<9&&value==Ace6CoherenceCommandEnd(s->coherence.done)&&
  s->coherence.kicks>0&&s->coherence.kicks<=200;
 return 0;
}
static __attribute__((unused)) inline int Ace6CpControlRead(const Ace6CpControlOps *o,Ace6CpInitLease *s,uint32_t reg,uint32_t *v)
{
 if(!v||!Ace6CpInitReadAllowed(s,reg)){s->denied++;return -1;}
 const int post_data=s->phase==1&&s->step==22&&Ace6CpPostDataRead(&s->post,reg);
 *v=UINT32_MAX;s->reads++;if(o->read(o->cookie,reg,v)||(*v==UINT32_MAX&&!post_data))return Ace6CpInitBad(s,1);
 if(s->phase==1&&s->step==22&&Ace6CpPostRead(&s->post,reg,*v))return Ace6CpInitBad(s,26);
 if(s->phase==1&&reg==A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_0){s->select_before=*v;s->select_valid=1;}
 if(s->phase==1&&s->step==20){
  if(reg==A8XX_CP_SQE_CNTL)s->exec_sqe=*v;
  if(reg==A8XX_CP_RB_RPTR)s->exec_rptr=*v;
  if(reg==A8XX_CP_RB_RPTR_BV)s->exec_bv=*v;
  if(reg==A8XX_RBBM_STATUS)s->exec_rbbm=*v;
  if(reg==A8XX_RBBM_INT_0_STATUS)s->exec_irq=*v;
  if(reg==A8XX_CP_INTERRUPT_STATUS_GLOBAL)s->exec_global=*v;
  if(reg==A8XX_GMUAO_GPU_CX_BUSY_STATUS)s->exec_cx=*v;
  if(reg==A8XX_GMUAO_AHB_FENCE_STATUS)s->exec_fence=*v;
 }
 if(s->phase==1&&s->step==21){
  if(reg==A8XX_CP_RB_RPTR)s->secure_rptr=*v;
  if(reg==A8XX_CP_RB_RPTR_BV)s->secure_bv=*v;
  if(reg==A8XX_RBBM_STATUS)s->secure_rbbm=*v;
  if(reg==A8XX_RBBM_INT_0_STATUS)s->secure_irq=*v;
  if(reg==A8XX_CP_INTERRUPT_STATUS_GLOBAL)s->secure_global=*v;
  if(reg==A8XX_GMUAO_GPU_CX_BUSY_STATUS)s->secure_cx=*v;
  if(reg==A8XX_GMUAO_AHB_FENCE_STATUS)s->secure_fence=*v;
 }
 if(s->phase==1&&s->step==23){
  if(reg==A8XX_CP_RB_RPTR)s->mw_rptr=*v;
  if(reg==A8XX_RBBM_INT_0_MASK)s->mw_irq_mask=*v;
  if(reg==A8XX_CP_SCRATCH_GLOBAL(2))s->mw_scratch_reg=*v;
  if(reg==A8XX_RBBM_STATUS)s->mw_rbbm=*v;
  if(reg==A8XX_RBBM_INT_0_STATUS)s->mw_irq=*v;
  if(reg==A8XX_CP_INTERRUPT_STATUS_GLOBAL)s->mw_global=*v;
  if(reg==A8XX_GMUAO_GPU_CX_BUSY_STATUS)s->mw_cx=*v;
 }
 if(s->phase==1&&s->step==24){
  Ace6CoherenceCommands *c=&s->coherence;
  if(reg==A8XX_CP_RB_RPTR)c->rptr=*v;
  if(reg==A8XX_CP_RB_RPTR_BV)c->bv=*v;
  if(reg==A8XX_RBBM_INT_0_MASK)c->mask=*v;
  if(reg==A8XX_CP_SCRATCH_GLOBAL(2))c->scratch=*v;
  if(reg==A8XX_RBBM_STATUS)c->rbbm=*v;
  if(reg==A8XX_RBBM_INT_0_STATUS)c->irq=*v;
  if(reg==A8XX_CP_INTERRUPT_STATUS_GLOBAL)c->global=*v;
  if(reg==A8XX_GMUAO_GPU_CX_BUSY_STATUS)c->cx=*v;
 }
 return 0;
}
static __attribute__((unused)) inline int Ace6CpControlWrite(const Ace6CpControlOps *o,Ace6CpInitLease *s,uint32_t reg,uint32_t value)
{
 s->offset=reg;s->value=value;s->armed=1;
 if(!Ace6CpInitWriteAllowed(s,reg,value)){s->denied++;s->armed=0;return Ace6CpInitBad(s,2);}
 s->writes++;int rc=o->write(o->cookie,reg,value);s->armed=0;
 if(rc)return Ace6CpInitBad(s,3);
 if(s->phase==1){if(s->step==10)s->init_index++;else if(s->step==11||s->step==12)s->setup_index++;
  else if(s->step==20){if(reg==A8XX_CP_SQE_CNTL)s->exec_sqe_writes++;else if(reg==A8XX_CP_RB_WPTR)s->exec_wptr_writes++;}
  else if(s->step==21&&reg==A8XX_CP_RB_WPTR)s->secure_wptr_writes++;
  else if(s->step==22&&Ace6CpPostWrite(&s->post,reg,value))return Ace6CpInitBad(s,26);}return 0;
}
static __attribute__((unused)) inline int Ace6CpControlBarrier(const Ace6CpControlOps *o,Ace6CpInitLease *s)
{
 if(s->phase!=1&&s->phase!=3)return -1;
 const int post=s->phase==1&&s->step==22;
 if(post&&!Ace6CpPostAllowed(&s->post,3,0,0))return Ace6CpInitBad(s,26);
 s->barriers++;if(o->barrier(o->cookie))return Ace6CpInitBad(s,4);
 return post&&Ace6CpPostBarrier(&s->post)?Ace6CpInitBad(s,26):0;
}
static __attribute__((unused)) inline int Ace6CpInitComplete(Ace6CpInitLease *s,int upstream_rc)
{if(s->phase!=1)return -1;if(upstream_rc||s->init_index!=Ace6CpInitWordCount||s->denied)return Ace6CpInitBad(s,5);s->init_done=1;s->step=30;return 0;}
static __attribute__((unused)) inline int Ace6CpSetupBegin(Ace6CpInitLease *s)
{if(s->phase!=1||s->step!=30||!s->init_done||s->setup_required)return -1;s->setup_required=1;s->step=11;return 0;}
static __attribute__((unused)) inline int Ace6CpMicrocodeComplete(Ace6CpInitLease *s,int rc)
{if(s->phase!=1||s->step!=11)return -1;if(rc||s->setup_index!=4||s->denied)return Ace6CpInitBad(s,13);s->microcode_done=1;s->step=12;return 0;}
static __attribute__((unused)) inline int Ace6CpRingComplete(Ace6CpInitLease *s,int rc)
{if(s->phase!=1||s->step!=12||!s->microcode_done)return -1;if(rc||s->setup_index!=11||s->denied)return Ace6CpInitBad(s,14);s->ring_done=1;s->step=30;return 0;}
static __attribute__((unused)) inline int Ace6CpExecutionBegin(Ace6CpInitLease *s)
{if(s->phase!=1||s->step!=30||!s->ring_done||s->exec_required)return -1;s->exec_required=1;s->step=20;return 0;}
static __attribute__((unused)) inline int Ace6CpExecutionComplete(Ace6CpInitLease *s,int rc,unsigned starts,unsigned submissions,unsigned target,unsigned shadow)
{
 if(s->phase!=1||s->step!=20)return -1;
 if(rc||starts!=1||submissions!=1||target!=10||shadow!=10||s->exec_sqe_writes!=1||
  !s->exec_wptr_writes||s->denied)return Ace6CpInitBad(s,18);
 s->exec_done=1;s->step=30;return 0;
}
static __attribute__((unused)) inline int Ace6CpSecureBegin(Ace6CpInitLease *s,int resident)
{if(s->phase!=1||s->step!=30||!s->exec_done||s->secure_required||!resident)return -1;s->secure_required=1;s->step=21;return 0;}
static __attribute__((unused)) inline int Ace6CpSecureComplete(Ace6CpInitLease *s,int rc,unsigned exits,unsigned submissions,unsigned target,unsigned shadow)
{
 if(s->phase!=1||s->step!=21)return -1;
 if(rc||exits!=1||submissions!=2||target!=12||shadow!=12||!s->secure_wptr_writes||s->denied)return Ace6CpInitBad(s,23);
 s->secure_done=1;s->step=30;return 0;
}
static __attribute__((unused)) inline int Ace6CpPostBegin(Ace6CpInitLease *s,int resident)
{
 if(s->phase!=1||s->step!=30||!s->secure_done||s->post.required||!resident)return -1;
 s->post.required=1;s->step=22;return 0;
}
static __attribute__((unused)) inline int Ace6CpPostComplete(Ace6CpInitLease *s,int rc)
{
 if(s->phase!=1||s->step!=22)return -1;
 if(rc||s->post.index!=Ace6CpPostOpCount||s->post.samples!=Ace6CpPostSampleCount||
  s->post.aperture||s->post.gmem!=0x0c000000||s->post.checked!=4096||s->denied)return Ace6CpInitBad(s,27);
 s->post.done=1;s->step=30;return 0;
}
static __attribute__((unused)) inline int Ace6CpControlPoll(const Ace6CpControlOps *o,Ace6CpInitLease *s,uint32_t reg,uint32_t mask,uint32_t *out)
{
 const uint64_t start=o->now(o->cookie);
 for(unsigned n=0;n<=10000;++n){s->polls++;
  if(Ace6CpControlRead(o,s,reg,out))return -1;if((*out&mask)==mask)return 0;
  if(o->now(o->cookie)-start>=A830_T_GBIF_HALT_US||o->delay(o->cookie,10))return Ace6CpInitBad(s,6);
 }return Ace6CpInitBad(s,6);
}
static __attribute__((unused)) inline int Ace6CpInitStop(const Ace6CpControlOps *o,Ace6CpInitLease *s)
{
 if(!o||!s||!o->read||!o->write||!o->barrier||!o->now||!o->delay||s->phase!=1||
  s->step!=30||!s->init_done||(s->setup_required&&(!s->microcode_done||!s->ring_done))||
  (s->exec_required&&!s->exec_done)||(s->secure_required&&!s->secure_done)||
  (s->post.required&&!s->post.done)||(s->memwrite.phase&&!s->memwrite.completed)||
  (s->command_phase&&!s->command_drained)||
  (s->coherence.phase&&(s->coherence.phase!=2||s->coherence.done!=9)))return -1;
 __atomic_store_n(&s->phase,3,__ATOMIC_RELEASE);
 s->step=40;if(Ace6CpControlWrite(o,s,A8XX_CP_SQE_CNTL,A830_CP_SQE_CNTL_HALT)||Ace6CpControlBarrier(o,s)||
  Ace6CpControlRead(o,s,A8XX_CP_SQE_CNTL,&s->sqe_after))return -1;
 /* SQE_CNTL is telemetry only. A completed halt write and the ordered bus
  * handshakes below are required. Executed profiles additionally require
  * completed CP_ME_INIT plus both the hardware BR pointer and its shadow. */
 s->step=41;if(Ace6CpControlWrite(o,s,A8XX_RBBM_GBIF_HALT,A8XX_RBBM_GBIF_HALT_GX)||Ace6CpControlBarrier(o,s)||
  Ace6CpControlPoll(o,s,A8XX_RBBM_GBIF_HALT_ACK,A8XX_RBBM_GBIF_HALT_GX,&s->gx_ack))return -1;
 s->step=42;if(Ace6CpControlWrite(o,s,A8XX_GBIF_HALT,A8XX_GBIF_HALT_CLIENT)||Ace6CpControlBarrier(o,s)||
  Ace6CpControlPoll(o,s,A8XX_GBIF_HALT_ACK,A8XX_GBIF_HALT_CLIENT,&s->client_ack))return -1;
 s->step=43;if(Ace6CpControlWrite(o,s,A8XX_GBIF_HALT,A8XX_GBIF_HALT_ARB)||Ace6CpControlBarrier(o,s)||
  Ace6CpControlPoll(o,s,A8XX_GBIF_HALT_ACK,A8XX_GBIF_HALT_ARB,&s->arb_ack))return -1;
 s->step=44;if(Ace6CpControlWrite(o,s,A8XX_GBIF_HALT,0)||Ace6CpControlBarrier(o,s)||
  Ace6CpControlRead(o,s,A8XX_CP_APERTURE_CNTL_HOST,&s->aperture_after))return -1;
 if(s->aperture_after)return Ace6CpInitBad(s,7);s->stop_done=1;s->step=50;return 0;
}
/* The outer layer closes GX MMIO maps and clears held OOB only after this
 * stop proof. Finish itself does not authorize page-table/backing release. */
static __attribute__((unused)) inline int Ace6CpInitFinish(Ace6CpInitLease *s,int maps_closed,int oob_released)
{
 if(s->phase!=3||!s->stop_done||!maps_closed||!oob_released)return -1;
 s->step=60;__atomic_store_n(&s->phase,2,__ATOMIC_RELEASE);return 0;
}
#endif

/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_INIT_SERVICE_H
#define ACE6_CP_INIT_SERVICE_H
/* CP init lease inlined above. */
/* Private CP memory ABI inlined above. */
typedef struct {
 uint32_t rc,step,reason,reg_lo,reg_hi,value_lo,value_hi,expect_lo,expect_hi,hw_inits;
 uint32_t setup_rc,microcode_done,ring_done,ring_detached,rptr,wptr;
 uint32_t exec_rc,cp_starts,target,shadow,bv_shadow,idle_us,route,sgfsr_before,sgfsr_after,sticky_gfsr,sticky_cb0,sticky_cb2;
 uint32_t health_reads,gmu_info,gmu_init;
 uint32_t secure_rc,secure_exits,secure_target,secure_shadow,secure_bv_shadow,secure_idle_us;
 uint32_t zap_authenticated,zap_resident_seen,zap_shutdown;
 uint32_t mw_rc,mw_seq,mw_observed,mw_shadow,mw_bv,mw_scratch,mw_retired_fence,mw_idle;
 uint32_t nop_fence,nop_wptr,nop_rptr,nop_scratch,nop_mask,nop_idle;
} Ace6CpHwInitReport;
typedef struct {
 void *cookie;
 uint32_t cb_base;
 int (*smmu_read)(void *,uint32_t,uint32_t *);
 int (*authenticate)(void *);
 int (*resident)(void *);
 int (*shutdown)(void *,int);
 uint32_t post_config;
 uint32_t memwrite;
 uint32_t coherence;
} Ace6CpExecutionHooks;
typedef struct {
 void *cookie;
 int (*run)(void *,void *ring,Ace6CpInitLease *,const Ace6CpSetupView *);
 int (*stopped)(void *,Ace6CpInitLease *,const Ace6CpHwInitReport *);
} Ace6CpFixedNopHooks;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_cp_hwinit(const Ace6CpControlOps *,Ace6CpInitLease *,Ace6CpHwInitReport *);
int hakios_ace6_gpu_cp_setup(const Ace6CpControlOps *,Ace6CpInitLease *,const Ace6CpSetupView *,Ace6CpHwInitReport *);
int hakios_ace6_gpu_cp_execute(const Ace6CpControlOps *,Ace6CpInitLease *,const Ace6CpSetupView *,const Ace6CpExecutionHooks *,Ace6CpHwInitReport *);
int hakios_ace6_gpu_cp_execute_fixed_nop(const Ace6CpControlOps *,Ace6CpInitLease *,const Ace6CpSetupView *,const Ace6CpExecutionHooks *,const Ace6CpFixedNopHooks *,Ace6CpHwInitReport *);
int hakios_ace6_gpu_cp_work_fixed_nop(const Ace6CpFixedNopHooks *);
#ifdef __cplusplus
}
#endif
#endif

/* SPDX-License-Identifier: MIT */
#ifndef ACE6_COHERENCE_DIAGNOSTICS_H
#define ACE6_COHERENCE_DIAGNOSTICS_H
/* Coherence execution journal inlined above. */
/* Coherence private ABI inlined above. */
/* Private CP memory ABI inlined above. */
/* Saved observations only: no hardware access and no cleanup authority.
 * One 64-bit field is sampled atomically; different fields may span updates. */
#define A6CD(x) __atomic_load_n(&(x),__ATOMIC_RELAXED)
static __attribute__((unused)) inline int Ace6CoherenceDiagnosticWords(unsigned page,const Ace6CoherenceReport *r,
 const Ace6CoherenceCommands *s,const Ace6CpMemoryReport *m,uint32_t v[4])
{
 if(!r||!s||!m||!v||page<111||page>158)return 0;
 if(page>=122&&page<=129){
  const unsigned i=(page-122)*2;
  const uint64_t a=A6CD(r->par[i]),b=A6CD(r->par[i+1]);
  v[0]=(uint32_t)a;v[1]=(uint32_t)(a>>32);v[2]=(uint32_t)b;v[3]=(uint32_t)(b>>32);return 1;
 }
 if(page>=130&&page<=156){
  const Ace6CoherenceSample *a=&s->sample[(page-130)/3];
  switch((page-130)%3){
   case 0:v[0]=A6CD(a->sequence);v[1]=A6CD(a->target);v[2]=A6CD(a->observed);v[3]=A6CD(a->retired);break;
   case 1:v[0]=A6CD(a->rptr);v[1]=A6CD(a->shadow);v[2]=A6CD(a->bv);v[3]=A6CD(a->mask);break;
   default:v[0]=A6CD(a->scratch);v[1]=A6CD(a->hash);v[2]=A6CD(a->words);v[3]=A6CD(a->idle);break;
  }return 1;
 }
 const uint64_t table=A6CD(r->table_pa),v4=A6CD(r->v4_pa),v9=A6CD(r->v9_pa),leaf=A6CD(r->leaf_value);
 switch(page){
  case 111:v[0]=A6CD(r->phase);v[1]=A6CD(r->enabled);v[2]=A6CD(r->code);v[3]=A6CD(r->active);break;
  case 112:v[0]=A6CD(r->cpu_checked);v[1]=A6CD(r->leaf_phase);v[2]=A6CD(r->leaf_step);v[3]=A6CD(r->leaf_code);break;
  case 113:v[0]=A6CD(r->leaf_stores);v[1]=A6CD(r->leaf_cleans);v[2]=A6CD(r->leaf_syncs);v[3]=A6CD(r->leaf_polls);break;
  case 114:v[0]=A6CD(r->rounds);v[1]=A6CD(r->read_phase);v[2]=A6CD(r->padding_checked);v[3]=A6CD(r->operation);break;
  case 115:v[0]=A6CD(s->phase);v[1]=A6CD(s->code);v[2]=A6CD(s->pending);v[3]=A6CD(s->done);break;
  case 116:v[0]=A6CD(s->kicks);v[1]=A6CD(s->total_kicks);v[2]=A6CD(s->stopped);v[3]=A6CD(s->retired);break;
  case 117:v[0]=A6CD(s->rptr);v[1]=A6CD(s->bv);v[2]=A6CD(s->mask);v[3]=A6CD(s->scratch);break;
  case 118:v[0]=A6CD(s->rbbm);v[1]=A6CD(s->irq);v[2]=A6CD(s->global);v[3]=A6CD(s->cx);break;
  case 119:v[0]=(uint32_t)table;v[1]=(uint32_t)(table>>32);v[2]=(uint32_t)v4;v[3]=(uint32_t)(v4>>32);break;
  case 120:v[0]=(uint32_t)v9;v[1]=(uint32_t)(v9>>32);v[2]=A6CD(m->coherence_armed);v[3]=A6CD(m->coherence_retired);break;
  case 121:v[0]=A6CD(m->memwrite_fence);v[1]=A6CD(m->memwrite_rptr);v[2]=A6CD(m->memwrite_shadow);v[3]=A6CD(m->memwrite_bv);break;
  case 157:v[0]=A6CD(r->leaf_index);v[1]=(uint32_t)leaf;v[2]=(uint32_t)(leaf>>32);v[3]=A6CD(m->memwrite_stopped);break;
  case 158:v[0]=A6CD(m->phase);v[1]=A6CD(m->released);v[2]=A6CD(m->immutable_checked);v[3]=A6CD(m->mutable_bytes);break;
  default:return 0;
 }return 1;
}
#undef A6CD
static __attribute__((unused)) inline int Ace6CoherenceDiagnosticOptIn(unsigned mode,unsigned requested)
{return requested>1||(requested&&mode!=23)?-1:(int)requested;}
#endif

/* SPDX-License-Identifier: MIT */
#ifndef SM8750_SCM_H
#define SM8750_SCM_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Qualcomm secure channel manager (SCM) calls made by XNU at EL1, as Linux
 * drivers/firmware/qcom/qcom_scm-smc.c and qcom_scm.c make them (SMCCC, SMC64, SiP owner):
 *   x0 = function id, x1 = arginfo, x2..x5 = arguments; SMC #0; x0 = status, x1..x3 = results.
 *
 *  - INTERRUPTED (x0 = 1): reissue with x0 = 1, x1..x5 and x7 unchanged and x6 as returned
 *    (ARM_SMCCC_QUIRK_QCOM_A6 carries the session in x6).
 *  - WAITQ_SLEEP (x0 = 2, yielding calls): x1 = wait-queue context, x2 = call context. Wait until the
 *    TZ wait-queue interrupt (SPI 962 / INTID 994, edge) reports that context through the fast call
 *    GET_WQ_CTX, then continue with WAITQ_RESUME(call context). Without the interrupt, GET_WQ_CTX is
 *    polled every millisecond; with it, polling also starts once a wait has gone Sm8750ScmWaitqIrqGraceUs
 *    without our wake (an attached interrupt that is never delivered must not turn every wait into a
 *    timeout).
 *  - EBUSY (x0 = -12): release the lock, sleep 30 ms, reissue the request; at most 20 times.
 *  - Any other non-zero x0 is the request's error; x1 is the result of calls that return one (PAS).
 *    As in Linux, INTERRUPTED/WAITQ_SLEEP/EBUSY are compared as 64-bit values, but the final error code
 *    is the low 32 bits of x0 (qcom_scm_remap_error takes an int) and a PAS result is the low 32 bits
 *    of x1 (the PAS helpers return res.result[0] as an int).
 *
 * Yielding (standard) calls are serialised by the caller's lock and may sleep; interrupts stay enabled.
 * Fast calls take no lock and never sleep (usable from the interrupt handler). Every yielding request is
 * bounded by budget_us (default 1 s) and 10000 SMC instructions. The SMC instruction itself is an
 * injectable function, so the host tests drive every sequence; Sm8750ScmSmcInstruction is the real one. */

/* Function ids: ARM_SMCCC_CALL_VAL(type, SMC_64, OWNER_SIP, svc << 8 | cmd). */
#define SM8750_SCM_FID(fast, svc, cmd) \
    ((uint32_t)(((fast) ? 0x80000000u : 0u) | 0x40000000u | 0x02000000u | (((svc) & 0xffu) << 8) | ((cmd) & 0xffu)))
/* QCOM_SCM_ARGS: argument count in [3:0], the type of argument i in bits [5 + 2i : 4 + 2i]. */
#define SM8750_SCM_ARGS(count, t0, t1, t2, t3) \
    ((uint32_t)(((count) & 0xfu) | ((t0) & 3u) << 4 | ((t1) & 3u) << 6 | ((t2) & 3u) << 8 | ((t3) & 3u) << 10))

enum {
    Sm8750ScmVal = 0, Sm8750ScmRo = 1, Sm8750ScmRw = 2, Sm8750ScmBufVal = 3,       /* argument types */
    Sm8750ScmSvcBoot = 0x01, Sm8750ScmSvcPil = 0x02, Sm8750ScmSvcInfo = 0x06, Sm8750ScmSvcMp = 0x0c,
    Sm8750ScmSvcWaitq = 0x24, Sm8750ScmSvcGpu = 0x28,
    Sm8750ScmBootSetRemoteStateCmd = 0x0a,
    Sm8750ScmPasInitImageCmd = 0x01, Sm8750ScmPasMemSetupCmd = 0x02, Sm8750ScmPasAuthAndResetCmd = 0x05,
    Sm8750ScmPasIsSupportedCmd = 0x07, Sm8750ScmIsCallAvailCmd = 0x01, Sm8750ScmCpSmmuApertureCmd = 0x1b,
    Sm8750ScmWaitqResumeCmd = 0x02, Sm8750ScmWaitqGetWqCtxCmd = 0x03, Sm8750ScmWaitqGetInfoCmd = 0x04,
    Sm8750ScmGpuInitRegsCmd = 0x01,
    Sm8750ScmGpuPasId = 13,                                   /* GPU_PAS_ID (the ZAP shader) */
    Sm8750ScmZapShaderResume = 0,                             /* SCM_GPU_ZAP_SHADER_RESUME: SET_REMOTE_STATE state */
    /* gpu_req bits of GPU_INIT_REGS (include/linux/firmware/qcom/qcom_scm.h) */
    Sm8750ScmGpuAlwaysEn = 1u << 0, Sm8750ScmGpuBclEn = 1u << 1, Sm8750ScmGpuClxEn = 1u << 2,
    Sm8750ScmGpuTsenseEn = 1u << 3,
};
#define SM8750_SCM_GPU_INIT_REGS SM8750_SCM_FID(0, Sm8750ScmSvcGpu, Sm8750ScmGpuInitRegsCmd)          /* 0x42002801 */
#define SM8750_SCM_IS_CALL_AVAIL SM8750_SCM_FID(0, Sm8750ScmSvcInfo, Sm8750ScmIsCallAvailCmd)         /* 0x42000601 */
#define SM8750_SCM_CP_SMMU_APERTURE SM8750_SCM_FID(0, Sm8750ScmSvcMp, Sm8750ScmCpSmmuApertureCmd)     /* 0x42000c1b */
#define SM8750_SCM_PAS_INIT_IMAGE SM8750_SCM_FID(0, Sm8750ScmSvcPil, Sm8750ScmPasInitImageCmd)        /* 0x42000201 */
#define SM8750_SCM_PAS_MEM_SETUP SM8750_SCM_FID(0, Sm8750ScmSvcPil, Sm8750ScmPasMemSetupCmd)          /* 0x42000202 */
#define SM8750_SCM_PAS_AUTH_AND_RESET SM8750_SCM_FID(0, Sm8750ScmSvcPil, Sm8750ScmPasAuthAndResetCmd) /* 0x42000205 */
#define SM8750_SCM_PAS_IS_SUPPORTED SM8750_SCM_FID(0, Sm8750ScmSvcPil, Sm8750ScmPasIsSupportedCmd)    /* 0x42000207 */
#define SM8750_SCM_SET_REMOTE_STATE SM8750_SCM_FID(0, Sm8750ScmSvcBoot, Sm8750ScmBootSetRemoteStateCmd) /* 0x4200010a */
#define SM8750_SCM_WAITQ_RESUME SM8750_SCM_FID(0, Sm8750ScmSvcWaitq, Sm8750ScmWaitqResumeCmd)         /* 0x42002402 */
#define SM8750_SCM_WAITQ_GET_WQ_CTX SM8750_SCM_FID(1, Sm8750ScmSvcWaitq, Sm8750ScmWaitqGetWqCtxCmd)   /* 0xc2002403 */
#define SM8750_SCM_WAITQ_GET_INFO SM8750_SCM_FID(1, Sm8750ScmSvcWaitq, Sm8750ScmWaitqGetInfoCmd)      /* 0xc2002404 */

/* x0 values of the secure world (drivers/firmware/qcom/qcom_scm.h). */
enum {
    Sm8750ScmX0Ok = 0,
    Sm8750ScmX0Interrupted = 1,
    Sm8750ScmX0WaitqSleep = 2,
    Sm8750ScmX0Error = -1,
    Sm8750ScmX0InvalidArg = -2,
    Sm8750ScmX0InvalidAddr = -3,
    Sm8750ScmX0NotSupported = -4,
    Sm8750ScmX0NoMemory = -5,
    Sm8750ScmX0Busy = -12,
};
/* GET_WQ_CTX flags (QCOM_SMC_WAITQ_FLAG_WAKE_ONE / _WAKE_ALL). */
enum { Sm8750ScmWakeOne = 1u << 0, Sm8750ScmWakeAll = 1u << 1 };

enum {
    Sm8750ScmDefaultBudgetUs = 1000000,     /* per yielding request, EBUSY sleeps included */
    Sm8750ScmBusyRetries = 20,
    Sm8750ScmBusySleepUs = 30000,
    Sm8750ScmWaitqPollUs = 1000,
    Sm8750ScmWaitqIrqGraceUs = 10000,       /* interrupt mode: poll GET_WQ_CTX too once a wait is this old */
    Sm8750ScmMaxCalls = 10000,              /* SMC instructions per request */
    Sm8750ScmFastMaxCalls = 64,             /* fast calls: INTERRUPTED resumes are not expected */
    Sm8750ScmWaitqContexts = 16,            /* DT qcom,max-queues = 2 on PKX110 */
    Sm8750ScmIrqMaxContexts = 16,           /* GET_WQ_CTX rounds per interrupt (more_pending) */
    Sm8750ScmHistoryDepth = 8,
};

typedef struct {
    void *cookie;
    /* One SMC: regs[0..7] hold x0..x7 on entry and on return. Nonzero only if the call could not be issued
     * at all (host models); the kernel passes Sm8750ScmSmcInstruction. */
    int (*smc)(void *cookie, uint64_t regs[8]);
    uint64_t (*now_us)(void *cookie);                       /* monotonic */
    void (*sleep_us)(void *cookie, uint32_t microseconds);  /* blocks; WAITQ polling calls it with the lock held */
    /* Optional mutex around yielding calls (NULL: the caller serialises all SCM use). The holder may sleep
     * (WAITQ). */
    void (*lock)(void *cookie);
    void (*unlock)(void *cookie);
    /* Optional, needed once the wait-queue interrupt is attached: block until wake(event) or timeout
     * (assert_wait_timeout + thread_block / thread_wakeup). A lost wakeup only costs one timeout slice. */
    void (*wait)(void *cookie, const void *event, uint32_t timeout_us);
    void (*wake)(void *cookie, const void *event);
} Sm8750ScmOps;

typedef enum {
    Sm8750ScmOk,
    Sm8750ScmArgument,        /* bad parameters, missing ops, wrong call type for the entry point */
    Sm8750ScmIoError,         /* the smc op refused (host models only) */
    Sm8750ScmError,           /* the secure world returned an error in x0 (see x0) */
    Sm8750ScmBusy,            /* still EBUSY after the retries or the budget */
    Sm8750ScmTimeout,         /* budget or call limit reached while INTERRUPTED or in WAITQ */
    Sm8750ScmResultError,     /* x0 == 0 but the call's result in x1 is not (PAS) */
    Sm8750ScmWaitqError,      /* WAITQ_SLEEP with a bad context, or WAITQ_SLEEP from a fast call */
} Sm8750ScmStatus;

/* Outcome of one request; kept for the status block (x0/x1/calls/wq of the S2 and S7 rows). */
typedef struct {
    uint32_t fid, arginfo;
    uint64_t args[4];
    int64_t x0;                 /* final status from the secure world */
    uint64_t x1, x2, x3;        /* final results */
    uint32_t calls;             /* SMC instructions: resumes, WAITQ resumes and GET_WQ_CTX polls included */
    uint32_t interrupted;       /* INTERRUPTED continuations */
    uint32_t waitq;             /* WAITQ_SLEEP returns */
    uint32_t busy;              /* EBUSY retries (sleeps) */
    uint32_t wq_ctx, call_ctx;  /* the last WAITQ_SLEEP's contexts */
    uint32_t elapsed_us;
    int32_t status;             /* Sm8750ScmStatus */
} Sm8750SmcResult;

/* Probe bits (Sm8750ScmProbeGpu). */
enum {
    Sm8750ScmHasGpuInitRegs = 1u << 0,      /* 0x2801 */
    Sm8750ScmHasCpAperture = 1u << 1,       /* 0x0c1b */
    Sm8750ScmHasPasIsSupported = 1u << 2,   /* 0x0207 */
    Sm8750ScmProbed = 1u << 8,              /* every probe got an answer (x0 == 0) */
};

typedef struct {
    const Sm8750ScmOps *ops;
    uint32_t budget_us;                     /* per yielding request; 0 = Sm8750ScmDefaultBudgetUs */
    uint32_t irq_attached;                  /* Sm8750ScmSetIrqAttached */
    /* Wait-queue bookkeeping, updated with atomics by the interrupt handler or by GET_WQ_CTX polls. */
    uint32_t wakes[Sm8750ScmWaitqContexts];  /* wakes reported per wait-queue context */
    uint32_t irqs;                           /* wait-queue interrupts taken */
    uint32_t wq_errors, wq_bad_flags, wq_bad_ctx;
    int64_t wq_last_x0;                      /* last failing GET_WQ_CTX status */
    /* Written with the lock held. polls: GET_WQ_CTX polls of waiting threads; irq_fallbacks: interrupt-mode
     * waits that reached Sm8750ScmWaitqIrqGraceUs and polled as well (994 did not wake them in time: either
     * a long wait or an interrupt that is not delivered; irqs tells which). */
    uint32_t requests, smcs, polls, irq_fallbacks;
    uint32_t available;                     /* Sm8750ScmHas* | Sm8750ScmProbed from the last Sm8750ScmProbeGpu */
    Sm8750SmcResult last;
    Sm8750SmcResult history[Sm8750ScmHistoryDepth];
    uint32_t history_count;                 /* entries ever recorded; history[(n - 1) % depth] is the latest */
} Sm8750Scm;

void Sm8750ScmInit(Sm8750Scm *scm, const Sm8750ScmOps *ops);
/* Call once armcpu_spi_attach(994, edge, Sm8750ScmWaitqIrq, scm, ...) succeeded. */
void Sm8750ScmSetIrqAttached(Sm8750Scm *scm, int attached);

/* A yielding (standard) call: fid bit 31 clear, at most 4 arguments. Ok means x0 == 0; out may be NULL.
 * Busy: x0[31:0] is EBUSY after the retries; Error: any other nonzero x0. */
Sm8750ScmStatus Sm8750ScmCall(Sm8750Scm *scm, uint32_t fid, uint32_t arginfo, const uint64_t args[4],
                              Sm8750SmcResult *out);
/* A fast (atomic) call: fid bit 31 set. No lock, no sleep, not recorded in the history. */
Sm8750ScmStatus Sm8750ScmFastCall(Sm8750Scm *scm, uint32_t fid, uint32_t arginfo, const uint64_t args[4],
                                  Sm8750SmcResult *out);

/* INFO_IS_CALL_AVAIL(svc, cmd): *available = x0 == 0 && x1 != 0. */
Sm8750ScmStatus Sm8750ScmIsAvailable(Sm8750Scm *scm, uint32_t svc, uint32_t cmd, int *available, Sm8750SmcResult *out);
/* Probes GPU_INIT_REGS, CP_SMMU_APERTURE_ID and PAS_IS_SUPPORTED; *mask = Sm8750ScmHas* | Sm8750ScmProbed. */
Sm8750ScmStatus Sm8750ScmProbeGpu(Sm8750Scm *scm, uint32_t *mask);
/* WAITQ_GET_INFO (fast): queue count (x1[7:0]) and the wait-queue interrupt as a GIC INTID (x2[15:0]). */
Sm8750ScmStatus Sm8750ScmWaitqInfo(Sm8750Scm *scm, uint32_t *queues, uint32_t *intid, Sm8750SmcResult *out);

/* GPU_INIT_REGS(gpu_req), PKX110: ALWAYS_EN | TSENSE_EN. Ok for x0 == 0 and, as KGSL
 * gen8_scm_gpu_init_cx_regs does, for x0[31:0] == -4 (-EOPNOTSUPP after qcom_scm_remap_error); x1 is not
 * looked at. */
Sm8750ScmStatus Sm8750ScmGpuInitRegs(Sm8750Scm *scm, uint32_t gpu_req, Sm8750SmcResult *out);
/* CP_SMMU_APERTURE_ID for a context bank (qcom_scm_set_gpu_smmu_aperture): Ok for x0 == 0. */
Sm8750ScmStatus Sm8750ScmSetGpuSmmuAperture(Sm8750Scm *scm, uint32_t context_bank, Sm8750SmcResult *out);
/* PAS_IS_SUPPORTED(pas_id): *supported = x0 == 0 && x1 != 0. */
Sm8750ScmStatus Sm8750ScmPasIsSupported(Sm8750Scm *scm, uint32_t pas_id, int *supported, Sm8750SmcResult *out);
/* Peripheral authentication service as the ZAP loader (pas_id 13) needs it: metadata (4 KiB aligned,
 * physically contiguous), the relocatable region (0x9B09A000, 0x1000), authenticate and reset.
 * Ok only for x0 == 0 && x1[31:0] == 0 (Linux "ret ? : res.result[0]", returned as an int). */
Sm8750ScmStatus Sm8750ScmPasInitImage(Sm8750Scm *scm, uint32_t pas_id, uint64_t metadata_phys, Sm8750SmcResult *out);
Sm8750ScmStatus Sm8750ScmPasMemSetup(Sm8750Scm *scm, uint32_t pas_id, uint64_t phys, uint64_t bytes,
                                     Sm8750SmcResult *out);
Sm8750ScmStatus Sm8750ScmPasAuthAndReset(Sm8750Scm *scm, uint32_t pas_id, Sm8750SmcResult *out);
/* qcom_scm_set_remote_state(state, pas_id): BOOT_SET_REMOTE_STATE, ARGS(2) = {state, pas_id}; Ok only for x0 == 0 &&
 * x1[31:0] == 0 (Linux "ret ? : res.result[0]"). State Sm8750ScmZapShaderResume (0) re-initialises an already
 * authenticated ZAP shader (Linux a5xx_zap_shader_resume); the A830 driver uses it only to resume the ZAP after a
 * power collapse that lost its state (ARCHITECTURE 4.17 P1), never for the first load. */
Sm8750ScmStatus Sm8750ScmPasSetRemoteState(Sm8750Scm *scm, uint32_t state, uint32_t pas_id, Sm8750SmcResult *out);

/* The wait-queue interrupt handler (context = the Sm8750Scm). Primary interrupt context: GET_WQ_CTX fast
 * calls until no wake is pending, then one wake(). Edge-triggered, nothing to clear. */
void Sm8750ScmWaitqIrq(void *context);

#if defined(__aarch64__)
/* SMC #0 with x0..x7 in and out; x8..x17 clobbered (SMCCC). */
int Sm8750ScmSmcInstruction(void *cookie, uint64_t regs[8]);
#endif

#ifdef __cplusplus
}
#endif
#endif

/* SPDX-License-Identifier: MIT */
#include <machine/machine_routines.h>
__attribute__((weak)) volatile uint32_t sm8750_gcc_vote_owner;
enum {Ace6GccLeaseOwner=0x41364347};
static Ace6GccVoteLease ace6_gcc_lease;
static Ace6CxLease ace6_cx_lease;
static Ace6TreeLease ace6_tree_lease;
static Ace6ScmGate ace6_scm_gate;
static Ace6SmmuContextLease ace6_context_lease;
static Ace6SmmuStreamLease ace6_stream_lease;
static Ace6GmuStageLease ace6_gmu_stage;
static Ace6GmuBootLease ace6_gmu_boot;
static Ace6GxLease ace6_gx_lease;
static Ace6CpInitLease ace6_cp_init;
typedef struct {const Sm8750GpuPowerIo *io;Sm8750GpuPowerTrace *trace;} Ace6GccBinding;
static int a6gc_thread(void *p){(void)p;return !ml_at_interrupt_context()&&ml_get_interrupts_enabled();}
static int a6gc_lock(void *p)
{
    (void)p;uint32_t expected=0;
    return __atomic_compare_exchange_n(&sm8750_gcc_vote_owner,&expected,Ace6GccLeaseOwner,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED);
}
static int a6gc_unlock(void *p)
{
    (void)p;uint32_t expected=Ace6GccLeaseOwner;
    return __atomic_compare_exchange_n(&sm8750_gcc_vote_owner,&expected,0,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}
static int a6gc_read(void *p,uint32_t *out)
{
    Ace6GccBinding *b=p;b->trace->block=Sm8750GpuGcc;b->trace->offset=0x52000;b->trace->reads++;
    if(b->io->read32(b->io->cookie,Sm8750GpuGcc,0x52000,out))return -1;
    b->trace->value=*out;return 0;
}
static int a6gc_write(void *p,uint32_t value)
{
    Ace6GccBinding *b=p;b->trace->block=Sm8750GpuGcc;b->trace->offset=0x52000;b->trace->value=value;b->trace->writes++;
    return b->io->write32(b->io->cookie,Sm8750GpuGcc,0x52000,value);
}
static int a6gc_wait(void *p,unsigned us){Ace6GccBinding *b=p;return b->io->delay_us(b->io->cookie,us);}
Sm8750GpuPowerStatus Sm8750GpuGpll0VoteOwned(const Sm8750GpuPowerIo *,Sm8750GpuPowerTrace *,uint32_t);
Sm8750GpuPowerStatus Sm8750GpuGpll0VoteOwned(const Sm8750GpuPowerIo *io,Sm8750GpuPowerTrace *trace,uint32_t requested)
{
    if(!io||!trace||!io->read32||!io->write32||!io->delay_us)return Sm8750GpuPowerArgument;
    Ace6GccBinding binding={io,trace};
    const Ace6GccVoteOps ops={&binding,(uintptr_t)io,a6gc_thread,a6gc_lock,a6gc_unlock,a6gc_read,a6gc_write,a6gc_wait};
    int rc=Ace6GccVote(&ace6_gcc_lease,&ops,requested);
    if(rc==Ace6GccOk)return Sm8750GpuPowerOk;
    if(rc==Ace6GccBusy)return Sm8750GpuPowerTimeout;
    if(rc==Ace6GccArgument||rc==Ace6GccContext)return Sm8750GpuPowerArgument;
    if(rc==Ace6GccIo)return Sm8750GpuPowerIoError;
    return Sm8750GpuPowerUnexpectedState;
}
int hakios_ace6_gpu_clock_prepare_return(void);
int hakios_ace6_gpu_clock_can_return(void);
int hakios_ace6_gpu_clock_diagnostics(unsigned,char *,unsigned);
static int a6_gpu_saved_diagnostics(unsigned,char *,unsigned);
int hakios_ace6_gpu_clock_prepare_return(void)
{
    int gcc=Ace6GccPrepareReturn(&ace6_gcc_lease);
    int cx=Ace6CxPrepareReturn(&ace6_cx_lease);
    int tree=Ace6TreePrepareReturn(&ace6_tree_lease);
    int scm=Ace6ScmPrepareReturn(&ace6_scm_gate);
    int context=Ace6ContextPrepareReturn(&ace6_context_lease);
    int stream=Ace6StreamPrepareReturn(&ace6_stream_lease);
    int gmu=Ace6GmuStagePrepareReturn(&ace6_gmu_stage);
    int boot=Ace6GmuBootPrepareReturn(&ace6_gmu_boot);
    int gx=Ace6GxPrepareReturn(&ace6_gx_lease);
    int hfi=hakios_ace6_gpu_hfi_prepare_return();
    int zap=hakios_ace6_gpu_zap_prepare_return();
    int cp=hakios_ace6_gpu_cp_memory_prepare_return();
    int ci=Ace6CpInitPrepareReturn(&ace6_cp_init);
    int native_vm=hakios_ace6_gpu_native_vm_prepare_return();
    return gcc&&cx&&tree&&scm&&context&&stream&&gmu&&boot&&gx&&hfi&&zap&&cp&&ci&&native_vm&&Ace6MemWriteCanReturn(&ace6_cp_init.memwrite)&&!hakios_ace6_gpu_smmu_memory_active();
}
int hakios_ace6_gpu_clock_can_return(void){return Ace6GccCanReturn(&ace6_gcc_lease)&&Ace6CxCanReturn(&ace6_cx_lease)&&Ace6TreeCanReturn(&ace6_tree_lease)&&Ace6ScmCanReturn(&ace6_scm_gate)&&Ace6ContextCanReturn(&ace6_context_lease)&&Ace6StreamCanReturn(&ace6_stream_lease)&&Ace6GmuStageCanReturn(&ace6_gmu_stage)&&Ace6GmuBootCanReturn(&ace6_gmu_boot)&&Ace6GxCanReturn(&ace6_gx_lease)&&hakios_ace6_gpu_hfi_can_return()&&hakios_ace6_gpu_zap_can_return()&&hakios_ace6_gpu_cp_memory_can_return()&&hakios_ace6_gpu_native_vm_can_return()&&Ace6CpInitCanReturn(&ace6_cp_init)&&Ace6MemWriteCanReturn(&ace6_cp_init.memwrite)&&!hakios_ace6_gpu_smmu_memory_active();}
int hakios_ace6_gpu_clock_diagnostics(unsigned page,char *out,unsigned bytes)
{
    if(page>=4)return a6_gpu_saved_diagnostics(page,out,bytes);
    uint32_t v[7];
    if(!Ace6GccSnapshot(&ace6_gcc_lease,page,v))return 0;
    if(page==3)v[4]=__atomic_load_n(&sm8750_gcc_vote_owner,__ATOMIC_ACQUIRE);
    return Ace6GccQueryFormat(page,v,out,bytes);
}

/* SPDX-License-Identifier: MIT */
#include <mach/mach_types.h>
#include <mach/vm_param.h>
#include <machine/machine_routines.h>
#include <kern/clock.h>
#include <vm/memory_types.h>
#include <arm/memory_types.h>
#include <pexpert/pexpert.h>
extern vm_offset_t ml_io_map_unmappable(vm_offset_t,vm_size_t,unsigned int);
extern void ml_io_unmap(vm_offset_t,vm_size_t);
extern void hakios_tl(const char *,...) __printflike(1,2);
extern int hakios_ace6_gpu_rpmh_background_begin(void);
extern void hakios_ace6_gpu_rpmh_background_end(void);
extern int hakios_ace6_gpu_rpmh_can_return(void);
extern void hakios_ace6_gpu_inputs_schedule_return(void);
static Ace6IoWindow a6gc_window;
static unsigned a6gc_reads,a6gc_writes,a6gc_bad;
static uintptr_t a6gc_alloc(void *p,uint64_t pa,uint64_t bytes){(void)p;return ml_io_map_unmappable(pa,bytes,VM_WIMG_IO);}
static int a6gc_free(void *p,uintptr_t base,uint64_t bytes){(void)p;ml_io_unmap(base,bytes);return 0;}
static const Ace6IoWindowOps a6gc_map_ops={NULL,a6gc_alloc,a6gc_free};
static int a6gc_mmio_read(void *p,unsigned block,uint32_t offset,uint32_t *out)
{
    (void)p;
    if(!a6gc_window.active||block!=Sm8750GpuGcc||!out||(offset!=0&&offset!=0x10&&offset!=0x14&&offset!=0x52000)){a6gc_bad++;return -1;}
    if(offset==0x52000&&__atomic_load_n(&sm8750_gcc_vote_owner,__ATOMIC_ACQUIRE)!=Ace6GccLeaseOwner){a6gc_bad++;return -1;}
    __asm__ volatile("dsb sy":::"memory");*out=*(volatile const uint32_t *)(a6gc_window.address+offset);
    __asm__ volatile("dsb sy":::"memory");a6gc_reads++;return 0;
}
static int a6gc_mmio_write(void *p,unsigned block,uint32_t offset,uint32_t value)
{
    uint32_t before;
    if(block!=Sm8750GpuGcc||offset!=0x52000||a6gc_mmio_read(p,block,offset,&before)||((before^value)&~Ace6GccMask)){a6gc_bad++;return -1;}
    *(volatile uint32_t *)(a6gc_window.address+offset)=value;
    __asm__ volatile("dsb sy":::"memory");a6gc_writes++;return 0;
}
static int a6gc_delay_us(void *p,unsigned us){(void)p;delay_for_interval(us,NSEC_PER_USEC);return 0;}
static Sm8750GpuPowerIo a6gc_probe_io={&a6gc_window,a6gc_mmio_read,a6gc_mmio_write,a6gc_delay_us};
void hakios_ace6_gpu_clock_init(void);
static void ace6_gpu_cx_probe(void);
static void ace6_gpu_tree_probe(void);
void hakios_ace6_gpu_clock_init(void)
{
    uint32_t enabled=0;PE_parse_boot_argn("ace6_gpu_clock",&enabled,sizeof enabled);
    if(enabled==2){ace6_gpu_cx_probe();return;}
    if(enabled==3){ace6_gpu_tree_probe();return;}
    if(enabled==4){ace6_gpu_tree_probe();return;}
    if(enabled==5){ace6_gpu_tree_probe();return;}
    if(enabled==6){ace6_gpu_tree_probe();return;}
    if(enabled==7){ace6_gpu_tree_probe();return;}
    if(enabled==8||enabled==9||enabled==10||enabled==11||enabled==12||enabled==13||enabled==14||enabled==15||enabled==16||enabled==17||enabled==18||enabled==19||enabled==20||enabled==21||enabled==22||enabled==23){ace6_gpu_tree_probe();return;}
    if(enabled!=1)return;
    if(!hakios_ace6_gpu_rpmh_background_begin()){hakios_tl("ACE6 GCC VOTE BLOCKED; return admission closed.\n");return;}
    const uint64_t physical=0x100000,logical=0x1f4200;
    uintptr_t address=Ace6IoWindowOpen(&a6gc_window,&a6gc_map_ops,physical,logical,PAGE_SIZE);
    uint32_t mode=0,l=0,alpha=0;int prerequisites=0;
    if(address)prerequisites=!a6gc_mmio_read(NULL,0,0,&mode)&&!a6gc_mmio_read(NULL,0,0x10,&l)&&!a6gc_mmio_read(NULL,0,0x14,&alpha)&&
                               (mode&0x80000000u)&&(l&0xffff)==0x1f&&(alpha&0xffff)==0x4000;
    Sm8750GpuPowerTrace trace={0};trace.step=Sm8750GpuStepGpll0;
    Sm8750GpuPowerStatus on=Sm8750GpuPowerArgument,off=Sm8750GpuPowerArgument;
    if(prerequisites){
        on=Sm8750GpuGpll0VoteOwned(&a6gc_probe_io,&trace,Ace6GccMask);
        if(on==Sm8750GpuPowerOk){(void)a6gc_delay_us(NULL,10);off=Sm8750GpuGpll0VoteOwned(&a6gc_probe_io,&trace,0);}
    }
    uint32_t state[7]={0},vote[7]={0},stats[7]={0};
    int snapshot=Ace6GccSnapshot(&ace6_gcc_lease,0,state)&&Ace6GccSnapshot(&ace6_gcc_lease,1,vote)&&Ace6GccSnapshot(&ace6_gcc_lease,2,stats);
    if(hakios_ace6_gpu_clock_can_return()&&a6gc_window.active)(void)Ace6IoWindowClose(&a6gc_window,&a6gc_map_ops,address,logical);
    if(!a6gc_window.active)hakios_ace6_gpu_rpmh_background_end();
    const int pass=prerequisites&&!on&&!off&&snapshot&&vote[3]==7&&((vote[0]^vote[2])&Ace6GccMask)==0&&
                   (vote[1]&Ace6GccMask)==Ace6GccMask&&!state[0]&&!state[1]&&!state[2]&&!state[4]&&!stats[4]&&
                   !a6gc_bad&&!a6gc_window.active&&!a6gc_window.errors&&hakios_ace6_gpu_rpmh_can_return();
    hakios_tl("ace6-gpu-gcc: prerequisites=%u MODE=%x L=%x ALPHA=%x on=%u off=%u\n",prerequisites,mode,l,alpha,on,off);
    hakios_tl("ace6-gpu-gcc: before=%x on=%x after=%x valid=%x added=%x borrowed=%x writes=%u\n",vote[0],vote[1],vote[2],vote[3],stats[0],stats[1],vote[4]);
    hakios_tl("ace6-gpu-gcc: phase=%u held=%u own=%x rc=%d locks=%u busy=%u quarantines=%u peer=%x\n",state[0],state[1],state[2],(int32_t)state[4],stats[2],stats[3],stats[4],__atomic_load_n(&sm8750_gcc_vote_owner,__ATOMIC_ACQUIRE));
    hakios_tl("ace6-gpu-gcc: MMIO reads=%u writes=%u bad=%u MAP span=%llx releases=%u active=%u errors=%u can-return=%u\n",a6gc_reads,a6gc_writes,a6gc_bad,
              (unsigned long long)a6gc_window.span,a6gc_window.releases,a6gc_window.active,a6gc_window.errors,hakios_ace6_gpu_clock_can_return());
    hakios_tl("ACE6 GCC VOTE %s; requested bits restored, no GPU domain or GMU started.\n",pass?"PASS":"BLOCKED");
    hakios_ace6_gpu_inputs_schedule_return();
}

/* SPDX-License-Identifier: MIT */
extern int hakios_ace6_gpu_host_rails_ready(void);
static Ace6IoWindow a6cx_windows[2];
static unsigned a6cx_reads,a6cx_writes,a6cx_denied;
static int a6cx_allowed(unsigned block,uint32_t offset)
{
    if(block==Ace6CxGcc)return offset==0x71004;
    return block==Ace6CxGpuCc&&(offset==0||offset==4||offset==0x907c||offset==0x9314||
        offset==0x9080||offset==0x9084||offset==0x9094);
}
static int a6cx_read(void *p,unsigned block,uint32_t offset,uint32_t *out)
{
    (void)p;
    if(!out||!a6cx_allowed(block,offset)||!a6cx_windows[block].active){a6cx_denied++;return -1;}
    __asm__ volatile("dsb sy":::"memory");
    *out=*(volatile const uint32_t *)(a6cx_windows[block].address+offset);
    __asm__ volatile("dsb sy":::"memory");a6cx_reads++;return 0;
}
static int a6cx_write(void *p,unsigned block,uint32_t offset,uint32_t mask,uint32_t value)
{
    uint32_t current;
    if(block!=Ace6CxGpuCc||offset!=0x9080||!mask||(mask&~Ace6CxMask)||
       __atomic_load_n(&ace6_cx_lease.phase,__ATOMIC_ACQUIRE)!=3||a6cx_read(p,block,offset,&current)||current==UINT32_MAX){a6cx_denied++;return -1;}
    /* Status bits are live: merge only documented request/timing fields. */
    value=(current&~mask)|(value&mask);
    *(volatile uint32_t *)(a6cx_windows[block].address+offset)=value;
    __asm__ volatile("dsb sy":::"memory");a6cx_writes++;return 0;
}
static const Ace6CxOps a6cx_io={NULL,(uintptr_t)&a6cx_windows,a6gc_thread,a6cx_read,a6cx_write,a6gc_delay_us};
static void ace6_gpu_cx_probe(void)
{
    if(!hakios_ace6_gpu_rpmh_background_begin()){hakios_tl("ACE6 GPU CX DOMAIN BLOCKED; admission closed.\n");return;}
    const int rails=hakios_ace6_gpu_host_rails_ready();
    int on=Ace6CxPrerequisite,off=Ace6CxPrerequisite;uint32_t ahb=0;
    if(rails&&Ace6IoWindowOpen(&a6cx_windows[0],&a6gc_map_ops,0x100000,0x1f4200,PAGE_SIZE)&&
       !a6cx_read(NULL,0,0x71004,&ahb)&&ahb!=UINT32_MAX&&(ahb&1u)&&
       Ace6IoWindowOpen(&a6cx_windows[1],&a6gc_map_ops,0x3d90000,0x9800,PAGE_SIZE)){
        on=Ace6CxAcquire(&ace6_cx_lease,&a6cx_io,rails);
        /* Even an incomplete acquire must unwind its possibly changed fields. */
        off=Ace6CxRelease(&ace6_cx_lease,&a6cx_io);
    }
    if(Ace6CxCanReturn(&ace6_cx_lease))for(unsigned n=2;n>0;--n){
        Ace6IoWindow *w=&a6cx_windows[n-1];
        if(w->active)(void)Ace6IoWindowClose(w,&a6gc_map_ops,w->address,w->logical_bytes);
    }
    unsigned maps=0,releases=0,active=0,errors=0;
    for(unsigned n=0;n<2;++n){maps+=a6cx_windows[n].maps;releases+=a6cx_windows[n].releases;active+=a6cx_windows[n].active;errors+=a6cx_windows[n].errors;}
    if(!active)hakios_ace6_gpu_rpmh_background_end();
    const Ace6CxLease *s=&ace6_cx_lease;
    const int pass=rails&&!on&&!off&&s->valid==7&&s->restored&&s->power_on_seen&&!a6cx_denied&&
        !s->quarantines&&maps==2&&releases==2&&!active&&!errors&&hakios_ace6_gpu_clock_can_return()&&hakios_ace6_gpu_rpmh_can_return();
    hakios_tl("ace6-gpu-cx: rails=%u on=%d release=%d phase=%u restored=%u valid=%x\n",rails,on,off,__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE),s->restored,s->valid);
    hakios_tl("ace6-gpu-cx: AHB=%x CX_RESET=%x GMU_RESET=%x PLL_MODE=%x PLL_OPMODE=%x\n",s->ahb,s->cx_reset,s->gmu_reset,s->pll_mode,s->pll_opmode);
    hakios_tl("ace6-gpu-cx: GDSCR before=%x on=%x after=%x owned=%x borrowed=%u\n",s->before,s->on,s->after,s->last_owned,s->borrowed);
    hakios_tl("ace6-gpu-cx: HW before=%x on=%x CFG after=%x PWR_ON=%u polls=%u quarantines=%u\n",s->hw_before,s->hw_on,s->cfg_after,s->power_on_seen,s->polls,s->quarantines);
    hakios_tl("ace6-gpu-cx: MMIO reads=%u writes=%u denied=%u maps=%u releases=%u active=%u errors=%u can-return=%u\n",a6cx_reads,a6cx_writes,a6cx_denied,maps,releases,active,errors,hakios_ace6_gpu_clock_can_return());
    hakios_tl("ACE6 GPU CX DOMAIN %s; CX request fields restored; no PLL, RCG, GMU or GPU execution.\n",pass?"PASS":"BLOCKED");
    hakios_ace6_gpu_inputs_schedule_return();
}

/* SPDX-License-Identifier: MIT */
#include <kern/locks.h>
#include <kern/sched_prim.h>
static LCK_GRP_DECLARE(a6sec_group,"ace6-gpu-scm");
static LCK_MTX_DECLARE(a6sec_lock,&a6sec_group);
static Sm8750Scm a6sec_scm;
static Sm8750SmcResult a6sec_info,a6sec_pas,a6sec_init;
static uint32_t a6sec_queues,a6sec_intid,a6sec_available,a6sec_pass,a6sec_finished;
static unsigned a6sec_depth,a6sec_init_completed,a6sec_supported;
static Ace6IoWindow a6sec_smmu;
static Ace6SmmuReadReport a6sec_survey;
static unsigned a6sec_smmu_denied;
static int a6sec_smc(void *p,uint64_t regs[8])
{
 (void)p;
 if(!a6gc_thread(NULL)||!a6sec_depth||!Ace6ScmAuthorize(&ace6_scm_gate,regs))return -1;
 __asm__ volatile("dsb sy":::"memory");
 int rc=Sm8750ScmSmcInstruction(NULL,regs);
 __asm__ volatile("dsb sy":::"memory");
 if(!rc)Ace6ScmObserve(&ace6_scm_gate,regs);
 return rc;
}
static uint64_t a6sec_now(void *p){(void)p;uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time(),&ns);return ns/1000;}
static void a6sec_sleep(void *p,uint32_t us)
{
 (void)p;assert_wait_timeout((event_t)&a6sec_scm,THREAD_UNINT,us,NSEC_PER_USEC);thread_block(THREAD_CONTINUE_NULL);
}
static void a6sec_take(void *p){(void)p;lck_mtx_lock(&a6sec_lock);a6sec_depth++;}
static void a6sec_drop(void *p){(void)p;a6sec_depth--;lck_mtx_unlock(&a6sec_lock);}
/* Poll WAITQ for this isolated profile. No handler races another SCM client.
 * ADSP boot/auth profiles are required off and the GPU gate has one owner. */
static const Sm8750ScmOps a6sec_ops={NULL,a6sec_smc,a6sec_now,a6sec_sleep,a6sec_take,a6sec_drop,NULL,NULL};
static int a6sec_smmu_read(void *p,uint32_t off,uint32_t *out)
{
 (void)p;
 if(!out||!a6sec_smmu.active||!Ace6SmmuReadAllowed(&a6sec_survey,off)||off>=0x40000){a6sec_smmu_denied++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 /* Keep a general register destination for the emulated MMIO space. */
 __asm__ volatile("ldr %w0, [%1]" : "=&r"(*out) : "r"(a6sec_smmu.address+off) : "memory");
 __asm__ volatile("dsb sy":::"memory");return 0;
}
static int ace6_gpu_security_work(void)
{
 uint32_t adsp=0,metadata=0,auth=0,main=0;
 PE_parse_boot_argn("ace6_adsp_observe",&adsp,sizeof adsp);
 PE_parse_boot_argn("ace6_adsp_metadata",&metadata,sizeof metadata);
 PE_parse_boot_argn("ace6_adsp_dtb_auth",&auth,sizeof auth);
 PE_parse_boot_argn("ace6_adsp_main",&main,sizeof main);
 if(adsp||metadata||auth||main||!Ace6ScmBegin(&ace6_scm_gate,ace6_tree_lease.on_status==0&&ace6_tree_lease.phase==1,a6gc_thread(NULL))){
  hakios_tl("ACE6 GPU SECURITY BLOCKED; isolated SCM ownership or clocks unavailable.\n");return 0;
 }
 Sm8750ScmInit(&a6sec_scm,&a6sec_ops);
 /* Fast info is still serialized by the outer owner; the transport checks it. */
 a6sec_take(NULL);
 const Sm8750ScmStatus info=Sm8750ScmWaitqInfo(&a6sec_scm,&a6sec_queues,&a6sec_intid,&a6sec_info);
 a6sec_drop(NULL);
 const Sm8750ScmStatus probe=Sm8750ScmProbeGpu(&a6sec_scm,&a6sec_available);
 int supported=0;
 const Sm8750ScmStatus pas=Sm8750ScmPasIsSupported(&a6sec_scm,13,&supported,&a6sec_pas);
 a6sec_supported=(unsigned)supported;
 Sm8750ScmStatus init=Sm8750ScmArgument;
 /* Availability is an observation. The documented GPU_INIT_REGS policy
  * also accepts unsupported; only an unfinished session blocks a new call. */
 if(!ace6_scm_gate.pending_wait&&!ace6_scm_gate.interrupted)
  init=Sm8750ScmGpuInitRegs(&a6sec_scm,9,&a6sec_init);
 a6sec_init_completed=!init;
 const int retain=ace6_scm_gate.pending_wait||ace6_scm_gate.interrupted||
  (ace6_scm_gate.init_issued&&(init==Sm8750ScmTimeout||init==Sm8750ScmWaitqError||init==Sm8750ScmIoError));
 a6sec_finished=Ace6ScmFinish(&ace6_scm_gate,retain);
 int survey=Ace6SmmuReadArgument;
 if(a6sec_init_completed&&a6sec_finished&&Ace6IoWindowOpen(&a6sec_smmu,&a6gc_map_ops,0x3da0000,0x40000,PAGE_SIZE)){
  const Ace6SmmuReadOps io={NULL,0x40000,a6sec_smmu_read};
  survey=Ace6SmmuReadRun(&io,&a6sec_survey);
  (void)Ace6IoWindowClose(&a6sec_smmu,&a6gc_map_ops,a6sec_smmu.address,0x40000);
 }
 a6sec_pass=a6sec_init_completed&&a6sec_finished&&!survey&&!ace6_scm_gate.denied&&
  !a6sec_smmu_denied&&!a6sec_smmu.active&&!a6sec_smmu.errors&&
  a6sec_survey.groups_read==a6sec_survey.groups&&a6sec_survey.banks_read==a6sec_survey.banks;
 hakios_tl("ace6-gpu-sec: info=%u queues=%u intid=%u probe=%u available=%x pas=%u supported=%u\n",info,a6sec_queues,a6sec_intid,probe,a6sec_available,pas,a6sec_supported);
 hakios_tl("ace6-gpu-sec: GPU_INIT_REGS request=9 status=%u x0=%lld x1=%llx calls=%u interrupted=%u waitq=%u busy=%u elapsed-us=%u\n",init,(long long)a6sec_init.x0,(unsigned long long)a6sec_init.x1,a6sec_init.calls,a6sec_init.interrupted,a6sec_init.waitq,a6sec_init.busy,a6sec_init.elapsed_us);
 hakios_tl("ace6-gpu-sec: gate-phase=%u calls=%u denied=%u pending=%u interrupted=%u finished=%u scm-polls=%u\n",__atomic_load_n(&ace6_scm_gate.phase,__ATOMIC_ACQUIRE),ace6_scm_gate.calls,ace6_scm_gate.denied,ace6_scm_gate.pending_wait,ace6_scm_gate.interrupted,a6sec_finished,a6sec_scm.polls);
 const Ace6SmmuReadReport *r=&a6sec_survey;
 hakios_tl("ace6-gpu-smmu: code=%d IDR0=%x IDR1=%x IDR2=%x SCR0=%x SACR=%x GFSR=%x\n",survey,r->idr0,r->idr1,r->idr2,r->scr0,r->sacr,r->gfsr);
 hakios_tl("ace6-gpu-smmu: groups=%u scanned=%u banks=%u captured=%u global-pages=%u output-bits=%u valid=%u SID0=%u SID1=%u SID5=%u CB0=%u CB2=%u\n",r->groups,r->groups_read,r->banks,r->banks_read,r->global_pages,r->output_bits,r->valid_streams,r->sid_matches[0],r->sid_matches[1],r->sid_matches[2],r->bank_matches[0],r->bank_matches[1]);
 for(unsigned n=0;n<r->groups_read;++n)hakios_tl("ace6-gpu-smmu: STREAM slot=%u SMR=%x S2CR=%x\n",n,r->smr[n],r->s2cr[n]);
 for(unsigned n=0;n<r->banks_read;++n){const Ace6SmmuBankRead *b=&r->cb[n];
  hakios_tl("ace6-gpu-smmu: CB=%u SCTLR=%x ACTLR=%x TCR2=%x TTBR0=%x:%x TTBR1=%x:%x TCR=%x MAIR=%x:%x FSR=%x CBAR=%x CBA2R=%x\n",n,b->words[0],b->words[1],b->words[2],b->words[4],b->words[3],b->words[6],b->words[5],b->words[7],b->words[9],b->words[8],b->words[10],b->cbar,b->cba2r);
 }
 hakios_tl("ace6-gpu-smmu: reads=%u denied=%u maps=%u releases=%u active=%u errors=%u register-writes=0 last=%x\n",r->reads,a6sec_smmu_denied,a6sec_smmu.maps,a6sec_smmu.releases,a6sec_smmu.active,a6sec_smmu.errors,r->last_offset);
 hakios_tl("ACE6 GPU SECURITY %s; SCM completed and SMMU observed; no context writes or GPU submission.\n",a6sec_pass?"PASS":"BLOCKED");
 return a6sec_finished&&!a6sec_smmu.active;
}

/* SPDX-License-Identifier: MIT */
static int a6st_master_idle(void *);
static Ace6IoWindow a6gm_tcm_window;
static unsigned a6gm_bad;
static int a6gm_address_allowed(uint32_t at)
{
 const Ace6GmuStageLease *s=&ace6_gmu_stage;
 if(!a6gm_tcm_window.active||s->phase!=1||!s->image||s->block_index>=s->image->count||at<0x3d6d000||at-0x3d6d000>=0x8000||at&3)return 0;
 const Ace6GmuBlock *b=&s->image->block[s->block_index];const uint32_t base=Ace6GmuTcmPhysical(b);
 return b->target<2&&b->bytes>=4&&at>=base&&at-base<=b->bytes-4;
}
static int a6gm_read(void *p,uint32_t at,uint32_t *value)
{
 (void)p;if(!value||!a6gm_address_allowed(at)){a6gm_bad++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("ldr %w0, [%1]" : "=&r"(*value) : "r"(a6gm_tcm_window.address+at-0x3d6d000) : "memory");
 __asm__ volatile("dsb sy":::"memory");return 0;
}
static int a6gm_write(void *p,uint32_t at,uint32_t value)
{
 (void)p;if(!a6gc_thread(NULL)||!a6gm_address_allowed(at)||!Ace6GmuStageWriteAllowed(&ace6_gmu_stage,at,value)){a6gm_bad++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("str %w0, [%1]" : "+r"(value) : "r"(a6gm_tcm_window.address+at-0x3d6d000) : "memory");
 __asm__ volatile("dsb sy":::"memory");return 0;
}
static const Ace6GmuStageOps a6gm_ops={NULL,a6st_master_idle,a6gm_read,a6gm_write};
static int ace6_gpu_gmu_stage_work(Ace6SmmuContextLease *c)
{
 const Ace6GmuImage *g=hakios_ace6_gpu_gmu_memory_profile();
 const int detached=Ace6StreamCanReturn(&ace6_stream_lease)&&ace6_stream_lease.step==60;
 const int retained=ace6_stream_lease.phase==1&&ace6_stream_lease.step==30&&ace6_stream_lease.routed==7&&!ace6_stream_lease.faulted;
 if(!g||(!detached&&!retained)||c->enabled!=3||c->prepared!=3)return 1;
 if(Ace6IoWindowOpen(&a6gm_tcm_window,&a6gc_map_ops,0x3d6d000,0x8000,PAGE_SIZE))
  (void)Ace6GmuStageRun(&a6gm_ops,&ace6_gmu_stage,g,(const uint8_t *)c->bank[1].backing.data,c->bank[1].backing.data_bytes);
 if(Ace6GmuStageCanReturn(&ace6_gmu_stage)&&a6gm_tcm_window.active)
  (void)Ace6IoWindowClose(&a6gm_tcm_window,&a6gc_map_ops,a6gm_tcm_window.address,0x8000);
 return Ace6GmuStageCanReturn(&ace6_gmu_stage)&&!a6gm_tcm_window.active;
}
static void a6gm_report(void)
{
 const Ace6GmuImage *g=hakios_ace6_gpu_gmu_memory_profile();const Ace6GmuStageLease *s=&ace6_gmu_stage;
 if(g)for(unsigned n=0;n<g->regions;++n){const Ace6GmuRegion *r=&g->region[n];
  hakios_tl("ace6-gmu-stage: region=%u iova=%x bytes=%x offset=%x perm=%x physical=%llx\n",n,r->iova,r->bytes,r->offset,r->permissions,(unsigned long long)(ace6_context_lease.bank[1].backing.data_physical+r->offset));
 }
 hakios_tl("ace6-gmu-stage: image=%u blocks=%u metadata=%u data=%u regions=%u backing=%u tables=%u\n",g?g->bytes:0,g?g->count:0,g?g->metadata:0,g?g->data:0,g?g->regions:0,g?g->data_bytes:0,g?g->table_bytes:0);
 hakios_tl("ace6-gmu-stage: rc=%u step=%u phase=%u tcm-blocks=%u writes=%u reads=%u verified=%u ddr-checked=%u idle-checks=%u\n",s->code,s->step,s->phase,s->blocks,s->writes,s->reads,s->verified,s->ddr_checked,s->idle_checks);
 hakios_tl("ace6-gmu-stage: core=%x pwr=%x hfi=%x denied=%u quarantine=%u last=%x got=%x expected=%x\n",s->core,s->pwr,s->hfi,a6gm_bad,s->quarantines,s->last_offset,s->got,s->expected);
 hakios_tl("ace6-gmu-stage: maps=%u releases=%u active=%u errors=%u memory=%u reset-writes=0 executed=0\n",a6gm_tcm_window.maps,a6gm_tcm_window.releases,a6gm_tcm_window.active,a6gm_tcm_window.errors,hakios_ace6_gpu_smmu_memory_active());
 const int pass=g&&s->step==4&&!s->code&&s->writes&&s->writes==s->verified&&s->reads==s->verified&&s->ddr_checked==g->data_bytes&&!s->quarantines&&!a6gm_bad&&a6gm_tcm_window.maps==1&&a6gm_tcm_window.releases==1&&!a6gm_tcm_window.active&&!a6gm_tcm_window.errors&&!hakios_ace6_gpu_smmu_memory_active()&&Ace6GmuStageCanReturn(s);
 hakios_tl("ACE6 GMU STAGING %s; firmware read back; CM3 held in reset.\n",pass?"PASS":"BLOCKED");
}

/* SPDX-License-Identifier: MIT */
static Ace6IoWindow a6gb_windows[5];
static unsigned a6gb_bad,a6gb_maps,a6gb_releases;
static const uint32_t a6gb_base[]={0x3d7d000,0x3d0f000,0x3d50000,0x3d68024,0x3d90000};
static const uint32_t a6gb_bytes[]={0x12000,0x200,0x10000,8,0x10000};
static uintptr_t a6gb_address(uint32_t at)
{for(unsigned n=0;n<5;++n)if(a6gb_windows[n].active&&at>=a6gb_base[n]&&at-a6gb_base[n]<=a6gb_bytes[n]-4)return a6gb_windows[n].address+at-a6gb_base[n];return 0;}
static int a6gb_read(void *p,uint32_t at,uint32_t *v)
{
 (void)p;uintptr_t address=a6gb_address(at);if(!address||!v||!a6gc_thread(NULL)||!Ace6GmuBootReadAllowed(at)){a6gb_bad++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("ldr %w0, [%1]" : "=&r"(*v) : "r"(address) : "memory");
 __asm__ volatile("dsb sy":::"memory");return 0;
}
static int a6gb_write(void *p,uint32_t at,uint32_t v)
{
 (void)p;uintptr_t address=a6gb_address(at);if(!address||!a6gc_thread(NULL)||!Ace6GmuBootWriteAllowed(&ace6_gmu_boot,at,v)){a6gb_bad++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("str %w0, [%1]" : "+r"(v) : "r"(address) : "memory");
 __asm__ volatile("dsb sy":::"memory");return 0;
}
static int a6gx_memory(unsigned);
static int a6gb_memory(void *p,unsigned op){(void)p;if(op==4||op==5)return a6gx_memory(op);return op==3?hakios_ace6_gpu_hfi_run():hakios_ace6_gpu_gmu_memory_boot(op);}
static const Ace6GmuBootOps a6gb_ops={NULL,a6st_master_idle,a6gb_read,a6gb_write,a6sec_now,a6gc_delay_us,a6gb_memory};
static int a6gb_hfi_read(void *p,uint32_t at,uint32_t *v)
{(void)p;return ace6_gmu_boot.phase==1&&ace6_gmu_boot.step==26?Ace6GmuBootRead(&a6gb_ops,&ace6_gmu_boot,at,v):-1;}
static int a6gb_hfi_write(void *p,uint32_t at,uint32_t v)
{(void)p;return ace6_gmu_boot.phase==1&&ace6_gmu_boot.step==26?Ace6GmuBootPut(&a6gb_ops,&ace6_gmu_boot,at,v):-1;}
/* SPDX-License-Identifier: MIT */
extern int hakios_ace6_gpu_gx_rails_retain(void);
static unsigned a6gx_denied,a6gx_halt_held;
static int a6gx_ready(void *p)
{
 (void)p;const Ace6HfiReport *h=hakios_ace6_gpu_hfi_report();
 return a6gc_thread(NULL)&&ace6_gmu_boot.phase==1&&ace6_gmu_boot.step==27&&
  ace6_gmu_boot.protocol_done&&h->phase==3&&h->vote_enabled&&h->votes==1&&h->sent==6&&h->acks==6&&
  !h->rc&&!h->io_failed&&!h->locks&&ace6_stream_lease.routed==7&&
  ace6_context_lease.enabled==3&&hakios_ace6_gpu_smmu_memory_active();
}
#ifndef ACE6_GPU_GX_HOST
static int a6gx_read(void *p,uint32_t at,uint32_t *v)
{
 (void)p;uintptr_t addr=a6gb_address(at);
 if(!addr||!v||!a6gc_thread(NULL)||!Ace6GxReadAllowed(at)){a6gx_denied++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("ldr %w0, [%1]":"=&r"(*v):"r"(addr):"memory");
 __asm__ volatile("dsb sy":::"memory");return 0;
}
static int a6gx_write(void *p,uint32_t at,uint32_t v)
{
 (void)p;uintptr_t addr=a6gb_address(at);
 if(!addr||!a6gc_thread(NULL)||!Ace6GxWriteAllowed(&ace6_gx_lease,at,v)){a6gx_denied++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("str %w0, [%1]":"+r"(v):"r"(addr):"memory");
 __asm__ volatile("dsb sy":::"memory");return 0;
}
#endif
static int a6gx_quiet(void *p)
{
 (void)p;Ace6GmuBootLease *s=&ace6_gmu_boot;uint32_t reset=0;
 if(!a6gc_thread(NULL)||s->phase!=1||s->step!=51||
  Ace6GmuBootRead(&a6gb_ops,s,A6GB_REG(A8XX_GMUCX_CM3_SYSRESET),&reset)||reset!=1||
  Ace6GmuBootTcsIdle(&a6gb_ops,s))return 0;
 s->step=44;a6gx_halt_held=1;
 if(Ace6GmuBootPut(&a6gb_ops,s,A6GB_REG(A8XX_GBIF_HALT),2)||
  Ace6GmuBootPoll(&a6gb_ops,s,A6GB_REG(A8XX_GBIF_HALT_ACK),2,2,100000,&s->halt_ack))return 0;
 s->step=51;return 1;
}
static int a6gx_rails(void *p){(void)p;return hakios_ace6_gpu_gx_rails_retain();}
static const Ace6GxOps a6gx_ops={NULL,a6gx_ready,a6gx_quiet,a6gx_rails,a6gx_read,a6gx_write,a6sec_now,a6gc_delay_us};
#ifndef ACE6_GPU_GX_HOST
/* SPDX-License-Identifier: MIT */
static int a6zap_smc(void *p,uint64_t regs[8])
{
 (void)p;
 if(!a6gc_thread(NULL)||!a6sec_depth||!Ace6ScmCanReturn(&ace6_scm_gate)||
  !hakios_ace6_gpu_zap_authorize(regs))return -1;
 __asm__ volatile("dsb sy":::"memory");
 int rc=Sm8750ScmSmcInstruction(NULL,regs);
 __asm__ volatile("dsb sy":::"memory");
 if(!rc)hakios_ace6_gpu_zap_observe(regs);return rc;
}
static const Sm8750ScmOps a6zap_ops={NULL,a6zap_smc,a6sec_now,a6sec_sleep,a6sec_take,a6sec_drop,NULL,NULL};
static int a6zap_work(void)
{
 uint32_t mode=0;PE_parse_boot_argn("ace6_gpu_clock",&mode,sizeof mode);if(mode!=16)return -1;
 if(!a6gc_thread(NULL)||!a6sec_pass||ace6_tree_lease.phase!=1||
  !ace6_gmu_boot.protocol_done||ace6_gx_lease.phase!=1||ace6_gx_lease.step!=16||
  !ace6_gx_lease.request_cleared||ace6_context_lease.enabled!=3||ace6_stream_lease.routed!=7||
  !Ace6ScmPrepareReturn(&ace6_scm_gate))return -1;
 return hakios_ace6_gpu_zap_run(&a6zap_ops,1);
}
static int a6zap_resident_start(void *p)
{
 (void)p;
 if(!a6gc_thread(NULL)||!a6sec_pass||ace6_tree_lease.phase!=1||
  ace6_cp_init.phase!=1||ace6_cp_init.step!=30||!ace6_cp_init.exec_done||
  !ace6_gmu_boot.protocol_done||ace6_gx_lease.phase!=1||ace6_gx_lease.step!=16||
  !ace6_gx_lease.hold_oob||!ace6_gx_lease.held_oob||ace6_gx_lease.request_cleared||
  ace6_context_lease.enabled!=3||ace6_stream_lease.routed!=7||
  !Ace6ScmPrepareReturn(&ace6_scm_gate))return -1;
 return hakios_ace6_gpu_zap_authenticate(&a6zap_ops,1);
}
static int a6zap_resident_check(void *p){(void)p;return hakios_ace6_gpu_zap_resident();}
static int a6zap_resident_stop(void *p,int stopped)
{
 (void)p;const Ace6CpInitLease *s=&ace6_cp_init;
 if(!stopped||!a6gc_thread(NULL)||s->phase!=3||s->step!=50||!s->exec_done||!s->secure_done||
  !s->stop_done||!(s->gx_ack&1)||!(s->client_ack&1)||!(s->arb_ack&2)||
  s->denied||s->quarantines||s->code||!ace6_gx_lease.held_oob)return -1;
 return hakios_ace6_gpu_zap_shutdown(&a6zap_ops,1);
}
static void a6zap_report(void)
{
 const Ace6ZapSessionReport *r=hakios_ace6_gpu_zap_report();
 hakios_tl("ace6-zap: phase=%u step=%u code=%u metadata=%u gate=%u/%u attempted=%x completed=%x denied=%u\n",r->phase,r->step,r->code,r->metadata_phase,r->gate_phase,r->gate_stage,r->attempted,r->completed,r->denied);
 hakios_tl("ace6-zap: meta-pa=%llx bytes=%u span=%u loaded=%u padding=%u region=%u maps=%u/%u\n",(unsigned long long)r->metadata_phys,r->metadata_bytes,r->span,r->loaded_bytes,r->padding_checked,r->region_active,r->mapped,r->unmapped);
 hakios_tl("ace6-zap: smcs=%u waitq=%u interrupted=%u busy=%u elapsed-us=%u can-return=%u\n",r->calls,r->waitq,r->interrupted,r->busy,r->elapsed_us,hakios_ace6_gpu_zap_can_return());
 hakios_tl("ace6-zap: held-for-cp=%u authenticated=%u cp-stopped=%u shutdown=%u\n",r->hold_for_cp,r->authenticated,r->cp_stop_proven,r->shutdown_completed);
 for(unsigned n=0;n<4;++n){const Sm8750SmcResult *s=&r->result[n];
  hakios_tl("ace6-zap: call=%u fid=%x status=%u x0=%lld x1=%llx calls=%u\n",n,s->fid,s->status,(long long)s->x0,(unsigned long long)s->x1,s->calls);
 }
}
static void a6zap_map_report_log(void)
{
 const Ace6ZapMapReport *r=hakios_ace6_gpu_zap_mapping_report();
 hakios_tl("ace6-zmap: phase=%u step=%u code=%u maps=%u/%u rw=%x faults=%x hw-page=%u length=%u offset=%u\n",r->phase,r->step,r->code,r->mapped,r->unmapped,r->rw_mask,r->fault_mask,r->page_bytes,r->length,r->offset);
 hakios_tl("ace6-zmap: va=%llx base=%llx tcr=%llx\n",(unsigned long long)r->va,(unsigned long long)r->base,(unsigned long long)r->tcr);
 for(unsigned n=0;n<4;++n)hakios_tl("ace6-zmap: page=%u before=%llx after=%llx\n",n,(unsigned long long)r->par[n],(unsigned long long)r->after[n]);
 uint32_t mode=0;PE_parse_boot_argn("ace6_gpu_clock",&mode,sizeof mode);
 const int pass=r->phase==2&&r->step==40&&!r->code&&r->mapped==1&&r->unmapped==1&&r->rw_mask==(mode==15?1u:15u)&&r->fault_mask==15&&hakios_ace6_gpu_zap_can_return();
 if(mode==15)hakios_tl("ACE6 ZAP EXACT MAP PROBE %s; one page and three fault guards; no PAS or RAM access.\n",pass?"PASS":"BLOCKED");
 else hakios_tl("ACE6 ZAP MAP PROBE %s; translation only; no PAS or RAM access.\n",pass?"PASS":"BLOCKED");
 if(mode==15){const Ace6ExactZapReport *e=hakios_ace6_zap_window_report();
  hakios_tl("ace6-zwin: phase=%u step=%u code=%u allocated=%u mapped=%u unmapped=%u freed=%u\n",e->phase,e->step,e->code,e->allocated,e->mapped,e->unmapped,e->freed);
  hakios_tl("ace6-zwin: va=%llx pte=%llx expanded=%u stores=%u flushes=%u\n",(unsigned long long)e->va,(unsigned long long)e->expected,e->expanded,e->stores,e->flushes);
  for(unsigned n=0;n<4;++n)hakios_tl("ace6-zwin: leaf=%u before=%llx live=%llx after=%llx\n",n,(unsigned long long)e->before[n],(unsigned long long)e->live[n],(unsigned long long)e->after[n]);
 }
}

/* SPDX-License-Identifier: MIT */
/* Coherence saved observations inlined above. */
static Ace6IoWindow a6ci_gpu_window;
static Ace6CpHwInitReport a6ci_report;
static unsigned a6ci_bad;
static unsigned a6ci_setup_requested;
static unsigned a6ci_execution_requested;
static unsigned a6ci_secure_requested;
static unsigned a6ci_post_requested;
static unsigned a6ci_memwrite_requested;
static unsigned a6ci_coherence_requested;
static int a6ce_context_read(void *,uint32_t,uint32_t *);
static uint32_t a6ce_context_base(void);
static uintptr_t a6ci_address(uint32_t reg)
{
 if(reg<0x10000&&a6ci_gpu_window.active)return a6ci_gpu_window.address+4u*reg;
 if(reg>=0x1b400&&reg<0x27c00)return a6gb_address(0x3d00000u+4u*reg);
 return 0;
}
static int a6ci_admitted(void)
{return a6gc_thread(NULL)&&ace6_gx_lease.phase==1&&ace6_gx_lease.step==16&&
 ace6_gx_lease.hold_oob&&ace6_gx_lease.held_oob&&!ace6_gx_lease.request_cleared&&
 ace6_gmu_boot.protocol_done&&ace6_context_lease.enabled==3&&ace6_stream_lease.routed==7&&
 (hakios_ace6_gpu_cp_memory_active()==2||hakios_ace6_gpu_cp_memory_active()==4);}
#ifndef ACE6_GPU_CP_INIT_HOST
static int a6ci_raw_read(void *p,uint32_t r,uint32_t *v)
{
 (void)p;uintptr_t at=a6ci_address(r);
 if(!v||!at||!a6ci_admitted()||!Ace6CpInitReadAllowed(&ace6_cp_init,r)){a6ci_bad++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("ldr %w0, [%1]":"=&r"(*v):"r"(at):"memory");
 __asm__ volatile("dsb sy":::"memory");return 0;
}
static int a6ci_raw_write(void *p,uint32_t r,uint32_t v)
{
 (void)p;uintptr_t at=a6ci_address(r);
 if(!at||!a6ci_admitted()||!Ace6CpInitWriteAllowed(&ace6_cp_init,r,v)){a6ci_bad++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("str %w0, [%1]":"+r"(v):"r"(at):"memory");
 __asm__ volatile("dsb sy":::"memory");return 0;
}
static int a6ci_raw_barrier(void *p){(void)p;if(!a6ci_admitted())return -1;__asm__ volatile("dsb sy":::"memory");return 0;}
#endif
static const Ace6CpControlOps a6ci_ops={NULL,a6ci_raw_read,a6ci_raw_write,a6ci_raw_barrier,a6sec_now,a6gc_delay_us};
static int a6ci_work_with_fixed(const Ace6CpFixedNopHooks *fixed)
{
 if(!a6ci_admitted()||Ace6CpInitBegin(&ace6_cp_init,1))return -1;
 if(!Ace6IoWindowOpen(&a6ci_gpu_window,&a6gc_map_ops,0x3d00000,0x40000,PAGE_SIZE))return Ace6CpInitBad(&ace6_cp_init,10);
 if(hakios_ace6_gpu_cp_hwinit(&a6ci_ops,&ace6_cp_init,&a6ci_report))return -1;
 if(a6ci_setup_requested){
  Ace6CpSetupView v={};
  if(hakios_ace6_gpu_cp_memory_setup_view(&v))return Ace6CpInitBad(&ace6_cp_init,17);
  if(a6ci_execution_requested){
   const Ace6CpExecutionHooks h={NULL,a6ce_context_base(),a6ce_context_read,
    a6ci_secure_requested?a6zap_resident_start:NULL,a6ci_secure_requested?a6zap_resident_check:NULL,a6ci_secure_requested?a6zap_resident_stop:NULL,a6ci_post_requested,a6ci_memwrite_requested,a6ci_coherence_requested};
   if(fixed?hakios_ace6_gpu_cp_execute_fixed_nop(&a6ci_ops,&ace6_cp_init,&v,&h,fixed,&a6ci_report):
    hakios_ace6_gpu_cp_execute(&a6ci_ops,&ace6_cp_init,&v,&h,&a6ci_report))return -1;
  }else if(hakios_ace6_gpu_cp_setup(&a6ci_ops,&ace6_cp_init,&v,&a6ci_report))return -1;
 }
 if(!ace6_cp_init.stop_done&&Ace6CpInitStop(&a6ci_ops,&ace6_cp_init))return -1;
 if(!Ace6IoWindowClose(&a6ci_gpu_window,&a6gc_map_ops,a6ci_gpu_window.address,0x40000))return Ace6CpInitBad(&ace6_cp_init,11);
 if(Ace6GxReleaseHeldOob(&a6gx_ops,&ace6_gx_lease,ace6_cp_init.stop_done))return Ace6CpInitBad(&ace6_cp_init,12);
 return Ace6CpInitFinish(&ace6_cp_init,!a6ci_gpu_window.active,ace6_gx_lease.request_cleared&&!ace6_gx_lease.held_oob);
}
static int a6ci_work(void){return a6ci_work_with_fixed(NULL);}
int hakios_ace6_gpu_cp_work_fixed_nop(const Ace6CpFixedNopHooks *fixed){
 if(!fixed||!a6ci_setup_requested||!a6ci_execution_requested||!a6ci_secure_requested||
  !a6ci_post_requested||!a6ci_memwrite_requested||a6ci_coherence_requested)return -1;
 return a6ci_work_with_fixed(fixed);
}
static int a6mw_retire(int cleared)
{
 if(!a6ci_memwrite_requested)return 0;
 const Ace6CpMemoryReport *m=hakios_ace6_gpu_cp_memory_report();
 if(!cleared||m->phase!=2||!m->released||m->active||
  m->immutable_checked!=(a6ci_coherence_requested?229040u:229360u)||
  m->mutable_bytes!=(a6ci_coherence_requested?336u:16u)||!m->post_retired)return Ace6CpInitBad(&ace6_cp_init,29);
 if(a6ci_coherence_requested){
  const Ace6CoherenceReport *r=hakios_ace6_gpu_coherence_report();
  if(!m->coherence_retired||r->phase!=4||r->active||r->padding_checked!=24576||
   !hakios_ace6_gpu_coherence_can_return()||Ace6CoherenceCommandsRetired(&ace6_cp_init.coherence,1,1,1))
   return Ace6CpInitBad(&ace6_cp_init,30);
 }
 return Ace6MemWriteRetired(&ace6_cp_init.memwrite,1,1,1)?Ace6CpInitBad(&ace6_cp_init,29):0;
}
static void a6coh_report_log(void)
{
 if(!a6ci_coherence_requested)return;
 const Ace6CoherenceReport *r=hakios_ace6_gpu_coherence_report();
 const Ace6CpMemoryReport *m=hakios_ace6_gpu_cp_memory_report();
 const Ace6CoherenceCommands *s=&ace6_cp_init.coherence;
 for(unsigned page=111;page<=158;++page){uint32_t v[4]={0};
  if(Ace6CoherenceDiagnosticWords(page,r,s,m,v))
   hakios_tl("ace6-coh: page=%u a=%x b=%x c=%x d=%x\n",page,v[0],v[1],v[2],v[3]);
 }
 const int pass=Ace6CoherenceCommandsCanReturn(s)&&s->phase==4&&s->done==9&&
  r->phase==4&&!r->code&&!r->active&&r->padding_checked==24576&&m->coherence_retired&&
  m->phase==2&&!m->active&&m->immutable_checked==229040&&m->mutable_bytes==336&&
  hakios_ace6_gpu_coherence_can_return();
 hakios_tl("ACE6 COHERENCE READ %s; V4 and eight V9a rounds; no rendering.\n",pass?"PASS":"BLOCKED");
}
static void a6ci_report_log(void)
{
 const Ace6CpInitLease *s=&ace6_cp_init;
 if(a6ci_memwrite_requested){
  const Ace6CpHwInitReport *r=&a6ci_report;
  hakios_tl("ace6-memwrite: phase=%u code=%u kicks=%u submitted=%u completed=%u stopped=%u retired=%u\n",s->memwrite.phase,s->memwrite.code,s->memwrite.kicks,s->memwrite.submitted,s->memwrite.completed,s->memwrite.stopped,s->memwrite.retired);
  hakios_tl("ace6-memwrite: rc=%x fence=%u observed=%u retired-fence=%u scratch=%x\n",r->mw_rc,r->mw_seq,r->mw_observed,r->mw_retired_fence,r->mw_scratch);
  hakios_tl("ace6-memwrite: rptr=%u shadow=%u bv=%u mask=%x scratch-reg=%x idle=%u\n",s->mw_rptr,r->mw_shadow,r->mw_bv,s->mw_irq_mask,s->mw_scratch_reg,r->mw_idle);
  const Ace6CpMemoryReport *c=hakios_ace6_gpu_cp_memory_report();
  hakios_tl("ace6-memwrite: memory=%u phase=%u active=%u immutable=%u mutable=%u post=%u\n",s->memwrite.retired,c->phase,c->active,c->immutable_checked,c->mutable_bytes,c->post_retired);
 }
 hakios_tl("ace6-cpinit: phase=%u step=%u code=%u index=%u initialized=%u stopped=%u denied=%u quarantine=%u\n",s->phase,s->step,s->code,s->init_index,s->init_done,s->stop_done,s->denied+a6ci_bad,s->quarantines);
 hakios_tl("ace6-cpinit: rc=%x failure-step=%x reason=%u reg=%x:%x value=%x:%x expect=%x:%x hw-inits=%u\n",a6ci_report.rc,a6ci_report.step,a6ci_report.reason,a6ci_report.reg_hi,a6ci_report.reg_lo,a6ci_report.value_hi,a6ci_report.value_lo,a6ci_report.expect_hi,a6ci_report.expect_lo,a6ci_report.hw_inits);
 hakios_tl("ace6-cpinit: reads=%u writes=%u barriers=%u polls=%u sqe=%x gx-ack=%x client-ack=%x arb-ack=%x aperture=%x\n",s->reads,s->writes,s->barriers,s->polls,s->sqe_after,s->gx_ack,s->client_ack,s->arb_ack,s->aperture_after);
 hakios_tl("ace6-cpinit: maps=%u/%u active=%u errors=%u held-oob=%u cleared=%u\n",a6ci_gpu_window.maps,a6ci_gpu_window.releases,a6ci_gpu_window.active,a6ci_gpu_window.errors,ace6_gx_lease.held_oob,ace6_gx_lease.request_cleared);
 const int pass=s->phase==2&&s->step==60&&!s->code&&s->init_index==Ace6CpInitWordCount&&s->init_done&&s->stop_done&&!s->denied&&!s->quarantines&&!a6ci_bad&&!a6ci_report.rc&&a6ci_report.hw_inits==1&&a6ci_gpu_window.maps==1&&a6ci_gpu_window.releases==1&&!a6ci_gpu_window.active&&!a6ci_gpu_window.errors&&!ace6_gx_lease.held_oob&&ace6_gx_lease.request_cleared;
 if(!a6ci_execution_requested)hakios_tl("ACE6 CP INIT %s; registers initialized and halted; no SQE start or command submitted.\n",pass?"PASS":"BLOCKED");
 if(a6ci_setup_requested){
  hakios_tl("ace6-cpsetup: required=%u index=%u microcode=%u ring=%u rc=%x detached=%u rptr=%x wptr=%x\n",s->setup_required,s->setup_index,s->microcode_done,s->ring_done,a6ci_report.setup_rc,a6ci_report.ring_detached,a6ci_report.rptr,a6ci_report.wptr);
  if(!a6ci_execution_requested)hakios_tl("ACE6 CP SETUP %s; microcode and ring configured; no SQE start or command submitted.\n",
   pass&&s->setup_required&&s->setup_index==11&&s->microcode_done&&s->ring_done&&!a6ci_report.setup_rc&&a6ci_report.ring_detached?"PASS":"BLOCKED");
 }
 if(a6ci_execution_requested){
  const Ace6CpHwInitReport *r=&a6ci_report;
  hakios_tl("ace6-cpexec: required=%u sqe-writes=%u wptr-writes=%u completed=%u rc=%x starts=%u target=%u shadow=%u\n",s->exec_required,s->exec_sqe_writes,s->exec_wptr_writes,s->exec_done,r->exec_rc,r->cp_starts,r->target,r->shadow);
  hakios_tl("ace6-cpexec: sqe=%x rptr=%x bv=%x bv-shadow=%x rbbm=%x irq=%x global=%x cx=%x fence=%x\n",s->exec_sqe,s->exec_rptr,s->exec_bv,r->bv_shadow,s->exec_rbbm,s->exec_irq,s->exec_global,s->exec_cx,s->exec_fence);
  hakios_tl("ace6-cpexec: route=%x sgfsr-before=%x after=%x sticky=%x cb0=%x cb2=%x health-reads=%u\n",r->route,r->sgfsr_before,r->sgfsr_after,r->sticky_gfsr,r->sticky_cb0,r->sticky_cb2,r->health_reads);
  hakios_tl("ace6-cpexec: idle-us=%u gmu-info=%x gmu-init=%x detached=%u\n",r->idle_us,r->gmu_info,r->gmu_init,r->ring_detached);
  if(!a6ci_secure_requested)hakios_tl("ACE6 CP ME INIT %s; one command consumed and CP halted; no secure exit or rendering.\n",pass&&s->exec_done&&r->cp_starts==1&&r->target==10&&r->shadow==10&&r->ring_detached?"PASS":"BLOCKED");
  if(a6ci_secure_requested){
   hakios_tl("ace6-cpsecure: required=%u wptr-writes=%u completed=%u rc=%x exits=%u target=%u shadow=%u\n",s->secure_required,s->secure_wptr_writes,s->secure_done,r->secure_rc,r->secure_exits,r->secure_target,r->secure_shadow);
   hakios_tl("ace6-cpsecure: rptr=%x bv=%x bv-shadow=%x rbbm=%x irq=%x global=%x cx=%x fence=%x\n",s->secure_rptr,s->secure_bv,r->secure_bv_shadow,s->secure_rbbm,s->secure_irq,s->secure_global,s->secure_cx,s->secure_fence);
   hakios_tl("ace6-cpsecure: idle-us=%u authenticated=%u resident=%u shutdown=%u detached=%u\n",r->secure_idle_us,r->zap_authenticated,r->zap_resident_seen,r->zap_shutdown,r->ring_detached);
   hakios_tl("ACE6 CP SECURE EXIT %s; command consumed and CP halted; ZAP shut down; no rendering.\n",pass&&s->secure_done&&r->secure_exits==1&&r->secure_target==12&&r->secure_shadow==12&&r->zap_authenticated&&r->zap_resident_seen&&r->zap_shutdown&&r->ring_detached?"PASS":"BLOCKED");
  }
  if(a6ci_post_requested){
   const Ace6CpPostState *p=&s->post;
   hakios_tl("ace6-cppost: required=%u completed=%u index=%u samples=%u aperture=%x gmem=%x\n",p->required,p->done,p->index,p->samples,p->aperture,p->gmem);
   hakios_tl("ace6-cppost: reads=%u writes=%u barriers=%u all-ones=%u\n",p->reads,p->writes,p->barriers,p->all_ones);
   hakios_tl("ace6-cppost: checked=%u hash=%x image=%u padding=%u\n",p->checked,p->page_hash,Ace6CpPostImageBytes,4096-Ace6CpPostImageBytes);
   hakios_tl("ACE6 CP POST CONFIG %s; GMEM read back and power-up page verified; no HWCG or rendering.\n",pass&&p->done&&p->index==Ace6CpPostOpCount&&p->samples==Ace6CpPostSampleCount&&p->gmem==0x0c000000&&p->checked==4096?"PASS":"BLOCKED");
  }
 }
}

#endif
static int a6gx_memory(unsigned op)
{
 if(op==4){int rc=Ace6GxStart(&a6gx_ops,&ace6_gx_lease);
#ifndef ACE6_GPU_GX_HOST
  uint32_t mode=0;PE_parse_boot_argn("ace6_gpu_clock",&mode,sizeof mode);if(!rc&&(mode==13||mode==16))rc=a6zap_work();if(!rc&&mode==14)rc=hakios_ace6_gpu_zap_mapping_probe();if(!rc&&mode==15)rc=hakios_ace6_gpu_zap_exact_mapping_probe();if(!rc&&(mode==18||mode==19||mode==20||mode==21||mode==22||mode==23)){a6ci_setup_requested=(mode==19||mode==20||mode==21||mode==22||mode==23);a6ci_execution_requested=(mode==20||mode==21||mode==22||mode==23);a6ci_secure_requested=(mode==21||mode==22||mode==23);a6ci_post_requested=(mode==22||mode==23);a6ci_memwrite_requested=(mode==23);
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
if(Ace6FixedNopProfile())rc=hakios_ace6_gpu_fixed_work();else
#endif
rc=a6ci_work();}
#endif
  return rc; }
#ifndef ACE6_GPU_GX_HOST
 if(!hakios_ace6_gpu_zap_can_return()||!Ace6CpInitCanPowerDown(&ace6_cp_init))return -1;
#endif
 if(op!=5)return -1;
 if(Ace6GxStop(&a6gx_ops,&ace6_gx_lease))return -1;
 /* RSCC sleep needs the fabric available. Only the owned arbiter request
  * is released after GX-off proof; final stop reclaims it before teardown. */
 ace6_gmu_boot.step=52;
 if(!a6gx_halt_held||Ace6GmuBootPut(&a6gb_ops,&ace6_gmu_boot,A6GB_REG(A8XX_GBIF_HALT),0))return -1;
 a6gx_halt_held=0;ace6_gmu_boot.step=51;return 0;
}
static void a6gx_report(void)
{
 const Ace6GxLease *s=&ace6_gx_lease;
 hakios_tl("ace6-gx: phase=%u step=%u code=%u ready=%u quiet=%u stopped=%u finished=%u\n",s->phase,s->step,s->code,s->ready,s->quiet,s->stopped,s->finished);
 hakios_tl("ace6-gx: before=%x ack=%x ack-us=%u gfx=%x on-us=%u cleared=%u\n",s->before_info,s->ack,s->ack_us,s->gx_status,s->gx_on_us,s->request_cleared);
 hakios_tl("ace6-gx: gdscr-before=%x after=%x cfg=%x off-us=%u rails-retained=%u\n",s->gdscr_before,s->gdscr_after,s->cfg_after,s->collapse_us,s->rails_retained);
 hakios_tl("ace6-gx: reads=%u writes=%u polls=%u denied=%u quarantine=%u halt-held=%u\n",s->reads,s->writes,s->polls,s->denied+a6gx_denied,s->quarantines,a6gx_halt_held);
}

static int a6gb_body(void *p)
{
 Ace6SmmuContextLease *c=p;
 if(!ace6_gpu_gmu_stage_work(c))return -1;
 if(ace6_gmu_stage.step!=4||ace6_gmu_stage.code)return 0;
 for(unsigned n=0;n<5;++n)if(!Ace6IoWindowOpen(&a6gb_windows[n],&a6gc_map_ops,a6gb_base[n],a6gb_bytes[n],PAGE_SIZE))return 0;
 uint32_t mode=0;PE_parse_boot_argn("ace6_gpu_clock",&mode,sizeof mode);
 if(mode==9||mode==10||mode==11||mode==12||mode==13||mode==14||mode==15||mode==16||mode==17||mode==18||mode==19||mode==20||mode==21||mode==22||mode==23){const Ace6HfiOps hfi={NULL,a6gb_hfi_read,a6gb_hfi_write,a6sec_now,a6gc_delay_us};
  if(hakios_ace6_gpu_hfi_bind(&hfi))return 0;ace6_gmu_boot.protocol_enabled=1;ace6_gmu_boot.cycle_enabled=(mode==10||mode==11||mode==12||mode==13||mode==14||mode==15||mode==16||mode==17||mode==18||mode==19||mode==20||mode==21||mode==22||mode==23);ace6_gmu_boot.gx_enabled=(mode==12||mode==13||mode==14||mode==15||mode==16||mode==17||mode==18||mode==19||mode==20||mode==21||mode==22||mode==23);}
 if(mode==18||mode==19||mode==20||mode==21||mode==22||mode==23)ace6_gx_lease.hold_oob=1;
 (void)Ace6GmuBootRun(&a6gb_ops,&ace6_gmu_boot);
 if((mode==9||mode==10||mode==11||mode==12||mode==13||mode==14||mode==15||mode==16||mode==17||mode==18||mode==19||mode==20||mode==21||mode==22||mode==23)&&(Ace6GmuBootStopped(&ace6_gmu_boot)||Ace6GmuBootCanReturn(&ace6_gmu_boot)))hakios_ace6_gpu_hfi_stop();
 return Ace6GmuBootStopped(&ace6_gmu_boot)||Ace6GmuBootCanReturn(&ace6_gmu_boot)?0:-1;
}
static int a6gb_finish(void)
{
 if(!Ace6ContextCanReturn(&ace6_context_lease)||!Ace6StreamCanReturn(&ace6_stream_lease)||hakios_ace6_gpu_smmu_memory_active())return 0;
 if(Ace6GmuBootStopped(&ace6_gmu_boot)){if(Ace6GmuBootFinish(&a6gb_ops,&ace6_gmu_boot))return 0;}
 else if(!Ace6GmuBootCanReturn(&ace6_gmu_boot))return 0;
 if(ace6_gmu_boot.gx_attempted&&ace6_gx_lease.phase!=3)return 0;
 for(unsigned n=5;n>0;--n){Ace6IoWindow *w=&a6gb_windows[n-1];if(w->active&&!Ace6IoWindowClose(w,&a6gc_map_ops,w->address,w->logical_bytes))return 0;}
 if(ace6_gmu_boot.gx_attempted&&Ace6GxFinish(&ace6_gx_lease))return 0;
 if(ace6_gmu_boot.phase==3&&ace6_gmu_boot.completed)__atomic_store_n(&ace6_gmu_boot.phase,0,__ATOMIC_RELEASE);return Ace6GmuBootCanReturn(&ace6_gmu_boot);
}
static void a6gb_report(void)
{
 uint32_t mode=0;PE_parse_boot_argn("ace6_gpu_clock",&mode,sizeof mode);if(mode==13||mode==16||mode==21||mode==22||mode==23)a6zap_report();if(mode==18||mode==19||mode==20||mode==21||mode==22||mode==23)a6ci_report_log();if(mode==14||mode==15)a6zap_map_report_log();
 if(ace6_gmu_boot.gx_enabled)a6gx_report();
 const Ace6GmuBootLease *s=&ace6_gmu_boot;const Ace6GmuLiveMemory *m=hakios_ace6_gpu_gmu_memory_live();
 unsigned maps=0,releases=0,active=0,errors=0;for(unsigned n=0;n<5;++n){maps+=a6gb_windows[n].maps;releases+=a6gb_windows[n].releases;active+=a6gb_windows[n].active;errors+=a6gb_windows[n].errors;}
 a6gb_maps=maps;a6gb_releases=releases;
 hakios_tl("ace6-gmu-boot: rc=%u stop=%u step=%u phase=%u configs=%u release=%u init=%u hfi=%u stopped=%u completed=%u\n",s->code,s->stop_code,s->step,s->phase,s->configs,s->release_attempted,s->init_done,s->hfi_done,s->stopped,s->completed);
 hakios_tl("ace6-gmu-boot: init-result=%x init-us=%u hfi-status=%x hfi-us=%u info=%x ao=%x\n",s->init_result,s->init_us,s->hfi_status,s->hfi_us,s->info,s->ao);
 if(s->protocol_enabled){const Ace6HfiReport *h=hakios_ace6_gpu_hfi_report();
  hakios_tl("ace6-gmu-hfi: phase=%u rc=%x sent=%u acks=%u timeouts=%u io-failed=%u locks=%u done=%u\n",h->phase,h->rc,h->sent,h->acks,h->timeouts,h->io_failed,h->locks,s->protocol_done);
  hakios_tl("ace6-gmu-hfi: step=%u reason=%u hdr=%x value=%x expected=%x\n",h->step,h->reason,h->hdr,h->value,h->expected);
  hakios_tl("ace6-gmu-hfi: raw-acks=%u stale-acks=%u matched=%u\n",h->raw_acks,h->stale_acks,h->acks);
  if(h->vote_enabled){hakios_tl("ace6-hfi-vote: enabled=%u level=%u bus=%u khz=%u\n",h->vote_enabled,h->vote_level,h->vote_bus,h->vote_khz);
   hakios_tl("ace6-hfi-vote: votes=%u header=%x gx-vote=%x dep-vote=%x\n",h->votes,h->vote_header,h->gx_vote,h->dep_vote);}
  for(unsigned n=0;n<10;++n)hakios_tl("ace6-gmu-hfi: message=%u status=%x\n",n,h->status[n]);}
 hakios_tl("ace6-gmu-boot: reset=%x gx=%x halt-ack=%x rsc-before=%x rsc-after=%x tcs-idle=%x seq-busy=%x\n",s->reset,s->gx,s->halt_ack,s->rsc_before,s->rsc_after,s->tcs_idle,s->seq_busy);
 hakios_tl("ace6-gmu-boot: reads=%u writes=%u polls=%u denied=%u quarantine=%u last=%x got=%x expected=%x\n",s->reads,s->writes,s->polls,s->denied+a6gb_bad,s->quarantines,s->last_offset,s->last_value,s->expected);
 hakios_tl("ace6-gmu-boot: maps=%u releases=%u active=%u errors=%u memory=%u armed=%u quiesced=%u changed=%x padding=%u\n",maps,releases,active,errors,hakios_ace6_gpu_smmu_memory_active(),m->armed,m->quiesced,m->changed,m->padding_checked);
 for(unsigned n=0;n<7;++n)hakios_tl("ace6-gmu-boot: region=%u before-crc=%x after-crc=%x\n",n,m->before[n],m->after[n]);
 if(s->cycle_enabled){
  hakios_tl("ace6-rscc-cycle: enabled=%u phase=%u completed=%u denied=%u\n",s->cycle_enabled,s->cycle_phase,s->cycle_completed,s->cycle_denied);
  hakios_tl("ace6-rscc-cycle: first-seq=%x wake-ack=%x awake-seq=%x wake-status=%x\n",s->cycle_first_seq,s->cycle_wake_ack,s->cycle_awake_seq,s->cycle_wake_status);
  hakios_tl("ace6-rscc-cycle: resleep=%x final-seq=%x final-status=%x reset=%x\n",s->cycle_resleep_status,s->cycle_final_seq,s->cycle_final_status,s->cycle_reset);
  hakios_tl("ace6-rscc-cycle: wake-before=%x sleep-before=%x wake-us=%u resleep-us=%u\n",s->cycle_request_before,s->cycle_sleep_before,s->cycle_wake_us,s->cycle_resleep_us);
 }
 const int pass=s->init_done&&s->hfi_done&&(!s->protocol_enabled||s->protocol_done)&&(!s->cycle_enabled||s->cycle_completed)&&!s->code&&!s->stop_code&&s->stopped&&s->completed&&s->configs==22&&!s->quarantines&&!s->denied&&!a6gb_bad&&maps==5&&releases==5&&!active&&!errors&&m->armed&&m->quiesced&&m->padding_checked==8192&&!hakios_ace6_gpu_smmu_memory_active()&&Ace6GmuBootCanReturn(s);
 if(Ace6FixedWriteProfile())hakios_tl("ACE6 GMU BOOT ACTIVE %s; bounded stop after fixed GPU write.\n",pass?"PASS":"BLOCKED");
 else if(Ace6FixedNopProfile())hakios_tl("ACE6 GMU BOOT ACTIVE %s; bounded stop after fixed NOP.\n",pass?"PASS":"BLOCKED");
 else hakios_tl("ACE6 GMU BOOT %s; firmware handshake and bounded stop; no GPU submission.\n",pass?"PASS":"BLOCKED");
}

/* SPDX-License-Identifier: MIT */
static Ace6IoWindow a6st_master_windows[2];
static unsigned a6st_master_reads;
static uint32_t a6st_reset,a6st_gx;
static int a6st_master_open(void)
{return Ace6IoWindowOpen(&a6st_master_windows[0],&a6gc_map_ops,0x3d7e000,4,PAGE_SIZE)&&Ace6IoWindowOpen(&a6st_master_windows[1],&a6gc_map_ops,0x3d68000,0x1000,PAGE_SIZE);}
static int a6st_master_idle(void *p)
{
 (void)p;if(!a6gc_thread(NULL)||ace6_tree_lease.phase!=1||!a6st_master_windows[0].active||!a6st_master_windows[1].active)return 0;
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("ldr %w0, [%1]" : "=&r"(a6st_reset) : "r"(a6st_master_windows[0].address) : "memory");
 __asm__ volatile("ldr %w0, [%1]" : "=&r"(a6st_gx) : "r"(a6st_master_windows[1].address+0x24) : "memory");
 __asm__ volatile("dsb sy":::"memory");a6st_master_reads+=2;
 return a6st_reset!=UINT32_MAX&&(a6st_reset&1)&&a6st_gx!=UINT32_MAX&&!(a6st_gx&0x80000000u);
}
static const Ace6StreamMasterOps a6st_master_ops={NULL,a6st_master_idle};
#ifdef HAKIOS_ACE6_GPU_NATIVE_VM
static int a6nv_body(void *);
#endif
static int a6st_context_cycle(void *p,const Ace6SmmuContextOps *o,Ace6SmmuContextLease *c,const Ace6SmmuReadReport *r)
{
 (void)p;uint32_t mode=0;PE_parse_boot_argn("ace6_gpu_clock",&mode,sizeof mode);
#ifdef HAKIOS_ACE6_GPU_NATIVE_VM
 if(hakios_ace6_gpu_native_vm_enabled()){
  int native_rc=Ace6StreamRunWithBody(o,&a6st_master_ops,&ace6_stream_lease,c,r,a6nv_body,c);
  return native_rc?Ace6ContextIo:0;
 }
#endif
 int rc=Ace6StreamRunWithBody(o,&a6st_master_ops,&ace6_stream_lease,c,r,(mode==8||mode==9||mode==10||mode==11||mode==12||mode==13||mode==14||mode==15||mode==16||mode==17||mode==18||mode==19||mode==20||mode==21||mode==22||mode==23)?a6gb_body:NULL,c);
 if(rc&&!Ace6StreamCanReturn(&ace6_stream_lease))return Ace6ContextIo;
 if(!rc&&mode==7&&!ace6_gpu_gmu_stage_work(c))return Ace6ContextIo;return 0;
}
static const Ace6ContextStage a6st_stage={NULL,a6st_context_cycle};
static int a6st_master_close(void)
{
 if(!Ace6ContextCanReturn(&ace6_context_lease)||!Ace6StreamCanReturn(&ace6_stream_lease)||!Ace6GmuStageCanReturn(&ace6_gmu_stage)||!Ace6GmuBootCanReturn(&ace6_gmu_boot)||hakios_ace6_gpu_smmu_memory_active())return 0;
 for(unsigned n=2;n>0;--n){Ace6IoWindow *w=&a6st_master_windows[n-1];if(w->active)(void)Ace6IoWindowClose(w,&a6gc_map_ops,w->address,w->logical_bytes);}
 return !a6st_master_windows[0].active&&!a6st_master_windows[1].active;
}
static void a6st_report(void)
{
 const Ace6SmmuStreamLease *s=&ace6_stream_lease;
 for(unsigned n=0;n<3;++n){const Ace6SmmuStream *x=&s->stream[n];
  hakios_tl("ace6-gpu-stream: slot=%u sid=%u bank=%u BEFORE=%x:%x CLAIM=%x:%x LIVE=%x:%x FAULT=%x DETACH=%x:%x\n",x->slot,x->sid,x->bank,x->before_smr,x->before_s2cr,x->claimed_smr,x->claimed_s2cr,x->live_smr,x->live_s2cr,x->fault_s2cr,x->detached_smr,x->detached_s2cr);
 }
 unsigned maps=0,releases=0,active=0,errors=0;
 for(unsigned n=0;n<2;++n){maps+=a6st_master_windows[n].maps;releases+=a6st_master_windows[n].releases;active+=a6st_master_windows[n].active;errors+=a6st_master_windows[n].errors;}
 hakios_tl("ace6-gpu-stream: proof reset=%x gx-gdscr=%x checks=%u reads=%u maps=%u releases=%u active=%u errors=%u\n",a6st_reset,a6st_gx,s->master_checks,a6st_master_reads,maps,releases,active,errors);
 hakios_tl("ace6-gpu-stream: rc=%u step=%u phase=%u groups=%u selected=%x touched=%x claimed=%x routed=%x faulted=%x detached=%x writes=%u reads=%u denied=%u quarantines=%u\n",s->code,s->step,s->phase,s->groups,s->selected,s->touched,s->claimed,s->routed,s->faulted,s->detached,s->writes,s->reads,s->denied,s->quarantines);
 hakios_tl("ace6-gpu-stream: tail last=%x got=%x expected=%x retained-fault=1\n",s->last_offset,s->last_value,s->expected);
 const int pass=!s->code&&s->step==60&&s->detached==7&&s->routed==7&&s->faulted==7&&s->writes==15&&!s->quarantines&&!s->denied&&maps==2&&releases==2&&!active&&!errors&&Ace6StreamCanReturn(s);
 if(Ace6FixedWriteProfile())hakios_tl("ACE6 GPU SMMU STREAM ACTIVE %s; three routes detached after fixed GPU write.\n",pass?"PASS":"BLOCKED");
 else if(Ace6FixedNopProfile())hakios_tl("ACE6 GPU SMMU STREAM ACTIVE %s; three routes detached after fixed NOP.\n",pass?"PASS":"BLOCKED");
 else hakios_tl("ACE6 GPU SMMU STREAM %s; three routes cycled and detached; no GPU submission.\n",pass?"PASS":"BLOCKED");
}

/* SPDX-License-Identifier: MIT */
static Ace6IoWindow a6ct_window;
static Ace6SmmuReadReport a6ct_survey;
static unsigned a6ct_bad,a6ct_reads,a6ct_w32,a6ct_w64;
static int a6ct_read(void *p,uint32_t off,uint32_t *v)
{
 (void)p;int allowed=Ace6SmmuReadAllowed(&a6ct_survey,off);
 if(a6ct_survey.layout)for(unsigned bank=0;bank<3;bank+=2)
  if(off==(a6ct_survey.global_pages+bank)*4096+0x7f4)allowed=1;
 if(!v||!a6ct_window.active||off>=0x40000||!allowed){a6ct_bad++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("ldr %w0, [%1]" : "=&r"(*v) : "r"(a6ct_window.address+off) : "memory");
 __asm__ volatile("dsb sy":::"memory");a6ct_reads++;return 0;
}
static int a6ct_write32(void *p,uint32_t off,uint32_t v)
{
 (void)p;if(!a6ct_window.active||!a6gc_thread(NULL)||(!Ace6ContextWriteAllowed(&ace6_context_lease,off,4,v)&&!Ace6StreamWriteAllowed(&ace6_stream_lease,off,v))){a6ct_bad++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("str %w0, [%1]" : "+r"(v) : "r"(a6ct_window.address+off) : "memory");
 __asm__ volatile("dsb sy":::"memory");a6ct_w32++;return 0;
}
static uint32_t a6ce_context_base(void){return a6ct_survey.global_pages<<12;}
static int a6ce_context_read(void *p,uint32_t off,uint32_t *v)
{
 if(!a6gc_thread(NULL)||ace6_cp_init.phase!=1||ace6_cp_init.step!=20||!ace6_cp_init.exec_required||
  ace6_context_lease.enabled!=3||ace6_stream_lease.routed!=7)return -1;
 return a6ct_read(p,off,v);
}
static int a6ct_write64(void *p,uint32_t off,uint64_t v)
{
 (void)p;if(!a6ct_window.active||!a6gc_thread(NULL)||!Ace6ContextWriteAllowed(&ace6_context_lease,off,8,v)){a6ct_bad++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("str %0, [%1]" : "+r"(v) : "r"(a6ct_window.address+off) : "memory");
 __asm__ volatile("dsb sy":::"memory");a6ct_w64++;return 0;
}
static int a6ct_prepare(void *p,unsigned n,unsigned bits,Ace6SmmuBacking *b){(void)p;return hakios_ace6_gpu_smmu_memory_prepare(n,bits,b);}
static int a6ct_publish(void *p,unsigned n){(void)p;return hakios_ace6_gpu_smmu_memory_publish(n);}
static int a6ct_release(void *p,unsigned n){(void)p;
#ifdef HAKIOS_ACE6_GPU_NATIVE_VM
 if(!n&&hakios_ace6_gpu_native_vm_enabled()&&hakios_ace6_gpu_native_vm_retire())return -1;
#endif
 return hakios_ace6_gpu_smmu_memory_release(n);}
static int a6ct_describe(void *p,unsigned n,const Ace6SmmuBacking *b,ArmSmmu4KRange *ranges,unsigned capacity,unsigned *count)
{
 (void)p;const Ace6GmuImage *g=n?hakios_ace6_gpu_gmu_memory_profile():NULL;
 if(!count||!ranges||!capacity)return -1;
 if(!n&&hakios_ace6_gpu_cp_memory_enabled()){
  if(capacity<6)return -1;*count=6;for(unsigned k=0;k<6;++k){const Ace6CpRange *r=&Ace6CpRanges[k];ranges[k]=(ArmSmmu4KRange){r->iova,b->data_physical+r->offset,r->bytes,r->permissions,0,2};}
  if(hakios_ace6_gpu_coherence_enabled()){
   uint64_t pa=0;if(capacity<7||hakios_ace6_gpu_coherence_v9_range(&pa))return -1;
   ranges[6]=(ArmSmmu4KRange){0x404000,pa,4096,9,1,3};*count=7;
  }return 0;
 }
 if(g){if(g->regions>capacity)return -1;*count=g->regions;for(unsigned k=0;k<g->regions;++k){const Ace6GmuRegion *r=&g->region[k];ranges[k]=(ArmSmmu4KRange){r->iova,b->data_physical+r->offset,r->bytes,r->permissions,0,2};}}
 else {*count=1;ranges[0]=(ArmSmmu4KRange){n?0x4000:0x1000000,b->data_physical,b->data_bytes,11,0,2};}return 0;
}
static int a6coh_platform_ready(void *p){
 (void)p;const Ace6CoherenceReport *r=hakios_ace6_gpu_coherence_report();
 const Ace6CpInitLease *c=&ace6_cp_init;const Ace6SmmuContextBank *b=&ace6_context_lease.bank[0];
 if(!a6gc_thread(NULL)||!r->enabled||r->cpu_checked!=16||a6ct_survey.global_pages!=32||
  ace6_context_lease.phase!=1||ace6_context_lease.enabled!=3||ace6_stream_lease.routed!=7||
  b->bank||b->asid!=1||b->base!=0x20000||b->backing.table_bytes!=32768||
  b->backing.table_physical!=r->table_pa||!ace6_gx_lease.held_oob||!hakios_ace6_gpu_zap_resident())return 0;
 if(r->operation==1){if(c->phase!=1||c->step!=30||!c->post.done||!c->memwrite.completed)return 0;}
 else if(r->operation==2){if(c->phase!=3||c->step!=50||!c->stop_done||!(c->gx_ack&1)||!(c->client_ack&1)||!(c->arb_ack&2))return 0;}
 else return 0;
 uint32_t ctl=0,lo=0,hi=0;
 if(a6ct_read(NULL,0x20000,&ctl)||a6ct_read(NULL,0x20020,&lo)||a6ct_read(NULL,0x20024,&hi)||
  ctl!=b->want.sctlr||((uint64_t)hi<<32|lo)!=b->want.ttbr0)return 0;
 for(unsigned slot=0;slot<4;slot+=3){uint32_t smr=0,s2cr=0;
  if(a6ct_read(NULL,0x800+4*slot,&smr)||a6ct_read(NULL,0xc00+4*slot,&s2cr)||
   smr!=(slot?0x80000001u:0x80000000u)||(s2cr&0x030303ff)!=0x300)return 0;
 }return 1;
}
static int a6coh_platform_read(void *p,uint32_t off,uint32_t *v){
 return off!=0x207f4||!a6coh_platform_ready(p)?-1:a6ct_read(p,off,v);
}
static int a6coh_platform_write(void *p,uint32_t off,uint32_t value){
 if(value!=1||(off!=0x20610&&off!=0x207f0)||!a6coh_platform_ready(p))return -1;
 return a6ct_write32(p,off,value);
}
const Ace6CoherencePlatform *hakios_ace6_gpu_coherence_platform(void){
 static const Ace6CoherencePlatform ops={NULL,a6coh_platform_ready,a6coh_platform_read,a6coh_platform_write,a6sec_now,a6gc_delay_us};return &ops;
}
static int a6ct_owns_range(void *p,unsigned n,const ArmSmmu4KRange *r){
 (void)p;uint64_t pa=0;
 return !n&&r&&hakios_ace6_gpu_coherence_enabled()&&!hakios_ace6_gpu_coherence_v9_range(&pa)&&
  r->iova==0x404000&&r->physical==pa&&r->bytes==4096&&r->permissions==9&&r->writeback==1&&r->shareability==3;
}
/* Native VA geometry inlined. */
/* Client profile ABI inlined. */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_FIXED_NOP_RUNTIME_H
#include "FixedNopRuntime.h"
#endif
#ifdef HAKIOS_ACE6_GPU_NATIVE_VM
#ifndef ACE6_NATIVE_VM_HOST
#include <kern/thread.h>
static uintptr_t a6nv_current_thread(void){return (uintptr_t)current_thread();}
#endif
static size_t a6nv_table_bytes(void){return hakios_ace6_gpu_client_wide_profile()?Ace6WideTableBytes:49152;}
static uintptr_t a6nv_owner_thread;static unsigned a6nv_body_active,a6nv_denied;
static const Ace6SmmuContextOps a6ct_ops;
static int a6nv_thread(void *p){(void)p;return a6nv_owner_thread&&a6nv_current_thread()==a6nv_owner_thread&&a6gc_thread(NULL);}
static int a6nv_owner(void *p,uint64_t pa,size_t bytes){
 (void)p;const Ace6SmmuContextBank *b=&ace6_context_lease.bank[0];
 return a6nv_thread(NULL)&&a6ct_window.active&&a6ct_survey.layout&&a6ct_survey.global_pages==32&&
  ace6_context_lease.phase==1&&(ace6_context_lease.prepared&1)&&b->bank==0&&b->asid==1&&b->base==0x20000&&
  bytes==a6nv_table_bytes()&&b->backing.table_bytes==bytes&&b->backing.table_physical==pa;
}
static int a6nv_inactive(void *p,uint64_t pa,size_t bytes){
 if(!a6nv_owner(p,pa,bytes)||ace6_context_lease.step!=3||ace6_context_lease.mutated||ace6_context_lease.enabled||
  ace6_stream_lease.selected||!a6st_master_idle(NULL)||Ace6ContextRoutesFree(&a6ct_ops,&ace6_context_lease,&a6ct_survey))return 0;
 /* Freshly allocated pool must not be referenced by any live bank. */
 for(unsigned bank=0;bank<a6ct_survey.banks;++bank){uint32_t ctl=0,lo=0,hi=0;const uint32_t base=(32+bank)*4096;
  if(a6ct_read(NULL,base,&ctl))return 0;if(!(ctl&1))continue;
  for(unsigned off=0x20;off<=0x28;off+=8){
   if(a6ct_read(NULL,base+off,&lo)||a6ct_read(NULL,base+off+4,&hi))return 0;
   const uint64_t root=((uint64_t)hi<<32|lo)&UINT64_C(0x0000fffffffff000);
   if(root>=pa&&root-pa<bytes)return 0;
  }
 }return 1;
}
static int a6nv_stopped(void *p){(void)p;return a6nv_thread(NULL)&&a6st_master_idle(NULL);}
static int a6nv_retired(void *p,uint64_t pa){
 return a6nv_owner(p,pa,a6nv_table_bytes())&&ace6_context_lease.step==24&&!ace6_context_lease.enabled&&
  ace6_context_lease.bank[0].cleared&&ace6_context_lease.bank[1].cleared&&ace6_context_lease.syncs==4&&
  Ace6StreamCanReturn(&ace6_stream_lease)&&ace6_stream_lease.detached==7&&a6nv_stopped(NULL);
}
static int a6nv_live_access(void){
 const Ace6SmmuContextBank *b=&ace6_context_lease.bank[0];
 return hakios_ace6_gpu_native_vm_enabled()&&a6nv_body_active&&a6nv_owner(NULL,b->backing.table_physical,a6nv_table_bytes())&&
  b->native_live&&ace6_context_lease.step==19&&ace6_context_lease.enabled==3&&
  ace6_stream_lease.phase==1&&ace6_stream_lease.step==30&&ace6_stream_lease.routed==7;
}
static int a6nv_read(void *p,uint32_t off,uint32_t *v){(void)p;if(!a6nv_thread(NULL))return -1;return a6ct_read(NULL,off,v);}
static int a6nv_write32(void *p,uint32_t off,uint32_t value){
 (void)p;if(!a6nv_live_access()){a6nv_denied++;return -1;}
 int allowed=(off==0x20610&&value==1)||(off==0x207f0&&value==1);
 if((off==0xc00||off==0xc0c)&&value==0x20300){const unsigned n=off==0xc00?0:1;
  const Ace6SmmuStream *x=&ace6_stream_lease.stream[n];uint32_t smr=0;
  allowed=x->slot==(n?3u:0u)&&x->sid==n&&x->bank==0&&!a6ct_read(NULL,0x800+4*x->slot,&smr)&&smr==(0x80000000u|n);
 }
 if(!allowed){a6nv_denied++;return -1;}
#ifdef ACE6_NATIVE_VM_HOST
 return a6nv_host_store32(off,value);
#else
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("str %w0, [%1]" : "+r"(value) : "r"(a6ct_window.address+off) : "memory");
 __asm__ volatile("dsb sy":::"memory");a6ct_w32++;return 0;
#endif
}
static int a6nv_write64(void *p,uint32_t off,uint64_t value){
 (void)p;if(!a6nv_live_access()||off!=0x20620||(value>>48)!=1||
  (value&UINT64_C(0x0000ffff00000000))||(value&UINT64_C(0xffffffff))>=(hakios_ace6_gpu_client_wide_profile()?Ace6WideVmAperture/4096:4096)){a6nv_denied++;return -1;}
#ifdef ACE6_NATIVE_VM_HOST
 return a6nv_host_store64(off,value);
#else
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("str %0, [%1]" : "+r"(value) : "r"(a6ct_window.address+off) : "memory");
 __asm__ volatile("dsb sy":::"memory");a6ct_w64++;return 0;
#endif
}
static int a6nv_barrier(void *p){(void)p;if(!a6nv_live_access())return -1;
#ifdef ACE6_NATIVE_VM_HOST
 return a6nv_host_barrier();
#else
 __asm__ volatile("dsb sy":::"memory");return 0;
#endif
}
static const Ace6NativeVmPlatform a6nv_platform={NULL,a6nv_thread,a6nv_owner,a6nv_inactive,a6nv_stopped,a6nv_retired,a6nv_read,a6nv_write32,a6nv_write64,a6nv_barrier};
static int a6nv_begin(void){if(a6nv_owner_thread)return -1;a6nv_owner_thread=a6nv_current_thread();return hakios_ace6_gpu_native_vm_enable();}
static int a6nv_topology(void *p,unsigned n,Ace6SmmuContextBank *b,const Ace6SmmuReadReport *r){
 (void)p;if(n||!hakios_ace6_gpu_native_vm_enabled())return 0;
 if(hakios_ace6_gpu_native_vm_prepare(&a6nv_platform,r->idr0,r->idr1,r->idr2,&b->backing,&b->config,&b->tables))return -1;
 return 1;
}
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
static int a6nv_fixed_roots(void *p){return a6nv_retired(p,ace6_context_lease.bank[0].backing.table_physical);}
static int a6nv_fixed_resident(void *p){
 (void)p;return a6nv_thread(NULL)&&ace6_context_lease.enabled==3&&ace6_stream_lease.routed==7&&
  ace6_gx_lease.held_oob&&hakios_ace6_gpu_zap_resident()&&ace6_cp_init.phase==1&&
  ace6_cp_init.secure_done&&ace6_cp_init.post.done&&ace6_cp_init.memwrite.completed&&!ace6_cp_init.stop_done;
}
static int a6nv_fixed_cp_stopped(void *p){
 (void)p;return a6nv_thread(NULL)&&ace6_cp_init.stop_done&&
  (ace6_cp_init.gx_ack&1)&&(ace6_cp_init.client_ack&1)&&(ace6_cp_init.arb_ack&2);
}
#endif
static int a6nv_body(void *p){
 (void)p;
 if(!a6nv_stopped(NULL)||a6nv_body_active)return -1;a6nv_body_active=1;
 int rc;
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
 if(Ace6FixedNopProfile()){
  static const Ace6FixedNopRuntimeOps ops={NULL,a6nv_thread,a6nv_stopped,a6nv_fixed_roots,a6nv_fixed_resident,a6nv_fixed_cp_stopped};
  rc=hakios_ace6_gpu_native_vm_attach();
  if(!rc)rc=hakios_ace6_gpu_fixed_prepare(&ops);
  if(!rc)rc=a6gb_body(p);
  if(!rc)rc=hakios_ace6_gpu_fixed_retire();
  if(!rc)rc=hakios_ace6_gpu_native_vm_detach_stopped();
 }else {
#endif
  rc=hakios_ace6_gpu_native_vm_run();
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
 }
#endif
 a6nv_body_active=0;return rc;
}
static void a6nv_report(void){
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
 extern int hakios_ace6_gpu_client_profile(void);const int client_profile=hakios_ace6_gpu_client_profile();
 extern int hakios_ace6_gpu_client_enum_profile(void);const int enum_profile=hakios_ace6_gpu_client_enum_profile();
 extern int hakios_ace6_gpu_client_device_profile(void);const int device_profile=hakios_ace6_gpu_client_device_profile();
#else
 const int client_profile=0,enum_profile=0,device_profile=0;
#endif
 const Ace6NativeVmDeviceReport *r=hakios_ace6_gpu_native_vm_report();const Ace6CpMemoryReport *c=hakios_ace6_gpu_cp_memory_report();
 const int fixed=Ace6FixedNopProfile(),fill=Ace6TurnipFillProfile();
 hakios_tl("ace6-native-vm: phase=%u code=%u prepared=%u attached=%u detached=%u retired=%u holds=%u\n",r->phase,r->code,r->prepared,r->attached,r->detached,r->retired,r->holds);
 hakios_tl("ace6-native-vm: kernel=%u leaves=%u tables=%u clients=%u bytes=%u cpu-bytes=%u\n",r->kernel_objects,r->kernel_leaves,r->table_pages,r->clients,r->client_bytes,r->cpu_bytes);
 hakios_tl("ace6-native-vm: table-pa=%llx data-pa=%llx live-checks=%u reads=%u w32=%u w64=%u\n",(unsigned long long)r->table_pa,(unsigned long long)r->data_pa,r->live_checks,r->reads,r->writes32,r->writes64);
 hakios_tl("ace6-native-vm: denied=%u fault-calls=%u faulted=%u cp-released=%u immutable=%u active=%u\n",r->denied+a6nv_denied,r->fault_calls,r->faulted,c->released,c->immutable_checked,c->active);
 if(hakios_ace6_gpu_client_wide_profile())hakios_tl("ace6-wide-vm: aperture=%x client-start=%x client-bytes=%x table-bytes=%x table-pages=%u span-capacity=%u\n",Ace6WideVmAperture,Ace6WideClientStart,Ace6WideClientBytes,Ace6WideTableBytes,Ace6WideTablePages,Ace6WideSpanCapacity);
 const int pass=r->phase==4&&!r->code&&r->retired&&!r->holds&&r->kernel_objects==6&&r->kernel_leaves==46&&r->table_pages==(hakios_ace6_gpu_client_wide_profile()?Ace6WideTablePages:10)&&
  r->clients==3&&r->client_bytes==90112&&r->cpu_bytes==114688&&
  ((device_profile||fill)?(r->writes32>27&&r->writes64>68):(r->writes32==(fixed?33u:(client_profile&&!enum_profile)?57u:27u)&&r->writes64==(fixed?(Ace6FixedCrossProfile()?74u:70u):(client_profile&&!enum_profile)?112u:68u)))&&
  !r->denied&&!a6nv_denied&&!r->fault_calls&&c->released&&c->immutable_checked==(fixed?229360u:0x38000u)&&!c->active&&hakios_ace6_gpu_native_vm_can_return();
 if(fixed){if(Ace6AutomaticProfile())hakios_tl("ACE6 NATIVE VM AUTOMATIC %s; runtime jobs and snapshots retired.\n",pass?"PASS":"BLOCKED");else if(Ace6TurnipRenderProfile())hakios_tl("ACE6 NATIVE VM RENDER %s; task buffers and private graphics snapshot retired.\n",pass?"PASS":"BLOCKED");else if(Ace6TurnipCopyProfile())hakios_tl("ACE6 NATIVE VM COPY %s; task buffers and private streams retired.\n",pass?"PASS":"BLOCKED");else if(fill)hakios_tl("ACE6 NATIVE VM FILL %s; task buffers and private streams retired.\n",pass?"PASS":"BLOCKED");else if(Ace6FixedWriteProfile())hakios_tl("ACE6 NATIVE VM WRITE %s; task write mappings retired.\n",pass?"PASS":"BLOCKED");else hakios_tl("ACE6 NATIVE VM ACTIVE %s; fixed NOP mappings retired.\n",pass?"PASS":"BLOCKED");
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
  hakios_ace6_gpu_fixed_report();
#endif
 }else if(device_profile)hakios_tl("ACE6 NATIVE VM DEVICE %s; Turnip BO mappings retired; no GPU commands.\n",pass?"PASS":"BLOCKED");
 else if(enum_profile)hakios_tl("ACE6 NATIVE VM ENUM %s; metadata path retired; no GPU commands.\n",pass?"PASS":"BLOCKED");
 else hakios_tl("ACE6 NATIVE VM %s; live CB0 mappings retired; no GPU execution.\n",pass?"PASS":"BLOCKED");
}
#else
static int a6nv_topology(void *p,unsigned n,Ace6SmmuContextBank *b,const Ace6SmmuReadReport *r){(void)p;(void)n;(void)b;(void)r;return 0;}
#endif

static const Ace6SmmuContextOps a6ct_ops={NULL,0x40000,a6gc_thread,a6ct_read,a6ct_write32,a6ct_write64,a6sec_now,a6gc_delay_us,a6ct_prepare,a6ct_publish,a6ct_release,a6ct_describe,a6ct_owns_range,a6nv_topology};
static int ace6_gpu_context_work(void)
{
 int rc=Ace6ContextPrerequisite;uint32_t mode=0;PE_parse_boot_argn("ace6_gpu_clock",&mode,sizeof mode);
 int image_ready=(mode<7||mode>23)||!hakios_ace6_gpu_gmu_memory_enable();
 uint32_t native_vm=0;PE_parse_boot_argn("ace6_gpu_native_vm",&native_vm,sizeof native_vm);
 if(native_vm){
#ifdef HAKIOS_ACE6_GPU_NATIVE_VM
  if(native_vm!=1||!(mode==6||(mode==23&&Ace6FixedNopProfile()))||a6nv_begin()||hakios_ace6_gpu_cp_memory_enable())image_ready=0;
#else
  image_ready=0;
#endif
 }
 uint32_t coherence=0;PE_parse_boot_argn("ace6_gpu_coherence",&coherence,sizeof coherence);
 const int coherence_opt=Ace6CoherenceDiagnosticOptIn(mode,coherence);
 if(coherence_opt<0)image_ready=0;
 if(native_vm&&coherence)image_ready=0;
 if(coherence_opt==1&&image_ready){
  image_ready=!hakios_ace6_gpu_coherence_enable();
  if(image_ready)a6ci_coherence_requested=1;
 }
 if((mode==9||mode==10||mode==11||mode==12||mode==13||mode==14||mode==15||mode==16||mode==17||mode==18||mode==19||mode==20||mode==21||mode==22||mode==23)&&image_ready)image_ready=!hakios_ace6_gpu_hfi_tables_prepare()&&!hakios_ace6_gpu_hfi_memory_enable();
 if((mode==11||mode==12||mode==13||mode==14||mode==15||mode==16||mode==17||mode==18||mode==19||mode==20||mode==21||mode==22||mode==23)&&image_ready)image_ready=!hakios_ace6_gpu_hfi_initial_vote_enable();
 if((mode==17||mode==18||mode==19||mode==20||mode==21||mode==22||mode==23)&&image_ready&&!hakios_ace6_gpu_cp_memory_enabled())image_ready=!hakios_ace6_gpu_cp_memory_enable();
 if(mode>=6&&mode<=23)(void)a6st_master_open();
 if(image_ready&&a6sec_pass&&(int32_t)a6sec_init.x0==0&&Ace6IoWindowOpen(&a6ct_window,&a6gc_map_ops,0x3da0000,0x40000,PAGE_SIZE)){
  rc=Ace6ContextRunStages(&a6ct_ops,&ace6_context_lease,&a6ct_survey,ace6_tree_lease.phase==1,(mode>=6&&mode<=23)?&a6st_stage:NULL);
  if(Ace6ContextCanReturn(&ace6_context_lease)&&Ace6StreamCanReturn(&ace6_stream_lease)&&!hakios_ace6_gpu_smmu_memory_active())
   (void)Ace6IoWindowClose(&a6ct_window,&a6gc_map_ops,a6ct_window.address,0x40000);
 }
 if(a6ci_memwrite_requested&&a6mw_retire(!rc&&Ace6ContextCanReturn(&ace6_context_lease)&&
  Ace6StreamCanReturn(&ace6_stream_lease)))rc=Ace6ContextIo;
 a6coh_report_log();
 const int boot_safe=(mode!=8&&mode!=9&&mode!=10&&mode!=11&&mode!=12&&mode!=13&&mode!=14&&mode!=15&&mode!=16&&mode!=17&&mode!=18&&mode!=19&&mode!=20&&mode!=21&&mode!=22&&mode!=23)||a6gb_finish();
 const int masters_safe=boot_safe&&((mode<6||mode>23)||a6st_master_close());
 if(mode>=6&&mode<=23)a6st_report();
 if(mode>=7&&mode<=23)a6gm_report();
#ifdef HAKIOS_ACE6_GPU_NATIVE_VM
 if(hakios_ace6_gpu_native_vm_enabled())a6nv_report();
#endif
 if(mode==8||mode==9||mode==10||mode==11||mode==12||mode==13||mode==14||mode==15||mode==16||mode==17||mode==18||mode==19||mode==20||mode==21||mode==22||mode==23)a6gb_report();
 if(mode==17||mode==18||mode==19||mode==20||mode==21||mode==22||mode==23){const Ace6CpMemoryReport *c=hakios_ace6_gpu_cp_memory_report();
  hakios_tl("ace6-cpmem: phase=%u enabled=%u prepared=%u published=%u checked=%u released=%u code=%u active=%u\n",c->phase,c->enabled,c->prepared,c->published,c->checked,c->released,c->code,c->active);
  hakios_tl("ace6-cpmem: bytes=%u tables=%u sqe=%u aqe=%u table-pa=%x:%x data-pa=%x:%x\n",c->bytes,c->table_bytes,c->sqe_bytes,c->aqe_bytes,c->table_hi,c->table_lo,c->data_hi,c->data_lo);
  if(mode==20||mode==21||mode==22||mode==23)hakios_tl("ace6-cpmem: execution-armed=%u stopped=%u immutable=%u mutable=%u\n",c->execution_armed,c->execution_stopped,c->immutable_checked,c->mutable_bytes);
  if(mode==21||mode==22||mode==23)hakios_tl("ace6-cpmem: secure-armed=%u secure-completed=%u\n",c->secure_armed,c->secure_completed);
  if(mode==22||mode==23){
   hakios_tl("ace6-cpmem: post-armed=%u committed=%u checked=%u hash=%x\n",c->post_armed,c->post_committed,c->post_checked,c->post_hash);
   hakios_tl("ace6-cpmem: post-retired=%u retire-hash=%x immutable=%u mutable=%u\n",c->post_retired,c->post_retire_hash,c->immutable_checked,c->mutable_bytes);
  }
  for(unsigned k=0;k<6;++k){const Ace6CpRange *r=&Ace6CpRanges[k];hakios_tl("ace6-cpmem: range=%u iova=%llx bytes=%x offset=%x perm=%x\n",k,(unsigned long long)r->iova,r->bytes,r->offset,r->permissions);}
 }
 const Ace6SmmuContextLease *s=&ace6_context_lease;
 for(unsigned n=0;n<2;++n){const Ace6SmmuContextBank *b=&s->bank[n];
  hakios_tl("ace6-gpu-context: bank=%u asid=%u iova=%llx tables=%llx data=%llx table-pages=%lu leaf-pages=%lu walked=%u cleared=%u\n",b->bank,b->asid,(unsigned long long)b->iova,(unsigned long long)b->backing.table_physical,(unsigned long long)b->backing.data_physical,(unsigned long)b->tables.table_pages,(unsigned long)b->tables.leaf_pages,b->walked,b->cleared);
  hakios_tl("ace6-gpu-context: bank=%u SCTLR=%x TCR=%x TCR2=%x CBAR=%x CBA2R=%x TTBR0=%llx TTBR1=%llx MAIR=%x:%x ACTLR=%x FSR=%x mismatch=%x\n",b->bank,b->seen.sctlr,b->seen.tcr,b->seen.tcr2,b->seen.cbar,b->seen.cba2r,(unsigned long long)b->seen.ttbr0,(unsigned long long)b->seen.ttbr1,b->seen.mair1,b->seen.mair0,b->actlr,b->fsr,b->mismatch);
 }
 hakios_tl("ace6-gpu-context: rc=%d step=%u phase=%u groups=%u prepared=%x mutated=%x enabled=%x completed=%x released=%u syncs=%u polls=%u quarantine=%u last=%x got=%x expected=%x\n",rc,s->step,s->phase,a6ct_survey.groups,s->prepared,s->mutated,s->enabled,s->completed,s->released,s->syncs,s->polls,s->quarantines,s->last_offset,s->last_value,s->expected);
 hakios_tl("ace6-gpu-context: reads=%u writes32=%u writes64=%u denied=%u maps=%u releases=%u active=%u errors=%u memory=%u can-return=%u stream-writes=%u fault-clears=0\n",a6ct_reads,a6ct_w32,a6ct_w64,a6ct_bad,a6ct_window.maps,a6ct_window.releases,a6ct_window.active,a6ct_window.errors,hakios_ace6_gpu_smmu_memory_active(),Ace6ContextCanReturn(s),ace6_stream_lease.writes);
 const int safe=masters_safe&&Ace6ContextCanReturn(s)&&Ace6StreamCanReturn(&ace6_stream_lease)&&Ace6GmuStageCanReturn(&ace6_gmu_stage)&&!hakios_ace6_gpu_smmu_memory_active()&&!a6ct_window.active;
 const int pass=!rc&&s->completed==3&&s->released==2&&s->syncs==4&&!a6ct_bad&&!a6ct_window.errors&&safe;
 if(mode>=6&&mode<=23)hakios_tl("ACE6 GPU SMMU CONTEXT %s; two banks cycled; stream lifecycle reported separately.\n",pass?"PASS":"BLOCKED");
 else hakios_tl("ACE6 GPU SMMU CONTEXT %s; two banks cycled; no streams routed or GPU submission.\n",pass?"PASS":"BLOCKED");return safe;
}

/* SPDX-License-Identifier: MIT */
static unsigned a6tr_reads,a6tr_writes,a6tr_denied;
static int a6tr_read(void *p,unsigned block,uint32_t offset,uint32_t *out)
{
 (void)p;
 if(!out||!Ace6TreeReadAllowed(block,offset)||block>=2||!a6cx_windows[block].active||
    (block==0&&offset==0x52000&&__atomic_load_n(&sm8750_gcc_vote_owner,__ATOMIC_ACQUIRE)!=Ace6GccLeaseOwner)){a6tr_denied++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 *out=*(volatile const uint32_t *)(a6cx_windows[block].address+offset);
 __asm__ volatile("dsb sy":::"memory");a6tr_reads++;return 0;
}
static int a6tr_write(void *p,unsigned block,uint32_t offset,uint32_t value)
{
 uint32_t current;const int n=Ace6TreeIndex(block,offset);
 const uint32_t mask=n>=0?Ace6TreeFields[n].mask:(block==0&&offset==0x52000)?0x18000u:0;
 if(!mask||__atomic_load_n(&ace6_tree_lease.phase,__ATOMIC_ACQUIRE)!=3||a6tr_read(p,block,offset,&current)||current==UINT32_MAX){a6tr_denied++;return -1;}
 value=(current&~mask)|(value&mask);
 *(volatile uint32_t *)(a6cx_windows[block].address+offset)=value;
 __asm__ volatile("dsb sy":::"memory");a6tr_writes++;return 0;
}
static int a6tr_gpll_idle(void *p){(void)p;return Ace6GccCanReturn(&ace6_gcc_lease);}
static const Sm8750GpuPowerIo a6tr_base={NULL,a6tr_read,a6tr_write,a6gc_delay_us};
static const Ace6TreeOps a6tr_ops={NULL,(uintptr_t)&ace6_tree_lease,&a6tr_base,a6gc_thread,a6tr_gpll_idle,
 Sm8750GpuPowerOn,Sm8750GpuPowerOff};
static void ace6_gpu_tree_probe(void)
{
 uint32_t mode=0;PE_parse_boot_argn("ace6_gpu_clock",&mode,sizeof mode);
 if(!hakios_ace6_gpu_rpmh_background_begin()){hakios_tl("ACE6 GPU CLOCK TREE BLOCKED; admission closed.\n");return;}
 const int rails=hakios_ace6_gpu_host_rails_ready();uint32_t ahb=0;
 int cx_on=Ace6CxPrerequisite,on=Ace6TreePrerequisite,off=Ace6TreePrerequisite,cx_off=Ace6CxPrerequisite;
 if(rails&&Ace6IoWindowOpen(&a6cx_windows[0],&a6gc_map_ops,0x100000,0x1f4200,PAGE_SIZE)&&
    !a6cx_read(NULL,0,0x71004,&ahb)&&ahb!=UINT32_MAX&&(ahb&1u)&&
    Ace6IoWindowOpen(&a6cx_windows[1],&a6gc_map_ops,0x3d90000,0x9800,PAGE_SIZE)){
  cx_on=Ace6CxAcquire(&ace6_cx_lease,&a6cx_io,rails);
  if(!cx_on)on=Ace6TreeAcquire(&ace6_tree_lease,&a6tr_ops,ace6_cx_lease.power_on_seen);
  int security_safe=1;
  if(!on&&(mode>=4&&mode<=23))security_safe=ace6_gpu_security_work();
  if(!on&&security_safe&&(mode>=5&&mode<=23))security_safe=ace6_gpu_context_work();
  if(security_safe)off=Ace6TreeRelease(&ace6_tree_lease,&a6tr_ops);
  if(security_safe&&Ace6TreeCanReturn(&ace6_tree_lease)&&Ace6GccCanReturn(&ace6_gcc_lease))cx_off=Ace6CxRelease(&ace6_cx_lease,&a6cx_io);
 }
 if(hakios_ace6_gpu_clock_can_return())for(unsigned n=2;n>0;--n){Ace6IoWindow *w=&a6cx_windows[n-1];if(w->active)(void)Ace6IoWindowClose(w,&a6gc_map_ops,w->address,w->logical_bytes);}
 unsigned maps=0,releases=0,active=0,errors=0;
 for(unsigned n=0;n<2;++n){maps+=a6cx_windows[n].maps;releases+=a6cx_windows[n].releases;active+=a6cx_windows[n].active;errors+=a6cx_windows[n].errors;}
 if(!active)hakios_ace6_gpu_rpmh_background_end();
 const Ace6TreeLease *s=&ace6_tree_lease;
 const int pass=rails&&!cx_on&&!on&&!off&&!cx_off&&s->on_trace.step==Sm8750GpuStepDone&&s->off_trace.step==Sm8750GpuStepOffDone&&
  s->parked==3&&s->restored==22&&!s->quarantines&&!s->denied&&!a6tr_denied&&!a6cx_denied&&maps==2&&releases==2&&!active&&!errors&&
  hakios_ace6_gpu_clock_can_return()&&hakios_ace6_gpu_rpmh_can_return();
 hakios_tl("ace6-gpu-tree: rails=%u cx-on=%d on=%d off=%d cx-off=%d phase=%u\n",rails,cx_on,on,off,cx_off,__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE));
 hakios_tl("ace6-gpu-tree: ON step=%u block=%u offset=%x value=%x reads=%u writes=%u\n",s->on_trace.step,s->on_trace.block,s->on_trace.offset,s->on_trace.value,s->on_trace.reads,s->on_trace.writes);
 hakios_tl("ace6-gpu-tree: LIVE PLL_MODE=%x OPMODE=%x GMU_CFG=%x HUB_CFG=%x\n",s->on_pll_mode,s->on_pll_opmode,s->on_gmu_cfg,s->on_hub_cfg);
 hakios_tl("ace6-gpu-tree: OFF step=%u block=%u offset=%x value=%x warnings=%x parked=%x restored=%u\n",s->off_trace.step,s->off_trace.block,s->off_trace.offset,s->off_trace.value,s->off_trace.warnings,s->parked,s->restored);
 hakios_tl("ace6-gpu-tree: dirty=%x borrowed-branches=%x retained-critical=%x denied=%u quarantines=%u last=%d last-reg=%u/%x/%x\n",s->dirty,s->borrowed_branches,s->retained_critical,s->denied,s->quarantines,s->last,s->last_block,s->last_offset,s->last_value);
 hakios_tl("ace6-gpu-tree: CX before=%x on=%x after=%x owned=%x restored=%u phase=%u\n",ace6_cx_lease.before,ace6_cx_lease.on,ace6_cx_lease.after,ace6_cx_lease.last_owned,ace6_cx_lease.restored,__atomic_load_n(&ace6_cx_lease.phase,__ATOMIC_ACQUIRE));
 hakios_tl("ace6-gpu-tree: MMIO reads=%u writes=%u denied=%u maps=%u releases=%u active=%u errors=%u can-return=%u\n",a6tr_reads,a6tr_writes,a6tr_denied,maps,releases,active,errors,hakios_ace6_gpu_clock_can_return());
 if(Ace6FixedWriteProfile())hakios_tl("ACE6 GPU CLOCK TREE ACTIVE %s; roots parked after fixed GPU write.\n",pass?"PASS":"BLOCKED");
 else if(Ace6FixedNopProfile())hakios_tl("ACE6 GPU CLOCK TREE ACTIVE %s; roots parked after fixed NOP.\n",pass?"PASS":"BLOCKED");
 else hakios_tl("ACE6 GPU CLOCK TREE %s; roots parked before source release; no GMU firmware or GPU submission.\n",pass?"PASS":"BLOCKED");
 hakios_ace6_gpu_inputs_schedule_return();
}

/* SPDX-License-Identifier: MIT */
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
extern int hakios_ace6_gpu_fill_diagnostic(unsigned,uint32_t [4]);
#endif
#define A6DQ(x) __atomic_load_n(&(x),__ATOMIC_RELAXED)
static int a6_gpu_saved_diagnostics(unsigned page,char *out,unsigned bytes)
{
 uint32_t v[4]={0};const Ace6HfiReport *h=hakios_ace6_gpu_hfi_report();
 const Ace6ZapMapReport *z=hakios_ace6_gpu_zap_mapping_report();
 const Ace6ExactZapReport *e=hakios_ace6_zap_window_report();
 const Ace6ZapSessionReport *a=hakios_ace6_gpu_zap_report();
 const Ace6CpMemoryReport *c=hakios_ace6_gpu_cp_memory_report();
 if(page>=111){
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
  if(hakios_ace6_gpu_fill_diagnostic(page-111,v))return Ace6GpuDiagnosticFormat(page,v,out,bytes);
#endif
  if(!Ace6CoherenceDiagnosticWords(page,hakios_ace6_gpu_coherence_report(),&ace6_cp_init.coherence,c,v))return 0;
  return Ace6GpuDiagnosticFormat(page,v,out,bytes);
 }
 switch(page){
 case 4:v[0]=A6DQ(ace6_gmu_boot.phase);v[1]=A6DQ(ace6_gmu_boot.step);v[2]=A6DQ(ace6_gmu_boot.code);v[3]=A6DQ(ace6_gmu_boot.stop_code);break;
 case 5:v[0]=A6DQ(ace6_gmu_boot.init_result);v[1]=A6DQ(ace6_gmu_boot.hfi_status);v[2]=A6DQ(ace6_gmu_boot.init_us);v[3]=A6DQ(ace6_gmu_boot.hfi_us);break;
 case 6:v[0]=A6DQ(ace6_gmu_boot.reset);v[1]=A6DQ(ace6_gmu_boot.gx);v[2]=A6DQ(ace6_gmu_boot.halt_ack);v[3]=A6DQ(ace6_gmu_boot.tcs_idle);break;
 case 7:v[0]=A6DQ(ace6_gmu_boot.rsc_before);v[1]=A6DQ(ace6_gmu_boot.rsc_after);v[2]=A6DQ(ace6_gmu_boot.seq_busy);v[3]=A6DQ(ace6_gmu_boot.last_offset);break;
 case 8:v[0]=A6DQ(ace6_gmu_boot.last_value);v[1]=A6DQ(ace6_gmu_boot.expected);v[2]=A6DQ(ace6_gmu_boot.reads);v[3]=A6DQ(ace6_gmu_boot.writes);break;
 case 9:v[0]=A6DQ(ace6_context_lease.phase);v[1]=A6DQ(ace6_context_lease.step);v[2]=A6DQ(ace6_context_lease.code);v[3]=A6DQ(ace6_context_lease.prepared);break;
 case 10:v[0]=A6DQ(ace6_context_lease.last_offset);v[1]=A6DQ(ace6_context_lease.last_value);v[2]=A6DQ(ace6_context_lease.expected);v[3]=A6DQ(ace6_context_lease.enabled);break;
 case 11:v[0]=A6DQ(ace6_stream_lease.phase);v[1]=A6DQ(ace6_stream_lease.step);v[2]=A6DQ(ace6_stream_lease.code);v[3]=A6DQ(ace6_stream_lease.routed);break;
 case 12:v[0]=A6DQ(ace6_gmu_stage.phase);v[1]=A6DQ(ace6_gmu_stage.step);v[2]=A6DQ(ace6_gmu_stage.code);v[3]=A6DQ(ace6_gmu_stage.writes);break;
 case 13:v[0]=A6DQ(ace6_tree_lease.phase);v[1]=A6DQ(ace6_scm_gate.phase);v[2]=A6DQ(ace6_cx_lease.phase);v[3]=A6DQ(ace6_context_lease.prepared);break;
 case 14:v[0]=A6DQ(ace6_gmu_boot.configs);v[1]=A6DQ(ace6_gmu_boot.release_attempted);v[2]=A6DQ(ace6_gmu_boot.stopped);v[3]=A6DQ(ace6_gmu_boot.completed);break;
 case 15:v[0]=A6DQ(ace6_gmu_boot.quarantines);v[1]=A6DQ(ace6_gmu_boot.denied);v[2]=A6DQ(ace6_gmu_boot.memory_armed);v[3]=A6DQ(ace6_gmu_boot.memory_quiesced);break;
 case 16:v[0]=A6DQ(ace6_gmu_boot.request_echo);v[1]=A6DQ(ace6_gmu_boot.ack_echo);v[2]=A6DQ(ace6_gmu_boot.rscc_us);v[3]=A6DQ(ace6_gmu_boot.rscc_diag_valid);break;
 case 17:v[0]=A6DQ(ace6_gmu_boot.request_after);v[1]=A6DQ(ace6_gmu_boot.ack_after);v[2]=A6DQ(ace6_gmu_boot.seq_after);v[3]=A6DQ(ace6_gmu_boot.gx_after);break;
 case 18:v[0]=A6DQ(ace6_gmu_boot.platform_after[0]);v[1]=A6DQ(ace6_gmu_boot.platform_after[1]);v[2]=A6DQ(ace6_gmu_boot.platform_after[2]);v[3]=A6DQ(ace6_gmu_boot.platform_after[3]);break;
 case 19:v[0]=A6DQ(ace6_gmu_boot.platform_after[4]);v[1]=A6DQ(ace6_gmu_boot.platform_after[5]);v[2]=A6DQ(ace6_gmu_boot.platform_after[6]);v[3]=A6DQ(ace6_gmu_boot.platform_after[7]);break;
 case 20:v[0]=A6DQ(ace6_gmu_boot.platform_after[8]);v[1]=A6DQ(ace6_gmu_boot.platform_after[9]);v[2]=A6DQ(ace6_gmu_boot.platform_after[10]);v[3]=A6DQ(ace6_gmu_boot.platform_after[11]);break;
 case 21:v[0]=A6DQ(ace6_gmu_boot.platform_after[12]);v[1]=A6DQ(ace6_gmu_boot.platform_after[13]);v[2]=A6DQ(ace6_gmu_boot.platform_after[14]);v[3]=A6DQ(ace6_gmu_boot.platform_after[15]);break;
 case 22:v[0]=A6DQ(ace6_gmu_boot.platform_valid);v[1]=A6DQ(ace6_gmu_boot.tcs_after_idle);v[2]=A6DQ(ace6_gmu_boot.rscc_us);v[3]=A6DQ(ace6_gmu_boot.step);break;
 case 23:v[0]=A6DQ(h->phase);v[1]=A6DQ(h->rc);v[2]=A6DQ(h->sent);v[3]=A6DQ(h->acks);break;
 case 24:v[0]=A6DQ(h->step);v[1]=A6DQ(h->reason);v[2]=A6DQ(h->io_failed);v[3]=A6DQ(h->timeouts);break;
 case 25:v[0]=A6DQ(h->hdr);v[1]=A6DQ(h->value);v[2]=A6DQ(h->expected);v[3]=A6DQ(h->locks);break;
 case 26:v[0]=A6DQ(h->status[0]);v[1]=A6DQ(h->status[1]);v[2]=A6DQ(h->status[2]);v[3]=A6DQ(h->status[3]);break;
 case 27:v[0]=A6DQ(h->status[4]);v[1]=A6DQ(h->status[5]);v[2]=A6DQ(h->status[6]);v[3]=A6DQ(h->status[7]);break;
 case 28:v[0]=A6DQ(h->status[8]);v[1]=A6DQ(h->status[9]);v[2]=A6DQ(ace6_gmu_boot.protocol_enabled);v[3]=A6DQ(ace6_gmu_boot.protocol_done);break;
 case 29:v[0]=hakios_ace6_gpu_hfi_can_return();v[1]=A6DQ(h->raw_acks);v[2]=A6DQ(h->stale_acks);v[3]=A6DQ(ace6_gmu_boot.memory_quiesced);break;
 case 30:v[0]=A6DQ(ace6_gmu_boot.cycle_enabled);v[1]=A6DQ(ace6_gmu_boot.cycle_phase);v[2]=A6DQ(ace6_gmu_boot.cycle_completed);v[3]=A6DQ(ace6_gmu_boot.cycle_denied);break;
 case 31:v[0]=A6DQ(ace6_gmu_boot.cycle_first_seq);v[1]=A6DQ(ace6_gmu_boot.cycle_wake_ack);v[2]=A6DQ(ace6_gmu_boot.cycle_awake_seq);v[3]=A6DQ(ace6_gmu_boot.cycle_wake_status);break;
 case 32:v[0]=A6DQ(ace6_gmu_boot.cycle_resleep_status);v[1]=A6DQ(ace6_gmu_boot.cycle_final_seq);v[2]=A6DQ(ace6_gmu_boot.cycle_final_status);v[3]=A6DQ(ace6_gmu_boot.cycle_reset);break;
 case 33:v[0]=A6DQ(ace6_gmu_boot.cycle_request_before);v[1]=A6DQ(ace6_gmu_boot.cycle_sleep_before);v[2]=A6DQ(ace6_gmu_boot.cycle_wake_us);v[3]=A6DQ(ace6_gmu_boot.cycle_resleep_us);break;
 case 34:v[0]=A6DQ(h->vote_enabled);v[1]=A6DQ(h->vote_level);v[2]=A6DQ(h->vote_bus);v[3]=A6DQ(h->vote_khz);break;
 case 35:v[0]=A6DQ(h->votes);v[1]=A6DQ(h->vote_header);v[2]=A6DQ(h->gx_vote);v[3]=A6DQ(h->dep_vote);break;
 case 36:v[0]=A6DQ(ace6_gx_lease.phase);v[1]=A6DQ(ace6_gx_lease.step);v[2]=A6DQ(ace6_gx_lease.code);v[3]=A6DQ(ace6_gx_lease.quarantines);break;
 case 37:v[0]=A6DQ(ace6_gx_lease.before_info);v[1]=A6DQ(ace6_gx_lease.ack_received);v[2]=A6DQ(ace6_gx_lease.ack_us);v[3]=A6DQ(ace6_gx_lease.gx_status);break;
 case 38:v[0]=A6DQ(ace6_gx_lease.gdscr_before);v[1]=A6DQ(ace6_gx_lease.gdscr_after);v[2]=A6DQ(ace6_gx_lease.cfg_after);v[3]=A6DQ(ace6_gx_lease.rails_retained);break;
 case 39:v[0]=A6DQ(ace6_gx_lease.ready);v[1]=A6DQ(ace6_gx_lease.quiet);v[2]=A6DQ(ace6_gx_lease.stopped);v[3]=A6DQ(ace6_gx_lease.finished);break;
 case 40:v[0]=A6DQ(ace6_gx_lease.reads);v[1]=A6DQ(ace6_gx_lease.writes);v[2]=A6DQ(ace6_gx_lease.denied);v[3]=A6DQ(ace6_gx_lease.polls);break;
 case 41:v[0]=A6DQ(ace6_gx_lease.request_cleared);v[1]=A6DQ(ace6_gx_lease.gx_on_us);v[2]=A6DQ(ace6_gx_lease.collapse_us);v[3]=A6DQ(ace6_gx_lease.ack);break;
 case 42:v[0]=A6DQ(z->phase);v[1]=A6DQ(z->step);v[2]=A6DQ(z->code);v[3]=A6DQ(z->mapped);break;
 case 43:v[0]=A6DQ(z->unmapped);v[1]=A6DQ(z->rw_mask);v[2]=A6DQ(z->fault_mask);v[3]=A6DQ(z->page_bytes);break;
 case 44:v[0]=A6DQ(z->va_lo);v[1]=A6DQ(z->va_hi);v[2]=A6DQ(z->length);v[3]=A6DQ(z->offset);break;
 case 45:v[0]=A6DQ(z->par_lo[0]);v[1]=A6DQ(z->par_lo[1]);v[2]=A6DQ(z->par_lo[2]);v[3]=A6DQ(z->par_lo[3]);break;
 case 46:v[0]=A6DQ(z->par_hi[0]);v[1]=A6DQ(z->par_hi[1]);v[2]=A6DQ(z->par_hi[2]);v[3]=A6DQ(z->par_hi[3]);break;
 case 47:v[0]=A6DQ(z->after_lo[0]);v[1]=A6DQ(z->after_lo[1]);v[2]=A6DQ(z->after_lo[2]);v[3]=A6DQ(z->after_lo[3]);break;
 case 48:v[0]=A6DQ(z->after_hi[0]);v[1]=A6DQ(z->after_hi[1]);v[2]=A6DQ(z->after_hi[2]);v[3]=A6DQ(z->after_hi[3]);break;
 case 49:v[0]=A6DQ(z->tcr_lo);v[1]=A6DQ(z->tcr_hi);v[2]=A6DQ(z->base_lo);v[3]=A6DQ(z->base_hi);break;
 case 50:v[0]=A6DQ(e->phase);v[1]=A6DQ(e->step);v[2]=A6DQ(e->code);v[3]=A6DQ(e->allocated);break;
 case 51:v[0]=A6DQ(e->mapped);v[1]=A6DQ(e->unmapped);v[2]=A6DQ(e->freed);v[3]=A6DQ(e->stores);break;
 case 52:v[0]=A6DQ(e->va_lo);v[1]=A6DQ(e->va_hi);v[2]=A6DQ(e->expanded);v[3]=A6DQ(e->flushes);break;
 case 53:v[0]=A6DQ(e->live_lo[0]);v[1]=A6DQ(e->live_lo[1]);v[2]=A6DQ(e->live_lo[2]);v[3]=A6DQ(e->live_lo[3]);break;
 case 54:v[0]=A6DQ(e->live_hi[0]);v[1]=A6DQ(e->live_hi[1]);v[2]=A6DQ(e->live_hi[2]);v[3]=A6DQ(e->live_hi[3]);break;
 case 55:v[0]=A6DQ(e->before_lo[0]);v[1]=A6DQ(e->before_lo[1]);v[2]=A6DQ(e->before_lo[2]);v[3]=A6DQ(e->before_lo[3]);break;
 case 56:v[0]=A6DQ(e->after_lo[0]);v[1]=A6DQ(e->after_lo[1]);v[2]=A6DQ(e->after_lo[2]);v[3]=A6DQ(e->after_lo[3]);break;
 case 57:v[0]=A6DQ(a->phase);v[1]=A6DQ(a->step);v[2]=A6DQ(a->code);v[3]=A6DQ(a->metadata_phase);break;
 case 58:v[0]=A6DQ(a->gate_phase);v[1]=A6DQ(a->gate_stage);v[2]=A6DQ(a->attempted);v[3]=A6DQ(a->completed);break;
 case 59:v[0]=A6DQ(a->region_active);v[1]=A6DQ(a->mapped);v[2]=A6DQ(a->unmapped);v[3]=A6DQ(a->denied);break;
 case 60:v[0]=A6DQ(a->meta_lo);v[1]=A6DQ(a->meta_hi);v[2]=A6DQ(a->metadata_bytes);v[3]=A6DQ(a->span);break;
 case 61:v[0]=A6DQ(a->loaded_bytes);v[1]=A6DQ(a->padding_checked);v[2]=A6DQ(a->calls);v[3]=A6DQ(a->elapsed_us);break;
 case 62:v[0]=A6DQ(a->fid[0]);v[1]=A6DQ(a->fid[1]);v[2]=A6DQ(a->fid[2]);v[3]=A6DQ(a->fid[3]);break;
 case 63:v[0]=A6DQ(a->status[0]);v[1]=A6DQ(a->status[1]);v[2]=A6DQ(a->status[2]);v[3]=A6DQ(a->status[3]);break;
 case 64:v[0]=A6DQ(a->x0_lo[0]);v[1]=A6DQ(a->x0_lo[1]);v[2]=A6DQ(a->x0_lo[2]);v[3]=A6DQ(a->x0_lo[3]);break;
 case 65:v[0]=A6DQ(a->x0_hi[0]);v[1]=A6DQ(a->x0_hi[1]);v[2]=A6DQ(a->x0_hi[2]);v[3]=A6DQ(a->x0_hi[3]);break;
 case 66:v[0]=A6DQ(a->x1_lo[0]);v[1]=A6DQ(a->x1_lo[1]);v[2]=A6DQ(a->x1_lo[2]);v[3]=A6DQ(a->x1_lo[3]);break;
 case 67:v[0]=A6DQ(a->x1_hi[0]);v[1]=A6DQ(a->x1_hi[1]);v[2]=A6DQ(a->x1_hi[2]);v[3]=A6DQ(a->x1_hi[3]);break;
 case 68:v[0]=A6DQ(a->n_calls[0]);v[1]=A6DQ(a->n_calls[1]);v[2]=A6DQ(a->n_calls[2]);v[3]=A6DQ(a->n_calls[3]);break;
 case 69:v[0]=A6DQ(c->phase);v[1]=A6DQ(c->enabled);v[2]=A6DQ(c->prepared);v[3]=A6DQ(c->published);break;
 case 70:v[0]=A6DQ(c->checked);v[1]=A6DQ(c->released);v[2]=A6DQ(c->code);v[3]=A6DQ(c->active);break;
 case 71:v[0]=A6DQ(c->bytes);v[1]=A6DQ(c->table_bytes);v[2]=A6DQ(c->sqe_bytes);v[3]=A6DQ(c->aqe_bytes);break;
 case 72:v[0]=A6DQ(c->table_lo);v[1]=A6DQ(c->table_hi);v[2]=A6DQ(c->data_lo);v[3]=A6DQ(c->data_hi);break;
 case 73:v[0]=A6DQ(ace6_cp_init.phase);v[1]=A6DQ(ace6_cp_init.step);v[2]=A6DQ(ace6_cp_init.code);v[3]=A6DQ(ace6_cp_init.quarantines);break;
 case 74:v[0]=A6DQ(ace6_cp_init.init_index);v[1]=A6DQ(ace6_cp_init.init_done);v[2]=A6DQ(ace6_cp_init.stop_done);v[3]=A6DQ(ace6_cp_init.denied);break;
 case 75:v[0]=A6DQ(ace6_cp_init.reads);v[1]=A6DQ(ace6_cp_init.writes);v[2]=A6DQ(ace6_cp_init.barriers);v[3]=A6DQ(ace6_cp_init.polls);break;
 case 76:v[0]=A6DQ(ace6_cp_init.sqe_after);v[1]=A6DQ(ace6_cp_init.gx_ack);v[2]=A6DQ(ace6_cp_init.client_ack);v[3]=A6DQ(ace6_cp_init.arb_ack);break;
 case 77:v[0]=A6DQ(a6ci_report.rc);v[1]=A6DQ(a6ci_report.step);v[2]=A6DQ(a6ci_report.reason);v[3]=A6DQ(a6ci_report.reg_lo);break;
 case 78:v[0]=A6DQ(a6ci_report.value_lo);v[1]=A6DQ(a6ci_report.expect_lo);v[2]=A6DQ(a6ci_report.reg_hi);v[3]=A6DQ(a6ci_report.hw_inits);break;
 case 79:v[0]=A6DQ(a6ci_gpu_window.maps);v[1]=A6DQ(a6ci_gpu_window.releases);v[2]=A6DQ(a6ci_gpu_window.active);v[3]=A6DQ(a6ci_gpu_window.errors);break;
 case 80:v[0]=A6DQ(ace6_gx_lease.hold_oob);v[1]=A6DQ(ace6_gx_lease.held_oob);v[2]=A6DQ(ace6_gx_lease.request_cleared);v[3]=A6DQ(ace6_cp_init.aperture_after);break;
 case 81:v[0]=A6DQ(ace6_cp_init.setup_required);v[1]=A6DQ(ace6_cp_init.setup_index);v[2]=A6DQ(ace6_cp_init.microcode_done);v[3]=A6DQ(ace6_cp_init.ring_done);break;
 case 82:v[0]=A6DQ(a6ci_report.setup_rc);v[1]=A6DQ(a6ci_report.ring_detached);v[2]=A6DQ(a6ci_report.rptr);v[3]=A6DQ(a6ci_report.wptr);break;
 case 83:v[0]=A6DQ(ace6_cp_init.exec_required);v[1]=A6DQ(ace6_cp_init.exec_sqe_writes);v[2]=A6DQ(ace6_cp_init.exec_wptr_writes);v[3]=A6DQ(ace6_cp_init.exec_done);break;
 case 84:v[0]=A6DQ(a6ci_report.exec_rc);v[1]=A6DQ(a6ci_report.cp_starts);v[2]=A6DQ(a6ci_report.target);v[3]=A6DQ(a6ci_report.shadow);break;
 case 85:v[0]=A6DQ(ace6_cp_init.exec_sqe);v[1]=A6DQ(ace6_cp_init.exec_rptr);v[2]=A6DQ(ace6_cp_init.exec_bv);v[3]=A6DQ(a6ci_report.bv_shadow);break;
 case 86:v[0]=A6DQ(ace6_cp_init.exec_rbbm);v[1]=A6DQ(ace6_cp_init.exec_irq);v[2]=A6DQ(ace6_cp_init.exec_global);v[3]=A6DQ(ace6_cp_init.exec_cx);break;
 case 87:v[0]=A6DQ(a6ci_report.route);v[1]=A6DQ(a6ci_report.sgfsr_before);v[2]=A6DQ(a6ci_report.sgfsr_after);v[3]=A6DQ(a6ci_report.health_reads);break;
 case 88:v[0]=A6DQ(a6ci_report.idle_us);v[1]=A6DQ(a6ci_report.gmu_info);v[2]=A6DQ(a6ci_report.gmu_init);v[3]=A6DQ(ace6_cp_init.exec_fence);break;
 case 89:v[0]=A6DQ(a6ci_report.sticky_gfsr);v[1]=A6DQ(a6ci_report.sticky_cb0);v[2]=A6DQ(a6ci_report.sticky_cb2);v[3]=A6DQ(a6ci_report.ring_detached);break;
 case 90:v[0]=A6DQ(c->execution_armed);v[1]=A6DQ(c->execution_stopped);v[2]=A6DQ(c->immutable_checked);v[3]=A6DQ(c->mutable_bytes);break;
 case 91:v[0]=A6DQ(ace6_cp_init.secure_required);v[1]=A6DQ(ace6_cp_init.secure_wptr_writes);v[2]=A6DQ(ace6_cp_init.secure_done);v[3]=A6DQ(a6ci_report.secure_rc);break;
 case 92:v[0]=A6DQ(a6ci_report.secure_exits);v[1]=A6DQ(a6ci_report.secure_target);v[2]=A6DQ(a6ci_report.secure_shadow);v[3]=A6DQ(a6ci_report.secure_idle_us);break;
 case 93:v[0]=A6DQ(ace6_cp_init.secure_rptr);v[1]=A6DQ(ace6_cp_init.secure_bv);v[2]=A6DQ(a6ci_report.secure_bv_shadow);v[3]=A6DQ(ace6_cp_init.secure_fence);break;
 case 94:v[0]=A6DQ(ace6_cp_init.secure_rbbm);v[1]=A6DQ(ace6_cp_init.secure_irq);v[2]=A6DQ(ace6_cp_init.secure_global);v[3]=A6DQ(ace6_cp_init.secure_cx);break;
 case 95:v[0]=A6DQ(a6ci_report.zap_authenticated);v[1]=A6DQ(a6ci_report.zap_resident_seen);v[2]=A6DQ(a6ci_report.zap_shutdown);v[3]=A6DQ(a6ci_report.ring_detached);break;
 case 96:v[0]=A6DQ(c->secure_armed);v[1]=A6DQ(c->secure_completed);v[2]=A6DQ(c->immutable_checked);v[3]=A6DQ(c->mutable_bytes);break;
 case 97:v[0]=A6DQ(a->hold_for_cp);v[1]=A6DQ(a->authenticated);v[2]=A6DQ(a->cp_stop_proven);v[3]=A6DQ(a->shutdown_completed);break;
 case 98:v[0]=A6DQ(ace6_cp_init.post.required);v[1]=A6DQ(ace6_cp_init.post.done);v[2]=A6DQ(ace6_cp_init.post.index);v[3]=A6DQ(ace6_cp_init.post.samples);break;
 case 99:v[0]=A6DQ(ace6_cp_init.post.reads);v[1]=A6DQ(ace6_cp_init.post.writes);v[2]=A6DQ(ace6_cp_init.post.barriers);v[3]=A6DQ(ace6_cp_init.post.all_ones);break;
 case 100:v[0]=A6DQ(ace6_cp_init.post.gmem);v[1]=A6DQ(ace6_cp_init.post.aperture);v[2]=A6DQ(ace6_cp_init.post.checked);v[3]=A6DQ(ace6_cp_init.post.page_hash);break;
 case 101:v[0]=A6DQ(c->post_armed);v[1]=A6DQ(c->post_committed);v[2]=A6DQ(c->post_checked);v[3]=A6DQ(c->post_hash);break;
 case 102:v[0]=A6DQ(c->post_retired);v[1]=A6DQ(c->post_retire_hash);v[2]=A6DQ(c->immutable_checked);v[3]=A6DQ(c->mutable_bytes);break;
 case 103:v[0]=A6DQ(ace6_cp_init.memwrite.phase);v[1]=A6DQ(ace6_cp_init.memwrite.kicks);v[2]=A6DQ(ace6_cp_init.memwrite.completed);v[3]=A6DQ(ace6_cp_init.memwrite.stopped);break;
 case 104:v[0]=A6DQ(a6ci_report.mw_rc);v[1]=A6DQ(a6ci_report.mw_seq);v[2]=A6DQ(a6ci_report.mw_observed);v[3]=A6DQ(a6ci_report.mw_scratch);break;
 case 105:v[0]=A6DQ(ace6_cp_init.mw_rptr);v[1]=A6DQ(a6ci_report.mw_shadow);v[2]=A6DQ(a6ci_report.mw_bv);v[3]=A6DQ(a6ci_report.mw_retired_fence);break;
 case 106:v[0]=A6DQ(ace6_cp_init.mw_irq_mask);v[1]=A6DQ(ace6_cp_init.mw_scratch_reg);v[2]=A6DQ(a6ci_report.mw_idle);v[3]=A6DQ(ace6_cp_init.mw_irq);break;
 case 107:v[0]=A6DQ(c->memwrite_armed);v[1]=A6DQ(c->memwrite_stopped);v[2]=A6DQ(c->memwrite_fence);v[3]=A6DQ(c->memwrite_scratch);break;
 case 108:v[0]=A6DQ(c->phase);v[1]=A6DQ(c->active);v[2]=A6DQ(c->immutable_checked);v[3]=A6DQ(c->mutable_bytes);break;
 case 109:v[0]=A6DQ(ace6_cp_init.memwrite.submitted);v[1]=A6DQ(ace6_cp_init.memwrite.retired);v[2]=A6DQ(ace6_cp_init.mw_rbbm);v[3]=A6DQ(ace6_cp_init.mw_cx);break;
 case 110:v[0]=A6DQ(ace6_cp_init.mw_global);v[1]=A6DQ(c->released);v[2]=A6DQ(c->post_retired);v[3]=A6DQ(ace6_cp_init.memwrite.code);break;
 default:return 0;
 }
 return Ace6GpuDiagnosticFormat(page,v,out,bytes);
}
#undef A6DQ
