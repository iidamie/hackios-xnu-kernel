/* SPDX-License-Identifier: MIT */
/* PLQ110 PM8550VS GPIO6 USB discharge path. */
#include <kern/clock.h>
#include <machine/machine_routines.h>
#include <string.h>
#include <vm/memory_types.h>

#include "board.h"
#include "log.h"
#define HAKIOS_MMIO_SYNC
#include "mmio.h"
extern vm_offset_t ml_io_map(vm_offset_t phys_addr, vm_size_t size);
extern void ml_io_unmap(vm_offset_t address, vm_size_t size);
#include "spmi.h"
#include "ace6_usbdischg.h"

extern void hakios_spmi_lock(void);
extern void hakios_spmi_unlock(void);

static struct hakios_spmi arb;
static vm_offset_t gpio_read, gpio_write;
static unsigned gpio_channel;
static bool mapped, writable;
static struct ace6_usbdischg_state current;

static void
usbdischg_unmap(vm_offset_t address, vm_size_t bytes)
{
	if (address != 0) ml_io_unmap(trunc_page(address), round_page(address - trunc_page(address) + bytes));
}

static void
usbdischg_release_maps(void)
{
	usbdischg_unmap(gpio_write, ARB_V7_WRITE_CHANNEL);
	usbdischg_unmap(arb.observer, ARB_V7_OBSERVER_SIZE);
	usbdischg_unmap(arb.cnfg, 4 * arb.channels);
	usbdischg_unmap(arb.core, ARB_V7_CORE_SIZE);
	gpio_read = gpio_write = 0;
	mapped = writable = false;
	arb = (struct hakios_spmi){ 0 };
	current = (struct ace6_usbdischg_state){ 0 };
}

static bool
usbdischg_transfer(bool write, uint8_t reg, uint8_t *bytes, unsigned count)
{
	const char *error;
	if (!mapped || !bytes || count == 0 || count > 8) return false;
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

static bool
usbdischg_map(void)
{
	const struct hakios_board *board = hakios_board();
	if (!board) return false;
	if (!hakios_spmi_map(&arb) || !hakios_spmi_is_v7(&arb)) {
		usbdischg_release_maps();
		return false;
	}
	bool ours = false;
	int channel = hakios_spmi_find(&arb, ACE6_PM8550VS_J_GPIO6_PPID, &ours);
	if (channel < 0) {
		usbdischg_release_maps();
		return false;
	}
	gpio_channel = (unsigned)channel;
	gpio_read = hakios_spmi_observer(&arb, gpio_channel);
	gpio_write = ours ? hakios_spmi_map_write(&arb, gpio_channel) : 0;
	writable = ours && gpio_write != 0;
	mapped = gpio_read != 0;
	current = (struct ace6_usbdischg_state){
		.found = mapped, .writable = writable, .channel = gpio_channel,
	};
	return mapped;
}

bool
ace6_usbdischg_snapshot(struct ace6_usbdischg_state *state)
{
	struct ace6_pmic_gpio_state gpio;
	if (!state || !mapped || !usbdischg_read_state(&gpio)) return false;
	current.gpio = gpio;
	current.identity_valid = ace6_pmic_gpio_identity_valid(&gpio);
	current.output_high = (gpio.rt_sts & 1) != 0;
	*state = current;
	return current.identity_valid;
}

bool
ace6_usbdischg_start(void)
{
	if (mapped) return ace6_usbdischg_snapshot(&current);
	if (!usbdischg_map()) {
		hakios_say("ace6-usbdischg: PM8550VS SID9 GPIO6 PPID %#x unavailable\n",
		    ACE6_PM8550VS_J_GPIO6_PPID);
		return false;
	}
	struct ace6_usbdischg_state state = { 0 };
	bool ready = ace6_usbdischg_snapshot(&state);
	hakios_say("ace6-usbdischg: PM8550VS SID9 GPIO6 APID=%u owner=%s identity=%d source=%#x enable=%#x\n",
	    state.channel, writable ? "AP" : "other", ready, state.gpio.source, state.gpio.enable);
	return ready;
}

bool
ace6_usbdischg_set(bool high)
{
	struct ace6_pmic_gpio_write plan[6];
	struct ace6_usbdischg_state before;
	if (!writable || !ace6_usbdischg_snapshot(&before) || !before.identity_valid) return false;
	if (ace6_pmic_gpio_output_valid(&before.gpio, high)) return true;
	unsigned count = ace6_pmic_gpio_output_plan(high, plan);
	for (unsigned i = 0; i < count; i++) {
		uint8_t value = plan[i].value;
		if (!usbdischg_transfer(true, plan[i].reg, &value, 1)) return false;
		uint8_t readback = 0;
		if (!usbdischg_transfer(false, plan[i].reg, &readback, 1) || readback != value) return false;
	}
	struct ace6_usbdischg_state after;
	return ace6_usbdischg_snapshot(&after) && ace6_pmic_gpio_output_valid(&after.gpio, high);
}

void
ace6_usbdischg_stop(void)
{
	usbdischg_release_maps();
}
