/* SPDX-License-Identifier: MIT */
#ifndef ACE6_WIRED_ACTUATION_H
#define ACE6_WIRED_ACTUATION_H

#include "Ace6WiredPolicy.h"

/* This header describes the stock protection order. It is deliberately a
 * plan, not an executor. Each caller must perform the operation, check its
 * ACK/readback and revalidate the attachment before moving to the next item. */
enum ace6_wired_action_op {
	ACE6_WIRED_ACTION_TYPEC_MODE,
	ACE6_WIRED_ACTION_INPUT_LIMIT,
	ACE6_WIRED_ACTION_DISCHARGE,
};

struct ace6_wired_action {
	enum ace6_wired_action_op op;
	uint32_t value;
	uint32_t wait_ms;
};

struct ace6_wired_action_guard {
	uint32_t attachment_generation;
	bool attached, sdp, sink, connector_safe, thermal_recovered, gauge_fresh, pack_verified, votes_allow;
	bool typec_detected, discharge_active;
	int32_t charger_status;
};

static inline bool
ace6_wired_action_guard_valid(const struct ace6_wired_action_guard *guard)
{
	return guard != NULL && guard->attachment_generation != 0 && guard->attached && guard->sdp &&
	    guard->sink && guard->connector_safe && guard->gauge_fresh && guard->pack_verified &&
	    guard->votes_allow && guard->charger_status != ACE6_BATT_STATUS_FULL;
}

/* OnePlus oplus_usbtemp_dischg_action() disables CC, waits 5 ms, leaves any
 * fast-charge transition 10 ms to settle, suspends input, waits 20 ms, then
 * drives the PM8550VS USB discharge pin. SDP has no fast-charge transition,
 * so its CC-to-suspend interval is the combined 15 ms. */
static inline unsigned
ace6_wired_overheat_plan(const struct ace6_wired_action_guard *guard,
    struct ace6_wired_action plan[3])
{
	if (!guard || !guard->attached || !guard->sdp || !guard->sink || !guard->typec_detected ||
	    guard->discharge_active)
		return 0;
	plan[0] = (struct ace6_wired_action){ ACE6_WIRED_ACTION_TYPEC_MODE, 3, 15 };
	plan[1] = (struct ace6_wired_action){ ACE6_WIRED_ACTION_INPUT_LIMIT, 0, 20 };
	plan[2] = (struct ace6_wired_action){ ACE6_WIRED_ACTION_DISCHARGE, 1, 0 };
	return 3;
}

/* CC-supported recovery restores the discharge pin and CC before its finite
 * ICL vote. The separately guarded startup plan owns input-suspend release. */
static inline unsigned
ace6_wired_recover_plan(const struct ace6_wired_action_guard *guard, uint32_t icl_ua,
    struct ace6_wired_action plan[3])
{
	if (!guard || guard->attachment_generation == 0 || !guard->attached || !guard->sdp || !guard->sink ||
    !guard->thermal_recovered || !guard->gauge_fresh || !guard->pack_verified || !guard->votes_allow ||
    guard->charger_status == ACE6_BATT_STATUS_FULL || !guard->typec_detected || !guard->discharge_active ||
	    icl_ua == 0 || icl_ua > 500000) return 0;
	plan[0] = (struct ace6_wired_action){ ACE6_WIRED_ACTION_DISCHARGE, 0, 0 };
	/* The installed module passes role index 6, whose wire value is 4. */
	plan[1] = (struct ace6_wired_action){ ACE6_WIRED_ACTION_TYPEC_MODE, 4, 0 };
	plan[2] = (struct ace6_wired_action){ ACE6_WIRED_ACTION_INPUT_LIMIT, icl_ua, 0 };
	return 3;
}

#endif
