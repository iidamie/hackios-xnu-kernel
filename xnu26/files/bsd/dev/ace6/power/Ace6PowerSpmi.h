/* SPDX-License-Identifier: MIT */
#ifndef ACE6_POWER_SPMI_H
#define ACE6_POWER_SPMI_H

#include "spmi.h"

/* PLQ110 live FDT: the PMK8550 and PM8550VS J share arbiter bus 0, EE 0. */
enum {
	ACE6_POWER_SPMI_CORE = 0x0c400000, ACE6_POWER_SPMI_CORE_BYTES = 0x3000,
	ACE6_POWER_SPMI_OWNER = 0x0c42d000, ACE6_POWER_SPMI_OWNER_BYTES = 0x4000,
	ACE6_POWER_SPMI_OBSERVER = 0x0c440000, ACE6_POWER_SPMI_WRITER = 0x0c500000,
	/* V7 bus 0 APID table occupies core offsets 0x2000 through 0x2fff. */
	ACE6_POWER_SPMI_APIDS = (ACE6_POWER_SPMI_CORE_BYTES - ARB_V7_CHANNEL(0)) / sizeof(uint32_t),
};

static inline void
ace6_power_spmi_unmap(vm_offset_t address, vm_size_t bytes)
{
	if (address) ml_io_unmap(trunc_page(address), round_page(address - trunc_page(address) + bytes));
}

static inline bool
ace6_power_spmi_map(uint16_t ppid, vm_offset_t *observer, vm_offset_t *writer, unsigned *apid)
{
	struct hakios_spmi arb = {
		.core = ml_io_map_unmappable(ACE6_POWER_SPMI_CORE, ACE6_POWER_SPMI_CORE_BYTES, VM_WIMG_IO),
		.cnfg = ml_io_map_unmappable(ACE6_POWER_SPMI_OWNER, ACE6_POWER_SPMI_OWNER_BYTES, VM_WIMG_IO),
	};
	int channel = -1;
	bool ours = false;
	if (arb.core && arb.cnfg) {
		arb.version = rd(arb.core + ARB_VERSION);
		arb.channels = rd(arb.core + ARB_FEATURES) & 0x7ff;
		if (hakios_spmi_is_v7(&arb) && arb.channels && arb.channels <= ACE6_POWER_SPMI_APIDS)
			channel = hakios_spmi_find(&arb, ppid, &ours);
	}
	ace6_power_spmi_unmap(arb.cnfg, ACE6_POWER_SPMI_OWNER_BYTES);
	ace6_power_spmi_unmap(arb.core, ACE6_POWER_SPMI_CORE_BYTES);
	if (channel < 0) return false;
	*observer = ml_io_map_unmappable(ACE6_POWER_SPMI_OBSERVER, ARB_V7_OBSERVER_SIZE, VM_WIMG_IO);
	if (!*observer) return false;
	if (writer) {
		*writer = ours ? ml_io_map_unmappable(ACE6_POWER_SPMI_WRITER + ARB_V7_WRITE_CHANNEL * channel,
		    ARB_V7_WRITE_CHANNEL, VM_WIMG_IO) : 0;
	}
	*apid = (unsigned)channel;
	return true;
}

#endif
