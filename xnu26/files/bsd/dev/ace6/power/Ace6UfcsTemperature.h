/* SPDX-License-Identifier: MIT */
#ifndef ACE6_UFCS_TEMPERATURE_H
#define ACE6_UFCS_TEMPERATURE_H

#include "Ace6UfcsLimits.h"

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
