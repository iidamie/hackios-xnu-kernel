#ifndef _ARM64_GIC_V3_TOPOLOGY_H_
#define _ARM64_GIC_V3_TOPOLOGY_H_
/* This platform passes MPIDR Aff2.Aff1.Aff0 as a 24-bit CPU identity.
 * RS is zero: reject Aff0 >= 16 rather than target a different processor. */
static inline bool
gic_v3_sgi_value(uint32_t phys_id, uint32_t sgi, uint64_t *value)
{
	uint32_t aff0 = phys_id & 0xff;
	if (phys_id > 0xffffff || aff0 >= 16 || sgi >= 16 || value == 0) return false;
	*value = ((uint64_t)((phys_id >> 16) & 0xff) << 32) |
	    ((uint64_t)sgi << 24) | (phys_id & 0xff00) << 8 | (1ULL << aff0);
	return true;
}

static inline bool
gic_v3_stride_valid(uint64_t stride, uint64_t region_size)
{
	return stride >= 0x20000 && (stride & 0xffff) == 0 && stride <= region_size;
}
#endif
