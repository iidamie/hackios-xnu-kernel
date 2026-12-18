/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_CLIENT_SESSION_H
#define ACE6_NATIVE_CLIENT_SESSION_H
#include "NativeVmGeometry.h"
#include "NativeAdrenoUserClient.h"
#include "NativeAdrenoCpuView.h"
#include "FrozenNopIb.h"
#include "TurnipSubmitCapture.h"
#include "NativeClientScanout.h"
#include "ClientDeviceInfo.h"
#include "LeasedCommandRoute.h"
#include <string.h>

/* Private diagnostic boundary, not an accelerator publication API. The IOKit
 * shell must authenticate the opening task, capture it from the kernel and
 * retain the session until canReturn(). Never accept a task pointer from ABI
 * records. All callbacks below are kernel-only. The default open admits no
 * commands. An explicit kernel-owned ring binding admits submit/fence polling;
 * its owner must keep the ring and hardware alive until this session closes. */
struct Ace6NativeClientEnvironment {
 void *cookie;
 NativeAdrenoVm *(*live_vm)(void *);
 int (*on_worker)(void *);
 /* Synchronous, exactly once; returns zero only after callback completion.
  * Nonzero/uncertain delivery quarantines the persistent request and session.
  * The callback/request may not outlive a successful execute(). */
 int (*execute)(void *,void (*)(void *),void *);
 int (*hold_task)(void *,void *);
 void (*drop_task)(void *,void *);
 /* Make/cache an owned native16 descriptor for this token. Ranges are only
  * valid during this callback; no view may outlive the core's CPU lease. */
 IOReturn (*make_view)(void *,void *,uint32_t,const NativeAdrenoPhysicalSpan *,size_t,size_t);
 /* Remove all IOMemoryMaps, then cached descriptors, before answering zero.
  * token==0 means every view; absence of a view is an idempotent success.
  * Failed/uncertain removal must retain the descriptor and its backing. */
 IOReturn (*drop_views)(void *,void *,uint32_t);
 NativeAdrenoRingClock clock;
 int (*command_completed)(void *)=nullptr;
 const NativeAdrenoAbiDeviceInfo *device_info=nullptr;
 Ace6TurnipSubmitCapture *capture=nullptr;
 int (*command_idle)(void *)=nullptr;
 const Ace6NativeClientScanout *scanout=nullptr;
 // Kernel-owned, VM-owner-serialized reservation. Currently memory-only:
 // automatic command routing is bound separately before exposing submission.
 Ace6ClientCommandWindowPool *window_pool=nullptr;
 Ace6ClientCommandWindowPool::Lease window_lease{};
 Ace6AutomaticSubmission *automatic_queue=nullptr;
 Ace6LeasedCommandRoute *automatic_route=nullptr;
 int (*command_available)(void *)=nullptr;
 void (*allocation_failure)(void *,const char *,IOReturn,uint64_t,uint64_t,
                            uint64_t,uint64_t,uint64_t,size_t,size_t)=nullptr;
 size_t object_capacity=NativeAdrenoClientMinObjects;
 bool drain_desktop_fence=false;
};
struct Ace6NativeClientSessionReport {
 uint32_t phase=0,code=0,task_held=0,opens=0,closes=0,calls=0,denied=0;
 uint32_t imports=0,views=0,worker_calls=0;
};
class Ace6NativeClientSession final {
 // The opt-in kernel diagnostic stages only its own unviewed BOs on the VM
 // worker. This grants no external method or userspace memory capability.
 friend class Ace6ClientAdmissionProbe;
 enum {New=0,Opening=1,Live=2,Closing=3,Closed=4,Quarantined=5};
 enum {Open=1,Call=2,View=3,Close=4,BindScanout=5};
 struct Request {
  uint32_t operation=0,selector=0,token=0,entered=0,done=0;
  size_t input_bytes=0,output_bytes=0;IOReturn result=kIOReturnNotReady;
  alignas(uint64_t) unsigned char input[sizeof(NativeAdrenoAbiSubmit)]{},output[128]{};
 } request_;
 Ace6NativeClientEnvironment env_{};
 Ace6NativeScanoutSession scanout_;
 const Ace6NativeClientScanout *scanout_request_=nullptr;
 Ace6NativeClientSessionReport report_{};
 NativeAdrenoUserClient core_;NativeAdrenoRing inert_ring_;NativeAdrenoSubmit inert_submit_;
 NativeAdrenoRing *command_ring_=nullptr;
 Ace6FrozenNopIb *fixed_ib_=nullptr;uint64_t fixed_fence_=0,fixed_source_=0;
 NativeAdrenoAbiSubmit fixed_request_{};
 uint64_t fixed_target_=0;bool fixed_write_verified_=false;
 unsigned fixed_submissions_=0,fixed_verified_count_=0;
 Ace6CaptureMapping capture_maps_[Ace6AutomaticSubmission::MaxTrackedObjects]{};
 NativeAdrenoAbiDeviceInfo device_info_{};bool has_device_info_=false;
 bool window_claimed_=false;
 void *task_=nullptr;NativeAdrenoVm *bound_vm_=nullptr;uint64_t start_=0,bytes_=0;
 mutable uint32_t busy_=0;uint32_t transport_lost_=0;bool core_open_=false,submit_attached_=false,admission_closed_=false;
 bool lost()const{return __atomic_load_n(&transport_lost_,__ATOMIC_ACQUIRE)!=0;}
 bool take()const{uint32_t free=0;return __atomic_compare_exchange_n(&busy_,&free,1,false,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED);}
 void give()const{__atomic_store_n(&busy_,0,__ATOMIC_RELEASE);}
 IOReturn quarantine(uint32_t code){
  if(!report_.code)report_.code=code;report_.phase=Quarantined;
  // A rejected/uncertain executor must never mutate the owner-serialized pool
  // from a producer thread. Its retained claim already prevents window reuse.
  if(window_claimed_&&env_.window_pool&&env_.on_worker&&env_.on_worker(env_.cookie)==1)
   (void)env_.window_pool->quarantine(env_.window_lease,task_);
  return kIOReturnNotReady;
 }
 bool known(uint32_t selector)const{
  switch(selector){case NativeAdrenoMethodQuery:case NativeAdrenoMethodBoAlloc:
   case NativeAdrenoMethodBoImport:case NativeAdrenoMethodBoMap:case NativeAdrenoMethodBoFree:
   case NativeAdrenoMethodBoCpuMap:case NativeAdrenoMethodBoCpuUnmap:return true;
   case NativeAdrenoMethodSubmit:return command_ring_!=nullptr||env_.capture;
   case NativeAdrenoMethodWaitFence:return command_ring_!=nullptr;
   case NativeAdrenoMethodGetDeviceInfo:return has_device_info_;
   case NativeAdrenoMethodSetMetadata:case NativeAdrenoMethodGetMetadata:return has_device_info_;
   default:return false;}
 }
 void logAllocationFailure(const char *stage,IOReturn status,uint64_t bytes){
  if(!env_.allocation_failure)return;
  uint64_t pool=0,other=0,imported=0;core_.usage(&pool,&other,&imported);
  env_.allocation_failure(env_.cookie,stage,status,bytes,bytes_,pool,other,imported,
                          core_.liveObjects(),core_.capacity());
 }
 IOReturn budget(size_t bytes){
  uint64_t pool=0,other=0,imported=0;core_.usage(&pool,&other,&imported);
  if(!bytes||bytes>bytes_||pool>bytes_||other>bytes_-pool||imported>bytes_-pool-other||
   bytes>bytes_-pool-other-imported){
   logAllocationFailure("window",kIOReturnNoResources,bytes);
   return kIOReturnNoResources;
  }
  return kIOReturnSuccess;
 }
 void resetRequest(){memset(&request_,0,sizeof(request_));request_.result=kIOReturnNotReady;}
 bool closeIdle(){
  const uint64_t began=env_.clock.now_us(env_.clock.cookie);uint64_t previous=began;
  // The deadline handles normal clocks; a finite work budget also bounds a
  // broken/stalled clock. No retirement is permitted on either failure.
  for(unsigned polls=0;polls<1000000;++polls){
   const int idle=env_.command_idle(env_.cookie);
   const uint64_t now=env_.clock.now_us(env_.clock.cookie);
   if(now<previous||now-began>=100000||idle<0||idle>1)return false;
   if(idle==1)return true;
   previous=now;
   if(env_.clock.idle&&env_.clock.idle(env_.clock.cookie))return false;
  }
  return false;
 }
 IOReturn finishFixedWrite(){
  if(!fixed_target_)return fixed_write_verified_?kIOReturnSuccess:kIOReturnNotReady;
  IOReturn result=inert_submit_.wait((uint32_t)fixed_fence_,&env_.clock,0);if(result)return result;
  auto *m=core_.memoryOf(fixed_source_);if(!m||m->imported()||m->bytes()!=fixed_ib_->boBytes()||m->backingBytes()!=fixed_ib_->guardBytes()||
   !m->mapping()||core_.mappingLeases(core_.tokenOf(fixed_source_))||m->acquireDeviceWrites(0,m->bytes()))return quarantine(14);
  const auto *p=static_cast<const volatile uint32_t *>(m->mapping());
  for(unsigned n=0;n<fixed_ib_->guardBytes()/4;++n){uint32_t want=n==0?Ace6FrozenNopIb::header():0;
   if(n>=fixed_ib_->targetOffset()/4&&n<fixed_ib_->targetOffset()/4+Ace6FixedWriteWords)want=Ace6FixedWritePattern(n-fixed_ib_->targetOffset()/4);
   if(p[n]!=want)return quarantine(14);}
  if(env_.command_completed&&env_.command_completed(env_.cookie))return quarantine(14);
  if(bound_vm_->retireJobAfterCompletion(fixed_target_))return quarantine(14);
  fixed_target_=0;fixed_write_verified_=true;++fixed_verified_count_;return 0;
 }
 IOReturn waitAutomatic(uint64_t fence,uint64_t timeout){
  const auto status=env_.automatic_queue->wait(inert_submit_,fence,timeout,env_.clock,env_.command_completed,env_.cookie);
  if(!status&&env_.automatic_route&&env_.automatic_route->owns(env_.automatic_queue)&&
   !env_.automatic_queue->outstanding()&&!env_.automatic_route->unbind(env_.automatic_queue))return quarantine(19);
  return status;
 }
 IOReturn pollDesktopFence(bool from_submit){
  auto &fill=*fixed_ib_->fill();
  if(!fill.outstanding())return 0;
  // Use the same owner timeline and cache acquisition as WaitFence. A
  // completed hardware sequence alone cannot release the private image.
  const auto result=fill.wait(inert_submit_,fill.fence,0,env_.clock,env_.command_completed,env_.cookie);
  if(result==kIOReturnTimeout)return kIOReturnBusy;
  if(result||fill.outstanding()||scanout_.completed(env_.command_idle,env_.cookie))return quarantine(22);
  fill.noteDesktopRetirement(from_submit);
  return 0;
 }
 IOReturn callInner(){
  auto &q=request_;
  if(env_.automatic_queue&&q.selector==NativeAdrenoMethodSubmit){
   memcpy(&fixed_request_,q.input,sizeof(fixed_request_));
   const auto &in=fixed_request_;
   // A dependency belongs to this queue, never to a global ring fence. A
   // pending predecessor is retired through the same proof as WaitFence.
   // Timeout or uncertain completion retains the route and every DMA hold.
   if(in.wait_timeout_ns>100000000||(!in.wait_fence&&in.wait_timeout_ns)||
    (in.wait_fence&&!env_.automatic_queue->ownsFence(in.wait_fence)))return kIOReturnUnsupported;
   if(in.wait_fence&&!env_.automatic_queue->fenceCompleted(in.wait_fence)){
    if(!in.buffer_count||in.buffer_count>NativeAdrenoAbiMaxBuffers||in.reserved||in.queue)return kIOReturnUnsupported;
    if(env_.automatic_route&&!env_.automatic_route->owns(env_.automatic_queue))return quarantine(19);
    const auto status=waitAutomatic(in.wait_fence,in.wait_timeout_ns);if(status)return status;
   }
   // An older dependency may already be done while a newer private image is
   // still in flight. Its completion does not make that image reusable.
   if(env_.automatic_queue->outstanding())return kIOReturnBusy;
   // Retirement does not grant a new turn: bind preserves queued peers' FIFO.
   if(env_.automatic_route&&!env_.automatic_route->bind(env_.automatic_queue))return kIOReturnBusy;
   uint32_t fence=0;
   const auto status=env_.automatic_queue->submit(core_,capture_maps_,fixed_request_,inert_submit_,&fence,env_.command_idle,env_.cookie);
   if(status&&env_.automatic_route&&!env_.automatic_queue->outstanding()&&
    !env_.automatic_route->cancel(env_.automatic_queue))return quarantine(19);
   if(!status){NativeAdrenoAbiSubmitReply out{fence};memcpy(q.output,&out,sizeof(out));}
   return status;
  }
  if(env_.capture&&q.selector==NativeAdrenoMethodSubmit){
   memcpy(&fixed_request_,q.input,sizeof(fixed_request_));
   return env_.capture->observe(core_,*bound_vm_,fixed_request_,capture_maps_);
  }
  const bool tracked=env_.capture||env_.automatic_queue||(fixed_ib_&&fixed_ib_->fillMode());
  if(fixed_ib_&&fixed_ib_->fillMode()&&q.selector==NativeAdrenoMethodSubmit){
   if(fixed_ib_->automaticMode()){
    const auto &queue=fixed_ib_->fill()->automatic();
    // A Turnip submit retry can occupy the call lock while its completion
    // thread waits for the next submission to return. Sweep on the VM owner.
    if(!queue.code()&&queue.outstanding()){
     if(!env_.drain_desktop_fence)return kIOReturnBusy;
     const auto status=pollDesktopFence(true);
     if(status)return status;
    }
   }
   if(env_.command_available&&env_.command_available(env_.cookie)!=1)return kIOReturnBusy;
   memcpy(&fixed_request_,q.input,sizeof(fixed_request_));uint32_t fence=0;const auto status=fixed_ib_->fill()->submit(core_,capture_maps_,fixed_request_,inert_submit_,&fence,env_.command_idle,env_.cookie);
   if(!status){if(scanout_.submitted(fence))return quarantine(16);NativeAdrenoAbiSubmitReply out{fence};memcpy(q.output,&out,sizeof(out));}return status;
  }
  uint32_t capture_freed=0;
  if(tracked&&q.selector==NativeAdrenoMethodBoFree){NativeAdrenoAbiBoFree in{};memcpy(&in,q.input,sizeof(in));capture_freed=core_.tokenOf(in.handle);}
  if(fixed_ib_&&q.selector==NativeAdrenoMethodSubmit){
   memcpy(&fixed_request_,q.input,sizeof(fixed_request_));const auto *in=&fixed_request_;
   if(fixed_target_||fixed_submissions_>=fixed_ib_->rounds()||
    (fixed_submissions_&&(!fixed_ib_->repeatMode()||fixed_submissions_!=fixed_verified_count_))||
    in->buffer_count!=1||in->reserved||in->queue||in->wait_fence||in->wait_timeout_ns||
    !fixed_source_||in->buffers[0].handle!=fixed_source_||in->buffers[0].iova!=start_||in->buffers[0].bytes!=8)return kIOReturnBadArgument;
   auto *memory=core_.memoryOf(fixed_source_);
   if(!memory||memory->imported()||!memory->mapping()||!core_.mapped(fixed_source_)||
    !fixed_ib_->matches(bound_vm_,Ace6FrozenNopIb::Iova,fixed_ib_->commandBytes()))return kIOReturnBadArgument;
   const auto *words=static_cast<const volatile uint32_t *>(memory->mapping());
   if(words[0]!=Ace6FrozenNopIb::header()||words[1])return kIOReturnBadArgument;
   if(fixed_ib_->writeMode()){
    const uint32_t token=core_.tokenOf(fixed_source_);uint64_t va=0;size_t bytes=0;unsigned perm=0;
    if(memory->bytes()!=fixed_ib_->boBytes()||memory->backingBytes()!=fixed_ib_->guardBytes()||!memory->writeCombined()||core_.mappingLeases(token)||env_.drop_views(env_.cookie,task_,token))return kIOReturnBadArgument;
    const auto *p=static_cast<const volatile unsigned char *>(memory->mapping());for(unsigned n=8;n<fixed_ib_->guardBytes();++n)if(p[n])return kIOReturnBadArgument;
    const uint64_t target=bound_vm_->handleAt(start_);
    if(!target||bound_vm_->describe(target,&va,&bytes,&perm)||va!=start_||bytes!=fixed_ib_->boBytes()||perm!=3||bound_vm_->holdJob(target))return kIOReturnBadArgument;
    fixed_target_=target;
   }
   const uint32_t before=command_ring_->lastSubmitted();
   NativeAdrenoSubmitBuffer buffer{fixed_ib_->handle(),Ace6FrozenNopIb::Iova,fixed_ib_->commandBytes()};uint32_t fence=0;
   const IOReturn status=inert_submit_.submit(&buffer,1,0,&fence);
   if(!status){fixed_fence_=fence;++fixed_submissions_;if(fixed_target_&&bound_vm_->noteUse(fixed_target_,fence))return quarantine(14);NativeAdrenoAbiSubmitReply out{fence};memcpy(q.output,&out,sizeof(out));}
   else if(fixed_target_){if(inert_submit_.poisoned()||command_ring_->poisoned()||bound_vm_->poisoned()||command_ring_->lastSubmitted()!=before)return quarantine(14);
    if(bound_vm_->retireJobAfterCompletion(fixed_target_))return quarantine(14);fixed_target_=0;}
   return status;
  }
  if(q.selector==NativeAdrenoMethodWaitFence){
   NativeAdrenoAbiWaitFence in{};memcpy(&in,q.input,sizeof(in));
   if(env_.automatic_queue){
    return waitAutomatic(in.fence,in.timeout_ns);
   }
   /* This diagnostic worker only polls. Sleeping completion needs the
    * platform's event/stop ownership before it can be admitted. */
   if(fixed_ib_&&fixed_ib_->fillMode()){
    const auto status=fixed_ib_->fill()->wait(inert_submit_,in.fence,in.timeout_ns,env_.clock,env_.command_completed,env_.cookie);
    if(!status&&!fixed_ib_->fill()->outstanding()&&scanout_.completed(env_.command_idle,env_.cookie))return quarantine(16);
    return status;
   }
   if(in.timeout_ns)return kIOReturnUnsupported;
   if(fixed_ib_){if(!fixed_fence_||in.fence!=fixed_fence_)return kIOReturnBadArgument;
    return fixed_ib_->writeMode()?finishFixedWrite():inert_submit_.wait((uint32_t)fixed_fence_,&env_.clock,0);}
  }
  if(fixed_target_&&q.selector==NativeAdrenoMethodBoCpuMap)return kIOReturnBusy;
  if(fixed_ib_&&!fixed_ib_->fillMode()&&q.selector==NativeAdrenoMethodBoMap){NativeAdrenoAbiBoMap in{};memcpy(&in,q.input,sizeof(in));
   if(in.iova!=start_||(fixed_source_&&fixed_source_!=in.handle))return kIOReturnBadArgument;}
  if(q.selector==NativeAdrenoMethodBoImport){
   NativeAdrenoAbiBoImport in{};NativeAdrenoAbiBoAllocReply out{};memcpy(&in,q.input,sizeof(in));
   if(in.bytes>SIZE_MAX)return kIOReturnBadArgument;
   IOReturn s=budget((size_t)in.bytes);if(!s){
    s=scanout_.overlaps(in)?scanout_.import(core_,*fixed_ib_->fill(),in,task_,&out):core_.importBo(&in,task_,&out);
    if(scanout_.failed())return quarantine(16);
   }
   if(!s){memcpy(q.output,&out,sizeof(out));report_.imports++;}return s;
  }
  if(q.selector==NativeAdrenoMethodBoAlloc){
   NativeAdrenoAbiBoAlloc in{};memcpy(&in,q.input,sizeof(in));
   if(in.bytes>SIZE_MAX)return kIOReturnBadArgument;
   const IOReturn s=budget((size_t)in.bytes);if(s)return s;
  }
  if(q.selector==NativeAdrenoMethodBoCpuUnmap){
   NativeAdrenoAbiBoCpuUnmap in{};memcpy(&in,q.input,sizeof(in));
   if(in.reserved||core_.tokenOf(in.handle)!=in.token||!in.token||!core_.mappingLeases(in.token))return kIOReturnBadArgument;
   if(core_.mappingLeases(in.token)==1){const IOReturn s=env_.drop_views(env_.cookie,task_,in.token);if(s)return quarantine(8);}
  }
  if(q.selector==NativeAdrenoMethodBoFree){
   NativeAdrenoAbiBoFree in{};memcpy(&in,q.input,sizeof(in));const uint32_t token=core_.tokenOf(in.handle);
   if(!token)return kIOReturnBadArgument;if(core_.mappingLeases(token))return kIOReturnBusy;
   const IOReturn s=env_.drop_views(env_.cookie,task_,token);if(s)return quarantine(9);
   if(scanout_.target(in.handle)){
    if(fixed_ib_->fill()->outstanding())return kIOReturnBusy;
    if(scanout_.unbind(*fixed_ib_->fill(),env_.command_idle,env_.cookie))return quarantine(16);
    const auto status=core_.freeBo(&in);if(status||scanout_.released())return quarantine(16);
    if(tracked&&capture_freed&&capture_freed<=env_.object_capacity)capture_maps_[capture_freed-1]={};
    return 0;
   }
  }
  IOReturn s=core_.dispatch(q.selector,q.input,q.input_bytes,q.output,q.output_bytes,&env_.clock);
  if(s&&q.selector==NativeAdrenoMethodBoAlloc&&env_.allocation_failure){
   NativeAdrenoAbiBoAlloc in{};memcpy(&in,q.input,sizeof(in));
   const bool slots_full=s==kIOReturnNoResources&&core_.liveObjects()==core_.capacity();
   logAllocationFailure(slots_full?"object-slots":"backing",s,in.bytes);
  }
  if(!s&&tracked&&q.selector==NativeAdrenoMethodBoMap){NativeAdrenoAbiBoMap in{};memcpy(&in,q.input,sizeof(in));
   const unsigned token=core_.tokenOf(in.handle);auto *m=core_.memoryOf(in.handle);
   if(!token||token>env_.object_capacity||!m)return quarantine(15);
   capture_maps_[token-1]={in.handle,in.iova,m->bytes()};}
  if(!s&&capture_freed&&capture_freed<=env_.object_capacity)capture_maps_[capture_freed-1]={};
  if(!s&&fixed_ib_&&!fixed_ib_->fillMode()&&q.selector==NativeAdrenoMethodBoMap){NativeAdrenoAbiBoMap in{};memcpy(&in,q.input,sizeof(in));fixed_source_=in.handle;}
  if(!s&&fixed_ib_&&!fixed_ib_->fillMode()&&q.selector==NativeAdrenoMethodBoFree){NativeAdrenoAbiBoFree in{};memcpy(&in,q.input,sizeof(in));if(in.handle==fixed_source_)fixed_source_=0;}
  if(!s&&q.selector==NativeAdrenoMethodQuery){NativeAdrenoAbiParams out{};memcpy(&out,q.output,sizeof(out));
   out.max_bo_bytes=bytes_;memcpy(q.output,&out,sizeof(out));}
  return s;
 }
 static void worker(void *p){static_cast<Ace6NativeClientSession *>(p)->work();}
 void work(){
  auto &q=request_;
  uint32_t fresh=0;
  if(lost()||!__atomic_compare_exchange_n(&q.entered,&fresh,1,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)){
   __atomic_store_n(&transport_lost_,1,__ATOMIC_RELEASE);return;}
  report_.worker_calls++;
  if(!env_.on_worker(env_.cookie)){q.result=quarantine(2);__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;}
  NativeAdrenoVm *vm=env_.live_vm(env_.cookie);
  if(!vm||vm->poisoned()||(bound_vm_&&vm!=bound_vm_)){q.result=quarantine(3);__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;}
  if(q.operation==Open)bound_vm_=vm;
  if(env_.window_pool&&q.operation!=Open&&q.operation!=Close){
   NativeAdrenoAbiDeviceInfo current{};
   if(!window_claimed_||!Ace6ClientDeviceInfo(device_info_,*env_.window_pool,env_.window_lease,task_,this,&current)||
    current.va_start!=start_||current.va_size!=bytes_){
    q.result=kIOReturnNotReady;__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;
   }
  }
  if(q.operation==Open){
   if(env_.window_pool){
    auto &pool=*env_.window_pool;
    if(env_.automatic_queue&&!env_.automatic_queue->boundClient(vm,&pool,env_.window_lease,task_)){
     q.result=kIOReturnNotReady;__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;
    }
    if(!pool.claimClient(env_.window_lease,task_,this)){
     q.result=kIOReturnNotReady;__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;
    }
    window_claimed_=true;
    if(!Ace6ClientDeviceInfo(device_info_,pool,env_.window_lease,task_,this,&device_info_)||
     device_info_.va_start!=start_||device_info_.va_size!=bytes_){
     if(!pool.unclaimAfterUnmap(env_.window_lease,task_,this,true,true))q.result=quarantine(17);
     else{window_claimed_=false;q.result=kIOReturnBadArgument;}
     __atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;
    }
   }
   if(fixed_ib_&&!fixed_ib_->ready(vm)){q.result=kIOReturnNotReady;__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;}
   NativeAdrenoRing *ring=command_ring_?command_ring_:&inert_ring_;
   q.result=inert_submit_.attach(vm,ring);
   if(!q.result){submit_attached_=true;q.result=core_.open(NativeAdrenoAbiVersion,vm,&inert_submit_,ring,39,36,env_.object_capacity);}
   if(!q.result){core_open_=true;q.result=core_.setScope(0,start_,bytes_);}
   if(!q.result&&has_device_info_)q.result=core_.attachDeviceInfo(&device_info_);
   if(!q.result&&env_.scanout)q.result=scanout_.attach(core_,env_.scanout,task_);
   if(q.result){
    if(core_open_){if(core_.close())q.result=quarantine(4);else core_open_=false;}
    if(submit_attached_&&!core_open_){if(inert_submit_.detach())q.result=quarantine(4);else submit_attached_=false;}
    if(window_claimed_&&!core_open_&&!submit_attached_&&report_.phase!=Quarantined){
     if(!env_.window_pool->unclaimAfterUnmap(env_.window_lease,task_,this,true,true))q.result=quarantine(17);
     else window_claimed_=false;
    }
   }
  }else if(q.operation==Call){q.result=callInner();
  }else if(q.operation==View){
   NativeAdrenoMemory *m=core_.memoryForToken(q.token);
   const NativeAdrenoPhysicalSpan *spans=nullptr;size_t count=0,bytes=0;
   q.result=Ace6NativeAdrenoCpuView(m,&spans,&count,&bytes)?kIOReturnBadArgument:
    env_.make_view(env_.cookie,task_,q.token,spans,count,bytes);
   if(!q.result)report_.views++;else if(m)q.result=quarantine(13);
  }else if(q.operation==BindScanout){
   q.result=scanout_.attach(core_,scanout_request_,task_);
  }else if(q.operation==Close){
   // The desktop uses the fixed IB's automatic queue, not a leased route.
   // Once admission is sealed the last userspace WaitFence may never arrive.
   // Retire that exact submission before revoking any view. Only a timeout
   // can retry via the bounded stop loop. Keep all holds on any other error.
   if(env_.drain_desktop_fence&&fixed_ib_&&fixed_ib_->automaticMode()&&fixed_ib_->fill()->outstanding()){
    auto &fill=*fixed_ib_->fill();
    const auto status=fill.wait(inert_submit_,fill.fence,100000000,env_.clock,env_.command_completed,env_.cookie);
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
    hakios_tl("ACE6 DESKTOP CLOSE fence=%u status=%x outstanding=%u\n",fill.fence,unsigned(status),unsigned(fill.outstanding()));
#endif
    if(status||fill.outstanding()){
     q.result=status==kIOReturnTimeout?kIOReturnBusy:quarantine(21);
     __atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;
    }
   }
   // The dying task cannot retry a close RPC. Keep the whole queue and all
   // mappings pinned while the VM owner polls real idle for a bounded time.
   if(env_.automatic_route&&env_.automatic_route->owns(env_.automatic_queue)&&env_.automatic_queue->outstanding()){
    if(!closeIdle()){
     q.result=quarantine(20);__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;
    }
   }
   if(env_.automatic_route&&!env_.automatic_route->cancelWait(env_.automatic_queue)){
    q.result=quarantine(19);__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;
   }
   if(env_.automatic_route&&!env_.automatic_route->canClose(env_.automatic_queue)){
    q.result=kIOReturnBusy;__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;
   }
   if(env_.window_pool&&(!window_claimed_||!env_.window_pool->boundTo(env_.window_lease,task_,this)||
    !env_.window_pool->closeAdmission(env_.window_lease,task_))){
    q.result=quarantine(17);__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;
   }
   q.result=env_.automatic_queue?env_.automatic_queue->closeReady(inert_submit_,env_.clock,env_.command_completed,env_.cookie):kIOReturnSuccess;
   if(!q.result&&env_.automatic_route&&env_.automatic_route->owns(env_.automatic_queue)&&
    !env_.automatic_route->unbind(env_.automatic_queue))q.result=quarantine(19);
   if(!q.result)q.result=env_.drop_views(env_.cookie,task_,0);
   if(!q.result&&fixed_ib_&&fixed_ib_->fillMode())q.result=fixed_ib_->fill()->closeReady(inert_submit_,env_.clock,env_.command_completed,env_.cookie);
   if(!q.result&&scanout_.attached()){
    if(scanout_.completed(env_.command_idle,env_.cookie)||scanout_.unbind(*fixed_ib_->fill(),env_.command_idle,env_.cookie))q.result=quarantine(16);
   }
   if(!q.result&&fixed_target_){q.result=finishFixedWrite();if(q.result)q.result=quarantine(14);}
   if(q.result)q.result=quarantine(5);
   else{q.result=core_.releaseAll(&env_.clock,0);
    if(q.result)q.result=quarantine(6);
    else{core_open_=false;
     if(scanout_.attached()&&(scanout_.released()||scanout_.end(1,env_.command_idle,env_.cookie)))q.result=quarantine(16);
     if(!q.result){q.result=inert_submit_.detach();if(q.result)q.result=quarantine(7);else submit_attached_=false;}}}
   if(!q.result&&window_claimed_){
    if(env_.automatic_queue&&env_.automatic_queue->retire())q.result=quarantine(18);
   }
   if(!q.result&&window_claimed_){
    if(!env_.window_pool->unclaimAfterUnmap(env_.window_lease,task_,this,true,true))q.result=quarantine(17);
    else window_claimed_=false;
   }
  }else q.result=quarantine(10);
  if(vm->poisoned())q.result=quarantine(11);__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);
 }
 IOReturn run(){
  const int transport=env_.execute(env_.cookie,worker,this);
  if(transport||lost()||__atomic_load_n(&request_.entered,__ATOMIC_ACQUIRE)!=1||__atomic_load_n(&request_.done,__ATOMIC_ACQUIRE)!=1){
   // A timed-out callback may still run: never touch its non-atomic report,
   // core or request. The publisher retains this whole instance permanently.
   __atomic_store_n(&transport_lost_,1,__ATOMIC_RELEASE);return kIOReturnNotReady;}
  if(report_.phase==Quarantined)return kIOReturnNotReady;
  return request_.result;
 }
 bool authorized(void *task){if(!task||task!=task_){report_.denied++;return false;}return true;}
 IOReturn closeHeld(){
  if(report_.phase!=Live)return kIOReturnNotReady;
  report_.phase=Closing;resetRequest();request_.operation=Close;const IOReturn status=run();
  if(status==kIOReturnBusy&&report_.phase==Closing)report_.phase=Live;
  if(!status&&!lost()){report_.phase=Closed;report_.closes++;env_.drop_task(env_.cookie,task_);task_=nullptr;report_.task_held=0;}
  return status;
 }
public:
 // VM worker only, independent of any userspace WaitFence. A zero-time poll
 // uses the same immutable-image, real ring/gate, idle and cache proofs.
 IOReturn pollDesktopCompletion(){
  if(!env_.on_worker||env_.on_worker(env_.cookie)!=1)return kIOReturnNotPermitted;
  if(!take())return kIOReturnBusy;
  IOReturn status=kIOReturnNotReady;
  if(!lost()&&report_.phase==Live&&!admission_closed_&&env_.drain_desktop_fence&&
     fixed_ib_&&fixed_ib_->automaticMode()&&!env_.automatic_queue&&
     env_.live_vm(env_.cookie)==bound_vm_&&bound_vm_&&!bound_vm_->poisoned())
   status=pollDesktopFence(false);
  give();return status;
 }
 IOReturn pollAutomaticCompletion(){
  if(!env_.on_worker||env_.on_worker(env_.cookie)!=1)return kIOReturnNotPermitted;
  if(!take())return kIOReturnBusy;
  IOReturn status=kIOReturnNotReady;
  if(!lost()&&report_.phase==Live&&!admission_closed_&&env_.automatic_queue){
   status=0;
   if(env_.automatic_queue->outstanding()){
    if(env_.automatic_route&&!env_.automatic_route->owns(env_.automatic_queue))status=quarantine(19);
    else status=waitAutomatic(env_.automatic_queue->fence,0);
   }
  }
  give();return status;
 }
 unsigned fixedWritesVerified()const{if(!take())return 0;if(lost()){give();return 0;}const unsigned count=fixed_verified_count_;give();return count;}
 bool fixedWriteVerified()const{if(!take())return false;if(lost()){give();return false;}const bool ok=fixed_write_verified_;give();return ok;}
 Ace6NativeClientSession()=default;
 Ace6NativeClientSession(const Ace6NativeClientSession&)=delete;
 Ace6NativeClientSession&operator=(const Ace6NativeClientSession&)=delete;
 // A quarantined instance, request and task reference must remain allocated.
 bool transportLost()const{return lost();}
 bool canReturn()const{if(!take())return false;if(lost()){give();return false;}const bool ok=(report_.phase==New||report_.phase==Closed)&&!report_.task_held;give();return ok;}
 /* Close admission permanently before draining the publisher. close() is
  * still admitted; a quarantined session and its request remain allocated. */
 bool seal(){if(!take())return false;if(lost()){give();return false;}admission_closed_=true;if(report_.phase==New)report_.phase=Closed;
  const bool ok=report_.phase==Closed&&!report_.task_held;give();return ok;}
 bool snapshot(Ace6NativeClientSessionReport *out)const{if(!out||!take())return false;if(lost()){give();return false;}*out=report_;give();return true;}
 IOReturn open(void *task,const Ace6NativeClientEnvironment &env,uint64_t start,uint64_t bytes,NativeAdrenoRing *command_ring=nullptr,Ace6FrozenNopIb *fixed_ib=nullptr){
  if(!take())return kIOReturnBusy;
  if(lost()){give();return kIOReturnNotReady;}
  if(report_.phase!=New||admission_closed_){give();return kIOReturnBusy;}
  const bool tracks_automatic_objects=env.automatic_queue||(fixed_ib&&fixed_ib->automaticMode());
  if(env.object_capacity!=NativeAdrenoClientMinObjects&&
   (!tracks_automatic_objects||env.object_capacity!=Ace6AutomaticSubmission::MaxTrackedObjects)){
   give();return kIOReturnBadArgument;
  }
  if((env.automatic_route&&!env.automatic_queue)||(!env.window_pool&&(env.window_lease.pool||env.window_lease.token||env.automatic_queue))||
   (env.window_pool&&(!env.device_info||fixed_ib||env.capture||env.scanout||
    (env.automatic_queue?(!command_ring||!env.command_idle||!env.command_completed):command_ring!=nullptr)||
    env.window_lease.pool!=env.window_pool||!env.window_lease.token||start>UINT32_MAX||bytes>UINT32_MAX||
    ((start|bytes)&16383u)))){give();return kIOReturnBadArgument;}
  if(env.capture&&(command_ring||fixed_ib||!env.device_info)){give();return kIOReturnBadArgument;}
  if(fixed_ib&&!command_ring){give();return kIOReturnBadArgument;}
  if(env.scanout&&(!fixed_ib||!fixed_ib->automaticMode()||env.capture||!env.command_idle||!scanout_.valid(env.scanout,task))){give();return kIOReturnBadArgument;}
  if(fixed_ib&&(fixed_ib->repeatMode()||fixed_ib->fillMode())&&!env.command_completed){give();return kIOReturnBadArgument;}
  if(fixed_ib&&fixed_ib->writeMode()&&start!=0x800000){give();return kIOReturnBadArgument;}
  if(command_ring&&(!command_ring->attached()||command_ring->poisoned())){give();return kIOReturnNotReady;}
  if(!task||!env.live_vm||!env.on_worker||!env.execute||!env.hold_task||!env.drop_task||!env.make_view||!env.drop_views||
   !env.clock.now_us||start<0x800000||!bytes||((start|bytes)&4095)||
   !(env.window_pool||(start<=0x1000000&&bytes<=0x1000000-start)||
    ((!command_ring&&env.device_info&&start==Ace6WideClientStart&&bytes==Ace6WideClientBytes)||
     (command_ring&&fixed_ib&&fixed_ib->automaticMode()&&env.device_info&&start==Ace6WideClientStart&&
      bytes==Ace6WideAutoBytes&&fixed_ib->fill()->privateBytes()==Ace6WideSnapshotBytes)))){give();return kIOReturnBadArgument;}
  if(env.device_info){const auto &info=*env.device_info;
   if(info.reserved||!info.chip_id||info.flags!=NativeAdrenoDeviceClientIova||
    (!env.window_pool&&(info.va_start!=start||info.va_size!=bytes||((info.va_start|info.va_size)&4095)))){give();return kIOReturnBadArgument;}
   device_info_=info;has_device_info_=true;
  }
  env_=env;task_=task;start_=start;bytes_=bytes;command_ring_=command_ring;fixed_ib_=fixed_ib;
  if(env_.hold_task(env_.cookie,task_)){task_=nullptr;give();return kIOReturnNoResources;}
  report_.task_held=1;report_.phase=Opening;resetRequest();request_.operation=Open;
  const IOReturn status=run();
  if(lost()){give();return status;}
  if(!status){report_.phase=Live;report_.opens++;}
  else if(report_.phase!=Quarantined){env_.drop_task(env_.cookie,task_);task_=nullptr;report_.task_held=0;report_.phase=Closed;}
  give();return status;
 }
 IOReturn call(void *task,uint32_t method,const void *input,size_t input_bytes,void *output,size_t output_bytes){
  if(!take())return kIOReturnBusy;
  if(lost()){give();return kIOReturnNotReady;}
  if(!authorized(task)){give();return kIOReturnNotPermitted;}
  if(report_.phase!=Live){give();return kIOReturnNotReady;}
  if(!known(method)){report_.denied++;give();return kIOReturnUnsupported;}
  if(admission_closed_){give();return kIOReturnNotReady;}
  const size_t ni=NativeAdrenoUserClient::inputSize(method),no=NativeAdrenoUserClient::outputSize(method);
  if(input_bytes!=ni||output_bytes!=no||ni>sizeof(request_.input)||no>sizeof(request_.output)||
   (ni&&!input)||(no&&!output)){give();return kIOReturnBadArgument;}
  resetRequest();request_.operation=Call;request_.selector=method;request_.input_bytes=ni;request_.output_bytes=no;
  if(ni)memcpy(request_.input,input,ni);const IOReturn status=run();
  if(lost()){give();return status;}
  if(!status&&no)memcpy(output,request_.output,no);report_.calls++;give();return status;
 }
 IOReturn view(void *task,uint32_t token){
  if(!take())return kIOReturnBusy;if(lost()){give();return kIOReturnNotReady;}if(!authorized(task)){give();return kIOReturnNotPermitted;}
  if(report_.phase!=Live||admission_closed_){give();return kIOReturnNotReady;}
  resetRequest();request_.operation=View;request_.token=token;const IOReturn status=run();give();return status;
 }
 IOReturn bindScanout(void *task,const Ace6NativeClientScanout *display){
  if(!take())return kIOReturnBusy;if(lost()){give();return kIOReturnNotReady;}
  if(!authorized(task)){give();return kIOReturnNotPermitted;}
  if(report_.phase!=Live||admission_closed_||scanout_.attached()||!fixed_ib_||!fixed_ib_->automaticMode()||
   env_.capture||!env_.command_idle||!display){give();return kIOReturnNotReady;}
  scanout_request_=display;resetRequest();request_.operation=BindScanout;const auto status=run();
  if(!lost())scanout_request_=nullptr;give();return status;
 }
 IOReturn close(void *task){
  if(!take())return kIOReturnBusy;if(lost()){give();return kIOReturnNotReady;}if(!authorized(task)){give();return kIOReturnNotPermitted;}
  const IOReturn status=closeHeld();
  give();return status;
 }
 /* Kernel-owned publisher teardown/clientDied path. It does not infer an
  * owner from current_task() and is never a userspace external method. */
 IOReturn shutdown(){
  if(!take())return kIOReturnBusy;if(lost()){give();return kIOReturnNotReady;}admission_closed_=true;
  if(report_.phase==New)report_.phase=Closed;
  const IOReturn status=report_.phase==Closed?kIOReturnSuccess:closeHeld();give();return status;
 }
};
#endif
