/* SPDX-License-Identifier: MIT */
#ifndef ACE6_LIVE_V4_LEAF_H
#define ACE6_LIVE_V4_LEAF_H
#include <stdint.h>
#include "CoherenceReadPlan.h"
/* Unbound one-shot CB0/ASID1 policy. Only V4's 0x400000 leaf may change.
 * Insert deliberately does not clean the table; remove must clean the
 * touched table page and finish TLBI before any backing can be retired.
 * Every uncertain operation retains ownership. No retry/force-free path. */
enum {Ace6LeafStoreBarrier=1,Ace6LeafCompletionBarrier=2};
typedef struct {
 void *cookie;
 int (*ready)(void *);
 int (*read_pte)(void *,unsigned,uint64_t *);
 int (*cas_pte)(void *,unsigned,uint64_t,uint64_t);
 int (*barrier)(void *,unsigned);
 int (*clean_table)(void *,unsigned,unsigned);
 int (*write32)(void *,uint32_t,uint32_t);
 int (*read32)(void *,uint32_t,uint32_t *);
 uint64_t (*now_us)(void *);
 int (*delay_us)(void *,unsigned);
} Ace6LiveLeafOps;
typedef struct {
 uint32_t phase,step,code,index,reads,stores,barriers,cleans,mmio_writes,polls,syncs;
 uint64_t table_pa,v4_pa,v9_pa,leaf;
} Ace6LiveLeaf;
static inline uint64_t Ace6LiveLeafImage(uint64_t pa,int cached)
{return pa|(UINT64_C(3)<<53)|(cached?0xf87u:0xe83u);}
static inline int Ace6LiveLeafBad(Ace6LiveLeaf *s,unsigned code)
{if(!s->code)s->code=code;s->phase=5;return -1;}
static inline int Ace6LiveLeafCanReturn(const Ace6LiveLeaf *s)
{return (s->phase==0||s->phase==4)&&!s->code;}
static inline int Ace6LiveLeafRead(const Ace6LiveLeafOps *o,Ace6LiveLeaf *s,unsigned index,uint64_t *value)
{if(index>=4096)return Ace6LiveLeafBad(s,1);s->reads++;return o->read_pte(o->cookie,index,value)?Ace6LiveLeafBad(s,2):0;}
static inline int Ace6LiveLeafLocate(const Ace6LiveLeafOps *o,Ace6LiveLeaf *s,int installed)
{
 uint64_t pa=s->table_pa,entry=0;const uint64_t mask=UINT64_C(0x0000000ffffff000);
 for(unsigned level=0;level<2;++level){
  if(pa<s->table_pa||pa-s->table_pa>=32768||(pa&4095))return Ace6LiveLeafBad(s,3);
  const unsigned index=(unsigned)((pa-s->table_pa)/8)+((0x400000u>>(30-9*level))&511);
  if(Ace6LiveLeafRead(o,s,index,&entry))return -1;
  if((entry&~mask)!=3)return Ace6LiveLeafBad(s,3);pa=entry&mask;
 }
 if(pa<s->table_pa||pa-s->table_pa>=32768||(pa&4095))return Ace6LiveLeafBad(s,3);
 s->index=(unsigned)((pa-s->table_pa)/8);
 for(unsigned n=0;n<8;++n){
  if(Ace6LiveLeafRead(o,s,s->index+n,&entry))return -1;
  const uint64_t want=n==0?(installed?s->leaf:0):n==4?Ace6LiveLeafImage(s->v9_pa,1):0;
  if(entry!=want)return Ace6LiveLeafBad(s,4);
 }return 0;
}
static inline int Ace6LiveLeafWriteAllowed(const Ace6LiveLeaf *s,unsigned index,uint64_t before,uint64_t after)
{return index==s->index&&((s->phase==1&&s->step==10&&!before&&after==s->leaf)||
 (s->phase==3&&s->step==20&&before==s->leaf&&!after));}
static inline int Ace6LiveLeafSync(const Ace6LiveLeafOps *o,Ace6LiveLeaf *s,unsigned step)
{
 s->step=step;s->mmio_writes++;if(o->write32(o->cookie,0x20610,1))return Ace6LiveLeafBad(s,5);
 s->step=step+1;s->mmio_writes++;if(o->write32(o->cookie,0x207f0,1))return Ace6LiveLeafBad(s,5);
 s->step=step+2;const uint64_t start=o->now_us(o->cookie);
 for(unsigned n=0;n<1024;++n){uint32_t v=UINT32_MAX;s->polls++;
  if(o->read32(o->cookie,0x207f4,&v)||v==UINT32_MAX)return Ace6LiveLeafBad(s,6);
  if(!(v&1)){s->syncs++;return 0;}
  if(o->now_us(o->cookie)-start>=10000||o->delay_us(o->cookie,n<10?1:16))return Ace6LiveLeafBad(s,7);
 }return Ace6LiveLeafBad(s,7);
}
static inline int Ace6LiveLeafBarrier(const Ace6LiveLeafOps *o,Ace6LiveLeaf *s,unsigned type)
{s->barriers++;return o->barrier(o->cookie,type)?Ace6LiveLeafBad(s,8):0;}
static inline int Ace6LiveLeafBegin(const Ace6LiveLeafOps *o,Ace6LiveLeaf *s,uint64_t table,uint64_t v4,uint64_t v9)
{
 if(!o||!s||s->phase||!o->ready||!o->read_pte||!o->cas_pte||!o->barrier||!o->clean_table||
  !o->write32||!o->read32||!o->now_us||!o->delay_us||!Ace6CoherenceAllocationPair(v4,v9,36)||
  !table||(table&16383)||table>((UINT64_C(1)<<36)-32768)||
  (v4<table+32768&&table<v4+16384)||(v9<table+32768&&table<v9+16384))return -1;
 s->phase=1;s->table_pa=table;s->v4_pa=v4;s->v9_pa=v9;s->leaf=Ace6LiveLeafImage(v4,0);
 if(!o->ready(o->cookie)||Ace6LiveLeafLocate(o,s,0))return Ace6LiveLeafBad(s,9);
 s->step=10;if(!o->ready(o->cookie)||!Ace6LiveLeafWriteAllowed(s,s->index,0,s->leaf))return Ace6LiveLeafBad(s,9);
 s->stores++;if(o->cas_pte(o->cookie,s->index,0,s->leaf))return Ace6LiveLeafBad(s,10);
 s->step=11;if(Ace6LiveLeafBarrier(o,s,Ace6LeafStoreBarrier)||Ace6LiveLeafSync(o,s,12))return -1;
 if(Ace6LiveLeafBarrier(o,s,Ace6LeafCompletionBarrier)||Ace6LiveLeafLocate(o,s,1))return -1;
 s->phase=2;s->step=16;return 0;
}
static inline int Ace6LiveLeafRemove(const Ace6LiveLeafOps *o,Ace6LiveLeaf *s,int cp_and_bus_stopped)
{
 if(!o||!s||s->phase!=2)return -1;
 if(!cp_and_bus_stopped||!o->ready(o->cookie)||Ace6LiveLeafLocate(o,s,1))return Ace6LiveLeafBad(s,11);
 s->phase=3;s->step=20;
 if(!Ace6LiveLeafWriteAllowed(s,s->index,s->leaf,0))return Ace6LiveLeafBad(s,11);
 s->stores++;if(o->cas_pte(o->cookie,s->index,s->leaf,0))return Ace6LiveLeafBad(s,10);
 s->step=21;s->cleans++;if(o->clean_table(o->cookie,(s->index/512)*4096,4096))return Ace6LiveLeafBad(s,12);
 s->step=22;if(Ace6LiveLeafBarrier(o,s,Ace6LeafCompletionBarrier)||Ace6LiveLeafSync(o,s,23)||
  Ace6LiveLeafBarrier(o,s,Ace6LeafCompletionBarrier)||Ace6LiveLeafLocate(o,s,0))return -1;
 s->phase=4;s->step=27;return 0;
}
#endif
