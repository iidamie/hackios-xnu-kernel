#include <libkern/libkern.h>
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
static __attribute__((unused)) inline int Ace6RpmhCanReturn(const Ace6RpmhBridge *s)
{
    return !__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE)&&!__atomic_load_n(&s->background,__ATOMIC_ACQUIRE);
}
static __attribute__((unused)) inline int Ace6RpmhPrepareReturn(Ace6RpmhBridge *s)
{
    __atomic_store_n(&s->closing,1,__ATOMIC_RELEASE);
    return Ace6RpmhCanReturn(s);
}
static __attribute__((unused)) inline int Ace6RpmhBackgroundBegin(Ace6RpmhBridge *s)
{
    if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE))return 0;
    __atomic_fetch_add(&s->background,1,__ATOMIC_ACQ_REL);
    if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE)){
        __atomic_fetch_sub(&s->background,1,__ATOMIC_RELEASE);return 0;
    }return 1;
}
static __attribute__((unused)) inline void Ace6RpmhBackgroundEnd(Ace6RpmhBridge *s)
{
    __atomic_fetch_sub(&s->background,1,__ATOMIC_RELEASE);
}
/* kind: 1 normal writable config, 2 W1C IRQ clear, 3 readable status. */
static __attribute__((unused)) inline unsigned Ace6RpmhRegister(const Ace6RpmhJournal *j,uint32_t reg)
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
static __attribute__((unused)) inline int Ace6RpmhRestore(Ace6RpmhJournal *j,uint32_t slot)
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
static __attribute__((unused)) inline int Ace6RpmhRun(Ace6RpmhBridge *s,const Ace6RpmhLockOps *ops,Ace6RpmhRaw raw,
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

/* A RAM register model, not a physical RSC mapping. It supplies completion
 * and W1C behavior for the real upstream transaction body. */
typedef struct {
    uint32_t regs[0x1800/4];
    uint32_t wait,control,status,enable,msgid,stride;
    uint32_t reads,writes,triggers,delays,bad,assertions;
    uint32_t timeout,partial,irq_extra,drop_reg,drop_value;
    int (*lock_owned)(void *);
    void *lock_cookie;
} Ace6RpmhRam;
static __attribute__((unused)) inline void Ace6RpmhRamInit(Ace6RpmhRam *m,unsigned major,unsigned commands)
{
    memset(m,0,sizeof *m);
    m->wait=major==2?0x10:0x20;m->control=m->wait+4;m->status=m->wait+8;m->enable=m->wait+12;
    m->msgid=major==2?0x30:0x34;m->stride=major==2?20:24;
    m->regs[0]=major<<16;m->regs[3]=commands<<27|8u<<12;
    m->regs[Sm8750RpmhTcsBase/4]=0x87;
    for(unsigned s=0;s<3;++s) {
        uint32_t b=Sm8750RpmhTcsBase+s*Sm8750RpmhTcsStride;
        m->regs[(b+m->status)/4]=1;
        for(unsigned n=0;n<commands;++n)for(unsigned f=0;f<3;++f)
            m->regs[(b+m->msgid+n*m->stride+4*f)/4]=0x5a000000u+b+n*16+f;
    }
}
static int Ace6RpmhRamAccess(Ace6RpmhRam *m,uint32_t reg)
{
    if((reg&3)||reg>=sizeof m->regs){m->bad++;return 0;}
    if(m->lock_owned) {m->assertions++;if(!m->lock_owned(m->lock_cookie)){m->bad++;return 0;}}
    return 1;
}
static uint32_t Ace6RpmhRamRead(void *p,uint32_t reg)
{
    Ace6RpmhRam *m=(Ace6RpmhRam *)p;
    if(!Ace6RpmhRamAccess(m,reg))return UINT32_MAX;
    m->reads++;return m->regs[reg/4];
}
static void Ace6RpmhRamWrite(void *p,uint32_t reg,uint32_t value)
{
    Ace6RpmhRam *m=(Ace6RpmhRam *)p;
    if(!Ace6RpmhRamAccess(m,reg))return;
    m->writes++;
    if(m->triggers&&reg==m->drop_reg&&value==m->drop_value)return;
    if(reg==Sm8750RpmhTcsBase+8){m->regs[(Sm8750RpmhTcsBase+4)/4]&=~value;return;}
    m->regs[reg/4]=value;
    for(unsigned s=0;s<3;++s){
        const uint32_t b=Sm8750RpmhTcsBase+s*Sm8750RpmhTcsStride;
        if(reg!=b+m->control||!(value&Sm8750RpmhAmcTrigger))continue;
        m->triggers++;m->regs[Sm8750RpmhTcsBase/4]|=m->irq_extra;
        m->regs[(b+m->status)/4]=m->timeout?0:1;
        if(!m->timeout)m->regs[(Sm8750RpmhTcsBase+4)/4]|=1u<<s;
        const uint32_t enable=m->regs[(b+m->enable)/4];
        for(unsigned n=0;n<16;++n)if(enable&(1u<<n))
            m->regs[(b+m->msgid+n*m->stride+12)/4]=(m->timeout||(m->partial&&!(enable>>(n+1))))?0:0x10100;
    }
}
static void Ace6RpmhRamDelay(void *p,unsigned us){(void)us;((Ace6RpmhRam *)p)->delays++;}
static __attribute__((unused)) inline int Ace6RpmhRamRestored(const Ace6RpmhRam *m,unsigned commands)
{
    if(m->bad)return 0;
    for(unsigned s=0;s<3;++s){
        uint32_t b=Sm8750RpmhTcsBase+s*Sm8750RpmhTcsStride;
        if(m->regs[(b+m->control)/4]||m->regs[(b+m->wait)/4]||m->regs[(b+m->enable)/4])return 0;
        for(unsigned n=0;n<commands;++n)for(unsigned f=0;f<3;++f)
            if(m->regs[(b+m->msgid+n*m->stride+4*f)/4]!=0x5a000000u+b+n*16+f)return 0;
    }
    return m->regs[Sm8750RpmhTcsBase/4]==(0x87|m->irq_extra)&&!m->regs[(Sm8750RpmhTcsBase+4)/4];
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

/* Include Sm8750Rpmh.h first. Shared HLOS votes have no readable prior value.
 * Request each rail's table maximum, never a guessed lower floor; retain the
 * requests until a hardware reset. Restored TCS configuration is a separate fact. */
typedef struct {
    int first,repeat;
    uint32_t passed,idempotent,mx,cx,mx_vlvl,cx_vlvl,sent,held;
} Ace6HostRailReport;
static __attribute__((unused)) inline int Ace6HostRailRun(Sm8750RpmhHost *host,Ace6HostRailReport *report)
{
    if(!host||!host->res||!host->drv2||!report)return Sm8750RpmhArgument;
    memset(report,0,sizeof *report);report->repeat=Sm8750RpmhArgument;
    /* An existing host session is not reused or reset by this diagnostic. */
    if(host->held||host->sent)return Sm8750RpmhBusy;
    uint32_t mx=0,cx=0;
    int rc=Sm8750RpmhArcTop(&host->res->mx,&mx);
    if(!rc)rc=Sm8750RpmhArcTop(&host->res->cx,&cx);
    if(rc)return rc;
    if(host->res->mx.vlvl[mx]<Sm8750RpmhLowSvs||host->res->cx.vlvl[cx]<Sm8750RpmhLowSvs||
       host->res->mx.addr==host->res->cx.addr)return Sm8750RpmhCorrupt;
    report->first=Sm8750RpmhHostRails(host,1);
    report->sent=host->sent;report->held=host->held;
    if(report->first)return report->first;
    report->mx=host->mx_hlvl;report->cx=host->cx_hlvl;
    if(report->mx>=host->res->mx.count||report->cx>=host->res->cx.count)return Sm8750RpmhCorrupt;
    report->mx_vlvl=host->res->mx.vlvl[report->mx];
    report->cx_vlvl=host->res->cx.vlvl[report->cx];
    const uint32_t sent=host->sent;
    report->repeat=Sm8750RpmhHostRails(host,1);
    report->idempotent=!report->repeat&&host->sent==sent;
    report->passed=report->idempotent&&sent==1&&host->held==Sm8750RpmhHeldRails&&
        host->request.count==2&&host->request.wait_mask==3&&
        host->request.cmd[0].addr==host->res->mx.addr&&host->request.cmd[0].data==report->mx&&
        host->request.cmd[1].addr==host->res->cx.addr&&host->request.cmd[1].data==report->cx&&
        report->mx_vlvl>=Sm8750RpmhLowSvs&&report->cx_vlvl>=Sm8750RpmhLowSvs;
    return report->passed?Sm8750RpmhOk:Sm8750RpmhCorrupt;
}

/* SPDX-License-Identifier: MIT */

/* Include Sm8750Rpmh.h first. Pure diagnostic request preparation only.
 * Shared effective HLOS votes have no readable prior state. Choose table
 * maxima, memory first, and retain until reset, as Ace6HostRailRun does for
 * MX/CX. The caller sends only via the common mutex/journal bridge and holds
 * background admission and mappings on any uncertain transaction. No off
 * request or guessed inherited vote exists in this interface.
 */
static __attribute__((unused)) inline int Ace6GxRailPlan(const Sm8750RpmhResources *res,Sm8750RpmhRequest *out)
{
 if(!out)return Sm8750RpmhArgument;memset(out,0,sizeof *out);
 if(!res)return Sm8750RpmhArgument;
 const Sm8750RpmhArc *gfx=&res->gfx,*gmxc=&res->gmxc;
 uint32_t g=0,m=0;int rc=Sm8750RpmhArcTop(gfx,&g);if(rc)return rc;
 if(!gfx->addr||gfx->addr==res->mx.addr||gfx->addr==res->cx.addr||
  gfx->vlvl[g]<Sm8750RpmhLowSvs)return Sm8750RpmhCorrupt;
 if(gmxc->present&&gmxc->count>Sm8750RpmhArcMaxLevels)return Sm8750RpmhCorrupt;
 unsigned has_memory=0;
 if(gmxc->present)for(unsigned n=0;n<gmxc->count;++n)if(gmxc->vlvl[n])has_memory=1;
 /* A present all-zero dummy ARC is not a rail request. */
 if(has_memory){
  rc=Sm8750RpmhArcTop(gmxc,&m);if(rc)return rc;
  if(!gmxc->vlvl[m])has_memory=0;
 }
 if(has_memory){
  if(!gmxc->addr||gmxc->addr==gfx->addr||gmxc->addr==res->mx.addr||gmxc->addr==res->cx.addr||
   gmxc->vlvl[m]<Sm8750RpmhLowSvs)return Sm8750RpmhCorrupt;
  out->cmd[0]=(Sm8750RpmhCmd){gmxc->addr,m};out->count=1;
 }
 out->cmd[out->count++]=(Sm8750RpmhCmd){gfx->addr,g};out->wait_mask=(1u<<out->count)-1;
 return Sm8750RpmhOk;
}
/* SPDX-License-Identifier: MIT */
#include <kern/thread.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/clock.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
extern lck_mtx_t hakios_rsc_lock;
extern kern_return_t thread_terminate(thread_t);
extern void hakios_tl(const char *,...) __printflike(1,2);
extern void hakios_ace6_gpu_inputs_schedule_return(void);
extern int hakios_ace6_gpu_rpmh_can_return(void);
extern const Ace6RpmhBridge *hakios_ace6_gpu_rpmh_state(void);
extern int hakios_ace6_gpu_rpmh_background_begin(void);
extern void hakios_ace6_gpu_rpmh_background_end(void);
static uint32_t ace6_rpmh_worker_stage,ace6_rpmh_worker_release;
static Ace6RpmhRam ace6_rpmh_ram;
static void ace6_rpmh_sleep(unsigned ms)
{
    assert_wait_timeout((event_t)&ace6_rpmh_worker_stage,THREAD_UNINT,ms,NSEC_PER_MSEC);
    thread_block(THREAD_CONTINUE_NULL);
}
static void ace6_rpmh_holder(void *p,wait_result_t r)
{
    (void)p;(void)r;
    lck_mtx_lock(&hakios_rsc_lock);
    __atomic_store_n(&ace6_rpmh_worker_stage,1,__ATOMIC_RELEASE);
    for(unsigned n=0;n<1000&&!__atomic_load_n(&ace6_rpmh_worker_release,__ATOMIC_ACQUIRE);++n)ace6_rpmh_sleep(1);
    lck_mtx_unlock(&hakios_rsc_lock);
    hakios_ace6_gpu_rpmh_background_end();
    __atomic_store_n(&ace6_rpmh_worker_stage,2,__ATOMIC_RELEASE);
    thread_terminate(current_thread());
}
static int ace6_rpmh_owned(void *p)
{
    (void)p;lck_mtx_assert(&hakios_rsc_lock,LCK_MTX_ASSERT_OWNED);return 1;
}
/* SPDX-License-Identifier: MIT */
#include <mach/mach_types.h>
#include <mach/vm_param.h>
#include <vm/memory_types.h>
#include <arm/memory_types.h>
extern vm_offset_t ml_io_map_unmappable(vm_offset_t,vm_size_t,unsigned int);
extern void ml_io_unmap(vm_offset_t,vm_size_t);
static Ace6IoWindow a6hr_db_window,a6hr_rsc_window;
static Sm8750CmdDb a6hr_db;
static Sm8750RpmhResources a6hr_resources;
static Sm8750RpmhHost a6hr_host;
static unsigned a6hr_reads,a6hr_writes,a6hr_denied,a6hr_delays;
static unsigned a6hr_ready;
int hakios_ace6_gpu_host_rails_ready(void);
int hakios_ace6_gpu_host_rails_ready(void)
{
    const Ace6RpmhBridge *s=hakios_ace6_gpu_rpmh_state();
    return __atomic_load_n(&a6hr_ready,__ATOMIC_ACQUIRE)&&!__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE)&&
           !__atomic_load_n(&s->quarantines,__ATOMIC_ACQUIRE);
}
static uintptr_t a6hr_map(void *p,uint64_t pa,uint64_t bytes){(void)p;return ml_io_map_unmappable(pa,bytes,VM_WIMG_IO);}
static int a6hr_unmap(void *p,uintptr_t base,uint64_t bytes){(void)p;ml_io_unmap(base,bytes);return 0;}
static const Ace6IoWindowOps a6hr_maps={NULL,a6hr_map,a6hr_unmap};
static uint32_t a6hr_db_read(void *p,uint32_t offset)
{
    (void)p;if(!a6hr_db_window.active||(offset&3)||offset>=Sm8750CmdDbBytes){a6hr_denied++;return UINT32_MAX;}
    __asm__ volatile("dsb sy":::"memory");
    const uint32_t value=*(volatile const uint32_t *)(a6hr_db_window.address+offset);
    __asm__ volatile("dsb sy":::"memory");return value;
}
static uint32_t a6hr_read(void *p,uint32_t offset)
{
    (void)p;lck_mtx_assert(&hakios_rsc_lock,LCK_MTX_ASSERT_OWNED);
    if(!a6hr_rsc_window.active||(offset&3)||offset>=0x1800){a6hr_denied++;return UINT32_MAX;}
    __asm__ volatile("dsb sy":::"memory");
    const uint32_t value=*(volatile const uint32_t *)(a6hr_rsc_window.address+offset);
    __asm__ volatile("dsb sy":::"memory");a6hr_reads++;return value;
}
static void a6hr_write(void *p,uint32_t offset,uint32_t value)
{
    (void)p;lck_mtx_assert(&hakios_rsc_lock,LCK_MTX_ASSERT_OWNED);
    const Ace6RpmhBridge *s=hakios_ace6_gpu_rpmh_state();
    const unsigned kind=Ace6RpmhRegister(&s->journal,offset);
    if(!a6hr_rsc_window.active||(offset&3)||offset>=0x1800||(kind!=1&&kind!=2)){a6hr_denied++;return;}
    *(volatile uint32_t *)(a6hr_rsc_window.address+offset)=value;
    __asm__ volatile("dsb sy":::"memory");a6hr_writes++;
}
static void a6hr_delay(void *p,unsigned us){(void)p;a6hr_delays++;delay_for_interval(us,NSEC_PER_USEC);}
static const Sm8750RpmhIo a6hr_rsc_io={NULL,a6hr_read,a6hr_write,a6hr_delay};
static void ace6_gpu_host_rail_probe(void)
{
    if(!hakios_ace6_gpu_rpmh_background_begin()){hakios_tl("ACE6 GPU HOST RAILS BLOCKED; admission closed.\n");return;}
    int copy=Sm8750RpmhIoError,parsed=Sm8750RpmhArgument,status=Sm8750RpmhArgument;
    Ace6HostRailReport report={0};
    uintptr_t db=Ace6IoWindowOpen(&a6hr_db_window,&a6hr_maps,0x81c60000,Sm8750CmdDbBytes,PAGE_SIZE);
    if(db){
        const Sm8750RpmhIo io={NULL,a6hr_db_read,NULL,NULL};
        copy=Sm8750CmdDbCopy(&io,&a6hr_db);
        if(!copy)parsed=Sm8750RpmhResourcesParse(&a6hr_db,&a6hr_resources);
        (void)Ace6IoWindowClose(&a6hr_db_window,&a6hr_maps,db,Sm8750CmdDbBytes);
    }
    bzero(&a6hr_db,sizeof a6hr_db);
    if(!copy&&!parsed&&!a6hr_db_window.active&&!a6hr_db_window.errors){
        if(Ace6IoWindowOpen(&a6hr_rsc_window,&a6hr_maps,0x16520000,0x10000,PAGE_SIZE)){
            Sm8750RpmhHostInit(&a6hr_host,&a6hr_rsc_io,&a6hr_resources);
            status=Ace6HostRailRun(&a6hr_host,&report);
        }
    }
    const Ace6RpmhBridge *s=hakios_ace6_gpu_rpmh_state();
    /* A retained/triggered TCS must keep its mapping and background admission. */
    if(!__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE)&&a6hr_rsc_window.active)
        (void)Ace6IoWindowClose(&a6hr_rsc_window,&a6hr_maps,a6hr_rsc_window.address,0x10000);
    if(!a6hr_db_window.active&&!a6hr_rsc_window.active)hakios_ace6_gpu_rpmh_background_end();
    const int pass=!copy&&!parsed&&!status&&report.passed&&!a6hr_denied&&s->transactions==1&&s->restores==1&&
        !s->quarantines&&!s->journal.denied&&!a6hr_db_window.errors&&!a6hr_rsc_window.errors&&hakios_ace6_gpu_rpmh_can_return();
    __atomic_store_n(&a6hr_ready,(unsigned)pass,__ATOMIC_RELEASE);
    hakios_tl("ace6-gpu-rails: db=%d parse=%d failed=%u rc=%d repeat=%d idempotent=%u\n",copy,parsed,a6hr_resources.failed,status,report.repeat,report.idempotent);
    hakios_tl("ace6-gpu-rails: MX addr=%x hlvl=%u vlvl=%x CX addr=%x hlvl=%u vlvl=%x held=%x sent=%u\n",a6hr_resources.mx.addr,report.mx,report.mx_vlvl,a6hr_resources.cx.addr,report.cx,report.cx_vlvl,a6hr_host.held,a6hr_host.sent);
    hakios_tl("ace6-gpu-rails: HW=%x CONFIG=%x tcs=%u step=%u status=%x commands=%x/%x polls=%u irq=%x\n",a6hr_host.last.hardware,a6hr_host.last.config,a6hr_host.last.tcs,a6hr_host.last.step,a6hr_host.last.status,a6hr_host.last.command[0],a6hr_host.last.command[1],a6hr_host.last.polls,a6hr_host.last.irq_status);
    hakios_tl("ace6-gpu-rails: phase=%u locks=%u transactions=%u restores=%u quarantines=%u journal=%u denied=%u background=%u\n",__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE),s->locks,s->transactions,s->restores,s->quarantines,s->journal.count,s->journal.denied,__atomic_load_n(&s->background,__ATOMIC_ACQUIRE));
    hakios_tl("ace6-gpu-rails: reads=%u writes=%u denied=%u waits=%u MAP db=%u/%u rsc=%u/%u active=%u errors=%u can-return=%u\n",a6hr_reads,a6hr_writes,a6hr_denied,a6hr_delays,a6hr_db_window.maps,a6hr_db_window.releases,a6hr_rsc_window.maps,a6hr_rsc_window.releases,a6hr_db_window.active+a6hr_rsc_window.active,a6hr_db_window.errors+a6hr_rsc_window.errors,hakios_ace6_gpu_rpmh_can_return());
    hakios_tl("ACE6 GPU HOST RAILS %s; TCS restored, shared top votes retained until reset; no GPU or GMU started.\n",pass?"PASS":"BLOCKED");
    hakios_ace6_gpu_inputs_schedule_return();
}

/* SPDX-License-Identifier: MIT */
/* Compiled with XnuHostRailProbe, sharing its parsed resources and guarded
 * RSC accessors. No independent raw WriteActive entry is exposed. */
static unsigned a6gx_rail_called,a6gx_rail_pass;
int hakios_ace6_gpu_gx_rails_retain(void);
int hakios_ace6_gpu_gx_rails_retain(void)
{
 if(a6gx_rail_called++||!hakios_ace6_gpu_host_rails_ready()||
  a6hr_rsc_window.active||!hakios_ace6_gpu_rpmh_background_begin())return 0;
 Sm8750RpmhRequest request={0};Sm8750RpmhResult result={0};
 int rc=Ace6GxRailPlan(&a6hr_resources,&request);
 if(!rc&&!Ace6IoWindowOpen(&a6hr_rsc_window,&a6hr_maps,0x16520000,0x10000,PAGE_SIZE))rc=Sm8750RpmhIoError;
 if(!rc)rc=Sm8750RpmhSend(&a6hr_rsc_io,&request,&result);
 const Ace6RpmhBridge *s=hakios_ace6_gpu_rpmh_state();
 const int idle=!__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE)&&!s->quarantines&&(!s->journal.count||s->journal.restored)&&!s->journal.denied;
 if(idle&&a6hr_rsc_window.active)(void)Ace6IoWindowClose(&a6hr_rsc_window,&a6hr_maps,a6hr_rsc_window.address,0x10000);
 if(idle&&!a6hr_rsc_window.active)hakios_ace6_gpu_rpmh_background_end();
 a6gx_rail_pass=!rc&&idle&&!a6hr_rsc_window.active&&!a6hr_rsc_window.errors&&!a6hr_denied;
 hakios_tl("ace6-gx-rails: rc=%d pass=%u count=%u mask=%x retained=1\n",rc,a6gx_rail_pass,request.count,request.wait_mask);
 for(unsigned n=0;n<request.count;++n)hakios_tl("ace6-gx-rails: entry=%u addr=%x level=%u\n",n,request.cmd[n].addr,request.cmd[n].data);
 hakios_tl("ace6-gx-rails: phase=%u journal=%u quarantine=%u rsc-active=%u\n",s->phase,s->journal.count,s->quarantines,a6hr_rsc_window.active);
 return (int)a6gx_rail_pass;
}

void hakios_ace6_gpu_rpmh_init(void);
void hakios_ace6_gpu_rpmh_init(void)
{
    uint32_t enabled=0;PE_parse_boot_argn("ace6_gpu_rpmh",&enabled,sizeof enabled);
    if(enabled==2){ace6_gpu_host_rail_probe();return;}
    if(enabled!=1)return;
    const Sm8750RpmhCmd cmd={0x5000c,0x60000001};
    Sm8750RpmhResult result;Ace6RpmhRamInit(&ace6_rpmh_ram,3,8);ace6_rpmh_ram.lock_owned=ace6_rpmh_owned;
    const Sm8750RpmhIo io={&ace6_rpmh_ram,Ace6RpmhRamRead,Ace6RpmhRamWrite,Ace6RpmhRamDelay};
    thread_t worker;bool launched=false;
    if(hakios_ace6_gpu_rpmh_background_begin()) {
        if(kernel_thread_start(ace6_rpmh_holder,NULL,&worker)==KERN_SUCCESS){launched=true;thread_deallocate(worker);}
        else hakios_ace6_gpu_rpmh_background_end();
    }
    for(unsigned n=0;launched&&n<1000&&!__atomic_load_n(&ace6_rpmh_worker_stage,__ATOMIC_ACQUIRE);++n)ace6_rpmh_sleep(1);
    const bool held=__atomic_load_n(&ace6_rpmh_worker_stage,__ATOMIC_ACQUIRE)==1;
    int busy=Sm8750RpmhBusy;
    if(held)busy=Sm8750RpmhWriteActive(&io,&cmd,1,1,&result);
    bool blocked=held&&busy==Sm8750RpmhBusy&&!ace6_rpmh_ram.reads&&!ace6_rpmh_ram.writes;
    __atomic_store_n(&ace6_rpmh_worker_release,1,__ATOMIC_RELEASE);
    for(unsigned n=0;launched&&n<1000&&__atomic_load_n(&ace6_rpmh_worker_stage,__ATOMIC_ACQUIRE)!=2;++n)ace6_rpmh_sleep(1);
    const bool drained=hakios_ace6_gpu_rpmh_can_return();
    int status=Sm8750RpmhBusy;
    Sm8750RpmhRequest request={0};request.cmd[0]=cmd;request.count=1;request.wait_mask=1;
    if(blocked&&drained)status=Sm8750RpmhSend(&io,&request,&result);
    const Ace6RpmhBridge *s=hakios_ace6_gpu_rpmh_state();
    const bool restored=Ace6RpmhRamRestored(&ace6_rpmh_ram,8);
    const bool pass=launched&&blocked&&drained&&!status&&restored&&s->locks==1&&s->busy==1&&s->transactions==1&&s->restores==1&&!s->quarantines&&hakios_ace6_gpu_rpmh_can_return();
    hakios_tl("ace6-gpu-rpmh: common-held=%u busy=%d zero-io=%u worker=%u background=%u\n",held,busy,blocked,
              __atomic_load_n(&ace6_rpmh_worker_stage,__ATOMIC_ACQUIRE),__atomic_load_n(&s->background,__ATOMIC_ACQUIRE));
    hakios_tl("ace6-gpu-rpmh: send=%d phase=%u locks=%u busy=%u transactions=%u restores=%u quarantines=%u\n",
              status,__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE),s->locks,s->busy,s->transactions,s->restores,s->quarantines);
    hakios_tl("ace6-gpu-rpmh: RAM reads=%u writes=%u triggers=%u assertions=%u bad=%u restored=%u can-return=%u\n",
              ace6_rpmh_ram.reads,ace6_rpmh_ram.writes,ace6_rpmh_ram.triggers,ace6_rpmh_ram.assertions,ace6_rpmh_ram.bad,restored,hakios_ace6_gpu_rpmh_can_return());
    hakios_tl("ACE6 GPU RPMH BRIDGE %s; common mutex and RAM model only, no hardware vote issued.\n",pass?"PASS":"BLOCKED");
    hakios_ace6_gpu_inputs_schedule_return();
}
