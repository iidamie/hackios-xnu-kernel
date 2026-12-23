/* PLQ110 PM8550 flashlight, using the K90 thousandths-of-brightness ABI. */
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
#include <sys/proc_internal.h>
#include <sys/uio.h>
#include <vm/memory_types.h>

#include "kernel.h"
#include "board.h"
#include "log.h"
#define HAKIOS_MMIO_SYNC
#include "mmio.h"
#include "spmi.h"
#include "Ace6TorchHardware.h"

void ace6_torch_init(void);
bool ace6_torch_prepare_return(void);
void ace6_torch_stop_for_return(void);
extern void hakios_spmi_lock(void);
extern void hakios_spmi_unlock(void);
extern int hakios_battery_temperature(void);
extern bool hakios_battery_went_quiet(void);

enum { FLASH_PPID = 0x1ee, ALARM_PPID = 0x10a, WATCH_MS = 100, MOBILE_GID = 501 };
enum torch_gate { TORCH_IDLE, TORCH_ACTIVE, TORCH_CLOSED };
static enum torch_gate gate;
static struct hakios_spmi arb;
static vm_offset_t flash_observer, alarm_observer, flash_writer;
static uint8_t alarm_subtype;
static struct torch_hardware hardware;
static uint32_t shown;
static uint64_t lit_since;
static struct proc_ident owner;
static bool blocked, stopping, online;

static LCK_GRP_DECLARE(torch_group, "ace6-torch");
static LCK_MTX_DECLARE(torch_lock, &torch_group);

static bool
transfer(vm_offset_t window, uint8_t reg, uint8_t *data, unsigned count, bool write)
{
	for (unsigned attempt = 0; attempt < 3; attempt++) {
		boolean_t interrupts = ml_set_interrupts_enabled(FALSE);
		hakios_spmi_lock();
		const char *error = write ? hakios_spmi_write(window, reg, *data) :
		    hakios_spmi_read(window, reg, data, count);
		hakios_spmi_unlock();
		(void)ml_set_interrupts_enabled(interrupts);
		if (error == NULL) {
			return true;
		}
		if (strcmp(error, SPMI_SAYS_DROPPED) != 0 && strcmp(error, SPMI_SAYS_NO_ANSWER) != 0) {
			break;
		}
	}
	return false;
}

static bool
flash_read(uint8_t reg, uint8_t *value)
{
	return transfer(flash_observer, reg, value, 1, false);
}

static bool
flash_write(uint8_t reg, uint8_t value)
{
	switch (reg) {
	case TORCH_TIMER: case TORCH_TIMER + 3:
	case TORCH_CURRENT: case TORCH_CURRENT + 3:
	case TORCH_MODULE: case TORCH_RESOLUTION: case TORCH_CHANNELS:
		return transfer(flash_writer, reg, &value, 1, true);
	default:
		return false;
	}
}

static const struct torch_io flash_io = { flash_read, flash_write };

static bool
temperature_safe(void)
{
	uint8_t alarm;
	const uint8_t reg = alarm_subtype == 0xc0 ? 0x10 : 0x08;
	const uint8_t mask = alarm_subtype == 0xc0 ? 0x01 : alarm_subtype == 0x08 ? 0x03 : 0x70;
	return transfer(alarm_observer, reg, &alarm, 1, false) && (alarm & mask) == 0 &&
	       hakios_battery_temperature() < 45 && !hakios_battery_went_quiet();
}

static bool
light_confirmed(void)
{
	uint8_t module, channels;
	return flash_read(TORCH_MODULE, &module) && (module & TORCH_MODULE_ON) != 0 &&
	       flash_read(TORCH_CHANNELS, &channels) && (channels & TORCH_ALL_CHANNELS) == TORCH_CHANNEL_MASK;
}

static bool
switch_off_locked(void)
{
	shown = 0;
	if (!torch_hardware_off(&flash_io, &hardware)) {
		return false;
	}
	if (lit_since != 0) {
		uint64_t elapsed;
		absolutetime_to_nanoseconds(mach_absolute_time() - lit_since, &elapsed);
		hakios_say("ace6-torch: off confirmed after %llu ms\n", (unsigned long long)(elapsed / NSEC_PER_MSEC));
		lit_since = 0;
	}
	os_atomic_store(&gate, TORCH_IDLE, release);
	return true;
}

static int
set_level_locked(uint32_t level)
{
	if (!online || stopping || os_atomic_load(&gate, acquire) == TORCH_CLOSED) {
		return ENXIO;
	}
	if (level == 0) {
		if (hardware.claimed && !switch_off_locked()) {
			return EIO;
		}
		blocked = false;
		return 0;
	}
	if (blocked) {
		return EBUSY;
	}
	if (shown == 0 && !os_atomic_cmpxchg(&gate, TORCH_IDLE, TORCH_ACTIVE, acq_rel)) {
		return EBUSY;
	}
	const uint8_t code = torch_current_code(level);
	bool good = temperature_safe();
	if (good && shown == 0) {
		good = torch_hardware_on(&flash_io, &hardware, code);
	} else if (good) {
		good = light_confirmed() && torch_module_healthy(&flash_io) &&
		    (torch_current_code(shown) == code || torch_set_current(&flash_io, code));
	}
	if (!good || !light_confirmed() || !torch_module_healthy(&flash_io)) {
		blocked = true;
		(void)switch_off_locked();
		hakios_say("ace6-torch: request failed, PMIC claim retained=%d\n", hardware.claimed);
		return EIO;
	}
	if (shown == 0) {
		lit_since = mach_absolute_time();
		hakios_say("ace6-torch: on at %u uA total\n", 2 * (code + 1) * TORCH_STEP_UA);
	}
	owner = proc_ident_with_policy(current_proc_EXTERNAL(), 0);
	shown = level;
	return 0;
}

static int
set_level(uint32_t level)
{
	lck_mtx_lock(&torch_lock);
	int error = set_level_locked(level);
	thread_wakeup((event_t)&hardware);
	lck_mtx_unlock(&torch_lock);
	return error;
}

static int
torch_open(__unused dev_t dev, __unused int flags, __unused int type, __unused struct proc *proc)
{
	return 0;
}

static int
torch_close(__unused dev_t dev, __unused int flags, __unused int type, __unused struct proc *proc)
{
	return set_level(0);
}

static int
torch_read(__unused dev_t dev, struct uio *uio, __unused int flags)
{
	if (uio_resid(uio) != sizeof(uint32_t)) {
		return EINVAL;
	}
	lck_mtx_lock(&torch_lock);
	uint32_t level = shown;
	bool unconfirmed = level == 0 && hardware.claimed;
	lck_mtx_unlock(&torch_lock);
	return unconfirmed ? EIO : uiomove((caddr_t)&level, sizeof(level), uio);
}

static int
torch_write(__unused dev_t dev, struct uio *uio, __unused int flags)
{
	uint32_t level;
	if (uio_resid(uio) != sizeof(level)) {
		return EINVAL;
	}
	int error = uiomove((caddr_t)&level, sizeof(level), uio);
	if (error != 0) {
		return error;
	}
	return level > TORCH_MAX_LEVEL ? EINVAL : set_level(level);
}

static const struct cdevsw torch_cdevsw = {
	.d_open = torch_open, .d_close = torch_close, .d_read = torch_read, .d_write = torch_write,
	.d_ioctl = eno_ioctl, .d_stop = eno_stop, .d_reset = eno_reset, .d_select = eno_select,
	.d_mmap = eno_mmap, .d_strategy = eno_strat, .d_type = 0,
};

/* specfs calls d_close only on the last open. Another daemon can still hold the node. */
static bool
owner_alive(void)
{
	proc_t proc = proc_find_ident(&owner);
	if (proc == PROC_NULL) {
		return false;
	}
	proc_rele(proc);
	return true;
}

static void
torch_watch(__unused void *parameter, __unused wait_result_t result)
{
	for (;;) {
		lck_mtx_lock(&torch_lock);
		if (hardware.claimed && shown == 0) {
			(void)switch_off_locked();
		} else if (shown != 0 && !owner_alive()) {
			hakios_say("ace6-torch: controlling process exited\n");
			(void)switch_off_locked();
		} else if (shown != 0 && (!temperature_safe() || !torch_module_healthy(&flash_io) || !light_confirmed())) {
			hakios_say("ace6-torch: temperature or PMIC guard ended lighting\n");
			blocked = true;
			(void)switch_off_locked();
		}
		if (stopping && !hardware.claimed) {
			lck_mtx_unlock(&torch_lock);
			break;
		}
		if (hardware.claimed) {
			uint64_t deadline;
			clock_interval_to_deadline(WATCH_MS, NSEC_PER_MSEC, &deadline);
			assert_wait_deadline((event_t)&hardware, THREAD_UNINT, deadline);
		} else {
			assert_wait((event_t)&hardware, THREAD_UNINT);
		}
		lck_mtx_unlock(&torch_lock);
		thread_block(THREAD_CONTINUE_NULL);
	}
	thread_terminate(current_thread());
}

static void
unmap(vm_offset_t address, vm_size_t size)
{
	if (address != 0) {
		vm_offset_t page = trunc_page(address);
		ml_io_unmap(page, round_page(address - page + size));
	}
}

static bool
probe(bool writable)
{
	const unsigned core_size = 0x3000, owner_size = 0x4000;
	arb.core = ml_io_map_unmappable(0x0c400000, core_size, VM_WIMG_IO);
	arb.cnfg = ml_io_map_unmappable(0x0c42d000, owner_size, VM_WIMG_IO);
	arb.observer = ml_io_map_unmappable(0x0c440000, ARB_V7_OBSERVER_SIZE, VM_WIMG_IO);
	bool ready = false;
	if (arb.core != 0 && arb.cnfg != 0 && arb.observer != 0) {
		arb.version = rd(arb.core + ARB_VERSION);
		arb.channels = rd(arb.core + ARB_FEATURES) & 0x7ff;
		if (hakios_spmi_is_v7(&arb) && arb.channels <= (core_size - 0x2000) / 4) {
			bool ours;
			int flash = hakios_spmi_find(&arb, FLASH_PPID, &ours);
			int alarm = hakios_spmi_find(&arb, ALARM_PPID, NULL);
			if (flash >= 0 && alarm >= 0 && (!writable || ours)) {
				flash_observer = hakios_spmi_observer(&arb, flash);
				alarm_observer = hakios_spmi_observer(&arb, alarm);
				uint8_t led_id[2], alarm_id[2];
				ready = transfer(flash_observer, TORCH_TYPE, led_id, 2, false) &&
				    led_id[0] == 0x18 && led_id[1] == 0x07 &&
				    transfer(alarm_observer, 0x04, alarm_id, 2, false) && alarm_id[0] == 0x09 &&
				    (alarm_id[1] == 0x08 || alarm_id[1] == 0x09 || alarm_id[1] == 0xc0);
				if (ready) {
					alarm_subtype = alarm_id[1];
					hakios_say("ace6-torch: PM8550 verified, APIDs flash=%d alarm=%d, alarm subtype=0x%x\n",
					    flash, alarm, alarm_subtype);
					if (writable) {
						flash_writer = ml_io_map_unmappable(0x0c500000 + ARB_V7_WRITE_CHANNEL * flash,
						    ARB_V7_WRITE_CHANNEL, VM_WIMG_IO);
						ready = flash_writer != 0;
					}
				}
			}
		}
	}
	unmap(arb.cnfg, owner_size);
	unmap(arb.core, core_size);
	if (!writable || !ready) {
		unmap(arb.observer, ARB_V7_OBSERVER_SIZE);
	}
	return ready;
}

void
ace6_torch_init(void)
{
	uint32_t mode;
	const struct hakios_board *board = hakios_board();
	if (board == NULL || strcmp(board->name, "ace6") != 0 ||
	    !PE_parse_boot_argn("torch", &mode, sizeof(mode)) || (mode != 1 && mode != 3)) {
		return;
	}
	if (!probe(mode == 3)) {
		hakios_say("ace6-torch: PM8550 probe failed\n");
		return;
	}
	if (mode == 1) {
		return;
	}
	int major = cdevsw_add(-1, &torch_cdevsw);
	void *node = major >= 0 ? devfs_make_node(makedev(major, 0), DEVFS_CHAR, UID_ROOT, MOBILE_GID, 0660,
	    "hakios-torch") : NULL;
	thread_t worker;
	if (node != NULL && kernel_thread_start(torch_watch, NULL, &worker) == KERN_SUCCESS) {
		thread_deallocate(worker);
		lck_mtx_lock(&torch_lock);
		online = true;
		lck_mtx_unlock(&torch_lock);
		hakios_say("ace6-torch: /dev/hakios-torch ready, channels 0/3, %u uA total\n", TORCH_MAX_TOTAL_UA);
		return;
	}
	if (node != NULL) {
		devfs_remove(node);
	}
	if (major >= 0) {
		(void)cdevsw_remove(major, &torch_cdevsw);
	}
	unmap(flash_writer, ARB_V7_WRITE_CHANNEL);
	unmap(arb.observer, ARB_V7_OBSERVER_SIZE);
	hakios_say("ace6-torch: failed to register service\n");
}

void
ace6_torch_stop_for_return(void)
{
	lck_mtx_lock(&torch_lock);
	stopping = true;
	if (hardware.claimed) {
		(void)switch_off_locked();
	}
	(void)ace6_torch_prepare_return();
	thread_wakeup((event_t)&hardware);
	lck_mtx_unlock(&torch_lock);
}

bool
ace6_torch_prepare_return(void)
{
	return os_atomic_cmpxchg(&gate, TORCH_IDLE, TORCH_CLOSED, acq_rel) ||
	       os_atomic_load(&gate, acquire) == TORCH_CLOSED;
}
