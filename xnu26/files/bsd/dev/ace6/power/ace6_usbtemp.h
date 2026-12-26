/* SPDX-License-Identifier: MIT */
#ifndef ACE6_USBTEMP_H
#define ACE6_USBTEMP_H

#include "Ace6UsbTempNtc.h"

struct ace6_usbtemp_pair {
	struct ace6_ntc left, right;
};

bool ace6_usbtemp_start(void);
void ace6_usbtemp_stop(void);
void ace6_usbtemp_request(void);
void ace6_usbtemp_invalidate(void);
bool ace6_usbtemp_snapshot(struct ace6_usbtemp_pair *pair);

#endif
