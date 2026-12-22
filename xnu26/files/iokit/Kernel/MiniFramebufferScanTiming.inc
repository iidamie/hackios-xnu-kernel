/* The AA605 is driven by DPU INTF1 in command mode. Use the timestamp
 * path from OnePlus SM8750 sde_hw_intf_get_vsync_timestamp(), with the
 * register and clock contract verified on PLQ110. */
#include "MiniFramebufferScanTiming.h"

static TUNABLE(uint32_t, gScanCalibrate, "fb_scan", 1);
static constexpr uint32_t kScanTimestampCtrl = 0x210;
static constexpr uint32_t kScanTimestampLow = 0x214;
static constexpr uint32_t kScanTimestampHigh = 0x218;
static uint64_t panelScanPeriod;  /* Mach ticks, fixed before service registration */

static bool
readPanelScanSample(PanelScanSample &sample)
{
	if (!flip.ready || !flip.mdss || !flip.dispcc || flip.intf != 1 ||
	    __atomic_load_n(&flip.probe_auto, __ATOMIC_ACQUIRE) || panel_power_holds_scanout()) return false;
	const volatile uint32_t *clocks = (const volatile uint32_t *)flip.dispcc;
	if (!(clocks[FLIP_DISP_GDSCR / 4] >> 31) ||
	    (clocks[FLIP_DISP_AHB_CBCR / 4] | clocks[FLIP_DISP_MDP_CBCR / 4]) >> 31) return false;
	const uint32_t base = FLIP_INTF(1);
	if (!(flip_rd(base + kScanTimestampCtrl) & 1u)) return false;
	uint32_t frame = flip_rd(base + FLIP_INTF_FRAME_COUNT);
	uint32_t hi = flip_rd(base + kScanTimestampHigh);
	uint32_t lo = flip_rd(base + kScanTimestampLow);
	if (hi != flip_rd(base + kScanTimestampHigh)) return false;
	uint64_t before = mach_absolute_time();
	uint64_t counter = __builtin_arm_rsr64("CNTVCT_EL0");
	uint64_t now = mach_absolute_time();
	if (frame != flip_rd(base + FLIP_INTF_FRAME_COUNT) || micros(now - before) > 100) return false;
	sample.timestamp = (static_cast<uint64_t>(hi) << 32) | lo;
	sample.counter = counter;
	sample.frame = frame;
	absolutetime_to_nanoseconds(before + (now - before) / 2, &sample.mach_ns);
	return panelScanSampleValid(sample);
}

/* Only the presenter touches the registers after startup, under the same
 * display lock as CTL retirement. Subscribers consume one atomic snapshot. */
static void
publishPanelEdge(const PanelScanSample &sample)
{
	uint64_t edge;
	nanoseconds_to_absolutetime(panelEventNs(sample), &edge);
	__atomic_store_n(&panelScanEdge, edge, __ATOMIC_RELEASE);
}

static void
observePanelEdge(uint32_t frame)
{
	if (!panelScanPeriod) return;
	PanelScanSample sample;
	if (readPanelScanSample(sample) && sample.frame == frame) publishPanelEdge(sample);
}

/* Before publishing the framebuffer service, while firmware autorefresh
 * runs. Two independent intervals must agree. No polling is added to frame
 * submission or completion. An unavailable sample leaves the nominal mode. */
static uint64_t
probePanelRefreshPeriod(uint32_t told)
{
	if (gScanCalibrate != 1 || told != kPanelNominalHz || refreshHz() != told ||
	    gFlip != 4 || flip.needStart) return 0;
	PanelScanSample a, b, c;
	if (!readPanelScanSample(a)) return 0;
	IOSleep(25);
	if (!readPanelScanSample(b)) return 0;
	IOSleep(25);
	if (!readPanelScanSample(c)) return 0;
	uint64_t first = panelScanPeriodNs(a, b), second = panelScanPeriodNs(b, c);
	if (!first || !second || first > second + 20000 || second > first + 20000) return 0;
	uint64_t period = (first + second) / 2;
	nanoseconds_to_absolutetime(period, &panelScanPeriod);
	publishPanelEdge(c);
	return period;
}
