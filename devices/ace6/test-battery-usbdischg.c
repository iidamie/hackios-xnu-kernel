/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>

#include "../../xnu26/files/bsd/dev/ace6/power/Ace6PmicGpio.h"

static void
test_identity_and_states(void)
{
	struct ace6_pmic_gpio_state state = {
		.type = 0x10, .subtype = 0x13, .vin = 0, .pull = 5, .out_ctl = 1, .rt_sts = 0,
		.mode = 2, .source = 0, .enable = 0x80,
	};
	assert(ACE6_PM8550VS_J_GPIO6_PPID == 0x98d);
	assert(ace6_pmic_gpio_identity_valid(&state));
	assert(ace6_pmic_gpio_output_valid(&state, false));
	state.mode = 0;
	state.pull = 4;
	assert(ace6_pmic_gpio_inactive(&state));
	assert(!ace6_pmic_gpio_output_valid(&state, false));
	state.rt_sts = 1;
	assert(!ace6_pmic_gpio_inactive(&state));
	state.rt_sts = 0;
	state.source = 0x80;
	assert(!ace6_pmic_gpio_inactive(&state));
	state.source = 0;
	state.mode = 2;
	state.pull = 5;
	state.out_ctl = 3;
	assert(!ace6_pmic_gpio_output_valid(&state, false));
	state.out_ctl = 1;
	state.mode = 1;
	assert(!ace6_pmic_gpio_output_valid(&state, false));
	state.mode = 2;
	state.source = 0x80;
	state.rt_sts = 1;
	assert(ace6_pmic_gpio_output_valid(&state, true));
	state.rt_sts = 0;
	assert(!ace6_pmic_gpio_output_valid(&state, true));
	state.rt_sts = 1;
	state.out_ctl = 0x13;
	assert(!ace6_pmic_gpio_output_valid(&state, true));
	state.out_ctl = 1;
	state.subtype = 5;
	assert(!ace6_pmic_gpio_identity_valid(&state));
	state.type = 4;
	assert(!ace6_pmic_gpio_identity_valid(&state));
	state.type = 0x10;
	for (uint8_t subtype = 0x10; subtype <= 0x13; subtype++) {
		state.subtype = subtype;
		assert(ace6_pmic_gpio_identity_valid(&state));
	}
	state.subtype = 0x14;
	assert(!ace6_pmic_gpio_identity_valid(&state));
}

static void
test_order_and_readback_contract(void)
{
	struct ace6_pmic_gpio_write plan[6];
	assert(ace6_pmic_gpio_output_plan(false, plan) == 6);
	assert(plan[0].reg == 0x41 && plan[0].value == 0);
	assert(plan[1].reg == 0x42 && plan[1].value == 5);
	assert(plan[2].reg == 0x45 && plan[2].value == 1);
	assert(plan[3].reg == 0x40 && plan[3].value == 2);
	assert(plan[4].reg == 0x44 && plan[4].value == 0);
	assert(plan[5].reg == 0x46 && plan[5].value == 0x80);
	assert(ace6_pmic_gpio_output_plan(true, plan) == 6 && plan[4].value == 0x80);
	assert(ace6_pmic_gpio_ntc_state[0].reg == ACE6_PMIC_GPIO_EN_CTL &&
	    ace6_pmic_gpio_ntc_state[0].value == 0);
	uint8_t pin[] = { 0, 0, 5, 0, 0, 1, 0 };
	assert(ace6_pmic_gpio_ntc_matches(pin));
	for (unsigned i = 0; i < sizeof(ace6_pmic_gpio_ntc_state) / sizeof(ace6_pmic_gpio_ntc_state[0]); i++) {
		unsigned offset = ace6_pmic_gpio_ntc_state[i].reg - ACE6_PMIC_GPIO_MODE_CTL;
		pin[offset] ^= 0x80;
		assert(!ace6_pmic_gpio_ntc_matches(pin));
		pin[offset] ^= 0x80;
	}
	puts("PM8550VS GPIO6 identity, pinctrl states, write order and readback contract passed");
}

int
main(void)
{
	test_identity_and_states();
	test_order_and_readback_contract();
}
