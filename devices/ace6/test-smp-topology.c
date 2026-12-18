#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "smp/Topology.h"
#include "../../xnuloader/cpu-topology.h"
#include "../../xnu/files/osfmk/arm64/gic_v3_topology.h"

int main(void)
{
	uint64_t value;
	assert(loader_cpu_topology_valid(ace6_cpu_affinity, 8, 8));
	assert(loader_cpu_topology_valid(ace6_cpu_affinity, 2, 8));
	for (int i = 0; i < 8; i++) {
		assert(loader_cpu_mpidr(ace6_cpu_affinity, 8, 8, i, &value));
		assert(value == ace6_cpu_affinity[i]);
		assert(loader_cpu_index(ace6_cpu_affinity, 8, 8, value) == i);
		for (uint32_t sgi = 0; sgi < 16; sgi++) {
			assert(gic_v3_sgi_value((uint32_t)value, sgi, &value));
			uint32_t mpidr = ace6_cpu_affinity[i];
			assert(((value >> 32) & 0xff) == (mpidr >> 16));
			assert(((value >> 16) & 0xff) == ((mpidr >> 8) & 0xff));
			assert(((value >> 24) & 15) == sgi);
			assert((value & 0xffff) == (1u << (mpidr & 0xff)));
			value = mpidr;
		}
	}
	assert(gic_v3_sgi_value(0x10000, 0, &value) && value == 0x100000001ULL);
	assert(gic_v3_sgi_value(0x10100, 1, &value) && value == 0x101010001ULL);
	assert(loader_cpu_topology_valid(NULL, 8, 8));
	assert(loader_cpu_topology_valid(NULL, 8, 0));
	assert(loader_cpu_index(NULL, 8, 8, 0x700) == 7);
	assert(loader_cpu_index(NULL, 8, 0, 7) == 7);
	assert(!loader_cpu_mpidr(ace6_cpu_affinity, 2, 8, 2, &value));
	assert(!loader_cpu_mpidr(ace6_cpu_affinity, 8, 8, -1, &value));
	assert(!loader_cpu_mpidr(NULL, 9, 8, 0, &value));
	assert(!loader_cpu_mpidr(NULL, 8, 32, 0, &value));
	assert(!loader_cpu_topology_valid(NULL, 0, 0));
	uint32_t duplicate[] = {0, 0};
	assert(!loader_cpu_topology_valid(duplicate, 2, 0));
	uint32_t invalid[] = {0x1000000};
	assert(!loader_cpu_topology_valid(invalid, 1, 0));
	assert(loader_cpu_index(ace6_cpu_affinity, 8, 8, 0x600) == -1);
	assert(!gic_v3_sgi_value(16, 0, &value));
	assert(!gic_v3_sgi_value(0x1000000, 0, &value));
	assert(!gic_v3_sgi_value(0, 16, &value));
	assert(!gic_v3_sgi_value(0, 0, NULL));
	assert(gic_v3_stride_valid(ACE6_GICR_STRIDE, ACE6_GICR_SIZE));
	assert(!gic_v3_stride_valid(0x10000, ACE6_GICR_SIZE));
	assert(!gic_v3_stride_valid(0x40001, ACE6_GICR_SIZE));
	assert(!gic_v3_stride_valid(0x400000, ACE6_GICR_SIZE));
	puts("SMP topology PASS: all 8 FDT affinities, 128 SGI targets, bounds and legacy mappings; ASan/UBSan");
	return 0;
}
