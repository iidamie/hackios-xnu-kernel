#ifndef ACE6_SMP_TOPOLOGY_H
#define ACE6_SMP_TOPOLOGY_H
/* Live Android FDT: cpus/cpu@0 .. cpu@10100, enable-method = psci. */
static const uint32_t ace6_cpu_affinity[8] = {
	0x00000, 0x00100, 0x00200, 0x00300, 0x00400, 0x00500, 0x10000, 0x10100,
};
#define ACE6_GICR_SIZE 0x200000ULL
#define ACE6_GICR_STRIDE 0x40000ULL
#endif
