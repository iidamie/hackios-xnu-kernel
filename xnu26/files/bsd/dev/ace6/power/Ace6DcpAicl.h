/* SPDX-License-Identifier: MIT */
#ifndef ACE6_DCP_AICL_H
#define ACE6_DCP_AICL_H

#include <stdbool.h>
#include <stdint.h>

/* Same-device oplus_chg_8350_set_icl(), normal 5 V AICL branch.
 * PLQ110's DCP budget stops at 2000 mA. Indexes match the stock usb_icl
 * table, including its 1350/1750 mA probes and non-adjacent fallbacks. */
static const uint16_t ace6_dcp_icl_ma[] = { 300, 500, 900, 1200, 1350, 1500, 1750, 2000 };
static const uint8_t ace6_dcp_aicl_fallback[] = { 0, 1, 1, 2, 3, 3, 3, 5 };
enum { ACE6_DCP_SETTLE_MS = 50, ACE6_DCP_RERUN_MS = 3000, ACE6_DCP_RERUN_MAX = 3 };

struct ace6_dcp_aicl {
	uint32_t target_ua;
	unsigned index;
	int32_t threshold_uv;
	bool final, first_collapse;
};

static inline bool
ace6_dcp_aicl_start(struct ace6_dcp_aicl *state, uint32_t target_ua, int32_t cell_max_mv)
{
	if (!state || target_ua < 300000 || target_ua > 2000000 || cell_max_mv <= 0) return false;
	*state = (struct ace6_dcp_aicl){ .target_ua = target_ua,
	    .index = target_ua < 500000 ? 0 : 1,
	    .threshold_uv = cell_max_mv > 4100 ? 4550000 : 4500000,
	    .final = target_ua < 500000 };
	return true;
}

static inline uint32_t
ace6_dcp_aicl_current(const struct ace6_dcp_aicl *state)
{
	return 1000u * ace6_dcp_icl_ma[state->index];
}

/* Each observation belongs to a successfully acknowledged SET followed
 * by >=50 ms settling. Transport failures are errors, never observations. */
static inline void
ace6_dcp_aicl_observe(struct ace6_dcp_aicl *state, bool collapse, int32_t vbus_uv)
{
	if (state->final) return;
	if (collapse || vbus_uv < state->threshold_uv) {
		state->first_collapse = collapse && state->index == 1;
		state->index = ace6_dcp_aicl_fallback[state->index];
		state->final = true;
		return;
	}
	switch (state->index) {
	case 1:
		state->final = state->target_ua < 900000;
		break;
	case 2:
		state->final = state->target_ua < 1200000;
		break;
	case 5:
		/* Stock also probes 1500 for a 1200/1350 request, then commits
		 * 1200. Do not truncate these probes at the requested value. */
		if (state->target_ua < 1500000) {
			state->index = 3;
			state->final = true;
		} else state->final = state->target_ua < 2000000;
		break;
	case 7:
		state->final = true;
		break;
	default:
		break;
	}
	if (!state->final) state->index++;
}

#endif
