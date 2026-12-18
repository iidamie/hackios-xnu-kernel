/* K90 annibale_ufshc_intr.inc: W1C completion status and wake the waiter.
 * PLQ110 DT ufshc@1d84000 uses the same level-triggered SPI, 32 + 0x109.
 * Enable its source only after the fast poll misses on our serialized list. */
#include "gic_v3_spi_state.h"

enum { UFS_SPI = 32 + 0x109 };
extern kern_return_t gic_v3_spi_snapshot(uint32_t, struct gic_v3_spi_state *);
extern kern_return_t gic_v3_spi_install_masked(uint32_t, bool, void (*)(void *, uint32_t), void *, uint32_t *);
extern kern_return_t gic_v3_spi_set_enabled_checked(uint32_t, bool);
extern kern_return_t gic_v3_spi_remove_checked(uint32_t);
extern kern_return_t gic_v3_spi_restore(const struct gic_v3_spi_state *);

static struct gic_v3_spi_state ufs_spi_before;
static uint32_t ufs_irq_count, ufs_irq_waits, ufs_irq_timeouts;
static uint32_t ufs_irq_poll_us = 250;
static bool ufs_irq_quick_check;
static bool ufs_irq_enabled, ufs_irq_claimed, ufs_irq_restore_pending;

static void
ufs_completion_interrupt(__unused void *context, __unused uint32_t intid)
{
    if (!(plq_hc_rd(PLQ_HC_IS) & HC_TRANSFER_COMPLETE)) return;
    plq_hc_wr(PLQ_HC_IS, HC_TRANSFER_COMPLETE);
    os_atomic_inc(&ufs_irq_count, relaxed);
    thread_wakeup((event_t)&ufs_irq_count);
}

static bool
ufs_completion_restore(void)
{
    if (!ufs_irq_restore_pending) return true;
    ufs_irq_enabled = false;
    plq_hc_wr(HC_IE, 0);
    if (plq_hc_rd(HC_IE)) return false;
    if (ufs_irq_claimed) {
        if (gic_v3_spi_remove_checked(UFS_SPI) != KERN_SUCCESS) return false;
        ufs_irq_claimed = false;
    }
    if (gic_v3_spi_restore(&ufs_spi_before) != KERN_SUCCESS) return false;
    ufs_irq_restore_pending = false;
    return true;
}

static void
ufs_completion_init(void)
{
    uint32_t wanted = 0, claimed;
    if (!PE_parse_boot_argn("ace6_ufs_irq", &wanted, sizeof(wanted)) || !wanted) return;
    ufs_irq_poll_us = wanted >= 2 ? 1000 : 250;
    ufs_irq_quick_check = wanted == 3;
    if (plq_hc_rd(HC_IE) || gic_v3_spi_snapshot(UFS_SPI, &ufs_spi_before) != KERN_SUCCESS ||
        ufs_spi_before.owned || ufs_spi_before.active || ufs_spi_before.enabled || ufs_spi_before.pending) {
        hakios_tl("ace6-ufs: completion IRQ unavailable, timer fallback\n");
        return;
    }
    kern_return_t status = gic_v3_spi_install_masked(UFS_SPI, false, ufs_completion_interrupt, NULL, &claimed);
    ufs_irq_restore_pending = ufs_irq_claimed = claimed != 0;
    ufs_irq_enabled = status == KERN_SUCCESS &&
        gic_v3_spi_set_enabled_checked(UFS_SPI, true) == KERN_SUCCESS;
    if (!ufs_irq_enabled && !ufs_completion_restore())
        hakios_tl("ace6-ufs: completion IRQ restore pending\n");
    hakios_tl("ace6-ufs: completion IRQ %u enabled=%u\n", UFS_SPI, (unsigned)ufs_irq_enabled);
}

static bool
wait_for_transfer_irq(uint32_t bit, uint64_t start)
{
    ++ufs_irq_waits;
    plq_hc_wr(HC_IE, HC_TRANSFER_COMPLETE);
    uint32_t interval_us = ufs_irq_quick_check ? 250 : ufs_irq_poll_us;
    bool done;
    for (;;) {
        uint64_t elapsed;
        uint32_t seen = os_atomic_load(&ufs_irq_count, relaxed);
        done = !(plq_hc_rd(PLQ_HC_UTRLDBR) & bit);
        absolutetime_to_nanoseconds(mach_absolute_time() - start, &elapsed);
        if (done || elapsed >= 2000000000ULL) break;
        /* Give the interrupt a chance to finish an in-flight command.
         * The timer catches missed interrupts and respects the same deadline. */
        uint64_t remaining_us = (2000000000ULL - elapsed + 999) / 1000;
        uint32_t poll_us = remaining_us < interval_us ? (uint32_t)remaining_us : interval_us;
        assert_wait_timeout((event_t)&ufs_irq_count, THREAD_UNINT, poll_us, NSEC_PER_USEC);
        /* Like K90's HFI waiter, catch an interrupt between the first
         * doorbell read and registration of the wait. */
        if ((ufs_irq_quick_check && os_atomic_load(&ufs_irq_count, relaxed) != seen) ||
            !(plq_hc_rd(PLQ_HC_UTRLDBR) & bit)) {
            clear_wait(current_thread(), THREAD_AWAKENED);
        } else if (thread_block(THREAD_CONTINUE_NULL) == THREAD_TIMED_OUT) {
            ++ufs_irq_timeouts;
        }
        interval_us = ufs_irq_poll_us;
    }
    plq_hc_wr(HC_IE, 0);
    (void)plq_hc_rd(HC_IE);
    return done;
}

static void
ufs_completion_report(void)
{
    if (ufs_irq_waits)
        hakios_tl("ace6-ufs: completion IRQ events=%u waits=%u timer_wakes=%u\n",
            os_atomic_load(&ufs_irq_count, relaxed), ufs_irq_waits, ufs_irq_timeouts);
    if (ufs_irq_waits)
        hakios_tl("ace6-ufs: completion IRQ fallback_us=%u\n", ufs_irq_poll_us);
    if (ufs_irq_waits && ufs_irq_quick_check)
        hakios_tl("ace6-ufs: completion IRQ first_check_us=250\n");
}
