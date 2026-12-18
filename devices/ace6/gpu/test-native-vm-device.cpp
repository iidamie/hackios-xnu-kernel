/* SPDX-License-Identifier: MIT */
#include "XnuMemoryFixture.h"
#include "A830SmmuModel.h"
#include "NativeVmService.h"
#include "NativeAdrenoMemory.h"
#include <cstdio>
#include <sys/wait.h>
#include <unistd.h>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d fail=%u after=%u: %s\n",__LINE__,fail_at,accepted,#x);std::exit(1);}}while(0)
static unsigned events,fail_at,accepted;static A830SmmuModel model;
static bool simulated_running;
static NativeAdrenoMemory table[2],data[2];static unsigned held[2];
static bool fault(){return ++events==fail_at;}
IOReturn NativeAdrenoQueryCpu4K(NativeAdrenoCpuState *s){*s={};s->kernel_page_bytes=s->kernel_map_page_bytes=16384;
 s->tcr=(UINT64_C(1)<<30)|(UINT64_C(2)<<14);s->sctlr=1;s->ttbr1=0x900000000;return 0;}
IOReturn NativeAdrenoMaintainOwnedPages(void *p,size_t n,NativeAdrenoCacheOperation op){
 CHECK(p&&n&&!(((uintptr_t)p|n)&4095)&&op<=NativeAdrenoInvalidate);return fault()?kIOReturnIOError:0;}
IOReturn NativeAdrenoMaintainPhysicalPages(uint64_t p,size_t n,NativeAdrenoCacheOperation){CHECK(p&&n&&!((p|n)&4095));return fault()?kIOReturnIOError:0;}
IOReturn NativeAdrenoSetPagesCacheMode(const NativeAdrenoPhysicalSpan *p,size_t n,bool){CHECK(p&&n);return 0;}
IOReturn NativeAdrenoReassertWriteCombined(const NativeAdrenoPhysicalSpan *p,size_t n,uint32_t *r){CHECK(p&&n&&r);return 0;}
extern "C" int ace6_test_pipeline(void);extern "C" unsigned ace6_test_complete(void),ace6_test_prepared(void),ace6_test_mutated(void);
extern "C" void ace6_test_status(void);
extern "C" int host_read(uint32_t o,uint32_t *v){if(fault())return -1;return model.io.read32(model.io.cookie,o,v);}
extern "C" int host_write32(uint32_t o,uint32_t v){bool f=fault();if(f&&!accepted)return -1;
 if(o==0x207f0||o==0x227f0)CHECK(v==1);int r=model.io.write32(model.io.cookie,o,v);return f?-1:r;}
extern "C" int host_write64(uint32_t o,uint64_t v){bool f=fault();if(f&&!accepted)return -1;
 int r=model.io.write64(model.io.cookie,o,v);return f?-1:r;}
extern "C" int host_barrier(void){return fault()?-1:model.io.barrier(model.io.cookie);}
extern "C" int host_master(void){return simulated_running?0:!fault();}
#ifdef ACE6_NATIVE_VM_SPLIT_TEST
extern "C" int host_split_run(void){
 if(hakios_ace6_gpu_native_vm_attach())return -1;
 simulated_running=true;
 if(!hakios_ace6_gpu_native_vm_live()){simulated_running=false;return -1;}
 const int premature=hakios_ace6_gpu_native_vm_detach_stopped();simulated_running=false;
 const auto *r=hakios_ace6_gpu_native_vm_report();
 if(r->code)return -1;
 CHECK(premature!=0&&r->phase==2&&r->attached&&!r->detached&&r->holds==3);
 if(hakios_ace6_gpu_native_vm_detach_stopped())return -1;
 CHECK(!hakios_ace6_gpu_native_vm_live());return 0;
}
#endif
extern "C" void *hakios_ace6_gpu_cp_native_owner(unsigned n){return n?&data[0]:&table[0];}
extern "C" int host_prepare(unsigned n,unsigned bits,Ace6SmmuBacking *out){
 CHECK(n<2&&bits==36);const size_t tb=n?16384:49152,db=n?16384:0x38000;
 if(table[n].allocate(tb,bits,true,tb))return -1;
 if(data[n].allocate(db,bits,true,db)){if(!data[n].backed())CHECK(!table[n].release());return -1;}
 if(!n&&data[n].makeWriteCombined()){CHECK(!data[n].release()&&!table[n].release());return -1;}
 std::memset(data[n].mapping(),0x51+n,db);
 *out={(uintptr_t)table[n].mapping(),(uintptr_t)data[n].mapping(),table[n].spans()[0].physical,data[n].spans()[0].physical,(uint32_t)tb,(uint32_t)db};return 0;
}
extern "C" int host_publish(unsigned n){
 if(table[n].publishForDevice(0,table[n].bytes(),false)||data[n].publishForDevice(0,data[n].bytes(),false))return -1;
 if(table[n].holdForDevice())return -1;held[n]=1;if(data[n].holdForDevice())return -1;held[n]|=2;return 0;
}
extern "C" int host_release(unsigned n){
 if(data[n].mapping())for(size_t i=0;i<data[n].bytes();++i)CHECK(static_cast<unsigned char *>(data[n].mapping())[i]==0x51+n);
 if((held[n]&2)&&data[n].retireAfterQuiescence())return -1;held[n]&=~2u;
 if((held[n]&1)&&table[n].retireAfterQuiescence())return -1;held[n]&=~1u;
 return data[n].release()||table[n].release()?-1:0;
}
struct Result {unsigned events,retained;};
static Result run(unsigned at,unsigned mode){
 model.boot(42);fixture={};fail_at=at;accepted=mode;events=0;const int rc=ace6_test_pipeline();
 const auto *r=hakios_ace6_gpu_native_vm_report();
 if(!at&&rc){ace6_test_status();std::fprintf(stderr,"rc=%d native phase=%u code=%u prepared=%u attached=%u detached=%u retired=%u clients=%u w32=%u w64=%u denied=%u\n",
  rc,r->phase,r->code,r->prepared,r->attached,r->detached,r->retired,r->clients,r->writes32,r->writes64,r->denied);}
 if(!at){CHECK(!rc&&ace6_test_complete()&&hakios_ace6_gpu_native_vm_can_return());
  CHECK(r->phase==4&&!r->code&&r->retired&&!r->holds&&r->clients==3&&r->writes32==27&&r->writes64==68);
  CHECK(r->table_pages==10&&r->kernel_leaves==46&&r->client_bytes==90112&&r->cpu_bytes==114688);
  CHECK(model.tlbival.size()==68&&model.tlbiasid==13&&model.tlbsync==22&&!model.violations&&!model.aborts);
  CHECK(fixture.live.empty()&&fixture.metadata.empty());return {events,0};
 }
 CHECK(rc!=0);if(ace6_test_mutated()||ace6_test_prepared()){
  CHECK(!hakios_ace6_gpu_native_vm_can_return()||!ace6_test_complete());
  CHECK(table[0].backed()||table[1].backed()||data[0].backed()||data[1].backed());return {events,1};
 }return {events,0};
}
static Result child(unsigned at,unsigned mode){
 int channel[2];CHECK(!pipe(channel));pid_t p=fork();CHECK(p>=0);
 if(!p){close(channel[0]);const auto r=run(at,mode);CHECK(write(channel[1],&r,sizeof r)==sizeof r);close(channel[1]);
  if(at)_exit(0);else std::exit(0);}
 close(channel[1]);Result r{};CHECK(read(channel[0],&r,sizeof r)==sizeof r);close(channel[0]);int status=0;
 CHECK(waitpid(p,&status,0)==p&&WIFEXITED(status)&&WEXITSTATUS(status)==0);return r;
}
int main(){const unsigned count=child(0,0).events;unsigned retained=0,clean=0;
 for(unsigned at=1;at<=count;++at)for(unsigned mode=0;mode<2;++mode){const auto r=child(at,mode);if(r.retained)retained++;else clean++;}
 std::printf("PASS: actual C context/stream/native platform + native16 VM service: 10 tables, 46 kernel leaves, 3 BOs; 68 native64 invalidations, 22 syncs; %u operation faults (%u retained, %u clean); no hardware or GPU execution\n",2*count,retained,clean);
}
