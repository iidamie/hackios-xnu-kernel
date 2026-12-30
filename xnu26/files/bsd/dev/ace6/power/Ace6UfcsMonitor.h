/* SPDX-License-Identifier: MIT */
#ifndef ACE6_UFCS_MONITOR_H
#define ACE6_UFCS_MONITOR_H

#include "../adsp/Ace6UfcsWire.h"
#include "Ace6UfcsLimits.h"

/* Use the stock monitor cadence. Treat one missed refresh interval as a
 * host-side stop condition, independent of firmware watchdog configuration. */
enum { ACE6_UFCS_MONITOR_MS = 500, ACE6_UFCS_REFRESH_DEADLINE_MS = 2 * ACE6_UFCS_MONITOR_MS };

/* The worker must obtain each input independently. Source data and both MOS
 * reads must describe the current BYPASS session. The temperature vote comes
 * from the stock shell-temperature strategy, independently of the gauge and
 * connector protections. A zero strategy or temperature vote requests exit. */
struct ace6_ufcs_monitor_sample {
	struct ace6_ufcs_session_id session;
	uint64_t sampled_ms;
	struct ace6_ufcs_source_info source;
	int32_t cell_min_mv;
	uint32_t strategy_ma, temperature_ma;
	bool pack_verified, gauge_safe, connector_safe, temperature_valid;
	bool adsp_mos_on, physical_mos_on;
};

struct ace6_ufcs_monitor {
	struct ace6_ufcs_session_id session;
	struct ace6_ufcs_impedance impedance;
	uint64_t armed_ms, refreshed_ms, source_ms;
	uint32_t impedance_ma;
	bool active, sampled, refresh_pending, stopping;
};

enum ace6_ufcs_monitor_action {
	ACE6_UFCS_MONITOR_IDLE, ACE6_UFCS_MONITOR_LIMIT,
	ACE6_UFCS_MONITOR_REFRESH_ADSP, ACE6_UFCS_MONITOR_STOP,
};

static inline bool
ace6_ufcs_monitor_begin(struct ace6_ufcs_monitor *monitor, struct ace6_ufcs_session_id verified,
    struct ace6_ufcs_session_id live, enum ace6_ufcs_verdict verdict, uint64_t armed_ms)
{
	if (monitor->active || verdict != ACE6_UFCS_VERIFIED || !ace6_ufcs_same_session(verified, live))
		return false;
	*monitor = (struct ace6_ufcs_monitor){
		.session = live, .active = true, .armed_ms = armed_ms, .refreshed_ms = armed_ms,
		.impedance_ma = ACE6_UFCS_BOARD_MAX_MA,
	};
	return true;
}

static inline enum ace6_ufcs_monitor_action
ace6_ufcs_monitor_stop(struct ace6_ufcs_monitor *monitor)
{
	monitor->stopping = true;
	return ACE6_UFCS_MONITOR_STOP;
}

/* Return the quantized current ceiling and at most one outstanding watchdog
 * operation. Firmware MOS renewal reasserts the ADSP work bit only after
 * reading it as active. The SC8517 physical watchdog is a separate control. */
static inline enum ace6_ufcs_monitor_action
ace6_ufcs_monitor_poll(struct ace6_ufcs_monitor *monitor, const struct ace6_ufcs_caps *caps,
    const struct ace6_ufcs_monitor_sample *sample, uint32_t target_mv, uint64_t now, uint32_t *ceiling_ma)
{
	*ceiling_ma = 0;
	if (!monitor->active) return ACE6_UFCS_MONITOR_IDLE;
	if (monitor->stopping || !ace6_ufcs_same_session(monitor->session, sample->session) ||
	    !sample->pack_verified || !sample->gauge_safe || !sample->connector_safe ||
	    !sample->temperature_valid || !sample->adsp_mos_on || !sample->physical_mos_on ||
	    sample->sampled_ms < monitor->armed_ms || sample->sampled_ms < monitor->source_ms || now < sample->sampled_ms ||
	    now - sample->sampled_ms > ACE6_UFCS_MONITOR_MS || !sample->source.mv || !sample->source.ma ||
	    sample->cell_min_mv <= 0 || sample->cell_min_mv > ACE6_UFCS_TARGET_MV / 2 ||
	    now < monitor->refreshed_ms || now - monitor->refreshed_ms >= ACE6_UFCS_REFRESH_DEADLINE_MS)
		return ace6_ufcs_monitor_stop(monitor);

	if (!monitor->sampled || sample->sampled_ms - monitor->source_ms >= ACE6_UFCS_MONITOR_MS) {
		if (!ace6_ufcs_mos_vote(&monitor->impedance, &sample->source, sample->cell_min_mv,
		    &monitor->impedance_ma)) return ace6_ufcs_monitor_stop(monitor);
		monitor->source_ms = sample->sampled_ms;
		monitor->sampled = true;
	}

	uint32_t policy_ma = sample->strategy_ma;
	if (sample->temperature_ma < policy_ma) policy_ma = sample->temperature_ma;
	if (monitor->impedance_ma < policy_ma) policy_ma = monitor->impedance_ma;
	*ceiling_ma = ace6_ufcs_source_ceiling_ma(caps, target_mv, policy_ma);
	if (!*ceiling_ma) return ace6_ufcs_monitor_stop(monitor);
	if (monitor->refresh_pending || now - monitor->refreshed_ms < ACE6_UFCS_MONITOR_MS)
		return ACE6_UFCS_MONITOR_LIMIT;

	monitor->refresh_pending = true;
	return ACE6_UFCS_MONITOR_REFRESH_ADSP;
}

static inline void
ace6_ufcs_monitor_refreshed(struct ace6_ufcs_monitor *monitor, struct ace6_ufcs_session_id live,
    bool acknowledged, uint64_t now)
{
	if (!monitor->refresh_pending) return;
	monitor->refresh_pending = false;
	if (monitor->stopping || !acknowledged || !ace6_ufcs_same_session(monitor->session, live) ||
	    now < monitor->refreshed_ms || now - monitor->refreshed_ms >= ACE6_UFCS_REFRESH_DEADLINE_MS) {
		ace6_ufcs_monitor_stop(monitor);
		return;
	}
	monitor->refreshed_ms = now;
}

static inline bool
ace6_ufcs_monitor_finish_stop(struct ace6_ufcs_monitor *monitor, bool adsp_off, bool physical_off,
    bool physical_watchdog_disarmed)
{
	if (!monitor->stopping || monitor->refresh_pending || !adsp_off || !physical_off ||
	    !physical_watchdog_disarmed) return false;
	*monitor = (struct ace6_ufcs_monitor){ 0 };
	return true;
}

#endif
