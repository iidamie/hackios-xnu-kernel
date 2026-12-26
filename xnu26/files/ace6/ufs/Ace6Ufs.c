/* PLQ110 only. Mode 1 scans GPT, 2 publishes a verified Darwin APFS node,
 * 3 tests read-only partition transfers without publishing devices.
 * Only mode 2 with explicit Data identity may publish a writable minor. */
#ifndef ACE6_UFS_HOST
#include <kern/clock.h>
#include <kern/kalloc.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <os/atomic_private.h>
#include <libkern/libkern.h>
#include <miscfs/devfs/devfs.h>
#include <pexpert/pexpert.h>
#include <sys/buf.h>
#include <sys/conf.h>
#include <sys/disk.h>
#include <sys/errno.h>
#include <sys/systm.h>
#include <sys/proc.h>
#include <vm/pmap.h>
#include <vm/vm_pageout.h>
#include "board.h"
extern void IOSleep(unsigned int);
extern vm_offset_t ml_io_map(vm_offset_t, vm_size_t);
extern uint64_t kvtophys(vm_offset_t);
extern void FlushPoC_DcacheRegion(vm_offset_t, size_t);
extern void hakios_tl(const char *, ...) __printflike(1, 2);
#endif

#define PLQ110_UFS_BLOCK_BYTES 4096u
#define PLQ_UFS_WIDE_PAGES 16u
#include "PlqTypes.inc"
#ifndef ACE6_UFS_HOST
#include "PlqHardware.inc"
#endif

#define HC_FATAL ((1u << 2) | (1u << 11) | (1u << 12) | (3u << 16))
#define HC_IE 0x24u
#define HC_TRANSFER_COMPLETE 1u
#define HC_TM_DB 0x78u
/* UFSHCI IS.UHXS, as in annibale_ufshc_intr.inc. Bit 6 is entry. */
#define HC_HIBERN8_EXIT (1u << 5)
static uint64_t lun_blocks, saved_base;
static uint32_t saved_run, closing, active;
static bool list_changed;
static uint32_t table_crc;
static bool data_candidate, data_enabled, data_failed;
static uint32_t writes, flushes, data_errors;
static uint64_t written_bytes;
static uint32_t ufs_profile, ufs_queue_mutex, ufs_dma_batch;
static uint32_t ufs_async_depth;
static uint32_t ufs_sleep_wait, ufs_slow_commands;
static uint32_t ufs_short_wait;
static int ufs_cluster_major = -1;
enum { UFS_LOG_INACTIVE, UFS_LOG_PENDING, UFS_LOG_RECEIVED };
static uint32_t ufs_exit_log;
static bool wide_read_reported, wide_write_reported;
static LCK_GRP_DECLARE(ufs_queue_group, "ace6-ufs");
static LCK_MTX_DECLARE(ufs_queue_lock, &ufs_queue_group);
static unsigned ufs_async_inflight;
bool ace6_ufs_cluster_reads(dev_t dev);
bool ace6_ufs_log_received(void);

bool ace6_ufs_cluster_reads(dev_t dev)
{
    return ufs_cluster_major >= 0 && major(dev) == ufs_cluster_major && minor(dev) <= 1;
}

bool ace6_ufs_log_received(void)
{
    return os_atomic_cmpxchg(&ufs_exit_log, UFS_LOG_PENDING, UFS_LOG_RECEIVED, acq_rel);
}
static struct {
    uint64_t read_bytes, write_bytes, command_ticks, wait_ticks;
    uint32_t reads, writes, flushes, waits;
} timing;
void ace6_ufs_init(void);
bool ace6_ufs_finish(void);
void ace6_ufs_end_run(bool host_requested);
void ace6_ufs_sample(void);

#include "Ace6Nvram.h"
static uint32_t nvram_start;
static bool nvram_loaded, nvram_failed;

static uint64_t list_base(void)
{
    return ((uint64_t)plq_hc_rd(PLQ_HC_UTRLBAU) << 32) | plq_hc_rd(PLQ_HC_UTRLBA);
}

static bool controller_operational(void)
{
    return !plq_hc_rd(HC_TM_DB) &&
           !(plq_hc_rd(PLQ_HC_IS) & HC_FATAL) && (plq_hc_rd(PLQ_HC_HCE) & 1u) &&
           (plq_hc_rd(PLQ_HC_HCS) & 3u) == 3u;
}

static bool idle(void)
{
    return !plq_hc_rd(PLQ_HC_UTRLDBR) && controller_operational();
}

static bool owns_idle_list(void)
{
    return list_changed && list_base() == plq->dma_pa && (plq_hc_rd(PLQ_HC_UTRLRSR) & 1u) && idle();
}

/* K90 list handback: never change a live queue, never return to firmware
 * with an unverified base. No clearing outstanding commands on a timeout. */
static bool switch_list(uint64_t from, uint64_t to, uint32_t run)
{
    if (!idle() || list_base() != from || plq_hc_rd(PLQ_HC_UTRLCNR)) return false;
    list_changed = true;
    plq_hc_wr(PLQ_HC_UTRLRSR, 0);
    if (!plq_ufs_wait_mask(PLQ_HC_UTRLRSR, 1, 0, 5000) || !idle() || list_base() != from) return false;
    plq_hc_wr(PLQ_HC_UTRLBA, (uint32_t)to);
    plq_hc_wr(PLQ_HC_UTRLBAU, (uint32_t)(to >> 32));
    if (list_base() != to) return false;
    plq_hc_wr(PLQ_HC_UTRLRSR, run);
    return plq_ufs_wait_mask(PLQ_HC_UTRLRSR, 1, run, 5000) && idle() && list_base() == to;
}

static uint32_t transfer_blocks(const struct plq_state *s)
{
    return s->data_pages * (PLQ_UFS_PAGE_BYTES / PLQ_UFS_BLOCK);
}

/* K90's command whitelist, restricted to Data and the two NVRAM banks on LUN 0.
 * Check both the caller and the assembled CDB before ringing the doorbell. */
static bool write_range(uint32_t lba, uint32_t blocks)
{
    uint64_t end = (uint64_t)lba + blocks;
    if (!data_enabled || data_failed || !blocks || blocks > transfer_blocks(plq) || end > lun_blocks) return false;
    return (lba >= plq->pstart[1] && end <= plq->pstart[1] + plq->pblks[1]) ||
        (nvram_loaded && !nvram_failed && lba >= nvram_start && end <= nvram_start + ACE6_NVRAM_BLOCKS);
}

#include "Ace6UfsCompletion.inc"

/* K90 spins for 250 us, then waits on the completion event. The doorbell
 * remains authoritative, including on a missed interrupt. */
static bool wait_for_transfer(uint32_t bit)
{
    if (!ufs_sleep_wait) return plq_ufs_wait_mask(PLQ_HC_UTRLDBR, bit, 0, 2000000);

    uint64_t start = mach_absolute_time();
    if (plq_ufs_wait_mask(PLQ_HC_UTRLDBR, bit, 0, 250)) return true;
    ++ufs_slow_commands;
    if (ufs_irq_enabled) return wait_for_transfer_irq(bit, start);
    for (;;) {
        if (!(plq_hc_rd(PLQ_HC_UTRLDBR) & bit)) return true;
        uint64_t elapsed;
        absolutetime_to_nanoseconds(mach_absolute_time() - start, &elapsed);
        if (elapsed >= 2000000000ULL) return false;
        if (ufs_short_wait) {
            assert_wait_timeout((event_t)&ufs_slow_commands, THREAD_UNINT, 250, NSEC_PER_USEC);
            thread_block(THREAD_CONTINUE_NULL);
        } else {
            IOSleep(1);
        }
    }
}

#include "PlqCommands.inc"
#include "Ace6UfsHibern8.inc"

/* Exclusive control/flush owners keep the busy bit while the asynchronous
 * completion thread releases its slots. See K90's hc_take and hc_complete. */
static void async_drain(void)
{
    while (ufs_async_inflight) {
        lck_mtx_unlock(&ufs_queue_lock);
        IOSleep(1);
        lck_mtx_lock(&ufs_queue_lock);
    }
}

/* Like K90's ufs_lock, let XNU schedule contenders on the shared queue.
 * Keep the atomic interlock for the bounded orderly and nonblocking panic exits. */
static bool lock_io(struct plq_state *s, unsigned spins)
{
    if (ufs_queue_mutex) {
        bool contended = !lck_mtx_try_lock(&ufs_queue_lock);
        uint64_t start = contended && ufs_profile ? mach_absolute_time() : 0;
        if (contended) lck_mtx_lock(&ufs_queue_lock);
        while (ufs_async_depth && !os_atomic_load(&closing, acquire) && os_atomic_load(&s->busy, relaxed)) {
            lck_mtx_unlock(&ufs_queue_lock);
            IOSleep(1);
            lck_mtx_lock(&ufs_queue_lock);
        }
        if (os_atomic_load(&closing, acquire) || os_atomic_xchg(&s->busy, 1u, acquire)) {
            lck_mtx_unlock(&ufs_queue_lock);
            return false;
        }
        async_drain();
        if (contended && ufs_profile) {
            timing.wait_ticks += mach_absolute_time() - start;
            ++timing.waits;
        }
        return true;
    }
    if (!os_atomic_xchg(&s->busy, 1u, acquire)) return true;
    uint64_t start = ufs_profile ? mach_absolute_time() : 0;
    do {
        if (spins) {
            --spins;
            __builtin_arm_yield();
        } else {
            IOSleep(1);
        }
    } while (os_atomic_xchg(&s->busy, 1u, acquire));
    if (ufs_profile) {
        timing.wait_ticks += mach_absolute_time() - start;
        ++timing.waits;
    }
    return true;
}

static void unlock_io(struct plq_state *s)
{
    os_atomic_store(&s->busy, 0u, release);
    if (ufs_queue_mutex) lck_mtx_unlock(&ufs_queue_lock);
}

static void ufs_async_report(void);

void ace6_ufs_sample(void)
{
    if (!ufs_profile || !plq || !plq->ready || os_atomic_load(&closing, acquire)) return;
    if (ufs_queue_mutex && !lck_mtx_try_lock(&ufs_queue_lock)) return;
    if (os_atomic_xchg(&plq->busy, 1u, acquire)) {
        if (ufs_queue_mutex) lck_mtx_unlock(&ufs_queue_lock);
        return;
    }
    __typeof__(timing) sample = timing;
    uint64_t stamp, command_ns, wait_ns;
    absolutetime_to_nanoseconds(mach_absolute_time(), &stamp);
    if (ufs_async_depth) ufs_async_report();
    unlock_io(plq);
    absolutetime_to_nanoseconds(sample.command_ticks, &command_ns);
    absolutetime_to_nanoseconds(sample.wait_ticks, &wait_ns);
    hakios_tl("ace6-ufs: perf at %llu rd=%u rb=%llu wr=%u wb=%llu sync=%u cmd_us=%llu waits=%u wait_us=%llu\n",
        (unsigned long long)(stamp / 1000), sample.reads, (unsigned long long)sample.read_bytes,
        sample.writes, (unsigned long long)sample.write_bytes, sample.flushes,
        (unsigned long long)(command_ns / 1000), sample.waits, (unsigned long long)(wait_ns / 1000));
}

static bool read_blocks(uint32_t lba, uint32_t count, uint8_t *out)
{
    if (plq_ufs_exec_ro(0x28, lba, count)) return false;
    memcpy(out, plq->data_va, count * PLQ_UFS_BLOCK);
    return true;
}

enum { SYSTEM_PART, VAR_PART, NVRAM_PART, PART_COUNT };
static const char *const part_names[] = { "darwin", "darwin_var", "darwin_nvram" };
struct partition_range {
    uint64_t start, blocks;
    bool expected_type;
};

/* Type GUIDs from userdata-dual-carve.py in GPT byte order. */
static const uint8_t apfs_type[16] = {
    0xef, 0x57, 0x34, 0x7c, 0x00, 0x00, 0xaa, 0x11, 0xaa, 0x11, 0x00, 0x30, 0x65, 0x43, 0xec, 0xac
};
static const uint8_t nvram_type[16] = {
    0x2d, 0x47, 0xf9, 0x7b, 0x95, 0x0d, 0x78, 0x5e, 0x92, 0x1b, 0x9d, 0xcd, 0x5f, 0x9c, 0x61, 0xfa
};

/* Use the device's reported last LBA to locate the backup GPT. */
static bool
plq_read_gpt(uint8_t lun, uint64_t capacity, uint8_t *scratch)
{
    uint8_t *primary = scratch, *backup = primary + PLQ_UFS_BLOCK;
    uint8_t *table = backup + PLQ_UFS_BLOCK;
    if (capacity < 5 || capacity > UINT32_MAX ||
        plq_ufs_issue(0x28, lun, capacity, 1, 1)) return false;
    memcpy(primary, plq->data_va, PLQ_UFS_BLOCK);
    if (plq_ufs_issue(0x28, lun, capacity, (uint32_t)(capacity - 1), 1)) return false;
    memcpy(backup, plq->data_va, PLQ_UFS_BLOCK);
    if (!plq_gpt_header_ok(primary) || !plq_gpt_header_ok(backup)) return false;
    uint32_t count = plq_gpt_u32(primary + 80), blocks = count / 32u;
    uint64_t first = plq_gpt_u64(primary + 40), last = plq_gpt_u64(primary + 48);
    /* PLQ110 reserves four blocks for a 32-entry array occupying only one.
     * Use the backup header's pointer, bounded to the reserved GPT area. */
    uint64_t backup_table = plq_gpt_u64(backup + 72);
    if (capacity < 3u + blocks * 2u || plq_gpt_u64(primary + 24) != 1 ||
        plq_gpt_u64(primary + 32) != capacity - 1 || plq_gpt_u64(backup + 24) != capacity - 1 ||
        plq_gpt_u64(backup + 32) != 1 || first < 2u + blocks || first > last ||
        backup_table <= last || backup_table < capacity - 5 ||
        backup_table > capacity - 1 - blocks || plq_gpt_u64(primary + 72) != 2 ||
        !plq_gpt_equal(primary + 40, backup + 40, 32) || !plq_gpt_equal(primary + 80, backup + 80, 12) ||
        plq_ufs_issue(0x28, lun, capacity, 2, blocks)) return false;
    memcpy(table, plq->data_va, count * 128u);
    if (plq_gpt_crc(table, count * 128u, false) != plq_gpt_u32(primary + 88) ||
        plq_ufs_issue(0x28, lun, capacity, (uint32_t)backup_table, blocks) ||
        !plq_gpt_equal(table, plq->data_va, count * 128u)) return false;
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t *e = table + 128u * i;
        if (plq_gpt_zero(e, 16)) continue;
        uint64_t lo = plq_gpt_u64(e + 32), hi = plq_gpt_u64(e + 40);
        if (plq_gpt_zero(e + 16, 16) || lo < first || lo > hi || hi > last) return false;
        for (unsigned j = 0; j < i; ++j) {
            const uint8_t *other = table + 128u * j;
            if (plq_gpt_zero(other, 16)) continue;
            if (plq_gpt_equal(e + 16, other + 16, 16) ||
                (lo <= plq_gpt_u64(other + 40) && plq_gpt_u64(other + 32) <= hi)) return false;
        }
    }
    return true;
}

static bool discover(uint8_t *scratch, struct partition_range parts[PART_COUNT])
{
    if (!plq_read_gpt(0, lun_blocks, scratch)) return false;
    uint32_t count = plq_gpt_u32(scratch + 80);
    uint8_t *table = scratch + 2 * PLQ_UFS_BLOCK;
    table_crc = plq_gpt_u32(scratch + 88);
    unsigned used = 0;
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t *e = table + 128u * i;
        if (plq_gpt_zero(e, 16)) continue;
        uint64_t lo = plq_gpt_u64(e + 32), hi = plq_gpt_u64(e + 40);
        ++used;
        for (unsigned p = 0; p < PART_COUNT; ++p) {
            if (!plq_gpt_name(e, part_names[p])) continue;
            if (parts[p].blocks) return false;
            parts[p].start = lo;
            parts[p].blocks = hi - lo + 1;
            parts[p].expected_type = plq_gpt_equal(e, p == NVRAM_PART ? nvram_type : apfs_type, 16);
        }
    }
    hakios_tl("ace6-ufs: GPT verified blocks=%llu entries=%u used=%u darwin=%llu+%llu\n",
        (unsigned long long)lun_blocks, count, used, (unsigned long long)parts[0].start,
        (unsigned long long)parts[0].blocks);
    for (unsigned p = 0; p < PART_COUNT; ++p) {
        if (!parts[p].blocks) continue;
        hakios_tl("ace6-ufs: partition %s start=%llu blocks=%llu type_ok=%u\n", part_names[p],
            (unsigned long long)parts[p].start, (unsigned long long)parts[p].blocks,
            (unsigned)parts[p].expected_type);
    }
    plq->pstart[0] = parts[SYSTEM_PART].start;
    plq->pblks[0] = parts[SYSTEM_PART].blocks;
    return true;
}

#include "Ace6UfsBattery.inc"

/* Exercise all eight DMA pages and check the first and last 128 KiB of
 * each dedicated partition. Never log the contents of a disk block. */
static bool probe_ranges(const struct partition_range parts[PART_COUNT])
{
    for (unsigned p = 0; p < PART_COUNT; ++p) {
        if (!parts[p].expected_type || parts[p].blocks < 2 * PLQ_UFS_MAX_BLKS) return false;
    }
    for (unsigned p = 0; p < PART_COUNT; ++p) {
        uint64_t end = parts[p].start + parts[p].blocks;
        uint32_t crc[2];
        for (unsigned side = 0; side < 2; ++side) {
            uint64_t lba = side ? end - PLQ_UFS_MAX_BLKS : parts[p].start;
            /* Unformatted extents can all return zeros. Pre-fill the RAM
             * buffer so a stale page cannot masquerade as a completed DMA. */
            memset(plq->data_va, 0xa1 + p * 2 + side, PLQ_UFS_MAX_BLKS * PLQ_UFS_BLOCK);
            int error = plq_ufs_exec_ro(0x28, (uint32_t)lba, PLQ_UFS_MAX_BLKS);
            if (error) {
                hakios_tl("ace6-ufs: read failed %s side=%u error=%d\n", part_names[p], side, error);
                return false;
            }
            crc[side] = plq_gpt_crc(plq->data_va, PLQ_UFS_MAX_BLKS * PLQ_UFS_BLOCK, false);
        }
        hakios_tl("ace6-ufs: sample %s blocks=%u first=%08x last=%08x\n",
            part_names[p], PLQ_UFS_MAX_BLKS, crc[0], crc[1]);
    }
    return true;
}

static bool container_header(uint8_t *block, uint64_t start, uint64_t limit)
{
    if (!limit || !read_blocks((uint32_t)start, 1, block) ||
        !plq_gpt_equal(block + 32, (const uint8_t *)"NXSB", 4) || plq_gpt_u32(block + 36) != PLQ_UFS_BLOCK)
        return false;
    uint64_t blocks = plq_gpt_u64(block + 40), a = 0, b = 0;
    if (!blocks || blocks > limit) return false;
    for (unsigned off = 8; off < PLQ_UFS_BLOCK; off += 4) {
        a += plq_gpt_u32(block + off);
        b += a;
    }
    uint64_t low = UINT32_MAX - (a + b) % UINT32_MAX;
    uint64_t high = UINT32_MAX - (a + low) % UINT32_MAX;
    return plq_gpt_u64(block) == (low | (high << 32));
}

static bool system_container(uint8_t *block)
{
    if (!container_header(block, plq->pstart[0], plq->pblks[0])) return false;
    /* Detect a different System image paired with the small RAM Boot volume. */
    uint32_t expected_crc;
    uint32_t actual_crc = plq_gpt_crc(block, PLQ_UFS_BLOCK, false);
    if (PE_parse_boot_argn("ace6_nx_crc", &expected_crc, sizeof(expected_crc)) && actual_crc != expected_crc) {
        hakios_tl("ace6-ufs: System header mismatch actual=%08x expected=%08x\n", actual_crc, expected_crc);
        return false;
    }
    hakios_tl("ace6-ufs: System header crc=%08x\n", actual_crc);
    plq->pblks[0] = plq_gpt_u64(block + 40);
    return true;
}

static bool data_container(const struct partition_range parts[PART_COUNT], uint8_t *block)
{
    const struct partition_range *var = &parts[VAR_PART];
    uint32_t uuid_crc, expected_table, start, count, system_crc, enabled;
    if (!PE_parse_boot_argn("ace6_data", &enabled, sizeof(enabled)) || enabled != 1) return false;
    if (!PE_parse_boot_argn("ace6_var_id", &uuid_crc, sizeof(uuid_crc)) ||
        !PE_parse_boot_argn("ace6_gpt", &expected_table, sizeof(expected_table)) ||
        !PE_parse_boot_argn("ace6_var_lba", &start, sizeof(start)) ||
        !PE_parse_boot_argn("ace6_var_n", &count, sizeof(count)) ||
        !PE_parse_boot_argn("ace6_nx_crc", &system_crc, sizeof(system_crc)) ||
        !var->expected_type || !parts[NVRAM_PART].expected_type || table_crc != expected_table ||
        var->start != start || var->blocks != count || start != parts[0].start + parts[0].blocks ||
        var->start + count != parts[NVRAM_PART].start ||
        !container_header(block, start, count) || plq_gpt_u64(block + 40) != count ||
        plq_gpt_zero(block + 72, 16) || plq_gpt_crc(block + 72, 16, false) != uuid_crc) {
        hakios_tl("ace6-ufs: Data identity rejected\n");
        return false;
    }
    plq->pstart[1] = start;
    plq->pblks[1] = count;
    plq->bsize[1] = PLQ_UFS_BLOCK;
    hakios_tl("ace6-ufs: Data uuid_crc=%08x xid=%llu\n", uuid_crc, (unsigned long long)plq_gpt_u64(block + 16));
    return true;
}

static void report_data(void)
{
    hakios_tl("ace6-ufs: Data writes=%u bytes=%llu flushes=%u errors=%u\n",
        writes, (unsigned long long)written_bytes, flushes, data_errors);
}

/* All callers own plq->busy. After a failed transfer only reads are permitted. */
static int data_command(uint8_t op, uint32_t lba, uint32_t count)
{
    if (data_failed) return EIO;
    int error = plq_ufs_exec(op, lba, count);
    if (error) {
        data_failed = true;
        data_errors++;
        hakios_tl("ace6-ufs: Data failed op=%x err=%d status=%06x\n", op, error, plq->last_st);
        report_data();
    } else if (op == 0x35) {
        flushes++;
        if (flushes <= 4 || !(flushes % 16)) report_data();
    } else {
        writes++;
        written_bytes += count * PLQ_UFS_BLOCK;
        if (!(writes % 1024)) report_data();
    }
    return error;
}

static int sync_data(void)
{
    if (!lock_io(plq, 0)) return ENXIO;
    int error = os_atomic_load(&closing, acquire) ? ENXIO : data_command(0x35, 0, 0);
    unlock_io(plq);
    return error;
}

#include "Ace6Nvram.inc"

static void ace6_report_io(void)
{
    hakios_tl("ace6-ufs: requests=%u blocks=%u bytes=%llu errors=%u\n",
        plq->io_r, plq->io_b, (unsigned long long)plq->io_bytes, plq->io_e);
}
#include "Ace6UfsAsync.inc"
#include "PlqBlock.inc"

static bool restore(void)
{
    if (!list_changed) return true;
    if (!ufs_completion_restore()) return false;
    if (ufs_ahit_owned) {
        bool awake = ufs_h8_finish();
        hakios_tl("ace6-ufs: Auto-Hibern8 exit active=%u ahit=%x enter=%u exit=%u\n",
            (unsigned)awake, plq_hc_rd(HC_AHIT), plq_hc_rd(HC_HW_H8_ENTER) - ufs_h8_enter,
            plq_hc_rd(HC_HW_H8_EXIT) - ufs_h8_exit);
        if (!awake) return false;
    }
    if (!switch_list(plq->dma_pa, saved_base, saved_run)) return false;
    list_changed = false;
    return true;
}

/* Only the winning orderly-return thread can wait for I/O and USB. Keep
 * panic and checkpoint exits on the non-blocking ace6_ufs_finish path. */
void ace6_ufs_end_run(bool host_requested)
{
    if (os_atomic_load(&active, seq_cst) || !plq || !data_enabled || !list_changed) return;
    ace6_nvram_sync_on_return();
    if (ufs_async_depth) {
        lck_mtx_lock(&ufs_queue_lock);
        os_atomic_store(&closing, 1u, seq_cst);
        thread_wakeup((event_t)&ufs_async_inflight);
        thread_wakeup((event_t)&ufs_irq_count);
        async_drain();
        ufs_async_report();
        lck_mtx_unlock(&ufs_queue_lock);
    }
    os_atomic_store(&closing, 1u, seq_cst);
    for (unsigned wait = 0; os_atomic_xchg(&plq->busy, 1u, acquire); ++wait) {
        if (wait == 500) {
            hakios_tl("ace6-ufs: Data failed draining queue\n");
            return;
        }
        IOSleep(1);
    }

    /* APFS has pushed its pages. Fence the last commands before reading
     * block zero back into the original discovery scratch space. */
    int error = plq->ready ? data_command(0x35, 0, 0) : EIO;
    uint8_t *block = plq->data_va + plq->data_pages * PLQ_UFS_PAGE_BYTES;
    uint64_t xid = 0;
    if (!error) {
        if (container_header(block, plq->pstart[1], plq->pblks[1]) &&
            plq_gpt_u64(block + 40) == plq->pblks[1]) {
            xid = plq_gpt_u64(block + 16);
        } else {
            error = EIO;
        }
    }
    bool safe = restore();
    report_data();
    ace6_report_io();
    if (ufs_sleep_wait) hakios_tl("ace6-ufs: commands after spin=%u\n", ufs_slow_commands);
    ufs_completion_report();
    if (host_requested && ufs_short_wait == 2)
        os_atomic_store(&ufs_exit_log, UFS_LOG_PENDING, release);
    hakios_tl("ace6-ufs: Data exit flush=%d xid=%llu restored=%u\n",
        error, (unsigned long long)xid, (unsigned)safe);
    /* The USB worker needs only its wired buffers. Keep late I/O behind
     * the queue lock until the host has had a chance to read this record. */
    if (host_requested) {
        if (ufs_short_wait == 2) {
            for (unsigned i = 0; i < 20 && os_atomic_load(&ufs_exit_log, acquire) == UFS_LOG_PENDING; ++i)
                IOSleep(50);
            os_atomic_store(&ufs_exit_log, UFS_LOG_INACTIVE, release);
        } else {
            IOSleep(1000);
        }
    }
    plq->ready = false;
    os_atomic_store(&plq->busy, 0u, release);
}

bool ace6_ufs_finish(void)
{
    os_atomic_store(&closing, 1u, seq_cst);
    if (os_atomic_load(&active, seq_cst)) return false;
    if (!plq || !list_changed) return true;
    if (ufs_async_depth) {
        if (!lck_mtx_try_lock(&ufs_queue_lock)) return false;
        bool pending = ufs_async_inflight != 0;
        lck_mtx_unlock(&ufs_queue_lock);
        if (pending) return false;
    }
    if (os_atomic_xchg(&plq->busy, 1u, acquire)) return false;
    plq->ready = false;
    bool safe = restore();
    os_atomic_store(&plq->busy, 0u, release);
    return safe;
}

static void scan(uint32_t mode, bool load_nvram)
{
    vm_offset_t hc = plq_probe();
    if (!hc) return;
    if (mode == 2) PE_parse_boot_argn("ace6_ufs_dma_batch", &ufs_dma_batch, sizeof(ufs_dma_batch));
    unsigned pages = ufs_dma_batch == 2 ? PLQ_UFS_WIDE_PAGES : PLQ_UFS_DATA_PAGES;
    size_t allocation = PLQ_UFS_ALLOC_BYTES + (pages - PLQ_UFS_DATA_PAGES) * PLQ_UFS_PAGE_BYTES;
    /* A separate wired page for the UTR list and UCDs, independently
     * translated data pages and 6 blocks of GPT scratch. Keep them wired
     * through reset, including after any incomplete transfer. */
    uint8_t *raw = kalloc_data(allocation, Z_WAITOK | Z_ZERO);
    if (!raw) return;
    struct plq_state *s = (struct plq_state *)(void *)raw;
    s->data_pages = pages;
    plq = s;
    s->hc = hc;
    uint32_t cap = plq_hc_rd(0), version = plq_hc_rd(8);
    ufs_async_cap = (cap & 31u) + 1;
    saved_base = list_base();
    saved_run = plq_hc_rd(PLQ_HC_UTRLRSR) & 1u;
    hakios_tl("ace6-ufs: HC cap=%08x version=%08x run=%u dbr=%08x cnr=%08x\n",
        cap, version, saved_run, plq_hc_rd(PLQ_HC_UTRLDBR), plq_hc_rd(PLQ_HC_UTRLCNR));
    hakios_tl("ace6-ufs: hce=%x hcs=%x is=%x tm=%x base_valid=%u\n",
        plq_hc_rd(PLQ_HC_HCE), plq_hc_rd(PLQ_HC_HCS), plq_hc_rd(PLQ_HC_IS),
        plq_hc_rd(HC_TM_DB), (unsigned)(saved_base && !(saved_base & 1023u)));
    if (version != 0x400 || !(cap & (1u << 24)) || !(cap & 31u) || !saved_base ||
        (saved_base & 1023u) || !idle() || (plq_hc_rd(PLQ_HC_UTRLCNR) & 3u)) return;
    uintptr_t mask = PLQ_UFS_PAGE_BYTES - 1;
    s->dma_va = (uint8_t *)(((uintptr_t)(raw + sizeof(*s)) + mask) & ~mask);
    s->data_va = s->dma_va + PLQ_UFS_PAGE_BYTES;
    uint8_t *scratch = s->data_va + pages * PLQ_UFS_PAGE_BYTES;
    if (scratch + 6u * PLQ_UFS_BLOCK > raw + allocation) return;
    s->dma_pa = kvtophys((vm_offset_t)s->dma_va);
    if (!s->dma_pa || (s->dma_pa & mask) || s->dma_pa == (saved_base & ~mask)) return;
    for (unsigned i = 0; i < pages; ++i) {
        s->data_pa[i] = kvtophys((vm_offset_t)(s->data_va + i * PLQ_UFS_PAGE_BYTES));
        if (!s->data_pa[i] || (s->data_pa[i] & mask) || s->data_pa[i] == (saved_base & ~mask)) return;
    }
    FlushPoC_DcacheRegion((vm_offset_t)s->dma_va, PLQ_UFS_PAGE_BYTES);
    /* PLQ110 osufsro6: check UniPro power mode, exit Hibern8 if required,
     * then wake the device W-LUN. No controller reset or SMMU changes. */
    if (!plq_uic_cmd(0x03, 0x15710000)) {
        plq_hc_wr(PLQ_HC_IS, HC_HIBERN8_EXIT);
        bool exited = plq_uic_cmd(0x18, 0) &&
            plq_ufs_wait_mask(PLQ_HC_IS, HC_HIBERN8_EXIT, HC_HIBERN8_EXIT, 100000);
        hakios_tl("ace6-ufs: Hibern8 exit=%u is=%x hcs=%x\n", (unsigned)exited,
            plq_hc_rd(PLQ_HC_IS), plq_hc_rd(PLQ_HC_HCS));
        if (!exited) return;
        plq_hc_wr(PLQ_HC_IS, HC_HIBERN8_EXIT);
        if (!plq_uic_cmd(0x03, 0x15710000)) {
            hakios_tl("ace6-ufs: peer power mode unavailable after wake\n");
            return;
        }
    }
    if (!switch_list(saved_base, s->dma_pa, 1)) goto done;
    s->ready = true;
    int wake = plq_ufs_exec_ro(0x1b, 0, 0);
    int ready = plq_ufs_exec_ro(0, 0, 0);
    if (ready == EIO && s->ready) ready = plq_ufs_exec_ro(0, 0, 0);
    hakios_tl("ace6-ufs: link=%08x wake=%d ready=%d\n", s->uic_a3, wake, ready);
    if (ready || plq_ufs_exec_ro(0x25, 0, 0) ||
        !plq110_ufs_parse_capacity10(s->data_va, &lun_blocks)) goto done;
    hakios_tl("ace6-ufs: capacity blocks=%llu block_size=4096\n", (unsigned long long)lun_blocks);
    struct partition_range parts[PART_COUNT] = {0};
    if (!discover(scratch, parts)) {
        hakios_tl("ace6-ufs: GPT rejected\n");
        goto done;
    }
    if (mode == 3) {
        bool completed = probe_ranges(parts);
        hakios_tl("ace6-ufs: partition read test completed=%u\n", (unsigned)completed);
    }
    if (mode == 2 && parts[SYSTEM_PART].expected_type &&
        ufs_h8_start(cap, scratch) && system_container(scratch)) {
        uint32_t battery_mode;
        if (PE_parse_boot_argn("ace6_battmgr", &battery_mode, sizeof(battery_mode)) &&
            battery_mode == ACE6_BATTERY_SN28_SDP_POLICY) {
            charge_cv_available = plq_read_charge_cv(scratch);
            hakios_tl("ace6-ufs: PLQ110 charge CV record present=%u\n", (unsigned)charge_cv_available);
        }
        if (!s->ready) goto done;
        data_candidate = data_container(parts, scratch);
        if (!s->ready) goto done;
        s->bsize[0] = PLQ_UFS_BLOCK;
        if (load_nvram && data_candidate && parts[NVRAM_PART].blocks >= ACE6_NVRAM_BLOCKS)
            nvram_load((uint32_t)parts[NVRAM_PART].start);
        if (s->ready) return;
    }
done:
    s->ready = false;
    bool restored = restore();
    hakios_tl("ace6-ufs: RAM root, controller restored=%u status=%06x\n", (unsigned)restored, s->last_st);
}

static uint32_t storage_mode(void)
{
    uint32_t mode = 0, common = 1, other;
    if (!PE_parse_boot_argn("ace6_ufs_ro", &mode, sizeof(mode)) || mode < 1 || mode > 3 ||
        !PE_parse_boot_argn("ufs", &common, sizeof(common)) || common ||
        PE_parse_boot_argn("ufs_shared_pa", &other, sizeof(other)) ||
        PE_parse_boot_argn("ufs_write", &other, sizeof(other)) ||
        !hakios_board() || strcmp(hakios_board()->name, "ace6") ||
        !hakios_board_has(HAKIOS_HAS_GPU_A830) || !hakios_board_has(HAKIOS_HAS_TOUCH_S3910)) return 0;
    return mode;
}

/* IOKit needs the proxy before /dev exists. Publish devices later, from bsd_init. */
bool ace6_nvram_proxy(const uint8_t **image, uint32_t *bank)
{
    uint32_t enabled;
    if (!PE_parse_boot_argn("ace6_nvram", &enabled, sizeof(enabled)) || enabled != 1 || storage_mode() != 2)
        return false;
    os_atomic_store(&active, 1u, seq_cst);
    if (!os_atomic_load(&closing, seq_cst) && !plq) scan(2, true);
    os_atomic_store(&active, 0u, release);
    if (!nvram_loaded) {
        /* A failed early probe can be retried by bsd_init after safe handback. */
        if (plq && !plq->ready && !list_changed) plq = NULL;
        return false;
    }
    *bank = nvram_bank;
    *image = nvram_valid[*bank] ? nvram_banks[*bank] : NULL;
    return true;
}

void ace6_ufs_init(void)
{
    uint32_t mode = storage_mode();
    if (!mode) return;
    PE_parse_boot_argn("touch_lat", &ufs_profile, sizeof(ufs_profile));
    PE_parse_boot_argn("ace6_ufs_mutex", &ufs_queue_mutex, sizeof(ufs_queue_mutex));
    os_atomic_store(&active, 1u, seq_cst);
    if (!os_atomic_load(&closing, seq_cst)) {
        if (!plq) scan(mode, false);
        if (mode == 2 && plq && plq->ready) {
            if (ufs_queue_mutex) {
                PE_parse_boot_argn("ace6_ufs_sleep", &ufs_sleep_wait, sizeof(ufs_sleep_wait));
                if (ufs_sleep_wait) PE_parse_boot_argn("ace6_perf", &ufs_short_wait, sizeof(ufs_short_wait));
            }
            int major = bdevsw_add(-1, &plq_ufs_bdevsw);
            if (major >= 0 && devfs_make_node(makedev(major, 0), DEVFS_BLOCK, UID_ROOT, GID_WHEEL, 0400,
                    "ufs_darwin")) {
                if (ufs_short_wait == 2) ufs_cluster_major = major;
                if (ufs_short_wait == 2) ufs_completion_init();
                ufs_async_start();
                if (ufs_sleep_wait) hakios_tl("ace6-ufs: sleep after 250 us of transfer polling, interval=%u us\n",
                    ufs_short_wait ? 250u : 1000u);
                if (ufs_dma_batch == 2)
                    hakios_tl("ace6-ufs: transfer max_kib=%u pages=%u\n",
                        transfer_blocks(plq) * PLQ_UFS_BLOCK / 1024, plq->data_pages);
                hakios_tl("ace6-ufs: /dev/ufs_darwin read-only APFS blocks=%llu\n",
                    (unsigned long long)plq->pblks[0]);
                if (data_candidate && devfs_make_node(makedev(major, 1), DEVFS_BLOCK, UID_ROOT, GID_WHEEL,
                        0600, "ufs_darwin_var")) {
                    data_enabled = true;
                    hakios_tl("ace6-ufs: /dev/ufs_darwin_var APFS blocks=%llu\n",
                        (unsigned long long)plq->pblks[1]);
                    if (nvram_loaded) ace6_nvram_register();
                }
            } else {
                plq->ready = false;
                restore();
            }
        }
    }
    os_atomic_store(&active, 0u, release);
}
