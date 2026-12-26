/* SPDX-License-Identifier: MIT */
#ifndef SM8750_SOC_INFO_H
#define SM8750_SOC_INFO_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* SoC identity of the SM8750 (A830) for board input stage S0.
 *
 * SMEM (reserved region 0x81D00000, 2 MiB) is read the way Linux drivers/soc/qcom/smem.c reads a
 * partitioned SMEM (version 12): the partition table ("$TOC") in the last 4 KiB, the global partition
 * (host0 == host1 == 0xFFFE, "$PRT") it points at, then item 137 (SMEM_HW_SW_BUILD_ID, struct socinfo):
 * first in the uncached list, then, only if it is not there, in the cached list at the partition's end.
 *
 * On PKX110 only [0x1000, 0x9E000) (the global partition) and [0x1FF000, 0x200000) (the partition
 * table) of the window can be read; any other page takes a synchronous external abort. Every access
 * here is an aligned 32-bit read through one guard that refuses, without issuing it, any read outside
 * both the readable pages and the structure being parsed. The SMEM header page (offset 0) is never read:
 * the partition table alone identifies the partitioned layout. The board maps the window Device-nGnRE
 * (kIOMapInhibitCache), or maps just the two readable ranges and dispatches read32 on the offset: a
 * cacheable or write-combined mapping of the whole window would let the CPU prefetch the faulting pages.
 */

enum {
    Sm8750SmemBytes = 0x200000,
    Sm8750SmemTocOffset = 0x1ff000,            /* partition table: last 4 KiB */
    Sm8750SmemGlobalStart = 0x1000,            /* readable on PKX110: the global partition */
    Sm8750SmemGlobalEnd = 0x9e000,
    Sm8750SmemSocInfoItem = 137,               /* SMEM_HW_SW_BUILD_ID */
};

/* One mapped window. Offsets are bytes from the window base; read32 is only ever called with an
 * aligned offset the guard accepted. Nonzero return = the access failed (host models). */
typedef struct {
    void *cookie;
    int (*read32)(void *cookie, uint32_t offset, uint32_t *value);
} Sm8750SocInfoIo;

typedef enum {
    Sm8750SocInfoOk,
    Sm8750SocInfoArgument,
    Sm8750SocInfoIoError,
    Sm8750SocInfoOutOfBounds,     /* a read would leave the readable pages or the structure: not issued */
    Sm8750SocInfoNoTable,         /* no "$TOC", unknown version, bad entry count */
    Sm8750SocInfoNoPartition,     /* no global entry in the table */
    Sm8750SocInfoBadPartition,    /* entry or "$PRT" header inconsistent, or more than one global entry */
    Sm8750SocInfoCorrupt,         /* item list: canary, sizes, alignment */
    Sm8750SocInfoMissing,         /* item 137 is not in the global partition */
    Sm8750SocInfoShort,           /* item 137 too small for id and version */
} Sm8750SocInfoStatus;

/* struct socinfo fields (Linux include/linux/soc/qcom/socinfo.h); fmt = major << 16 | minor. */
enum {
    Sm8750SocInfoFmtRaw = 0x2,                 /* raw_id, raw_ver */
    Sm8750SocInfoFmtFeature = 0x10,            /* feature_code, pcode (0.16) */
    Sm8750SocInfoFlagNoFeature = 1u << 0,      /* fmt < 0.16 or the item ends before pcode */
    Sm8750SocInfoFlagUncached = 1u << 1,       /* item found in the uncached list (else cached) */
};

typedef struct {
    uint32_t fmt, id, revision;                /* socinfo fmt, id (618 on PKX110), ver */
    uint32_t raw_id, raw_revision;             /* 0 when fmt < 0.2 */
    uint32_t feature_code, pcode;              /* as stored; 0 when absent */
    uint32_t soc_code;                         /* KGSL adreno_read_soc_code(): pcode << 16 | feature code */
    uint32_t flags;
    uint32_t item_offset, item_bytes;          /* item 137 data, from the SMEM base */
    uint32_t partition_offset, partition_bytes, cacheline;
    uint32_t reads;                            /* 32-bit reads issued */
    uint32_t last_offset;                      /* last offset read or refused */
} Sm8750SocInfo;

/* Global partition only. On error discard the output, which may be partial. */
Sm8750SocInfoStatus Sm8750SmemReadItemPrefix(const Sm8750SocInfoIo *smem, uint16_t item,
                                           uint32_t *words, uint32_t bytes);

/* Fills *info (also on failure, as far as the walk got). */
Sm8750SocInfoStatus Sm8750SocInfoRead(const Sm8750SocInfoIo *smem, Sm8750SocInfo *info);

/* KGSL soc_code: the feature code (0 if above the internal range 0xF1..0x100); for internal SKUs the
 * pcode in bits [31:16]. Pure. */
uint32_t Sm8750SocCode(uint32_t fmt, uint32_t feature_code, uint32_t pcode);

#ifdef __cplusplus
}
#endif
#endif
