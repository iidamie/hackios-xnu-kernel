// SPDX-License-Identifier: MIT
struct LeaseProof {bool stopped=true,idle=true,fail_kick=false;unsigned kicks=0;};
static int lease_idle(void *p){return static_cast<LeaseProof *>(p)->idle?1:0;}
static int lease_done(void *){return 0;}
static void leased_case(unsigned kind){
 Peer peer;peer.allocate();CHECK(!peer.prepare());peer.expose();CHECK(!peer.owner.attach(peer.adapter.programmer()));auto *vm=peer.owner.vm();
 NativeAdrenoRing ring;uint32_t words[8192]{},fences[16]{};LeaseProof proof;
 NativeAdrenoRingIo io{&proof,[](void *p,uint32_t,uint32_t){auto &s=*static_cast<LeaseProof *>(p);++s.kicks;return s.fail_kick?-1:0;},[](void *,uint32_t,uint32_t *p){*p=0;return 0;},[](void *){return 0;},nullptr,nullptr,nullptr};NativeAdrenoRingCache cache{};
 CHECK(!ring.attach(&io,&cache,words,sizeof words,A830_GPU_VA_RING,fences,sizeof fences,A830_GPU_VA_MEMPTRS));
 uint32_t seed[23]{},at=0;CHECK(!Ace6MemWriteExpected(seed)&&!ring.submitRaw(seed,10,&at)&&!ring.submitRaw(seed+10,2,&at)&&!ring.submit(seed+12,4,&at));
 fences[0]=23;fences[1]=1;uint32_t seen=0;CHECK(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);vm->setFenceSource(&fences[1]);
 Ace6ClientCommandWindowPool pool;Ace6ClientCommandWindowPool::Slot slots[4]{};Ace6ClientCommandWindowPool::Lease leases[2]{};
 int tasks[2]{};CHECK(pool.configure(slots,4,0x10000000,0x14000000));
 CHECK(pool.acquire(tasks,0x400000,leases)&&pool.acquire(tasks+1,0x400000,leases+1));
 Ace6ClientCommandWindow windows[2]{};Ace6AutomaticSubmission automatic[2];NativeAdrenoSubmit submit[2];NativeAdrenoUserClient core[2];
 Ace6CaptureMapping maps[2][256]{};NativeAdrenoAbiSubmit req[2]{};uint32_t *code[2]{};
 for(unsigned i=0;i<2;++i){
  CHECK(pool.describe(leases[i],tasks+i,windows+i));
  CHECK(automatic[i].prepareClient(vm,&proof,[](void *){return 1;},[](void *p){return static_cast<LeaseProof *>(p)->stopped?1:0;},&pool,leases[i],tasks+(1-i),lease_idle)!=0);
  CHECK(!automatic[i].prepareClient(vm,&proof,[](void *){return 1;},[](void *p){return static_cast<LeaseProof *>(p)->stopped?1:0;},&pool,leases[i],tasks+i,lease_idle));
  CHECK(!submit[i].attach(vm,&ring));
  CHECK(!core[i].open(NativeAdrenoAbiVersion,vm,&submit[i],&ring,39,36,NativeAdrenoClientMinObjects)&&!core[i].setScope(0,windows[i].user_start,windows[i].bytes));
  NativeAdrenoAbiBoAlloc alloc{16384,12,0};NativeAdrenoAbiBoAllocReply cmd{},data{};
  CHECK(!core[i].allocBo(&alloc,&cmd)&&!core[i].allocBo(&alloc,&data));
  NativeAdrenoAbiBoMap cm{cmd.handle,windows[i].user_start,1,0,2,0},dm{data.handle,windows[i].user_start+16384,3,0,2,0};NativeAdrenoAbiBoMapReply reply{};
  CHECK(!core[i].mapBo(&cm,&reply)&&!core[i].mapBo(&dm,&reply));
  maps[i][core[i].tokenOf(cmd.handle)-1]={cmd.handle,cm.iova,16384};maps[i][core[i].tokenOf(data.handle)-1]={data.handle,dm.iova,16384};
  code[i]=static_cast<uint32_t *>(core[i].memoryOf(cmd.handle)->mapping());uint32_t h=0;CHECK(AdrenoPM4Type7(0x3d,3,&h)==AdrenoPM4Success);
  code[i][0]=h;code[i][1]=uint32_t(dm.iova);code[i][2]=0;code[i][3]=0x12340000+i;
  req[i].buffer_count=1;req[i].buffers[0]={cmd.handle,cm.iova,16};
 }
 proof.stopped=false;
 if(kind==3){
  uint32_t denied=0;req[0].wait_fence=2;
  CHECK(automatic[0].submit(core[0],maps[0],req[0],submit[0],&denied,lease_idle,&proof)==kIOReturnUnsupported);
  req[0].wait_fence=0;
 }

 NativeAdrenoRingClock clock{nullptr,[](void *){return uint64_t(1);},nullptr};
 if(kind==2){
  proof.fail_kick=true;uint32_t out=0;CHECK(automatic[0].submit(core[0],maps[0],req[0],submit[0],&out,lease_idle,&proof)!=0);
  CHECK(!pool.usable(leases[0],tasks)&&!pool.releaseAfterUnmap(leases[0],tasks,true,true)&&!automatic[0].canReturn());
  proof.stopped=true;CHECK(automatic[0].retire()!=0&&!pool.canReturn());std::exit(0);
 }
 if(kind==1){code[0][0]=0;uint32_t out=0;CHECK(automatic[0].submit(core[0],maps[0],req[0],submit[0],&out,lease_idle,&proof)==kIOReturnUnsupported);CHECK(pool.admitting(leases[0],tasks));}
 else {
  for(unsigned i=0;i<2;++i){
   uint32_t out=0;CHECK(!automatic[i].submit(core[i],maps[i],req[i],submit[i],&out,lease_idle,&proof));
   CHECK(automatic[i].commandIova()==windows[i].private_start&&!automatic[i].canReturn());
   fences[0]=ring.writeIndex();fences[1]=fences[3]=out;
   proof.idle=false;CHECK(automatic[i].wait(submit[i],out,0,clock,lease_done,nullptr)==kIOReturnBusy);
   CHECK(automatic[i].outstanding());proof.idle=true;
   CHECK(!automatic[i].wait(submit[i],out,0,clock,lease_done,nullptr));
   if(kind==3){
    const auto previous=out;const auto kick_count=proof.kicks;
    const uint64_t refused[]={UINT64_MAX,0,previous+1u};
    for(auto f:refused){req[i].wait_fence=f;req[i].wait_timeout_ns=100000000;
     CHECK(automatic[i].submit(core[i],maps[i],req[i],submit[i],&out,lease_idle,&proof)==kIOReturnUnsupported);}
    req[i].wait_fence=previous;req[i].wait_timeout_ns=100000001;
    CHECK(automatic[i].submit(core[i],maps[i],req[i],submit[i],&out,lease_idle,&proof)==kIOReturnUnsupported);
    CHECK(proof.kicks==kick_count&&!automatic[i].outstanding());
    req[i].wait_timeout_ns=100000000;
    CHECK(!automatic[i].submit(core[i],maps[i],req[i],submit[i],&out,lease_idle,&proof));
    CHECK(automatic[i].outstanding());
    fences[0]=ring.writeIndex();fences[1]=fences[3]=out;
    CHECK(!automatic[i].wait(submit[i],out,0,clock,lease_done,nullptr));
    req[i].wait_fence=req[i].wait_timeout_ns=0;
   }

  }
 }
 CHECK(pool.closeAdmission(leases[0],tasks));uint32_t denied=0;
 CHECK(automatic[0].submit(core[0],maps[0],req[0],submit[0],&denied,lease_idle,&proof)!=0);
 proof.idle=false;CHECK(automatic[0].retire()!=0);proof.idle=true;
 CHECK(!automatic[0].retire()&&automatic[0].canReturn()&&!proof.stopped);
 CHECK(!core[0].releaseAll(&clock,0)&&!submit[0].detach());
 CHECK(pool.releaseAfterUnmap(leases[0],tasks,true,true)&&pool.live()==1);
 CHECK(!pool.completeAfterIdle(leases[0],tasks,1,true));
 Ace6ClientCommandWindowPool::Lease fresh{};int new_task=0;CHECK(pool.acquire(&new_task,0x400000,&fresh));
 Ace6AutomaticSubmission newcomer;proof.idle=false;
 CHECK(newcomer.prepareClient(vm,&proof,[](void *){return 1;},[](void *p){return static_cast<LeaseProof *>(p)->stopped?1:0;},&pool,fresh,&new_task,lease_idle)!=0);
 proof.idle=true;
 CHECK(!newcomer.prepareClient(vm,&proof,[](void *){return 1;},[](void *p){return static_cast<LeaseProof *>(p)->stopped?1:0;},&pool,fresh,&new_task,lease_idle));
 CHECK(pool.closeAdmission(fresh,&new_task)&&!newcomer.retire()&&pool.releaseAfterUnmap(fresh,&new_task,true,true));
 CHECK(newcomer.canReturn()&&pool.live()==1&&!proof.stopped);
 // B's VM objects, private image and queue survive A's retirement at idle,
 // while the CP remains running.
 uint32_t next=0;CHECK(!automatic[1].submit(core[1],maps[1],req[1],submit[1],&next,lease_idle,&proof));
 fences[0]=ring.writeIndex();fences[1]=fences[3]=next;CHECK(!automatic[1].wait(submit[1],next,0,clock,lease_done,nullptr));
 CHECK(pool.closeAdmission(leases[1],tasks+1)&&!automatic[1].retire());
 CHECK(!core[1].releaseAll(&clock,0)&&!submit[1].detach());
 CHECK(pool.releaseAfterUnmap(leases[1],tasks+1,true,true)&&pool.canReturn());
 CHECK(ring.wait(ring.lastSubmitted(),nullptr,0,&seen)==NativeAdrenoRingFenceComplete);
 CHECK(!ring.detach());peer.stopped=true;CHECK(!peer.owner.detachAfterStop());peer.clearRoots();CHECK(!peer.owner.retireAfterRootsCleared());peer.release();
 CHECK(fixture.live.empty()&&fixture.metadata.empty()&&!fixture.imports_live);
}
int main(int argc,char **argv){CHECK(argc==2);leased_case(unsigned(std::strtoul(argv[1],nullptr,10)));return 0;}
