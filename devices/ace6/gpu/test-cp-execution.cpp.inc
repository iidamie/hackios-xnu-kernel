/* Uses the actual pinned CP/ring, service and XNU MMIO work adapter. */
#define ACE6_CP_SETUP_TEST_MAIN legacySetupMain
#include "test-cp-setup.cpp.inc"
#undef ACE6_CP_SETUP_TEST_MAIN
static void model_execute(uint32_t target)
{
#ifdef ACE6_MW_HOST
 if(target==23){model_memwrite(target);return;}
#endif
 if(drop_count||exec_fault==1)return;
#ifdef ACE6_CP_SECURE_HOST
 if(target==12&&secure_fault==1)return;
#endif
 assert((target==10||target==12)&&m.regs[A8XX_CP_SQE_CNTL]==1);
 uint32_t packet[12]={};assert(!(target==12?Ace6CpSecurePacket(packet):Ace6CpExecutionPacket(packet)));
 for(unsigned i=0;i<target;++i)assert(reinterpret_cast<uint32_t *>(setup_ring)[i]==packet[i]);
 m.regs[A8XX_CP_RB_RPTR]=target;m.regs[A8XX_CP_RB_RPTR_BV]=0;
 reinterpret_cast<uint32_t *>(setup_memptrs)[0]=target;
}
static uint32_t a6ce_context_base(void){return 0x20000;}
static int a6ce_context_read(void *,uint32_t off,uint32_t *v)
{
 assert(a6ci_admitted()&&m.s.phase==1&&m.s.step==20);
 if(tick())return -1;
 if(off==0x80c)*v=exec_fault==6?0x80000000:0x80000001;
 else if(off==0xc0c)*v=0x300;
 else if(off==0x20000)*v=0x27;
 else if(off==0x20058)*v=0x402;
 else if(off==0x22058)*v=0x404;
 else{assert(off==0x48);*v=2|((exec_fault==7&&m.s.exec_sqe_writes)?4:0);}
 return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_execution_begin(void)
{
 assert(!memory_armed&&!memory_stopped&&m.s.exec_required&&!m.s.exec_sqe_writes);
 const int fail=tick();if(!fail||m.effective)memory_armed=1;return fail?-1:0;
}
extern "C" int hakios_ace6_gpu_cp_memory_execution_stopped(int complete,int stopped)
{
 assert(memory_armed&&!memory_stopped&&complete&&stopped&&m.s.exec_done&&m.s.stop_done&&a6ci_gpu_window.active&&ace6_gx_lease.held_oob);
#ifdef ACE6_CP_SECURE_HOST
 assert(!m.s.secure_required||secure_memory_stopped);
#endif
 const int fail=tick();if(!fail||m.effective)memory_stopped=1;return fail?-1:0;
}
static void initExec(){
 initSetup();a6ci_execution_requested=1;a6ci_secure_requested=0;exec_fault=drop_count=memory_armed=memory_stopped=0;
}
#ifndef ACE6_CP_SECURE_HOST
extern "C" int hakios_ace6_gpu_cp_memory_secure_begin(void){return -1;}
extern "C" int hakios_ace6_gpu_cp_memory_secure_stopped(int,int){return -1;}
#endif
#ifndef ACE6_CP_EXECUTION_TEST_MAIN
#define ACE6_CP_EXECUTION_TEST_MAIN main
#endif
int ACE6_CP_EXECUTION_TEST_MAIN(){
 a6ci_execution_requested=0;legacySetupMain();
 initExec();assert(!a6ci_work()&&m.s.phase==2&&m.s.exec_required&&m.s.exec_done&&m.s.exec_sqe_writes==1&&m.s.exec_wptr_writes==1&&
  a6ci_report.cp_starts==1&&a6ci_report.target==10&&a6ci_report.shadow==10&&a6ci_report.ring_detached&&
  memory_armed&&memory_stopped&&m.s.stop_done&&!a6ci_gpu_window.active&&!ace6_gx_lease.held_oob);
 assert(m.s.writes==211&&a6ci_report.health_reads==8);a6ci_report_log();unsigned count=m.op,total=0;
 for(unsigned effect=0;effect<2;++effect)for(unsigned n=1;n<=count;++n){
  initExec();m.fail=n;m.effective=effect;assert(a6ci_work()&&m.s.phase==4&&!Ace6CpInitCanReturn(&m.s)&&
   !Ace6CpInitPrepareReturn(&m.s)&&ace6_gx_lease.held_oob&&a6ci_gpu_window.active&&!free_calls);
  const unsigned calls=m.op;assert(a6ci_work()&&m.op==calls);total++;
 }
 for(unsigned fault=1;fault<=8;++fault){initExec();exec_fault=fault;assert(a6ci_work()&&m.s.phase==4&&!free_calls&&ace6_gx_lease.held_oob&&!memory_stopped);}
 for(unsigned drops:{1u,199u}){initExec();drop_count=drops;assert(!a6ci_work()&&m.s.exec_wptr_writes==drops+1&&memory_stopped&&a6ci_report.cp_starts==1);}
 initExec();drop_count=200;assert(a6ci_work()&&m.s.phase==4&&m.s.exec_wptr_writes==200&&!memory_stopped&&!free_calls);
 for(unsigned stuck=1;stuck<=5;++stuck){initExec();m.stuck=stuck;assert(a6ci_work()&&m.s.phase==4&&!free_calls&&!memory_stopped);}
 printf("PASS: actual pinned startCp and ring over actual MMIO/work/OOB adapter; one 10-dword ME_INIT, idle and strict bus halt before detach; %u operation faults retained, eight execution/health faults, five halt faults and 1/199/200 dropped-WPTR controls; inherited sticky faults retained read-only; no secure exit/PAS/rendering or hardware\n",total);
 return 0;
}
