/* Included by sched_prim.c only in the full performance build. SwapBegin
 * and SwapEnd can come from different threads. Register only callers of
 * those methods under touch_lat. A slot belongs to one live thread ID.
 * Its owner samples while running. Dispatch and unblock update the slot
 * under the owner's thread lock, and final dispatch releases it.
 * No object references, message bodies or wait addresses are retained. */
extern char direct_call_source(uint64_t *started);

struct producer_wait {
    uint64_t start, wake, waker;
    uint64_t last_wake, last_waker;
    uint64_t call_started;
    uint32_t hint, count;
    int result, message;
    char source, last_source;
    bool received;
};

struct producer_slot {
    uint64_t tid, since;
    uint32_t swap, blocked_hint;
    bool submit;
    struct producer_wait longest;
};

static struct producer_slot producer_slots[8];
static bool producer_tracking;

static struct producer_slot *
producer_find(uint64_t tid, bool claim)
{
    for (unsigned i = 0; i < 8; i++) {
        struct producer_slot *slot = &producer_slots[i];
        if (os_atomic_load(&slot->tid, acquire) == tid) return slot;
    }
    if (claim) {
        for (unsigned i = 0; i < 8; i++) {
            struct producer_slot *slot = &producer_slots[i];
            if (os_atomic_cmpxchg(&slot->tid, 0, tid, acq_rel)) return slot;
        }
    }
    return NULL;
}

static void
producer_block(thread_t thread)
{
    struct producer_slot *slot = producer_find(thread_tid(thread), false);
    if (slot) slot->blocked_hint = thread->block_hint;
}

static void
producer_release(thread_t thread)
{
    struct producer_slot *slot = producer_find(thread_tid(thread), false);
    if (slot) {
        slot->since = 0;
        slot->blocked_hint = 0;
        slot->longest = (struct producer_wait){};
        os_atomic_store(&slot->tid, 0, release);
    }
}

/* Called only when TH_RUN was clear. last_run_time is the switch-out
 * timestamp. A preemption or a wake racing the switch is not a sleep. */
static void
producer_unblock(thread_t thread, uint64_t now, wait_result_t result, boolean_t interrupt)
{
    struct producer_slot *slot = producer_find(thread_tid(thread), false);
    uint64_t start = thread->last_run_time;
    if (!slot || start < slot->since || start >= now) return;
    struct producer_wait *wait = &slot->longest;
    wait->count++;
    /* The longest sleep and the final handoff often have different wakers.
     * Only kernel threads use the thc_state arm of the exception union. */
    wait->last_wake = now;
    uint64_t started = 0;
    if (interrupt) {
        wait->last_waker = 0;
        wait->last_source = 'i';
    } else {
        thread_t self = current_thread();
        wait->last_waker = thread_tid(self);
        wait->last_source = get_threadtask(self) != kernel_task ? 'u' : direct_call_source(&started);
    }
    if (now - start < wait->wake - wait->start) return;
    wait->start = start;
    wait->wake = now;
    wait->waker = wait->last_waker;
    wait->source = wait->last_source;
    wait->call_started = started;
    /* waitq removal clears the live hint before thread_unblock. */
    wait->hint = slot->blocked_hint;
    wait->result = result;
    /* Mach's direct delivery installs the message before the identified
     * thread is unblocked. Other wakeups have no successful receive. */
    wait->received = wait->hint == kThreadWaitPortReceive && result == THREAD_AWAKENED &&
        thread->ith_state == MACH_MSG_SUCCESS && thread->ith_kmsg != NULL;
    wait->message = wait->received ? ikm_header(thread->ith_kmsg)->msgh_id : 0;
}

static struct producer_slot
producer_take(uint64_t tid, uint32_t swap, bool submit, uint64_t now)
{
    if (!os_atomic_load(&producer_tracking, relaxed)) os_atomic_store(&producer_tracking, true, release);
    struct producer_slot *slot = producer_find(tid, true);
    if (!slot) return (struct producer_slot){};
    struct producer_slot previous = *slot;
    slot->swap = swap;
    slot->submit = submit;
    slot->since = now;
    slot->blocked_hint = 0;
    slot->longest = (struct producer_wait){};
    return previous;
}
