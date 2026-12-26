/* SPDX-License-Identifier: MIT */
/* PLQ110 battery telemetry on the existing ADSP worker. No charger control. */
#include <kern/clock.h>
#include <kern/locks.h>
#include <mach/mach_time.h>
#include <pexpert/pexpert.h>
#include <sys/errno.h>
#include <string.h>
#include <sys/ace6_adsp.h>
#include <sys/ace6_battery.h>
#include <sys/board/input.h>
#include "../adsp/ace6_adsp_pmic.h"

extern void hakios_tl(const char *format, ...) __printflike(1, 2);

enum {
	BATT_RESPONSE_MS = 1000, BATT_PERIOD_MS = 2000, BATT_INITIAL_MS = 15000,
	BATT_USB_FRESH_MS = 10000, BATT_USB_DETAIL_RETRY_MS = 10000,
};
static const unsigned battery_round[] = {
	ACE6_USB_ONLINE, ACE6_BATT_PRESENT, ACE6_BATT_CAPACITY, ACE6_BATT_VOLTAGE, ACE6_BATT_CURRENT,
	ACE6_BATT_TEMP, ACE6_USB_VOLTAGE, ACE6_USB_CURRENT, ACE6_USB_TYPE, ACE6_BATT_STATUS, ACE6_USB_ONLINE,
};
static const unsigned usb_round[] = {
	ACE6_USB_IN_STATUS, ACE6_USB_VOLTAGE, ACE6_USB_CURRENT, ACE6_USB_TYPE, ACE6_USB_IN_STATUS,
};
static const unsigned charge_probe_round[] = {
	ACE6_USB_IN_STATUS, ACE6_USB_VOLTAGE, ACE6_USB_CURRENT, ACE6_USB_TYPE,
	ACE6_BATT_STATUS, ACE6_BATT_CHG_EN, ACE6_BATT_CAPACITY, ACE6_USB_IN_STATUS,
};
static const unsigned charge_policy_round[] = {
	ACE6_USB_IN_STATUS, ACE6_USB_VOLTAGE, ACE6_USB_CURRENT, ACE6_USB_TYPE,
	ACE6_BATT_STATUS, ACE6_BATT_CHG_EN, ACE6_BATT_STATUS, ACE6_USB_IN_STATUS,
};
static LCK_GRP_DECLARE(usb_lock_group, "ace6-battery-usb");
static LCK_MTX_DECLARE(usb_lock, &usb_lock_group);
static struct ace6_battery_usb usb_sample = {
	.online = -1, .voltage_uv = -1, .current_ua = -1, .type = -1,
};
static uint64_t usb_updated_ms;
static uint32_t usb_generation;

/* Only the ADSP worker accesses this state. The GLINK transport owns the reply slot. */
static struct {
	int32_t value[ACE6_BATT_QUERY_COUNT];
	bool charge_probe_timed_out[ACE6_BATT_QUERY_COUNT];
	uint64_t usb_detail_retry_ms[ACE6_BATT_QUERY_COUNT];
	int32_t first_online, first_charge_status, last_external, last_status;
	unsigned step;
	uint64_t due_ms, deadline_ms, initial_ms;
	bool waiting, confirmed, initial_warned, usb_only, usb_dirty, charge_probe, charge_policy;
} battery;

static uint64_t
battery_now_ms(void)
{
	uint64_t ns;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / NSEC_PER_MSEC;
}

unsigned
ace6_battery_mode(void)
{
	uint32_t enabled = 0;
	PE_parse_boot_argn("ace6_battmgr", &enabled, sizeof(enabled));
	return enabled;
}

static bool
battery_enabled(void)
{
	unsigned mode = ace6_battery_mode();
	return mode == ACE6_BATTERY_PMIC || ace6_battery_is_sn28(mode);
}

static bool
battery_start(void)
{
	battery.initial_ms = battery_now_ms() + BATT_INITIAL_MS;
	unsigned mode = ace6_battery_mode();
	battery.usb_only = ace6_battery_is_sn28(mode);
	battery.charge_probe = mode == ACE6_BATTERY_SN28_CHARGE_PROBE;
	battery.charge_policy = mode == ACE6_BATTERY_SN28_CHARGE_POLICY;
	return ace6_adsp_pmic_start(battery.usb_only);
}

uint32_t
ace6_battery_usb_generation(void)
{
	return __atomic_load_n(&usb_generation, __ATOMIC_ACQUIRE);
}

struct ace6_battery_usb
ace6_battery_usb_snapshot(void)
{
	struct ace6_battery_usb sample = {
		.online = -1, .voltage_uv = -1, .current_ua = -1, .type = -1,
	};
	lck_mtx_lock(&usb_lock);
	if (usb_sample.online >= 0 && battery_now_ms() - usb_updated_ms < BATT_USB_FRESH_MS) {
		sample = usb_sample;
	}
	sample.generation = ace6_battery_usb_generation();
	lck_mtx_unlock(&usb_lock);
	return sample;
}

static void
battery_invalidate_charge_status(void)
{
	if (!battery.charge_policy) return;
	lck_mtx_lock(&usb_lock);
	bool changed = usb_sample.status != ACE6_BATT_STATUS_UNKNOWN;
	if (changed) {
		usb_sample.status = ACE6_BATT_STATUS_UNKNOWN;
		__atomic_add_fetch(&usb_generation, 1, __ATOMIC_RELEASE);
	}
	lck_mtx_unlock(&usb_lock);
	if (changed) ace6_sn28_usb_changed();
}

/* This is a candidate firmware state, not Android's COMM_ITEM_BATT_STATUS.
 * The original output setter encodes disabled/paused as 0 and enabled as 1.
 * An enabled output neither establishes charging nor rules out FULL. */
static int32_t
battery_charge_status(void)
{
	int32_t status = battery.value[ACE6_BATT_STATUS];
	int32_t enabled = battery.value[ACE6_BATT_CHG_EN];
	if (status != battery.first_charge_status ||
	    status < ACE6_BATT_STATUS_CHARGING || status > ACE6_BATT_STATUS_FULL ||
	    enabled < 0 || (status == ACE6_BATT_STATUS_CHARGING && !enabled)) {
		return ACE6_BATT_STATUS_UNKNOWN;
	}
	return status;
}

static void
battery_publish_usb(uint64_t now, int32_t present, bool with_telemetry)
{
	struct ace6_battery_usb sample = {
		.online = present, .voltage_uv = -1, .current_ua = -1, .type = -1,
	};
	if (with_telemetry && present) {
		sample.voltage_uv = battery.value[ACE6_USB_VOLTAGE];
		sample.current_ua = battery.value[ACE6_USB_CURRENT];
		sample.type = battery.value[ACE6_USB_TYPE];
		if (battery.charge_policy) sample.status = battery_charge_status();
	}
	lck_mtx_lock(&usb_lock);
	bool input_changed = present != usb_sample.online;
	bool changed = input_changed || now - usb_updated_ms >= BATT_USB_FRESH_MS ||
	    (with_telemetry && (sample.status != usb_sample.status || sample.type != usb_sample.type ||
	    (sample.voltage_uv < 0) != (usb_sample.voltage_uv < 0) ||
	    (sample.current_ua < 0) != (usb_sample.current_ua < 0)));
	if (changed || with_telemetry) {
		usb_sample = sample;
		usb_updated_ms = now;
	}
	if (changed) __atomic_add_fetch(&usb_generation, 1, __ATOMIC_RELEASE);
	lck_mtx_unlock(&usb_lock);
	if (input_changed) {
		memset(battery.usb_detail_retry_ms, 0, sizeof(battery.usb_detail_retry_ms));
		if (battery.charge_probe) {
			memset(battery.charge_probe_timed_out, 0, sizeof(battery.charge_probe_timed_out));
		}
	}
	if (changed) ace6_sn28_usb_changed();
	if (input_changed) hakios_tl("ace6-battery: PMIC USB input present=%d\n", present);
	battery.confirmed = true;
}

static void
battery_publish(void)
{
	const int32_t *value = battery.value;
	struct hakios_battery_state state = {
		.size = sizeof(state),
		.percent_hundredths = value[ACE6_BATT_CAPACITY],
		.voltage_uv = value[ACE6_BATT_VOLTAGE],
		.current_ua = value[ACE6_BATT_CURRENT],
		.temperature_hundredths = value[ACE6_BATT_TEMP],
		.present = value[ACE6_BATT_PRESENT],
		.external = value[ACE6_USB_ONLINE],
		.status = value[ACE6_BATT_STATUS],
		.usb_type = value[ACE6_USB_TYPE],
		.usb_voltage_uv = value[ACE6_USB_VOLTAGE],
		.usb_current_ua = value[ACE6_USB_CURRENT],
	};
	hakios_battery_report(&state);
	if (!battery.confirmed || state.external != battery.last_external || state.status != battery.last_status) {
		hakios_tl("ace6-battery: PMIC sample soc=%d/100%% present=%d external=%d status=%d "
		    "battery_uV=%d battery_uA=%d temp_centi=%d usb_type=%d usb_uV=%d usb_uA=%d\n",
		    state.percent_hundredths, state.present, state.external, state.status,
		    state.voltage_uv, state.current_ua, state.temperature_hundredths,
		    state.usb_type, state.usb_voltage_uv, state.usb_current_ua);
	}
	battery.confirmed = true;
	battery.last_external = state.external;
	battery.last_status = state.status;
}

static bool
battery_usb_detail(unsigned query)
{
	return query == ACE6_USB_VOLTAGE || query == ACE6_USB_CURRENT || query == ACE6_USB_TYPE;
}

static bool
battery_probe_query(unsigned query)
{
	return battery.charge_probe &&
	    (query == ACE6_BATT_STATUS || query == ACE6_BATT_CHG_EN || query == ACE6_BATT_CAPACITY);
}

static bool
battery_policy_query(unsigned query)
{
	return battery.charge_policy && (query == ACE6_BATT_STATUS || query == ACE6_BATT_CHG_EN);
}

static void
battery_restart(uint64_t deadline_ms)
{
	battery.step = 0;
	battery.due_ms = deadline_ms;
	battery.value[ACE6_USB_VOLTAGE] = battery.usb_only ? -1 : 0;
	battery.value[ACE6_USB_CURRENT] = battery.usb_only ? -1 : 0;
	battery.value[ACE6_USB_TYPE] = battery.usb_only ? -1 : 0;
	if (battery.charge_probe || battery.charge_policy) {
		battery.first_charge_status = -1;
		battery.value[ACE6_BATT_STATUS] = -1;
		battery.value[ACE6_BATT_CHG_EN] = -1;
		battery.value[ACE6_BATT_CAPACITY] = -1;
	}
}

static bool
battery_check_notice(void)
{
	if (!battery.usb_only) return true;
	bool connected = false;
	bool notice = ace6_adsp_pmic_take_usb_notice(battery.charge_policy ? &connected : NULL);
	if (notice) battery.usb_dirty = true;
	if (battery.charge_policy && (notice || !connected)) battery_invalidate_charge_status();
	return !battery.charge_policy || connected;
}

static unsigned
battery_poll(void)
{
	uint64_t now = battery_now_ms();
	battery_check_notice();
	if (!battery.confirmed && !battery.initial_warned && now >= battery.initial_ms) {
		hakios_tl("ace6-battery: no complete PMIC sample within %u ms (step %u)\n",
		    BATT_INITIAL_MS, battery.step);
		battery.initial_warned = true;
	}
	if (now < battery.due_ms && !battery.usb_dirty) return 25;
	if (battery.usb_dirty && !battery.waiting && battery.step) battery_restart(now);

	const unsigned *round = battery.usb_only ? usb_round : battery_round;
	unsigned count = battery.usb_only ? sizeof(usb_round) / sizeof(usb_round[0]) :
	    sizeof(battery_round) / sizeof(battery_round[0]);
	if (battery.charge_probe) {
		round = charge_probe_round;
		count = sizeof(charge_probe_round) / sizeof(charge_probe_round[0]);
	}
	if (battery.charge_policy) {
		round = charge_policy_round;
		count = sizeof(charge_policy_round) / sizeof(charge_policy_round[0]);
	}
	unsigned query = round[battery.step];
	if (battery.waiting) {
		int32_t value = 0;
		int error = ace6_adsp_pmic_result(&value);
		if (error == EAGAIN) {
			if (now < battery.deadline_ms) return 25;
			hakios_tl("ace6-battery: PMIC query %u timed out; reopening the channel\n", query);
			/* No request ID on the wire. Never reuse the channel for a new round
			 * until both old directions have closed. */
			ace6_adsp_pmic_reconnect();
			battery_invalidate_charge_status();
			/* Continue with the other probes after reopening. Retry this one after a physical input change. */
			if (battery_probe_query(query)) battery.charge_probe_timed_out[query] = true;
			/* An unanswered optional input measurement must not starve later GETs. */
			if (battery.usb_only && battery_usb_detail(query)) {
				battery.usb_detail_retry_ms[query] = now + BATT_USB_DETAIL_RETRY_MS;
			}
			battery.waiting = false;
			battery_restart(now + BATT_PERIOD_MS);
			return 25;
		}
		battery.waiting = false;
		if (!battery_check_notice()) {
			battery_restart(now + BATT_PERIOD_MS);
			return 25;
		}
		if (battery.usb_dirty) {
			/* Drain the outstanding request before restarting on the new event. */
			battery_restart(now);
			return 25;
		}
		if (error && (error != EPROTO ||
		    (!battery_usb_detail(query) && !battery_probe_query(query) && !battery_policy_query(query)))) {
			battery_invalidate_charge_status();
			battery_restart(now + BATT_PERIOD_MS);
			return 25;
		}
		if (error && battery_policy_query(query)) battery_invalidate_charge_status();
		if (battery.charge_policy && query == ACE6_BATT_STATUS) {
			/* The output-enable flag must belong to a stable status on both sides of its GET. */
			if (round[battery.step + 1] == ACE6_BATT_CHG_EN) battery.first_charge_status = error ? -1 : value;
			else if (value != battery.first_charge_status) battery_invalidate_charge_status();
		}
		if (!error) battery.value[query] = value;
		else if (battery.usb_only || !battery_usb_detail(query)) battery.value[query] = -1;
		if (query == ACE6_USB_IN_STATUS) {
			/* The input result is independent of charger classification and VBUS telemetry. */
			bool coherent = battery.step + 1 == count && battery.first_online == value;
			battery_publish_usb(now, value, coherent);
		}
		if (!battery.step) battery.first_online = value;
		battery.step++;
		if (battery.step == count) {
			int32_t last_online = battery.value[ACE6_USB_ONLINE];
			bool coherent = battery.usb_only ? value == battery.first_online :
			    ace6_battery_coherent(battery.first_online, last_online,
			    battery.value[ACE6_BATT_STATUS], battery.value[ACE6_BATT_PRESENT]);
			if (coherent) {
				if (!battery.usb_only) battery_publish();
				/* Firmware fields are evidence only until qualified across physical states. */
				if (battery.charge_probe) {
					hakios_tl("ace6-battery: charge probe ms=%llu usb=%d status=%d chg_en=%d pmic_soc=%d\n",
					    (unsigned long long)now, value, battery.value[ACE6_BATT_STATUS],
					    battery.value[ACE6_BATT_CHG_EN], battery.value[ACE6_BATT_CAPACITY]);
				}
				battery_restart(now + BATT_PERIOD_MS);
			} else {
				battery_restart(now + 50);
			}
			return 25;
		}
		/* When unplugged there is no USB adapter to describe. */
		while ((!battery.first_online &&
		    (battery_usb_detail(round[battery.step]) || battery_policy_query(round[battery.step]))) ||
		    battery.charge_probe_timed_out[round[battery.step]] ||
		    now < battery.usb_detail_retry_ms[round[battery.step]]) battery.step++;
		query = round[battery.step];
	}
	int error = ace6_adsp_pmic_send(query);
	if (!error) {
		/* If an edge arrives during a round, keep it pending until a new round starts. */
		if (battery.step == 0) {
			battery.due_ms = 0;
			battery.usb_dirty = false;
		}
		battery.waiting = true;
		battery.deadline_ms = now + BATT_RESPONSE_MS;
	}
	if (error == ENXIO) battery_invalidate_charge_status();
	return error == ENXIO ? 0 : 25;
}

static void
battery_stop(void)
{
	ace6_adsp_pmic_stop();
	if (battery.usb_only) {
		lck_mtx_lock(&usb_lock);
		bool changed = usb_sample.online >= 0;
		usb_sample = (struct ace6_battery_usb){
			.online = -1, .voltage_uv = -1, .current_ua = -1, .type = -1,
		};
		if (changed) __atomic_add_fetch(&usb_generation, 1, __ATOMIC_RELEASE);
		lck_mtx_unlock(&usb_lock);
		if (changed) ace6_sn28_usb_changed();
	}
}

const struct ace6_adsp_client ace6_adsp_battery_client = {
	.enabled = battery_enabled,
	.start = battery_start,
	.poll = battery_poll,
	.stop = battery_stop,
};
