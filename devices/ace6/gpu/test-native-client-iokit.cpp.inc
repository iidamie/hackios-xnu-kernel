/* SPDX-License-Identifier: MIT */
#include <atomic>
#include "MemWriteContract.h"
struct PublishedPeer {
 Peer p;std::thread thread;std::mutex ready_lock;std::condition_variable ready_event;bool ready=false;
 std::atomic<bool> stopping{false};IOReturn stop_status=-1;
 NativeAdrenoRing *command=nullptr;bool cp_stopped=false;
 const NativeAdrenoAbiDeviceInfo *facts=nullptr;
 Ace6TurnipSubmitCapture *capture=nullptr;
 Ace6FrozenNopIb *fixed=nullptr;thread_t owner_thread=nullptr;bool write_profile=false,cross_profile=false,fill_profile=false,copy_profile=false,render_profile=false,automatic_profile=false;
 static int owner(void *p){return current_thread()==static_cast<PublishedPeer *>(p)->owner_thread;}
 static int running(void *p){return !static_cast<PublishedPeer *>(p)->cp_stopped;}
 static int stopped(void *p){return static_cast<PublishedPeer *>(p)->cp_stopped;}
 static NativeAdrenoVm *vm(void *raw){return static_cast<PublishedPeer *>(raw)->p.owner.vm();}
 void start(){p.allocate();CHECK(!p.prepare());p.expose();CHECK(!p.owner.attach(p.adapter.programmer()));
  thread=std::thread([&]{host_task=kernel_task;owner_thread=current_thread();const Ace6NativeClientIokitPlatform platform={this,vm,facts,capture};
   if(command){p.owner.vm()->setFenceSource(&command->memptrs()[1]);const Ace6NativeClientCommandProofs proof={this,running,stopped,fill_profile?+[](void *){return 0;}:nullptr,automatic_profile?+[](void *){return 1;}:nullptr};
    if(fixed){cp_stopped=true;CHECK(!fixed->prepare(p.owner.vm(),{this,owner,stopped},write_profile,cross_profile,false,fill_profile,copy_profile,render_profile,automatic_profile));cp_stopped=false;CHECK(!ace6_native_client_iokit_start_fixed_nop(&platform,command,&proof,fixed));}
    else CHECK(!ace6_native_client_iokit_start_commands(&platform,command,&proof));}
   else CHECK(!ace6_native_client_iokit_start(&platform));
   {std::lock_guard<std::mutex> l(ready_lock);ready=true;}ready_event.notify_all();
   while(!stopping.load())(void)ace6_native_client_iokit_pump(1000);
   for(unsigned tries=0;tries<1000;++tries){stop_status=ace6_native_client_iokit_stop();if(stop_status!=kIOReturnBusy)break;(void)ace6_native_client_iokit_pump(1000);}
   if(command&&!stop_status){CHECK(!ace6_native_client_iokit_can_return());CHECK(ace6_native_client_iokit_commands_stopped()!=0);cp_stopped=true;CHECK(!ace6_native_client_iokit_commands_stopped());CHECK(!ace6_native_client_iokit_cp_scope_end());CHECK(!ace6_native_client_iokit_commands_stopped());
    if(fixed){CHECK(!ace6_native_client_iokit_can_return());CHECK(ace6_native_client_iokit_fixed_nop_retired()!=0);CHECK(!fixed->retire());CHECK(!ace6_native_client_iokit_can_return());CHECK(!ace6_native_client_iokit_fixed_nop_retired());}}
   if(command&&stop_status){CHECK(ace6_native_client_iokit_cp_scope_end()!=0);
    auto *saved=g.command_ring;g.command_ring=reinterpret_cast<NativeAdrenoRing *>(1);
    auto *cookie=g.platform.cookie;g.platform.cookie=reinterpret_cast<void *>(1);
    CHECK(ace6_native_client_iokit_commands_stopped()!=0&&liveVm(nullptr)==nullptr);g.command_ring=saved;g.platform.cookie=cookie;}
  });std::unique_lock<std::mutex> l(ready_lock);ready_event.wait(l,[&]{return ready;});
 }
 void stop(bool clean=true){stopping=true;thread.join();if(clean){CHECK(!stop_status&&ace6_native_client_iokit_can_return());
   p.stopped=true;CHECK(!p.owner.detachAfterStop());p.clearRoots();CHECK(!p.owner.retireAfterRootsCleared());p.release();}
  else CHECK(stop_status!=0&&!ace6_native_client_iokit_can_return());}
};
static IOUserClient *openClient(){IOUserClient *out=nullptr;CHECK(!g.service->newUserClient(current_task(),nullptr,2,nullptr,&out)&&out);return out;}
static IOReturn invoke(IOUserClient *c,unsigned method,const void *in,size_t ni,void *out,size_t no){IOExternalMethodArguments args{};args.structureInput=in;args.structureInputSize=ni;args.structureOutput=out;args.structureOutputSize=no;return c->externalMethod(method,&args,nullptr,nullptr,nullptr);}
template<class I,class O> static IOReturn invoke(IOUserClient *c,unsigned m,const I &in,O &out){return invoke(c,m,&in,sizeof(in),&out,sizeof(out));}
template<class I> static IOReturn invoke(IOUserClient *c,unsigned m,const I &in){return invoke(c,m,&in,sizeof(in),nullptr,0);}
static NativeAdrenoAbiBoCpuMapReply ownBo(IOUserClient *c,uint64_t *handle){
 NativeAdrenoAbiBoAlloc q{4096,12,0};NativeAdrenoAbiBoAllocReply a{};CHECK(!invoke(c,2,q,a));*handle=a.handle;
 NativeAdrenoAbiBoCpuMap cm{a.handle};NativeAdrenoAbiBoCpuMapReply cr{};CHECK(!invoke(c,13,cm,cr));return cr;
}
static void failedRevoke(unsigned kind){
 PublishedPeer p;p.start();IOUserClient *c=openClient();uint64_t handle=0;auto cr=ownBo(c,&handle);
 if(kind==2){host_set_fail=true;host_unmap_fail=true;CHECK(!c->mapClientMemory64(cr.token,current_task(),kIOMapAnywhere|kIOMapWriteCombineCache));}
 else{auto *map=c->mapClientMemory64(cr.token,current_task(),kIOMapAnywhere|kIOMapWriteCombineCache);CHECK(map);host_unmap_fail=true;
  NativeAdrenoAbiBoCpuUnmap u{handle,cr.token,0};CHECK(invoke(c,14,u)!=0);}
 CHECK(g.active&&get(&g.lost)&&host_maps.load()==1&&host_task_refs.load()>=2);
 CHECK(c->clientDied()!=0);c->release();p.stop(false);CHECK(p.p.tables.deviceReferences()==2&&!fixture.live.empty());_exit(0);
}
static void command_publication(unsigned lost=0){
 NativeAdrenoRing ring;alignas(16384) uint32_t words[8192]{},fences[4096]{};unsigned writes=0;
 NativeAdrenoRingIo io{&writes,[](void *p,uint32_t,uint32_t){++*static_cast<unsigned *>(p);return 0;},[](void *,uint32_t,uint32_t *v){*v=0;return 0;},[](void *){return 0;},nullptr,nullptr,nullptr};NativeAdrenoRingCache cache{};
 CHECK(!ring.attach(&io,&cache,words,sizeof(words),0x100000,fences,sizeof(fences),0x108000));
 PublishedPeer p;p.command=&ring;p.start();CHECK(!ace6_native_client_iokit_can_return());
 IOUserClient *c=openClient();NativeAdrenoAbiBoAlloc a{4096,12,0};NativeAdrenoAbiBoAllocReply bo{};CHECK(!invoke(c,2,a,bo));
 if(lost){if(lost==1)CHECK(!ring.detach());else p.cp_stopped=true;
  NativeAdrenoAbiParams query{};CHECK(invoke(c,1,nullptr,0,&query,sizeof(query))!=0);CHECK(!ace6_native_client_iokit_can_return());p.stop(false);_exit(0);}
 NativeAdrenoAbiBoMap map{bo.handle,0x800000,3,0,2,0};NativeAdrenoAbiBoMapReply mapped{};CHECK(!invoke(c,3,map,mapped));
 NativeAdrenoAbiSubmit request{};request.buffer_count=128;for(auto &b:request.buffers)b={bo.handle,0x800000,4};NativeAdrenoAbiSubmitReply reply{};
 CHECK(!invoke(c,5,request,reply)&&reply.fence&&writes==1);
 NativeAdrenoAbiBoFree free{bo.handle};CHECK(invoke(c,4,free)==kIOReturnBusy);
 fences[1]=(uint32_t)reply.fence;fences[0]=ring.writeIndex();NativeAdrenoAbiWaitFence wait{reply.fence,0};CHECK(!invoke(c,6,wait));CHECK(!invoke(c,4,free));
 CHECK(!c->clientClose());c->release();CHECK(ace6_native_client_iokit_commands_stopped()!=0);p.stop();
 NativeAdrenoRingClock clock{nullptr,nowUs,nullptr};uint32_t observed=0;CHECK(ring.wait((uint32_t)reply.fence,&clock,0,&observed)==NativeAdrenoRingFenceComplete);CHECK(!ring.detach());
 std::puts("PASS: actual IOService command publication and worker handoff; 128 IBs, in-flight hold, completed fence, service drain blocks return until worker CP-stop acknowledgement; software CP only");
}
static void fixed_nop_publication(){
 NativeAdrenoRing ring;Ace6FrozenNopIb fixed;uint32_t words[8192]{},fences[16]{};unsigned writes=0;
 NativeAdrenoRingIo io{&writes,[](void *p,uint32_t,uint32_t){++*static_cast<unsigned *>(p);return 0;},[](void *,uint32_t,uint32_t *v){*v=0;return 0;},[](void *){return 0;},nullptr,nullptr,nullptr};NativeAdrenoRingCache cache{};
 CHECK(!ring.attach(&io,&cache,words,sizeof(words),A830_GPU_VA_RING,fences,sizeof(fences),A830_GPU_VA_MEMPTRS));
 uint32_t prefix[23]{},at=0;CHECK(!Ace6MemWriteExpected(prefix));CHECK(!ring.submitRaw(prefix,10,&at)&&!ring.submitRaw(prefix+10,2,&at)&&!ring.submit(prefix+12,4,&at));fences[0]=23;fences[1]=1;uint32_t seen=0;CHECK(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);writes=0;
 PublishedPeer p;p.command=&ring;p.fixed=&fixed;p.start();CHECK(g.service->fixed_nop_property);IOUserClient *c=openClient();uint64_t handle=0;auto cr=ownBo(c,&handle);(void)cr;
 auto *source=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());source[0]=Ace6FrozenNopIb::header();source[1]=0;
 NativeAdrenoAbiBoMap m{handle,0x800000,1,0,2,0};NativeAdrenoAbiBoMapReply mr{};CHECK(!invoke(c,3,m,mr));
 NativeAdrenoAbiSubmit q{};q.buffer_count=1;q.buffers[0]={handle,0x800000,8};NativeAdrenoAbiSubmitReply r{};CHECK(!invoke(c,5,q,r)&&r.fence==2&&ring.writeIndex()==97&&writes==1);
 uint64_t ib=0;uint32_t dwords=0;CHECK(!ring.ibBefore(97-NativeAdrenoRingFramedFenceWords,&ib,&dwords)&&ib==Ace6FrozenNopIb::Iova&&dwords==2);
 source[0]=0xdeadbeef;source[1]=0xffffffff;NativeAdrenoAbiWaitFence wait{2,0};CHECK(invoke(c,6,wait)!=0);
 fences[0]=97;fences[1]=2;fences[3]=2;CHECK(!invoke(c,6,wait));CHECK(!c->clientClose());c->release();p.stop();CHECK(fixed.canReturn());CHECK(ring.wait(2,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);CHECK(!ring.detach());
 puts("PASS: actual IOService fixed-NOP profile; user IB redirected to private RO snapshot, fence 2 WPTR 97, mutation isolation, CP-stop and private-IB retirement independently hold return guard; software CP only");
}
int main(){
 {pid_t child=fork();CHECK(child>=0);if(!child){fixed_nop_publication();std::fflush(stdout);_exit(0);}int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 {pid_t child=fork();CHECK(child>=0);if(!child){command_publication();std::fflush(stdout);_exit(0);}int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 for(unsigned lost=1;lost<=2;++lost){pid_t child=fork();CHECK(child>=0);if(!child)command_publication(lost);int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 for(unsigned kind=1;kind<=2;++kind){pid_t child=fork();CHECK(child>=0);if(!child)failedRevoke(kind);int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 PublishedPeer p;p.start();CHECK(std::string(g.service->name)=="Ace6NativeVmDiagnostic"&&g.service->registered);
 IOUserClient *out=reinterpret_cast<IOUserClient *>(1);CHECK(g.service->newUserClient(current_task(),nullptr,3,nullptr,&out)!=0&&!out);
 host_admin=false;CHECK(g.service->newUserClient(current_task(),nullptr,2,nullptr,&out)==kIOReturnNotPermitted);host_admin=true;
 host_init_fail=true;CHECK(g.service->newUserClient(current_task(),nullptr,2,nullptr,&out)!=0);host_init_fail=false;
 host_attach_fail=true;CHECK(g.service->newUserClient(current_task(),nullptr,2,nullptr,&out)!=0);host_attach_fail=false;
 fixture.metadata_fail=true;CHECK(g.service->newUserClient(current_task(),nullptr,2,nullptr,&out)==kIOReturnNoMemory);fixture.metadata_fail=false;CHECK(!g.active);
 IOUserClient *c=openClient();CHECK(g.service->newUserClient(current_task(),nullptr,2,nullptr,&out)==kIOReturnBusy);
 NativeAdrenoAbiParams params{};CHECK(!invoke(c,1,nullptr,0,&params,sizeof(params))&&params.flags==1);CHECK(invoke(c,5,nullptr,0,nullptr,0)==kIOReturnUnsupported);
 for(unsigned kind=0;kind<5;++kind){IOExternalMethodArguments bad{};bad.structureOutput=&params;bad.structureOutputSize=sizeof(params);
  if(kind==0)bad.scalarInputCount=1;if(kind==1)bad.scalarOutputCount=1;if(kind==2)bad.asyncWakePort=1;
  if(kind==3)bad.structureInputDescriptor=&params;if(kind==4)bad.structureOutputDescriptor=&params;
  CHECK(c->externalMethod(1,&bad,nullptr,nullptr,nullptr)==kIOReturnBadArgument);}
 uint64_t handle=0;auto cr=ownBo(c,&handle);
 CHECK(!c->mapClientMemory64(cr.token,current_task(),kIOMapAnywhere));
 CHECK(!c->mapClientMemory64(cr.token,reinterpret_cast<void *>(3),kIOMapAnywhere|kIOMapWriteCombineCache));
 for(unsigned flags:{0x20u,kIOMapUnique,kIOMapStatic,0x300u})CHECK(!c->mapClientMemory64(cr.token,current_task(),kIOMapAnywhere|kIOMapWriteCombineCache|flags));
 host_task=reinterpret_cast<void *>(3);CHECK(!c->mapClientMemory64(cr.token,current_task(),kIOMapAnywhere|kIOMapWriteCombineCache));CHECK(invoke(c,1,nullptr,0,&params,sizeof(params))==kIOReturnNotPermitted);host_task=reinterpret_cast<void *>(2);
 IOMemoryDescriptor *cached=nullptr;IOOptionBits options=0;CHECK(!c->clientMemoryForType(cr.token,&options,&cached)&&cached);
 auto *m1=c->mapClientMemory64(cr.token,current_task(),kIOMapAnywhere|kIOMapWriteCombineCache);auto *m2=c->mapClientMemory64(cr.token,current_task(),kIOMapAnywhere|kIOMapWriteCombineCache);CHECK(m1&&m2&&host_maps.load()==2);
 host_base_reference_fail=true;
 auto *lookup=cached->createMappingInTask(current_task(),m1->getAddress(),kIOMapAnywhere|kIOMapReference);CHECK(lookup==m1&&host_maps.load()==2);lookup->release();
 host_iterator_fail=true;CHECK(!cached->createMappingInTask(current_task(),m1->getAddress(),kIOMapAnywhere|kIOMapReference)&&host_maps.load()==2);host_iterator_fail=false;
 CHECK(!cached->createMappingInTask(reinterpret_cast<void *>(3),m1->getAddress(),kIOMapAnywhere|kIOMapReference)&&host_maps.load()==2);
 CHECK(!cached->createMappingInTask(current_task(),m1->getAddress()+4096,kIOMapAnywhere|kIOMapReference)&&host_maps.load()==2);
 lookup=cached->createMappingInTask(current_task(),m2->getAddress(),kIOMapAnywhere|kIOMapReference);CHECK(lookup==m2&&host_maps.load()==2);lookup->release();host_base_reference_fail=false;
 CHECK(!cached->createMappingInTask(current_task(),0xdead0000,kIOMapAnywhere|kIOMapReference)&&host_maps.load()==2);
 NativeAdrenoAbiBoFree f{handle};CHECK(invoke(c,4,f)==kIOReturnBusy);NativeAdrenoAbiBoCpuUnmap u{handle,cr.token,0};CHECK(!invoke(c,14,u)&&host_maps.load()==0);CHECK(!invoke(c,4,f));
 CHECK(!cached->createMappingInTask(current_task(),0,kIOMapAnywhere|kIOMapWriteCombineCache));cached->release();m1->release();m2->release();
 NativeAdrenoAbiBoImport im{0x50000000,20480};NativeAdrenoAbiBoAllocReply ir{};CHECK(!invoke(c,16,im,ir)&&fixture_import_task==current_task());CHECK(get(&g.bo_imports)==1);
 NativeAdrenoAbiBoMap bm{ir.handle,0x800000,1,0,2,0};NativeAdrenoAbiBoMapReply br{};CHECK(!invoke(c,3,bm,br));
 host_task=kernel_task;CHECK(!c->clientDied());host_task=reinterpret_cast<void *>(2);c->release();CHECK(!g.active&&!fixture.imports_live);
 c=openClient();cr=ownBo(c,&handle);auto *last=c->mapClientMemory64(cr.token,current_task(),kIOMapAnywhere|kIOMapWriteCombineCache);CHECK(last);
 IOLockLock(g.events);IOReturn queued=-1;NativeAdrenoAbiParams queued_params{};
 std::thread caller([&]{queued=invoke(c,1,nullptr,0,&queued_params,sizeof(queued_params));});
 const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(1);
 while(g.channel.state()!=2&&std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
 CHECK(g.channel.state()==2);p.stopping=true;IOLockUnlock(g.events);p.stop();caller.join();CHECK(!queued);
 CHECK(host_maps.load()==0&&host_task_refs.load()==0);CHECK(invoke(c,1,nullptr,0,&params,sizeof(params))==kIOReturnNotReady);CHECK(!c->clientClose());last->release();c->release();
 Ace6NativeClientIokitReport report{};CHECK(ace6_native_client_iokit_report(&report)&&report.finished&&!report.active&&!report.lost&&report.opens==2&&report.closes==2&&report.task_holds==report.task_drops&&report.views_created==report.views_closed&&report.deaths==1);
 CHECK(host_objects.load()==1);std::puts("PASS: actual diagnostic IOService shell on real native16 core/VM with software IOKit peers; open refusals, 2 sessions, task imports, constrained maps, forced revocation, client death, service stop and stale ports; 2 uncertain-unmap retention controls");
}
