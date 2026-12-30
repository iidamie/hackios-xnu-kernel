/* SPDX-License-Identifier: MIT */
#ifndef ACE6_SN28_GENI_H
#define ACE6_SN28_GENI_H

#include "Sn28Read.h"
#include "Ace6HubI2c.h"

/* PLQ110 qupv3_hub_i2c1 with GCC S1 and 100 kHz bus timing. */
#define SN28_GENI_BASE 0x984000u
static const struct ace6_hub_port sn28_hub_port = {
	.vote = ACE6_HUB_GCC_VOTE, .branch = 0x17020u, .rcg = 0x17024u,
	.frequency = 100000, .bit = 11,
};

static inline enum xg_result
xg_geni_read(void *ctx, unsigned reg, uint8_t *data, unsigned count)
{
	struct ace6_hub_i2c *geni = ctx;
	return hakios_geni_i2c_read_reg(&geni->i2c, XgAddress, (uint8_t)reg, data, count) ? XgIo : XgOk;
}

static inline enum xg_result
xg_geni_select_mac(void *ctx, uint16_t selector)
{
	struct ace6_hub_i2c *geni = ctx;
	if (selector != XgDaStatus1 && selector != XgItStatus3 && selector != XgOplusData) return XgRegister;
	const uint8_t command[] = { selector & 0xff, selector >> 8 };
	return hakios_geni_i2c_write_reg(&geni->i2c, XgAddress, XgMac, command, sizeof(command)) ? XgIo : XgOk;
}

#endif
