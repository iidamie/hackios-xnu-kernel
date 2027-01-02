/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include "fakekernel.h"
#include "power/Sn28Read.h"
#include "sys/ace6_battery.h"

static _Atomic bool sn28_stop_requested, sn28_live;
static uint64_t now_ms, wait_until_ms;
static uint32_t usb_generation;
static bool armed;
static unsigned arms, blocks, clears;
static void (*on_arm)(void), (*on_block)(void);
static void assert_wait_deadline(event_t, int, uint64_t);
#include "dev/ace6/power/Ace6Sn28Sampling.inc"

uint64_t mach_absolute_time(void) { return now_ms * NSEC_PER_MSEC; }
void absolutetime_to_nanoseconds(uint64_t ticks, uint64_t *ns) { *ns = ticks; }
uint32_t ace6_battery_usb_generation(void) { return usb_generation; }
thread_t current_thread(void) { return NULL; }

static void
assert_wait_deadline(event_t event, int interruptible, uint64_t deadline)
{
	assert(event == (event_t)&sn28_sample_epoch && interruptible == THREAD_UNINT && !armed);
	arms++;
	wait_until_ms = deadline / NSEC_PER_MSEC;
	if (on_arm) on_arm();
	armed = true;
}

void
thread_wakeup(event_t event)
{
	assert(event == (event_t)&sn28_sample_epoch);
	armed = false;
}

kern_return_t
clear_wait(thread_t thread, wait_result_t result)
{
	assert(thread == current_thread() && result == THREAD_AWAKENED);
	clears++;
	armed = false;
	return KERN_SUCCESS;
}

wait_result_t
thread_block(thread_continue_t continuation)
{
	assert(armed && continuation == THREAD_CONTINUE_NULL);
	blocks++;
	if (on_block) {
		on_block();
		assert(!armed);
		return THREAD_AWAKENED;
	}
	now_ms = wait_until_ms;
	armed = false;
	return THREAD_TIMED_OUT;
}

static void
test_snapshots(void)
{
	const struct xg_pack pack = { .cell_mv = { 3901, 3869 }, .temperature_centi = 2500,
	    .current_ua = -200000, .soc = 32, .cycles = 14 };
	struct ace6_charge_gauge sample = { 0 };
	assert(!ace6_sn28_ufcs_begin_sampling());
	sn28_live = true;
	now_ms = 100;
	uint64_t in_flight = sn28_sample_epoch;
	uint64_t first = ace6_sn28_ufcs_begin_sampling();
	assert(first && !ace6_sn28_ufcs_begin_sampling());
	sn28_record_charge_sample(&pack, mach_absolute_time(), true, in_flight);
	assert(ace6_sn28_charge_snapshot(&sample) && sample.cell_max_mv == 3901 && sample.cell_min_mv == 3869);
	assert(!ace6_sn28_ufcs_snapshot(first, &sample));
	sn28_record_charge_sample(&pack, mach_absolute_time(), true, first);
	assert(ace6_sn28_ufcs_snapshot(first, &sample) && sample.pack_verified && sample.current_ua == -200000);
	assert(sample.sampled_ms == 100 && sample.temperature_centi == 2500 && sample.soc == 32 && sample.cycles == 14);
	now_ms = 1100;
	assert(ace6_sn28_ufcs_snapshot(first, &sample));
	now_ms++;
	assert(!ace6_sn28_ufcs_snapshot(first, &sample));
	now_ms = 6099;
	assert(ace6_sn28_charge_snapshot(&sample));
	now_ms++;
	assert(!ace6_sn28_charge_snapshot(&sample));

	ace6_sn28_ufcs_end_sampling(first);
	uint64_t second = ace6_sn28_ufcs_begin_sampling();
	assert(second && second != first);
	ace6_sn28_ufcs_end_sampling(first);
	sn28_record_charge_sample(&pack, mach_absolute_time(), true, first);
	assert(!ace6_sn28_ufcs_snapshot(first, &sample) && !ace6_sn28_ufcs_snapshot(second, &sample));
	sn28_record_charge_sample(&pack, mach_absolute_time(), false, second);
	assert(ace6_sn28_ufcs_snapshot(second, &sample) && !sample.pack_verified);
	sn28_record_charge_sample(NULL, 0, false, second);
	assert(!ace6_sn28_charge_snapshot(&sample) && !ace6_sn28_ufcs_snapshot(second, &sample));
	sn28_record_charge_sample(&pack, mach_absolute_time(), true, second);
	sn28_stop_requested = true;
	assert(!ace6_sn28_ufcs_snapshot(second, &sample));
	ace6_sn28_ufcs_end_sampling(second);
	sn28_stop_requested = false;
}

static void start_during_arm(void) { assert(ace6_sn28_ufcs_begin_sampling()); }
static void usb_during_arm(void) { usb_generation++; thread_wakeup((event_t)&sn28_sample_epoch); }
static void stop_during_arm(void) { sn28_stop_requested = true; thread_wakeup((event_t)&sn28_sample_epoch); }

static void
release_during_block(void)
{
	assert(wait_until_ms == 20500);
	now_ms += 100;
	on_block = NULL;
	ace6_sn28_ufcs_end_sampling(sn28_sample_epoch);
}

static void
wait_next(uint64_t epoch)
{
	sn28_wait_next(epoch, usb_generation, SN28_SAMPLE_PERIOD_MS * NSEC_PER_MSEC,
	    SN28_UFCS_SAMPLE_PERIOD_MS * NSEC_PER_MSEC);
}

static void
test_waits(void)
{
	now_ms = 10000;
	wait_next(sn28_sample_epoch);
	assert(now_ms == 15000 && arms == 1 && blocks == 1);
	uint64_t idle = sn28_sample_epoch;
	on_arm = start_during_arm;
	wait_next(idle);
	assert(now_ms == 15000 && arms == 2 && blocks == 1 && clears == 1);
	on_arm = NULL;
	wait_next(idle);
	assert(arms == 2 && blocks == 1);
	wait_next(sn28_sample_epoch);
	assert(now_ms == 15500 && arms == 3 && blocks == 2);

	now_ms = 20000;
	on_block = release_during_block;
	wait_next(sn28_sample_epoch);
	assert(now_ms == 25000 && arms == 5 && blocks == 4 && clears == 1);
	on_arm = usb_during_arm;
	wait_next(sn28_sample_epoch);
	assert(now_ms == 25000 && arms == 6 && blocks == 4 && clears == 2);
	on_arm = stop_during_arm;
	wait_next(sn28_sample_epoch);
	assert(now_ms == 25000 && arms == 7 && blocks == 4 && clears == 3 && !armed);
}

int
main(void)
{
	test_snapshots();
	test_waits();
	puts("SN28 sampling: session turnover, freshness, invalidation and wait races passed");
	return 0;
}
