// Real IOKit shell, native16 backend, private snapshots and ring guard.
// The software CP follows SMMU tables and executes the emitted MEM_WRITE.
#include "LeasedSubmitRetry.h"
#include "LeasedWorkloadContract.h"
static void leased_retry_controls(){
 NativeAdrenoAbiSubmit request{};NativeAdrenoAbiSubmitReply reply{99};Ace6LeasedSubmitRetryReport report{};
 unsigned calls=0,pauses=0;
 auto busy=[&](const NativeAdrenoAbiSubmit &,NativeAdrenoAbiSubmitReply &out)->IOReturn{++calls;out.fence=99;return kIOReturnBusy;};
 auto pause=[&](){++pauses;return 0;};
 CHECK(Ace6LeasedSubmitWithRetry(request,reply,busy,pause,0,report)==kIOReturnBadArgument&&!calls&&!reply.fence);
 CHECK(Ace6LeasedSubmitWithRetry(request,reply,busy,pause,3,report)==kIOReturnTimeout&&calls==3&&pauses==2&&!reply.fence&&report.busy==3);
 calls=pauses=0;
 CHECK(Ace6LeasedSubmitWithRetry(request,reply,busy,[](){return -1;},3,report)==kIOReturnTimeout&&calls==1&&!reply.fence);
 calls=0;
 CHECK(Ace6LeasedSubmitWithRetry(request,reply,[&](const NativeAdrenoAbiSubmit &,NativeAdrenoAbiSubmitReply &)->IOReturn{++calls;return kIOReturnNotReady;},pause,3,report)==kIOReturnNotReady&&calls==1);
 calls=0;
 CHECK(Ace6LeasedSubmitWithRetry(request,reply,[&](const NativeAdrenoAbiSubmit &,NativeAdrenoAbiSubmitReply &)->IOReturn{++calls;return 0;},pause,3,report)==kIOReturnNotReady&&calls==1&&!reply.fence);
}
static void leased_published_gpu(unsigned kind){
 leased_retry_controls();
 LeasedGpuPeer s;LeasedGpuPeer::active=&s;
 s.kind=kind==1?1:kind==2?3:0;s.start();
 if(kind>=7){
  // The peer is freshly configured; opt in to the same FIFO used on phone.
  // Reconstruct only the empty route before any publication or submission.
  s.route.~Ace6LeasedCommandRoute();new (&s.route) Ace6LeasedCommandRoute;
  CHECK(s.route.configure(s.p.owner.vm(),&s,[](void *v){return int(static_cast<LeasedGpuPeer *>(v)->p.thread);},
   [](void *){return 1;},LeasedGpuPeer::ack,[](void *v){return int(static_cast<LeasedGpuPeer *>(v)->gate.available());},true));
 }
 const auto facts=Ace6WideDeviceInfo();
 Ace6FrozenNopIb standard_ib;Ace6NativeClientSession standard;
 const bool standard_probe=kind>=7&&kind<=9;
 auto standard_status=[&](){
  NativeAdrenoAbiSubmit in{};NativeAdrenoAbiSubmitReply out{};
  return standard.call(s.client.task(),NativeAdrenoMethodSubmit,&in,sizeof in,&out,sizeof out);
 };
 if(standard_probe){
  CHECK(!standard_ib.prepare(s.p.owner.vm(),{&s,[](void *){return 1;},[](void *){return 1;}},
   false,false,false,true,false,false,true));
  auto env=s.client.environment;env.window_pool=nullptr;env.window_lease={};env.device_info=nullptr;
  env.execute=[](void *,void (*fn)(void *),void *arg){fn(arg);return 0;};
  env.command_idle=[](void *){return 1;};env.command_completed=[](void *){return 0;};
  env.command_available=[](void *){
   auto &s=*LeasedGpuPeer::active;return int(s.route.admitsUnrouted(true,s.gate.available()));
  };
  CHECK(!standard.open(s.client.task(),env,0x800000,0x400000,&s.ring,&standard_ib));
  // Invalid commands reach the parser only when admission is available.
  CHECK(standard_status()==kIOReturnUnsupported);
 }
 Ace6NativeClientIokitPlatform platform{&s,[](void *v){return static_cast<LeasedGpuPeer *>(v)->p.owner.vm();},&facts,nullptr,false,&s.route,true,true};
 Ace6NativeClientCommandProofs proofs{&s,[](void *v){return int(!static_cast<LeasedGpuPeer *>(v)->p.stopped);},
  [](void *v){return int(static_cast<LeasedGpuPeer *>(v)->p.stopped);},nullptr,[](void *){return 1;},
  [](void *v){auto &s=*static_cast<LeasedGpuPeer *>(v);return int(!s.route.active()&&s.gate.available());}};
 CHECK(!ace6_native_client_iokit_start_commands(&platform,&s.ring,&proofs));
 IOUserClient *clients[2]{};NativeAdrenoAbiDeviceInfo info[2]{};
 NativeAdrenoAbiBoAllocReply commands[2]{},targets[2]{};
 uint32_t *code[2]{},*data[2]{};NativeAdrenoAbiSubmit requests[2]{};
 for(unsigned n=0;n<2;++n){
  host_task=reinterpret_cast<void *>(uintptr_t(n+2));
  CHECK(!g.service->newUserClient(current_task(),nullptr,ACE6_LEASED_CLIENT_TYPE,nullptr,clients+n));
  CHECK(!invoke(clients[n],15,nullptr,0,info+n,sizeof(info[n])));
  NativeAdrenoAbiBoAlloc alloc{16384,12,0};
  CHECK(!invoke(clients[n],2,alloc,commands[n]));code[n]=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());
  CHECK(!invoke(clients[n],2,alloc,targets[n]));data[n]=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());
  NativeAdrenoAbiBoMap cm{commands[n].handle,info[n].va_start,1,0,2,0},tm{targets[n].handle,info[n].va_start+16384,3,0,2,0};
  NativeAdrenoAbiBoMapReply mapped{};CHECK(!invoke(clients[n],3,cm,mapped)&&!invoke(clients[n],3,tm,mapped));
  CHECK(!AdrenoPM4Type7(0x3d,3,code[n]));code[n][1]=uint32_t(tm.iova);code[n][3]=0xa1670000+n;
  requests[n].buffer_count=1;requests[n].buffers[0]={commands[n].handle,cm.iova,16};
 }
 CHECK(leasedCount()==2&&info[0].va_start!=info[1].va_start);
 host_task=reinterpret_cast<void *>(2);
 NativeAdrenoAbiSubmit invalid{};NativeAdrenoAbiSubmitReply reply{};
 CHECK(invoke(clients[0],5,invalid,reply)==kIOReturnUnsupported&&!s.route.active()&&s.gate.available());
 const auto first=invoke(clients[0],5,requests[0],reply);
 if(kind==2){
  CHECK(first!=0&&s.route.active()&&!s.route.canReturn()&&g.leased_pool.live()==2);
  CHECK(clients[0]->clientClose()!=0&&!ace6_native_client_iokit_can_return());_exit(0);
 }
 CHECK(!first&&reply.fence==2&&s.route.active()&&!s.gate.available());
 if(standard_probe)CHECK(standard_status()==kIOReturnBusy&&standard_ib.fill()->automatic().submits==0);
 if(kind>=12){
  if(kind>=16){
   auto verify=[&](uint32_t value){for(unsigned j=0;j<4096;++j)CHECK(data[1][j]==(j?0:value));};
   uint32_t expected=0;
   for(unsigned round=0;round<Ace6LeasedExitRounds;++round){
    host_task=reinterpret_cast<void *>(3);verify(expected);
    CHECK(invoke(clients[1],5,requests[1],reply)==kIOReturnBusy&&s.route.waiting()==1);
    host_task=reinterpret_cast<void *>(2);
    if(kind==17&&round==2)s.kind=1;
    const auto death=clients[0]->clientDied();
    if(kind==17&&round==2){CHECK(death!=0&&get(&g.lost)&&g.leased_pool.live()==2&&s.route.active());_exit(0);}
    CHECK(!death&&s.route.waiting()==1&&s.route.completions()==2*round+1);clients[0]->release();
    host_task=reinterpret_cast<void *>(3);verify(expected);
    CHECK(invoke(clients[1],5,invalid,reply)==kIOReturnUnsupported&&!s.route.waiting());
    code[1][3]=0xb1730000+round;CHECK(!invoke(clients[1],5,requests[1],reply)&&reply.fence==3+2*round);
    NativeAdrenoAbiWaitFence done{reply.fence,0};CHECK(!invoke(clients[1],6,done));expected=code[1][3];verify(expected);
    if(round+1<Ace6LeasedExitRounds){
     host_task=reinterpret_cast<void *>(2);
     CHECK(!g.service->newUserClient(current_task(),nullptr,ACE6_LEASED_CLIENT_TYPE,nullptr,clients));
     NativeAdrenoAbiDeviceInfo fresh{};CHECK(!invoke(clients[0],15,nullptr,0,&fresh,sizeof fresh)&&fresh.va_start==info[0].va_start);
     NativeAdrenoAbiBoAlloc alloc{16384,12,0};NativeAdrenoAbiBoAllocReply bo[2]{};NativeAdrenoAbiBoMapReply mapped{};
     uint32_t *cmd=nullptr;
     for(unsigned j=0;j<2;++j){CHECK(!invoke(clients[0],2,alloc,bo[j]));auto *p=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());
      for(unsigned k=0;k<4096;++k)CHECK(!p[k]);if(!j)cmd=p;
      NativeAdrenoAbiBoMap map{bo[j].handle,fresh.va_start+16384*j,j?3u:1u,0,2,0};CHECK(!invoke(clients[0],3,map,mapped));}
     CHECK(!AdrenoPM4Type7(0x3d,3,cmd));cmd[1]=uint32_t(fresh.va_start+16384);cmd[3]=0xa1730001+round;
     NativeAdrenoAbiSubmit request{};request.buffer_count=1;request.buffers[0]={bo[0].handle,fresh.va_start,16};
     CHECK(!invoke(clients[0],5,request,reply)&&reply.fence==4+2*round);
    }
   }
   CHECK(!clients[1]->clientClose());clients[1]->release();
   CHECK(g.leased_deaths==4&&g.leased_opens==5&&g.leased_closes==5&&g.leased_submits==8&&g.leased_completed==8&&g.leased_held==g.leased_retired&&s.route.canReturn());
   CHECK(!ace6_native_client_iokit_stop()&&!s.gate.drain()&&!Ace6CpInitStop(&s.control,&s.lease)&&!s.gate.stopped()&&!Ace6CpInitFinish(&s.lease,1,1));
   s.p.stopped=true;CHECK(!ace6_native_client_iokit_commands_stopped()&&!ace6_native_client_iokit_cp_scope_end());
   uint32_t seen=0;CHECK(s.ring.wait(9,nullptr,0,&seen)==NativeAdrenoRingFenceComplete&&!s.ring.detach());
   CHECK(!s.p.owner.detachAfterStop());s.p.clearRoots();CHECK(!s.gate.retire()&&!s.p.owner.retireAfterRootsCleared());s.p.release();return;
  }
  if(kind==13)s.kind=1;
  const auto death=clients[0]->clientDied();
  if(kind==13){CHECK(death!=0&&get(&g.lost)&&g.leased_pool.live()==2&&!s.route.canReturn());_exit(0);}
  CHECK(!death&&g.leased_deaths==1&&g.leased_completed==1&&s.route.completions()==1&&s.route.canReturn());
  clients[0]->release();
  if(kind>=14)for(unsigned round=1;round<Ace6LeasedExitRounds;++round){
   host_task=reinterpret_cast<void *>(2);
   CHECK(!g.service->newUserClient(current_task(),nullptr,ACE6_LEASED_CLIENT_TYPE,nullptr,clients));
   NativeAdrenoAbiDeviceInfo fresh{};CHECK(!invoke(clients[0],15,nullptr,0,&fresh,sizeof fresh)&&fresh.va_start==info[0].va_start);
   NativeAdrenoAbiBoAlloc alloc{16384,12,0};NativeAdrenoAbiBoMapReply mapped{};NativeAdrenoAbiBoAllocReply bo[2]{};
   uint32_t *code=nullptr;
   for(unsigned n=0;n<2;++n){
    CHECK(!invoke(clients[0],2,alloc,bo[n]));if(!n)code=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());
    NativeAdrenoAbiBoMap map{bo[n].handle,fresh.va_start+16384*n,n?3u:1u,0,2,0};CHECK(!invoke(clients[0],3,map,mapped));
   }
   CHECK(invoke(clients[0],5,invalid,reply)==kIOReturnUnsupported);
   CHECK(!AdrenoPM4Type7(0x3d,3,code));code[1]=uint32_t(fresh.va_start+16384);code[3]=0xc1720000+round;
   NativeAdrenoAbiSubmit request{};request.buffer_count=1;request.buffers[0]={bo[0].handle,fresh.va_start,16};
   CHECK(!invoke(clients[0],5,request,reply)&&reply.fence==2+round);
   if(kind==15&&round==2)s.kind=1;
   const auto result=clients[0]->clientDied();
   if(kind==15&&round==2){CHECK(result!=0&&get(&g.lost)&&!s.route.canReturn()&&g.leased_pool.live()==2);_exit(0);}
   CHECK(!result&&g.leased_deaths==round+1&&g.leased_completed==round+1&&s.route.canReturn());clients[0]->release();
  }
  host_task=reinterpret_cast<void *>(3);
  const uint32_t goal=kind>=14?2+Ace6LeasedExitRounds:3;
  CHECK(!invoke(clients[1],5,requests[1],reply)&&reply.fence==goal);
  NativeAdrenoAbiWaitFence done{goal,0};CHECK(!invoke(clients[1],6,done)&&data[1][0]==0xa1670001);
  CHECK(!clients[1]->clientClose());clients[1]->release();
  CHECK(g.leased_pool.canReturn()&&g.leased_held==g.leased_retired&&!host_task_refs.load());
  CHECK(!ace6_native_client_iokit_stop());
  CHECK(!s.gate.drain()&&!Ace6CpInitStop(&s.control,&s.lease)&&!s.gate.stopped()&&!Ace6CpInitFinish(&s.lease,1,1));
  s.p.stopped=true;CHECK(!ace6_native_client_iokit_commands_stopped()&&!ace6_native_client_iokit_cp_scope_end());
  uint32_t seen=0;CHECK(s.ring.wait(goal,nullptr,0,&seen)==NativeAdrenoRingFenceComplete&&!s.ring.detach());
  CHECK(!s.p.owner.detachAfterStop());s.p.clearRoots();CHECK(!s.gate.retire()&&!s.p.owner.retireAfterRootsCleared());s.p.release();return;
 }
 // The software CP is already idle. The unacknowledged ring frame still owns
 // the route, so another task cannot overwrite its private snapshot or fence.
 host_task=reinterpret_cast<void *>(3);
 CHECK(invoke(clients[1],5,requests[1],reply)==kIOReturnBusy);
 NativeAdrenoAbiWaitFence stolen{2,0};CHECK(invoke(clients[1],6,stolen)==kIOReturnBadArgument);
 if(kind>=10){
  uint64_t h=0;auto cr=ownBo(clients[1],&h);
  auto *map=clients[1]->mapClientMemory64(cr.token,current_task(),kIOMapAnywhere|kIOMapWriteCombineCache);CHECK(map);
  if(kind==11){
   host_unmap_fail=true;CHECK(clients[1]->clientClose()!=0&&get(&g.lost)&&g.leased_pool.live()==2&&s.route.active());
   CHECK(!ace6_native_client_iokit_can_return()&&host_maps.load()==1);_exit(0);
  }
  CHECK(!clients[1]->clientClose()&&!host_maps.load()&&s.route.cancelled()==1&&s.route.active());
  CHECK(invoke(clients[1],15,nullptr,0,info+1,sizeof(info[1]))==kIOReturnNotReady);
  clients[1]->release();map->release();clients[1]=nullptr;
 }
 host_task=reinterpret_cast<void *>(2);
 NativeAdrenoAbiWaitFence wait{2,0};const auto status=invoke(clients[0],6,wait);
 if(kind==1){
  CHECK(status!=0&&s.route.active()&&!s.route.canReturn()&&g.leased_pool.live()==2);
  CHECK(!s.route.admitsUnrouted(true,true));
  CHECK(clients[0]->clientClose()!=0&&!ace6_native_client_iokit_can_return());_exit(0);
 }
 CHECK(!status&&data[0][0]==0xa1670000&&(kind>=10||data[1][0]==0)&&s.gate.available()&&(kind>=7&&kind<10?s.route.waiting()==1:s.route.canReturn()));
 if(standard_probe){
  CHECK(!s.route.active()&&s.route.waiting()==1&&s.gate.available());
  const unsigned before=s.route.unroutedIdleDeferrals();
  CHECK(!s.route.admitsUnrouted(false,true)&&!s.route.admitsUnrouted(true,false));
  CHECK(s.route.unroutedIdleDeferrals()==before);
  CHECK(standard_status()==kIOReturnBusy&&standard_ib.fill()->automatic().submits==0);
  CHECK(s.route.unroutedIdleDeferrals()>before);
 }
 if(kind>=10){
  host_task=reinterpret_cast<void *>(3);
  CHECK(!g.service->newUserClient(current_task(),nullptr,ACE6_LEASED_CLIENT_TYPE,nullptr,clients+1));
  NativeAdrenoAbiDeviceInfo fresh{};CHECK(!invoke(clients[1],15,nullptr,0,&fresh,sizeof fresh)&&fresh.va_start==info[1].va_start);
  NativeAdrenoAbiBoAlloc alloc{16384,12,0};NativeAdrenoAbiBoAllocReply bo{};
  CHECK(!invoke(clients[1],2,alloc,bo));auto *p=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());
  for(unsigned j=0;j<4096;++j)CHECK(!p[j]);
  CHECK(!clients[1]->clientClose());clients[1]->release();
  host_task=reinterpret_cast<void *>(2);CHECK(!clients[0]->clientClose());clients[0]->release();
 }else if(kind>=7){
  if(kind==8){
   host_task=reinterpret_cast<void *>(3);CHECK(!clients[1]->clientClose());clients[1]->release();
   CHECK(s.route.unroutedIdleCancellations()==1);
   for(unsigned round=1;round<3;++round){
    CHECK(!g.service->newUserClient(current_task(),nullptr,ACE6_LEASED_CLIENT_TYPE,nullptr,clients+1));
    NativeAdrenoAbiDeviceInfo fresh{};CHECK(!invoke(clients[1],15,nullptr,0,&fresh,sizeof fresh)&&fresh.va_start==info[1].va_start);
    NativeAdrenoAbiBoAlloc alloc{16384,12,0};NativeAdrenoAbiBoAllocReply bo[2]{};NativeAdrenoAbiBoMapReply mapped{};
    uint32_t *cmd=nullptr,*target=nullptr;
    for(unsigned j=0;j<2;++j){CHECK(!invoke(clients[1],2,alloc,bo[j]));auto *p=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());
     for(unsigned k=0;k<4096;++k)CHECK(!p[k]);if(j)target=p;else cmd=p;
     NativeAdrenoAbiBoMap map{bo[j].handle,fresh.va_start+16384*j,j?3u:1u,0,2,0};CHECK(!invoke(clients[1],3,map,mapped));}
    CHECK(!AdrenoPM4Type7(0x3d,3,cmd));cmd[1]=uint32_t(fresh.va_start+16384);cmd[3]=0xc1840000+round;
    NativeAdrenoAbiSubmit request{};request.buffer_count=1;request.buffers[0]={bo[0].handle,fresh.va_start,16};
    host_task=reinterpret_cast<void *>(2);code[0][3]=0xa1840000+round;
    CHECK(!invoke(clients[0],5,requests[0],reply)&&reply.fence==2+round);
    host_task=reinterpret_cast<void *>(3);CHECK(invoke(clients[1],5,request,reply)==kIOReturnBusy);
    host_task=reinterpret_cast<void *>(2);wait.fence=2+round;CHECK(!invoke(clients[0],6,wait));
    CHECK(standard_status()==kIOReturnBusy);
    host_task=reinterpret_cast<void *>(3);for(unsigned k=0;k<4096;++k)CHECK(!target[k]);
    CHECK(!clients[1]->clientClose());clients[1]->release();
    CHECK(s.route.unroutedIdleCancellations()==round+1&&s.route.cancelled()==round+1&&s.route.canReturn());
   }
   host_task=reinterpret_cast<void *>(2);CHECK(!clients[0]->clientClose());clients[0]->release();
   CHECK(s.route.cancelled()==3&&s.route.canReturn());
  }else{
   // Even an idle hardware ring cannot let the previous producer overtake.
   CHECK(invoke(clients[0],5,requests[0],reply)==kIOReturnBusy&&s.route.deferrals()==1&&s.route.waiting()==2);
   host_task=reinterpret_cast<void *>(3);
   if(kind==9){
    CHECK(invoke(clients[1],5,invalid,reply)==kIOReturnUnsupported&&s.route.waiting()==1);
    CHECK(!clients[1]->clientClose());clients[1]->release();
    CHECK(s.route.unroutedIdleCancellations()==0);
    host_task=reinterpret_cast<void *>(2);CHECK(!clients[0]->clientClose());clients[0]->release();
   }else{
    CHECK(!invoke(clients[1],5,requests[1],reply)&&reply.fence==3);
    wait.fence=3;CHECK(!invoke(clients[1],6,wait));
    CHECK(invoke(clients[1],5,requests[1],reply)==kIOReturnBusy&&s.route.deferrals()==2);
    host_task=reinterpret_cast<void *>(2);CHECK(!invoke(clients[0],5,requests[0],reply)&&reply.fence==4);
    wait.fence=4;CHECK(!invoke(clients[0],6,wait));
    host_task=reinterpret_cast<void *>(3);CHECK(!clients[1]->clientClose());clients[1]->release();
    host_task=reinterpret_cast<void *>(2);CHECK(!clients[0]->clientClose());clients[0]->release();
    CHECK(s.route.handoffs()==2&&s.route.cancelled()==1);
   }
  }
 }else
 if(kind>=5){
  auto verify=[&](unsigned n,uint32_t value){for(unsigned j=0;j<4096;++j)CHECK(data[n][j]==(j?0:value));};
  host_task=reinterpret_cast<void *>(3);CHECK(!invoke(clients[1],5,requests[1],reply)&&reply.fence==3);
  wait.fence=3;CHECK(!invoke(clients[1],6,wait));verify(1,0xa1670001);
  for(unsigned n=0;n<Ace6LeasedBurstRounds;++n){
   host_task=reinterpret_cast<void *>(2);code[0][3]=0xc1680000+n;
   CHECK(!invoke(clients[0],5,requests[0],reply)&&reply.fence==4+2*n);
   host_task=reinterpret_cast<void *>(3);code[1][3]=0xc1690000+n;
   Ace6LeasedSubmitRetryReport report{};
   CHECK(!Ace6LeasedSubmitWithRetry(requests[1],reply,
    [&](const NativeAdrenoAbiSubmit &in,NativeAdrenoAbiSubmitReply &out){return invoke(clients[1],5,in,out);},
    [&](){host_task=reinterpret_cast<void *>(2);NativeAdrenoAbiWaitFence done{4+2*n,0};
     if(kind==6&&n==8){s.kind=1;CHECK(invoke(clients[0],6,done)!=0&&s.route.active()&&g.leased_pool.live()==2);
      CHECK(clients[0]->clientClose()!=0&&!ace6_native_client_iokit_can_return());_exit(0);}
     CHECK(!invoke(clients[0],6,done));verify(0,0xc1680000+n);
     host_task=reinterpret_cast<void *>(3);return 0;},3,report));
   CHECK(reply.fence==5+2*n&&report.attempts==2&&report.busy==1);
   wait.fence=reply.fence;CHECK(!invoke(clients[1],6,wait));verify(1,0xc1690000+n);
  }
  host_task=reinterpret_cast<void *>(2);CHECK(!clients[0]->clientClose());clients[0]->release();
  host_task=reinterpret_cast<void *>(3);code[1][3]=0xb1680001;
  CHECK(!invoke(clients[1],5,requests[1],reply)&&reply.fence==Ace6LeasedProcessLastFence);
  wait.fence=reply.fence;CHECK(!invoke(clients[1],6,wait));verify(1,0xb1680001);
  CHECK(!clients[1]->clientClose());clients[1]->release();
 }else
 if(kind==4){
  host_task=reinterpret_cast<void *>(3);CHECK(!clients[1]->clientClose());clients[1]->release();
  host_task=reinterpret_cast<void *>(2);CHECK(!clients[0]->clientClose());clients[0]->release();
 }else{
  host_task=reinterpret_cast<void *>(3);CHECK(!invoke(clients[1],5,requests[1],reply)&&reply.fence==3);
  wait.fence=3;CHECK(!invoke(clients[1],6,wait)&&data[1][0]==0xa1670001&&data[0][0]==0xa1670000);
  host_task=reinterpret_cast<void *>(2);
  if(kind==3){
   uint64_t h=0;auto cr=ownBo(clients[0],&h);
   auto *map=clients[0]->mapClientMemory64(cr.token,current_task(),kIOMapAnywhere|kIOMapWriteCombineCache);CHECK(map);
   host_unmap_fail=true;CHECK(clients[0]->clientClose()!=0&&get(&g.lost)&&g.leased_pool.live()==2);
   CHECK(!ace6_native_client_iokit_can_return()&&host_maps.load()==1);_exit(0);
  }
  CHECK(!clients[0]->clientClose());clients[0]->release();CHECK(g.leased_pool.live()==1);
  host_task=reinterpret_cast<void *>(3);code[1][3]=0xb1670001;
  CHECK(!invoke(clients[1],5,requests[1],reply)&&reply.fence==4);
  wait.fence=4;CHECK(!invoke(clients[1],6,wait)&&data[1][0]==0xb1670001);
  CHECK(!clients[1]->clientClose());clients[1]->release();
 }
 CHECK(g.leased_submits==(kind>=7?(kind==7||kind==8?3u:1u):kind>=5?unsigned(Ace6LeasedProcessJobs):kind==4?1u:3u)&&g.leased_completed==g.leased_submits&&g.leased_busy==(kind>=7?(kind==7||kind==8?3u:kind==9?2u:1u):kind>=5?1+unsigned(Ace6LeasedBurstRounds):1u)&&
  g.leased_queues_retired==(kind==8?4u:kind>=10?3u:2u)&&g.leased_held==g.leased_retired&&g.leased_pool.canReturn()&&s.route.canReturn());
 if(standard_probe){
  const unsigned before=s.route.unroutedIdleDeferrals();
  CHECK(s.route.admitsUnrouted(true,true)&&!s.route.admitsUnrouted(false,true)&&!s.route.admitsUnrouted(true,false));
  CHECK(s.route.unroutedIdleDeferrals()==before);
  CHECK(standard_status()==kIOReturnUnsupported);
  CHECK(!standard.close(s.client.task())&&standard.canReturn()&&!s.client.held);
  CHECK(!standard_ib.retire()&&standard_ib.canReturn());
  puts("PASS: standard automatic-session admission yields to active/unacknowledged and queued leases; resumes after FIFO drain or waiter cancellation without publishing rejected commands");
 }
 CHECK(!ace6_native_client_iokit_stop());
 CHECK(!s.gate.drain()&&!Ace6CpInitStop(&s.control,&s.lease)&&!s.gate.stopped()&&!Ace6CpInitFinish(&s.lease,1,1));
 s.p.stopped=true;CHECK(!ace6_native_client_iokit_commands_stopped()&&!ace6_native_client_iokit_cp_scope_end());
 CHECK(ace6_native_client_iokit_can_return());
 uint32_t seen=0;CHECK(s.ring.wait(s.ring.lastSubmitted(),nullptr,0,&seen)==NativeAdrenoRingFenceComplete&&!s.ring.detach());
 CHECK(!s.p.owner.detachAfterStop());s.p.clearRoots();CHECK(!s.gate.retire()&&!s.p.owner.retireAfterRootsCleared());s.p.release();
 CHECK(!host_maps.load()&&!host_task_refs.load());
 puts("PASS: published per-task automatic queues, actual software CP memory writes, refusal cancellation, unacknowledged-frame exclusion, foreign fence refusal, independent close and full retirement");
}
