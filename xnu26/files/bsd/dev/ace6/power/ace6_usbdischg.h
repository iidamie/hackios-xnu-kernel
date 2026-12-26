/* SPDX-License-Identifier: MIT */
#ifndef ACE6_USBDISCHG_H
#define ACE6_USBDISCHG_H

#include <stdbool.h>
#include "Ace6PmicGpio.h"

struct ace6_usbdischg_state {
	bool found, writable, identity_valid, output_high;
	unsigned channel;
	struct ace6_pmic_gpio_state gpio;
};

/* Read the PM8550VS GPIO6 state without changing the pin. */
bool ace6_usbdischg_start(void);
void ace6_usbdischg_stop(void);
bool ace6_usbdischg_snapshot(struct ace6_usbdischg_state *state);

/* This is intentionally not called by the normal qualification worker. A
 * future protected action must check attachment, thermal and charger state
 * before calling it, then require the final readback to match. */
bool ace6_usbdischg_set(bool high);

#endif
