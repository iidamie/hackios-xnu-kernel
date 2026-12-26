/* SPDX-License-Identifier: MIT */
#ifndef ACE6_SDP_ACTUATION_H
#define ACE6_SDP_ACTUATION_H

#include "Ace6SdpPolicy.h"

/* This header describes the stock protection order. It is deliberately a
 * plan, not an executor. Each caller must perform the operation, check its
 * ACK/readback and revalidate the attachment before moving to the next item. */
enum ace6_sdp_action_op {
	ACE6_SDP_ACTION_TYPEC_MODE,
	ACE6_SDP_ACTION_INPUT_LIMIT,
	ACE6_SDP_ACTION_DISCHARGE,
};

struct ace6_sdp_action {
	enum ace6_sdp_action_op op;
	uint32_t value;
	uint32_t wait_ms;
};

struct ace6_sdp_action_guard {
	uint32_t attachment_generation;
	bool attached, sdp, sink, connector_safe, thermal_recovered, gauge_fresh, pack_verified, votes_allow;
	bool typec_detected, discharge_active;
	int32_t charger_status;
};

static inline bool
ace6_sdp_action_guard_valid(const struct ace6_sdp_action_guard *guard)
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
ace6_sdp_overheat_plan(const struct ace6_sdp_action_guard *guard,
    struct ace6_sdp_action plan[3])
{
	if (!guard || !guard->attached || !guard->sdp || !guard->sink || !guard->typec_detected ||
	    guard->discharge_active)
		return 0;
	plan[0] = (struct ace6_sdp_action){ ACE6_SDP_ACTION_TYPEC_MODE, 3, 15 };
	plan[1] = (struct ace6_sdp_action){ ACE6_SDP_ACTION_INPUT_LIMIT, 0, 20 };
	plan[2] = (struct ace6_sdp_action){ ACE6_SDP_ACTION_DISCHARGE, 1, 0 };
	return 3;
}

/* CC-supported recovery follows the stock order. A bounded ICL is used after
 * the discharge pin is released. UINT32_MAX is reserved for the native HAL
 * only and is never used as a HakiOS recovery shortcut. */
static inline unsigned
ace6_sdp_recover_plan(const struct ace6_sdp_action_guard *guard, uint32_t icl_ua,
    struct ace6_sdp_action plan[3])
{
	if (!guard || guard->attachment_generation == 0 || !guard->attached || !guard->sdp || !guard->sink ||
    !guard->thermal_recovered || !guard->gauge_fresh || !guard->pack_verified || !guard->votes_allow ||
    guard->charger_status == ACE6_BATT_STATUS_FULL || !guard->typec_detected || !guard->discharge_active ||
	    icl_ua == 0 || icl_ua > 500000) return 0;
	plan[0] = (struct ace6_sdp_action){ ACE6_SDP_ACTION_DISCHARGE, 0, 0 };
	plan[1] = (struct ace6_sdp_action){ ACE6_SDP_ACTION_TYPEC_MODE, 0, 0 };
	plan[2] = (struct ace6_sdp_action){ ACE6_SDP_ACTION_INPUT_LIMIT, icl_ua, 0 };
	return 3;
}

#endif
