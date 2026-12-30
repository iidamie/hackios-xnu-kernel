/* SPDX-License-Identifier: MIT */
#ifndef ACE6_SC8517_H
#define ACE6_SC8517_H

#include "Ace6HubI2c.h"

/* PLQ110 qupv3_hub_i2c8: GPIO206/207 and 400 kHz at 19.2 MHz. */
static const struct ace6_hub_port sc8517_hub_port = {
	.vote = 0x52010u, .branch = 0x170e4u, .rcg = 0x170e8u,
	.frequency = 400000, .bit = 14,
};

static inline const char *
ace6_sc8517_read_work_status(struct hakios_geni_i2c *i2c, bool *enabled)
{
	/* Installed sc8517_cp_get_work_status reads bit 0 of register 2. */
	uint8_t status;
	const char *error = hakios_geni_i2c_read_reg(i2c, 0x69, 0x02, &status, 1);
	if (!error) *enabled = (status & 1u) != 0;
	return error;
}

#endif
