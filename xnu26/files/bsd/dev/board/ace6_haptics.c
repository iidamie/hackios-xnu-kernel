/* OnePlus Ace 6 PMIH010X haptics, fed by the existing HakiosAudio Actuator. */
#include <arm/memory_types.h>
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/vm_param.h>
#include <machine/machine_routines.h>
#include <miscfs/devfs/devfs.h>
#include <os/atomic_private.h>
#include <pexpert/pexpert.h>
#include <sys/conf.h>
#include <sys/errno.h>
#include <sys/uio.h>
#include <vm/memory_types.h>

#include "kernel.h"
#include "board.h"
#include "log.h"
#define HAKIOS_MMIO_SYNC
#include "mmio.h"
#include "spmi.h"
#include "Ace6HapticsHardware.h"
#include "Ace6HapticsStream.h"

void ace6_haptics_init(void);
void ace6_haptics_stop_for_return(void);
bool ace6_haptics_prepare_return(void);
extern bool HakiosHapticsReadyOnResources(void);
extern void HakiosHapticsGone(void);
extern void hakios_spmi_lock(void);
extern void hakios_spmi_unlock(void);

/* PLQ110's PMIC arbiter 0, EE 0. The live APID map determines the channels. */
#define HAP_ARB_CORE 0x0c400000UL
#define HAP_ARB_OWNER 0x0c42d000UL
#define HAP_ARB_RW 0x0c500000UL
#define HAP_ARB_RO 0x0c440000UL
#define HAP_ARB_CORE_SIZE 0x3000UL
#define HAP_ARB_OWNER_SIZE 0x4000UL

static struct hakios_spmi arb;
static vm_offset_t observer[HAP_BLOCKS], writer[HAP_BLOCKS];
static enum { HAP_GATE_IDLE, HAP_GATE_BUSY, HAP_GATE_CLOSED } gate;
static bool online, stopping, worker_done;
static uint64_t period_ticks, idle_ticks, max_play_ticks;

static LCK_GRP_DECLARE(haptic_lck_grp, "ace6-haptics");
static LCK_SPIN_DECLARE(stream_lock, &haptic_lck_grp);
static struct hap_stream stream;
static uint64_t last_input, rest_until;
static unsigned writer_generation;

static void
unmap(vm_offset_t addr, vm_size_t bytes)
{
	if (addr != 0) {
		vm_offset_t page = trunc_page(addr);
		ml_io_unmap(page, round_page(addr - page + bytes));
	}
}

static bool
map_arbiter(bool writable)
{
	arb.core = ml_io_map_unmappable(HAP_ARB_CORE, HAP_ARB_CORE_SIZE, VM_WIMG_IO);
	arb.cnfg = ml_io_map_unmappable(HAP_ARB_OWNER, HAP_ARB_OWNER_SIZE, VM_WIMG_IO);
	arb.observer = ml_io_map_unmappable(HAP_ARB_RO, ARB_V7_OBSERVER_SIZE, VM_WIMG_IO);
	if (arb.core == 0 || arb.cnfg == 0 || arb.observer == 0) {
		return false;
	}
	arb.version = rd(arb.core + ARB_VERSION);
	arb.channels = rd(arb.core + ARB_FEATURES) & 0x7ff;
	if (!hakios_spmi_is_v7(&arb) || !hap_apid_count_valid(arb.channels)) {
		hakios_say("ace6-haptics: unsupported SPMI arbiter 0x%x APIDs=%u\n", arb.version, arb.channels);
		return false;
	}
	for (unsigned i = 0; i < HAP_BLOCKS; i++) {
		bool ours;
		int channel = hakios_spmi_find(&arb, 0x7f0 + i, &ours);
		hakios_say("ace6-haptics: PPID 0x%x APID %d AP-owner %d\n", 0x7f0 + i, channel, ours);
		if (channel < 0 || (writable && i != HAP_BOOST && !ours)) {
			return false;
		}
		observer[i] = hakios_spmi_observer(&arb, channel);
		if (writable && i != HAP_BOOST) {
			writer[i] = ml_io_map_unmappable(HAP_ARB_RW + ARB_V7_WRITE_CHANNEL * channel,
			    ARB_V7_WRITE_CHANNEL, VM_WIMG_IO);
			if (writer[i] == 0) {
				return false;
			}
		}
	}
	return true;
}

static void
unmap_arbiter(void)
{
	for (unsigned i = 0; i < HAP_BLOCKS; i++) {
		unmap(writer[i], ARB_V7_WRITE_CHANNEL);
	}
	unmap(arb.observer, ARB_V7_OBSERVER_SIZE);
	unmap(arb.cnfg, HAP_ARB_OWNER_SIZE);
	unmap(arb.core, HAP_ARB_CORE_SIZE);
}

static bool
pmic_read(unsigned block, uint8_t reg, uint8_t *data, unsigned count)
{
	boolean_t interrupts = ml_set_interrupts_enabled(FALSE);
	hakios_spmi_lock();
	const char *error = hakios_spmi_read(observer[block], reg, data, count);
	hakios_spmi_unlock();
	(void)ml_set_interrupts_enabled(interrupts);
	if (error != NULL) {
		hakios_say("ace6-haptics: read HAP%u:%02x: %s\n", block, reg, error);
	}
	return error == NULL;
}

static bool
pmic_write(unsigned block, uint8_t reg, const uint8_t *data, unsigned count)
{
	if (writer[block] == 0) {
		return false;
	}
	boolean_t interrupts = ml_set_interrupts_enabled(FALSE);
	hakios_spmi_lock();
	const char *error = hakios_spmi_write_bytes(writer[block], reg, data, count);
	hakios_spmi_unlock();
	(void)ml_set_interrupts_enabled(interrupts);
	if (error != NULL) {
		hakios_say("ace6-haptics: write HAP%u:%02x: %s\n", block, reg, error);
	}
	return error == NULL;
}

static void
pmic_delay(unsigned usec)
{
	if (usec != 0) {
		delay_for_interval(usec, NSEC_PER_USEC);
	}
}

static const struct hap_io io = { pmic_read, pmic_write, pmic_delay };

static int
haptic_open(__unused dev_t dev, __unused int flags, __unused int type, __unused struct proc *proc)
{
	return os_atomic_load(&online, acquire) && !os_atomic_load(&stopping, acquire) ? 0 : ENXIO;
}

static int
haptic_close(__unused dev_t dev, __unused int flags, __unused int type, __unused struct proc *proc)
{
	lck_spin_lock(&stream_lock);
	stream = (struct hap_stream){ 0 };
	last_input = 0;
	writer_generation++;
	lck_spin_unlock(&stream_lock);
	thread_wakeup((event_t)&stream);
	return 0;
}

static int
haptic_write(dev_t dev, struct uio *uio, __unused int flags)
{
	int16_t pcm[256];
	if (haptic_open(dev, 0, 0, NULL) != 0) {
		return ENXIO;
	}
	if (uio_resid(uio) % sizeof(pcm[0]) != 0) {
		return EINVAL;
	}
	lck_spin_lock(&stream_lock);
	unsigned generation = writer_generation;
	lck_spin_unlock(&stream_lock);
	while (uio_resid(uio) != 0) {
		int count = uio_resid(uio) > (user_ssize_t)sizeof(pcm) ? (int)sizeof(pcm) : (int)uio_resid(uio);
		int error = uiomove((caddr_t)pcm, count, uio);
		if (error != 0) {
			return error;
		}
		lck_spin_lock(&stream_lock);
		if (generation != writer_generation || haptic_open(dev, 0, 0, NULL) != 0) {
			lck_spin_unlock(&stream_lock);
			return ENXIO;
		}
		uint64_t now = mach_absolute_time();
		if (now >= rest_until) {
			if (last_input != 0 && now - last_input >= idle_ticks) {
				hap_stream_end(&stream);
			}
			hap_stream_push(&stream, pcm, count / sizeof(pcm[0]));
			last_input = now;
		}
		lck_spin_unlock(&stream_lock);
		thread_wakeup((event_t)&stream);
	}
	return 0;
}

static const struct cdevsw haptic_cdevsw = {
	.d_open = haptic_open, .d_close = haptic_close, .d_read = eno_rdwrt, .d_write = haptic_write,
	.d_ioctl = eno_ioctl, .d_stop = eno_stop, .d_reset = eno_reset, .d_ttys = NULL,
	.d_select = eno_select, .d_mmap = eno_mmap, .d_strategy = eno_strat, .d_type = 0,
};

static void
haptic_thread(__unused void *arg, __unused wait_result_t result)
{
	struct hap_motor motor = { 0 };
	uint64_t next = 0, started = 0;
	unsigned generation = 0, plays = 0;
	bool playing = false, good = true;
	uint8_t fault = 0;

	good = HakiosHapticsReadyOnResources();
	hakios_say("ace6-haptics: AHSFirmwareReadyNotifier on IOResources=%d\n", good);
	while (good && !os_atomic_load(&stopping, acquire)) {
		uint64_t now = mach_absolute_time(), wake = 0;
		uint8_t amplitude = 0;
		bool have = false;
		lck_spin_lock(&stream_lock);
		bool closed = generation != writer_generation;
		generation = writer_generation;
		bool capped = playing && now - started >= max_play_ticks;
		if (capped) {
			stream = (struct hap_stream){ 0 };
			last_input = 0;
			rest_until = now + max_play_ticks;
		}
		if (stream.burst && now - last_input >= idle_ticks) {
			hap_stream_end(&stream);
		}
		if (playing && (closed || capped)) {
			have = true;  /* stop the previous writer's burst before taking new data */
		} else if (!playing || now >= next) {
			have = hap_stream_take(&stream, &amplitude) || (playing && !stream.burst);
		}
		if (!have) {
			if (playing && now < next) {
				wake = next;
			} else if (stream.burst) {
				wake = last_input + idle_ticks;
			}
			if (playing && wake > started + max_play_ticks) {
				wake = started + max_play_ticks;
			}
			if (wake != 0) {
				assert_wait_deadline((event_t)&stream, THREAD_UNINT, wake);
			} else {
				assert_wait((event_t)&stream, THREAD_UNINT);
			}
		}
		lck_spin_unlock(&stream_lock);
		if (!have) {
			if (os_atomic_load(&stopping, acquire)) {
				clear_wait(current_thread(), THREAD_AWAKENED);
			}
			thread_block(THREAD_CONTINUE_NULL);
			continue;
		}
		if (!playing && amplitude != 0) {
			if (!os_atomic_cmpxchg(&gate, HAP_GATE_IDLE, HAP_GATE_BUSY, acq_rel)) {
				break;
			}
			if (os_atomic_load(&stopping, acquire)) {
				os_atomic_store(&gate, HAP_GATE_IDLE, release);
				break;
			}
			good = hap_start(&io, &motor, amplitude, &fault);
			playing = good;
			started = mach_absolute_time();
			next = started;
			if (good && ++plays == 1) {
				hakios_say("ace6-haptics: actuator drive active, HPWR ready\n");
			}
		} else if (playing && amplitude != 0) {
			good = hap_fault_free(&io, &fault) && hap_put(&io, HAP_PTN, HAP_AMPLITUDE, amplitude);
		} else if (playing) {
			bool clean_stop = true;
			bool safe = hap_stop(&io, &motor, &clean_stop);
			playing = false;
			good = safe && clean_stop && hap_fault_free(&io, &fault);
			if (safe) {
				os_atomic_store(&gate, HAP_GATE_IDLE, release);
			}
		}
		next += period_ticks;
		uint64_t current = mach_absolute_time();
		if (next <= current) {
			next = current + period_ticks;
		}
	}

	os_atomic_store(&online, false, release);
	if (os_atomic_load(&gate, acquire) == HAP_GATE_BUSY) {
		bool clean_stop = true;
		if (hap_stop(&io, &motor, &clean_stop)) {
			os_atomic_store(&gate, HAP_GATE_IDLE, release);
		}
		good &= clean_stop;
	}
	bool safe = os_atomic_load(&gate, acquire) != HAP_GATE_BUSY;
	hakios_say("ace6-haptics: worker stopped safe=%d playback_ok=%d plays=%u fault=0x%02x\n", safe, good, plays, fault);
	os_atomic_store(&worker_done, true, release);
	thread_wakeup((event_t)&worker_done);
	if (!os_atomic_load(&stopping, acquire)) {
		HakiosHapticsGone();
	}
	thread_terminate(current_thread());
}

void
ace6_haptics_init(void)
{
	uint32_t mode = 0;
	const struct hakios_board *board = hakios_board();
	if (board == NULL || strcmp(board->name, "ace6") != 0 ||
	    !PE_parse_boot_argn("ace6_haptics", &mode, sizeof(mode)) || (mode != 1 && mode != 2)) {
		return;
	}
	uint8_t revision[HAP_BLOCKS][2] = { { 0 } }, play;
	bool detected = map_arbiter(mode == 2) && hap_probe(&io, revision);
	hakios_say("ace6-haptics: HAP530 HV=%d cfg=%u.%u ptn=%u.%u boost=%u.%u\n", detected,
	    revision[0][1], revision[0][0], revision[1][1], revision[1][0], revision[2][1], revision[2][0]);
	if (!detected || mode == 1 || !hap_claimable(&io, &play)) {
		if (detected && mode == 2) {
			hakios_say("ace6-haptics: PMIC busy or charger holds HPWR\n");
		}
		unmap_arbiter();
		return;
	}

	nanoseconds_to_absolutetime(HAP_PERIOD_US * NSEC_PER_USEC, &period_ticks);
	nanoseconds_to_absolutetime(12 * NSEC_PER_MSEC, &idle_ticks);
	nanoseconds_to_absolutetime(1000 * NSEC_PER_MSEC, &max_play_ticks);
	int major = cdevsw_add(-1, &haptic_cdevsw);
	void *node = major >= 0 ? devfs_make_node(makedev(major, 0), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0666,
	    "hakios-haptic") : NULL;
	thread_t worker;
	if (node != NULL) {
		os_atomic_store(&online, true, release);
		if (kernel_thread_start(haptic_thread, NULL, &worker) == KERN_SUCCESS) {
			thread_deallocate(worker);
			hakios_say("ace6-haptics: Actuator PCM16/48000 ready, VMAX=%d mV T_LRA=%d us\n",
			    HAP_VMAX_MV / HAP_VMAX_STEP_MV * HAP_VMAX_STEP_MV, HAP_PERIOD_US);
			return;
		}
		os_atomic_store(&online, false, release);
		devfs_remove(node);
	}
	if (major >= 0) {
		(void)cdevsw_remove(major, &haptic_cdevsw);
	}
	unmap_arbiter();
	hakios_say("ace6-haptics: cannot start the Actuator worker\n");
}

/* Orderly return runs in a thread before loader_return's xcall parks the cores. */
void
ace6_haptics_stop_for_return(void)
{
	os_atomic_store(&stopping, true, release);
	if (ace6_haptics_prepare_return()) {
		return;
	}
	thread_wakeup((event_t)&stream);
	uint64_t deadline;
	clock_interval_to_deadline(200, NSEC_PER_MSEC, &deadline);
	assert_wait_deadline((event_t)&worker_done, THREAD_UNINT, deadline);
	if (os_atomic_load(&worker_done, acquire)) {
		clear_wait(current_thread(), THREAD_AWAKENED);
	}
	thread_block(THREAD_CONTINUE_NULL);
}

/* Panic/xcall can only close admission. An unconfirmed stop requires a reset. */
bool
ace6_haptics_prepare_return(void)
{
	return os_atomic_cmpxchg(&gate, HAP_GATE_IDLE, HAP_GATE_CLOSED, acq_rel) ||
	       os_atomic_load(&gate, acquire) == HAP_GATE_CLOSED;
}
