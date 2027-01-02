/* SPDX-License-Identifier: MIT */
#ifndef ACE6_SC8517_H
#define ACE6_SC8517_H

#include "Ace6HubI2c.h"

/* PLQ110 qupv3_hub_i2c8: GPIO206/207 and 400 kHz at 19.2 MHz. */
static const struct ace6_hub_port sc8517_hub_port = {
	.vote = 0x52010u, .branch = 0x170e4u, .rcg = 0x170e8u,
	.frequency = 400000, .bit = 14,
};

enum {
	SC8517_ADDRESS = 0x69,
	SC8517_WORK = 0x02, SC8517_WATCHDOG = 0x04, SC8517_CHARGE_MODE = 0x15, SC8517_DETECT = 0x2c,
	SC8517_WORK_BIT = 1,
	SC8517_CHARGE_MODE_MASK = 3, SC8517_CHARGE_FIXED = 0, SC8517_CHARGE_AUTO = 3,
	SC8517_MOS_PREPARE = 0x7a, SC8517_MOS_ON = 0x7b, SC8517_MOS_OFF = 0x78,
	SC8517_WATCHDOG_1S = 0x36, SC8517_WATCHDOG_OFF = 0x06, SC8517_LOOSE_DETECT = 0xd1,
};

static inline const char *
ace6_sc8517_read_work_status(struct hakios_geni_i2c *i2c, bool *enabled)
{
	/* Installed sc8517_cp_get_work_status reads bit 0 of register 2. */
	uint8_t status;
	const char *error = hakios_geni_i2c_read_reg(i2c, SC8517_ADDRESS, SC8517_WORK, &status, 1);
	if (!error) *enabled = (status & SC8517_WORK_BIT) != 0;
	return error;
}

static inline const char *
ace6_sc8517_write(struct hakios_geni_i2c *i2c, uint8_t reg, uint8_t value)
{
	return hakios_geni_i2c_write_reg(i2c, SC8517_ADDRESS, reg, &value, 1);
}

static inline const char *
ace6_sc8517_check_work(struct hakios_geni_i2c *i2c, uint8_t expected)
{
	/* PREPARE also clears bit 0, but is not the commanded OFF state. */
	uint8_t status;
	const char *error = hakios_geni_i2c_read_reg(i2c, SC8517_ADDRESS, SC8517_WORK, &status, 1);
	if (error) return error;
	return status == expected ? NULL : "SC8517 work readback mismatch";
}

static inline const char *
ace6_sc8517_check_watchdog(struct hakios_geni_i2c *i2c, uint8_t expected)
{
	uint8_t value;
	const char *error = hakios_geni_i2c_read_reg(i2c, SC8517_ADDRESS, SC8517_WATCHDOG, &value, 1);
	if (error) return error;
	return value == expected ? NULL : "SC8517 watchdog readback mismatch";
}

static inline const char *
ace6_sc8517_read_state(struct hakios_geni_i2c *i2c, bool bypass, bool *matches)
{
	const uint8_t registers[] = { SC8517_WORK, SC8517_WATCHDOG, SC8517_CHARGE_MODE };
	const uint8_t expected[] = {
		bypass ? SC8517_MOS_ON : SC8517_MOS_OFF,
		bypass ? SC8517_WATCHDOG_1S : SC8517_WATCHDOG_OFF,
		bypass ? SC8517_CHARGE_AUTO : SC8517_CHARGE_FIXED,
	};
	const uint8_t masks[] = { 0xff, 0xff, SC8517_CHARGE_MODE_MASK };
	for (unsigned i = 0; i < sizeof(registers); i++) {
		uint8_t value;
		const char *error = hakios_geni_i2c_read_reg(i2c, SC8517_ADDRESS, registers[i], &value, 1);
		if (error) return error;
		if ((value & masks[i]) != expected[i]) {
			*matches = false;
			return NULL;
		}
	}
	*matches = true;
	return NULL;
}

static inline const char *
ace6_sc8517_read_idle_state(struct hakios_geni_i2c *i2c, bool *idle)
{
	return ace6_sc8517_read_state(i2c, false, idle);
}

/* OnePlus couples AUTO mode to the wired suspend vote. The UFCS owner
 * keeps its input suspended across start, work and verified shutdown. */
static inline const char *
ace6_sc8517_set_charge_mode(struct hakios_geni_i2c *i2c, uint8_t mode)
{
	uint8_t value;
	const char *error = hakios_geni_i2c_read_reg(i2c, SC8517_ADDRESS, SC8517_CHARGE_MODE, &value, 1);
	if (error) return error;
	uint8_t current = value & SC8517_CHARGE_MODE_MASK;
	if (current == mode) return NULL;
	if (current != SC8517_CHARGE_FIXED && current != SC8517_CHARGE_AUTO)
		return "SC8517 unexpected charge mode";
	value = (value & ~SC8517_CHARGE_MODE_MASK) | mode;
	error = ace6_sc8517_write(i2c, SC8517_CHARGE_MODE, value);
	if (!error) error = hakios_geni_i2c_read_reg(i2c, SC8517_ADDRESS, SC8517_CHARGE_MODE, &value, 1);
	if (error) return error;
	return (value & SC8517_CHARGE_MODE_MASK) == mode ? NULL : "SC8517 charge mode readback mismatch";
}

/* The caller serializes transitions, holds the I2C hub and owns the pump
 * from its first write until shutdown readback. The physical watchdog
 * stays armed if MOS-off cannot be established. */
static inline const char *
ace6_sc8517_stop_work(struct hakios_geni_i2c *i2c, bool *owned)
{
	if (!*owned) return "SC8517 stop without ownership";
	const char *prepare = ace6_sc8517_write(i2c, SC8517_WORK, SC8517_MOS_PREPARE);
	const char *error = ace6_sc8517_write(i2c, SC8517_WORK, SC8517_MOS_OFF);
	if (error) return error;
	error = ace6_sc8517_check_work(i2c, SC8517_MOS_OFF);
	if (error) return error;
	error = ace6_sc8517_write(i2c, SC8517_WATCHDOG, SC8517_WATCHDOG_OFF);
	if (!error) error = ace6_sc8517_check_watchdog(i2c, SC8517_WATCHDOG_OFF);
	if (!error) error = ace6_sc8517_set_charge_mode(i2c, SC8517_CHARGE_FIXED);
	if (error) return error;
	*owned = false;
	return prepare;
}

/* Low-level work transition for a qualified BYPASS path. Its caller must
 * establish genuine session authentication, exclusive ownership of the
 * suspended buck input, an eligible input rail and all protections. */
static inline const char *
ace6_sc8517_start_bypass(struct hakios_geni_i2c *i2c, bool *owned, bool (*eligible)(void))
{
	if (*owned) return "SC8517 work already owned";
	bool idle;
	const char *error = ace6_sc8517_read_idle_state(i2c, &idle);
	if (error) return error;
	if (!idle) return "SC8517 start without confirmed idle";
	if (!eligible()) return "SC8517 start permission withdrawn";

	*owned = true;
	/* PLQ110 set_work_mode, followed by set_work_start. */
	error = ace6_sc8517_write(i2c, SC8517_WATCHDOG, SC8517_WATCHDOG_1S);
	if (!error) error = ace6_sc8517_write(i2c, SC8517_DETECT, SC8517_LOOSE_DETECT);
	if (!error) error = ace6_sc8517_set_charge_mode(i2c, SC8517_CHARGE_AUTO);
	if (!error) error = ace6_sc8517_write(i2c, SC8517_WORK, SC8517_MOS_PREPARE);
	if (!error && !eligible()) error = "SC8517 work permission withdrawn";
	if (!error) error = ace6_sc8517_write(i2c, SC8517_WORK, SC8517_MOS_ON);
	if (!error) error = ace6_sc8517_write(i2c, SC8517_WATCHDOG, SC8517_WATCHDOG_1S);
	bool working;
	if (!error) error = ace6_sc8517_read_state(i2c, true, &working);
	if (!error && !working) error = "SC8517 BYPASS state mismatch";
	if (error) ace6_sc8517_stop_work(i2c, owned);
	return error;
}

#endif
