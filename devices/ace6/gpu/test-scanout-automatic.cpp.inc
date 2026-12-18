/* SPDX-License-Identifier: MIT */
/* Real native16 memory, VM, client, ring and automatic planner; simulated
 * MMIO and fence peer. Device spans have no dereferenceable kernel mapping. */
struct ScanoutDescriptor final : IOMemoryDescriptor {
 uint64_t getLength()override{return 65536;}
 uint64_t getPhysicalSegment(size_t offset,size_t *length,unsigned options)override{
  CHECK(offset<65536&&!(offset&4095)&&options==kIOMemoryMapperNone);*length=65536-offset;return 0xfc800000+offset;
 }
};
struct ScanoutProof {NativeAdrenoMemory *memory=nullptr;bool held=true;};
static int owns_scanout(void *p,const NativeAdrenoMemory *m){auto &s=*static_cast<ScanoutProof *>(p);return s.held&&s.memory==m;}
static int scanout_idle(void *){return 1;}
static int scanout_done(void *){return 0;}
static void scanout_case(unsigned kind){
 Peer peer;peer.allocate();CHECK(!peer.prepare());peer.expose();CHECK(!peer.owner.attach(peer.adapter.programmer()));
 auto *vm=peer.owner.vm();NativeAdrenoRing ring;uint32_t words[8192]{},fences[16]{};unsigned kicks=0;
 NativeAdrenoRingIo io{&kicks,[](void *p,uint32_t,uint32_t){++*static_cast<unsigned *>(p);return 0;},[](void *,uint32_t,uint32_t *p){*p=0;return 0;},[](void *){return 0;},nullptr,nullptr,nullptr};NativeAdrenoRingCache cache{};
 CHECK(!ring.attach(&io,&cache,words,sizeof words,A830_GPU_VA_RING,fences,sizeof fences,A830_GPU_VA_MEMPTRS));
 uint32_t seed[23]{},at=0;CHECK(!Ace6MemWriteExpected(seed)&&!ring.submitRaw(seed,10,&at)&&!ring.submitRaw(seed+10,2,&at)&&!ring.submit(seed+12,4,&at));
 fences[0]=23;fences[1]=1;uint32_t seen=0;CHECK(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);kicks=0;vm->setFenceSource(&fences[1]);
 Ace6AutomaticSubmission automatic;uint32_t diagnostic[112]{};automatic.watch(diagnostic);bool stopped=true;
 CHECK(!automatic.prepare(vm,&stopped,[](void *){return 1;},[](void *p){return int(*static_cast<bool *>(p));}));stopped=false;
 NativeAdrenoSubmit submit;CHECK(!submit.attach(vm,&ring));NativeAdrenoUserClient core;CHECK(!core.open(NativeAdrenoAbiVersion,vm,&submit,&ring,39,36,NativeAdrenoClientMinObjects)&&!core.setScope(0,0x800000,0x400000));
 ScanoutDescriptor descriptor;NativeAdrenoScanoutMapping scan{reinterpret_cast<void *>(2),0x50000000,65536,&descriptor};core.setScanout(&scan);
 NativeAdrenoAbiBoAlloc alloc{16384,12,0};NativeAdrenoAbiBoAllocReply cmd{},data{};CHECK(!core.allocBo(&alloc,&cmd));auto *code=static_cast<uint32_t *>(core.memoryOf(cmd.handle)->mapping());
 NativeAdrenoAbiBoImport imp{scan.start,scan.bytes};CHECK(!core.importBo(&imp,scan.task,&data));auto *memory=core.memoryOf(data.handle);CHECK(memory&&memory->scanout()&&!memory->imported()&&!memory->mapping());
 NativeAdrenoAbiBoMap cm{cmd.handle,0x800000,1,0,2,0},dm{data.handle,0x820000,3,0,2,0};NativeAdrenoAbiBoMapReply mapped{};CHECK(!core.mapBo(&cm,&mapped));
 auto ro=dm;ro.permissions=1;CHECK(core.mapBo(&ro,&mapped)!=0&&!core.mapBo(&dm,&mapped));
 ScanoutProof proof{memory,true};if(kind!=1)CHECK(!automatic.bindScanoutTarget(memory,&proof,owns_scanout));
 if(kind!=1)CHECK(automatic.bindScanoutTarget(memory,&proof,owns_scanout)!=0);
 if(kind==2)proof.held=false;
 Ace6CaptureMapping maps[256]{};maps[core.tokenOf(cmd.handle)-1]={cmd.handle,cm.iova,16384};maps[core.tokenOf(data.handle)-1]={data.handle,dm.iova,65536};
 NativeAdrenoAbiSubmit request{};request.buffer_count=1;request.buffers[0]={cmd.handle,cm.iova,24};uint32_t h=0;CHECK(AdrenoPM4Type7(0x3d,5,&h)==AdrenoPM4Success);
 code[0]=h;code[1]=0x820008;code[2]=0;code[3]=0x12345678;code[4]=0;code[5]=0xfedcba98;
 if(kind==3)request.buffers[0]={data.handle,dm.iova,24};
 if(kind==4){CHECK(AdrenoPM4Type7(0x73,5,&h)==AdrenoPM4Success);code[0]=h;code[1]=0x60000000;code[2]=0x820010;code[3]=0;code[4]=0x820008;code[5]=0;}
 if(kind==5){code[1]=0x820000+65536-4;}
 if(kind==7){NativeAdrenoAbiBoAllocReply offscreen{};CHECK(!core.allocBo(&alloc,&offscreen));
  NativeAdrenoAbiBoMap map{offscreen.handle,0x840000,3,0,2,0};CHECK(!core.mapBo(&map,&mapped));
  maps[core.tokenOf(offscreen.handle)-1]={offscreen.handle,map.iova,16384};code[1]=uint32_t(map.iova);code[2]=0;}
 const unsigned rounds=kind?1:8;
 for(unsigned frame=0;frame<rounds;++frame){uint32_t out=0;code[3]^=frame;const auto status=automatic.submit(core,maps,request,submit,&out,scanout_idle,nullptr);
  if(kind>=1&&kind<=5){CHECK(status==kIOReturnUnsupported&&!kicks&&!automatic.outstanding());break;}
  CHECK(!status&&out==frame+2&&kicks==frame+1&&automatic.outstanding());
  CHECK(automatic.unbindScanoutTarget(memory,scanout_idle,nullptr)!=0);NativeAdrenoAbiBoFree free{data.handle};CHECK(core.freeBo(&free)==kIOReturnBusy);
  NativeAdrenoRingClock clock{nullptr,[](void *){return uint64_t(1);},nullptr};CHECK(automatic.wait(submit,out,0,clock,scanout_done,nullptr)==kIOReturnTimeout);
  fences[0]=ring.writeIndex();fences[1]=fences[3]=out;
  if(kind==6)proof.held=false;
  const auto result=automatic.wait(submit,out,0,clock,scanout_done,nullptr);
  if(kind==6){CHECK(result!=0&&automatic.outstanding()&&!automatic.canReturn()&&memory->deviceReferences()>1);_exit(0);}
  CHECK(!result&&!automatic.outstanding()&&automatic.imported_acquired==(kind==7?0:frame+1));
 }
 if(kind==9){
  /* A completed private image must still be checked before replacing the
   * candidate, even though no fence or device hold remains outstanding. */
  IOBufferMemoryDescriptor *private_image=nullptr;
  for(auto *d:fixture.live)if(d->bytes==automatic.privateBytes()){private_image=d;break;}
  CHECK(private_image);
  auto *image=static_cast<uint32_t *>(private_image->raw);
  image[(automatic.commandIova()-0xc00000)/4]^=1;
  uint32_t out=0;
  CHECK(automatic.submit(core,maps,request,submit,&out,scanout_idle,nullptr)==kIOReturnNotReady);
  CHECK(!out&&automatic.code()==7&&!automatic.canReturn()&&automatic.submits==1&&automatic.completed==1);
  const auto references=memory->deviceReferences();const auto live=fixture.live.size();
  stopped=true;CHECK(automatic.retire()!=0&&private_image->raw&&memory->deviceReferences()==references&&fixture.live.size()==live);
  _exit(0);
 }
 if(kind==8||kind==10){
  /* A rejected replacement must not make the already-completed private
   * image compare against new candidate bytes during safe retirement. */
  if(kind==8)code[0]=0;else request.buffers[0].handle^=0x100000000ULL;uint32_t out=0;
  CHECK(automatic.submit(core,maps,request,submit,&out,scanout_idle,nullptr)==kIOReturnUnsupported);
  CHECK(!out&&!automatic.outstanding()&&automatic.submits==1&&automatic.completed==1&&automatic.rejections==1);
  CHECK(diagnostic[48]==200&&diagnostic[49]==(kind==8?114:140)&&diagnostic[50]==0&&diagnostic[54]==2);
  if(kind==10){
   CHECK(diagnostic[52]==4&&diagnostic[56]==0x524f4f54u&&diagnostic[57]==0);
   const auto &root=request.buffers[0];
   CHECK(diagnostic[58]==uint32_t(root.handle)&&diagnostic[59]==uint32_t(root.handle>>32));
   CHECK(diagnostic[60]==uint32_t(root.iova)&&diagnostic[61]==uint32_t(root.iova>>32));
   CHECK(diagnostic[62]==root.bytes&&diagnostic[64]==Ace6RuntimeSubmissionPlan::MaxStreamBytes&&diagnostic[65]==1);
  }
  NativeAdrenoRingClock clock{nullptr,[](void *){return uint64_t(1);},nullptr};
  CHECK(!automatic.wait(submit,automatic.fence,0,clock,scanout_done,nullptr));
  CHECK(diagnostic[0]==12&&diagnostic[48]==200&&diagnostic[49]==(kind==8?114:140));
  CHECK(kind==8?diagnostic[57]==code[1]:(diagnostic[56]==0x524f4f54u&&diagnostic[52]==4));
 }
 proof.held=true;if(kind!=1)CHECK(!automatic.unbindScanoutTarget(memory,scanout_idle,nullptr));
 NativeAdrenoRingClock clock{nullptr,[](void *){return uint64_t(1);},nullptr};
 CHECK(!core.releaseAll(&clock,0)&&!submit.detach());stopped=true;CHECK(!automatic.retire()&&automatic.canReturn());
 CHECK(ring.wait(ring.lastSubmitted(),nullptr,0,&seen)==NativeAdrenoRingFenceComplete);CHECK(!ring.detach());peer.stopped=true;CHECK(!peer.owner.detachAfterStop());peer.clearRoots();CHECK(!peer.owner.retireAfterRootsCleared());peer.release();
 CHECK(fixture.live.empty()&&fixture.metadata.empty()&&!fixture.imports_live);
}
int main(){for(unsigned n=0;n<11;++n){const pid_t pid=fork();CHECK(pid>=0);if(!pid){scanout_case(n);_exit(0);}int status=0;CHECK(waitpid(pid,&status,0)==pid&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 puts("PASS: native16 scanout automatic queue, eight fenced target writes, unused bound scanout, rejected replacement cleanup, completed-image corruption retention, default denial, live ownership, write-only roles, imported-code refusal, bounds, busy release and lost-lease retention; GPU execution modeled");}
