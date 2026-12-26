/* SPDX-License-Identifier: MIT */
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/thread_call.h>
#include <machine/machine_routines.h>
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
enum { SDAM0_PPID = 0x090, CORE_BYTES = 0x3000, OWNER_BYTES = 0x1000, SAMPLE_VALID_US = 3000000 };

static vm_offset_t observer_map, writer_map, adc_reader;
static thread_call_t sampler;
static uint64_t generation, requested_generation, sampled_at;
static bool valid, busy;
static struct ace6_usbtemp_pair sample;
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
usbtemp_sample(thread_call_param_t first __unused, thread_call_param_t second __unused)
{
	lck_mtx_lock(&usbtemp_lock);
	uint64_t captured_generation = requested_generation;
	bool current = captured_generation == generation;
	if (!current) busy = false;
	lck_mtx_unlock(&usbtemp_lock);
	if (!current) return;

	struct ace6_usbtemp_pair pair;
	uint16_t left, right;
	const uint64_t started_at = usbtemp_now_us();
	enum ace6_adc_result result = ace6_adc_read_code(&adc, ACE6_ADC_LEFT, &left);
	if (result == ACE6_ADC_OK) result = ace6_adc_read_code(&adc, ACE6_ADC_RIGHT, &right);
	if (result == ACE6_ADC_OK &&
	    (!ace6_ntc_decode(left, &pair.left) || !ace6_ntc_decode(right, &pair.right)))
		result = ACE6_ADC_INVALID;

	lck_mtx_lock(&usbtemp_lock);
	if (captured_generation == generation) {
		valid = result == ACE6_ADC_OK;
		if (valid) {
			sample = pair;
			sampled_at = started_at;
		}
	}
	busy = false;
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
ace6_usbtemp_request(void)
{
	lck_mtx_lock(&usbtemp_lock);
	if (sampler && !busy) {
		busy = true;
		requested_generation = generation;
		thread_call_enter(sampler);
	}
	lck_mtx_unlock(&usbtemp_lock);
}

void
ace6_usbtemp_invalidate(void)
{
	lck_mtx_lock(&usbtemp_lock);
	generation++;
	valid = false;
	lck_mtx_unlock(&usbtemp_lock);
}

bool
ace6_usbtemp_snapshot(struct ace6_usbtemp_pair *pair)
{
	lck_mtx_lock(&usbtemp_lock);
	bool fresh = valid && usbtemp_now_us() - sampled_at < SAMPLE_VALID_US;
	if (fresh) *pair = sample;
	lck_mtx_unlock(&usbtemp_lock);
	return fresh;
}

void
ace6_usbtemp_stop(void)
{
	ace6_usbtemp_invalidate();
	if (sampler) {
		thread_call_cancel_wait(sampler);
		thread_call_free(sampler);
		sampler = NULL;
	}
	busy = false;
	usbtemp_unmap(writer_map, ARB_V7_WRITE_CHANNEL);
	usbtemp_unmap(observer_map, ARB_V7_OBSERVER_SIZE);
	writer_map = observer_map = adc_reader = 0;
}
