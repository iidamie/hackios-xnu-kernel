/* Included by annibale_cpufreq.c. PLQ110 CL5 stops the PLL and resumes
 * at the minimum level. Bit 0 permits entry after a downvote. The upper
 * bits identify the one CPU inside PSCI (logical CPU number plus one).
 * Idle has interrupts masked and never touches the SCMI channel. */
#define PLL_OPEN 1u

bool ace6_cpu_pll_suspend(unsigned cluster, unsigned cpu);
void ace6_cpu_pll_resumed(unsigned cluster);

bool
ace6_cpu_pll_suspend(unsigned cluster, unsigned cpu)
{
    return cpu < MAX_CORES && os_atomic_cmpxchg(&perf_domain[cluster].pll_state,
        PLL_OPEN, PLL_OPEN | ((cpu + 1u) << 1), acq_rel);
}

void
ace6_cpu_pll_resumed(unsigned cluster)
{
    /* Also runs on DENIED and errors, before any local C4 fallback. */
    os_atomic_and(&perf_domain[cluster].pll_state, PLL_OPEN, release);
}

static void
pll_release(unsigned d)
{
    perf_domain[d].pll_pending = false;
    os_atomic_or(&perf_domain[d].pll_state, PLL_OPEN, release);
}

static void
pll_wake_governor(void *event)
{
    thread_wakeup((event_t)event);
}

/* Close admission before SET. If already in CL5, kick only the owner.
 * The governor recomputes demand and thermal limits after resume. */
static bool
pll_claim(unsigned d)
{
    uint32_t previous = os_atomic_and_orig(&perf_domain[d].pll_state, ~PLL_OPEN, acq_rel);
    unsigned owner = previous >> 1;
    perf_domain[d].pll_pending = owner != 0;
    if (!owner) return true;
    kern_return_t kr = cpu_immediate_xcall((int)owner - 1, pll_wake_governor, &touch_at);
    if (kr != KERN_SUCCESS) {
        tell("cpufreq: domain %u resume IPI returned %d\n", d, kr);
    }
    return false;
}

/* Sampling never wakes a sleeping cluster. Only the governor can reopen
 * admission, and a pending upvote keeps it closed across the sample. */
static bool
pll_sample(unsigned d, uint32_t *level, bool *asleep)
{
    uint32_t *state = &perf_domain[d].pll_state;
    uint32_t previous = os_atomic_and_orig(state, ~PLL_OPEN, acq_rel);
    *asleep = (previous >> 1) != 0;
    bool valid = !*asleep && perf_read_level(d, level);
    if (previous & PLL_OPEN) pll_release(d);
    return valid;
}
