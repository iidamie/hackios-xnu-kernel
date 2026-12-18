/* SPDX-License-Identifier: MIT */
#include "ScanoutLease.h"
#include <assert.h>
#include <stdio.h>
#include <thread>
#include <mutex>
#include <atomic>
static constexpr Ace6ScanoutLease::Mode mode={0xfc800000,5088ull*2800,(5088ull*2800+16383)&~16383ull,1272,2800,5088};
static void lifecycle(){
 Ace6ScanoutLease l;int owner,other;uint64_t seq=0;
 assert(l.cpuMayWrite()&&!l.begin(nullptr,mode,&seq));
 assert(l.begin(&owner,mode,&seq)&&seq==1&&!l.cpuMayWrite());
 assert(!l.begin(&other,mode,&seq)&&!l.import(&other,1,0,16384));
 assert(!l.import(&owner,1,4096,16384)&&!l.import(&owner,1,0,4096));
 assert(!l.import(&owner,1,mode.mapped_bytes,16384));
 assert(!l.import(&owner,1,mode.mapped_bytes-16384,32768));
 assert(!l.submit(&owner,1,2)&&l.import(&owner,1,0,mode.mapped_bytes));
 for(uint64_t f=2;f<10;++f){
  assert(l.submit(&owner,1,f)&&!l.cpuMayWrite());
  assert(!l.complete(&other,1,f,true)&&!l.complete(&owner,1,f+1,true));
  assert(!l.complete(&owner,1,f,false)&&!l.unimport(&owner,1,true));
  assert(!l.retire(&owner,1,true,true)&&!l.restored(&owner,1,true));
  assert(l.complete(&owner,1,f,true)&&!l.submit(&owner,1,f));
 }
 assert(!l.retire(&owner,1,true,true)&&!l.unimport(&owner,1,false));
 assert(l.unimport(&owner,1,true)&&!l.unimport(&owner,1,true));
 assert(!l.retire(&owner,1,false,true)&&!l.retire(&owner,1,true,false));
 assert(l.retire(&owner,1,true,true)&&!l.restored(&owner,1,false));
 assert(!l.cpuMayWrite()&&l.restored(&owner,1,true)&&l.cpuMayWrite());
 assert(l.begin(&owner,mode,&seq)&&seq==2&&!l.import(&owner,1,0,16384));
 assert(l.retire(&owner,2,true,true)&&l.restored(&owner,2,true));
}
static void bad_modes(){
 for(unsigned n=0;n<11;++n){auto m=mode;switch(n){
  case 0:m.physical=0;break;case 1:m.physical+=4096;break;case 2:m.width=0;break;
  case 3:m.height=0;break;case 4:m.width=16385;break;case 5:m.stride=4;break;
  case 6:m.stride++;break;case 7:m.bytes--;break;case 8:m.mapped_bytes-=4096;break;
  case 9:m.physical=UINT64_MAX-16383;break;case 10:m.height=16385;break;}
  Ace6ScanoutLease l;int owner;uint64_t s=0;assert(!l.begin(&owner,m,&s)&&l.cpuMayWrite());
 }
}
static void retained_failures(){
 for(unsigned n=0;n<4;++n){Ace6ScanoutLease l;int owner;uint64_t s=0;assert(l.begin(&owner,mode,&s));
  if(n>0)assert(l.import(&owner,s,0,16384));if(n>1)assert(l.submit(&owner,s,2));
  if(n>2)assert(l.complete(&owner,s,2,true));assert(l.quarantine(&owner,s));
  assert(!l.cpuMayWrite()&&!l.complete(&owner,s,2,true)&&!l.unimport(&owner,s,true));
  assert(!l.retire(&owner,s,true,true)&&!l.restored(&owner,s,true)&&!l.begin(&owner,mode,&s));
 }
}
/* Same external gate as the display adapter: all helpers finish before begin,
 * and new writers inspect cpuMayWrite under that gate. */
static void writer_exclusion(){
 Ace6ScanoutLease l;std::mutex gate;std::atomic<bool> done{false};unsigned writes=0;int owner;
 std::thread writer([&]{while(!done){std::lock_guard<std::mutex> lock(gate);if(l.cpuMayWrite())++writes;}});
 for(unsigned n=0;n<1000;++n){unsigned before;uint64_t seq;
  {std::lock_guard<std::mutex> lock(gate);assert(l.begin(&owner,mode,&seq));before=writes;}
  std::this_thread::yield();
  {std::lock_guard<std::mutex> lock(gate);assert(writes==before);assert(l.retire(&owner,seq,true,true)&&l.restored(&owner,seq,true));}
 }
 done=true;writer.join();
}
int main(){lifecycle();bad_modes();retained_failures();writer_exclusion();puts("PASS: scanout lease lifecycle, eight fences, rounded bounds, stale owners, retained failures and 1000 concurrent writer exclusions; host model only");}
