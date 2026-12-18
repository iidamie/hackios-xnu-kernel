#include "Ace6DeviceInfo.h"
static void auto_case(unsigned kind){
 NativeAdrenoRing ring;Ace6FrozenNopIb fixed;uint32_t words[8192]{},fences[16]{};unsigned kicks=0;
 NativeAdrenoRingIo io{&kicks,[](void *v,uint32_t,uint32_t){++*static_cast<unsigned *>(v);return 0;},[](void *,uint32_t,uint32_t *v){*v=0;return 0;},[](void *){return 0;},nullptr,nullptr,nullptr};NativeAdrenoRingCache cache{};CHECK(!ring.attach(&io,&cache,words,sizeof(words),A830_GPU_VA_RING,fences,sizeof(fences),A830_GPU_VA_MEMPTRS));
 uint32_t seed[23]{},at=0;CHECK(!Ace6MemWriteExpected(seed)&&!ring.submitRaw(seed,10,&at)&&!ring.submitRaw(seed+10,2,&at)&&!ring.submit(seed+12,4,&at));fences[0]=23;fences[1]=1;uint32_t seen=0;CHECK(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);kicks=0;
 auto facts=Ace6AutomaticDeviceInfo();PublishedPeer p;p.command=&ring;p.fixed=&fixed;p.fill_profile=true;p.automatic_profile=true;p.facts=&facts;p.start();
 auto *private_words=static_cast<uint32_t *>(fixture.live[fixture.live.size()-2]->getBytesNoCopy());auto *client=openClient();NativeAdrenoAbiDeviceInfo info{};CHECK(!invoke(client,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&info,sizeof(info))&&info.va_size==0x400000);CHECK(!client->clientClose());client->release();client=openClient();CHECK(!invoke(client,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&info,sizeof(info)));
 NativeAdrenoAbiBoAllocReply bo[8]{};uint32_t *data[8]{};for(unsigned n=0;n<8;++n){NativeAdrenoAbiBoAlloc a{Ace6RenderBoBytes[n],12,0};CHECK(!invoke(client,NativeAdrenoMethodBoAlloc,a,bo[n]));data[n]=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());NativeAdrenoAbiBoMap m{bo[n].handle,Ace6RenderBoVa[n],(n==3||n==4)?3u:1u,0,2,0};NativeAdrenoAbiBoMapReply out{};CHECK(!invoke(client,NativeAdrenoMethodBoMap,m,out));}
 for(const auto &v:Ace6RenderInput){unsigned n=0;while(v.index*4>=Ace6RenderBoOffsets[n]+Ace6RenderBoBytes[n])++n;data[n][v.index-Ace6RenderBoOffsets[n]/4]=v.value;}
 NativeAdrenoAbiSubmit in{};in.buffer_count=1;in.buffers[0]={bo[5].handle,Ace6RenderBoVa[5],1348};

 if(kind==3){memset(data[1],0,Ace6RenderBoBytes[1]);uint32_t h=0;CHECK(AdrenoPM4Type4(0xab0a,2,&h)==AdrenoPM4Success);data[5][0]=h;data[5][1]=(Ace6RenderBoVa[1]+0x1000)|3;data[5][2]=0;CHECK(AdrenoPM4Type7(0x32,3,&h)==AdrenoPM4Success);data[5][3]=h;data[5][4]=(1u<<22)|(1u<<16)|(4u<<18)|(1u<<14);data[5][5]=0;data[5][6]=0;data[5][7]=h;data[5][8]=(1u<<22)|(1u<<16)|(4u<<18);data[5][9]=16;data[5][10]=0;in.buffers[0].bytes=44;}
 for(unsigned frame=0;frame<3;++frame){if(kind==3){auto *t=data[1]+0x1000/4;t[0]=Ace6RenderBoVa[0]+frame*64;t[1]=0x120000;t[2]=(8+frame)|(8<<15);t[3]=0x30;t[6]=64*8;t[16]=2;}else{data[1][0x1000/4]^=0x100+frame;data[5][3]=0x19+frame;}
  NativeAdrenoAbiSubmitReply reply{};CHECK(!invoke(client,NativeAdrenoMethodSubmit,in,reply)&&reply.fence==frame+2);CHECK(kicks==frame+1);
  NativeAdrenoAbiSubmitReply pending{};CHECK(invoke(client,NativeAdrenoMethodSubmit,in,pending)==kIOReturnBusy&&kicks==frame+1);
  NativeAdrenoAbiWaitFence wait{reply.fence,0};CHECK(invoke(client,NativeAdrenoMethodWaitFence,wait)==kIOReturnTimeout);const uint32_t saved=data[1][0x1000/4];data[1][0x1000/4]^=1;CHECK(private_words[(0x808000+0x1000-0x800000)/4]==saved);
  if(kind==1)private_words[0x9000/4]^=1;if(kind==2)g.command_proofs.completed=[](void *){return -1;};
  fences[0]=ring.writeIndex();fences[1]=uint32_t(reply.fence);fences[3]=uint32_t(reply.fence);wait.timeout_ns=100000000;
  if(kind==1||kind==2){CHECK(invoke(client,NativeAdrenoMethodWaitFence,wait)!=0&&fixed.fill()->outstanding());p.stop(false);_exit(0);}
  CHECK(!invoke(client,NativeAdrenoMethodWaitFence,wait)&&fixed.fill()->automatic().completed==frame+1&&!fixed.fill()->outstanding());
 }
 CHECK(fixed.fill()->automatic().submits==3&&fixed.fill()->automatic().completed==3&&fixed.fill()->held==24&&fixed.fill()->retired==24);
 if(kind==3){const auto &a=fixed.fill()->automatic();CHECK(a.descriptor_tables==3&&a.texture_descriptors==3&&a.sampler_descriptors==3);}
 for(unsigned n=0;n<8;++n){NativeAdrenoAbiBoFree free{bo[n].handle};CHECK(!invoke(client,NativeAdrenoMethodBoFree,free));}CHECK(!client->clientClose());client->release();p.stop();CHECK(fixed.canReturn());CHECK(ring.wait(4,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);CHECK(!ring.detach());CHECK(fixture.live.empty()&&fixture.metadata.empty()&&!host_task_refs.load());
}
int main(){for(unsigned kind=0;kind<4;++kind){pid_t child=fork();CHECK(child>=0);if(!child){auto_case(kind);std::fflush(stdout);_exit(0);}int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 puts("PASS: actual IOKit/native16 automatic runtime planning, sequential changed graphics and bindless texture submissions; no captured-frame oracle; fences2..4, complete BO holds/retirement, source mutation isolation, private corruption/completion retention; GPU modeled, application pixel checks separate");}
