/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
/* Cold CX-domain substage. Register facts/ordering: pinned MIT
 * Sm8750GpuPower.c. This interface cannot change a reset, PLL, RCG or branch.
 * Phase 1 is a live request lease, 2 quarantined, 3 an operation in progress. */
enum {Ace6CxOk,Ace6CxArgument=-1,Ace6CxBusy=-2,Ace6CxIo=-3,
      Ace6CxPrerequisite=-4,Ace6CxTimeout=-5,Ace6CxRestore=-6,Ace6CxClosed=-7,Ace6CxQuarantine=-8};
enum {Ace6CxGcc, Ace6CxGpuCc, Ace6CxMask=0xfff807u,Ace6CxOnMask=0xfff007u,
      Ace6CxOnValue=0x228000u,Ace6CxPollUs=2000};
typedef struct {
    void *cookie;uintptr_t domain;
    int (*thread_ok)(void *);
    int (*read)(void *,unsigned,uint32_t,uint32_t *);
    int (*write)(void *,unsigned,uint32_t,uint32_t,uint32_t);
    int (*delay)(void *,unsigned);
} Ace6CxOps;
typedef struct {
    uint32_t phase,closing,owned,last_owned,borrowed,valid,restored;
    uint32_t before,on,after,hw_before,hw_on,cfg_after,ahb,cx_reset,gmu_reset,pll_mode,pll_opmode;
    uint32_t reads,writes,polls,delays,power_on_seen,quarantines;
    int last;uintptr_t domain;
} Ace6CxLease;
static inline int Ace6CxCanReturn(const Ace6CxLease *s){return !__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);}
static inline int Ace6CxPrepareReturn(Ace6CxLease *s){__atomic_store_n(&s->closing,1,__ATOMIC_RELEASE);return Ace6CxCanReturn(s);}
static inline int Ace6CxOpsValid(const Ace6CxOps *o){return o&&o->domain&&o->thread_ok&&o->read&&o->write&&o->delay;}
static inline int Ace6CxRead(Ace6CxLease *s,const Ace6CxOps *o,unsigned b,uint32_t off,uint32_t *v)
{
    s->reads++;if(o->read(o->cookie,b,off,v)||*v==UINT32_MAX)return Ace6CxIo;return 0;
}
static inline int Ace6CxDelay(Ace6CxLease *s,const Ace6CxOps *o,unsigned us)
{s->delays++;return o->delay(o->cookie,us)?Ace6CxIo:0;}
static inline int Ace6CxChange(Ace6CxLease *s,const Ace6CxOps *o,uint32_t mask,uint32_t value)
{
    uint32_t current;int rc=Ace6CxRead(s,o,Ace6CxGpuCc,0x9080,&current);if(rc)return rc;
    const uint32_t desired=(current&~mask)|(value&mask),changed=(current^desired)&mask;
    if(!changed)return 0;
    /* Journal before a possibly effective failed write. Only changed request
     * fields are ours to restore; all effective/status and unrelated bits stay live. */
    s->owned|=changed;s->last_owned=s->owned;s->writes++;
    return o->write(o->cookie,Ace6CxGpuCc,0x9080,changed,desired)?Ace6CxIo:0;
}
static inline int Ace6CxAcquire(Ace6CxLease *s,const Ace6CxOps *o,int rails_ready)
{
    if(!s||!Ace6CxOpsValid(o))return Ace6CxArgument;
    if(!rails_ready||!o->thread_ok(o->cookie))return Ace6CxPrerequisite;
    if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE))return Ace6CxClosed;
    uint32_t idle=0;
    if(!__atomic_compare_exchange_n(&s->phase,&idle,3,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return idle==2?Ace6CxQuarantine:Ace6CxBusy;
    int rc=Ace6CxOk;
    s->domain=0;s->owned=0;s->last_owned=0;s->borrowed=0;s->valid=0;s->restored=0;
    s->before=s->on=s->after=s->hw_before=s->hw_on=s->cfg_after=s->power_on_seen=0;
    if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE)){rc=Ace6CxClosed;goto done;}
    if((rc=Ace6CxRead(s,o,Ace6CxGcc,0x71004,&s->ahb)))goto done;
    if(!(s->ahb&1u)){rc=Ace6CxPrerequisite;goto done;}
    if((rc=Ace6CxRead(s,o,Ace6CxGpuCc,0x907c,&s->cx_reset))||
       (rc=Ace6CxRead(s,o,Ace6CxGpuCc,0x9314,&s->gmu_reset))||
       (rc=Ace6CxRead(s,o,Ace6CxGpuCc,0,&s->pll_mode))||
       (rc=Ace6CxRead(s,o,Ace6CxGpuCc,4,&s->pll_opmode)))goto done;
    /* A cold diagnostic must not disturb a running PLL or assert/deassert
     * inherited resets. A later complete clock stage owns those separately. */
    if((s->cx_reset&1u)||(s->gmu_reset&1u)||(s->pll_mode&1u)||s->pll_opmode){rc=Ace6CxPrerequisite;goto done;}
    if((rc=Ace6CxRead(s,o,Ace6CxGpuCc,0x9080,&s->before))||
       (rc=Ace6CxRead(s,o,Ace6CxGpuCc,0x9094,&s->hw_before)))goto done;
    s->valid=1;s->domain=o->domain;s->borrowed=!(s->before&1u);
    if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE)){rc=Ace6CxClosed;s->domain=0;goto done;}
    if(!s->borrowed&&(rc=Ace6CxChange(s,o,Ace6CxOnMask,Ace6CxOnValue)))goto done;
    if((rc=Ace6CxDelay(s,o,1)))goto done;
    for(unsigned spent=0;;++spent){
        s->polls++;if((rc=Ace6CxRead(s,o,Ace6CxGpuCc,0x9094,&s->hw_on)))goto done;
        if(s->hw_on&0x80000000u){s->power_on_seen=1;break;}
        if(spent==Ace6CxPollUs){rc=Ace6CxTimeout;goto done;}
        if((rc=Ace6CxDelay(s,o,1)))goto done;
    }
    if((rc=Ace6CxDelay(s,o,1)))goto done;
    if(!s->borrowed&&(rc=Ace6CxChange(s,o,0x800,0x800)))goto done;
    if((rc=Ace6CxRead(s,o,Ace6CxGpuCc,0x9080,&s->on)))goto done;
    s->valid|=2;
done:
    s->last=rc;
    __atomic_store_n(&s->phase,s->domain?1u:0u,__ATOMIC_RELEASE);return rc;
}
static inline int Ace6CxRelease(Ace6CxLease *s,const Ace6CxOps *o)
{
    if(!s||!Ace6CxOpsValid(o)||!o->thread_ok(o->cookie))return Ace6CxArgument;
    uint32_t phase=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);
    if(!phase)return 0;
    if(phase==2)return Ace6CxQuarantine;
    if(phase!=1)return Ace6CxBusy;
    if(!__atomic_compare_exchange_n(&s->phase,&phase,3,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return Ace6CxBusy;
    if(s->domain!=o->domain){__atomic_store_n(&s->phase,1,__ATOMIC_RELEASE);return Ace6CxBusy;}
    int rc=0;uint32_t current=0;
    if(s->owned){
        if((rc=Ace6CxRead(s,o,Ace6CxGpuCc,0x9080,&current)))goto done;
        const uint32_t desired=(current&~s->owned)|(s->before&s->owned);
        if(current!=desired){s->writes++;if(o->write(o->cookie,Ace6CxGpuCc,0x9080,s->owned,desired)){rc=Ace6CxIo;goto done;}}
        /* A votable domain need not turn physically off if another voter
         * keeps it on. Restore our request and delay, never demand OFF. */
        if((rc=Ace6CxDelay(s,o,500)))goto done;
    }
    if((rc=Ace6CxRead(s,o,Ace6CxGpuCc,0x9080,&s->after)))goto done;
    if(((s->after^s->before)&s->owned)){rc=Ace6CxRestore;goto done;}
    if((rc=Ace6CxRead(s,o,Ace6CxGpuCc,0x9084,&s->cfg_after)))goto done;
    s->valid|=4;s->restored=1;s->owned=0;s->domain=0;
done:
    s->last=rc;if(rc)s->quarantines++;
    __atomic_store_n(&s->phase,rc?2u:0u,__ATOMIC_RELEASE);return rc;
}
