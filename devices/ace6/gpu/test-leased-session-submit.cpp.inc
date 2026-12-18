// SPDX-License-Identifier: MIT
struct QueueProof {bool stopped=true,idle=true,fail=false;};
static void queue_case(unsigned kind){
 Peer p;p.allocate();CHECK(!p.prepare());p.expose();CHECK(!p.owner.attach(p.adapter.programmer()));auto *vm=p.owner.vm();
 NativeAdrenoRing ring;uint32_t words[8192]{},fences[16]{};QueueProof proof;
 NativeAdrenoRingIo io{&proof,[](void *v,uint32_t,uint32_t){return static_cast<QueueProof *>(v)->fail?-1:0;},[](void *,uint32_t,uint32_t *v){*v=0;return 0;},[](void *){return 0;},nullptr,nullptr,nullptr};NativeAdrenoRingCache cache{};
 CHECK(!ring.attach(&io,&cache,words,sizeof words,A830_GPU_VA_RING,fences,sizeof fences,A830_GPU_VA_MEMPTRS));
 uint32_t seed[23]{},at=0;CHECK(!Ace6MemWriteExpected(seed)&&!ring.submitRaw(seed,10,&at)&&!ring.submitRaw(seed+10,2,&at)&&!ring.submit(seed+12,4,&at));
 fences[0]=23;fences[1]=1;uint32_t seen=0;CHECK(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);vm->setFenceSource(&fences[1]);
 using Pool=Ace6ClientCommandWindowPool;Pool pool;Pool::Slot slots[2]{};Pool::Lease leases[2]{};
 CHECK(pool.configure(slots,2,0x10000000,0x12000000));
 LeasedSessionPeer a(p,pool,{}),b(p,pool,{});LeasedSessionPeer *clients[]={&a,&b};
 Ace6AutomaticSubmission queues[2];Ace6ClientCommandWindow windows[2]{};
 for(unsigned n=0;n<2;++n){
  auto &s=*clients[n];CHECK(pool.acquire(s.task(),0x400000,leases+n)&&pool.describe(leases[n],s.task(),windows+n));
  CHECK(!queues[n].prepareClient(vm,&proof,[](void *){return 1;},[](void *v){return int(static_cast<QueueProof *>(v)->stopped);},&pool,leases[n],s.task(),[](void *v){return int(static_cast<QueueProof *>(v)->idle);}));
  s.environment.window_lease=leases[n];s.environment.automatic_queue=&queues[n];
  s.environment.command_idle=[](void *){return 1;};s.environment.command_completed=[](void *){return 0;};
 }
 if(kind==1){
  a.environment.automatic_queue=&queues[1];
  CHECK(a.session.open(a.task(),a.environment,windows[0].user_start,windows[0].bytes,&ring)!=0&&a.session.canReturn());
  p.thread=true;
  for(unsigned n=0;n<2;++n){CHECK(pool.closeAdmission(leases[n],clients[n]->task())&&!queues[n].retire()&&pool.releaseAfterUnmap(leases[n],clients[n]->task(),true,true));}
 }else{
  for(unsigned n=0;n<2;++n){
   auto &s=*clients[n];p.thread=false;CHECK(!s.session.open(s.task(),s.environment,windows[n].user_start,windows[n].bytes,&ring));
   NativeAdrenoAbiBoAlloc alloc{16384,12,0};NativeAdrenoAbiBoAllocReply cmd{},data{};
   CHECK(!s.call(NativeAdrenoMethodBoAlloc,alloc,cmd));auto *code=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());
   CHECK(!s.call(NativeAdrenoMethodBoAlloc,alloc,data));
   NativeAdrenoAbiBoMap cm{cmd.handle,windows[n].user_start,1,0,2,0},dm{data.handle,windows[n].user_start+16384,3,0,2,0};NativeAdrenoAbiBoMapReply mr{};
   CHECK(!s.call(NativeAdrenoMethodBoMap,cm,mr)&&!s.call(NativeAdrenoMethodBoMap,dm,mr));
   uint32_t header=0;CHECK(AdrenoPM4Type7(0x3d,3,&header)==AdrenoPM4Success);
   memset(code,0,16384);code[0]=header;code[1]=uint32_t(dm.iova);code[3]=0xabcdef00+n;
   NativeAdrenoAbiSubmit request{};request.buffer_count=1;request.buffers[0]={cmd.handle,cm.iova,16};NativeAdrenoAbiSubmitReply reply{};
   proof.stopped=false;proof.fail=kind==2;
   if(kind==2){CHECK(s.call(NativeAdrenoMethodSubmit,request,reply)!=0&&!queues[n].canReturn()&&!pool.usable(leases[n],s.task()));CHECK(s.session.shutdown()!=0&&!pool.releaseAfterUnmap(leases[n],s.task(),true,true));std::exit(0);}
   CHECK(!s.call(NativeAdrenoMethodSubmit,request,reply)&&reply.fence&&queues[n].submits==1);
   fences[0]=ring.writeIndex();fences[1]=fences[3]=uint32_t(reply.fence);
   NativeAdrenoAbiWaitFence wait{reply.fence,0};CHECK(!s.call(NativeAdrenoMethodWaitFence,wait)&&queues[n].completed==1);
   CHECK(!s.session.shutdown()&&s.session.canReturn()&&queues[n].canReturn());
   CHECK(pool.releaseAfterUnmap(leases[n],s.task(),true,true));
  }
 }
 CHECK(pool.canReturn());CHECK(ring.wait(ring.lastSubmitted(),nullptr,0,&seen)==NativeAdrenoRingFenceComplete);
 CHECK(!ring.detach());p.thread=true;p.stopped=true;CHECK(!p.owner.detachAfterStop());p.clearRoots();CHECK(!p.owner.retireAfterRootsCleared());p.release();
}
int main(int argc,char **argv){CHECK(argc==2);queue_case(unsigned(std::strtoul(argv[1],nullptr,10)));return 0;}
