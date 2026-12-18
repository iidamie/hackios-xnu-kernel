#include "Ace6DeviceInfo.h"
static void render_case(unsigned kind){
 NativeAdrenoRing ring;Ace6FrozenNopIb fixed;uint32_t words[8192]{},fences[16]{};unsigned kicks=0;
 NativeAdrenoRingIo io{&kicks,[](void *v,uint32_t,uint32_t){++*static_cast<unsigned *>(v);return 0;},[](void *,uint32_t,uint32_t *v){*v=0;return 0;},[](void *){return 0;},nullptr,nullptr,nullptr};NativeAdrenoRingCache cache{};
 CHECK(!ring.attach(&io,&cache,words,sizeof(words),A830_GPU_VA_RING,fences,sizeof(fences),A830_GPU_VA_MEMPTRS));
 uint32_t seed[23]{},at=0;CHECK(!Ace6MemWriteExpected(seed)&&!ring.submitRaw(seed,10,&at)&&!ring.submitRaw(seed+10,2,&at)&&!ring.submit(seed+12,4,&at));fences[0]=23;fences[1]=1;uint32_t seen=0;CHECK(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);kicks=0;
 auto info=Ace6DiagnosticDeviceInfo();PublishedPeer p;p.command=&ring;p.fixed=&fixed;p.fill_profile=true;p.render_profile=true;p.facts=&info;p.start();
 auto *private_words=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());uint32_t diagnostics[112]{};fixed.fill()->watch(diagnostics);
 auto *client=openClient();NativeAdrenoAbiDeviceInfo facts{};CHECK(!invoke(client,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&facts,sizeof(facts)));CHECK(!client->clientClose());client->release();client=openClient();CHECK(!invoke(client,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&facts,sizeof(facts)));
 NativeAdrenoAbiBoAllocReply bo[8]{};uint32_t *data[8]{};
 for(unsigned n=0;n<8;++n){NativeAdrenoAbiBoAlloc alloc{Ace6RenderBoBytes[n],12,0};CHECK(!invoke(client,NativeAdrenoMethodBoAlloc,alloc,bo[n]));data[n]=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());const unsigned permissions=(n==3||n==4)?3u:1u;
  NativeAdrenoAbiBoMap m{bo[n].handle,Ace6RenderBoVa[n],kind==3&&n==3?1u:permissions,0,2,0};NativeAdrenoAbiBoMapReply reply{};CHECK(!invoke(client,NativeAdrenoMethodBoMap,m,reply));}
 for(const auto &word:Ace6RenderInput){unsigned n=0;while(n<8&&word.index*4>=Ace6RenderBoOffsets[n]+Ace6RenderBoBytes[n])++n;CHECK(n<8);data[n][word.index-Ace6RenderBoOffsets[n]/4]=word.value;}
 NativeAdrenoAbiSubmit in{};in.buffer_count=1;in.buffers[0]={bo[5].handle,Ace6RenderBoVa[5],1348};NativeAdrenoAbiSubmitReply reply{0xfeedface};
 if(kind>=1&&kind<=3){if(kind==1)data[1][0x1000/4]^=1;if(kind==2)data[5][0]^=1;
  CHECK(invoke(client,NativeAdrenoMethodSubmit,in,reply)==kIOReturnBadArgument&&reply.fence==0xfeedface&&!kicks&&!fixed.fill()->held);CHECK(diagnostics[1]==(kind==3?3u:11u));
  for(unsigned n=0;n<8;++n){NativeAdrenoAbiBoFree drop{bo[n].handle};CHECK(!invoke(client,NativeAdrenoMethodBoFree,drop));}CHECK(!client->clientClose());client->release();p.stop();CHECK(fixed.canReturn());CHECK(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);CHECK(!ring.detach());return;}
 CHECK(!invoke(client,NativeAdrenoMethodSubmit,in,reply)&&reply.fence==2&&kicks==1&&ring.writeIndex()==97&&fixed.fill()->held==8);
 uint64_t ib=0;uint32_t dwords=0;CHECK(!ring.ibBefore(97-NativeAdrenoRingFramedFenceWords,&ib,&dwords)&&ib==0xc44000&&dwords==337);
 size_t sparse=0,relocation=0;for(unsigned n=0;n<327680/4;++n){uint32_t want=0;if(sparse<sizeof(Ace6RenderInput)/sizeof(Ace6RenderInput[0])&&Ace6RenderInput[sparse].index==n)want=Ace6RenderInput[sparse++].value;if(relocation<sizeof(Ace6RenderRelocations)/sizeof(Ace6RenderRelocations[0])&&Ace6RenderRelocations[relocation].index==n)want=Ace6RenderRelocations[relocation++].value;CHECK(private_words[n]==want);}
 const uint32_t private_shader=private_words[0x9000/4];data[1][0x1000/4]^=1;data[5][0]=0;CHECK(private_words[0x9000/4]==private_shader);
 NativeAdrenoAbiBoFree drop{bo[4].handle};CHECK(invoke(client,NativeAdrenoMethodBoFree,drop)==kIOReturnBusy);NativeAdrenoAbiWaitFence wait{2,0};CHECK(invoke(client,NativeAdrenoMethodWaitFence,wait)==kIOReturnTimeout);
 for(unsigned n=0;n<4096;++n)data[4][1024+n]=((n%64)^(n/64))&8?0xff00ff00u:0xff0000ffu;data[3][0]^=1;
 if(kind==4)data[4][1024]^=1;if(kind==5)private_words[0x9000/4]^=1;if(kind==6)g.command_proofs.completed=[](void *){return -1;};
 fences[0]=97;fences[1]=2;fences[3]=2;wait.timeout_ns=100000000;
 if(kind>=4){CHECK(invoke(client,NativeAdrenoMethodWaitFence,wait)!=0&&!fixed.fill()->verified()&&fixed.fill()->held==8&&!fixed.fill()->retired);p.stop(false);_exit(0);}
 CHECK(!invoke(client,NativeAdrenoMethodWaitFence,wait)&&fixed.fill()->verified()&&fixed.fill()->retired==8&&fixed.fill()->output_fnv==UINT64_C(0x5f9f83fa59c37325));
 for(unsigned n=0;n<8;++n){NativeAdrenoAbiBoFree free{bo[n].handle};CHECK(!invoke(client,NativeAdrenoMethodBoFree,free));}CHECK(!client->clientClose());client->release();p.stop();CHECK(fixed.canReturn());CHECK(ring.wait(2,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);CHECK(!ring.detach());CHECK(fixture.live.empty()&&fixture.metadata.empty()&&!host_task_refs.load());
}
int main(){for(unsigned kind=0;kind<7;++kind){pid_t child=fork();CHECK(child>=0);if(!child){render_case(kind);std::fflush(stdout);_exit(0);}int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 puts("PASS: actual IOKit/native16 exact-render adapter; full 320 KiB private relocated graphics/shader image, 3 pre-submit refusals, original shader/code mutation isolation, fence2/WPTR97, 4096 checker pixels and 48 KiB guards, 8 BO retirement and 3 retained controls; GPU rasterization modeled only");}
