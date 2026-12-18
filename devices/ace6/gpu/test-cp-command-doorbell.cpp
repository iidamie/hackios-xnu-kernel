/* SPDX-License-Identifier: MIT */
#include "CpCommandDoorbell.h"
#include <cstdio>
#include <cstdlib>
#include <memory>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::abort();}}while(0)
struct Peer {
 Ace6CpCommandDoorbell gate;NativeAdrenoRing ring;Ace6CpInitLease lease{};
 uint32_t words[8192]{},fences[16]{};unsigned forwarded=0,drops=0;int corrupt=-1;
 bool seed=true,owner=true,resident=true,ib=true,roots=false,fail_write=false;
 static int owned(void *p){return static_cast<Peer *>(p)->owner;}
 static int live(void *p){return static_cast<Peer *>(p)->resident;}
 static int valid(void *p,uint64_t va,uint32_t bytes){auto &s=*static_cast<Peer *>(p);return s.ib&&va==0x800000&&bytes==4;}
 static int retired(void *p){return static_cast<Peer *>(p)->roots;}
 static int raw(void *p,uint32_t reg,uint32_t value){auto &s=*static_cast<Peer *>(p);
  CHECK(Ace6CpInitWriteAllowed(&s.lease,reg,value));if(reg==A8XX_CP_RB_WPTR){s.forwarded++;if(s.fail_write)return -1;}return 0;}
 static int read(void *,uint32_t reg,uint32_t *value){*value=reg==A8XX_CP_APERTURE_CNTL_HOST?0:reg==A8XX_GBIF_HALT_ACK?3:1;return 0;}
 static int barrier(void *){return 0;}
 static uint64_t now(void *){return 1;}
 static int delay(void *,uint32_t){return 0;}
 static int doorbell(void *p,uint32_t reg,uint32_t value){auto &s=*static_cast<Peer *>(p);if(s.seed)return 0;
  if(s.corrupt>=0)s.words[s.corrupt]^=1;return s.gate.write(reg,value);}
 static int fence(void *p,int,uint32_t *value){auto &s=*static_cast<Peer *>(p);*value=s.drops?1:0;if(s.drops)s.drops--;return 0;}
 Ace6CpControlOps io{this,read,raw,barrier,now,delay};
 void start(){
  lease.phase=1;lease.step=30;lease.init_done=1;lease.exec_done=1;lease.secure_done=1;lease.post.done=1;
  lease.memwrite.phase=2;lease.memwrite.completed=1;
  NativeAdrenoRingIo r{this,doorbell,read,barrier,this,fence,nullptr};NativeAdrenoRingCache cache{};
  CHECK(!ring.attach(&r,&cache,words,sizeof(words),A830_GPU_VA_RING,fences,sizeof(fences),A830_GPU_VA_MEMPTRS));
  uint32_t w[23]{},at=0;CHECK(!Ace6MemWriteExpected(w));CHECK(!ring.submitRaw(w,10,&at)&&!ring.submitRaw(w+10,2,&at)&&!ring.submit(w+12,4,&at));
  fences[0]=23;fences[1]=1;uint32_t seen=0;CHECK(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);
  seed=false;Ace6CpCommandChecks checks{this,owned,live,valid,retired};
  CHECK(!gate.begin(&lease,&io,checks,words,fences));
  CHECK(!Ace6CpInitCanReturn(&lease)&&!Ace6CpInitCanPowerDown(&lease));
 }
 int submit(unsigned count=128){uint32_t payload[512]{},header=0,out=0;CHECK(AdrenoPM4Type7(A8XX_PM4_CP_INDIRECT_BUFFER,3,&header)==AdrenoPM4Success);
  for(unsigned n=0;n<count;++n){payload[4*n]=header;payload[4*n+1]=0x800000;payload[4*n+3]=1;}return ring.submitFramed(payload,4*count,&out);}
 void complete(){fences[0]=ring.writeIndex();fences[1]=ring.lastSubmitted();uint32_t seen=0;
  CHECK(ring.wait(ring.lastSubmitted(),nullptr,0,&seen)==NativeAdrenoRingFenceComplete);CHECK(!gate.completed());}
 void finish(){
  CHECK(!gate.drain());CHECK(Ace6CpInitStop(&io,&lease)==0);CHECK(!gate.stopped());
  CHECK(!Ace6CpInitFinish(&lease,1,1));CHECK(Ace6CpInitCanPowerDown(&lease)&&!Ace6CpInitCanReturn(&lease));
  CHECK(gate.retire()!=0);roots=true;CHECK(!gate.retire()&&Ace6CpInitCanReturn(&lease));CHECK(!ring.detach());
 }
};
int main(){
 {auto p=std::make_unique<Peer>();p->start();p->drops=2;CHECK(!p->submit()&&p->forwarded==3);CHECK(p->gate.drain()!=0);p->complete();CHECK(!p->submit(1));p->complete();p->finish();}
 // Every word of the fixed prefix, new maximum frame, and an unused tail.
 unsigned cases=0;
 for(unsigned n=0;n<=605;++n){auto p=std::make_unique<Peer>();p->start();p->corrupt=n==605?8191:(int)n;
  CHECK(p->submit()!=0&&p->forwarded==0&&p->lease.phase==4&&!Ace6CpInitCanReturn(&p->lease));cases++;}
 for(unsigned n=0;n<5;++n){auto p=std::make_unique<Peer>();p->start();if(n==0)p->owner=false;if(n==1)p->resident=false;if(n==2)p->ib=false;
  if(n==3)p->fences[1]=2;if(n==4)p->fail_write=true;
  CHECK(p->submit()!=0&&p->forwarded==(n==4?1u:0u)&&!Ace6CpInitCanReturn(&p->lease));cases++;}
 {auto p=std::make_unique<Peer>();p->start();CHECK(p->gate.write(A8XX_CP_SQE_CNTL,1)!=0&&!p->forwarded);cases++;}
 {auto p=std::make_unique<Peer>();p->start();CHECK(Ace6CpInitStop(&p->io,&p->lease)!=0&&!p->lease.stop_done);cases++;}
 std::printf("PASS: pinned NativeAdrenoRing mirror and actual CpControlWrite; 128-IB and subsequent frame, fenced retries, completion/drain/strict stop/root retirement; %u corruption/ownership/residency/IB/write/early-stop controls; software CP only\n",cases);
}
