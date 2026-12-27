/* SPDX-License-Identifier: MIT */
#ifndef ACE6_USB_TEMP_POLICY_H
#define ACE6_USB_TEMP_POLICY_H

#include <stdbool.h>
#include <stdint.h>

/* PLQ110 USB temperature protection v2, normal boot, <=5 A battery current.
 * SDP and DCP FCC limits (<=2.2 A) stay in this stock low-current branch.
 * See the live oplus,mms_wired node and OnePlus oplus_mms_wired.c. */
enum {
	ACE6_USBTEMP_MONITOR_MS = 50,
	ACE6_USBTEMP_CONFIRM_MS = 5,
	ACE6_USBTEMP_RECOVERY_MS = 2000,
	ACE6_USBTEMP_RECOVERY_POLLS = 30,
};

enum ace6_usbtemp_trip {
	ACE6_USBTEMP_NO_TRIP, ACE6_USBTEMP_ABSOLUTE, ACE6_USBTEMP_RELATIVE, ACE6_USBTEMP_RISE,
};

enum ace6_usbtemp_recovery {
	ACE6_USBTEMP_RECOVERY_IDLE, ACE6_USBTEMP_RECOVERY_CHECKING,
	ACE6_USBTEMP_RECOVERY_COOL, ACE6_USBTEMP_RECOVERY_EXPIRED,
};

struct ace6_usbtemp_policy {
	enum ace6_usbtemp_trip trip, checking;
	enum ace6_usbtemp_recovery recovery;
	bool cooldown;
	uint8_t warm[2], cool[2], hits[2];
	uint8_t remaining, history, recovery_polls;
	int16_t baseline[2], threshold[2];
	uint64_t last_monitor_ms;
};

static inline bool
ace6_usbtemp_ntc_valid(int temperature)
{
	/* The 855 table covers -20..125 C, but stock excludes the 100 C
	 * sentinel and higher values from overheat confirmation. */
	return temperature >= -20 && temperature < 100;
}

static inline bool
ace6_usbtemp_pair_safe(bool sample_valid, int left, int right)
{
	return sample_valid && ace6_usbtemp_ntc_valid(left) && ace6_usbtemp_ntc_valid(right);
}

static inline void
ace6_usbtemp_clear_history(struct ace6_usbtemp_policy *policy)
{
	policy->checking = ACE6_USBTEMP_NO_TRIP;
	policy->remaining = policy->history = 0;
	for (unsigned side = 0; side < 2; side++) {
		policy->warm[side] = policy->cool[side] = policy->hits[side] = 0;
	}
}

static inline void
ace6_usbtemp_cooldown(struct ace6_usbtemp_policy *policy, const int16_t ntc[2],
    int battery_c, bool battery_valid)
{
	bool in_range[2];
	for (unsigned side = 0; side < 2; side++) {
		const int t = ntc[side];
		const int gap = t - battery_c;
		in_range[side] = t >= 30 && ace6_usbtemp_ntc_valid(t);
		if (in_range[side] && (t >= 54 || (battery_valid && gap >= 12))) {
			if (policy->warm[side] < 3) policy->warm[side]++;
			policy->cool[side] = 0;
		} else if (ace6_usbtemp_ntc_valid(t) && battery_valid && t <= 48 && gap <= 6) {
			if (policy->cool[side] < 3) policy->cool[side]++;
			policy->warm[side] = 0;
		}
	}

	bool next = policy->cooldown;
	if (!in_range[0] && !in_range[1] && ace6_usbtemp_ntc_valid(ntc[0]) &&
	    ace6_usbtemp_ntc_valid(ntc[1]) && battery_valid) {
		next = false;
		policy->warm[0] = policy->warm[1] = policy->cool[0] = policy->cool[1] = 0;
	} else if (policy->warm[0] == 3 || policy->warm[1] == 3) {
		next = true;
	} else if (policy->cool[0] == 3 && policy->cool[1] == 3 && battery_valid &&
	    ace6_usbtemp_ntc_valid(ntc[0]) && ace6_usbtemp_ntc_valid(ntc[1])) {
		next = false;
	}
	if (next != policy->cooldown) {
		policy->cooldown = next;
		policy->warm[0] = policy->warm[1] = policy->cool[0] = policy->cool[1] = 0;
	}
}

static inline bool
ace6_usbtemp_begin_check(struct ace6_usbtemp_policy *policy, const int16_t ntc[2],
    enum ace6_usbtemp_trip kind, int left, int right)
{
	policy->threshold[0] = left;
	policy->threshold[1] = right;
	for (unsigned side = 0; side < 2; side++) {
		policy->hits[side] = ace6_usbtemp_ntc_valid(ntc[side]) && ntc[side] >= policy->threshold[side];
	}
	if (!policy->hits[0] && !policy->hits[1]) return false;
	policy->checking = kind;
	policy->remaining = kind == ACE6_USBTEMP_ABSOLUTE ? 2 : 3;
	return true;
}

static inline unsigned
ace6_usbtemp_confirm(struct ace6_usbtemp_policy *policy, const int16_t ntc[2])
{
	for (unsigned side = 0; side < 2; side++) {
		if (ace6_usbtemp_ntc_valid(ntc[side]) && ntc[side] >= policy->threshold[side]) policy->hits[side]++;
	}
	if (--policy->remaining) return ACE6_USBTEMP_CONFIRM_MS;
	for (unsigned side = 0; side < 2; side++) {
		if (policy->hits[side] >= 3 && (policy->checking != ACE6_USBTEMP_RISE ||
		    (ntc[side] > 30 && ace6_usbtemp_ntc_valid(ntc[side])))) {
			policy->trip = policy->checking;
			policy->recovery = ACE6_USBTEMP_RECOVERY_CHECKING;
		}
	}
	if (policy->checking == ACE6_USBTEMP_RISE && policy->trip) policy->history = 0;
	policy->checking = ACE6_USBTEMP_NO_TRIP;
	return policy->trip ? ACE6_USBTEMP_RECOVERY_MS : ACE6_USBTEMP_MONITOR_MS;
}

static inline unsigned
ace6_usbtemp_observe(struct ace6_usbtemp_policy *policy, uint64_t now_ms, const int16_t ntc[2],
    bool pair_valid, int32_t battery_centi, bool battery_valid)
{
	if (policy->trip) {
		/* This is a thermal observation only. A CC recovery event and
		 * verified hardware restoration are required to release a trip. */
		if (policy->recovery == ACE6_USBTEMP_RECOVERY_COOL) {
			/* Hardware restoration may need a transport retry. Keep the
			 * thermal verdict current until that restoration is confirmed. */
			if (!pair_valid || !ace6_usbtemp_ntc_valid(ntc[0]) || !ace6_usbtemp_ntc_valid(ntc[1]) ||
			    ntc[0] >= 55 || ntc[1] >= 55) policy->recovery = ACE6_USBTEMP_RECOVERY_CHECKING;
			return ACE6_USBTEMP_RECOVERY_MS;
		}
		if (policy->recovery != ACE6_USBTEMP_RECOVERY_CHECKING) return 0;
		if (++policy->recovery_polls >= ACE6_USBTEMP_RECOVERY_POLLS) {
			policy->recovery = ACE6_USBTEMP_RECOVERY_EXPIRED;
		} else if (pair_valid && ace6_usbtemp_ntc_valid(ntc[0]) && ace6_usbtemp_ntc_valid(ntc[1]) &&
		    ntc[0] < 55 && ntc[1] < 55) {
			policy->recovery = ACE6_USBTEMP_RECOVERY_COOL;
		}
		return policy->recovery == ACE6_USBTEMP_RECOVERY_EXPIRED ? 0 : ACE6_USBTEMP_RECOVERY_MS;
	}

	/* A stalled sampler cannot continue a short confirmation or a rise
	 * window using pre-stall readings. Keep any existing cooldown vote. */
	if (!pair_valid || now_ms - policy->last_monitor_ms > 2 * ACE6_USBTEMP_MONITOR_MS) {
		ace6_usbtemp_clear_history(policy);
	}
	policy->last_monitor_ms = now_ms;
	if (!pair_valid) return ACE6_USBTEMP_MONITOR_MS;
	if (policy->checking) return ace6_usbtemp_confirm(policy, ntc);

	/* Gauge temperature is centidegrees; stock compares whole degrees.
	 * Its initial battery fallback is 25 C and relative rise is withheld
	 * until the gauge is ready. Never use the fallback to relax cooldown. */
	const int battery_c = battery_valid ? battery_centi / 100 : 25;
	ace6_usbtemp_cooldown(policy, ntc, battery_c, battery_valid);
	const bool relative = battery_c > 50;
	const int hot = relative ? battery_c + 7 : 57;
	if (ace6_usbtemp_begin_check(policy, ntc,
	    relative ? ACE6_USBTEMP_RELATIVE : ACE6_USBTEMP_ABSOLUTE, hot, hot)) {
		policy->history = 0;
		return ACE6_USBTEMP_CONFIRM_MS;
	}

	bool rise_gap = false;
	for (unsigned side = 0; side < 2; side++) {
		if (ace6_usbtemp_ntc_valid(ntc[side]) && ntc[side] - battery_c >= 12) rise_gap = true;
	}
	if (!battery_valid || !rise_gap) {
		policy->history = 0;
		return ACE6_USBTEMP_MONITOR_MS;
	}
	const unsigned window = ntc[0] < 40 && ntc[1] < 40 ? 10 : 30;
	if (!policy->history || policy->history > window) {
		policy->baseline[0] = ntc[0];
		policy->baseline[1] = ntc[1];
	}
	/* Keep a sensor fault out of the rise baseline. The other channel
	 * can still detect a real rise using its own valid history. */
	if (policy->history > window) policy->history = 0;
	policy->history++;
	const int left = ace6_usbtemp_ntc_valid(policy->baseline[0]) ? policy->baseline[0] + 3 : 100;
	const int right = ace6_usbtemp_ntc_valid(policy->baseline[1]) ? policy->baseline[1] + 3 : 100;
	return ace6_usbtemp_begin_check(policy, ntc, ACE6_USBTEMP_RISE, left, right) ?
	       ACE6_USBTEMP_CONFIRM_MS : ACE6_USBTEMP_MONITOR_MS;
}

#endif
