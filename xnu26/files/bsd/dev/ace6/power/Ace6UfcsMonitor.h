/* SPDX-License-Identifier: MIT */
#ifndef ACE6_UFCS_MONITOR_H
#define ACE6_UFCS_MONITOR_H

#include "../adsp/Ace6UfcsWire.h"
#include "Ace6UfcsBtb.h"
#include "Ace6UfcsTemperature.h"

/* The worker must obtain each input independently. Source data and both MOS
 * reads must describe the current BYPASS session. The temperature vote comes
 * from the public charging layer's shell temperature, independently of the
 * gauge, connector and BTB protections. A zero curve vote requests exit. */
struct ace6_ufcs_monitor_sample {
	struct ace6_ufcs_session_id session;
	uint64_t sampled_ms;
	struct ace6_ufcs_source_info source;
	struct ace6_ufcs_btb_sample btb;
	int32_t cell_min_mv, shell_temp_decic;
	uint32_t strategy_ma;
	bool pack_verified, gauge_safe, connector_safe, temperature_valid;
	bool adsp_mos_off, physical_mos_on;
};

struct ace6_ufcs_monitor {
	struct ace6_ufcs_session_id session;
	struct ace6_ufcs_impedance impedance;
	struct ace6_ufcs_temperature temperature;
	uint64_t armed_ms, source_ms, btb_ms;
	uint32_t impedance_ma, temperature_ma;
	unsigned btb_hot_samples;
	bool active, sampled, stopping;
};

enum ace6_ufcs_monitor_action {
	ACE6_UFCS_MONITOR_IDLE, ACE6_UFCS_MONITOR_LIMIT,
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
		.impedance_ma = ACE6_UFCS_BOARD_MAX_MA, .btb_ms = btb->started_ms,
	};
	return true;
}

static inline enum ace6_ufcs_monitor_action
ace6_ufcs_monitor_stop(struct ace6_ufcs_monitor *monitor)
{
	monitor->stopping = true;
	return ACE6_UFCS_MONITOR_STOP;
}

/* SC8517 is the physical main pump. Unknown or unexpected ADSP MOS state
 * prevents taking or retaining the high-power path. */
static inline enum ace6_ufcs_monitor_action
ace6_ufcs_monitor_poll(struct ace6_ufcs_monitor *monitor, const struct ace6_ufcs_caps *caps,
    const struct ace6_ufcs_monitor_sample *sample, uint32_t target_mv, uint64_t now, uint32_t *ceiling_ma)
{
	*ceiling_ma = 0;
	if (!monitor->active) return ACE6_UFCS_MONITOR_IDLE;
	if (monitor->stopping || !ace6_ufcs_same_session(monitor->session, sample->session) ||
	    !sample->pack_verified || !sample->gauge_safe || !sample->connector_safe ||
	    !sample->temperature_valid || !sample->adsp_mos_off || !sample->physical_mos_on ||
	    !ace6_ufcs_btb_fresh(&sample->btb, now) || sample->btb.started_ms < monitor->btb_ms ||
	    sample->sampled_ms < monitor->armed_ms || sample->sampled_ms < monitor->source_ms || now < sample->sampled_ms ||
	    now - sample->sampled_ms > ACE6_UFCS_MONITOR_MS || !sample->source.mv || !sample->source.ma ||
	    sample->cell_min_mv <= 0 || sample->cell_min_mv > ACE6_UFCS_TARGET_MV / 2)
		return ace6_ufcs_monitor_stop(monitor);

	if (!monitor->sampled || sample->sampled_ms - monitor->source_ms >= ACE6_UFCS_MONITOR_MS) {
		if (sample->btb.started_ms > monitor->btb_ms) {
			monitor->btb_ms = sample->btb.started_ms;
			monitor->btb_hot_samples = ace6_ufcs_btb_hot(&sample->btb) ? monitor->btb_hot_samples + 1 : 0;
			if (monitor->btb_hot_samples == ACE6_UFCS_BTB_HOT_SAMPLES) return ace6_ufcs_monitor_stop(monitor);
		}
		if (!ace6_ufcs_mos_vote(&monitor->impedance, &sample->source, sample->cell_min_mv,
		    &monitor->impedance_ma)) return ace6_ufcs_monitor_stop(monitor);
		monitor->temperature_ma = ace6_ufcs_temperature_vote(&monitor->temperature, sample->shell_temp_decic);
		monitor->source_ms = sample->sampled_ms;
		monitor->sampled = true;
	}

	uint32_t policy_ma = sample->strategy_ma;
	if (monitor->temperature_ma < policy_ma) policy_ma = monitor->temperature_ma;
	if (monitor->impedance_ma < policy_ma) policy_ma = monitor->impedance_ma;
	*ceiling_ma = ace6_ufcs_source_ceiling_ma(caps, target_mv, policy_ma);
	if (!*ceiling_ma) return ace6_ufcs_monitor_stop(monitor);
	return ACE6_UFCS_MONITOR_LIMIT;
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

#endif
