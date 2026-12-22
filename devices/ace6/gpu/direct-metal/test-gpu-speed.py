#!/usr/bin/env python3
"""Exercise the PLQ110 GX governor with a simulated retirement clock and HFI."""
from pathlib import Path
import subprocess
import tempfile

kernel = Path(__file__).resolve().parents[4]
driver = kernel / 'xnu26/files/bsd/dev/adreno8'
governor = (driver / 'adreno8_speed.inc').read_text()
gpu = (driver / 'adreno8_gpu.c').read_text()
context = (driver / 'adreno8_context.c').read_text()
board = (kernel / 'xnu26/files/DirectPlatform.c').read_text()
worker = board[board.index('enum { DIRECT_IDLE'):board.index('void hakios_ace6_gpu_inputs_init(void)\n{')]
worker += board[board.index('void direct_gpu_stop(void)\n{'):board.index('void hakios_adreno_stop(void) {')]
probe = gpu[gpu.index('bool\nadreno8_gpu_idle_now'):gpu.index('bool\nadreno8_gpu_wait_idle')]
drain = context[context.index('bool\nadreno8_context_drained'):context.index('uint32_t\nadreno8_context_submit_slot')]
fixture = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#define MIN(a,b) ((a) < (b) ? (a) : (b))
#define MAX(a,b) ((a) > (b) ? (a) : (b))
static uint64_t now = 1000000000, touched, adreno8_retired_total;
static int32_t temperature = 600, battery = 30;
static bool drained = true, adreno8_hfi_tables_sent = true, ack = true, focal;
static uint32_t adreno8_speed_asked = 14, adreno8_gx_count = 15;
static uint32_t adreno8_gx_hz[15] = {
    0, 160000000, 222000000, 342000000, 389000000, 443000000, 525000000, 607000000,
    660000000, 734000000, 832000000, 900000000, 967000000, 1050000000, 1100000000,
};
static struct { uint32_t bus; } adreno8_speeds[14];
static uint32_t votes, level, waits, gx_profile = 1;
#define HFI_GX_BW_PERF_VOTE 30u
#define HFI_ACK_TIMEOUT_NS 1000000000ULL
static bool adreno8_direct_ring = true;
static struct { uint32_t request, target; uint64_t queued_at; } speed_vote;
static uint32_t deliver_status, transport_errors;
static bool deliver_ack;
static bool adreno8_speed_ack(uint32_t status);
static bool adreno8_hfi_failed(void) { transport_errors++; return false; }
static bool adreno8_hfi_enqueue(uint32_t id, const uint32_t *msg, uint32_t count, uint32_t *request) {
    assert(id == HFI_GX_BW_PERF_VOTE && count == 3 && msg[0] == 1 && !*request);
    level = msg[1];
    *request = ++votes;
    return true;
}
static bool adreno8_hfi_poll(void) {
    if (!deliver_ack) return true;
    deliver_ack = false;
    return adreno8_speed_ack(deliver_status) || adreno8_hfi_failed();
}
static void annibale_tl(const char *format, ...) {}
static uint64_t mach_absolute_time(void) { return now; }
static void absolutetime_to_nanoseconds(uint64_t t, uint64_t *out) { *out = t; }
static uint64_t annibale_cpufreq_touched(void) { return touched; }
static bool annibale_gpu_temperature(int32_t *out) { *out = temperature; return temperature != -1; }
static int annibale_battery_temperature(void) { return battery; }
bool annibale_perfctl_gpu_interactive_active(uint64_t t) { return false; }
bool annibale_gpu_focal_active(uint64_t t) { return focal; }
static bool context_tested = true, context_failed, adreno8_gpu8_preempt, busy;
enum { CONTEXT_COLD, CONTEXT_FAILED, CONTEXT_READY };
static struct adreno8_context_slot { int state; unsigned last; } context_slots[] = {{CONTEXT_READY, 1}};
static bool context_health(void) { return true; }
static unsigned context_slot_count(void) { return 1; }
static unsigned context_encode_fence(unsigned i, unsigned ts) { return ts; }
static bool adreno8_context_done(unsigned ts) { return drained; }
static bool adreno8_gpu_commands_ready(void) { return true; }
static bool gpu_cx_busy(void) { return busy; }
static void adreno8_sleep_us(unsigned us) { waits++; }
static bool adreno8_gpu_wait_idle(const char *what) { waits++; return !busy; }
static bool context_fail(const char *reason) { context_failed = true; return false; }
static bool adreno8_hfi_send(unsigned id, uint32_t *msg, unsigned count, const char *name) {
    assert(id == 30 && count == 3);
    level = msg[1];
    votes++;
    return ack;
}
'''
worker_fixture = r'''
#define __unused __attribute__((unused))
#define NSEC_PER_MSEC 1000000u
#define THREAD_CONTINUE_NULL 0
#define THREAD_UNINT 0
#define os_atomic_load(p,order) (*(p))
#define os_atomic_store(p,v,order) (*(p) = (v))
#define os_atomic_xchg(p,v,order) __atomic_exchange_n(p,v,__ATOMIC_ACQUIRE)
typedef bool *event_t;
typedef int wait_result_t;
static unsigned probes, watchdogs, samples;
static uint64_t deadline_at;
static bool armed, signaled;
void direct_gpu_touch(void);
void direct_gpu_stop(void);
static void PE_parse_boot_argn(const char *name, unsigned *out, size_t n) { *out = 1; }
static void clock_interval_to_deadline(unsigned ms, unsigned scale, uint64_t *end) {
    *end = now + ms * scale;
}
static bool annibale_gpu_accepting(void) { return true; }
static void assert_wait_deadline(event_t event, int flags, uint64_t end) {
    assert(!armed && end >= now);
    armed = true;
    deadline_at = end;
    if (samples) direct_gpu_stop();
}
static void thread_wakeup(event_t event) { if (armed) signaled = true; }
static void thread_block(int flags) {
    assert(armed && probes < 24);
    now = signaled ? now + NSEC_PER_MSEC : deadline_at;
    armed = signaled = false;
}
static void AnnibaleGPUIdleSpeed(void) {
    if (++probes == 1) direct_gpu_touch();  /* concurrent event during worker processing */
}
static void annibale_freeze_check(uint64_t t) { watchdogs++; }
static uint64_t annibale_touch_last(void) { return touched; }
static void hakios_memory_line(char *buf, size_t n) {}
static void loader_log_line(char *buf) {}
static unsigned annibale_frames_shown;
static void hakios_tl(const char *fmt, ...) {}
static void ace6_ufs_sample(void) { samples++; }
static void *current_thread(void) { return NULL; }
static void thread_terminate(void *t) {}
'''
checks = r'''
int main(void) {
    uint64_t initial = now;
    direct_gpu_touch();
    assert(!gpu_evaluation_pending);
    state = READY;
    direct_gpu_display_wake(now); /* before the worker arms its first wait */
    assert(gpu_evaluation_pending && speed_wake_requested == now && !touched);
    direct_gpu_display_wake(0);
    direct_gpu_tick(NULL, 0);
    assert(probes == 22 && watchdogs == 20 && samples == 1 && stop_tick);
    assert(now - initial == 1001 * NSEC_PER_MSEC);
    direct_gpu_touch();
    assert(!gpu_evaluation_pending);

    adreno8_speed_floor = 4;
    adreno8_speed_tick();
    assert(level == 4 && votes == 1);
    waits = 0;
    uint64_t sample = now;
    now += 1000000;
    /* The first touch after idle arrives before the next submit. */
    touched = now - 300000000;
    adreno8_speed_idle_tick();
    assert(votes == 1 && !speed_pending);
    touched = now;
    drained = false;
    adreno8_retired_total = 19200;
    adreno8_speed_idle_tick();
    assert(!waits && votes == 1 && speed_pending == 14);
    /* Panel power-off filters the old touch even inside this 100 ms sample. */
    touched = 0;
    drained = true;
    adreno8_speed_idle_tick();
    assert(!speed_pending && votes == 1);
    touched = now;
    busy = true;
    adreno8_speed_tick();
    assert(!waits && !context_failed && votes == 1);
    busy = false;
    temperature = SPEED_HOT_TENTHS;
    for (int i = 0; i < 20; i++) adreno8_speed_tick();
    assert(votes == 1 && adreno8_speed_limit == 14);
    temperature = 600;
    adreno8_speed_idle_tick();
    assert(level == 14 && votes == 2 && !waits);
    assert(adreno8_speed_ticked == sample && !adreno8_speed_busy_seen);
    adreno8_speed_tick();
    assert(votes == 2);
    now += SPEED_TICK_NS;
    battery = 42;
    adreno8_speed_tick();
    assert(level == 4 && adreno8_speed_busy_seen == 19200);
    now++;
    adreno8_speed_tick();
    assert(level == 4 && votes == 3);
    battery = 30;
    temperature = -1;
    adreno8_speed_tick();
    assert(level == 1 && adreno8_speed_limit == 1);
    temperature = 600;
    for (int i = 0; i < 10; i++) adreno8_speed_tick();
    assert(level == 1 && !adreno8_speed_cool_ticks);
    now += SPEED_TICK_NS;
    adreno8_speed_tick();
    assert(level == 1 && adreno8_speed_cool_ticks == 1);
    now += SPEED_TICK_NS;
    adreno8_speed_tick();
    assert(level == 2 && adreno8_speed_limit == 2);
    /* No touch. A regular load sample needs a higher level while EOP is
     * outstanding, then CX is still busy when the helper first retries. */
    touched = 0;
    adreno8_speed_limit = 14;
    adreno8_speed_now = 4;
    now += SPEED_TICK_NS;
    adreno8_retired_total += 1920000;
    drained = false;
    unsigned before = votes;
    waits = 0;
    adreno8_speed_tick();
    assert(votes == before && !waits && speed_pending > 4);
    /* Every idle probe missed the first window. Recompute using the
     * newly retired work, even if there is no fresh submission. */
    for (unsigned window = 0; window < 3; ++window) {
        now += SPEED_TICK_NS;
        adreno8_retired_total += 1920000;
        adreno8_speed_idle_tick();
        assert(adreno8_speed_ticked == now && adreno8_speed_busy_seen == adreno8_retired_total);
        assert(votes == before && !waits && speed_pending == 14);
    }
    sample = adreno8_speed_ticked;
    drained = true;
    busy = true;
    now += SPEED_TICK_NS / 4;
    adreno8_speed_idle_tick();
    assert(!context_failed && votes == before && !waits);
    busy = false;
    now += SPEED_TICK_NS / 4;
    adreno8_speed_idle_tick();
    assert(votes == before + 1 && !waits && !speed_pending && level == 14);
    assert(adreno8_speed_ticked == sample);

    /* Discard a stale peak when nothing retired in the next window. */
    adreno8_speed_now = 4;
    busy = true;
    now += SPEED_TICK_NS;
    adreno8_retired_total += 1920000;
    adreno8_speed_tick();
    assert(speed_pending > adreno8_speed_now);
    now += SPEED_TICK_NS;
    busy = false;
    adreno8_speed_idle_tick();
    assert(!speed_pending && adreno8_speed_now == 4 && votes == before + 1);
    touched = ++now;
    adreno8_speed_tick();
    assert(adreno8_speed_now == 14);
    touched = 0;

    /* An optional downvote cannot block a submission or survive a touch. */
    now += SPEED_TICK_NS;
    adreno8_speed_tick();
    now += SPEED_DOWN_NS;
    busy = true;
    adreno8_speed_tick();
    assert(!waits && speed_pending == 4);
    now += SPEED_TICK_NS;
    adreno8_speed_idle_tick();
    assert(!waits && speed_pending == 4);
    touched = ++now;
    adreno8_speed_tick();
    assert(!speed_pending && !waits && level == 14);
    adreno8_speed_now = 9;
    adreno8_speed_tick();
    assert(speed_pending == 14 && !waits);
    busy = false;
    adreno8_speed_tick();
    assert(adreno8_speed_now == 14 && !speed_pending);

    /* After the touch expires, frequent light foreground submissions
     * request only the step floor. They must let the down timer expire. */
    touched = 0;
    focal = true;
    now += SPEED_TICK_NS;
    adreno8_speed_tick();
    for (unsigned i = 0; i < 50; ++i) {
        now += SPEED_TICK_NS / 10;
        adreno8_speed_tick();
    }
    assert(level == 4 && adreno8_speed_now == 4);
    focal = false;
    touched = ++now;

    /* Thermal overrides stay mandatory. An unacknowledged HFI request
     * cannot advance the reported level, or be replayed automatically. */
    adreno8_speed_now = 9;
    busy = true;
    adreno8_speed_tick();
    assert(speed_pending == 14);
    busy = false;
    temperature = SPEED_CUT_TENTHS;
    now += SPEED_TICK_NS;
    adreno8_speed_idle_tick();
    assert(waits == 1 && level == 1 && !speed_pending);
    temperature = 600;
    adreno8_speed_limit = 14;
    ack = false;
    before = votes;
    adreno8_speed_tick();
    adreno8_speed_tick();
    assert(votes == before + 1 && adreno8_speed_now == 1 && !speed_pending);
    /* A wake can fill every queue before the first load sample. On HWSCHED,
     * publish the upvote without draining and accept the level only on ACK. */
    adreno8_direct_ring = false;
    adreno8_speed_asked = 14;
    adreno8_speed_now = 4;
    touched = 0;
    now += SPEED_TICK_NS;
    adreno8_retired_total += 1920000;
    drained = false;
    busy = true;
    unsigned async_before = votes;
    unsigned waits_before = waits;
    adreno8_speed_tick();
    assert(speed_vote.request != 0 && votes == async_before + 1);
    assert(level == 14 && waits == waits_before && adreno8_speed_now == 4);
    adreno8_speed_idle_tick();
    assert(votes == async_before + 1 && speed_vote.request != 0);
    now += 400000;
    deliver_ack = true;
    adreno8_speed_idle_tick();
    assert(!speed_vote.request && adreno8_speed_now == 14 && waits == waits_before);

    /* Rejection and timeout leave the last confirmed clock intact. */
    adreno8_speed_now = 4;
    touched = ++now;
    adreno8_speed_tick();
    assert(speed_vote.request != 0);
    deliver_ack = true;
    deliver_status = 1;
    adreno8_speed_idle_tick();
    assert(!speed_vote.request && adreno8_speed_now == 4 && adreno8_speed_asked == 1);
    assert(transport_errors == 1);
    adreno8_speed_asked = 14;
    adreno8_speed_tick();
    assert(speed_vote.request != 0);
    now += HFI_ACK_TIMEOUT_NS;
    adreno8_speed_idle_tick();
    assert(!speed_vote.request && adreno8_speed_now == 4 && adreno8_speed_asked == 1);
    assert(transport_errors == 2 && waits == waits_before);

    adreno8_speed_asked = adreno8_speed_limit = 14;
    temperature = 650;
    touched = 0;
    adreno8_speed_now = 4;
    adreno8_speed_ticked = ++now;
    async_before = votes;
    adreno8_speed_display_wake(now);
    adreno8_speed_idle_tick();
    now += SPEED_WAKE_SAMPLE_NS;
    adreno8_speed_idle_tick();
    assert(votes == async_before); /* idle wake needs no clock increase */
    now += SPEED_WAKE_SAMPLE_NS;
    adreno8_retired_total += 134400; /* 7 ms of work at the 389 MHz floor */
    adreno8_speed_idle_tick();
    assert(votes == async_before + 1 && level == 6 && adreno8_speed_now == 4);
    assert(adreno8_speed_ticked < now && waits == waits_before);
    deliver_ack = true;
    deliver_status = 0;
    adreno8_speed_idle_tick();
    assert(adreno8_speed_now == 6 && !speed_vote.request);
    adreno8_speed_display_wake(0);
    assert(!adreno8_speed_wake_active(now));

    /* A repeated wake takes a fresh baseline and does not reuse earlier work.
     * Both the battery cap and the hot early-sample guard still apply. */
    adreno8_speed_now = 4;
    adreno8_speed_display_wake(++now);
    adreno8_speed_idle_tick();
    assert(votes == async_before + 1);
    battery = SPEED_BATT_WARM_C;
    now += SPEED_WAKE_SAMPLE_NS;
    adreno8_retired_total += 134400;
    adreno8_speed_idle_tick();
    assert(votes == async_before + 1);
    battery = 30;
    temperature = SPEED_HOT_TENTHS;
    now += SPEED_WAKE_SAMPLE_NS;
    adreno8_retired_total += 134400;
    adreno8_speed_idle_tick();
    assert(votes == async_before + 1 && adreno8_speed_limit == 14);
    now += SPEED_WAKE_MAX_NS;
    assert(!adreno8_speed_wake_active(now));
    puts("GX load-based display wake, busy HWSCHED upvote, ACK, timeout, idle and thermal limits passed");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'speed'
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Werror', '-x', 'c', '-', '-o', exe],
                   input=fixture + probe + drain + governor + worker_fixture + worker + checks,
                   text=True, check=True)
    subprocess.run([exe], check=True, cwd=tmp)
