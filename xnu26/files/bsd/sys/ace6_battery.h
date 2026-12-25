/* SPDX-License-Identifier: MIT */
#ifndef ACE6_BATTERY_H
#define ACE6_BATTERY_H

#include <stdbool.h>
#include <stdint.h>

enum { ACE6_BATTERY_PMIC = 1, ACE6_BATTERY_SN28 = 2 };

struct ace6_battery_usb {
	int32_t online, voltage_uv, current_ua, type;
};

unsigned ace6_battery_mode(void);
struct ace6_battery_usb ace6_battery_usb_snapshot(void);
void ace6_sn28_init(void);
void ace6_sn28_stop(void);
bool ace6_sn28_can_return(void);

#endif
