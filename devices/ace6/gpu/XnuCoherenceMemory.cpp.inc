/* SPDX-License-Identifier: MIT */
#include "CoherenceService.h"
#include "NativeLiveV4Leaf.h"
#ifndef ACE6_COHERENCE_HOST
#include <machine/machine_routines.h>
#endif
static Ace6CoherenceSourcePages a6coh_sources;
static Ace6LiveLeaf a6coh_leaf;
static Ace6CoherenceReport a6coh_report;
static Ace6NativeLiveV4Leaf a6coh_binding;
static Ace6CoherenceReadLease a6coh_read;
static const Ace6CoherencePlatform *a6coh_platform;
static unsigned a6coh_closing;
static int a6coh_bad(unsigned code){
 if(!a6coh_report.code)a6coh_report.code=code;
 (void)a6coh_sources.quarantine();a6coh_report.active=hakios_ace6_gpu_coherence_active();
 __atomic_store_n(&a6coh_report.phase,5,__ATOMIC_RELEASE);return -1;
}
extern "C" const Ace6CoherenceReport *hakios_ace6_gpu_coherence_report(void){return &a6coh_report;}
extern "C" unsigned hakios_ace6_gpu_coherence_active(void)
{return (unsigned)a6coh_sources.memory(0).backed()+(unsigned)a6coh_sources.memory(1).backed();}
extern "C" int hakios_ace6_gpu_coherence_enabled(void){return a6coh_report.enabled!=0;}
extern "C" int hakios_ace6_gpu_coherence_enable(void){
 if(a6coh_closing||a6coh_report.phase||a6coh_report.enabled)return -1;a6coh_report.enabled=1;return 0;
}
extern "C" int hakios_ace6_gpu_coherence_can_return(void)
{return (a6coh_report.phase==0||a6coh_report.phase==4)&&a6coh_sources.canReturn()&&Ace6LiveLeafCanReturn(&a6coh_leaf);}
extern "C" int hakios_ace6_gpu_coherence_prepare_return(void){a6coh_closing=1;return hakios_ace6_gpu_coherence_can_return();}
static int a6coh_prepare(){
 if(!a6coh_report.enabled||a6coh_report.phase||a6coh_closing)return -1;
 a6coh_report.phase=1;if(a6coh_sources.prepare())return a6coh_bad(1);
 a6coh_report.v4_pa=a6coh_sources.memory(0).spans()[0].physical;
 a6coh_report.v9_pa=a6coh_sources.memory(1).spans()[0].physical;a6coh_report.active=2;return 0;
}
static int a6coh_at(uintptr_t va,uint64_t *par){
#ifdef ACE6_COHERENCE_HOST
 return ace6_test_coherence_at(va,par);
#else
 const boolean_t enabled=ml_set_interrupts_enabled(FALSE);
 __asm__ volatile("dsb sy\nat s1e1r, %1\nisb\nmrs %0, par_el1":"=r"(*par):"r"(va):"memory");
 (void)ml_set_interrupts_enabled(enabled);return 0;
#endif
}
static int a6coh_audit(const NativeAdrenoMemory &table,const NativeAdrenoMemory &data){
 if(table.bytes()!=32768||table.writeCombined()||table.spanCount()!=1)return a6coh_bad(2);
 a6coh_report.table_pa=table.spans()[0].physical;
 const uint64_t dp=data.spans()[0].physical,db=data.bytes();
 for(unsigned n=0;n<2;++n){const auto &source=a6coh_sources.memory(n);const uint64_t p=source.spans()[0].physical;
  if((p<table.spans()[0].physical+32768&&table.spans()[0].physical<p+16384)||(p<dp+db&&dp<p+16384))return a6coh_bad(2);}
 const NativeAdrenoMemory *objects[3]={&table,&a6coh_sources.memory(0),&a6coh_sources.memory(1)};
 for(const auto *m:objects){for(unsigned off=0;off<m->bytes();off+=4096){
  uint64_t par=0;const unsigned i=a6coh_report.cpu_checked;
  if(i>=16||a6coh_at(reinterpret_cast<uintptr_t>(m->mapping())+off,&par))return a6coh_bad(3);
  a6coh_report.par[i]=par;
  if(!Ace6CoherenceCpuParMatches(par,m->spans()[0].physical+off))return a6coh_bad(3);
  a6coh_report.cpu_checked++;
 }}return a6coh_report.cpu_checked==16?0:a6coh_bad(3);
}
static int a6coh_publish(){
 if(a6coh_report.phase!=1||a6coh_sources.markMapAttempt()||a6coh_sources.fillAndCleanV4())return a6coh_bad(4);
 a6coh_report.phase=2;return 0;
}
extern "C" int hakios_ace6_gpu_coherence_v9_range(uint64_t *pa){
 const auto &m=a6coh_sources.memory(1);
 if(!pa||a6coh_report.phase!=1||a6coh_report.cpu_checked!=16||a6coh_sources.phase()!=1||
  !m.backed()||m.quarantined()||m.writeCombined()||m.deviceReferences()!=1||m.bytes()!=16384||
  m.spanCount()!=1||m.spans()[0].physical!=a6coh_report.v9_pa)return -1;
 *pa=a6coh_report.v9_pa;return 0;
}
static void a6coh_snapshot(){
 a6coh_report.leaf_phase=a6coh_leaf.phase;a6coh_report.leaf_step=a6coh_leaf.step;a6coh_report.leaf_code=a6coh_leaf.code;
 a6coh_report.leaf_stores=a6coh_leaf.stores;a6coh_report.leaf_cleans=a6coh_leaf.cleans;
 a6coh_report.leaf_syncs=a6coh_leaf.syncs;a6coh_report.leaf_polls=a6coh_leaf.polls;
 a6coh_report.leaf_index=a6coh_leaf.index;a6coh_report.leaf_value=a6coh_leaf.leaf;
}
static int a6coh_ready(void *){
 return a6coh_report.phase==2&&a6coh_report.cpu_checked==16&&a6coh_platform&&
  a6coh_platform->ready(a6coh_platform->cookie);
}
extern "C" int hakios_ace6_gpu_coherence_leaf_insert(void){
 if(a6coh_report.phase!=2||a6coh_leaf.phase)return -1;const auto *p=hakios_ace6_gpu_coherence_platform();
 if(!p||!p->ready||!p->read32||!p->write32||!p->now_us||!p->delay_us)return a6coh_bad(5);
 if(hakios_ace6_gpu_cp_memory_coherence_begin())return a6coh_bad(5);
 a6coh_report.operation=1;
 a6coh_platform=p;a6coh_binding.parent={p->cookie,a6coh_ready,nullptr,nullptr,nullptr,nullptr,p->write32,p->read32,p->now_us,p->delay_us};
 const auto ops=Ace6NativeLiveOps(&a6coh_binding);
 const int rc=Ace6LiveLeafBegin(&ops,&a6coh_leaf,a6coh_report.table_pa,a6coh_report.v4_pa,a6coh_report.v9_pa);a6coh_snapshot();
 if(rc||Ace6CoherenceReadBegin(&a6coh_read,1,1,1))return a6coh_bad(6);
 a6coh_report.read_phase=a6coh_read.phase;return 0;
}
extern "C" int hakios_ace6_gpu_coherence_sources_check(void)
{return a6coh_sources.verifyReadSources();}
extern "C" int hakios_ace6_gpu_coherence_leaf_remove(int stopped){
 if(a6coh_report.phase!=2||a6coh_leaf.phase!=2)return -1;a6coh_report.operation=2;
 const auto ops=Ace6NativeLiveOps(&a6coh_binding);const int rc=Ace6LiveLeafRemove(&ops,&a6coh_leaf,stopped);a6coh_snapshot();
 return rc?a6coh_bad(7):0;
}
static int a6coh_release(int masters_quiesced){
 if(a6coh_report.phase==1){if(a6coh_sources.cancelBeforeMap())return a6coh_bad(8);}
 else{
  if(a6coh_report.phase!=2||!masters_quiesced||a6coh_leaf.phase!=4||a6coh_read.phase!=3||
   a6coh_sources.verifyReadSources()||a6coh_sources.finish(1,1,1))return a6coh_bad(8);
  if(Ace6CoherenceReadRetired(&a6coh_read,1,1,1,1))return a6coh_bad(8);
 }
 a6coh_report.read_phase=a6coh_read.phase;
 a6coh_report.padding_checked=a6coh_sources.paddingChecked();a6coh_report.active=0;a6coh_report.phase=4;
 return 0;
}
extern "C" int hakios_ace6_gpu_coherence_observe_v4(unsigned fence,unsigned target,int completed){
 if(a6coh_report.phase!=2||a6coh_leaf.phase!=2||!a6coh_ready(nullptr))return -1;
 const auto *out=static_cast<const volatile uint32_t *>(a6cp_backing.data().mapping())+0x34100/4;
 if(Ace6CoherenceV4Observed(&a6coh_read,out,fence,target,completed,0))return a6coh_bad(9);
 a6coh_report.read_phase=a6coh_read.phase;return 0;
}
extern "C" int hakios_ace6_gpu_coherence_dirty_v9(unsigned round){
 if(a6coh_report.phase!=2||a6coh_read.phase!=2||round!=a6coh_read.rounds||!a6coh_ready(nullptr))return -1;
 if(a6coh_sources.dirtyV9(round))return a6coh_bad(10);return 0;
}
extern "C" int hakios_ace6_gpu_coherence_observe_v9(unsigned round,unsigned fence,unsigned target,int completed){
 if(a6coh_report.phase!=2||a6coh_sources.rounds()!=round+1||!a6coh_ready(nullptr))return -1;
 const auto *out=static_cast<const volatile uint32_t *>(a6cp_backing.data().mapping())+0x34200/4;
 if(Ace6CoherenceV9Observed(&a6coh_read,round,out,fence,target,completed,0))return a6coh_bad(11);
 a6coh_report.rounds=a6coh_read.rounds;a6coh_report.read_phase=a6coh_read.phase;return 0;
}
