/* SPDX-License-Identifier: MIT */
#include <kern/clock.h>
#include <machine/machine_routines.h>
#include <string.h>
#include <sys/errno.h>
#include <vm/memory_types.h>

#include "kernel.h"
#include "board.h"
#define HAKIOS_MMIO_SYNC
#include "mmio.h"
#include "Ace6PowerSpmi.h"
#include "ace6_buck.h"

extern void hakios_spmi_lock(void);
extern void hakios_spmi_unlock(void);

enum {
	PMIH010X_REVISION_PPID = 0x701, PMIC_TYPE_REG = 0x04, PMIC_TYPE = 0x51,
	PMIH010X_SUBTYPE = 0x56, PMIH010X_BUCK_PPID = 0x725, PMIH010X_USB_SUSPEND_CTL = 0x64,
};

static vm_offset_t buck_observer;
static unsigned buck_apid;

static int
buck_read(vm_offset_t observer, unsigned apid, uint8_t reg, uint8_t *bytes, unsigned count)
{
	boolean_t interrupts = ml_set_interrupts_enabled(FALSE);
	hakios_spmi_lock();
	const char *error = hakios_spmi_read(observer + ARB_V7_OBSERVER_CHANNEL * apid, reg, bytes, count);
	hakios_spmi_unlock();
	(void)ml_set_interrupts_enabled(interrupts);
	return error ? EIO : 0;
}

int
ace6_buck_input_control(uint8_t *value)
{
	if (!buck_observer) {
		const struct hakios_board *board = hakios_board();
		if (!board || strcmp(board->name, "ace6") != 0) return ENODEV;
		vm_offset_t revision;
		unsigned apid;
		if (!ace6_power_spmi_map(PMIH010X_REVISION_PPID, &revision, NULL, &apid)) return ENODEV;
		uint8_t identity[2];
		int error = buck_read(revision, apid, PMIC_TYPE_REG, identity, sizeof(identity));
		ace6_power_spmi_unmap(revision, ARB_V7_OBSERVER_SIZE);
		if (error) return error;
		if (identity[0] != PMIC_TYPE || identity[1] != PMIH010X_SUBTYPE) return ENODEV;
		if (!ace6_power_spmi_map(PMIH010X_BUCK_PPID, &buck_observer, NULL, &buck_apid)) return ENODEV;
	}
	/* PLQ110 ADSP SET ICL writes 0x2564 bit 0 for subtype 0x56.
	 * USB_SUSPEND_PMIC reads a different register (0x2954). */
	return buck_read(buck_observer, buck_apid, PMIH010X_USB_SUSPEND_CTL, value, 1);
}

void
ace6_buck_stop(void)
{
	ace6_power_spmi_unmap(buck_observer, ARB_V7_OBSERVER_SIZE);
	buck_observer = 0;
}
