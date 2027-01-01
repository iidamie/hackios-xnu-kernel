/* SPDX-License-Identifier: MIT */
#ifndef ACE6_PMIC_GPIO_H
#define ACE6_PMIC_GPIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Qualcomm PMIC LV/MV GPIO register block. The values and write order match
 * Linux pinctrl-spmi-gpio and the PLQ110 device-tree states. */
enum ace6_pmic_gpio_register {
	ACE6_PMIC_GPIO_TYPE = 0x04,
	ACE6_PMIC_GPIO_SUBTYPE = 0x05,
	ACE6_PMIC_GPIO_RT_STS = 0x10,
	ACE6_PMIC_GPIO_MODE_CTL = 0x40,
	ACE6_PMIC_GPIO_DIG_VIN_CTL = 0x41,
	ACE6_PMIC_GPIO_DIG_PULL_CTL = 0x42,
	ACE6_PMIC_GPIO_DIG_IN_CTL = 0x43,
	ACE6_PMIC_GPIO_DIG_OUT_CTL = 0x45,
	ACE6_PMIC_GPIO_OUT_SOURCE_CTL = 0x44,
	ACE6_PMIC_GPIO_EN_CTL = 0x46,
};

enum {
	/* SID 9, pinctrl base 0x8800 plus five 0x100-byte GPIO blocks. */
	ACE6_PM8550VS_J_GPIO6_PPID = 0x98d,
	ACE6_PMIC_GPIO_TYPE_GPIO = 0x10,
	ACE6_PMIC_GPIO_SUBTYPE_LV = 0x10,
	ACE6_PMIC_GPIO_SUBTYPE_LV_VIN2 = 0x12,
	ACE6_PMIC_GPIO_SUBTYPE_MV_VIN3 = 0x13,
	ACE6_PMIC_GPIO_VIN0 = 0,
	ACE6_PMIC_GPIO_PULL_DOWN = 4,
	ACE6_PMIC_GPIO_NO_PULL = 5,
	ACE6_PMIC_GPIO_INPUT = 0,
	ACE6_PMIC_GPIO_INPUT_OUTPUT = 2,
	ACE6_PMIC_GPIO_ENABLED = 0x80,
	/* DT PMIC_GPIO_STRENGTH_LOW (3) maps to hardware drive code 1. */
	ACE6_PMIC_GPIO_DRIVE_LOW = 1,
};

struct ace6_pmic_gpio_state {
	uint8_t type, subtype, rt_sts;
	uint8_t vin, pull, out_ctl, mode, source, enable;
};

struct ace6_pmic_gpio_write {
	uint8_t reg, value;
};

/* PLQ110 usbtemp_l_gpio_default and usbtemp_r_gpio_default both select
 * normal function, no pull and high impedance. Disable before changing
 * mux or pull so an inherited output mode cannot drive the sensor. */
static const struct ace6_pmic_gpio_write ace6_pmic_gpio_ntc_state[] = {
	{ ACE6_PMIC_GPIO_EN_CTL, 0 },
	{ ACE6_PMIC_GPIO_MODE_CTL, ACE6_PMIC_GPIO_INPUT },
	{ ACE6_PMIC_GPIO_DIG_PULL_CTL, ACE6_PMIC_GPIO_NO_PULL },
	{ ACE6_PMIC_GPIO_DIG_IN_CTL, 0 },
	{ ACE6_PMIC_GPIO_OUT_SOURCE_CTL, 0 },
};

static inline bool
ace6_pmic_gpio_ntc_matches(const uint8_t *registers)
{
	for (unsigned i = 0; i < sizeof(ace6_pmic_gpio_ntc_state) / sizeof(ace6_pmic_gpio_ntc_state[0]); i++) {
		const struct ace6_pmic_gpio_write *entry = &ace6_pmic_gpio_ntc_state[i];
		if (registers[entry->reg - ACE6_PMIC_GPIO_MODE_CTL] != entry->value) return false;
	}
	return true;
}

static inline bool
ace6_pmic_gpio_identity_valid(const struct ace6_pmic_gpio_state *state)
{
	return state != NULL && state->type == ACE6_PMIC_GPIO_TYPE_GPIO &&
	    state->subtype >= ACE6_PMIC_GPIO_SUBTYPE_LV &&
	    state->subtype <= ACE6_PMIC_GPIO_SUBTYPE_MV_VIN3;
}

static inline bool
ace6_pmic_gpio_inactive(const struct ace6_pmic_gpio_state *state)
{
	return ace6_pmic_gpio_identity_valid(state) && state->source == 0 && (state->rt_sts & 1) == 0;
}

static inline bool
ace6_pmic_gpio_output_valid(const struct ace6_pmic_gpio_state *state, bool high)
{
	return ace6_pmic_gpio_identity_valid(state) &&
	    state->vin == ACE6_PMIC_GPIO_VIN0 &&
	    state->pull == ACE6_PMIC_GPIO_NO_PULL &&
	    state->out_ctl == ACE6_PMIC_GPIO_DRIVE_LOW &&
	    state->mode == ACE6_PMIC_GPIO_INPUT_OUTPUT &&
	    state->source == (high ? ACE6_PMIC_GPIO_ENABLED : 0) &&
	    state->enable == ACE6_PMIC_GPIO_ENABLED &&
	    (state->rt_sts & 1) == (high ? 1 : 0);
}

/* The two PLQ110 pinctrl states use the same electrical configuration and
 * differ only in the normal-function output level. */
static inline unsigned
ace6_pmic_gpio_output_plan(bool high, struct ace6_pmic_gpio_write plan[6])
{
	if (!plan) return 0;
	plan[0] = (struct ace6_pmic_gpio_write){ ACE6_PMIC_GPIO_DIG_VIN_CTL, ACE6_PMIC_GPIO_VIN0 };
	plan[1] = (struct ace6_pmic_gpio_write){ ACE6_PMIC_GPIO_DIG_PULL_CTL, ACE6_PMIC_GPIO_NO_PULL };
	plan[2] = (struct ace6_pmic_gpio_write){ ACE6_PMIC_GPIO_DIG_OUT_CTL, ACE6_PMIC_GPIO_DRIVE_LOW };
	plan[3] = (struct ace6_pmic_gpio_write){ ACE6_PMIC_GPIO_MODE_CTL, ACE6_PMIC_GPIO_INPUT_OUTPUT };
	plan[4] = (struct ace6_pmic_gpio_write){ ACE6_PMIC_GPIO_OUT_SOURCE_CTL, high ? ACE6_PMIC_GPIO_ENABLED : 0 };
	plan[5] = (struct ace6_pmic_gpio_write){ ACE6_PMIC_GPIO_EN_CTL, ACE6_PMIC_GPIO_ENABLED };
	return 6;
}

#endif
