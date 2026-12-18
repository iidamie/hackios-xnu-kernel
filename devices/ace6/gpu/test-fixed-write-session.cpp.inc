#include "MemWriteContract.h"
struct WritePeer {
 SessionPeer s;Ace6FrozenNopIb ib;NativeAdrenoRing ring;
 uint32_t words[8192]{},fences[16]{};uint32_t *source=nullptr;uint64_t handle=0;
 bool stopped=true,seeding=true,fail_write=false;unsigned writes=0;
 unsigned sent=0;
 static int owner(void *p){return SessionPeer::worker(&static_cast<WritePeer *>(p)->s);}
 static int halt(void *p){return static_cast<WritePeer *>(p)->stopped;}
 static int write(void *p,uint32_t,uint32_t){auto &w=*static_cast<WritePeer *>(p);if(w.seeding)return 0;
  CHECK(w.ib.matches(w.s.p.owner.vm(),Ace6FrozenNopIb::Iova,Ace6FixedWriteIbBytes));w.writes++;return w.fail_write?-1:0;}
 static int read(void *,uint32_t,uint32_t *v){*v=0;return 0;}static int barrier(void *){return 0;}
 void start(bool cross=false,bool repeat=false){
  s.start();s.p.thread=true;CHECK(!ib.prepare(s.p.owner.vm(),{this,owner,halt},true,cross,repeat));
  NativeAdrenoRingIo io{this,write,read,barrier,nullptr,nullptr,nullptr};NativeAdrenoRingCache cache{};
  CHECK(!ring.attach(&io,&cache,words,sizeof(words),A830_GPU_VA_RING,fences,sizeof(fences),A830_GPU_VA_MEMPTRS));
  uint32_t prefix[23]{},at=0;CHECK(!Ace6MemWriteExpected(prefix));CHECK(!ring.submitRaw(prefix,10,&at)&&!ring.submitRaw(prefix+10,2,&at)&&!ring.submit(prefix+12,4,&at));fences[0]=23;fences[1]=1;uint32_t seen=0;CHECK(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);
  s.p.owner.vm()->setFenceSource(&fences[1]);seeding=false;stopped=false;s.p.thread=false;
  auto environment=s.env();if(repeat)environment.command_completed=[](void *p){auto *s=static_cast<SessionPeer *>(p);return ++s->command_completions==s->fail_completion?-1:0;};
  CHECK(!s.session.open(s.task,environment,0x800000,0x800000,&ring,&ib));
  NativeAdrenoAbiBoAlloc a{ib.boBytes(),12,0};NativeAdrenoAbiBoAllocReply bo{};CHECK(!s.call(2,a,bo));handle=bo.handle;
  source=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());source[0]=Ace6FrozenNopIb::header();source[1]=0;
  NativeAdrenoAbiBoMap m{handle,0x800000,3,0,2,0};NativeAdrenoAbiBoMapReply mr{};CHECK(!s.call(3,m,mr));
 }
 IOReturn submit(){NativeAdrenoAbiSubmit q{};q.buffer_count=1;q.buffers[0]={handle,0x800000,8};NativeAdrenoAbiSubmitReply r{};const auto result=s.call(5,q,r);if(!result){++sent;CHECK(r.fence==sent+1&&ring.writeIndex()==Ace6FixedFinalWptr(sent));}return result;}
 void complete(){
  s.p.thread=true;uint32_t packet[19]{};CHECK(!s.p.owner.vm()->peekWords(Ace6FrozenNopIb::Iova,packet,19));
  CHECK(packet[0]==Ace6FrozenNopIb::writeHeader()&&packet[1]==0x800000+ib.targetOffset()&&!packet[2]);
  for(unsigned n=0;n<16;++n)source[ib.targetOffset()/4+n]=packet[n+3];
  s.p.thread=false;fences[0]=ring.writeIndex();fences[1]=ring.lastSubmitted();fences[3]=ring.lastSubmitted();
 }
 IOReturn wait(){NativeAdrenoAbiWaitFence q{ring.lastSubmitted(),0};return s.call(6,q);}
 void finish(bool already_closed=false){
  if(!already_closed)CHECK(!s.session.shutdown());s.p.thread=true;CHECK(ib.retire()!=0);stopped=true;CHECK(!ib.retire());
  uint32_t seen=0;CHECK(ring.wait(ring.lastSubmitted(),nullptr,0,&seen)==NativeAdrenoRingFenceComplete);CHECK(!ring.detach());s.finish();
 }
};
int main(){
 {WritePeer w;w.start(true,true);for(unsigned round=0;round<8;++round){std::memset(w.source,0,w.ib.guardBytes());w.source[0]=Ace6FrozenNopIb::header();CHECK(!w.submit());CHECK(w.submit()==kIOReturnBadArgument);CHECK(w.wait()==kIOReturnTimeout);w.complete();CHECK(!w.wait()&&w.s.session.fixedWritesVerified()==round+1&&w.s.command_completions==round+1);CHECK(!w.wait()&&w.s.command_completions==round+1);CHECK(w.submit()==kIOReturnBadArgument);}
  CHECK(w.ring.lastSubmitted()==9&&w.ring.writeIndex()==419&&w.submit()==kIOReturnBadArgument);w.finish();}
 for(unsigned failure:{3u,8u}){pid_t child=fork();CHECK(child>=0);if(!child){WritePeer w;w.start(true,true);w.s.fail_completion=failure;
   for(unsigned round=1;round<=failure;++round){std::memset(w.source,0,w.ib.guardBytes());w.source[0]=Ace6FrozenNopIb::header();CHECK(!w.submit());w.complete();const auto result=w.wait();CHECK(round==failure?result!=0:result==0);}
   CHECK(w.s.session.shutdown()!=0&&!w.s.session.canReturn()&&!w.ib.canReturn()&&w.s.p.tables.deviceReferences()==2);_exit(0);}int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 puts("PASS: eight submissions reuse one 20KiB task BO; fence 2..9 and WPTR 97..419, per-round exactly-once completion, stale data/duplicate/ninth refusal; third/eighth completion failures retain; software CP only");
 {WritePeer w;w.start(true);CHECK(!w.submit());w.complete();CHECK(!w.wait()&&w.s.session.fixedWriteVerified());for(unsigned n=0;n<16;++n)CHECK(w.source[w.ib.targetOffset()/4+n]==Ace6FixedWritePattern(n));w.finish();}
 {WritePeer w;w.start();NativeAdrenoAbiBoCpuMap map{w.handle};NativeAdrenoAbiBoCpuMapReply reply{};CHECK(!w.s.call(13,map,reply)&&!w.s.session.view(w.s.task,reply.token));CHECK(w.submit()==kIOReturnBadArgument&&!w.writes);
  NativeAdrenoAbiBoCpuUnmap drop{w.handle,reply.token,0};CHECK(!w.s.call(14,drop));w.source[0x100/4]=1;CHECK(w.submit()==kIOReturnBadArgument&&!w.writes);w.source[0x100/4]=0;
  CHECK(!w.submit()&&w.writes==1);CHECK(w.s.call(13,map,reply)==kIOReturnBusy);NativeAdrenoAbiBoFree free{w.handle};CHECK(w.s.call(4,free)==kIOReturnBusy);CHECK(w.wait()==kIOReturnTimeout);
  w.complete();CHECK(!w.wait()&&w.s.session.fixedWriteVerified());CHECK(!w.s.call(13,map,reply)&&!w.s.session.view(w.s.task,reply.token));
  for(unsigned n=0;n<16;++n)CHECK(w.source[0x100/4+n]==Ace6FixedWritePattern(n));CHECK(!w.s.call(14,NativeAdrenoAbiBoCpuUnmap{w.handle,reply.token,0}));CHECK(!w.s.call(4,free));w.finish();}
 {WritePeer w;w.start();CHECK(!w.submit());w.complete();CHECK(!w.s.session.shutdown()&&w.s.session.fixedWriteVerified());w.finish(true);}
 for(unsigned at:{0u,0x3fecu,0x3ff0u,0x4000u,0x4030u,0x4ffcu,0x7ffcu}){pid_t child=fork();CHECK(child>=0);if(!child){WritePeer w;w.start(true);CHECK(!w.submit());w.complete();w.source[at/4]^=1;CHECK(w.wait()!=0&&w.s.session.shutdown()!=0&&!w.s.session.canReturn()&&!w.ib.canReturn());_exit(0);}int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 unsigned retained=0;
 for(unsigned mode=0;mode<7;++mode){pid_t child=fork();CHECK(child>=0);if(!child){WritePeer w;w.start();w.fail_write=mode==6;
   const auto sent=w.submit();if(mode==6)CHECK(sent!=0);else{CHECK(!sent);if(mode!=5){w.complete();const unsigned at[]={0u,0xfcu,0x100u,0x140u,0x3ffcu};w.source[at[mode]/4]^=1;CHECK(w.wait()!=0);}}
   CHECK(w.s.session.shutdown()!=0&&!w.s.session.canReturn()&&!w.ib.canReturn()&&w.s.p.tables.deviceReferences()==2&&!fixture.live.empty());_exit(0);}
  int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);retained++;}
 std::printf("PASS: actual native16 fixed GPU-write session; no user CPU lease during DMA, target job pin, pre-completion CPU-map/free refusal, pinned private MEM_WRITE interpreted by software CP, 64-byte pattern and full 16/32KiB guards checked before remap/free, close-time retirement; %u corruption/early-close/uncertain-submit retentions plus 7 cross-page corruption retentions; no hardware\n",retained);
}
