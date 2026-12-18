// SPDX-License-Identifier: MIT
#pragma once
#include "AutomaticSubmission.h"
// VM-worker-only, bounded registration on the shared ring. Only the currently
// registered queue's immutable private snapshot is admitted. The ring guard
// still proves exact framing, hardware RPTR/fence and stop independently.
class Ace6LeasedCommandRoute final {
 NativeAdrenoVm *vm_=nullptr;Ace6AutomaticSubmission *queue_=nullptr;
 void *cookie_=nullptr;int (*owner_)(void *)=nullptr;
 int (*idle_)(void *)=nullptr;int (*ack_)(void *)=nullptr;
 int (*available_)(void *)=nullptr;
 uint32_t last_ack_=0;unsigned completions_=0;bool failed_=false;
 Ace6AutomaticSubmission *waiting_[2]{};unsigned wait_idle_start_[2]{};unsigned count_=0;
 bool fair_=false;unsigned queued_=0,handoffs_=0,deferrals_=0,cancelled_=0;
 unsigned unrouted_idle_deferrals_=0,unrouted_idle_cancellations_=0;
 bool owner()const{return owner_&&owner_(cookie_)==1;}
 bool hardwareAvailable()const{return vm_&&!failed_&&!queue_&&owner()&&idle_(cookie_)==1&&(!available_||available_(cookie_)==1);}
 bool queueWaiter(Ace6AutomaticSubmission *queue){
  for(unsigned n=0;n<count_;++n)if(waiting_[n]==queue)return true;
  if(count_==2)return false;wait_idle_start_[count_]=unrouted_idle_deferrals_;
  waiting_[count_++]=queue;++queued_;return true;
 }
public:
 bool configure(NativeAdrenoVm *vm,void *cookie,int (*owner)(void *),int (*idle)(void *),int (*ack)(void *),int (*available)(void *)=nullptr,bool fair=false){
  if(vm_||!vm||!owner||!idle||!ack||owner(cookie)!=1||idle(cookie)!=1)return false;
  vm_=vm;cookie_=cookie;owner_=owner;idle_=idle;ack_=ack;available_=available;fair_=fair;return true;
 }
 bool active()const{return queue_!=nullptr;}
 unsigned completions()const{return completions_;}
 bool canReturn()const{return !queue_&&!count_&&!failed_;}
 unsigned waiting()const{return count_;}
 unsigned queued()const{return queued_;}unsigned handoffs()const{return handoffs_;}
 unsigned deferrals()const{return deferrals_;}unsigned cancelled()const{return cancelled_;}
 unsigned unroutedIdleDeferrals()const{return unrouted_idle_deferrals_;}
 unsigned unroutedIdleCancellations()const{return unrouted_idle_cancellations_;}
 bool owns(const Ace6AutomaticSubmission *queue)const{return queue&&queue_==queue;}
 bool available()const{return hardwareAvailable()&&!count_;}
 // The legacy Metal queue shares the ring without registering a leased
 // snapshot. It must also yield to queued leases, including the interval
 // after the previous owner acknowledged completion but before FIFO handoff.
 // An unconfigured route preserves the legacy profile's idle/gate checks.
 bool admitsUnrouted(bool hardware_idle,bool gate_available){
  if(!failed_&&!queue_&&count_&&hardware_idle&&gate_available)
   ++unrouted_idle_deferrals_;
  return !failed_&&!queue_&&!count_&&hardware_idle&&gate_available;
 }
 bool cancelWait(Ace6AutomaticSubmission *queue){
  if(!owner()||failed_||!queue)return false;
  for(unsigned n=0;n<count_;++n)if(waiting_[n]==queue){
   // Diagnostic only: this waiter blocked the unrouted Metal path while the
   // hardware and gate were idle, and is now cancelled before any handoff.
   if(hardwareAvailable()&&unrouted_idle_deferrals_>wait_idle_start_[n])++unrouted_idle_cancellations_;
   for(unsigned j=n+1;j<count_;++j){waiting_[j-1]=waiting_[j];wait_idle_start_[j-1]=wait_idle_start_[j];}
   waiting_[--count_]=nullptr;wait_idle_start_[count_]=0;++cancelled_;break;
  }
  return true;
 }
 bool canClose(const Ace6AutomaticSubmission *queue)const{
  return vm_&&!failed_&&owner()&&idle_(cookie_)==1&&
   (queue_?(queue_==queue||(queue&&queue->ready(vm_)&&!queue->outstanding())):(!available_||available_(cookie_)==1));
 }
 bool bind(Ace6AutomaticSubmission *queue){
  if(!vm_||failed_||!owner()||!queue||!queue->ready(vm_)||queue->outstanding())return false;
  if(fair_){
   if(!hardwareAvailable()||(count_&&waiting_[0]!=queue)){
    if(!queueWaiter(queue))return false;
    if(!queue_&&count_&&waiting_[0]!=queue)++deferrals_;
    return false;
   }
   if(count_){for(unsigned n=1;n<count_;++n){waiting_[n-1]=waiting_[n];wait_idle_start_[n-1]=wait_idle_start_[n];}
    waiting_[--count_]=nullptr;wait_idle_start_[count_]=0;++handoffs_;}
  }else if(!hardwareAvailable())return false;
  queue_=queue;return true;
 }
 bool matches(uint64_t va,size_t bytes)const{
  return !failed_&&owner()&&queue_&&queue_->matches(vm_,va,bytes);
 }
 bool matchesBatch(const uint32_t *payload,unsigned count)const{
  return !failed_&&owner()&&queue_&&queue_->matchesBatch(vm_,payload,count);
 }
 int completed(){
  if(failed_||!owner()||!queue_||!queue_->outstanding()||
   !queue_->fence||queue_->fence<=last_ack_||idle_(cookie_)!=1)return -1;
  if(ack_(cookie_)){failed_=true;return -1;}
  last_ack_=queue_->fence;++completions_;return 0;
 }
 bool unbind(Ace6AutomaticSubmission *queue){
  if(failed_||!owner()||!queue||queue_!=queue||idle_(cookie_)!=1||
   queue->outstanding()||!queue->verified()||(available_&&available_(cookie_)!=1))return false;
  queue_=nullptr;return true;
 }
 // A parser refusal before publication has no completion to acknowledge.
 // Keep any poisoned or possibly published queue registered and retained.
 bool cancel(Ace6AutomaticSubmission *queue){
  if(failed_||!owner()||!queue||queue_!=queue||idle_(cookie_)!=1||
   !queue->ready(vm_)||queue->outstanding()||(available_&&available_(cookie_)!=1))return false;
  queue_=nullptr;return true;
 }
};
