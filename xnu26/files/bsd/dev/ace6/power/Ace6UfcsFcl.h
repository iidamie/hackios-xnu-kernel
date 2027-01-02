/* SPDX-License-Identifier: MIT */
#ifndef ACE6_UFCS_FCL_H
#define ACE6_UFCS_FCL_H

#include "Ace6UfcsControl.h"
#include "Ace6UfcsFull.h"

struct ace6_ufcs_fcl {
	uint64_t gauge_ms;
	uint32_t limit_ma;
	unsigned settling_samples;
	bool seen, triggered;
};

/* PLQ110 selects FCL_EXTERN_GAUGE with zero voltage offset. Neither
 * virtual-gauge child advertises FCL voltage, and the SC8517/ADSP CP
 * cannot supply positive IIN or VOUT. In BYPASS the ratio is one. */
static inline uint32_t
ace6_ufcs_fcl_update(struct ace6_ufcs_fcl *fcl, const struct ace6_charge_gauge *gauge,
    uint32_t applied_ma, uint32_t target_ma)
{
	if (fcl->seen && gauge->sampled_ms <= fcl->gauge_ms) return fcl->limit_ma;
	fcl->seen = true;
	fcl->gauge_ms = gauge->sampled_ms;
	if (fcl->triggered) {
		if (fcl->settling_samples < 4) fcl->settling_samples++;
		if (fcl->settling_samples == 4 && applied_ma < target_ma) {
			fcl->settling_samples = 0;
			fcl->triggered = false;
		}
		return fcl->limit_ma;
	}

	/* The active qualification only admits the cool/normal gauge range.
	 * Match the first strict crossing in the device's external-gauge table. */
	int32_t cell_mv = gauge->cell_max_mv;
	uint32_t decrease_ma;
	if (cell_mv > ACE6_UFCS_NORMAL_HW_FULL_MV) decrease_ma = 500;
	else if (cell_mv > ACE6_UFCS_COOL_NORMAL_SW_FULL_MV - 20) decrease_ma = 200;
	else if (cell_mv > ACE6_UFCS_COOL_NORMAL_SW_FULL_MV - 60) decrease_ma = 0;
	else return fcl->limit_ma;

	int32_t measured_ma = gauge->current_ua / 1000;
	if (measured_ma < 0) measured_ma = -measured_ma;
	int32_t limit_ma = measured_ma - (int32_t)decrease_ma;
	if (limit_ma < ACE6_UFCS_START_MA) limit_ma = ACE6_UFCS_START_MA;
	fcl->limit_ma = ((uint32_t)limit_ma / 50) * 50;
	fcl->triggered = true;
	return fcl->limit_ma;
}

#endif
