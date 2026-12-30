/* SPDX-License-Identifier: MIT */
#ifndef ACE6_UFCS_BTB_H
#define ACE6_UFCS_BTB_H

#include <stdbool.h>
#include <stdint.h>

/* Stock PLQ110 CP and connector limits are expressed in whole degrees. */
enum {
	ACE6_UFCS_MONITOR_MS = 500,
	ACE6_UFCS_BTB_LIMIT_MC = 80000,
	ACE6_UFCS_BTB_HOT_SAMPLES = 10,
};

struct ace6_ufcs_btb_sample {
	uint64_t started_ms, sampled_ms;
	int32_t battery_mc, usb_mc, mos_mc;
	bool valid;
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

#endif
