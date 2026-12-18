/* SPDX-License-Identifier: MIT */
#include "NativeClientBootLease.h"
#include <atomic>
#include <thread>
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::abort();}}while(0)
int main(){
 for(unsigned c=0;c<20;c++)for(unsigned m=0;m<25;m++)for(unsigned v=0;v<3;v++)for(unsigned h=0;h<2;h++)CHECK(Ace6ClientBootProfileValid(c,m,v,h)==(v==1&&!h&&(((c==1||c==6||c==7||c==8||c==9||c==12||c==13||c==16)&&m==6)||((c==2||c==3||c==4||c==5||c==10||c==11||c==14||c==15||c==17||c==18)&&m==23))));
 {Ace6NativeClientBootLease s{};CHECK(Ace6ClientBootCanReturn(&s));CHECK(Ace6ClientBootPrepareReturn(&s));CHECK(!Ace6ClientBootStart(&s));}
 {Ace6NativeClientBootLease s{};CHECK(Ace6ClientBootStart(&s));CHECK(!Ace6ClientBootStart(&s)&&!Ace6ClientBootCanReturn(&s));CHECK(!Ace6ClientBootPrepareReturn(&s));CHECK(!Ace6ClientBootBegin(&s));CHECK(Ace6ClientBootCanReturn(&s));}
 {Ace6NativeClientBootLease s{};CHECK(Ace6ClientBootStart(&s)&&Ace6ClientBootBegin(&s));CHECK(!Ace6ClientBootPrepareReturn(&s));CHECK(Ace6ClientBootStopRequested(&s));CHECK(Ace6ClientBootFinish(&s,1)&&Ace6ClientBootCanReturn(&s));CHECK(!Ace6ClientBootFinish(&s,1));}
 for(unsigned failed=0;failed<2;++failed){Ace6NativeClientBootLease s{};CHECK(Ace6ClientBootStart(&s));if(failed){CHECK(Ace6ClientBootBegin(&s));CHECK(!Ace6ClientBootFinish(&s,0));}else Ace6ClientBootFail(&s);CHECK(!Ace6ClientBootCanReturn(&s)&&!Ace6ClientBootBegin(&s)&&!Ace6ClientBootFinish(&s,1));}
 for(unsigned trial=0;trial<500;++trial){Ace6NativeClientBootLease s{};std::atomic<bool> go{false};int started=0,ready=0;
  std::thread a([&]{while(!go.load()){}started=Ace6ClientBootStart(&s);});std::thread b([&]{while(!go.load()){}ready=Ace6ClientBootPrepareReturn(&s);});go=true;a.join();b.join();
  CHECK(!(started&&ready));CHECK(!Ace6ClientBootBegin(&s));CHECK(Ace6ClientBootCanReturn(&s));}
 for(unsigned trial=0;trial<500;++trial){Ace6NativeClientBootLease s{};CHECK(Ace6ClientBootStart(&s)&&Ace6ClientBootBegin(&s));
  std::thread a([&]{CHECK(Ace6ClientBootFinish(&s,1));});std::thread b([&]{(void)Ace6ClientBootPrepareReturn(&s);});a.join();b.join();CHECK(Ace6ClientBootCanReturn(&s)&&Ace6ClientBootStopRequested(&s));}
 std::puts("PASS: queued/running start holds, cancellation before hardware, failed start/retirement retention, 500 start/return and 500 finish/return races; no GPU access");
}
