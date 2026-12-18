/* SPDX-License-Identifier: MIT */
#pragma once
#include "SmmuContextLease.h"
/* Legacy exact-SID layout only. Target slots are chosen from a fresh full
 * scan, never reserved slot 2. Every SMR is published while S2CR is FAULT.
 * Detach restores the original invalid SMR but retains known FAULT S2CR,
 * rather than replaying unowned reset/firmware values. Unmatched SIDs fault. */
enum {Ace6StreamOk,Ace6StreamArgument,Ace6StreamBusy,Ace6StreamPrerequisite,
 Ace6StreamIo,Ace6StreamForeign,Ace6StreamSlots,Ace6StreamMismatch};
typedef struct {
 uint32_t slot,sid,bank,before_smr,before_s2cr,claimed_smr,claimed_s2cr;
 uint32_t live_smr,live_s2cr,fault_s2cr,detached_smr,detached_s2cr;
} Ace6SmmuStream;
typedef struct {
 uint32_t phase,code,step,groups,selected,touched,claimed,routed,faulted,detached;
 uint32_t reads,writes,denied,quarantines,master_checks,armed,planned_offset,planned_value;
 uint32_t last_offset,last_value,expected;
 uint32_t smr[Ace6SmmuReadMax],s2cr[Ace6SmmuReadMax];
 Ace6SmmuStream stream[3];
} Ace6SmmuStreamLease;
typedef struct {void *cookie;int (*idle)(void *);} Ace6StreamMasterOps;
static inline int Ace6StreamCanReturn(const Ace6SmmuStreamLease *s)
{unsigned p=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);return (p==0||p==2)&&!s->armed&&s->touched==s->detached;}
static inline int Ace6StreamPrepareReturn(Ace6SmmuStreamLease *s)
{uint32_t p=0;return (__atomic_compare_exchange_n(&s->phase,&p,2,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)||p==2)&&!s->armed&&s->touched==s->detached;}
static inline int Ace6StreamWriteAllowed(const Ace6SmmuStreamLease *s,uint32_t at,uint32_t v)
{
 if(__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE)!=1||!s->armed||s->planned_offset!=at||s->planned_value!=v)return 0;
 for(unsigned n=0;n<3;++n){const Ace6SmmuStream *x=&s->stream[n];
  if(!(s->selected&(1u<<n))||x->slot==2||x->slot>=s->groups)continue;
  if(at==0x800+4*x->slot)return v==(0x80000000u|x->sid)||(!(x->before_smr&0x80000000u)&&v==x->before_smr);
  if(at==0xc00+4*x->slot)return v==0x20300||v==(0x300|x->bank);
 }return 0;
}
static inline int Ace6StreamRead(const Ace6SmmuContextOps *o,Ace6SmmuStreamLease *s,uint32_t at,uint32_t *v)
{s->last_offset=at;s->reads++;if(o->read32(o->cookie,at,v))return Ace6StreamIo;s->last_value=*v;return 0;}
static inline int Ace6StreamWrite(const Ace6SmmuContextOps *o,Ace6SmmuStreamLease *s,unsigned n,uint32_t at,uint32_t v)
{
 s->planned_offset=at;s->planned_value=v;s->armed=1;s->last_offset=at;
 if(!Ace6StreamWriteAllowed(s,at,v)){s->denied++;s->armed=0;return Ace6StreamArgument;}
 s->touched|=1u<<n;s->writes++;int rc=o->write32(o->cookie,at,v);s->armed=0;return rc?Ace6StreamIo:0;
}
static inline int Ace6StreamExpect(const Ace6SmmuContextOps *o,Ace6SmmuStreamLease *s,uint32_t at,uint32_t mask,uint32_t want,uint32_t *record)
{uint32_t v=0;int rc=Ace6StreamRead(o,s,at,&v);s->expected=want;if(record)*record=v;return rc?rc:((v&mask)==want?0:Ace6StreamMismatch);}
static inline int Ace6StreamIdle(const Ace6StreamMasterOps *m,Ace6SmmuStreamLease *s)
{s->master_checks++;return m->idle(m->cookie)==1?0:Ace6StreamPrerequisite;}
static inline int Ace6StreamScan(const Ace6SmmuContextOps *o,Ace6SmmuStreamLease *s,unsigned kind)
{
 uint32_t id=0,control=0;int rc;
 if((rc=Ace6StreamRead(o,s,0x20,&id))||(rc=Ace6StreamRead(o,s,0,&control)))return rc;
 if((id&255)!=s->groups||(id&0x08000100u)!=0x08000000u||(control&0x407)!=0x406)return Ace6StreamPrerequisite;
 for(unsigned slot=0;slot<s->groups;++slot){uint32_t smr=0,s2cr=0;
  if((rc=Ace6StreamRead(o,s,0x800+4*slot,&smr))||(rc=Ace6StreamRead(o,s,0xc00+4*slot,&s2cr)))return rc;
  unsigned own=3;for(unsigned n=0;n<3;++n)if((s->selected&(1u<<n))&&s->stream[n].slot==slot)own=n;
  if(!kind&&own<3){const Ace6SmmuStream *x=&s->stream[own];if(smr!=x->before_smr||s2cr!=x->before_s2cr||(smr&0x80000000u))return Ace6StreamForeign;}
  if(kind&&own<3){
   const Ace6SmmuStream *x=&s->stream[own];
   const uint32_t match=kind==3?x->before_smr:(0x80000000u|x->sid),route=kind==2?(0x300|x->bank):0x20300;
   if(smr!=match||(s2cr&0x030303ffu)!=route)return Ace6StreamMismatch;
   continue;
  }
  if(!kind){s->smr[slot]=smr;s->s2cr[slot]=s2cr;}
  if(!(smr&0x80000000u))continue;
  const uint32_t sid=smr&0x7fff,mask=(smr>>16)&0x7fff;
  if(!((sid^0u)&~mask)||!((sid^1u)&~mask)||!((sid^5u)&~mask)||
     (((s2cr>>16)&3u)==0&&((s2cr&255u)==0||(s2cr&255u)==2)))return Ace6StreamForeign;
 }return 0;
}
static inline int Ace6StreamChoose(Ace6SmmuStreamLease *s)
{
 const unsigned preferred[]={0,3,1},sid[]={0,1,5},bank[]={0,0,2};
 for(unsigned n=0;n<3;++n){s->stream[n].slot=UINT32_MAX;s->stream[n].sid=sid[n];s->stream[n].bank=bank[n];}
 for(unsigned n=0;n<3;++n)if(preferred[n]<s->groups&&!(s->smr[preferred[n]]&0x80000000u)){s->stream[n].slot=preferred[n];s->selected|=1u<<n;}
 for(unsigned n=0;n<3;++n){
  if(s->selected&(1u<<n))continue;
  for(unsigned slot=0;slot<s->groups;++slot){
   if(slot==2||(s->smr[slot]&0x80000000u))continue;
   unsigned used=0;for(unsigned k=0;k<3;++k)if((s->selected&(1u<<k))&&s->stream[k].slot==slot)used=1;
   if(!used){s->stream[n].slot=slot;s->selected|=1u<<n;break;}
  }if(!(s->selected&(1u<<n)))return Ace6StreamSlots;
 }
 for(unsigned n=0;n<3;++n){Ace6SmmuStream *x=&s->stream[n];x->before_smr=s->smr[x->slot];x->before_s2cr=s->s2cr[x->slot];}
 return 0;
}
static inline int Ace6StreamRunWithBody(const Ace6SmmuContextOps *o,const Ace6StreamMasterOps *m,Ace6SmmuStreamLease *s,Ace6SmmuContextLease *c,const Ace6SmmuReadReport *r,int (*body)(void *),void *cookie)
{
 if(!o||!o->thread||!o->read32||!o->write32||!m||!m->idle||!s||!c||!r||!r->layout||r->groups>=Ace6SmmuReadMax||!o->thread(o->cookie)||c->phase!=1||c->prepared!=3||c->enabled!=3||c->completed!=3)return Ace6StreamArgument;
 uint32_t p=0;if(!__atomic_compare_exchange_n(&s->phase,&p,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return Ace6StreamBusy;
 s->groups=r->groups;s->step=1;int rc;
 if((r->idr0&0x100)||((r->idr0>>9)&15)<3){rc=Ace6StreamPrerequisite;goto failed;}
 if((rc=Ace6StreamIdle(m,s))||(rc=Ace6StreamScan(o,s,0))||(rc=Ace6StreamChoose(s)))goto failed;
 s->step=2;if((rc=Ace6StreamIdle(m,s))||(rc=Ace6StreamScan(o,s,0)))goto failed;
 for(unsigned n=0;n<3;++n){Ace6SmmuStream *x=&s->stream[n];
  s->step=10+n;
  if((rc=Ace6StreamWrite(o,s,n,0xc00+4*x->slot,0x20300))||
     (rc=Ace6StreamExpect(o,s,0xc00+4*x->slot,0x030303ff,0x20300,&x->claimed_s2cr))||
     (rc=Ace6StreamWrite(o,s,n,0x800+4*x->slot,0x80000000u|x->sid))||
     (rc=Ace6StreamExpect(o,s,0x800+4*x->slot,UINT32_MAX,0x80000000u|x->sid,&x->claimed_smr)))goto failed;
  s->claimed|=1u<<n;
 }
 s->step=20;if((rc=Ace6StreamIdle(m,s))||(rc=Ace6StreamScan(o,s,1)))goto failed;
 if(Ace6ContextImage(o,c,0,1)||Ace6ContextImage(o,c,1,1)){rc=Ace6StreamMismatch;goto failed;}
 for(unsigned n=0;n<3;++n){Ace6SmmuStream *x=&s->stream[n];s->step=21+n;
  if((rc=Ace6StreamWrite(o,s,n,0xc00+4*x->slot,0x300|x->bank))||
     (rc=Ace6StreamExpect(o,s,0xc00+4*x->slot,0x030303ff,0x300|x->bank,&x->live_s2cr))||
     (rc=Ace6StreamExpect(o,s,0x800+4*x->slot,UINT32_MAX,0x80000000u|x->sid,&x->live_smr)))goto failed;
  s->routed|=1u<<n;
 }
 s->step=30;if((rc=Ace6StreamIdle(m,s))||(rc=Ace6StreamScan(o,s,2)))goto failed;
 if(body){if(body(cookie)){rc=Ace6StreamPrerequisite;goto failed;}if((rc=Ace6StreamIdle(m,s)))goto failed;}
 for(unsigned n=0;n<3;++n){Ace6SmmuStream *x=&s->stream[n];s->step=31+n;
  if((rc=Ace6StreamWrite(o,s,n,0xc00+4*x->slot,0x20300))||
     (rc=Ace6StreamExpect(o,s,0xc00+4*x->slot,0x030303ff,0x20300,&x->fault_s2cr)))goto failed;
  s->faulted|=1u<<n;
 }
 s->step=40;if((rc=Ace6StreamIdle(m,s))||(rc=Ace6StreamScan(o,s,1)))goto failed;
 for(unsigned n=0;n<3;++n){Ace6SmmuStream *x=&s->stream[n];s->step=41+n;
  if((rc=Ace6StreamWrite(o,s,n,0x800+4*x->slot,x->before_smr))||
     (rc=Ace6StreamExpect(o,s,0x800+4*x->slot,UINT32_MAX,x->before_smr,&x->detached_smr))||
     (rc=Ace6StreamExpect(o,s,0xc00+4*x->slot,0x030303ff,0x20300,&x->detached_s2cr)))goto failed;
  s->detached|=1u<<n;
 }
 s->step=50;if((rc=Ace6StreamIdle(m,s))||(rc=Ace6StreamScan(o,s,3)))goto failed;
 s->step=60;s->code=0;__atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return 0;
failed:
 s->code=rc;s->armed=0;
 if(s->touched){s->quarantines++;__atomic_store_n(&s->phase,4,__ATOMIC_RELEASE);}
 else __atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return rc;
}
static inline int Ace6StreamRun(const Ace6SmmuContextOps *o,const Ace6StreamMasterOps *m,Ace6SmmuStreamLease *s,Ace6SmmuContextLease *c,const Ace6SmmuReadReport *r)
{return Ace6StreamRunWithBody(o,m,s,c,r,NULL,NULL);}
