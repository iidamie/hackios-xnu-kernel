/* SPDX-License-Identifier: MIT */
#include "FixedNopRuntime.h"
#include "FrozenNopIb.h"
#include "NativeVmService.h"
#include "NativeClientIokit.h"
#include "NativeClientBoot.h"
#include "CpNopMemory.h"
#include "CpInitService.h"
#include "Ace6DeviceInfo.h"
#include "ClientDeviceInfo.h"
#include "LeasedCommandRoute.h"
#include "LeasedWorkloadContract.h"
#include "ComputeChainContract.h"
#include "FifoProbeDiagnosticWire.h"
#ifndef ACE6_FIXED_NOP_HOST
#include <kern/clock.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
extern "C" {
#include <sys/sysctl.h>
SYSCTL_DECL(_kern_hakios);
}
#endif
extern "C" void hakios_tl(const char *,...);
static Ace6FifoProbeDiagnostic fixed_fifo_note{};
#ifndef ACE6_FIXED_NOP_HOST
extern "C" {
SYSCTL_OPAQUE(_kern_hakios,OID_AUTO,ace6_fifo_probe,CTLFLAG_RW|CTLFLAG_LOCKED,
 &fixed_fifo_note,sizeof(fixed_fifo_note),"S,Ace6FifoProbeDiagnostic",
 "Untrusted FIFO probe debug note; never a GPU completion or return proof");
}
#endif
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
extern "C" void ace6_desktop_rpc_progress(void);
#endif
namespace {
Ace6FixedNopRuntimeOps fixed_ops{};
static unsigned leased_info_checked;
static bool leased_info_check(){
 Ace6ClientCommandWindowPool pool;Ace6ClientCommandWindowPool::Slot slots[2]{};
 Ace6ClientCommandWindowPool::Lease leases[2]{};int identities[2]{},clients[2]{};
 if(!pool.configure(slots,2,Ace6WideClientStart,Ace6WideClientStart+0x2000000))return false;
 NativeAdrenoAbiDeviceInfo info[2]{};
 for(unsigned n=0;n<2;++n)
  if(!pool.acquire(identities+n,0x400000,leases+n)||!pool.claimClient(leases[n],identities+n,clients+n)||
   !Ace6ClientDeviceInfo(Ace6WideDeviceInfo(),pool,leases[n],identities+n,clients+n,info+n)||
   info[n].va_size!=0x400000)return false;
 if(info[0].va_start==info[1].va_start)return false;
 NativeAdrenoAbiDeviceInfo denied=info[0];
 if(Ace6ClientDeviceInfo(Ace6WideDeviceInfo(),pool,leases[0],identities+1,clients,&denied)||denied.va_size)return false;
 for(unsigned n=0;n<2;++n){
  if(!pool.closeAdmission(leases[n],identities+n)||
   Ace6ClientDeviceInfo(Ace6WideDeviceInfo(),pool,leases[n],identities+n,clients+n,&denied)||
   pool.releaseAfterUnmap(leases[n],identities+n,true,true)||
   !pool.unclaimAfterUnmap(leases[n],identities+n,clients+n,true,true)||
   !pool.releaseAfterUnmap(leases[n],identities+n,true,true))return false;
 }
 if(!pool.acquire(identities,0x400000,leases+1)||leases[0].token==leases[1].token||
  pool.claimClient(leases[0],identities,clients)||!pool.closeAdmission(leases[1],identities)||
  !pool.releaseAfterUnmap(leases[1],identities,true,true)||!pool.canReturn())return false;
 leased_info_checked=1;return true;
}
Ace6FrozenNopIb fixed_ib;Ace6CpCommandDoorbell fixed_gate;
Ace6LeasedCommandRoute fixed_leased;
unsigned fixed_prepared,fixed_ran,fixed_stopped,fixed_retired,fixed_code;
unsigned fixed_completions,fixed_goal_fence,fixed_goal_wptr;
uint32_t fill_diagnostic[128],fill_diagnostic_enabled;
uint32_t fixed_exit_note[4],fixed_exit_counts[4];
static_assert(sizeof(fill_diagnostic)/sizeof(fill_diagnostic[0])>=16+Ace6AutomaticSubmission::DiagnosticWords,"Automatic diagnostic buffer extent");
void fill_step(unsigned step){if(!__atomic_load_n(&fill_diagnostic_enabled,__ATOMIC_ACQUIRE))return;__atomic_store_n(fill_diagnostic,step,__ATOMIC_RELEASE);__atomic_store_n(fill_diagnostic+1,fixed_code,__ATOMIC_RELEASE);}
void fill_client(){if(!__atomic_load_n(&fill_diagnostic_enabled,__ATOMIC_ACQUIRE))return;Ace6NativeClientIokitReport r{};if(!ace6_native_client_iokit_report(&r))return;const uint32_t v[]={r.opens,r.closes,r.deaths,r.bo_allocs,r.bo_maps,r.bo_frees,r.submit_attempts,r.device_info_queries,r.views_created,r.views_closed,r.active,r.lost};for(unsigned n=0;n<12;++n)__atomic_store_n(fill_diagnostic+4+n,v[n],__ATOMIC_RELEASE);const uint32_t extra[]={r.bo_imports,r.map_denied,r.task_holds,r.task_drops,r.finished,r.channel_state};for(unsigned n=0;n<6;++n)__atomic_store_n(fill_diagnostic+32+n,extra[n],__ATOMIC_RELEASE);}
Ace6NativeClientIokitReport fixed_client{};
int fixed_bad(unsigned code){if(!fixed_code)fixed_code=code;fill_step(0xffff);return -1;}
int fixed_owner(void *){return fixed_ops.owner&&fixed_ops.owner(fixed_ops.cookie)==1;}
int fixed_masters(void *){return fixed_ops.masters_stopped(fixed_ops.cookie);}
int fixed_roots(void *){return fixed_ops.roots_cleared(fixed_ops.cookie);}
int fixed_resident(void *){return fixed_ops.resident(fixed_ops.cookie);}
int fixed_idle(void *){return hakios_ace6_gpu_cp_commands_idle();}
int fixed_available(void *){return fixed_leased.admitsUnrouted(fixed_idle(nullptr)==1,fixed_gate.available());}
int fixed_cp_stopped(void *){return fixed_ops.cp_stopped(fixed_ops.cookie);}
int fixed_completed(void *){if(!fixed_owner(nullptr)||fixed_leased.active()||fixed_completions>=fixed_ib.rounds()||fixed_gate.completed())return fixed_bad(12);++fixed_completions;return 0;}
int fixed_validate(void *,uint64_t va,uint32_t bytes){
 if(fixed_leased.active())return fixed_leased.matches(va,bytes);
 return fixed_ib.matches(static_cast<NativeAdrenoVm *>(hakios_ace6_gpu_native_vm_live()),va,bytes);
}
int fixed_validate_batch(void *,const uint32_t *payload,unsigned count){
 if(!payload||!count||count>128)return 0;
 if(fixed_leased.active())return fixed_leased.matchesBatch(payload,count);
 if(fixed_ib.automaticMode()){
  auto *vm=static_cast<NativeAdrenoVm *>(hakios_ace6_gpu_native_vm_live());
  return fixed_ib.fill()->automatic().matchesBatch(vm,payload,count);
 }
 // Frozen profiles still validate each root against the frozen command image.
 for(unsigned n=0;n<count;++n){const auto *p=payload+4*n;
  if(fixed_validate(nullptr,(uint64_t(p[2])<<32)|p[1],p[3]*4)!=1)return 0;
 }return 1;
}
uint64_t fixed_now(){uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time(),&ns);return ns/1000;}
bool desktop_runtime(){
#ifdef ACE6_FIXED_NOP_HOST
 return false;
#else
 uint32_t enabled=0;
 return hakios_ace6_gpu_client_exit_profile()&&
  PE_parse_boot_argn("ace6_desktop_metal",&enabled,sizeof(enabled))&&enabled==1;
#endif
}
uint64_t desktop_budget_us(){
 uint32_t seconds=120;
#ifndef ACE6_FIXED_NOP_HOST
 uint32_t timed_return=0;
 if(PE_parse_boot_argn("loader_return_after",&timed_return,sizeof timed_return)&&
    timed_return>seconds&&timed_return<=300)
  seconds=timed_return;
#endif
 // Leave the same headroom for GPU quiescence before the XNU return timer.
 return uint64_t(seconds-15)*1000000;
}
int fixed_run(void *,void *raw,Ace6CpInitLease *lease,const Ace6CpSetupView *){
 if(!fixed_prepared||fixed_ran||fixed_code||!fixed_owner(nullptr)||fixed_resident(nullptr)!=1)return fixed_bad(3);
 fill_step(3);auto *ring=static_cast<NativeAdrenoRing *>(raw);
 auto *vm=static_cast<NativeAdrenoVm *>(hakios_ace6_gpu_native_vm_live());if(!vm)return fixed_bad(4);
 vm->setFenceSource(&ring->memptrs()[1]);
 const bool automatic=fixed_ib.automaticMode(),desktop=automatic&&desktop_runtime();
 lease->command_dynamic_goal=desktop?Ace6CpDesktopTarget:automatic?Ace6CpDynamicTarget:Ace6CpProbeTarget;
 lease->command_goal_fence=automatic?2u:Ace6FixedFinalFence(fixed_ib.rounds());lease->command_goal_wptr=automatic?97u:Ace6FixedFinalWptr(fixed_ib.rounds());
 const Ace6CpCommandChecks checks={nullptr,fixed_owner,fixed_resident,fixed_validate,fixed_roots,fixed_validate_batch};
 const Ace6CpNopProofs proofs={nullptr,fixed_owner,fixed_masters,nullptr};
 if(hakios_ace6_gpu_cp_bind_commands(&fixed_gate,&checks,ring)||
  hakios_ace6_gpu_cp_memory_nop_begin(lease,&fixed_gate,&proofs,1))return fixed_bad(5);
 fill_step(4);static const NativeAdrenoAbiDeviceInfo facts=Ace6DiagnosticDeviceInfo();const NativeAdrenoAbiDeviceInfo auto_facts=Ace6WideAutomaticProfile()?Ace6WideAutomaticDeviceInfo():Ace6AutomaticDeviceInfo();
 const bool fill=fixed_ib.fillMode();
 const bool leased=automatic&&Ace6WideAutomaticProfile();
 if(leased&&!fixed_leased.configure(vm,nullptr,fixed_owner,fixed_idle,+[](void *){return fixed_gate.completed();},+[](void *){return int(fixed_gate.available());},true))return fixed_bad(20);
 const Ace6NativeClientIokitPlatform platform={nullptr,[](void *){return static_cast<NativeAdrenoVm *>(hakios_ace6_gpu_native_vm_live());},automatic?&auto_facts:fill?&facts:nullptr,nullptr,leased,leased?&fixed_leased:nullptr,leased,leased};
 const Ace6NativeClientCommandProofs state={nullptr,fixed_resident,fixed_cp_stopped,(fill||fixed_ib.repeatMode())?fixed_completed:nullptr,automatic?fixed_idle:nullptr,automatic?fixed_available:nullptr};
 if(ace6_native_client_iokit_start_fixed_nop(&platform,ring,&state,&fixed_ib))return fixed_bad(6);
 // The bulk profile runs 35 x 256 KiB streams through a serialized CP.
 // This is the bounded whole-test budget, separate from RPC/DMA deadlines.
 const uint64_t budget=desktop?desktop_budget_us():leased?300000000:90000000;
 fill_step(5);const uint64_t started=fixed_now(),deadline=started+budget;
 if(desktop)hakios_tl("ACE6 DESKTOP GPU WINDOW seconds=%u\n",unsigned(budget/1000000));
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
 uint64_t next_progress=started+5000000;
#endif
 for(;;){
  if(ace6_native_client_iokit_pump(100000))return fixed_bad(7);
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
  if(desktop&&fixed_now()>=next_progress){
   const uint64_t now=fixed_now();next_progress=now+5000000;
   const auto &a=fixed_ib.fill()->automatic();
   hakios_tl("ACE6 DESKTOP GPU PROGRESS elapsed-ms=%u submits=%u retired=%u submitted-fence=%u memptr-fence=%u\n",
    unsigned((now-started)/1000),a.submits,a.completed,ring->lastSubmitted(),ring->memptrs()[1]);
   ace6_desktop_rpc_progress();
   a.reportTimes();
  }
#endif
  fill_client();if(!desktop&&ace6_native_client_iokit_report(&fixed_client)&&
   (automatic?Ace6ComputeChain::sessionsClosed(fixed_client.opens,fixed_client.closes,fixed_client.active):
    fixed_client.opens>=(fill?2u:1u)&&fixed_client.closes>=(fill?2u:1u)&&!fixed_client.active)){fixed_exit_note[0]=1;break;}
  if(fixed_now()>=deadline){fixed_exit_note[0]=2;break;}
  if(hakios_ace6_gpu_client_stop_requested()){fixed_exit_note[0]=3;break;}
 }
 fixed_exit_note[1]=uint32_t((fixed_now()-started)/1000);fixed_exit_note[2]=uint32_t(budget/1000);
 if(desktop)(void)ace6_native_client_iokit_report(&fixed_client);
 fixed_exit_counts[0]=fixed_client.leased_submits;fixed_exit_counts[1]=fixed_client.leased_completed;
 fixed_exit_counts[2]=fixed_client.leased_active;fixed_exit_counts[3]=fixed_client.active;
 hakios_tl("ACE6 RUNTIME EXIT reason=%u elapsed-ms=%u budget-ms=%u leased=%u/%u active=%u standard-active=%u\n",fixed_exit_note[0],fixed_exit_note[1],fixed_exit_note[2],fixed_exit_counts[0],fixed_exit_counts[1],fixed_exit_counts[2],fixed_exit_counts[3]);
 fill_step(6);IOReturn result=kIOReturnBusy;const uint64_t stop_deadline=fixed_now()+3000000;
 while(result==kIOReturnBusy){result=ace6_native_client_iokit_stop();if(result==kIOReturnBusy){
  if(ace6_native_client_iokit_pump(1000)||fixed_now()>=stop_deadline)return fixed_bad(8);}}
 fill_client();if(desktop){const auto &a=fixed_ib.fill()->automatic();
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
  a.reportTimes();
#endif
  if(result||!ace6_native_client_iokit_report(&fixed_client)||fixed_client.lost||fixed_client.active||
   !fixed_client.finished||fixed_client.opens!=fixed_client.closes||fixed_client.leased_active||
   fixed_client.leased_opens!=fixed_client.leased_closes||fixed_client.views_created!=fixed_client.views_closed||
   fixed_client.task_holds!=fixed_client.task_drops||a.code()||a.outstanding()||a.submits!=a.completed||
   fixed_completions!=a.completed||!fixed_leased.canReturn()||fixed_gate.drain())return fixed_bad(9);
  fixed_goal_fence=lease->command_goal_fence=ring->lastSubmitted();
  fixed_goal_wptr=lease->command_goal_wptr=ring->writeIndex();
  hakios_tl("ACE6 DESKTOP GPU DRAIN reason=%u opens=%u closes=%u submits=%u completed=%u fence=%u wptr=%u\n",
   fixed_exit_note[0],fixed_client.opens,fixed_client.closes,a.submits,a.completed,fixed_goal_fence,fixed_goal_wptr);
 }else if(automatic){auto *f=fixed_ib.fill();const auto &a=f->automatic();
  if(result||!ace6_native_client_iokit_report(&fixed_client)||fixed_client.lost||fixed_client.active||!fixed_client.finished||fixed_client.opens!=Ace6ComputeChain::StandardSessionGoal||fixed_client.closes!=Ace6ComputeChain::StandardSessionGoal||fixed_client.deaths!=(hakios_ace6_gpu_client_exit_profile()?1u:0u)||fixed_client.device_info_queries!=Ace6ComputeChain::StandardSessionGoal||fixed_client.map_denied||fixed_client.views_created!=fixed_client.views_closed||fixed_client.task_holds!=fixed_client.task_drops||fixed_client.bo_maps!=fixed_client.bo_allocs+fixed_client.bo_imports||!a.verified()||a.completed!=a.submits||fixed_completions!=a.completed||!fixed_leased.canReturn()||(leased&&fixed_leased.completions()!=Ace6LeasedCompletionGoal)||fixed_gate.drain())return fixed_bad(9);
  lease->command_goal_fence=ring->lastSubmitted();lease->command_goal_wptr=ring->writeIndex();fixed_goal_fence=lease->command_goal_fence;fixed_goal_wptr=lease->command_goal_wptr;
  if(leased&&(fixed_client.leased_opens!=6+Ace6LeasedExitRounds+Ace6LeasedMixedJobs+Ace6LeasedMixedCancelledSessions||fixed_client.leased_closes!=6+Ace6LeasedExitRounds+Ace6LeasedMixedJobs+Ace6LeasedMixedCancelledSessions||fixed_client.leased_peak!=2||
   fixed_client.leased_active||fixed_client.leased_queries<3||fixed_client.leased_deaths!=Ace6LeasedExitRounds||
   (Ace6LeasedFifoWaiterJobs&&!fixed_leased.unroutedIdleDeferrals())||
   fixed_leased.unroutedIdleCancellations()!=Ace6LeasedMixedCancelledSessions||
   fixed_client.leased_submits!=Ace6LeasedProcessJobs+Ace6LeasedTurnoverJobs+Ace6LeasedExitJobs+Ace6LeasedMixedJobs||fixed_client.leased_completed!=Ace6LeasedProcessJobs+Ace6LeasedTurnoverJobs+Ace6LeasedExitJobs+Ace6LeasedMixedJobs||!fixed_client.leased_busy||
   fixed_client.leased_queues_retired!=6+Ace6LeasedExitRounds+Ace6LeasedMixedJobs+Ace6LeasedMixedCancelledSessions||fixed_client.leased_held!=Ace6LeasedExpectedReferences||fixed_client.leased_retired!=Ace6LeasedExpectedReferences))return fixed_bad(21);
 }else if(fill){auto *f=fixed_ib.fill();
  if(result||!ace6_native_client_iokit_report(&fixed_client)||fixed_client.lost||fixed_client.active||!fixed_client.finished||
   fixed_client.opens!=2||fixed_client.closes!=2||fixed_client.deaths!=(hakios_ace6_gpu_client_exit_profile()?1u:0u)||fixed_client.device_info_queries!=2||fixed_client.map_denied||
   fixed_client.views_created!=fixed_client.views_closed||fixed_client.task_holds!=fixed_client.task_drops||
   fixed_client.bo_allocs!=f->boCount()||fixed_client.bo_maps!=f->boCount()||fixed_client.bo_frees!=f->boCount()||fixed_client.submit_attempts!=1||
   !f->verified()||f->code()||f->submits!=1||f->fence!=2||f->held!=f->boCount()||f->retired!=f->boCount()||fixed_completions!=1||fixed_gate.drain())return fixed_bad(9);
 }else{
 if(result||!ace6_native_client_iokit_report(&fixed_client)||fixed_client.lost||fixed_client.active||
  !fixed_client.finished||fixed_client.opens!=1||fixed_client.closes!=1||fixed_client.deaths||
  fixed_client.map_calls!=(fixed_ib.writeMode()?4u*fixed_ib.rounds():2u)||fixed_client.map_denied||fixed_client.maps_revoked!=(fixed_ib.writeMode()?2u*fixed_ib.rounds():1u)||
  fixed_client.views_created!=(fixed_ib.writeMode()?2u*fixed_ib.rounds():1u)||fixed_client.views_closed!=(fixed_ib.writeMode()?2u*fixed_ib.rounds():1u)||fixed_client.task_holds!=(fixed_ib.writeMode()?1u+2u*fixed_ib.rounds():2u)||fixed_client.task_drops!=(fixed_ib.writeMode()?1u+2u*fixed_ib.rounds():2u)||
  fixed_client.write_verified!=(fixed_ib.writeMode()?fixed_ib.rounds():0u)||
  (fixed_ib.repeatMode()?fixed_completions!=fixed_ib.rounds():fixed_gate.completed())||fixed_gate.drain())return fixed_bad(9);
 }
 fixed_ran=1;fill_step(8);return 0;
}
int fixed_stop(void *,Ace6CpInitLease *,const Ace6CpHwInitReport *r){
 if(!fixed_ran||fixed_stopped||fixed_code||!fixed_owner(nullptr)||fixed_cp_stopped(nullptr)!=1||
  fixed_gate.stopped()||hakios_ace6_gpu_cp_memory_nop_stopped(r->nop_rptr,r->nop_scratch,r->nop_mask,(int)r->nop_idle)||
  ace6_native_client_iokit_commands_stopped())return fixed_bad(10);
 fixed_stopped=1;fill_step(9);return 0;
}
}
extern "C" int hakios_ace6_gpu_fixed_prepare(const Ace6FixedNopRuntimeOps *ops){
 if(!leased_info_check())return fixed_bad(19);
 if(!ops||!ops->owner||!ops->masters_stopped||!ops->roots_cleared||!ops->resident||!ops->cp_stopped||
  fixed_prepared||fixed_code||ops->owner(ops->cookie)!=1||ops->masters_stopped(ops->cookie)!=1)return -1;
 if(Ace6TurnipFillProfile()){__atomic_store_n(&fill_diagnostic_enabled,1,__ATOMIC_RELEASE);fill_step(1);}
 fixed_ops=*ops;auto *vm=static_cast<NativeAdrenoVm *>(hakios_ace6_gpu_native_vm_live());
 if(!vm||fixed_ib.prepare(vm,{nullptr,fixed_owner,fixed_masters},Ace6FixedWriteProfile()!=0,Ace6FixedCrossProfile()!=0,Ace6FixedRepeatProfile()!=0,Ace6TurnipFillProfile()!=0,Ace6TurnipCopyProfile()!=0,Ace6TurnipRenderProfile()!=0,Ace6AutomaticProfile()!=0,Ace6WideAutomaticProfile()!=0))return fixed_bad(1);
 if(fixed_ib.fillMode()){fixed_ib.fill()->watch(fill_diagnostic+16);__atomic_store_n(fill_diagnostic+2,fixed_ib.fill()->boCount(),__ATOMIC_RELEASE);__atomic_store_n(fill_diagnostic+3,fixed_ib.automaticMode()?3u:fixed_ib.renderMode()?2u:fixed_ib.copyMode()?1u:0u,__ATOMIC_RELEASE);}fixed_prepared=1;fill_step(2);return 0;
}
extern "C" int hakios_ace6_gpu_fixed_work(void){
 if(!fixed_prepared||fixed_code||!fixed_owner(nullptr))return -1;
 const Ace6CpFixedNopHooks hooks={nullptr,fixed_run,fixed_stop};
 return hakios_ace6_gpu_cp_work_fixed_nop(&hooks)?fixed_bad(2):0;
}
extern "C" int hakios_ace6_gpu_fixed_retire(void){
 if(!fixed_stopped||fixed_retired||fixed_code||!fixed_owner(nullptr)||fixed_masters(nullptr)!=1)return -1;
 if(fixed_ib.retire()||ace6_native_client_iokit_fixed_nop_retired())return fixed_bad(11);
 fixed_retired=1;fill_step(10);return 0;
}
extern "C" void hakios_ace6_gpu_fixed_report(void){
 const auto *m=hakios_ace6_gpu_cp_memory_report();
 const int pass=fixed_prepared&&fixed_ran&&fixed_stopped&&fixed_retired&&!fixed_code&&fixed_gate.retired()&&
  fixed_ib.canReturn()&&ace6_native_client_iokit_can_return()&&m->nop_checked==0x38000&&m->released&&!m->active;
 if(fixed_ib.automaticMode()){const auto &a=fixed_ib.fill()->automatic();
  if(desktop_runtime()){
   hakios_tl("ACE6 DESKTOP VA window=%u snapshot=%u peak-mapped=%llu peak-end-offset=%llu\n",
    Ace6WideAutoBytes,Ace6WideSnapshotBytes,(unsigned long long)a.peak_mapped_bytes,(unsigned long long)a.peak_window_end);
   hakios_tl("ACE6 DESKTOP GPU RETIRE safe=%u submits=%u completed=%u fence=%u mutable-rgba16-completed=%u tiled-tail-completed=%u\n",
    pass,a.submits,a.completed,fixed_goal_fence,a.mutable_rgba16_completed,a.tiled_tail_completed);return;
  }
  hakios_tl("ace6-command-ring: wraps=%u completed=%u words=8192 mirror=1\n",fixed_gate.wraps(),fixed_gate.completedFrames());
  hakios_tl("ACE6 LEASED DEVICE INFO %s; two windows, owner checks, closed admission and stale token.\n",leased_info_checked?"PASS":"BLOCKED");
  hakios_tl("ace6-leased-runtime: completed=%u active=%u safe=%u\n",fixed_leased.completions(),fixed_leased.active(),fixed_leased.canReturn());
  hakios_tl("ace6-leased-fair: queued=%u handoffs=%u deferrals=%u cancelled=%u waiting=%u fifo=1\n",fixed_leased.queued(),fixed_leased.handoffs(),fixed_leased.deferrals(),fixed_leased.cancelled(),fixed_leased.waiting());
  hakios_tl("ace6-metal-admission: queued-idle-deferrals=%u fifo=1\n",fixed_leased.unroutedIdleDeferrals());
  hakios_tl("ace6-metal-cancel: idle-waiters-cancelled=%u fifo=1\n",fixed_leased.unroutedIdleCancellations());
  hakios_tl("ace6-leased-clients: opens=%u closes=%u active=%u peak=%u queries=%u deaths=%u memory-only=0\n",fixed_client.leased_opens,fixed_client.leased_closes,fixed_client.leased_active,fixed_client.leased_peak,fixed_client.leased_queries,fixed_client.leased_deaths);
  hakios_tl("ace6-leased-gpu: accepted=%u completed=%u busy=%u queues-retired=%u held=%u retired=%u\n",fixed_client.leased_submits,fixed_client.leased_completed,fixed_client.leased_busy,fixed_client.leased_queues_retired,fixed_client.leased_held,fixed_client.leased_retired);
  hakios_tl("ace6-auto-runtime: prepared=%u ran=%u stopped=%u retired=%u code=%u gate=%u memory=%u\n",fixed_prepared,fixed_ran,fixed_stopped,fixed_retired,fixed_code,fixed_gate.retired(),m->nop_checked);
  hakios_tl("ace6-auto-runtime: accepted=%u completed=%u rejected=%u held=%u retired=%u fence=%u\n",a.submits,a.completed,a.rejections,a.held,a.retired,a.fence);
  hakios_tl("ace6-auto-runtime: final-fence=%u final-wptr=%u private-bytes=%u no-oracle=1\n",fixed_goal_fence,fixed_goal_wptr,fixed_ib.fill()->privateBytes());
  hakios_tl("ace6-auto-runtime: nodes=%u relocations=%u snapshot-bytes=%llu waits=%u timed=%u\n",a.total_nodes,a.total_relocations,a.copied_bytes,a.waits,a.timed_waits);
  hakios_tl("ace6-auto-runtime: descriptor-tables=%u textures=%u samplers=%u\n",a.descriptor_tables,a.texture_descriptors,a.sampler_descriptors);
  hakios_tl("ace6-auto-runtime: memory-writes=%u\n",a.memory_writes);
  hakios_tl("ace6-auto-runtime: exit-profile=%u deaths=%u\n",hakios_ace6_gpu_client_exit_profile(),fixed_client.deaths);
  hakios_tl("ace6-auto-runtime: imports=%u created=%u mapped=%u freed=%u\n",fixed_client.bo_imports,fixed_client.bo_allocs+fixed_client.bo_imports,fixed_client.bo_maps,fixed_client.bo_frees);
  hakios_tl("ace6-auto-runtime: timestamp-reads=%u memory-copies=%u\n",a.timestamp_reads,a.memory_copies);
  hakios_tl("ace6-auto-runtime: query-barriers=%u\n",a.query_barriers);
  hakios_tl("ace6-auto-runtime: indirect-tables=%u\n",a.indirect_tables);
  hakios_tl("ace6-auto-runtime: gmem-textures=%u\n",a.gmem_textures);
  hakios_tl("ace6-auto-runtime: tiled-textures=%u\n",a.tiled_textures);
  hakios_tl("ace6-auto-runtime: typed-descriptors=%u\n",a.typed_descriptors);
  hakios_tl("ace6-auto-runtime: import-jobs=%u import-read=%u import-write=%u import-acquired=%u\n",a.imported_jobs,a.imported_reads,a.imported_writes,a.imported_acquired);
  hakios_tl("ace6-auto-runtime: opens=%u closes=%u allocs=%u maps=%u frees=%u attempts=%u\n",fixed_client.opens,fixed_client.closes,fixed_client.bo_allocs,fixed_client.bo_maps,fixed_client.bo_frees,fixed_client.submit_attempts);
  hakios_tl("ace6-auto-runtime: cpu-maps=%u views=%u/%u tasks=%u/%u completions=%u\n",fixed_client.map_calls,fixed_client.views_created,fixed_client.views_closed,fixed_client.task_holds,fixed_client.task_drops,fixed_completions);
  hakios_tl("ACE6 AUTOMATIC SUBMISSION %s; runtime graph and private snapshots retired; no captured-frame oracle.\n",pass&&a.verified()?"PASS":"BLOCKED");return;
 }
 if(fixed_ib.fillMode()){auto *f=fixed_ib.fill();const bool copy=fixed_ib.copyMode(),render=fixed_ib.renderMode();const char *label=render?"ace6-render-runtime":copy?"ace6-copy-runtime":"ace6-fill-runtime";
  hakios_tl("%s: prepared=%u ran=%u stopped=%u retired=%u code=%u gate=%u memory=%u\n",label,fixed_prepared,fixed_ran,fixed_stopped,fixed_retired,fixed_code,fixed_gate.retired(),m->nop_checked);
  hakios_tl("%s: submits=%u waits=%u timed=%u fence=%u verified=%u code=%u holds=%u/%u\n",label,f->submits,f->waits,f->timed_waits,f->fence,f->verified(),f->code(),f->held,f->retired);
  hakios_tl("%s: opens=%u closes=%u queries=%u allocs=%u maps=%u frees=%u attempts=%u\n",label,fixed_client.opens,fixed_client.closes,fixed_client.device_info_queries,fixed_client.bo_allocs,fixed_client.bo_maps,fixed_client.bo_frees,fixed_client.submit_attempts);
  hakios_tl("%s: cpu-maps=%u views=%u/%u tasks=%u/%u fnv=%llx completions=%u\n",label,fixed_client.map_calls,fixed_client.views_created,fixed_client.views_closed,fixed_client.task_holds,fixed_client.task_drops,f->output_fnv,fixed_completions);
  if(copy)hakios_tl("ace6-copy-runtime: source-fnv=%llx destination-fnv=%llx bytes=65536 copied=16384\n",f->source_fnv,f->output_fnv);
  if(render)hakios_tl("ace6-render-runtime: pixels=4096 red=2048 green=2048 guards=49152 private-bytes=%u\n",f->privateBytes());
  hakios_tl(render?"ACE6 TURNIP RENDER RUNTIME %s; checkerboard target and all backing retired.\n":copy?"ACE6 TURNIP COPY RUNTIME %s; both buffers and all backing retired.\n":"ACE6 TURNIP FILL RUNTIME %s; GPU target and all backing retired.\n",pass&&f->verified()&&fixed_completions==1?"PASS":"BLOCKED");return;
 }
 hakios_tl("ace6-fixed-runtime: prepared=%u ran=%u stopped=%u retired=%u code=%u gate=%u memory=%u\n",fixed_prepared,fixed_ran,fixed_stopped,fixed_retired,fixed_code,fixed_gate.retired(),m->nop_checked);
 hakios_tl("ace6-fixed-runtime: opens=%u closes=%u deaths=%u maps=%u denied=%u revoked=%u views=%u/%u tasks=%u/%u\n",fixed_client.opens,fixed_client.closes,fixed_client.deaths,fixed_client.map_calls,fixed_client.map_denied,fixed_client.maps_revoked,fixed_client.views_created,fixed_client.views_closed,fixed_client.task_holds,fixed_client.task_drops);
 hakios_tl("ace6-fixed-runtime: write-mode=%u verified=%u bytes=%u guards=%u\n",fixed_ib.writeMode(),fixed_client.write_verified,fixed_ib.writeMode()?64u:0u,fixed_ib.writeMode()?fixed_ib.guardBytes():0u);
 hakios_tl("ace6-fixed-runtime: cross-page=%u bo-bytes=%u offset=%u\n",fixed_ib.crossPage(),fixed_ib.writeMode()?fixed_ib.boBytes():0u,fixed_ib.writeMode()?fixed_ib.targetOffset():0u);
 hakios_tl("ace6-fixed-runtime: rounds=%u completions=%u fence=%u wptr=%u\n",fixed_ib.rounds(),fixed_completions,Ace6FixedFinalFence(fixed_ib.rounds()),Ace6FixedFinalWptr(fixed_ib.rounds()));
 if(fixed_ib.repeatMode())hakios_tl("ACE6 REPEAT WRITE RUNTIME %s; eight task BO writes verified and all backing retired.\n",pass&&fixed_client.write_verified==fixed_ib.rounds()?"PASS":"BLOCKED");
 else if(fixed_ib.writeMode())hakios_tl("ACE6 FIXED WRITE RUNTIME %s; task BO verified and all backing retired.\n",pass&&fixed_client.write_verified==1?"PASS":"BLOCKED");
 else hakios_tl("ACE6 FIXED NOP RUNTIME %s; private IB and full backing retired.\n",pass?"PASS":"BLOCKED");
}

extern "C" void ace6_native_client_executor_diagnostic(uint32_t out[4]);
extern "C" void ace6_native_client_wait_diagnostic(uint32_t out[4]);
extern "C" int hakios_ace6_gpu_fill_diagnostic(unsigned page,uint32_t out[4]){
 if(page>=32||!out||!__atomic_load_n(&fill_diagnostic_enabled,__ATOMIC_ACQUIRE))return 0;
 if(page==28){ace6_native_client_executor_diagnostic(out);return 1;}
 if(page==29){for(unsigned n=0;n<4;++n)out[n]=fixed_exit_note[n];return 1;}
 if(page==30){for(unsigned n=0;n<4;++n)out[n]=fixed_exit_counts[n];return 1;}
 if(page==31){ace6_native_client_wait_diagnostic(out);return 1;}
 if(page==24){out[0]=fixed_fifo_note.stage;out[1]=fixed_fifo_note.role;out[2]=fixed_fifo_note.status;out[3]=fixed_fifo_note.detail;return 1;}
 if(page==25){out[0]=fixed_fifo_note.pid;out[1]=fixed_client.leased_opens;out[2]=fixed_client.leased_closes;out[3]=fixed_client.leased_deaths;return 1;}
 if(page==26){out[0]=fixed_client.leased_submits;out[1]=fixed_client.leased_completed;out[2]=fixed_client.leased_active;out[3]=fixed_leased.completions();return 1;}
 if(page==27){out[0]=fixed_leased.queued();out[1]=fixed_leased.handoffs();out[2]=fixed_leased.waiting();out[3]=fixed_leased.unroutedIdleDeferrals();return 1;}
 for(unsigned n=0;n<4;++n)out[n]=__atomic_load_n(fill_diagnostic+page*4+n,__ATOMIC_ACQUIRE);return 1;
}
