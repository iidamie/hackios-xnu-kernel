/* SPDX-License-Identifier: MIT */
/* PLQ110 PM8550VS GPIO6 USB discharge path. */
#include <kern/clock.h>
#include <machine/machine_routines.h>
#include <string.h>
#include <vm/memory_types.h>

#include "kernel.h"
#include "board.h"
#define HAKIOS_MMIO_SYNC
#include "mmio.h"
#include "Ace6PowerSpmi.h"
#include "ace6_usbdischg.h"

extern void hakios_spmi_lock(void);
extern void hakios_spmi_unlock(void);
extern void hakios_tl(const char *, ...) __printflike(1, 2);

static vm_offset_t observer_map, gpio_read, gpio_write;
static struct ace6_usbdischg_state current;

static bool
usbdischg_transfer(bool write, uint8_t reg, uint8_t *bytes, unsigned count)
{
	const char *error;
	if (!gpio_read || (write && !gpio_write) || !bytes || count == 0 || count > 8) return false;
	boolean_t interrupts = ml_set_interrupts_enabled(FALSE);
	hakios_spmi_lock();
	error = write ? hakios_spmi_write_bytes(gpio_write, reg, bytes, count) :
	    hakios_spmi_read(gpio_read, reg, bytes, count);
	hakios_spmi_unlock();
	(void)ml_set_interrupts_enabled(interrupts);
	return error == NULL;
}

static bool
usbdischg_read_state(struct ace6_pmic_gpio_state *state)
{
	if (!state) return false;
	uint8_t *values[] = {
	    &state->type, &state->subtype, &state->rt_sts, &state->vin, &state->pull,
	    &state->out_ctl, &state->mode, &state->source, &state->enable,
	};
	static const uint8_t registers[] = {
	    ACE6_PMIC_GPIO_TYPE, ACE6_PMIC_GPIO_SUBTYPE, ACE6_PMIC_GPIO_RT_STS,
	    ACE6_PMIC_GPIO_DIG_VIN_CTL, ACE6_PMIC_GPIO_DIG_PULL_CTL,
	    ACE6_PMIC_GPIO_DIG_OUT_CTL, ACE6_PMIC_GPIO_MODE_CTL,
	    ACE6_PMIC_GPIO_OUT_SOURCE_CTL, ACE6_PMIC_GPIO_EN_CTL,
	};
	for (unsigned i = 0; i < sizeof(registers) / sizeof(registers[0]); i++) {
		if (!usbdischg_transfer(false, registers[i], values[i], 1)) return false;
	}
	return true;
}

bool
ace6_usbdischg_snapshot(struct ace6_usbdischg_state *state)
{
	struct ace6_pmic_gpio_state gpio;
	if (!state || !usbdischg_read_state(&gpio)) return false;
	current.gpio = gpio;
	current.identity_valid = ace6_pmic_gpio_identity_valid(&gpio);
	current.output_high = (gpio.rt_sts & 1) != 0;
	*state = current;
	return current.identity_valid;
}

static bool
usbdischg_apply(struct ace6_usbdischg_state *state, bool high)
{
	if (!state->writable || !state->identity_valid) return false;
	if (ace6_pmic_gpio_output_valid(&state->gpio, high)) return true;
	struct ace6_pmic_gpio_write plan[6];
	unsigned count = ace6_pmic_gpio_output_plan(high, plan);
	for (unsigned i = 0; i < count; i++) {
		uint8_t value = plan[i].value;
		if (!usbdischg_transfer(true, plan[i].reg, &value, 1)) return false;
		uint8_t readback = 0;
		if (!usbdischg_transfer(false, plan[i].reg, &readback, 1) || readback != value) return false;
	}
	return ace6_usbdischg_snapshot(state) && ace6_pmic_gpio_output_valid(&state->gpio, high);
}

bool
ace6_usbdischg_start(bool configure)
{
	const struct hakios_board *board = hakios_board();
	if (!board || strcmp(board->name, "ace6") != 0) return false;
	if (!gpio_read) {
		unsigned channel;
		if (!ace6_power_spmi_map(ACE6_PM8550VS_J_GPIO6_PPID, &observer_map, &gpio_write, &channel)) {
			hakios_tl("ace6-usbdischg: PM8550VS SID9 GPIO6 PPID %#x unavailable\n",
			    ACE6_PM8550VS_J_GPIO6_PPID);
			return false;
		}
		gpio_read = observer_map + ARB_V7_OBSERVER_CHANNEL * channel;
		current = (struct ace6_usbdischg_state){ .found = true, .writable = gpio_write != 0, .channel = channel };
	}
	struct ace6_usbdischg_state state = current;
	bool ready = ace6_usbdischg_snapshot(&state);
	if (configure) {
		/* oplus_virtual_buck_probe selects dischg_disable after requesting
		 * GPIO6. Preserve an already asserted discharge path. */
		ready = ready && ace6_pmic_gpio_inactive(&state.gpio) && usbdischg_apply(&state, false);
	}
	hakios_tl("ace6-usbdischg: PM8550VS SID9 GPIO6 APID=%u writable=%d type=%#x subtype=%#x mode=%#x "
	    "source=%#x enable=%#x rt=%#x vin=%#x pull=%#x out=%#x ready=%d\n", state.channel,
	    state.writable, state.gpio.type, state.gpio.subtype, state.gpio.mode, state.gpio.source,
	    state.gpio.enable, state.gpio.rt_sts, state.gpio.vin, state.gpio.pull, state.gpio.out_ctl, ready);
	return ready;
}

bool
ace6_usbdischg_set(bool high)
{
	struct ace6_usbdischg_state state;
	return gpio_write && ace6_usbdischg_snapshot(&state) && usbdischg_apply(&state, high);
}

void
ace6_usbdischg_stop(void)
{
	ace6_power_spmi_unmap(gpio_write, ARB_V7_WRITE_CHANNEL);
	ace6_power_spmi_unmap(observer_map, ARB_V7_OBSERVER_SIZE);
	observer_map = gpio_read = gpio_write = 0;
	current = (struct ace6_usbdischg_state){ 0 };
}
