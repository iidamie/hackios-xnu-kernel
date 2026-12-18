// Exercise actual published ports, real BOs/private snapshots/SMMU mappings.
// Only idle/clock/unmap faults are modeled; no hazardous phone DMA injection.
struct LeasedCloseClock {
 static inline unsigned kind=0,samples=0,idles=0;
 static uint64_t now(){
  const unsigned n=samples++;
  if(kind==2)return uint64_t(1000+25000*n)*1000;
  if(kind==3)return uint64_t(n<2?1000+100*n:1050)*1000;
  if(kind==4)return UINT64_C(1000000);
  return uint64_t(1000+100*n)*1000;
 }
 static int idle(void *){
  ++idles;
  if(kind==1)return idles>=4?1:0;
  if(kind==5)return -1;
  if(kind==7)return 2;
  if(kind==6)return 1;
  return 0;
 }
};
static void leased_close_fault(unsigned kind){
 LeasedGpuPeer s;LeasedGpuPeer::active=&s;s.start();
 s.route.~Ace6LeasedCommandRoute();new (&s.route) Ace6LeasedCommandRoute;
 CHECK(s.route.configure(s.p.owner.vm(),&s,[](void *v){return int(static_cast<LeasedGpuPeer *>(v)->p.thread);},
  [](void *){return 1;},LeasedGpuPeer::ack,[](void *v){return int(static_cast<LeasedGpuPeer *>(v)->gate.available());},true));
 const auto facts=Ace6WideDeviceInfo();
 Ace6NativeClientIokitPlatform platform{&s,[](void *v){return static_cast<LeasedGpuPeer *>(v)->p.owner.vm();},&facts,nullptr,false,&s.route,true,true};
 Ace6NativeClientCommandProofs proofs{&s,[](void *v){return int(!static_cast<LeasedGpuPeer *>(v)->p.stopped);},
  [](void *v){return int(static_cast<LeasedGpuPeer *>(v)->p.stopped);},nullptr,[](void *){return 1;},
  [](void *v){auto &s=*static_cast<LeasedGpuPeer *>(v);return int(!s.route.active()&&s.gate.available());}};
 CHECK(!ace6_native_client_iokit_start_commands(&platform,&s.ring,&proofs));
 IOUserClient *clients[2]{};NativeAdrenoAbiDeviceInfo info[2]{};
 NativeAdrenoAbiSubmit requests[2]{};uint32_t *data[2]{};IOMemoryMap *maps[2]{};
 for(unsigned n=0;n<2;++n){
  host_task=reinterpret_cast<void *>(uintptr_t(n+2));
  CHECK(!g.service->newUserClient(current_task(),nullptr,ACE6_LEASED_CLIENT_TYPE,nullptr,clients+n));
  CHECK(!invoke(clients[n],15,nullptr,0,info+n,sizeof(info[n])));
  NativeAdrenoAbiBoAlloc alloc{16384,12,0};NativeAdrenoAbiBoAllocReply bo[2]{};NativeAdrenoAbiBoMapReply out{};
  uint32_t *code=nullptr;
  for(unsigned j=0;j<2;++j){
   CHECK(!invoke(clients[n],2,alloc,bo[j]));auto *p=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());
   if(!j)code=p;else data[n]=p;
   NativeAdrenoAbiBoMap map{bo[j].handle,info[n].va_start+j*16384,j?3u:1u,0,2,0};
   CHECK(!invoke(clients[n],3,map,out));
  }
  CHECK(!AdrenoPM4Type7(0x3d,3,code));code[1]=uint32_t(info[n].va_start+16384);code[3]=0xc1740000+n;
  requests[n].buffer_count=1;requests[n].buffers[0]={bo[0].handle,info[n].va_start,16};
  // Leave a real CPU map and its backing live across the close.
  uint64_t extra=0;auto cr=ownBo(clients[n],&extra);
  maps[n]=clients[n]->mapClientMemory64(cr.token,current_task(),kIOMapAnywhere|kIOMapWriteCombineCache);CHECK(maps[n]);
 }
 host_task=reinterpret_cast<void *>(2);NativeAdrenoAbiSubmitReply reply{};
 CHECK(!invoke(clients[0],5,requests[0],reply)&&reply.fence==2);
 host_task=reinterpret_cast<void *>(3);
 CHECK(invoke(clients[1],5,requests[1],reply)==kIOReturnBusy&&s.route.waiting()==1);
 const size_t objects=s.p.owner.vm()->objectCount(),backings=fixture.live.size();
 const unsigned refs=host_task_refs.load();CHECK(host_maps.load()==2);
 LeasedCloseClock::kind=kind;LeasedCloseClock::samples=LeasedCloseClock::idles=0;
 host_time_source=LeasedCloseClock::now;
 g.command_proofs.idle=LeasedCloseClock::idle;
 if(kind==6)host_unmap_fail=true;
 host_task=reinterpret_cast<void *>(2);
 const auto result=clients[0]->clientDied();
 host_time_source=nullptr;
 if(kind==1){
  CHECK(!result&&LeasedCloseClock::idles>=4&&LeasedCloseClock::samples>=5);
  CHECK(g.leased_pool.live()==1&&s.route.waiting()==1&&!s.route.active()&&s.route.completions()==1&&host_maps.load()==1);
  CHECK(data[1][0]==0);clients[0]->release();maps[0]->release();
  g.command_proofs.idle=+[](void *){return 1;};
  host_task=reinterpret_cast<void *>(3);
  CHECK(!invoke(clients[1],5,requests[1],reply)&&reply.fence==3);
  NativeAdrenoAbiWaitFence done{3,0};CHECK(!invoke(clients[1],6,done));
  for(unsigned j=0;j<4096;++j)CHECK(data[1][j]==(j?0:0xc1740001));
  CHECK(!clients[1]->clientClose());clients[1]->release();maps[1]->release();
  CHECK(g.leased_pool.canReturn()&&s.route.canReturn()&&g.leased_completed==2&&g.leased_held==g.leased_retired);
  CHECK(!host_maps.load()&&!host_task_refs.load()&&!ace6_native_client_iokit_stop());
  CHECK(!s.gate.drain()&&!Ace6CpInitStop(&s.control,&s.lease)&&!s.gate.stopped()&&!Ace6CpInitFinish(&s.lease,1,1));
  s.p.stopped=true;CHECK(!ace6_native_client_iokit_commands_stopped()&&!ace6_native_client_iokit_cp_scope_end());
  uint32_t seen=0;CHECK(s.ring.wait(3,nullptr,0,&seen)==NativeAdrenoRingFenceComplete&&!s.ring.detach());
  CHECK(!s.p.owner.detachAfterStop());s.p.clearRoots();CHECK(!s.gate.retire()&&!s.p.owner.retireAfterRootsCleared());s.p.release();
  puts("PASS: delayed close idle, exact completion, survivor handoff and full retirement");return;
 }
 CHECK(result!=0&&get(&g.lost)&&g.leased_pool.live()==2&&g.leased_slots[0].client&&g.leased_slots[1].client);
 CHECK(g.leased_slots[0].state==Ace6ClientCommandWindowPool::Slot::Quarantined);
 CHECK(s.p.owner.vm()->objectCount()==objects&&fixture.live.size()==backings);
 CHECK(host_task_refs.load()==refs&&host_maps.load()==2&&maps[0]->getAddress()&&maps[1]->getAddress());
 for(unsigned j=0;j<4096;++j){CHECK(data[0][j]==(j?0:0xc1740000));CHECK(!data[1][j]);}
 CHECK(!g.leased_closes&&!g.leased_queues_retired&&!ace6_native_client_iokit_can_return());
 if(kind==6)CHECK(!s.route.active()&&s.route.waiting()==1&&s.route.completions()==1&&!g.leased_slots[0].job);
 else CHECK(s.route.active()&&s.route.waiting()==1&&!s.route.completions()&&g.leased_slots[0].job);
 if(kind==2)CHECK(LeasedCloseClock::samples==5);
 if(kind==3)CHECK(LeasedCloseClock::samples==3); // backward from 1100, still above start 1000
 if(kind==4)CHECK(LeasedCloseClock::idles==1000000&&LeasedCloseClock::samples==1000001);
 if(kind==5||kind==7)CHECK(LeasedCloseClock::idles==1);
 // A later idle state or stale close must not release either retained slot.
 g.command_proofs.idle=+[](void *){return 1;};host_unmap_fail=false;
 host_task=reinterpret_cast<void *>(3);NativeAdrenoAbiDeviceInfo denied{};
 CHECK(invoke(clients[1],15,nullptr,0,&denied,sizeof denied)==kIOReturnNotReady);
 CHECK(invoke(clients[1],5,requests[1],reply)==kIOReturnNotReady);
 // IOKit repeats close idempotently once closing_ is set. A zero reply is
 // allowed here; it must not mean the quarantined resources were released.
 CHECK(!clients[0]->clientClose()&&g.leased_pool.live()==2);
 CHECK(s.p.owner.vm()->objectCount()==objects&&host_maps.load()==2&&host_task_refs.load()==refs);
 CHECK(ace6_native_client_iokit_stop()!=0&&!ace6_native_client_iokit_can_return());
 std::printf("PASS: close fault %u retains both clients, BOs, CPU maps, window claims and survivor; return blocked\n",kind);
 std::fflush(stdout);_exit(0); // intentionally retained uncertain DMA resources
}
