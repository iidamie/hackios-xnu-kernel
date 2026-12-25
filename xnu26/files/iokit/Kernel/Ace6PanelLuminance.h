#pragma once

#include <stdint.h>
#include "MiniAce6PanelBacklight.h"

struct Ace6PanelLuminancePoint {
	uint32_t dbv;
	uint32_t millinits;
};

/*
 * PLQ110 AA605 P_7 nominal luminance, from the stock display calibration
 * (20250506). Keep the endpoints of the working DCS range and subdivide
 * at the point of greatest luminance error until a segment is within
 * 0.499 nits and three DBV steps of the stock table in both directions.
 */
static constexpr Ace6PanelLuminancePoint kAce6PanelLuminance[] = {
	{ 8, 2152 }, { 143, 4177 }, { 169, 4274 }, { 195, 4407 },
	{ 245, 4770 }, { 299, 5335 }, { 348, 6017 }, { 396, 6853 },
	{ 445, 7888 }, { 492, 9062 }, { 538, 10390 }, { 592, 12184 },
	{ 645, 14199 }, { 749, 18914 }, { 849, 24433 }, { 952, 31159 },
	{ 1062, 39534 }, { 1166, 48600 }, { 1273, 59101 }, { 1378, 70566 },
	{ 1484, 83306 }, { 1589, 97080 }, { 1695, 112147 }, { 1806, 129175 },
	{ 1918, 147652 }, { 2028, 167068 }, { 2138, 187747 }, { 2246, 209287 },
	{ 2353, 231848 }, { 2462, 256095 }, { 2569, 281156 }, { 2678, 307989 },
	{ 2784, 335367 }, { 2891, 364310 }, { 2999, 394878 }, { 3100, 424715 },
	{ 3206, 457347 }, { 3308, 490034 }, { 3415, 525781 }, { 3515, 560365 },
};
static constexpr unsigned kAce6LastPanelPoint =
    sizeof(kAce6PanelLuminance) / sizeof(kAce6PanelLuminance[0]) - 1;
static_assert(kAce6PanelLuminance[0].dbv == kAce6PanelDbvNormalMin &&
    kAce6PanelLuminance[kAce6LastPanelPoint].dbv == kAce6PanelDbvNormalMax);

static constexpr uint32_t
ace6_panel_luminance_lookup(uint64_t value, uint32_t Ace6PanelLuminancePoint::*input,
    uint32_t Ace6PanelLuminancePoint::*output)
{
	const auto &points = kAce6PanelLuminance;
	unsigned lo = 0, hi = kAce6LastPanelPoint;
	if (value <= points[lo].*input) return points[lo].*output;
	if (value >= points[hi].*input) return points[hi].*output;
	while (hi - lo > 1) {
		unsigned mid = lo + (hi - lo) / 2;
		if (value < points[mid].*input) hi = mid;
		else lo = mid;
	}
	uint32_t width = points[hi].*input - points[lo].*input;
	uint32_t height = points[hi].*output - points[lo].*output;
	return points[lo].*output + ((value - points[lo].*input) * height + width / 2) / width;
}

static constexpr uint32_t
ace6_panel_millinits(uint64_t dbv)
{
	return ace6_panel_luminance_lookup(dbv, &Ace6PanelLuminancePoint::dbv, &Ace6PanelLuminancePoint::millinits);
}

static constexpr uint32_t
ace6_panel_dbv(uint64_t millinits)
{
	return ace6_panel_luminance_lookup(millinits, &Ace6PanelLuminancePoint::millinits, &Ace6PanelLuminancePoint::dbv);
}

static constexpr unsigned kAce6SliderSegments = 64;
struct Ace6SliderCalibration {
	uint32_t millinits[kAce6SliderSegments + 1]{};

	constexpr Ace6SliderCalibration()
	{
		constexpr unsigned range = kAce6PanelDbvNormalMax - kAce6PanelDbvNormalMin;
		for (unsigned i = 0; i <= kAce6SliderSegments; i++) {
			unsigned dbv = kAce6PanelDbvNormalMin + (i * range + kAce6SliderSegments / 2) / kAce6SliderSegments;
			millinits[i] = ace6_panel_millinits(dbv);
		}
	}
};
static constexpr Ace6SliderCalibration kAce6SliderCalibration;
static constexpr auto &kBLMarketingMilliNits = kAce6SliderCalibration.millinits;
