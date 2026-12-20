#!/usr/bin/env python3
"""Run the staged governor and placement code against K90's simulated CPUCP and TSENS."""
import ast
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
SRC = HERE.parents[3] / "xnu26/files"


def fixture():
    script = (HERE / 'analysis-tools/test-annibale-cpufreq.py').read_text()
    parts = {node.targets[0].id: ast.literal_eval(node.value) for node in ast.parse(script).body
             if isinstance(node, ast.Assign) and isinstance(node.value, ast.Constant)}
    head = parts['head'].replace('cpus[2]', 'cpus[8]').replace('idle_ns[2]', 'idle_ns[8]')
    head = head.replace('i < 2; i++)\n        idle_ns', 'i < 8; i++)\n        idle_ns')
    # An already signalled wait resumes before even a short work interval expires.
    head = head.replace('static void thread_wakeup', 'static unsigned at_wait;\nstatic void thread_wakeup')
    head = head.replace('assert(interval * scale', 'at_wait = wakeups; assert(interval * scale')
    head = head.replace('now_ns += 50000000ULL;', '''uint64_t elapsed = wakeups == at_wait ? 50000000ULL : 180000ULL;
    now_ns += elapsed;''')
    head = head.replace('idle_ns[i] += 50000000ULL', 'idle_ns[i] += elapsed')
    head = head.replace('if (!strcmp(name, "cpufreq")', '''if (!strcmp(name, "ace6_sched")) {
        *(uint32_t *)value = placement_arg; return true;
    }
    if (!strcmp(name, "ace6_perf")) {
        *(uint32_t *)value = performance_arg; return true;
    }
    if (!strcmp(name, "touch_lat")) {
        *(uint32_t *)value = 1; return true;
    }
    if (!strcmp(name, "cpufreq")''')
    head = head.replace('*idle = idle_ns[cpu]; return true;', '*idle = idle_ns[cpu]; return cpu != offline;')
    head = head.replace('static void annibale_tl(const char *format, ...) { (void)format; }',
                        '#define annibale_tl printf_stub')
    head = head.replace('typedef void *thread_t', 'typedef struct thread *thread_t')
    # Simulate stale or busy replies after an acknowledged SET on domain 1.
    head = head.replace('static void firmware(void)', '''static unsigned stale_reads, pending_reads, old_key;
static unsigned busy_reads, pending_busy;
static void firmware(void)''')
    head = head.replace('level_key[in[0]] = in[1];', '''if (in[0] == 1) {
            old_key = level_key[1]; pending_reads = stale_reads;
            pending_busy = busy_reads;
        }
        level_key[in[0]] = in[1];''')
    head = head.replace('out[0] = level_key[d];', '''out[0] = level_key[d];
        if (d == 1 && pending_reads) { pending_reads--; out[0] = old_key; }''')
    head = head.replace('status = get_status[d];', '''status = get_status[d];
        if (d == 1 && pending_busy) { pending_busy--; status = -6; }''')
    return ('static int offline = -1;\nstatic unsigned placement_arg = 1, performance_arg;\n' + head,
            parts['tail'].split('int main(void)')[0])


SHIMS = r'''
#define __unused __attribute__((unused))
#define __printflike(a,b)
#define current_thread() NULL
#define os_atomic_and_orig(p,v,order) __atomic_fetch_and(p,v,__ATOMIC_ACQ_REL)
#define os_atomic_and(p,v,order) __atomic_and_fetch(p,v,__ATOMIC_RELEASE)
#define os_atomic_or(p,v,order) __atomic_or_fetch(p,v,__ATOMIC_RELEASE)
static unsigned kicks;
static unsigned gpu_wakes;
void direct_gpu_touch(void) { gpu_wakes++; }
static int cpu_immediate_xcall(int cpu, void (*fn)(void *), void *arg) {
    assert(cpu == 7);
    kicks++;
    fn(arg);
    return KERN_SUCCESS;
}
kern_return_t thread_terminate(thread_t t) { return 0; }
void annibale_cpufreq_init(void);
#define PROCESSOR_NULL NULL
#define MAX_CPUS 8
#define PROCESSOR_IDLE 4
typedef struct processor { unsigned state; } *processor_t;
static processor_t processor_array[8];
#define BASEPRI_RTQUEUES 97
#define BASEPRI_FOREGROUND 47
#define BASEPRI_DEFAULT 31
#define BASEPRI_UTILITY 20
#define TH_MODE_TIMESHARE 1
struct pset { uint64_t perfcontrol_cpu_migration_bitmask, perfcontrol_cpu_preferred_bitmask; };
struct thread { void *bound_processor; int sched_pri, sched_mode, base_pri; };
typedef struct pset *processor_set_t;
#include "DirectSchedule.inc"
'''

CHECKS = r'''
static void prepare(unsigned mode_arg) {
    reset(mode_arg);
    static struct processor cores[8];
    for (unsigned i = 0; i < 8; i++) {
        cores[i].state = PROCESSOR_IDLE;
        processor_array[i] = &cores[i];
    }
    topology = (ml_topology_info_t){8, {{0}, {256}, {512}, {768}, {1024}, {1280}, {65536}, {65792}}};
    cap_given = cap_mhz = ace6_cluster_preference = 0;
    cpu_stop_requested = cpu_worker_active = cpu_restore_failed = false;
    stale_reads = pending_reads = 0;
    busy_reads = pending_busy = cpu_restore_retry = 0;
    perfcontrol_registered = NULL;
    offline = -1;
    boost_pending = false;
    wi_boost_until = wi_overrun_until = wi_last_wake = ui_quantum_expiries = 0;
    memset(wi_frame_at, 0, sizeof(wi_frame_at));
    placement_arg = 1;
    performance_arg = 0;
}

static void check_idle_maps(void) {
    struct pset p = {0};
    struct thread t = {NULL, 37, TH_MODE_TIMESHARE, 37};
    for (unsigned mask = 0; mask < 256; mask++) {
        for (unsigned avoid = 0; avoid < 256; avoid++) {
            p.perfcontrol_cpu_migration_bitmask = avoid;
            t.base_pri = 37;
            assert(ace6_preferred_idle(&p, &t, mask) == (mask & ~avoid & 0xc0));
            t.base_pri = 20;
            assert(ace6_preferred_idle(&p, &t, mask) == (mask & ~avoid & 0x3f));
        }
    }
    p.perfcontrol_cpu_migration_bitmask = 0;
    t.base_pri = 31;
    assert(!ace6_preferred_idle(&p, &t, 255));
    t.base_pri = 47;
    t.bound_processor = &p;
    assert(!ace6_preferred_idle(&p, &t, 255));
    t.bound_processor = NULL;
    t.sched_pri = BASEPRI_RTQUEUES;
    assert(!ace6_preferred_idle(&p, &t, 255));
    t.sched_pri = 47;
    t.sched_mode = 0;
    assert(!ace6_preferred_idle(&p, &t, 255));
    t.sched_mode = TH_MODE_TIMESHARE;
    p.perfcontrol_cpu_preferred_bitmask = p.perfcontrol_cpu_migration_bitmask = 1;
    assert(ace6_preferred_idle(&p, &t, 255) == 1);
    assert(!ace6_preferred_idle(&p, &t, 254));
    p.perfcontrol_cpu_preferred_bitmask = p.perfcontrol_cpu_migration_bitmask = 0;
    ace6_cluster_preference = 0x3f;
    assert(!ace6_preferred_idle(&p, &t, 255));
    t.base_pri = BASEPRI_UTILITY;
    assert(ace6_preferred_idle(&p, &t, 255) == 0x3f);
    ace6_cluster_preference = 0xc0;
}

static unsigned thermal_sample(unsigned domain, unsigned ms, int temp) {
    return perf_want(domain, 1000, now_ns + ms * NSEC_PER_MSEC, temp != NO_READING, temp, 6);
}

static void check_wake_intervals(void) {
    prepare(1);
    direct_cpu_init();
    assert(thermal_sample(0, 0, 700) == 8);
    for (unsigned ms = 1; ms < 50; ms++) {
        assert(thermal_sample(0, ms, ms == 2 ? 660 : 710) == 8);
    }
    assert(thermal_sample(1, 49, 700) == 8);
    assert(thermal_sample(0, 50, 710) == 7);
    assert(thermal_sample(1, 50, 710) == 8);
    assert(thermal_sample(0, 51, 750) == 0);
    assert(thermal_sample(1, 51, NO_READING) == 0);
    for (unsigned ms = 52; ms < 252; ms++) {
        assert(thermal_sample(0, ms, 640) == 0);
    }
    assert(thermal_sample(0, 252, 640) == 1);
    assert(thermal_sample(0, 451, 650) == 1);
    assert(thermal_sample(0, 452, 640) == 1);
    assert(thermal_sample(0, 651, 640) == 1);
    assert(thermal_sample(0, 652, 640) == 2);
    assert(thermal_sample(0, 653, 700) == 1);
    batt_temp_c = 45;
    assert(thermal_sample(0, 654, 710) == 0 && perf_domain[0].limit == 1);
}

static void check_wake_before_wait(void) {
    prepare(1);
    direct_cpu_init();
    busy_now = 0;
    run(12);
    assert(!level_key[1]);
    /* Fake wakeups are counted, even when the thread has no wait yet.
     * The governor must signal once more after registering its wait. */
    gpu_wakes = 0;
    annibale_cpufreq_touch();
    unsigned before = wakeups;
    annibale_cpufreq_touch();
    assert(wakeups == before && gpu_wakes == 1);
    run(1);
    assert(wakeups == before + 1 && level_key[1] == 6);
    run(12);
    assert(wakeups == before + 1 && !level_key[1]);
    annibale_perfctl_work_interval(8, WORK_INTERVAL_TYPE_COREAUDIO, 1, 10, 11);
    before = wakeups;
    run(1);
    assert(wakeups == before + 1 && now_ns < wi_overrun_until);
    assert(level_key[0] == 9 && level_key[1] == 9);
    run(1);
    assert(wakeups == before + 1 && now_ns > wi_overrun_until);
}

static void check_frame_escalation(void) {
    prepare(1);
    direct_cpu_init();
    busy_now = 0;
    run(12);
    const unsigned render = WORK_INTERVAL_TYPE_CA_RENDER_SERVER;
    annibale_perfctl_work_interval(6, render, now_ns, 0, now_ns + 8333333);
    now_ns += 8333333;
    uint64_t start = now_ns;
    annibale_perfctl_work_interval(6, render, start, 0, start + 8333333);
    run(1);
    assert(level_key[1] == 6);
    /* A 120 Hz frame can consume 75% of its budget before the 8 ms
     * wake debounce expires. The 50 ms poll would miss a 32 ms boost. */
    now_ns = start + 6300000;
    unsigned before = wakeups;
    annibale_perfctl_work_interval(8, render, start, now_ns, start + 8333333);
    annibale_perfctl_work_interval(8, render, start, now_ns, start + 8333333);
    assert(wakeups == before + 1);
    run(1);
    assert(level_key[0] == 9 && level_key[1] == 9 && now_ns < wi_overrun_until);
    run(12);
    assert(!level_key[1]);
    /* A late update alone does not establish a new run. */
    before = wakeups;
    annibale_perfctl_work_interval(7, render, now_ns, 0, now_ns + 8333333);
    assert(wakeups == before && wi_boost_until < now_ns);
    /* A delayed callback from another CPU cannot rewind the run. */
    assert(!perfctl_wi_frame(0, 6, now_ns));
    assert(!perfctl_wi_frame(0, 2, start));
    assert(!perfctl_wi_frame(0, 2, now_ns + 1000000));
    assert(perfctl_wi_frame(0, 6, now_ns + 8333333));
}

int main(void) {
    check_frame_escalation();
    check_wake_intervals();
    check_wake_before_wait();
    prepare(1);
    processor_array[7]->state = 2; /* PROCESSOR_START, allocated but not running */
    direct_cpu_init();
    busy_now = 0;
    run(22);
    assert(strstr(last_of("direct: cores"), " -1 preferred"));
    assert(!level_key[1]);
    assert(ace6_cpu_pll_suspend(1, 7));
    assert(!ace6_cpu_pll_suspend(1, 6));
    unsigned held_reads = level_gets[1];
    run(22);
    assert(level_gets[1] == held_reads && strstr(last_of("direct: cpu 1"), "read 0 "));
    assert(strstr(last_of("direct: cpu 1"), "cl5 1"));
    ace6_cpu_pll_resumed(1);
    processor_array[7]->state = PROCESSOR_IDLE;
    run(42);
    assert(!strstr(last_of("direct: cores"), " -1 preferred"));

    prepare(1);
    direct_cpu_init();
    assert(threads == 1 && perfcontrol_registered && !direct_cpu_quiet());
    busy_now = 1000;
    run(20);
    assert(level_key[0] == 9 && level_key[1] == 9 && ace6_cluster_preference == 192);
    assert(!ace6_cpu_pll_suspend(0, 0) && !ace6_cpu_pll_suspend(1, 7));
    unsigned previous_sets = sets;
    run(2);
    assert(sets == previous_sets && level_key[1] == 9);
    assert(strstr(last_of("direct: cpu 1"), "read 3072000"));
    check_idle_maps();
    busy_now = 0;
    run(4);
    assert(level_key[1] == 9);
    run(6);
    assert(level_key[1] == 0);
    assert(ace6_cpu_pll_suspend(1, 7));
    previous_sets = sets;
    ace6_cpu_pll_resumed(1);
    run(2);
    assert(sets == previous_sets);
    assert(ace6_cpu_pll_suspend(1, 7));
    annibale_cpufreq_touch();
    run(1);
    assert(kicks == 1 && level_key[1] == 0);
    ace6_cpu_pll_resumed(1);
    assert(!ace6_cpu_pll_suspend(1, 7));
    run(1);
    assert(level_key[1] == 6);
    run(12);
    assert(level_key[1] == 0);
    /* K90 test-annibale-perf3: a second frame starts a run, then a 75% budget overrun. */
    annibale_perfctl_work_interval(6, WORK_INTERVAL_TYPE_CA_RENDER_SERVER, now_ns, 0, now_ns + 500000000);
    assert(!wi_boost_until);
    now_ns += 16000000;
    uint64_t second_frame = now_ns;
    annibale_perfctl_work_interval(6, WORK_INTERVAL_TYPE_CA_RENDER_SERVER, now_ns, 0, now_ns + 500000000);
    assert(wi_boost_until == second_frame + 25000000);
    now_ns += 10000000;
    annibale_perfctl_work_interval(8, WORK_INTERVAL_TYPE_CA_RENDER_SERVER, 100000000, 109000000, 112000000);
    assert(wi_overrun_until > now_ns);
    assert(perf_want(1, 100, now_ns, true, 500, 6) == 9);
    struct perfcontrol_thread_data ui = {PERFCONTROL_CLASS_USER_INITIATED};
    for (int i = 0; i < 2; ++i) perfcontrol_registered->state_update(QUANTUM_EXPIRY, 0, 0, 0, &ui, NULL);
    run(1);
    assert(level_key[1] == 9);
    offline = 2;
    run(20);
    assert(strstr(last_of("direct: cores"), " -1 "));
    cpu_stop_requested = true;
    run(1);
    assert(direct_cpu_quiet() && level_key[0] == 8 && level_key[1] == 0 && !ace6_cluster_preference);

    prepare(1);
    direct_cpu_init();
    busy_now = 1000;
    run(12);
    temp_now = 700;
    run(1);
    assert(level_key[1] == 8 && !ace6_cluster_preference);
    temp_now = 750;
    run(1);
    assert(!level_key[1] && level_key[0] == 9);
    temp_now = 650;
    run(10);
    assert(!level_key[1]);
    temp_now = 640;
    run(40);
    assert(level_key[1] == 9 && ace6_cluster_preference == 192);
    temp_now = -2000;
    run(6);
    assert(!level_key[1] && !ace6_cluster_preference);
    batt_temp_c = 42;
    run(1);
    assert(level_key[0] == 6);
    batt_temp_c = 45;
    run(1);
    assert(!level_key[0]);
    cpu_stop_requested = true;
    run(1);
    assert(!direct_cpu_quiet() && !level_key[0]);
    assert(strstr(last_of("cpufreq: restore domain 0"), "deferred"));

    prepare(1);
    placement_arg = 2;
    direct_cpu_init();
    run(1);
    assert(ace6_cluster_preference == 0x3f);
    annibale_cpufreq_touch();
    run(1);
    assert(ace6_cluster_preference == 0xc0);
    run(12);
    assert(ace6_cluster_preference == 0x3f);
    cpu_stop_requested = true;
    run(1);
    assert(direct_cpu_quiet() && !ace6_cluster_preference);

    prepare(1);
    placement_arg = 3;
    direct_cpu_init();
    assert(direct_cpu_preference(0) == 0x3f && direct_cpu_preference(1) == 0xff);
    perf_domain[0].hot = true;
    assert(direct_cpu_preference(1) == 0xc0);
    ace6_cluster_preference = direct_cpu_preference(1);
    struct pset cool = {0};
    struct thread utility = {NULL, 20, TH_MODE_TIMESHARE, 20};
    assert(!ace6_preferred_idle(&cool, &utility, 255));
    perf_domain[1].limit = 0;
    assert(!direct_cpu_preference(1));
    perf_domain[0].hot = false;
    assert(direct_cpu_preference(1) == 0x3f);
    batt_thermal_state = 1;
    assert(!direct_cpu_preference(1));

    prepare(1);
    direct_cpu_init();
    busy_now = 0;
    run(20);
    assert(ace6_cpu_pll_suspend(1, 7));
    cpu_stop_requested = true;
    held_reads = level_gets[1];
    run(1);
    assert(!direct_cpu_quiet() && level_gets[1] == held_reads);
    ace6_cpu_pll_resumed(1);
    run(1);
    assert(direct_cpu_quiet() && level_gets[1] > held_reads);

    for (unsigned stale = 1; stale <= 2; stale++) {
        prepare(1);
        direct_cpu_init();
        level_key[1] = 9;
        stale_reads = stale;
        unsigned reads = level_gets[1];
        direct_cpu_finish();
        assert(sets == 1 && level_gets[1] == reads + 3);
        assert(direct_cpu_quiet() == (stale == 1));
        assert(strstr(last_of("cpufreq: restore domain 1"), "before=3072000"));
    }
    for (unsigned busy = 1; busy <= 2; busy++) {
        prepare(1);
        direct_cpu_init();
        level_key[1] = 9;
        cpu_restore_retry = 1;
        busy_reads = busy;
        unsigned reads = level_gets[1];
        direct_cpu_finish();
        assert(sets == 1 && level_gets[1] == reads + 3);
        assert(direct_cpu_quiet() == (busy == 1));
        assert(strstr(last_of("cpufreq: restore domain 1"),
            busy == 1 ? "first=0 final=1017600" : "first=0 final=0"));
    }
    prepare(1);
    direct_cpu_init();
    level_key[1] = 9;
    deny_set = 1;
    unsigned reads = level_gets[1];
    direct_cpu_finish();
    assert(!direct_cpu_quiet() && level_gets[1] == reads + 1);
    assert(strstr(last_of("cpufreq: restore domain 1"), "set_status=-3"));

    prepare(1);
    cap_given = 1; cap_mhz = UINT32_MAX; descending = 1;
    direct_cpu_init();
    assert(perf_domain[0].ceiling == 9);

    prepare(1);
    performance_arg = 2; cap_given = 1; cap_mhz = 3500;
    direct_cpu_init();
    assert(perf_domain[0].ceiling == 10 && perf_domain[1].ceiling == 10);
    assert(perf_domain[1].khz[perf_domain[1].ceiling] == 3283200);
    prepare(1);
    sustained_khz = 2500000;
    direct_cpu_init();
    assert(perf_domain[0].ceiling == 6);
    prepare(1);
    batch = 0;
    direct_cpu_init();
    assert(!threads && !sets);
    prepare(1);
    get_words[1] = 0;
    direct_cpu_init();
    assert(!threads && !sets && !perfcontrol_registered);
    prepare(1);
    topology.cpus[6].phys_id = 256;
    direct_cpu_init();
    assert(!threads && !sets);
    prepare(2);
    direct_cpu_init();
    busy_now = 1000;
    run(20);
    assert(!sets && !ace6_cluster_preference && !perfcontrol_registered);
    prepare(1);
    direct_cpu_init();
    deny_set = 1;
    busy_now = 1000;
    run(20);
    assert(perf_domain[1].refused && !sets && !ace6_cluster_preference);
    puts("PLQ110 CPUCP, TSENS, boost, shutdown and 131072 idle-map checks passed");
}
'''


def main():
    head, tail = fixture()
    cpu = SRC/'bsd/dev/annibale/annibale_cpufreq.c'
    source = cpu.read_text()
    # Substitute the ARM instruction-chain calibration on the host.
    block = source[source.index('#define SCMI_SHMEM_PHYS'):]
    block = (block[:block.index('chain_mhz(void)')] + 'chain_mhz(void) { return 0; }\n'
             + block[block.index('static bool\nscmi_wait_free'):])
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp)/'cpu'
        subprocess.run(['cc', '-std=gnu11', '-Wall', '-Werror', '-Wno-unused-function', '-I', cpu.parent,
                        '-I', SRC/'osfmk/kern', '-x', 'c', '-', '-o', exe],
                       input=head + SHIMS + block + tail + CHECKS, text=True, check=True)
        subprocess.run([exe], check=True, cwd=tmp)


if __name__ == '__main__':
    main()
