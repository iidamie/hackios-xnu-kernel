/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_INIT_SERVICE_H
#define ACE6_CP_INIT_SERVICE_H
#include "CpInitLease.h"
#include "CpMemoryService.h"
typedef struct {
 uint32_t rc,step,reason,reg_lo,reg_hi,value_lo,value_hi,expect_lo,expect_hi,hw_inits;
 uint32_t setup_rc,microcode_done,ring_done,ring_detached,rptr,wptr;
 uint32_t exec_rc,cp_starts,target,shadow,bv_shadow,idle_us,route,sgfsr_before,sgfsr_after,sticky_gfsr,sticky_cb0,sticky_cb2;
 uint32_t health_reads,gmu_info,gmu_init;
 uint32_t secure_rc,secure_exits,secure_target,secure_shadow,secure_bv_shadow,secure_idle_us;
 uint32_t zap_authenticated,zap_resident_seen,zap_shutdown;
 uint32_t mw_rc,mw_seq,mw_observed,mw_shadow,mw_bv,mw_scratch,mw_retired_fence,mw_idle;
 uint32_t nop_fence,nop_wptr,nop_rptr,nop_scratch,nop_mask,nop_idle;
} Ace6CpHwInitReport;
typedef struct {
 void *cookie;
 uint32_t cb_base;
 int (*smmu_read)(void *,uint32_t,uint32_t *);
 int (*authenticate)(void *);
 int (*resident)(void *);
 int (*shutdown)(void *,int);
 uint32_t post_config;
 uint32_t memwrite;
 uint32_t coherence;
} Ace6CpExecutionHooks;
typedef struct {
 void *cookie;
 int (*run)(void *,void *ring,Ace6CpInitLease *,const Ace6CpSetupView *);
 int (*stopped)(void *,Ace6CpInitLease *,const Ace6CpHwInitReport *);
} Ace6CpFixedNopHooks;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_cp_hwinit(const Ace6CpControlOps *,Ace6CpInitLease *,Ace6CpHwInitReport *);
int hakios_ace6_gpu_cp_setup(const Ace6CpControlOps *,Ace6CpInitLease *,const Ace6CpSetupView *,Ace6CpHwInitReport *);
int hakios_ace6_gpu_cp_execute(const Ace6CpControlOps *,Ace6CpInitLease *,const Ace6CpSetupView *,const Ace6CpExecutionHooks *,Ace6CpHwInitReport *);
int hakios_ace6_gpu_cp_execute_fixed_nop(const Ace6CpControlOps *,Ace6CpInitLease *,const Ace6CpSetupView *,const Ace6CpExecutionHooks *,const Ace6CpFixedNopHooks *,Ace6CpHwInitReport *);
int hakios_ace6_gpu_cp_work_fixed_nop(const Ace6CpFixedNopHooks *);
#ifdef __cplusplus
}
#endif
#endif
