/* SPDX-License-Identifier: MIT */
#ifndef ACE6_USB_H
#define ACE6_USB_H

#include <stdbool.h>

/* True after the runtime gadget has released DP/DM or did not claim it. */
bool hakios_ace6_usb_dpdm_idle(void);

#endif
