/* The PLQ110 uses a single Clutch processor set. The governor publishes
 * a soft preference only after verifying the 6+2 MPIDR layout. */
extern uint32_t ace6_cluster_preference;
extern uint32_t ace6_cpu_placement_mode;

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
