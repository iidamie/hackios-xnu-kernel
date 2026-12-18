// SPDX-License-Identifier: MIT
#include "ClientAdmissionProbe.h"
#include "CpCommandDoorbell.h"
// Software CP follows the actual SMMU page tables, reads the emitted private
// IB and writes its destination. It never substitutes the expected result.
struct LeasedGpuPeer {
 Peer p;Ace6ClientCommandWindowPool unused;LeasedSessionPeer client{p,unused,{}};
 Ace6ClientAdmissionProbe probe;Ace6LeasedCommandRoute route;Ace6CpCommandDoorbell gate;
 NativeAdrenoRing ring;Ace6CpInitLease lease{};uint32_t words[8192]{},fences[16]{};
 bool seed=true;unsigned kind=0,ack_count=0,writes=0;uint32_t last=23;
 void *physical(uint64_t pa){
  for(auto *d:fixture.live)if(pa>=d->physical_base&&pa-d->physical_base<d->bytes)
   return static_cast<unsigned char *>(d->getBytesNoCopy())+size_t(pa-d->physical_base);
  CHECK(false);return nullptr;
 }
 uint32_t *translated(uint64_t va){
  uint64_t table=p.pa;
  for(unsigned shift:{30u,21u,12u}){
   uint64_t entry=static_cast<uint64_t *>(physical(table))[(va>>shift)&511];
   CHECK((entry&3)==3);table=entry&UINT64_C(0xfffffffff000);
  }
  return static_cast<uint32_t *>(physical(table+(va&4095)));
 }
 static int read(void *,uint32_t reg,uint32_t *out){*out=reg==A8XX_CP_APERTURE_CNTL_HOST?0:reg==A8XX_GBIF_HALT_ACK?3:1;return 0;}
 static int raw(void *v,uint32_t reg,uint32_t value){
  auto &s=*static_cast<LeasedGpuPeer *>(v);
  CHECK(Ace6CpInitWriteAllowed(&s.lease,reg,value));
  if(reg!=A8XX_CP_RB_WPTR)return 0;
  const unsigned extra=NativeAdrenoRingPrologueWords+NativeAdrenoRingFramedFenceWords+(s.last==23?NativeAdrenoRingResetWords:0);
  const unsigned count=(value-s.last-extra)/4;
  const unsigned first=s.last+NativeAdrenoRingPrologueWords+(s.last==23?NativeAdrenoRingResetWords:0);
  CHECK(count==1);
  const auto *ib=s.words+first;const uint64_t va=(uint64_t(ib[2])<<32)|ib[1];
  CHECK(s.route.matches(va,ib[3]*4)&&!s.route.matches(va+4,ib[3]*4)&&!s.route.matches(va,ib[3]*4+4));
  const auto *code=s.translated(va);uint32_t header=0;
  CHECK(AdrenoPM4Type7(0x3d,3,&header)==AdrenoPM4Success&&ib[3]==4&&code[0]==header);
  if(s.kind!=2)*s.translated((uint64_t(code[2])<<32)|code[1])=code[3];
  ++s.writes;s.last=value;s.fences[0]=value;++s.fences[1];s.fences[3]=s.fences[1];return 0;
 }
 static int barrier(void *){return 0;}static uint64_t now(void *){return 1;}static int delay(void *,uint32_t){return 0;}
 Ace6CpControlOps control{this,read,raw,barrier,now,delay};
 static int doorbell(void *v,uint32_t reg,uint32_t value){
  auto &s=*static_cast<LeasedGpuPeer *>(v);if(s.seed)return 0;
  if(s.kind==3){const unsigned first=s.last+NativeAdrenoRingPrologueWords+(s.last==23?NativeAdrenoRingResetWords:0);
   const auto *ib=s.words+first;s.translated((uint64_t(ib[2])<<32)|ib[1])[3]^=1;}
  return s.gate.write(reg,value);
 }
 static int ack(void *v){auto &s=*static_cast<LeasedGpuPeer *>(v);++s.ack_count;return s.kind==1?-1:s.gate.completed();}
 void start(){
  p.allocate();CHECK(!p.prepare());p.expose();CHECK(!p.owner.attach(p.adapter.programmer()));
  NativeAdrenoRingIo io{this,doorbell,read,barrier,nullptr,nullptr,nullptr};NativeAdrenoRingCache cache{};
  CHECK(!ring.attach(&io,&cache,words,sizeof words,A830_GPU_VA_RING,fences,sizeof fences,A830_GPU_VA_MEMPTRS));
  uint32_t seedWords[23]{},at=0,seen=0;
  CHECK(!Ace6MemWriteExpected(seedWords)&&!ring.submitRaw(seedWords,10,&at)&&!ring.submitRaw(seedWords+10,2,&at)&&!ring.submit(seedWords+12,4,&at));
  fences[0]=23;fences[1]=1;CHECK(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);p.owner.vm()->setFenceSource(fences+1);
  lease.phase=1;lease.step=30;lease.init_done=lease.exec_done=lease.secure_done=lease.post.done=1;lease.memwrite.phase=2;lease.memwrite.completed=1;
  const Ace6CpCommandChecks checks{this,[](void *v){return int(static_cast<LeasedGpuPeer *>(v)->p.thread);},
   [](void *){return 1;},[](void *v,uint64_t va,uint32_t n){return int(static_cast<LeasedGpuPeer *>(v)->route.matches(va,n));},
   [](void *v){return int(static_cast<LeasedGpuPeer *>(v)->p.roots);}};
  CHECK(!gate.begin(&lease,&control,checks,words,fences));seed=false;
  CHECK(route.configure(p.owner.vm(),this,checks.owner,[](void *){return 1;},ack,[](void *v){return int(static_cast<LeasedGpuPeer *>(v)->gate.available());}));
  CHECK(route.completed()!=0&&route.canReturn());
 }
 bool run(){
  auto env=client.environment;env.window_pool=nullptr;env.window_lease={};
  env.execute=[](void *,void (*fn)(void *),void *arg){fn(arg);return 0;};
  env.command_idle=[](void *){return 1;};
  env.command_completed=[](void *){return active->route.completed();};
  const bool ok=probe.run(client.task(),env,&ring,&route,[](void *){return 0;});
  if(!ok)std::fprintf(stderr,"probe stage=%u jobs=%u ack=%u writes=%u lease-code=%u\n",probe.stage(),probe.gpuJobs(),ack_count,writes,lease.code);
  return ok;
 }
 static inline LeasedGpuPeer *active=nullptr;
 void finish(){
  CHECK(probe.canReturn()&&route.canReturn()&&route.completions()==3&&writes==3&&ack_count==3);
  CHECK(!gate.drain()&&!Ace6CpInitStop(&control,&lease)&&!gate.stopped()&&!Ace6CpInitFinish(&lease,1,1));
  uint32_t seen=0;CHECK(ring.wait(ring.lastSubmitted(),nullptr,0,&seen)==NativeAdrenoRingFenceComplete);
  CHECK(!ring.detach());p.stopped=true;CHECK(!p.owner.detachAfterStop());p.clearRoots();
  CHECK(!gate.retire()&&!p.owner.retireAfterRootsCleared());p.release();
 }
};
int main(int argc,char **argv){
 CHECK(argc==2);LeasedGpuPeer s;LeasedGpuPeer::active=&s;s.kind=unsigned(std::strtoul(argv[1],nullptr,10));s.start();
 CHECK(!s.route.bind(nullptr)&&!s.route.unbind(nullptr)&&!s.route.matches(0x50400000,16));
 if(s.kind){CHECK(!s.run()&&!s.probe.canReturn()&&s.client.held>0&&s.p.owner.vm()->objectCount()>6);std::exit(0);}
 CHECK(s.run()&&s.probe.gpuJobs()==3&&s.probe.fence(0)==2&&s.probe.fence(2)==4);
 CHECK(s.route.completed()!=0&&s.route.completions()==3);s.finish();return 0;
}
