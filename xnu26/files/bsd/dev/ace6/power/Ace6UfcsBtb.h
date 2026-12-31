/* SPDX-License-Identifier: MIT */
#ifndef ACE6_UFCS_BTB_H
#define ACE6_UFCS_BTB_H

#include <stdbool.h>
#include <stdint.h>

/* Stock PLQ110 CP and connector limits are expressed in whole degrees. */
enum {
	ACE6_UFCS_MONITOR_MS = 500,
	ACE6_UFCS_BTB_CHECK_MS = 1000,
	ACE6_UFCS_BTB_LIMIT_MC = 80000,
	ACE6_UFCS_BTB_HOT_SAMPLES = 10,
	ACE6_UFCS_BTB_VOTE_SAMPLES = 8,
	/* The first qualified observation is also the first disable vote. */
	ACE6_UFCS_BTB_STOP_SAMPLES = ACE6_UFCS_BTB_HOT_SAMPLES + ACE6_UFCS_BTB_VOTE_SAMPLES - 1,
	ACE6_UFCS_BTB_FALLBACK_ICL_UA = 1000000,
};

struct ace6_ufcs_btb_sample {
	uint64_t started_ms, sampled_ms;
	int32_t battery_mc, usb_mc, mos_mc;
	bool valid;
};

struct ace6_ufcs_btb_window {
	uint64_t started_ms, checked_slot;
	unsigned hot_samples;
	bool seen, tripped;
};

static inline bool
ace6_ufcs_btb_fresh(const struct ace6_ufcs_btb_sample *sample, uint64_t now_ms)
{
	return sample->valid && sample->started_ms <= sample->sampled_ms &&
	    sample->sampled_ms <= now_ms && now_ms - sample->started_ms <= ACE6_UFCS_MONITOR_MS;
}

static inline bool
ace6_ufcs_btb_hot(const struct ace6_ufcs_btb_sample *sample)
{
	return sample->battery_mc >= ACE6_UFCS_BTB_LIMIT_MC ||
	    sample->usb_mc >= ACE6_UFCS_BTB_LIMIT_MC || sample->mos_mc >= ACE6_UFCS_BTB_LIMIT_MC;
}

/* Stock evaluates the debounce on whole-second boundaries. Each count
 * also requires a different ADC conversion group. */
static inline bool
ace6_ufcs_btb_observe(struct ace6_ufcs_btb_window *window, const struct ace6_ufcs_btb_sample *sample,
    uint64_t now_ms)
{
	if (!ace6_ufcs_btb_fresh(sample, now_ms) || (window->seen && sample->started_ms < window->started_ms))
		return false;
	uint64_t slot = now_ms / ACE6_UFCS_BTB_CHECK_MS;
	if (!window->seen || (slot > window->checked_slot && sample->started_ms > window->started_ms)) {
		window->seen = true;
		window->started_ms = sample->started_ms;
		window->checked_slot = slot;
		if (!window->tripped) {
			window->hot_samples = ace6_ufcs_btb_hot(sample) ? window->hot_samples + 1 : 0;
			window->tripped = window->hot_samples >= ACE6_UFCS_BTB_STOP_SAMPLES;
		}
	}
	return true;
}

#endif
