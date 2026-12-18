#define ACE6_MW_HOST 1
#define ACE6_CP_POST_TEST_MAIN legacyPostMain
#include "test-cp-post.cpp.inc"
#undef ACE6_CP_POST_TEST_MAIN
static unsigned mw_armed,mw_stopped;
static Ace6CpMemoryReport mw_memory_report;
extern "C" const Ace6CpMemoryReport *hakios_ace6_gpu_cp_memory_report(void){return &mw_memory_report;}
static void model_memwrite(uint32_t target){
 assert(target==23&&resident&&post_committed&&mw_armed);
 if(drop_count||mw_fault==1)return;
 assert(!Ace6MemWriteCheckRing(reinterpret_cast<uint32_t *>(setup_ring),8192));
 m.regs[A8XX_CP_RB_RPTR]=23;m.regs[A8XX_CP_RB_RPTR_BV]=23;m.regs[A8XX_CP_SCRATCH_GLOBAL(2)]=1;
 reinterpret_cast<uint32_t *>(setup_memptrs)[0]=23;reinterpret_cast<uint32_t *>(setup_memptrs)[1]=mw_fault==2?2:1;
 setup_scratch[0]=mw_fault==3?0:Ace6MemWriteValue;
}
extern "C" int hakios_ace6_gpu_cp_memory_memwrite_begin(int ready,int live){
 assert(ready&&live&&resident&&post_committed&&!mw_armed);const int fail=tick();if(!fail||m.effective)mw_armed=1;return fail?-1:0;
}
extern "C" int hakios_ace6_gpu_cp_memory_memwrite_stopped(unsigned fence,unsigned rptr,int idle,unsigned gx,unsigned client,unsigned arb,int mask){
 assert(fence==1&&rptr==23&&idle&&(gx&1)&&(client&1)&&(arb&2)&&mask&&m.s.stop_done&&resident&&mw_armed&&!mw_stopped);
 const int fail=tick();if(!fail||m.effective)mw_stopped=1;return fail?-1:0;
}
static void initMW(){initPost();a6ci_memwrite_requested=1;mw_fault=mw_armed=mw_stopped=0;memset(setup_scratch,0,sizeof setup_scratch);
 mw_memory_report={};mw_memory_report.phase=2;mw_memory_report.released=1;mw_memory_report.immutable_checked=229360;mw_memory_report.mutable_bytes=16;mw_memory_report.post_retired=1;
}
#ifndef ACE6_MW_TEST_MAIN
#define ACE6_MW_TEST_MAIN main
#endif
int ACE6_MW_TEST_MAIN(){
 legacyPostMain();initMW();assert(!a6ci_work()&&m.s.phase==2&&m.s.memwrite.phase==3&&m.s.memwrite.completed&&mw_stopped&&
  a6ci_report.mw_seq==1&&a6ci_report.mw_observed==1&&a6ci_report.mw_retired_fence==1&&a6ci_report.mw_shadow==23&&
  a6ci_report.mw_scratch==Ace6MemWriteValue&&!resident&&shutdowns==1&&!a6ci_gpu_window.active);
 assert(!Ace6MemWriteCanReturn(&m.s.memwrite)&&!a6mw_retire(1)&&m.s.memwrite.phase==4&&Ace6MemWriteCanReturn(&m.s.memwrite));
 const unsigned count=m.op;unsigned faults=0;
 for(unsigned effect=0;effect<2;++effect)for(unsigned n=1;n<=count;++n){
  initMW();m.fail=n;m.effective=effect;assert(a6ci_work()&&m.s.phase==4&&!Ace6CpInitCanReturn(&m.s)&&
   a6ci_gpu_window.active&&ace6_gx_lease.held_oob&&!free_calls);faults++;
 }
 for(unsigned f=1;f<=5;++f){initMW();mw_fault=f;assert(a6ci_work()&&m.s.phase==4&&resident&&!shutdowns&&!free_calls);}
 for(unsigned f=0;f<3;++f){initMW();assert(!a6ci_work());if(f==0)mw_memory_report.active=1;else if(f==1)mw_memory_report.post_retired=0;
  assert(a6mw_retire(f!=2)&&m.s.phase==4&&!Ace6CpInitCanReturn(&m.s));}
 printf("PASS: actual CP configure/work adapter, pinned ring submit/wait/idle and fixed memory write; %u uncertain operation faults retain, timeout/future-fence/bad-scratch/mask/register faults retain; resident ZAP survives until halt; legacy profiles pass; no hardware\n",faults);return 0;
}
