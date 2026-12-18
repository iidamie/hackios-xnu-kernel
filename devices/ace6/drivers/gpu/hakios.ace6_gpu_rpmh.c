// Generated; pinned MIT parser, separate translation unit.
/* SPDX-License-Identifier: MIT */
#ifndef SM8750_RPMH_H
#define SM8750_RPMH_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Host side of RPMh for the SM8750 (A830) GPU driver, ARCHITECTURE 4.1.1 and 4.3:
 *  - a snapshot of the AOP command DB (DT reserved memory cmd-db@81c60000, 0x20000 bytes),
 *    taken with aligned 32-bit reads, and name lookups of ARC (slave 3), VRM (slave 4) and
 *    BCM (slave 5) entries with their aux data;
 *  - ARC level selection and BCM vote encoding;
 *  - N commands through an idle ACTIVE TCS of the apps RSC DRV-2 (0x16520000), the protocol
 *    of SOC kits/Sm8750Platform/Rpmh.h sm8750_rpmh_vrm_enable() as run on PKX110, generalized
 *    from three VRM commands to 1..16 commands of any slave type;
 *  - the DRV-2 lock shared with the touch rail votes;
 *  - the votes this driver holds itself on apps DRV-2 (mx/cx, CN0, DDR), with HLOS semantics,
 *    never revoked (4.2.3 D5, 4.3.3).
 * Two BCM encoders exist on purpose and must not be mixed (4.3.2): the GMU bandwidth table
 * (HFI M2, voted by the GMU through the GPU RSC; Linux a8xx: valid 0 at 0 kBps, ACV BIT(2)) and
 * the host votes (Linux HLOS interconnect: SH0/MC0/CN0 keepalive, never valid 0; ACV BIT(0)).
 * Formats follow Linux drivers/soc/qcom/cmd-db.c, rpmh-rsc.c, include/soc/qcom/tcs.h,
 * interconnect/qcom/bcm-voter.c, sm8750.c and KGSL adreno_rpmh.c. No allocation and no logging;
 * hardware is reached only through the callbacks. Only the ACTIVE set is ever written;
 * sleep/wake TCSes are never touched. */

/* Same shape and meaning as struct peripheral_io of SOC kits/Sm8750Platform/PeripheralIO.h:
 * 32-bit access at a byte offset inside one mapped window (Device-nGnRE), and a delay. A
 * distinct name keeps this header includable next to the kit headers. */
typedef struct Sm8750RpmhIo {
    void *context;
    uint32_t (*read)(void *context, uint32_t offset);
    void (*write)(void *context, uint32_t offset, uint32_t value);
    void (*delay)(void *context, unsigned microseconds);
} Sm8750RpmhIo;

/* Return codes: 0 or a negative errno value, the same numbers the SoC kit uses. */
enum {
    Sm8750RpmhOk = 0,
    Sm8750RpmhIoError = -5,         /* a TCS register did not read back what was written */
    Sm8750RpmhBusy = -16,           /* no idle ACTIVE TCS, or the DRV-2 lock was not free within 2 s */
    Sm8750RpmhNotFound = -19,       /* bad cmd-db magic, or no entry of that name */
    Sm8750RpmhArgument = -22,
    Sm8750RpmhRange = -34,          /* requested level above every level of the ARC */
    Sm8750RpmhNoData = -61,         /* dummy ARC: no level above the first one */
    Sm8750RpmhCorrupt = -71,        /* malformed cmd-db, wrong slave type, duplicate name, bad aux */
    Sm8750RpmhUnsupported = -95,    /* RSC version or TCS/command counts outside the SM8750 ones */
    Sm8750RpmhTimeout = -110,       /* TCS not complete after 2000 x 1 ms; that TCS is retained */
};

enum {
    /* cmd-db layout */
    Sm8750CmdDbBytes = 0x20000,
    Sm8750CmdDbMagic = 0x0c0330db,          /* bytes db 30 03 0c at +4 */
    Sm8750CmdDbSlaves = 8,                  /* 16-byte slave headers from +8 */
    Sm8750CmdDbDataOffset = 144,            /* entry tables and aux data are relative to here */
    Sm8750CmdDbEntryBytes = 24,
    Sm8750CmdDbSlaveArc = 3,
    Sm8750CmdDbSlaveVrm = 4,
    Sm8750CmdDbSlaveBcm = 5,
    Sm8750RpmhArcMaxLevels = 16,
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
    Sm8750RpmhLockStepUs = 10,
    Sm8750RpmhLockSteps = 200000,           /* 2 s */
    Sm8750RpmhLockOwnerGpu = 0x41383330,    /* 'A830' */

    /* votes, ARCHITECTURE 4.3.2-4.3.3 */
    Sm8750RpmhLowSvs = 0x40,                /* RPMH_REGULATOR_LEVEL_LOW_SVS: cx/mx with pagani-gpu-rails=0 */
    Sm8750RpmhCn0On = 0x60000001,           /* host CN0 (x 0, y enable_mask); GMU CNOC table level 1 */
    Sm8750RpmhCn0Off = 0x40000000,          /* GMU CNOC table level 0 only: never a host vote */
    Sm8750RpmhSh0BusWidth = 16,             /* Linux a8xx_catalog.c A830 bcms */
    Sm8750RpmhMc0BusWidth = 4,
    Sm8750RpmhAcvGpuPerfmode = 1 << 2,      /* GMU bandwidth table only */
    Sm8750RpmhAcvPerfmodeKbps = 10687500,   /* GMU table: DDR level 7 and above */
    Sm8750RpmhAcvHlosEnable = 1 << 0,       /* host ACV: Linux sm8750.c bcm_acv.enable_mask */
    Sm8750RpmhBcmVoteMask = 0x3fff,
    Sm8750RpmhDdrDefaultLevel = 11,         /* pagani-gpu-ddr default (author's measured vote); floor = same */

    Sm8750RpmhKernelStackBytes = 16384,     /* XNU kernel thread stack */
};

/* Snapshot of the whole reserved region; only the snapshot is parsed. 128 KiB: a static object
 * or a one-time heap allocation at S0, never a local variable (the static assertion below says
 * why; build with -Wframe-larger-than to catch a stack copy). */
typedef struct Sm8750CmdDb {
    uint8_t snapshot[Sm8750CmdDbBytes];
    uint32_t bytes;                         /* Sm8750CmdDbBytes once copied, else 0 */
} Sm8750CmdDb;
#ifdef __cplusplus
static_assert(sizeof(Sm8750CmdDb) > 4 * Sm8750RpmhKernelStackBytes, "Sm8750CmdDb never fits a kernel stack");
#else
_Static_assert(sizeof(Sm8750CmdDb) > 4 * Sm8750RpmhKernelStackBytes, "Sm8750CmdDb never fits a kernel stack");
#endif

typedef struct Sm8750CmdDbEntry {
    uint32_t addr;                          /* RPMh address: slave type in [31:16] (checked), offset in [15:0] */
    uint32_t slave;                         /* slv_id of the slave header holding the entry */
    uint32_t aux_offset;                    /* byte offset of the aux data in the snapshot */
    uint32_t aux_len;
} Sm8750CmdDbEntry;

typedef struct Sm8750RpmhArc {
    uint32_t addr;
    uint16_t vlvl[Sm8750RpmhArcMaxLevels];  /* aux table: vlvl[hlvl], zero padded */
    uint8_t count;                          /* usable levels (KGSL adreno_rpmh_arc_cmds); 0 when absent */
    uint8_t present;                        /* 0: not in cmd-db, or a dummy entry */
    uint16_t aux_len;
} Sm8750RpmhArc;

typedef struct Sm8750RpmhBcm {
    uint32_t addr;
    uint32_t unit;                          /* aux le32 */
    uint16_t width;                         /* aux le16 */
    uint8_t vcd;
    uint8_t present;
    uint16_t aux_len;                       /* aux bytes; below 8 only for CN0, whose unit/width/vcd then stay 0 */
} Sm8750RpmhBcm;

enum {
    Sm8750RpmhResNone, Sm8750RpmhResGfx, Sm8750RpmhResMx, Sm8750RpmhResCx, Sm8750RpmhResGmxc,
    Sm8750RpmhResGbx, Sm8750RpmhResSh0, Sm8750RpmhResMc0, Sm8750RpmhResAcv, Sm8750RpmhResCn0,
};

/* Everything S0 needs from cmd-db. gfx/mx/cx and SH0/MC0/ACV/CN0 are required; gmxc and gbx
 * are optional, and a dummy gmxc counts as absent (KGSL build_dcvs_table). */
typedef struct Sm8750RpmhResources {
    uint32_t version;                       /* cmd-db word 0, diagnostics only */
    Sm8750RpmhArc gfx, mx, cx, gmxc, gbx;
    Sm8750RpmhBcm sh0, mc0, acv, cn0;
    uint32_t failed;                        /* Sm8750RpmhRes* of the first resource that failed */
} Sm8750RpmhResources;

typedef struct Sm8750RpmhCmd {
    uint32_t addr, data;
} Sm8750RpmhCmd;

typedef struct Sm8750RpmhRequest {
    Sm8750RpmhCmd cmd[Sm8750RpmhMaxCommands];
    uint32_t count;
    uint32_t wait_mask;                     /* WAIT_FOR_CMPL: all commands, or the BCM commit bits */
} Sm8750RpmhRequest;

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

/* --- cmd-db ------------------------------------------------------------------------------ */

/* Copy the whole region with aligned 32-bit reads (Device memory: no memcpy). Checks the magic
 * first and reads nothing else when it is wrong. */
int Sm8750CmdDbCopy(const Sm8750RpmhIo *db, Sm8750CmdDb *out);

/* Find a unique entry by name (1..8 bytes, compared zero padded like Linux cmd_db_get_header)
 * in a slave of type `slave`. Slave headers end at the first slv_id 0; every entry table must
 * lie inside the snapshot; a name present twice is Corrupt; the entry's address must carry the
 * slave type in bits [31:16] and be 4-byte aligned; its aux data must lie inside the snapshot. */
int Sm8750CmdDbFind(const Sm8750CmdDb *db, const char *name, unsigned slave, Sm8750CmdDbEntry *entry);

/* ARC: vlvl table and usable level count. Dummy (all levels after the first are 0) returns
 * NoData with count 0 and the table filled. More than 16 usable levels is Corrupt. */
int Sm8750CmdDbArc(const Sm8750CmdDb *db, const char *name, uint32_t *addr,
    uint16_t vlvl[Sm8750RpmhArcMaxLevels], unsigned *count);
/* BCM: aux {le32 unit, le16 width, u8 vcd, u8 reserved}; fewer than 8 aux bytes is Corrupt. */
int Sm8750CmdDbBcm(const Sm8750CmdDb *db, const char *name, uint32_t *addr, uint32_t *unit,
    uint16_t *width, uint8_t *vcd);
/* VRM: base address, 16-byte aligned (voltage +0, enable +4, mode +8). */
int Sm8750CmdDbVrm(const Sm8750CmdDb *db, const char *name, uint32_t *addr);

/* Parse every resource of Sm8750RpmhResources. SH0, MC0 and ACV need their 8-byte aux, and SH0/MC0
 * a nonzero unit and width (their votes scale by the width and divide by the unit). CN0 needs only
 * its entry: the host vote and the GMU CNOC rows are constants, and the parser of the author's
 * PKX110-qualified build accepted a CN0 without aux; its aux is recorded when it has 8 bytes. The
 * resources found must have distinct addresses. On failure `out` keeps what was parsed and `failed`
 * names the resource (for a repeated address, the later one). */
int Sm8750RpmhResourcesParse(const Sm8750CmdDb *db, Sm8750RpmhResources *out);

/* --- levels and encoding ------------------------------------------------------------------ */

/* First hlvl whose vlvl >= `vlvl` (LOW_SVS 0x40 for pagani-gpu-rails=0; 1 gives the lowest
 * nonzero level); Range when every level is lower. */
int Sm8750RpmhArcLevel(const Sm8750RpmhArc *arc, uint32_t vlvl, uint32_t *hlvl);
/* hlvl of the highest vlvl (pagani-gpu-rails=1, the default). */
int Sm8750RpmhArcTop(const Sm8750RpmhArc *arc, uint32_t *hlvl);

/* BCM_TCS_CMD: commit<<30 | valid<<29 | (x & 0x3fff)<<14 | (y & 0x3fff). */
uint32_t Sm8750BcmCommand(int commit, int valid, uint32_t x, uint32_t y);

/* {mx, cx} when raising, {cx, mx} when lowering; waits on both. */
int Sm8750RpmhRailRequest(const Sm8750RpmhResources *res, uint32_t mx_hlvl, uint32_t cx_hlvl, int raise,
    Sm8750RpmhRequest *out);

/* Both DDR encoders return {SH0, MC0, ACV} with commit on the last BCM and wherever the next BCM
 * has another VCD, and wait_mask = the commit bits. SH0/MC0: peak = kbps*width/buswidth (buswidth
 * 16 and 4), vote = peak*1000/unit clamped to [1, 0x3fff], x = y = vote. */

/* GMU bandwidth table row (A830Votes, HFI BW_VOTE_TBL; never sent from apps DRV-2): 0 kBps gives
 * valid 0 for all three; ACV y = BIT(2) from 10687500 kBps, else 0. */
int Sm8750RpmhGmuBwRequest(const Sm8750RpmhResources *res, uint32_t kbps, Sm8750RpmhRequest *out);
/* Host DDR vote (apps DRV-2, HLOS identity): SH0/MC0 are keepalive, so 0 kBps still votes
 * x = y = 1 and never valid 0; ACV y = BIT(0) when kbps > 0, valid 0 only at 0 kBps. */
int Sm8750RpmhHostDdrRequest(const Sm8750RpmhResources *res, uint32_t kbps, Sm8750RpmhRequest *out);
/* Host CN0 vote: always 0x60000001 (keepalive; 0x40000000 belongs to the GMU CNOC table). */
int Sm8750RpmhHostCn0Request(const Sm8750RpmhResources *res, Sm8750RpmhRequest *out);

/* --- apps RSC DRV-2 ----------------------------------------------------------------------- */

/* Send `n` commands through an idle ACTIVE TCS and wait for completion. Thread context only:
 * it may wait 2 s for the lock and 2 s for the TCS.
 *  1. take the DRV-2 lock;
 *  2. DRV-2 +0x00 [23:16] selects the register layout as in Linux and the SoC kit: 3 (SM8750)
 *     or 2; anything else is refused. NTCS [17:12] and NCMD [31:27] in 3..16, n <= NCMD;
 *  3. the first of TCS 0..2 with CONTROL, CMD_ENABLE and WAIT_FOR_CMPL 0, its IRQ_STATUS bit 0
 *     and STATUS 1;
 *  4. clear its IRQ_ENABLE bit; per command MSGID 0x10108, ADDR, DATA; WAIT_FOR_CMPL =
 *     wait_mask; CMD_ENABLE = (1<<n)-1; CONTROL 0x10000, then trigger with 0x01010000. Every
 *     write except the trigger must read back within 100 x 1 us;
 *  5. every 1 ms, at most 2000 times: STATUS 1 and every CMD_STATUS has 0x10100 (and is not
 *     0xffffffff);
 *  6. CONTROL 0x10000 then 0, CMD_ENABLE 0, WAIT_FOR_CMPL 0, IRQ_CLEAR the TCS bit, put back
 *     the TCS's original IRQ_ENABLE bit keeping the others as read now.
 * A TCS that timed out is left triggered with its IRQ masked: it is never idle again, so it is
 * not reused, and its registers stay as evidence. A TCS that failed before the trigger is
 * cleaned as in step 6. Commands are checked first: 4-byte aligned address of slave 3, 4 or 5;
 * ARC data <= 0xff, VRM data < 0x2000, BCM data with bits 31 and 28 clear. */
int Sm8750RpmhWriteActive(const Sm8750RpmhIo *drv2, const Sm8750RpmhCmd *cmds, unsigned n,
    uint32_t wait_mask, Sm8750RpmhResult *result);
int Sm8750RpmhSend(const Sm8750RpmhIo *drv2, const Sm8750RpmhRequest *request, Sm8750RpmhResult *result);

/* DRV-2 lock (ARCHITECTURE 4.3.4). One 32-bit word, `sm8750_rpmh_drv2_owner`, defined weak in
 * every user (this file and SOC kits/Sm8750Platform/Rpmh.h for the touch votes), so the kernel
 * link keeps a single copy: 0 = free, any other value = owner. Acquire swaps 0 for `owner`
 * atomically, waiting 10 us between tries, at most 2 s; release stores 0. Must not be held
 * across Sm8750RpmhWriteActive, which takes it itself. `waits` (optional) gets the 10 us waits. */
int Sm8750RpmhDrv2Acquire(const Sm8750RpmhIo *io, uint32_t owner, uint32_t *waits);
void Sm8750RpmhDrv2Release(void);
uint32_t Sm8750RpmhDrv2Owner(void);

/* --- votes held by this driver (ARCHITECTURE 4.3.3), all ACTIVE ---------------------------- */

/* Defaults are the author's measured votes: rails at the table top, CN0 0x60000001, DDR level 11
 * with ACV BIT(0), floor = boot level. Nothing is ever revoked: apps DRV-2 holds one vote per
 * resource, UFS and MDP have none of their own, and boot-time votes cannot be read back
 * (4.2.3 D5, 4.3.3). Every call sends nothing when the same vote is already held, so the S5
 * floor equal to the boot level costs no TCS. A failed send leaves `held` and the recorded
 * levels as they were. */
enum { Sm8750RpmhHeldRails = 1, Sm8750RpmhHeldCn0 = 2, Sm8750RpmhHeldDdr = 4 };

/* One owner at a time (the start sequence, later the DCVS thread); the DRV-2 lock serializes the
 * hardware, not this structure. `drv2` and `res` must outlive the host. */
typedef struct Sm8750RpmhHost {
    const Sm8750RpmhIo *drv2;
    const Sm8750RpmhResources *res;
    uint32_t held;                          /* Sm8750RpmhHeld* voted by us */
    uint32_t mx_hlvl, cx_hlvl;              /* while Sm8750RpmhHeldRails */
    uint32_t ddr_kbps;                      /* while Sm8750RpmhHeldDdr (0 = keepalive minimum) */
    uint32_t sent;                          /* TCS transactions attempted */
    Sm8750RpmhRequest request;              /* last request sent */
    Sm8750RpmhResult last;                  /* its TCS evidence */
} Sm8750RpmhHost;

void Sm8750RpmhHostInit(Sm8750RpmhHost *host, const Sm8750RpmhIo *drv2, const Sm8750RpmhResources *res);
/* S1: mx/cx at the top of their tables (`highest`, pagani-gpu-rails=1) or at LOW_SVS (0); mx
 * first when raising, cx first when lowering. */
int Sm8750RpmhHostRails(Sm8750RpmhHost *host, int highest);
/* S2, after GPU_INIT_REGS: CN0 0x60000001, once. */
int Sm8750RpmhHostCn0(Sm8750RpmhHost *host);
/* S2: DDR boot level (pagani-gpu-ddr, kBps of DT level 11 by default); S5: the floor
 * (pagani-gpu-ddr-floor, = boot level by default, so nothing is sent; 0 = keepalive minimum). */
int Sm8750RpmhHostDdr(Sm8750RpmhHost *host, uint32_t kbps);

#ifdef __cplusplus
}
#endif
#endif

/* SPDX-License-Identifier: MIT */
/* Header inlined above. */
#include <stddef.h>

/* The DRV-2 lock word (ARCHITECTURE 4.3.4). Every DRV-2 user defines it weak with this exact
 * name and type; the static kernel link coalesces the definitions into one word. */
extern volatile uint32_t sm8750_rpmh_drv2_owner;
__attribute__((weak)) volatile uint32_t sm8750_rpmh_drv2_owner;

/* DRV-2 registers outside the TCSes */
enum {
    RscId = 0x00,                           /* version major [23:16] */
    RscConfig = 0x0c,                       /* DRV_PRNT_CHLD_CONFIG: NTCS of DRV n at [6n+5:6n], NCMD [31:27] */
    RscIrqEnable = Sm8750RpmhTcsBase + 0x0,
    RscIrqStatus = Sm8750RpmhTcsBase + 0x4,
    RscIrqClear = Sm8750RpmhTcsBase + 0x8,
    RscDrvId = 2,
};

/* --- cmd-db ------------------------------------------------------------------------------ */

static uint32_t le16(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static uint32_t le32(const uint8_t *p)
{
    return le16(p) | le16(p + 2) << 16;
}

int Sm8750CmdDbCopy(const Sm8750RpmhIo *db, Sm8750CmdDb *out)
{
    if (!db || !db->read || !out)
        return Sm8750RpmhArgument;
    out->bytes = 0;
    if (db->read(db->context, 4) != (uint32_t)Sm8750CmdDbMagic)
        return Sm8750RpmhNotFound;
    for (uint32_t at = 0; at < Sm8750CmdDbBytes; at += 4) {
        uint32_t word = db->read(db->context, at);
        out->snapshot[at] = (uint8_t)word;
        out->snapshot[at + 1] = (uint8_t)(word >> 8);
        out->snapshot[at + 2] = (uint8_t)(word >> 16);
        out->snapshot[at + 3] = (uint8_t)(word >> 24);
    }
    if (le32(out->snapshot + 4) != (uint32_t)Sm8750CmdDbMagic)
        return Sm8750RpmhCorrupt;
    out->bytes = Sm8750CmdDbBytes;
    return Sm8750RpmhOk;
}

static int same_id(const uint8_t *id, const uint8_t key[8])
{
    for (unsigned i = 0; i < 8; i++)
        if (id[i] != key[i])
            return 0;
    return 1;
}

int Sm8750CmdDbFind(const Sm8750CmdDb *db, const char *name, unsigned slave, Sm8750CmdDbEntry *entry)
{
    uint8_t key[8] = {0};
    unsigned length = 0, matches = 0;
    Sm8750CmdDbEntry found = {0, 0, 0, 0};
    if (!db || !name || !entry || !slave || slave > 7 || db->bytes != Sm8750CmdDbBytes)
        return Sm8750RpmhArgument;
    while (length < 8 && name[length]) {
        key[length] = (uint8_t)name[length];
        length++;
    }
    if (!length || name[length])
        return Sm8750RpmhArgument;
    if (le32(db->snapshot + 4) != (uint32_t)Sm8750CmdDbMagic)
        return Sm8750RpmhNotFound;
    for (unsigned i = 0; i < Sm8750CmdDbSlaves; i++) {
        const uint8_t *h = db->snapshot + 8 + 16 * i;
        uint32_t id = le16(h), table = Sm8750CmdDbDataOffset + le16(h + 2);
        uint32_t data = Sm8750CmdDbDataOffset + le16(h + 4), count = le16(h + 6);
        if (!id)
            break;
        if (table > db->bytes || count > (db->bytes - table) / Sm8750CmdDbEntryBytes || data > db->bytes)
            return Sm8750RpmhCorrupt;
        for (uint32_t n = 0; n < count; n++) {
            const uint8_t *e = db->snapshot + table + Sm8750CmdDbEntryBytes * n;
            if (!same_id(e, key))
                continue;
            matches++;
            found.slave = id;
            found.addr = le32(e + 16);
            found.aux_len = le16(e + 20);
            found.aux_offset = data + le16(e + 22);
        }
    }
    if (!matches)
        return Sm8750RpmhNotFound;
    if (matches != 1 || found.slave != slave || (found.addr >> 16) != slave || (found.addr & 3) ||
        found.aux_offset > db->bytes || found.aux_len > db->bytes - found.aux_offset)
        return Sm8750RpmhCorrupt;
    *entry = found;
    return Sm8750RpmhOk;
}

int Sm8750CmdDbArc(const Sm8750CmdDb *db, const char *name, uint32_t *addr,
    uint16_t vlvl[Sm8750RpmhArcMaxLevels], unsigned *count)
{
    Sm8750CmdDbEntry e;
    if (!addr || !vlvl || !count)
        return Sm8750RpmhArgument;
    int rc = Sm8750CmdDbFind(db, name, Sm8750CmdDbSlaveArc, &e);
    if (rc)
        return rc;
    const uint8_t *aux = db->snapshot + e.aux_offset;
    uint32_t entries = e.aux_len / 2, num;
    int dummy = 1;
    /* KGSL adreno_rpmh_arc_cmds: count up to the zero padding; dummy if nothing after entry 0. */
    for (num = 1; num < entries; num++) {
        uint32_t level = le16(aux + 2 * num);
        if (level)
            dummy = 0;
        if (le16(aux + 2 * (num - 1)) && !level)
            break;
    }
    if (!dummy && num > Sm8750RpmhArcMaxLevels)
        return Sm8750RpmhCorrupt;
    for (uint32_t i = 0; i < Sm8750RpmhArcMaxLevels; i++)
        vlvl[i] = (uint16_t)(i < entries ? le16(aux + 2 * i) : 0);
    *addr = e.addr;
    *count = dummy ? 0 : num;
    return dummy ? Sm8750RpmhNoData : Sm8750RpmhOk;
}

/* BCM aux {le32 unit, le16 width, u8 vcd, u8 reserved} of an entry Sm8750CmdDbFind returned. */
static int bcm_aux(const Sm8750CmdDb *db, const Sm8750CmdDbEntry *e, uint32_t *unit, uint16_t *width, uint8_t *vcd)
{
    if (e->aux_len < 8)
        return Sm8750RpmhCorrupt;
    const uint8_t *aux = db->snapshot + e->aux_offset;
    *unit = le32(aux);
    *width = (uint16_t)le16(aux + 4);
    *vcd = aux[6];
    return Sm8750RpmhOk;
}

int Sm8750CmdDbBcm(const Sm8750CmdDb *db, const char *name, uint32_t *addr, uint32_t *unit,
    uint16_t *width, uint8_t *vcd)
{
    Sm8750CmdDbEntry e;
    if (!addr || !unit || !width || !vcd)
        return Sm8750RpmhArgument;
    int rc = Sm8750CmdDbFind(db, name, Sm8750CmdDbSlaveBcm, &e);
    if (rc)
        return rc;
    if ((rc = bcm_aux(db, &e, unit, width, vcd)))
        return rc;
    *addr = e.addr;
    return Sm8750RpmhOk;
}

int Sm8750CmdDbVrm(const Sm8750CmdDb *db, const char *name, uint32_t *addr)
{
    Sm8750CmdDbEntry e;
    if (!addr)
        return Sm8750RpmhArgument;
    int rc = Sm8750CmdDbFind(db, name, Sm8750CmdDbSlaveVrm, &e);
    if (rc)
        return rc;
    if (e.addr & 15)
        return Sm8750RpmhCorrupt;
    *addr = e.addr;
    return Sm8750RpmhOk;
}

static int parse_arc(const Sm8750CmdDb *db, const char *name, Sm8750RpmhArc *arc)
{
    unsigned count = 0;
    int rc = Sm8750CmdDbArc(db, name, &arc->addr, arc->vlvl, &count);
    arc->count = (uint8_t)count;
    arc->present = rc == Sm8750RpmhOk;
    if (rc == Sm8750RpmhOk || rc == Sm8750RpmhNoData) {
        Sm8750CmdDbEntry e;
        if (!Sm8750CmdDbFind(db, name, Sm8750CmdDbSlaveArc, &e))
            arc->aux_len = (uint16_t)e.aux_len;
    }
    return rc;
}

/* A BCM of Sm8750RpmhResources. Without `need_aux` (CN0) a short aux leaves unit/width/vcd 0. */
static int parse_bcm(const Sm8750CmdDb *db, const char *name, int need_aux, Sm8750RpmhBcm *bcm)
{
    Sm8750CmdDbEntry e;
    int rc = Sm8750CmdDbFind(db, name, Sm8750CmdDbSlaveBcm, &e);
    if (rc)
        return rc;
    bcm->addr = e.addr;
    bcm->aux_len = (uint16_t)e.aux_len;
    if ((rc = bcm_aux(db, &e, &bcm->unit, &bcm->width, &bcm->vcd)) && need_aux)
        return rc;
    bcm->present = 1;
    return Sm8750RpmhOk;
}

int Sm8750RpmhResourcesParse(const Sm8750CmdDb *db, Sm8750RpmhResources *out)
{
    static const char *const arcs[] = {"gfx.lvl", "mx.lvl", "cx.lvl", "gmxc.lvl", "gbx.lvl"};
    static const char *const bcms[] = {"SH0", "MC0", "ACV", "CN0"};
    if (!db || !out || db->bytes != Sm8750CmdDbBytes)
        return Sm8750RpmhArgument;
    *out = (Sm8750RpmhResources){0};
    out->version = le32(db->snapshot);
    Sm8750RpmhArc *arc[] = {&out->gfx, &out->mx, &out->cx, &out->gmxc, &out->gbx};
    Sm8750RpmhBcm *bcm[] = {&out->sh0, &out->mc0, &out->acv, &out->cn0};
    for (unsigned i = 0; i < 5; i++) {
        int rc = parse_arc(db, arcs[i], arc[i]);
        int optional = i >= 3 && (rc == Sm8750RpmhNotFound || rc == Sm8750RpmhNoData);
        /* One ARC under two names is malformed (the author's PKX110 build refused mx == cx). */
        for (unsigned j = 0; !rc && j < i; j++)
            if (arc[j]->present && arc[j]->addr == arc[i]->addr)
                rc = Sm8750RpmhCorrupt;
        if (rc && !optional) {
            out->failed = Sm8750RpmhResGfx + i;
            return rc;
        }
    }
    for (unsigned i = 0; i < 4; i++) {
        int rc = parse_bcm(db, bcms[i], i != 3, bcm[i]);
        if (!rc && i < 2 && (!bcm[i]->unit || !bcm[i]->width))    /* SH0, MC0: kBps * width / buswidth * 1000 / unit */
            rc = Sm8750RpmhCorrupt;
        for (unsigned j = 0; !rc && j < i; j++)
            if (bcm[j]->addr == bcm[i]->addr)
                rc = Sm8750RpmhCorrupt;
        if (rc) {
            out->failed = Sm8750RpmhResSh0 + i;
            return rc;
        }
    }
    return Sm8750RpmhOk;
}

/* --- levels and encoding ------------------------------------------------------------------ */

static int arc_usable(const Sm8750RpmhArc *arc)
{
    return arc && arc->present && arc->count && arc->count <= Sm8750RpmhArcMaxLevels;
}

int Sm8750RpmhArcLevel(const Sm8750RpmhArc *arc, uint32_t vlvl, uint32_t *hlvl)
{
    if (!arc_usable(arc) || !hlvl)
        return Sm8750RpmhArgument;
    for (uint32_t h = 0; h < arc->count; h++) {
        if (arc->vlvl[h] >= vlvl) {
            *hlvl = h;
            return Sm8750RpmhOk;
        }
    }
    return Sm8750RpmhRange;
}

int Sm8750RpmhArcTop(const Sm8750RpmhArc *arc, uint32_t *hlvl)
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

uint32_t Sm8750BcmCommand(int commit, int valid, uint32_t x, uint32_t y)
{
    return (commit ? 1u << 30 : 0) | (valid ? 1u << 29 : 0) | (x & Sm8750RpmhBcmVoteMask) << 14 |
        (y & Sm8750RpmhBcmVoteMask);
}

int Sm8750RpmhRailRequest(const Sm8750RpmhResources *res, uint32_t mx_hlvl, uint32_t cx_hlvl, int raise,
    Sm8750RpmhRequest *out)
{
    if (!res || !out || !arc_usable(&res->mx) || !arc_usable(&res->cx) || mx_hlvl >= res->mx.count ||
        cx_hlvl >= res->cx.count)
        return Sm8750RpmhArgument;
    Sm8750RpmhCmd mx = {res->mx.addr, mx_hlvl}, cx = {res->cx.addr, cx_hlvl};
    *out = (Sm8750RpmhRequest){0};
    out->cmd[0] = raise ? mx : cx;          /* MX never below CX: raise MX first, lower CX first */
    out->cmd[1] = raise ? cx : mx;
    out->count = 2;
    out->wait_mask = 3;
    return Sm8750RpmhOk;
}

typedef enum { GmuTable, HostVote } BcmUse;

/* {SH0, MC0, ACV} for one bandwidth, in one of the two encodings of ARCHITECTURE 4.3.2. */
static int ddr_request(const Sm8750RpmhResources *res, uint32_t kbps, BcmUse use, Sm8750RpmhRequest *out)
{
    if (!res || !out)
        return Sm8750RpmhArgument;
    const Sm8750RpmhBcm *bcm[3] = {&res->sh0, &res->mc0, &res->acv};
    static const uint32_t buswidth[2] = {Sm8750RpmhSh0BusWidth, Sm8750RpmhMc0BusWidth};
    for (unsigned i = 0; i < 3; i++)
        if (!bcm[i]->present || (i < 2 && !bcm[i]->unit))
            return Sm8750RpmhArgument;
    *out = (Sm8750RpmhRequest){0};
    for (unsigned i = 0; i < 3; i++) {
        int commit = i == 2 || bcm[i]->vcd != bcm[i + 1]->vcd;
        uint32_t data;
        if (i == 2) {                       /* ACV: a fixed BCM, an enable bit and no bandwidth */
            uint32_t bit = use == HostVote ? (uint32_t)Sm8750RpmhAcvHlosEnable :
                kbps >= (uint32_t)Sm8750RpmhAcvPerfmodeKbps ? (uint32_t)Sm8750RpmhAcvGpuPerfmode : 0;
            data = kbps ? Sm8750BcmCommand(commit, 1, 0, bit) : Sm8750BcmCommand(commit, 0, 0, 0);
        } else if (!kbps && use == GmuTable) {
            data = Sm8750BcmCommand(commit, 0, 0, 0);
        } else {                            /* host SH0/MC0 are keepalive: never below x = y = 1 */
            uint64_t peak = (uint64_t)kbps * bcm[i]->width / buswidth[i];
            uint64_t vote = peak * 1000 / bcm[i]->unit;
            if (!vote)
                vote = 1;
            if (vote > Sm8750RpmhBcmVoteMask)
                vote = Sm8750RpmhBcmVoteMask;
            data = Sm8750BcmCommand(commit, 1, (uint32_t)vote, (uint32_t)vote);
        }
        out->cmd[i].addr = bcm[i]->addr;
        out->cmd[i].data = data;
        if (commit)
            out->wait_mask |= 1u << i;
    }
    out->count = 3;
    return Sm8750RpmhOk;
}

int Sm8750RpmhGmuBwRequest(const Sm8750RpmhResources *res, uint32_t kbps, Sm8750RpmhRequest *out)
{
    return ddr_request(res, kbps, GmuTable, out);
}

int Sm8750RpmhHostDdrRequest(const Sm8750RpmhResources *res, uint32_t kbps, Sm8750RpmhRequest *out)
{
    return ddr_request(res, kbps, HostVote, out);
}

int Sm8750RpmhHostCn0Request(const Sm8750RpmhResources *res, Sm8750RpmhRequest *out)
{
    if (!res || !out || !res->cn0.present)
        return Sm8750RpmhArgument;
    *out = (Sm8750RpmhRequest){0};
    out->cmd[0].addr = res->cn0.addr;
    out->cmd[0].data = Sm8750RpmhCn0On;
    out->count = 1;
    out->wait_mask = 1;
    return Sm8750RpmhOk;
}

/* --- DRV-2 lock --------------------------------------------------------------------------- */

int Sm8750RpmhDrv2Acquire(const Sm8750RpmhIo *io, uint32_t owner, uint32_t *waits)
{
    if (!io || !io->delay || !owner)
        return Sm8750RpmhArgument;
    for (uint32_t n = 0;; n++) {
        uint32_t expected = 0;
        if (__atomic_compare_exchange_n(&sm8750_rpmh_drv2_owner, &expected, owner, 0, __ATOMIC_ACQUIRE,
                __ATOMIC_RELAXED)) {
            if (waits)
                *waits = n;
            return Sm8750RpmhOk;
        }
        if (n == Sm8750RpmhLockSteps) {
            if (waits)
                *waits = n;
            return Sm8750RpmhBusy;
        }
        io->delay(io->context, Sm8750RpmhLockStepUs);
    }
}

void Sm8750RpmhDrv2Release(void)
{
    __atomic_store_n(&sm8750_rpmh_drv2_owner, 0, __ATOMIC_RELEASE);
}

uint32_t Sm8750RpmhDrv2Owner(void)
{
    return __atomic_load_n(&sm8750_rpmh_drv2_owner, __ATOMIC_ACQUIRE);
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

#if defined(HAKIOS_ACE6_GPU_RPMH) || defined(ACE6_GPU_RPMH_HOST)
static int ace6_rpmh_raw_write(
#else
int Sm8750RpmhWriteActive(
#endif
const Sm8750RpmhIo *drv2, const Sm8750RpmhCmd *cmds, unsigned n,
    uint32_t wait_mask, Sm8750RpmhResult *result)
{
    if (!result)
        return Sm8750RpmhArgument;
    *result = (Sm8750RpmhResult){0};
    result->tcs = 0xffffffffu;
    if (!drv2 || !drv2->read || !drv2->write || !drv2->delay || !cmds || !n || n > Sm8750RpmhMaxCommands)
        return Sm8750RpmhArgument;
    if (!wait_mask || (wait_mask & ~((1u << n) - 1)))
        return Sm8750RpmhArgument;
    for (unsigned i = 0; i < n; i++)
        if (!command_ok(&cmds[i]))
            return Sm8750RpmhArgument;
    result->step = Sm8750RpmhStepLock;
    int rc = Sm8750RpmhDrv2Acquire(drv2, Sm8750RpmhLockOwnerGpu, &result->lock_waits);
    if (rc)
        return rc;
    Ctx ctx = {drv2, result};
    rc = transact(&ctx, cmds, n, wait_mask);
    Sm8750RpmhDrv2Release();
    return rc;
}

int Sm8750RpmhSend(const Sm8750RpmhIo *drv2, const Sm8750RpmhRequest *request, Sm8750RpmhResult *result)
{
    if (!request)
        return Sm8750RpmhArgument;
    return Sm8750RpmhWriteActive(drv2, request->cmd, request->count, request->wait_mask, result);
}

/* --- votes held by this driver ------------------------------------------------------------ */

void Sm8750RpmhHostInit(Sm8750RpmhHost *host, const Sm8750RpmhIo *drv2, const Sm8750RpmhResources *res)
{
    if (!host)
        return;
    *host = (Sm8750RpmhHost){0};
    host->drv2 = drv2;
    host->res = res;
    host->last.tcs = 0xffffffffu;
}

static int host_send(Sm8750RpmhHost *host, const Sm8750RpmhRequest *request)
{
    host->request = *request;
    host->sent++;
    return Sm8750RpmhSend(host->drv2, request, &host->last);
}

int Sm8750RpmhHostRails(Sm8750RpmhHost *host, int highest)
{
    uint32_t mx = 0, cx = 0;
    Sm8750RpmhRequest request;
    if (!host || !host->res)
        return Sm8750RpmhArgument;
    const Sm8750RpmhResources *res = host->res;
    int rc = highest ? Sm8750RpmhArcTop(&res->mx, &mx) : Sm8750RpmhArcLevel(&res->mx, Sm8750RpmhLowSvs, &mx);
    if (!rc)
        rc = highest ? Sm8750RpmhArcTop(&res->cx, &cx) : Sm8750RpmhArcLevel(&res->cx, Sm8750RpmhLowSvs, &cx);
    if (rc)
        return rc;
    int held = (host->held & Sm8750RpmhHeldRails) != 0;
    if (held && mx == host->mx_hlvl && cx == host->cx_hlvl)
        return Sm8750RpmhOk;
    int raise = !held || mx > host->mx_hlvl || cx > host->cx_hlvl;
    if ((rc = Sm8750RpmhRailRequest(res, mx, cx, raise, &request)) || (rc = host_send(host, &request)))
        return rc;
    host->mx_hlvl = mx;
    host->cx_hlvl = cx;
    host->held |= Sm8750RpmhHeldRails;
    return Sm8750RpmhOk;
}

int Sm8750RpmhHostCn0(Sm8750RpmhHost *host)
{
    Sm8750RpmhRequest request;
    int rc;
    if (!host || !host->res)
        return Sm8750RpmhArgument;
    if (host->held & Sm8750RpmhHeldCn0)
        return Sm8750RpmhOk;
    if ((rc = Sm8750RpmhHostCn0Request(host->res, &request)) || (rc = host_send(host, &request)))
        return rc;
    host->held |= Sm8750RpmhHeldCn0;
    return Sm8750RpmhOk;
}

int Sm8750RpmhHostDdr(Sm8750RpmhHost *host, uint32_t kbps)
{
    Sm8750RpmhRequest request;
    int rc;
    if (!host || !host->res)
        return Sm8750RpmhArgument;
    if ((host->held & Sm8750RpmhHeldDdr) && host->ddr_kbps == kbps)
        return Sm8750RpmhOk;
    if ((rc = Sm8750RpmhHostDdrRequest(host->res, kbps, &request)) || (rc = host_send(host, &request)))
        return rc;
    host->ddr_kbps = kbps;
    host->held |= Sm8750RpmhHeldDdr;
    return Sm8750RpmhOk;
}

#if defined(HAKIOS_ACE6_GPU_RPMH) || defined(ACE6_GPU_RPMH_HOST)
/* SPDX-License-Identifier: MIT */

#include <stdint.h>
#include <string.h>
/* Include Sm8750Rpmh.h first. This adapter adds common-lock serialization,
 * register journaling and fail-closed ownership to the unchanged transaction
 * body. It cannot undo effective HLOS rail/bandwidth votes. */
typedef struct {
    void *cookie;
    int (*thread_ok)(void *);
    int (*try_lock)(void *);
    void (*unlock)(void *);
    void (*wait)(void *,unsigned);
} Ace6RpmhLockOps;
typedef int (*Ace6RpmhRaw)(const Sm8750RpmhIo *,const Sm8750RpmhCmd *,unsigned,uint32_t,Sm8750RpmhResult *);
enum {Ace6RpmhJournalMax=52,Ace6RpmhLockPolls=200};
typedef struct {uint32_t reg,value;} Ace6RpmhSaved;
typedef struct {
    const Sm8750RpmhIo *io;
    uint32_t major,ncmd,wait,control,status,enable,msgid,stride;
    uint32_t count,denied,triggered,restored;
    Ace6RpmhSaved saved[Ace6RpmhJournalMax];
} Ace6RpmhJournal;
typedef struct {
    uint32_t phase,closing,background; /* phase: 0 idle, 1 operation, 2 retained */
    uint32_t calls,locks,busy,transactions,restores,quarantines,waits;
    int original_status,last_status;
    uint32_t retained_tcs;
    Ace6RpmhJournal journal;
} Ace6RpmhBridge;
static inline int Ace6RpmhCanReturn(const Ace6RpmhBridge *s)
{
    return !__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE)&&!__atomic_load_n(&s->background,__ATOMIC_ACQUIRE);
}
static inline int Ace6RpmhPrepareReturn(Ace6RpmhBridge *s)
{
    __atomic_store_n(&s->closing,1,__ATOMIC_RELEASE);
    return Ace6RpmhCanReturn(s);
}
static inline int Ace6RpmhBackgroundBegin(Ace6RpmhBridge *s)
{
    if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE))return 0;
    __atomic_fetch_add(&s->background,1,__ATOMIC_ACQ_REL);
    if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE)){
        __atomic_fetch_sub(&s->background,1,__ATOMIC_RELEASE);return 0;
    }return 1;
}
static inline void Ace6RpmhBackgroundEnd(Ace6RpmhBridge *s)
{
    __atomic_fetch_sub(&s->background,1,__ATOMIC_RELEASE);
}
/* kind: 1 normal writable config, 2 W1C IRQ clear, 3 readable status. */
static inline unsigned Ace6RpmhRegister(const Ace6RpmhJournal *j,uint32_t reg)
{
    if(reg==0 || reg==12)return 3;
    if(j->major!=2&&j->major!=3)return 0;
    if(reg==Sm8750RpmhTcsBase)return 1;
    if(reg==Sm8750RpmhTcsBase+4)return 3;
    if(reg==Sm8750RpmhTcsBase+8)return 2;
    if(reg<Sm8750RpmhTcsBase)return 0;
    const uint32_t delta=reg-Sm8750RpmhTcsBase,slot=delta/Sm8750RpmhTcsStride,off=delta%Sm8750RpmhTcsStride;
    if(slot>=Sm8750RpmhActiveTcs)return 0;
    if(off==j->control||off==j->wait||off==j->enable)return 1;
    if(off==j->status)return 3;
    if(off<j->msgid)return 0;
    const uint32_t command=(off-j->msgid)/j->stride,field=(off-j->msgid)%j->stride;
    if(command>=j->ncmd)return 0;
    return field<=8&&!(field&3)?1:field==12?3:0;
}
static uint32_t Ace6RpmhRead(void *cookie,uint32_t reg)
{
    Ace6RpmhJournal *j=(Ace6RpmhJournal *)cookie;
    const unsigned kind=Ace6RpmhRegister(j,reg);
    if(j->denied||!kind||kind==2){j->denied++;return UINT32_MAX;}
    const uint32_t value=j->io->read(j->io->context,reg);
    if(reg==0) {
        j->major=(value>>16)&255;
        if(j->major==2){j->wait=0x10;j->control=0x14;j->status=0x18;j->enable=0x1c;j->msgid=0x30;j->stride=20;}
        if(j->major==3){j->wait=0x20;j->control=0x24;j->status=0x28;j->enable=0x2c;j->msgid=0x34;j->stride=24;}
    }
    if(reg==12)j->ncmd=(value>>27)&31;
    return value;
}
static void Ace6RpmhWrite(void *cookie,uint32_t reg,uint32_t value)
{
    Ace6RpmhJournal *j=(Ace6RpmhJournal *)cookie;
    const unsigned kind=Ace6RpmhRegister(j,reg);
    if(j->denied||(kind!=1&&kind!=2)){j->denied++;return;}
    if(kind==1) {
        unsigned n=0;while(n<j->count&&j->saved[n].reg!=reg)++n;
        if(n==j->count){
            if(n==Ace6RpmhJournalMax){j->denied++;return;}
            const uint32_t before=j->io->read(j->io->context,reg);
            if(before==UINT32_MAX){j->denied++;return;}
            j->saved[j->count++]=(Ace6RpmhSaved){reg,before};
        }
        if(reg>=Sm8750RpmhTcsBase&&(reg-Sm8750RpmhTcsBase)%Sm8750RpmhTcsStride==j->control &&
           (value&Sm8750RpmhAmcTrigger))j->triggered=1;
    }
    j->io->write(j->io->context,reg,value);
}
static void Ace6RpmhDelay(void *cookie,unsigned us)
{
    Ace6RpmhJournal *j=(Ace6RpmhJournal *)cookie;j->io->delay(j->io->context,us);
}
static inline int Ace6RpmhRestore(Ace6RpmhJournal *j,uint32_t slot)
{
    if(!j->count)return !j->denied;
    if(slot>=Sm8750RpmhActiveTcs)return 0;
    const Sm8750RpmhIo *io=j->io;const uint32_t b=Sm8750RpmhTcsBase+slot*Sm8750RpmhTcsStride,bit=1u<<slot;
    if(io->read(io->context,b+j->status)!=1||io->read(io->context,b+j->control)||
       io->read(io->context,b+j->enable)||io->read(io->context,b+j->wait)||
       (io->read(io->context,Sm8750RpmhTcsBase+4)&bit))return 0;
    for(unsigned n=j->count;n>0;--n) {
        const Ace6RpmhSaved *p=&j->saved[n-1];uint32_t value=p->value;
        if(p->reg==Sm8750RpmhTcsBase){
            const uint32_t current=io->read(io->context,p->reg);
            value=(current&~bit)|(value&bit); /* never restore unrelated IRQ bits */
        } else if((p->reg-Sm8750RpmhTcsBase)/Sm8750RpmhTcsStride!=slot)return 0;
        io->write(io->context,p->reg,value);
        unsigned tries=0;while(io->read(io->context,p->reg)!=value){
            if(++tries==Sm8750RpmhReadbackTries)return 0;io->delay(io->context,1);
        }
    }
    j->restored=1;return 1;
}
static inline int Ace6RpmhRun(Ace6RpmhBridge *s,const Ace6RpmhLockOps *ops,Ace6RpmhRaw raw,
                             const Sm8750RpmhIo *io,const Sm8750RpmhCmd *cmd,unsigned n,uint32_t wait,
                             Sm8750RpmhResult *out)
{
    if(!out)return Sm8750RpmhArgument;
    memset(out,0,sizeof *out);out->tcs=UINT32_MAX;
    if(!s||!ops||!raw||!ops->thread_ok||!ops->try_lock||!ops->unlock||!ops->wait||
       !io||!io->read||!io->write||!io->delay||!cmd||!n||n>Sm8750RpmhMaxCommands||!wait||
       (wait&~((1u<<n)-1u)))return Sm8750RpmhArgument;
    if(!ops->thread_ok(ops->cookie))return Sm8750RpmhUnsupported;
    __atomic_fetch_add(&s->calls,1,__ATOMIC_RELAXED);
    uint32_t idle=0;
    if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE)||
       !__atomic_compare_exchange_n(&s->phase,&idle,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)){
        __atomic_fetch_add(&s->busy,1,__ATOMIC_RELAXED);return Sm8750RpmhBusy;
    }
    unsigned attempts=0;
    while(!ops->try_lock(ops->cookie)){
        if(++attempts==Ace6RpmhLockPolls){
            __atomic_fetch_add(&s->busy,1,__ATOMIC_RELAXED);
            __atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return Sm8750RpmhBusy;
        }ops->wait(ops->cookie,1000);
    }
    __atomic_fetch_add(&s->locks,1,__ATOMIC_RELAXED);s->waits+=attempts;
    if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE)){
        ops->unlock(ops->cookie);__atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return Sm8750RpmhBusy;
    }
    memset(&s->journal,0,sizeof s->journal);s->journal.io=io;
    const Sm8750RpmhIo wrapped={&s->journal,Ace6RpmhRead,Ace6RpmhWrite,Ace6RpmhDelay};
    __atomic_fetch_add(&s->transactions,1,__ATOMIC_RELAXED);
    int rc=raw(&wrapped,cmd,n,wait,out);s->original_status=rc;
    const int clean=Ace6RpmhRestore(&s->journal,out->tcs);
    if(!clean){
        s->retained_tcs=out->tcs;__atomic_fetch_add(&s->quarantines,1,__ATOMIC_RELAXED);
        if(!rc)rc=Sm8750RpmhIoError;
    }else if(s->journal.restored)__atomic_fetch_add(&s->restores,1,__ATOMIC_RELAXED);
    s->last_status=rc;
    ops->unlock(ops->cookie);__atomic_store_n(&s->phase,clean?0u:2u,__ATOMIC_RELEASE);
    return rc;
}

/* SPDX-License-Identifier: MIT */
static Ace6RpmhBridge ace6_rpmh_bridge;
#ifndef ACE6_GPU_RPMH_HOST
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/clock.h>
#include <machine/machine_routines.h>
extern lck_mtx_t hakios_rsc_lock;
static int ace6_rpmh_thread(void *p){(void)p;return !ml_at_interrupt_context()&&ml_get_interrupts_enabled();}
static int ace6_rpmh_try(void *p){(void)p;return lck_mtx_try_lock(&hakios_rsc_lock);}
static void ace6_rpmh_unlock(void *p){(void)p;lck_mtx_unlock(&hakios_rsc_lock);}
static void ace6_rpmh_wait(void *p,unsigned us){
    (void)p;assert_wait_timeout((event_t)&ace6_rpmh_bridge,THREAD_UNINT,us,NSEC_PER_USEC);thread_block(THREAD_CONTINUE_NULL);
}
static const Ace6RpmhLockOps ace6_rpmh_ops={NULL,ace6_rpmh_thread,ace6_rpmh_try,ace6_rpmh_unlock,ace6_rpmh_wait};
#else
extern const Ace6RpmhLockOps ace6_rpmh_ops;
#endif
int Sm8750RpmhWriteActive(const Sm8750RpmhIo *io,const Sm8750RpmhCmd *cmd,unsigned n,uint32_t wait,Sm8750RpmhResult *out)
{
    return Ace6RpmhRun(&ace6_rpmh_bridge,&ace6_rpmh_ops,ace6_rpmh_raw_write,io,cmd,n,wait,out);
}
int hakios_ace6_gpu_rpmh_prepare_return(void);
int hakios_ace6_gpu_rpmh_can_return(void);
const Ace6RpmhBridge *hakios_ace6_gpu_rpmh_state(void);
int hakios_ace6_gpu_rpmh_background_begin(void);
void hakios_ace6_gpu_rpmh_background_end(void);
int hakios_ace6_gpu_rpmh_prepare_return(void){return Ace6RpmhPrepareReturn(&ace6_rpmh_bridge);}
int hakios_ace6_gpu_rpmh_can_return(void){return Ace6RpmhCanReturn(&ace6_rpmh_bridge);}
const Ace6RpmhBridge *hakios_ace6_gpu_rpmh_state(void){return &ace6_rpmh_bridge;}
int hakios_ace6_gpu_rpmh_background_begin(void){return Ace6RpmhBackgroundBegin(&ace6_rpmh_bridge);}
void hakios_ace6_gpu_rpmh_background_end(void){Ace6RpmhBackgroundEnd(&ace6_rpmh_bridge);}

#endif
