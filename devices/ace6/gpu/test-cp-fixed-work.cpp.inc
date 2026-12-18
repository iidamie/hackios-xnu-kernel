#include <new>
#include "FixedWriteContract.h"
static Ace6CpCommandDoorbell fixed_gate;
static unsigned fixed_fault,fixed_runs,fixed_stops,fixed_roots;
static unsigned fixed_scope_calls;
static unsigned fixed_rounds=1;
extern "C" int ace6_native_client_iokit_cp_scope_end(void){fixed_scope_calls++;return fixed_fault==7?-1:0;}
static int fixed_owner(void *){return 1;}
static int fixed_resident(void *){return resident?1:0;}
static int fixed_ib(void *,uint64_t va,uint32_t bytes){return va==0xff0000&&bytes==8;}
static int fixed_root(void *){return fixed_roots?1:0;}
static void model_fixed_nop(uint32_t target){
 assert(m.s.step==25&&target>=97&&(target-97)%46==0&&resident&&post_committed&&mw_armed);
 if(fixed_fault==2)return;
 auto *ptr=reinterpret_cast<uint32_t *>(setup_memptrs);const unsigned seq=2+(target-97)/46;ptr[0]=target;ptr[1]=seq;ptr[2]=target;ptr[3]=seq;
 m.regs[A8XX_CP_RB_RPTR]=target;m.regs[A8XX_CP_RB_RPTR_BV]=target;
 m.regs[A8XX_CP_SCRATCH_GLOBAL(2)]=fixed_fault==3?99:seq;
 m.regs[A8XX_RBBM_INT_0_MASK]=fixed_fault==4?1:0;
 m.regs[A8XX_RBBM_STATUS]=0;m.regs[A8XX_RBBM_INT_0_STATUS]=0;
}
static int fixed_run(void *,void *raw,Ace6CpInitLease *s,const Ace6CpSetupView *){
 fixed_runs++;if(fixed_fault==1)return -1;
 s->command_goal_fence=Ace6FixedFinalFence(fixed_rounds);s->command_goal_wptr=Ace6FixedFinalWptr(fixed_rounds);
 auto *ring=static_cast<NativeAdrenoRing *>(raw);const Ace6CpCommandChecks checks={nullptr,fixed_owner,fixed_resident,fixed_ib,fixed_root};
 if(hakios_ace6_gpu_cp_bind_commands(&fixed_gate,&checks,ring))return -1;
 uint32_t header=0,fence=0,seen=0;if(AdrenoPM4Type7(A8XX_PM4_CP_INDIRECT_BUFFER,3,&header)!=AdrenoPM4Success)return -1;
 const uint32_t payload[]={header,0xff0000,0,2};
 for(unsigned n=0;n<fixed_rounds;++n){
  if(ring->submitFramed(payload,4,&fence))return -1;
  const NativeAdrenoRingClock clock={nullptr,a6ci_now,a6mw_poll_idle};
  if(ring->wait(fence,&clock,100000,&seen)!=NativeAdrenoRingFenceComplete||seen!=n+2||fixed_gate.completed())return -1;
 }
 if(fixed_fault==5)return 0;return fixed_gate.drain();
}
static int fixed_stopped(void *,Ace6CpInitLease *s,const Ace6CpHwInitReport *r){
 fixed_stops++;assert(s->stop_done&&s->phase==3&&r->nop_fence==Ace6FixedFinalFence(fixed_rounds)&&r->nop_wptr==Ace6FixedFinalWptr(fixed_rounds)&&r->nop_rptr==Ace6FixedFinalWptr(fixed_rounds)&&r->nop_scratch==Ace6FixedFinalFence(fixed_rounds)&&!r->nop_mask&&r->nop_idle);
 if(fixed_fault==6)return -1;if(fixed_gate.stopped())return -1;mw_stopped=1;return 0;
}
static void fixed_init(unsigned fault=0){
 initMW();coh_enabled=0;a6ci_coherence_requested=0;fixed_fault=fault;fixed_runs=fixed_stops=fixed_roots=fixed_scope_calls=0;
 a6ci_command_gate=nullptr;fixed_gate.~Ace6CpCommandDoorbell();new(&fixed_gate)Ace6CpCommandDoorbell;
}
int main(){
 assert(!legacy_fixed_work_main());fixed_init();
 const Ace6CpFixedNopHooks hooks={nullptr,fixed_run,fixed_stopped};
 const int rc=hakios_ace6_gpu_cp_work_fixed_nop(&hooks);
 if(rc)fprintf(stderr,"fixed rc=%d phase=%u step=%u code=%u runs=%u stops=%u command=%u denied=%u nop=%u/%u/%u/%u\n",rc,m.s.phase,m.s.step,m.s.code,fixed_runs,fixed_stops,m.s.command_phase,m.s.denied,a6ci_report.nop_fence,a6ci_report.nop_rptr,a6ci_report.nop_scratch,a6ci_report.nop_mask);
 assert(!rc&&fixed_scope_calls==1&&fixed_runs==1&&fixed_stops==1&&m.s.command_phase==2&&m.s.stop_done&&mw_stopped&&!resident&&a6ci_report.ring_detached);
 assert(!Ace6CpInitCanReturn(&m.s)&&Ace6CpInitCanPowerDown(&m.s));
 fixed_roots=1;assert(!fixed_gate.retire()&&!hakios_ace6_gpu_cp_release_commands(&fixed_gate)&&!a6mw_retire(1)&&Ace6CpInitCanReturn(&m.s));
 fixed_init();fixed_rounds=8;assert(!hakios_ace6_gpu_cp_work_fixed_nop(&hooks)&&a6ci_report.nop_fence==9&&a6ci_report.nop_wptr==419);fixed_roots=1;assert(!fixed_gate.retire()&&!hakios_ace6_gpu_cp_release_commands(&fixed_gate)&&!a6mw_retire(1)&&Ace6CpInitCanReturn(&m.s));fixed_rounds=1;
 puts("PASS: actual CP work entry accepts completed repeated sequence fence 9 WPTR 419 then strict stop, scope end and root retirement; software CP only");
 for(unsigned fault=1;fault<=7;++fault){fixed_init(fault);assert(hakios_ace6_gpu_cp_work_fixed_nop(&hooks)&&fixed_scope_calls==1&&m.s.phase==4&&!Ace6CpInitCanReturn(&m.s)&&a6ci_gpu_window.active&&ace6_gx_lease.held_oob&&!free_calls);if(fault==7)assert(a6ci_report.setup_rc);}
 puts("PASS: actual CP fixed-NOP work entry/configure callback/doorbell/idle/strict-stop/detach/OOB/scope-end path; fence 2 WPTR 97, stopped callback before secure shutdown, return waits for root retirement; seven run/timeout/register/mask/drain/stop/scope controls retained; software CP only");
}
