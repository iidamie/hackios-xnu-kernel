/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_LIVE_V4_LEAF_H
#define ACE6_NATIVE_LIVE_V4_LEAF_H
#include "NativeAdrenoMemory.h"
#include "CoherenceSourcePages.h"
#include "LiveV4Leaf.h"
/* Native CPU/table side only; no controller binding is installed.
 * Parent ready() must prove this is the live owned CB0/ASID1 root, CPU WB
 * attributes, CP idle, fresh OOB and resident ZAP. It must not clean tables.
 * Leaf removal does NOT unmap V9a or authorize source-owner retirement. */
struct Ace6NativeLiveV4Leaf {
 NativeAdrenoMemory *tables;
 Ace6CoherenceSourcePages *sources;
 Ace6LiveLeaf *lease;
 Ace6LiveLeafOps parent;
};
static inline int Ace6NativeLiveReady(void *cookie)
{
 auto *b=static_cast<Ace6NativeLiveV4Leaf *>(cookie);
 if(!b||!b->tables||!b->sources||!b->lease||!b->parent.ready||!b->parent.read32||
  !b->parent.write32||!b->parent.now_us||!b->parent.delay_us||b->sources->phase()!=2)return 0;
 auto &t=*b->tables;
 if(!t.backed()||!t.mapping()||t.bytes()!=32768||t.backingBytes()!=32768||t.writeCombined()||
  t.quarantined()||t.deviceReferences()!=1||t.spanCount()!=1||t.spans()[0].bytes!=32768||
  t.spans()[0].physical!=b->lease->table_pa)return 0;
 for(unsigned n=0;n<2;++n){const auto &m=b->sources->memory(n);
  if(m.writeCombined()||m.quarantined()||m.deviceReferences()!=1||m.spanCount()!=1||
   m.spans()[0].physical!=(n?b->lease->v9_pa:b->lease->v4_pa))return 0;}
 return b->parent.ready(b->parent.cookie);
}
static inline int Ace6NativeLiveRead(void *cookie,unsigned index,uint64_t *value)
{
 if(!value||index>=4096||!Ace6NativeLiveReady(cookie))return -1;
 auto *b=static_cast<Ace6NativeLiveV4Leaf *>(cookie);
 *value=__atomic_load_n(static_cast<uint64_t *>(b->tables->mapping())+index,__ATOMIC_ACQUIRE);return 0;
}
static inline int Ace6NativeLiveCas(void *cookie,unsigned index,uint64_t before,uint64_t after)
{
 auto *b=static_cast<Ace6NativeLiveV4Leaf *>(cookie);
 if(!Ace6NativeLiveReady(cookie)||!Ace6LiveLeafWriteAllowed(b->lease,index,before,after))return -1;
 return __atomic_compare_exchange_n(static_cast<uint64_t *>(b->tables->mapping())+index,&before,after,false,
  __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)?0:-1;
}
static inline int Ace6NativeLiveBarrier(void *cookie,unsigned type)
{
 if(!Ace6NativeLiveReady(cookie))return -1;
 if(type==Ace6LeafStoreBarrier)NativeAdrenoStoreBarrier();
 else if(type==Ace6LeafCompletionBarrier){
#if defined(__aarch64__)
  __asm__ volatile("dsb sy":::"memory");
#else
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
 }else return -1;return 0;
}
static inline int Ace6NativeLiveClean(void *cookie,unsigned offset,unsigned bytes)
{
 auto *b=static_cast<Ace6NativeLiveV4Leaf *>(cookie);
 if(!Ace6NativeLiveReady(cookie)||b->lease->phase!=3||b->lease->step!=21||
  offset!=(b->lease->index/512)*4096||bytes!=4096||offset>32768-bytes)return -1;
 return b->tables->publishForDevice(offset,bytes,false);
}
static inline int Ace6NativeLiveWrite32(void *cookie,uint32_t offset,uint32_t value)
{
 auto *b=static_cast<Ace6NativeLiveV4Leaf *>(cookie);if(!b||!b->lease)return -1;const auto *s=b->lease;
 if(!Ace6NativeLiveReady(cookie)||!b->parent.write32||value!=1||
  !((offset==0x20610&&((s->phase==1&&s->step==12)||(s->phase==3&&s->step==23)))||
    (offset==0x207f0&&((s->phase==1&&s->step==13)||(s->phase==3&&s->step==24)))))return -1;
 return b->parent.write32(b->parent.cookie,offset,value);
}
static inline int Ace6NativeLiveRead32(void *cookie,uint32_t offset,uint32_t *value)
{
 auto *b=static_cast<Ace6NativeLiveV4Leaf *>(cookie);
 if(!Ace6NativeLiveReady(cookie)||!b->parent.read32||offset!=0x207f4||
  !((b->lease->phase==1&&b->lease->step==14)||(b->lease->phase==3&&b->lease->step==25)))return -1;
 return b->parent.read32(b->parent.cookie,offset,value);
}
static inline uint64_t Ace6NativeLiveNow(void *cookie)
{auto *b=static_cast<Ace6NativeLiveV4Leaf *>(cookie);return b->parent.now_us(b->parent.cookie);}
static inline int Ace6NativeLiveDelay(void *cookie,unsigned us)
{auto *b=static_cast<Ace6NativeLiveV4Leaf *>(cookie);return !Ace6NativeLiveReady(cookie)||!b->parent.delay_us?-1:b->parent.delay_us(b->parent.cookie,us);}
static inline Ace6LiveLeafOps Ace6NativeLiveOps(Ace6NativeLiveV4Leaf *binding)
{
 const Ace6LiveLeafOps ops={binding,Ace6NativeLiveReady,Ace6NativeLiveRead,Ace6NativeLiveCas,Ace6NativeLiveBarrier,
  Ace6NativeLiveClean,Ace6NativeLiveWrite32,Ace6NativeLiveRead32,Ace6NativeLiveNow,Ace6NativeLiveDelay};return ops;
}
#endif
