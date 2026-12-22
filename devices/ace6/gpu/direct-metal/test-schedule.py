#!/usr/bin/env python3
"""Check the current-thread profile snapshot and interrupt restoration."""
from pathlib import Path
import subprocess
import tempfile

kernel = Path(__file__).resolve().parents[4] / 'xnu26/files/osfmk/kern'
source = (kernel / 'DirectSchedule.inc').read_text()
producer = (kernel / 'DirectProducer.inc').read_text()
wrappers = (kernel / 'DirectMachTimer.c', kernel.parents[1] / 'bsd/kern/DirectEventTimer.c',
            kernel / 'DirectThreadCall.c')
callbacks = '\n'.join(path.read_text().split('#include', 1)[1].split('\n', 1)[1] for path in wrappers)
begin = source.index('extern void hakios_tl')
code = source[begin:source.index('#endif', begin)]
head = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#define __printflike(a,b)
#define NSEC_PER_USEC 1000
#define FALSE false
typedef bool boolean_t;
typedef int wait_result_t;
#define THREAD_AWAKENED 0
#define THREAD_TIMED_OUT 1
#define MACH_MSG_SUCCESS 0
#define kThreadWaitPortReceive 2
#define os_atomic_load(p, order) __atomic_load_n(p, __ATOMIC_ACQUIRE)
#define os_atomic_store(p, v, order) __atomic_store_n(p, v, __ATOMIC_RELEASE)
#define os_atomic_cmpxchg(p, a, b, order) __sync_bool_compare_and_swap(p, a, b)
struct message { int msgh_id; };
static struct message *ikm_header(struct message *msg) { return msg; }
typedef struct thread {
    uint64_t tid, last_run_time;
    void *task, *thc_state;
    unsigned block_hint, ith_state;
    struct message *ith_kmsg;
    struct { uint64_t all_bits, tstamp; } runnable_timer;
    uint64_t last_made_runnable_time;
    int sched_pri, base_pri;
} *thread_t;
static struct thread thread = {.tid=23}, submitter = {.tid=42}, other = {.tid=77};
static thread_t running = &thread;
static void *kernel_task = &other;
#define get_threadtask(t) ((t)->task)
static uint64_t now = 1000;
static struct { uint64_t last_dispatch; unsigned cpu_id; } processor;
struct recount_times_mach { uint64_t rtm_user, rtm_system; };
static bool interrupts = true, expected_interrupts;
static char line[512];
static boolean_t ml_set_interrupts_enabled(boolean_t on) { bool old = interrupts; interrupts = on; return old; }
static thread_t current_thread(void) { assert(!interrupts); return running; }
typedef void (*thread_call_func_t)(void);
static void mk_timer_expire(void) {}
static void filt_timerexpire(void) {}
static void other_call(void) {}
struct thread_call_thread_state { void *thc_call; uint64_t thc_call_start; thread_call_func_t thc_func; };
#define THREAD_TAG_CALLOUT 1
#define thread_get_tag_internal(t) ((t) == &other ? THREAD_TAG_CALLOUT : 0)
#define current_processor() (&processor)
static struct recount_times_mach recount_current_thread_times(void) {
    assert(!interrupts); return (struct recount_times_mach){60, 40};
}
static uint64_t mach_absolute_time(void) { assert(!interrupts); return now; }
#define timer_grab(t) ((t)->all_bits)
static uint64_t thread_tid(thread_t t) { assert(!interrupts); return t->tid; }
static void absolutetime_to_nanoseconds(uint64_t ticks, uint64_t *out) {
    assert(interrupts == expected_interrupts); *out = ticks * 1000;
}
static char stall[192];
void hakios_tl(const char *format, ...) {
    assert(interrupts == expected_interrupts);
    va_list args; va_start(args, format); vsnprintf(line, sizeof(line), format, args); va_end(args);
    if (!strncmp(line, "tl: stall ", 10)) {
        assert(strlen(line) < sizeof(stall));
        strcpy(stall, line);
    }
}
'''
checks = r'''
int main(void) {
    thread.runnable_timer.all_bits = 100;
    thread.runnable_timer.tstamp = 200;
    thread.last_made_runnable_time = 700;
    thread.sched_pri = 47; thread.base_pri = 31;
    processor.last_dispatch = 800; processor.cpu_id = 6;
    for (unsigned initial = 0; initial < 2; ++initial) {
        interrupts = expected_interrupts = initial;
        direct_schedule_sample(51, false, 120);
        assert(interrupts == initial);
        assert(!strcmp(line, "tl: sched 51 tid 23 at 1000 user 60 system 40 runnable 900 made 700 dispatch 800 cpu 6 pri 47 base 31\n"));
    }
    thread.runnable_timer.tstamp = 0;
    direct_schedule_sample(52, false, 120);
    assert(strstr(line, "runnable 100 made"));
    thread.runnable_timer.tstamp = 1001;
    direct_schedule_sample(53, false, 120);
    assert(strstr(line, "runnable 100 made"));
    puts("scheduler snapshot, active runnable timer and interrupt restoration passed");
    running = &submitter;
    now = 1200;
    direct_schedule_sample(53, true, 120);
    assert(!stall[0]);
    interrupts = false;
    struct message msg = {-33};
    thread.block_hint = kThreadWaitPortReceive;
    thread.last_run_time = 1100;
    producer_block(&thread);
    thread.block_hint = 0; // waitq removal happens before the IPC handoff.
    thread.ith_kmsg = &msg;
    producer_unblock(&thread, 18000, THREAD_AWAKENED, false);
    msg.msgh_id = 98;
    running = &other;
    other.task = kernel_task;
    struct thread_call_thread_state worker = {NULL, 18475, other_call};
    other.thc_state = &worker;
    uint64_t started = 0;
    assert(direct_call_source(&started) == 'k' && !started);
    worker.thc_call = (void *)1;  // The original call may have been freed.
    assert(direct_call_source(&started) == 'c' && started == 18475);
    worker.thc_func = mk_timer_expire;
    assert(direct_call_source(&started) == 'm');
    worker.thc_func = filt_timerexpire;
    thread.last_run_time = 18100;
    producer_block(&thread);
    producer_unblock(&thread, 18500, THREAD_AWAKENED, false);
    producer_unblock(&other, 19900, THREAD_AWAKENED, false);
    assert(!producer_find(other.tid, false));
    submitter.last_run_time = 1300;
    submitter.block_hint = kThreadWaitPortReceive;
    producer_block(&submitter);
    submitter.block_hint = 0;
    submitter.ith_kmsg = (struct message *)1;
    producer_unblock(&submitter, 19000, THREAD_TIMED_OUT, true);
    interrupts = true;
    now = 20000;
    running = &thread;
    direct_schedule_sample(54, false, 120);
    assert(!strcmp(stall, "tl: stall b 54 tid 23 prev b 53 from 1000 at 20000 count 2 wait 1100 wake 18000 hint 2 result 0 by 42 msg 1/-33 src u/e/77/18500 tc -1\n"));
    running = &submitter;
    direct_schedule_sample(54, true, 120);
    assert(!strcmp(stall, "tl: stall s 54 tid 42 prev s 53 from 1200 at 20000 count 1 wait 1300 wake 19000 hint 2 result 1 by 0 msg 0/0 src i/i/0/19000 tc -1\n"));
    stall[0] = 0;
    interrupts = false;
    submitter.last_run_time = 21000;
    submitter.ith_state = 1;
    submitter.block_hint = kThreadWaitPortReceive;
    producer_block(&submitter);
    submitter.block_hint = 0;
    producer_unblock(&submitter, 26000, THREAD_AWAKENED, false);
    assert(producer_find(submitter.tid, false)->longest.hint == kThreadWaitPortReceive);
    assert(!producer_find(submitter.tid, false)->longest.received);
    interrupts = true;
    now = 27000;
    direct_schedule_sample(55, false, 120);
    now = 60000;
    direct_schedule_sample(55, true, 120);
    assert(!stall[0]);
    interrupts = false;
    running = &other;
    submitter.last_run_time = 61000;
    producer_block(&submitter);
    now = 79000;
    worker.thc_call_start = now - 25;
    producer_unblock(&submitter, now, THREAD_AWAKENED, false);
    running = &submitter;
    now = 80000;
    interrupts = true;
    direct_schedule_sample(56, true, 120);
    assert(strstr(stall, "hint 0 result 0"));
    assert(strstr(stall, "src e/e/77/79000 tc 25\n"));
    interrupts = false;
    producer_release(&submitter);
    assert(!producer_find(submitter.tid, false));
    assert(!producer_take(999, 1, false, now).since);
    for (unsigned i = 1; i <= 6; i++) assert(producer_find(i, true));
    assert(!producer_find(100, true) && producer_find(thread.tid, true));
    puts("two producer threads, longest sleep, IPC, interrupt timeout, interval reset and slot reuse passed");
}
'''
with tempfile.TemporaryDirectory(prefix='ace6-schedule-test-') as tmp:
    path = Path(tmp)
    fixture = path / 'schedule.c'
    fixture.write_text(head + callbacks + producer + code + checks)
    for cc in ('clang', 'gcc'):
        subprocess.run([cc, '-std=gnu11', '-Wall', '-Werror', '-fsanitize=address,undefined',
                        '-no-pie', str(fixture), '-o', str(path/'test')], check=True)
        subprocess.run([str(path/'test')], check=True)
