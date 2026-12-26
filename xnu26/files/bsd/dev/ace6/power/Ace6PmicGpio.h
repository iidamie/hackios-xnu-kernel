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
	ACE6_PMIC_GPIO_DIG_OUT_CTL = 0x45,
	ACE6_PMIC_GPIO_OUT_SOURCE_CTL = 0x44,
	ACE6_PMIC_GPIO_EN_CTL = 0x46,
};

enum {
	ACE6_PM8550VS_J_GPIO6_PPID = 0x988,
	ACE6_PMIC_GPIO_TYPE_GPIO = 0x10,
	ACE6_PMIC_GPIO_SUBTYPE_LV = 0x10,
	ACE6_PMIC_GPIO_SUBTYPE_MV_VIN3 = 0x13,
	ACE6_PMIC_GPIO_VIN0 = 0,
	ACE6_PMIC_GPIO_NO_PULL = 5,
	ACE6_PMIC_GPIO_OUTPUT = 1,
	ACE6_PMIC_GPIO_ENABLED = 0x80,
	ACE6_PMIC_GPIO_DRIVE_2MA = 1,
	ACE6_PMIC_GPIO_DRIVE_4MA = 2,
	ACE6_PMIC_GPIO_DRIVE_6MA = 3,
};

struct ace6_pmic_gpio_state {
	uint8_t type, subtype, rt_sts;
	uint8_t vin, pull, out_ctl, mode, source, enable;
};

struct ace6_pmic_gpio_write {
	uint8_t reg, value;
};

static inline bool
ace6_pmic_gpio_identity_valid(const struct ace6_pmic_gpio_state *state)
{
	return state != NULL && state->type == ACE6_PMIC_GPIO_TYPE_GPIO &&
	    state->subtype >= ACE6_PMIC_GPIO_SUBTYPE_LV &&
	    state->subtype <= ACE6_PMIC_GPIO_SUBTYPE_MV_VIN3;
}

static inline bool
ace6_pmic_gpio_output_valid(const struct ace6_pmic_gpio_state *state, bool high)
{
	return ace6_pmic_gpio_identity_valid(state) &&
	    state->vin == ACE6_PMIC_GPIO_VIN0 &&
	    state->pull == ACE6_PMIC_GPIO_NO_PULL &&
	    state->out_ctl == ACE6_PMIC_GPIO_DRIVE_6MA &&
	    state->mode == ACE6_PMIC_GPIO_OUTPUT &&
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
	plan[0] = (struct ace6_pmic_gpio_write){ ACE6_PMIC_GPIO_DIG_VIN_CTL, 0x00 };
	plan[1] = (struct ace6_pmic_gpio_write){ ACE6_PMIC_GPIO_DIG_PULL_CTL, 0x05 };
	plan[2] = (struct ace6_pmic_gpio_write){ ACE6_PMIC_GPIO_DIG_OUT_CTL, 0x03 };
	plan[3] = (struct ace6_pmic_gpio_write){ ACE6_PMIC_GPIO_MODE_CTL, 0x01 };
	plan[4] = (struct ace6_pmic_gpio_write){ ACE6_PMIC_GPIO_OUT_SOURCE_CTL, high ? 0x80 : 0x00 };
	plan[5] = (struct ace6_pmic_gpio_write){ ACE6_PMIC_GPIO_EN_CTL, 0x80 };
	return 6;
}

#endif
