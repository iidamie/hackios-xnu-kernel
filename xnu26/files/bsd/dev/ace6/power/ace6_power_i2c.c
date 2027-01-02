/* SPDX-License-Identifier: MIT */
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <mach/mach_time.h>
#include <sys/errno.h>
#include <sys/ace6_battery.h>
#include <vm/memory_types.h>
#include "board.h"
#define HAKIOS_MMIO_SYNC
#define HAKIOS_CC_JOURNAL_SIZE 4
#include "mmio.h"
#include "Ace6Sc8517.h"
#include "ace6_power_i2c.h"

extern vm_offset_t ml_io_map_unmappable(vm_offset_t, vm_size_t, unsigned);
extern void ml_io_unmap(vm_offset_t, vm_size_t);
extern void hakios_tl(const char *, ...) __printflike(1, 2);

static LCK_GRP_DECLARE(ace6_power_i2c_group, "ace6-power-i2c");
static LCK_MTX_DECLARE(ace6_power_i2c_lock, &ace6_power_i2c_group);
static _Atomic bool ace6_power_i2c_safe = true;

bool
ace6_power_i2c_claim(void)
{
	lck_mtx_lock(&ace6_power_i2c_lock);
	if (ace6_power_i2c_safe) {
		ace6_power_i2c_safe = false;
		return true;
	}
	lck_mtx_unlock(&ace6_power_i2c_lock);
	return false;
}

void
ace6_power_i2c_release(bool restored)
{
	ace6_power_i2c_safe = restored;
	lck_mtx_unlock(&ace6_power_i2c_lock);
}

/* The loader checks after stopping the workers. An interrupted transfer
 * or an unrestored vote requires a reset instead of a warm return. */
bool
ace6_power_i2c_can_return(void)
{
	return ace6_power_i2c_safe;
}

static uint64_t
power_i2c_now_us(void)
{
	uint64_t ns;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / NSEC_PER_USEC;
}

static bool
power_i2c_wait_us(unsigned us)
{
	assert_wait_timeout((event_t)&ace6_power_i2c_safe, THREAD_UNINT, us, NSEC_PER_USEC);
	thread_block(THREAD_CONTINUE_NULL);
	return true;
}

enum sc8517_operation { SC8517_READ_MOS, SC8517_READ_IDLE, SC8517_READ_BYPASS, SC8517_START, SC8517_STOP };

/* Exactly one operation per hub claim. Transitions are serialized with SN28. */
static int
power_i2c_sc8517(enum sc8517_operation operation, bool *status, bool *owned, bool (*eligible)(void))
{
	const vm_offset_t sda = 0xf1ce000u, scl = 0xf1cf000u;
	const vm_offset_t pin_page = trunc_page(sda);
	const vm_size_t pin_bytes = round_page(scl + sizeof(uint32_t)) - pin_page;
	const vm_size_t gcc_bytes = round_page(ACE6_HUB_GCC_BYTES);
	if (!ace6_power_i2c_claim()) return EBUSY;
	vm_offset_t pins = ml_io_map_unmappable(pin_page, pin_bytes, VM_WIMG_IO);
	struct ace6_hub_i2c geni = {
		.gcc = { .name = "gcc", .base = ml_io_map_unmappable(ACE6_HUB_GCC_BASE, gcc_bytes, VM_WIMG_IO) },
		.i2c = { .se = { .name = "Ace6 QUP hub S8", .i2c_hub = true,
		    .base = ml_io_map_unmappable(0x9a0000u, GENI_SE_SIZE, VM_WIMG_IO) },
		    .source_hz = 19200000, .now_us = power_i2c_now_us, .wait_us = power_i2c_wait_us },
		.pins = { pins + sda - pin_page, pins + scl - pin_page },
		.port = &sc8517_hub_port,
	};
	int result = ENXIO;
	bool restored = true;
	bool readback = false;
	if (pins && geni.gcc.base && geni.i2c.se.base) {
		const char *error = ace6_hub_i2c_begin(&geni);
		if (!error) {
			switch (operation) {
			case SC8517_READ_MOS: error = ace6_sc8517_read_work_status(&geni.i2c, &readback); break;
			case SC8517_READ_IDLE: error = ace6_sc8517_read_idle_state(&geni.i2c, &readback); break;
			case SC8517_READ_BYPASS: error = ace6_sc8517_read_state(&geni.i2c, true, &readback); break;
			case SC8517_START: error = ace6_sc8517_start_bypass(&geni.i2c, owned, eligible); break;
			case SC8517_STOP: error = ace6_sc8517_stop_work(&geni.i2c, owned); break;
			}
		}
		if (geni.i2c.se.saved && !ace6_hub_i2c_wait_complete(&geni) && !error)
			error = "GENI idle timeout";
		restored = ace6_hub_i2c_end(&geni);
		result = (error || !restored) ? EIO : 0;
		if (result) hakios_tl("ace6-battery: SC8517 %s error=%s restored=%u\n",
		    operation == SC8517_START ? "start" : operation == SC8517_STOP ? "shutdown" : "readback",
		    error ? error : "resource restoration", (unsigned)restored);
	}
	if (geni.i2c.se.base) ml_io_unmap(geni.i2c.se.base, GENI_SE_SIZE);
	if (geni.gcc.base) ml_io_unmap(geni.gcc.base, gcc_bytes);
	if (pins) ml_io_unmap(pins, pin_bytes);
	ace6_power_i2c_release(restored);
	if (!result && status) *status = readback;
	return result;
}

int
ace6_sc8517_read_enabled(bool *enabled)
{
	return power_i2c_sc8517(SC8517_READ_MOS, enabled, NULL, NULL);
}

int
ace6_sc8517_read_idle(bool *idle)
{
	return power_i2c_sc8517(SC8517_READ_IDLE, idle, NULL, NULL);
}

int
ace6_sc8517_read_bypass(bool *working)
{
	return power_i2c_sc8517(SC8517_READ_BYPASS, working, NULL, NULL);
}

int
ace6_sc8517_start_owned(bool *owned, bool (*eligible)(void))
{
	return power_i2c_sc8517(SC8517_START, NULL, owned, eligible);
}

int
ace6_sc8517_shutdown_owned(bool *owned)
{
	if (!*owned) return EPERM;
	return power_i2c_sc8517(SC8517_STOP, NULL, owned, NULL);
}
