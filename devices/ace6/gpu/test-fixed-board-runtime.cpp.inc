#define HAKIOS_ACE6_GPU_NATIVE_CLIENT 1
#define HAKIOS_ACE6_GPU_NATIVE_VM 1
#define ACE6_FIXED_NOP_HOST 1
#include "XnuFixedNopRuntime.cpp.inc"
#include <cstdarg>
struct BoardRuntimePeer {
 Peer p;std::thread thread;thread_t owner_thread=nullptr;
 bool masters=true,root=false,resident=false,cp_stopped=false;
 Ace6CpInitLease lease{};Ace6CpMemoryReport memory{};
 alignas(16384) uint32_t words[8192]{},ptrs[4096]{};
 Ace6CpCommandDoorbell *gate=nullptr;bool seed=true;unsigned writes=0;
 unsigned scenario=0;
 bool write_mode=false,cross_mode=false,repeat_mode=false;uint32_t *source=nullptr;
 static int owner(void *p){return current_thread()==static_cast<BoardRuntimePeer *>(p)->owner_thread;}
 static int stopped(void *p){return static_cast<BoardRuntimePeer *>(p)->masters;}
 static int roots(void *p){return static_cast<BoardRuntimePeer *>(p)->root;}
 static int live(void *p){return static_cast<BoardRuntimePeer *>(p)->resident;}
 static int halted(void *p){return static_cast<BoardRuntimePeer *>(p)->cp_stopped;}
 static int raw(void *p,uint32_t reg,uint32_t v){auto &b=*static_cast<BoardRuntimePeer *>(p);CHECK(Ace6CpInitWriteAllowed(&b.lease,reg,v));
  CHECK(reg==A8XX_CP_RB_WPTR&&v==Ace6FixedFinalWptr(b.writes+1));if(b.write_mode){CHECK(!host_maps.load());uint32_t packet[19]{};CHECK(!b.p.owner.vm()->peekWords(Ace6FrozenNopIb::Iova,packet,19)&&packet[0]==Ace6FrozenNopIb::writeHeader()&&packet[1]==0x800000+Ace6FixedWriteTargetOffset(b.cross_mode)&&!packet[2]);for(unsigned n=0;n<16;++n)b.source[Ace6FixedWriteTargetOffset(b.cross_mode)/4+n]=packet[n+3];}
  b.writes++;b.ptrs[0]=v;b.ptrs[1]=b.writes+1;b.ptrs[2]=v;b.ptrs[3]=b.writes+1;return 0;}
 static int read(void *,uint32_t,uint32_t *v){*v=0;return 0;}static int barrier(void *){return 0;}
 static uint64_t now(void *){return 1;}static int delay(void *,uint32_t){return 0;}
 static int doorbell(void *p,uint32_t reg,uint32_t v){auto &b=*static_cast<BoardRuntimePeer *>(p);return b.seed?0:b.gate->write(reg,v);}
 Ace6CpControlOps io{this,read,raw,barrier,now,delay};
};
static BoardRuntimePeer *board;
extern "C" void *hakios_ace6_gpu_native_vm_live(){return board&&BoardRuntimePeer::owner(board)?board->p.owner.vm():nullptr;}
extern "C" int hakios_ace6_gpu_client_stop_requested(){return 0;}
extern "C" int hakios_ace6_gpu_client_write_profile(){return board&&board->write_mode;}
extern "C" int hakios_ace6_gpu_client_cross_profile(){return board&&board->cross_mode;}
extern "C" int hakios_ace6_gpu_client_exit_profile(){return 0;}
extern "C" int hakios_ace6_gpu_client_wide_profile(){return 0;}
extern "C" int hakios_ace6_gpu_client_automatic_profile(){return 0;}
extern "C" int hakios_ace6_gpu_cp_commands_idle(){return board&&BoardRuntimePeer::owner(board)&&board->resident&&!board->cp_stopped?1:0;}
extern "C" int hakios_ace6_gpu_client_render_profile(){return 0;}
extern "C" int hakios_ace6_gpu_client_copy_profile(){return 0;}
extern "C" int hakios_ace6_gpu_client_fill_profile(){return 0;}
extern "C" int hakios_ace6_gpu_client_repeat_profile(){return board&&board->repeat_mode;}
extern "C" const Ace6CpMemoryReport *hakios_ace6_gpu_cp_memory_report(){return &board->memory;}
extern "C" int hakios_ace6_gpu_cp_bind_commands(Ace6CpCommandDoorbell *gate,const Ace6CpCommandChecks *checks,NativeAdrenoRing *ring){
 board->gate=gate;return gate->begin(&board->lease,&board->io,*checks,board->words,ring->memptrs());
}
extern "C" int hakios_ace6_gpu_cp_release_commands(Ace6CpCommandDoorbell *gate){CHECK(gate->retired());return 0;}
extern "C" int hakios_ace6_gpu_cp_memory_nop_begin(Ace6CpInitLease *s,Ace6CpCommandDoorbell *,const Ace6CpNopProofs *,int idle){
 CHECK(s==&board->lease&&idle&&s->command_phase==1);board->memory.nop_armed=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_nop_stopped(unsigned ptr,unsigned scratch,unsigned mask,int idle){
 CHECK(board->cp_stopped&&ptr==Ace6FixedFinalWptr(board->repeat_mode?8:1)&&scratch==Ace6FixedFinalFence(board->repeat_mode?8:1)&&!mask&&idle);board->memory.nop_stopped=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_work_fixed_nop(const Ace6CpFixedNopHooks *hooks){
 auto &b=*board;NativeAdrenoRing ring;NativeAdrenoRingIo io{&b,BoardRuntimePeer::doorbell,BoardRuntimePeer::read,BoardRuntimePeer::barrier,nullptr,nullptr,nullptr};NativeAdrenoRingCache cache{};
 CHECK(!ring.attach(&io,&cache,b.words,sizeof(b.words),A830_GPU_VA_RING,b.ptrs,sizeof(b.ptrs),A830_GPU_VA_MEMPTRS));
 uint32_t w[23]{},at=0;CHECK(!Ace6MemWriteExpected(w));CHECK(!ring.submitRaw(w,10,&at)&&!ring.submitRaw(w+10,2,&at)&&!ring.submit(w+12,4,&at));
 b.ptrs[0]=23;b.ptrs[1]=1;uint32_t seen=0;CHECK(ring.wait(1,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);b.seed=false;
 b.lease.phase=1;b.lease.step=30;b.lease.init_done=1;b.lease.exec_done=1;b.lease.secure_done=1;b.lease.post.done=1;b.lease.memwrite.phase=2;b.lease.memwrite.completed=1;
 Ace6CpSetupView view{(uintptr_t)b.words,(uintptr_t)b.ptrs,sizeof(b.words),sizeof(b.ptrs),0,0,0,0};
 const int ran=hooks->run(hooks->cookie,&ring,&b.lease,&view);
 if(ran){CHECK(b.scenario==1&&ace6_native_client_iokit_cp_scope_end()!=0);return -1;}
 const unsigned final_fence=Ace6FixedFinalFence(b.repeat_mode?8:1),final_ptr=Ace6FixedFinalWptr(b.repeat_mode?8:1);
 CHECK(ring.lastSubmitted()==final_fence&&ring.writeIndex()==final_ptr&&b.lease.command_drained);
 CHECK(ring.wait(final_fence,nullptr,0,&seen)==NativeAdrenoRingFenceComplete);
 b.cp_stopped=true;b.resident=false;b.lease.phase=3;b.lease.stop_done=1;b.lease.gx_ack=1;b.lease.client_ack=1;b.lease.arb_ack=2;
 Ace6CpHwInitReport r{};r.nop_fence=final_fence;r.nop_wptr=r.nop_rptr=final_ptr;r.nop_scratch=final_fence;r.nop_idle=1;
 CHECK(!hooks->stopped(hooks->cookie,&b.lease,&r));CHECK(!ace6_native_client_iokit_cp_scope_end());CHECK(!ring.detach());
 b.lease.phase=2;b.lease.step=60;return 0;
}
extern "C" void hakios_tl(const char *format,...){va_list ap;va_start(ap,format);std::vprintf(format,ap);va_end(ap);}
static void board_unmap(IOUserClient *c,uint64_t handle,uint32_t token,IOMemoryMap *mapping){
 IOMemoryDescriptor *d=nullptr;IOOptionBits flags=0;CHECK(!c->clientMemoryForType(token,&flags,&d));auto *r=d->createMappingInTask(current_task(),mapping->getAddress(),kIOMapAnywhere|kIOMapReference);CHECK(r==mapping);r->release();d->release();NativeAdrenoAbiBoCpuUnmap drop{handle,token,0};CHECK(!invoke(c,14,drop));mapping->release();
}
static int board_case(unsigned scenario){
 BoardRuntimePeer b;b.scenario=scenario;b.write_mode=scenario>=2;b.cross_mode=scenario>=3;b.repeat_mode=scenario==4;board=&b;b.p.allocate();CHECK(!b.p.prepare());b.p.expose();CHECK(!b.p.owner.attach(b.p.adapter.programmer()));
 b.thread=std::thread([&]{
  host_task=kernel_task;b.owner_thread=current_thread();
  const Ace6FixedNopRuntimeOps ops{&b,BoardRuntimePeer::owner,BoardRuntimePeer::stopped,BoardRuntimePeer::roots,BoardRuntimePeer::live,BoardRuntimePeer::halted};
  CHECK(!hakios_ace6_gpu_fixed_prepare(&ops));b.masters=false;b.resident=true;
  const int result=hakios_ace6_gpu_fixed_work();
  if(scenario==1){CHECK(result!=0&&fixed_code&&!fixed_ib.canReturn()&&!ace6_native_client_iokit_can_return()&&b.p.tables.deviceReferences()==2&&b.p.data.backed()&&get(&g.command_scope_ended));_exit(0);}
  CHECK(!result);CHECK(!ace6_native_client_iokit_can_return());
  CHECK(hakios_ace6_gpu_fixed_retire()!=0&&!ace6_native_client_iokit_can_return());b.masters=true;
  CHECK(!hakios_ace6_gpu_fixed_retire()&&ace6_native_client_iokit_can_return());
  b.p.stopped=true;CHECK(!b.p.owner.detachAfterStop());b.p.clearRoots();b.root=true;CHECK(!b.p.owner.retireAfterRootsCleared());
  CHECK(!fixed_gate.retire()&&!hakios_ace6_gpu_cp_release_commands(&fixed_gate));b.memory.nop_checked=0x38000;b.memory.released=1;
  b.p.release();hakios_ace6_gpu_fixed_report();
 });
 const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
 while(!get(&g.published)&&std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
 CHECK(get(&g.published)&&g.service->fixed_nop_property);IOUserClient *c=openClient();uint64_t handle=0;NativeAdrenoAbiBoCpuMapReply cpu{};if(b.cross_mode){NativeAdrenoAbiBoAlloc a{20480,12,0};NativeAdrenoAbiBoAllocReply r{};CHECK(!invoke(c,2,a,r));handle=r.handle;NativeAdrenoAbiBoCpuMap q{handle};CHECK(!invoke(c,13,q,cpu));}else cpu=ownBo(c,&handle);
 auto *mapping=c->mapClientMemory64(cpu.token,current_task(),kIOMapAnywhere|kIOMapWriteCombineCache);CHECK(mapping);
 auto *source=static_cast<uint32_t *>(fixture.live.back()->getBytesNoCopy());b.source=source;source[0]=Ace6FrozenNopIb::header();source[1]=0;
 NativeAdrenoAbiBoMap map{handle,0x800000,b.write_mode?3u:1u,0,2,0};NativeAdrenoAbiBoMapReply mr{};CHECK(!invoke(c,3,map,mr));
 if(b.write_mode){board_unmap(c,handle,cpu.token,mapping);mapping=nullptr;}
 if(scenario==1)source[0]=0xdeadbeef;
 NativeAdrenoAbiSubmit q{};q.buffer_count=1;q.buffers[0]={handle,0x800000,8};
 const unsigned rounds=b.repeat_mode?8:1;
 for(unsigned round=0;round<rounds;++round){
  if(round){NativeAdrenoAbiBoCpuMap reset{handle};CHECK(!invoke(c,13,reset,cpu));mapping=c->mapClientMemory64(cpu.token,current_task(),kIOMapAnywhere|kIOMapWriteCombineCache);CHECK(mapping);std::memset(source,0,Ace6FixedWriteGuardBytes(b.cross_mode));source[0]=Ace6FrozenNopIb::header();board_unmap(c,handle,cpu.token,mapping);mapping=nullptr;}
  NativeAdrenoAbiSubmitReply r{};const auto submitted=invoke(c,5,q,r);CHECK(scenario==1?submitted==kIOReturnBadArgument:!submitted&&r.fence==round+2);
  if(!b.write_mode){source[0]=0xdeadbeef;source[1]=0xffffffff;}NativeAdrenoAbiWaitFence wait{round+2,0};if(scenario!=1)CHECK(!invoke(c,6,wait));
  if(b.write_mode){NativeAdrenoAbiBoCpuMap remap{handle};CHECK(!invoke(c,13,remap,cpu));mapping=c->mapClientMemory64(cpu.token,current_task(),kIOMapAnywhere|kIOMapWriteCombineCache);CHECK(mapping);for(unsigned n=0;n<16;++n)CHECK(source[Ace6FixedWriteTargetOffset(b.cross_mode)/4+n]==Ace6FixedWritePattern(n));}
  board_unmap(c,handle,cpu.token,mapping);mapping=nullptr;
 }
 NativeAdrenoAbiBoFree free{handle};CHECK(!invoke(c,4,free));
 CHECK(!c->clientClose());c->release();
 b.thread.join();CHECK(b.writes==(b.repeat_mode?8u:1u)&&fixed_prepared&&fixed_ran&&fixed_stopped&&fixed_retired&&!fixed_code&&fixed_gate.retired());
 CHECK(fixture.live.empty()&&fixture.metadata.empty()&&!host_task_refs.load());
 puts("PASS: actual fixed runtime + real native16 VM/frozen IB/IOKit executor/client/submit/ring; software CP/firmware-stop peers; order attach, private prepare, publish, task submit, drain, CP scope end, GMU/master stop, private retirement, VM detach, roots clear and gate/backing retirement; no hardware");
 return 0;
}
int main(){for(unsigned scenario:{1u,2u,3u,4u}){pid_t child=fork();CHECK(child>=0);if(!child){int result=board_case(scenario);std::fflush(stdout);_exit(result);}int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}puts("PASS: rejected command retention and fixed GPU-write runtime with user aliases revoked, guarded verification, remap and complete retirement; software CP only");return board_case(0);}
