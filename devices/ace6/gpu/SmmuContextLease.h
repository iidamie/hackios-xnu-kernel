/* SPDX-License-Identifier: MIT */
#pragma once
#include "NativeVmGeometry.h"
#include <stdint.h>
#include <string.h>
#include "ArmSmmu4KContext.h"
#include "SmmuReadSurvey.h"
#include "SmmuContextMemory.h"
/* Isolated cold diagnostic: never writes an SMR, S2CR, global control,
 * ACTLR or fault register. USFCFG must fault unmatched streams, and a fresh
 * complete scan must find no route to either bank or our three master SIDs.
 * Resources stay pinned after ANY uncertain operation following a write. */
enum {Ace6ContextOk,Ace6ContextArgument,Ace6ContextBusy,Ace6ContextPrerequisite,
 Ace6ContextIo,Ace6ContextForeign,Ace6ContextMemory,Ace6ContextTables,
 Ace6ContextMismatch,Ace6ContextTimeout};
typedef struct {
 Ace6SmmuBacking backing;ArmSmmu4KConfig config;ArmSmmu4KResult tables;
 ArmSmmu4KContextImage want,seen;
 uint64_t iova;uint32_t bank,asid,base,fsr,actlr,mismatch,walked,cleared,range_count,native_live;
 ArmSmmu4KRange range[16];
} Ace6SmmuContextBank;
typedef struct {
 uint32_t phase,code,step,last_offset,last_value,expected,reads,writes32,writes64;
 uint32_t polls,syncs,prepared,mutated,enabled,completed,released,denied,quarantines;
 Ace6SmmuContextBank bank[2];
} Ace6SmmuContextLease;
typedef struct {
 void *cookie;uint32_t bytes;
 int (*thread)(void *);int (*read32)(void *,uint32_t,uint32_t *);
 int (*write32)(void *,uint32_t,uint32_t);int (*write64)(void *,uint32_t,uint64_t);
 uint64_t (*now_us)(void *);int (*delay_us)(void *,unsigned);
 int (*prepare)(void *,unsigned,unsigned,Ace6SmmuBacking *);
 int (*publish)(void *,unsigned);int (*release)(void *,unsigned);
 int (*describe)(void *,unsigned,const Ace6SmmuBacking *,ArmSmmu4KRange *,unsigned,unsigned *);
 /* Optional independently pinned owner for an external described range.
  * Positive result authorizes only this exact span, not allocation release. */
 int (*owns_range)(void *,unsigned,const ArmSmmu4KRange *);
 /* 0: fixed diagnostic path; 1: separately owned empty native topology. */
 int (*live_topology)(void *,unsigned,Ace6SmmuContextBank *,const Ace6SmmuReadReport *);
} Ace6SmmuContextOps;
typedef struct {void *cookie;int (*cycle)(void *,const Ace6SmmuContextOps *,Ace6SmmuContextLease *,const Ace6SmmuReadReport *);} Ace6ContextStage;
static inline int Ace6ContextCanReturn(const Ace6SmmuContextLease *s)
{uint32_t p=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);return (p==0||p==2)&&!s->prepared;}
static inline int Ace6ContextPrepareReturn(Ace6SmmuContextLease *s)
{uint32_t p=0;return (__atomic_compare_exchange_n(&s->phase,&p,2,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)||p==2)&&!s->prepared;}
static inline int Ace6ContextRead(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,uint32_t off,uint32_t *v)
{s->last_offset=off;s->reads++;return o->read32(o->cookie,off,v)?Ace6ContextIo:0;}
static inline int Ace6ContextWriteAllowed(const Ace6SmmuContextLease *s,uint32_t off,unsigned width,uint64_t value)
{
 if(__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE)!=1)return 0;
 for(unsigned n=0;n<2;++n){const Ace6SmmuContextBank *b=&s->bank[n];
  if(!(s->prepared&(1u<<n)))continue;
  if(width==4&&off==0x1000+4*b->bank)return value==b->want.cbar;
  if(width==4&&off==0x1800+4*b->bank)return value==b->want.cba2r;
  if(off<b->base||off-b->base>=4096)continue;
  const uint32_t r=off-b->base;
  if(width==8)return (r==0x20&&(value==b->want.ttbr0||value==0))||(r==0x28&&value==0);
  if(width!=4)return 0;
  switch(r){case 0:return value==0||value==b->want.sctlr;
   case 0x10:return value==b->want.tcr2;case 0x30:return value==b->want.tcr;
   case 0x38:return value==b->want.mair0;case 0x3c:return value==0;
   case 0x610:return value==b->asid;case 0x7f0:return value==1;default:return 0;}
 }return 0;
}
static inline int Ace6ContextWrite(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,unsigned n,uint32_t off,unsigned width,uint64_t v)
{
 s->last_offset=off;
 if(!Ace6ContextWriteAllowed(s,off,width,v)){s->denied++;return Ace6ContextArgument;}
 s->mutated|=1u<<n;
 if(width==8){s->writes64++;return o->write64(o->cookie,off,v)?Ace6ContextIo:0;}
 s->writes32++;return o->write32(o->cookie,off,(uint32_t)v)?Ace6ContextIo:0;
}
static inline int Ace6ContextExpect(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,uint32_t off,uint32_t mask,uint32_t want)
{
 uint32_t v=0;int rc=Ace6ContextRead(o,s,off,&v);s->last_value=v;s->expected=want;
 return rc?rc:((v&mask)==want?0:Ace6ContextMismatch);
}
static inline int Ace6ContextRoutesFree(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,const Ace6SmmuReadReport *r)
{
 for(unsigned n=0;n<r->groups;++n){uint32_t smr=0,s2cr=0;int rc;
  if((rc=Ace6ContextRead(o,s,0x800+4*n,&smr))||(rc=Ace6ContextRead(o,s,0xc00+4*n,&s2cr)))return rc;
  if(!(smr&0x80000000u))continue;
  const uint32_t sid=smr&0x7fff,mask=(smr>>16)&0x7fff;
  if(!((sid^0u)&~mask)||!((sid^1u)&~mask)||!((sid^5u)&~mask)||
     ((((s2cr>>16)&3u)==0)&&((s2cr&255u)==0||(s2cr&255u)==2)))return Ace6ContextForeign;
 }return Ace6ContextExpect(o,s,0,0x401,0x400);
}
static inline int Ace6ContextSync(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,unsigned n)
{
 Ace6SmmuContextBank *b=&s->bank[n];int rc;uint32_t v=1;
 if((rc=Ace6ContextWrite(o,s,n,b->base+0x610,4,b->asid))||
    (rc=Ace6ContextWrite(o,s,n,b->base+0x7f0,4,1)))return rc;
 const uint64_t start=o->now_us(o->cookie);
 for(unsigned count=0;count<1024;++count){
  s->polls++;if((rc=Ace6ContextRead(o,s,b->base+0x7f4,&v)))return rc;
  if(!(v&1)){s->syncs++;return 0;}
  if(o->now_us(o->cookie)-start>=10000)return Ace6ContextTimeout;
  if(o->delay_us(o->cookie,count<10?1:16))return Ace6ContextIo;
 }return Ace6ContextTimeout;
}
static inline int Ace6ContextImage(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,unsigned n,unsigned enabled)
{
 Ace6SmmuContextBank *b=&s->bank[n];ArmSmmu4KContextImage *v=&b->seen;uint32_t lo,hi;int rc;
 if((rc=Ace6ContextRead(o,s,0x1000+4*b->bank,&v->cbar))||
    (rc=Ace6ContextRead(o,s,0x1800+4*b->bank,&v->cba2r))||
    (rc=Ace6ContextRead(o,s,b->base,&v->sctlr))||
    (rc=Ace6ContextRead(o,s,b->base+4,&b->actlr))||
    (rc=Ace6ContextRead(o,s,b->base+0x10,&v->tcr2))||
    (rc=Ace6ContextRead(o,s,b->base+0x30,&v->tcr))||
    (rc=Ace6ContextRead(o,s,b->base+0x38,&v->mair0))||
    (rc=Ace6ContextRead(o,s,b->base+0x3c,&v->mair1))||
    (rc=Ace6ContextRead(o,s,b->base+0x58,&b->fsr)))return rc;
 if((rc=Ace6ContextRead(o,s,b->base+0x20,&lo))||(rc=Ace6ContextRead(o,s,b->base+0x24,&hi)))return rc;
 v->ttbr0=(uint64_t)hi<<32|lo;
 if((rc=Ace6ContextRead(o,s,b->base+0x28,&lo))||(rc=Ace6ContextRead(o,s,b->base+0x2c,&hi)))return rc;
 v->ttbr1=(uint64_t)hi<<32|lo;
 const ArmSmmu4KContextImage *w=&b->want;
 b->mismatch=(v->cbar!=w->cbar)|(v->cba2r!=w->cba2r)<<1|(v->tcr!=w->tcr)<<2|
  (((v->tcr2^w->tcr2)&~(v->tcr2&~w->tcr2&0x60u))!=0)<<3|
  (v->mair0!=w->mair0)<<4|(v->mair1!=w->mair1)<<5|
  (v->ttbr0!=w->ttbr0)<<6|(v->ttbr1!=0)<<7|(v->sctlr!=(enabled?w->sctlr:0))<<8;
 /* FSR and ACTLR are raw observations: no status clearing and no value gate. */
 return b->mismatch?Ace6ContextMismatch:0;
}
static inline int Ace6ContextWalk(Ace6SmmuContextBank *b)
{
 const uint64_t mask=UINT64_C(0x0000fffffffff000),limit=UINT64_C(1)<<b->config.output_bits;
 const uint64_t *p=(const uint64_t *)b->backing.tables;
 for(unsigned range=0;range<b->range_count;++range){
 for(uint64_t at=0;at<b->range[range].bytes;at+=4096){uint64_t pa=b->tables.root_physical,va=b->range[range].iova+at,leaf=0;
  for(unsigned level=b->tables.start_level;level<4;++level){
   if(pa<b->backing.table_physical||pa-b->backing.table_physical>=b->backing.table_bytes||pa>=limit)return 0;
   const uint64_t index=(pa-b->backing.table_physical)/8+((va>>(12+9*(3-level)))&511);
   leaf=p[index];if((leaf&3)!=3)return 0;pa=leaf&mask;
  }if(pa!=b->range[range].physical+at)return 0;b->walked++;
 }
 }
 return 1;
}
static inline int Ace6ContextPrepareBank(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,const Ace6SmmuReadReport *r,unsigned n)
{
 Ace6SmmuContextBank *b=&s->bank[n];b->bank=n?2:0;b->asid=b->bank+1;
 b->base=(r->global_pages+b->bank)*4096;b->iova=n?0x4000:0x1000000;
 /* prepare must unwind its own partial allocation on failure. */
 if(o->prepare(o->cookie,n,r->output_bits,&b->backing))return Ace6ContextMemory;
 s->prepared|=1u<<n;
 const Ace6SmmuBacking *m=&b->backing;
 if(!m->tables||!m->data||(m->tables&7)||!m->table_bytes||m->table_bytes>Ace6WideTableBytes||!m->data_bytes||m->data_bytes>1048576||((m->table_bytes|m->data_bytes)&16383)||
    ((m->table_physical|m->data_physical)&16383)||
    m->table_physical>(UINT64_C(1)<<r->output_bits)-m->table_bytes||
    m->data_physical>(UINT64_C(1)<<r->output_bits)-m->data_bytes||
    (m->table_physical<m->data_physical+m->data_bytes&&m->data_physical<m->table_physical+m->table_bytes))return Ace6ContextMemory;
 int native=o->live_topology?o->live_topology(o->cookie,n,b,r):0;
 if(native<0||native>1)return Ace6ContextTables;
 if(native){
  /* Independent root/L2/L3 and padding audit for both native geometries. */
  unsigned l2=0,l3=0;
  if(n||r->output_bits!=36||!Ace6NativeVmGeometry(b->config.leaf_budget,m->table_bytes,&l2,&l3)||m->data_bytes!=0x38000||
   b->config.input_bits!=39||b->config.output_bits!=36||b->config.table_physical!=m->table_physical||
   b->tables.root_physical!=m->table_physical||b->tables.mair!=0xff44||b->tables.table_pages!=1+l2+l3||
   b->tables.leaf_pages||b->tables.start_level!=1||b->tables.upper_region||b->range_count)return Ace6ContextTables;
  const uint64_t *pool=(const uint64_t *)m->tables;
  for(unsigned index=0;index<m->table_bytes/8;++index){uint64_t want=0;
   if(index<l2)want=(m->table_physical+(1+index*513)*4096)|3;
   for(unsigned part=0;part<l2;++part){const unsigned page=1+part*513,children=l3-part*512<512?l3-part*512:512;
    if(index>=page*512&&index-page*512<children)want=(m->table_physical+(page+1+index-page*512)*4096)|3;
   }
   if(pool[index]!=want)return Ace6ContextTables;
  }b->native_live=1;b->iova=0;
 }else{
 if(m->table_bytes>65536)return Ace6ContextMemory;
 b->config=(ArmSmmu4KConfig){39,r->output_bits,m->table_physical,m->data_bytes/4096};
 if(o->describe){if(o->describe(o->cookie,n,m,b->range,16,&b->range_count))return Ace6ContextTables;}
 else {b->range_count=1;b->range[0]=(ArmSmmu4KRange){b->iova,m->data_physical,m->data_bytes,ArmSmmu4KRead|ArmSmmu4KWrite|ArmSmmu4KPrivileged,0,2};}
 if(!b->range_count||b->range_count>16)return Ace6ContextTables;
 for(unsigned k=0;k<b->range_count;++k){const ArmSmmu4KRange *q=&b->range[k];
  if(!q->bytes||((q->physical|q->bytes)&4095)||q->bytes>(UINT64_C(1)<<r->output_bits)||
   q->physical>(UINT64_C(1)<<r->output_bits)-q->bytes||
   (q->physical<m->table_physical+m->table_bytes&&m->table_physical<q->physical+q->bytes))return Ace6ContextTables;
  const int internal=q->physical>=m->data_physical&&q->physical-m->data_physical<=m->data_bytes&&
   q->bytes<=m->data_bytes-(q->physical-m->data_physical);
  if(!internal&&(!o->owns_range||o->owns_range(o->cookie,n,q)!=1))return Ace6ContextTables;
 }
 b->iova=b->range[0].iova;
 if(ArmSmmu4KBuild(&b->config,b->range,b->range_count,(uint64_t *)m->tables,m->table_bytes/4096,&b->tables)||!Ace6ContextWalk(b))return Ace6ContextTables;
 }
 const ArmSmmu4KContextConfig c={&b->config,NULL,&b->tables,NULL,r->idr0,r->idr2,b->asid,0,0,0};
 if(ArmSmmu4KEncodeContext(&c,&b->want))return Ace6ContextTables;
 /* Polled cold profile: no fault IRQ and no upper-region walk. Coherency is
  * unqualified: walks are outer NC and real table memory is cleaned to PoC. */
 b->want.tcr&=~(3u<<30);b->want.ttbr1=0;b->want.sctlr=0x27;b->want.mair0=0xf404ff44;
 return o->publish(o->cookie,n)?Ace6ContextMemory:0;
}
static inline int Ace6ContextProgram(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,unsigned n)
{
 Ace6SmmuContextBank *b=&s->bank[n];int rc;const ArmSmmu4KContextImage *v=&b->want;
 if((rc=Ace6ContextWrite(o,s,n,b->base,4,0))||(rc=Ace6ContextExpect(o,s,b->base,UINT32_MAX,0)))return rc;
 const uint32_t offsets[]={0x1800+4*b->bank,0x1000+4*b->bank,b->base+0x10,b->base+0x30,b->base+0x38,b->base+0x3c};
 const uint32_t values[]={v->cba2r,v->cbar,v->tcr2,v->tcr,v->mair0,v->mair1};
 for(unsigned k=0;k<6;++k)if((rc=Ace6ContextWrite(o,s,n,offsets[k],4,values[k])))return rc;
 if((rc=Ace6ContextWrite(o,s,n,b->base+0x20,8,v->ttbr0))||
    (rc=Ace6ContextWrite(o,s,n,b->base+0x28,8,0))||(rc=Ace6ContextSync(o,s,n))||
    (rc=Ace6ContextImage(o,s,n,0)))return rc;
 if((rc=Ace6ContextWrite(o,s,n,b->base,4,v->sctlr)))return rc;
 s->enabled|=1u<<n;return Ace6ContextImage(o,s,n,1);
}
static inline int Ace6ContextStop(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,unsigned n)
{
 Ace6SmmuContextBank *b=&s->bank[n];int rc;
 if((rc=Ace6ContextImage(o,s,n,1))||
    (rc=Ace6ContextWrite(o,s,n,b->base,4,0))||(rc=Ace6ContextExpect(o,s,b->base,UINT32_MAX,0))||
    (rc=Ace6ContextSync(o,s,n))||(rc=Ace6ContextWrite(o,s,n,b->base+0x20,8,0))||
    (rc=Ace6ContextWrite(o,s,n,b->base+0x28,8,0)))return rc;
 for(unsigned off=0x20;off<=0x2c;off+=4)if((rc=Ace6ContextExpect(o,s,b->base+off,UINT32_MAX,0)))return rc;
 s->enabled&=~(1u<<n);b->cleared=1;return 0;
}
static inline int Ace6ContextRunStages(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,Ace6SmmuReadReport *r,int powered,const Ace6ContextStage *stage)
{
 if(!o||!s||!r||!o->thread||!o->read32||!o->write32||!o->write64||!o->now_us||!o->delay_us||
    !o->prepare||!o->publish||!o->release||o->bytes<0x40000||!o->thread(o->cookie)||!powered||(stage&&!stage->cycle))return Ace6ContextArgument;
 uint32_t phase=0;if(!__atomic_compare_exchange_n(&s->phase,&phase,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return Ace6ContextBusy;
 s->step=1;int rc;
 const Ace6SmmuReadOps rd={o->cookie,o->bytes,o->read32};
 rc=Ace6SmmuReadRun(&rd,r);
 if(rc){rc=Ace6ContextPrerequisite;goto failed;}
 if(r->banks<3||((r->idr1>>16)&255)>0||r->output_bits<36||(stage&&(r->idr0&0x100))){rc=Ace6ContextPrerequisite;goto failed;}
 s->step=2;if((rc=Ace6ContextRoutesFree(o,s,r)))goto failed;
 for(unsigned n=0;n<2;++n){s->step=3+n;if((rc=Ace6ContextPrepareBank(o,s,r,n)))goto failed;}
 /* Four allocations must be disjoint even when a platform callback is wrong. */
 for(unsigned i=0;i<2;++i)for(unsigned j=0;j<2;++j){
  const uint64_t a=i?s->bank[0].backing.data_physical:s->bank[0].backing.table_physical;
  const uint64_t b=j?s->bank[1].backing.data_physical:s->bank[1].backing.table_physical;
  const uint32_t ab=i?s->bank[0].backing.data_bytes:s->bank[0].backing.table_bytes,bb=j?s->bank[1].backing.data_bytes:s->bank[1].backing.table_bytes;
  if(a<b+bb&&b<a+ab){rc=Ace6ContextMemory;goto failed;}
 }
 /* An external owner must not alias the other bank's backing or ranges. */
 for(unsigned i=0;i<2;++i)for(unsigned k=0;k<s->bank[i].range_count;++k){
  const ArmSmmu4KRange *a=&s->bank[i].range[k];const Ace6SmmuContextBank *other=&s->bank[1-i];
  if((a->physical<other->backing.table_physical+other->backing.table_bytes&&
      other->backing.table_physical<a->physical+a->bytes)||
     (a->physical<other->backing.data_physical+other->backing.data_bytes&&
      other->backing.data_physical<a->physical+a->bytes)){rc=Ace6ContextMemory;goto failed;}
  for(unsigned j=0;j<other->range_count;++j){const ArmSmmu4KRange *b=&other->range[j];
   if(a->physical<b->physical+b->bytes&&b->physical<a->physical+a->bytes){rc=Ace6ContextMemory;goto failed;}
  }
 }
 s->step=5;if((rc=Ace6ContextRoutesFree(o,s,r)))goto failed;
 for(unsigned n=0;n<2;++n){s->step=10+n;if((rc=Ace6ContextProgram(o,s,n)))goto failed;s->completed|=1u<<n;}
 if(stage){s->step=19;if((rc=stage->cycle(stage->cookie,o,s,r)))goto failed;}
 s->step=20;if((rc=Ace6ContextRoutesFree(o,s,r)))goto failed;
 for(unsigned n=2;n>0;--n){s->step=21+2-n;if((rc=Ace6ContextStop(o,s,n-1)))goto failed;}
 s->step=24;if((rc=Ace6ContextRoutesFree(o,s,r)))goto failed;
 for(unsigned n=2;n>0;--n){if(o->release(o->cookie,n-1)){rc=Ace6ContextMemory;goto failed;}s->prepared&=~(1u<<(n-1));s->released++;}
 s->step=30;s->code=0;__atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return 0;
failed:
 s->code=rc;
 if(!s->mutated){for(unsigned n=2;n>0;--n)if(s->prepared&(1u<<(n-1))){
   if(o->release(o->cookie,n-1))break;s->prepared&=~(1u<<(n-1));s->released++;
 }}
 if(s->mutated||s->prepared){s->quarantines++;__atomic_store_n(&s->phase,4,__ATOMIC_RELEASE);}
 else __atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);
 return rc;
}
static inline int Ace6ContextRun(const Ace6SmmuContextOps *o,Ace6SmmuContextLease *s,Ace6SmmuReadReport *r,int powered)
{return Ace6ContextRunStages(o,s,r,powered,NULL);}
