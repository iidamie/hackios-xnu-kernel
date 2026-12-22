#pragma once

#include <stdint.h>

/* The command-mode INTF timestamp uses the SoC's 19.2 MHz counter, even
 * when XNU exposes mach_absolute_time in a different timebase. */
static constexpr uint64_t kPanelCounterMask = (1ull << 56) - 1;
static constexpr uint64_t kPanelCounterHz = 19200000;
static constexpr uint32_t kPanelNominalHz = 120;

struct PanelScanSample {
	uint64_t timestamp;
	uint64_t counter;
	uint64_t mach_ns;
	uint32_t frame;
};

static inline bool
panelScanSampleValid(const PanelScanSample &sample)
{
	return sample.timestamp != 0 && ((sample.counter - sample.timestamp) & kPanelCounterMask) <=
	    kPanelCounterHz / 80;
}

static inline uint64_t
panelScanPeriodNs(const PanelScanSample &first, const PanelScanSample &last)
{
	uint32_t frames = last.frame - first.frame;
	if (frames < 2 || frames > 8 || !panelScanSampleValid(first) || !panelScanSampleValid(last) ||
	    last.mach_ns <= first.mach_ns) return 0;
	uint64_t elapsed = last.mach_ns - first.mach_ns;
	if (elapsed < 15000000 || elapsed > 100000000) return 0;
	uint64_t measured = (last.counter - first.counter) & kPanelCounterMask;
	uint64_t expected = elapsed * kPanelCounterHz / 1000000000;
	if (measured < expected - expected / 100 || measured > expected + expected / 100) return 0;
	uint64_t span = (last.timestamp - first.timestamp) & kPanelCounterMask;
	if (span > kPanelCounterHz / 10) return 0;
	uint64_t period = span * 1000000000 / (frames * kPanelCounterHz);
	return period * 123 >= 1000000000 && period * 117 <= 1000000000 ? period : 0;
}

/* 32.32 seconds for the IOMFB refresh properties. */
static inline uint64_t
panelRefreshInterval(uint64_t periodNs)
{
	return (periodNs << 32) / 1000000000;
}

/* Convert a recent TE to the Mach domain using the midpoint of the
 * counter read. Bound scheduling noise before using it as a phase anchor. */
static inline uint64_t
panelEventNs(const PanelScanSample &sample)
{
	if (!panelScanSampleValid(sample)) return 0;
	uint64_t age = (sample.counter - sample.timestamp) & kPanelCounterMask;
	uint64_t ageNs = age * 1000000000 / kPanelCounterHz;
	return sample.mach_ns > ageNs ? sample.mach_ns - ageNs : 0;
}

/* As in common's scanNextStart, use a fresh scan edge to steer the next
 * deadline. Preserve the phase of the last scheduled tick when samples
 * expire. A phase change must not emit two ticks for one refresh. */
static inline uint64_t
panelNextVSync(uint64_t now, uint64_t last, uint64_t period, uint64_t edge)
{
	if (!edge || edge > now || now - edge > 8 * period) return (last ? last : now) + period;
	uint64_t earliest = now;
	if (!last) earliest += period / 16;
	else if (last + period / 2 > now) earliest = last + period / 2;
	return earliest + period - (earliest - edge) % period;
}
