int main(){
 BoardRuntimePeer b;b.fill_mode=true;b.copy_mode=true;board=&b;b.p.allocate();CHECK(!b.p.prepare());b.p.expose();CHECK(!b.p.owner.attach(b.p.adapter.programmer()));
 b.thread=std::thread([&]{host_task=kernel_task;b.owner_thread=current_thread();const Ace6FixedNopRuntimeOps ops{&b,BoardRuntimePeer::owner,BoardRuntimePeer::stopped,BoardRuntimePeer::roots,BoardRuntimePeer::live,BoardRuntimePeer::halted};
  CHECK(!hakios_ace6_gpu_fixed_prepare(&ops));b.masters=false;b.resident=true;CHECK(!hakios_ace6_gpu_fixed_work());
  CHECK(fixed_ran&&fixed_ib.fill()->verified()&&fixed_completions==1&&!ace6_native_client_iokit_can_return());b.masters=true;
  CHECK(!hakios_ace6_gpu_fixed_retire()&&ace6_native_client_iokit_can_return());b.p.stopped=true;CHECK(!b.p.owner.detachAfterStop());b.p.clearRoots();b.root=true;CHECK(!b.p.owner.retireAfterRootsCleared());
  CHECK(!fixed_gate.retire()&&!hakios_ace6_gpu_cp_release_commands(&fixed_gate));b.memory.nop_checked=0x38000;b.memory.released=1;b.p.release();hakios_ace6_gpu_fixed_report();uint32_t diag[4]{};CHECK(hakios_ace6_gpu_fill_diagnostic(0,diag)&&diag[0]==10&&!diag[1]);CHECK(hakios_ace6_gpu_fill_diagnostic(7,diag)&&diag[2]==0&&diag[3]==1);CHECK(!hakios_ace6_gpu_fill_diagnostic(32,diag));});
 const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);while(!get(&g.published)&&std::chrono::steady_clock::now()<deadline)std::this_thread::yield();CHECK(get(&g.published));
 auto *client=openClient();NativeAdrenoAbiDeviceInfo facts{};CHECK(!invoke(client,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&facts,sizeof(facts)));CHECK(!client->clientClose());client->release();client=openClient();CHECK(!invoke(client,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&facts,sizeof(facts)));
 NativeAdrenoAbiBoAllocReply bo[6]{};uint32_t *data[6]{};
 for(unsigned n=0;n<6;++n){NativeAdrenoAbiBoAlloc a{Ace6CopyBoBytes[n],12,0};CHECK(!invoke(client,NativeAdrenoMethodBoAlloc,a,bo[n]));data[n]=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());NativeAdrenoAbiBoMap m{bo[n].handle,Ace6CopyBoVa[n],n==4?3u:1u,0,2,0};NativeAdrenoAbiBoMapReply reply{};CHECK(!invoke(client,NativeAdrenoMethodBoMap,m,reply));}
 for(unsigned n=1024;n<5120;++n)data[3][n]=Ace6TransferCopyPattern(n-1024);
 memcpy(data[5],Ace6CopyOriginal,sizeof(Ace6CopyOriginal));memcpy(data[2],Ace6CopyPrivate+Ace6CopyCodeOffsets[1]/4,Ace6CopyCodeBytes[1]);memcpy(data[2]+Ace6CopyCodeBytes[1]/4,Ace6CopyPrivate+Ace6CopyCodeOffsets[2]/4,Ace6CopyCodeBytes[2]);b.source=data[4];b.copy_source=data[3];
 NativeAdrenoAbiSubmit in{};in.buffer_count=1;in.buffers[0]={bo[5].handle,Ace6CopyBoVa[5],836};NativeAdrenoAbiSubmitReply reply{};CHECK(!invoke(client,NativeAdrenoMethodSubmit,in,reply)&&reply.fence==2);
 NativeAdrenoAbiWaitFence wait{2,100000000};CHECK(!invoke(client,NativeAdrenoMethodWaitFence,wait));
 for(unsigned n=0;n<65536/4;++n){CHECK(data[3][n]==(n>=1024&&n<5120?Ace6TransferCopyPattern(n-1024):0u));CHECK(data[4][n]==(n>=2048&&n<6144?Ace6TransferCopyPattern(n-2048):0u));}
 for(unsigned n=0;n<6;++n){NativeAdrenoAbiBoFree free{bo[n].handle};CHECK(!invoke(client,NativeAdrenoMethodBoFree,free));}
 CHECK(!client->clientClose());client->release();b.thread.join();CHECK(b.writes==1&&fixed_gate.retired()&&fixture.live.empty()&&fixture.metadata.empty()&&!host_task_refs.load());
 puts("PASS: actual standard-copy board runtime, private three-stream doorbell proof, real IOKit/native16/submit/ring, fence completion callback, two full 64 KiB guarded buffers, CP stop, GMU/master-stop ordering, roots and all backing retirement; GPU/firmware writes modeled only");
}
