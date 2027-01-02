/* SPDX-License-Identifier: MIT */
/* PLQ110 fuel gauge. The worker owns gauge transactions independently of ADSP and USB. */
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <mach/thread_act.h>
#include <mach/mach_time.h>
#include <libkern/libkern.h>
#include <sys/ace6_battery.h>
#include <sys/board/input.h>
#include <vm/memory_types.h>
#include "board.h"
#include "Sn28Read.h"
#include "Sn28Gpio.h"
#define HAKIOS_MMIO_SYNC
#define HAKIOS_CC_JOURNAL_SIZE 4
#include "mmio.h"
#include "Sn28Geni.h"
#include "ace6_power_i2c.h"

extern vm_offset_t ml_io_map_unmappable(vm_offset_t, vm_size_t, unsigned);
extern void ml_io_unmap(vm_offset_t, vm_size_t);
extern void hakios_tl(const char *, ...) __printflike(1, 2);

/* Stock PLQ110 FDT specifies 7800 mAh at single-cell voltage. The two
 * series cells add their voltages while carrying the same charge. */
enum { SN28_PACK_DESIGN_UAH = 3900000 };

static _Atomic bool sn28_stop_requested, sn28_live;
static _Atomic bool sn28_bus_safe = true;
static LCK_GRP_DECLARE(sn28_sample_group, "ace6-sn28-sample");
static LCK_MTX_DECLARE(sn28_sample_lock, &sn28_sample_group);
static struct ace6_charge_gauge sn28_charge_sample;
static bool sn28_charge_valid;

bool
ace6_sn28_charge_snapshot(struct ace6_charge_gauge *sample, uint64_t now_ms)
{
	lck_mtx_lock(&sn28_sample_lock);
	uint64_t sampled_ms = sn28_charge_sample.sampled_ms;
	bool fresh = sn28_charge_valid && now_ms >= sampled_ms && now_ms - sampled_ms < 6000;
	if (fresh) *sample = sn28_charge_sample;
	lck_mtx_unlock(&sn28_sample_lock);
	return fresh;
}

static void
sn28_record_charge_sample(const struct xg_pack *sample, uint64_t sampled_at, bool verified)
{
	lck_mtx_lock(&sn28_sample_lock);
	sn28_charge_valid = sample != NULL;
	if (sample) {
		uint64_t ns;
		absolutetime_to_nanoseconds(sampled_at, &ns);
		sn28_charge_sample = (struct ace6_charge_gauge){
			.sampled_ms = ns / NSEC_PER_MSEC,
			.temperature_centi = sample->temperature_centi,
			.cell_min_mv = sample->cell_mv[0] < sample->cell_mv[1] ?
			    sample->cell_mv[0] : sample->cell_mv[1],
			.cell_max_mv = sample->cell_mv[0] > sample->cell_mv[1] ?
			    sample->cell_mv[0] : sample->cell_mv[1],
			.soc = sample->soc,
			.cycles = sample->cycles,
			.current_ua = sample->current_ua,
			.pack_verified = verified,
		};
	}
	lck_mtx_unlock(&sn28_sample_lock);
}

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

static uint64_t
sn28_geni_now_us(void)
{
	uint64_t ns;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / NSEC_PER_USEC;
}

static bool
sn28_geni_wait_us(unsigned usec)
{
	assert_wait_timeout((event_t)&sn28_stop_requested, THREAD_UNINT, usec, NSEC_PER_USEC);
	if (!sn28_stop_requested) thread_block(THREAD_CONTINUE_NULL);
	else clear_wait(current_thread(), THREAD_AWAKENED);
	return !sn28_stop_requested;
}

static enum xg_result
sn28_sample_gpio(struct sn28_gpio *gpio, struct xg_pack *sample)
{
	struct xg_bus bus = { gpio, sn28_line_low, sn28_line_sample, sn28_delay };
	sn28_bus_safe = false;
	enum xg_result result = xg_gpio_begin(&gpio->io, &gpio->pins);
	if (!result) result = xg_read_pack(&bus, sample);
	if (gpio->pins.owned && !xg_gpio_restore(&gpio->io, &gpio->pins)) return XgRestore;
	sn28_bus_safe = true;
	return result;
}

#include "Ace6Sn28Auth.inc"

static enum xg_result
sn28_sample_geni(struct ace6_hub_i2c *geni, struct xg_pack *sample, struct xg_eco_details *details,
    uint16_t qmax_mah[2], bool first_sample, bool log_setup_error, bool *verified)
{
	const struct xg_gauge_io io = { geni, xg_geni_read, xg_geni_select_mac, sn28_delay };
	if (!ace6_power_i2c_claim()) return XgRestore;
	sn28_bus_safe = false;
	const char *error = ace6_hub_i2c_begin(geni);
	if (error) {
		if (log_setup_error) hakios_tl("ace6-sn28: GENI setup: %s\n", error);
	} else if (first_sample) {
		hakios_tl("ace6-sn28: GENI hub S1 controller ready 100000 Hz revision=%#x\n",
		    hakios_geni_se_rd(&geni->i2c.se, GENI_SE_FW_REVISION_RO));
	}
	enum xg_result result = error ? XgConfig : xg_gauge_read_pack(&io, sample);
	if (!result && details) {
		*details = xg_gauge_read_eco_details(&io);
		/* Preserve the last complete pair on a failed optional read. */
		xg_gauge_read_qmax(&io, qmax_mah);
	}
	if (!result && verified) *verified = sn28_verify_pack(geni);
	bool idle = error || ace6_hub_i2c_wait_complete(geni);
	if (!idle) {
		hakios_tl("ace6-sn28: GENI idle timeout status=%#x io=%#x\n",
		    hakios_geni_se_rd(&geni->i2c.se, GENI_SE_STATUS),
		    hakios_geni_se_rd(&geni->i2c.se, GENI_I2C_IO_STATUS));
	}
	bool restored = ace6_hub_i2c_end(geni);
	ace6_power_i2c_release(restored);
	if (!restored) {
		hakios_tl("ace6-sn28: GENI resource restoration failed\n");
		return XgRestore;
	}
	sn28_bus_safe = true;
	return idle ? result : XgClock;
}

static void
sn28_publish(const struct xg_pack *sample, struct ace6_battery_usb usb,
    const struct xg_eco_details *details, const uint16_t qmax_mah[2])
{
	int32_t status = usb.online == 0 ? HAKIOS_BATTERY_DISCHARGING : usb.status;
	/* Hardware termination below displayed full is a stop, not a full pack. */
	if (status == HAKIOS_BATTERY_FULL && sample->soc < 100) {
		status = HAKIOS_BATTERY_NOT_CHARGING;
	}
	struct hakios_battery_state state = {
		.size = sizeof(state),
		.percent_hundredths = sample->soc * 100,
		.voltage_uv = sample->pack_mv * 1000,
		.current_ua = sample->current_ua,
		.temperature_hundredths = sample->temperature_centi,
		.present = 1,
		.external = usb.online,
		.status = status,
		.charge_uah = sample->remaining_mah * 1000,
		.full_uah = sample->full_mah * 1000,
		.design_uah = SN28_PACK_DESIGN_UAH,
		.cycles = sample->cycles,
		.usb_type = usb.type,
		.usb_voltage_uv = usb.voltage_uv,
		.usb_current_ua = usb.current_ua,
		.cell_voltage_uv = { sample->cell_mv[0] * 1000, sample->cell_mv[1] * 1000 },
		.gauge_soh_percent = sample->soh_percent,
		.first_use_yyyymmdd = details->first_use_yyyymmdd,
		.gauge_ui_soh_percent = details->ui_soh_percent,
		.cell_qmax_mah = { qmax_mah[0], qmax_mah[1] },
	};
	hakios_battery_report(&state);
}

static void
sn28_worker(__unused void *arg, __unused wait_result_t wait_result)
{
	unsigned mode = ace6_battery_mode();
	bool hardware = mode != ACE6_BATTERY_SN28_GPIO;
	bool native_policy = ace6_battery_has_wired_policy(mode);
	bool qualify = native_policy || mode == ACE6_BATTERY_SN28_SDP_QUALIFY;
	struct xg_eco_details details = { .ui_soh_percent = -1 };
	struct xg_pack last_sample;
	uint16_t qmax_mah[2] = { 0 };
	uint64_t details_at = 0, details_period, auth_retry_at = 0;
	bool pack_verified = false;
	nanoseconds_to_absolutetime(60 * NSEC_PER_SEC, &details_period);
	struct ace6_hub_i2c geni = {
		.gcc = { .name = "gcc" },
		.i2c = { .se = { .name = "Ace6 QUP hub S1", .i2c_hub = true }, .source_hz = 19200000,
		    .now_us = sn28_geni_now_us, .wait_us = sn28_geni_wait_us },
		.port = &sn28_hub_port,
	};
	struct sn28_gpio gpio = {
		.physical = trunc_page(xg_pin(XgSda)),
		.io = { &gpio, sn28_mmio_read, sn28_mmio_write },
	};
	vm_size_t bytes = round_page(xg_pin(XgScl) + 8) - gpio.physical;
	unsigned good = 0, failures = 0;
	uint32_t published_usb_generation = 0;
	int32_t last_online = -2;
	gpio.mapping = ml_io_map_unmappable(gpio.physical, bytes, VM_WIMG_IO);
	if (!gpio.mapping) hakios_tl("ace6-sn28: cannot map gauge GPIO\n");
	bool mapped = gpio.mapping != 0;
	if (mapped && hardware) {
		geni.gcc.base = ml_io_map_unmappable(ACE6_HUB_GCC_BASE, round_page(ACE6_HUB_GCC_BYTES), VM_WIMG_IO);
		geni.i2c.se.base = ml_io_map_unmappable(SN28_GENI_BASE, GENI_SE_SIZE, VM_WIMG_IO);
		for (unsigned pin = 0; pin < 2; pin++) geni.pins[pin] = gpio.mapping + xg_pin(pin) - gpio.physical;
		mapped = geni.gcc.base && geni.i2c.se.base;
		if (!mapped) hakios_tl("ace6-sn28: cannot map GENI or GCC\n");
	}
	while (mapped && !sn28_stop_requested) {
		struct xg_pack sample;
		uint64_t now = mach_absolute_time();
		bool read_details = (mode == ACE6_BATTERY_SN28_CHARGE_POLICY || qualify) && now >= details_at;
		bool authenticate = native_policy && !pack_verified && now >= auth_retry_at;
		enum xg_result result = hardware ?
		    sn28_sample_geni(&geni, &sample, read_details ? &details : NULL, qmax_mah,
		        !good && failures < 4, failures < 4 || failures % 12 == 11,
		        authenticate ? &pack_verified : NULL) :
		    sn28_sample_gpio(&gpio, &sample);
		if (result) pack_verified = false;
		if (authenticate) {
			auth_retry_at = now + details_period;
			hakios_tl("ace6-sn28: AP pack authentication verified=%u\n", (unsigned)pack_verified);
		}
		if (qualify) sn28_record_charge_sample(result ? NULL : &sample, now, pack_verified);
		const struct ace6_battery_usb usb = ace6_battery_usb_snapshot();
		if (!result) {
			if (read_details) details_at = now + details_period;
			last_sample = sample;
			good++;
			if (good <= 4 || good % 12 == 0 || last_online != usb.online) {
				hakios_tl("ace6-sn28: sample=%u cells_mV=%u/%u pack_mV=%u soc=%u current_uA=%d "
				    "temp_centi=%d usb_online=%d restored=1 backend=%s remaining_mAh=%u full_mAh=%u cycles=%u\n",
				    good, sample.cell_mv[0],
				    sample.cell_mv[1], sample.pack_mv, sample.soc, sample.current_ua,
				    sample.temperature_centi, usb.online, hardware ? "geni" : "gpio",
				    sample.remaining_mah, sample.full_mah, sample.cycles);
			}
		} else {
			failures++;
			if (failures <= 4 || failures % 12 == 0 || result == XgRestore) {
				hakios_tl("ace6-sn28: sample failed result=%u failures=%u safe=%u\n",
				    result, failures, (unsigned)sn28_bus_safe);
			}
			if (result == XgRestore) {
				if (!hardware && xg_gpio_restore(&gpio.io, &gpio.pins)) sn28_bus_safe = true;
				hakios_tl("ace6-sn28: stopped after gauge restore error safe=%u\n",
				    (unsigned)sn28_bus_safe);
				break;
			}
		}
		/* PMIC changes can arrive independently of a successful gauge read.
		 * Keep the last measured capacity for IOKit. Only a fresh gauge read
		 * above can qualify the sample for the charging policy. */
		if (good && (!result || usb.generation != published_usb_generation || usb.online != last_online)) {
			sn28_publish(&last_sample, usb, &details, qmax_mah);
			published_usb_generation = usb.generation;
			last_online = usb.online;
		}
		assert_wait_timeout((event_t)&sn28_stop_requested, THREAD_UNINT, 5, NSEC_PER_SEC);
		/* Check after arming the wait so an update concurrent with publication cannot be lost. */
		if (!sn28_stop_requested && usb.generation == ace6_battery_usb_generation()) thread_block(THREAD_CONTINUE_NULL);
		else clear_wait(current_thread(), THREAD_AWAKENED);
	}
	if (qualify) sn28_record_charge_sample(NULL, 0, false);
	if (geni.i2c.se.base) ml_io_unmap(geni.i2c.se.base, GENI_SE_SIZE);
	if (geni.gcc.base) ml_io_unmap(geni.gcc.base, round_page(ACE6_HUB_GCC_BYTES));
	if (gpio.mapping) ml_io_unmap(gpio.mapping, bytes);
	sn28_live = false;
	thread_terminate(current_thread());
}

void
ace6_sn28_usb_changed(void)
{
	if (sn28_live && !sn28_stop_requested) thread_wakeup((event_t)&sn28_stop_requested);
}

void
ace6_sn28_init(void)
{
	if (!ace6_battery_is_sn28(ace6_battery_mode()) || sn28_stop_requested ||
	    !hakios_board_has(HAKIOS_HAS_GPU_A830) || !hakios_board_has(HAKIOS_HAS_TOUCH_S3910)) return;
	hakios_battery_prepare_power_source();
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

/* Called after the other CPUs have stopped. An interrupted gauge transaction
 * cannot complete at this point, so require a reset instead of a warm return. */
bool
ace6_sn28_can_return(void)
{
	return sn28_bus_safe;
}
