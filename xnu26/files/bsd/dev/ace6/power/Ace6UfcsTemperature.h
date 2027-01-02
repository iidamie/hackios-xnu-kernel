/* SPDX-License-Identifier: MIT */
#ifndef ACE6_UFCS_TEMPERATURE_H
#define ACE6_UFCS_TEMPERATURE_H

#include "Ace6UfcsLimits.h"

enum { ACE6_UFCS_SHELL_ENTRY_DECIC = 320 };

enum ace6_ufcs_shell_state {
	ACE6_UFCS_SHELL_UNAVAILABLE,
	ACE6_UFCS_SHELL_READ_FAILED,
	ACE6_UFCS_SHELL_VALID,
};

struct ace6_ufcs_temperature_inputs {
	int32_t gauge_decic, shell_back_mc;
	int32_t stock_hot_decic, dynamic_warm_decic, bms_heat_compensation_decic;
	enum ace6_ufcs_shell_state shell_state;
	bool gauge_valid;
	bool wired_online, wireless_online, power_off_charging, high_reverse_charging;
};

/* OnePlus oplus_comm_check_shell_temp() for the PLQ110 series pack. The
 * worker must supply physical readings and the current public thresholds
 * from the same sample. This selection is independent of safety votes. */
static inline bool
ace6_ufcs_charge_temperature(const struct ace6_ufcs_temperature_inputs *inputs, int32_t *decic)
{
	*decic = 0;
	if (!inputs->gauge_valid) return false;
	int32_t gauge = inputs->gauge_decic;
	int32_t temp = gauge;
	bool uses_shell = !inputs->wireless_online && !inputs->power_off_charging &&
	    (inputs->wired_online || inputs->high_reverse_charging) &&
	    gauge > ACE6_UFCS_SHELL_ENTRY_DECIC && gauge < 600 && gauge < inputs->stock_hot_decic &&
	    gauge <= inputs->dynamic_warm_decic;
	/* A failed read from an implemented thermal zone follows the stock
	 * fallback. An unavailable or unverified provider cannot authorize
	 * charging in a region that depends on the fitted temperature. */
	if (uses_shell) {
		if (inputs->shell_state == ACE6_UFCS_SHELL_VALID) {
			int32_t shell = inputs->shell_back_mc / 100;
			int64_t difference = (int64_t)shell - gauge;
			if (difference > -150 && difference < 150) temp = shell;
		} else if (inputs->shell_state != ACE6_UFCS_SHELL_READ_FAILED) return false;
	}
	if (temp < 250) {
		int32_t adjusted;
		if (__builtin_sub_overflow(temp, inputs->bms_heat_compensation_decic, &adjusted)) return false;
		temp = adjusted;
	}
	*decic = temp;
	return true;
}

struct ace6_ufcs_temperature {
	int32_t last_decic;
	unsigned band;
	bool initialized;
};

/* PLQ110 UFCS cgcl strategy. Input is COMM_ITEM_SHELL_TEMP in 0.1 C.
 * Stock picks the first inclusive upper bound on entry. During a session
 * it follows the directional indices, stopping at the outer thresholds. */
static inline uint32_t
ace6_ufcs_temperature_vote(struct ace6_ufcs_temperature *state, int32_t decic)
{
	static const struct {
		int16_t cool, warm;
		uint16_t ma;
		uint8_t warmer, cooler;
	} bands[] = {
		{   0, 390, 11000, 1, 0 },
		{ 387, 410,  9100, 2, 0 },
		{ 407, 420,  7500, 3, 1 },
		{ 417, 430,  6000, 4, 2 },
		{ 427, 433,  5000, 5, 3 },
		{ 430, 436,  4000, 6, 4 },
		{ 433, 436,  3000, 6, 5 },
	};
	const unsigned last = sizeof(bands) / sizeof(bands[0]) - 1;
	unsigned band = state->band;
	if (!state->initialized) {
		for (band = 0; band < last && decic > bands[band].warm; band++) {}
		state->initialized = true;
	} else if (decic > state->last_decic && decic > bands[band].warm) {
		do {
			band = bands[band].warmer;
		} while (decic > bands[band].warm && bands[band].warm < bands[last].warm);
	} else if (decic < state->last_decic && decic <= bands[band].cool) {
		do {
			band = bands[band].cooler;
		} while (decic < bands[band].cool && bands[band].cool > bands[0].cool);
	}
	state->band = band;
	state->last_decic = decic;
	return bands[band].ma;
}

#endif
