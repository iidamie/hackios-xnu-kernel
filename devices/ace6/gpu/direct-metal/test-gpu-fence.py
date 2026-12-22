#!/usr/bin/env python3
"""Exercise A830 completion queries and presenter waits with a fake EOP page."""
from pathlib import Path
import subprocess
import tempfile

files = Path(__file__).resolve().parents[4] / 'xnu26/files'
driver = files / 'bsd/dev/adreno8'
context = (driver / 'adreno8_context.c').read_text()
hfi = (driver / 'adreno8_hfi.c').read_text()
wait = (files / 'iokit/Kernel/AnnibaleGPUWait.inc').read_text()


def section(start, end):
    begin = context.index(start)
    return context[begin:context.index(end, begin)]


def hfi_section(start, end):
    begin = hfi.index(start)
    return hfi[begin:hfi.index(end, begin)]


fixture = r'''
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <initializer_list>
#include "adreno8_context_private.h"
using vm_offset_t = uintptr_t;
''' + section('#define CONTEXT_BYTES', 'static struct adreno8_context_slot context_slots') + r'''
static adreno8_context_slot context_slots[2];
static bool adreno8_gpu8_preempt = true, context_failed, context_inflight_described;
static uint32_t eop[2], reads, polls, sleeps;
static bool transport = true, isolate, healthy = true;
static uint64_t now = 1;
static uint64_t mach_absolute_time() { return now; }
static void absolutetime_to_nanoseconds(uint64_t ticks, uint64_t *ns) { *ns = ticks; }
static uint32_t context_slot_count() { return adreno8_gpu8_preempt ? 2 : 1; }
static bool context_slot_health(uint32_t) { return healthy; }
static bool context_fail(const char *) { context_failed = true; return false; }
static bool context_slot_fail(uint32_t slot, const char *) {
    context_slots[slot].state = CONTEXT_FAILED;
    return false;
}
static bool adreno8_hfi_poll() {
    polls++;
    if (isolate) context_slots[1].state = CONTEXT_FAILED;
    return transport;
}
static bool context_queue_indices(adreno8_context_slot *, uint32_t, uint32_t *, uint32_t *) { return true; }
static void adreno8_settle() {}
enum { GMU_ALWAYS_ON_HI, GMU_ALWAYS_ON_LO = 4, GMU_GMU2HOST_INFO = 8,
       GMU_FW_INIT_RESULT, GMU_GMU2HOST_CLR, GMU_GMU2HOST_MASK, GMU_FW_FAILED = 1 };
static struct { vm_offset_t base; } adreno8_gmu;
static uint32_t gmu_info, gmu_init, gmu_mask;
static uint32_t adreno8_rd(vm_offset_t address) {
    if (address == GMU_GMU2HOST_INFO) return gmu_info;
    if (address == GMU_FW_INIT_RESULT) return gmu_init;
    reads++;
    for (unsigned i = 0; i < 2; ++i)
        if (address == context_slots[i].timestamp_view + CONTEXT_EOP) return eop[i];
    assert(false);
    return 0;
}
static void adreno8_wr(vm_offset_t address, uint32_t value) {
    if (address == GMU_GMU2HOST_CLR) gmu_info &= ~value;
    if (address == GMU_GMU2HOST_MASK) gmu_mask = value;
}
void adreno8_gpu_hang_dump() { assert(false); }
static void adreno8_sleep_us(unsigned us) {
    sleeps++;
    now += us * 1000;
    eop[0]++;
}
static bool PE_parse_boot_argn(const char *, void *, int) { return false; }
static void annibale_tl(const char *, ...) {}
#define __printflike(a, b)
#define __unused __attribute__((unused))
#define NSEC_PER_MSEC 1000000ULL
using kern_return_t = int;
using event_t = void *;
static unsigned irq_wakes, masked_irq;
void gic_v3_spi_mask(uint32_t irq) { masked_irq = irq; }
static void thread_wakeup(event_t) { irq_wakes++; }
static unsigned adreno8_step, adreno8_gpu8_secure_mode;
static bool adreno8_direct_ring;
static constexpr unsigned SECURE_MODE_TRANSLATION_B = 1;
static bool adreno8_gpu_faulted() { return false; }
#define printf annibale_tl
''' + hfi_section('#define HFI_IRQ_MESSAGE', 'static vm_offset_t') + hfi_section(
    'static bool\nadreno8_hfi_health', '/*\n * How long') + hfi_section(
    '#define ADRENO8_HFI_INTID', 'void\nadreno8_hfi_irq_attach') + hfi_section(
    'static uint64_t retired_ticks;', '/* What the notifications said') + '\n#undef printf\n' + section(
    'static inline uint32_t\ncontext_encode_fence', 'static bool\ncontext_fail') + section(
    'static uint32_t completion_reads', '/* The GMU may advance') + section(
    'void\nadreno8_context_reset_for_recovery', 'bool\nadreno8_context_rebind_for_recovery') + r'''
static uint32_t advance(adreno8_context_slot *s) {
    uint32_t timestamp;
''' + section('timestamp = s->last + 1;', 's->sequence =') + r'''
    return timestamp;
}
#define GPU_ASK_AGAIN_US 200
#define GPU_ASK_LONGEST_US 2000
#define GPU_STALL_MS 30000
static bool gGPUReported, gGPUStopping, locked = true;
static int gGPULock;
static struct { uint32_t waits; uint64_t waiting; } gGPUStat;
static void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *ticks) { *ticks = ns; }
static void IOLockUnlock(int) { assert(locked); locked = false; }
static void IOLockLock(int) { assert(!locked); now += 70; locked = true; }
static bool annibale_gpu_ready() { return !context_failed; }
static bool annibale_gpu_context_healthy(int slot) { return context_slot_health(slot); }
static bool annibale_gpu_done(uint32_t target) { assert(locked); return adreno8_context_done(target); }
static uint32_t annibale_gpu_irqs() { return 0; }
static void annibale_gpu_pause(uint32_t, uint32_t, uint32_t) {
    assert(!locked);
    now += 3000;
    eop[0]++;
}
static uint32_t annibale_gpu_retired_for(uint32_t) { return eop[0]; }
static bool annibale_gpu_progress(uint64_t *) { return false; }
static bool annibale_gpu_recover() { assert(false); return false; }
static void annibale_gpu_report(const char *) { assert(false); }
''' + wait + r'''
int main() {
    gmu_info = HFI_IRQ_MESSAGE | HFI_IRQ_DEBUG;
    assert(adreno8_hfi_health() && !gmu_info && !hfi_irqs && !irq_wakes);
    hfi_irq_on = true;
    gmu_info = HFI_IRQ_MESSAGE | HFI_IRQ_DEBUG;
    assert(adreno8_hfi_health() && gmu_info == HFI_IRQ_MESSAGE && !hfi_irqs);
    // Adjacent health/queue polls can run before the interrupt handler.
    assert(adreno8_hfi_health() && gmu_info == HFI_IRQ_MESSAGE);
    adreno8_hfi_interrupt(nullptr, ADRENO8_HFI_INTID);
    assert(!gmu_info && hfi_irqs == 1 && irq_wakes == 1);
    gmu_init = GMU_FW_FAILED;
    assert(!adreno8_hfi_health());
    gmu_init = 0;
    hfi_irq_in_window = HFI_IRQ_FLOOD;
    gmu_info = HFI_IRQ_MESSAGE;
    adreno8_hfi_interrupt(nullptr, ADRENO8_HFI_INTID);
    assert(!hfi_irq_on && gmu_mask == UINT32_MAX && masked_irq == ADRENO8_HFI_INTID);
    assert(!gmu_info && hfi_irqs == 2 && irq_wakes == 2);
    gmu_info = HFI_IRQ_MESSAGE;
    assert(adreno8_hfi_health() && !gmu_info && irq_wakes == 2);

    adreno8_retire_timing timing = {};
    retire_lines = 0;
    retire_trace = 1;
    uint32_t retire[15] = {0, 2, 7, 0, 19200, 0, 38400, 0, 76800};
    adreno8_retire_note(retire);
    assert(adreno8_context_retire_timing(context_encode_fence(1, 7), &timing));
    assert(timing.ring_wait_us == 1000 && timing.execution_us == 2000);
    assert(!adreno8_context_retire_timing(7, &timing));
    retire[2] += RETIRE_HISTORY;
    adreno8_retire_note(retire);
    assert(!adreno8_context_retire_timing(context_encode_fence(1, 7), &timing));
    assert(adreno8_context_retire_timing(context_encode_fence(1, retire[2]), &timing));
    retire[4] = 48000; // Reject invalid GMU timestamp ordering.
    adreno8_retire_note(retire);
    assert(!adreno8_context_retire_timing(context_encode_fence(1, retire[2]), &timing));
    for (unsigned i = 0; i < 2; i++) {
        auto &slot = context_slots[i];
        slot.state = CONTEXT_REGISTERED;
        slot.queue_view = slot.timestamp_view = (i + 1) * 4096;
        slot.last = 10;
    }
    assert(!adreno8_context_done(0) && !adreno8_context_done(context_encode_fence(2, 1)));
    assert(!adreno8_context_done(11) && reads == 0);
    eop[0] = 3;
    assert(adreno8_context_done(3) && adreno8_context_done(3) && reads == 1);
    assert(adreno8_context_done(2) && reads == 1);
    assert(!adreno8_context_done(4) && !adreno8_context_done(4) && reads == 3);
    assert(!adreno8_context_done(context_encode_fence(1, 3)) && reads == 4);
    assert(adreno8_context_done(2) && reads == 4);
    uint32_t samples, reused;
    adreno8_context_take_completion_counts(&samples, &reused);
    assert(samples == reads && reused == 3);
    adreno8_context_take_completion_counts(&samples, &reused);
    assert(!samples && !reused);
    assert(context_wait_slot(0, 5) && sleeps == 2 && reads == 7);
    assert(context_wait_slot(0, 5) && reads == 7);
    now += CONTEXT_CHECK_NS;
    healthy = false;
    assert(!adreno8_context_done(5));
    healthy = true;
    assert(adreno8_context_done(5) && reads == 8 && polls == 3);
    isolate = true;
    eop[1] = 3;
    assert(!adreno8_context_done(context_encode_fence(1, 3)) && reads == 8);
    isolate = false;
    assert(!adreno8_context_done(context_encode_fence(1, 3)) && adreno8_context_done(5));
    gpu_wait_trace trace = {};
    uint64_t began = now;
    assert(gpuWait(7, 1000, &trace) && locked && gGPUStat.waits == 1);
    assert(trace.checks == 3 && trace.pauses == 2 && trace.paused == 6000 && trace.relocked == 140);
    assert(trace.firstPending == began && trace.lastPending == began + 3070 && trace.firstDone == now);
    assert(gpuWait(7, 1000) && !gpuWait(8, 0) && locked && gGPUStat.waits == 1);
    now += CONTEXT_CHECK_NS;
    transport = false;
    assert(!adreno8_context_done(7) && context_failed);
    transport = true;
    adreno8_context_reset_for_recovery();
    auto &slot = context_slots[0];
    assert(!context_failed && !slot.observed_eop && !slot.checked && slot.state == CONTEXT_PREPARED);
    slot.state = CONTEXT_REGISTERED;
    eop[0] = 11;
    assert(!adreno8_context_done(7) && slot.state == CONTEXT_FAILED);
    for (bool preempt : {true, false}) {
        adreno8_gpu8_preempt = preempt;
        slot.state = CONTEXT_REGISTERED;
        slot.last = preempt ? CONTEXT_FENCE_TS_MASK : UINT32_MAX;
        slot.observed_eop = 1;
        eop[0] = slot.last;
        slot.last = advance(&slot);
        assert(slot.last == 1 && !slot.observed_eop && !adreno8_context_done(1));
        eop[0] = 1;
        assert(adreno8_context_done(1));
        assert(adreno8_context_done(preempt ? CONTEXT_FENCE_TS_MASK : UINT32_MAX));
    }
    puts("A830 HFI acknowledgement, retire timing, EOP, isolation, recovery, wrap, pause and relock passed");
}
'''

with tempfile.TemporaryDirectory(prefix='ace6-fence-') as tmp:
    path = Path(tmp)
    source = path / 'fence.cpp'
    source.write_text(fixture)
    for compiler in ('clang++', 'g++'):
        subprocess.run([compiler, '-std=c++17', '-Wall', '-Werror', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-no-pie', '-I', str(driver), str(source),
                        '-o', str(path / 'test')], check=True)
        subprocess.run([str(path / 'test')], check=True)
