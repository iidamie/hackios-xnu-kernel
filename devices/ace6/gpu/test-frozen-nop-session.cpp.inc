/* SPDX-License-Identifier: MIT */
/* Actual native16 VM/core/submit/ring; software CP and task peers. */
#include "MemWriteContract.h"
struct FrozenPeer {
 SessionPeer s;Ace6FrozenNopIb frozen;NativeAdrenoRing ring;
 uint32_t words[8192]{},fences[16]{};unsigned writes=0;bool stopped=true,fail_write=false;

 static int owner(void *p){return SessionPeer::worker(&static_cast<FrozenPeer *>(p)->s);}
 static int halt(void *p){return static_cast<FrozenPeer *>(p)->stopped;}
 static int write(void *p,uint32_t,uint32_t){
  auto &f=*static_cast<FrozenPeer *>(p);f.writes++;
  CHECK(f.frozen.matches(f.s.p.owner.vm(),Ace6FrozenNopIb::Iova,8));
  return f.fail_write?-1:0;
 }
 static int read(void *,uint32_t,uint32_t *v){*v=0;return 0;}static int barrier(void *){return 0;}
 void start(){
  s.start();s.p.thread=true;
  CHECK(!frozen.prepare(s.p.owner.vm(),{this,owner,halt}));stopped=false;
  NativeAdrenoRingIo io{this,write,read,barrier,nullptr,nullptr,nullptr};NativeAdrenoRingCache cache{};
  CHECK(!ring.attach(&io,&cache,words,sizeof(words),A830_GPU_VA_RING,fences,sizeof(fences),A830_GPU_VA_MEMPTRS));
  uint32_t prefix[23]{},at=0;CHECK(!Ace6MemWriteExpected(prefix));
  CHECK(!ring.submitRaw(prefix,10,&at)&&!ring.submitRaw(prefix+10,2,&at)&&!ring.submit(prefix+12,4,&at));
  fences[0]=23;fences[1]=1;uint32_t seen=0;CHECK(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);writes=0;
  s.p.owner.vm()->setFenceSource(&fences[1]);s.p.thread=false;
  CHECK(!s.session.open(s.task,s.env(),0x800000,0x800000,&ring,&frozen));
 }
};
static void frozen_flow(bool uncertain){
 FrozenPeer f;f.start();
 NativeAdrenoAbiBoAlloc a{4096,12,0};NativeAdrenoAbiBoAllocReply bo{};CHECK(!f.s.call(2,a,bo));
 NativeAdrenoAbiBoMap m{bo.handle,0x800000,1,0,2,0};NativeAdrenoAbiBoMapReply mr{};CHECK(!f.s.call(3,m,mr));
 NativeAdrenoAbiBoCpuMap cm{bo.handle};NativeAdrenoAbiBoCpuMapReply cr{};CHECK(!f.s.call(13,cm,cr));
 // SessionPeer views record exact native16 spans. The memory fixture records
 // physical/CPU ranges; obtain the own BO via the public VM peek and fixture map.
 f.s.p.thread=true;auto *vm=f.s.p.owner.vm();uint64_t mapped=vm->handleAt(0x800000);CHECK(mapped);
 uint32_t zero[2]{};CHECK(!vm->peekWords(0x800000,zero,2)&&!zero[0]&&!zero[1]);f.s.p.thread=false;
 // The fixture allocation registry is inspected by a dedicated helper below.
 auto *source=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());CHECK(source);source[0]=Ace6FrozenNopIb::header();source[1]=0;
 NativeAdrenoAbiSubmit q{};q.buffer_count=1;q.buffers[0]={bo.handle,0x800000,8};NativeAdrenoAbiSubmitReply out{};
 source[1]=1;CHECK(f.s.call(5,q,out)==kIOReturnBadArgument&&!f.writes);source[1]=0;
 f.fail_write=uncertain;const IOReturn sent=f.s.call(5,q,out);
 if(uncertain){CHECK(sent!=0&&f.s.session.shutdown()!=0&&!f.frozen.canReturn()&&!f.s.session.canReturn());_exit(0);}
 CHECK(!sent&&out.fence&&f.writes==1);
 source[0]=0xdeadbeef;source[1]=0xffffffff;
 f.s.p.thread=true;CHECK(f.frozen.matches(vm,Ace6FrozenNopIb::Iova,8));CHECK(f.frozen.retire()!=0);f.s.p.thread=false;
 NativeAdrenoAbiWaitFence wait{out.fence,0};CHECK(f.s.call(6,wait)!=0);
 f.fences[1]=(uint32_t)out.fence;f.fences[0]=f.ring.writeIndex();CHECK(!f.s.call(6,wait));
 CHECK(f.s.call(5,q,out)==kIOReturnBadArgument);CHECK(!f.s.session.shutdown());
 f.s.p.thread=true;CHECK(f.frozen.retire()!=0);f.stopped=true;CHECK(!f.frozen.retire()&&f.frozen.canReturn());
 uint32_t observed=0;CHECK(f.ring.wait(f.ring.lastSubmitted(),nullptr,0,&observed)==NativeAdrenoRingFenceComplete);CHECK(!f.ring.detach());f.s.finish();
}
int main(){
 frozen_flow(false);pid_t child=fork();CHECK(child>=0);if(!child)frozen_flow(true);int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);
 std::puts("PASS: real native16 private RO NOP IB, real session/submit/ring, malformed-source refusal, user mutation isolation, fence polling, stop-gated retirement and uncertain-submit retention; no hardware");
}
