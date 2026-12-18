/* SPDX-License-Identifier: MIT */
/* Appended to real native16 VM/core host fixture; task/queue/views are peers. */
#include "NativeClientSession.h"
#include "NativeClientExecutor.h"
#include <chrono>
#include <thread>
#include <mutex>
#include <condition_variable>
struct SessionPeer {
 Peer p;Ace6NativeClientSession session;void *task=reinterpret_cast<void *>(2);
 unsigned held=0,dropped=0,exec_calls=0,command_completions=0,fail_completion=0;bool views[256]{};int delivery=0;
 bool view_fail=false,drop_fail=false,foreign_vm=false,block_view=false,block_vm=false;uint64_t timeout=2000000;unsigned polls=0;NativeAdrenoVm other;
 std::mutex mutex;std::condition_variable changed;bool block=false,entered=false,resume=false;
 bool real=false,stop=false,ready=false,notified=false;std::thread thread;std::thread::id worker_id;Ace6NativeClientExecutor channel;
 static NativeAdrenoVm *vm(void *p){auto &s=*static_cast<SessionPeer *>(p);if(s.block_vm){std::unique_lock<std::mutex> l(s.mutex);s.changed.wait(l,[&]{return s.resume;});}return s.foreign_vm?&s.other:s.p.owner.vm();}
 static int worker(void *p){auto &s=*static_cast<SessionPeer *>(p);return s.real?std::this_thread::get_id()==s.worker_id:s.p.thread;}
 static uint64_t now(void *){return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
 static int wake(void *p){auto &s=*static_cast<SessionPeer *>(p);{std::lock_guard<std::mutex> l(s.mutex);s.notified=true;}s.changed.notify_all();return 0;}
 static int wait(void *p,uint64_t deadline){auto &s=*static_cast<SessionPeer *>(p);std::unique_lock<std::mutex> l(s.mutex);
  return s.changed.wait_until(l,std::chrono::steady_clock::time_point(std::chrono::microseconds(deadline)),[&]{return s.channel.state()==4||s.channel.state()==6;})?0:-1;}
 static void notify(void *p){static_cast<SessionPeer *>(p)->changed.notify_all();}
 void startWorker(){real=true;CHECK(!channel.configure({this,now,worker,wake,wait,notify}));
  thread=std::thread([&]{std::unique_lock<std::mutex> l(mutex);worker_id=std::this_thread::get_id();ready=true;changed.notify_all();
   for(;;){changed.wait(l,[&]{return stop||notified;});if(stop)break;notified=false;l.unlock();p.thread=true;(void)channel.poll();p.thread=false;l.lock();polls++;changed.notify_all();}});
  std::unique_lock<std::mutex> l(mutex);changed.wait(l,[&]{return ready;});
 }
 void stopWorker(){CHECK(channel.seal()&&channel.canReturn());{std::lock_guard<std::mutex> l(mutex);stop=true;}changed.notify_all();thread.join();}
 static int execute(void *p,void (*fn)(void *),void *arg){
  auto &s=*static_cast<SessionPeer *>(p);s.exec_calls++;
  if(s.real)return s.channel.run(fn,arg,s.timeout);
  if(s.block){std::unique_lock<std::mutex> l(s.mutex);s.entered=true;s.changed.notify_all();s.changed.wait(l,[&]{return s.resume;});}
  if(s.delivery==1)return -1;if(s.delivery==2)return 0;
  s.p.thread=s.delivery!=3;fn(arg);if(s.delivery==4)fn(arg);s.p.thread=false;return s.delivery==5?-1:0;
 }
 static int hold(void *p,void *t){auto &s=*static_cast<SessionPeer *>(p);CHECK(t==s.task);s.held++;return 0;}
 static void drop(void *p,void *t){auto &s=*static_cast<SessionPeer *>(p);CHECK(t==s.task&&s.held==1);for(bool v:s.views)CHECK(!v);s.held--;s.dropped++;}
 static IOReturn make(void *p,void *t,uint32_t token,const NativeAdrenoPhysicalSpan *spans,size_t count,size_t bytes){
  auto &s=*static_cast<SessionPeer *>(p);CHECK(s.p.thread&&t==s.task&&token>0&&token<=256&&spans&&count&&!(bytes&16383));
  size_t covered=0;for(size_t i=0;i<count;++i){CHECK(spans[i].offset==covered&&!(spans[i].physical&16383)&&!(spans[i].bytes&16383));covered+=spans[i].bytes;}CHECK(covered==bytes);
  s.views[token-1]=true;if(s.block_view){std::unique_lock<std::mutex> l(s.mutex);s.changed.wait(l,[&]{return s.resume;});}return s.view_fail?kIOReturnIOError:kIOReturnSuccess;
 }
 static IOReturn unview(void *p,void *t,uint32_t token){
  auto &s=*static_cast<SessionPeer *>(p);CHECK(s.p.thread&&t==s.task&&token<=256);if(s.drop_fail)return kIOReturnIOError;
  if(token)s.views[token-1]=false;else for(bool &v:s.views)v=false;return 0;
 }
 Ace6NativeClientEnvironment env(){return {this,vm,worker,execute,hold,drop,make,unview,{this,[](void *)->uint64_t{return 123;},nullptr}};}
 void start(){p.allocate();CHECK(!p.prepare());p.expose();CHECK(!p.owner.attach(p.adapter.programmer()));p.thread=false;events=0;}
 IOReturn open(){return session.open(task,env(),0x800000,0x800000);}
 template<class I,class O> IOReturn call(unsigned m,const I &in,O &out){return session.call(task,m,&in,sizeof(in),&out,sizeof(out));}
 template<class I> IOReturn call(unsigned m,const I &in){return session.call(task,m,&in,sizeof(in),nullptr,0);}
 void finish(){CHECK(session.canReturn()&&!held);p.thread=true;p.stopped=true;CHECK(!p.owner.detachAfterStop());p.clearRoots();CHECK(!p.owner.retireAfterRootsCleared());p.release();}
 unsigned phase(){Ace6NativeClientSessionReport r{};CHECK(session.snapshot(&r));return r.phase;}
};
static void positive_session(){
 SessionPeer s;s.start();CHECK(!s.open()&&s.held==1&&!s.p.thread);
 NativeAdrenoAbiParams params{};CHECK(!s.session.call(s.task,1,nullptr,0,&params,sizeof(params)));CHECK(params.abi_version==2&&params.flags==1&&params.max_bo_bytes==0x800000);
 for(size_t bytes:{4096u,8192u,12288u,16384u,20480u,65536u}){
  NativeAdrenoAbiBoAlloc q{bytes,12,0};NativeAdrenoAbiBoAllocReply a{};CHECK(!s.call(2,q,a)&&a.handle);
  NativeAdrenoAbiBoCpuMap cm{a.handle};NativeAdrenoAbiBoCpuMapReply cr{},second{};CHECK(!s.call(13,cm,cr));CHECK(!s.session.view(s.task,cr.token)&&s.views[cr.token-1]);
  CHECK(!s.call(13,cm,second)&&second.token==cr.token);
  NativeAdrenoAbiBoMap map{a.handle,0x800000,3,0,2,0};NativeAdrenoAbiBoMapReply mr{};CHECK(!s.call(3,map,mr)&&mr.iova==map.iova);
  NativeAdrenoAbiBoFree f{a.handle};CHECK(s.call(4,f)==kIOReturnBusy);
  NativeAdrenoAbiBoCpuUnmap u{a.handle,cr.token,0};CHECK(!s.call(14,u)&&s.views[cr.token-1]);CHECK(!s.call(14,u)&&!s.views[cr.token-1]);CHECK(!s.call(4,f));CHECK(s.session.view(s.task,cr.token)!=0);
 }
 for(size_t bytes:{8192u,20480u}){
  NativeAdrenoAbiBoImport q{0x50000000,bytes};NativeAdrenoAbiBoAllocReply a{};CHECK(!s.call(16,q,a));CHECK(fixture_import_task==s.task&&fixture.imports_live==1);
  NativeAdrenoAbiBoMap m{a.handle,0x800000,1,0,2,0};NativeAdrenoAbiBoMapReply r{};CHECK(!s.call(3,m,r));NativeAdrenoAbiBoFree f{a.handle};CHECK(!s.call(4,f)&&!fixture.imports_live);
 }
 CHECK(!s.session.seal());CHECK(s.session.view(s.task,1)==kIOReturnNotReady);CHECK(!s.session.close(s.task)&&s.session.seal()&&s.dropped==1);s.finish();
}
static unsigned refusals_session(){
 SessionPeer s;s.start();CHECK(!s.open());unsigned n=0;NativeAdrenoAbiParams out{};const unsigned calls=s.exec_calls;
 CHECK(s.session.call(reinterpret_cast<void *>(3),1,nullptr,0,&out,sizeof(out))==kIOReturnNotPermitted);n++;CHECK(s.session.close(reinterpret_cast<void *>(3))==kIOReturnNotPermitted);n++;
 for(unsigned m=0;m<80;++m){if(m==1||m==2||m==3||m==4||m==13||m==14||m==16)continue;CHECK(s.session.call(s.task,m,nullptr,0,nullptr,0)==kIOReturnUnsupported);n++;}
 for(unsigned m:{1u,2u,3u,4u,13u,14u,16u}){
  unsigned char in[128]{},out[128];memset(out,0xa5,sizeof(out));const size_t ni=NativeAdrenoUserClient::inputSize(m),no=NativeAdrenoUserClient::outputSize(m);
  for(int d:{-1,1}){if(ni||d>0){CHECK(s.session.call(s.task,m,in,ni+d,out,no)==kIOReturnBadArgument);n++;}if(no||d>0){CHECK(s.session.call(s.task,m,in,ni,out,no+d)==kIOReturnBadArgument);n++;}}
  if(ni){CHECK(s.session.call(s.task,m,nullptr,ni,out,no)==kIOReturnBadArgument);n++;}if(no){CHECK(s.session.call(s.task,m,in,ni,nullptr,no)==kIOReturnBadArgument);n++;}for(auto c:out)CHECK(c==0xa5);
 }
 CHECK(s.exec_calls==calls);NativeAdrenoAbiBoAlloc q{0x801000,12,0};NativeAdrenoAbiBoAllocReply a{0xface};CHECK(s.call(2,q,a)==kIOReturnNoResources&&a.handle==0xface);n++;
 q.bytes=4096;CHECK(!s.call(2,q,a));NativeAdrenoAbiBoMap m{a.handle,0x7ff000,3,0,2,0};NativeAdrenoAbiBoMapReply r{};CHECK(s.call(3,m,r)==kIOReturnBadArgument);n++;
 CHECK(!s.session.close(s.task));s.finish();return n;
}
static void race_session(){
 SessionPeer s;s.start();CHECK(!s.open());s.block=true;IOReturn result=-1;NativeAdrenoAbiParams out{};
 std::thread t([&]{result=s.session.call(s.task,1,nullptr,0,&out,sizeof(out));});{std::unique_lock<std::mutex> l(s.mutex);s.changed.wait(l,[&]{return s.entered;});}
 CHECK(!s.session.canReturn()&&!s.session.seal());CHECK(s.session.close(s.task)==kIOReturnBusy);CHECK(s.session.call(s.task,1,nullptr,0,&out,sizeof(out))==kIOReturnBusy);
 {std::lock_guard<std::mutex> l(s.mutex);s.resume=true;}s.changed.notify_all();t.join();CHECK(!result);s.block=false;CHECK(!s.session.close(s.task));s.finish();
}
static bool session_flow(SessionPeer &s){
 if(s.open())return false;
 for(size_t bytes:{4096u,20480u,65536u}){
  NativeAdrenoAbiBoAlloc q{bytes,12,0};NativeAdrenoAbiBoAllocReply a{};if(s.call(2,q,a))return false;
  NativeAdrenoAbiBoCpuMap cm{a.handle};NativeAdrenoAbiBoCpuMapReply cr{};if(s.call(13,cm,cr)||s.session.view(s.task,cr.token))return false;
  NativeAdrenoAbiBoMap m{a.handle,0x800000,3,0,2,0};NativeAdrenoAbiBoMapReply mr{};if(s.call(3,m,mr))return false;
  NativeAdrenoAbiBoCpuUnmap u{a.handle,cr.token,0};if(s.call(14,u))return false;NativeAdrenoAbiBoFree f{a.handle};if(s.call(4,f))return false;
 }
 NativeAdrenoAbiBoImport q{0x50000000,20480};NativeAdrenoAbiBoAllocReply a{};if(s.call(16,q,a))return false;NativeAdrenoAbiBoMap m{a.handle,0x800000,1,0,2,0};NativeAdrenoAbiBoMapReply mr{};if(s.call(3,m,mr))return false;return !s.session.close(s.task);
}
static void isolated_session(unsigned kind,unsigned at=0,unsigned effect=0){
 SessionPeer s;s.start();
 if(!kind){fail_at=at;after=effect;const bool pass=session_flow(s);if(!pass&&s.phase()==2)(void)s.session.close(s.task);if(s.session.canReturn()){s.finish();_exit(0);}}
 else{CHECK(!s.open());
  if(kind<=5){s.delivery=(int)kind;NativeAdrenoAbiParams out{};CHECK(s.session.call(s.task,1,nullptr,0,&out,sizeof(out))!=0);}
  if(kind==6){s.foreign_vm=true;NativeAdrenoAbiParams out{};CHECK(s.session.call(s.task,1,nullptr,0,&out,sizeof(out))!=0);}
  if(kind==7||kind==8){NativeAdrenoAbiBoAlloc q{4096,12,0};NativeAdrenoAbiBoAllocReply a{};CHECK(!s.call(2,q,a));NativeAdrenoAbiBoCpuMap m{a.handle};NativeAdrenoAbiBoCpuMapReply mr{};CHECK(!s.call(13,m,mr));
   if(kind==7){s.view_fail=true;CHECK(s.session.view(s.task,mr.token)!=0);}else{CHECK(!s.session.view(s.task,mr.token));s.drop_fail=true;CHECK(s.session.close(s.task)!=0);}}
 }
 CHECK(!s.session.canReturn()&&s.held==1&&s.dropped==0);CHECK(s.p.tables.deviceReferences()==2&&s.p.data.deviceReferences()>=2);CHECK(s.session.close(s.task)!=0);_exit(0);
}
int main(){
 for(unsigned during_open=0;during_open<2;++during_open){pid_t child=fork();CHECK(child>=0);if(!child){
  SessionPeer s;s.start();s.startWorker();
  if(during_open){s.block_vm=true;s.timeout=30000;CHECK(s.open()!=0);}
  else{CHECK(!s.open());NativeAdrenoAbiBoAlloc q{4096,12,0};NativeAdrenoAbiBoAllocReply a{};CHECK(!s.call(2,q,a));
   NativeAdrenoAbiBoCpuMap m{a.handle};NativeAdrenoAbiBoCpuMapReply r{};CHECK(!s.call(13,m,r));s.block_view=true;s.timeout=30000;CHECK(s.session.view(s.task,r.token)!=0);}
  Ace6NativeClientSessionReport report{};CHECK(s.session.transportLost()&&!s.session.snapshot(&report)&&!s.session.canReturn()&&!s.session.seal()&&s.session.shutdown()!=0);
  {std::lock_guard<std::mutex> l(s.mutex);s.resume=true;s.stop=true;}s.changed.notify_all();s.thread.join();
  CHECK(s.held==1&&s.dropped==0&&!s.session.canReturn()&&s.p.tables.deviceReferences()==2);_exit(0);
 }int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 {SessionPeer s;s.start();CHECK(s.session.shutdown()==0&&s.open()!=0);s.finish();}
 {SessionPeer s;s.start();fixture.metadata_fail=true;CHECK(s.open()==kIOReturnNoMemory);fixture.metadata_fail=false;CHECK(s.dropped==1&&!s.held);s.finish();}
 {SessionPeer s;s.start();CHECK(!s.open());NativeAdrenoAbiBoAlloc q{4096,12,0};NativeAdrenoAbiBoAllocReply a{};CHECK(!s.call(2,q,a));
  NativeAdrenoAbiBoCpuMap m{a.handle};NativeAdrenoAbiBoCpuMapReply r{};CHECK(!s.call(13,m,r)&&!s.session.view(s.task,r.token));CHECK(!s.session.shutdown()&&!s.session.shutdown());s.finish();}
 {SessionPeer real;real.start();real.startWorker();CHECK(session_flow(real));real.stopWorker();real.finish();}
 positive_session();const unsigned n=refusals_session();race_session();SessionPeer s;s.start();CHECK(session_flow(s));const unsigned ops=events;s.finish();
 for(unsigned k=1;k<=8;++k){pid_t child=fork();CHECK(child>=0);if(!child)isolated_session(k);int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 for(unsigned effective=0;effective<2;++effective)for(unsigned at=1;at<=ops;++at){pid_t child=fork();CHECK(child>=0);if(!child)isolated_session(0,at,effective);int status=0;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
 std::printf("PASS: native16 task-bound session, 6 BO sizes, 2 imports, exact ABI, CPU views, worker/close race; %u refusals, %u operation faults, 10 retention controls including in-flight open/view timeout; no IOService or GPU execution\n",n,2*ops);
}
