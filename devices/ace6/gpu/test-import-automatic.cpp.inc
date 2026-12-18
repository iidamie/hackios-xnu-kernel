#include "Ace6DeviceInfo.h"
static void import_case(unsigned kind){
 NativeAdrenoRing ring;Ace6FrozenNopIb fixed;uint32_t words[8192]{},fences[16]{};unsigned kicks=0;
 NativeAdrenoRingIo io{&kicks,[](void *v,uint32_t,uint32_t){++*static_cast<unsigned *>(v);return 0;},[](void *,uint32_t,uint32_t *v){*v=0;return 0;},[](void *){return 0;},nullptr,nullptr,nullptr};NativeAdrenoRingCache cache{};
 CHECK(!ring.attach(&io,&cache,words,sizeof words,A830_GPU_VA_RING,fences,sizeof fences,A830_GPU_VA_MEMPTRS));uint32_t seed[23]{},at=0;CHECK(!Ace6MemWriteExpected(seed)&&!ring.submitRaw(seed,10,&at)&&!ring.submitRaw(seed+10,2,&at)&&!ring.submit(seed+12,4,&at));fences[0]=23;fences[1]=1;uint32_t seen=0;CHECK(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);kicks=0;
 auto facts=Ace6AutomaticDeviceInfo();PublishedPeer p;p.command=&ring;p.fixed=&fixed;p.fill_profile=true;p.automatic_profile=true;p.facts=&facts;p.start();
 auto *private_words=static_cast<uint32_t *>(fixture.live[fixture.live.size()-2]->getBytesNoCopy());auto *client=openClient();
 NativeAdrenoAbiBoAlloc alloc{16384,12,0};NativeAdrenoAbiBoAllocReply cmd{};CHECK(!invoke(client,NativeAdrenoMethodBoAlloc,alloc,cmd));auto *code=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());
 NativeAdrenoAbiBoMap cm{cmd.handle,0x800000,1,0,2,0};NativeAdrenoAbiBoMapReply mapped{};CHECK(!invoke(client,NativeAdrenoMethodBoMap,cm,mapped));
 fixture.write_protected_imports=kind==3;NativeAdrenoAbiBoImport imp{0x50000000,65536};NativeAdrenoAbiBoAllocReply data{};CHECK(!invoke(client,NativeAdrenoMethodBoImport,imp,data));fixture.write_protected_imports=false;
 NativeAdrenoAbiBoMap dm{data.handle,0x820000,kind==3?1u:3u,0,2,0};CHECK(!invoke(client,NativeAdrenoMethodBoMap,dm,mapped));
 NativeAdrenoAbiSubmit request{};request.buffer_count=1;request.buffers[0]={cmd.handle,0x800000,24};uint32_t h=0;CHECK(AdrenoPM4Type7(0x3d,5,&h)==AdrenoPM4Success);code[0]=h;code[1]=0x820008;code[2]=0;code[3]=0x12345678;code[4]=0;code[5]=0xfedcba98;
 if(kind==1)request.buffers[0]={data.handle,0x820000,24};
 if(kind==2){CHECK(AdrenoPM4Type7(0x3f,3,&h)==AdrenoPM4Success);code[0]=h;code[1]=0x820000;code[2]=0;code[3]=4;request.buffers[0].bytes=16;}
 if(kind==7){CHECK(AdrenoPM4Type7(0x73,5,&h)==AdrenoPM4Success);code[0]=h;code[1]=0x60000000;code[2]=0x830000;code[3]=0;code[4]=0x820008;code[5]=0;
  NativeAdrenoAbiBoAllocReply output{};CHECK(!invoke(client,NativeAdrenoMethodBoAlloc,alloc,output));NativeAdrenoAbiBoMap om{output.handle,0x830000,3,0,2,0};CHECK(!invoke(client,NativeAdrenoMethodBoMap,om,mapped));}
 const unsigned rounds=kind?1:3;import_maintain_calls=0;import_maintain_fail=0;import_maintain_ops.clear();import_maintain_bytes=0;
 for(unsigned round=0;round<rounds;++round){code[5]^=round;NativeAdrenoAbiSubmitReply reply{};if(kind==4)import_maintain_fail=1;
  const IOReturn status=invoke(client,NativeAdrenoMethodSubmit,request,reply);
  if(kind>=1&&kind<=3){CHECK(status==kIOReturnUnsupported&&kicks==0&&!fixed.fill()->outstanding()&&import_maintain_calls==0);break;}
  if(kind==4){CHECK(status!=0&&kicks==0&&fixed.fill()->outstanding()&&fixture.imports_live==1);p.stop(false);_exit(0);}
  CHECK(!status&&reply.fence==round+2&&kicks==round+1);const auto &a=fixed.fill()->automatic();CHECK(a.imported_jobs==round+1);
  CHECK(import_maintain_calls>0&&import_maintain_bytes>=65536&&import_maintain_ops.front()==(kind==7?NativeAdrenoClean:NativeAdrenoCleanInvalidate));
  CHECK(fixed.fill()->outstanding());NativeAdrenoAbiBoFree busy{data.handle};CHECK(invoke(client,NativeAdrenoMethodBoFree,busy)!=0);
  NativeAdrenoAbiWaitFence wait{reply.fence,0};const unsigned before=import_maintain_calls;CHECK(invoke(client,NativeAdrenoMethodWaitFence,wait)==kIOReturnTimeout&&import_maintain_calls==before&&a.imported_acquired==0+(kind==0?round:0));
  if(kind==5)import_maintain_fail=before+1;if(kind==6)private_words[3]^=1;
  fences[0]=ring.writeIndex();fences[1]=fences[3]=uint32_t(reply.fence);wait.timeout_ns=100000000;
  if(kind==5||kind==6){CHECK(invoke(client,NativeAdrenoMethodWaitFence,wait)!=0&&fixed.fill()->outstanding()&&fixture.imports_live==1);p.stop(false);_exit(0);}
  CHECK(!invoke(client,NativeAdrenoMethodWaitFence,wait)&&!fixed.fill()->outstanding());CHECK(a.imported_acquired==(kind==7?0u:round+1));CHECK(a.completed==round+1);
  CHECK(kind==7?import_maintain_calls==before:import_maintain_calls>before);
 }
 CHECK(!client->clientClose());client->release();p.stop();CHECK(fixed.canReturn()&&fixture.live.empty()&&fixture.metadata.empty()&&!fixture.imports_live&&!host_task_refs.load());if(kicks)CHECK(ring.wait(kind==0?4:2,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);CHECK(!ring.detach());
}
int main(){for(unsigned kind=0;kind<8;++kind){pid_t child=fork();CHECK(child>=0);if(!child){import_case(kind);std::fflush(stdout);_exit(0);}int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 puts("PASS: actual native16/IOKit imported data jobs, 3 sequential writes and imported reads, physical pre/post maintenance after real-model fence, busy free, RO/executable input refusals and publication/acquisition/private-corruption retention; GPU/cache peers modeled");}
