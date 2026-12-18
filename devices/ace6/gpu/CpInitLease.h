/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_INIT_LEASE_H
#define ACE6_CP_INIT_LEASE_H
#include <stdint.h>
#include "A830Regs.h"
#include "CpInitWords.h"
#include "CpPostLease.h"
#include "MemWriteContract.h"
#include "CoherenceCommands.h"
/* Exact staged admission. Steps 10-12 configure the fixed hardware/ring;
 * step 20 admits one SQE start and WPTR=10. Optional step 21 admits only
 * WPTR=12, after the owner proves resident ZAP authentication. Optional
 * step 22 admits only the generated GMEM/readback/power-up transcript.
 * No generic submission, interrupt enable, HWCG or aperture SMC is admitted.
 * The owning diagnostic must prove a fresh held OOB, GX on, six-ACK HFI and
 * pinned/mapped CB0 backing before Begin. This guard is not that proof.
 * Failed access, comparison or barrier never grants teardown authorization.
 */
typedef struct {
 uint32_t phase,step,code,init_index,init_done,stop_done,quarantines,denied;
 uint32_t reads,writes,barriers,polls,armed,offset,value,select_valid,select_before;
 uint32_t sqe_after,gx_ack,client_ack,arb_ack,aperture_after;
 uint32_t setup_required,setup_index,microcode_done,ring_done;
 uint32_t exec_required,exec_sqe_writes,exec_wptr_writes,exec_done;
 uint32_t exec_sqe,exec_rptr,exec_bv,exec_rbbm,exec_irq,exec_global,exec_cx,exec_fence;
 uint32_t secure_required,secure_wptr_writes,secure_done;
 uint32_t secure_rptr,secure_bv,secure_rbbm,secure_irq,secure_global,secure_cx,secure_fence;
 Ace6CpPostState post;
 Ace6MemWriteLease memwrite;
 uint32_t mw_rptr,mw_irq_mask,mw_scratch_reg,mw_rbbm,mw_irq,mw_global,mw_cx;
 Ace6CoherenceCommands coherence;
 /* Explicit diagnostic command gate: 0 unused, 1 live, 2 stopped, 3 retired. */
 uint32_t command_phase,command_target,command_armed,command_drained;
 uint32_t command_goal_fence,command_goal_wptr,command_dynamic_goal;
} Ace6CpInitLease;
enum { Ace6CpProbeTarget=0, Ace6CpDynamicTarget=1, Ace6CpDesktopTarget=2 };
static inline int Ace6CpValidStopTarget(uint32_t mode,uint32_t fence,uint32_t wptr)
{
 if(mode==Ace6CpDesktopTarget){
  /* The seed MEM_WRITE is the whole ring if compositor initialization submits
   * nothing. A busy ring can wrap below the seed's WPTR. The callers still
   * check exact hardware cursors, fence and the full software ring mirror. */
  return fence==1?wptr==23:fence>=2&&wptr<8192;
 }
 if(mode==Ace6CpDynamicTarget)return fence>=2&&wptr>23&&wptr<8192;
 return mode==Ace6CpProbeTarget&&((fence==2&&wptr==97)||(fence==9&&wptr==419));
}
static inline uint32_t Ace6CpStopWptr(const Ace6CpInitLease *s)
{return (s->command_goal_wptr||s->command_dynamic_goal==Ace6CpDesktopTarget)?s->command_goal_wptr:97;}
static inline uint32_t Ace6CpCompletionShadow(uint32_t fence)
{return fence==1?0:fence;} /* Seed MEM_WRITE never writes the framed completion shadow. */
typedef struct {uint32_t reg,value;} Ace6CpSetupWord;
static const Ace6CpSetupWord Ace6CpSetupWords[11]={
 {A8XX_CP_SQE_INSTR_BASE,A830_GPU_VA_SQE},{A8XX_CP_SQE_INSTR_BASE+1,0},
 {A8XX_CP_AQE_INSTR_BASE_0,A830_GPU_VA_AQE},{A8XX_CP_AQE_INSTR_BASE_0+1,0},
 {A8XX_CP_RB_BASE,A830_GPU_VA_RING},{A8XX_CP_RB_BASE+1,0},{A8XX_CP_RB_CNTL,0x20c},
 {A8XX_CP_RB_RPTR_ADDR,A830_GPU_VA_MEMPTRS},{A8XX_CP_RB_RPTR_ADDR+1,0},
 {A8XX_CP_RB_RPTR_ADDR_BV,A830_GPU_VA_MEMPTRS+8},{A8XX_CP_RB_RPTR_ADDR_BV+1,0}
};
typedef struct {
 void *cookie;
 int (*read)(void *,uint32_t,uint32_t *);
 int (*write)(void *,uint32_t,uint32_t);
 int (*barrier)(void *);
 uint64_t (*now)(void *);
 int (*delay)(void *,uint32_t);
} Ace6CpControlOps;
static inline int Ace6CpInitCanReturn(const Ace6CpInitLease *s)
{uint32_t p=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);return (p==0||p==2)&&!s->armed&&
 (!s->command_phase||s->command_phase==3)&&Ace6CoherenceCommandsCanReturn(&s->coherence);}
/* Intermediate power-down proof, NOT permission to return/free memory.
 * GX/GMU must stop before context roots and the retained sources retire.
 * Whole-kernel returns continue to require the stricter predicate above. */
static inline int Ace6CpInitCanPowerDown(const Ace6CpInitLease *s)
{
 const uint32_t p=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);
 if(s->command_phase&&s->command_phase!=2&&s->command_phase!=3)return 0;
 if(p==0)return !s->armed&&!s->coherence.phase&&!s->code;
 if(p!=2||s->step!=60||!s->init_done||!s->stop_done||s->armed||s->code||s->quarantines||s->denied)return 0;
 const Ace6CoherenceCommands *c=&s->coherence;
 return Ace6CoherenceCommandsCanReturn(c)||(c->phase==3&&!c->code&&!c->pending&&c->done==9&&c->stopped);
}
static inline int Ace6CpInitPrepareReturn(Ace6CpInitLease *s)
{uint32_t p=0;(void)__atomic_compare_exchange_n(&s->phase,&p,2,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);return Ace6CpInitCanReturn(s);}
static inline int Ace6CpInitBad(Ace6CpInitLease *s,unsigned code)
{if(!s->code)s->code=code;s->quarantines++;__atomic_store_n(&s->phase,4,__ATOMIC_RELEASE);return -1;}
static inline int Ace6CpInitBegin(Ace6CpInitLease *s,int ready)
{if(!s||!ready)return -1;uint32_t p=0;if(!__atomic_compare_exchange_n(&s->phase,&p,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;s->step=10;return 0;}
static inline int Ace6CpInitReadAllowed(const Ace6CpInitLease *s,uint32_t reg)
{
 if(s->phase!=1&&s->phase!=3)return 0;
 if(s->phase==1&&s->command_phase==1&&(s->step==25||s->step==30))return
  reg==A8XX_CP_SQE_CNTL||reg==A8XX_CP_RB_RPTR||reg==A8XX_CP_RB_RPTR_BV||reg==A8XX_RBBM_STATUS||
  reg==A8XX_RBBM_INT_0_STATUS||reg==A8XX_CP_INTERRUPT_STATUS_GLOBAL||reg==A8XX_GMUAO_GPU_CX_BUSY_STATUS||
  reg==A8XX_GMUAO_AHB_FENCE_STATUS||reg==A8XX_GMUCX_GMU2HOST_INTR_INFO||reg==A8XX_GMUCX_CM3_FW_INIT_RESULT||
  reg==A8XX_RBBM_INT_0_MASK||reg==A8XX_CP_SCRATCH_GLOBAL(2);
 if(s->phase==1&&s->step==10)for(unsigned n=0;n<Ace6CpInitReadCount;++n)if(reg==Ace6CpInitReads[n])return 1;
 if(s->phase==1&&s->step==11)for(unsigned n=0;n<4;++n)if(reg==Ace6CpSetupWords[n].reg)return 1;
 if(s->phase==1&&s->step==12){
  if(reg==A8XX_CP_RB_RPTR||reg==A8XX_CP_RB_WPTR)return 1;
  for(unsigned n=4;n<11;++n)if(reg==Ace6CpSetupWords[n].reg)return 1;
 }
 if(s->phase==1&&s->step==22)return Ace6CpPostAllowed(&s->post,2,reg,0);
 if(s->phase==1&&s->step==25)return reg==A8XX_CP_RB_RPTR||reg==A8XX_CP_RB_RPTR_BV||
  reg==A8XX_RBBM_STATUS||reg==A8XX_RBBM_INT_0_STATUS||reg==A8XX_RBBM_INT_0_MASK||
  reg==A8XX_CP_SCRATCH_GLOBAL(2)||reg==A8XX_GMUAO_AHB_FENCE_STATUS;
 if(s->phase==1&&(s->step==23||s->step==24)&&(reg==A8XX_RBBM_INT_0_MASK||reg==A8XX_CP_SCRATCH_GLOBAL(2)))return 1;
 if(s->phase==1&&(s->step==20||s->step==21||s->step==23||s->step==24))return reg==A8XX_CP_SQE_CNTL||reg==A8XX_CP_RB_RPTR||
  reg==A8XX_CP_RB_RPTR_BV||reg==A8XX_RBBM_STATUS||reg==A8XX_RBBM_INT_0_STATUS||
  reg==A8XX_CP_INTERRUPT_STATUS_GLOBAL||reg==A8XX_GMUAO_GPU_CX_BUSY_STATUS||
  reg==A8XX_GMUAO_AHB_FENCE_STATUS||reg==A8XX_GMUCX_GMU2HOST_INTR_INFO||
  reg==A8XX_GMUCX_CM3_FW_INIT_RESULT;
 if(s->phase==3)return reg==A8XX_CP_SQE_CNTL||reg==A8XX_RBBM_GBIF_HALT_ACK||
  reg==A8XX_GBIF_HALT_ACK||reg==A8XX_CP_APERTURE_CNTL_HOST;
 return 0;
}
static inline int Ace6CpInitWriteAllowed(const Ace6CpInitLease *s,uint32_t reg,uint32_t value)
{
 if(!s->armed||reg!=s->offset||value!=s->value)return 0;
 if(s->phase==1&&s->step==25)return s->command_phase==1&&s->command_armed&&
  !s->command_drained&&reg==A8XX_CP_RB_WPTR&&value==s->command_target;
 if(s->phase==1&&s->step==10&&s->init_index<Ace6CpInitWordCount){
  const Ace6CpInitWord *w=&Ace6CpInitWords[s->init_index];
  if(reg!=w->reg)return 0;
  if(reg==A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_0)
   return s->select_valid&&value==((s->select_before&~A830_GMU_PWRCNT_SELECT_MASK)|A830_GMU_PWRCNT_XOCLK0_GPU_BUSY);
  return value==w->value;
 }
 if(s->phase==1&&s->setup_required&&s->setup_index<11&&
  ((s->step==11&&s->setup_index<4)||(s->step==12&&s->setup_index>=4))){
  const Ace6CpSetupWord *w=&Ace6CpSetupWords[s->setup_index];return reg==w->reg&&value==w->value;
 }
 if(s->phase==3){
  if(s->step==40)return reg==A8XX_CP_SQE_CNTL&&value==A830_CP_SQE_CNTL_HALT;
  if(s->step==41)return reg==A8XX_RBBM_GBIF_HALT&&value==A8XX_RBBM_GBIF_HALT_GX;
  if(s->step==42)return reg==A8XX_GBIF_HALT&&value==A8XX_GBIF_HALT_CLIENT;
  if(s->step==43)return reg==A8XX_GBIF_HALT&&value==A8XX_GBIF_HALT_ARB;
  if(s->step==44)return reg==A8XX_GBIF_HALT&&value==0&&
   (s->gx_ack&A8XX_RBBM_GBIF_HALT_GX)&&(s->client_ack&A8XX_GBIF_HALT_CLIENT)&&(s->arb_ack&A8XX_GBIF_HALT_ARB);
 }
 if(s->phase==1&&s->step==20&&s->exec_required&&!s->exec_done){
  if(reg==A8XX_CP_SQE_CNTL)return value==A830_CP_SQE_CNTL_START&&!s->exec_sqe_writes;
  if(reg==A8XX_CP_RB_WPTR)return value==10&&s->exec_sqe_writes==1&&s->exec_wptr_writes<200;
 }
 if(s->phase==1&&s->step==21&&s->secure_required&&s->exec_done&&!s->secure_done)
  return reg==A8XX_CP_RB_WPTR&&value==12&&s->secure_wptr_writes<200;
 if(s->phase==1&&s->step==22)return Ace6CpPostAllowed(&s->post,1,reg,value);
 if(s->phase==1&&s->step==23)return reg==A8XX_CP_RB_WPTR&&value==23&&s->memwrite.phase==1&&s->memwrite.kicks>0&&s->memwrite.kicks<=200;
 if(s->phase==1&&s->step==24)return reg==A8XX_CP_RB_WPTR&&s->coherence.phase==1&&
  s->coherence.pending==1&&s->coherence.done<9&&value==Ace6CoherenceCommandEnd(s->coherence.done)&&
  s->coherence.kicks>0&&s->coherence.kicks<=200;
 return 0;
}
static inline int Ace6CpControlRead(const Ace6CpControlOps *o,Ace6CpInitLease *s,uint32_t reg,uint32_t *v)
{
 if(!v||!Ace6CpInitReadAllowed(s,reg)){s->denied++;return -1;}
 const int post_data=s->phase==1&&s->step==22&&Ace6CpPostDataRead(&s->post,reg);
 *v=UINT32_MAX;s->reads++;if(o->read(o->cookie,reg,v)||(*v==UINT32_MAX&&!post_data))return Ace6CpInitBad(s,1);
 if(s->phase==1&&s->step==22&&Ace6CpPostRead(&s->post,reg,*v))return Ace6CpInitBad(s,26);
 if(s->phase==1&&reg==A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_0){s->select_before=*v;s->select_valid=1;}
 if(s->phase==1&&s->step==20){
  if(reg==A8XX_CP_SQE_CNTL)s->exec_sqe=*v;
  if(reg==A8XX_CP_RB_RPTR)s->exec_rptr=*v;
  if(reg==A8XX_CP_RB_RPTR_BV)s->exec_bv=*v;
  if(reg==A8XX_RBBM_STATUS)s->exec_rbbm=*v;
  if(reg==A8XX_RBBM_INT_0_STATUS)s->exec_irq=*v;
  if(reg==A8XX_CP_INTERRUPT_STATUS_GLOBAL)s->exec_global=*v;
  if(reg==A8XX_GMUAO_GPU_CX_BUSY_STATUS)s->exec_cx=*v;
  if(reg==A8XX_GMUAO_AHB_FENCE_STATUS)s->exec_fence=*v;
 }
 if(s->phase==1&&s->step==21){
  if(reg==A8XX_CP_RB_RPTR)s->secure_rptr=*v;
  if(reg==A8XX_CP_RB_RPTR_BV)s->secure_bv=*v;
  if(reg==A8XX_RBBM_STATUS)s->secure_rbbm=*v;
  if(reg==A8XX_RBBM_INT_0_STATUS)s->secure_irq=*v;
  if(reg==A8XX_CP_INTERRUPT_STATUS_GLOBAL)s->secure_global=*v;
  if(reg==A8XX_GMUAO_GPU_CX_BUSY_STATUS)s->secure_cx=*v;
  if(reg==A8XX_GMUAO_AHB_FENCE_STATUS)s->secure_fence=*v;
 }
 if(s->phase==1&&s->step==23){
  if(reg==A8XX_CP_RB_RPTR)s->mw_rptr=*v;
  if(reg==A8XX_RBBM_INT_0_MASK)s->mw_irq_mask=*v;
  if(reg==A8XX_CP_SCRATCH_GLOBAL(2))s->mw_scratch_reg=*v;
  if(reg==A8XX_RBBM_STATUS)s->mw_rbbm=*v;
  if(reg==A8XX_RBBM_INT_0_STATUS)s->mw_irq=*v;
  if(reg==A8XX_CP_INTERRUPT_STATUS_GLOBAL)s->mw_global=*v;
  if(reg==A8XX_GMUAO_GPU_CX_BUSY_STATUS)s->mw_cx=*v;
 }
 if(s->phase==1&&s->step==24){
  Ace6CoherenceCommands *c=&s->coherence;
  if(reg==A8XX_CP_RB_RPTR)c->rptr=*v;
  if(reg==A8XX_CP_RB_RPTR_BV)c->bv=*v;
  if(reg==A8XX_RBBM_INT_0_MASK)c->mask=*v;
  if(reg==A8XX_CP_SCRATCH_GLOBAL(2))c->scratch=*v;
  if(reg==A8XX_RBBM_STATUS)c->rbbm=*v;
  if(reg==A8XX_RBBM_INT_0_STATUS)c->irq=*v;
  if(reg==A8XX_CP_INTERRUPT_STATUS_GLOBAL)c->global=*v;
  if(reg==A8XX_GMUAO_GPU_CX_BUSY_STATUS)c->cx=*v;
 }
 return 0;
}
static inline int Ace6CpControlWrite(const Ace6CpControlOps *o,Ace6CpInitLease *s,uint32_t reg,uint32_t value)
{
 s->offset=reg;s->value=value;s->armed=1;
 if(!Ace6CpInitWriteAllowed(s,reg,value)){s->denied++;s->armed=0;return Ace6CpInitBad(s,2);}
 s->writes++;int rc=o->write(o->cookie,reg,value);s->armed=0;
 if(rc)return Ace6CpInitBad(s,3);
 if(s->phase==1){if(s->step==10)s->init_index++;else if(s->step==11||s->step==12)s->setup_index++;
  else if(s->step==20){if(reg==A8XX_CP_SQE_CNTL)s->exec_sqe_writes++;else if(reg==A8XX_CP_RB_WPTR)s->exec_wptr_writes++;}
  else if(s->step==21&&reg==A8XX_CP_RB_WPTR)s->secure_wptr_writes++;
  else if(s->step==22&&Ace6CpPostWrite(&s->post,reg,value))return Ace6CpInitBad(s,26);}return 0;
}
static inline int Ace6CpControlBarrier(const Ace6CpControlOps *o,Ace6CpInitLease *s)
{
 if(s->phase!=1&&s->phase!=3)return -1;
 const int post=s->phase==1&&s->step==22;
 if(post&&!Ace6CpPostAllowed(&s->post,3,0,0))return Ace6CpInitBad(s,26);
 s->barriers++;if(o->barrier(o->cookie))return Ace6CpInitBad(s,4);
 return post&&Ace6CpPostBarrier(&s->post)?Ace6CpInitBad(s,26):0;
}
static inline int Ace6CpInitComplete(Ace6CpInitLease *s,int upstream_rc)
{if(s->phase!=1)return -1;if(upstream_rc||s->init_index!=Ace6CpInitWordCount||s->denied)return Ace6CpInitBad(s,5);s->init_done=1;s->step=30;return 0;}
static inline int Ace6CpSetupBegin(Ace6CpInitLease *s)
{if(s->phase!=1||s->step!=30||!s->init_done||s->setup_required)return -1;s->setup_required=1;s->step=11;return 0;}
static inline int Ace6CpMicrocodeComplete(Ace6CpInitLease *s,int rc)
{if(s->phase!=1||s->step!=11)return -1;if(rc||s->setup_index!=4||s->denied)return Ace6CpInitBad(s,13);s->microcode_done=1;s->step=12;return 0;}
static inline int Ace6CpRingComplete(Ace6CpInitLease *s,int rc)
{if(s->phase!=1||s->step!=12||!s->microcode_done)return -1;if(rc||s->setup_index!=11||s->denied)return Ace6CpInitBad(s,14);s->ring_done=1;s->step=30;return 0;}
static inline int Ace6CpExecutionBegin(Ace6CpInitLease *s)
{if(s->phase!=1||s->step!=30||!s->ring_done||s->exec_required)return -1;s->exec_required=1;s->step=20;return 0;}
static inline int Ace6CpExecutionComplete(Ace6CpInitLease *s,int rc,unsigned starts,unsigned submissions,unsigned target,unsigned shadow)
{
 if(s->phase!=1||s->step!=20)return -1;
 if(rc||starts!=1||submissions!=1||target!=10||shadow!=10||s->exec_sqe_writes!=1||
  !s->exec_wptr_writes||s->denied)return Ace6CpInitBad(s,18);
 s->exec_done=1;s->step=30;return 0;
}
static inline int Ace6CpSecureBegin(Ace6CpInitLease *s,int resident)
{if(s->phase!=1||s->step!=30||!s->exec_done||s->secure_required||!resident)return -1;s->secure_required=1;s->step=21;return 0;}
static inline int Ace6CpSecureComplete(Ace6CpInitLease *s,int rc,unsigned exits,unsigned submissions,unsigned target,unsigned shadow)
{
 if(s->phase!=1||s->step!=21)return -1;
 if(rc||exits!=1||submissions!=2||target!=12||shadow!=12||!s->secure_wptr_writes||s->denied)return Ace6CpInitBad(s,23);
 s->secure_done=1;s->step=30;return 0;
}
static inline int Ace6CpPostBegin(Ace6CpInitLease *s,int resident)
{
 if(s->phase!=1||s->step!=30||!s->secure_done||s->post.required||!resident)return -1;
 s->post.required=1;s->step=22;return 0;
}
static inline int Ace6CpPostComplete(Ace6CpInitLease *s,int rc)
{
 if(s->phase!=1||s->step!=22)return -1;
 if(rc||s->post.index!=Ace6CpPostOpCount||s->post.samples!=Ace6CpPostSampleCount||
  s->post.aperture||s->post.gmem!=0x0c000000||s->post.checked!=4096||s->denied)return Ace6CpInitBad(s,27);
 s->post.done=1;s->step=30;return 0;
}
static inline int Ace6CpControlPoll(const Ace6CpControlOps *o,Ace6CpInitLease *s,uint32_t reg,uint32_t mask,uint32_t *out)
{
 const uint64_t start=o->now(o->cookie);
 for(unsigned n=0;n<=10000;++n){s->polls++;
  if(Ace6CpControlRead(o,s,reg,out))return -1;if((*out&mask)==mask)return 0;
  if(o->now(o->cookie)-start>=A830_T_GBIF_HALT_US||o->delay(o->cookie,10))return Ace6CpInitBad(s,6);
 }return Ace6CpInitBad(s,6);
}
static inline int Ace6CpInitStop(const Ace6CpControlOps *o,Ace6CpInitLease *s)
{
 if(!o||!s||!o->read||!o->write||!o->barrier||!o->now||!o->delay||s->phase!=1||
  s->step!=30||!s->init_done||(s->setup_required&&(!s->microcode_done||!s->ring_done))||
  (s->exec_required&&!s->exec_done)||(s->secure_required&&!s->secure_done)||
  (s->post.required&&!s->post.done)||(s->memwrite.phase&&!s->memwrite.completed)||
  (s->command_phase&&!s->command_drained)||
  (s->coherence.phase&&(s->coherence.phase!=2||s->coherence.done!=9)))return -1;
 __atomic_store_n(&s->phase,3,__ATOMIC_RELEASE);
 s->step=40;if(Ace6CpControlWrite(o,s,A8XX_CP_SQE_CNTL,A830_CP_SQE_CNTL_HALT)||Ace6CpControlBarrier(o,s)||
  Ace6CpControlRead(o,s,A8XX_CP_SQE_CNTL,&s->sqe_after))return -1;
 /* SQE_CNTL is telemetry only. A completed halt write and the ordered bus
  * handshakes below are required. Executed profiles additionally require
  * completed CP_ME_INIT plus both the hardware BR pointer and its shadow. */
 s->step=41;if(Ace6CpControlWrite(o,s,A8XX_RBBM_GBIF_HALT,A8XX_RBBM_GBIF_HALT_GX)||Ace6CpControlBarrier(o,s)||
  Ace6CpControlPoll(o,s,A8XX_RBBM_GBIF_HALT_ACK,A8XX_RBBM_GBIF_HALT_GX,&s->gx_ack))return -1;
 s->step=42;if(Ace6CpControlWrite(o,s,A8XX_GBIF_HALT,A8XX_GBIF_HALT_CLIENT)||Ace6CpControlBarrier(o,s)||
  Ace6CpControlPoll(o,s,A8XX_GBIF_HALT_ACK,A8XX_GBIF_HALT_CLIENT,&s->client_ack))return -1;
 s->step=43;if(Ace6CpControlWrite(o,s,A8XX_GBIF_HALT,A8XX_GBIF_HALT_ARB)||Ace6CpControlBarrier(o,s)||
  Ace6CpControlPoll(o,s,A8XX_GBIF_HALT_ACK,A8XX_GBIF_HALT_ARB,&s->arb_ack))return -1;
 s->step=44;if(Ace6CpControlWrite(o,s,A8XX_GBIF_HALT,0)||Ace6CpControlBarrier(o,s)||
  Ace6CpControlRead(o,s,A8XX_CP_APERTURE_CNTL_HOST,&s->aperture_after))return -1;
 if(s->aperture_after)return Ace6CpInitBad(s,7);s->stop_done=1;s->step=50;return 0;
}
/* The outer layer closes GX MMIO maps and clears held OOB only after this
 * stop proof. Finish itself does not authorize page-table/backing release. */
static inline int Ace6CpInitFinish(Ace6CpInitLease *s,int maps_closed,int oob_released)
{
 if(s->phase!=3||!s->stop_done||!maps_closed||!oob_released)return -1;
 s->step=60;__atomic_store_n(&s->phase,2,__ATOMIC_RELEASE);return 0;
}
#endif
