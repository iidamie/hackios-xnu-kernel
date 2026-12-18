int main(){
 BoardRuntimePeer b;b.fill_mode=true;b.automatic_mode=true;board=&b;b.p.allocate();CHECK(!b.p.prepare());b.p.expose();CHECK(!b.p.owner.attach(b.p.adapter.programmer()));
 b.thread=std::thread([&]{host_task=kernel_task;b.owner_thread=current_thread();const Ace6FixedNopRuntimeOps ops{&b,BoardRuntimePeer::owner,BoardRuntimePeer::stopped,BoardRuntimePeer::roots,BoardRuntimePeer::live,BoardRuntimePeer::halted};
  CHECK(!hakios_ace6_gpu_fixed_prepare(&ops));b.masters=false;b.resident=true;
  CHECK(!hakios_ace6_gpu_fixed_work());
  const auto &queue=fixed_ib.fill()->automatic();
  CHECK(fixed_completions==4&&queue.completed==4&&queue.mutable_rgba16_completed==1);
  CHECK(queue.tiled_tail_completed==1&&queue.rejections==1);
  CHECK(queue.peak_mapped_bytes==0x50000+0x60000&&queue.peak_window_end==0x260000);
  CHECK(queue.imported_reads==1&&queue.held==33&&queue.retired==queue.held);
  b.masters=true;CHECK(!hakios_ace6_gpu_fixed_retire()&&ace6_native_client_iokit_can_return());b.p.stopped=true;CHECK(!b.p.owner.detachAfterStop());b.p.clearRoots();b.root=true;CHECK(!b.p.owner.retireAfterRootsCleared());CHECK(!fixed_gate.retire()&&!hakios_ace6_gpu_cp_release_commands(&fixed_gate));b.memory.nop_checked=0x38000;b.memory.released=1;b.p.release();hakios_ace6_gpu_fixed_report();});
 const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(15);while(!get(&g.published)&&std::chrono::steady_clock::now()<deadline)std::this_thread::yield();CHECK(get(&g.published));
 NativeAdrenoAbiDeviceInfo facts{};
 auto openDevice=[&](){
  auto *client=openClient();
  CHECK(!invoke(client,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&facts,sizeof(facts)));
  CHECK(facts.va_size==0x400000);
  return client;
 };
 // Only the last logical device submits the render workload in this fixture.
 for(unsigned session=1;session<Ace6ComputeChain::StandardSessionGoal;++session){
  auto *probe=openDevice();
  CHECK(!probe->clientClose());
  probe->release();
 }
 auto *client=openDevice();
 NativeAdrenoAbiBoAllocReply bo[8]{};uint32_t *data[8]{};for(unsigned n=0;n<8;++n){NativeAdrenoAbiBoAlloc a{Ace6RenderBoBytes[n],12,0};CHECK(!invoke(client,NativeAdrenoMethodBoAlloc,a,bo[n]));data[n]=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());NativeAdrenoAbiBoMap m{bo[n].handle,Ace6RenderBoVa[n],n==3||n==4?3u:1u,0,2,0};NativeAdrenoAbiBoMapReply mapped{};CHECK(!invoke(client,NativeAdrenoMethodBoMap,m,mapped));}
 for(const auto &v:Ace6RenderInput){unsigned n=0;while(v.index*4>=Ace6RenderBoOffsets[n]+Ace6RenderBoBytes[n])++n;data[n][v.index-Ace6RenderBoOffsets[n]/4]=v.value;}
 for(unsigned frame=0;frame<3;++frame){data[1][0x1000/4]^=0x20+frame;NativeAdrenoAbiSubmit in{};in.buffer_count=1;in.buffers[0]={bo[5].handle,Ace6RenderBoVa[5],1348};NativeAdrenoAbiSubmitReply reply{};CHECK(!invoke(client,NativeAdrenoMethodSubmit,in,reply)&&reply.fence==frame+2);NativeAdrenoAbiWaitFence wait{reply.fence,100000000};CHECK(!invoke(client,NativeAdrenoMethodWaitFence,wait));}
 // Replay the 256x192 A8xx view over an exact-size imported surface.
 NativeAdrenoAbiBoImport imported{0x50000000,0x60*4096};
 NativeAdrenoAbiBoAllocReply im{};
 CHECK(!invoke(client,NativeAdrenoMethodBoImport,imported,im)&&get(&g.bo_imports)==1);
 const uint32_t textureVa=uint32_t(facts.va_start)+0x200000;
 NativeAdrenoAbiBoMap imap{im.handle,textureVa,3,0,2,0};
 NativeAdrenoAbiBoMapReply mapped_import{};
 CHECK(!invoke(client,NativeAdrenoMethodBoMap,imap,mapped_import));
 const uint32_t view[16]={textureVa,0x00120000,0x00600100,0x00358c62,3,0x80000000,0x03004000,0x60};
 memcpy(data[1],view,sizeof(view));
 // The second view ends exactly at the BO tail. Its layer stride includes mip 0.
 const uint32_t tailView[16]={textureVa+0x50000,0x120000,128|(128<<15),0x358c30,3,0,0x02001000,0x60};
 memcpy(data[1]+16,tailView,sizeof(tailView));
 uint32_t indirect[]={0,0x1124000,uint32_t(Ace6RenderBoVa[1]),0};
 CHECK(AdrenoPM4Type7(0x32,3,indirect)==AdrenoPM4Success);
 memcpy(data[5],indirect,sizeof(indirect));
 NativeAdrenoAbiSubmit submit{};
 submit.buffer_count=1;
 submit.buffers[0]={bo[5].handle,Ace6RenderBoVa[5],sizeof(indirect)};
 NativeAdrenoAbiSubmitReply reply{};
 // A true overrun must retain both the rejected texture and the BO range.
 data[1][16]+=64;
 CHECK(invoke(client,NativeAdrenoMethodSubmit,submit,reply)==kIOReturnUnsupported);
 uint32_t words[4]{};
 CHECK(hakios_ace6_gpu_fill_diagnostic(16,words)&&words[0]==200&&words[1]==102);
 CHECK(hakios_ace6_gpu_fill_diagnostic(23,words)&&words[0]==1);
 for(unsigned page=12;page<16;++page){
  CHECK(hakios_ace6_gpu_fill_diagnostic(page,words));
  CHECK(!memcmp(words,data[1]+16+(page-12)*4,sizeof words));
 }
 CHECK(hakios_ace6_gpu_fill_diagnostic(18,words)&&words[0]==0x4f574e52u);
 CHECK(words[1]==Ace6RuntimeOwnerMissCrossesTail&&words[2]==data[1][16]);
 CHECK(hakios_ace6_gpu_fill_diagnostic(19,words)&&words[0]==0x10000);
 data[1][16]=tailView[0];
 CHECK(!invoke(client,NativeAdrenoMethodSubmit,submit,reply)&&reply.fence==5);
 NativeAdrenoAbiWaitFence wait{reply.fence,100000000};
 CHECK(!invoke(client,NativeAdrenoMethodWaitFence,wait));
 wait.timeout_ns=0;
 CHECK(!invoke(client,NativeAdrenoMethodWaitFence,wait));
 NativeAdrenoAbiBoFree ifree{im.handle};CHECK(!invoke(client,NativeAdrenoMethodBoFree,ifree));
 for(unsigned n=0;n<8;++n){NativeAdrenoAbiBoFree free{bo[n].handle};CHECK(!invoke(client,NativeAdrenoMethodBoFree,free));}CHECK(!client->clientClose());client->release();b.thread.join();CHECK(b.writes==4&&fixed_gate.retired()&&fixture.live.empty()&&!host_task_refs.load());
 puts("PASS: three render submissions and an imported surface with mutable RGBA16Float and tail views, paired overrun diagnostics, one completion across repeated waits, 33 BO holds retired, full board teardown with modeled GPU");
}
