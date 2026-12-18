#include "IoMapWindow.h"
#include "GxPowerLease.h"
#include <cstdarg>
static Ace6CpInitLease &ace6_cp_init=m.s;
static Ace6GxLease ace6_gx_lease;
static struct {uint32_t protocol_done;} ace6_gmu_boot;
static struct {uint32_t enabled;} ace6_context_lease;
static struct {uint32_t routed;} ace6_stream_lease;
static unsigned map_calls,free_calls,map_failed,free_failed,oob_failed,thread_failed;
static int a6gc_thread(void *){return !thread_failed;}
extern "C" unsigned hakios_ace6_gpu_cp_memory_active(void){return 2;}
static uintptr_t a6gb_address(uint32_t at){return at>=0x3d7d000&&at<0x3d8f000?0x10000000+at-0x3d7d000:0;}
static uintptr_t allocate(void *,uint64_t pa,uint64_t bytes){assert(pa==0x3d00000&&bytes==0x40000);map_calls++;return map_failed?0:0x40000000;}
static int deallocate(void *,uintptr_t pa,uint64_t bytes){assert(pa==0x40000000&&bytes==0x40000);free_calls++;return free_failed?-1:0;}
static const Ace6IoWindowOps a6gc_map_ops={nullptr,allocate,deallocate};
static uint64_t a6sec_now(void *p){return now(p);}
static int a6gc_delay_us(void *p,uint32_t us){return delay(p,us);}
static int a6ci_raw_read(void *p,uint32_t r,uint32_t *v);
static int a6ci_raw_write(void *p,uint32_t r,uint32_t v);
static int a6ci_raw_barrier(void *p);
static int window_closed(void);
#ifdef ACE6_CP_SECURE_HOST
static int a6zap_resident_start(void *);
static int a6zap_resident_check(void *);
static int a6zap_resident_stop(void *,int);
#else
static int a6zap_resident_start(void *){return -1;}
static int a6zap_resident_check(void *){return 0;}
static int a6zap_resident_stop(void *,int){return -1;}
#endif
static int oobwrite(void *,uint32_t at,uint32_t v){assert(at==A6GX_AT(A8XX_GMUCX_HOST2GMU_INTR_SET)&&v==A830_OOB_GPU_CLEAR&&m.s.stop_done&&window_closed());return oob_failed?-1:0;}
static Ace6GxOps a6gx_ops={nullptr,nullptr,nullptr,nullptr,nullptr,oobwrite,nullptr,nullptr};
static void hakios_tl(const char *,...){}
#undef PAGE_SIZE
#define PAGE_SIZE 16384
#define ACE6_GPU_CP_INIT_HOST 1
#include "XnuCpInitProbe.inc"
static int window_closed(void){return !a6ci_gpu_window.active;}
static int a6ci_raw_read(void *p,uint32_t r,uint32_t *v){assert(a6ci_address(r)&&a6ci_admitted()&&Ace6CpInitReadAllowed(&m.s,r));return rawRead(p,r,v);}
static int a6ci_raw_write(void *p,uint32_t r,uint32_t v){assert(a6ci_address(r)&&a6ci_admitted()&&Ace6CpInitWriteAllowed(&m.s,r,v));return rawWrite(p,r,v);}
static int a6ci_raw_barrier(void *p){assert(a6ci_admitted());return rawBarrier(p);}
static void initAdapter(){
 setup(0);ace6_gx_lease={};ace6_gx_lease.phase=1;ace6_gx_lease.step=16;
 ace6_gx_lease.hold_oob=ace6_gx_lease.held_oob=ace6_gx_lease.requested=1;
 ace6_gmu_boot.protocol_done=1;ace6_context_lease.enabled=3;ace6_stream_lease.routed=7;
 a6ci_gpu_window={};a6ci_report={};a6ci_bad=0;map_calls=free_calls=map_failed=free_failed=oob_failed=thread_failed=0;
 adreno830_profile_value=A830ProfileAnnibale;
}
int main(){
 initAdapter();assert(!a6ci_work()&&m.s.phase==2&&m.s.stop_done&&!ace6_gx_lease.held_oob&&ace6_gx_lease.request_cleared&&!a6ci_gpu_window.active&&map_calls==1&&free_calls==1);a6ci_report_log();unsigned count=m.op,total=0;
 for(unsigned effect=0;effect<2;++effect)for(unsigned n=1;n<=count;++n){
  initAdapter();m.fail=n;m.effective=effect;assert(a6ci_work()&&m.s.phase==4&&!Ace6CpInitCanReturn(&m.s)&&ace6_gx_lease.held_oob&&a6ci_gpu_window.active&&!free_calls);total++;
 }
 initAdapter();map_failed=1;assert(a6ci_work()&&m.s.phase==4&&ace6_gx_lease.held_oob&&!a6ci_gpu_window.active);
 initAdapter();free_failed=1;assert(a6ci_work()&&m.s.phase==4&&ace6_gx_lease.held_oob&&a6ci_gpu_window.active);
 initAdapter();oob_failed=1;assert(a6ci_work()&&m.s.phase==4&&ace6_gx_lease.phase==4&&ace6_gx_lease.held_oob&&!a6ci_gpu_window.active);
 for(unsigned n=0;n<5;++n){initAdapter();if(!n)thread_failed=1;else if(n==1)ace6_gmu_boot.protocol_done=0;else if(n==2)ace6_gx_lease.held_oob=0;else if(n==3)ace6_context_lease.enabled=0;else ace6_stream_lease.routed=0;
  assert(a6ci_work()&&!map_calls&&!m.op&&m.s.phase==0);
 }
 puts("PASS: actual CP MMIO adapter/work/return closure, included pinned C++ service and strict halt engine; maps close before one-shot OOB release; readiness/map/unmap/OOB failures retain; no SQE START, commands, PAS or hardware");std::printf("CP adapter operation faults=%u\n",total);return 0;
}
