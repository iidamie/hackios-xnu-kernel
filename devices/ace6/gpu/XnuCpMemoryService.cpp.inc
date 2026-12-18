/* SPDX-License-Identifier: MIT */
#include "CpBacking.h"
#include "NativeClientBoot.h"
#include "CpMemoryService.h"
#include "SmmuContextMemory.h"
#include "NativeVmService.h"
#include "CpNopMemory.h"
static Ace6CpBacking a6cp_backing;
static Ace6CpMemoryReport a6cp_report;
static uint32_t a6cp_closing;
#ifdef HAKIOS_ACE6_GPU_NATIVE_VM
extern "C" void *hakios_ace6_gpu_cp_native_owner(unsigned n){
 if(n>1||a6cp_report.phase!=3||!a6cp_report.prepared||a6cp_report.released)return nullptr;
 return n?&a6cp_backing.ownedData():&a6cp_backing.ownedTables();
}
#endif
#include "XnuCoherenceMemory.cpp.inc"
static uint8_t a6cp_post_expected[4096];
static Ace6CpNopReadback a6cp_nop_check;
static Ace6CpCommandDoorbell *a6cp_nop_gate;
static Ace6CpInitLease *a6cp_nop_lease;
static Ace6CpNopProofs a6cp_nop_outer;
static unsigned a6cp_nop_idle,a6cp_nop_rptr,a6cp_nop_scratch,a6cp_nop_mask;
static int a6cp_nop_owner(void *){return a6cp_nop_outer.owner(a6cp_nop_outer.cookie);}
static int a6cp_nop_masters(void *){return a6cp_nop_outer.masters_stopped(a6cp_nop_outer.cookie);}
static int a6cp_nop_initial(void *,const volatile void *base,size_t bytes){
 if(base!=a6cp_backing.data().mapping()||bytes!=Ace6CpBackingBytes||!a6cp_nop_lease||
  !a6cp_report.post_committed||!a6cp_backing.nopBaselineAfterFixedIdle(a6cp_nop_lease->memwrite.completed!=0,a6cp_nop_idle==1))return 0;
 const auto *p=static_cast<const volatile uint8_t *>(base)+0x30000;
 for(unsigned n=0;n<4096;++n)if(p[n]!=a6cp_post_expected[n])return 0;return 1;
}
static uint32_t a6cp_post_hash(const volatile uint8_t *p)
{uint32_t h=2166136261u;for(unsigned n=0;n<4096;++n){h^=p[n];h*=16777619u;}return h;}
static int a6cp_error(unsigned code)
{a6cp_report.code=code;a6cp_report.active=hakios_ace6_gpu_cp_memory_active();__atomic_store_n(&a6cp_report.phase,4,__ATOMIC_RELEASE);return -1;}
extern "C" unsigned hakios_ace6_gpu_cp_memory_active(void)
{return (unsigned)a6cp_backing.tables().backed()+(unsigned)a6cp_backing.data().backed()+hakios_ace6_gpu_coherence_active();}
extern "C" int hakios_ace6_gpu_cp_memory_enabled(void){return a6cp_report.enabled!=0;}
extern "C" const Ace6CpMemoryReport *hakios_ace6_gpu_cp_memory_report(void){return &a6cp_report;}
extern "C" int hakios_ace6_gpu_cp_memory_can_return(void)
{uint32_t p=__atomic_load_n(&a6cp_report.phase,__ATOMIC_ACQUIRE);return (p==0||p==2)&&a6cp_backing.canReturn()&&hakios_ace6_gpu_coherence_can_return();}
extern "C" int hakios_ace6_gpu_cp_memory_prepare_return(void)
{__atomic_store_n(&a6cp_closing,1,__ATOMIC_RELEASE);(void)hakios_ace6_gpu_coherence_prepare_return();uint32_t p=0;(void)__atomic_compare_exchange_n(&a6cp_report.phase,&p,2,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);return hakios_ace6_gpu_cp_memory_can_return();}
extern "C" int hakios_ace6_gpu_cp_memory_enable(void)
{if(__atomic_load_n(&a6cp_closing,__ATOMIC_ACQUIRE)||a6cp_report.phase||a6cp_report.enabled)return -1;a6cp_report.enabled=1;return 0;}
extern "C" int hakios_ace6_gpu_cp_memory_prepare(void *out,unsigned bits)
{
 if(!out||bits!=36||!a6cp_report.enabled||__atomic_load_n(&a6cp_closing,__ATOMIC_ACQUIRE))return -1;
 uint32_t p=0;if(!__atomic_compare_exchange_n(&a6cp_report.phase,&p,1,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
 const uint8_t *s=nullptr,*a=nullptr;size_t sn=0,an=0;
 const bool coh=hakios_ace6_gpu_coherence_enabled()!=0;
 if(coh&&a6coh_prepare())return a6cp_error(1);
 if(hakios_ace6_gpu_cp_images(&s,&sn,&a,&an)||a6cp_backing.prepare(s,sn,a,an,hakios_ace6_gpu_native_vm_enabled()?(hakios_ace6_gpu_client_wide_profile()?Ace6WideTableBytes:49152):coh?32768:16384))return a6cp_error(1);
 const auto &t=a6cp_backing.tables(),&d=a6cp_backing.data();
 if(coh&&a6coh_audit(t,d))return a6cp_error(1);
 if(coh)a6coh_binding={&a6cp_backing.ownedTables(),&a6coh_sources,&a6coh_leaf,{}};
 *static_cast<Ace6SmmuBacking *>(out)={reinterpret_cast<uintptr_t>(t.mapping()),reinterpret_cast<uintptr_t>(d.mapping()),t.spans()[0].physical,d.spans()[0].physical,(uint32_t)t.bytes(),Ace6CpBackingBytes};
 a6cp_report.prepared=1;a6cp_report.checked=Ace6CpBackingBytes;a6cp_report.bytes=Ace6CpBackingBytes;a6cp_report.table_bytes=(uint32_t)t.bytes();
 a6cp_report.sqe_bytes=(uint32_t)sn-4;a6cp_report.aqe_bytes=(uint32_t)an-4;
 a6cp_report.table_lo=(uint32_t)t.spans()[0].physical;a6cp_report.table_hi=(uint32_t)(t.spans()[0].physical>>32);
 a6cp_report.data_lo=(uint32_t)d.spans()[0].physical;a6cp_report.data_hi=(uint32_t)(d.spans()[0].physical>>32);
 a6cp_report.active=hakios_ace6_gpu_cp_memory_active();__atomic_store_n(&a6cp_report.phase,3,__ATOMIC_RELEASE);return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_publish(void)
{
 if(a6cp_report.phase!=3||a6cp_report.published)return -1;
 __atomic_store_n(&a6cp_report.phase,1,__ATOMIC_RELEASE);
 if(hakios_ace6_gpu_coherence_enabled()&&a6coh_publish())return a6cp_error(2);
 if(a6cp_backing.publish())return a6cp_error(2);
 a6cp_report.published=1;__atomic_store_n(&a6cp_report.phase,3,__ATOMIC_RELEASE);return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_setup_view(Ace6CpSetupView *out)
{
 if(!out)return -1;*out={};
 if(a6cp_report.phase!=3||!a6cp_report.published||a6cp_report.released||
  __atomic_load_n(&a6cp_closing,__ATOMIC_ACQUIRE)||a6cp_backing.phase()!=2||
  hakios_ace6_gpu_cp_memory_active()!=2+hakios_ace6_gpu_coherence_active()||!a6cp_backing.check(true))return -1;
 const uintptr_t base=reinterpret_cast<uintptr_t>(a6cp_backing.data().mapping());
 if(!base||(base&16383)||base>UINTPTR_MAX-Ace6CpBackingBytes)return -1;
 *out={base+Ace6CpRanges[2].offset,base+Ace6CpRanges[3].offset,
  Ace6CpRanges[2].bytes,Ace6CpRanges[3].bytes,base+Ace6CpRanges[4].offset,Ace6CpRanges[4].bytes,
  base+Ace6CpRanges[5].offset,Ace6CpRanges[5].bytes};return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_release(int masters_quiesced)
{
 /* Called only by the context release callback after root clearing/TLBI and
  * stream detach. Executed profiles supply both CP and GMU/master stop
  * proofs. A configured power-up page is checked against the independent
  * read-derived commit image after the same quiescence proof. */
 if(a6cp_report.phase!=3||!masters_quiesced)return -1;
 __atomic_store_n(&a6cp_report.phase,1,__ATOMIC_RELEASE);
 if(a6cp_report.published){
  bool checked=false;
  if(a6cp_report.nop_armed){
   checked=a6cp_report.nop_stopped&&a6cp_report.execution_stopped&&a6cp_nop_gate&&
    !a6cp_backing.ownedData().acquireDeviceWrites(0,Ace6CpBackingBytes)&&
    !a6cp_nop_check.verify(*a6cp_nop_gate,a6cp_nop_rptr,a6cp_nop_scratch,a6cp_nop_mask,(int)a6cp_nop_idle);
   if(checked){a6cp_report.nop_checked=Ace6CpBackingBytes;
    checked=!a6cp_nop_gate->retire()&&!hakios_ace6_gpu_cp_release_commands(a6cp_nop_gate);}
  }else checked=a6cp_report.memwrite_armed?
   a6cp_backing.memWriteCheckAfterQuiescence(a6cp_report.memwrite_stopped&&a6cp_report.execution_stopped,masters_quiesced!=0,a6cp_report.coherence_armed!=0):
   a6cp_report.execution_armed?
   a6cp_backing.executionCheckAfterQuiescence(a6cp_report.execution_stopped!=0&&
    (!a6cp_report.secure_armed||a6cp_report.secure_completed),masters_quiesced!=0,a6cp_report.secure_armed!=0):
   a6cp_backing.coldCheckAfterQuiescence();
  if(!checked){(void)a6cp_backing.failedDevice();return a6cp_error(3);}
  if(a6cp_report.post_armed){
   if(!a6cp_report.post_committed){(void)a6cp_backing.failedDevice();return a6cp_error(7);}
   const auto *p=static_cast<const volatile uint8_t *>(a6cp_backing.data().mapping())+0x30000;
   for(unsigned n=0;n<4096;++n)if(p[n]!=a6cp_post_expected[n]){(void)a6cp_backing.failedDevice();return a6cp_error(8);}
   a6cp_report.post_retire_hash=a6cp_post_hash(p);a6cp_report.post_retired=1;
  }
  if(hakios_ace6_gpu_coherence_enabled()&&a6coh_release(masters_quiesced))return a6cp_error(4);
  if(a6cp_report.coherence_armed)a6cp_report.coherence_retired=1;
  if(a6cp_backing.finish(true,true))return a6cp_error(4);
 }else{
  if(hakios_ace6_gpu_coherence_enabled()&&a6coh_release(masters_quiesced))return a6cp_error(5);
  if(a6cp_backing.cancel())return a6cp_error(5);
 }
 a6cp_report.mutable_bytes=a6cp_report.memwrite_armed?(a6cp_report.coherence_armed?336u:16u):
  (a6cp_report.execution_armed?(a6cp_report.post_armed?8u:4104u):0);
 a6cp_report.immutable_checked=Ace6CpBackingBytes-a6cp_report.mutable_bytes;
 a6cp_report.checked=a6cp_report.immutable_checked;a6cp_report.released=1;a6cp_report.active=0;
 __atomic_store_n(&a6cp_report.phase,2,__ATOMIC_RELEASE);return 0;
}
/* Fixed NOP snapshots use the service's own expected image, not a user image. */
extern "C" int hakios_ace6_gpu_cp_memory_nop_begin(Ace6CpInitLease *lease,Ace6CpCommandDoorbell *gate,const Ace6CpNopProofs *proofs,int idle){
 if(!lease||!gate||!proofs||!proofs->owner||!proofs->masters_stopped||proofs->owner(proofs->cookie)!=1||idle!=1||
  a6cp_report.phase!=3||!a6cp_report.memwrite_armed||a6cp_report.memwrite_stopped||a6cp_report.coherence_armed||
  !a6cp_report.post_committed||a6cp_report.nop_armed||__atomic_load_n(&a6cp_closing,__ATOMIC_ACQUIRE))return -1;
 a6cp_nop_outer=*proofs;a6cp_nop_lease=lease;a6cp_nop_gate=gate;a6cp_nop_idle=(unsigned)idle;
 const Ace6CpNopProofs own={nullptr,a6cp_nop_owner,a6cp_nop_masters,a6cp_nop_initial};
 if(a6cp_nop_check.capture(lease,a6cp_backing.data().mapping(),Ace6CpBackingBytes,own)){
  (void)a6cp_backing.failedDevice();return a6cp_error(20);}
 a6cp_report.nop_armed=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_nop_stopped(unsigned rptr,unsigned scratch,unsigned mask,int idle){
 if(a6cp_report.phase!=3||!a6cp_report.nop_armed||a6cp_report.nop_stopped||!a6cp_nop_gate||!a6cp_nop_lease||
  a6cp_nop_owner(nullptr)!=1||!a6cp_nop_lease->stop_done||a6cp_nop_lease->command_phase!=2)return -1;
 const auto *p=static_cast<const volatile uint32_t *>(a6cp_backing.data().mapping());
 const unsigned fence=a6cp_nop_lease->command_goal_fence?a6cp_nop_lease->command_goal_fence:2;
 const unsigned target=Ace6CpStopWptr(a6cp_nop_lease);
 if(!Ace6CpValidStopTarget(a6cp_nop_lease->command_dynamic_goal,fence,target)||rptr!=target||scratch!=fence||mask||idle!=1||p[0x2c000/4]!=target||p[0x2c004/4]!=fence||
  p[0x2c008/4]>=8192||p[0x2c00c/4]!=Ace6CpCompletionShadow(fence)||p[0x34000/4]!=Ace6MemWriteValue||
  !a6cp_nop_gate->stoppedRing(p+0x24000/4,target,fence)){
  (void)a6cp_backing.failedDevice();return a6cp_error(21);}
 a6cp_nop_rptr=rptr;a6cp_nop_scratch=scratch;a6cp_nop_mask=mask;a6cp_nop_idle=(unsigned)idle;
 a6cp_report.memwrite_fence=fence;a6cp_report.memwrite_rptr=target;a6cp_report.memwrite_shadow=target;
 a6cp_report.memwrite_bv=p[0x2c008/4];a6cp_report.memwrite_scratch=Ace6MemWriteValue;
 a6cp_report.memwrite_stopped=1;a6cp_report.nop_stopped=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_execution_begin(void)
{
 if(a6cp_report.phase!=3||!a6cp_report.published||a6cp_report.execution_armed||
  __atomic_load_n(&a6cp_closing,__ATOMIC_ACQUIRE)||!a6cp_backing.check(true))return -1;
 a6cp_report.execution_armed=1;
 if(!a6cp_backing.armExecution()){
  (void)a6cp_backing.failedDevice();return a6cp_error(6);
 }return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_execution_stopped(int cp_completed,int bus_halted)
{
 if(a6cp_report.phase!=3||!a6cp_report.execution_armed||a6cp_report.execution_stopped||
  !cp_completed||!bus_halted||(a6cp_report.secure_armed&&!a6cp_report.secure_completed)||
  (a6cp_report.post_armed&&!a6cp_report.post_committed)||(a6cp_report.memwrite_armed&&!a6cp_report.memwrite_stopped))return -1;
 a6cp_report.execution_stopped=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_secure_begin(void)
{
 if(a6cp_report.phase!=3||!a6cp_report.execution_armed||a6cp_report.execution_stopped||a6cp_report.secure_armed||
  __atomic_load_n(&a6cp_closing,__ATOMIC_ACQUIRE))return -1;
 a6cp_report.secure_armed=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_secure_stopped(int exited,int bus_halted)
{
 if(a6cp_report.phase!=3||!a6cp_report.secure_armed||a6cp_report.secure_completed||!exited||!bus_halted)return -1;
 a6cp_report.secure_completed=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_post_begin(int secure_idle)
{
 if(!secure_idle||a6cp_report.phase!=3||!a6cp_report.secure_armed||a6cp_report.execution_stopped||
  a6cp_report.post_armed||__atomic_load_n(&a6cp_closing,__ATOMIC_ACQUIRE))return -1;
 a6cp_report.post_armed=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_post_commit(const void *image,unsigned bytes)
{
 if(!image||bytes!=4096||a6cp_report.phase!=3||!a6cp_report.post_armed||a6cp_report.post_committed||
  a6cp_report.execution_stopped||!a6cp_backing.data().mapping())return -1;
 const auto *want=static_cast<const uint8_t *>(image);
 const auto *p=static_cast<const volatile uint8_t *>(a6cp_backing.data().mapping())+0x30000;
 for(unsigned n=0;n<4096;++n){if(p[n]!=want[n])return a6cp_error(9);a6cp_report.post_checked=n+1;}
 memcpy(a6cp_post_expected,image,4096);a6cp_report.post_hash=a6cp_post_hash(p);a6cp_report.post_committed=1;return 0;
}
/* Unbound preparation API. No production command adapter calls these yet.
 * The eventual owner must retain fresh OOB and ZAP, serialize the transaction
 * and supply real completed-fence/idle/halt observations before retirement. */
extern "C" int hakios_ace6_gpu_cp_memory_memwrite_begin(int post_ready,int resident)
{
 if(!post_ready||!resident||a6cp_report.phase!=3||!a6cp_report.execution_armed||!a6cp_report.secure_armed||
  !a6cp_report.post_committed||a6cp_report.execution_stopped||a6cp_report.memwrite_armed||
  __atomic_load_n(&a6cp_closing,__ATOMIC_ACQUIRE)||!a6cp_backing.armMemWrite())return -1;
 a6cp_report.memwrite_armed=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_coherence_begin(void)
{
 if(a6cp_report.phase!=3||!a6cp_report.memwrite_armed||a6cp_report.execution_stopped||
  a6cp_report.coherence_armed||__atomic_load_n(&a6cp_closing,__ATOMIC_ACQUIRE)||!a6cp_backing.armCoherence())return -1;
 a6cp_report.coherence_armed=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_coherence_retired(int stopped)
{
 if(!stopped||a6cp_report.phase!=3||!a6cp_report.coherence_armed||a6cp_report.coherence_retired)return -1;
 a6cp_report.coherence_retired=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_coherence_stopped(unsigned fence,unsigned rptr,int idle,
 unsigned gx,unsigned client,unsigned arb,int mask_zero)
{
 if(a6cp_report.phase!=3||!a6cp_report.coherence_armed||!a6cp_report.memwrite_armed||
  a6cp_report.memwrite_stopped||a6coh_report.phase!=2||a6coh_read.phase!=3||
  a6coh_report.rounds!=8||a6coh_leaf.phase!=4)return -1;
 if(fence!=10||rptr!=3279||!idle||!mask_zero||gx==UINT32_MAX||client==UINT32_MAX||arb==UINT32_MAX||
  !(gx&1)||!(client&1)||!(arb&2)){(void)a6cp_backing.failedDevice();return a6cp_error(12);}
 const auto *p=static_cast<const volatile uint32_t *>(a6cp_backing.data().mapping());
 a6cp_report.memwrite_fence=p[0x2c004/4];a6cp_report.memwrite_scratch=p[0x34000/4];
 a6cp_report.memwrite_shadow=p[0x2c000/4];a6cp_report.memwrite_bv=p[0x2c008/4];a6cp_report.memwrite_rptr=rptr;
 if(a6cp_report.memwrite_fence!=10||a6cp_report.memwrite_scratch!=Ace6MemWriteValue||
  a6cp_report.memwrite_shadow!=3279||a6cp_report.memwrite_bv>=8192){
  (void)a6cp_backing.failedDevice();return a6cp_error(13);
 }
 a6cp_report.memwrite_stopped=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_memwrite_stopped(unsigned retired_fence,unsigned rptr,int idle,
 unsigned gx,unsigned client,unsigned arb,int mask_zero)
{
 if(a6cp_report.phase!=3||!a6cp_report.memwrite_armed||a6cp_report.memwrite_stopped)return -1;
 if(retired_fence!=1||rptr!=23||!idle||gx==UINT32_MAX||client==UINT32_MAX||arb==UINT32_MAX||
  !(gx&1)||!(client&1)||!(arb&2)||!mask_zero){(void)a6cp_backing.failedDevice();return a6cp_error(10);}
 const auto *p=static_cast<const volatile uint32_t *>(a6cp_backing.data().mapping());
 a6cp_report.memwrite_fence=p[0x2c004/4];a6cp_report.memwrite_scratch=p[0x34000/4];
 a6cp_report.memwrite_shadow=p[0x2c000/4];a6cp_report.memwrite_bv=p[0x2c008/4];a6cp_report.memwrite_rptr=rptr;
 if(a6cp_report.memwrite_fence!=1||a6cp_report.memwrite_scratch!=Ace6MemWriteValue||
  a6cp_report.memwrite_shadow!=23||a6cp_report.memwrite_bv>=8192){(void)a6cp_backing.failedDevice();return a6cp_error(11);}
 a6cp_report.memwrite_stopped=1;return 0;
}
