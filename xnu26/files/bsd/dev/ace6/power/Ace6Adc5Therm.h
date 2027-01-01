/* SPDX-License-Identifier: MIT */
#ifndef ACE6_ADC5_THERM_H
#define ACE6_ADC5_THERM_H

#include <stdbool.h>
#include <stdint.h>

enum { ACE6_ADC5_GEN3_FULL_SCALE = 0x4000, ACE6_ADC5_GEN4_FULL_SCALE = 0xffff };

/* Resistance calibration points in ohms, indexed from -40 to 127 °C.
 * Source: Qualcomm adcmap7_100k, verified against the PLQ110 VADC module. */
static const uint32_t ace6_adc5_100k_ohms[] = {
	4250657, 3962085, 3694875, 3447322, 3217867, 3005082, 2807660, 2624405,
	2454218, 2296094, 2149108, 2012414, 1885232, 1766846, 1656598, 1553884,
	1458147, 1368873, 1285590, 1207863, 1135290, 1067501, 1004155, 944935,
	889550, 837731, 789229, 743813, 701271, 661405, 624032, 588982,
	556100, 525239, 496264, 469050, 443480, 419448, 396851, 375597,
	355598, 336775, 319052, 302359, 286630, 271806, 257829, 244646,
	232209, 220471, 209390, 198926, 189040, 179698, 170868, 162519,
	154622, 147150, 140079, 133385, 127046, 121042, 115352, 109960,
	104848, 100000, 95402, 91038, 86897, 82965, 79232, 75686,
	72316, 69114, 66070, 63176, 60423, 57804, 55312, 52940,
	50681, 48531, 46482, 44530, 42670, 40897, 39207, 37595,
	36057, 34590, 33190, 31853, 30577, 29358, 28194, 27082,
	26020, 25004, 24033, 23104, 22216, 21367, 20554, 19776,
	19031, 18318, 17636, 16982, 16355, 15755, 15180, 14628,
	14099, 13592, 13106, 12640, 12192, 11762, 11350, 10954,
	10574, 10209, 9858, 9521, 9197, 8886, 8587, 8299,
	8023, 7757, 7501, 7254, 7017, 6789, 6570, 6358,
	6155, 5959, 5770, 5588, 5412, 5243, 5080, 4923,
	4771, 4625, 4484, 4348, 4217, 4090, 3968, 3850,
	3736, 3626, 3519, 3417, 3317, 3221, 3129, 3039,
	2952, 2868, 2787, 2709, 2633, 2560, 2489, 2420,
};

static inline bool
ace6_adc5_therm_processed(uint16_t code, uint16_t full_scale, int32_t *processed)
{
	/* Reject values outside the curve, including an open sensor that stock
	 * IIO clamps to the cold endpoint. Keep the stock processed scale,
	 * which represents each degree in the curve with 1024 units. */
	if (code >= full_scale) return false;
	const uint64_t ohms = (uint64_t)code * 100000 / (full_scale - code);
	unsigned cold = 0, hot = sizeof(ace6_adc5_100k_ohms) / sizeof(ace6_adc5_100k_ohms[0]) - 1;
	if (ohms > ace6_adc5_100k_ohms[cold] || ohms < ace6_adc5_100k_ohms[hot]) return false;
	while (hot - cold > 1) {
		const unsigned mid = cold + (hot - cold) / 2;
		if (ohms > ace6_adc5_100k_ohms[mid]) hot = mid;
		else cold = mid;
	}
	const uint32_t r0 = ace6_adc5_100k_ohms[cold], r1 = ace6_adc5_100k_ohms[hot];
	*processed = ((int32_t)cold - 40) * 1024 + (int32_t)((r0 - ohms) * 1024 / (r0 - r1));
	return true;
}

#endif
