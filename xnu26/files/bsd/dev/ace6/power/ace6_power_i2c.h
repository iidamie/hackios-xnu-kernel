/* SPDX-License-Identifier: MIT */
#ifndef ACE6_POWER_I2C_H
#define ACE6_POWER_I2C_H

#include <stdbool.h>

/* SE1 and SE8 share the GCC core, AHB, and RPMh bandwidth votes. */
bool ace6_power_i2c_claim(void);
void ace6_power_i2c_release(bool restored);
int ace6_sc8517_read_enabled(bool *enabled);
int ace6_sc8517_read_idle(bool *idle);
/* Caller owns the physical pump; cleared only after MOS and watchdog readback. */
int ace6_sc8517_shutdown_owned(bool *owned);

#endif
