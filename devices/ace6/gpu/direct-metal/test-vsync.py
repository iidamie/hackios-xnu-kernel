#!/usr/bin/env python3
"""Run the PLQ110 VSync registration and timer methods against a deterministic clock."""
from pathlib import Path
import os
import subprocess
import tempfile

source = (Path(__file__).resolve().parents[4] / 'xnu26/files/iokit/Kernel/MiniFramebufferUserClient.inc').read_text()
methods = source[source.index('IOReturn\nIOMobileFramebufferUserClient::registerNotificationPort'):
                 source.index('void\nIOMobileFramebufferUserClient::vsyncFired')]
methods += source[source.index('void\nIOMobileFramebufferUserClient::armVSync'):
                  source.index('IOReturn\nIOMobileFramebufferUserClient::externalMethod')]
fixture = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include "MiniFramebufferScanTiming.h"
static uint64_t panelScanEdge, panelScanPeriod;
using IOReturn = int;
using mach_port_t = void *;
using UInt32 = uint32_t;
using io_user_reference_t = uint64_t;
using OSAsyncReference64 = uint64_t[8];
constexpr int kFBNotifyTypes = 6, kFBNotifyVSync = 5;
constexpr int kIOReturnBadArgument = 1, kIOReturnSuccess = 0, kIOUserNotifyOptionCanDrop = 1;
constexpr uint64_t NSEC_PER_SEC = 1000000000;
static uint64_t clockTicks, deadline, sent, count, gFBVSyncNotifications, gFBVSyncMissed;
static unsigned hz, armed, releases;
static bool locked, full;
static bool gTouchLat = true;
static unsigned reports;
static uint64_t micros(uint64_t ticks) { return ticks / 1000; }
static void annibale_tl(const char *, ...) { assert(!locked); reports++; }
static void IOLog(const char *, ...) {}
static uint64_t mach_absolute_time() { return clockTicks; }
static unsigned refreshHz() { return hz; }
static void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *out) { *out = ns; }
static void thread_call_enter_delayed(int, uint64_t at) { assert(locked); deadline = at; armed++; }
static void IOLockLock(int) { assert(!locked); locked = true; }
static void IOLockUnlock(int) { assert(locked); locked = false; }
static void releaseNotificationPort(void *) { assert(!locked); releases++; }
static void setAsyncReference64(OSAsyncReference64, void *port, uint64_t cb, uint64_t, int) {
    assert(locked && port && cb);
}
static int sendAsyncResult64WithOptions(OSAsyncReference64, int, uint64_t *args, int n, int flags) {
    assert(locked && n == 6 && flags == kIOUserNotifyOptionCanDrop);
    assert(args[0] == args[2] && args[1] == args[3]);
    sent = args[0] | (args[1] << 32);
    count = args[4] | (args[5] << 32);
    return full ? 1 : 0;
}
struct IOMobileFramebufferUserClient {
    void *fPorts[6] = {};
    uint64_t fCallbacks[6] = {}, fRefcons[6] = {}, fVSyncCount = 0, fVSyncTime = 0;
    int fLock = 0, fVSyncCall = 0, fTask = 0;
    bool fClosed = false, fVSyncRunning = false;
    IOReturn registerNotificationPort(void *, UInt32, uint64_t);
    void armVSync();
    void vsync();
    void callback(uint64_t value) {
        IOLockLock(fLock);
        fCallbacks[5] = value;
        armVSync();
        IOLockUnlock(fLock);
    }
};
'''
checks = r'''
int main() {
    for (hz = 1; hz <= 240; ++hz) {
        IOMobileFramebufferUserClient c;
        uint64_t period = NSEC_PER_SEC / hz;
        clockTicks = 1ULL << 34;
        armed = releases = 0;
        c.callback(1);
        assert(!armed);
        c.registerNotificationPort(&c, 5, 0);
        c.callback(2);
        assert(armed == 1 && deadline == clockTicks + period);
        uint64_t expected = 0;
        for (unsigned i = 0; i < 500; ++i) {
            uint64_t skipped = i % 13;
            uint64_t due = deadline + skipped * period;
            clockTicks = due + period / 2;
            expected += skipped + 1;
            full = i % 7 == 0;
            uint64_t before = gFBVSyncNotifications;
            uint64_t missedBefore = gFBVSyncMissed;
            reports = 0;
            gTouchLat = i % 3 != 0;
            c.vsync();
            assert(reports == (gTouchLat && (skipped || full || period / 2 >= 2000000)));
            assert(gFBVSyncMissed == missedBefore + skipped);
            assert(sent == due && count == expected && deadline == due + period);
            assert(gFBVSyncNotifications == before + !full);
        }
        c.callback(0);
        c.vsync();
        assert(!c.fVSyncRunning);
        c.registerNotificationPort(&hz, 5, 0);
        assert(releases == 1 && !c.fVSyncRunning);
        c.callback(3);
        assert(c.fVSyncRunning && deadline == clockTicks + period);
        c.fClosed = true;
        c.vsync();
        c.callback(4);
        assert(!c.fVSyncRunning && !locked);
    }
    IOMobileFramebufferUserClient c;
    hz = 120;
    panelScanPeriod = 8284000;
    panelScanEdge = clockTicks - 5000000;
    c.callback(1);
    c.registerNotificationPort(&c, 5, 0);
    assert(deadline == panelScanEdge + panelScanPeriod);
    clockTicks = deadline + 300000;
    panelScanEdge = deadline + 100000;
    c.vsync();
    assert(sent == panelScanEdge - 100000 && deadline == panelScanEdge + panelScanPeriod);
    panelScanEdge = 0;
    clockTicks = deadline + 3 * panelScanPeriod;
    c.vsync();
    assert(sent == clockTicks && count == 5 && deadline == clockTicks + panelScanPeriod);
    puts("VSync registration, scan phase, late callbacks, full ports and shutdown passed");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / 'vsync'
    subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-Wall', '-Werror',
                    '-I', Path(__file__).resolve().parents[4] / 'xnu26/files/iokit/Kernel', '-x', 'c++', '-', '-o', exe],
                   input=fixture + methods + checks, text=True, check=True)
    subprocess.run([exe], check=True)
