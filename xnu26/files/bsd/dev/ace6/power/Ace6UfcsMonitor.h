/* SPDX-License-Identifier: MIT */
#ifndef ACE6_UFCS_MONITOR_H
#define ACE6_UFCS_MONITOR_H

#include <sys/ace6_battery.h>
#include "../adsp/Ace6UfcsWire.h"
#include "Ace6UfcsBtb.h"
#include "Ace6UfcsControl.h"
#include "Ace6UfcsCurve.h"
#include "Ace6UfcsFcl.h"
#include "Ace6UfcsTemperature.h"

/* PLQ110 /oplus,ufcs_charge limits for OnePlus adapters in non-PLC BYPASS. */
enum {
	ACE6_UFCS_IBUS_OVER_MA = 12350, ACE6_UFCS_IBUS_OVER_SAMPLES = 4,
	ACE6_UFCS_IBUS_OVER_LIMIT_MA = 2000,
	ACE6_UFCS_IBAT_OVER_UA = 12350000, ACE6_UFCS_IBAT_DISCHARGE_UA = 2000000,
	ACE6_UFCS_IBAT_CHECK_MS = 1000, ACE6_UFCS_IBAT_STOP_SAMPLES = 8,
	ACE6_UFCS_TIMEOUT_MS = 19594 * 1000,
};

/* The worker must obtain each input independently. Source data and both MOS
 * reads must describe the current BYPASS session. The temperature vote comes
 * from the public charging layer's shell temperature, independently of the
 * gauge, connector and BTB protections. full_temperature describes the
 * charger temperature policy at temperature_sampled_ms. A zero curve vote
 * requests exit. */
struct ace6_ufcs_monitor_sample {
	struct ace6_ufcs_session_id session;
	uint64_t sampled_ms, temperature_sampled_ms;
	struct ace6_ufcs_source_info source;
	struct ace6_charge_gauge gauge;
	struct ace6_ufcs_btb_sample btb;
	struct ace6_ufcs_full_temperature full_temperature;
	int32_t shell_temp_decic;
	uint32_t strategy_ma;
	bool gauge_safe, connector_safe, temperature_valid;
	bool adsp_mos_off, physical_mos_on;
};

struct ace6_ufcs_monitor {
	struct ace6_ufcs_session_id session;
	struct ace6_ufcs_impedance impedance;
	struct ace6_ufcs_temperature temperature;
	struct ace6_ufcs_full full;
	struct ace6_ufcs_fcl fcl;
	struct ace6_ufcs_btb_window btb;
	uint64_t armed_ms, source_ms, ibus_sample_ms, gauge_ms, ibat_check_ms, temperature_ms;
	uint32_t impedance_ma, temperature_ma;
	unsigned ibus_over_samples, ibat_over_samples, ibat_discharge_samples;
	bool active, sampled, stopping, fast_impedance;
	bool ibus_seen, ibus_limited, ibat_seen;
};

enum ace6_ufcs_monitor_action {
	ACE6_UFCS_MONITOR_IDLE, ACE6_UFCS_MONITOR_LIMIT, ACE6_UFCS_MONITOR_ADJUST,
	ACE6_UFCS_MONITOR_STOP,
};

static inline bool
ace6_ufcs_monitor_begin(struct ace6_ufcs_monitor *monitor, struct ace6_ufcs_session_id verified,
    struct ace6_ufcs_session_id live, enum ace6_ufcs_verdict verdict, uint64_t armed_ms,
    const struct ace6_ufcs_btb_sample *btb)
{
	if (monitor->active || verdict != ACE6_UFCS_VERIFIED || !ace6_ufcs_same_session(verified, live) ||
	    !ace6_ufcs_btb_fresh(btb, armed_ms) || ace6_ufcs_btb_hot(btb))
		return false;
	*monitor = (struct ace6_ufcs_monitor){
		.session = live, .active = true, .armed_ms = armed_ms,
		.impedance_ma = ACE6_UFCS_BOARD_MAX_MA,
		.btb = { .started_ms = btb->started_ms, .checked_slot = armed_ms / ACE6_UFCS_BTB_CHECK_MS, .seen = true },
	};
	return true;
}

static inline enum ace6_ufcs_monitor_action
ace6_ufcs_monitor_stop(struct ace6_ufcs_monitor *monitor)
{
	monitor->stopping = true;
	return ACE6_UFCS_MONITOR_STOP;
}

/* Reusing a poll's source or gauge snapshot cannot advance the counters. */
static inline bool
ace6_ufcs_monitor_check_current(struct ace6_ufcs_monitor *monitor, const struct ace6_ufcs_monitor_sample *sample)
{
	if (!monitor->ibus_seen || sample->sampled_ms > monitor->ibus_sample_ms) {
		monitor->ibus_seen = true;
		monitor->ibus_sample_ms = sample->sampled_ms;
		if (!monitor->ibus_limited) {
			monitor->ibus_over_samples = sample->source.ma > ACE6_UFCS_IBUS_OVER_MA ?
			    monitor->ibus_over_samples + 1 : 0;
			monitor->ibus_limited = monitor->ibus_over_samples >= ACE6_UFCS_IBUS_OVER_SAMPLES;
		}
	}

	uint64_t gauge_ms = sample->gauge.sampled_ms;
	if (monitor->ibat_seen && gauge_ms - monitor->ibat_check_ms < ACE6_UFCS_IBAT_CHECK_MS)
		return true;
	monitor->ibat_seen = true;
	monitor->ibat_check_ms = gauge_ms;
	/* SN28 reports positive current when charging. The stock Oplus gauge
	 * topic uses the opposite sign. */
	monitor->ibat_over_samples = sample->gauge.current_ua > ACE6_UFCS_IBAT_OVER_UA ?
	    monitor->ibat_over_samples + 1 : 0;
	monitor->ibat_discharge_samples = sample->gauge.current_ua < -ACE6_UFCS_IBAT_DISCHARGE_UA ?
	    monitor->ibat_discharge_samples + 1 : 0;
	return monitor->ibat_over_samples < ACE6_UFCS_IBAT_STOP_SAMPLES &&
	    monitor->ibat_discharge_samples < ACE6_UFCS_IBAT_STOP_SAMPLES;
}

static inline enum ace6_ufcs_monitor_action
ace6_ufcs_monitor_protection(struct ace6_ufcs_monitor *monitor,
    const struct ace6_ufcs_monitor_sample *sample, uint64_t now, uint32_t *protection_ma)
{
	*protection_ma = 0;
	if (!monitor->active) return ACE6_UFCS_MONITOR_IDLE;
	/* SC8517 is the physical main pump. Both MOS observations must agree
	 * with the current BYPASS session. */
	if (monitor->stopping || !ace6_ufcs_same_session(monitor->session, sample->session) ||
	    !sample->gauge.pack_verified || !sample->gauge_safe || !sample->connector_safe ||
	    !sample->temperature_valid || !sample->adsp_mos_off || !sample->physical_mos_on ||
	    !ace6_ufcs_btb_observe(&monitor->btb, &sample->btb, now) || monitor->btb.tripped ||
	    sample->sampled_ms < monitor->armed_ms || sample->sampled_ms < monitor->ibus_sample_ms || now < sample->sampled_ms ||
	    now - sample->sampled_ms > ACE6_UFCS_MONITOR_MS || !sample->source.mv || !sample->source.ma ||
	    sample->temperature_sampled_ms < monitor->armed_ms || sample->temperature_sampled_ms < monitor->temperature_ms ||
	    now < sample->temperature_sampled_ms || now - sample->temperature_sampled_ms > ACE6_SN28_UFCS_MAX_AGE_MS ||
	    sample->gauge.sampled_ms < monitor->armed_ms || sample->gauge.sampled_ms < monitor->gauge_ms ||
	    now < sample->gauge.sampled_ms || now - sample->gauge.sampled_ms > ACE6_SN28_UFCS_MAX_AGE_MS ||
	    sample->gauge.cell_min_mv <= 0 || sample->gauge.cell_min_mv > ACE6_UFCS_TARGET_MV / 2 ||
	    now - monitor->armed_ms >= ACE6_UFCS_TIMEOUT_MS || !ace6_ufcs_monitor_check_current(monitor, sample))
		return ace6_ufcs_monitor_stop(monitor);
	monitor->gauge_ms = sample->gauge.sampled_ms;

	/* Temperature policy has an independent producer. A new value can
	 * reduce the limit while the source sample is still in use. */
	if (!monitor->temperature.initialized || sample->temperature_sampled_ms > monitor->temperature_ms) {
		monitor->temperature_ma = ace6_ufcs_temperature_vote(&monitor->temperature, sample->shell_temp_decic);
		monitor->temperature_ms = sample->temperature_sampled_ms;
	} else if (sample->shell_temp_decic != monitor->temperature.last_decic) {
		return ace6_ufcs_monitor_stop(monitor);
	}
	unsigned impedance_ms = monitor->fast_impedance ? ACE6_UFCS_IMPEDANCE_CHECK_MS : ACE6_UFCS_MONITOR_MS;
	if (!monitor->sampled || sample->sampled_ms - monitor->source_ms >= impedance_ms) {
		if (!ace6_ufcs_mos_vote(&monitor->impedance, &sample->source, sample->gauge.cell_min_mv,
		    &monitor->impedance_ma)) return ace6_ufcs_monitor_stop(monitor);
		monitor->source_ms = sample->sampled_ms;
		monitor->sampled = true;
	}

	*protection_ma = monitor->temperature_ma < monitor->impedance_ma ?
	    monitor->temperature_ma : monitor->impedance_ma;
	if (monitor->ibus_limited && *protection_ma > ACE6_UFCS_IBUS_OVER_LIMIT_MA)
		*protection_ma = ACE6_UFCS_IBUS_OVER_LIMIT_MA;
	return ACE6_UFCS_MONITOR_LIMIT;
}

static inline enum ace6_ufcs_monitor_action
ace6_ufcs_monitor_poll(struct ace6_ufcs_monitor *monitor, const struct ace6_ufcs_caps *caps,
    const struct ace6_ufcs_monitor_sample *sample, uint32_t target_mv, uint64_t now, uint32_t *ceiling_ma)
{
	*ceiling_ma = 0;
	uint32_t protection_ma;
	enum ace6_ufcs_monitor_action action = ace6_ufcs_monitor_protection(monitor, sample, now, &protection_ma);
	if (action != ACE6_UFCS_MONITOR_LIMIT) return action;
	uint32_t policy_ma = sample->strategy_ma < protection_ma ? sample->strategy_ma : protection_ma;
	*ceiling_ma = ace6_ufcs_source_ceiling_ma(caps, target_mv, policy_ma);
	if (!*ceiling_ma) return ace6_ufcs_monitor_stop(monitor);
	return ACE6_UFCS_MONITOR_LIMIT;
}

static inline enum ace6_ufcs_monitor_action
ace6_ufcs_monitor_current(struct ace6_ufcs_monitor *monitor, const struct ace6_ufcs_caps *caps,
    const struct ace6_ufcs_monitor_sample *sample, struct ace6_ufcs_request applied, uint64_t now,
    bool preliminary_impedance, bool fcl_active, struct ace6_ufcs_request *next)
{
	*next = (struct ace6_ufcs_request){ 0 };
	uint32_t protection_ma;
	enum ace6_ufcs_monitor_action action = ace6_ufcs_monitor_protection(monitor, sample, now, &protection_ma);
	if (action != ACE6_UFCS_MONITOR_LIMIT) return action;
	switch (ace6_ufcs_oplus_current_request(caps, applied, sample->strategy_ma, protection_ma,
	    preliminary_impedance, fcl_active, next)) {
	case ACE6_UFCS_CURRENT_HOLD: return ACE6_UFCS_MONITOR_LIMIT;
	case ACE6_UFCS_CURRENT_ADJUST: return ACE6_UFCS_MONITOR_ADJUST;
	default: return ace6_ufcs_monitor_stop(monitor);
	}
}

static inline bool
ace6_ufcs_monitor_finish_stop(struct ace6_ufcs_monitor *monitor, bool adsp_off, bool physical_off,
    bool physical_watchdog_disarmed)
{
	if (!monitor->stopping || !adsp_off || !physical_off ||
	    !physical_watchdog_disarmed) return false;
	*monitor = (struct ace6_ufcs_monitor){ 0 };
	return true;
}

struct ace6_ufcs_loaded_plan {
	struct ace6_ufcs_request request;
	uint64_t valid_through_ms;
	uint32_t protection_ma, non_fcl_ma;
};

/* Consume one coherent BYPASS sample. The curve and all safety votes must
 * be live before either the loaded 11 V transition or current adjustment.
 * The worker may use the ceiling to guard an in-flight SET while replanning. */
static inline enum ace6_ufcs_monitor_action
ace6_ufcs_monitor_plan(struct ace6_ufcs_monitor *monitor, struct ace6_ufcs_curve *curve,
    const struct ace6_ufcs_caps *caps, const struct ace6_ufcs_monitor_sample *sample,
    struct ace6_ufcs_request applied, uint32_t wired_ceiling_ma, uint64_t now,
    bool preliminary_impedance, bool fcl_enabled, struct ace6_ufcs_loaded_plan *plan)
{
	*plan = (struct ace6_ufcs_loaded_plan){ 0 };
	uint32_t protection_ma;
	enum ace6_ufcs_monitor_action action = ace6_ufcs_monitor_protection(monitor, sample, now, &protection_ma);
	if (action != ACE6_UFCS_MONITOR_LIMIT) return action;

	if (sample->full_temperature.cool_decic <= 0 || sample->gauge.cell_max_mv < sample->gauge.cell_min_mv)
		return ace6_ufcs_monitor_stop(monitor);
	const struct ace6_ufcs_curve_row *vote;
	enum ace6_ufcs_curve_result curve_result = ace6_ufcs_curve_step(curve, sample->session,
	    sample->gauge.cell_max_mv, sample->gauge.sampled_ms, &vote);
	if (curve_result == ACE6_UFCS_CURVE_EXIT) {
		monitor->full.votes = sample->full_temperature.warm ? ACE6_UFCS_FULL_WARM_RECHECK :
		    ace6_ufcs_full_voltage_vote(sample->shell_temp_decic);
		monitor->full.switch_to_ffc = true;
	}
	if (curve_result != ACE6_UFCS_CURVE_ACTIVE || vote->vbus_mv != ACE6_UFCS_TARGET_MV ||
	    ace6_ufcs_full_check(&monitor->full, sample->full_temperature, sample->shell_temp_decic,
	    &sample->gauge, vote->last_gear)) return ace6_ufcs_monitor_stop(monitor);
	if (wired_ceiling_ma < protection_ma) protection_ma = wired_ceiling_ma;
	protection_ma = ace6_ufcs_source_ceiling_ma(caps, vote->vbus_mv, protection_ma);
	const uint32_t non_fcl_ma = protection_ma;
	uint32_t fcl_ma = 0;
	if (fcl_enabled) {
		uint32_t target_ma = vote->ibus_ma < protection_ma ? vote->ibus_ma : protection_ma;
		if (monitor->fcl.limit_ma && monitor->fcl.limit_ma < target_ma) target_ma = monitor->fcl.limit_ma;
		fcl_ma = ace6_ufcs_fcl_update(&monitor->fcl, &sample->gauge, applied.ma, target_ma);
		if (fcl_ma && fcl_ma < protection_ma)
			protection_ma = ace6_ufcs_source_ceiling_ma(caps, vote->vbus_mv, fcl_ma);
	}
	if (protection_ma < ACE6_UFCS_CURRENT_MIN_MA) return ace6_ufcs_monitor_stop(monitor);

	struct ace6_ufcs_request request;
	if (applied.mv != vote->vbus_mv) {
		/* Stock keeps the last confirmed 800 mA through pump startup. */
		if (applied.mv <= ACE6_UFCS_START_MIN_MV || applied.mv > vote->vbus_mv ||
		    applied.ma != ACE6_UFCS_START_MA ||
		    ace6_ufcs_source_ceiling_ma(caps, applied.mv, applied.ma) != applied.ma ||
		    !ace6_ufcs_start_request(caps, vote->vbus_mv,
		    vote->ibus_ma < protection_ma ? vote->ibus_ma : protection_ma, &request))
			return ace6_ufcs_monitor_stop(monitor);
		action = ACE6_UFCS_MONITOR_ADJUST;
	} else {
		enum ace6_ufcs_current_action current = ace6_ufcs_oplus_current_request(caps, applied, vote->ibus_ma,
		    protection_ma, preliminary_impedance, fcl_ma != 0, &request);
		if (current == ACE6_UFCS_CURRENT_STOP) return ace6_ufcs_monitor_stop(monitor);
		action = current == ACE6_UFCS_CURRENT_ADJUST ? ACE6_UFCS_MONITOR_ADJUST : ACE6_UFCS_MONITOR_LIMIT;
	}
	const uint64_t expiry[] = {
		sample->sampled_ms + ACE6_UFCS_MONITOR_MS,
		sample->btb.started_ms + ACE6_UFCS_MONITOR_MS,
		sample->gauge.sampled_ms + ACE6_SN28_UFCS_MAX_AGE_MS,
		sample->temperature_sampled_ms + ACE6_SN28_UFCS_MAX_AGE_MS,
		monitor->armed_ms + ACE6_UFCS_TIMEOUT_MS - 1,
	};
	uint64_t valid_through_ms = expiry[0];
	for (unsigned i = 1; i < sizeof(expiry) / sizeof(expiry[0]); i++) {
		if (expiry[i] < valid_through_ms) valid_through_ms = expiry[i];
	}
	*plan = (struct ace6_ufcs_loaded_plan){ .request = request, .protection_ma = protection_ma,
		.non_fcl_ma = non_fcl_ma, .valid_through_ms = valid_through_ms };
	return action;
}

#endif
