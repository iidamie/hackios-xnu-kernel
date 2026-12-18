/* SPDX-License-Identifier: MIT */
#include "Ace6DeviceInfo.h"
static void scanout_iokit_case(unsigned kind){
 NativeAdrenoRing ring;Ace6FrozenNopIb fixed;uint32_t words[8192]{},fences[16]{};unsigned kicks=0;
 NativeAdrenoRingIo io{&kicks,[](void *p,uint32_t,uint32_t){++*static_cast<unsigned *>(p);return 0;},[](void *,uint32_t,uint32_t *p){*p=0;return 0;},[](void *){return 0;},nullptr,nullptr,nullptr};NativeAdrenoRingCache cache{};
 CHECK(!ring.attach(&io,&cache,words,sizeof words,A830_GPU_VA_RING,fences,sizeof fences,A830_GPU_VA_MEMPTRS));uint32_t seed[23]{},at=0,seen=0;
 CHECK(!Ace6MemWriteExpected(seed)&&!ring.submitRaw(seed,10,&at)&&!ring.submitRaw(seed+10,2,&at)&&!ring.submit(seed+12,4,&at));fences[0]=23;fences[1]=1;CHECK(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);kicks=0;
 auto facts=Ace6AutomaticDeviceInfo();PublishedPeer p;p.command=&ring;p.fixed=&fixed;p.fill_profile=true;p.automatic_profile=true;p.facts=&facts;p.start();auto *client=openClient();
 Ace6DisplayClientInfo display{};
 CHECK(invoke(client,Ace6DisplayMethodAcquire,nullptr,0,&display,sizeof display)==kIOReturnUnsupported&&host_display_lease.cpuMayWrite());host_scanout_enabled=true;
 host_task=reinterpret_cast<void *>(3);CHECK(invoke(client,Ace6DisplayMethodAcquire,nullptr,0,&display,sizeof display)==kIOReturnNotPermitted);host_task=reinterpret_cast<void *>(2);
 CHECK(!invoke(client,Ace6DisplayMethodAcquire,nullptr,0,&display,sizeof display)&&display.address&&display.bytes==65536&&display.width==128&&!host_display_lease.cpuMayWrite()&&host_maps==1);
 CHECK(invoke(client,Ace6DisplayMethodAcquire,nullptr,0,&display,sizeof display)!=0);
 NativeAdrenoAbiBoAlloc a{16384,12,0};NativeAdrenoAbiBoAllocReply cmd{},target{};CHECK(!invoke(client,NativeAdrenoMethodBoAlloc,a,cmd));auto *code=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());
 NativeAdrenoAbiBoMap cm{cmd.handle,0x800000,1,0,2,0};NativeAdrenoAbiBoMapReply mapped{};CHECK(!invoke(client,NativeAdrenoMethodBoMap,cm,mapped));
 if(kind!=1){NativeAdrenoAbiBoImport imp{display.address,display.bytes};CHECK(!invoke(client,NativeAdrenoMethodBoImport,imp,target)&&!fixture.imports_live);NativeAdrenoAbiBoMap tm{target.handle,0x820000,3,0,2,0};CHECK(!invoke(client,NativeAdrenoMethodBoMap,tm,mapped));
  uint32_t header=0;CHECK(AdrenoPM4Type7(0x3d,5,&header)==AdrenoPM4Success);code[0]=header;code[1]=0x820008;code[2]=0;code[3]=0x12345678;code[4]=0;code[5]=0xfedcba98;
  const unsigned rounds=kind?1:8;
  for(unsigned n=0;n<rounds;++n){NativeAdrenoAbiSubmit request{};request.buffer_count=1;request.buffers[0]={cmd.handle,0x800000,24};NativeAdrenoAbiSubmitReply reply{};CHECK(!invoke(client,NativeAdrenoMethodSubmit,request,reply)&&reply.fence==n+2&&host_display_submits==n+1);
   NativeAdrenoAbiBoFree busy{target.handle};CHECK(invoke(client,NativeAdrenoMethodBoFree,busy)==kIOReturnBusy);
   NativeAdrenoAbiWaitFence wait{reply.fence,0};CHECK(invoke(client,NativeAdrenoMethodWaitFence,wait)==kIOReturnTimeout);
   fences[0]=ring.writeIndex();fences[1]=fences[3]=uint32_t(reply.fence);CHECK(!invoke(client,NativeAdrenoMethodWaitFence,wait)&&host_display_completes==n+1);
  }
 }
 if(kind==2)host_unmap_fail=true;if(kind==3)host_display_end_fail=true;
 const auto status=client->clientClose();
 if(kind==2||kind==3){CHECK(status!=0&&get(&g.lost)&&!host_display_lease.cpuMayWrite()&&!host_display_ends&&host_task_refs);p.stop(false);_exit(0);}
 CHECK(!status&&host_display_lease.cpuMayWrite()&&host_display_ends==1&&!host_maps);client->release();p.stop();CHECK(fixed.canReturn()&&fixture.live.empty()&&fixture.metadata.empty()&&!fixture.imports_live&&!host_task_refs);
 CHECK(ring.wait(ring.lastSubmitted(),nullptr,0,&seen)==NativeAdrenoRingFenceComplete&&!ring.detach());
}
int main(){for(unsigned n=0;n<4;++n){pid_t child=fork();CHECK(child>=0);if(!child){scanout_iokit_case(n);_exit(0);}int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}puts("PASS: actual native16 IOKit display acquire/map, default-off/task checks, eight automatic fenced jobs, process-close map revocation and restore; failed unmap/restore retain display ownership; GPU/display modeled");}
