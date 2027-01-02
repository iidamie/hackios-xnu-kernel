/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef uintptr_t vm_offset_t;
typedef size_t vm_size_t;

#define VM_WIMG_IO 1
#define NSEC_PER_USEC 1000

static vm_offset_t ml_io_map(vm_offset_t address, vm_size_t size);
static vm_offset_t ml_io_map_unmappable(vm_offset_t address, vm_size_t size, unsigned type);
static void ml_io_unmap(vm_offset_t address, vm_size_t size);
static uint32_t rd(vm_offset_t address);
static void wr(vm_offset_t address, uint32_t value);
static uint64_t mach_absolute_time(void);
static void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *ticks);

static vm_offset_t trunc_page(vm_offset_t value) { return value & ~(vm_offset_t)0x3fff; }
static vm_offset_t round_page(vm_offset_t value) { return trunc_page(value + 0x3fff); }

#include "../../xnu26/files/bsd/dev/ace6/power/Ace6PowerSpmi.h"
#include "../../xnu26/files/bsd/dev/ace6/power/Ace6PmicGpio.h"

enum {
	ADC_APID = 593, GPIO_APID = 665, GPIO_OTHER_OWNER_APID = 664,
	LEFT_NTC_APID = 645, RIGHT_NTC_APID = 647,
};
static unsigned reported_apids = 1024;
static unsigned map_reads, mappings, unmappings;

static vm_offset_t
ml_io_map(vm_offset_t address, vm_size_t size)
{
	assert(size != 0);
	mappings++;
	return address;
}

static vm_offset_t
ml_io_map_unmappable(vm_offset_t address, vm_size_t size, unsigned type)
{
	assert(type == VM_WIMG_IO);
	return ml_io_map(address, size);
}

static void
ml_io_unmap(vm_offset_t address, vm_size_t size)
{
	assert(address == trunc_page(address) && size != 0 && size == round_page(size));
	unmappings++;
}

static uint32_t
rd(vm_offset_t address)
{
	if (address == ACE6_POWER_SPMI_CORE + ARB_VERSION) return ARB_VERSION_7;
	if (address == ACE6_POWER_SPMI_CORE + ARB_FEATURES) return reported_apids;
	if (address == ACE6_POWER_SPMI_OWNER + 4 * GPIO_OTHER_OWNER_APID) return 1;
	if (address == ACE6_POWER_SPMI_OWNER + 4 * GPIO_APID ||
	    address == ACE6_POWER_SPMI_OWNER + 4 * ADC_APID ||
	    address == ACE6_POWER_SPMI_OWNER + 4 * LEFT_NTC_APID ||
	    address == ACE6_POWER_SPMI_OWNER + 4 * RIGHT_NTC_APID) return 0;
	assert(address >= ACE6_POWER_SPMI_CORE + 0x2000 && address < ACE6_POWER_SPMI_CORE + 0x3000);
	map_reads++;
	unsigned apid = (unsigned)(address - ACE6_POWER_SPMI_CORE - 0x2000) / 4;
	assert(apid < reported_apids);
	if (apid == ADC_APID) return 0x090u << 8;
	if (apid == LEFT_NTC_APID) return 0x78du << 8;
	if (apid == RIGHT_NTC_APID) return 0x799u << 8;
	if (apid == GPIO_APID || apid == GPIO_OTHER_OWNER_APID) return 0x98du << 8;
	return 0;
}

static void wr(vm_offset_t address, uint32_t value) { (void)address; (void)value; assert(false); }
static uint64_t mach_absolute_time(void) { assert(false); return 0; }
static void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *ticks) { *ticks = ns; }

int
main(void)
{
	vm_offset_t observer = 0, writer = 0;
	unsigned apid = 0;
	assert(ace6_power_spmi_map(0x090, &observer, &writer, &apid));
	assert(observer == 0x0c440000 && writer == 0x0c751000 && apid == ADC_APID);
	ace6_power_spmi_unmap(observer, ARB_V7_OBSERVER_SIZE);
	ace6_power_spmi_unmap(writer, ARB_V7_WRITE_CHANNEL);
	assert(ace6_power_spmi_map(ACE6_PM8550VS_J_GPIO6_PPID, &observer, &writer, &apid));
	assert(observer == 0x0c440000 && writer == 0x0c799000 && apid == GPIO_APID);
	ace6_power_spmi_unmap(observer, ARB_V7_OBSERVER_SIZE);
	ace6_power_spmi_unmap(writer, ARB_V7_WRITE_CHANNEL);
	assert(map_reads == 2048);
	assert(ace6_power_spmi_map(0x78d, &observer, &writer, &apid));
	assert(observer == 0x0c440000 && writer == 0x0c785000 && apid == LEFT_NTC_APID);
	ace6_power_spmi_unmap(observer, ARB_V7_OBSERVER_SIZE);
	ace6_power_spmi_unmap(writer, ARB_V7_WRITE_CHANNEL);
	assert(ace6_power_spmi_map(0x799, &observer, &writer, &apid));
	assert(observer == 0x0c440000 && writer == 0x0c787000 && apid == RIGHT_NTC_APID);
	ace6_power_spmi_unmap(observer, ARB_V7_OBSERVER_SIZE);
	ace6_power_spmi_unmap(writer, ARB_V7_WRITE_CHANNEL);

	unsigned before = mappings;
	assert(ace6_power_spmi_map(0x78d, &observer, NULL, &apid));
	assert(observer == 0x0c440000 && apid == LEFT_NTC_APID && mappings == before + 3);
	ace6_power_spmi_unmap(observer, ARB_V7_OBSERVER_SIZE);

	reported_apids = GPIO_APID;
	assert(ace6_power_spmi_map(ACE6_PM8550VS_J_GPIO6_PPID, &observer, &writer, &apid));
	assert(observer == 0x0c440000 && writer == 0 && apid == GPIO_OTHER_OWNER_APID);
	ace6_power_spmi_unmap(observer, ARB_V7_OBSERVER_SIZE);

	map_reads = 0;
	reported_apids = 1025;
	assert(!ace6_power_spmi_map(0x090, &observer, &writer, &apid));
	assert(map_reads == 0 && mappings == unmappings);
	puts("PLQ110 SPMI high APIDs, ownership and mapping bounds passed");
}
