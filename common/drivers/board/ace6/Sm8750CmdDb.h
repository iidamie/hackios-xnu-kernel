/* SPDX-License-Identifier: MIT */
#ifndef SM8750_CMD_DB_H
#define SM8750_CMD_DB_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* AOP command database and the RPMh resources needed for Adreno 830. */
typedef struct Sm8750CmdDbIo {
    void *context;
    uint32_t (*read)(void *context, uint32_t offset);
} Sm8750CmdDbIo;

enum {
    Sm8750RpmhOk = 0,
    Sm8750RpmhNotFound = -19,
    Sm8750RpmhArgument = -22,
    Sm8750RpmhNoData = -61,
    Sm8750RpmhCorrupt = -71,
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
    Sm8750RpmhKernelStackBytes = 16384,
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

/* Copy the whole region with aligned 32-bit reads (Device memory: no memcpy). Checks the magic
 * first and reads nothing else when it is wrong. */
int Sm8750CmdDbCopy(const Sm8750CmdDbIo *db, Sm8750CmdDb *out);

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

#ifdef __cplusplus
}
#endif
#endif
