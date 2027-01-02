/* SPDX-License-Identifier: MIT */
/* Board parameters from PLQ110 Android's ufcs_charge_oplus_strategy.
 * Identical profiles share one array. Rows remain in stock order. */

enum { ACE6_UFCS_CURVE_SOC_RANGES = 6, ACE6_UFCS_CURVE_TEMP_RANGES = 7 };
static const uint8_t ace6_ufcs_curve_soc_upper[] = { 20, 35, 55, 75, 85, 90 };
static const int16_t ace6_ufcs_curve_temp_edges[] = { 0, 50, 120, 160, 210, 350, 440, 510 };

/* VBUS mV, highest cell mV, IBUS mA, dwell seconds, last gear. */
static const struct ace6_ufcs_curve_row ace6_ufcs_min_little_cold[] = {
	{ 11000, 4150,  1300,   0, false },
	{ 11000, 4150,  1000,   0, false },
	{ 11000, 4570,   500,   0, true },
};

static const struct ace6_ufcs_curve_row ace6_ufcs_min_cool[] = {
	{ 11000, 4080,  1700,   0, false },
	{ 11000, 4080,  1500,   0, false },
	{ 11000, 4180,  1000,   0, false },
	{ 11000, 4560,   700,   0, false },
	{ 11000, 4570,   500,   0, true },
};

static const struct ace6_ufcs_curve_row ace6_ufcs_min_little_cool[] = {
	{ 11000, 4080,  3500,   0, false },
	{ 11000, 4080,  3000,   0, false },
	{ 11000, 4080,  2500,   0, false },
	{ 11000, 4080,  2000,   0, false },
	{ 11000, 4180,  1700,   0, false },
	{ 11000, 4180,  1500,   0, false },
	{ 11000, 4560,  1000,   0, false },
	{ 11000, 4570,   600,   0, true },
};

static const struct ace6_ufcs_curve_row ace6_ufcs_min_little_cool_high[] = {
	{ 11000, 4080,  4200,   0, false },
	{ 11000, 4080,  4000,   0, false },
	{ 11000, 4180,  3500,   0, false },
	{ 11000, 4180,  3000,   0, false },
	{ 11000, 4180,  2500,   0, false },
	{ 11000, 4180,  2000,   0, false },
	{ 11000, 4560,  1700,   0, false },
	{ 11000, 4560,  1500,   0, false },
	{ 11000, 4560,  1000,   0, false },
	{ 11000, 4570,   600,   0, true },
};

static const struct ace6_ufcs_curve_row ace6_ufcs_min_normal_low[] = {
	{ 11000, 4100, 10950,  30, false },
	{ 11000, 4120, 10200, 180, false },
	{ 11000, 4120, 10000,   0, false },
	{ 11000, 4120,  9100,   0, false },
	{ 11000, 4120,  9000,   0, false },
	{ 11000, 4330,  8900,   0, false },
	{ 11000, 4330,  8500,   0, false },
	{ 11000, 4330,  8000,   0, false },
	{ 11000, 4330,  7500, 330, false },
	{ 11000, 4470,  7100,   0, false },
	{ 11000, 4470,  7000,   0, false },
	{ 11000, 4470,  6500,   0, false },
	{ 11000, 4530,  6200,   0, false },
	{ 11000, 4530,  6000,   0, false },
	{ 11000, 4530,  5500,   0, false },
	{ 11000, 4560,  5300,   0, false },
	{ 11000, 4560,  5000,   0, false },
	{ 11000, 4560,  4500,   0, false },
	{ 11000, 4560,  4000,   0, false },
	{ 11000, 4560,  3500,   0, false },
	{ 11000, 4560,  3000,   0, false },
	{ 11000, 4560,  2500,   0, false },
	{ 11000, 4560,  2000,   0, false },
	{ 11000, 4560,  1500,   0, false },
	{ 11000, 4570,  1000,   0, true },
};

static const struct ace6_ufcs_curve_row ace6_ufcs_min_normal_high[] = {
	{ 11000, 4100, 10950,  30, false },
	{ 11000, 4120, 10200, 180, false },
	{ 11000, 4120, 10000,   0, false },
	{ 11000, 4120,  9100,   0, false },
	{ 11000, 4120,  9000,   0, false },
	{ 11000, 4330,  8900,   0, false },
	{ 11000, 4330,  8500,   0, false },
	{ 11000, 4330,  8000,   0, false },
	{ 11000, 4330,  7500, 330, false },
	{ 11000, 4470,  7100,   0, false },
	{ 11000, 4470,  7000,   0, false },
	{ 11000, 4470,  6500,   0, false },
	{ 11000, 4530,  6200,   0, false },
	{ 11000, 4530,  6000,   0, false },
	{ 11000, 4530,  5500,   0, false },
	{ 11000, 4560,  5300,   0, false },
	{ 11000, 4560,  5000,   0, false },
	{ 11000, 4560,  4500,   0, false },
	{ 11000, 4560,  4000,   0, false },
	{ 11000, 4560,  3500,   0, false },
	{ 11000, 4560,  3000,   0, false },
	{ 11000, 4560,  2500,   0, false },
	{ 11000, 4560,  2000,   0, false },
	{ 11000, 4570,  1800,   0, true },
};

static const struct ace6_ufcs_curve_row ace6_ufcs_min_warm[] = {
	{ 11000, 4120,  2000,   0, false },
	{ 11000, 4120,  1500,   0, false },
	{ 11000, 4120,  1000,   0, false },
	{ 11000, 4130,   500,   0, true },
};

static const struct ace6_ufcs_curve_row ace6_ufcs_mid_low_little_cold[] = {
	{ 11000, 4150,  1000,   0, false },
	{ 11000, 4570,   500,   0, true },
};

static const struct ace6_ufcs_curve_row ace6_ufcs_mid_little_cool_high[] = {
	{ 11000, 4080,  4000,   0, false },
	{ 11000, 4180,  3500,   0, false },
	{ 11000, 4180,  3000,   0, false },
	{ 11000, 4180,  2500,   0, false },
	{ 11000, 4180,  2000,   0, false },
	{ 11000, 4560,  1700,   0, false },
	{ 11000, 4560,  1500,   0, false },
	{ 11000, 4560,  1000,   0, false },
	{ 11000, 4570,   600,   0, true },
};

static const struct ace6_ufcs_curve_row ace6_ufcs_mid_normal_low[] = {
	{ 11000, 4560,  4500,   0, false },
	{ 11000, 4560,  4000,   0, false },
	{ 11000, 4560,  3500,   0, false },
	{ 11000, 4560,  3000,   0, false },
	{ 11000, 4560,  2500,   0, false },
	{ 11000, 4560,  2000,   0, false },
	{ 11000, 4560,  1500,   0, false },
	{ 11000, 4570,  1000,   0, true },
};

static const struct ace6_ufcs_curve_row ace6_ufcs_mid_normal_high[] = {
	{ 11000, 4560,  5000,   0, false },
	{ 11000, 4560,  4500,   0, false },
	{ 11000, 4560,  4000,   0, false },
	{ 11000, 4560,  3500,   0, false },
	{ 11000, 4560,  3000,   0, false },
	{ 11000, 4560,  2500,   0, false },
	{ 11000, 4560,  2000,   0, false },
	{ 11000, 4570,  1800,   0, true },
};

static const struct ace6_ufcs_curve_row ace6_ufcs_mid_warm[] = {
	{ 11000, 4130,  1000,   0, true },
};

static const struct ace6_ufcs_curve_row ace6_ufcs_mid_high_little_cool[] = {
	{ 11000, 4080,  3000,   0, false },
	{ 11000, 4080,  2500,   0, false },
	{ 11000, 4080,  2000,   0, false },
	{ 11000, 4180,  1700,   0, false },
	{ 11000, 4180,  1500,   0, false },
	{ 11000, 4560,  1000,   0, false },
	{ 11000, 4570,   600,   0, true },
};

static const struct ace6_ufcs_curve_row ace6_ufcs_mid_high_little_cool_high[] = {
	{ 11000, 4180,  3000,   0, false },
	{ 11000, 4180,  2500,   0, false },
	{ 11000, 4180,  2000,   0, false },
	{ 11000, 4560,  1700,   0, false },
	{ 11000, 4560,  1500,   0, false },
	{ 11000, 4560,  1000,   0, false },
	{ 11000, 4570,   600,   0, true },
};

static const struct ace6_ufcs_curve_row ace6_ufcs_mid_high_normal_low[] = {
	{ 11000, 4560,  3500,   0, false },
	{ 11000, 4560,  3000,   0, false },
	{ 11000, 4560,  2500,   0, false },
	{ 11000, 4560,  2000,   0, false },
	{ 11000, 4560,  1500,   0, false },
	{ 11000, 4570,  1000,   0, true },
};

static const struct ace6_ufcs_curve_row ace6_ufcs_mid_high_normal_high[] = {
	{ 11000, 4560,  3500,   0, false },
	{ 11000, 4560,  3000,   0, false },
	{ 11000, 4560,  2500,   0, false },
	{ 11000, 4560,  2000,   0, false },
	{ 11000, 4570,  1800,   0, true },
};

static const struct ace6_ufcs_curve_row ace6_ufcs_high_cool[] = {
	{ 11000, 4080,  1500,   0, false },
	{ 11000, 4180,  1000,   0, false },
	{ 11000, 4560,   700,   0, false },
	{ 11000, 4570,   500,   0, true },
};

static const struct ace6_ufcs_curve_row ace6_ufcs_high_little_cool[] = {
	{ 11000, 4180,  1700,   0, false },
	{ 11000, 4180,  1500,   0, false },
	{ 11000, 4560,  1000,   0, false },
	{ 11000, 4570,   600,   0, true },
};

static const struct ace6_ufcs_curve_row ace6_ufcs_high_little_cool_high[] = {
	{ 11000, 4560,  1700,   0, false },
	{ 11000, 4560,  1500,   0, false },
	{ 11000, 4560,  1000,   0, false },
	{ 11000, 4570,   600,   0, true },
};

static const struct ace6_ufcs_curve_row ace6_ufcs_high_normal_low[] = {
	{ 11000, 4560,  2000,   0, false },
	{ 11000, 4560,  1500,   0, false },
	{ 11000, 4570,  1000,   0, true },
};

static const struct ace6_ufcs_curve_row ace6_ufcs_high_normal_high[] = {
	{ 11000, 4560,  2000,   0, false },
	{ 11000, 4570,  1800,   0, true },
};

#define ACE6_UFCS_PROFILE(rows) { rows, sizeof(rows) / sizeof((rows)[0]) }
static const struct ace6_ufcs_curve_profile
ace6_ufcs_oplus_curve[ACE6_UFCS_CURVE_SOC_RANGES][ACE6_UFCS_CURVE_TEMP_RANGES] = {
	{
		ACE6_UFCS_PROFILE(ace6_ufcs_min_little_cold),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_cool),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_little_cool),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_little_cool_high),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_normal_low),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_normal_high),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_warm),
	},
	{
		ACE6_UFCS_PROFILE(ace6_ufcs_min_little_cold),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_cool),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_little_cool),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_little_cool_high),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_normal_low),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_normal_high),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_warm),
	},
	{
		ACE6_UFCS_PROFILE(ace6_ufcs_mid_low_little_cold),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_cool),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_little_cool),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_little_cool_high),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_normal_low),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_normal_high),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_warm),
	},
	{
		ACE6_UFCS_PROFILE(ace6_ufcs_mid_low_little_cold),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_cool),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_little_cool),
		ACE6_UFCS_PROFILE(ace6_ufcs_mid_little_cool_high),
		ACE6_UFCS_PROFILE(ace6_ufcs_mid_normal_low),
		ACE6_UFCS_PROFILE(ace6_ufcs_mid_normal_high),
		ACE6_UFCS_PROFILE(ace6_ufcs_mid_warm),
	},
	{
		ACE6_UFCS_PROFILE(ace6_ufcs_mid_low_little_cold),
		ACE6_UFCS_PROFILE(ace6_ufcs_min_cool),
		ACE6_UFCS_PROFILE(ace6_ufcs_mid_high_little_cool),
		ACE6_UFCS_PROFILE(ace6_ufcs_mid_high_little_cool_high),
		ACE6_UFCS_PROFILE(ace6_ufcs_mid_high_normal_low),
		ACE6_UFCS_PROFILE(ace6_ufcs_mid_high_normal_high),
		ACE6_UFCS_PROFILE(ace6_ufcs_mid_warm),
	},
	{
		ACE6_UFCS_PROFILE(ace6_ufcs_mid_low_little_cold),
		ACE6_UFCS_PROFILE(ace6_ufcs_high_cool),
		ACE6_UFCS_PROFILE(ace6_ufcs_high_little_cool),
		ACE6_UFCS_PROFILE(ace6_ufcs_high_little_cool_high),
		ACE6_UFCS_PROFILE(ace6_ufcs_high_normal_low),
		ACE6_UFCS_PROFILE(ace6_ufcs_high_normal_high),
		ACE6_UFCS_PROFILE(ace6_ufcs_mid_warm),
	},
};
#undef ACE6_UFCS_PROFILE
