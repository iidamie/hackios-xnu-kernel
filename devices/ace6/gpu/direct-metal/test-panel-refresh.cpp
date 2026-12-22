#include <cassert>
#include "MiniFramebufferScanTiming.h"

int main()
{
    const PanelScanSample a{486198394, 486230352, 25324494ull * 1000, 2685};
    const uint64_t span = 3 * 159047;
    const PanelScanSample b{a.timestamp + span, a.counter + span, a.mach_ns + 24851093, a.frame + 3};
    assert(panelScanPeriodNs(a, b) == 8283697);
    assert(panelRefreshInterval(8283697) == 35578207);
    assert(panelEventNs(a) == a.mach_ns - 31958ull * 1000000000 / kPanelCounterHz);
    assert(panelNextVSync(10000, 0, 1000, 9090) == 10090);
    assert(panelNextVSync(10000, 0, 1000, 9010) == 11010);
    assert(panelNextVSync(10000, 9900, 1000, 9200) == 11200);
    assert(panelNextVSync(10000, 9900, 1000, 1200) == 10900);
    assert(panelNextVSync(10000, 9900, 1000, 10001) == 10900);

    PanelScanSample first = a, last = b;
    first.frame = UINT32_MAX - 1;
    last.frame = 1;
    first.timestamp = kPanelCounterMask - 150000;
    first.counter = (first.timestamp + 40000) & kPanelCounterMask;
    last.timestamp = (first.timestamp + span) & kPanelCounterMask;
    last.counter = (first.counter + span) & kPanelCounterMask;
    assert(panelScanPeriodNs(first, last) == panelScanPeriodNs(a, b));

    last = b;
    last.timestamp = a.timestamp;
    assert(!panelScanPeriodNs(a, last));
    last = b;
    last.counter = last.timestamp - 1;
    assert(!panelEventNs(last));
    assert(!panelScanPeriodNs(a, last));
    last = b;
    last.counter = (last.counter - a.counter) * 5 / 4 + a.counter;
    assert(!panelScanPeriodNs(a, last));
    last = b;
    last.frame = a.frame;
    assert(!panelScanPeriodNs(a, last));
    last = b;
    last.frame = a.frame + 2;
    assert(!panelScanPeriodNs(a, last));
    last = b;
    last.mach_ns = a.mach_ns + 200000000;
    assert(!panelScanPeriodNs(a, last));
}
