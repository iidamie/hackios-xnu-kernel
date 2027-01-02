/* SPDX-License-Identifier: MIT */
#ifndef ACE6_UFCS_CONTROL_H
#define ACE6_UFCS_CONTROL_H

#include "Ace6UfcsLimits.h"

enum {
	ACE6_UFCS_START_MA = 800,
	ACE6_UFCS_START_MIN_MV = 5000,
	ACE6_UFCS_START_MAX_MV = 5500,
	ACE6_UFCS_START_WINDOW_MV = 300,
	ACE6_UFCS_CURRENT_STEP_MS = 200,
	ACE6_UFCS_IMPEDANCE_CHECK_MA = 4000,
	ACE6_UFCS_IMPEDANCE_CHECK_MS = 200,
	ACE6_UFCS_IMPEDANCE_CHECK_SAMPLES = 12,
	ACE6_UFCS_CURRENT_MIN_MA = 500,
};

struct ace6_ufcs_request {
	uint32_t mv, ma;
};

static inline bool
ace6_ufcs_start_request(const struct ace6_ufcs_caps *caps, uint32_t mv, uint32_t policy_ma,
    struct ace6_ufcs_request *request)
{
	*request = (struct ace6_ufcs_request){ 0 };
	if (ace6_ufcs_source_ceiling_ma(caps, mv, policy_ma < ACE6_UFCS_START_MA ?
	    policy_ma : ACE6_UFCS_START_MA) != ACE6_UFCS_START_MA)
		return false;
	*request = (struct ace6_ufcs_request){ mv, ACE6_UFCS_START_MA };
	return true;
}

static inline bool
ace6_ufcs_initial_request(const struct ace6_ufcs_caps *caps, uint32_t policy_ma,
    struct ace6_ufcs_request *request)
{
	uint32_t initial_mv = caps->pdo_count ? caps->pdo[0].min_mv : 0;
	if (initial_mv < ACE6_UFCS_START_MIN_MV) initial_mv = ACE6_UFCS_START_MIN_MV;
	if (initial_mv > ACE6_UFCS_START_MAX_MV) initial_mv = ACE6_UFCS_START_MAX_MV;
	return ace6_ufcs_start_request(caps, initial_mv, policy_ma, request);
}

enum ace6_ufcs_start_action {
	ACE6_UFCS_START_STOP, ACE6_UFCS_START_ADJUST, ACE6_UFCS_START_ENABLE_PUMP,
};

/* Use PMIC wired VBUS for CP VIN, as sc8517_cp_get_vin does on PLQ110.
 * The caller supplies a fresh measurement after the preceding request has
 * settled. A plan never confers pump or transport ownership. */
static inline enum ace6_ufcs_start_action
ace6_ufcs_bypass_track(const struct ace6_ufcs_caps *caps, int32_t highest_cell_mv, uint32_t vin_mv,
    uint32_t applied_mv, uint32_t policy_ma, struct ace6_ufcs_request *next)
{
	uint32_t target_mv = ace6_ufcs_bypass_start_mv(highest_cell_mv);
	if (!ace6_ufcs_start_request(caps, applied_mv, policy_ma, next) || applied_mv < ACE6_UFCS_START_MIN_MV ||
	    !target_mv || !vin_mv || vin_mv > ACE6_UFCS_TARGET_MV) {
		*next = (struct ace6_ufcs_request){ 0 };
		return ACE6_UFCS_START_STOP;
	}
	*next = (struct ace6_ufcs_request){ 0 };
	if (vin_mv >= target_mv && vin_mv - target_mv <= ACE6_UFCS_START_WINDOW_MV)
		return ACE6_UFCS_START_ENABLE_PUMP;

	uint32_t error_mv = vin_mv < target_mv ? target_mv - vin_mv : vin_mv - target_mv;
	static const uint16_t steps[] = { 5000, 2000, 1000, 500, 200, 100 };
	unsigned i = 0;
	while (i < sizeof(steps) / sizeof(steps[0]) - 1 && error_mv < steps[i]) i++;
	int32_t mv = (int32_t)applied_mv + (vin_mv < target_mv ? steps[i] : -steps[i]);
	if (mv > ACE6_UFCS_TARGET_MV) mv = ACE6_UFCS_TARGET_MV;
	if (mv < ACE6_UFCS_START_MIN_MV) mv = ACE6_UFCS_START_MIN_MV;
	if ((uint32_t)mv == applied_mv || !ace6_ufcs_start_request(caps, (uint32_t)mv, policy_ma, next))
		return ACE6_UFCS_START_STOP;
	return ACE6_UFCS_START_ADJUST;
}

/* The stock non-PLC OnePlus path requests the board target after BYPASS
 * startup. Current follows the acknowledged PDO in 200 ms steps. The
 * stock LIMIT_FCL_VOTER permits leaving the 4 A preliminary impedance
 * hold. The hardware/protection ceiling still bounds every request. */
static inline uint32_t
ace6_ufcs_oplus_next_current(uint32_t applied_ma, uint32_t target_ma,
    bool preliminary_impedance, bool fcl_active)
{
	if (preliminary_impedance && applied_ma == ACE6_UFCS_IMPEDANCE_CHECK_MA)
		return fcl_active ? target_ma : applied_ma;
	if (applied_ma < target_ma) {
		uint32_t gap = target_ma - applied_ma;
		uint32_t step = gap >= 200 ? 200 : 50;
		return gap < step ? target_ma : applied_ma + step;
	}
	uint32_t gap = applied_ma - target_ma;
	if (gap <= 500) return target_ma;
	uint32_t step = gap >= 2500 ? 2500 : gap >= 1500 ? 1500 : gap >= 1000 ? 1000 : 500;
	return applied_ma - step;
}

enum ace6_ufcs_current_action {
	ACE6_UFCS_CURRENT_STOP, ACE6_UFCS_CURRENT_HOLD, ACE6_UFCS_CURRENT_ADJUST,
};

/* Stable OnePlus/non-PLC path. A charging curve can be approached in
 * steps, while a hardware or protection ceiling takes effect immediately.
 * Call once per current-work period, using the last fully accepted pair. */
static inline enum ace6_ufcs_current_action
ace6_ufcs_oplus_current_request(const struct ace6_ufcs_caps *caps, struct ace6_ufcs_request applied,
    uint32_t target_ma, uint32_t protection_ma, bool preliminary_impedance, bool fcl_active,
    struct ace6_ufcs_request *next)
{
	*next = (struct ace6_ufcs_request){ 0 };
	if (target_ma < ACE6_UFCS_CURRENT_MIN_MA || applied.mv != ACE6_UFCS_TARGET_MV ||
	    applied.ma < ACE6_UFCS_CURRENT_MIN_MA ||
	    ace6_ufcs_source_ceiling_ma(caps, applied.mv, applied.ma) != applied.ma)
		return ACE6_UFCS_CURRENT_STOP;

	uint32_t ceiling = ace6_ufcs_source_ceiling_ma(caps, applied.mv, protection_ma);
	if (ceiling < ACE6_UFCS_CURRENT_MIN_MA) return ACE6_UFCS_CURRENT_STOP;
	if (target_ma > ceiling) target_ma = ceiling;
	uint32_t ma = ace6_ufcs_oplus_next_current(applied.ma, target_ma,
	    preliminary_impedance, fcl_active);
	if (ma > ceiling) ma = ceiling;
	ma = ace6_ufcs_source_ceiling_ma(caps, applied.mv, ma);
	if (ma < ACE6_UFCS_CURRENT_MIN_MA) return ACE6_UFCS_CURRENT_STOP;
	if (ma == applied.ma) return ACE6_UFCS_CURRENT_HOLD;
	*next = (struct ace6_ufcs_request){ applied.mv, ma };
	return ACE6_UFCS_CURRENT_ADJUST;
}

#endif
