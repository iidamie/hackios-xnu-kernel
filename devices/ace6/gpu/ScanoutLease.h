/* SPDX-License-Identifier: MIT */
#ifndef ACE6_SCANOUT_LEASE_H
#define ACE6_SCANOUT_LEASE_H
#include <stdint.h>
#include <stddef.h>

/* Kernel-only ownership of an existing firmware framebuffer. The display's
 * gate serializes these operations with every CPU presenter/helper. A timeout
 * or client death never proves DMA stopped: the lease remains until the GPU
 * owner supplies completion and mapping retirement. No hardware mode setting. */
class Ace6ScanoutLease final {
public:
 struct Mode {uint64_t physical,bytes,mapped_bytes;uint32_t width,height,stride;};
 enum Phase : unsigned {Idle,Owned,InFlight,Complete,Retired,Quarantined};
private:
 Mode mode_{};void *owner_=nullptr;uint64_t sequence_=0,fence_=0;
 Phase phase_=Idle;unsigned imports_=0;
 static bool modeValid(const Mode &m){
  if(!m.physical||(m.physical&16383)||!m.width||!m.height||m.width>16384||m.height>16384||
   uint64_t(m.width)*4>m.stride||(m.stride&3)||m.bytes!=uint64_t(m.stride)*m.height||
   m.bytes>256u*1024u*1024u||m.bytes>UINT64_MAX-16383)return false;
  const uint64_t rounded=(m.bytes+16383)&~uint64_t(16383);
  return m.mapped_bytes==rounded&&m.physical<=UINT64_MAX-rounded;
 }
 bool owns(void *p,uint64_t s)const{return p&&p==owner_&&s&&s==sequence_;}
public:
 Phase phase()const{return phase_;}bool cpuMayWrite()const{return phase_==Idle;}
 uint64_t sequence()const{return sequence_;}uint64_t fence()const{return fence_;}
 unsigned imports()const{return imports_;}const Mode &mode()const{return mode_;}
 bool begin(void *owner,const Mode &mode,uint64_t *sequence){
  if(!owner||!sequence||phase_!=Idle||!modeValid(mode)||sequence_==UINT64_MAX)return false;
  owner_=owner;mode_=mode;fence_=0;imports_=0;phase_=Owned;*sequence=++sequence_;return true;
 }
 bool import(void *owner,uint64_t sequence,uint64_t offset,uint64_t bytes){
  if(!owns(owner,sequence)||(phase_!=Owned&&phase_!=Complete)||!bytes||((offset|bytes)&16383)||
   offset>=mode_.mapped_bytes||bytes>mode_.mapped_bytes-offset||imports_==UINT32_MAX)return false;
  ++imports_;return true;
 }
 bool submit(void *owner,uint64_t sequence,uint64_t fence){
  if(!owns(owner,sequence)||(phase_!=Owned&&phase_!=Complete)||!imports_||!fence||fence<=fence_)return false;
  fence_=fence;phase_=InFlight;return true;
 }
 bool complete(void *owner,uint64_t sequence,uint64_t fence,bool device_idle){
  if(!owns(owner,sequence)||phase_!=InFlight||fence!=fence_||!device_idle)return false;
  phase_=Complete;return true;
 }
 bool unimport(void *owner,uint64_t sequence,bool tlb_retired){
  if(!owns(owner,sequence)||(phase_!=Owned&&phase_!=Complete)||!imports_||!tlb_retired)return false;
  --imports_;return true;
 }
 bool retire(void *owner,uint64_t sequence,bool mappings_revoked,bool device_idle){
  if(!owns(owner,sequence)||(phase_!=Owned&&phase_!=Complete)||imports_||!mappings_revoked||!device_idle)return false;
  phase_=Retired;return true;
 }
 bool restored(void *owner,uint64_t sequence,bool pixels_verified){
  if(!owns(owner,sequence)||phase_!=Retired||!pixels_verified)return false;
  owner_=nullptr;mode_={};phase_=Idle;return true;
 }
 bool quarantine(void *owner,uint64_t sequence){
  if(!owns(owner,sequence)||phase_==Idle)return false;phase_=Quarantined;return true;
 }
};
#endif
