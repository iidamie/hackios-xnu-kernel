// SPDX-License-Identifier: MIT
#pragma once
#include "NativeClientSession.h"
#include "LeasedCommandRoute.h"
#include "StandardSessionContract.h"
// Bounded, opt-in admission diagnostic on the existing VM worker. Own storage
// and sessions persist on failure. Optional kernel-bound queues exercise real
// GPU writes; no CPU user view or host-authored submission is used.
class Ace6ClientAdmissionProbe final {
 Ace6ClientCommandWindowPool pool_;
 Ace6ClientCommandWindowPool::Slot slots_[2]{};
 Ace6ClientCommandWindowPool::Lease leases_[2]{};
 Ace6NativeClientSession sessions_[2];
 Ace6AutomaticSubmission queues_[2];
 Ace6ClientCommandWindow windows_[2]{};
 uint64_t commands_[2]{},targets_[2]{};
 uint32_t expected_[2]{},fences_[3]{};
 unsigned gpu_jobs_=0,stage_=0;
 bool passed_=false;
 NativeAdrenoMemory *memory(unsigned n,uint64_t handle,const Ace6NativeClientEnvironment &env){
  auto &s=sessions_[n];
  if(!env.on_worker||env.on_worker(env.cookie)!=1||!env.command_idle||
   env.command_idle(env.cookie)!=1||s.lost()||s.report_.phase!=Ace6NativeClientSession::Live||
   !pool_.boundTo(leases_[n],s.task_,&s)||queues_[n].outstanding())return nullptr;
  auto *m=s.core_.memoryOf(handle);
  if(!m||m->imported()||m->scanout()||m->quarantined()||!m->mapping()||
   !m->writeCombined()||m->bytes()!=16384||m->backingBytes()!=16384||
   m->deviceReferences()!=1||!s.core_.mapped(handle)||
   s.core_.mappingLeases(s.core_.tokenOf(handle)))return nullptr;
  return m;
 }
 bool verify(unsigned n,const Ace6NativeClientEnvironment &env){
  auto *m=memory(n,targets_[n],env);
  if(!m||m->acquireDeviceWrites(0,m->bytes()))return false;
  const auto *words=static_cast<const volatile uint32_t *>(m->mapping());
  for(unsigned i=0;i<4096;++i)if(words[i]!=(i==1024?expected_[n]:0))return false;
  return true;
 }
 bool write(unsigned n,uint32_t value,void *task,const Ace6NativeClientEnvironment &env,Ace6LeasedCommandRoute *route){
  stage_=10+gpu_jobs_;
  auto *m=memory(n,commands_[n],env);if(!m)return false;
  auto *words=static_cast<uint32_t *>(m->mapping());uint32_t header=0;
  if(AdrenoPM4Type7(0x3d,3,&header)!=AdrenoPM4Success)return false;
  memset(words,0,m->bytes());words[0]=header;
  words[1]=windows_[n].user_start+16384+4096;words[2]=0;words[3]=value;
  if(m->publishForDevice(0,m->bytes(),false,false)||!route->bind(queues_+n))return false;
  NativeAdrenoAbiSubmit request{};NativeAdrenoAbiSubmitReply reply{};
  request.buffer_count=1;request.buffers[0]={commands_[n],windows_[n].user_start,16};
  if(sessions_[n].call(task,NativeAdrenoMethodSubmit,&request,sizeof request,&reply,sizeof reply)||!reply.fence)return false;
  NativeAdrenoAbiWaitFence wait{reply.fence,100000000};
  if(sessions_[n].call(task,NativeAdrenoMethodWaitFence,&wait,sizeof wait,nullptr,0)||
   !route->unbind(queues_+n))return false;
  expected_[n]=value;
  if(!verify(n,env))return false;
  fences_[gpu_jobs_++]=uint32_t(reply.fence);return true;
 }
 bool runGpu(void *task,const Ace6NativeClientEnvironment &base,NativeAdrenoRing *ring,
  Ace6LeasedCommandRoute *route,int (*stopped)(void *)){
  if(!ring||!route||!stopped||!base.command_completed||!base.command_idle)return false;
  auto *vm=base.live_vm(base.cookie);const size_t before=vm->objectCount();
  if(!pool_.configure(slots_,2,Ace6AdmissionStart,Ace6AdmissionEnd))return false;stage_=1;
  for(unsigned n=0;n<2;++n){
   if(!pool_.acquire(task,0x400000,leases_+n)||!pool_.describe(leases_[n],task,windows_+n)||
    queues_[n].prepareClient(vm,base.cookie,base.on_worker,stopped,&pool_,leases_[n],task,base.command_idle))return false;
   auto env=base;env.window_pool=&pool_;env.window_lease=leases_[n];
   env.capture=nullptr;env.scanout=nullptr;env.automatic_queue=queues_+n;
   auto &s=sessions_[n];
   if(s.open(task,env,windows_[n].user_start,windows_[n].bytes,ring))return false;
   NativeAdrenoAbiBoAlloc alloc{16384,12,0};NativeAdrenoAbiBoAllocReply cmd{},target{};
   if(s.call(task,NativeAdrenoMethodBoAlloc,&alloc,sizeof alloc,&cmd,sizeof cmd)||
    s.call(task,NativeAdrenoMethodBoAlloc,&alloc,sizeof alloc,&target,sizeof target))return false;
   commands_[n]=cmd.handle;targets_[n]=target.handle;
   NativeAdrenoAbiBoMap map{cmd.handle,windows_[n].private_start,1,0,2,0};NativeAdrenoAbiBoMapReply reply{};
   if(s.call(task,NativeAdrenoMethodBoMap,&map,sizeof map,&reply,sizeof reply)!=kIOReturnBadArgument)return false;
   map.iova=windows_[1-n].user_start;
   if(n&&s.call(task,NativeAdrenoMethodBoMap,&map,sizeof map,&reply,sizeof reply)!=kIOReturnBadArgument)return false;
   map.iova=windows_[n].user_start;
   if(s.call(task,NativeAdrenoMethodBoMap,&map,sizeof map,&reply,sizeof reply))return false;
   map={target.handle,windows_[n].user_start+16384,3,0,2,0};
   if(s.call(task,NativeAdrenoMethodBoMap,&map,sizeof map,&reply,sizeof reply)||!verify(n,base))return false;
  }
  stage_=2;if(vm->objectCount()!=before+6)return false;
  if(!write(0,0xa6c10001,task,base,route)||!verify(1,base)||
   !write(1,0xb6c20002,task,base,route)||!verify(0,base))return false;
  stage_=20;
  if(sessions_[0].shutdown()||!sessions_[0].canReturn()||!queues_[0].canReturn()||
   !pool_.releaseAfterUnmap(leases_[0],task,true,true)||vm->objectCount()!=before+3)return false;
  NativeAdrenoAbiDeviceInfo live{};
  if(sessions_[1].call(task,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&live,sizeof live)||
   live.va_start!=windows_[1].user_start||!write(1,0xb6c20003,task,base,route))return false;
  stage_=21;
  if(sessions_[1].shutdown()||!sessions_[1].canReturn()||!queues_[1].canReturn()||
   !pool_.releaseAfterUnmap(leases_[1],task,true,true))return false;
  passed_=gpu_jobs_==Ace6StandardSession::AdmissionJobsPerSession&&
   vm->objectCount()==before&&pool_.canReturn()&&route->canReturn()&&
   queues_[0].verified()&&queues_[1].verified()&&queues_[0].submits==1&&queues_[1].submits==2&&
   fences_[1]==fences_[0]+1&&fences_[2]==fences_[1]+1;
  stage_=22;return canReturn();
 }
public:
 unsigned stage()const{return stage_;}unsigned gpuJobs()const{return gpu_jobs_;}
 uint32_t fence(unsigned n)const{return n<gpu_jobs_?fences_[n]:0;}
 bool canReturn()const{return passed_&&pool_.canReturn()&&sessions_[0].canReturn()&&sessions_[1].canReturn()&&queues_[0].canReturn()&&queues_[1].canReturn();}
 bool run(void *task,const Ace6NativeClientEnvironment &base,NativeAdrenoRing *ring=nullptr,
  Ace6LeasedCommandRoute *route=nullptr,int (*stopped)(void *)=nullptr){
  if(!task||!base.on_worker||base.on_worker(base.cookie)!=1||!base.device_info||!base.live_vm)return false;
  auto *vm=base.live_vm(base.cookie);if(!vm||vm->poisoned())return false;
  if(ring||route||stopped)return runGpu(task,base,ring,route,stopped);
  const size_t before=vm->objectCount();
  if(!pool_.configure(slots_,2,Ace6AdmissionStart,Ace6AdmissionEnd))return false;
  Ace6ClientCommandWindow windows[2]{};
  NativeAdrenoAbiDeviceInfo infos[2]{};
  for(unsigned n=0;n<2;++n){
   if(!pool_.acquire(task,0x400000,leases_+n)||!pool_.describe(leases_[n],task,windows+n))return false;
   auto env=base;env.window_pool=&pool_;env.window_lease=leases_[n];
   env.capture=nullptr;env.scanout=nullptr;env.automatic_queue=nullptr;
   auto &s=sessions_[n];
   if(s.open(task,env,windows[n].user_start,windows[n].bytes)||
    s.call(task,NativeAdrenoMethodGetDeviceInfo,nullptr,0,infos+n,sizeof(infos[n]))||
    infos[n].va_start!=windows[n].user_start||infos[n].va_size!=windows[n].bytes)return false;
   NativeAdrenoAbiBoAlloc alloc{16384,12,0};NativeAdrenoAbiBoAllocReply bo{};
   if(s.call(task,NativeAdrenoMethodBoAlloc,&alloc,sizeof alloc,&bo,sizeof bo))return false;
   NativeAdrenoAbiBoMap map{bo.handle,windows[n].private_start,3,0,2,0};NativeAdrenoAbiBoMapReply reply{};
   if(s.call(task,NativeAdrenoMethodBoMap,&map,sizeof map,&reply,sizeof reply)!=kIOReturnBadArgument)return false;
   map.iova=windows[n].user_start;
   if(s.call(task,NativeAdrenoMethodBoMap,&map,sizeof map,&reply,sizeof reply)||reply.iova!=map.iova)return false;
  }
  if(infos[0].va_start==infos[1].va_start||vm->objectCount()!=before+2)return false;
  for(unsigned n=0;n<2;++n){
   if(sessions_[n].shutdown()||!sessions_[n].canReturn()||
    !pool_.releaseAfterUnmap(leases_[n],task,true,true))return false;
   if(n==0){NativeAdrenoAbiDeviceInfo live{};
    if(sessions_[1].call(task,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&live,sizeof live)||
     live.va_start!=infos[1].va_start)return false;
   }
  }
  passed_=vm->objectCount()==before&&pool_.canReturn();return canReturn();
 }
};
