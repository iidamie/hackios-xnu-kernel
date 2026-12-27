/* K90 annibale_ufshc_rw/intr: submit a buf by slot and finish it from a
 * kernel worker. PLQ110 keeps the established descriptors and bounce DMA.
 * Separate each data UTRD by 128 B so a CPU cache clean cannot write back
 * a neighboring UTRD that the device is completing. Slots 0 and 1 remain
 * exclusive for control, boot discovery, NVRAM and legacy requests. */
enum { ASYNC_SLOTS = 4, ASYNC_FIRST_SLOT = 4, ASYNC_SLOT_STRIDE = 4 };
static unsigned ufs_async_cap;
static unsigned ufs_async_peak, ufs_async_hw_peak, ufs_async_submitted, ufs_async_completed, ufs_async_errors;
static unsigned ufs_async_overlap;
static uint32_t ufs_async_ring;

struct ufs_async_buffer {
    uint8_t *data;
    uint64_t pages[PLQ_UFS_WIDE_PAGES + 1];
    uint32_t first_offset;
};

struct ufs_async_slot {
    uint8_t *allocation;
    uint8_t *dma;
    uint64_t phys[PLQ_UFS_WIDE_PAGES];
    buf_t buffer;
    struct ufs_async_buffer io;
    uint64_t start;
    uint32_t count, prds;
    bool write, draining;
};

static struct ufs_async_slot async_slot[ASYNC_SLOTS];

/* Follow K90's pinned UPL page list while keeping PLQ110's bounce DMA.
 * A buf_map_range() alias belongs to its acquiring thread. The worker
 * cannot tear it down, and several buffers can share one UPL. */
static bool async_buffer_init(struct ufs_async_buffer *io, buf_t bp, uint32_t bytes)
{
    io->data = (uint8_t *)buf_dataptr(bp);
    if (io->data) return true;

    upl_t upl = buf_upl(bp);
    if (!upl) return false;
    upl_page_info_t *pages = upl_get_internal_page_list(upl);
    uint32_t offset = buf_uploffset(bp);
    uint32_t size = upl_get_size(upl);
    if (!pages || offset > size || bytes > size - offset) return false;
    io->first_offset = offset & PAGE_MASK;
    uint32_t count = (io->first_offset + bytes + PAGE_MASK) >> PAGE_SHIFT;
    if (count > sizeof(io->pages) / sizeof(io->pages[0])) return false;
    for (uint32_t i = 0; i < count; ++i) {
        int page = (int)((offset >> PAGE_SHIFT) + i);
        if (!upl_page_present(pages, page)) return false;
        io->pages[i] = (uint64_t)upl_phys_page(pages, page) << PAGE_SHIFT;
    }
    return true;
}

static int async_buffer_copy(const struct ufs_async_buffer *io, uint8_t *bounce, uint32_t bytes, bool write)
{
    if (io->data) {
        if (write) memcpy(bounce, io->data, bytes);
        else memcpy(io->data, bounce, bytes);
        return 0;
    }
    uint32_t offset = io->first_offset;
    int flags = cppvKmap;
#if HAS_MTE
    flags |= cppvDisableTagCheck;
#endif
    for (unsigned page = 0; bytes; ++page) {
        uint32_t chunk = PAGE_SIZE - offset;
        if (chunk > bytes) chunk = bytes;
        uint64_t address = io->pages[page] + offset;
        uint64_t kva = (uintptr_t)bounce;
        kern_return_t result = write ? copypv(address, kva, chunk, flags | cppvPsrc) :
                                       copypv(kva, address, chunk, flags | cppvPsnk);
        if (result != KERN_SUCCESS) return EIO;
        bounce += chunk;
        bytes -= chunk;
        offset = 0;
    }
    return 0;
}

static unsigned async_tag(unsigned index)
{
    return ASYNC_FIRST_SLOT + ASYNC_SLOT_STRIDE * index;
}

static uint32_t async_ucd(unsigned index)
{
    return 0x1400u + index * 0x800u;
}

static bool async_owns_list(void)
{
    return list_changed && list_base() == plq->dma_pa &&
           (plq_hc_rd(PLQ_HC_UTRLRSR) & 1u) && controller_operational() &&
           !(plq_hc_rd(PLQ_HC_UTRLDBR) & ~ufs_async_ring);
}

static void async_wait(event_t event)
{
    assert_wait_timeout(event, THREAD_UNINT, 1000, NSEC_PER_USEC);
    lck_mtx_unlock(&ufs_queue_lock);
    thread_block(THREAD_CONTINUE_NULL);
    lck_mtx_lock(&ufs_queue_lock);
}

static unsigned async_free_slot(void)
{
    for (unsigned i = 0; i < ufs_async_depth; ++i) {
        if (!async_slot[i].buffer) return i;
    }
    return ufs_async_depth;
}

/* The caller already verified the device minor and bounded its range. A
 * single request can use one data slot; unaligned and split requests keep
 * common's serialized fallback. A queued write still uses WRITE(10) FUA. */
static int async_submit(buf_t bp, unsigned minor, uint32_t lba, uint32_t count, bool write)
{
    if (!count || count > transfer_blocks(plq) || (uint64_t)lba + count > lun_blocks ||
        (write && (minor != 1 || lba < plq->pstart[1] ||
                   (uint64_t)lba + count > plq->pstart[1] + plq->pblks[1]))) return EINVAL;

    struct ufs_async_buffer io = {0};
    if (!async_buffer_init(&io, bp, count * PLQ_UFS_BLOCK)) return EOPNOTSUPP;
    lck_mtx_lock(&ufs_queue_lock);
    int error = EIO;
    for (;;) {
        if (os_atomic_load(&closing, acquire) || !plq->ready || (write && data_failed)) break;
        unsigned index = async_free_slot();
        if (index == ufs_async_depth || os_atomic_load(&plq->busy, acquire)) {
            async_wait((event_t)&ufs_async_inflight);
            continue;
        }
        if (!async_owns_list()) break;
        struct ufs_async_slot *slot = &async_slot[index];
        unsigned tag = async_tag(index);
        uint32_t bit = 1u << tag;
        if (write && (error = async_buffer_copy(&io, slot->dma, count * PLQ_UFS_BLOCK, true))) break;
        error = plq_prepare_slot(plq, tag, async_ucd(index), slot->dma, slot->phys,
            write ? 0x2a : 0x28, 0, lba, count, &slot->prds);
        if (error != 0) break;
        slot->buffer = bp;
        slot->io = io;
        slot->start = mach_absolute_time();
        slot->count = count;
        slot->write = write;
        if (ufs_async_inflight == 0) {
            plq_hc_wr(PLQ_HC_IS, HC_TRANSFER_COMPLETE);
            if (ufs_irq_enabled) plq_hc_wr(HC_IE, HC_TRANSFER_COMPLETE);
        }
        ufs_async_ring |= bit;
        ++ufs_async_submitted;
        if (++ufs_async_inflight > ufs_async_peak) ufs_async_peak = ufs_async_inflight;
        plq_hc_wr(PLQ_HC_UTRLCNR, bit);
        plq_hc_wr(PLQ_HC_UTRLDBR, bit);
        unsigned depth = __builtin_popcount(plq_hc_rd(PLQ_HC_UTRLDBR) & ufs_async_ring);
        if (depth > ufs_async_hw_peak) ufs_async_hw_peak = depth;
        if (depth > 1) ++ufs_async_overlap;
        thread_wakeup((event_t)&ufs_irq_count);
        break;
    }
    lck_mtx_unlock(&ufs_queue_lock);
    return error;
}

static bool __attribute__((unused)) async_complete(unsigned index, uint32_t doorbell, bool owned)
{
    struct ufs_async_slot *slot = &async_slot[index];
    if (!slot->buffer || slot->draining) return false;
    unsigned tag = async_tag(index);
    uint32_t bit = 1u << tag;
    uint64_t elapsed_ns;
    uint64_t ticks = mach_absolute_time() - slot->start;
    absolutetime_to_nanoseconds(ticks, &elapsed_ns);
    bool timed_out = (doorbell & bit) && elapsed_ns >= 2000000000ULL;
    if (plq->ready && owned && (doorbell & bit) && !timed_out) return false;

    int error = timed_out ? ETIMEDOUT : EIO;
    if (!plq->ready || !owned || timed_out) {
        /* Discard the whole queue on ownership loss or timeout. The bounce
         * allocations remain reserved and the handback still checks DBR. */
        plq->ready = false;
    } else {
        plq_hc_wr(PLQ_HC_UTRLCNR, bit);
        error = plq_slot_result(plq, tag, async_ucd(index), slot->dma,
            slot->write ? 0x2a : 0x28, 0, slot->count, slot->prds);
    }
    uint32_t bytes = slot->count * PLQ_UFS_BLOCK;
    if (!error && !slot->write) error = async_buffer_copy(&slot->io, slot->dma, bytes, false);
    if (error) {
        ++ufs_async_errors;
        if (slot->write) {
            data_failed = true;
            ++data_errors;
            report_data();
        } else {
            ++plq->io_e;
        }
        hakios_tl("ace6-ufs: async slot=%u error=%d dbr=%x\n", tag, error, doorbell);
    } else {
        timing.command_ticks += ticks;
        if (slot->write) {
            ++writes;
            written_bytes += bytes;
            ++timing.writes;
            timing.write_bytes += bytes;
            if (!(writes % 1024)) report_data();
        } else {
            ++plq->io_r;
            plq->io_b += slot->count;
            plq->io_bytes += bytes;
            ++timing.reads;
            timing.read_bytes += bytes;
            if ((plq->io_r & 1023u) == 1u) ace6_report_io();
        }
    }
    buf_t bp = slot->buffer;
    slot->draining = true;
    lck_mtx_unlock(&ufs_queue_lock);
    if (error) buf_seterror(bp, error);
    buf_setresid(bp, error ? buf_count(bp) : 0);
    buf_biodone(bp);
    lck_mtx_lock(&ufs_queue_lock);
    /* Keep the slot owned across the callback, like K90. Flush and
     * controller handback use inflight as their completion barrier. */
    slot->buffer = NULL;
    slot->draining = false;
    if (!(plq_hc_rd(PLQ_HC_UTRLDBR) & bit)) ufs_async_ring &= ~bit;
    --ufs_async_inflight;
    ++ufs_async_completed;
    if (!ufs_async_inflight && async_owns_list() && ufs_irq_enabled) plq_hc_wr(HC_IE, 0);
    thread_wakeup((event_t)&ufs_async_inflight);
    return true;
}

static void ufs_async_report(void)
{
    hakios_tl("ace6-ufs: async submitted=%u completed=%u peak=%u hw_peak=%u overlap=%u failures=%u\n",
        ufs_async_submitted, ufs_async_completed, ufs_async_peak, ufs_async_hw_peak,
        ufs_async_overlap, ufs_async_errors);
}

#ifndef ACE6_UFS_HOST
static void async_worker(__unused void *context, __unused wait_result_t wait_result)
{
    lck_mtx_lock(&ufs_queue_lock);
    for (;;) {
        if (!ufs_async_inflight) {
            if (os_atomic_load(&closing, acquire)) break;
            assert_wait((event_t)&ufs_irq_count, THREAD_UNINT);
            lck_mtx_unlock(&ufs_queue_lock);
            thread_block(THREAD_CONTINUE_NULL);
            lck_mtx_lock(&ufs_queue_lock);
            continue;
        }
        bool completed = false;
        for (unsigned i = 0; i < ufs_async_depth; ++i) {
            if (async_complete(i, plq_hc_rd(PLQ_HC_UTRLDBR), async_owns_list())) completed = true;
        }
        if (!completed) async_wait((event_t)&ufs_irq_count);
    }
    lck_mtx_unlock(&ufs_queue_lock);
}
#endif

static void ufs_async_start(void)
{
    uint32_t wanted = 0;
    uint32_t combined = 0;
    if (PE_parse_boot_argn("ace6_full", &combined, sizeof(combined)) && combined) wanted = ASYNC_SLOTS;
    PE_parse_boot_argn("ace6_ufs_async", &wanted, sizeof(wanted));
    if (!ufs_queue_mutex || ufs_dma_batch != 2 || !wanted) return;
    unsigned depth = 0;
    uintptr_t mask = PLQ_UFS_PAGE_BYTES - 1;
    size_t size = (plq->data_pages + 1) * PLQ_UFS_PAGE_BYTES;
    while (depth < wanted && depth < ASYNC_SLOTS && async_tag(depth) < ufs_async_cap) {
        struct ufs_async_slot *slot = &async_slot[depth];
        slot->allocation = kalloc_data(size, Z_WAITOK | Z_ZERO);
        if (!slot->allocation) break;
        slot->dma = (uint8_t *)(((uintptr_t)slot->allocation + mask) & ~mask);
        for (unsigned i = 0; i < plq->data_pages; ++i) {
            slot->phys[i] = kvtophys((vm_offset_t)(slot->dma + i * PLQ_UFS_PAGE_BYTES));
            if (!slot->phys[i] || (slot->phys[i] & mask) || slot->phys[i] == (saved_base & ~mask)) goto release;
        }
        ++depth;
    }
    if (depth < 2) goto release;
    ufs_async_depth = depth;
#ifndef ACE6_UFS_HOST
    thread_t thread;
    if (kernel_thread_start(async_worker, NULL, &thread) != KERN_SUCCESS) {
        ufs_async_depth = 0;
        goto release;
    }
    thread_deallocate(thread);
#endif
    hakios_tl("ace6-ufs: async slots=%u\n", depth);
    return;

release:
    for (unsigned i = 0; i < ASYNC_SLOTS; ++i) {
        if (async_slot[i].allocation) kfree_data(async_slot[i].allocation, size);
    }
}
