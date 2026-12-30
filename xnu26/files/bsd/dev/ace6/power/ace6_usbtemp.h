/* SPDX-License-Identifier: MIT */
#ifndef ACE6_USBTEMP_H
#define ACE6_USBTEMP_H

#include "Ace6UsbTempNtc.h"
#include "Ace6UsbTempPolicy.h"
#include "Ace6UfcsBtb.h"

struct ace6_usbtemp_status {
	struct ace6_ntc left, right;
	enum ace6_usbtemp_trip trip, checking;
	enum ace6_usbtemp_recovery recovery;
	bool fresh, cooldown;
};

bool ace6_usbtemp_start(bool ufcs);
void ace6_usbtemp_stop(void);
void ace6_usbtemp_monitor(bool battery_present);
void ace6_usbtemp_invalidate(void);
bool ace6_usbtemp_finish_recovery(void);
struct ace6_usbtemp_status ace6_usbtemp_snapshot(void);
struct ace6_ufcs_btb_sample ace6_usbtemp_btb_snapshot(void);

#endif
