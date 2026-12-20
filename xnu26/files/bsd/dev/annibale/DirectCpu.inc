/* Included by annibale_cpufreq.c. One SCMI owner, including on orderly exit. */
extern kern_return_t thread_terminate(thread_t);
void direct_cpu_init(void);
void direct_cpu_stop(void);
bool direct_cpu_quiet(void);

static bool cpu_stop_requested, cpu_worker_active, cpu_restore_failed;
static uint32_t cpu_profile, cpu_restore_retry;
uint32_t ace6_cluster_preference;
uint32_t ace6_cpu_placement_mode;

static uint32_t
direct_cpu_preference(uint32_t boosts)
{
    if (batt_thermal_state) return 0;
    const __typeof__(perf_domain[0]) *small = &perf_domain[0], *large = &perf_domain[1];
    bool small_ready = small->known && !small->refused && !small->hot;
    bool large_ready = large->known && !large->refused && !large->hot;
    if (ace6_cpu_placement_mode == 3) {
        /* Each cluster follows its own K90 thermal budget. */
        uint32_t mask = small_ready && small->limit >= small->boost ? 0x3fu : 0;
        if (boosts && large_ready && large->limit >= large->boost) mask |= 0xc0u;
        return mask;
    }
    if (!small_ready || !large_ready || small->limit != small->ceiling || large->limit != large->ceiling) return 0;
    return ace6_cpu_placement_mode == 2 && !boosts ? 0x3fu : 0xc0u;
}

void
direct_cpu_init(void)
{
    const ml_topology_info_t *topology = ml_get_topology_info();
    static const uint32_t mpidr[] = {0, 0x100, 0x200, 0x300, 0x400, 0x500, 0x10000, 0x10100};
    /* The GPU still needs TSENS when CPU control is off or unavailable. */
    tsens_base[TSENS_GPU] = ml_io_map(tsens_groups[TSENS_GPU].phys, 0x200);
    if (topology->num_cpus != MAX_CORES) {
        tell("cpufreq: expected the PLQ110 eight-core topology\n");
        return;
    }
    for (unsigned cpu = 0; cpu < MAX_CORES; ++cpu) {
        if (topology->cpus[cpu].phys_id != mpidr[cpu]) {
            tell("cpufreq: unexpected PLQ110 MPIDR for CPU %u\n", cpu);
            return;
        }
    }
    PE_parse_boot_argn("ace6_sched", &ace6_cpu_placement_mode, sizeof(ace6_cpu_placement_mode));
    if (ace6_cpu_placement_mode > 3) ace6_cpu_placement_mode = 0;
    if (ace6_cpu_placement_mode == 2) tell("cpufreq: interactive cluster placement enabled\n");
    if (ace6_cpu_placement_mode == 3) tell("cpufreq: per-cluster placement enabled\n");
    PE_parse_boot_argn("touch_lat", &cpu_profile, sizeof(cpu_profile));
    PE_parse_boot_argn("ace6_cpu_restore_retry", &cpu_restore_retry, sizeof(cpu_restore_retry));
    annibale_cpufreq_init();
    if (!governing) {
        for (unsigned d = 0; d < PERF_DOMAINS; d++) {
            pll_release(d);
        }
    }
}

/* Take firmware readbacks on the governor thread. The timeline's cf events
 * report accepted requests, which can differ from the firmware level. */
static void
direct_cpu_sample(uint64_t now, const uint32_t *busy, uint32_t boosts,
    const uint64_t *running, uint64_t elapsed)
{
    uint64_t ns;
    absolutetime_to_nanoseconds(now, &ns);
    annibale_tl("tl: wi at %llu wakes %u ceiling %u escalated %u\n", ns / 1000,
        os_atomic_load(&wi_wakes, relaxed), os_atomic_load(&wi_ceiling_wakes, relaxed),
        os_atomic_load(&wi_escalations, relaxed));
    int32_t core[MAX_CORES];
    for (unsigned cpu = 0; cpu < MAX_CORES; ++cpu) {
        core[cpu] = running[cpu] == UINT64_MAX ? -1 : (int32_t)(running[cpu] * 1000 / elapsed);
    }
    annibale_tl("direct: cores at %llu permille %d %d %d %d %d %d %d %d preferred %u\n",
        ns / 1000, core[0], core[1], core[2], core[3], core[4], core[5], core[6], core[7],
        os_atomic_load(&ace6_cluster_preference, relaxed));
    for (uint32_t d = 0; d < PERF_DOMAINS; ++d) {
        const __typeof__(perf_domain[0]) *pd = &perf_domain[d];
        if (!pd->known || !pd->ours) continue;
        uint32_t level, khz = 0;
        bool asleep;
        if (pll_sample(d, &level, &asleep)) khz = pd->khz[level];
        uint32_t limit = pd->limit;
        limit = MIN(limit, battery_level_limit(d));
        annibale_tl("direct: cpu %u at %llu busy %u request %u read %u limit %u ceiling %u temp %d boosts %u battery %d refused %u cl5 %u\n",
            d, ns / 1000, busy[d], pd->khz[pd->now], khz, pd->khz[limit], pd->khz[pd->ceiling], pd->prev,
            boosts, annibale_battery_temperature(), (unsigned)pd->refused, (unsigned)asleep);
    }
}

static void
direct_cpu_finish(void)
{
    os_atomic_store(&ace6_cluster_preference, 0, relaxed);
    for (uint32_t d = 0; governing && d < PERF_DOMAINS; ++d) {
        const __typeof__(perf_domain[0]) *pd = &perf_domain[d];
        if (!pd->ours || !pd->known) continue;
        uint32_t before, words = 0;
        if (!perf_read_level(d, &before)) {
            cpu_restore_failed = true;
            tell("cpufreq: restore domain %u unreadable boot=%u thermal=%u battery=%u kHz\n",
                d, pd->khz[pd->boot], pd->khz[pd->limit], pd->khz[battery_level_limit(d)]);
            continue;
        }
        if (before == pd->boot) continue;
        /* Never raise a hot cluster to its boot level just before reset. */
        uint32_t battery_limit = batt_thermal_cap(d);
        if (pd->boot > pd->limit || pd->boot > battery_limit) {
            cpu_restore_failed = true;
            tell("cpufreq: restore domain %u deferred boot=%u before=%u thermal=%u battery=%u kHz temp_tenths=%d battery_state=%u\n",
                d, pd->khz[pd->boot], pd->khz[before], pd->khz[pd->limit], pd->khz[battery_limit],
                pd->prev, (unsigned)batt_thermal_state);
            continue;
        }
        uint32_t in[] = {d, pd->key[pd->boot]};
        int32_t set_status = scmi_call(PERF_LEVEL_SET, in, 2, NULL, &words);
        uint32_t level;
        bool read_ok = set_status == 0 && perf_read_level(d, &level);
        uint32_t first_khz = read_ok ? pd->khz[level] : 0;
        /* A successful SET can precede the level change. Firmware can also
         * briefly refuse GET. Recheck once without reissuing a frequency vote. */
        if (set_status == 0 && (read_ok ? level != pd->boot : cpu_restore_retry != 0)) {
            delay_for_interval(1, NSEC_PER_MSEC);
            read_ok = perf_read_level(d, &level);
        }
        bool verified = read_ok && level == pd->boot;
        if (!verified) cpu_restore_failed = true;
        tell("cpufreq: restore domain %u boot=%u before=%u thermal=%u battery=%u kHz set_status=%d first=%u final=%u kHz verified=%u\n",
            d, pd->khz[pd->boot], pd->khz[before], pd->khz[pd->limit], pd->khz[battery_limit],
            set_status, first_khz, read_ok ? pd->khz[level] : 0, (unsigned)verified);
    }
    governing = false;
    tell("cpufreq: stopped, restore verified=%u\n", (unsigned)!cpu_restore_failed);
    os_atomic_store(&cpu_worker_active, false, release);
    thread_wakeup((event_t)&cpu_worker_active);
    thread_terminate(current_thread());
}

void
direct_cpu_stop(void)
{
    os_atomic_store(&cpu_stop_requested, true, release);
    thread_wakeup((event_t)&touch_at);
    /* The loader timer is still in thread context. Never wait from panic. */
    for (unsigned n = 0; n < 8 && os_atomic_load(&cpu_worker_active, acquire); ++n) {
        assert_wait_timeout((event_t)&cpu_worker_active, THREAD_UNINT, TICK_MS, NSEC_PER_MSEC);
        thread_block(THREAD_CONTINUE_NULL);
    }
}

bool
direct_cpu_quiet(void)
{
    return !os_atomic_load(&cpu_worker_active, acquire) && !cpu_restore_failed;
}
