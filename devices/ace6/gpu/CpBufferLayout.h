/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_BUFFER_LAYOUT_H
#define ACE6_CP_BUFFER_LAYOUT_H
#include <stdint.h>
#include "A830Regs.h"
/* IOVAs and permissions follow pinned NativeAdrenoGpuContext. Each CPU
 * backing offset starts at a native16 boundary; holes are not GPU-mapped. */
typedef struct {uint64_t iova;uint32_t bytes,offset,permissions;} Ace6CpRange;
static const Ace6CpRange Ace6CpRanges[6]={
 {A830_GPU_VA_SQE,A830_GPU_VA_SQE_BYTES,0,5},
 {A830_GPU_VA_AQE,A830_GPU_VA_AQE_BYTES,0x1c000,5},
 {A830_GPU_VA_RING,A830_GPU_VA_RING_BYTES,0x24000,9},
 {A830_GPU_VA_MEMPTRS,A830_GPU_VA_KERNEL_PAGE_BYTES,0x2c000,11},
 {A830_GPU_VA_PWRUP,A830_GPU_VA_KERNEL_PAGE_BYTES,0x30000,11},
 {A830_GPU_VA_SCRATCH,A830_GPU_VA_KERNEL_PAGE_BYTES,0x34000,11}
};
enum {Ace6CpBackingBytes=0x38000,Ace6CpTableBytes=0x4000};
#endif
