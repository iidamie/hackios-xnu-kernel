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

struct ace6_board_thermals {
	uint64_t sampled_us;
	int32_t skin, cam_flash, wlan, pa1, rear_tof, gpio04; /* IIO units, 1024 per degree. */
	bool valid;
};

bool ace6_usbtemp_start(bool ufcs);
void ace6_usbtemp_stop(void);
void ace6_usbtemp_monitor(bool battery_present);
void ace6_usbtemp_invalidate(void);
bool ace6_usbtemp_finish_recovery(void);
struct ace6_usbtemp_status ace6_usbtemp_snapshot(void);
struct ace6_ufcs_btb_sample ace6_usbtemp_btb_snapshot(void);
struct ace6_board_thermals ace6_usbtemp_board_snapshot(void);

#endif
