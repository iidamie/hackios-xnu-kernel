/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_POST_VERIFY_H
#define ACE6_CP_POST_VERIFY_H
#include "A830Cp.h"
#include "A830Regs.h"
#include "A830HwInit.h"
/* Caller owns the diagnostic aperture hook. Failures stop immediately; no
 * compensating access can authorize returning uncertain live ownership. */
static inline int Ace6CpPostVerifyGmem(const A830CpIo *io,uint32_t *seen)
{
 uint32_t aperture=0;
 if(!io||!seen||!io->write32||!io->read32||!io->barrier)return -1;
 if(io->write32(io->cookie,A8XX_CP_APERTURE_CNTL_HOST,0x1000)||io->barrier(io->cookie)||
  io->read32(io->cookie,A8XX_CP_APERTURE_CNTL_HOST,&aperture)||aperture!=0x1000||
  io->read32(io->cookie,A8XX_RB_GC_GMEM_PROTECT,seen)||*seen!=A830_HWINIT_GMEM_PROTECT_VALUE)return -1;
 if(io->write32(io->cookie,A8XX_CP_APERTURE_CNTL_HOST,0)||io->barrier(io->cookie)||
  io->read32(io->cookie,A8XX_CP_APERTURE_CNTL_HOST,&aperture)||aperture)return -1;
 return 0;
}
#endif
