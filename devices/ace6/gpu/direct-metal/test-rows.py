#!/usr/bin/env python3
"""Run the production framebuffer worker dispatcher with real host threads."""
import os
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
FB = HERE.parents[3] / 'xnu26/files/iokit/Kernel'
SOURCE = (FB / 'MiniFramebufferRows.inc').read_text(encoding='utf8')


def section(begin, end):
    start = SOURCE.index(begin)
    return SOURCE[start:SOURCE.index(end, start)]


HEAD = r'''
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>
#define __unused __attribute__((unused))
#define bzero(p, n) memset(p, 0, n)
#define THREAD_UNINT 0
using wait_result_t = int;
static constexpr uint32_t FLIP_FOURCC_BGRA = 1;
static thread_local unsigned cpu;
static unsigned cpu_number() { return cpu; }
static uint64_t mach_absolute_time() {
    return std::chrono::steady_clock::now().time_since_epoch().count();
}
template <typename F> static void await(F ready) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!ready()) {
        assert(std::chrono::steady_clock::now() < deadline);
        std::this_thread::yield();
    }
}
struct Stopped {};
struct IOLock { std::mutex mutex; std::condition_variable changed; bool stop = false; unsigned joins = 0; };
static void IOLockLock(IOLock *lock) { lock->mutex.lock(); }
static void IOLockUnlock(IOLock *lock) { lock->mutex.unlock(); }
static void IOLockWakeup(IOLock *lock, void *, bool one) {
    if (one) lock->joins++;
    lock->changed.notify_all();
}
static void IOLockSleep(IOLock *lock, void *, int) {
    std::unique_lock<std::mutex> held(lock->mutex, std::adopt_lock);
    if (!lock->stop)
        assert(lock->changed.wait_for(held, std::chrono::seconds(10)) != std::cv_status::timeout);
    if (lock->stop) { held.unlock(); throw Stopped{}; }
    held.release();
}
struct Coverage {
    std::array<std::atomic<unsigned>, 4096> ui{}, y{}, uv{};
    std::atomic<unsigned> touches{0};
    std::atomic<bool> sourceHeld{true}, entered{false}, released{false};
    int slowCpu = -1;
    bool waitForSlow = false;
    void gate() {
        assert(sourceHeld);
        if ((int)cpu == slowCpu && !entered.exchange(true)) {
            await([&] { return released.load(); });
        } else if (waitForSlow) {
            await([&] { return entered.load(); });
        }
        assert(sourceHeld);
    }
    void mark(std::array<std::atomic<unsigned>, 4096> &plane, int begin, int end) {
        assert(begin >= 0 && end >= begin && end <= (int)plane.size());
        for (int row = begin; row < end; row++) assert(plane[row].fetch_add(1) == 0);
    }
    void verify(const std::array<std::atomic<unsigned>, 4096> &plane, int begin, int end) {
        for (unsigned i = 0; i < plane.size(); ++i)
            assert(plane[i] == (unsigned)((int)i >= begin && (int)i < end));
    }
};
struct YuvJob { Coverage *coverage; unsigned uiRows, yRows, uvRows; };
'''

SHIMS = r'''
struct RgbJob { Coverage *coverage; };
static void fbDrawRgbRows(const RgbJob *job, int begin, int end) {
    job->coverage->gate();
    job->coverage->mark(job->coverage->ui, begin, end);
}
static void fbDrawYuvShare(const YuvJob *job, unsigned piece, unsigned count) {
    auto &c = *job->coverage;
    c.gate();
    c.mark(c.ui, job->uiRows * piece / count, job->uiRows * (piece + 1) / count);
    c.mark(c.y, job->yRows * piece / count, job->yRows * (piece + 1) / count);
    c.mark(c.uv, job->uvRows * piece / count, job->uvRows * (piece + 1) / count);
}
struct IOMobileFramebuffer {
    IOLock lock;
    IOLock *fHelperLock = &lock;
    unsigned fThreads, fHelpersBusy = 0, fHelpersStarted = 0;
    bool fPresenterWaiting = false;
    uint64_t fHelperGeneration = 0;
    RowJob *fHelperJob = nullptr;
    uint32_t *fHelperBlend[7] = {}, *fIslandRow[8] = {};
    struct { int y0 = 0, h = 0; } fIsland;
    Coverage *coverage = nullptr;
    std::vector<std::thread> workers;
    explicit IOMobileFramebuffer(unsigned threads) : fThreads(threads) {
        for (unsigned i = 1; i < threads; ++i) workers.emplace_back([&, i] {
            cpu = i;
            try { helperMain(this, 0); } catch (Stopped &) {}
        });
        await([&] {
            std::lock_guard<std::mutex> held(lock.mutex);
            return fHelpersStarted == threads - 1;
        });
    }
    ~IOMobileFramebuffer() {
        { std::lock_guard<std::mutex> held(lock.mutex); assert(!fHelpersBusy); lock.stop = true; }
        lock.changed.notify_all();
        for (auto &worker : workers) worker.join();
    }
    void drawRows(const RowJob *, int begin, int end, uint32_t *, uint32_t *) {
        if (begin == end) return;
        coverage->gate();
        coverage->mark(coverage->ui, begin, end);
        coverage->touches += end - begin;
    }
    void copyDpuRows(const RowJob *job, int begin, int end) { drawRows(job, begin, end, nullptr, nullptr); }
    void hashRows(RowJob *job, unsigned share, unsigned) { job->hashCount[share] = 1; }
    void drawShare(RowJob *, unsigned, unsigned, uint32_t *, uint32_t *);
    void runHelperRows(RowJob *, uint32_t *);
    static void helperMain(void *, wait_result_t);
};
'''

CHECKS = r'''
static void check_jobs() {
    unsigned jobs = 0;
    for (unsigned threads = 1; threads <= 8; ++threads) {
        IOMobileFramebuffer fb(threads);
        RowJob job{};
        for (int span : {0, 1, 7, 63, 64, 65, 129, 715, 2800}) {
            for (unsigned mode = 0; mode < 8; ++mode) {
                Coverage c;
                fb.coverage = &c;
                fb.fIsland.h = mode == 4 ? 11 : 0;
                fb.fIsland.y0 = 19;
                // Reuse the exact same job so a stale counter or top timing is observable.
                job.by0 = 17; job.by1 = 17 + span;
                job.pixelFormat = mode == 5 ? 2 : FLIP_FOURCC_BGRA;
                job.allDirty = mode != 1;
                job.unscaled = mode != 2;
                job.dpuScaleCopy = mode == 3;
                YuvJob video{&c, (unsigned)span, 715, 357};
                job.video = mode == 6 ? &video : nullptr;
                RgbJob rgb{&c};
                job.rgb = mode == 7 ? &rgb : nullptr;
                if (job.video) { job.by0 = 0; job.by1 = span; }
                fb.runHelperRows(&job, nullptr);
                bool dynamic = mode != 1 && mode != 4;
                assert(job.drawShares == (dynamic ? ((unsigned)span + 63) / 64 : 0));
                unsigned total = 0;
                for (unsigned i = 0; i < threads; i++) total += job.shareDrawn[i];
                assert(total == (job.drawShares ? job.drawShares : threads));
                assert(job.nextShare == (job.drawShares ? job.drawShares + threads : 0));
                c.verify(c.ui, job.by0, job.by1);
                c.verify(c.y, 0, job.video ? 715 : 0);
                c.verify(c.uv, 0, job.video ? 357 : 0);
                assert(!fb.fHelpersBusy && !fb.fPresenterWaiting);
                if (job.drawShares) assert(!job.topTime && !job.topRows);
                c.sourceHeld = false;
                jobs++;
            }
        }
        // The helpers' separate hash phase must leave the draw claim state alone.
        job.hashPhase = true;
        job.nextShare = 1234;
        memset(job.hashCount, 0, sizeof(job.hashCount));
        IOLockLock(fb.fHelperLock);
        fb.fHelperJob = &job; fb.fHelpersBusy = threads - 1; fb.fHelperGeneration++;
        IOLockWakeup(fb.fHelperLock, &fb.fHelperGeneration, false);
        joinPanelHelpers(fb.fHelperLock, fb.fHelpersBusy, fb.fPresenterWaiting);
        IOLockUnlock(fb.fHelperLock);
        for (unsigned i = 1; i < threads; i++) assert(job.hashCount[i] == 1);
        assert(job.nextShare == 1234);
    }
    printf("exact coverage and reusable jobs: %u cases, 1-8 workers\n", jobs);
}
static void check_imbalance(unsigned slow) {
    IOMobileFramebuffer fb(2);
    Coverage c;
    c.slowCpu = slow;
    c.waitForSlow = true;
    fb.coverage = &c;
    RowJob job{};
    job.by0 = 5; job.by1 = 5 + 2816;
    job.allDirty = job.unscaled = true;
    job.pixelFormat = FLIP_FOURCC_BGRA;
    std::atomic<bool> returned{false};
    std::thread presenter([&] {
        cpu = 0;
        fb.runHelperRows(&job, nullptr);
        c.sourceHeld = false;
        returned = true;
    });
    await([&] { return c.entered && c.touches == 2816 - 64; });
    await([&] {
        std::lock_guard<std::mutex> held(fb.lock.mutex);
        return slow ? fb.fPresenterWaiting : !fb.fHelpersBusy;
    });
    // One worker retains a source-dependent piece. The call cannot publish or return.
    assert(!returned && c.sourceHeld);
    c.released = true;
    presenter.join();
    assert(fb.lock.joins == (slow ? 1u : 0u));
    assert(returned && !c.sourceHeld);
    assert(job.shareDrawn[slow] == 1 && job.shareDrawn[slow ^ 1] == 43);
    c.verify(c.ui, job.by0, job.by1);
}
int main() {
    check_jobs();
    check_imbalance(0);
    check_imbalance(1);
    puts("delayed presenter/helper, redistribution and join ownership passed");
}
'''


def main():
    code = ''.join((HEAD, section('struct YuvJob;', '/*\n * (fb_src_tl)'), SHIMS,
                    section('void\nIOMobileFramebuffer::drawShare', '/*\n * Boot-arg fb_rows=0'),
                    section('void\nIOMobileFramebuffer::runHelperRows',
                            'bool\nIOMobileFramebuffer::drawDpuScaled'), CHECKS))
    with tempfile.TemporaryDirectory() as temp:
        exe = Path(temp) / 'rows'
        subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-pthread', '-Wall', '-Wextra', '-Werror',
                        '-O2', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-no-pie',
                        '-x', 'c++', '-', '-o', exe], input=code, text=True, check=True)
        subprocess.run([exe], check=True, timeout=90)


if __name__ == '__main__':
    main()
