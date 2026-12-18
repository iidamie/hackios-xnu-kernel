/* PLQ110 LiveLogUsb.c uses a dedicated polling CPU. Here the boot CPU can
 * briefly service reads after SMP shutdown, only between complete polls.
 * The worker and orderly cleanup both have to reclaim the same idle slot. */
enum { USB_WORKER, USB_IDLE, USB_EXIT };
static unsigned direct_usb_owner;

static bool
direct_usb_resume(void)
{
    unsigned idle = USB_IDLE;
    return __atomic_compare_exchange_n(&direct_usb_owner, &idle, USB_WORKER,
        false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}

void direct_usb_exit(const char *text, uint32_t length);
void
direct_usb_exit(const char *text, uint32_t length)
{
    unsigned idle = USB_IDLE;
    if (length == 0 || length > sizeof(RuntimeLog) ||
        !__atomic_compare_exchange_n(&direct_usb_owner, &idle, USB_EXIT,
            false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        return;
    }
    if (!Configured || Phase == Download || RuntimeStopReplyPending) {
        return;
    }
    DirectExitText = text;
    DirectExitLength = length;
    uint64_t deadline;
    clock_interval_to_deadline(3, NSEC_PER_SEC, &deadline);
    while (mach_absolute_time() < deadline && Configured && xu_poll()) {
        __builtin_arm_yield();
    }
}
