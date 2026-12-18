/* Actual pinned CP service and actual XNU work/map/OOB adapter run above. */
alignas(16384) static uint8_t setup_ring[A830_GPU_VA_RING_BYTES];
alignas(16384) static uint8_t setup_memptrs[A830_GPU_VA_KERNEL_PAGE_BYTES];
alignas(16384) static uint8_t setup_pwrup[4096];
alignas(16384) static uint32_t setup_scratch[1024];
static unsigned bad_view;
extern "C" int hakios_ace6_gpu_cp_memory_setup_view(Ace6CpSetupView *out)
{
 *out={reinterpret_cast<uintptr_t>(setup_ring),reinterpret_cast<uintptr_t>(setup_memptrs),
  sizeof setup_ring,sizeof setup_memptrs,reinterpret_cast<uintptr_t>(setup_pwrup),sizeof setup_pwrup,reinterpret_cast<uintptr_t>(setup_scratch),sizeof setup_scratch};
 if(bad_view==1)out->ring_bytes/=2;
 if(bad_view==2)out->ring++;
 if(bad_view==3)out->memptrs=out->ring;
 return bad_view==4?-1:0;
}
#define main legacyAdapterMain
#include "test-cp-init-adapter.cpp.inc"
#undef main
static void initSetup(){
 initAdapter();a6ci_setup_requested=1;bad_view=corrupt_reg=0;
 memset(setup_ring,0x5a,sizeof setup_ring);memset(setup_memptrs,0x5a,sizeof setup_memptrs);
}
#ifndef ACE6_CP_SETUP_TEST_MAIN
#define ACE6_CP_SETUP_TEST_MAIN main
#endif
int ACE6_CP_SETUP_TEST_MAIN(){
 initSetup();assert(!a6ci_work()&&m.s.phase==2&&m.s.init_index==193&&m.s.setup_index==11&&
  m.s.microcode_done&&m.s.ring_done&&a6ci_report.ring_detached&&!a6ci_report.setup_rc&&
  m.s.writes==209&&m.s.stop_done&&!a6ci_gpu_window.active&&!ace6_gx_lease.held_oob);
 for(uint8_t v:setup_ring)assert(v==0);for(uint8_t v:setup_memptrs)assert(v==0);
 for(const auto &w:Ace6CpSetupWords)assert(m.regs[w.reg]==w.value);
 assert(!m.regs[A8XX_CP_RB_WPTR]);a6ci_report_log();unsigned count=m.op,total=0;
 for(unsigned effect=0;effect<2;++effect)for(unsigned n=1;n<=count;++n){
  initSetup();m.fail=n;m.effective=effect;assert(a6ci_work()&&m.s.phase==4&&!Ace6CpInitCanReturn(&m.s)&&
   !Ace6CpInitPrepareReturn(&m.s)&&ace6_gx_lease.held_oob&&a6ci_gpu_window.active&&!free_calls);
  unsigned op=m.op;assert(a6ci_work()&&m.op==op);total++;
 }
 for(const auto &w:Ace6CpSetupWords){initSetup();corrupt_reg=w.reg;assert(a6ci_work()&&m.s.phase==4&&!free_calls&&ace6_gx_lease.held_oob);}
 for(uint32_t r:{A8XX_CP_RB_RPTR,A8XX_CP_RB_WPTR}){initSetup();m.regs[r]=1;assert(a6ci_work()&&m.s.phase==4&&!free_calls);}
 for(unsigned v=1;v<=4;++v){initSetup();bad_view=v;assert(a6ci_work()&&m.s.phase==4&&!free_calls);}
 for(unsigned n=0;n<3;++n){initSetup();if(!n)map_failed=1;else if(n==1)free_failed=1;else oob_failed=1;
  assert(a6ci_work()&&m.s.phase==4&&ace6_gx_lease.held_oob&&!Ace6CpInitCanReturn(&m.s));}
 initSetup();assert(!Ace6CpInitBegin(&m.s,1));m.s.init_done=1;m.s.step=30;assert(!Ace6CpSetupBegin(&m.s));
 assert(Ace6CpControlWrite(&ops,&m.s,A8XX_CP_SQE_CNTL,A830_CP_SQE_CNTL_START)&&!m.op);
 initSetup();assert(!Ace6CpInitBegin(&m.s,1));m.s.init_done=1;m.s.step=30;assert(!Ace6CpSetupBegin(&m.s));
 assert(Ace6CpControlWrite(&ops,&m.s,A8XX_CP_RB_WPTR,10)&&!m.op);
 initSetup();a6ci_setup_requested=0;assert(!a6ci_work()&&m.s.writes==198&&!m.s.setup_required);
 printf("PASS: actual pinned microcode/ring setup and actual work/map/OOB adapter; 11 fixed writes, 209 total; %u operation failures retained, 11 readback mismatches, cold pointers, four view and map/unmap/OOB controls; legacy init-only profile preserved; no SQE START/WPTR/submission or hardware\n",total);
 return 0;
}
