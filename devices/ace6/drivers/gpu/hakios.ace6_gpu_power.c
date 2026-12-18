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
/* Header inlined above. */
#include <stddef.h>

/* GCC */
enum {
    GccGpll0Mode = 0x0, GccGpll0L = 0x10, GccGpll0Alpha = 0x14,
    GccClockVote = 0x52000,                 /* gcc_gpu_gpll0_clk_src BIT(15), _div_ BIT(16): HALT_DELAY */
    GccGpuCfgAhb = 0x71004,                 /* critical, set only */
    GccGpuGemnocGfx = 0x71010,              /* BRANCH_HALT_VOTED, hw clock gated */
    GccDdrssGpuAxi = 0x71150,               /* BRANCH_HALT_SKIP, hw clock gated */
};
/* GPU_CC */
enum {
    Pll0Mode = 0x0, Pll0Opmode = 0x4, Pll0L = 0x10, Pll0Alpha = 0x14, Pll0UserCtl = 0x18, Pll0UserCtlU = 0x1c,
    Pll0ConfigCtl = 0x20, Pll0ConfigCtlU = 0x24, Pll0ConfigCtlU1 = 0x28,
    CxBcr = 0x907c, CxGdscr = 0x9080, CxCfgGdscr = 0x9084, CxGdsHwCtrl = 0x9094, GmuBcr = 0x9314,
    GmuRcg = 0x9318, HubRcg = 0x93ec, AhbCbcr = 0x90bc,
};

enum {
    CbcrEnable = 1u << 0, CbcrHwCtl = 1u << 1, CbcrNocFsm = 7u << 28, CbcrNocFsmOn = 2u << 28, CbcrClkOff = 1u << 31,
    PllOutctrl = 1u << 0, PllResetN = 1u << 2, PllLockDet = 1u << 31, PllStandby = 0, PllRun = 1, PllOutputs = 7,
    GdscSwCollapse = 1u << 0, GdscRetainFf = 1u << 11, GdscPwrOn = 1u << 31, GdscPowerDownComplete = 1u << 15,
    RcgUpdate = 1u << 0, RcgRootEn = 1u << 1, RcgRootOff = 1u << 31,
    RcgCfgMask = 0x10371f,                  /* SRC_DIV, SRC_SEL, MODE, HW_CLK_CTRL */
    Gpll0Votes = 0x18000,
};

/* Linux gpucc-sm8750.c: gpu_cc_pll0_config (Taycan ELU), cal_l 0x44 in L[23:16]. */
enum {
    Pll0LVal = 0x00440034, Pll0AlphaVal = 0x1555, Pll0ConfigVal = 0x19660387, Pll0ConfigUVal = 0x098060a0,
    Pll0ConfigU1Val = 0xb416cb20, Pll0UserCtlVal = 0x00000400, Pll0UserCtlUVal = 0x00000002,
};

/* clk_branch_wait: what a branch toggle waits for. */
typedef enum {HaltSkip, HaltDelay, HaltWait} Halt;

typedef struct {
    const Sm8750GpuPowerIo *io;
    Sm8750GpuPowerTrace *trace;
} Ctx;

static Sm8750GpuPowerStatus rd(Ctx *c, unsigned block, uint32_t offset, uint32_t *value)
{
    c->trace->block = block;
    c->trace->offset = offset;
    c->trace->reads++;
    if (c->io->read32(c->io->cookie, block, offset, value)) {
        c->trace->value = ~0u;
        return Sm8750GpuPowerIoError;
    }
    c->trace->value = *value;
    return Sm8750GpuPowerOk;
}

static Sm8750GpuPowerStatus wr(Ctx *c, unsigned block, uint32_t offset, uint32_t value)
{
    c->trace->block = block;
    c->trace->offset = offset;
    c->trace->value = value;
    c->trace->writes++;
    return c->io->write32(c->io->cookie, block, offset, value) ? Sm8750GpuPowerIoError : Sm8750GpuPowerOk;
}

static Sm8750GpuPowerStatus wait_us(Ctx *c, unsigned microseconds)
{
    return c->io->delay_us(c->io->cookie, microseconds) ? Sm8750GpuPowerIoError : Sm8750GpuPowerOk;
}

/* Read-modify-write without requiring the write to read back (regmap_update_bits). */
static Sm8750GpuPowerStatus update(Ctx *c, unsigned block, uint32_t offset, uint32_t mask, uint32_t value)
{
    uint32_t old;
    Sm8750GpuPowerStatus s = rd(c, block, offset, &old);
    if (s || (old & mask) == value)
        return s;
    return wr(c, block, offset, (old & ~mask) | value);
}

/* Ace6 port: shared vote ownership is provided by the platform service.
 * No device header or boot argument is read by this generic power helper. */
extern Sm8750GpuPowerStatus Sm8750GpuGpll0VoteOwned(const Sm8750GpuPowerIo *,Sm8750GpuPowerTrace *,uint32_t);
static Sm8750GpuPowerStatus gcc_gpll0_vote(Ctx *c,uint32_t value)
{
    return Sm8750GpuGpll0VoteOwned(c->io,c->trace,value);
}

/* Read and compare: on a mismatch the trace already holds this register and its value. */
static Sm8750GpuPowerStatus expect(Ctx *c, unsigned block, uint32_t offset, uint32_t mask, uint32_t want)
{
    uint32_t value;
    Sm8750GpuPowerStatus s = rd(c, block, offset, &value);
    return s ? s : (value & mask) == want ? Sm8750GpuPowerOk : Sm8750GpuPowerUnexpectedState;
}

static Sm8750GpuPowerStatus poll(Ctx *c, unsigned block, uint32_t offset, uint32_t mask, uint32_t want,
    unsigned budget_us)
{
    for (unsigned spent = 0;; spent++) {
        uint32_t value;
        Sm8750GpuPowerStatus s = rd(c, block, offset, &value);
        if (s)
            return s;
        if ((value & mask) == want)
            return Sm8750GpuPowerOk;
        if (spent == budget_us)
            return Sm8750GpuPowerTimeout;
        if ((s = wait_us(c, 1)))
            return s;
    }
}

/* Linux clk_branch2_check_halt: a branch is on when CLK_OFF clears or its NOC FSM reports ON,
 * and off when CLK_OFF is set. A branch under hardware clock gating (HW_CTL) is not waited for. */
static int branch_settled(uint32_t value, int on)
{
    if (value & CbcrHwCtl)
        return 1;
    return on ? !(value & CbcrClkOff) || (value & CbcrNocFsm) == CbcrNocFsmOn : !!(value & CbcrClkOff);
}

/* clk_branch2 enable/disable. HaltWait polls (500 us on, 200 us off); HaltDelay, and voted
 * branches when turned off, get 10 us; HaltSkip nothing. */
static Sm8750GpuPowerStatus branch(Ctx *c, unsigned block, uint32_t cbcr, int on, Halt halt)
{
    Sm8750GpuPowerStatus s = update(c, block, cbcr, CbcrEnable, on ? CbcrEnable : 0);
    if (s || halt == HaltSkip)
        return s;
    if (halt == HaltDelay)
        return wait_us(c, 10);
    for (unsigned spent = 0, budget = on ? 500 : 200;; spent++) {
        uint32_t value;
        if ((s = rd(c, block, cbcr, &value)))
            return s;
        if (branch_settled(value, on))
            return Sm8750GpuPowerOk;
        if (spent == budget)
            return Sm8750GpuPowerTimeout;
        if ((s = wait_us(c, 1)))
            return s;
    }
}

/* Critical CBCRs: Linux qcom_branch_set_clk_en, set with no status check. */
static Sm8750GpuPowerStatus critical(Ctx *c, unsigned block, uint32_t cbcr)
{
    return update(c, block, cbcr, CbcrEnable, CbcrEnable);
}

static Sm8750GpuPowerStatus deassert(Ctx *c, uint32_t bcr)
{
    uint32_t value;
    Sm8750GpuPowerStatus s = rd(c, Sm8750GpuGpuCc, bcr, &value);
    if (s || !(value & 1))
        return s;
    if ((s = wr(c, Sm8750GpuGpuCc, bcr, value & ~1u)))
        return s;
    return wait_us(c, 1);
}

/* clk_rcg2_shared_ops: force the root on, switch, latch with UPDATE, release. */
static Sm8750GpuPowerStatus rcg(Ctx *c, uint32_t cmd, uint32_t cfg)
{
    Sm8750GpuPowerStatus s = update(c, Sm8750GpuGpuCc, cmd, RcgRootEn, RcgRootEn);
    if (!s)
        s = poll(c, Sm8750GpuGpuCc, cmd, RcgRootOff, 0, 500);
    if (!s)
        s = update(c, Sm8750GpuGpuCc, cmd + 4, RcgCfgMask, cfg);
    if (!s)
        s = update(c, Sm8750GpuGpuCc, cmd, RcgUpdate, RcgUpdate);
    if (!s)
        s = poll(c, Sm8750GpuGpuCc, cmd, RcgUpdate, 0, 500);
    if (!s)
        s = update(c, Sm8750GpuGpuCc, cmd, RcgRootEn, 0);
    return s;
}

/* clk_rcg2_shared_disable: under a forced root, latch the safe source (XO, CFG 0), release,
 * then put the rate's configuration back in CFG unlatched for the next rcg(). This must happen
 * while the old source still runs, so before PLL0 or the GPLL0 votes go. A timeout is a warning
 * (Linux ignores the force-enable result and only warns on UPDATE). */
static Sm8750GpuPowerStatus park(Ctx *c, uint32_t cmd, uint32_t warning)
{
    uint32_t cfg;
    Sm8750GpuPowerStatus s;
    if ((s = rd(c, Sm8750GpuGpuCc, cmd + 4, &cfg)) || (s = update(c, Sm8750GpuGpuCc, cmd, RcgRootEn, RcgRootEn)))
        return s;
    if ((s = poll(c, Sm8750GpuGpuCc, cmd, RcgRootOff, 0, 500)) == Sm8750GpuPowerTimeout)
        s = Sm8750GpuPowerOk;
    if (s || (s = wr(c, Sm8750GpuGpuCc, cmd + 4, 0)) || (s = update(c, Sm8750GpuGpuCc, cmd, RcgUpdate, RcgUpdate)))
        return s;
    if ((s = poll(c, Sm8750GpuGpuCc, cmd, RcgUpdate, 0, 500)) == Sm8750GpuPowerTimeout) {
        c->trace->warnings |= warning;
        s = Sm8750GpuPowerOk;
    }
    if (s || (s = update(c, Sm8750GpuGpuCc, cmd, RcgRootEn, 0)))
        return s;
    return wr(c, Sm8750GpuGpuCc, cmd + 4, cfg);
}

/* GPU_CC_PLL0 at 1000 MHz (L 0x34, alpha 0x1555); out_even (/2) feeds the GMU.
 * clk_lucid_evo_pll_configure + alpha_pll_lucid_evo_enable, stopping the PLL before it is
 * reprogrammed. */
static Sm8750GpuPowerStatus pll0(Ctx *c)
{
    uint32_t mode, opmode;
    Sm8750GpuPowerStatus s;
    if ((s = rd(c, Sm8750GpuGpuCc, Pll0Mode, &mode)) || (s = rd(c, Sm8750GpuGpuCc, Pll0Opmode, &opmode)))
        return s;
    if ((mode & PllOutctrl) && (opmode & PllRun)) {
        /* Enabled (trion_pll_is_enabled). Linux takes any running PLL; accept only our rate,
         * locked, with all outputs on, since anything else means another owner. */
        if ((s = expect(c, Sm8750GpuGpuCc, Pll0L, 0xffff, Pll0LVal & 0xffff)) ||
            (s = expect(c, Sm8750GpuGpuCc, Pll0Alpha, 0xffff, Pll0AlphaVal)) ||
            (s = expect(c, Sm8750GpuGpuCc, Pll0UserCtl, 0x2003c07, 0x407)) ||
            (s = expect(c, Sm8750GpuGpuCc, Pll0Opmode, ~0u, PllRun)))
            return s;
        return expect(c, Sm8750GpuGpuCc, Pll0Mode, PllLockDet | PllResetN | PllOutctrl,
            PllLockDet | PllResetN | PllOutctrl);
    }
    /* Not enabled, including RUN without outputs after an earlier lock timeout: outputs off and
     * STANDBY first (the tail of clk_lucid_evo_pll_configure, moved ahead of the writes). */
    if ((s = update(c, Sm8750GpuGpuCc, Pll0Mode, PllOutctrl, 0)) ||
        (opmode != PllStandby && (s = wr(c, Sm8750GpuGpuCc, Pll0Opmode, PllStandby))))
        return s;
    if ((s = wr(c, Sm8750GpuGpuCc, Pll0L, Pll0LVal)) || (s = wr(c, Sm8750GpuGpuCc, Pll0Alpha, Pll0AlphaVal)) ||
        (s = wr(c, Sm8750GpuGpuCc, Pll0ConfigCtl, Pll0ConfigVal)) ||
        (s = wr(c, Sm8750GpuGpuCc, Pll0ConfigCtlU, Pll0ConfigUVal)) ||
        (s = wr(c, Sm8750GpuGpuCc, Pll0ConfigCtlU1, Pll0ConfigU1Val)) ||
        (s = wr(c, Sm8750GpuGpuCc, Pll0UserCtl, Pll0UserCtlVal)) ||
        (s = wr(c, Sm8750GpuGpuCc, Pll0UserCtlU, Pll0UserCtlUVal)))
        return s;
    if ((s = update(c, Sm8750GpuGpuCc, Pll0Mode, PllResetN, PllResetN)) ||
        (s = wr(c, Sm8750GpuGpuCc, Pll0Opmode, PllRun)) ||
        (s = poll(c, Sm8750GpuGpuCc, Pll0Mode, PllLockDet, PllLockDet, 1500)) ||
        (s = update(c, Sm8750GpuGpuCc, Pll0UserCtl, PllOutputs, PllOutputs)))
        return s;
    return update(c, Sm8750GpuGpuCc, Pll0Mode, PllOutctrl, PllOutctrl);
}

static const uint32_t critical_cbcrs[] = {0x9004, 0x9008, 0x9064, 0x90cc, 0x93a4, 0x93a8};
/* cx_gmu, cxo, hub_cx_int: DT GMU clocks; hlos1_vote_gpu_smmu: kgsl_smmu; demet, hub_aon: not in
 * the DT, kept from the author's tested sequence. All but cxo (BRANCH_HALT) are HALT_VOTED. */
static const uint32_t waited_cbcrs[] = {0x9010, 0x90d4, 0x90e4, 0x93e8, 0x90e8, 0x7000};
enum {CxoCbcr = 0x90e4, WaitedCbcrs = sizeof(waited_cbcrs) / sizeof(waited_cbcrs[0])};

static int valid(const Sm8750GpuPowerIo *io, Sm8750GpuPowerTrace *trace)
{
    if (!io || !trace || !io->read32 || !io->write32 || !io->delay_us)
        return 0;
    *trace = (Sm8750GpuPowerTrace){0};
    return 1;
}

Sm8750GpuPowerStatus Sm8750GpuPowerOn(const Sm8750GpuPowerIo *io, Sm8750GpuPowerTrace *trace)
{
    uint32_t value;
    Sm8750GpuPowerStatus s;
    if (!valid(io, trace))
        return Sm8750GpuPowerArgument;
    Ctx ctx = {io, trace}, *c = &ctx;

    /* gcc_gpu_cfg_ahb_clk: set only if the boot chain left it off; then read it back on GCC and
     * give the branch 10 us, as the tested sequence did, before the first GPU_CC access. */
    trace->step = Sm8750GpuStepGccAhb;
    if ((s = rd(c, Sm8750GpuGcc, GccGpuCfgAhb, &value)))
        return s;
    if (!(value & CbcrEnable) && ((s = wr(c, Sm8750GpuGcc, GccGpuCfgAhb, value | CbcrEnable)) ||
        (s = rd(c, Sm8750GpuGcc, GccGpuCfgAhb, &value)) || (s = wait_us(c, 10))))
        return s;

    trace->step = Sm8750GpuStepResets;
    if ((s = deassert(c, CxBcr)) || (s = deassert(c, GmuBcr)))
        return s;

    /* gpu_cc_cx_gdsc: wait values 2/2/8, SW_COLLAPSE off, PWR_ON in gds_hw_ctrl, RETAIN_FF_ENABLE. */
    trace->step = Sm8750GpuStepCxGdsc;
    if ((s = update(c, Sm8750GpuGpuCc, CxGdscr, 0xfff007, 0x228000)) || (s = wait_us(c, 1)) ||
        (s = poll(c, Sm8750GpuGpuCc, CxGdsHwCtrl, GdscPwrOn, GdscPwrOn, 2000)) || (s = wait_us(c, 1)) ||
        (s = update(c, Sm8750GpuGpuCc, CxGdscr, GdscRetainFf, GdscRetainFf)))
        return s;

    /* GPLL0 (600 MHz, owned by boot firmware) feeds the hub RCG: route it and check its rate. */
    trace->step = Sm8750GpuStepGpll0;
    if ((s = gcc_gpll0_vote(c, Gpll0Votes)) || (s = wait_us(c, 10)) ||
        (s = expect(c, Sm8750GpuGcc, GccGpll0Mode, PllLockDet, PllLockDet)) ||
        (s = expect(c, Sm8750GpuGcc, GccGpll0L, 0xffff, 0x1f)) ||
        (s = expect(c, Sm8750GpuGcc, GccGpll0Alpha, 0xffff, 0x4000)))
        return s;

    trace->step = Sm8750GpuStepPll0;
    if ((s = pll0(c)))
        return s;

    /* gmu_clk_src = PLL0_OUT_EVEN / 1 (500 MHz); hub_clk_src = GPLL0 / 3 (200 MHz). */
    trace->step = Sm8750GpuStepRcg;
    if ((s = rcg(c, GmuRcg, 0x201)) || (s = rcg(c, HubRcg, 0x505)))
        return s;

    trace->step = Sm8750GpuStepBranches;
    for (size_t i = 0; i < sizeof(critical_cbcrs) / sizeof(critical_cbcrs[0]); i++)
        if ((s = critical(c, Sm8750GpuGpuCc, critical_cbcrs[i])))
            return s;
    if ((s = branch(c, Sm8750GpuGpuCc, AhbCbcr, 1, HaltDelay)))
        return s;
    for (size_t i = 0; i < WaitedCbcrs; i++)
        if ((s = branch(c, Sm8750GpuGpuCc, waited_cbcrs[i], 1, HaltWait)))
            return s;
    if ((s = branch(c, Sm8750GpuGcc, GccDdrssGpuAxi, 1, HaltSkip)) ||
        (s = branch(c, Sm8750GpuGcc, GccGpuGemnocGfx, 1, HaltWait)))
        return s;

    trace->step = Sm8750GpuStepDone;
    return Sm8750GpuPowerOk;
}

Sm8750GpuPowerStatus Sm8750GpuPowerOff(const Sm8750GpuPowerIo *io, Sm8750GpuPowerTrace *trace)
{
    uint32_t value;
    Sm8750GpuPowerStatus s;
    if (!valid(io, trace))
        return Sm8750GpuPowerArgument;
    Ctx ctx = {io, trace}, *c = &ctx;

    /* D1: branches off in reverse order; critical CBCRs and gcc_gpu_cfg_ahb stay on. */
    trace->step = Sm8750GpuStepOffBranches;
    if ((s = branch(c, Sm8750GpuGcc, GccGpuGemnocGfx, 0, HaltDelay)) ||
        (s = branch(c, Sm8750GpuGcc, GccDdrssGpuAxi, 0, HaltSkip)))
        return s;
    for (size_t i = WaitedCbcrs; i-- > 0;) {
        s = branch(c, Sm8750GpuGpuCc, waited_cbcrs[i], 0, waited_cbcrs[i] == CxoCbcr ? HaltWait : HaltDelay);
        if (s == Sm8750GpuPowerTimeout) {
            trace->warnings |= Sm8750GpuOffCxoStillOn;
            s = Sm8750GpuPowerOk;
        }
        if (s)
            return s;
    }
    if ((s = branch(c, Sm8750GpuGpuCc, AhbCbcr, 0, HaltDelay)))
        return s;

    trace->step = Sm8750GpuStepOffRcg;
    if ((s = park(c, HubRcg, Sm8750GpuOffHubRcgNotParked)) || (s = park(c, GmuRcg, Sm8750GpuOffGmuRcgNotParked)))
        return s;

    /* D2: _alpha_pll_lucid_evo_disable without reset: RESET_N and the configuration stay. */
    trace->step = Sm8750GpuStepOffPll0;
    if ((s = update(c, Sm8750GpuGpuCc, Pll0Mode, PllOutctrl, 0)) ||
        (s = update(c, Sm8750GpuGpuCc, Pll0UserCtl, PllOutputs, 0)) ||
        (s = wr(c, Sm8750GpuGpuCc, Pll0Opmode, PllStandby)))
        return s;

    trace->step = Sm8750GpuStepOffGpll0;
    if ((s = gcc_gpll0_vote(c, 0)) || (s = wait_us(c, 10)))
        return s;

    /* D4: gpu_cc_cx_gdsc is VOTABLE: request the collapse and wait 500 us without polling; the GMU
     * may still hold CX, so POWER_DOWN_COMPLETE is only reported. */
    trace->step = Sm8750GpuStepOffGdsc;
    if ((s = update(c, Sm8750GpuGpuCc, CxGdscr, GdscSwCollapse, GdscSwCollapse)) || (s = wait_us(c, 500)) ||
        (s = rd(c, Sm8750GpuGpuCc, CxCfgGdscr, &value)))
        return s;
    if (!(value & GdscPowerDownComplete))
        trace->warnings |= Sm8750GpuOffCxStillOn;

    trace->step = Sm8750GpuStepOffDone;
    return Sm8750GpuPowerOk;
}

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
/* SCM header inlined above. */
#include <stddef.h>

/* Request policy: when is x0/x1 a success. */
typedef enum {
    NeedX0,                 /* qcom_scm_call(..., NULL) */
    NeedX0OrUnsupported,    /* KGSL: -EOPNOTSUPP from GPU_INIT_REGS is not an error */
    NeedX0AndX1,            /* "ret ? : res.result[0]" of the PAS calls */
} Policy;

#define CALL_FAST 0x80000000u     /* ARM_SMCCC_FAST_CALL */
#define CALL_SMC64 0x40000000u    /* ARM_SMCCC_SMC_64 */

static uint32_t load32(const uint32_t *p)
{
    return __atomic_load_n(p, __ATOMIC_ACQUIRE);
}

static void bump(uint32_t *p)
{
    __atomic_fetch_add(p, 1, __ATOMIC_RELEASE);
}

/* Every wake of the boot, whoever fetched it. GET_WQ_CTX hands a wake to one caller only, and the kernel has two Sm8750Scm: the A830
 * driver's, whose handler of INTID 994 fetches at once, and PaganiAdsp's, which polls (the line has one handler). A waiter looks here,
 * so a wake the other one fetched still ends its wait. */
static uint32_t all_wakes[Sm8750ScmWaitqContexts];

static int ops_valid(const Sm8750ScmOps *ops)
{
    return ops && ops->smc && ops->now_us && ops->sleep_us && !ops->lock == !ops->unlock && !ops->wait == !ops->wake;
}

static void lock(const Sm8750Scm *scm)
{
    if (scm->ops->lock)
        scm->ops->lock(scm->ops->cookie);
}

static void unlock(const Sm8750Scm *scm)
{
    if (scm->ops->unlock)
        scm->ops->unlock(scm->ops->cookie);
}

/* One request plus its INTERRUPTED continuations (Linux __scm_smc_do_quirk): x0 = 1 and the returned x6,
 * every other register as in the request. regs holds the first non-INTERRUPTED return. */
static Sm8750ScmStatus smc_quirk(const Sm8750Scm *scm, const uint64_t request[8], uint64_t regs[8],
                                 Sm8750SmcResult *r, uint64_t deadline, uint32_t max_calls)
{
    const Sm8750ScmOps *ops = scm->ops;
    uint64_t x0 = request[0], x6 = request[6];
    for (;;) {
        if (r->calls >= max_calls || (deadline && ops->now_us(ops->cookie) >= deadline))
            return Sm8750ScmTimeout;
        for (unsigned i = 0; i < 8; i++)
            regs[i] = request[i];
        regs[0] = x0;
        regs[6] = x6;
        r->calls++;
        if (ops->smc(ops->cookie, regs))
            return Sm8750ScmIoError;
        if ((int64_t)regs[0] != Sm8750ScmX0Interrupted)
            return Sm8750ScmOk;
        r->interrupted++;
        x0 = Sm8750ScmX0Interrupted;
        x6 = regs[6];
    }
}

/* A wake reported by GET_WQ_CTX (QCOM_SMC_WAITQ_FLAG_WAKE_ONE/_ALL for one context). Like every WAITQ value
 * (Linux scm_get_wq_ctx and __scm_smc_do_quirk_handle_waitq store them in u32), only the low 32 bits count. */
static void note_wake(Sm8750Scm *scm, uint32_t context, uint32_t flags)
{
    if (flags != Sm8750ScmWakeOne && flags != Sm8750ScmWakeAll)
        bump(&scm->wq_bad_flags);
    else if (context >= Sm8750ScmWaitqContexts)
        bump(&scm->wq_bad_ctx);
    else {
        bump(&all_wakes[context]);
        bump(&scm->wakes[context]);
    }
}

/* GET_WQ_CTX (fast) until nothing more is pending, bumping the woken contexts. A failing or empty
 * GET_WQ_CTX only counts as an error. Returns nonzero if an SMC could not be issued. */
static int drain_wq(Sm8750Scm *scm, Sm8750SmcResult *r)
{
    static const uint64_t get_wq_ctx[8] = {SM8750_SCM_WAITQ_GET_WQ_CTX};
    for (unsigned round = 0; round < Sm8750ScmIrqMaxContexts; round++) {
        uint64_t regs[8];
        const Sm8750ScmStatus s = smc_quirk(scm, get_wq_ctx, regs, r, 0, r->calls + Sm8750ScmFastMaxCalls);
        if (s || regs[0]) {
            bump(&scm->wq_errors);
            if (!s)
                __atomic_store_n(&scm->wq_last_x0, (int64_t)regs[0], __ATOMIC_RELAXED);
            return s == Sm8750ScmIoError;
        }
        note_wake(scm, (uint32_t)regs[1], (uint32_t)regs[2]);
        if (!(uint32_t)regs[3])             /* more_pending */
            return 0;
    }
    return 0;
}

/* Sleep until the wait-queue context we were parked on has been woken (Linux
 * qcom_scm_wait_for_wq_completion), by the interrupt handler or by polling GET_WQ_CTX ourselves. With the
 * interrupt attached we poll only once the wait is Sm8750ScmWaitqIrqGraceUs old: an attach that succeeded
 * does not prove that INTID 994 is delivered, and a lost edge is never repeated. GET_WQ_CTX from both sides
 * is safe: every wake it reports is counted once, by whoever fetched it, also in another Sm8750Scm (all_wakes). */
static Sm8750ScmStatus wait_wq(Sm8750Scm *scm, uint32_t context, const uint32_t seen[Sm8750ScmWaitqContexts],
                               Sm8750SmcResult *r, uint64_t deadline)
{
    const Sm8750ScmOps *ops = scm->ops;
    const int interrupt = load32(&scm->irq_attached) && ops->wait;
    const uint64_t start = ops->now_us(ops->cookie);
    int poll = !interrupt;
    for (;;) {
        if (load32(&all_wakes[context]) != seen[context])
            return Sm8750ScmOk;
        if (!poll && ops->now_us(ops->cookie) - start >= Sm8750ScmWaitqIrqGraceUs) {
            poll = 1;
            scm->irq_fallbacks++;
        }
        if (poll) {
            scm->polls++;
            if (r->calls >= Sm8750ScmMaxCalls)
                return Sm8750ScmTimeout;
            if (drain_wq(scm, r))
                return Sm8750ScmIoError;
            if (load32(&all_wakes[context]) != seen[context])
                return Sm8750ScmOk;
        }
        const uint64_t now = ops->now_us(ops->cookie);
        if (now >= deadline)
            return Sm8750ScmTimeout;
        const uint32_t slice = deadline - now < Sm8750ScmWaitqPollUs ? (uint32_t)(deadline - now) : Sm8750ScmWaitqPollUs;
        if (interrupt)
            ops->wait(ops->cookie, scm->wakes, slice);
        else
            ops->sleep_us(ops->cookie, slice);
    }
}

/* One locked attempt (Linux __scm_smc_do_quirk_handle_waitq): the request, its INTERRUPTED
 * continuations, and WAITQ_SLEEP -> wait -> WAITQ_RESUME(call context) until a final status. */
static Sm8750ScmStatus attempt(Sm8750Scm *scm, const uint64_t request[8], Sm8750SmcResult *r, uint64_t deadline)
{
    uint64_t current[8], regs[8];
    uint32_t seen[Sm8750ScmWaitqContexts];
    for (unsigned i = 0; i < 8; i++)
        current[i] = request[i];
    for (;;) {
        for (unsigned i = 0; i < Sm8750ScmWaitqContexts; i++)
            seen[i] = load32(&all_wakes[i]);
        Sm8750ScmStatus s = smc_quirk(scm, current, regs, r, deadline, Sm8750ScmMaxCalls);
        if (s)
            return s;
        r->x0 = (int64_t)regs[0];
        r->x1 = regs[1];
        r->x2 = regs[2];
        r->x3 = regs[3];
        if (r->x0 != Sm8750ScmX0WaitqSleep)
            return Sm8750ScmOk;
        r->waitq++;
        r->wq_ctx = (uint32_t)regs[1];
        r->call_ctx = (uint32_t)regs[2];
        if (r->wq_ctx >= Sm8750ScmWaitqContexts)
            return Sm8750ScmWaitqError;
        if ((s = wait_wq(scm, r->wq_ctx, seen, r, deadline)))
            return s;
        const uint64_t resume[8] = {SM8750_SCM_WAITQ_RESUME, SM8750_SCM_ARGS(1, 0, 0, 0, 0), r->call_ctx};
        for (unsigned i = 0; i < 8; i++)
            current[i] = resume[i];
    }
}

static void record(Sm8750Scm *scm, const Sm8750SmcResult *r)
{
    lock(scm);
    scm->requests++;
    scm->smcs += r->calls;
    scm->last = *r;
    scm->history[scm->history_count % Sm8750ScmHistoryDepth] = *r;
    scm->history_count++;
    unlock(scm);
}

/* Linux __scm_smc_call: "(long)a0 ? qcom_scm_remap_error(a0) : 0" with the remap taking an int, and the PAS
 * helpers' "ret ? : res.result[0]" returned as an int. So a nonzero x0 is an error whose code is x0[31:0]
 * (a status TZ wrote as a 32-bit register still maps to -EOPNOTSUPP), and a PAS result is x1[31:0]. */
static Sm8750ScmStatus judge(const Sm8750SmcResult *r, Policy policy)
{
    if (r->x0 == Sm8750ScmX0Ok)
        return policy == NeedX0AndX1 && (uint32_t)r->x1 ? Sm8750ScmResultError : Sm8750ScmOk;
    const int32_t code = (int32_t)(uint32_t)r->x0;
    if (policy == NeedX0OrUnsupported && code == Sm8750ScmX0NotSupported)
        return Sm8750ScmOk;
    return code == Sm8750ScmX0Busy ? Sm8750ScmBusy : Sm8750ScmError;
}

/* Linux __scm_smc_do: locked attempts; EBUSY sleeps 30 ms outside the lock and retries, 20 times. */
static Sm8750ScmStatus request(Sm8750Scm *scm, uint32_t fid, uint32_t arginfo, const uint64_t args[4],
                               Sm8750SmcResult *out, Policy policy)
{
    Sm8750SmcResult local, *r = out ? out : &local;
    const unsigned count = arginfo & 0xf;
    *r = (Sm8750SmcResult){.fid = fid, .arginfo = arginfo};
    if (!scm || !ops_valid(scm->ops) || (fid & CALL_FAST) || !(fid & CALL_SMC64) || count > 4 || (count && !args)) {
        r->status = Sm8750ScmArgument;
        return Sm8750ScmArgument;
    }
    for (unsigned i = 0; i < count; i++)
        r->args[i] = args[i];
    const Sm8750ScmOps *ops = scm->ops;
    const uint64_t start = ops->now_us(ops->cookie);
    const uint64_t deadline = start + (scm->budget_us ? scm->budget_us : (uint32_t)Sm8750ScmDefaultBudgetUs);
    const uint64_t req[8] = {fid, arginfo, r->args[0], r->args[1], r->args[2], r->args[3], 0, 0};
    Sm8750ScmStatus s;
    for (;;) {
        lock(scm);
        s = attempt(scm, req, r, deadline);
        unlock(scm);
        if (s || r->x0 != Sm8750ScmX0Busy)
            break;
        if (r->busy >= Sm8750ScmBusyRetries || ops->now_us(ops->cookie) + Sm8750ScmBusySleepUs > deadline)
            break;
        r->busy++;
        ops->sleep_us(ops->cookie, Sm8750ScmBusySleepUs);
    }
    if (!s)
        s = judge(r, policy);
    const uint64_t elapsed = ops->now_us(ops->cookie) - start;
    r->elapsed_us = elapsed > UINT32_MAX ? UINT32_MAX : (uint32_t)elapsed;
    r->status = (int32_t)s;
    record(scm, r);
    return s;
}

void Sm8750ScmInit(Sm8750Scm *scm, const Sm8750ScmOps *ops)
{
    if (!scm)
        return;
    *scm = (Sm8750Scm){0};
    scm->ops = ops;
    scm->budget_us = Sm8750ScmDefaultBudgetUs;
}

void Sm8750ScmSetIrqAttached(Sm8750Scm *scm, int attached)
{
    if (scm)
        __atomic_store_n(&scm->irq_attached, attached ? 1u : 0u, __ATOMIC_RELEASE);
}

Sm8750ScmStatus Sm8750ScmCall(Sm8750Scm *scm, uint32_t fid, uint32_t arginfo, const uint64_t args[4],
                              Sm8750SmcResult *out)
{
    return request(scm, fid, arginfo, args, out, NeedX0);
}

Sm8750ScmStatus Sm8750ScmFastCall(Sm8750Scm *scm, uint32_t fid, uint32_t arginfo, const uint64_t args[4],
                                  Sm8750SmcResult *out)
{
    Sm8750SmcResult local, *r = out ? out : &local;
    const unsigned count = arginfo & 0xf;
    uint64_t regs[8];
    *r = (Sm8750SmcResult){.fid = fid, .arginfo = arginfo};
    if (!scm || !scm->ops || !scm->ops->smc || !(fid & CALL_FAST) || !(fid & CALL_SMC64) || count > 4 || (count && !args)) {
        r->status = Sm8750ScmArgument;
        return Sm8750ScmArgument;
    }
    for (unsigned i = 0; i < count; i++)
        r->args[i] = args[i];
    const uint64_t req[8] = {fid, arginfo, r->args[0], r->args[1], r->args[2], r->args[3], 0, 0};
    Sm8750ScmStatus s = smc_quirk(scm, req, regs, r, 0, Sm8750ScmFastMaxCalls);
    if (!s) {
        r->x0 = (int64_t)regs[0];
        r->x1 = regs[1];
        r->x2 = regs[2];
        r->x3 = regs[3];
        s = r->x0 == Sm8750ScmX0WaitqSleep ? Sm8750ScmWaitqError : judge(r, NeedX0);
    }
    r->status = (int32_t)s;
    return s;
}

Sm8750ScmStatus Sm8750ScmIsAvailable(Sm8750Scm *scm, uint32_t svc, uint32_t cmd, int *available, Sm8750SmcResult *out)
{
    Sm8750SmcResult local, *r = out ? out : &local;
    /* SCM_SMC_FNID(svc, cmd) | ARM_SMCCC_OWNER_SIP << ARM_SMCCC_OWNER_SHIFT */
    const uint64_t args[4] = {0x02000000u | (svc & 0xffu) << 8 | (cmd & 0xffu)};
    if (available)
        *available = 0;
    const Sm8750ScmStatus s = request(scm, SM8750_SCM_IS_CALL_AVAIL, SM8750_SCM_ARGS(1, 0, 0, 0, 0), args, r, NeedX0);
    if (!s && available)
        *available = r->x1 != 0;
    return s;
}

Sm8750ScmStatus Sm8750ScmProbeGpu(Sm8750Scm *scm, uint32_t *mask)
{
    static const struct {
        uint8_t svc, cmd;
        uint32_t bit;
    } probes[] = {
        {Sm8750ScmSvcGpu, Sm8750ScmGpuInitRegsCmd, Sm8750ScmHasGpuInitRegs},
        {Sm8750ScmSvcMp, Sm8750ScmCpSmmuApertureCmd, Sm8750ScmHasCpAperture},
        {Sm8750ScmSvcPil, Sm8750ScmPasIsSupportedCmd, Sm8750ScmHasPasIsSupported},
    };
    Sm8750ScmStatus first = Sm8750ScmOk;
    uint32_t found = 0;
    for (size_t i = 0; i < sizeof(probes) / sizeof(probes[0]); i++) {
        int available = 0;
        const Sm8750ScmStatus s = Sm8750ScmIsAvailable(scm, probes[i].svc, probes[i].cmd, &available, NULL);
        if (s && !first)
            first = s;
        if (available)
            found |= probes[i].bit;
    }
    if (!first)
        found |= Sm8750ScmProbed;           /* every probe got an answer */
    if (scm)
        scm->available = found;
    if (mask)
        *mask = found;
    return first;
}

Sm8750ScmStatus Sm8750ScmWaitqInfo(Sm8750Scm *scm, uint32_t *queues, uint32_t *intid, Sm8750SmcResult *out)
{
    Sm8750SmcResult local, *r = out ? out : &local;
    const Sm8750ScmStatus s = Sm8750ScmFastCall(scm, SM8750_SCM_WAITQ_GET_INFO, 0, NULL, r);
    if (!s) {
        if (queues)
            *queues = (uint32_t)(r->x1 & 0xff);
        if (intid)
            *intid = (uint32_t)(r->x2 & 0xffff);
    }
    return s;
}

Sm8750ScmStatus Sm8750ScmGpuInitRegs(Sm8750Scm *scm, uint32_t gpu_req, Sm8750SmcResult *out)
{
    const uint64_t args[4] = {gpu_req};
    return request(scm, SM8750_SCM_GPU_INIT_REGS, SM8750_SCM_ARGS(1, 0, 0, 0, 0), args, out, NeedX0OrUnsupported);
}

Sm8750ScmStatus Sm8750ScmSetGpuSmmuAperture(Sm8750Scm *scm, uint32_t context_bank, Sm8750SmcResult *out)
{
    const uint64_t args[4] = {0xffff0000u | (context_bank & 0xffu), 0xffffffffu, 0xffffffffu, 0xffffffffu};
    return request(scm, SM8750_SCM_CP_SMMU_APERTURE, SM8750_SCM_ARGS(4, 0, 0, 0, 0), args, out, NeedX0);
}

Sm8750ScmStatus Sm8750ScmPasIsSupported(Sm8750Scm *scm, uint32_t pas_id, int *supported, Sm8750SmcResult *out)
{
    Sm8750SmcResult local, *r = out ? out : &local;
    const uint64_t args[4] = {pas_id};
    if (supported)
        *supported = 0;
    const Sm8750ScmStatus s = request(scm, SM8750_SCM_PAS_IS_SUPPORTED, SM8750_SCM_ARGS(1, 0, 0, 0, 0), args, r, NeedX0);
    if (!s && supported)
        *supported = r->x1 != 0;
    return s;
}

Sm8750ScmStatus Sm8750ScmPasInitImage(Sm8750Scm *scm, uint32_t pas_id, uint64_t metadata_phys, Sm8750SmcResult *out)
{
    /* The metadata must be physically contiguous and 4 KiB aligned (TZ puts an XPU over it). */
    if (!metadata_phys || (metadata_phys & 0xfff)) {
        if (out)
            *out = (Sm8750SmcResult){.fid = SM8750_SCM_PAS_INIT_IMAGE, .status = Sm8750ScmArgument};
        return Sm8750ScmArgument;
    }
    const uint64_t args[4] = {pas_id, metadata_phys};
    return request(scm, SM8750_SCM_PAS_INIT_IMAGE, SM8750_SCM_ARGS(2, Sm8750ScmVal, Sm8750ScmRw, 0, 0), args, out,
                   NeedX0AndX1);
}

Sm8750ScmStatus Sm8750ScmPasMemSetup(Sm8750Scm *scm, uint32_t pas_id, uint64_t phys, uint64_t bytes,
                                     Sm8750SmcResult *out)
{
    if (!phys || !bytes || (phys & 0xfff)) {
        if (out)
            *out = (Sm8750SmcResult){.fid = SM8750_SCM_PAS_MEM_SETUP, .status = Sm8750ScmArgument};
        return Sm8750ScmArgument;
    }
    const uint64_t args[4] = {pas_id, phys, bytes};
    return request(scm, SM8750_SCM_PAS_MEM_SETUP, SM8750_SCM_ARGS(3, 0, 0, 0, 0), args, out, NeedX0AndX1);
}

Sm8750ScmStatus Sm8750ScmPasAuthAndReset(Sm8750Scm *scm, uint32_t pas_id, Sm8750SmcResult *out)
{
    const uint64_t args[4] = {pas_id};
    return request(scm, SM8750_SCM_PAS_AUTH_AND_RESET, SM8750_SCM_ARGS(1, 0, 0, 0, 0), args, out, NeedX0AndX1);
}

Sm8750ScmStatus Sm8750ScmPasSetRemoteState(Sm8750Scm *scm, uint32_t state, uint32_t pas_id, Sm8750SmcResult *out)
{
    /* qcom_scm_pas_set_remote_state: QCOM_SCM_ARGS(2), args {state, id}, "ret ? : res.result[0]". */
    const uint64_t args[4] = {state, pas_id};
    return request(scm, SM8750_SCM_SET_REMOTE_STATE, SM8750_SCM_ARGS(2, 0, 0, 0, 0), args, out, NeedX0AndX1);
}

void Sm8750ScmWaitqIrq(void *context)
{
    Sm8750Scm *scm = (Sm8750Scm *)context;
    Sm8750SmcResult scratch = {0};
    if (!scm || !scm->ops || !scm->ops->smc)
        return;
    bump(&scm->irqs);
    (void)drain_wq(scm, &scratch);
    if (scm->ops->wake)
        scm->ops->wake(scm->ops->cookie, scm->wakes);
}

#if defined(__aarch64__)
int Sm8750ScmSmcInstruction(void *cookie, uint64_t regs[8])
{
    register uint64_t x0 __asm__("x0") = regs[0];
    register uint64_t x1 __asm__("x1") = regs[1];
    register uint64_t x2 __asm__("x2") = regs[2];
    register uint64_t x3 __asm__("x3") = regs[3];
    register uint64_t x4 __asm__("x4") = regs[4];
    register uint64_t x5 __asm__("x5") = regs[5];
    register uint64_t x6 __asm__("x6") = regs[6];
    register uint64_t x7 __asm__("x7") = regs[7];
    (void)cookie;
    __asm__ volatile("smc #0"
                     : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5), "+r"(x6), "+r"(x7)
                     :
                     : "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "memory");
    regs[0] = x0;
    regs[1] = x1;
    regs[2] = x2;
    regs[3] = x3;
    regs[4] = x4;
    regs[5] = x5;
    regs[6] = x6;
    regs[7] = x7;
    return 0;
}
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
/* Native4K header inlined. */
#define PAGE_BYTES UINT64_C(4096)
#define ADDRESS_MASK UINT64_C(0x0000fffffffff000)

static ArmSmmu4KStatus build_region(const ArmSmmu4KConfig *config,
    const ArmSmmu4KRange *ranges, size_t range_count, uint64_t *tables,
    size_t capacity, ArmSmmu4KResult *result, unsigned upper)
{
    if (!result) return ArmSmmu4KArgument;
    result->root_physical = result->mair = 0;
    result->table_pages = result->leaf_pages = result->start_level = 0;
    result->upper_region = 0;
    if (!config || !ranges || !range_count || !tables || !capacity ||
        capacity > SIZE_MAX / PAGE_BYTES || range_count > SIZE_MAX / sizeof(*ranges) ||
        config->input_bits < 32 || config->input_bits > 48 ||
        !(config->output_bits == 32 || config->output_bits == 36 || config->output_bits == 40 ||
          config->output_bits == 42 || config->output_bits == 44 || config->output_bits == 48) ||
        !config->leaf_budget || config->leaf_budget > (SIZE_MAX - 1) / 3 ||
        ((uintptr_t)tables & 7)) return ArmSmmu4KArgument;
    if (range_count > config->leaf_budget) return ArmSmmu4KBudget;
    uint64_t input_limit = UINT64_C(1) << config->input_bits;
    uint64_t output_limit = UINT64_C(1) << config->output_bits;
    uint64_t pool_bytes = (uint64_t)capacity * PAGE_BYTES;
    uint64_t pool = config->table_physical;
    if ((pool & 4095) || pool >= output_limit || pool_bytes > output_limit - pool)
        return ArmSmmu4KBadRange;
    size_t leaves = 0;
    uint64_t previous_end = 0;
    for (size_t i = 0; i < range_count; ++i) {
        const ArmSmmu4KRange *r = &ranges[i];
        if (!r->bytes || ((r->iova | r->physical | r->bytes) & 4095) ||
            (!(r->permissions & ArmSmmu4KRead) || (r->permissions & ~15u)) || r->writeback > 1 || (r->shareability != 2 && r->shareability != 3) ||
            r->physical >= output_limit || r->bytes > output_limit - r->physical)
            return ArmSmmu4KBadRange;
        if (upper ? (r->iova < UINT64_MAX-input_limit+1 || r->bytes-1 > UINT64_MAX-r->iova) :
                    (r->iova >= input_limit || r->bytes > input_limit-r->iova))
            return ArmSmmu4KBadRange;
        if (i && r->iova <= previous_end) return ArmSmmu4KOverlap;
        previous_end = r->iova + (r->bytes-1);
        if (r->physical < pool + pool_bytes && pool < r->physical + r->bytes)
            return ArmSmmu4KOverlap;
        for (size_t j = 0; j < i; ++j) {
            if ((r->writeback != ranges[j].writeback || r->shareability != ranges[j].shareability || ((r->permissions ^ ranges[j].permissions) & ArmSmmu4KPrivileged)) && r->physical < ranges[j].physical + ranges[j].bytes &&
                ranges[j].physical < r->physical + r->bytes) return ArmSmmu4KOverlap;
        }
        uint64_t pages = r->bytes / PAGE_BYTES;
        if (pages > config->leaf_budget - leaves) return ArmSmmu4KBudget;
        leaves += (size_t)pages;
    }
    /* Each range has at least one leaf, so the validated leaf budget also
     * bounds the range/alias loops. Sorted IOVAs make prefix counting exact. */
    unsigned levels = (config->input_bits - 12 + 8) / 9;
    unsigned start = 4 - levels;
    size_t required = 1;
    uint64_t last[3] = {UINT64_MAX, UINT64_MAX, UINT64_MAX};
    for (size_t i = 0; i < range_count; ++i) {
        for (uint64_t offset = 0; offset < ranges[i].bytes; offset += PAGE_BYTES) {
            uint64_t va = ranges[i].iova + offset;
            for (unsigned level = start; level < 3; ++level) {
                uint64_t prefix = va >> (39 - 9 * level);
                if (prefix != last[level]) { ++required; last[level] = prefix; }
            }
        }
    }
    if (required > capacity) return ArmSmmu4KCapacity;
    for (size_t i = 0; i < required * 512; ++i) tables[i] = 0;
    size_t next = 1;
    for (size_t i = 0; i < range_count; ++i) {
        const ArmSmmu4KRange *r = &ranges[i];
        uint64_t attributes = (1u << 11) | (1u << 10) | 3;
        if (!(r->permissions & ArmSmmu4KExecute)) attributes |= UINT64_C(3) << 53;
        if (!(r->permissions & ArmSmmu4KPrivileged)) attributes |= 1u << 6;
        if (!(r->permissions & ArmSmmu4KWrite)) attributes |= 1u << 7;
        attributes |= (uint64_t)r->shareability << 8;
        if (r->writeback) attributes |= 1u << 2;
        for (uint64_t offset = 0; offset < r->bytes; offset += PAGE_BYTES) {
            uint64_t va = r->iova + offset;
            size_t table = 0;
            for (unsigned level = start; level < 3; ++level) {
                unsigned shift = 39-9*level;
                unsigned width = level==start ? config->input_bits-shift : 9;
                size_t slot = table * 512 + ((va >> shift) & ((1u<<width)-1));
                if (!tables[slot]) tables[slot] = (pool + PAGE_BYTES * next++) | 3;
                table = (size_t)(((tables[slot] & ADDRESS_MASK) - pool) / PAGE_BYTES);
            }
            tables[table * 512 + ((va >> 12) & 511)] = (r->physical + offset) | attributes;
        }
    }
    result->root_physical = pool;
    result->mair = 0xff44;
    result->table_pages = required;
    result->leaf_pages = leaves;
    result->start_level = start;
    result->upper_region = upper;
    return ArmSmmu4KSuccess;
}

ArmSmmu4KStatus ArmSmmu4KBuild(const ArmSmmu4KConfig *config,
    const ArmSmmu4KRange *ranges, size_t range_count, uint64_t *tables,
    size_t capacity, ArmSmmu4KResult *result)
{
    return build_region(config,ranges,range_count,tables,capacity,result,0);
}

ArmSmmu4KStatus ArmSmmu4KBuildUpper(const ArmSmmu4KConfig *config,
    const ArmSmmu4KRange *ranges, size_t range_count, uint64_t *tables,
    size_t capacity, ArmSmmu4KResult *result)
{
    return build_region(config,ranges,range_count,tables,capacity,result,1);
}


/* SPDX-License-Identifier: MIT */
/* Context header inlined. */
static int width_code(unsigned bits)
{
    switch(bits) {case 32:return 0;case 36:return 1;case 40:return 2;
        case 42:return 3;case 44:return 4;case 48:return 5;default:return -1;}
}
static unsigned width_bits(unsigned code)
{
    switch(code) {case 0:return 32;case 1:return 36;case 2:return 40;
        case 3:return 42;case 4:return 44;case 5:return 48;default:return 0;}
}
static int region_valid(const ArmSmmu4KConfig *c,const ArmSmmu4KResult *r,unsigned upper)
{
    if(!c || !r)return !c && !r;
    if(c->input_bits<32 || c->input_bits>48 || width_code(c->output_bits)<0 ||
        (c->table_physical&4095) || r->root_physical!=c->table_physical ||
        r->mair!=0xff44 || r->upper_region!=upper || !r->table_pages ||
        r->leaf_pages>c->leaf_budget || r->table_pages>UINT64_MAX/4096 ||
        r->start_level!=4-(c->input_bits-12+8)/9)return 0;
    uint64_t limit=UINT64_C(1)<<c->output_bits;
    return r->root_physical<limit && (uint64_t)r->table_pages*4096<=limit-r->root_physical;
}
ArmSmmu4KStatus ArmSmmu4KEncodeContext(const ArmSmmu4KContextConfig *c,
    ArmSmmu4KContextImage *out)
{
    if(!out)return ArmSmmu4KArgument;
    out->cbar=out->cba2r=out->tcr=out->tcr2=out->mair0=out->mair1=out->sctlr=0;
    out->reserved_zero=0;
    out->ttbr0=out->ttbr1=0;
    if(!c || (!c->lower && !c->upper) || c->asid>65535 || c->coherent_walk>1 ||
        c->stall_on_fault>1 || c->continue_after_fault>1 ||
        !region_valid(c->lower,c->lower_tables,0) || !region_valid(c->upper,c->upper_tables,1))return ArmSmmu4KArgument;
    unsigned va=width_bits((c->id2>>8)&15),pa=width_bits((c->id2>>4)&15);
    if(!(c->id0&(UINT32_C(1)<<30)) || !(c->id2&(1u<<12)) || !va || !pa)return ArmSmmu4KUnsupported;
    const ArmSmmu4KConfig *basis=c->lower?c->lower:c->upper;
    if(basis->output_bits>pa || (c->lower && c->lower->input_bits>va) ||
        (c->upper && (c->upper->input_bits>va || c->upper->output_bits!=basis->output_bits)))return ArmSmmu4KUnsupported;
    if(c->lower && c->upper) {
        const ArmSmmu4KResult *a=c->lower_tables,*b=c->upper_tables;
        if(a->root_physical<b->root_physical+(uint64_t)b->table_pages*4096 &&
           b->root_physical<a->root_physical+(uint64_t)a->table_pages*4096)return ArmSmmu4KOverlap;
    }
    ArmSmmu4KContextImage v;
    v.cbar=0x1f300; /* Stage1 translation, stage2 bypass; weakest bypass attrs. */
    v.cba2r=1;      /* AArch64. No stage2 VMID or guest translation. */
    v.tcr=UINT32_C(2)<<30; /* TG1=4K, TG0=4K. */
    unsigned walk=c->coherent_walk?0x3500:0x2000;
    if(c->lower)v.tcr|=walk|(64-c->lower->input_bits);
    else v.tcr|=1u<<7; /* EPD0 */
    if(c->upper)v.tcr|=(walk|(64-c->upper->input_bits))<<16;
    else v.tcr|=1u<<23; /* EPD1 */
    v.tcr2=(7u<<15)|(1u<<4)|(unsigned)width_code(basis->output_bits);
    v.ttbr0=(uint64_t)c->asid<<48;v.ttbr1=v.ttbr0;
    if(c->lower)v.ttbr0|=c->lower_tables->root_physical;
    if(c->upper)v.ttbr1|=c->upper_tables->root_physical;
    v.mair0=0xff44;v.mair1=0;
    v.sctlr=0x1067|(c->stall_on_fault<<7)|(c->continue_after_fault<<8);
    v.reserved_zero=0;
    *out=v;
    return ArmSmmu4KSuccess;
}
ArmSmmu4KStatus ArmSmmu4KValidateContextReadback(const ArmSmmu4KContextConfig *c,
    const ArmSmmu4KContextImage *observed)
{
    if(!observed)return ArmSmmu4KArgument;
    ArmSmmu4KContextImage expected;
    ArmSmmu4KStatus status=ArmSmmu4KEncodeContext(c,&expected);
    if(status!=ArmSmmu4KSuccess)return status;
    /* TCR2.TBI0/TBI1 (bits 5/6, top-byte ignore) are written 0 but may read 1: the sheng Adreno MMU-500 reads
     * 0x38071 for 0x38011 (int-008). Linux neither sets nor reads them back. With a 48-bit upstream bus the top
     * byte of a device address is zero, so ignoring it changes no translation. Only 0 -> 1 is accepted here. */
    const uint32_t tbi_set=observed->tcr2&~expected.tcr2&UINT32_C(0x60);
    /* SCTLR.ASIDPNE (bit 12) is written 1 but may read 0: the same SMMU reads 0x167 for 0x1167 (int-009). Linux
     * writes it and never reads it back. A shared ASID namespace is safe because every bank's ASID is the
     * caller's exclusive lease. Only 1 -> 0 is accepted. */
    const uint32_t asidpne_clear=expected.sctlr&~observed->sctlr&UINT32_C(0x1000);
    if(expected.cbar!=observed->cbar || expected.cba2r!=observed->cba2r ||
        expected.tcr!=observed->tcr || ((expected.tcr2^observed->tcr2)&~tbi_set) ||
        expected.mair0!=observed->mair0 || expected.mair1!=observed->mair1 ||
        ((expected.sctlr^observed->sctlr)&~asidpne_clear) || observed->reserved_zero || expected.ttbr0!=observed->ttbr0 ||
        expected.ttbr1!=observed->ttbr1)return ArmSmmu4KStateMismatch;
    return ArmSmmu4KSuccess;
}
