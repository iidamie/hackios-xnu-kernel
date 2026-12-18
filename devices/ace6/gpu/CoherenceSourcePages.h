/* SPDX-License-Identifier: MIT */
#ifndef ACE6_COHERENCE_SOURCE_PAGES_H
#define ACE6_COHERENCE_SOURCE_PAGES_H
#include "NativeAdrenoMemory.h"
#include "CoherenceReadPlan.h"
/* Unbound cached-page owner. No MMIO/PTE/TLBI or coherence publication.
 * Mark a mapping attempt BEFORE the first live-table mutation; uncertain
 * mappings cannot use the pre-map cancellation path. V9a writes never clean.
 * Maintenance during retirement happens only after readback evaluation,
 * real stop, unmap and TLBI proof and cannot qualify any earlier readback. */
class Ace6CoherenceSourcePages final {
 NativeAdrenoMemory page_[2];uint32_t phase_=0,held_=0,rounds_=0,v4_clean_=0,padding_=0;
 int bad(){phase_=5;for(auto &p:page_)if(p.backed())p.quarantine();return -1;}
 static uint8_t canary(unsigned which,unsigned offset){return (uint8_t)(0x69u+which*31u+offset*13u+(offset>>8));}
 int release(){
  for(unsigned n=2;n>0;--n){unsigned i=n-1;if(held_&(1u<<i)){if(page_[i].retireAfterQuiescence())return bad();held_&=~(1u<<i);}
   if(page_[i].release())return bad();}
  phase_=4;return 0;
 }
public:
 unsigned phase()const{return phase_;}unsigned rounds()const{return rounds_;}unsigned paddingChecked()const{return padding_;}
 bool canReturn()const{return (phase_==0||phase_==4)&&!page_[0].backed()&&!page_[1].backed();}
 const NativeAdrenoMemory &memory(unsigned n)const{return page_[n<2?n:0];}
 int prepare(){
  if(phase_)return -1;
  for(unsigned n=0;n<2;++n){
   if(page_[n].allocate(16384,36,true,16384)){if(page_[n].backed())return bad();if(release())return -1;return -1;}
   if(!page_[n].mapping()||page_[n].spanCount()!=1||page_[n].backingBytes()!=16384||page_[n].spans()[0].bytes!=16384||page_[n].writeCombined())return bad();
   auto *p=static_cast<uint8_t *>(page_[n].mapping());for(unsigned i=0;i<16384;++i)p[i]=canary(n,i);
  }
  if(!Ace6CoherenceAllocationPair(page_[0].spans()[0].physical,page_[1].spans()[0].physical,36))return bad();
  for(unsigned n=0;n<2;++n){if(page_[n].publishForDevice(0,16384,false)||page_[n].holdForDevice())return bad();held_|=1u<<n;}
  phase_=1;return 0;
 }
 int cancelBeforeMap(){return phase_==1?release():-1;}
 int markMapAttempt(){if(phase_!=1||held_!=3)return -1;phase_=2;return 0;}
 int fillAndCleanV4(){
  if(phase_!=2||v4_clean_)return -1;auto *p=static_cast<uint32_t *>(page_[0].mapping());
  for(unsigned n=0;n<1024;++n)p[n]=n<16?Ace6CoherenceV4Pattern(n):0;
  if(page_[0].publishForDevice(0,4096,false))return bad();v4_clean_=1;return 0;
 }
 int dirtyV9(unsigned round){
  if(phase_!=2||!v4_clean_||round!=rounds_||round>=8)return -1;
  auto *p=static_cast<volatile uint32_t *>(page_[1].mapping());
  for(unsigned line=0;line<64;++line)for(unsigned word=0;word<16;++word)p[line*16+word]=Ace6CoherenceV9Pattern(round,line,word);
  __atomic_thread_fence(__ATOMIC_SEQ_CST);rounds_++;return 0;
 }
 int verifyReadSources()const{
  if(phase_!=2||rounds_!=8||!v4_clean_)return -1;
  const auto *v4=static_cast<const uint32_t *>(page_[0].mapping());
  const auto *v9=static_cast<const uint32_t *>(page_[1].mapping());
  for(unsigned n=0;n<1024;++n)if(v4[n]!=(n<16?Ace6CoherenceV4Pattern(n):0))return -1;
  for(unsigned line=0;line<64;++line)for(unsigned word=0;word<16;++word)
   if(v9[line*16+word]!=Ace6CoherenceV9Pattern(7,line,word))return -1;
  return 0;
 }
 int finish(int halted,int unmapped,int tlb_synced){
  if(phase_!=2)return -1;if(!halted||!unmapped||!tlb_synced||rounds_!=8||!v4_clean_)return bad();
  for(unsigned n=0;n<2;++n){
   // Post-experiment only: commit dirty CPU data, invalidate clean guard
   // lines separately, then verify the original 12 KiB guard region.
   if(page_[n].publishForDevice(0,4096,false)||page_[n].acquireDeviceWrites(4096,12288))return bad();
   const auto *p=static_cast<const uint8_t *>(page_[n].mapping());
   for(unsigned off=4096;off<16384;++off){if(p[off]!=canary(n,off))return bad();padding_++;}
  }return release();
 }
 int quarantine(){return bad();}
};
#endif
