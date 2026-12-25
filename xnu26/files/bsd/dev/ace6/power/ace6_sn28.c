/* SPDX-License-Identifier: MIT */
/* PLQ110 fuel gauge. The SN28 worker owns its GPIO transaction independently of ADSP and USB. */
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <mach/thread_act.h>
#include <sys/ace6_battery.h>
#include <sys/board/input.h>
#include <vm/memory_types.h>
#include "board.h"
#include "Sn28Read.h"
#include "Sn28Gpio.h"

extern vm_offset_t ml_io_map_unmappable(vm_offset_t, vm_size_t, unsigned);
extern void ml_io_unmap(vm_offset_t, vm_size_t);
extern void hakios_tl(const char *, ...) __printflike(1, 2);

static _Atomic bool sn28_stop_requested, sn28_live;
static _Atomic bool sn28_bus_safe = true;

struct sn28_gpio {
	vm_offset_t mapping;
	uint64_t physical;
	struct xg_gpio pins;
	struct xg_gpio_io io;
};

static uint32_t
sn28_mmio_read(void *context, uint64_t address)
{
	struct sn28_gpio *gpio = context;
	__asm__ volatile("dmb osh" ::: "memory");
	uint32_t value = *(volatile uint32_t *)(gpio->mapping + address - gpio->physical);
	__asm__ volatile("dmb osh" ::: "memory");
	return value;
}

static int
sn28_mmio_write(void *context, uint64_t address, uint32_t value)
{
	struct sn28_gpio *gpio = context;
	__asm__ volatile("dmb osh" ::: "memory");
	*(volatile uint32_t *)(gpio->mapping + address - gpio->physical) = value;
	__asm__ volatile("dmb osh" ::: "memory");
	return 1;
}

static int
sn28_line_low(void *context, unsigned pin, unsigned low)
{
	struct sn28_gpio *gpio = context;
	return xg_gpio_low(&gpio->io, &gpio->pins, pin, low);
}

static int
sn28_line_sample(void *context, unsigned pin)
{
	struct sn28_gpio *gpio = context;
	return xg_gpio_sample(&gpio->io, pin);
}

static void
sn28_delay(__unused void *context, unsigned usec)
{
	delay_for_interval(usec, NSEC_PER_USEC);
}

static enum xg_result
sn28_sample(struct sn28_gpio *gpio, struct xg_pack *sample)
{
	struct xg_bus bus = { gpio, sn28_line_low, sn28_line_sample, sn28_delay };
	sn28_bus_safe = false;
	enum xg_result result = xg_gpio_begin(&gpio->io, &gpio->pins);
	if (!result) result = xg_read_pack(&bus, sample);
	if (gpio->pins.owned && !xg_gpio_restore(&gpio->io, &gpio->pins)) return XgRestore;
	sn28_bus_safe = true;
	return result;
}

static void
sn28_publish(const struct xg_pack *sample, struct ace6_battery_usb usb)
{
	struct hakios_battery_state state = {
		.size = sizeof(state),
		.percent_hundredths = sample->soc * 100,
		.voltage_uv = sample->pack_mv * 1000,
		.current_ua = sample->current_ua,
		.temperature_hundredths = sample->temperature_centi,
		.present = 1,
		.external = usb.online,
		.usb_type = usb.type,
		.usb_voltage_uv = usb.voltage_uv,
		.usb_current_ua = usb.current_ua,
		.cell_voltage_uv = { sample->cell_mv[0] * 1000, sample->cell_mv[1] * 1000 },
	};
	hakios_battery_report(&state);
}

static void
sn28_worker(__unused void *arg, __unused wait_result_t wait_result)
{
	struct sn28_gpio gpio = {
		.physical = trunc_page(xg_pin(XgSda)),
		.io = { &gpio, sn28_mmio_read, sn28_mmio_write },
	};
	vm_size_t bytes = round_page(xg_pin(XgScl) + 8) - gpio.physical;
	unsigned good = 0, failures = 0;
	int32_t last_online = -2;
	gpio.mapping = ml_io_map_unmappable(gpio.physical, bytes, VM_WIMG_IO);
	if (!gpio.mapping) hakios_tl("ace6-sn28: cannot map gauge GPIO\n");
	while (gpio.mapping && !sn28_stop_requested) {
		struct xg_pack sample;
		enum xg_result result = sn28_sample(&gpio, &sample);
		if (!result) {
			struct ace6_battery_usb usb = ace6_battery_usb_snapshot();
			sn28_publish(&sample, usb);
			good++;
			if (good <= 4 || good % 12 == 0 || last_online != usb.online) {
				hakios_tl("ace6-sn28: sample=%u cells_mV=%u/%u pack_mV=%u soc=%u current_uA=%d "
				    "temp_centi=%d usb_online=%d restored=%u\n", good, sample.cell_mv[0],
				    sample.cell_mv[1], sample.pack_mv, sample.soc, sample.current_ua,
				    sample.temperature_centi, usb.online, gpio.pins.restored);
			}
			last_online = usb.online;
		} else {
			failures++;
			if (failures <= 4 || failures % 12 == 0 || result == XgRestore) {
				hakios_tl("ace6-sn28: sample failed result=%u failures=%u restored=%u\n",
				    result, failures, gpio.pins.restored);
			}
			if (result == XgRestore) {
				if (xg_gpio_restore(&gpio.io, &gpio.pins)) sn28_bus_safe = true;
				hakios_tl("ace6-sn28: stopped after GPIO restore error safe=%u\n",
				    (unsigned)sn28_bus_safe);
				break;
			}
		}
		assert_wait_timeout((event_t)&sn28_stop_requested, THREAD_UNINT, 5, NSEC_PER_SEC);
		if (!sn28_stop_requested) thread_block(THREAD_CONTINUE_NULL);
		else clear_wait(current_thread(), THREAD_AWAKENED);
	}
	if (gpio.mapping) ml_io_unmap(gpio.mapping, bytes);
	sn28_live = false;
	thread_terminate(current_thread());
}

void
ace6_sn28_init(void)
{
	if (ace6_battery_mode() != ACE6_BATTERY_SN28 || sn28_stop_requested ||
	    !hakios_board_has(HAKIOS_HAS_GPU_A830) || !hakios_board_has(HAKIOS_HAS_TOUCH_S3910)) return;
	thread_t thread;
	sn28_live = true;
	if (kernel_thread_start(sn28_worker, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	} else {
		sn28_live = false;
		hakios_tl("ace6-sn28: cannot start gauge worker\n");
	}
}

void
ace6_sn28_stop(void)
{
	sn28_stop_requested = true;
	if (!sn28_live && sn28_bus_safe) return;
	thread_wakeup((event_t)&sn28_stop_requested);
	for (unsigned waited = 0; sn28_live && waited < 50; waited++) {
		delay_for_interval(10, NSEC_PER_MSEC);
	}
	hakios_tl("ace6-sn28: stop live=%u safe=%u\n", (unsigned)sn28_live, (unsigned)sn28_bus_safe);
}

/* Called after the other CPUs have stopped. An interrupted GPIO transaction
 * cannot complete at this point, so require a reset instead of a warm return. */
bool
ace6_sn28_can_return(void)
{
	return sn28_bus_safe;
}
