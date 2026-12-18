/* SPDX-License-Identifier: MIT
 * Private launcher -> early loader ABI. No device access in these validators.
 */
#ifndef ACE6_EARLY_LOADER_CONTRACT_H
#define ACE6_EARLY_LOADER_CONTRACT_H
#ifdef ACE6_UEFI_TYPES
typedef UINT64 uint64_t;
typedef UINT32 uint32_t;
typedef UINT8 uint8_t;
#else
#include <stdint.h>
#include <stddef.h>
#endif

#define ACE6_PAYLOAD_BASE 0xC0000000ULL
#define ACE6_PAYLOAD_RESERVATION 0x04000000ULL
#ifdef HAKIOS_ACE6_RAM_ROOT
#ifndef HAKIOS_ACE6_EXPANDED_RAM
#error RAM root requires the expanded high-window profile
#endif
#include "ram-root-profile.h"
#endif
#if defined(HAKIOS_ACE6_EXPANDED_RAM) && !defined(HAKIOS_ACE6_HIGH_RAM)
#error Expanded RAM requires the high-window profile
#endif
#ifdef HAKIOS_ACE6_HIGH_RAM
#define ACE6_KERNEL_BASE 0x900000000ULL
#ifdef HAKIOS_ACE6_EXPANDED_RAM
#define ACE6_KERNEL_END 0xA80000000ULL
#ifdef HAKIOS_ACE6_RAM_ROOT
#define ACE6_LAUNCH_MAGIC 0x3448434E554C3641ULL
#define ACE6_LAUNCH_VERSION 4
#else
#define ACE6_LAUNCH_MAGIC 0x3348434E554C3641ULL
#define ACE6_LAUNCH_VERSION 3
#endif
#else
#define ACE6_KERNEL_END 0x940000000ULL
#define ACE6_LAUNCH_MAGIC 0x3248434E554C3641ULL
#define ACE6_LAUNCH_VERSION 2
#endif
#else
#define ACE6_KERNEL_BASE 0xC4000000ULL
#define ACE6_KERNEL_END 0xD4000000ULL
#define ACE6_LAUNCH_MAGIC 0x3148434E554C3641ULL
#define ACE6_LAUNCH_VERSION 1
#endif
#ifdef HAKIOS_ACE6_RAM_ROOT
#define ACE6_EARLY_CMDLINE "cpus=1 bootcpu=0 -v"
#else
#define ACE6_EARLY_CMDLINE "cpus=1 bootcpu=0"
#endif

struct ace6_launch_options {
    uint64_t magic;
    uint32_t version, bytes;
    uint64_t payload_base, payload_bytes, reservation_bytes, checkpoint;
    uint64_t console_putc; /* EFI/AArch64 callback, void fn(char), in resident firmware */
    uint64_t reserved;
};
_Static_assert(sizeof(struct ace6_launch_options) == 64, "launcher ABI changed");

static inline int ace6_launch_options_valid(const struct ace6_launch_options *o)
{
    return o && o->magic == ACE6_LAUNCH_MAGIC && o->version == ACE6_LAUNCH_VERSION &&
        o->bytes == sizeof(*o) && o->payload_base == ACE6_PAYLOAD_BASE &&
        o->reservation_bytes == ACE6_PAYLOAD_RESERVATION &&
        o->payload_bytes >= 8 && o->payload_bytes <= ACE6_PAYLOAD_RESERVATION - 0x100000 &&
        (o->checkpoint == 0 || o->checkpoint == 999 || o->checkpoint == 75 || o->checkpoint == 74 || o->checkpoint == 72 || o->checkpoint == 73 ||
         o->checkpoint == 70 || o->checkpoint == 71 ||
         o->checkpoint == 60 || o->checkpoint == 56 ||
         o->checkpoint == 54 || o->checkpoint == 51 || o->checkpoint == 50 ||
         o->checkpoint == 21 || o->checkpoint == 11 ||
         (o->checkpoint >= 1 && o->checkpoint <= 5)) &&
        o->console_putc != 0 && !o->reserved
#ifdef HAKIOS_ACE6_RAM_ROOT
        && o->checkpoint == 0
#endif
        ;
}

static inline int ace6_kernel_claim_valid(uint32_t type, uint64_t start, uint64_t pages)
{
    return type == 2 && start == ACE6_KERNEL_BASE &&
        pages == (ACE6_KERNEL_END - ACE6_KERNEL_BASE) / 4096;
}

static inline int ace6_return_log_valid(uint64_t address, uint64_t bytes,
                                       uint64_t base, uint64_t size)
{
    return bytes == 0 || (bytes <= 8 * 1024 * 1024 && bytes <= size &&
        address >= base && address - base <= size - bytes);
}

static inline int ace6_cpu_compatible(uint64_t el, uint64_t midr, uint64_t mpidr,
                               uint64_t mmfr0, uint64_t sre, uint64_t cpacr)
{
    uint64_t granule4 = (mmfr0 >> 28) & 15;
    return el == 1 && (midr & 0xFF00FFF0ULL) == 0x51000010ULL &&
        !(mpidr & 0xFF00FFFFFFULL) && (granule4 == 0 || granule4 == 1) &&
        (sre & 1) && ((cpacr >> 20) & 3) == 3;
}

static inline uint32_t ace6_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline int ace6_entry_name(const uint8_t *name, const char *want)
{
    for (unsigned i = 0; i < 16; i++) {
        if (name[i] != (uint8_t)want[i]) return 0;
        if (!want[i]) return 1;
    }
    return 0;
}

#ifdef HAKIOS_ACE6_RAM_ROOT
static inline int ace6_apfs_root_valid(const uint8_t *p, uint64_t bytes)
{
    if (bytes != ACE6_APFS_ROOT_BYTES || ace6_le32(p + 32) != 0x4253584e ||
        ace6_le32(p + 36) != 4096 || ace6_le32(p + 40) != 1024 || ace6_le32(p + 44)) return 0;
    uint64_t hash = 0xcbf29ce484222325ULL;
    for (uint64_t at = 0; at < bytes; at++) hash = (hash ^ p[at]) * 0x100000001b3ULL;
    return hash == ACE6_APFS_ROOT_FNV1A64;
}
#endif

/* A kernel, the exact single-core command line and optional <=1 MiB static
 * ARM64 Mach-O RAM disk are accepted. Entries
 * selecting USB/storage/resident disks/forced physical bases are rejected.
 * The caller must prove UEFI ownership of the full reservation before reading.
 */
static inline int ace6_payload_valid(const uint8_t *p, uint64_t bytes)
{
    if (bytes < 8 || bytes > ACE6_PAYLOAD_RESERVATION - 0x100000 ||
        ace6_le32(p) != 0x50554E58 || ace6_le32(p + 4) != bytes - 8) return 0;
    uint64_t at = 8;
    unsigned kernels = 0, cmdlines = 0, checkpoints = 0, ramdisks = 0;
    while (bytes - at >= 24) {
        const uint8_t *e = p + at;
        if (!e[0]) {
            if (bytes - at != 24) return 0;
            for (unsigned i = 0; i < 24; i++) if (e[i]) return 0;
            return kernels == 1 && cmdlines == 1 && checkpoints == 1
#ifdef HAKIOS_ACE6_RAM_ROOT
                && ramdisks == 1
#endif
                ;
        }
        uint64_t size = ace6_le32(e + 16), padded = (size + 15) & ~15ULL;
        if (ace6_le32(e + 20) || padded > bytes - at - 24) return 0;
        const uint8_t *data = e + 24;
        if (ace6_entry_name(e, "kernel")) {
            if (++kernels != 1 || size < 32 || ace6_le32(data) != 0xFEEDFACF ||
                ace6_le32(data + 4) != 0x0100000C || ace6_le32(data + 12) != 2) return 0;
        } else if (ace6_entry_name(e, "ramdisk")) {
#ifdef HAKIOS_ACE6_RAM_ROOT
            if (++ramdisks != 1 || !ace6_apfs_root_valid(data, size)) return 0;
#else
            if (++ramdisks != 1 || size < 32 || size > 0x100000 ||
                ace6_le32(data) != 0xFEEDFACF || ace6_le32(data + 4) != 0x0100000C ||
                ace6_le32(data + 12) != 2) return 0;
#endif
        } else if (ace6_entry_name(e, "cmdline")) {
            static const char cmdline[] = ACE6_EARLY_CMDLINE;
            if (++cmdlines != 1 || size != sizeof(cmdline)) return 0;
            for (unsigned i = 0; i < sizeof(cmdline); i++) if (data[i] != (uint8_t)cmdline[i]) return 0;
        } else if (ace6_entry_name(e, "checkpoint")) {
            if (++checkpoints != 1 || size != 2 || data[0] != '1' || data[1]) return 0;
        } else {
            return 0;
        }
        at += 24 + padded;
    }
    return 0;
}

static inline int ace6_payload_allows_checkpoint(const uint8_t *p, uint64_t bytes, uint64_t checkpoint)
{
    if (!ace6_payload_valid(p, bytes)) return 0;
#ifdef HAKIOS_ACE6_RAM_ROOT
    return checkpoint == 0;
#endif
    if (checkpoint != 0) return 1;
    // An unrestricted kernel entry is permitted only for the bounded static
    // hello RAM-disk test, never for a kernel-only payload with no root.
    for (uint64_t at = 8; bytes - at >= 24 && p[at];) {
        if (ace6_entry_name(p + at, "ramdisk")) return 1;
        at += 24 + ((ace6_le32(p + at + 16) + 15ULL) & ~15ULL);
    }
    return 0;
}

static inline int ace6_log_contains(const char *data, uint64_t bytes, const char *text)
{
    uint64_t length = 0;
    while (text[length]) length++;
    if (!data || length > bytes || bytes > 8 * 1024 * 1024) return 0;
    for (uint64_t at = 0; at <= bytes - length; at++) {
        uint64_t i = 0;
        while (i < length && data[at + i] == text[i]) i++;
        if (i == length) return 1;
    }
    return 0;
}
#endif
