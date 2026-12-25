/* SPDX-License-Identifier: MIT */
/* PLQ110 battery telemetry on the existing ADSP worker. No charger control. */
#include <kern/clock.h>
#include <mach/mach_time.h>
#include <pexpert/pexpert.h>
#include <sys/errno.h>
#include <sys/ace6_adsp.h>
#include <sys/board/input.h>
#include "../adsp/ace6_adsp_pmic.h"

extern void hakios_tl(const char *format, ...) __printflike(1, 2);

enum { BATT_RESPONSE_MS = 1000, BATT_PERIOD_MS = 2000, BATT_INITIAL_MS = 15000 };
static const unsigned battery_round[] = {
	ACE6_USB_ONLINE, ACE6_BATT_PRESENT, ACE6_BATT_CAPACITY, ACE6_BATT_VOLTAGE, ACE6_BATT_CURRENT,
	ACE6_BATT_TEMP, ACE6_USB_VOLTAGE, ACE6_USB_CURRENT, ACE6_USB_TYPE, ACE6_BATT_STATUS, ACE6_USB_ONLINE,
};

/* Only the ADSP worker accesses this state. The GLINK transport owns the reply slot. */
static struct {
	int32_t value[ACE6_BATT_QUERY_COUNT];
	int32_t first_online, last_external, last_status;
	unsigned step;
	uint64_t due_ms, deadline_ms, initial_ms;
	bool waiting, confirmed, initial_warned;
} battery;

static uint64_t
battery_now_ms(void)
{
	uint64_t ns;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / NSEC_PER_MSEC;
}

static bool
battery_enabled(void)
{
	uint32_t enabled = 0;
	return PE_parse_boot_argn("ace6_battmgr", &enabled, sizeof(enabled)) && enabled == 1;
}

static bool
battery_start(void)
{
	battery.initial_ms = battery_now_ms() + BATT_INITIAL_MS;
	return ace6_adsp_pmic_start();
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
battery_optional(unsigned query)
{
	return query == ACE6_USB_VOLTAGE || query == ACE6_USB_CURRENT || query == ACE6_USB_TYPE;
}

static void
battery_restart(uint64_t deadline_ms)
{
	battery.step = 0;
	battery.due_ms = deadline_ms;
	battery.value[ACE6_USB_VOLTAGE] = 0;
	battery.value[ACE6_USB_CURRENT] = 0;
	battery.value[ACE6_USB_TYPE] = 0;
}

static unsigned
battery_poll(void)
{
	uint64_t now = battery_now_ms();
	if (!battery.confirmed && !battery.initial_warned && now >= battery.initial_ms) {
		hakios_tl("ace6-battery: no complete PMIC sample within %u ms (step %u)\n",
		    BATT_INITIAL_MS, battery.step);
		battery.initial_warned = true;
	}
	if (now < battery.due_ms) return 25;

	unsigned query = battery_round[battery.step];
	if (battery.waiting) {
		int32_t value = 0;
		int error = ace6_adsp_pmic_result(&value);
		if (error == EAGAIN) {
			if (now < battery.deadline_ms) return 25;
			hakios_tl("ace6-battery: PMIC query %u timed out; reopening the channel\n", query);
			/* No request ID on the wire. Never reuse the channel for a new round
			 * until both old directions have closed. */
			ace6_adsp_pmic_reconnect();
			battery.waiting = false;
			battery_restart(now + BATT_PERIOD_MS);
			return 25;
		}
		battery.waiting = false;
		if (error && (error != EPROTO || !battery_optional(query))) {
			battery_restart(now + BATT_PERIOD_MS);
			return 25;
		}
		if (!error) battery.value[query] = value;
		if (!battery.step) battery.first_online = value;
		battery.step++;
		if (battery.step == sizeof(battery_round) / sizeof(battery_round[0])) {
			if (ace6_battery_coherent(battery.first_online, battery.value[ACE6_USB_ONLINE],
			    battery.value[ACE6_BATT_STATUS], battery.value[ACE6_BATT_PRESENT])) {
				battery_publish();
				battery_restart(now + BATT_PERIOD_MS);
			} else {
				battery_restart(now + 50);
			}
			return 25;
		}
		/* When unplugged there is no USB adapter to describe. */
		while (!battery.first_online && battery_optional(battery_round[battery.step])) battery.step++;
		query = battery_round[battery.step];
	}
	int error = ace6_adsp_pmic_send(query);
	if (!error) {
		battery.waiting = true;
		battery.deadline_ms = now + BATT_RESPONSE_MS;
	}
	return error == ENXIO ? 0 : 25;
}

const struct ace6_adsp_client ace6_adsp_battery_client = {
	.enabled = battery_enabled,
	.start = battery_start,
	.poll = battery_poll,
	.stop = ace6_adsp_pmic_stop,
};
