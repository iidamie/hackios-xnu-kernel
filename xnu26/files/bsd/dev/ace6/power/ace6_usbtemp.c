/* SPDX-License-Identifier: MIT */
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/thread_call.h>
#include <machine/machine_routines.h>
#include <sys/ace6_battery.h>
#include <vm/memory_types.h>

#include "kernel.h"
#include "board.h"
#include "log.h"
#define HAKIOS_MMIO_SYNC
#include "mmio.h"
#include "spmi.h"
#include "Ace6UsbTempAdc.h"
#include "ace6_usbtemp.h"

extern void hakios_spmi_lock(void);
extern void hakios_spmi_unlock(void);

/* PLQ110 live FDT: PMK8550 SID 0, ADC5 SDAM0 at 0x9000,
 * PMIC arbiter bus 0 and AP execution environment 0. */
enum { SDAM0_PPID = 0x090, CORE_BYTES = 0x3000, OWNER_BYTES = 0x1000 };

static vm_offset_t observer_map, writer_map, adc_reader;
static thread_call_t sampler;
static uintptr_t generation;
static uint64_t sampled_at;
static bool active, valid, battery_present;
static struct ace6_ntc sample[2];
static struct ace6_usbtemp_policy policy;
static LCK_GRP_DECLARE(usbtemp_group, "ace6-usbtemp");
static LCK_MTX_DECLARE(usbtemp_lock, &usbtemp_group);

static uint64_t
usbtemp_now_us(void)
{
	uint64_t ns;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / NSEC_PER_USEC;
}

static void
usbtemp_wait_us(unsigned interval)
{
	uint64_t deadline;
	clock_interval_to_deadline(interval, NSEC_PER_USEC, &deadline);
	assert_wait_deadline((event_t)&sampler, THREAD_UNINT, deadline);
	thread_block(THREAD_CONTINUE_NULL);
}

static bool
usbtemp_adc_read(void *unused __unused, uint8_t reg, uint8_t *bytes, unsigned count)
{
	boolean_t interrupts = ml_set_interrupts_enabled(FALSE);
	hakios_spmi_lock();
	const char *error = hakios_spmi_read(adc_reader, reg, bytes, count);
	hakios_spmi_unlock();
	ml_set_interrupts_enabled(interrupts);
	return error == NULL;
}

static bool
usbtemp_adc_write(void *unused __unused, uint8_t reg, const uint8_t *bytes, unsigned count)
{
	boolean_t interrupts = ml_set_interrupts_enabled(FALSE);
	hakios_spmi_lock();
	const char *error = hakios_spmi_write_bytes(writer_map, reg, bytes, count);
	hakios_spmi_unlock();
	ml_set_interrupts_enabled(interrupts);
	return error == NULL;
}

static struct ace6_adc_io adc = {
	.read = usbtemp_adc_read, .write = usbtemp_adc_write, .now_us = usbtemp_now_us, .wait_us = usbtemp_wait_us,
};

static void
usbtemp_unmap(vm_offset_t address, vm_size_t bytes)
{
	if (address) ml_io_unmap(trunc_page(address), round_page(address - trunc_page(address) + bytes));
}

static bool
usbtemp_map_sdam0(void)
{
	struct hakios_spmi arb = {
		.core = ml_io_map_unmappable(0x0c400000, CORE_BYTES, VM_WIMG_IO),
		.cnfg = ml_io_map_unmappable(0x0c42d000, OWNER_BYTES, VM_WIMG_IO),
	};
	int channel = -1;
	bool writable = false;
	if (arb.core && arb.cnfg) {
		arb.version = rd(arb.core + ARB_VERSION);
		arb.channels = rd(arb.core + ARB_FEATURES) & 0x7ff;
		if (hakios_spmi_is_v7(&arb) && arb.channels <= ARB_MAX_CHANNELS)
			channel = hakios_spmi_find(&arb, SDAM0_PPID, &writable);
	}
	usbtemp_unmap(arb.core, CORE_BYTES);
	usbtemp_unmap(arb.cnfg, OWNER_BYTES);
	if (channel < 0 || !writable) return false;

	observer_map = ml_io_map_unmappable(0x0c440000, ARB_V7_OBSERVER_SIZE, VM_WIMG_IO);
	writer_map = ml_io_map_unmappable(0x0c500000 + ARB_V7_WRITE_CHANNEL * channel,
	    ARB_V7_WRITE_CHANNEL, VM_WIMG_IO);
	if (!observer_map || !writer_map) return false;
	arb.observer = observer_map;
	adc_reader = hakios_spmi_observer(&arb, channel);
	return true;
}

static void
usbtemp_schedule(unsigned delay_ms)
{
	if (delay_ms) {
		uint64_t deadline;
		clock_interval_to_deadline(delay_ms, NSEC_PER_MSEC, &deadline);
		thread_call_enter_delayed_with_leeway(sampler, (void *)generation, deadline, 0,
		    delay_ms == ACE6_USBTEMP_CONFIRM_MS ? THREAD_CALL_DELAY_SYS_CRITICAL : THREAD_CALL_DELAY_SYS_NORMAL);
	} else {
		thread_call_enter1(sampler, (void *)generation);
	}
}

static void
usbtemp_sample(thread_call_param_t first __unused, thread_call_param_t tag)
{
	lck_mtx_lock(&usbtemp_lock);
	bool current = active && (uintptr_t)tag == generation;
	lck_mtx_unlock(&usbtemp_lock);
	if (!current) return;

	struct ace6_ntc pair[2] = { 0 };
	uint16_t left, right;
	const uint64_t started_at = usbtemp_now_us();
	enum ace6_adc_result result = ace6_adc_read_code(&adc, ACE6_ADC_LEFT, &left);
	if (result == ACE6_ADC_OK) result = ace6_adc_read_code(&adc, ACE6_ADC_RIGHT, &right);
	if (result == ACE6_ADC_OK &&
	    (!ace6_ntc_decode(left, &pair[0]) || !ace6_ntc_decode(right, &pair[1])))
		result = ACE6_ADC_INVALID;
	const uint64_t now = usbtemp_now_us();
	struct ace6_charge_gauge gauge = { 0 };
	bool gauge_valid = ace6_sn28_charge_snapshot(&gauge, now / 1000);

	lck_mtx_lock(&usbtemp_lock);
	if (active && (uintptr_t)tag == generation) {
		valid = result == ACE6_ADC_OK && now - started_at < ACE6_USBTEMP_MONITOR_MS * 1000;
		const int16_t ntc[] = { pair[0].celsius, pair[1].celsius };
		if (valid) {
			sample[0] = pair[0];
			sample[1] = pair[1];
			sampled_at = now;
		}
		unsigned delay = ace6_usbtemp_observe(&policy, now / 1000, ntc, valid,
		    gauge.temperature_centi, battery_present && gauge_valid);
		if (delay == ACE6_USBTEMP_MONITOR_MS) {
			delay = ace6_usbtemp_poll_interval(delay, valid, pair[0].mv, pair[1].mv);
		}
		if (delay) usbtemp_schedule(delay);
	}
	lck_mtx_unlock(&usbtemp_lock);
}

bool
ace6_usbtemp_start(void)
{
	const struct hakios_board *board = hakios_board();
	if (!board || strcmp(board->name, "ace6") != 0) return false;
	if (usbtemp_map_sdam0()) {
		sampler = thread_call_allocate_with_options(usbtemp_sample, NULL,
		    THREAD_CALL_PRIORITY_LOW, THREAD_CALL_OPTIONS_ONCE);
	}
	if (!sampler) {
		ace6_usbtemp_stop();
		return false;
	}
	hakios_say("ace6-usbtemp: PMK8550 SDAM0 available for connector qualification\n");
	return true;
}

void
ace6_usbtemp_monitor(bool present)
{
	lck_mtx_lock(&usbtemp_lock);
	battery_present = present;
	if (sampler && !active) {
		active = true;
		if (!policy.trip) usbtemp_schedule(0);
		else if (policy.recovery == ACE6_USBTEMP_RECOVERY_CHECKING) usbtemp_schedule(ACE6_USBTEMP_RECOVERY_MS);
	}
	lck_mtx_unlock(&usbtemp_lock);
}

static void
usbtemp_invalidate_locked(void)
{
	generation++;
	valid = false;
	active = false;
	battery_present = false;
	ace6_usbtemp_clear_history(&policy);
	if (sampler) thread_call_cancel(sampler);
}

void
ace6_usbtemp_invalidate(void)
{
	lck_mtx_lock(&usbtemp_lock);
	if (active) usbtemp_invalidate_locked();
	lck_mtx_unlock(&usbtemp_lock);
}

struct ace6_usbtemp_status
ace6_usbtemp_snapshot(void)
{
	lck_mtx_lock(&usbtemp_lock);
	const unsigned max_age_ms = policy.trip ? 2 * ACE6_USBTEMP_RECOVERY_MS : 2 * ACE6_USBTEMP_MONITOR_MS;
	struct ace6_usbtemp_status status = {
		.fresh = ace6_usbtemp_pair_safe(valid, sample[0].celsius, sample[1].celsius) &&
		    usbtemp_now_us() - sampled_at < max_age_ms * 1000,
		.trip = policy.trip, .checking = policy.checking,
		.recovery = policy.recovery, .cooldown = policy.cooldown,
	};
	if (status.fresh) {
		status.left = sample[0];
		status.right = sample[1];
	}
	lck_mtx_unlock(&usbtemp_lock);
	return status;
}

void
ace6_usbtemp_stop(void)
{
	lck_mtx_lock(&usbtemp_lock);
	usbtemp_invalidate_locked();
	thread_call_t call = sampler;
	sampler = NULL;
	lck_mtx_unlock(&usbtemp_lock);
	if (call) {
		thread_call_cancel_wait(call);
		thread_call_free(call);
	}
	usbtemp_unmap(writer_map, ARB_V7_WRITE_CHANNEL);
	usbtemp_unmap(observer_map, ARB_V7_OBSERVER_SIZE);
	writer_map = observer_map = adc_reader = 0;
}
