/* SPDX-License-Identifier: MIT */
/*
 * Derived from GIT-LINCC/nx789j-hakios-ios26
 * HakiosFairPlayCore.h at f8cc66343be075d99d8eba204110374ce1972001.
 * Shared limits, ABI structures and registry types.
 * Ace 6 keeps the integer-only page-decryption and bounded registry logic;
 * internal identifiers use the Ace 6 prefix while the ioctl ABI is unchanged.
 */
#ifndef ACE6_FAIRPLAY_CORE_TYPES_H
#define ACE6_FAIRPLAY_CORE_TYPES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if !defined(KERNEL) && !defined(ACE6_FP_NO_STDLIB)
#include <stdlib.h>
#endif

#if defined(ACE6_FP_USERSPACE)
#include <sys/ioctl.h>
#elif defined(KERNEL) && !defined(ACE6_FP_NO_IOCCOM)
#include <sys/ioccom.h>
#endif

#if defined(__clang__) || defined(__GNUC__)
#define ACE6_FP_UNUSED __attribute__((unused))
#else
#define ACE6_FP_UNUSED
#endif

/* ============================================================================
 * Constants, Shared UAPI ABI Limits & Status Codes (Aligned with Wave 43 Spec)
 * ============================================================================ */

#define ACE6_FP_ABI_MAGIC               0x484B4650u /* "HKFP" */
#define ACE6_FP_ABI_VERSION             1u

#define ACE6_FP_PAGE_SIZE               4096u
#define ACE6_FP_PAGE_SHIFT              12u
#define ACE6_FP_PAGE_MASK               4095u

#define ACE6_FP_KEY_BYTES               16u
#define ACE6_FP_IV_BYTES                16u
#define ACE6_FP_AES128_RK_BYTES         176u
#define ACE6_FP_RECORD_BYTES            32u         /* [0..15]=wrapped16, [16..31]=page_iv16 */

#define ACE6_FP_CPU_TYPE_ARM64          0x0100000Cu
#define ACE6_FP_SUBTYPE_MASK            0x00FFFFFFu

#define ACE6_FP_MAX_ENTRIES             512u        /* Main binary + Frameworks + PlugIns */
#define ACE6_FP_MAX_PAGES_PER_ENT       262144u     /* 1 GiB encrypted code = 8 MiB records */
#define ACE6_FP_MAX_PAGES_PER_ENTRY     ACE6_FP_MAX_PAGES_PER_ENT
#define ACE6_FP_MAX_TOTAL_REC_MEM       (64u * 1024u * 1024u) /* 64 MiB global ceiling */
#define ACE6_FP_MAX_TOTAL_RECORD_BYTES  ACE6_FP_MAX_TOTAL_REC_MEM
#define ACE6_FP_MAX_SUPF_ARCHS          32u
#define ACE6_FP_MAX_SUPF_BYTES          (64u * 1024u * 1024u)

#define ACE6_FP_REFCNT_MAX              0x7FFFFFFFu
#define ACE6_FP_GEN_MAX                 0x0000FFFFFFFFFFFFULL

/* Registration & entry flags (unknown bits are rejected fail-closed) */
#define ACE6_FP_FLAG_NONE               0u
#define ACE6_FP_FLAG_REPLACE            (1u << 0)   /* Allow replacing differing entry on same key */
#define ACE6_FP_FLAG_ZERO_IV            (1u << 1)   /* Force all-zero 16B CBC IV instead of rec.page_iv */
#define ACE6_FP_VALID_FLAGS             (ACE6_FP_FLAG_REPLACE | ACE6_FP_FLAG_ZERO_IV)
#define ACE6_FP_ENTRY_FLAGS_MASK        (ACE6_FP_FLAG_ZERO_IV)

typedef enum ace6_fp_err {
	ACE6_FP_OK              =   0,
	ACE6_FP_ERR_INVAL       =  -1,
	ACE6_FP_ERR_BOUNDS      =  -2,
	ACE6_FP_ERR_NOT_FOUND   =  -3,
	ACE6_FP_ERR_FULL        =  -4,
	ACE6_FP_ERR_NOMEM       =  -5,
	ACE6_FP_ERR_FORMAT      =  -6,
	ACE6_FP_ERR_UNENCRYPTED =  -7,
	ACE6_FP_ERR_BUSY        =  -8,
	ACE6_FP_ERR_CRYPTO      =  -9,
	ACE6_FP_ERR_EXISTS      = -10,
	ACE6_FP_ERR_STALE       = -11,
} ace6_fp_err_t;

/* ============================================================================
 * Shared Userspace-Kernel UAPI ioctl ABI (/dev/hakios_fp)
 * ============================================================================ */

/* sizeof == 96 bytes, naturally aligned, zero implicit padding */
struct ace6_fp_reg_req {
	uint32_t magic;             /* +0:  ACE6_FP_ABI_MAGIC */
	uint32_t version;           /* +4:  ACE6_FP_ABI_VERSION */
	uint32_t flags;             /* +8:  ACE6_FP_FLAG_* */
	uint32_t dev;               /* +12: stat.st_dev == va.va_fsid */
	uint64_t ino;               /* +16: stat.st_ino == va.va_fileid */
	uint64_t file_size;         /* +24: stat.st_size == va.va_data_size */
	uint64_t slice_offset;      /* +32: slice byte offset in file (Thin=0, 4K aligned) */
	uint32_t cpu_type;          /* +40: e.g. 0x0100000C (CPU_TYPE_ARM64) */
	uint32_t cpu_subtype;       /* +44: Mach-O header cpusubtype */
	uint32_t cryptoff;          /* +48: LC_ENCRYPTION_INFO_64.cryptoff (4K aligned) */
	uint32_t cryptsize;         /* +52: == page_count * 4096 && > 0 */
	uint32_t page_count;        /* +56: in [1, ACE6_FP_MAX_PAGES_PER_ENT] */
	uint32_t reserved0;         /* +60: must be 0 */
	uint8_t  work16[16];        /* +64: SINF-derived 16B working key */
	uint64_t records_user_addr; /* +80: userspace packed uint8_t[page_count][32] ptr */
	uint64_t records_bytes;     /* +88: must == (uint64_t)page_count * 32ULL */
};

/* sizeof == 32 bytes */
struct ace6_fp_unreg_req {
	uint32_t magic;             /* +0:  ACE6_FP_ABI_MAGIC */
	uint32_t version;           /* +4:  ACE6_FP_ABI_VERSION */
	uint32_t dev;               /* +8:  stat.st_dev == va.va_fsid */
	uint32_t cpu_type;          /* +12: 0 = remove all slices for (dev, ino) */
	uint64_t ino;               /* +16: stat.st_ino == va.va_fileid */
	uint32_t cpu_subtype;       /* +24: Mach-O cpusubtype (when cpu_type != 0) */
	uint32_t reserved0;         /* +28: must be 0 */
};

/* sizeof == 80 bytes */
struct ace6_fp_stats {
	uint32_t magic;
	uint32_t version;
	uint32_t reg_count;
	uint32_t max_entries;
	uint64_t total_pages;
	uint64_t total_rec_bytes;
	uint64_t hit_attach;
	uint64_t miss_attach;
	uint64_t pages_decrypted;
	uint64_t decrypt_errors;
	uint64_t idempotent_hits;
	uint64_t unreg_count;
};

#if defined(ACE6_FP_USERSPACE) || (defined(KERNEL) && !defined(ACE6_FP_NO_IOCCOM))
#define ACE6_FP_IOC_REGISTER   _IOW('F', 1, struct ace6_fp_reg_req)
#define ACE6_FP_IOC_UNREGISTER _IOW('F', 2, struct ace6_fp_unreg_req)
#define ACE6_FP_IOC_FLUSH_ALL  _IO('F', 3)
#define ACE6_FP_IOC_GET_STATS  _IOR('F', 4, struct ace6_fp_stats)
#endif

/* ============================================================================
 * Core In-Kernel Engine Data Structures
 * ============================================================================ */

/*
 * Unique slice identity inside the kernel registry.
 * Supports either XNU (fsid_t.val[0], fsid_t.val[1], va_fileid, slice_offset)
 * or POSIX/XNU (st_dev/va_fsid -> fsid_val0, 0 -> fsid_val1, st_ino/va_fileid, slice_offset).
 */
typedef struct Ace6FpSliceKey {
	int32_t  fsid_val0;
	int32_t  fsid_val1;
	uint64_t fileid;
	uint64_t slice_offset;
} Ace6FpSliceKey;

/*
 * Contiguous 32-byte per-page SUPF v3/v5 record (indexed directly by page
 * index p = (page_file_off - (slice_offset + cryptoff)) >> 12).
 */
typedef struct Ace6FpPageRecord {
	uint8_t wrapped16[ACE6_FP_KEY_BYTES];
	uint8_t page_iv[ACE6_FP_IV_BYTES];
} Ace6FpPageRecord;

/*
 * Registration descriptor passed into ace6_fp_registry_register().
 * Callers should wipe work16 after registration.
 */
typedef struct Ace6FpRegParams {
	Ace6FpSliceKey          key;
	uint64_t                  file_size;   /* 0 = unspecified; >0 enforces slice+crypt <= file_size */
	uint32_t                  cpu_type;
	uint32_t                  cpu_subtype;
	uint32_t                  cryptoff;    /* Relative to slice_offset, 4 KB aligned */
	uint32_t                  cryptsize;   /* > 0, multiple of 4096 */
	uint32_t                  flags;       /* ACE6_FP_FLAG_* */
	uint32_t                  page_count;  /* Must equal cryptsize >> 12 */
	uint8_t                   work16[ACE6_FP_KEY_BYTES];
	const Ace6FpPageRecord *records;     /* Contiguous page_count * 32B array */
} Ace6FpRegParams;

/*
 * Allocator dependency injection (used strictly on cold control-plane paths:
 * register / replace / unregister / destroy). Hot-path decrypt performs 0 allocs.
 * free_fn receives exact allocation size so XNU kfree_data(ptr, size) maps 1:1.
 */
typedef struct Ace6FpMemOps {
	void *(*alloc_fn)(size_t bytes, void *ctx);
	void  (*free_fn)(void *ptr, size_t bytes, void *ctx);
	void   *ctx;
} Ace6FpMemOps;

/*
 * Lock dependency injection for registry control-plane operations.
 * In XNU kernel: bind to lck_mtx_lock / lck_mtx_unlock (or external lck_rw_*
 * when calling the *_unlocked snapshot/lookup helpers).
 * When lock_fn == NULL: falls back to an internal atomic acquire/release spinlock.
 * Hot-path page decryption NEVER acquires this lock.
 */
typedef struct Ace6FpLockOps {
	void (*lock_fn)(void *ctx);
	void (*unlock_fn)(void *ctx);
	void  *ctx;
} Ace6FpLockOps;

/*
 * Atomic observability counters exposed to sysctl / telemetry.
 * All fields are updated strictly via compiler atomic builtins.
 */
typedef struct Ace6FpStats {
	uint64_t reg_count;
	uint64_t reg_total;
	uint64_t reg_replaced;
	uint64_t reg_removed;
	uint64_t idempotent_hits;
	uint64_t hit_attach;
	uint64_t miss_attach;
	uint64_t pages_decrypted;
	uint64_t decrypt_errors;
	uint64_t total_pages;
	uint64_t total_record_bytes;
} Ace6FpStats;

/*
 * Compact stack-allocated page snapshot (224 bytes) captured under a brief
 * shared read lock (~20 ns) for completely lock-free 4 KB page-in decryption.
 */
typedef struct Ace6FpPageSnapshot {
	uint64_t           page_file_offset;
	uint32_t           flags;
	uint32_t           reserved0;
	uint8_t            work_rk[ACE6_FP_AES128_RK_BYTES];
	Ace6FpPageRecord record;
} Ace6FpPageSnapshot;

/*
 * Immutable, reference-counted per-slice decryption state.
 * Once published, all cryptographic & geometry fields are strictly read-only,
 * enabling lock-free concurrent 4 KB page-in decryption across all CPUs.
 * Destroyed with full secure_zero wipe when refcnt drops 1 -> 0.
 */
typedef struct Ace6FpEntry {
	Ace6FpSliceKey    key;
	uint64_t            file_size;
	uint32_t            cpu_type;
	uint32_t            cpu_subtype;
	uint32_t            cryptoff;
	uint32_t            cryptsize;
	uint32_t            page_count;
	uint32_t            flags;             /* Masked to ACE6_FP_ENTRY_FLAGS_MASK */
	uint64_t            crypt_file_start;  /* key.slice_offset + cryptoff */
	uint64_t            crypt_file_end;    /* crypt_file_start + cryptsize */
	uint64_t            generation;        /* Monotonic non-zero generation */
	uint64_t            handle;            /* ((generation << 16) | (slot_idx + 1)) */
	uint8_t             work_rk[ACE6_FP_AES128_RK_BYTES];
	Ace6FpPageRecord *records;
	size_t              records_bytes;
	Ace6FpMemOps      mem_ops;
	uint32_t            refcnt;            /* Atomic refcount (>= 1 while live) */
	uint32_t            pager_bound;       /* Atomic 0/1 helper for pager dedup */
	uint64_t            pages_decrypted;   /* Atomic per-entry success counter */
	uint64_t            decrypt_errors;    /* Atomic per-entry error counter */
} Ace6FpEntry;

/*
 * Bounded in-kernel slice registry (fixed slot table; zero heap allocation to init).
 */
typedef struct Ace6FpRegistry {
	Ace6FpEntry  *slots[ACE6_FP_MAX_ENTRIES];
	Ace6FpMemOps  mem_ops;
	Ace6FpLockOps lock_ops;
	Ace6FpStats   stats;
	uint64_t        next_generation;
	uint64_t        max_total_record_bytes;
	uint32_t        max_entries;
	uint32_t        spinlock;          /* Fallback atomic spinlock when lock_ops.lock_fn == NULL */
} Ace6FpRegistry;

/*
 * Pure-integer, zero-allocation SUPF v3/v5 parsed metadata view.
 */
typedef struct Ace6FpSupfArch {
	uint32_t cpu_type;
	uint32_t cpu_subtype;
	uint32_t page_count;
	size_t   records_offset;
	bool     has_sig_sha1;
	uint8_t  sig_sha1[20];
} Ace6FpSupfArch;

typedef struct Ace6FpSupf {
	uint8_t          variant; /* 3 or 5 */
	size_t           arch_count;
	Ace6FpSupfArch archs[ACE6_FP_MAX_SUPF_ARCHS];
} Ace6FpSupf;

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(struct ace6_fp_reg_req) == 96u,
    "struct ace6_fp_reg_req must be exactly 96 bytes with zero padding");
_Static_assert(sizeof(struct ace6_fp_unreg_req) == 32u,
    "struct ace6_fp_unreg_req must be exactly 32 bytes with zero padding");
_Static_assert(sizeof(struct ace6_fp_stats) == 80u,
    "struct ace6_fp_stats must be exactly 80 bytes with zero padding");
_Static_assert(sizeof(Ace6FpPageRecord) == ACE6_FP_RECORD_BYTES,
    "Ace6FpPageRecord must be exactly 32 bytes with zero padding");
_Static_assert(sizeof(Ace6FpSliceKey) == 24u,
    "Ace6FpSliceKey must be exactly 24 bytes with zero padding");
_Static_assert(sizeof(Ace6FpPageSnapshot) == 224u,
    "Ace6FpPageSnapshot must be compact (224 bytes)");
#endif
#endif
