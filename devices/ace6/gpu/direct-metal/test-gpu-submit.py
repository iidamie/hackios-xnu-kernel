#!/usr/bin/env python3
"""Exercise A830 depth admission with controlled concurrent submitters and EOPs."""
import os
from pathlib import Path
import subprocess
import tempfile

kernel = Path(__file__).resolve().parents[4]
source = (kernel / 'xnu26/files/iokit/Kernel/AnnibaleGPUSubmit.inc').read_text()
room = source[source.index('static bool\ngpuUpdatesDisplay'):source.index('/* Submission validation')]
pacing = (kernel / 'xnu26/files/iokit/Kernel/MiniFramebufferPacing.inc').read_text()
reads = pacing[pacing.index('static void\nreserveDisplayReads'):pacing.index('static uint32_t shownDrawn')]
gpu = (kernel / 'xnu26/files/iokit/Kernel/AnnibaleGPU.cpp').read_text()
flags = '\n'.join(line for line in gpu.splitlines() if line.startswith(('#define MSM_SUBMIT_BO_', '#define GPU_SUBMIT_BO_TRACK ')))
fixture = r'''
#include <cassert>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <thread>
#include <vector>
#include <dev/adreno8/adreno8_context_private.h>

using IOReturn = int;
enum { kIOReturnSuccess, kIOReturnNotReady, kIOReturnTimeout, THREAD_UNINT,
       GPU_PATIENCE_MS = 5000, NSEC_PER_MSEC = 1000000 };
static std::mutex lock;
static auto *gGPULock = &lock;
static std::condition_variable changed;
static std::map<void *, std::condition_variable> sleepers;
static bool gGPUReported, gGPUStopping, failNext, gWaitLines = true;
struct MiniIOSurface {
    uint32_t sid = 0;
    uint32_t shownReading = 0;
    uint32_t drawn = 0, lastAccess = 0;
    bool shownWake = false;
    MiniIOSurface *parent = nullptr;
    MiniIOSurface *pixelOwner() { return parent ? parent : this; }
};
static constexpr unsigned SWAP_LAYERS = 4;
static unsigned displayWaits;
static unsigned gpuFenceWaits;
static void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *t) { *t = ns; }
static int current_thread() { return 1; }
static int thread_tid(int tid) { return tid; }
static void IOLockLock(std::mutex *m) { m->lock(); }
static void IOLockUnlock(std::mutex *m) { m->unlock(); }
static unsigned admissionLines;
static void annibale_tl(const char *, ...) { admissionLines++; }
static void absolutetime_to_nanoseconds(uint64_t t, uint64_t *ns) { *ns = t; }
static unsigned issued[16], retired[16], depth = 8, entered, finished, lockedWaits;
static std::vector<unsigned> order, targets;
static uint64_t now = 1;
static std::atomic<bool> holdBeforePublish{false}, allowPublish{false}, atBeforePublish{false};
static uint64_t mach_absolute_time() { return now; }
static uint32_t adreno8_context_depth_mock() { return depth; }
#define adreno8_context_depth adreno8_context_depth_mock
static bool annibale_gpu_context_healthy(int slot) { return slot >= 0 && slot < 16; }
static unsigned annibale_gpu_depth_target(int slot, unsigned size) {
    if (issued[slot] < size) return 0;
    return (unsigned(slot) << 27) | (issued[slot] - size + 1);
}
static bool annibale_gpu_done(unsigned target) {
    return retired[target >> 27] >= (target & 0x7ffffff);
}
static void depthWaitEntry(int slot, unsigned target, unsigned size) {
    assert(unsigned(slot) == target >> 27 && size == depth);
    targets.push_back(target);
}
static void depthWaitExit(unsigned, uint64_t) {}
static void IOLockSleep(std::mutex *m, void *event, int) {
    std::unique_lock<std::mutex> held(*m, std::adopt_lock);
    if (event) sleepers[event].wait(held);
    else changed.wait(held);
    held.release();
}
static void IOLockWakeup(std::mutex *, void *event, bool one) {
    if (one) sleepers.at(event).notify_one();
    else sleepers[event].notify_all();
}
static void IOLockSleepDeadline(std::mutex *m, void *event, uint64_t deadline, int hint) {
    assert(deadline > now);
    displayWaits++;
    changed.notify_all();
    IOLockSleep(m, event, hint);
}
static unsigned lastBudget;
static bool gpuWait(unsigned target, unsigned budget) {
    lastBudget = budget;
    changed.notify_all();
    if (!budget) return false;
    if (!annibale_gpu_done(target)) ++gpuFenceWaits;
    while (!annibale_gpu_done(target) && !gGPUStopping && !failNext)
        IOLockSleep(gGPULock, nullptr, THREAD_UNINT);
    if (failNext) { failNext = false; return false; }
    return !gGPUStopping;
}
static bool MiniIOSurfaceDrawn(MiniIOSurface *surface, uint64_t milliseconds, bool displayRead, uint32_t) {
    std::lock_guard<std::mutex> guard(lock);
    uint32_t fence = displayRead ? surface->pixelOwner()->drawn : surface->pixelOwner()->lastAccess;
    return !gGPUReported && (fence == 0 || gpuWait(fence, milliseconds));
}
'''
checks = r'''
static int submit(unsigned id, unsigned slot, MiniIOSurface *surface = nullptr, uint32_t access = 0) {
    std::lock_guard<std::mutex> guard(lock);
    entered++;
    changed.notify_all();
    auto findReader = [&]() -> MiniIOSurface * {
        if (!surface || !gpuUpdatesDisplay(access)) return nullptr;
        auto *owner = surface->pixelOwner();
        return __atomic_load_n(&owner->shownReading, __ATOMIC_ACQUIRE) ? owner : nullptr;
    };
    int result = gpuSubmitRoom(slot, findReader, now);
    if (result == kIOReturnSuccess && holdBeforePublish.load(std::memory_order_acquire)) {
        /* Keep gGPULock across the admission check and fence publication. A
         * concurrent SwapEnd may reserve the backing here, but the presenter
         * must not sample the old fence before this submit publishes the new
         * one. */
        atBeforePublish.store(true, std::memory_order_release);
        while (!allowPublish.load(std::memory_order_acquire)) std::this_thread::yield();
    }
    if (result == kIOReturnSuccess) {
        if (issued[slot] - retired[slot] >= depth) ++lockedWaits;
        ++issued[slot];
        if (surface && gpuUpdatesDisplay(access)) surface->pixelOwner()->drawn = issued[slot];
        if (!slot) order.push_back(id);
    }
    finished++;
    changed.notify_all();
    return result;
}
static void waitCount(unsigned &counter, unsigned value) {
    std::unique_lock<std::mutex> held(lock);
    changed.wait(held, [&] { return counter >= value; });
}
static void burst(unsigned count, bool stop) {
    std::vector<std::thread> threads;
    issued[0] = depth;
    retired[0] = 0;
    entered = finished = lockedWaits = admissionLines = 0;
    targets.clear();
    order.clear();
    for (unsigned id = 0; id < count; ++id) {
        threads.emplace_back([=] {
            int result = submit(id, 0);
            assert(result == (stop ? kIOReturnNotReady : kIOReturnSuccess));
        });
        waitCount(entered, id + 1);
    }
    // An unrelated context and completion observers can take the driver lock.
    issued[1] = retired[1] = 0;
    assert(submit(0, 1) == kIOReturnSuccess);
    if (stop) {
        std::lock_guard<std::mutex> guard(lock);
        gGPUStopping = true;
        changed.notify_all();
    } else {
        for (unsigned i = 1; i <= count; ++i) {
            {
                std::lock_guard<std::mutex> guard(lock);
                retired[0] = i;
                changed.notify_all();
            }
            waitCount(finished, i + 1);
        }
    }
    for (auto &t : threads) t.join();
    assert(!lockedWaits);
    assert(!targets.empty() && targets.front() == 1);
    for (unsigned i = 1; i < targets.size(); ++i) assert(targets[i] > targets[i - 1]);
    assert(admissionLines == (gWaitLines ? count - 1 : 0));
    if (stop) {
        assert(order.empty() && issued[0] == depth);
        gGPUStopping = false;
    } else {
        assert(order.size() == count);
        for (unsigned i = 0; i < count; ++i) assert(order[i] == i);
    }
}
static void checkTimeoutHandoff(unsigned delayMs) {
    entered = finished = 0;
    issued[0] = depth;
    retired[0] = 0;
    targets.clear();
    std::thread first([] { assert(submit(0, 0) == kIOReturnTimeout); });
    waitCount(entered, 1);
    std::thread next([=] {
        int result = submit(1, 0);
        assert(result == (delayMs >= GPU_PATIENCE_MS ? kIOReturnTimeout : kIOReturnSuccess));
    });
    waitCount(entered, 2);
    {
        std::unique_lock<std::mutex> held(lock);
        now += uint64_t(delayMs) * NSEC_PER_MSEC;
        failNext = true;
        changed.notify_all();
        changed.wait(held, [] { return targets.size() == 2 || finished == 2; });
        assert(issued[0] == depth);
        if (delayMs < GPU_PATIENCE_MS) {
            assert(lastBudget == GPU_PATIENCE_MS - delayMs);
            retired[0]++;
            changed.notify_all();
        } else {
            assert(targets.size() == 1);
        }
    }
    first.join();
    next.join();
    assert(issued[0] == depth + (delayMs < GPU_PATIENCE_MS));
}
static void checkDisplayReads() {
    MiniIOSurface owner, alias, unrelated;
    alias.parent = &owner;
    MiniIOSurface *frameA[] = { &owner, &alias, nullptr, nullptr };
    MiniIOSurface *frameB[] = { &alias, nullptr, nullptr, nullptr };
    reserveDisplayReads(frameA);
    reserveDisplayReads(frameB);
    assert(owner.shownReading == 3 && !alias.shownReading);
    assert(gpuUpdatesDisplay(0) && gpuUpdatesDisplay(MSM_SUBMIT_BO_WRITE));
    assert(gpuUpdatesDisplay(MSM_SUBMIT_BO_READ | GPU_SUBMIT_BO_TRACK));
    assert(!gpuUpdatesDisplay(MSM_SUBMIT_BO_READ));
    depth = 1;
    issued[0] = retired[0] = entered = finished = displayWaits = lockedWaits = 0;
    order.clear();
    std::thread writer([&] { assert(submit(1, 0, &alias, MSM_SUBMIT_BO_WRITE) == kIOReturnSuccess); });
    waitCount(displayWaits, 1);
    std::thread follower([] { assert(submit(2, 0) == kIOReturnSuccess); });
    waitCount(entered, 2);
    assert(submit(3, 2, &owner, MSM_SUBMIT_BO_READ) == kIOReturnSuccess);
    assert(submit(4, 3, &unrelated) == kIOReturnSuccess);
    releaseDisplayReads(frameA);
    {
        std::lock_guard<std::mutex> guard(lock);
        assert(owner.shownReading == 1 && !issued[0]);
        sleepers.at(&owner.shownReading).notify_all();
    }
    waitCount(displayWaits, 2);
    releaseDisplayReads(frameB);
    writer.join();
    {
        std::lock_guard<std::mutex> guard(lock);
        assert(issued[0] == 1 && !owner.shownReading);
        retired[0]++;
        changed.notify_all();
    }
    follower.join();
    assert(!lockedWaits && order == std::vector<unsigned>({1, 2}));

    // Reserve while EOP releases the driver lock. The caller must check
    // the backing again before it can publish and must fail closed on timeout.
    displayWaits = entered = finished = 0;
    std::thread late([&] { assert(submit(5, 0, &owner) == kIOReturnTimeout); });
    waitCount(entered, 1);
    reserveDisplayReads(frameB);
    {
        std::lock_guard<std::mutex> guard(lock);
        retired[0]++;
        changed.notify_all();
    }
    waitCount(displayWaits, 1);
    {
        std::lock_guard<std::mutex> guard(lock);
        now += uint64_t(GPU_PATIENCE_MS) * NSEC_PER_MSEC;
        sleepers.at(&owner.shownReading).notify_all();
    }
    late.join();
    assert(issued[0] == 2 && owner.shownReading == 1);
    releaseDisplayReads(frameB);
    assert(submit(6, 0, &owner) == kIOReturnSuccess);
    puts("display aliases, retained layers, read-only access, FIFO, EOP race and timeout passed");
}
static void checkDisplayFenceHandoff() {
    MiniIOSurface owner;
    MiniIOSurface *frame[] = { &owner, nullptr, nullptr, nullptr };
    depth = 8;
    issued[0] = retired[0] = 1;
    owner.drawn = 1;
    displayWaits = gpuFenceWaits = entered = finished = 0;
    holdBeforePublish.store(true, std::memory_order_release);
    allowPublish.store(false, std::memory_order_release);
    atBeforePublish.store(false, std::memory_order_release);
    std::thread writer([&] { assert(submit(7, 0, &owner, MSM_SUBMIT_BO_WRITE) == kIOReturnSuccess); });
    while (!atBeforePublish.load(std::memory_order_acquire)) std::this_thread::yield();
    reserveDisplayReads(frame);
    std::atomic<bool> presenterDone{false};
    bool presenterResult = false;
    std::thread presenter([&] {
        presenterResult = MiniIOSurfaceDrawn(&owner, 500, true, 7);
        presenterDone.store(true, std::memory_order_release);
    });
    for (unsigned i = 0; i < 10000; ++i) {
        assert(!presenterDone.load(std::memory_order_acquire));
        std::this_thread::yield();
    }
    allowPublish.store(true, std::memory_order_release);
    writer.join();
    waitCount(gpuFenceWaits, 1);
    {
        std::lock_guard<std::mutex> guard(lock);
        retired[0] = 2;
        changed.notify_all();
    }
    presenter.join();
    assert(presenterResult && owner.drawn == 2);
    releaseDisplayReads(frame);
    holdBeforePublish.store(false, std::memory_order_release);
    puts("display fence publication handoff passed");
}
int main() {
    for (unsigned size : {1u, 4u, 8u}) {
        depth = size;
        gWaitLines = size != 1;
        for (unsigned count : {2u, 3u, 4u, 5u, 16u}) burst(count, false);
        burst(5, true);
        failNext = true;
        assert(submit(0, 0) == kIOReturnTimeout && issued[0] == depth);
        retired[0]++;
        assert(submit(1, 0) == kIOReturnSuccess);
        gGPUReported = true;
        assert(submit(2, 0) == kIOReturnNotReady);
        gGPUReported = false;
        checkTimeoutHandoff(2000);
        checkTimeoutHandoff(5000);
        checkTimeoutHandoff(5010);
    }
    checkDisplayReads();
    checkDisplayFenceHandoff();
    puts("A830 depth 1/4/8, 2-16 contenders, independent context, timeout and shutdown passed");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'admission'
    subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-Wall', '-Werror', '-O2', '-pthread',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-no-pie',
                    '-I', kernel / 'xnu26/files/bsd', '-x', 'c++', '-', '-o', exe],
                   input=fixture + flags + '\n' + room + reads + checks, text=True, check=True)
    subprocess.run([exe], cwd=tmp, timeout=15, check=True)
