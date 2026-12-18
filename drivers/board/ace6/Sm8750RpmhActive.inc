/* SPDX-License-Identifier: MIT */
/* ACTIVE TCS and ARC level selection from Adreno830 1a1321056ffc5428ae925f4680093718b46ca7c2.
 * Uses the common CMD DB types and takes ownership in the caller. */

typedef struct Sm8750RpmhIo {
    void *context;
    uint32_t (*read)(void *context, uint32_t offset);
    void (*write)(void *context, uint32_t offset, uint32_t value);
    void (*delay)(void *context, unsigned microseconds);
} Sm8750RpmhIo;

enum {
    Sm8750RpmhIoError = -5,
    Sm8750RpmhBusy = -16,
    Sm8750RpmhRange = -34,
    Sm8750RpmhUnsupported = -95,
    Sm8750RpmhTimeout = -110,
    Sm8750RpmhMaxCommands = 16,
    /* apps RSC DRV-2 (DT apps_rsc_drv2: tcs-offset 0xd00, tcs-distance 0x2a0, tcs-config <2 3> first) */
    Sm8750RpmhTcsBase = 0xd00,              /* IRQ_ENABLE +0, IRQ_STATUS +4, IRQ_CLEAR +8 */
    Sm8750RpmhTcsStride = 0x2a0,
    Sm8750RpmhActiveTcs = 3,                /* TCS 0..2 */
    Sm8750RpmhMsgIdWrite = 0x00010108,      /* write, response required, 4 bytes */
    Sm8750RpmhCmdComplete = 0x00010100,     /* CMD_STATUS issued | completed */
    Sm8750RpmhAmcEnable = 0x00010000,
    Sm8750RpmhAmcTrigger = 0x01000000,
    Sm8750RpmhPollUs = 1000,
    Sm8750RpmhPolls = 2000,
    Sm8750RpmhReadbackTries = 100,          /* 1 us apart */
};

typedef struct Sm8750RpmhCmd {
    uint32_t addr, data;
} Sm8750RpmhCmd;

typedef enum {
    Sm8750RpmhStepNone,
    Sm8750RpmhStepLock,
    Sm8750RpmhStepHardware,
    Sm8750RpmhStepSelect,
    Sm8750RpmhStepIrqMask,
    Sm8750RpmhStepProgram,
    Sm8750RpmhStepTrigger,
    Sm8750RpmhStepPoll,
    Sm8750RpmhStepCleanup,
    Sm8750RpmhStepDone,
} Sm8750RpmhStep;

/* Evidence of one TCS transaction for the status block ("TCS <slot> st<status> c<cmd0> ..."). */
typedef struct Sm8750RpmhResult {
    uint32_t hardware;                      /* DRV-2 +0x00: version major in [23:16] */
    uint32_t tcs;                           /* ACTIVE TCS used, 0xffffffff when none was claimed */
    uint32_t status;                        /* last TCS STATUS read (1 = idle) */
    uint32_t command[Sm8750RpmhMaxCommands];/* CMD_STATUS per command at the last poll */
    uint32_t config;                        /* DRV-2 +0x0c: NTCS [17:12], NCMD [31:27] */
    uint32_t busy;                          /* ACTIVE TCSes found not idle, bit n = TCS n */
    uint32_t irq_enable;                    /* IRQ_ENABLE before the request */
    uint32_t irq_status;                    /* IRQ_STATUS at completion */
    uint32_t polls;                         /* 1 ms completion polls */
    uint32_t lock_waits;                    /* 10 us waits for the DRV-2 lock */
    uint32_t step;                          /* Sm8750RpmhStep reached, or where it failed */
    uint32_t reg, value, expect;            /* failed read-back: register, value read, value written */
} Sm8750RpmhResult;

/* DRV-2 registers outside the TCSes */
enum {
    RscId = 0x00,                           /* version major [23:16] */
    RscConfig = 0x0c,                       /* DRV_PRNT_CHLD_CONFIG: NTCS of DRV n at [6n+5:6n], NCMD [31:27] */
    RscIrqEnable = Sm8750RpmhTcsBase + 0x0,
    RscIrqStatus = Sm8750RpmhTcsBase + 0x4,
    RscIrqClear = Sm8750RpmhTcsBase + 0x8,
    RscDrvId = 2,
};

static int arc_usable(const Sm8750RpmhArc *arc)
{
    return arc && arc->present && arc->count && arc->count <= Sm8750RpmhArcMaxLevels;
}

static int Sm8750RpmhArcTop(const Sm8750RpmhArc *arc, uint32_t *hlvl)
{
    uint32_t top = 0;
    if (!arc_usable(arc) || !hlvl)
        return Sm8750RpmhArgument;
    for (uint32_t h = 1; h < arc->count; h++)
        if (arc->vlvl[h] > arc->vlvl[top])
            top = h;
    if (!arc->vlvl[top])
        return Sm8750RpmhRange;
    *hlvl = top;
    return Sm8750RpmhOk;
}

/* --- ACTIVE TCS --------------------------------------------------------------------------- */

typedef struct {
    uint32_t wait, control, status, enable, msgid, stride;
} Layout;

typedef struct {
    const Sm8750RpmhIo *io;
    Sm8750RpmhResult *result;
} Ctx;

static uint32_t rd(Ctx *c, uint32_t reg)
{
    return c->io->read(c->io->context, reg);
}

static void wr(Ctx *c, uint32_t reg, uint32_t value)
{
    c->io->write(c->io->context, reg, value);
}

/* Write and wait until it reads back, as Linux write_tcs_reg_sync and the SoC kit do. */
static int wr_checked(Ctx *c, uint32_t reg, uint32_t value)
{
    uint32_t seen = 0;
    wr(c, reg, value);
    for (unsigned i = 0; i < Sm8750RpmhReadbackTries; i++) {
        seen = rd(c, reg);
        if (seen == value)
            return Sm8750RpmhOk;
        c->io->delay(c->io->context, 1);
    }
    c->result->reg = reg;
    c->result->value = seen;
    c->result->expect = value;
    return Sm8750RpmhIoError;
}

/* Values the RPMh accelerators accept from the apps DRV, as the PKX110-tested vote() checks them. */
static int command_ok(const Sm8750RpmhCmd *cmd)
{
    if (!cmd->addr || (cmd->addr & 3))
        return 0;
    switch (cmd->addr >> 16) {
    case Sm8750CmdDbSlaveArc:
        return cmd->data <= 0xff;
    case Sm8750CmdDbSlaveVrm:
        return cmd->data < 0x2000;
    case Sm8750CmdDbSlaveBcm:
        return !(cmd->data & 0x90000000u);
    default:
        return 0;
    }
}

static int transact(Ctx *c, const Sm8750RpmhCmd *cmds, unsigned n, uint32_t wait_mask)
{
    Sm8750RpmhResult *r = c->result;
    r->step = Sm8750RpmhStepHardware;
    r->hardware = rd(c, RscId);
    r->config = rd(c, RscConfig);
    uint32_t major = (r->hardware >> 16) & 0xff, ntcs = (r->config >> (6 * RscDrvId)) & 0x3f;
    uint32_t ncmd = (r->config >> 27) & 0x1f;
    if ((major != 2 && major != 3) || ntcs < 3 || ntcs > 16 || ncmd < 3 || ncmd > 16 || n > ncmd)
        return Sm8750RpmhUnsupported;
    /* Linux rpmh_rsc_reg_offset_ver_2_7 / _ver_3_0 */
    const Layout l = major == 2 ? (Layout){0x10, 0x14, 0x18, 0x1c, 0x30, 20} : (Layout){0x20, 0x24, 0x28, 0x2c, 0x34, 24};

    r->step = Sm8750RpmhStepSelect;
    uint32_t slot;
    for (slot = 0; slot < Sm8750RpmhActiveTcs; slot++) {
        uint32_t b = Sm8750RpmhTcsBase + slot * Sm8750RpmhTcsStride;
        if (rd(c, b + l.control) || rd(c, b + l.enable) || rd(c, b + l.wait) || (rd(c, RscIrqStatus) & (1u << slot)) ||
            rd(c, b + l.status) != 1) {
            r->busy |= 1u << slot;
            continue;
        }
        break;
    }
    if (slot == Sm8750RpmhActiveTcs)
        return Sm8750RpmhBusy;
    r->tcs = slot;
    const uint32_t base = Sm8750RpmhTcsBase + slot * Sm8750RpmhTcsStride, bit = 1u << slot;
    const uint32_t all = (1u << n) - 1;

    r->step = Sm8750RpmhStepIrqMask;
    const uint32_t irq = r->irq_enable = rd(c, RscIrqEnable);
    int rc = wr_checked(c, RscIrqEnable, irq & ~bit);
    if (rc)
        return rc;

    r->step = Sm8750RpmhStepProgram;
    for (unsigned i = 0; !rc && i < n; i++) {
        uint32_t at = base + l.msgid + i * l.stride;
        rc = wr_checked(c, at, Sm8750RpmhMsgIdWrite);
        if (!rc)
            rc = wr_checked(c, at + 4, cmds[i].addr);
        if (!rc)
            rc = wr_checked(c, at + 8, cmds[i].data);
    }
    if (!rc)
        rc = wr_checked(c, base + l.wait, wait_mask);
    if (!rc)
        rc = wr_checked(c, base + l.enable, all);
    if (!rc)
        rc = wr_checked(c, base + l.control, Sm8750RpmhAmcEnable);
    if (!rc) {
        r->step = Sm8750RpmhStepTrigger;
        wr(c, base + l.control, Sm8750RpmhAmcEnable | Sm8750RpmhAmcTrigger);
        r->step = Sm8750RpmhStepPoll;
        rc = Sm8750RpmhTimeout;
        for (uint32_t p = 0; p < Sm8750RpmhPolls; p++) {
            c->io->delay(c->io->context, Sm8750RpmhPollUs);
            r->polls = p + 1;
            r->status = rd(c, base + l.status);
            int done = r->status == 1;
            for (unsigned i = 0; i < n; i++) {
                uint32_t v = rd(c, base + l.msgid + 12 + i * l.stride);
                r->command[i] = v;
                done &= v != 0xffffffffu && (v & Sm8750RpmhCmdComplete) == Sm8750RpmhCmdComplete;
            }
            if (done) {
                rc = Sm8750RpmhOk;
                break;
            }
        }
        /* A TCS still owned by the hardware stays triggered with its IRQ masked; resetting or
         * reusing it would need hardware qualification first. */
        if (rc)
            return rc;
        r->irq_status = rd(c, RscIrqStatus);
    }

    /* Only an untriggered or a completed TCS goes back to the pool. */
    const uint32_t failed_step = r->step;
    r->step = Sm8750RpmhStepCleanup;
    if (wr_checked(c, base + l.control, Sm8750RpmhAmcEnable) || wr_checked(c, base + l.control, 0) ||
        wr_checked(c, base + l.enable, 0) || wr_checked(c, base + l.wait, 0))
        return Sm8750RpmhIoError;
    wr(c, RscIrqClear, bit);
    uint32_t current = rd(c, RscIrqEnable);
    if (wr_checked(c, RscIrqEnable, (current & ~bit) | (irq & bit)))
        return Sm8750RpmhIoError;
    r->step = rc ? failed_step : (uint32_t)Sm8750RpmhStepDone;
    return rc;
}

static int ace6_rpmh_raw_write(const Sm8750RpmhIo *io, const Sm8750RpmhCmd *cmds,
    unsigned count, uint32_t wait_mask, Sm8750RpmhResult *result)
{
    for (unsigned i = 0; i < count; i++) {
        if (!command_ok(&cmds[i]))
            return Sm8750RpmhArgument;
    }
    Ctx ctx = {io, result};
    return transact(&ctx, cmds, count, wait_mask);
}
