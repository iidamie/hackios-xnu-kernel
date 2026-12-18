/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <string.h>
/* Include Sm8750GpuPower.h first. The pinned PowerOn/PowerOff bodies run
 * through this ownership adapter; CX stays leased by the caller throughout. */
enum {A6TreePll,A6TreeCmd,A6TreeCfg,A6TreeBranch,A6TreeCritical};
typedef struct {unsigned block;uint32_t offset,mask,kind;} Ace6TreeField;
static const Ace6TreeField Ace6TreeFields[]={
 {1,0,5,A6TreePll},{1,4,UINT32_MAX,A6TreePll},
 {1,0x10,UINT32_MAX,A6TreePll},{1,0x14,UINT32_MAX,A6TreePll},
 {1,0x18,UINT32_MAX,A6TreePll},{1,0x1c,UINT32_MAX,A6TreePll},
 {1,0x20,UINT32_MAX,A6TreePll},{1,0x24,UINT32_MAX,A6TreePll},{1,0x28,UINT32_MAX,A6TreePll},
 {1,0x9318,3,A6TreeCmd},{1,0x931c,0x10371f,A6TreeCfg},
 {1,0x93ec,3,A6TreeCmd},{1,0x93f0,0x10371f,A6TreeCfg},
 {1,0x9004,1,A6TreeCritical},{1,0x9008,1,A6TreeCritical},{1,0x9064,1,A6TreeCritical},
 {1,0x90cc,1,A6TreeCritical},{1,0x93a4,1,A6TreeCritical},{1,0x93a8,1,A6TreeCritical},
 {1,0x90bc,1,A6TreeBranch},{1,0x9010,1,A6TreeBranch},{1,0x90d4,1,A6TreeBranch},
 {1,0x90e4,1,A6TreeBranch},{1,0x93e8,1,A6TreeBranch},{1,0x90e8,1,A6TreeBranch},
 {1,0x7000,1,A6TreeBranch},{0,0x71150,1,A6TreeBranch},{0,0x71010,1,A6TreeBranch}
};
enum {Ace6TreeCount=sizeof Ace6TreeFields/sizeof Ace6TreeFields[0],Ace6TreeArgument=-1,
 Ace6TreeBusy=-2,Ace6TreeIo=-3,Ace6TreePrerequisite=-4,Ace6TreeRestore=-5,Ace6TreeQuarantine=-6,Ace6TreeClosed=-7};
typedef struct {
 void *cookie;uintptr_t domain;const Sm8750GpuPowerIo *base;
 int (*thread_ok)(void *);int (*gpll_idle)(void *);
 Sm8750GpuPowerStatus (*power_on)(const Sm8750GpuPowerIo *,Sm8750GpuPowerTrace *);
 Sm8750GpuPowerStatus (*power_off)(const Sm8750GpuPowerIo *,Sm8750GpuPowerTrace *);
} Ace6TreeOps;
typedef struct {
 uint32_t phase,closing,cleaning,started,dirty,borrowed_branches,retained_critical,parked,pending;
 uint32_t before[Ace6TreeCount],cfg_seen[2],reads,writes,denied,polls,restored,quarantines,cx_delegated;
 uint32_t last_block,last_offset,last_value,on_pll_mode,on_pll_opmode,on_gmu_cfg,on_hub_cfg;
 int last,on_status,off_status;uintptr_t domain;const Ace6TreeOps *ops;Sm8750GpuPowerIo io;
 Sm8750GpuPowerTrace on_trace,off_trace;
} Ace6TreeLease;
static inline int Ace6TreeCanReturn(const Ace6TreeLease *s){return !__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);}
static inline int Ace6TreePrepareReturn(Ace6TreeLease *s){__atomic_store_n(&s->closing,1,__ATOMIC_RELEASE);return Ace6TreeCanReturn(s);}
static inline int Ace6TreeIndex(unsigned b,uint32_t off)
{for(unsigned n=0;n<Ace6TreeCount;++n)if(Ace6TreeFields[n].block==b&&Ace6TreeFields[n].offset==off)return (int)n;return -1;}
static inline int Ace6TreeReadAllowed(unsigned b,uint32_t off)
{
 if(Ace6TreeIndex(b,off)>=0)return 1;
 if(b==0)return off==0||off==0x10||off==0x14||off==0x52000||off==0x71004;
 return b==1&&(off==0x907c||off==0x9314||off==0x9080||off==0x9084||off==0x9094);
}
static int Ace6TreeRead(void *cookie,unsigned b,uint32_t off,uint32_t *value)
{
 Ace6TreeLease *s=cookie;s->last_block=b;s->last_offset=off;s->reads++;
 if(!value||!Ace6TreeReadAllowed(b,off)){s->denied++;return -1;}
 if(s->ops->base->read32(s->ops->base->cookie,b,off,value)||*value==UINT32_MAX)return -1;
 s->last_value=*value;
 if(b==1){
  int k=(off==0x931c||off==0x9318)?0:(off==0x93f0||off==0x93ec)?1:-1;
  if(k>=0&&(off==0x931c||off==0x93f0))s->cfg_seen[k]=*value;
  if(k>=0&&(off==0x9318||off==0x93ec)&&(s->pending&(1u<<k))&&
     !(*value&0x80000001u)&&!(s->cfg_seen[k]&0x700)){s->parked|=1u<<k;s->pending&=~(1u<<k);}
 }return 0;
}
static int Ace6TreeDelay(void *cookie,unsigned us)
{Ace6TreeLease *s=cookie;return s->ops->base->delay_us(s->ops->base->cookie,us);}
static int Ace6TreeWrite(void *cookie,unsigned b,uint32_t off,uint32_t value)
{
 Ace6TreeLease *s=cookie;uint32_t current;
 if(Ace6TreeRead(s,b,off,&current))return -1;
 if(b==1&&off==0x9080){
  if(s->cleaning){s->cx_delegated++;return 0;}
  if(!((current^value)&0xfff807u))return 0;
  s->denied++;return -1;
 }
 const int n=Ace6TreeIndex(b,off);
 const uint32_t mask=n>=0?Ace6TreeFields[n].mask:(b==0&&off==0x52000)?0x18000u:0;
 if(!mask){s->denied++;return -1;}
 if(s->cleaning&&n>=0&&Ace6TreeFields[n].kind==A6TreeBranch&&(s->before[n]&1)&&!(value&1))return 0;
 if(n>=0&&Ace6TreeFields[n].kind==A6TreeCritical&&!(value&1)){s->denied++;return -1;}
 value=(current&~mask)|(value&mask);
 const int stop=(b==0&&off==0x52000&&((current&0x18000u)&~value))||
  (b==1&&((off==0&&(current&1)&&!(value&1))||(off==4&&(current&1)&&!(value&1))||
   (off==0x18&&(current&2)&&!(value&2))));
 if(s->cleaning&&stop&&s->parked!=3){s->denied++;return -1;}
 if(n>=0){
  s->dirty|=1u<<n;
  if(Ace6TreeFields[n].kind==A6TreeCritical&&!(s->before[n]&1))s->retained_critical|=1u<<n;
 }
 s->writes++;
 if(s->ops->base->write32(s->ops->base->cookie,b,off,value))return -1;
 if(b==1&&(off==0x931c||off==0x93f0))s->cfg_seen[off==0x931c?0:1]=value;
 if(b==1&&(off==0x9318||off==0x93ec)&&(value&1)){
  const unsigned k=off==0x9318?0:1;s->parked&=~(1u<<k);
  if(s->cleaning&&!(s->cfg_seen[k]&0x700))s->pending|=1u<<k;
 }return 0;
}
static inline int Ace6TreeChange(Ace6TreeLease *s,unsigned b,uint32_t off,uint32_t mask,uint32_t want)
{
 uint32_t value;if(Ace6TreeRead(s,b,off,&value))return Ace6TreeIo;
 const uint32_t next=(value&~mask)|(want&mask);
 return value==next?0:Ace6TreeWrite(s,b,off,next)?Ace6TreeIo:0;
}
static inline int Ace6TreePoll(Ace6TreeLease *s,uint32_t off,uint32_t mask,uint32_t want)
{
 for(unsigned n=0;n<=500;++n){uint32_t v;s->polls++;if(Ace6TreeRead(s,1,off,&v))return Ace6TreeIo;
  if((v&mask)==want)return 0;if(n==500)return Ace6TreeRestore;if(Ace6TreeDelay(s,1))return Ace6TreeIo;
 }return Ace6TreeRestore;
}
static inline int Ace6TreeOpsValid(const Ace6TreeOps *o)
{return o&&o->domain&&o->base&&o->base->read32&&o->base->write32&&o->base->delay_us&&o->thread_ok&&o->gpll_idle&&o->power_on&&o->power_off;}
static inline int Ace6TreeAcquire(Ace6TreeLease *s,const Ace6TreeOps *o,int cx_ready)
{
 if(!s||!Ace6TreeOpsValid(o))return Ace6TreeArgument;
 if(!cx_ready||!o->thread_ok(o->cookie))return Ace6TreePrerequisite;
 if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE))return Ace6TreeClosed;
 uint32_t idle=0;if(!__atomic_compare_exchange_n(&s->phase,&idle,3,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return idle==2?Ace6TreeQuarantine:Ace6TreeBusy;
 s->ops=o;s->domain=0;s->cleaning=s->started=s->dirty=s->borrowed_branches=s->retained_critical=s->parked=s->pending=s->restored=0;
 s->io=(Sm8750GpuPowerIo){s,Ace6TreeRead,Ace6TreeWrite,Ace6TreeDelay};
 int rc=0;uint32_t ahb,cx_reset,gmu_reset,mode,l,alpha;
 if(Ace6TreeRead(s,0,0x71004,&ahb)||!(ahb&1)){rc=Ace6TreePrerequisite;goto done;}
 if(Ace6TreeRead(s,1,0x907c,&cx_reset)||Ace6TreeRead(s,1,0x9314,&gmu_reset)||(cx_reset&1)||(gmu_reset&1)){rc=Ace6TreePrerequisite;goto done;}
 for(unsigned n=0;n<Ace6TreeCount;++n){
  const Ace6TreeField *f=&Ace6TreeFields[n];
  if(Ace6TreeRead(s,f->block,f->offset,&s->before[n])){rc=Ace6TreeIo;goto done;}
  if(f->kind==A6TreeBranch&&(s->before[n]&1))s->borrowed_branches|=1u<<n;
 }
 if((s->before[0]&1)||s->before[1]||(s->before[9]&3)||(s->before[11]&3)||
    (s->before[10]&0x700)||(s->before[12]&0x700)){rc=Ace6TreePrerequisite;goto done;}
 if(Ace6TreeRead(s,0,0,&mode)||Ace6TreeRead(s,0,0x10,&l)||Ace6TreeRead(s,0,0x14,&alpha)||
    !(mode&0x80000000u)||(l&0xffff)!=0x1f||(alpha&0xffff)!=0x4000){rc=Ace6TreePrerequisite;goto done;}
 if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE)){rc=Ace6TreeClosed;goto done;}
 s->domain=o->domain;s->started=1;
 s->on_status=o->power_on(&s->io,&s->on_trace);rc=s->on_status;
 if(!rc&&(Ace6TreeRead(s,1,0,&s->on_pll_mode)||Ace6TreeRead(s,1,4,&s->on_pll_opmode)||
    Ace6TreeRead(s,1,0x931c,&s->on_gmu_cfg)||Ace6TreeRead(s,1,0x93f0,&s->on_hub_cfg)))rc=Ace6TreeIo;
done:
 s->last=rc;__atomic_store_n(&s->phase,s->started?1u:0u,__ATOMIC_RELEASE);return rc;
}
static inline int Ace6TreeRelease(Ace6TreeLease *s,const Ace6TreeOps *o)
{
 if(!s||!Ace6TreeOpsValid(o)||!o->thread_ok(o->cookie))return Ace6TreeArgument;
 uint32_t p=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);if(!p)return 0;if(p==2)return Ace6TreeQuarantine;if(p!=1)return Ace6TreeBusy;
 if(!__atomic_compare_exchange_n(&s->phase,&p,3,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return Ace6TreeBusy;
 if(s->domain!=o->domain||s->ops!=o){__atomic_store_n(&s->phase,1,__ATOMIC_RELEASE);return Ace6TreeArgument;}
 s->cleaning=1;s->parked=s->pending=0;int rc=0;
 s->off_status=o->power_off(&s->io,&s->off_trace);rc=s->off_status;if(rc)goto done;
 if(s->parked!=3||!o->gpll_idle(o->cookie)){rc=Ace6TreeRestore;goto done;}
 /* Sources are stopped only after proven XO latches. Restore the captured
  * cold PLL configuration while in standby; critical enables stay requested. */
 for(unsigned n=2;n<9;++n)if(s->dirty&(1u<<n)){
  const Ace6TreeField *f=&Ace6TreeFields[n];if((rc=Ace6TreeChange(s,1,f->offset,f->mask,s->before[n])))goto done;
 }
 if((rc=Ace6TreeChange(s,1,0,5,s->before[0])))goto done;
 /* Restore and latch the original visible XO configuration, including its
  * hardware-control policy, rather than replaying an unknown running source. */
 for(unsigned k=2;k>0;--k){
  const unsigned cmd_index=k==2?11:9,cfg_index=cmd_index+1;const uint32_t cmd=Ace6TreeFields[cmd_index].offset;
  if((rc=Ace6TreeChange(s,1,cmd,2,2))||(rc=Ace6TreePoll(s,cmd,0x80000000u,0))||
     (rc=Ace6TreeChange(s,1,cmd+4,0x10371f,s->before[cfg_index]))||
     (rc=Ace6TreeChange(s,1,cmd,1,1))||(rc=Ace6TreePoll(s,cmd,1,0))||
     (rc=Ace6TreeChange(s,1,cmd,2,0)))goto done;
 }
 for(unsigned n=0;n<Ace6TreeCount;++n){
  const Ace6TreeField *f=&Ace6TreeFields[n];uint32_t v;
  if(f->kind==A6TreeCritical)continue;
  if(Ace6TreeRead(s,f->block,f->offset,&v)){rc=Ace6TreeIo;goto done;}
  if(((v^s->before[n])&f->mask)){rc=Ace6TreeRestore;goto done;}
  s->restored++;
 }
 s->domain=0;
done:
 s->last=rc;if(rc)s->quarantines++;
 __atomic_store_n(&s->phase,rc?2u:0u,__ATOMIC_RELEASE);return rc;
}
