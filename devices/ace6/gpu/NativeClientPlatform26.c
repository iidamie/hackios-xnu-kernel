/* SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <pexpert/pexpert.h>

#include "board.h"
#include "NativeClientBoot.h"

extern void hakios_tl(const char *, ...) __printflike(1, 2);
extern void hakios_ace6_gpu_legacy_inputs_init(void);
extern void hakios_ace6_gpu_s0_init(void);
extern void hakios_ace6_gpu_rpmh_init(void);
extern int hakios_ace6_gpu_clock_can_return(void);
extern int hakios_ace6_gpu_clock_prepare_return(void);
extern int hakios_ace6_gpu_rpmh_can_return(void);
extern int hakios_ace6_gpu_rpmh_prepare_return(void);

void hakios_ace6_gpu_inputs_init(void);
void hakios_ace6_gpu_inputs_schedule_return(void);
bool hakios_ace6_gpu_probe_prepare_return(void);

/* Observed by the common USB diagnostic endpoint. */
uint32_t hakios_ace6_gpu_batch_stage;
enum {
	NativeClientPreparing = 0x100,
	NativeClientWorker = 0x101,
	NativeClientRetired = 0x102,
	NativeClientBlocked = 0x103,
};
static unsigned setup_active;
static unsigned setup_closed;

void
hakios_ace6_gpu_inputs_init(void)
{
	uint32_t client = 0, adsp = 0, gpu = 0, adreno = 0, legacy_return = 0;
	if (!hakios_board_has(HAKIOS_HAS_GPU_A830) ||
	    !PE_parse_boot_argn("ace6_gpu_client", &client, sizeof(client)) ||
	    (client != 16 && client != 18)) {
		return;
	}
	PE_parse_boot_argn("adsp", &adsp, sizeof(adsp));
	PE_parse_boot_argn("gpu", &gpu, sizeof(gpu));
	PE_parse_boot_argn("adreno", &adreno, sizeof(adreno));
	PE_parse_boot_argn("ace6_gpu_return_after", &legacy_return, sizeof(legacy_return));
	if (adsp || gpu || adreno || legacy_return) {
		hakios_tl("ACE6 NATIVE CLIENT BLOCKED; competing GPU, DSP or legacy timer requested.\n");
		return;
	}

	__atomic_store_n(&setup_active, 1, __ATOMIC_SEQ_CST);
	if (__atomic_load_n(&setup_closed, __ATOMIC_SEQ_CST)) {
		__atomic_store_n(&setup_active, 0, __ATOMIC_SEQ_CST);
		return;
	}
	__atomic_store_n(&hakios_ace6_gpu_batch_stage, NativeClientPreparing, __ATOMIC_RELEASE);
	/* Let common's runtime USB enumerate before the first hardware operation. */
	assert_wait_timeout((event_t)&setup_active, THREAD_UNINT, 3, NSEC_PER_SEC);
	thread_block(THREAD_CONTINUE_NULL);
	hakios_ace6_gpu_legacy_inputs_init();
	hakios_ace6_gpu_s0_init();
	hakios_ace6_gpu_rpmh_init();
	if (hakios_ace6_gpu_rpmh_can_return()) {
		__atomic_store_n(&hakios_ace6_gpu_batch_stage, NativeClientWorker, __ATOMIC_RELEASE);
		hakios_ace6_gpu_client_bootstrap();
	} else {
		__atomic_store_n(&hakios_ace6_gpu_batch_stage, NativeClientBlocked, __ATOMIC_RELEASE);
	}
	__atomic_store_n(&setup_active, 0, __ATOMIC_SEQ_CST);
}

void
hakios_ace6_gpu_inputs_schedule_return(void)
{
	/* The 23G90 loader owns the 120-second deadline and peripheral teardown. */
	if (hakios_ace6_gpu_client_timed_return_ready() &&
	    hakios_ace6_gpu_rpmh_can_return() && hakios_ace6_gpu_clock_can_return()) {
		__atomic_store_n(&hakios_ace6_gpu_batch_stage, NativeClientRetired, __ATOMIC_RELEASE);
	}
}

bool
hakios_ace6_gpu_probe_prepare_return(void)
{
	__atomic_store_n(&setup_closed, 1, __ATOMIC_SEQ_CST);
	return !__atomic_load_n(&setup_active, __ATOMIC_SEQ_CST) &&
	       hakios_ace6_gpu_client_prepare_return() &&
	       hakios_ace6_gpu_rpmh_prepare_return() &&
	       hakios_ace6_gpu_clock_prepare_return();
}
