#include "Ace6DeviceInfo.h"
static void fill_case(unsigned kind){
 NativeAdrenoRing ring;Ace6FrozenNopIb fixed;uint32_t words[8192]{},fences[16]{};unsigned kicks=0;
 NativeAdrenoRingIo io{&kicks,[](void *v,uint32_t,uint32_t){++*static_cast<unsigned *>(v);return 0;},[](void *,uint32_t,uint32_t *v){*v=0;return 0;},[](void *){return 0;},nullptr,nullptr,nullptr};NativeAdrenoRingCache cache{};
 CHECK(!ring.attach(&io,&cache,words,sizeof(words),A830_GPU_VA_RING,fences,sizeof(fences),A830_GPU_VA_MEMPTRS));
 uint32_t seed[23]{},at=0;CHECK(!Ace6MemWriteExpected(seed)&&!ring.submitRaw(seed,10,&at)&&!ring.submitRaw(seed+10,2,&at)&&!ring.submit(seed+12,4,&at));fences[0]=23;fences[1]=1;uint32_t seen=0;CHECK(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);kicks=0;
 auto info=Ace6DiagnosticDeviceInfo();PublishedPeer p;p.command=&ring;p.fixed=&fixed;p.fill_profile=true;p.facts=&info;p.start();uint32_t diagnostic[48]{};fixed.fill()->watch(diagnostic);
 auto *private_words=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());
 auto *client=openClient();NativeAdrenoAbiDeviceInfo facts{};CHECK(!invoke(client,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&facts,sizeof(facts)));CHECK(!client->clientClose());client->release();client=openClient();CHECK(!invoke(client,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&facts,sizeof(facts)));
 NativeAdrenoAbiBoAllocReply bo[5]{};uint32_t *data[5]{};
 for(unsigned n=0;n<5;++n){NativeAdrenoAbiBoAlloc a{Ace6FillBoBytes[n],12,0};CHECK(!invoke(client,NativeAdrenoMethodBoAlloc,a,bo[n]));data[n]=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());NativeAdrenoAbiBoMap m{bo[n].handle,Ace6FillBoVa[n],n==3?(kind==10?1u:3u):1u,0,2,0};NativeAdrenoAbiBoMapReply out{};CHECK(!invoke(client,NativeAdrenoMethodBoMap,m,out));}
 memcpy(data[4],Ace6FillOriginal,sizeof(Ace6FillOriginal));memcpy(data[2],Ace6FillPrivate+Ace6FillCodeOffsets[1]/4,Ace6FillCodeBytes[1]);memcpy(data[2]+Ace6FillCodeBytes[1]/4,Ace6FillPrivate+Ace6FillCodeOffsets[2]/4,Ace6FillCodeBytes[2]);
 NativeAdrenoAbiSubmit in{};in.buffer_count=1;in.buffers[0]={bo[4].handle,Ace6FillBoVa[4],812};NativeAdrenoAbiSubmitReply out{0xfeedface};
 if(kind==10){CHECK(invoke(client,NativeAdrenoMethodSubmit,in,out)==kIOReturnBadArgument&&!kicks&&!fixed.fill()->held&&diagnostic[1]==3);
  for(unsigned n=0;n<5;++n){NativeAdrenoAbiBoFree drop{bo[n].handle};CHECK(!invoke(client,NativeAdrenoMethodBoFree,drop));}CHECK(!client->clientClose());client->release();p.stop();CHECK(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);CHECK(!ring.detach());return;}
 if(kind>=1&&kind<=6){
  if(kind==1)data[4][0]^=1;if(kind==2)data[2][0]^=1;if(kind==3)data[3][0]=1;if(kind==4)in.reserved=1;if(kind==5)in.buffers[0].bytes=808;if(kind==6)in.buffers[0].handle=bo[0].handle;
  CHECK(invoke(client,NativeAdrenoMethodSubmit,in,out)==kIOReturnBadArgument&&out.fence==0xfeedface&&!kicks&&!fixed.fill()->held);
  const unsigned reason[]={0,5,6,8,1,4,4};CHECK(diagnostic[0]==200&&diagnostic[1]==reason[kind]);
  data[4][0]=Ace6FillOriginal[0];data[2][0]=Ace6FillPrivate[Ace6FillCodeOffsets[1]/4];data[3][0]=0;in.reserved=0;in.buffers[0]={bo[4].handle,Ace6FillBoVa[4],812};
 }
 CHECK(!invoke(client,NativeAdrenoMethodSubmit,in,out)&&out.fence==2&&kicks==1&&ring.writeIndex()==97&&fixed.fill()->held==5&&!fixed.fill()->retired);
 CHECK(!memcmp(private_words,Ace6FillPrivate,sizeof(Ace6FillPrivate)));data[4][0]=0;data[2][0]=0;CHECK(!memcmp(private_words,Ace6FillPrivate,sizeof(Ace6FillPrivate)));
 NativeAdrenoAbiBoFree free{bo[3].handle};CHECK(invoke(client,NativeAdrenoMethodBoFree,free)==kIOReturnBusy);
 NativeAdrenoAbiWaitFence wait{2,0};CHECK(invoke(client,NativeAdrenoMethodWaitFence,wait)==kIOReturnTimeout);
 wait.timeout_ns=100000001;CHECK(invoke(client,NativeAdrenoMethodWaitFence,wait)==kIOReturnBadArgument);wait.timeout_ns=100000000;
 for(unsigned n=1024;n<5120;++n)data[3][n]=0x6ace0120;
 if(kind==7)data[3][0]=1;if(kind==8)private_words[0]^=1;if(kind==9)g.command_proofs.completed=[](void *){return -1;};
 fences[0]=97;fences[1]=2;fences[3]=2;
 if(kind>=7){CHECK(invoke(client,NativeAdrenoMethodWaitFence,wait)!=0&&!fixed.fill()->verified()&&fixed.fill()->held>fixed.fill()->retired);CHECK(diagnostic[0]==0xffff&&diagnostic[14]==(kind==7?8u:kind==8?7u:9u));p.stop(false);_exit(0);}
 CHECK(!invoke(client,NativeAdrenoMethodWaitFence,wait)&&fixed.fill()->verified()&&fixed.fill()->retired==5&&fixed.fill()->timed_waits);
 CHECK(!invoke(client,NativeAdrenoMethodWaitFence,wait));CHECK(diagnostic[14]==0&&diagnostic[15]==1&&diagnostic[10]==5&&diagnostic[11]==5);
 for(unsigned n=0;n<5;++n){NativeAdrenoAbiBoFree drop{bo[n].handle};CHECK(!invoke(client,NativeAdrenoMethodBoFree,drop));}
 CHECK(!client->clientClose());client->release();p.stop();CHECK(fixed.canReturn());CHECK(ring.wait(2,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);CHECK(!ring.detach());CHECK(!host_maps.load()&&!host_task_refs.load()&&host_objects.load()==1);
}
int main(){
 for(unsigned n=0;n<11;++n){pid_t child=fork();CHECK(child>=0);if(!child){fill_case(n);std::fflush(stdout);_exit(0);}int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 puts("PASS: actual IOKit/native16 fixed standard-fill adapter; two connections, private three-stream freeze, 7 request refusals including read-only target; read-only internal BOs accepted, source-mutation isolation, fence 2/WPTR97, bounded waits, five BO holds/retirements and complete teardown; 3 retained mismatch/completion controls; GPU writes modeled only");
}
