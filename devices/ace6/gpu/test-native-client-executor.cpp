/* SPDX-License-Identifier: MIT */
#include "NativeClientExecutor.h"
#include <chrono>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::abort();}}while(0)
struct Harness {
 Ace6NativeClientExecutor channel;std::mutex lock;std::condition_variable changed;std::thread thread;std::thread::id worker;
 bool ready=false,pending=false,stop=false,block=false,entered=false,resume=false;unsigned count=0;
 static uint64_t now(void *){return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
 static int on(void *p){return std::this_thread::get_id()==static_cast<Harness *>(p)->worker;}
 static int wake(void *p){auto &s=*static_cast<Harness *>(p);{std::lock_guard<std::mutex> l(s.lock);s.pending=true;}s.changed.notify_all();return 0;}
 static int wait(void *p,uint64_t deadline){auto &s=*static_cast<Harness *>(p);std::unique_lock<std::mutex> l(s.lock);return s.changed.wait_until(l,std::chrono::steady_clock::time_point(std::chrono::microseconds(deadline)),[&]{return s.channel.state()==4||s.channel.state()==6;})?0:-1;}
 static void notify(void *p){static_cast<Harness *>(p)->changed.notify_all();}
 static void action(void *p){auto &s=*static_cast<Harness *>(p);CHECK(on(p));
  CHECK(s.channel.run(action,p,1000)!=0);std::unique_lock<std::mutex> l(s.lock);s.entered=true;s.changed.notify_all();if(s.block)s.changed.wait(l,[&]{return s.resume;});s.count++;}
 void start(){CHECK(!channel.configure({this,now,on,wake,wait,notify}));thread=std::thread([&]{std::unique_lock<std::mutex> l(lock);worker=std::this_thread::get_id();ready=true;changed.notify_all();for(;;){changed.wait(l,[&]{return pending||stop;});if(stop)break;pending=false;l.unlock();(void)channel.poll();l.lock();}});std::unique_lock<std::mutex> l(lock);changed.wait(l,[&]{return ready;});}
 void finish(){ {std::lock_guard<std::mutex> l(lock);stop=true;resume=true;}changed.notify_all();thread.join();}
};
struct Fake {
 Ace6NativeClientExecutor q;uint64_t time=1;bool owner=false;unsigned count=0,mode=0;
 static uint64_t now(void *p){return static_cast<Fake *>(p)->time;}
 static int on(void *p){return static_cast<Fake *>(p)->owner;}
 static void action(void *p){static_cast<Fake *>(p)->count++;}
 static int wake(void *p){auto &s=*static_cast<Fake *>(p);if(s.mode==1||s.mode==2){s.owner=true;CHECK(!s.q.poll());CHECK(s.q.poll()==1);s.owner=false;}return s.mode==2?-1:0;}
 static int wait(void *p,uint64_t deadline){static_cast<Fake *>(p)->time=deadline;return -1;}
 static void done(void *){}
 void init(){CHECK(!q.configure({this,now,on,wake,wait,done}));}
};
int main(){
 {Harness h;h.start();CHECK(h.channel.poll()!=0);for(unsigned i=0;i<1000;++i)CHECK(!h.channel.run(Harness::action,&h,2000000));CHECK(h.count==1000);CHECK(h.channel.seal()&&h.channel.canReturn());CHECK(h.channel.run(Harness::action,&h,1)!=0);h.finish();}
 {Harness h;h.start();h.block=true;CHECK(h.channel.run(Harness::action,&h,30000)!=0);CHECK(h.channel.state()==6&&!h.channel.seal()&&!h.channel.canReturn());h.finish();CHECK(h.count==1&&h.channel.state()==6);}
 {Fake f;f.init();f.mode=1;CHECK(!f.q.run(Fake::action,&f,100));CHECK(f.count==1);CHECK(f.q.seal());}
 {Fake f;f.init();CHECK(f.q.run(Fake::action,&f,100)!=0);CHECK(f.count==0&&f.q.state()==6);f.owner=true;CHECK(f.q.poll()!=0&&f.count==0);}
 {Fake f;f.init();f.mode=2;CHECK(f.q.run(Fake::action,&f,100)!=0);CHECK(f.count==1&&f.q.state()==6);}
 {Fake f;CHECK(f.q.configure({})!=0);f.init();CHECK(f.q.configure({})!=0);CHECK(f.q.run(nullptr,&f,1)!=0);CHECK(f.q.run(Fake::action,nullptr,1)!=0);CHECK(f.q.run(Fake::action,&f,0)!=0);CHECK(f.q.run(Fake::action,&f,2000001)!=0);f.time=UINT64_MAX;CHECK(f.q.run(Fake::action,&f,1)!=0);CHECK(f.q.seal());}
 std::puts("PASS: real two-thread 1000-call handoff; pending/running timeout retention, no late dispatch, duplicate poll, completion-before-wait, uncertain effective delivery, owner reentry, sealing and bounds");
}
