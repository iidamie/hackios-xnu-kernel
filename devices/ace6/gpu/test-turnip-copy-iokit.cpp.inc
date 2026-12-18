#include "Ace6DeviceInfo.h"
static void copy_case(unsigned kind){
 NativeAdrenoRing ring;Ace6FrozenNopIb fixed;uint32_t words[8192]{},fences[16]{};unsigned kicks=0;
 NativeAdrenoRingIo io{&kicks,[](void *v,uint32_t,uint32_t){++*static_cast<unsigned *>(v);return 0;},[](void *,uint32_t,uint32_t *v){*v=0;return 0;},[](void *){return 0;},nullptr,nullptr,nullptr};NativeAdrenoRingCache cache{};
 CHECK(!ring.attach(&io,&cache,words,sizeof(words),A830_GPU_VA_RING,fences,sizeof(fences),A830_GPU_VA_MEMPTRS));
 uint32_t seed[23]{},at=0;CHECK(!Ace6MemWriteExpected(seed)&&!ring.submitRaw(seed,10,&at)&&!ring.submitRaw(seed+10,2,&at)&&!ring.submit(seed+12,4,&at));fences[0]=23;fences[1]=1;uint32_t seen=0;CHECK(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);kicks=0;
 auto info=Ace6DiagnosticDeviceInfo();PublishedPeer p;p.command=&ring;p.fixed=&fixed;p.fill_profile=true;p.copy_profile=true;p.facts=&info;p.start();uint32_t diagnostic[48]{};fixed.fill()->watch(diagnostic);
 auto *private_words=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());
 auto *client=openClient();NativeAdrenoAbiDeviceInfo facts{};CHECK(!invoke(client,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&facts,sizeof(facts)));CHECK(!client->clientClose());client->release();client=openClient();CHECK(!invoke(client,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&facts,sizeof(facts)));
 NativeAdrenoAbiBoAllocReply bo[6]{};uint32_t *data[6]{};
 for(unsigned n=0;n<6;++n){NativeAdrenoAbiBoAlloc a{Ace6CopyBoBytes[n],12,0};CHECK(!invoke(client,NativeAdrenoMethodBoAlloc,a,bo[n]));data[n]=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());NativeAdrenoAbiBoMap m{bo[n].handle,Ace6CopyBoVa[n],n==4?(kind==10?1u:3u):1u,0,2,0};NativeAdrenoAbiBoMapReply out{};CHECK(!invoke(client,NativeAdrenoMethodBoMap,m,out));}
 for(unsigned n=1024;n<5120;++n)data[3][n]=Ace6TransferCopyPattern(n-1024);
 memcpy(data[5],Ace6CopyOriginal,sizeof(Ace6CopyOriginal));memcpy(data[2],Ace6CopyPrivate+Ace6CopyCodeOffsets[1]/4,Ace6CopyCodeBytes[1]);memcpy(data[2]+Ace6CopyCodeBytes[1]/4,Ace6CopyPrivate+Ace6CopyCodeOffsets[2]/4,Ace6CopyCodeBytes[2]);
 NativeAdrenoAbiSubmit in{};in.buffer_count=1;in.buffers[0]={bo[5].handle,Ace6CopyBoVa[5],836};NativeAdrenoAbiSubmitReply out{0xfeedface};
 if(kind==10){CHECK(invoke(client,NativeAdrenoMethodSubmit,in,out)==kIOReturnBadArgument&&!kicks&&!fixed.fill()->held&&diagnostic[1]==3);
  for(unsigned n=0;n<6;++n){NativeAdrenoAbiBoFree drop{bo[n].handle};CHECK(!invoke(client,NativeAdrenoMethodBoFree,drop));}CHECK(!client->clientClose());client->release();p.stop();CHECK(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);CHECK(!ring.detach());return;}
 if((kind>=1&&kind<=6)||kind==11){
  if(kind==1)data[5][0]^=1;if(kind==2)data[2][0]^=1;if(kind==3)data[4][0]=1;if(kind==4)in.reserved=1;if(kind==5)in.buffers[0].bytes=832;if(kind==6)in.buffers[0].handle=bo[0].handle;if(kind==11)data[3][1024]^=1;
  CHECK(invoke(client,NativeAdrenoMethodSubmit,in,out)==kIOReturnBadArgument&&out.fence==0xfeedface&&!kicks&&!fixed.fill()->held);
  const unsigned reason[]={0,5,6,8,1,4,4,0,0,0,0,10};CHECK(diagnostic[0]==200&&diagnostic[1]==reason[kind]);
  data[5][0]=Ace6CopyOriginal[0];data[2][0]=Ace6CopyPrivate[Ace6CopyCodeOffsets[1]/4];data[4][0]=0;data[3][1024]=Ace6TransferCopyPattern(0);in.reserved=0;in.buffers[0]={bo[5].handle,Ace6CopyBoVa[5],836};
 }
 CHECK(!invoke(client,NativeAdrenoMethodSubmit,in,out)&&out.fence==2&&kicks==1&&ring.writeIndex()==97&&fixed.fill()->held==6&&!fixed.fill()->retired);
 CHECK(!memcmp(private_words,Ace6CopyPrivate,sizeof(Ace6CopyPrivate)));data[5][0]=0;data[2][0]=0;CHECK(!memcmp(private_words,Ace6CopyPrivate,sizeof(Ace6CopyPrivate)));
 NativeAdrenoAbiBoFree free{bo[4].handle};CHECK(invoke(client,NativeAdrenoMethodBoFree,free)==kIOReturnBusy);
 NativeAdrenoAbiWaitFence wait{2,0};CHECK(invoke(client,NativeAdrenoMethodWaitFence,wait)==kIOReturnTimeout);
 wait.timeout_ns=100000001;CHECK(invoke(client,NativeAdrenoMethodWaitFence,wait)==kIOReturnBadArgument);wait.timeout_ns=100000000;
 memcpy(data[4]+2048,data[3]+1024,16384);
 if(kind==7)data[4][0]=1;if(kind==8)private_words[0]^=1;if(kind==9)g.command_proofs.completed=[](void *){return -1;};if(kind==12)data[3][1024]^=1;
 fences[0]=97;fences[1]=2;fences[3]=2;
 if((kind>=7&&kind<=9)||kind==12){CHECK(invoke(client,NativeAdrenoMethodWaitFence,wait)!=0&&!fixed.fill()->verified()&&fixed.fill()->held>fixed.fill()->retired);CHECK(diagnostic[0]==0xffff&&diagnostic[14]==((kind==7||kind==12)?8u:kind==8?7u:9u));p.stop(false);_exit(0);}
 CHECK(!invoke(client,NativeAdrenoMethodWaitFence,wait)&&fixed.fill()->verified()&&fixed.fill()->retired==6&&fixed.fill()->timed_waits);
 CHECK(!invoke(client,NativeAdrenoMethodWaitFence,wait));CHECK(diagnostic[14]==0&&diagnostic[15]==1&&diagnostic[10]==6&&diagnostic[11]==6);
 for(unsigned n=0;n<6;++n){NativeAdrenoAbiBoFree drop{bo[n].handle};CHECK(!invoke(client,NativeAdrenoMethodBoFree,drop));}
 CHECK(!client->clientClose());client->release();p.stop();CHECK(fixed.canReturn());CHECK(ring.wait(2,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);CHECK(!ring.detach());CHECK(!host_maps.load()&&!host_task_refs.load()&&host_objects.load()==1);
}
int main(){
 for(unsigned n=0;n<13;++n){pid_t child=fork();CHECK(child>=0);if(!child){copy_case(n);std::fflush(stdout);_exit(0);}int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 puts("PASS: actual IOKit/native16 fixed standard-copy adapter; two connections, private three-stream freeze, 8 request refusals including read-only target; read-only internal BOs accepted, source-mutation isolation, fence 2/WPTR97, bounded waits, six BO holds/retirements and complete teardown; 4 retained mismatch/completion controls; GPU writes modeled only");
}
