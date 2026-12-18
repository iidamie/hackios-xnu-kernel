/* SPDX-License-Identifier: MIT */
/* Actual owner-session/core/VM/queue; descriptor, task, display and CP peers
 * are modeled. Completion writes do not establish real GPU pixel output. */
#include "MemWriteContract.h"
struct SessionDisplay {
 struct Descriptor final:IOMemoryDescriptor {
  uint64_t getLength()override{return 65536;}
  uint64_t getPhysicalSegment(size_t offset,size_t *length,unsigned options)override{
   CHECK(offset<65536&&options==kIOMemoryMapperNone);*length=65536-offset;return 0xfc800000+offset;
  }
 } descriptor;
 bool owned=true,ended=false;unsigned imports=0,submits=0,completes=0,unimports=0;uint64_t fence=0;unsigned fault=0;
 Ace6NativeClientScanout binding(){return {{reinterpret_cast<void *>(2),0x50000000,65536,&descriptor},this,
  [](void *p){return int(static_cast<SessionDisplay *>(p)->owned);},
  [](void *p){auto &d=*static_cast<SessionDisplay *>(p);CHECK(d.owned&&!d.imports);++d.imports;return 0;},
  [](void *p,uint64_t f){auto &d=*static_cast<SessionDisplay *>(p);CHECK(d.imports&&f>d.fence&&d.submits==d.completes);d.fence=f;++d.submits;return d.fault==3?-1:0;},
  [](void *p,uint64_t f,int idle){auto &d=*static_cast<SessionDisplay *>(p);CHECK(d.imports&&f==d.fence&&idle==1&&d.submits==d.completes+1);if(d.fault==4)return -1;++d.completes;return 0;},
  [](void *p,int retired){auto &d=*static_cast<SessionDisplay *>(p);CHECK(d.imports==1&&d.submits==d.completes&&retired==1);if(d.fault==5)return -1;--d.imports;++d.unimports;return 0;},
  [](void *p,int revoked,int idle){auto &d=*static_cast<SessionDisplay *>(p);CHECK(!d.imports&&d.submits==d.completes&&revoked==1&&idle==1);if(d.fault==6)return -1;d.owned=false;d.ended=true;return 0;}};}
};
struct SessionPeer {Peer *peer;unsigned task_refs=0;bool idle=true;};
template<class I,class O>static IOReturn sessionCall(Ace6NativeClientSession &s,unsigned method,const I &in,O &out){return s.call(reinterpret_cast<void *>(2),method,&in,sizeof in,&out,sizeof out);}
template<class I>static IOReturn sessionCall(Ace6NativeClientSession &s,unsigned method,const I &in){return s.call(reinterpret_cast<void *>(2),method,&in,sizeof in,nullptr,0);}
static void scanout_session_case(unsigned kind){
 Peer peer;peer.allocate();CHECK(!peer.prepare());peer.expose();CHECK(!peer.owner.attach(peer.adapter.programmer()));auto *vm=peer.owner.vm();
 NativeAdrenoRing ring;uint32_t words[8192]{},fences[16]{};unsigned kicks=0;
 NativeAdrenoRingIo io{&kicks,[](void *p,uint32_t,uint32_t){++*static_cast<unsigned *>(p);return 0;},[](void *,uint32_t,uint32_t *p){*p=0;return 0;},[](void *){return 0;},nullptr,nullptr,nullptr};NativeAdrenoRingCache cache{};
 CHECK(!ring.attach(&io,&cache,words,sizeof words,A830_GPU_VA_RING,fences,sizeof fences,A830_GPU_VA_MEMPTRS));
 uint32_t seed[23]{},at=0,seen=0;CHECK(!Ace6MemWriteExpected(seed)&&!ring.submitRaw(seed,10,&at)&&!ring.submitRaw(seed+10,2,&at)&&!ring.submit(seed+12,4,&at));fences[0]=23;fences[1]=1;CHECK(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);kicks=0;vm->setFenceSource(&fences[1]);
 Ace6FrozenNopIb fixed;bool stopped=true;CHECK(!fixed.prepare(vm,{&stopped,[](void *){return 1;},[](void *p){return int(*static_cast<bool *>(p));}},false,false,false,true,false,false,true));stopped=false;
 SessionPeer p{&peer};SessionDisplay display;display.fault=kind;auto binding=display.binding();Ace6NativeClientSession session;
 Ace6NativeClientEnvironment env{&p,[](void *p){return static_cast<SessionPeer *>(p)->peer->owner.vm();},[](void *){return 1;},[](void *,void(*fn)(void *),void *arg){fn(arg);return 0;},
  [](void *p,void *){++static_cast<SessionPeer *>(p)->task_refs;return 0;},[](void *p,void *){--static_cast<SessionPeer *>(p)->task_refs;},
  [](void *,void *,uint32_t,const NativeAdrenoPhysicalSpan *,size_t,size_t){return 0;},[](void *,void *,uint32_t){return 0;},
  {nullptr,[](void *){return uint64_t(1);},nullptr},[](void *){return 0;},nullptr,nullptr,[](void *p){return int(static_cast<SessionPeer *>(p)->idle);},kind==7?nullptr:&binding};
 CHECK(!session.open(reinterpret_cast<void *>(2),env,0x800000,0x800000,&ring,&fixed));
 if(kind==7){CHECK(session.bindScanout(reinterpret_cast<void *>(3),&binding)==kIOReturnNotPermitted);CHECK(!session.bindScanout(reinterpret_cast<void *>(2),&binding));CHECK(session.bindScanout(reinterpret_cast<void *>(2),&binding)!=0);}
 NativeAdrenoAbiBoAlloc alloc{16384,12,0};NativeAdrenoAbiBoAllocReply cmd{},data{};CHECK(!sessionCall(session,NativeAdrenoMethodBoAlloc,alloc,cmd));auto *code=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());
 NativeAdrenoAbiBoMap cm{cmd.handle,0x800000,1,0,2,0};NativeAdrenoAbiBoMapReply mapped{};CHECK(!sessionCall(session,NativeAdrenoMethodBoMap,cm,mapped));
 NativeAdrenoAbiBoImport imp{binding.mapping.start,binding.mapping.bytes},partial{binding.mapping.start+16384,16384},cross{binding.mapping.start-16384,32768};
 CHECK(sessionCall(session,NativeAdrenoMethodBoImport,partial,data)==kIOReturnBadArgument);CHECK(sessionCall(session,NativeAdrenoMethodBoImport,cross,data)==kIOReturnBadArgument);
 CHECK(!sessionCall(session,NativeAdrenoMethodBoImport,imp,data)&&display.imports==1&&!fixture.imports_live);NativeAdrenoAbiBoAllocReply duplicate{};CHECK(sessionCall(session,NativeAdrenoMethodBoImport,imp,duplicate)!=0);
 NativeAdrenoAbiBoMap dm{data.handle,0x820000,3,0,2,0};CHECK(!sessionCall(session,NativeAdrenoMethodBoMap,dm,mapped));
 NativeAdrenoAbiSubmit request{};request.buffer_count=1;request.buffers[0]={cmd.handle,0x800000,24};uint32_t h=0;CHECK(AdrenoPM4Type7(0x3d,5,&h)==AdrenoPM4Success);code[0]=h;code[1]=0x820008;code[2]=0;code[3]=0x12345678;code[4]=0;code[5]=0xfedcba98;
 const unsigned rounds=kind?1:8;
 for(unsigned n=0;n<rounds;++n){NativeAdrenoAbiSubmitReply reply{};code[3]^=n;if(kind==1)display.owned=false;
  const auto status=sessionCall(session,NativeAdrenoMethodSubmit,request,reply);
  if(kind==1){CHECK(status!=0&&!kicks);CHECK(session.shutdown()!=0&&!session.canReturn()&&p.task_refs);_exit(0);}
  if(kind==3){CHECK(status!=0&&kicks==1&&session.shutdown()!=0&&!session.canReturn()&&p.task_refs);_exit(0);}
  CHECK(!status&&reply.fence==n+2&&display.submits==n+1);
  NativeAdrenoAbiBoFree free{data.handle};CHECK(sessionCall(session,NativeAdrenoMethodBoFree,free)==kIOReturnBusy);
  NativeAdrenoAbiWaitFence wait{reply.fence,0};CHECK(sessionCall(session,NativeAdrenoMethodWaitFence,wait)==kIOReturnTimeout&&display.completes==n);
  fences[0]=ring.writeIndex();fences[1]=fences[3]=uint32_t(reply.fence);if(kind==2)display.owned=false;
  const auto complete=sessionCall(session,NativeAdrenoMethodWaitFence,wait);
  if(kind==2||kind==4){CHECK(complete!=0&&session.shutdown()!=0&&!session.canReturn()&&p.task_refs&&display.owned==bool(kind!=2));_exit(0);}
  CHECK(!complete&&display.completes==n+1);
 }
 if(kind==7){NativeAdrenoAbiBoFree free{data.handle};CHECK(!sessionCall(session,NativeAdrenoMethodBoFree,free)&&display.unimports==1);}
 if(kind==8)p.idle=false;
 const auto status=session.shutdown();
 if(kind==5||kind==6||kind==8){CHECK(status!=0&&!session.canReturn()&&p.task_refs&&!display.ended);_exit(0);}
 CHECK(!status&&session.canReturn()&&!p.task_refs&&display.ended&&!display.imports&&display.unimports==1);
 stopped=true;CHECK(!fixed.retire()&&fixed.canReturn());CHECK(ring.wait(ring.lastSubmitted(),nullptr,0,&seen)==NativeAdrenoRingFenceComplete&&!ring.detach());peer.stopped=true;CHECK(!peer.owner.detachAfterStop());peer.clearRoots();CHECK(!peer.owner.retireAfterRootsCleared());peer.release();CHECK(fixture.live.empty()&&fixture.metadata.empty()&&!fixture.imports_live);
}
int main(){for(unsigned n=0;n<9;++n){const pid_t child=fork();CHECK(child>=0);if(!child){scanout_session_case(n);_exit(0);}int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}puts("PASS: actual native16 display-bound process session, eight automatic fenced jobs, exact import bounds, explicit-free and process-exit cleanup, lost ownership/completion/unimport/restore/idle retention; GPU and display modeled");}
