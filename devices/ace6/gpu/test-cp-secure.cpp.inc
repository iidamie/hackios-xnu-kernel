#define ACE6_CP_SECURE_HOST 1
#define ACE6_CP_EXECUTION_TEST_MAIN legacyExecutionMain
#include "test-cp-execution.cpp.inc"
#undef ACE6_CP_EXECUTION_TEST_MAIN
static unsigned authenticated,resident,shutdowns,resident_checks,secure_memory_armed,secure_drops;
static int a6zap_resident_start(void *)
{
 assert(m.s.phase==1&&m.s.step==30&&m.s.exec_done&&!m.s.stop_done&&!authenticated&&!resident);
 const int fail=tick();if(!fail||m.effective){authenticated=1;resident=1;}
 drop_count=secure_drops;return fail?-1:0;
}
static int a6zap_resident_check(void *)
{
 resident_checks++;if(tick())return 0;
 if(secure_fault==4)return 0;if(secure_fault==5&&resident_checks>1)return 0;
 return resident;
}
static int a6zap_resident_stop(void *,int stopped)
{
 assert(stopped&&resident&&authenticated&&m.s.secure_done&&m.s.stop_done&&
  m.s.phase==3&&m.s.step==50&&a6ci_report.ring_detached&&a6ci_gpu_window.active&&
  ace6_gx_lease.held_oob&&memory_stopped&&secure_memory_stopped);
 const int fail=tick();if(fail||secure_fault==8)return -1;
 resident=0;shutdowns++;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_secure_begin(void)
{
 assert(memory_armed&&!memory_stopped&&resident&&authenticated&&!secure_memory_armed&&m.s.secure_required);
 const int fail=tick();if(!fail||m.effective)secure_memory_armed=1;return fail||secure_fault==6?-1:0;
}
extern "C" int hakios_ace6_gpu_cp_memory_secure_stopped(int exited,int halted)
{
 assert(exited&&halted&&secure_memory_armed&&!secure_memory_stopped&&m.s.secure_done&&m.s.stop_done);
 const int fail=tick();if(!fail||m.effective)secure_memory_stopped=1;return fail||secure_fault==7?-1:0;
}
static void initSecure(){
 initExec();a6ci_secure_requested=1;a6ci_post_requested=0;secure_fault=secure_memory_stopped=0;
 authenticated=resident=shutdowns=resident_checks=secure_memory_armed=secure_drops=0;
}
#ifndef ACE6_CP_POST_HOST
extern "C" int hakios_ace6_gpu_cp_memory_post_begin(int){return -1;}
extern "C" int hakios_ace6_gpu_cp_memory_post_commit(const void *,unsigned){return -1;}
#endif
#ifndef ACE6_CP_SECURE_TEST_MAIN
#define ACE6_CP_SECURE_TEST_MAIN main
#endif
int ACE6_CP_SECURE_TEST_MAIN(){
 legacyExecutionMain();initSecure();
 assert(!a6ci_work()&&m.s.phase==2&&m.s.exec_done&&m.s.secure_done&&m.s.exec_sqe_writes==1&&
  m.s.exec_wptr_writes==1&&m.s.secure_wptr_writes==1&&a6ci_report.secure_exits==1&&a6ci_report.secure_target==12&&
  a6ci_report.secure_shadow==12&&a6ci_report.target==10&&a6ci_report.shadow==10&&
  a6ci_report.zap_authenticated&&a6ci_report.zap_resident_seen&&a6ci_report.zap_shutdown&&!resident&&shutdowns==1&&
  secure_memory_stopped&&memory_stopped&&m.s.stop_done&&!a6ci_gpu_window.active&&!ace6_gx_lease.held_oob);
 assert(m.s.writes==212);a6ci_report_log();unsigned count=m.op,total=0;
 for(unsigned effect=0;effect<2;++effect)for(unsigned n=1;n<=count;++n){
  initSecure();m.fail=n;m.effective=effect;assert(a6ci_work()&&m.s.phase==4&&!Ace6CpInitCanReturn(&m.s)&&
   !Ace6CpInitPrepareReturn(&m.s)&&a6ci_gpu_window.active&&ace6_gx_lease.held_oob&&!free_calls);
  const unsigned calls=m.op;assert(a6ci_work()&&m.op==calls);total++;
 }
 for(unsigned fault=1;fault<=8;++fault){initSecure();secure_fault=fault;assert(a6ci_work()&&m.s.phase==4&&resident&&!shutdowns&&!free_calls);}
 for(unsigned drops:{1u,199u}){initSecure();secure_drops=drops;assert(!a6ci_work()&&m.s.secure_wptr_writes==drops+1&&shutdowns==1);}
 initSecure();secure_drops=200;assert(a6ci_work()&&m.s.phase==4&&m.s.secure_wptr_writes==200&&resident&&!shutdowns&&!free_calls);
 printf("PASS: actual pinned exitSecure and actual CP/ring/MMIO/OOB work adapter; resident authentication before WPTR=12, halt and detach before shutdown; %u operation faults retained, eight secure/lifetime faults and bounded 1/199/200 secure-WPTR drops; prior ME_INIT/no-start profiles preserved; no GMEM patch or rendering; no hardware\n",total);return 0;
}
