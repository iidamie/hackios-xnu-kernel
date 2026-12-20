/* The PLQ110 uses a single Clutch processor set. The governor publishes
 * a soft preference only after verifying the 6+2 MPIDR layout. */
extern uint32_t ace6_cluster_preference;
extern uint32_t ace6_cpu_placement_mode;

#if defined(ACE6_FULL_PERFORMANCE)
extern void hakios_tl(const char *format, ...) __printflike(1, 2);

static uint64_t
direct_schedule_us(uint64_t ticks)
{
    uint64_t ns;
    absolutetime_to_nanoseconds(ticks, &ns);
    return ns / NSEC_PER_USEC;
}

/* Keep the existing Begin accounting stream. Both endpoints also report
 * the longest actual sleep in a slow interval on that same thread. */
void direct_schedule_sample(uint32_t swap, bool submit, uint32_t hz);
void
direct_schedule_sample(uint32_t swap, bool submit, uint32_t hz)
{
    boolean_t interrupts = ml_set_interrupts_enabled(FALSE);
    thread_t self = current_thread();
    struct recount_times_mach times = {};
    if (!submit) times = recount_current_thread_times();
    uint64_t tid = thread_tid(self);
    uint64_t now = mach_absolute_time();
    struct producer_slot previous = producer_take(tid, swap, submit, now);
    uint64_t runnable = 0, made = 0, dispatch = 0;
    unsigned cpu = 0;
    int priority = 0, base = 0;
    if (!submit) {
        runnable = timer_grab(&self->runnable_timer);
        uint64_t started = self->runnable_timer.tstamp;
        if (started && now >= started) runnable += now - started;
        made = self->last_made_runnable_time;
        dispatch = current_processor()->last_dispatch;
        cpu = current_processor()->cpu_id;
        priority = self->sched_pri;
        base = self->base_pri;
    }
    ml_set_interrupts_enabled(interrupts);

    const struct producer_wait *wait = &previous.longest;
    if (wait->count && now > previous.since && direct_schedule_us(now - previous.since) >= 1500000u / hz) {
        /* Pending timestamps may use the continuous clock. Compare only
         * callback entry and wake, rejecting stale approximate wake times. */
        bool timed = wait->call_started && wait->call_started <= wait->wake;
        hakios_tl("tl: stall %s %u tid %llu prev %s %u from %llu at %llu count %u wait %llu wake %llu hint %u result %d by %llu msg %u/%d src %c/%c/%llu/%llu tc %lld\n",
            submit ? "s" : "b", swap, tid, previous.submit ? "s" : "b", previous.swap,
            direct_schedule_us(previous.since), direct_schedule_us(now), wait->count,
            direct_schedule_us(wait->start), direct_schedule_us(wait->wake), wait->hint, wait->result,
            wait->waker, (unsigned)wait->received, wait->message, wait->source, wait->last_source,
            wait->last_waker, direct_schedule_us(wait->last_wake),
            timed ? (long long)direct_schedule_us(wait->wake - wait->call_started) : -1LL);
    }
    if (submit) return;
    hakios_tl("tl: sched %u tid %llu at %llu user %llu system %llu runnable %llu made %llu dispatch %llu cpu %u pri %d base %d\n",
        swap, tid, direct_schedule_us(now), direct_schedule_us(times.rtm_user),
        direct_schedule_us(times.rtm_system), direct_schedule_us(runnable),
        direct_schedule_us(made), direct_schedule_us(dispatch), cpu, priority, base);
}
#endif

extern bool ml_cpu_idle_time(int cpu_id, uint64_t *idle);
bool direct_cpu_idle(unsigned cpu, uint64_t *idle);

/* A registered processor can still be waiting for CPU_ON. Its recount
 * idle counter stays at zero, which would otherwise mean 100% busy. */
bool
direct_cpu_idle(unsigned cpu, uint64_t *idle)
{
    if (cpu >= MAX_CPUS) return false;
    processor_t processor = processor_array[cpu];
    return processor != PROCESSOR_NULL && os_atomic_load(&processor->state, relaxed) >= PROCESSOR_IDLE &&
        ml_cpu_idle_time((int)cpu, idle);
}

static inline uint64_t
ace6_preferred_idle(processor_set_t pset, thread_t thread, uint64_t idle)
{
    if (pset->perfcontrol_cpu_preferred_bitmask || thread->bound_processor != PROCESSOR_NULL ||
        thread->sched_pri >= BASEPRI_RTQUEUES || thread->sched_mode != TH_MODE_TIMESHARE) {
        return idle & pset->perfcontrol_cpu_preferred_bitmask;
    }
    uint32_t policy = os_atomic_load(&ace6_cluster_preference, relaxed);
    if (!policy) return 0;
    uint64_t available = idle & ~pset->perfcontrol_cpu_migration_bitmask;
    if (thread->base_pri > BASEPRI_DEFAULT && thread->base_pri <= BASEPRI_FOREGROUND) {
        return available & policy & 0xc0u;
    }
    if (thread->base_pri <= BASEPRI_UTILITY) {
        return available & 0x3fu & (ace6_cpu_placement_mode == 3 ? policy : 0x3fu);
    }
    return 0;
}
