/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_NOP_MEMORY_H
#define ACE6_CP_NOP_MEMORY_H
#include "CpNopReadback.h"
/* Owner-only bridge. Capture uses the backing service's own pinned-firmware
 * and committed-power-up verifier; caller initial_image is never trusted. */
extern "C" int hakios_ace6_gpu_cp_memory_nop_begin(Ace6CpInitLease *,Ace6CpCommandDoorbell *,const Ace6CpNopProofs *,int fixed_idle);
extern "C" int hakios_ace6_gpu_cp_memory_nop_stopped(unsigned hardware_rptr,unsigned scratch_reg,unsigned mask,int idle);
#endif
