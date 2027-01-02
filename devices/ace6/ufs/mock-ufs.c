/* Host substitute for kernel APIs and the PLQ110 controller. No device access. */
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/sysmacros.h>
#include "gic_v3_spi_state.h"
#define ACE6_UFS_HOST 1
#define __unused __attribute__((unused))
#define __builtin_arm_yield() ((void)0)
#define os_atomic_load(p,o) (*(p))
#define os_atomic_store(p,x,o) (*(p)=(x))
#define os_atomic_xchg(p,x,o) __atomic_exchange_n(p,x,__ATOMIC_SEQ_CST)
#define os_atomic_cmpxchg(p,old,x,o) __sync_bool_compare_and_swap(p,old,x)
#define os_atomic_inc(p,o) (++*(p))
#define FlushPoC_DcacheRegion(p,n) ((void)0)
#define kalloc_data(n,f) calloc(1,n)
#define kfree_data(p,n) free(p)
#define kvtophys(p) mock_physical(p)
static uint64_t mock_time;
#define mach_absolute_time() mock_time
#define absolutetime_to_nanoseconds(t,n) (*(n)=(t))
#define LCK_GRP_DECLARE(name, label) int name __attribute__((unused))
#define LCK_MTX_DECLARE(name, group) bool name
static bool lck_mtx_try_lock(bool *lock) { if (*lock) return false; *lock = true; return true; }
static void lck_mtx_lock(bool *lock) { assert(lck_mtx_try_lock(lock)); }
static void lck_mtx_unlock(bool *lock) { assert(*lock); *lock = false; }
static void mock_sleep(unsigned ms);
#define IOSleep(ms) mock_sleep(ms)
typedef void *event_t;
static void mock_wait_us(unsigned us);
#define assert_wait_timeout(event, state, timeout, scale) mock_wait_us(timeout)
#define thread_block(continuation) mock_block()
#define clear_wait(thread, result) ((void)0)
#define THREAD_TIMED_OUT 1
static int mock_block(void);
typedef int kern_return_t;
#define KERN_SUCCESS 0
static void (*mock_irq_handler)(void *, uint32_t);
static bool mock_irq_enabled, mock_irq_delivered;
static void thread_wakeup(event_t event) { (void)event; mock_irq_delivered = true; }
#define FREAD 1
#define FWRITE 2
#define B_READ 1
#define HAKIOS_HAS_GPU_A830 1
#define HAKIOS_HAS_TOUCH_S3910 2
#define hakios_board_has(flag) true
#define D_DISK 1
#define eno_dump 0
#define DEVFS_BLOCK 1
#define UID_ROOT 0
#define GID_WHEEL 0
#define hakios_tl(...) ((void)snprintf(logline,sizeof(logline),__VA_ARGS__))
typedef uintptr_t vm_offset_t;
typedef void *proc_t;
enum {DKIOCGETBLOCKSIZE, DKIOCSETBLOCKSIZE, DKIOCGETPHYSICALBLOCKSIZE, DKIOCGETBLOCKCOUNT,
      DKIOCISWRITABLE, DKIOCGETMAXBLOCKCOUNTREAD, DKIOCGETMAXSEGMENTBYTECOUNTREAD,
      DKIOCSYNCHRONIZE, DKIOCSYNCHRONIZECACHE, DKIOCGETMAXBLOCKCOUNTWRITE};
#define PAGE_SHIFT 14
#define PAGE_SIZE (1u << PAGE_SHIFT)
#define PAGE_MASK (PAGE_SIZE - 1)
enum { cppvPsnk = 1, cppvPsrc = 2, cppvKmap = 64 };
typedef uintptr_t upl_page_info_t;
typedef struct mock_upl { upl_page_info_t pages[4]; uint32_t size; } *upl_t;
typedef struct buf {
    int64_t blk;
    unsigned dev, count, flags, err, resid, done;
    char *data;
    upl_t upl;
    uint32_t upl_offset;
} *buf_t;
#define buf_device(bp) ((bp)->dev)
#define buf_count(bp) ((bp)->count)
#define buf_blkno(bp) ((bp)->blk)
#define buf_flags(bp) ((bp)->flags)
#define buf_dataptr(bp) ((bp)->data)
#define buf_upl(bp) ((bp)->upl)
#define buf_uploffset(bp) ((bp)->upl_offset)
#define upl_get_internal_page_list(upl) ((upl)->pages)
#define upl_get_size(upl) ((upl)->size)
#define upl_page_present(pages, index) ((pages)[index] != 0)
#define upl_phys_page(pages, index) ((pages)[index])
static kern_return_t copypv(uint64_t from, uint64_t to, unsigned bytes, int flags)
{
    assert(flags == (cppvKmap | cppvPsrc) || flags == (cppvKmap | cppvPsnk));
    uint64_t phys = flags & cppvPsrc ? from : to;
    assert((phys & PAGE_MASK) + bytes <= PAGE_SIZE);
    memcpy((void *)(uintptr_t)to, (void *)(uintptr_t)from, bytes);
    return KERN_SUCCESS;
}
#define buf_setresid(bp,x) ((bp)->resid=(x))
#define buf_seterror(bp,x) ((bp)->err=(x))
static void mock_biodone(buf_t bp);
#define buf_biodone(bp) mock_biodone(bp)
#define VM_PROT_READ 1
#define VM_PROT_DEFAULT 3
static char *upl_data;
static buf_t mapped_buf;
static unsigned mappings;
static int buf_map_range_with_prot(buf_t bp, caddr_t *addr, int prot) {
    assert(!mapped_buf && !bp->data);
    assert(prot == ((bp->flags & B_READ) ? VM_PROT_DEFAULT : VM_PROT_READ));
    if (!upl_data) return ENOMEM;
    *addr = upl_data;
    mapped_buf = bp;
    mappings++;
    return 0;
}
static int buf_unmap_range(buf_t bp) {
    assert(mapped_buf == bp);
    mapped_buf = NULL;
    return 0;
}
struct bdevsw {int (*d_open)(), (*d_close)(), (*d_ioctl)(), (*d_psize)(); void (*d_strategy)(buf_t); int d_type,d_dump;};
static unsigned nodes, commands, reads, common, mode, conflict, last_read;
static uint32_t charge_battery_mode = 7;
static bool use_mutex, scatter_pages;
static unsigned use_dma_batch;
static char logline[512];
static const char *scenario;
static uint32_t system_crc, gpt_crc, var_crc;
#define DATA_CASE (!strncmp(scenario,"data",4))
#define NVRAM_CASE (!strncmp(scenario,"data_nvram",10))
#define IS(x) (!strcmp(scenario,x))
#define H8_CASE (!strncmp(scenario,"h8_",3))
static struct board {const char *name;} board = {"ace6"};
static struct board *hakios_board(void) {return &board;}
static int bdevsw_add(int m,const struct bdevsw *ops) {assert(m==-1 && ops->d_type==D_DISK);return 2;}
static void *devfs_make_node(dev_t dev,int type,int uid,int gid,int perm,const char *name) {
    if (minor(dev)==1) assert(DATA_CASE && perm==0600 && !strcmp(name,"ufs_darwin_var"));
    else assert(minor(dev)==0 && perm==0400 && !strcmp(name,"ufs_darwin"));
    ++nodes; return &nodes;
}
static bool PE_parse_boot_argn(const char *name,uint32_t *out,unsigned sz) {
    if (!strcmp(name, "ace6_battmgr") && !strncmp(scenario, "charge_", 7)) {
        *out = charge_battery_mode;
        return true;
    }
    if (!strcmp(name,"ace6_ufs_mutex")) { *out=use_mutex;return true; }
    if (!strcmp(name,"ace6_ufs_dma_batch")) { *out=use_dma_batch;return true; }
    if (!strcmp(name,"ace6_ufs_async") && !strncmp(scenario, "data_async", 10)) { *out=4;return true; }
    if (H8_CASE && !strcmp(name,"ace6_ufs_ahit")) { *out=1;return true; }
    if (IS("data_grouped") && !strcmp(name,"ace6_ufs_sleep")) { *out=1;return true; }
    if (IS("data_grouped") && !strcmp(name,"ace6_perf")) { *out=2;return true; }
    if (!strcmp(name,"ace6_nx_crc") && IS("stale")) { *out=1; return true; }
    if (DATA_CASE) {
        if (!strcmp(name,"ace6_nvram") && NVRAM_CASE) { *out=1;return true; }
        if (!strcmp(name,"ace6_data")) { *out=!IS("data_off");return true; }
        if (!strcmp(name,"ace6_nx_crc")) { *out=system_crc;return !IS("data_nosystem"); }
        if (!strcmp(name,"ace6_var_id")) { *out=var_crc ^ IS("data_uuid");return true; }
        if (!strcmp(name,"ace6_gpt")) { *out=gpt_crc ^ IS("data_gpt");return true; }
        if (!strcmp(name,"ace6_var_lba")) { *out=160+IS("data_start");return true; }
        if (!strcmp(name,"ace6_var_n")) { *out=64+IS("data_count");return true; }
    }
    if (!strcmp(name,"ace6_ufs_ro")) *out=mode;
    else if (!strcmp(name,"ufs")) *out=common;
    else return conflict;
    return true;
}
static uint32_t regs[0x3000 / 4];
static bool h8_asleep;
/* Keep only the blocks exercised by the second LUN's mock. */
static uint8_t disk[256*4096], charge_gpt[5][4096], charge_block[4096];
static unsigned charge_requests;
static uint32_t plq_hc_rd(uint32_t off) {return regs[off/4];}
static void plq_hc_wr(uint32_t off,uint32_t value);
static vm_offset_t plq_probe(void) {return 1;}
static unsigned peer_queries;
static bool plq_uic_cmd(unsigned cmd,unsigned arg);
static bool plq_ufs_wait_mask(unsigned reg,unsigned mask,unsigned want,unsigned us) {
    return (plq_hc_rd(reg)&mask)==want;
}
static kern_return_t gic_v3_spi_snapshot(uint32_t id, struct gic_v3_spi_state *state)
{
    assert(id == 297);
    *state = (struct gic_v3_spi_state){.intid = id, .priority = 0x80};
    return KERN_SUCCESS;
}
static kern_return_t gic_v3_spi_install_masked(uint32_t id, bool edge,
    void (*handler)(void *, uint32_t), void *context, uint32_t *claimed)
{
    assert(id == 297 && !edge && !context && !mock_irq_handler);
    mock_irq_handler = handler;
    *claimed = 1;
    return KERN_SUCCESS;
}
static kern_return_t gic_v3_spi_set_enabled_checked(uint32_t id, bool enabled)
{
    assert(id == 297 && mock_irq_handler);
    mock_irq_enabled = enabled;
    return KERN_SUCCESS;
}
static kern_return_t gic_v3_spi_remove_checked(uint32_t id)
{
    assert(id == 297 && mock_irq_handler && !regs[0x24 / 4]);
    mock_irq_handler = NULL;
    mock_irq_enabled = false;
    return KERN_SUCCESS;
}
static kern_return_t gic_v3_spi_restore(const struct gic_v3_spi_state *state)
{
    assert(state->intid == 297 && state->priority == 0x80 && !mock_irq_handler);
    return KERN_SUCCESS;
}
static uintptr_t mock_physical(uintptr_t address);
#include <Ace6Ufs.c>

static void mock_biodone(buf_t bp)
{
    for (unsigned i = 0; i < ufs_async_depth; ++i) {
        if (async_slot[i].buffer != bp) continue;
        assert(!ufs_queue_lock && async_slot[i].draining && ufs_async_inflight);
    }
    ++bp->done;
}

static bool plq_uic_cmd(unsigned cmd, unsigned arg)
{
    if (cmd == 1 && arg == TX_FSM_LANE0) {
        assert(H8_CASE && !regs[HC_AHIT / 4]);
        plq->uic_a3 = h8_asleep ? TX_FSM_HIBERN8 : TX_FSM_ACTIVE;
        regs[PLQ_HC_IS / 4] |= HC_UIC_COMPLETE;
        return true;
    }
    if (cmd == 0x18 && !arg) {
        if (H8_CASE) {
            assert(h8_asleep && !regs[HC_AHIT / 4]);
            if (IS("h8_bad_exit")) return false;
            h8_asleep = false;
            regs[PLQ_HC_HCS / 4] = 0x10f;
        } else {
            assert(peer_queries == 1 && !commands);
        }
        regs[PLQ_HC_IS / 4] |= IS("entry") ? 0x40 : HC_HIBERN8_EXIT;
        return true;
    }
    assert(cmd == 3 && arg == 0x15710000);
    ++peer_queries;
    return (!IS("wake") && !IS("entry")) || peer_queries > 1;
}

/* Place the middle two bounce pages in another physical extent. */
static const uint64_t dma_gap = 1ull << 48;
static uintptr_t mock_physical(uintptr_t address)
{
    uintptr_t start = (uintptr_t)plq->data_va + 2 * PLQ_UFS_PAGE_BYTES;
    return scatter_pages && address >= start && address < start + 2 * PLQ_UFS_PAGE_BYTES
        ? address + dma_gap : address;
}

static unsigned nvram_registered, nvram_commands;
static uint32_t nvram_target;
void ace6_nvram_register(void) { ++nvram_registered; }
void ace6_nvram_sync_on_return(void) {}

static unsigned waits;
static unsigned transfer_sleeps;
static unsigned first_wait_us;
static bool deferred_transfer, complete_transfer;
static bool irq_during_sleep;
static void mock_wait_us(unsigned us) {
    assert(deferred_transfer && plq->busy && !closing);
    unsigned poll_us = ufs_irq_enabled ? ufs_irq_poll_us : ufs_short_wait ? 250u : 1000u;
    assert(us <= poll_us && us > 0);
    mock_time += us * 1000;
    if (!transfer_sleeps) first_wait_us = us;
    if (++transfer_sleeps == 3 && complete_transfer && !irq_during_sleep)
        regs[PLQ_HC_UTRLDBR/4] = 0;
}
static int mock_block(void)
{
    if (irq_during_sleep && complete_transfer && transfer_sleeps == 3) {
        assert(mock_irq_enabled && regs[HC_IE / 4] == HC_TRANSFER_COMPLETE);
        regs[PLQ_HC_UTRLDBR / 4] = 0;
        regs[PLQ_HC_IS / 4] |= HC_TRANSFER_COMPLETE;
        mock_irq_handler(NULL, 297);
        assert(!(regs[PLQ_HC_IS / 4] & HC_TRANSFER_COMPLETE) && mock_irq_delivered);
        return 0;
    }
    return THREAD_TIMED_OUT;
}
static void mock_sleep(unsigned ms) {
    if (IS("data_async_fence") && ufs_async_inflight) {
        assert(ms == 1 && plq->busy && !ufs_queue_lock);
        regs[PLQ_HC_UTRLDBR / 4] = 0;
        lck_mtx_lock(&ufs_queue_lock);
        assert(async_complete(0, 0, true));
        assert(async_complete(1, 0, true));
        lck_mtx_unlock(&ufs_queue_lock);
        return;
    }
    if (H8_CASE && regs[HC_AHIT / 4] == AHIT_MS(5)) {
        assert(ms == 1);
        if (!IS("h8_no_entry")) {
            h8_asleep = true;
            ++regs[HC_HW_H8_ENTER / 4];
        }
        return;
    }
    if (deferred_transfer) {
        mock_wait_us(ms * 1000);
        return;
    }
    assert(plq->busy && closing);
    if (ms == 1000) {
        assert(!list_changed && list_base() == 0xd6527000);
        return;
    }
    if (ms == 50 && IS("data_grouped")) {
        assert(!list_changed && ufs_exit_log == UFS_LOG_PENDING);
        assert(ace6_ufs_log_received() && !ace6_ufs_log_received());
        ++waits;
        return;
    }
    assert(ms == 1 && (IS("data_busy") || IS("data_drain")));
    waits++;
    if (IS("data_drain")) plq->busy = 0;
}

static void plq_hc_wr(uint32_t off,uint32_t value) {
    if (off==PLQ_HC_IS) {regs[off/4]&=~value;return;}
    if (off==PLQ_HC_UTRLCNR) {regs[off/4]&=~value;return;}
    if (off == PLQ_HC_UTRLDBR) regs[off/4] |= value;
    else regs[off/4]=value;
    if (off!=PLQ_HC_UTRLDBR) return;
    bool h8_probe = h8_asleep && regs[HC_AHIT / 4] == AHIT_MS(5);
    if (h8_probe) {
        h8_asleep = false;
        ++regs[HC_HW_H8_EXIT / 4];
    }
    commands++;
    assert(value && !(value & (value - 1)));
    unsigned slot = __builtin_ctz(value);
    bool parallel = slot >= ASYNC_FIRST_SLOT;
    assert(!parallel || !strncmp(scenario, "data_async", 10));
    uint32_t *utrd=(uint32_t *)(uintptr_t)list_base()+slot*8;
    uint8_t *c=(uint8_t *)(uintptr_t)(utrd[4]|((uint64_t)utrd[5]<<32));
    bool write=c[16]==0x2a, flush=c[16]==0x35;
    assert(c[0]==1 && c[3]==slot && c[1]==(write ? 0x20 : slot ? 0x40:0));
    assert(utrd[0]==((1u<<24)|(write ? (1u<<25) : (slot ? (1u<<26) : 0))) && utrd[2]==15);
    assert(c[16]==0 || c[16]==0x1b || c[16]==0x25 || c[16]==0x28 || write || flush);
    if (write || flush) assert(DATA_CASE && data_enabled && !data_failed);
    bool nvram_io = nvram_target && (write || flush);
    if (nvram_io) {
        unsigned step = ++nvram_commands;
        assert(step <= 4 && (flush == (step % 2 == 0)));
        if (write) assert(plq110_ufs_be32(c+18) == nvram_target + (step == 1));
    }
    if (flush) assert(!slot && !plq110_ufs_be32(c+12) && !(utrd[7]&65535));
    bool charge_lun = c[2] == PLQ_CHARGE_LUN;
    if (charge_lun) {
        assert(!strncmp(scenario, "charge_", 7) && !parallel && (c[16] == 0x25 || c[16] == 0x28));
        ++charge_requests;
    } else {
        assert(c[2] == (c[16] == 0x1b ? 0xd0 : 0));
    }
    if (IS("timeout")) return;
    if (slot) {
        uint32_t *prd=(uint32_t *)(void *)(c+1024);
        unsigned n=plq110_ufs_be32(c+12), total=0;
        unsigned lba=plq110_ufs_be32(c+18);
        const uint8_t *src;
        uint8_t capacity[8]={0,0,0,255,0,0,16,0};
        if (c[16]==0x25) {
            assert(n==8);
            if (charge_lun) { capacity[2] = 7; capacity[3] = 0xff; }
            if (IS("badcap") || (charge_lun && IS("charge_badcap"))) capacity[6]=2;
            src=capacity;
        } else if (charge_lun) {
            assert(n == 4096);
            switch (lba) {
            case 1: src = charge_gpt[0]; break;
            case 2: src = charge_gpt[1]; break;
            case 2043: src = charge_gpt[3]; break;
            case 2047: src = charge_gpt[4]; break;
            default: assert(lba == 32 + PLQ_CHARGE_CV_OFFSET / PLQ_UFS_BLOCK); src = charge_block; break;
            }
        } else {
            assert((write || c[16]==0x28) && n==4096u*c[24] && n &&
                   n<=transfer_blocks(plq)*4096 && lba<256 && lba+n/4096<=256);
            if (write) {
                assert(c[17]==8 && !c[23]);
                assert((lba>=160 && lba+n/4096<=224) || (nvram_io && n==4096 && lba>=224 && lba<228));
            }
            if (mode==3 && reads>=4) {
                assert((IS("probe") || IS("probe_error")) && reads<10);
                assert(lba==32+(reads-4)*32 && n==131072 && (utrd[7]&65535)==8);
                for (unsigned j=0; j<n; ++j) assert(plq->data_va[j]==0xa1+reads-4);
            } else {
                assert((lba>=1 && lba+n/4096<=6) || lba>=250 || (mode==2 && lba>=32 && lba+n/4096<=128)
                       || (DATA_CASE && lba>=160 && lba+n/4096<=224)
                       || (NVRAM_CASE && lba>=224 && lba+n/4096<=228));
            }
            reads++; last_read=lba; src=disk+lba*4096;
        }
        unsigned segments = utrd[7] & 65535;
        if (n == transfer_blocks(plq) * PLQ_UFS_BLOCK) {
            unsigned expected_segments = plq->data_pages;
            if (ufs_dma_batch) expected_segments = scatter_pages ? 3u : 1u;
            assert(segments == expected_segments);
        }
        for (unsigned j=0;j<segments;j++,prd+=4) {
            uint64_t pa=prd[0]|((uint64_t)prd[1]<<32);
            unsigned length = prd[3] + 1, page = total / PLQ_UFS_PAGE_BYTES;
            assert(total % PLQ_UFS_PAGE_BYTES == 0 && page < plq->data_pages);
            const uint64_t *phys = parallel ? async_slot[(slot - ASYNC_FIRST_SLOT) / ASYNC_SLOT_STRIDE].phys : plq->data_pa;
            assert(pa == phys[page] && length && length <= n - total);
            for (unsigned at = PLQ_UFS_PAGE_BYTES; at < length; at += PLQ_UFS_PAGE_BYTES) {
                assert(page + at / PLQ_UFS_PAGE_BYTES < plq->data_pages);
                assert(phys[page + at / PLQ_UFS_PAGE_BYTES] == pa + at);
            }
            void *bounce = (void *)(uintptr_t)(pa & ~dma_gap);
            if (write && !(nvram_io && ((nvram_commands == 1 && IS("data_nvram_tail_error")) ||
                    (nvram_commands == 3 && IS("data_nvram_head_error")))))
                memcpy(disk+lba*4096+total,bounce,length);
            else if (write) { /* Failed command did not reach the media. */ }
            else memcpy(bounce,src+total,length);
            total+=length;
        }
        assert(total==n);
        if (h8_probe && IS("h8_bad_gpt")) plq->data_va[7] ^= 1;
    }
    c[512] = 0x21;
    c[514] = charge_lun && !IS("charge_wrong_lun") ? PLQ_CHARGE_LUN : 0;
    c[515]=IS("invalidtag")?3:slot;c[527]=IS("residual");utrd[2]=0;
    if (IS("probe_error") && reads==6) c[527]=1;
    if ((IS("data_nvram_read_error") && c[16] == 0x28 && last_read == 226) ||
        (nvram_io && ((nvram_commands == 1 && IS("data_nvram_tail_error")) ||
            (nvram_commands == 2 && IS("data_nvram_tail_flush_error")) ||
            (nvram_commands == 3 && IS("data_nvram_head_error")) ||
            (nvram_commands == 4 && IS("data_nvram_head_flush_error"))))) c[519]=2;
    if ((IS("data_error") && write) || (IS("data_flush_error") && flush)) c[519]=2;
    regs[PLQ_HC_UTRLCNR/4]|=value;
    if (!deferred_transfer && !parallel) regs[off/4] &= ~value;
}

static void test_async(void)
{
    char readback[4096] = {0}, source[4096];
    memset(source, 0xa3, sizeof(source));
    struct buf read = {.dev = makedev(2, 0), .blk = 1, .count = sizeof(readback), .flags = B_READ, .data = readback};
    struct buf write = {.dev = makedev(2, 1), .blk = 2, .count = sizeof(source), .data = source};
    assert(ufs_async_depth == 4 && data_enabled);
    plq_ufs_strategy(&read);
    plq_ufs_strategy(&write);
    assert(!read.done && !write.done && ufs_async_inflight == 2 && ufs_async_peak == 2);
    assert(ufs_async_hw_peak == 2 && ufs_async_overlap == 1);
    assert(__builtin_popcount(plq_hc_rd(PLQ_HC_UTRLDBR)) == 2);
    if (IS("data_async_timeout")) {
        mock_time += 2000000000ULL;
        lck_mtx_lock(&ufs_queue_lock);
        uint32_t stuck = plq_hc_rd(PLQ_HC_UTRLDBR);
        assert(async_complete(0, stuck, true) && read.done == 1 && read.err == ETIMEDOUT);
        regs[PLQ_HC_UTRLDBR / 4] = 1u << async_tag(0);
        assert(async_complete(1, plq_hc_rd(PLQ_HC_UTRLDBR), true) && write.done == 1 && write.err == EIO);
        lck_mtx_unlock(&ufs_queue_lock);
        assert(!ufs_async_inflight && !plq->ready && data_failed && ufs_async_errors == 2);
        assert(!ace6_ufs_finish() && list_changed);
        return;
    }
    if (IS("data_async_fence")) {
        assert(!sync_data() && read.done == 1 && write.done == 1 && !ufs_async_inflight);
        assert(ace6_ufs_finish());
        return;
    }
    regs[PLQ_HC_UTRLDBR / 4] &= ~(1u << async_tag(1));
    lck_mtx_lock(&ufs_queue_lock);
    assert(async_complete(1, plq_hc_rd(PLQ_HC_UTRLDBR), true) && write.done == 1 && !write.err);
    assert(!async_complete(0, plq_hc_rd(PLQ_HC_UTRLDBR), true) && !read.done);
    regs[PLQ_HC_UTRLDBR / 4] = 0;
    assert(async_complete(0, 0, true) && read.done == 1 && !read.err);
    lck_mtx_unlock(&ufs_queue_lock);
    assert(!memcmp(readback, disk + 33 * 4096, sizeof(readback)));
    assert(!memcmp(source, disk + 162 * 4096, sizeof(source)));
    assert(!sync_data() && ufs_async_submitted == ufs_async_completed && !ufs_async_errors);
    assert(ace6_ufs_finish());
}

static void test_async_upl(void)
{
    static _Alignas(PAGE_SIZE) uint8_t pages[4][PAGE_SIZE];
    const unsigned half = 2048;
    const unsigned offset = PAGE_SIZE - half;
    struct mock_upl upl = {
        .pages = {(uintptr_t)pages[0] >> PAGE_SHIFT, (uintptr_t)pages[2] >> PAGE_SHIFT,
                  (uintptr_t)pages[1] >> PAGE_SHIFT, (uintptr_t)pages[3] >> PAGE_SHIFT},
        .size = sizeof(pages),
    };
    memset(pages[1] + offset, 0xad, half);
    memset(pages[3], 0x39, half);
    struct buf read = {.dev = makedev(2, 0), .blk = 1, .count = 2 * half, .flags = B_READ,
                      .upl = &upl, .upl_offset = offset};
    struct buf write = {.dev = makedev(2, 1), .blk = 2, .count = 2 * half,
                       .upl = &upl, .upl_offset = 2 * PAGE_SIZE + offset};
    unsigned before = mappings;
    plq_ufs_strategy(&read);
    plq_ufs_strategy(&write);
    assert(!read.done && !write.done && ufs_async_hw_peak == 2);
    regs[PLQ_HC_UTRLDBR / 4] = 0;
    lck_mtx_lock(&ufs_queue_lock);
    assert(async_complete(1, 0, true) && async_complete(0, 0, true));
    lck_mtx_unlock(&ufs_queue_lock);
    assert(read.done == 1 && write.done == 1 && !read.err && !write.err);
    assert(mappings == before && !mapped_buf);
    assert(!memcmp(pages[0] + offset, disk + 33 * 4096, half));
    assert(!memcmp(pages[2], disk + 33 * 4096 + half, half));
    assert(!memcmp(pages[1] + offset, disk + 162 * 4096, half));
    assert(!memcmp(pages[3], disk + 162 * 4096 + half, half));
    assert(!sync_data() && ace6_ufs_finish());
}

static void test_nvram(void)
{
    const uint8_t *image = NULL;
    uint32_t bank = 0, generation;
    bool enabled = !IS("data_nvram_short") && !IS("data_nvram_read_error");
    assert(ace6_nvram_proxy(&image, &bank) == enabled && !nodes);
    ace6_ufs_init();
    assert(nodes == 2 && nvram_registered == enabled);
    assert(plq_ufs_open(2,FREAD|FWRITE,0,NULL) == ENXIO);
    assert(plq_ufs_exec(0x2a,223,2)==EPERM && plq_ufs_exec(0x2a,228,1)==EPERM);
    if (!enabled) {
        assert(plq_ufs_exec(0x2a,224,1)==EPERM);
        assert(ace6_ufs_finish());
        return;
    }
    bool empty = IS("data_nvram_empty");
    unsigned expected = IS("data_nvram_bad_adler") || IS("data_nvram_bad_header") || empty ? 0 : 1;
    assert(bank == expected && ace6_nvram_position(&generation) == expected);
    assert(generation == (empty || IS("data_nvram_wrap") ? 0 : (expected ? 12 : 10)));
    assert(empty ? image == NULL : image != NULL && nvram_whole(image));
    static uint8_t candidate[ACE6_NVRAM_BANK_SIZE], previous[ACE6_NVRAM_BANK_SIZE];
    assert(ace6_nvram_read(bank, ACE6_NVRAM_BANK_SIZE - 1, previous, 2) == EINVAL);
    assert(ace6_nvram_read(bank, 0, previous, sizeof(previous)) == 0);
    if (empty) {
        memcpy(candidate, "\x5a\xa4\x02\0nvram", 9);
        memcpy(candidate + 32, "\x70\xfc\xfe\x01" "common", 10);
        /* Header checksums are independent of the payload. */
        for (unsigned off = 0; off <= 32; off += 32) {
            unsigned sum = candidate[off];
            for (unsigned i=2;i<16;++i) sum += candidate[off+i];
            candidate[off+1] = (sum-1)%255+1;
        }
    } else {
        memcpy(candidate, image, sizeof(candidate));
    }
    candidate[20] = (uint8_t)(generation + 2);
    candidate[4097] = 0x33;
    uint32_t lo = 1, hi = 0;
    for (unsigned i=20;i<sizeof(candidate);++i) {
        lo = (lo+candidate[i])%65521;
        hi = (hi+lo)%65521;
    }
    uint32_t sum = (hi<<16)|lo;
    memcpy(candidate+16, &sum, sizeof(sum));
    assert(nvram_whole(candidate));
    unsigned before = commands, dest = bank ^ 1u;
    assert(ace6_nvram_commit(bank, candidate) == EINVAL && commands == before);
    assert(ace6_nvram_commit(dest, previous) == EINVAL && commands == before);
    nvram_target = 224 + 2*dest;
    unsigned failure = IS("data_nvram_tail_error") ? 1 : IS("data_nvram_tail_flush_error") ? 2 :
        IS("data_nvram_head_error") ? 3 : IS("data_nvram_head_flush_error") ? 4 : 0;
    assert(ace6_nvram_commit(dest, candidate) == (failure ? EIO : 0));
    assert(nvram_commands == (failure ? failure : 4));
    assert(!memcmp(previous, disk + (224 + 2*bank)*PLQ_UFS_BLOCK, sizeof(previous)));
    assert(ace6_nvram_position(&generation) == (failure ? bank : dest));
    if (failure) assert(ace6_nvram_commit(dest, candidate) == ENXIO);
    else assert(!memcmp(candidate, disk + nvram_target*PLQ_UFS_BLOCK, sizeof(candidate)));
    nvram_target = 0;
    ace6_ufs_end_run(false);
    assert(!list_changed && ace6_ufs_finish());
}

int main(int argc,char **argv) {
    assert(argc >= 2 && argc <= 5 && fread(disk,1,sizeof(disk),stdin)==sizeof(disk));
    for (int i = 2; i < argc; i++) {
        if (!strncmp(argv[i], "battery=", 8)) {
            char *end;
            unsigned long value = strtoul(argv[i] + 8, &end, 10);
            assert(argv[i][8] && !*end && value <= ACE6_BATTERY_SN28_UFCS_CURRENT_PROBE);
            charge_battery_mode = (uint32_t)value;
        } else if (!strcmp(argv[i], "mutex")) use_mutex = true;
        else if (!strcmp(argv[i], "contiguous")) use_dma_batch = 1;
        else if (!strcmp(argv[i], "wide")) use_dma_batch = 2;
        else {
            assert(!strcmp(argv[i], "scatter") || !strcmp(argv[i], "wide-scatter"));
            scatter_pages = true;
            use_dma_batch = !strcmp(argv[i], "wide-scatter") ? 2 : 1;
        }
    }
    scenario=argv[1];
    if (!strncmp(scenario, "charge_", 7)) {
        assert(fread(charge_gpt, 1, sizeof(charge_gpt), stdin) == sizeof(charge_gpt));
        assert(fread(charge_block, 1, sizeof(charge_block), stdin) == sizeof(charge_block));
    }
    mode=IS("scan") || IS("stock") || IS("wake") || IS("entry") ? 1:2;
    if (!strncmp(scenario,"probe",5)) mode=3;
    if(IS("off")) mode=0;
    if(IS("wrongboard")) board.name="other";
    conflict=IS("conflict");
    regs[0]=0xd5c7031f; regs[2]=0x400; regs[PLQ_HC_HCE/4]=1; regs[PLQ_HC_HCS/4]=0x10f;
    regs[HC_HW_VERSION / 4] = IS("h8_wrong_version") ? 0x50000000 : 0x60000000;
    regs[PLQ_HC_UTRLBA/4]=0xd6527000;regs[PLQ_HC_UTRLRSR/4]=1;
    regs[PLQ_HC_UTRLDBR/4]=IS("busy");
    system_crc=plq_gpt_crc(disk+32*4096,4096,false);
    gpt_crc=plq_gpt_u32(disk+4096+88);
    var_crc=plq_gpt_crc(disk+160*4096+72,16,false);
    if (NVRAM_CASE) { test_nvram(); return 0; }
    ace6_ufs_init();
    if (!strncmp(scenario, "charge_", 7)) {
        uint8_t record[ACE6_CHARGE_CV_RECORD_SIZE] = { 0 };
        bool available = ace6_ufs_charge_cv_record(record);
        bool policy = charge_battery_mode == ACE6_BATTERY_SN28_SDP_POLICY ||
            charge_battery_mode == ACE6_BATTERY_SN28_DCP_POLICY ||
            charge_battery_mode == ACE6_BATTERY_SN28_QC2_POLICY ||
            charge_battery_mode == ACE6_BATTERY_SN28_QC3_COMPAT_POLICY ||
            charge_battery_mode == ACE6_BATTERY_SN28_UFCS_PROBE ||
            charge_battery_mode == ACE6_BATTERY_SN28_UFCS_AUTH ||
            charge_battery_mode == ACE6_BATTERY_SN28_UFCS_INITIAL_PDO ||
            charge_battery_mode == ACE6_BATTERY_SN28_UFCS_BYPASS_PROBE ||
            charge_battery_mode == ACE6_BATTERY_SN28_UFCS_PUMP_PROBE ||
            charge_battery_mode == ACE6_BATTERY_SN28_UFCS_CURRENT_PROBE;
        assert(available == (policy && IS("charge_ok")));
        assert(lun_blocks == 256 && nodes == 1 && plq->ready && list_base() == plq->dma_pa);
        if (available) {
            assert(charge_requests == 6);
            assert(!memcmp(record, "cycle_cv_down", sizeof("cycle_cv_down")));
            assert(plq_gpt_u32(record + 16) == 200);
        } else if (policy) {
            assert(charge_requests == (IS("charge_badcap") || IS("charge_wrong_lun") ? 1 : 5));
        } else {
            assert(charge_requests == 0);
        }
        assert(plq_ufs_issue(0x2a, PLQ_CHARGE_LUN, 2048, 32, 1) == EPERM);
        assert(plq_ufs_issue(0x28, PLQ_CHARGE_LUN, 2048, 2048, 1) == EINVAL);
        assert(ace6_ufs_finish() && list_base() == saved_base);
        return 0;
    }
    if (IS("data_async_upl")) { test_async_upl(); return 0; }
    if (!strncmp(scenario, "data_async", 10)) { test_async(); return 0; }
    if (H8_CASE) {
        bool enabled = IS("h8_ok") || IS("h8_bad_exit");
        assert(nodes == 1 && list_changed && ufs_ahit_owned == enabled);
        assert(regs[HC_AHIT / 4] == (enabled ? AHIT_MS(50) : 0));
        h8_asleep = enabled;
        assert(ace6_ufs_finish() != IS("h8_bad_exit"));
        assert(list_changed == IS("h8_bad_exit") && regs[HC_AHIT / 4] == 0);
        assert(list_base() == (list_changed ? plq->dma_pa : saved_base));
        return 0;
    }
    if (DATA_CASE) {
        unsigned before=commands;
        if (IS("data_grouped")) {
            assert(ace6_ufs_cluster_reads(makedev(2, 0)) == use_mutex);
            assert(ace6_ufs_cluster_reads(makedev(2, 1)) == use_mutex);
            assert(!ace6_ufs_cluster_reads(makedev(2, 2)) && !ace6_ufs_cluster_reads(makedev(1, 0)));
            assert(!ace6_ufs_log_received());
            ace6_ufs_end_run(true);
            assert(waits == (unsigned)use_mutex && commands == before + 2);
            assert(!ace6_ufs_log_received() && ace6_ufs_finish());
            return 0;
        }
        if (IS("data_busy") || IS("data_drain") || IS("data_bad_exit")) {
            assert(data_enabled && nodes == 2);
            if (IS("data_bad_exit")) disk[160*4096] ^= 1;
            else plq->busy = 1;
            ace6_ufs_end_run(true);
            if (IS("data_busy")) {
                assert(waits == 500 && commands == before && list_changed && !ace6_ufs_finish());
                plq->busy = 0;
            } else {
                assert(waits == IS("data_drain") && flushes == 1 && last_read == 160);
                assert(!list_changed && !plq->ready && !plq->busy);
                assert(strstr(logline, IS("data_bad_exit") ? "flush=5 " : "flush=0 "));
                assert(sync_data() == ENXIO && commands == before + 2);
            }
            assert(ace6_ufs_finish());
            return 0;
        }
        if (IS("data") || IS("data_error") || IS("data_flush_error")) {
            assert(nodes==2 && data_enabled && !plq_ufs_open(1,FREAD|FWRITE,0,NULL));
            assert(plq_ufs_open(0,FWRITE,0,NULL)==EROFS && plq_ufs_open(2,FWRITE,0,NULL)==ENXIO);
            assert(plq_ufs_exec(0x2a,159,1)==EPERM && plq_ufs_exec(0x2a,223,2)==EPERM);
            assert(plq_ufs_exec(0x2a,UINT32_MAX,1)==EPERM);
            assert(plq_ufs_exec(0x2a,160,transfer_blocks(plq)+1)==EPERM);
            assert(plq_ufs_exec_ro(0x2a,161,1)==EPERM && plq_ufs_exec(0x42,0,0)==EPERM);
            static char data[33*4096]; memset(data,0x54,sizeof(data));
            struct buf bp={.blk=32,.count=sizeof(data),.data=data,.dev=1};
            plq_ufs_strategy(&bp);assert(bp.err==EINVAL && commands==before);
            bp.blk=1;bp.count--;plq_ufs_strategy(&bp);assert(bp.err==EINVAL && commands==before);
            bp.count++;
            bp.data = NULL;
            bp.err = 0;
            plq_ufs_strategy(&bp);
            assert(bp.err && !mapped_buf && commands == before);
            upl_data = data;
            bp.err = 0;
            plq_ufs_strategy(&bp);
            assert(!mapped_buf && mappings == 1);
            if (IS("data_error")) assert(bp.err==EIO && bp.resid==sizeof(data));
            else {
                assert(!bp.err && writes==(ufs_dma_batch == 2 ? 1u : 2u));
                assert(!memcmp(data,disk+161*4096,sizeof(data)));
                int err=plq_ufs_ioctl(1,DKIOCSYNCHRONIZE,NULL,0,NULL);
                assert(err==(IS("data_flush_error") ? EIO : 0));
            }
            if (IS("data")) {
                assert(flushes==1 && !data_errors);
                memset(data,0,sizeof(data));bp.flags=B_READ;plq_ufs_strategy(&bp);
                assert(!mapped_buf && mappings == 2);
                assert(!bp.err && !memcmp(data,disk+161*4096,sizeof(data)));
                if (ufs_dma_batch == 2) {
                    memcpy(plq->data_va, disk + 160 * 4096, 64 * 4096);
                    assert(plq_ufs_exec(0x2a, 160, 64) == 0);
                    assert(plq_ufs_exec(0x2a, 160, 65) == EPERM);
                    assert(wide_read_reported && wide_write_reported);
                }
            } else {
                before=commands;plq_ufs_strategy(&bp);assert(data_failed && bp.err==EIO && commands==before);
            }
            before = commands;
            ace6_ufs_end_run(false);
            assert(!list_changed && !plq->ready && !plq->busy);
            assert(commands == before + (IS("data") ? 2 : 0));
        } else assert(nodes==1 && !data_enabled && plq_ufs_exec(0x2a,161,1)==EPERM && commands==before);
        assert(ace6_ufs_finish()); return 0;
    }
    if (IS("root_type")) assert(reads==4 && !nodes);
    if (IS("stale")) assert(reads==5 && !nodes);
    if (mode==3) {
        unsigned expected = IS("probe") ? 10 : IS("probe_error") ? 6 : 4;
        assert(reads==expected && !nodes && !list_changed && !plq->ready);
    }
    if (IS("wake")) assert(peer_queries==2 && reads==4 && plq->pblks[0]==128 && !regs[0x20/4]);
    if (IS("entry")) assert(peer_queries==1 && !commands && regs[0x20/4]==0x40);
    if (IS("off") || IS("conflict") || IS("wrongboard") || IS("busy")) assert(!commands);
    if (IS("timeout")) {assert(commands==1 && !nodes && !ace6_ufs_finish()); return 0;}
    if (IS("invalidtag") || IS("residual") || IS("badcap")) assert(!reads && commands);
    if (IS("scan") || IS("stock")) {
        assert(reads==4 && plq->pblks[0]==(IS("stock")?0:128));
        if (IS("stock")) assert(last_read==251);
    }
    if (IS("inside") || IS("outside") || IS("past")) assert(reads==2 && !nodes && !plq->pblks[0]);
    if (IS("duplicate") || IS("overlap") || IS("header") || IS("entries") || IS("backup"))
        assert(!plq->pblks[0] && last_read!=32);
    if (IS("root")) {
        assert(nodes==1 && plq->pblks[0]==96 && plq_ufs_open(0,FREAD,0,NULL)==0);
        assert(plq_ufs_open(0,FWRITE,0,NULL)==EROFS && plq_ufs_open(1,FREAD,0,NULL)==ENXIO);
        unsigned before=commands;
        for(unsigned op=0;op<=255;op++) if(op && op!=0x1b && op!=0x25 && op!=0x28)
            assert(plq_ufs_exec_ro(op,0,0)==EPERM);
        unsigned maximum = ufs_dma_batch == 2 ? 64u : 32u;
        assert(plq_ufs_exec_ro(0x28,0,maximum+1)==EINVAL && plq_ufs_exec_ro(0x28,255,2)==EINVAL);
        uint64_t limit = 0;
        assert(!plq_ufs_ioctl(0, DKIOCGETMAXBLOCKCOUNTREAD, (char *)&limit, 0, NULL) && limit == maximum);
        assert(!plq_ufs_ioctl(0, DKIOCGETMAXSEGMENTBYTECOUNTREAD, (char *)&limit, 0, NULL) && limit == maximum * 4096);
        unsigned bs=512, writable=1;
        assert(!plq_ufs_ioctl(0,DKIOCISWRITABLE,(char *)&writable,0,NULL) && !writable);
        assert(!plq_ufs_ioctl(0,DKIOCSETBLOCKSIZE,(char *)&bs,0,NULL));
        static char target[140000];
        struct buf bp={.blk=9,.count=sizeof(target),.data=target};
        plq_ufs_strategy(&bp);assert(bp.err==EROFS && bp.done==1 && bp.resid==sizeof(target));
        bp.flags=B_READ;bp.blk=-1;plq_ufs_strategy(&bp);assert(bp.err==EINVAL && commands==before);
        bp.blk=9;bp.err=0;plq_ufs_strategy(&bp);
        assert(!bp.resid && !bp.err && commands==before+(ufs_dma_batch == 2 ? 1u : 2u));
        assert(!memcmp(target,disk+32*4096+9*512,sizeof(target)));
        if (ufs_dma_batch == 2) assert(plq_ufs_exec_ro(0x28, 32, 64) == 0 && wide_read_reported);
        bp.blk=96*8-1;plq_ufs_strategy(&bp);assert(!bp.err && bp.resid==sizeof(target)-512 && target[0]==127);
        if (use_mutex) {
            ufs_sleep_wait = 1;
            deferred_transfer = complete_transfer = true;
            assert(lock_io(plq, 0));
            assert(!plq_ufs_exec_ro(0x28, 32, 1) && transfer_sleeps == 3 && ufs_slow_commands == 1);
            ufs_short_wait = 1;
            transfer_sleeps = 0;
            assert(!plq_ufs_exec_ro(0x28, 32, 1) && transfer_sleeps == 3 && ufs_slow_commands == 2);
            assert(gic_v3_spi_snapshot(UFS_SPI, &ufs_spi_before) == KERN_SUCCESS);
            uint32_t claimed = 0;
            assert(!gic_v3_spi_install_masked(UFS_SPI, false, ufs_completion_interrupt, NULL, &claimed) && claimed);
            assert(!gic_v3_spi_set_enabled_checked(UFS_SPI, true));
            ufs_irq_enabled = ufs_irq_claimed = ufs_irq_restore_pending = true;
            irq_during_sleep = true;
            transfer_sleeps = 0;
            assert(!plq_ufs_exec_ro(0x28, 32, 1) && ufs_irq_count == 1 && ufs_irq_waits == 1 &&
                   ufs_irq_timeouts == 2 && !regs[HC_IE / 4]);
            irq_during_sleep = false;
            transfer_sleeps = 0;
            assert(!plq_ufs_exec_ro(0x28, 32, 1) && ufs_irq_count == 1 && ufs_irq_waits == 2 &&
                   ufs_irq_timeouts == 4 && !regs[HC_IE / 4]);
            ufs_irq_poll_us = 1000;
            transfer_sleeps = 0;
            assert(!plq_ufs_exec_ro(0x28, 32, 1) && ufs_irq_count == 1 && ufs_irq_waits == 3 &&
                   ufs_irq_timeouts == 6 && !regs[HC_IE / 4]);
            ufs_irq_quick_check = true;
            transfer_sleeps = 0;
            assert(!plq_ufs_exec_ro(0x28, 32, 1) && first_wait_us == 250 &&
                   ufs_irq_count == 1 && ufs_irq_waits == 4 && ufs_irq_timeouts == 8 && !regs[HC_IE / 4]);
            complete_transfer = false;
            transfer_sleeps = 0;
            assert(plq_ufs_exec_ro(0x28, 32, 1) == ETIMEDOUT && transfer_sleeps == 2001);
            assert(!regs[HC_IE / 4] && ufs_slow_commands == 7 && !plq->ready && list_changed);
            assert(ufs_completion_restore() && !mock_irq_enabled && !ufs_irq_restore_pending);
            unlock_io(plq);
            assert(!ace6_ufs_finish());
            return 0;
        }
        assert(!plq_ufs_close(0,FREAD,0,NULL));
    } else assert(!nodes);
    assert(ace6_ufs_finish() && list_base()==0xd6527000 && plq_hc_rd(PLQ_HC_UTRLRSR)==1);
    return 0;
}
