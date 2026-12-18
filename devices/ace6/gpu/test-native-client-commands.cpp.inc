/* SPDX-License-Identifier: MIT */
struct CommandPeer {
 SessionPeer s;NativeAdrenoRing ring;
 alignas(16384) uint32_t words[8192]{},fences[4096]{};
 unsigned writes=0;bool fail_write=false;
 static int write(void *p,uint32_t,uint32_t){auto &c=*static_cast<CommandPeer *>(p);c.writes++;return c.fail_write?-1:0;}
 static int read(void *,uint32_t,uint32_t *v){*v=0;return 0;}
 static int barrier(void *){return 0;}
 void start(){
  s.start();NativeAdrenoRingIo io{this,write,read,barrier,nullptr,nullptr,nullptr};
  NativeAdrenoRingCache cache{};
  CHECK(!ring.attach(&io,&cache,words,sizeof(words),0x100000,fences,sizeof(fences),0x108000));
  s.p.thread=true;s.p.owner.vm()->setFenceSource(&fences[1]);s.p.thread=false;
  CHECK(!s.session.open(s.task,s.env(),0x800000,0x800000,&ring));
 }
 uint64_t allocate(){
  NativeAdrenoAbiBoAlloc a{4096,12,0};NativeAdrenoAbiBoAllocReply out{};CHECK(!s.call(2,a,out));
  NativeAdrenoAbiBoMap m{out.handle,0x800000,3,0,2,0};NativeAdrenoAbiBoMapReply mr{};CHECK(!s.call(3,m,mr));return out.handle;
 }
 void complete(uint64_t fence){fences[1]=(uint32_t)fence;fences[0]=ring.writeIndex();}
 void finish(){CHECK(!s.session.shutdown());
  if(ring.lastSubmitted()){CHECK(ring.detach()==kIOReturnBusy);uint32_t observed=0;auto clock=s.env().clock;
   CHECK(ring.wait(ring.lastSubmitted(),&clock,0,&observed)==NativeAdrenoRingFenceComplete);}
  CHECK(!ring.detach());s.finish();}
};
static void command_positive(){
 CommandPeer c;c.start();const uint64_t handle=c.allocate();
 NativeAdrenoAbiSubmit in{};in.buffer_count=128;
 for(auto &b:in.buffers)b={handle,0x800000,4};
 NativeAdrenoAbiSubmitReply out{};
 in.buffers[127].handle=handle+123;CHECK(c.s.call(5,in,out)!=0&&!c.writes);in.buffers[127].handle=handle;
 CHECK(c.s.session.call(reinterpret_cast<void *>(3),5,&in,sizeof(in),&out,sizeof(out))==kIOReturnNotPermitted);
 CHECK(c.s.session.call(c.s.task,5,&in,sizeof(in)-1,&out,sizeof(out))==kIOReturnBadArgument);
 CHECK(!c.s.call(5,in,out)&&out.fence&&c.writes==1);
 NativeAdrenoAbiBoFree release{handle};CHECK(c.s.call(4,release)==kIOReturnBusy);
 NativeAdrenoAbiWaitFence poll{out.fence,1};CHECK(c.s.call(6,poll)==kIOReturnUnsupported);
 poll.timeout_ns=0;CHECK(c.s.call(6,poll)!=0);CHECK(c.s.call(4,release)==kIOReturnBusy);
 c.complete(out.fence);CHECK(!c.s.call(6,poll));CHECK(!c.s.call(4,release));c.finish();
}
static void command_copy(){
 CommandPeer c;c.start();const uint64_t handle=c.allocate();
 NativeAdrenoAbiSubmit in{};in.buffer_count=128;for(auto &b:in.buffers)b={handle,0x800000,4};
 NativeAdrenoAbiSubmitReply out{};c.s.block=true;IOReturn result=-1;
 std::thread caller([&]{result=c.s.call(5,in,out);});
 {std::unique_lock<std::mutex> l(c.s.mutex);c.s.changed.wait(l,[&]{return c.s.entered;});}
 in.buffers[127].handle=0;in.buffer_count=0;
 {std::lock_guard<std::mutex> l(c.s.mutex);c.s.resume=true;}c.s.changed.notify_all();caller.join();
 CHECK(!result&&out.fence&&c.writes==1);c.complete(out.fence);c.finish();
}
static void command_retained(unsigned kind){
 CommandPeer c;c.start();const uint64_t handle=c.allocate();
 NativeAdrenoAbiSubmit in{};in.buffer_count=1;in.buffers[0]={handle,0x800000,4};NativeAdrenoAbiSubmitReply out{};
 c.fail_write=kind==1;const IOReturn sent=c.s.call(5,in,out);
 CHECK(kind?sent!=0:sent==0);
 CHECK(c.s.session.shutdown()!=0&&!c.s.session.canReturn()&&c.s.held==1);
 CHECK(!c.s.p.owner.canReturn()&&c.s.p.tables.deviceReferences()==2&&!fixture.live.empty());
 _exit(0);
}
int main(){
 command_positive();command_copy();
 for(unsigned k=0;k<2;k++){pid_t child=fork();CHECK(child>=0);if(!child)command_retained(k);int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 {SessionPeer s;s.start();CHECK(!s.open());NativeAdrenoAbiSubmit q{};NativeAdrenoAbiSubmitReply out{};CHECK(s.call(5,q,out)==kIOReturnUnsupported);CHECK(!s.session.shutdown());s.finish();}
 {SessionPeer s;s.start();NativeAdrenoRing ring;CHECK(s.session.open(s.task,s.env(),0x800000,0x800000,&ring)==kIOReturnNotReady&&!s.held);CHECK(!s.session.shutdown());s.finish();}
 std::puts("PASS: actual native16 task/VM/client/submit/ring; 128-IB snapshot and caller mutation, invalid tail/task/length, in-flight BO hold, fence retirement, task-close and poisoned-commit retention; default refuses commands; software CP only");
}
