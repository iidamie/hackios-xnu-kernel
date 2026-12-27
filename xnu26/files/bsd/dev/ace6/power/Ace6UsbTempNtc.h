/* SPDX-License-Identifier: MIT */
#ifndef ACE6_USB_TEMP_NTC_H
#define ACE6_USB_TEMP_NTC_H

#include <stdbool.h>
#include <stdint.h>

/* PLQ110 oplus,adc_info_name "855". Voltage at each whole degree from
 * -20 through 125 °C, from OnePlus SM8750 charger/v2/charger_ic/op_charge.h. */
static const uint16_t ace6_ntc_855_mv[] = {
	1725, 1716, 1707, 1697, 1687, 1677, 1666, 1655, 1643, 1631, 1618, 1605,
	1591, 1577, 1562, 1547, 1531, 1515, 1499, 1482, 1465, 1447, 1429, 1410,
	1391, 1372, 1352, 1332, 1311, 1291, 1270, 1248, 1227, 1205, 1183, 1161,
	1139, 1117, 1094, 1072, 1049, 1027, 1004, 982, 960, 938, 915, 893,
	872, 850, 829, 808, 787, 766, 746, 726, 706, 687, 668, 649,
	631, 613, 595, 578, 561, 544, 528, 512, 497, 482, 467, 453,
	439, 426, 412, 400, 387, 375, 363, 352, 341, 330, 320, 310,
	300, 290, 281, 272, 264, 255, 247, 239, 232, 224, 217, 210,
	204, 197, 191, 185, 179, 174, 168, 163, 158, 153, 148, 143,
	139, 135, 131, 126, 123, 119, 115, 112, 108, 105, 102, 99,
	96, 93, 90, 87, 85, 82, 80, 78, 75, 73, 71, 69,
	67, 65, 63, 61, 60, 58, 56, 55, 53, 52, 50, 49,
	47, 46,
};

struct ace6_ntc {
	uint32_t uv;
	uint16_t mv;
	int16_t celsius;
};

static inline int16_t
ace6_ntc_celsius(uint16_t mv)
{
	unsigned low = 0, high = sizeof(ace6_ntc_855_mv) / sizeof(ace6_ntc_855_mv[0]);
	/* Find the hottest table point whose voltage still covers the input. */
	while (low < high) {
		unsigned mid = low + (high - low) / 2;
		if (ace6_ntc_855_mv[mid] >= mv) low = mid + 1;
		else high = mid;
	}
	return (low ? (int16_t)(low - 1) : 0) - 20;
}

static inline bool
ace6_ntc_decode(uint16_t code, struct ace6_ntc *sample)
{
	/* The stock ADC uses 1.875 V and a full-scale voltage code of 0x70e4,
	 * with 1:1 pre-scaling. The virtual buck applies 10/10000 to the
	 * processed µV and caps the table input at 950 mV. */
	if (code == 0 || code > 0x7fff) return false;
	uint32_t uv = (uint64_t)code * 1875000 / 0x70e4;
	uint16_t mv = uv / 1000;
	if (mv > 950) mv = 950;
	*sample = (struct ace6_ntc){ .uv = uv, .mv = mv, .celsius = ace6_ntc_celsius(mv) };
	return true;
}

#endif
