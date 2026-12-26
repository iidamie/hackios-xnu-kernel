/* SPDX-License-Identifier: MIT */
#ifndef ACE6_BATTERY_H
#define ACE6_BATTERY_H

#include <stdbool.h>
#include <stdint.h>

enum {
	ACE6_BATTERY_PMIC = 1, ACE6_BATTERY_SN28_GPIO = 2, ACE6_BATTERY_SN28_GENI = 3,
	ACE6_BATTERY_SN28_CHARGE_PROBE = 4, ACE6_BATTERY_SN28_CHARGE_POLICY = 5,
};

static inline bool
ace6_battery_is_sn28(unsigned mode)
{
	return mode == ACE6_BATTERY_SN28_GPIO || mode == ACE6_BATTERY_SN28_GENI ||
	    mode == ACE6_BATTERY_SN28_CHARGE_PROBE || mode == ACE6_BATTERY_SN28_CHARGE_POLICY;
}

struct ace6_battery_usb {
	int32_t online;
	int32_t voltage_uv, current_ua, type; /* -1 when the PMIC has no valid reading. */
	int32_t status; /* Opt-in CHGR phase. Zero while unknown; FULL requires gauge confirmation. */
	uint32_t generation;
};

unsigned ace6_battery_mode(void);
struct ace6_battery_usb ace6_battery_usb_snapshot(void);
uint32_t ace6_battery_usb_generation(void);
void ace6_sn28_usb_changed(void);
void ace6_sn28_init(void);
void ace6_sn28_stop(void);
bool ace6_sn28_can_return(void);

#endif
