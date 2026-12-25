#pragma once

#include <stdint.h>
#include "MiniAce6PanelBacklight.h"

struct Ace6PanelLuminancePoint {
	uint32_t logical;
	uint32_t dbv;
	uint32_t millinits;
};

/*
 * Normal-range AA605 calibration from the installed PLQ110 Apollo table
 * (20250506). The first column is the Android brightness setting. The second
 * is the panel DBV after Composer's lookup. The final column is nominal
 * luminance and agrees with the P_7 logical calibration. Selected anchors
 * model the two conversions to within 0.5 nits and 3 DBV before rounding.
 */
static constexpr Ace6PanelLuminancePoint kAce6PanelLuminance[] = {
	{ 2, 8, 2062 }, { 36, 85, 2572 }, { 80, 172, 3232 },
	{ 121, 235, 3847 }, { 257, 287, 4880 }, { 353, 334, 6097 },
	{ 503, 431, 9364 }, { 586, 493, 11972 }, { 707, 587, 16887 },
	{ 840, 698, 23896 }, { 928, 775, 29496 }, { 1025, 851, 36579 },
	{ 1209, 1009, 52677 }, { 1282, 1077, 60039 }, { 1375, 1168, 70223 },
	{ 1463, 1255, 80689 }, { 1479, 1268, 82679 }, { 1518, 1305, 87641 },
	{ 1570, 1353, 94503 }, { 1619, 1397, 101226 }, { 1685, 1456, 110676 },
	{ 1723, 1489, 116322 }, { 1775, 1535, 124291 }, { 1829, 1581, 132864 },
	{ 1884, 1627, 141906 }, { 1939, 1673, 151262 }, { 1996, 1719, 161290 },
	{ 2049, 1763, 170918 }, { 2077, 1784, 176124 }, { 2112, 1810, 182745 },
	{ 2169, 1856, 193804 }, { 2217, 1894, 203382 }, { 2259, 1925, 211963 },
	{ 2274, 1937, 215073 }, { 2309, 1963, 222423 }, { 2376, 2012, 236858 },
	{ 2406, 2035, 243478 }, { 2409, 2039, 244145 }, { 2423, 2046, 247272 },
	{ 2428, 2052, 248394 }, { 2474, 2086, 258843 }, { 2521, 2123, 269759 },
	{ 2554, 2146, 277567 }, { 2596, 2179, 287680 }, { 2602, 2182, 289140 },
	{ 2619, 2194, 293300 }, { 2636, 2210, 297493 }, { 2647, 2217, 300223 },
	{ 2654, 2223, 301967 }, { 2660, 2229, 303467 }, { 2702, 2260, 314076 },
	{ 2732, 2283, 321777 }, { 2772, 2315, 332204 }, { 2780, 2321, 334311 },
	{ 2830, 2359, 347648 }, { 2832, 2364, 348187 }, { 2847, 2376, 352248 },
	{ 2870, 2392, 358525 }, { 2907, 2421, 368753 }, { 2923, 2433, 373225 },
	{ 2931, 2442, 375472 }, { 2952, 2455, 381407 }, { 2957, 2461, 382828 },
	{ 2981, 2481, 389688 }, { 3002, 2496, 395747 }, { 3021, 2514, 401274 },
	{ 3038, 2527, 406255 }, { 3045, 2535, 408317 }, { 3054, 2538, 410975 },
	{ 3065, 2550, 414238 }, { 3072, 2556, 416322 }, { 3082, 2563, 419309 },
	{ 3102, 2579, 425319 }, { 3132, 2602, 434424 }, { 3137, 2610, 435952 },
	{ 3192, 2654, 452960 }, { 3196, 2659, 454211 }, { 3216, 2675, 460496 },
	{ 3226, 2686, 463657 }, { 3241, 2695, 468421 }, { 3248, 2703, 470653 },
	{ 3254, 2706, 472572 }, { 3257, 2712, 473532 }, { 3267, 2717, 476743 },
	{ 3270, 2723, 477709 }, { 3278, 2727, 480289 }, { 3285, 2735, 482553 },
	{ 3301, 2746, 487751 }, { 3303, 2753, 488403 }, { 3327, 2770, 496263 },
	{ 3339, 2784, 500220 }, { 3349, 2790, 503624 }, { 3354, 2796, 505284 },
	{ 3364, 2802, 508613 }, { 3382, 2821, 514636 }, { 3385, 2822, 515644 },
	{ 3388, 2829, 516653 }, { 3396, 2831, 519348 }, { 3403, 2839, 521713 },
	{ 3422, 2854, 528163 }, { 3427, 2863, 529867 }, { 3449, 2882, 537403 },
	{ 3451, 2887, 538091 }, { 3478, 2905, 547428 }, { 3481, 2912, 548470 },
	{ 3494, 2924, 553002 }, { 3506, 2933, 557203 }, { 3514, 2938, 560014 },
	{ 3516, 2945, 560717 }, { 3533, 2957, 566720 }, { 3535, 2963, 567428 },
	{ 3543, 2967, 570267 }, { 3552, 2977, 573469 }, { 3556, 2978, 574896 },
	{ 3557, 2985, 575253 }, { 3568, 2990, 579187 }, { 3577, 3000, 582417 },
	{ 3603, 3022, 591802 }, { 3609, 3031, 593980 }, { 3623, 3042, 599077 },
	{ 3626, 3048, 600172 }, { 3631, 3050, 602000 }, { 3633, 3056, 602732 },
	{ 3642, 3062, 606032 }, { 3644, 3067, 606767 }, { 3658, 3074, 611922 },
	{ 3665, 3082, 614509 }, { 3677, 3094, 618956 }, { 3680, 3100, 620071 },
	{ 3691, 3106, 624167 }, { 3696, 3112, 626033 }, { 3700, 3114, 627528 },
	{ 3703, 3121, 628651 }, { 3724, 3141, 636539 }, { 3750, 3166, 646377 },
	{ 3753, 3173, 647517 }, { 3763, 3178, 651325 }, { 3771, 3186, 654380 },
	{ 3773, 3192, 655144 }, { 3782, 3198, 658592 }, { 3785, 3205, 659743 },
	{ 3795, 3210, 663588 }, { 3802, 3218, 666286 }, { 3822, 3239, 674025 },
	{ 3828, 3246, 676356 }, { 3833, 3250, 678301 }, { 3835, 3256, 679080 },
	{ 3847, 3262, 683762 }, { 3864, 3281, 690423 }, { 3874, 3292, 694357 },
	{ 3879, 3293, 696327 }, { 3882, 3299, 697511 }, { 3917, 3334, 711394 },
	{ 3920, 3341, 712590 }, { 3927, 3345, 715385 }, { 3935, 3354, 718585 },
	{ 3937, 3359, 719386 }, { 3953, 3371, 725810 }, { 3975, 3394, 734687 },
	{ 3981, 3398, 737117 }, { 3983, 3404, 737928 }, { 3999, 3418, 744428 },
	{ 4002, 3424, 745650 }, { 4011, 3429, 749321 }, { 4013, 3436, 750138 },
	{ 4020, 3439, 753000 }, { 4032, 3452, 757917 }, { 4040, 3461, 761204 },
	{ 4042, 3467, 762026 }, { 4050, 3471, 765320 }, { 4057, 3479, 768208 },
	{ 4063, 3486, 770687 }, { 4071, 3493, 773997 }, { 4073, 3498, 774826 },
	{ 4080, 3502, 777729 }, { 4083, 3508, 778974 }, { 4095, 3515, 783965 },
};
static constexpr unsigned kAce6LastPanelPoint =
    sizeof(kAce6PanelLuminance) / sizeof(kAce6PanelLuminance[0]) - 1;
static constexpr unsigned kAce6NormalLogicalMin = 2;
static constexpr unsigned kAce6NormalLogicalMax = 4095;
static_assert(kAce6PanelLuminance[0].logical == kAce6NormalLogicalMin &&
    kAce6PanelLuminance[kAce6LastPanelPoint].logical == kAce6NormalLogicalMax &&
    kAce6PanelLuminance[0].dbv == kAce6PanelDbvNormalMin &&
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

static constexpr uint32_t
ace6_logical_brightness_millinits(uint64_t logical)
{
	return ace6_panel_luminance_lookup(logical, &Ace6PanelLuminancePoint::logical,
	    &Ace6PanelLuminancePoint::millinits);
}

static constexpr unsigned kAce6SliderSegments = 64;
struct Ace6SliderCalibration {
	uint32_t millinits[kAce6SliderSegments + 1]{};

	constexpr Ace6SliderCalibration()
	{
		constexpr unsigned range = kAce6NormalLogicalMax - kAce6NormalLogicalMin;
		for (unsigned i = 0; i <= kAce6SliderSegments; i++) {
			unsigned logical = kAce6NormalLogicalMin + (i * range + kAce6SliderSegments / 2) / kAce6SliderSegments;
			millinits[i] = ace6_logical_brightness_millinits(logical);
		}
	}
};
static constexpr Ace6SliderCalibration kAce6SliderCalibration;
static constexpr auto &kBLMarketingMilliNits = kAce6SliderCalibration.millinits;
