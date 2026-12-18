/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include "A830Regs.h"
/* Diagnostic-only state machine, not yet bound to the running kernel.
 * Pinned MIT A830Gmu::oobSet/oobClear/waitGxOn/forceOff supply the ordering.
 * A ready hook must prove HFI six-ACK readiness, owned streams/backing and
 * thread admission. A quiet hook must prove CM3 reset, GBIF halt and TCS idle.
 * retain_rails requests safe shared top gfx/gmxc votes through the common
 * RPMh journal. Its effective requests remain until reset: there is no
 * guessed "off"/previous-vote replay. It must not free a failed transaction.
 * Any uncertainty after admission permanently retains this lease.
 * Caller must close mappings only after Stopped, then call Finish.
 */
#define A6GX_AT(dw) (0x3d00000u+4u*(uint32_t)(dw))
typedef struct {
 uint32_t phase,step,code,armed,offset,value,denied,reads,writes,polls;
 uint32_t before_info,ack,ack_us,gx_status,gx_on_us,requested,request_cleared;
 uint32_t ready,quiet,rails_retained,gdscr_before,gdscr_after,cfg_after;
 uint32_t collapse_us,stopped,finished,quarantines;
 uint32_t ack_received;
 uint32_t hold_oob,held_oob;
} Ace6GxLease;
typedef struct {
 void *cookie;
 int (*ready)(void *);int (*quiet)(void *);int (*retain_rails)(void *);
 int (*read)(void *,uint32_t,uint32_t *);
 int (*write)(void *,uint32_t,uint32_t);
 uint64_t (*now)(void *);int (*delay)(void *,uint32_t);
} Ace6GxOps;
static inline int Ace6GxCanReturn(const Ace6GxLease *s)
{uint32_t p=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);return (p==0||p==2)&&!s->armed;}
static inline int Ace6GxPrepareReturn(Ace6GxLease *s)
{uint32_t p=0;return (__atomic_compare_exchange_n(&s->phase,&p,2,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)||p==2)&&!s->armed;}
static inline int Ace6GxReadAllowed(uint32_t at)
{return at==A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_INFO)||at==A6GX_AT(A8XX_GMUCX_GFX_PWR_CLK_STATUS)||
 at==A830_GX_GDSCR_PHYS||at==A830_GX_CFG_GDSCR_PHYS;}
static inline int Ace6GxWriteAllowed(const Ace6GxLease *s,uint32_t at,uint32_t value)
{
 if(s->phase!=1||!s->armed||at!=s->offset||value!=s->value)return 0;
 if(at==A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_CLR))
  return value==A830_OOB_GPU_ACK&&(s->step==10||s->step==13);
 if(at==A6GX_AT(A8XX_GMUCX_HOST2GMU_INTR_SET))
  return (s->step==11&&value==A830_OOB_GPU_SET&&s->ready)||
         (s->step==15&&value==A830_OOB_GPU_CLEAR&&s->requested);
 return at==A830_GX_GDSCR_PHYS&&s->step==22&&s->quiet&&s->rails_retained&&
  s->gdscr_before!=UINT32_MAX&&value==(s->gdscr_before|SM8750_GDSC_SW_COLLAPSE);
}
static inline int Ace6GxBad(Ace6GxLease *s,uint32_t code)
{s->code=code;s->quarantines++;__atomic_store_n(&s->phase,4,__ATOMIC_RELEASE);return -1;}
static inline int Ace6GxRead(const Ace6GxOps *o,Ace6GxLease *s,uint32_t at,uint32_t *v)
{if(!Ace6GxReadAllowed(at)){s->denied++;return -1;}s->reads++;*v=UINT32_MAX;return o->read(o->cookie,at,v)||*v==UINT32_MAX?-1:0;}
static inline int Ace6GxPut(const Ace6GxOps *o,Ace6GxLease *s,uint32_t at,uint32_t v)
{s->offset=at;s->value=v;s->armed=1;int rc=-1;if(!Ace6GxWriteAllowed(s,at,v))s->denied++;else{s->writes++;rc=o->write(o->cookie,at,v);}s->armed=0;return rc;}
static inline int Ace6GxPoll(const Ace6GxOps *o,Ace6GxLease *s,uint32_t at,uint32_t mask,uint32_t want,uint32_t timeout,uint32_t *v,uint32_t *elapsed)
{
 const uint64_t begin=o->now(o->cookie);
 for(unsigned n=0;n<=10000;++n){s->polls++;if(Ace6GxRead(o,s,at,v))return -1;
  const uint64_t us=o->now(o->cookie)-begin;if(elapsed)*elapsed=us>UINT32_MAX?UINT32_MAX:(uint32_t)us;
  if((*v&mask)==want)return 0;if(us>=timeout||o->delay(o->cookie,A830_T_GX_ON_STEP_US))return -1;}
 return -1;
}
static inline int Ace6GxStart(const Ace6GxOps *o,Ace6GxLease *s)
{
 if(!o||!s||!o->ready||!o->quiet||!o->retain_rails||!o->read||!o->write||!o->now||!o->delay||s->hold_oob>1)return -1;
 uint32_t p=0;if(!__atomic_compare_exchange_n(&s->phase,&p,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
 s->step=1;if(o->ready(o->cookie)!=1)return Ace6GxBad(s,1);s->ready=1;
 s->step=10;if(Ace6GxRead(o,s,A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_INFO),&s->before_info))return Ace6GxBad(s,2);
 if((s->before_info&A830_OOB_GPU_ACK)&&Ace6GxPut(o,s,A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_CLR),A830_OOB_GPU_ACK))return Ace6GxBad(s,3);
 /* Re-read prevents a stale ACK (or an ineffective W1C) qualifying the request. */
 if(Ace6GxRead(o,s,A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_INFO),&s->ack)||(s->ack&A830_OOB_GPU_ACK))return Ace6GxBad(s,4);
 s->step=11;s->requested=1;
 if(Ace6GxPut(o,s,A6GX_AT(A8XX_GMUCX_HOST2GMU_INTR_SET),A830_OOB_GPU_SET))return Ace6GxBad(s,5);
 s->step=12;if(Ace6GxPoll(o,s,A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_INFO),A830_OOB_GPU_ACK,A830_OOB_GPU_ACK,A830_T_OOB_US,&s->ack,&s->ack_us))return Ace6GxBad(s,6);
 s->ack_received=s->ack;
 s->step=13;if(Ace6GxPut(o,s,A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_CLR),A830_OOB_GPU_ACK))return Ace6GxBad(s,7);
 if(Ace6GxRead(o,s,A6GX_AT(A8XX_GMUCX_GMU2HOST_INTR_INFO),&s->ack)||(s->ack&A830_OOB_GPU_ACK))return Ace6GxBad(s,7);
 s->step=14;if(Ace6GxPoll(o,s,A6GX_AT(A8XX_GMUCX_GFX_PWR_CLK_STATUS),A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_OFF,0,A830_T_GX_ON_US,&s->gx_status,&s->gx_on_us))return Ace6GxBad(s,8);
 if(s->hold_oob){s->held_oob=1;s->step=16;return 0;}
 s->step=15;if(Ace6GxPut(o,s,A6GX_AT(A8XX_GMUCX_HOST2GMU_INTR_SET),A830_OOB_GPU_CLEAR))return Ace6GxBad(s,9);
 s->request_cleared=1;s->step=16;return 0;
}
/* Only the owning CP diagnostic may release after its strict stop proof.
 * A failed clear is never retried: all dependent ownership remains held. */
static inline int Ace6GxReleaseHeldOob(const Ace6GxOps *o,Ace6GxLease *s,int cp_stopped)
{
 if(!o||!s||!o->write||s->phase!=1||s->step!=16||!s->hold_oob||
  !s->held_oob||!s->requested||s->request_cleared||!cp_stopped)return -1;
 s->step=15;if(Ace6GxPut(o,s,A6GX_AT(A8XX_GMUCX_HOST2GMU_INTR_SET),A830_OOB_GPU_CLEAR))return Ace6GxBad(s,15);
 s->held_oob=0;s->request_cleared=1;s->step=16;return 0;
}
static inline int Ace6GxStop(const Ace6GxOps *o,Ace6GxLease *s)
{
 if(!o||!s||!o->quiet||!o->retain_rails||!o->read||!o->write||!o->now||!o->delay||s->phase!=1||s->step!=16||!s->request_cleared||s->held_oob)return -1;
 s->step=20;if(o->quiet(o->cookie)!=1)return Ace6GxBad(s,10);s->quiet=1;
 /* The common-journal callback retains shared requests even if collapse fails. */
 s->step=21;if(o->retain_rails(o->cookie)!=1)return Ace6GxBad(s,11);s->rails_retained=1;
 s->step=22;if(Ace6GxRead(o,s,(uint32_t)A830_GX_GDSCR_PHYS,&s->gdscr_before)||
  Ace6GxPut(o,s,(uint32_t)A830_GX_GDSCR_PHYS,s->gdscr_before|SM8750_GDSC_SW_COLLAPSE))return Ace6GxBad(s,12);
 s->step=23;if(Ace6GxPoll(o,s,(uint32_t)A830_GX_CFG_GDSCR_PHYS,SM8750_GDSC_CFG_POWER_DOWN_COMPLETE,
  SM8750_GDSC_CFG_POWER_DOWN_COMPLETE,A830_T_GX_GDSC_OFF_US,&s->cfg_after,&s->collapse_us))return Ace6GxBad(s,13);
 s->step=24;if(Ace6GxRead(o,s,(uint32_t)A830_GX_GDSCR_PHYS,&s->gdscr_after)||
  !(s->gdscr_after&SM8750_GDSC_SW_COLLAPSE)||(s->gdscr_after&SM8750_GDSC_PWR_ON)||
  Ace6GxRead(o,s,A6GX_AT(A8XX_GMUCX_GFX_PWR_CLK_STATUS),&s->gx_status)||
  (s->gx_status&A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_OFF)!=A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_OFF)return Ace6GxBad(s,14);
 s->stopped=1;s->step=30;__atomic_store_n(&s->phase,3,__ATOMIC_RELEASE);return 0;
}
static inline int Ace6GxFinish(Ace6GxLease *s)
{
 if(!s||s->phase!=3||!s->stopped||s->armed||!s->rails_retained)return -1;
 s->finished=1;s->step=40;__atomic_store_n(&s->phase,2,__ATOMIC_RELEASE);return 0;
}
