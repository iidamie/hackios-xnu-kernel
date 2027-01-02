/* SPDX-License-Identifier: MIT */
#ifndef ACE6_BUCK_H
#define ACE6_BUCK_H

#include <stdint.h>

enum { ACE6_BUCK_USB_SUSPEND = 1 };

/* The battery worker owns these read-only PMIH010X observer mappings. */
int ace6_buck_input_control(uint8_t *value);
void ace6_buck_stop(void);

#endif
