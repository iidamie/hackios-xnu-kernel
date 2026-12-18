// SPDX-License-Identifier: MIT
#pragma once
#include "NativeVmGeometry.h"
#include <stddef.h>
// Kernel-only VA bookkeeping, serialized by the VM owner. This neither maps
// memory nor authenticates tasks. The owner supplies retained task identities,
// idle completion and mapping/view retirement proofs, never ABI-supplied flags.
// Storage capacity and aperture are selected by the owner, not fixed here.
class Ace6ClientCommandWindowPool final {
public:
 struct Lease {const Ace6ClientCommandWindowPool *pool=nullptr;uint64_t token=0;};
 struct Slot {
  Ace6ClientCommandWindow window{};
  const void *owner=nullptr,*client=nullptr;
  uint64_t token=0,job=0,last_job=0;
  enum {Free=0,Live=1,Closing=2,Quarantined=3};
  unsigned state=Free;
 };
private:
 Slot *slots_=nullptr;size_t capacity_=0,live_=0;
 uint32_t start_=0,end_=0;uint64_t next_=1;
 Slot *find(Lease lease,const void *owner)const{
  if(lease.pool!=this||!lease.token||!owner)return nullptr;
  for(size_t i=0;i<capacity_;++i)
   if(slots_[i].state!=Slot::Free&&slots_[i].token==lease.token&&slots_[i].owner==owner)return slots_+i;
  return nullptr;
 }
public:
 Ace6ClientCommandWindowPool()=default;
 Ace6ClientCommandWindowPool(const Ace6ClientCommandWindowPool&)=delete;
 Ace6ClientCommandWindowPool&operator=(const Ace6ClientCommandWindowPool&)=delete;
 bool configure(Slot *storage,size_t capacity,uint32_t start,uint32_t end){
  if(slots_||!storage||!capacity||((start|end)&16383u)||start<Ace6WideClientStart||
    end>Ace6WideVmAperture||uint64_t(start)+32768>end)return false;
  for(size_t i=0;i<capacity;++i){const auto &s=storage[i];
   if(s.state||s.owner||s.client||s.token||s.job||s.last_job||s.window.bytes||s.window.user_start||s.window.private_start)return false;
  }
  slots_=storage;capacity_=capacity;start_=start;end_=end;return true;
 }
 bool acquire(const void *owner,uint32_t bytes,Lease *lease){
  if(!slots_||!owner||!lease||!bytes||(bytes&16383u)||next_==UINT64_MAX)return false;
  size_t free=capacity_;for(size_t i=0;i<capacity_;++i)if(slots_[i].state==Slot::Free){free=i;break;}
  if(free==capacity_)return false;
  uint64_t at=start_,span=uint64_t(bytes)*2;
  for(;;){
   if(at+span>end_)return false;
   bool overlap=false;
   for(size_t i=0;i<capacity_;++i)if(slots_[i].state!=Slot::Free){
    const auto &w=slots_[i].window;const uint64_t last=uint64_t(w.private_start)+w.bytes;
    if(at<last&&uint64_t(w.user_start)<at+span){at=last;overlap=true;break;}
   }
   if(!overlap)break;
  }
  Ace6ClientCommandWindow window{uint32_t(at),bytes,uint32_t(at+bytes)};
  if(!Ace6ClientCommandWindowValid(window))return false;
  auto &s=slots_[free];s.window=window;s.owner=owner;s.token=next_++;s.state=Slot::Live;
  ++live_;*lease={this,s.token};return true;
 }
 bool describe(Lease lease,const void *owner,Ace6ClientCommandWindow *window)const{
  auto *s=find(lease,owner);if(!s||!window)return false;*window=s->window;return true;
 }
 bool admitting(Lease lease,const void *owner)const{auto *s=find(lease,owner);return s&&s->state==Slot::Live;}
 bool usable(Lease lease,const void *owner)const{auto *s=find(lease,owner);return s&&(s->state==Slot::Live||s->state==Slot::Closing);}
 // One retained kernel session may own the client mappings in a lease.
 // Neither a duplicate session nor external retirement may reuse its window.
 bool claimClient(Lease lease,const void *owner,const void *client){
  auto *s=find(lease,owner);if(!s||s->state!=Slot::Live||s->client||s->job||!client)return false;
  s->client=client;return true;
 }
 bool boundTo(Lease lease,const void *owner,const void *client)const{
  auto *s=find(lease,owner);return s&&client&&s->client==client;
 }
 bool unclaimAfterUnmap(Lease lease,const void *owner,const void *client,bool mappings_retired,bool cpu_views_retired){
  auto *s=find(lease,owner);
  if(!s||!client||s->client!=client||!usable(lease,owner)||s->job||!mappings_retired||!cpu_views_retired)return false;
  s->client=nullptr;return true;
 }
 // At most one outstanding submission per client. The shared ring owner
 // serializes actual dispatch; a ticket may not be replayed after completion.
 bool beginUse(Lease lease,const void *owner,uint64_t ticket){
  auto *s=find(lease,owner);if(!s||s->state!=Slot::Live||s->job||!ticket||ticket<=s->last_job)return false;
  s->job=s->last_job=ticket;return true;
 }
 bool completeAfterIdle(Lease lease,const void *owner,uint64_t ticket,bool idle){
  auto *s=find(lease,owner);
  if(!s||s->state==Slot::Quarantined||!ticket||s->job!=ticket||!idle)return false;
  s->job=0;return true;
 }
 bool closeAdmission(Lease lease,const void *owner){
  auto *s=find(lease,owner);if(!s||s->state==Slot::Quarantined)return false;s->state=Slot::Closing;return true;
 }
 bool quarantine(Lease lease,const void *owner){
  auto *s=find(lease,owner);if(!s)return false;s->state=Slot::Quarantined;return true;
 }
 bool releaseAfterUnmap(Lease lease,const void *owner,bool mappings_retired,bool cpu_views_retired){
  auto *s=find(lease,owner);
  if(!s||s->state!=Slot::Closing||s->job||s->client||!mappings_retired||!cpu_views_retired)return false;
  *s=Slot{};--live_;return true;
 }
 size_t live()const{return live_;}
 bool canReturn()const{return slots_&&live_==0;}
};
