#!/usr/bin/env python3
"""Exercise PLQ110 DPU slot ownership, scaling, capture and handback on the host."""
import os
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
FB = HERE.parents[3] / 'xnu26/files/iokit/Kernel'
flip = (FB / 'MiniFramebufferFlip.inc').read_text()
presenter = (FB / 'MiniIOMobileFramebuffer.cpp').read_text()
pacing = (FB / 'MiniFramebufferPacing.inc').read_text()
rows = (FB / 'MiniFramebufferRows.inc').read_text()
record = (FB / 'MiniFramebufferRecord.inc').read_text()
dim = (FB / 'MiniFramebufferDim.inc').read_text()
yuv = (FB / 'MiniFramebufferYuv.inc').read_text()


def section(source, begin, end):
    start = source.index(begin)
    return source[start:source.index(end, start)]


head = r'''
#include <cassert>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <vector>
#include <thread>
#include "DirectPanelClear.inc"
#include "MiniFramebufferScale.h"
#include "MiniFramebufferIsland.h"
#define MINI_FB_YUV_HOST_TEST 1
#include "MiniFramebufferYuv.inc"
using vm_offset_t = uintptr_t;
using thread_call_t = void *;
#define PAGE_SIZE 16384
#define FB_DPU_SCALE_HOST_TEST 1
#define IOLog(...) (void)0
static uint32_t gDpuScale, gDpuRgb10;
static void annibale_tl(const char *, ...) {}
static uint64_t now = 1, occupied, published;
static uint64_t micros(uint64_t absolute) { return absolute; }
static unsigned sleepDelay;
static uint32_t regs[0x94000 / 4], writes, waits, frame, publishedStride;
static unsigned mapped, release_after;
static bool reject_extended_b;
static uint32_t gFlip = 4, gDim, gDcs, gFBIdleProbe, gFBIdleProbeIntf;
static bool flip_clocks() { return true; }
static void dim_find() {}
static void dcs_start() {}
static void flip_look(uint64_t) {}
static vm_offset_t ml_io_map(vm_offset_t, size_t) { return 1; }
static constexpr uint32_t width = 1272, height = 2800, bytes = width * height * 4;
static std::vector<uint8_t> slots[3];
static bool pmap_valid_address(uint64_t at) { return at == occupied; }
static vm_offset_t ml_io_map_wcomb(vm_offset_t address, size_t size) {
    if (address == 0xfd600000) {
        assert(size == bytes || size == (14u << 20));
        if (reject_extended_b && size > bytes) return 0;
        return (vm_offset_t)slots[1].data();
    }
    assert(address == 0xfe400000 && (size == bytes || size == 5120 * height || size == (14u << 20)));
    ++mapped;
    return (vm_offset_t)slots[2].data();
}
static uint64_t mach_absolute_time() { return now++; }
static void loader_set_scanout_pa(uint64_t pa) { published = pa; publishedStride = 0; }
static void loader_set_scanout_mode(uint64_t pa, uint32_t, uint32_t, uint32_t stride, uint32_t) {
    published = pa;
    publishedStride = stride;
}
static bool flip_resume_probe(const char *) { return true; }
static bool panel_power_holds_scanout() { return false; }
static void __builtin_arm_dsb(unsigned) {}
'''
mmio = r'''
static uint32_t flip_rd(uint32_t off) {
    assert(off % 4 == 0 && off < sizeof(regs));
    return regs[off / 4];
}
static void flip_wr(uint32_t off, uint32_t value) {
    assert(off % 4 == 0 && off < sizeof(regs));
    regs[off / 4] = value;
    writes++;
}
static void latch() {
    flip_wr(FLIP_CTL(flip.ctl) + FLIP_CTL_FLUSH, 0);
    flip_wr(FLIP_INTF(flip.intf) + FLIP_INTF_FRAME_COUNT, ++frame);
}
static void delay(unsigned us) {
    now += us;
    if (++waits == release_after) latch();
}
static void IOSleep(unsigned ms) { delay(ms * 1000 + sleepDelay); }
#include "MiniFramebufferDpuScale.inc"
'''
shims = r'''
static bool flip_restore_autorefresh() { return true; }
static bool dim_quiesce() { return true; }
static bool flip_resume_probe_locked(const char *, bool) { return true; }
static void dim_poweroff() {}
static bool dcs_restore_firmware() { return true; }
static struct { uintptr_t v_baseaddr; uint32_t v_height, v_rowbytes; } vinfo;
using IOLock = int;
static void IOLockLock(IOLock *) {}
static void IOLockUnlock(IOLock *) {}
static unsigned wakeups, watches;
static void IOLockWakeup(IOLock *, void *, bool) { wakeups++; }
static void absolutetime_to_nanoseconds(uint64_t t, uint64_t *ns) { *ns = t; }
#include "MiniFramebufferSwap.h"
struct minisurf_plane { uint32_t width, height, bytesPerRow, bytesPerElement, offset; };
struct MiniIOSurface {
    uint32_t sid, sharedABI, refs, shownReading;
    MiniIOSurface *pixelOwner() { return this; }
    uint8_t *kpixels, *kbase;
    minisurf_plane planes[2];
    struct {
        uint32_t width, height, bytesPerRow, bytesPerElement, planeCount, pixelFormat, offset;
        size_t allocSize;
    } info;
    const uint8_t *pixels() const { return kpixels + info.offset; }
    const uint8_t *shared() const { return kbase; }
};
static MiniIOSurface pool[4];
static MiniIOSurface *MiniIOSurfaceCopy(unsigned sid) {
    if (!sid || sid >= 4) return nullptr;
    pool[sid].refs++;
    return pool + sid;
}
static void MiniIOSurfaceDrop(MiniIOSurface *s) { if (s) assert(s->refs--); }
static uint32_t swapWord(const uint8_t *swap, unsigned offset) {
    uint32_t value;
    memcpy(&value, swap + offset, 4);
    return value;
}
#include "MiniFramebufferLayers.inc"
enum { MINISURF_ABI26 = 26, kPEGraphicsMode = 1 };
static void PE_initialize_console(void *, int) {}
static unsigned cpu_number() { return 1; }
struct DesktopSurfaceStamp { uint64_t generation, token; uint32_t pid; };
#include "DesktopFrameCapture26.inc"
#define REC_STEP 3u
using IOReturn = int;
using AbsoluteTime = uint64_t;
enum { kIOReturnSuccess, kIOReturnBadArgument, kIOReturnTimeout, THREAD_UNINT, THREAD_TIMED_OUT,
       FRAME_PAUSE = 90, NSEC_PER_SEC = 1000000000, NSEC_PER_MSEC = 1000000, kMillisecondScale = 1,
       SWAP_HELD_MS = 700 };
static bool gTouchLat = true;
static unsigned queueSleeps;
static void clock_interval_to_deadline(int ms, int, uint64_t *at) { *at = now + ms * 1000; }
static void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *at) { *at = ns / 1000; }
static int IOLockSleepDeadline(IOLock *, void *, uint64_t deadline, int) {
    ++queueSleeps;
    now = deadline;
    return THREAD_TIMED_OUT;
}
static unsigned refreshHz() { return 120; }
static void proc_selfname(char *, size_t) {}
static int current_proc() { return 1; }
static int current_thread() { return 2; }
static int proc_pid(int pid) { return pid; }
static int thread_tid(int tid) { return tid; }
static void MiniIOSurfaceDisplayDone(MiniIOSurface *s) { assert(s->shownReading--); }
static void drop_surfaces(MiniIOSurface **surfaces) {
    for (unsigned i = 0; i < SWAP_LAYERS; ++i) {
        if (surfaces[i]) MiniIOSurfaceDrop(surfaces[i]);
        surfaces[i] = nullptr;
    }
}
#define TUNABLE(type, name, key, initial) type name = initial
''' + section(presenter, '#define SWAP_QUEUE', '/* tl: s/v') + r'''
struct IOMobileFramebuffer {
    IOLock *fLock, *fSwapLock;
    unsigned fSwapsWaiting, fSwapFirst, fStatLost, fStatSwapsLate, fStatQueueFull, fStatCoalesced;
    uint64_t fSwapTime;
    uint8_t fSwap[SWAP_QUEUE][SWAP_SIZE];
    MiniIOSurface *fSwapSurfaces[SWAP_QUEUE][SWAP_LAYERS];
''' + section(presenter, 'struct SwapTiming {', 'uint8_t         fSwap[') + r'''
    uint8_t fSwapPending[SWAP_SIZE];
    MiniIOSurface *fSwapPendingSurfaces[SWAP_LAYERS];
    struct SwapTiming fSwapPendingTiming;
    bool fSwapPendingValid;
    IOReturn present(const uint8_t *, MiniFramebufferLayer *);
    void finishSwapLocked();
    void failDisplaySwap(uint32_t);
    void flipWatchdog() { watches++; }
    uint8_t *fBase;
    uint32_t fPanelWidth = width, fPanelHeight = height, fRowBytes = width * 4;
    fb_island_mask fIsland = {}, fIslandCopy = {};
    bool fSingleLayer = true, fDiff = false;
    bool fIslandFresh, fLastAllDirty, fGraphics, fColumnValid;
    unsigned fWidth = width, fHeight = height, fThreads = 1, fHelpersStarted, fLayersShown;
    uint32_t fStatSurfaces[8], fRowHashRows, fBufferSeq[3], fAllChangedSeq, fRowSeq, fLastBufSeqAfter;
    int32_t fColumnGeometry[5], fLastBy0, fLastBy1;
    void runHelperRows(RowJob *job, uint32_t *) {
        assert(job->by0 == 0 && job->by1 == (int)height && !dpuMix.prepared);
        for (unsigned i = fThreads; i > 0; --i) {
            if (job->rgb) fbDrawRgbRows(job->rgb, height * (i - 1) / fThreads, height * i / fThreads);
            else fbDrawYuvShare(job->video, i - 1, fThreads);
            assert(!dpuMix.prepared);
        }
    }
    bool islandCovers(int, int, int, int) { return false; }
    void islandPanel() { assert(!fIsland.h); }
    void drawLayer(MiniIOSurface *, const int32_t *, const int32_t *, RowTiming *) { flip_whole(); }
    bool drawYuvLayer(MiniIOSurface *, const int32_t *, const int32_t *, bool, MiniIOSurface *, RowTiming *, bool);
    void drawYuvJob(YuvJob &, bool, RowTiming *);
    void compositeLayerOver(MiniIOSurface *, const int32_t *, const int32_t *);
    bool drawRgbLayers(const uint8_t *, MiniIOSurface **, uint32_t, RowTiming *);
    void showLayers(const uint8_t *, MiniIOSurface **, uint32_t, bool, uint32_t *, MiniIOSurface **, bool *, RowTiming *, bool, YuvJob * = nullptr);
    uint32_t *fRowChanged = nullptr, *fRecRow = nullptr, *fColumn = nullptr;
    uint16_t *fColumnWeight = nullptr;
    uint32_t fDiffPixels = 0, fDiffLeft = 0, fDiffRight = 0, fDiffTop = 0, fDiffBottom = 0;
    void drawRows(const RowJob *, int32_t, int32_t, uint32_t *, uint32_t *);
    void copyDpuRows(const RowJob *, int32_t, int32_t);
    void recordScanout(uint8_t *, uint32_t, uint32_t);
};
'''
checks = r'''
static void boot(unsigned half = 636, unsigned h = height) {
    flip = {};
    dpuMix = {};
    flip.ready = true;
    published = FLIP_SPLASH_PHYS;
    flip.pipes = flip.flush = 3;
    flip.intf = 1;
    flip.rows = h;
    flip.bytes = half * 8 * h;
    flip.slot_bytes = flip.bytes;
    memset(regs, 0, sizeof(regs));
    for (unsigned i = 0; i < 2; ++i) {
        flip.pa[i] = FLIP_SPLASH_PHYS + i * 0xe00000;
        flip.va[i] = slots[i].data();
        auto b = FLIP_MDP + flipPipe[i].base;
        flip_wr(b + FLIP_SSPP_SRC_SIZE, h << 16 | half);
        flip_wr(b + FLIP_SSPP_OUT_SIZE, h << 16 | half);
        flip_wr(b + FLIP_SSPP_SRC_XY, half * i);
        flip_wr(b + FLIP_SSPP_OUT_XY, half * i);
        flip_wr(b + FLIP_SSPP_YSTRIDE0, half * 8);
        flip_wr(b + FLIP_SSPP_SRC_FORMAT, 0x237ff);
        flip_wr(b + FLIP_SSPP_SRC_UNPACK_PATTERN, 0x03020001);
        flip_wr(b + FLIP_QSEED3_OFFSET + FLIP_QSEED3_OP_MODE, 0x4400);
    }
    writes = waits = release_after = mapped = 0;
    gDpuScale = 0;
    dpu_scale_init();
    assert(!dpuScale.capable && !writes);
}

static void check_producer() {
    assert(swapQueue() == 2);
    for (unsigned limit : {2u, 1u}) {
        gQueue = limit;
        queueSleeps = 0;
        wakeups = 0;
        IOMobileFramebuffer fb = {};
        MiniFramebufferLayer layers[SWAP_LAYERS] = {};
        uint8_t swap[SWAP_SIZE] = {};
        unsigned nextSwap = 0;
        auto send = [&](unsigned sid, unsigned layer = 0) {
            uint32_t id = ++nextSwap;
            uint32_t set = 1u << layer;
            memcpy(swap + SWAP_LAYERS_SET, &set, sizeof(set));
            memcpy(swap + SWAP_ID, &id, sizeof(id));
            memcpy(swap + SWAP_SURFACE(layer), &sid, sizeof(sid));
            return fb.present(swap, layers);
        };
        auto finish = [&] {
            auto &frame = fb.fSwapSurfaces[fb.fSwapFirst];
            releaseDisplayReads(frame);
            for (auto *s : frame) MiniIOSurfaceDrop(s);
            fb.finishSwapLocked();
        };
        // Hold the presenter through admission. Saturation must replace only
        // an unstarted frame and must never wait on the presenting frame.
        for (unsigned i = 1; i <= limit; ++i) {
            pool[i].sid = i;
            assert(send(i, i == 2 && limit == 2 ? 1 : 0) == kIOReturnSuccess);
            assert(!queueSleeps && pool[i].shownReading == 1);
            assert(fb.fSwapTiming[i-1].occupied == i-1 && !fb.fSwapTiming[i-1].replacements);
        }
        pool[3].sid = 3;
        assert(send(3, limit == 1 ? 1 : 0) == kIOReturnSuccess && queueSleeps == 0 && fb.fStatLost == 0);
        assert(fb.fSwapsWaiting == limit && pool[3].refs == 2 && pool[3].shownReading == 1);
        assert(fb.fSwapPendingValid == (limit == 1));
        auto &timing = limit == 1 ? fb.fSwapPendingTiming : fb.fSwapTiming[1];
        assert(timing.occupied == limit && timing.replacements == (limit == 2));
        auto *newest = limit == 1 ? fb.fSwapPending : fb.fSwap[1];
        uint8_t saved[SWAP_SIZE];
        memcpy(saved, newest, sizeof(saved));
        assert(send(4, 2) == kIOReturnBadArgument && !memcmp(newest, saved, sizeof(saved)));
        assert(pool[3].refs == 2 && pool[3].shownReading == 1 && wakeups == 1);
        if (limit == 2) {
            assert(fb.fSwapSurfaces[(fb.fSwapFirst + 1) % SWAP_QUEUE][0] == pool + 3);
            assert(fb.fSwapSurfaces[(fb.fSwapFirst + 1) % SWAP_QUEUE][1] == pool + 2);
            assert(pool[2].shownReading == 1);
        } else {
            assert(fb.fSwapPendingSurfaces[0] == pool + 1 && fb.fSwapPendingSurfaces[1] == pool + 3);
        }
        if (limit == 1) {
            assert(send(1, 0) == kIOReturnSuccess && fb.fSwapPendingValid && fb.fStatCoalesced == 1);
            assert(timing.replacements == 1);
            assert(fb.fSwapPendingSurfaces[0] == pool + 1 && fb.fSwapPendingSurfaces[1] == pool + 3);
            finish();
            assert(fb.fSwapTiming[fb.fSwapFirst].replacements == 1);
            assert(send(3, 0) == kIOReturnSuccess && fb.fSwapPendingValid);
            assert(timing.replacements == 0);
            finish();
        } else {
            finish();
            assert(pool[1].shownReading == 0 && send(1, 0) == kIOReturnSuccess);
            assert(fb.fSwapSurfaces[(fb.fSwapFirst + 1) % SWAP_QUEUE][1] == pool + 2);
        }
        assert(queueSleeps == 0 && fb.fSwapsWaiting == limit);
        assert(fb.fStatCoalesced == 1);
        assert(swapWord(fb.fSwap[(fb.fSwapFirst + fb.fSwapsWaiting - 1) % SWAP_QUEUE], SWAP_ID) == nextSwap);
        while (fb.fSwapsWaiting) finish();
        assert(wakeups == 1 && send(2) == kIOReturnSuccess && wakeups == 2);
        finish();
        for (auto &layer : layers) MiniIOSurfaceDrop(layer.surface);
        for (auto &s : pool) assert(!s.refs && !s.shownReading);
    }
    puts("SwapEnd queue depth 2/1, newest-frame coalescing and slot reuse passed");
}

static void check_slots() {
    boot();
    flip_whole();
    flip_present(1);
    sleepDelay = 4000;
    uint64_t start = now;
    assert(!flip_target(nullptr) && flip.pending && flip.pending_swap == 1);
    assert(now - start >= 40000 && now - start < 45100);
    IOMobileFramebuffer fb = {};
    fb.fSwapsWaiting = 1;
    fb.failDisplaySwap(2);
    assert(wakeups == 0 && watches == 1 && fb.fStatLost == 1);
    assert(!fb.fSwapsWaiting && fb.fSwapFirst == 1 && flip.pending_swap == 1);
    assert(flip.pending && !flip.taken_valid && published == FLIP_SPLASH_PHYS);
    fb.fSwapsWaiting = 2;
    flip.probe_auto = 1;
    fb.failDisplaySwap(3);
    assert(wakeups == 0 && watches == 1 && fb.fStatLost == 2 && fb.fSwapsWaiting == 1);
    flip.probe_auto = 0;
    latch();
    assert(flip_target(nullptr) == flip.va[0] && published == flip.pa[1]);
    sleepDelay = 0;
    boot();
    flip.offset[1] = 2544;
    flip_map_third();
    assert(!mapped);
    flip_wr(FLIP_MDP + flipPipe[1].base + FLIP_SSPP_SRC_XY, 0);
    occupied = 0xfe400000 + PAGE_SIZE;
    flip_map_third();
    assert(!mapped && !flip.va[2]);
    occupied = 0;
    flip_map_third();
    assert(mapped == 1);
    boot();
    flip_whole();
    flip_present(1);
    assert(flip.shown == 1 && !flip_target(nullptr) && waits && flip.late == 1);
    latch();
    assert(flip_target(nullptr) == flip.va[0]);
    boot();
    flip_map_third();
    assert(mapped == 1 && flip.va[2]);
    uint32_t swap, counter;
    uint64_t stamp;
    for (unsigned i = 1; i <= 302; ++i) {
        auto *target = flip_target(nullptr);
        assert(target == slots[i % 3].data());
        if (i > 1) {
            assert(target != slots[(i - 1) % 3].data() && target != slots[(i - 2) % 3].data());
            assert(!flip_retire(0));
            flip.watch_began = now;
            if (i == 3) {
                flip_whole();
                assert(!flip_finish_prepare() && !flip.drew && flip.pending_swap == 2);
                assert(flip.shown == 2 && flip_target(nullptr) == target);
                assert(!flip_latch(&swap, &stamp, &counter));
            }
            release_after = waits + 2;
            assert(flip_finish_prepare() && !flip.watch_began);
            assert(published == flip.pa[(i - 1) % 3]);
            assert(flip_latch(&swap, &stamp, &counter) && swap == i - 1 && counter == frame);
            assert(!flip_latch(&swap, &stamp, &counter));
        }
        target[0] = (uint8_t)i;
        flip_whole();
        flip_present(i);
        assert(published == flip.pa[(i - 1) % 3] && flip.pending_swap == i);
        for (unsigned p = 0; p < 2; ++p)
            assert(flip_rd(FLIP_MDP + flipPipe[p].base + FLIP_SSPP_SRC0_ADDR) == flip.pa[i % 3]);
    }
    assert(flip.shown == 2 && flip.late == 1);
    latch();
    release_after = waits + 1;
    assert(MiniIOMobileFramebufferQuiesce() && flip.shown == 0 && !flip.ready);
    assert(slots[0][0] == (uint8_t)302);
    boot();
    flip_map_third();
    memset(flip.va[2], 0xff, bytes);
    release_after = waits + 1;
    MiniIOMobileFramebufferPowerOff();
    for (const auto &slot : slots) assert(slot.front() == 0 && slot[bytes - 1] == 0);
}

static void check_pitch() {
    boot();
    flip.slot_bytes = 5120 * height;
    occupied = 0xfe400000 + flip.slot_bytes - PAGE_SIZE;
    flip_map_third();
    assert(!mapped && !flip.padded);
    occupied = 0;
    flip_map_third();
    assert(mapped && flip.padded);
    auto right = FLIP_MDP + flipPipe[1].base;
    for (unsigned i = 1; i <= 5; i++) {
        unsigned pitch = i % 3 ? 5120 : 5088;
        uint32_t selected = 0;
        auto *target = flip_target(nullptr, false, nullptr, &selected);
        assert(selected == pitch && flip_native_stride(flip_next_slot(), 5088) == pitch);
        for (unsigned y = 0; y < height; y++) {
            memset(target + y * pitch, y % 251, 5088);
            if (pitch > 5088) memset(target + y * pitch + 5088, 0xff, pitch - 5088);
        }
        auto previous = flip_rd(right + FLIP_SSPP_YSTRIDE0);
        flip_whole();
        if (i > 1) {
            assert(previous == (i % 3 == 1 ? 5088u : 5120u));
            assert(!flip_retire(0));
            latch();
            assert(flip_finish_prepare());
            assert(publishedStride == (previous == 5088 ? 0 : previous));
        }
        flip_present(i);
        for (unsigned p = 0; p < 2; p++)
            assert(flip_rd(FLIP_MDP + flipPipe[p].base + FLIP_SSPP_YSTRIDE0) == pitch);
    }
    latch();
    release_after = waits + 1;
    assert(MiniIOMobileFramebufferQuiesce());
    assert(flip_rd(right + FLIP_SSPP_YSTRIDE0) == 5088);
    for (unsigned i = 0; i < bytes; i++) assert(slots[0][i] == i / 5088 % 251);
    boot();
    flip.slot_bytes = 5120 * height;
    flip_wr(right + FLIP_SSPP_OUT_XY, 635);
    flip_map_third();
    assert(mapped && !flip.padded);
    boot();
    flip.slot_bytes = 5120 * height;
    flip_wr(right + FLIP_SSPP_SRC_FORMAT, 0x277ff);
    flip_map_third();
    assert(mapped && !flip.padded);
    boot();
    flip.slot_bytes = 5120 * height;
    flip.offset[1] = 636 * 4;
    flip_wr(right + FLIP_SSPP_SRC_XY, 0);
    flip_map_third();
    assert(mapped && flip.padded);
    flip_whole();
    flip_present(1);
    assert(flip_rd(right + FLIP_SSPP_SRC0_ADDR) == flip.pa[1] + 636 * 4);
    latch();
    release_after = waits + 1;
    MiniIOMobileFramebufferPowerOff();
    assert(flip_rd(right + FLIP_SSPP_YSTRIDE0) == 5088);
    for (unsigned i = 1; i < 3; i++) assert(slots[i][5120 * height - 1] == 0);
}

static void check_scale() {
    boot();
    gDpuScale = 1;
    uint32_t b1 = FLIP_MDP + flipPipe[1].base;
    flip_wr(b1 + FLIP_SSPP_YSTRIDE0, 5000);
    dpu_scale_init();
    assert(!dpuScale.capable);
    for (unsigned w : {1206u, 1320u}) {
        boot();
        flip.slot_bytes = FLIP_DPU_SCALE_SLOT_BYTES;
        gDpuScale = 1;
        dpu_scale_init();
        assert(dpuScale.capable && !writes);
        const unsigned h = w == 1206 ? 2622 : 2868, stride = w * 4 + 64;
        std::vector<uint8_t> src((h - 1) * stride + w * 4, 0x77);
        std::vector<uint32_t> saved(regs, regs + sizeof(regs) / 4);
        const auto draw = [&](unsigned fmt, unsigned dw) {
            return flip_dpu_scale_draw(flip.va[1], src.data(), w, h, stride, fmt,
                0, 0, w, h, 0, 0, dw, height, width, height);
        };
        assert(!draw(FLIP_FOURCC_BGRA, width - 1) && !writes);
        assert(draw(FLIP_FOURCC_BGRA, width) && dpuScale.stride == w * 4);
        assert(flip.va[1][w * 4 * h - 1] == 0x77);
        unsigned programmed = writes;
        assert(draw(FLIP_FOURCC_BGRA, width) && writes == programmed);
        auto q0 = FLIP_MDP + flipPipe[0].base + FLIP_QSEED3_OFFSET;
        auto q1 = b1 + FLIP_QSEED3_OFFSET;
        uint64_t step = flip_rd(q0 + FLIP_QSEED3_PHASE_STEP_Y_H);
        assert(flip_rd(b1 + FLIP_SSPP_SRC_XY) == w / 2);
        assert(flip_rd(q0 + FLIP_QSEED3_PHASE_INIT_Y_H) + step * 636 ==
            ((uint64_t)(w / 2) << 21) + flip_rd(q1 + FLIP_QSEED3_PHASE_INIT_Y_H));
        assert(draw(FLIP_FOURCC_L10R, width));
        assert(flip_rd(b1 + FLIP_SSPP_SRC_FORMAT) == 0x277ff);
        flip.shown = 1;
        IOLock captureLock = 0;
        desktopCaptureLock = &captureLock;
        MiniIOSurface *surfaces[4] = {};
        DesktopSurfaceStamp stamps[4] = {};
        captureDesktopFrame(flip.va[1], w, h, dpuScale.stride, 1, 1, 1, 6, true, 0, 0, surfaces, stamps);
        auto &capture = desktopCaptureFrames[(desktopCaptureSequence - 1) % DesktopCaptureSlots];
        uint32_t bgra = dpu_scale_l10r_to_bgra(0x77777777);
        uint16_t rgb = ((bgra >> 8) & 0xf800) | ((bgra >> 5) & 0x7e0) | ((bgra >> 3) & 31);
        for (uint16_t pixel : capture.pixels) assert(pixel == rgb);
        desktopCaptureLock = nullptr;
        IOMobileFramebuffer fb = {};
        std::vector<uint8_t> image((width / REC_STEP) * (height / REC_STEP) * 3);
        fb.recordScanout(image.data(), width / REC_STEP, height / REC_STEP);
        assert(image.back() == (uint8_t)dpu_scale_l10r_to_bgra(0x77777777));
        assert(flip_dpu_scale_restore(false) && !memcmp(regs, saved.data(), sizeof(regs)));
        assert(!flip_config_scale(500, 1200, 2000, FLIP_FOURCC_BGRA));
        assert(!flip_config_scale(1320, 2868, 65536, FLIP_FOURCC_BGRA));
    }
    boot(578, 2510);
    gDpuScale = 1;
    flip.slot_bytes = FLIP_DPU_SCALE_SLOT_BYTES;
    dpu_scale_init();
    assert(flip_config_scale(1206, 2622, 4864, FLIP_FOURCC_BGRA));
    assert(flip_rd(b1 + FLIP_SSPP_SRC_XY) == 603);
    assert(flip_dpu_scale_fallback() && !dpuScale.active);
}

static void check_native() {
    IOMobileFramebuffer fb = {};
    fb.fBase = slots[0].data();
    RowJob job = {};
    job.sw = job.px1 = job.cx1 = width;
    job.sh = job.py1 = height;
    job.stride = width * 4;
    job.unscaled = job.allDirty = true;
    job.pixelFormat = FLIP_FOURCC_BGRA;
    job.pixels = slots[1].data();
    for (unsigned i = 0; i < bytes; ++i) slots[1][i] = (uint8_t)(i * 17);
    for (unsigned shares : {1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 44u}) {
        memset(fb.fBase, 0, bytes);
        for (unsigned i = 0; i < shares; ++i)
            fb.drawRows(&job, height * i / shares, height * (i + 1) / shares, nullptr, nullptr);
        assert(!memcmp(fb.fBase, job.pixels, bytes));
    }
    /* A 5120-byte IOSurface can end at the last visible pixel. */
    job.stride = 5120;
    std::vector<uint8_t> padded((height - 1) * job.stride + width * 4);
    for (unsigned y = 0; y < height; y++)
        memset(padded.data() + y * job.stride, y % 251, width * 4);
    job.pixels = padded.data();
    for (unsigned pitch : {5088u, 5120u}) {
        fb.fRowBytes = pitch;
        for (unsigned shares : {1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 44u}) {
            memset(fb.fBase, 0xff, pitch * height);
            for (unsigned i = 0; i < shares; i++)
                fb.drawRows(&job, height * i / shares, height * (i + 1) / shares, nullptr, nullptr);
            for (unsigned y = 0; y < height; ++y)
                assert(!memcmp(fb.fBase + y * pitch, job.pixels + y * job.stride, width * 4));
            if (pitch == 5120) assert(fb.fBase[pitch * height - 1] == 0xff);
        }
    }
    uint32_t src[15], dst[9] = {};
    for (unsigned i = 0; i < 15; ++i) src[i] = i;
    dpu_scale_copy_rows((uint8_t *)dst, (uint8_t *)src, 20, 12, 1, 0, 0, 3, false);
    for (unsigned i = 0; i < 9; ++i) assert(dst[i] == i / 3 * 5 + i % 3 + 1);
    uint32_t changed[] = {5, 3, 4};
    fb.fRowChanged = changed;
    job = {};
    job.pixels = (uint8_t *)src;
    job.dstBase = (uint8_t *)dst;
    job.stride = 20;
    job.copyStride = 12;
    job.bufferSeq = 3;
    memset(dst, 0, sizeof(dst));
    fb.copyDpuRows(&job, 0, 3);
    assert(dst[2] == 2 && !dst[3] && !dst[5] && dst[6] == 10 && dst[8] == 12);
}

static void mixBoot(uint32_t csc = 2) {
    boot();
    flip.flush |= FLIP_CTL_FLUSH_CTL;
    flip_wr(FLIP_CTL(0) + FLIP_CTL_FETCH_ACTIVE, 0x30000);
    flip_wr(FLIP_CTL(0) + MIX_PIPE_ACTIVE, 0x30000);
    flip_wr(FLIP_CTL(0) + DIM_CTL_LAYER_ACTIVE, 3);
    for (unsigned p = 0; p < 2; ++p) {
        auto lm = FLIP_LM(p);
        flip_wr(lm, p << 31);
        flip_wr(lm + 4, height << 16 | 636);
        flip_wr(lm + DIM_LM_BG_SRC_SEL, 0xc0c0);
        for (unsigned s = 0; s < DIM_LM_STAGES; s++)
            flip_wr(lm + DIM_LM_STAGE(s) + DIM_STAGE_SRC_SEL, s == 5 ? 0x4140 : 0xc0c0);
        flip_wr(lm + DIM_LM_STAGE(5) + DIM_STAGE_OP, 0x400);
        flip_wr(lm + DIM_LM_STAGE(5) + DIM_STAGE_CONST_ALPHA, 0xffff0000);
        flip_wr(FLIP_MDP + flipPipe[p].base + FLIP_SSPP_SRC0_ADDR, flip.pa[0]);
        // PLQ110 interactive-07: CSC10 is off with the input selector still set.
        flip_wr(FLIP_MDP + flipPipe[p].base + FLIP_SSPP_OP_MODE, 0x80000000u);
        flip_wr(FLIP_MDP + flipPipe[p].base + FLIP_QSEED3_OFFSET + FLIP_QSEED3_OP_MODE, 0);
        flip_wr(mix_dma(p) + FLIP_SSPP_OP_MODE, 0x80000000u);
        flip_wr(FLIP_MDP + flipPipe[p].base + MIX_CSC, csc);
        flip_wr(FLIP_MDP + flipPipe[p].base + MIX_CSC + 4, 33 + p);
    }
}

static bool dpu_mix_prepare(YuvJob job) {
    if (!dpu_mix_plan(job)) return false;
    fbDrawYuvShare(&job, 0, 1);
    dpuMix.prepared = true;
    flip_whole();
    return true;
}


static void check_transformed_rows() {
    IOMobileFramebuffer fb = {};
    fb.fBase = slots[0].data();
    fb.fRowBytes = 5120;
    fb.fSingleLayer = false;
    constexpr unsigned stride = 1344, sw = 311, sh = 715, sx = 8, sy = 5;
    std::vector<uint8_t> source((sy + sh - 1) * stride + (sx + sw) * 4);
    for (size_t i = 0; i < source.size(); ++i) source[i] = (uint8_t)(i * 17 + i / 19);
    std::vector<uint32_t> columns(width);
    std::vector<uint16_t> weights(width);
    fb.fColumn = columns.data();
    fb.fColumnWeight = weights.data();
    RowJob job = {};
    job.pixels = source.data(); job.stride = stride;
    job.sx = sx; job.sy = sy; job.sw = sw; job.sh = sh;
    job.px0 = -19; job.py0 = -13; job.px1 = width - 61; job.py1 = height - 13;
    job.cx0 = 0; job.cx1 = job.px1; job.allDirty = true;
    for (unsigned format : {FLIP_FOURCC_BGRA, FLIP_FOURCC_L10R}) {
        job.pixelFormat = format;
        for (bool filter : {false, true}) {
            job.filter = filter;
            for (int x = job.cx0; x < job.cx1; x++) {
                auto at = sample_at(x - job.px0, sw, job.px1 - job.px0);
                columns[x] = filter ? at >> 8 : sx + (int64_t)(x - job.px0) * sw / (job.px1 - job.px0);
                weights[x] = columns[x] + 1 < sw ? at & 255 : 0;
            }
            std::vector<uint32_t> scratch(sw);
            memset(fb.fBase, 0xcd, fb.fRowBytes * height);
            fb.drawRows(&job, 0, job.py1, scratch.data(), nullptr);
            std::vector<uint8_t> expected(fb.fBase, fb.fBase + fb.fRowBytes * height);
            for (unsigned pieces : {2u, 7u, 44u}) {
                memset(fb.fBase, 0xcd, fb.fRowBytes * height);
                for (unsigned i = pieces; i > 0; --i)
                    fb.drawRows(&job, job.py1 * (i - 1) / pieces, job.py1 * i / pieces, scratch.data(), nullptr);
                assert(!memcmp(fb.fBase, expected.data(), expected.size()));
                memset(fb.fBase, 0xcd, fb.fRowBytes * height);
                std::vector<std::thread> workers;
                for (unsigned i = 0; i < pieces; ++i) workers.emplace_back([&, i] {
                    std::vector<uint32_t> local(sw);
                    fb.drawRows(&job, job.py1 * i / pieces, job.py1 * (i + 1) / pieces, local.data(), nullptr);
                });
                for (auto &worker : workers) worker.join();
                assert(!memcmp(fb.fBase, expected.data(), expected.size()));
            }
        }
    }
}

static void check_scaled_copy_shares() {
    IOMobileFramebuffer fb = {};
    RowJob job = {};
    job.allDirty = true;
    job.stride = 1344; job.copyStride = 1248; job.sx = 8; job.sy = 5;
    constexpr unsigned rows = 715;
    std::vector<uint8_t> source((job.sy + rows - 1) * job.stride + job.sx * 4 + job.copyStride);
    std::vector<uint8_t> expected(rows * job.copyStride);
    for (size_t i = 0; i < source.size(); ++i) source[i] = (uint8_t)(i % 251);
    job.pixels = source.data(); job.dstBase = slots[0].data();
    for (unsigned y = 0; y < rows; ++y)
        memcpy(expected.data() + y * job.copyStride, source.data() + (job.sy + y) * job.stride + job.sx * 4, job.copyStride);
    for (unsigned pieces : {1u, 2u, 7u, 44u}) {
        memset(job.dstBase, 0xcd, expected.size());
        std::vector<std::thread> workers;
        for (unsigned i = 0; i < pieces; ++i) workers.emplace_back([&, i] {
            fb.copyDpuRows(&job, rows * i / pieces, rows * (i + 1) / pieces);
        });
        for (auto &worker : workers) worker.join();
        assert(!memcmp(job.dstBase, expected.data(), expected.size()));
    }
}

static void check_mix_shares() {
    // A cropped, padded source ending on its last visible pixel. Each
    // worker must be independent even if the last one finishes first.
    constexpr unsigned pitch = 1280, rows = 715, chroma = 357;
    std::vector<uint8_t> y(pitch * (rows + 2)), uv(pitch * (chroma + 1));
    std::vector<uint8_t> ui((height - 1) * 5120 + width * 4);
    for (auto *plane : {&y, &uv, &ui}) {
        for (size_t i = 0; i < plane->size(); ++i) (*plane)[i] = (uint8_t)(i % 251);
    }
    fb_yuv420_plane_view view = {y.data(), uv.data(), pitch, rows + 2, pitch, pitch / 2, chroma + 1, pitch, false, 1};
    mixBoot();
    assert(dpu_mix_init());
    YuvJob job;
    assert(fbPrepareYuv420(job, flip_target(nullptr), width, height, width * 4, &view,
        8, 2, width, rows, 0, 354, width, 354 + rows, ui.data(), 5120));
    assert(dpu_mix_plan(job) && !dpuMix.prepared);
    for (unsigned shares : {1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 44u}) {
        job.dstRowBytes = shares % 2 ? width * 4 : 5120;
        size_t dstBytes = job.dstRowBytes * height;
        memset(job.dstBase, 0xff, dstBytes);
        memset(job.nv12, 0xff, MIX_VIDEO_BYTES);
        for (unsigned i = shares; i > 0; i--) {
            fbDrawYuvShare(&job, i - 1, shares);
            if (i > 1) {
                assert(job.dstBase[(height * (i - 1) / shares) * job.dstRowBytes - 1] == 0xff);
                assert(job.nv12[(rows * (i - 1) / shares - 1) * pitch] == 0xff);
            }
        }
        for (unsigned i = 0; i < height; i++)
            assert(!memcmp(job.dstBase + i * job.dstRowBytes, ui.data() + i * 5120, width * 4));
        if (job.dstRowBytes == 5120) assert(job.dstBase[dstBytes - 1] == 0xff);
        for (unsigned i = 0; i < rows + 1; i++) {
            auto dst = job.nv12 + i * pitch;
            assert(!memcmp(dst, y.data() + (2 + (i < rows ? i : rows - 1)) * pitch + 8, width));
            assert(dst[width] == 0xff);
        }
        for (unsigned i = 0; i < chroma + 1; i++) {
            auto dst = job.nv12 + (rows + 1 + i) * pitch;
            assert(!memcmp(dst, uv.data() + (1 + (i < chroma ? i : chroma - 1)) * pitch + 8, width));
            assert(dst[width] == 0xff);
        }
        std::vector<uint8_t> expectedUi(job.dstBase, job.dstBase + dstBytes);
        std::vector<uint8_t> expectedVideo(job.nv12, job.nv12 + MIX_VIDEO_BYTES);
        memset(job.dstBase, 0xff, dstBytes);
        memset(job.nv12, 0xff, MIX_VIDEO_BYTES);
        std::vector<std::thread> workers;
        for (unsigned share = 0; share < shares; share++) {
            workers.emplace_back([&job, share, shares] { fbDrawYuvShare(&job, share, shares); });
        }
        for (auto &worker : workers) worker.join();
        assert(!memcmp(job.dstBase, expectedUi.data(), dstBytes));
        assert(!memcmp(job.nv12, expectedVideo.data(), MIX_VIDEO_BYTES));
        assert(!dpuMix.prepared && !flip.pending);
        job.overlay = nullptr;
        memset(job.nv12, 0xff, MIX_VIDEO_BYTES);
        workers.clear();
        for (unsigned share = 0; share < shares; share++) {
            workers.emplace_back([&job, share, shares] { fbDrawYuvShare(&job, share, shares); });
        }
        for (auto &worker : workers) worker.join();
        assert(!memcmp(job.nv12, expectedVideo.data(), MIX_VIDEO_BYTES));
        job.overlay = ui.data();
    }
}

static void start_shared_scanout() {
    mixBoot();
    flip = {};
    flip_wr(FLIP_CTL(0) + FLIP_CTL_INTF_ACTIVE, 2);
    release_after = 1;
    flip_start(FLIP_SPLASH_PHYS, slots[0].data(), bytes, height, true);
    assert(flip.ready && dpuMix.capable && mapped == 1);
}

static void check_shared_scanout(YuvJob job) {
    const uint64_t b = FLIP_SPLASH_PHYS + 2 * MIX_VIDEO_BYTES, c = b + 2 * MIX_VIDEO_BYTES;
    occupied = c - PAGE_SIZE;
    start_shared_scanout();
    assert(!flip.va[2] && flip.slot_bytes == bytes && flip_target(nullptr, true) == flip.va[1]);
    occupied = 0;
    reject_extended_b = true;
    start_shared_scanout();
    assert(!flip.va[2] && flip.slot_bytes == bytes && flip_target(nullptr, true) == flip.va[1]);
    reject_extended_b = false;
    flip_wr(mix_dma(1) + FLIP_SSPP_SRC0_ADDR, c - 64);
    assert(!mix_second_available(b, bytes));
    flip_wr(mix_dma(1) + FLIP_SSPP_SRC0_ADDR, 0);
    assert(mix_second_available(b, bytes));
    start_shared_scanout();
    assert(flip.va[2] == dpuMix.video && flip.slot_bytes == 2 * MIX_VIDEO_BYTES);
    for (unsigned i = 1; i <= 5; ++i) {
        unsigned polls = waits;
        auto *dst = flip_target(nullptr, true);
        assert(dst == slots[i % 3].data() && waits == polls);
        job.dstBase = dst;
        assert(!dpu_mix_plan(job));
        dst[0] = i;
        flip_whole();
        if (i > 1) {
            assert(flip.pending && flip.pending_swap == i - 1);
            assert(slots[(i - 1) % 3][0] == i - 1);
            latch();
            assert(flip_finish_prepare());
        }
        flip_present(i);
    }
    // C is pending and B is still live. Neither can be used for NV12 yet.
    uint32_t seq[] = {3, 4, 5};
    assert(!flip_target(nullptr, false, seq) && flip.shown == 2 && flip.pa[1] == b);
    assert(seq[1] == 4 && seq[2] == 5);
    latch();
    unsigned before = writes;
    job.dstBase = flip_target(nullptr, false, seq);
    assert(seq[0] == 3 && seq[1] == 5 && seq[2] == 4);
    assert(job.dstBase == slots[0].data() && flip.pa[1] == c && flip.pa[2] == b);
    assert(published == c && writes == before && dpuMix.video == slots[1].data());
    assert(dpu_mix_prepare(job) && slots[2][0] == 5);
    flip_present(6);
    assert(dpuMix.active && flip_rd(FLIP_MDP + flipPipe[0].base + FLIP_SSPP_SRC0_ADDR) == b);
    assert(!flip_target(nullptr, true) && flip.pending_swap == 6);
    latch();
    job.dstBase = flip_target(nullptr);
    job.dstRowBytes = FLIP_ACE6_PITCH;
    assert(job.dstBase == slots[2].data() && dpu_mix_prepare(job));
    flip_present(7);
    assert(flip_rd(mix_dma(1) + FLIP_SSPP_YSTRIDE0) == FLIP_ACE6_PITCH);
    assert(flip_rd(FLIP_MDP + flipPipe[0].base + FLIP_SSPP_SRC0_ADDR) == b + MIX_VIDEO_BYTES);
    latch();
    assert(flip_target(nullptr, true) == slots[0].data());
    flip_whole();
    flip_present(8);
    // The old mixed frame owns both offscreen regions until CTL retires.
    assert(!dpuMix.active && !flip_target(nullptr, true) && flip.pending_swap == 8);
    latch();
    assert(flip_target(nullptr, true) == slots[2].data());
    flip_whole();
    flip_present(9);
    assert(flip_target(nullptr, true) == slots[1].data());
    flip_whole();
    assert(!flip_finish_prepare() && flip.pending_swap == 9 && flip.shown == 1);
    latch();
    release_after = waits + 1;
    assert(MiniIOMobileFramebufferQuiesce() && !flip.ready && flip.shown == 0);
    for (unsigned y = 0; y < height; y++)
        assert(!memcmp(slots[0].data() + y * width * 4, slots[2].data() + y * FLIP_ACE6_PITCH, width * 4));

    start_shared_scanout();
    for (unsigned i = 1; i <= 2; ++i) {
        auto *dst = flip_target(nullptr, true);
        memset(dst, i, FLIP_ACE6_PITCH * height);
        flip_whole();
        flip_present(i);
        assert(flip_rd(FLIP_MDP + flipPipe[1].base + FLIP_SSPP_YSTRIDE0) == FLIP_ACE6_PITCH);
        latch();
        assert(flip_retire(0));
    }
    assert(flip.shown == 2 && published == c);
    release_after = waits + 1;
    assert(MiniIOMobileFramebufferQuiesce() && !flip.ready && flip.shown == 0);
    assert(slots[0][0] == 2 && slots[0][bytes - 1] == 2);

    // A non-video two-slot draw can leave the next cyclic target live.
    start_shared_scanout();
    for (unsigned i = 1; i <= 2; ++i) {
        assert(flip_target(nullptr) == slots[i % 2].data());
        flip_whole();
        flip_present(i);
        if (i == 1) latch();
    }
    assert(!flip_target(nullptr, true) && flip.pending_swap == 2);
    latch();
    assert(flip_target(nullptr, true) == slots[1].data());
    release_after = waits + 1;
    MiniIOMobileFramebufferPowerOff();
    assert(!flip.ready && slots[2][0] == 0 && slots[2][bytes - 1] == 0);
}

static void check_mix() {
    for (unsigned mode : {1u, 3u, 4u, 6u}) {
        mixBoot(mode);
        unsigned before = writes;
        assert(!dpu_mix_init() && writes == before && !mapped);
    }
    for (auto off : {FLIP_LM(1), FLIP_CTL(1) + MIX_PIPE_ACTIVE, FLIP_CTL(0) + FLIP_CTL_FETCH_ACTIVE,
                     FLIP_LM(1) + DIM_LM_STAGE(6) + DIM_STAGE_SRC_SEL,
                     FLIP_MDP + flipPipe[1].base + FLIP_SSPP_OUT_XY, mix_dma(0) + 0x170}) {
        mixBoot();
        flip_wr(off, 1);
        unsigned before = writes;
        assert(!dpu_mix_init() && writes == before && !mapped);
    }
    mixBoot(0);
    flip_wr(mix_dma(0) + FLIP_SSPP_YSTRIDE0, 64);
    assert(dpu_mix_init() && dpu_mix_handback());
    mixBoot();
    occupied = 0xfe400000 + 2 * MIX_VIDEO_BYTES - PAGE_SIZE;
    assert(!dpu_mix_init() && !mapped);
    occupied = 0;
    std::vector<uint32_t> initial(regs, regs + sizeof(regs) / 4);
    assert(dpu_mix_init() && mapped == 1);
    const unsigned w = 1280, h = 720, top = 200, band = 715;
    std::vector<uint8_t> y(w * h, 235), uv(w * h / 2, 128);
    std::vector<uint32_t> ui(1280 * (height - 1) + width, 0);
    ui[top * 1280 + 636] = 0x80000080;
    ui[top * 1280 + 637] = 0xff003344;
    ui.back() = 0xff121212;
    fb_yuv420_plane_view view = {y.data(), uv.data(), w, h, w, w / 2, h / 2, w, false, 1};
    YuvJob job;
    assert(fbPrepareYuv420(job, flip_target(nullptr), width, height, width * 4, &view,
        0, 0, w, h, 0, top, width, top + band, (const uint8_t *)ui.data(), 5120));
    unsigned before = writes;
    YuvJob bad = job;
    bad.sx = 1;
    assert(!dpu_mix_prepare(bad));
    bad = job;
    bad.sw = 1278;
    assert(!dpu_mix_prepare(bad));
    bad = job;
    bad.sw = 4096;
    bad.sh = 2048;
    assert(!dpu_mix_prepare(bad));
    bad = job;
    bad.py0 = -1;
    assert(!dpu_mix_prepare(bad));
    view.uvW--;
    assert(!dpu_mix_prepare(job));
    view.uvW++;
    assert(!dpuMix.prepared && !flip.drew && writes == before);
    assert(dpu_mix_prepare(job) && writes == before);
    assert(slots[1][top * width * 4] == 0 && slots[1][bytes - 1] == 255);
    assert(slots[2][MIX_VIDEO_BYTES + w * h - 1] == 235 && slots[2][MIX_VIDEO_BYTES + w * h] == 128);
    flip_present(101);
    assert(flip.pending && dpuMix.active && !dpuMix.prepared && flip.shown == 1);
    assert(flip_rd(FLIP_CTL(0) + FLIP_CTL_FLUSH) == (0x20003 | 0x1800 | 0xc0));
    assert(flip_rd(FLIP_CTL(0) + MIX_PIPE_ACTIVE) == 0x30003);
    assert(flip_rd(FLIP_CTL(0) + FLIP_CTL_FETCH_ACTIVE) == 0x30003);
    for (unsigned p = 0; p < 2; ++p) {
        auto b = FLIP_MDP + flipPipe[p].base, q = b + FLIP_QSEED3_OFFSET;
        assert(flip_rd(b + FLIP_SSPP_SRC_FORMAT) == 0x192923f);
        assert(flip_rd(b + FLIP_SSPP_SRC0_ADDR) == 0xfeb00000);
        assert(flip_rd(b + MIX_SSPP_ADDR1) == 0xfeb00000 + w * h);
        assert(flip_rd(b + FLIP_SSPP_YSTRIDE0) == w * 0x10001);
        assert(flip_rd(b + FLIP_SSPP_SRC_XY) == p * 640);
        assert(flip_rd(b + FLIP_SSPP_OUT_XY) == (top << 16 | p * 636));
        assert(flip_rd(q + FLIP_QSEED3_SRC_SIZE_UV) == (360u << 16 | 320));
        assert(flip_rd(q + FLIP_QSEED3_DST_SIZE) == (band << 16 | 636));
        assert(flip_rd(b + MIX_CSC) == 3 && flip_rd(b + MIX_CSC + 4) == 596);
        assert(flip_rd(b + MIX_CSC + 8) == (596u << 16 | 918));
        assert(flip_rd(mix_dma(p) + FLIP_SSPP_SRC0_ADDR) == flip.pa[1]);
        assert(flip_rd(mix_dma(p) + FLIP_SSPP_SRC_XY) == p * 636);
        auto stage = FLIP_LM(p) + DIM_LM_STAGE(6);
        assert(flip_rd(stage + DIM_STAGE_SRC_SEL) == 0x100);
        assert(flip_rd(stage + DIM_STAGE_OP) == 0x40000600);
    }
    assert(!flip_target(nullptr) && !dpu_mix_prepare(job) && flip.pending_swap == 101);
    flip_point(flip.shown);
    assert(flip_rd(FLIP_MDP + flipPipe[0].base + FLIP_SSPP_SRC0_ADDR) == 0xfeb00000);
    latch();
    assert(flip_retire(0));
    assert(dpu_mix_sample(0, top - 1, 0) == 0);
    assert(dpu_mix_sample(635, top, 0) == 0xffffffff);
    assert(dpu_mix_sample(636, top, ui[top * 1280 + 636]) == 0xff7f7fff);
    assert(dpu_mix_sample(637, top, ui[top * 1280 + 637]) == 0xff003344);
    assert(dpu_mix_sample(0, top + band, 0) == 0);
    IOLock captureLock = 0;
    desktopCaptureLock = &captureLock;
    MiniIOSurface *surfaces[4] = {};
    DesktopSurfaceStamp stamps[4] = {};
    captureDesktopFrame(flip.va[1], width, height, width * 4, 101, 6, 2, 6, false, 0, 0, surfaces, stamps);
    const auto &capture = desktopCaptureFrames[(desktopCaptureSequence - 1) % DesktopCaptureSlots];
    assert(!capture.pixels[0] && capture.pixels[10 * 64] == 0xffff);
    desktopCaptureLock = nullptr;
    IOMobileFramebuffer fb = {};
    std::vector<uint8_t> image((width / REC_STEP) * (height / REC_STEP) * 3);
    fb.recordScanout(image.data(), width / REC_STEP, height / REC_STEP);
    assert(!image[0] && image[70 * width] == 255);
    job.dstBase = flip_target(nullptr);
    before = writes;
    assert(dpu_mix_prepare(job));
    flip_present(102);
    assert(flip.shown == 0 && writes == before + 7); // six addresses, one CTL flush
    latch();
    assert(flip_retire(0));
    job.dstBase = flip_target(nullptr);
    view.fullRange = true;
    view.matrix = 6;
    assert(dpu_mix_prepare(job));
    flip_present(103);
    assert(flip_rd(FLIP_MDP + flipPipe[1].base + MIX_CSC + 4) == 512);
    latch();
    assert(flip_retire(0));
    flip_whole();
    flip_present(104);
    latch();
    assert(flip_retire(0) && !dpuMix.active);
    initial[(FLIP_INTF(1) + FLIP_INTF_FRAME_COUNT) / 4] = frame;
    assert(!memcmp(initial.data(), regs, sizeof(regs)));
    assert(dpu_mix_handback());
    flip_wr(FLIP_MDP + flipPipe[1].base + MIX_CSC, 0);
    assert(!dpu_mix_handback());
    flip_wr(FLIP_MDP + flipPipe[1].base + MIX_CSC, 2);
    job.dstBase = flip_target(nullptr);
    assert(dpu_mix_prepare(job));
    flip_present(105);
    latch();
    release_after = waits + 1;
    assert(MiniIOMobileFramebufferQuiesce());
    assert(!dpuMix.active && slots[0][top * width * 4] == 235);
    assert(slots[0][(top * width + 637) * 4] == 0x44);
    mixBoot();
    assert(dpu_mix_init());
    job.dstBase = flip_target(nullptr);
    assert(dpu_mix_prepare(job));
    flip_present(106);
    MiniIOMobileFramebufferPowerOff();
    assert(flip.ready && dpuMix.active && dpuMix.video[MIX_VIDEO_BYTES] == 235);
    latch();
    release_after = waits + 1;
    MiniIOMobileFramebufferPowerOff();
    assert(!flip.ready && !dpuMix.active && !dpuMix.video[MIX_VIDEO_BYTES]);
    check_shared_scanout(job);
}

/* iris-layer-trace-01: Safari sends a cropped 715-row source, then
 * updates only layer 1 while layer 2 is still visible. */
static void check_partial_video(unsigned chromaRows) {
    mixBoot();
    assert(dpu_mix_init());
    constexpr unsigned rows = 715, top = 354, pitch = 1280;
    constexpr unsigned yBytes = width * rows;
    std::vector<uint8_t> nv12(yBytes + width * chromaRows, 128);
    memset(nv12.data(), 16, yBytes);
    memset(nv12.data() + yBytes - width, 235, width);
    std::vector<uint32_t> bgra(width * height, 0);
    MiniIOSurface &ui = pool[1], &video = pool[2];
    ui.sid = 1;
    ui.kpixels = (uint8_t *)bgra.data();
    ui.info = {width, height, width * 4, 4, 0, FLIP_FOURCC_BGRA, 0, bytes};
    video.sid = 2;
    video.kpixels = nv12.data();
    video.info = {width, rows, width, 1, 2, FOURCC('4','2','0','v'), 0, nv12.size()};
    video.planes[0] = {width, rows, width, 1, 0};
    video.planes[1] = {width / 2, chromaRows, width, 2, yBytes};
    MiniFramebufferLayer layers[4] = {};
    IOMobileFramebuffer fb = {};
    fb.fSingleLayer = false;
    fb.fThreads = 2;
    fb.fHelpersStarted = 1;
    uint32_t columns[width];
    fb.fColumn = columns;
    auto present = [&](unsigned id, uint32_t mask, uint32_t clear, bool allow) {
        uint8_t bytesIn[0x588] = {};
        uint8_t *swap = bytesIn + 0x48;
        memcpy(swap + SWAP_LAYERS_SET, &mask, 4);
        memcpy(swap + SWAP_LAYERS_CLEARED, &clear, 4);
        for (unsigned i : {1u, 2u}) {
            if (!(mask & (1u << i))) continue;
            uint32_t rect[] = {0, 0, width, i == 1 ? height : rows};
            memcpy(swap + SWAP_SURFACE(i), &i, 4);
            memcpy(swap + SWAP_SOURCE(i), rect, sizeof(rect));
            if (i == 2) rect[1] = top;
            memcpy(swap + SWAP_DEST(i), rect, sizeof(rect));
        }
        assert(miniFramebufferSwapPayload(bytesIn, sizeof(bytesIn)) == swap);
        MiniIOSurface *queued[4] = {}, *recorded = nullptr;
        assert(resolveSwapLayers(layers, swap, queued));
        uint32_t drawn = 0;
        bool black = false;
        RowTiming timing = {};
        fb.fBase = flip_target(nullptr);
        fb.showLayers(swap, queued, mask, false, &drawn, &recorded, &black, &timing, allow);
        assert(!black && drawn == ((clear & 4) ? 2u : 6u));
        if (drawn == 6) {
            assert(timing.band == rows && !strcmp(timing.mode, allow ? "blend_dpu" : "blend_helper"));
            assert(timing.path == (allow ? RowTiming::Video : RowTiming::Unmeasured));
            if (allow) {
                assert(timing.stagedBytes == bytes + 1280u * (716 + 358) && timing.matchedPitch);
                assert(timing.dpuPixels == width * rows && !timing.cpuPixels);
            }
        }
        flip_present(id);
        assert(dpuMix.active == (drawn == 6 && allow));
        for (auto *s : queued) MiniIOSurfaceDrop(s);
        latch();
        assert(flip_retire(0));
    };
    present(1, 7, 1, true);
    auto b = FLIP_MDP + flipPipe[0].base;
    assert(flip_rd(b + FLIP_SSPP_SRC_SIZE) == (716u << 16 | 636));
    assert(flip_rd(b + FLIP_SSPP_OUT_SIZE) == (715u << 16 | 636));
    assert(flip_rd(b + FLIP_QSEED3_OFFSET + FLIP_QSEED3_PHASE_STEP_Y_V) == 1u << 21);
    assert(flip_rd(b + MIX_SSPP_ADDR1) == 0xfeb00000 + pitch * 716);
    assert(dpuMix.video[MIX_VIDEO_BYTES + pitch * 715] == 235);
    bgra[top * width] = 0xff102030;
    present(2, 2, 0, true);
    assert(video.refs == 1 && dpu_mix_sample(0, top + rows - 1, 0) == 0xffffffff);
    assert(slots[0][top * width * 4] == 0x30);
    present(3, 4, 0, false);
    assert(slots[1][(top + rows - 1) * width * 4] == 255);
    present(4, 4, 0, true);
    present(5, 2, 4, true);
    assert(!video.refs && flip_rd(FLIP_CTL(0) + MIX_PIPE_ACTIVE) == MIX_VIG_PAIR);
    MiniIOSurfaceDrop(layers[1].surface);
    assert(!ui.refs);
}

static void check_short_video() {
    boot();
    constexpr unsigned rows = 64, top = 93, left = 3, span = width - 8;
    std::vector<uint8_t> nv12(width * rows * 3 / 2, 128);
    memset(nv12.data(), 235, width * rows);
    MiniIOSurface video = {}, ui = {};
    video.kpixels = nv12.data();
    video.info = {width, rows, width, 1, 2, FOURCC('4','2','0','v'), 0, nv12.size()};
    video.planes[0] = {width, rows, width, 1, 0};
    video.planes[1] = {width / 2, rows / 2, width, 2, width * rows};
    std::vector<uint32_t> bgra(width * height, 0xffab3210);
    for (unsigned y = top; y < top + rows; ++y)
        memset(&bgra[y * width + left], 0, span * 4);
    ui.kpixels = (uint8_t *)bgra.data();
    ui.info = {width, height, width * 4, 4, 0, FLIP_FOURCC_BGRA, 0, bytes};
    const int32_t src[] = {0, 0, span, rows}, dst[] = {left, top, span, rows};
    IOMobileFramebuffer fb = {};
    fb.fThreads = 2;
    fb.fHelpersStarted = 1;
    fb.fBase = slots[0].data();
    for (int mode : {0, 1, 2}) {
        memset(fb.fBase, 0xcd, bytes);
        RowTiming timing = {};
        if (mode == 1) {
            fb.fThreads = 1;
            assert(fb.drawYuvLayer(&video, src, dst, true, nullptr, &timing, false));
            fb.fThreads = 2;
            timing = {};
            memset(fb.fBase, 0xcd, bytes);
        }
        assert(fb.drawYuvLayer(&video, src, dst, mode != 0, mode == 2 ? &ui : nullptr, &timing, false));
        const char *expected = mode == 0 ? "yuv_inline" : mode == 1 ? "yuv_helper" : "blend_helper";
        assert(timing.band == rows && !strcmp(timing.mode, expected));
        uint32_t outside = mode == 0 ? 0xcdcdcdcd : mode == 1 ? 0 : 0xffab3210;
        for (unsigned i = 0; i < width * height; i++) {
            assert(((uint32_t *)fb.fBase)[i] == (bgra[i] ? outside : 0xffffffff));
        }
    }
    puts("short video, existing underlay, clear margins and full-panel UI worker selection passed");
}

static void check_fullscreen_video_uses_vig_pair() {
    start_shared_scanout();
    assert(flip.ready && dpuMix.capable);
    const size_t yBytes = (size_t)width * height;
    std::vector<uint8_t> nv12(yBytes + yBytes / 2, 128);
    uint8_t metadata[0x70] = {};
    metadata[0x6e] = 6;
    memset(nv12.data(), 235, yBytes);
    MiniIOSurface video = {};
    video.sid = 1;
    video.sharedABI = MINISURF_ABI26;
    video.kpixels = nv12.data();
    video.kbase = metadata;
    video.info = {width, height, width, 1, 2, FOURCC('4','2','0','v'), 0, nv12.size()};
    video.planes[0] = {width, height, width, 1, 0};
    video.planes[1] = {width / 2, height / 2, width, 2, (uint32_t)yBytes};
    MiniIOSurface *surfaces[4] = {};
    surfaces[2] = &video;

    uint8_t storage[0x588] = {};
    uint8_t *swap = storage + 0x48;
    uint32_t layer = 1u << 2;
    uint32_t sid = video.sid;
    int32_t rect[] = {0, 0, (int32_t)width, (int32_t)height};
    memcpy(swap + SWAP_LAYERS_SET, &layer, sizeof(layer));
    memcpy(swap + SWAP_SURFACE(2), &sid, sizeof(sid));
    memcpy(swap + SWAP_SOURCE(2), rect, sizeof(rect));
    memcpy(swap + SWAP_DEST(2), rect, sizeof(rect));

    IOMobileFramebuffer fb = {};
    fb.fGraphics = true;
    fb.fSingleLayer = false;
    fb.fThreads = 2;
    fb.fHelpersStarted = 1;
    fb.fRowBytes = flip_native_stride(flip_next_slot(), FLIP_ACE6_ROW_BYTES);
    fb.fBase = flip_target(nullptr);
    memset(fb.fBase, 0x5a, (size_t)fb.fRowBytes * height);
    uint32_t drawn = 0;
    MiniIOSurface *recorded = nullptr;
    bool cleared = false;
    RowTiming timing = {};
    unsigned videoSlot = flip_next_slot();
    fb.showLayers(swap, surfaces, layer, false, &drawn, &recorded, &cleared, &timing, true);

    assert(drawn == layer && !cleared && dpuMix.prepared && !dpuMix.next.overlay);
    assert(!strcmp(timing.mode, "yuv_dpu") && timing.path == RowTiming::Video);
    assert(timing.totalPieces > 1);
    assert(timing.dpuPixels == (uint64_t)width * height && timing.cpuPixels == 0);
    assert(timing.stagedBytes == 1280ull * (height + height / 2));
    assert(fb.fBase[0] == 0x5a && fb.fBase[bytes - 1] == 0x5a);
    assert(dpuMix.video[videoSlot * MIX_VIDEO_BYTES] == 235);

    flip_present(501);
    assert(dpuMix.active);
    assert(flip_rd(FLIP_CTL(0) + MIX_PIPE_ACTIVE) == MIX_VIG_PAIR);
    assert(flip_rd(FLIP_CTL(0) + FLIP_CTL_FETCH_ACTIVE) == MIX_VIG_PAIR);
    assert(flip_rd(FLIP_LM(0) + DIM_LM_STAGE(6) + DIM_STAGE_SRC_SEL) == 0xc0c0);
    assert(dpu_mix_sample(0, 0, 0) == 0xffffffffu);
    latch();
    assert(flip_retire(0));
}

#include "test-dpu-rgb.inc"
#include "test-dpu-video.inc"
int main() {
    for (auto &slot : slots) slot.resize(FLIP_DPU_SCALE_SLOT_BYTES);
    check_yuv_matrix10_dpu_support();
    check_slots();
    check_pitch();
    check_scale();
    check_native();
    check_transformed_rows();
    check_scaled_copy_shares();
    check_mix_shares();
    check_mix();
    check_pending_video();
    check_rgb_mix();
    check_short_video();
    check_fullscreen_video_uses_vig_pair();
    check_partial_video(357);
    check_partial_video(358);
    check_producer();
    puts("DPU A/B/C, timeout, NV12 scanout and mixing, handback, QSEED seams, capture and native rows passed");
}
'''


def main():
    package = runpy.run_path(str(HERE / 'package.py'))
    args = package['GPU_ARGS']
    flags = package['dpu_arguments']
    markers = b'fb dpu: slots= fb_dpu_scale fb dpu: mix= blend_dpu'
    # The resident Wi-Fi profile has only two command-line bytes left.
    # Use the tested kernel default unless a profile explicitly selects two.
    for mode in (None, 'mix', 'scale', 'triple'):
        words = flags(args, mode, markers).split()
        assert [arg for arg in words if arg.startswith('fb_queue=')] in ([], ['fb_queue=2'])
    assert flags(args, None, markers) == args
    assert 'fb_flip=3' in flags(args, 'triple', markers).split()
    assert 'fb_flip=4' in flags(args, 'mix', markers).split()
    for cmd, kernel in ((args, b'fb dpu: slots='), (args.replace('fb_rows=0', 'fb_rows=1'), markers)):
        try:
            flags(cmd, 'mix', kernel)
        except ValueError:
            continue
        raise AssertionError('unsafe mixing profile accepted')
    assert 'fb_dpu_scale=1' in flags(args, 'scale', markers).split()
    try:
        flags(args.replace('fb_rows=0', 'fb_rows=1'), 'triple', markers)
    except ValueError:
        pass
    else:
        raise AssertionError('three slots accepted two-slot dirty tracking')
    code = ''.join((head, section(flip, '#define FLIP_MDSS_PHYS', 'static inline uint32_t\nflip_rd'),
                    mmio, section(flip, 'static void\nflip_note_taken', 'static bool flip_resume_probe_locked'),
                    section(dim, '#define DIM_LMS', 'static struct {'),
                    '#include "MiniFramebufferDpuMix.inc"\n',
                    section(yuv, '/* Crop into', 'static inline uint32_t\nfbSurfaceYCbCrMatrix'),
                    section(flip, 'static void\nflip_map_third', 'static uint64_t panelScanEdge'),
                    section(rows, 'static inline int64_t\nsample_at', 'static uint32_t\nfb_clock_mhz'),
                    section(rows, '#define DRAW_MIN_PARALLEL_ROWS', 'void\nIOMobileFramebuffer::hashRows'),
                    section(presenter, 'struct RowTiming {', 'class IOMobileFramebuffer :'), shims,
                    section(yuv, 'static inline uint32_t\nfbSurfaceYCbCrMatrix', '#endif /* !MINI_FB_YUV_HOST_TEST'),
                    section(pacing, 'static void\nreserveDisplayReads', 'static uint32_t shownDrawn'),
                    section(presenter, 'IOReturn\nIOMobileFramebuffer::present(', '/*\n * A latch as'),
                    section(presenter, 'void\nIOMobileFramebuffer::failDisplaySwap', 'bool\nIOMobileFramebuffer::show('),
                    section(flip, 'extern "C" bool\nMiniIOMobileFramebufferQuiesce', '/*\n * A picture from inside'),
                    section(rows, 'void\nIOMobileFramebuffer::drawRows', '/*\n * The resting island'),
                    section(rows, 'void\nIOMobileFramebuffer::copyDpuRows', 'void\nIOMobileFramebuffer::drawShare'),
                    section(record, 'void\nIOMobileFramebuffer::recordScanout', '/*\n * swap == NULL'), checks))
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / 'dpu'
        subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-pthread', '-Wall', '-Werror', '-Wno-unused-function',
                        '-O2', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-no-pie',
                        '-I', FB, '-I', HERE, '-x', 'c++', '-', '-o', exe], input=code, text=True, check=True)
        subprocess.run([exe], check=True, cwd=tmp)


if __name__ == '__main__':
    main()
