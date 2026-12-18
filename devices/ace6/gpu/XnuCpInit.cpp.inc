/* SPDX-License-Identifier: MIT */
#include "CpInitService.h"
#include "CpExecutionMemory.h"
#include "CpPostVerify.h"
#include "CpCommandDoorbell.h"
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
extern "C" int ace6_native_client_iokit_cp_scope_end(void);
#endif
static Ace6CpCommandDoorbell *a6ci_command_gate;
static A830Cp *a6ci_live_cp;
/* One diagnostic owner; no scheduler/publication service exists. hwInit's
 * ring remains unattached. The later owned configuration wrapper alone can
 * attach real backing and execute the explicitly selected fixed packets. */
static struct {
 const Ace6CpControlOps *ops;Ace6CpInitLease *lease;unsigned depth;
 const Ace6CpExecutionHooks *hooks;Ace6CpHwInitReport *report;const Ace6CpSetupView *view;
} a6ci_binding;
static uint32_t a6ci_post_image[1024];
static int a6ci_wr(void *,uint32_t r,uint32_t v)
{
 if(a6ci_binding.depth!=1)return -1;
 if(r==A8XX_CP_RB_WPTR&&a6ci_binding.lease->step==25)
  return a6ci_command_gate?a6ci_command_gate->write(r,v):Ace6CpInitBad(a6ci_binding.lease,31);
 if(r==A8XX_CP_RB_WPTR&&a6ci_binding.lease->step==24){
  auto *s=a6ci_binding.lease;const auto *h=a6ci_binding.hooks;
  if(!h||!h->coherence||!h->resident||!h->resident(h->cookie)||
   Ace6CoherenceCommandKick(&s->coherence,reinterpret_cast<const volatile uint32_t *>(a6ci_binding.view->ring),8192,v))
   return Ace6CpInitBad(s,30);
  const int rc=Ace6CpControlWrite(a6ci_binding.ops,s,r,v);
  if(Ace6CoherenceCommandKickResult(&s->coherence,rc))return Ace6CpInitBad(s,30);return 0;
 }
 if(r==A8XX_CP_RB_WPTR&&a6ci_binding.lease->step==23){
  auto *s=a6ci_binding.lease;const auto *h=a6ci_binding.hooks;
  if(!h||!h->resident||!h->resident(h->cookie)||Ace6MemWriteKick(&s->memwrite,
   reinterpret_cast<const volatile uint32_t *>(a6ci_binding.view->ring),8192,v))return Ace6CpInitBad(s,29);
  const int rc=Ace6CpControlWrite(a6ci_binding.ops,s,r,v);
  if(Ace6MemWriteKickResult(&s->memwrite,rc))return Ace6CpInitBad(s,29);return 0;
 }
 if(r==A8XX_CP_RB_WPTR){
  uint32_t expected[12]={};const bool secure=a6ci_binding.lease->step==21;
  const auto *h=a6ci_binding.hooks;
  if(!a6ci_binding.view||(secure?Ace6CpSecurePacket(expected):Ace6CpExecutionPacket(expected))||
   (secure&&(!h||!h->resident||!h->resident(h->cookie))))return Ace6CpInitBad(a6ci_binding.lease,19);
  const auto *p=reinterpret_cast<const volatile uint32_t *>(a6ci_binding.view->ring);
  for(unsigned n=0;n<(secure?12u:10u);++n)if(p[n]!=expected[n])return Ace6CpInitBad(a6ci_binding.lease,19);
 }
 return Ace6CpControlWrite(a6ci_binding.ops,a6ci_binding.lease,r,v);
}
static int a6ci_rd(void *,uint32_t r,uint32_t *v)
{return Ace6CpControlRead(a6ci_binding.ops,a6ci_binding.lease,r,v);}
static int a6ci_barrier(void *)
{return Ace6CpControlBarrier(a6ci_binding.ops,a6ci_binding.lease);}
static void a6ci_sleep(void *,uint32_t us)
{if(a6ci_binding.ops->delay(a6ci_binding.ops->cookie,us))(void)Ace6CpInitBad(a6ci_binding.lease,8);}
static uint64_t a6ci_now(void *){return a6ci_binding.ops->now(a6ci_binding.ops->cookie);}
static void a6ci_lock(void *){if(a6ci_binding.depth++)(void)Ace6CpInitBad(a6ci_binding.lease,9);}
static void a6ci_unlock(void *){if(a6ci_binding.depth!=1)(void)Ace6CpInitBad(a6ci_binding.lease,9);else --a6ci_binding.depth;}
extern "C" int hakios_ace6_gpu_cp_bind_commands(Ace6CpCommandDoorbell *gate,const Ace6CpCommandChecks *checks,NativeAdrenoRing *ring){
 if(!gate||!checks||!ring||a6ci_command_gate||!a6ci_binding.lease||!a6ci_binding.view||a6ci_binding.depth||
  !ring->attached()||ring->poisoned()||ring->writeIndex()!=23||ring->lastSubmitted()!=1||ring->completedFence()!=1||
  ring->ringIova()!=A830_GPU_VA_RING||ring->memptrsIova()!=A830_GPU_VA_MEMPTRS||
  ring->ringBytes()!=A830_GPU_VA_RING_BYTES||ring->memptrs()!=reinterpret_cast<const volatile uint32_t *>(a6ci_binding.view->memptrs))return -1;
 if(gate->begin(a6ci_binding.lease,a6ci_binding.ops,*checks,
  reinterpret_cast<const volatile uint32_t *>(a6ci_binding.view->ring),ring->memptrs()))return -1;
 a6ci_command_gate=gate;const NativeAdrenoRingLock lock={nullptr,a6ci_lock,a6ci_unlock};ring->setLock(&lock);return 0;
}
extern "C" int hakios_ace6_gpu_cp_release_commands(Ace6CpCommandDoorbell *gate){
 if(!gate||gate!=a6ci_command_gate||a6ci_binding.lease||!gate->retired())return -1;
 a6ci_command_gate=nullptr;return 0;
}
extern "C" int hakios_ace6_gpu_cp_hwinit(const Ace6CpControlOps *o,Ace6CpInitLease *s,Ace6CpHwInitReport *out)
{
 if(!o||!s||!out||!o->read||!o->write||!o->barrier||!o->now||!o->delay||
  s->phase!=1||s->step!=10||a6ci_binding.lease)return -1;
 a6ci_binding={o,s,0,nullptr,nullptr,nullptr};
 A830Cp cp;NativeAdrenoRing ring;
 const A830CpIo io={nullptr,a6ci_wr,a6ci_rd,a6ci_barrier,a6ci_sleep,a6ci_sleep,a6ci_now,a6ci_lock,a6ci_unlock};
 IOReturn rc=cp.attach(&io,&ring);
 auto c=A830HwInitDefaults();c.ubwc_mode=5;c.highest_bank_bit=16;c.min_access_length=32;c.llcc_scid=0;
 if(!rc)rc=cp.hwInit(c);
 const auto &f=cp.failure();*out={};out->rc=static_cast<uint32_t>(rc);out->step=f.step;out->reason=f.reason;
 out->reg_lo=(uint32_t)f.reg;out->reg_hi=(uint32_t)(f.reg>>32);out->value_lo=(uint32_t)f.value;out->value_hi=(uint32_t)(f.value>>32);
 out->expect_lo=(uint32_t)f.expect;out->expect_hi=(uint32_t)(f.expect>>32);out->hw_inits=cp.record().hw_inits;
 const unsigned depth=a6ci_binding.depth;a6ci_live_cp=nullptr;a6ci_binding={};
 return Ace6CpInitComplete(s,rc||depth);
}
static int a6ce_smmu(uint32_t off,uint32_t *v)
{
 auto *h=a6ci_binding.hooks;
 if(!h||!v||a6ci_binding.lease->phase!=1||a6ci_binding.lease->step!=20||
  !(off==0x80c||off==0xc0c||off==0x48||off==h->cb_base||off==h->cb_base+0x58||off==h->cb_base+0x2058))return -1;
 a6ci_binding.report->health_reads++;*v=UINT32_MAX;
 if(h->smmu_read(h->cookie,off,v)||*v==UINT32_MAX)return Ace6CpInitBad(a6ci_binding.lease,20);return 0;
}
static IOReturn a6ce_route(void *,uint32_t *value)
{
 uint32_t smr=0,enabled=0;
 if(a6ce_smmu(0x80c,&smr)||a6ce_smmu(0xc0c,value)||a6ce_smmu(a6ci_binding.hooks->cb_base,&enabled)||
  smr!=0x80000001||(*value&0x030303ff)!=0x300||!(enabled&1))return kIOReturnNotReady;
 a6ci_binding.report->route=*value;return kIOReturnSuccess;
}
static void a6ce_sticky(void *)
{
 auto *r=a6ci_binding.report;const uint32_t b=a6ci_binding.hooks->cb_base;
 if(a6ce_smmu(0x48,&r->sticky_gfsr)||a6ce_smmu(b+0x58,&r->sticky_cb0)||a6ce_smmu(b+0x2058,&r->sticky_cb2))
  (void)Ace6CpInitBad(a6ci_binding.lease,21);
 /* Read only. Never clear inherited fault status. */
}
static int a6ce_global(void *,uint32_t *v){return a6ce_smmu(0x48,v);}
static int a6ce_gmu(void *)
{
 auto *r=a6ci_binding.report;
 if(a6ci_rd(nullptr,A8XX_GMUCX_GMU2HOST_INTR_INFO,&r->gmu_info)||
  a6ci_rd(nullptr,A8XX_GMUCX_CM3_FW_INIT_RESULT,&r->gmu_init))return -1;
 return (r->gmu_info&A830_GMU2HOST_CM3_FAULT)||(r->gmu_init&A830_GMU_FW_INIT_NMI_MASK);
}
static int a6ce_fence(void *,int clear,uint32_t *v)
{return clear?-1:a6ci_rd(nullptr,A8XX_GMUAO_AHB_FENCE_STATUS,v);}
static int a6mw_poll_idle(void *)
{
 if(a6ci_binding.ops->delay(a6ci_binding.ops->cookie,1000)){
  (void)Ace6MemWriteBad(&a6ci_binding.lease->memwrite,7);return Ace6CpInitBad(a6ci_binding.lease,29);
 }return 0;
}
#include "XnuCoherenceCommands.cpp.inc"
static int a6ci_configure(const Ace6CpControlOps *o,Ace6CpInitLease *s,const Ace6CpSetupView *v,const Ace6CpExecutionHooks *h,Ace6CpHwInitReport *out,const Ace6CpFixedNopHooks *fixed=nullptr)
{
 if(!o||!s||!v||!out||!o->read||!o->write||!o->barrier||!o->now||!o->delay||a6ci_binding.lease||a6ci_command_gate)return -1;
 if(fixed&&(!h||!h->authenticate||!h->resident||!h->shutdown||h->post_config!=1||h->memwrite!=1||h->coherence||!fixed->run||!fixed->stopped))return -1;
 if(!v->ring||!v->memptrs||((v->ring|v->memptrs)&16383)||
  v->ring_bytes!=A830_GPU_VA_RING_BYTES||v->memptrs_bytes!=A830_GPU_VA_KERNEL_PAGE_BYTES||
  v->ring>UINTPTR_MAX-v->ring_bytes||v->memptrs>UINTPTR_MAX-v->memptrs_bytes||
  !(v->ring+v->ring_bytes<=v->memptrs||v->memptrs+v->memptrs_bytes<=v->ring))return Ace6CpInitBad(s,15);
 if(Ace6CpSetupBegin(s))return -1;
 if(h&&(!h->smmu_read||h->cb_base<0x2000||h->cb_base>0x30000||(h->cb_base&(h->cb_base-1))))return Ace6CpInitBad(s,22);
 if(h&&((h->authenticate!=nullptr)+(h->resident!=nullptr)+(h->shutdown!=nullptr)!=0)&&
  (!h->authenticate||!h->resident||!h->shutdown))return Ace6CpInitBad(s,24);
 if(h&&(h->post_config>1||(h->post_config&&(!h->authenticate||!v->pwrup||(v->pwrup&16383)||
  v->pwrup_bytes!=4096||v->pwrup>UINTPTR_MAX-4096||
  !(v->pwrup+4096<=v->ring||v->ring+v->ring_bytes<=v->pwrup)||
  !(v->pwrup+4096<=v->memptrs||v->memptrs+v->memptrs_bytes<=v->pwrup)))))return Ace6CpInitBad(s,28);
 if(h&&(h->memwrite>1||(h->memwrite&&(!h->post_config||!v->scratch||v->scratch_bytes!=4096||
  (v->scratch&16383)||v->scratch>UINTPTR_MAX-4096||v->scratch!=v->pwrup+16384))))return Ace6CpInitBad(s,29);
 if(h&&(h->coherence>1||(h->coherence&&(!h->memwrite||!hakios_ace6_gpu_coherence_enabled()))))
  return Ace6CpInitBad(s,30);
 a6ci_binding={o,s,0,h,out,v};
 NativeAdrenoRing ring;A830Cp cp;
 const NativeAdrenoRingIo rio={nullptr,a6ci_wr,a6ci_rd,a6ci_barrier,nullptr,h?a6ce_fence:nullptr,a6ci_sleep};
 const NativeAdrenoRingCache cache={};
 IOReturn rc=ring.attach(&rio,&cache,reinterpret_cast<void *>(v->ring),v->ring_bytes,A830_GPU_VA_RING,
  reinterpret_cast<void *>(v->memptrs),v->memptrs_bytes,A830_GPU_VA_MEMPTRS);
 const A830CpIo io={nullptr,a6ci_wr,a6ci_rd,a6ci_barrier,a6ci_sleep,a6ci_sleep,a6ci_now,a6ci_lock,a6ci_unlock};
 const A830CpSmmu smmu={nullptr,a6ce_route,a6ce_sticky};
 if(!rc)rc=cp.attach(&io,&ring,h?&smmu:nullptr);
 if(!rc)a6ci_live_cp=&cp;
 /* These pinned methods do not acquire the aperture hook themselves.
  * The single diagnostic owner holds it across the entire configuration. */
 if(!rc){
  a6ci_lock(nullptr);rc=cp.loadMicrocode(A830_GPU_VA_SQE,A830_GPU_VA_AQE);
  if(Ace6CpMicrocodeComplete(s,rc))rc=kIOReturnIOError;
  if(!rc){rc=cp.startRing(A830_GPU_VA_RING,A830_GPU_VA_RING_BYTES,A830_GPU_VA_MEMPTRS);
   if(Ace6CpRingComplete(s,rc))rc=kIOReturnIOError;}
  a6ci_unlock(nullptr);
 }
 if(!rc&&h){
  if(Ace6CpExecutionBegin(s)||hakios_ace6_gpu_cp_memory_execution_begin())rc=kIOReturnNotReady;
  if(!rc){
   const A830CpHealth health={nullptr,a6ce_global,a6ce_gmu};cp.setHealth(&health);
   a6ci_lock(nullptr);rc=cp.startCp(A830_GPU_VA_PWRUP,&out->target);a6ci_unlock(nullptr);
   out->exec_rc=static_cast<uint32_t>(rc);out->cp_starts=cp.record().cp_starts;
   out->shadow=ring.memptrs()[0];out->bv_shadow=ring.memptrs()[2];out->idle_us=cp.record().idle_us;
   out->sgfsr_before=cp.record().sgfsr_before;out->sgfsr_after=cp.record().sgfsr_after;
   if(Ace6CpExecutionComplete(s,rc,out->cp_starts,ring.submissions(),out->target,out->shadow))rc=kIOReturnIOError;
   if(!rc&&h->authenticate){
    if(h->authenticate(h->cookie))rc=Ace6CpInitBad(s,24);
    else{out->zap_authenticated=1;out->zap_resident_seen=h->resident(h->cookie)?1:0;
     if(Ace6CpSecureBegin(s,out->zap_resident_seen)||hakios_ace6_gpu_cp_memory_secure_begin())rc=Ace6CpInitBad(s,24);
     if(!rc){
      a6ci_lock(nullptr);rc=cp.exitSecure(200000);a6ci_unlock(nullptr);
      out->secure_rc=static_cast<uint32_t>(rc);out->secure_exits=cp.record().secure_exits;
      out->secure_target=ring.writeIndex();out->secure_shadow=ring.memptrs()[0];out->secure_bv_shadow=ring.memptrs()[2];out->secure_idle_us=cp.record().idle_us;
      if(Ace6CpSecureComplete(s,rc,out->secure_exits,ring.submissions(),out->secure_target,out->secure_shadow))rc=kIOReturnIOError;
     }
    }
   }
   if(!rc&&h->post_config){
    if(Ace6CpPostBegin(s,h->resident(h->cookie))||hakios_ace6_gpu_cp_memory_post_begin(s->secure_done))rc=Ace6CpInitBad(s,28);
    if(!rc)rc=cp.programGmemProtect();
    if(!rc){a6ci_lock(nullptr);rc=Ace6CpPostVerifyGmem(&io,&s->post.gmem);a6ci_unlock(nullptr);}
    if(!rc)rc=cp.patchPwrup(reinterpret_cast<void *>(v->pwrup));
    if(!rc&&Ace6CpPostExpected(&s->post,a6ci_post_image))rc=kIOReturnIOError;
    if(!rc){
     const auto *actual=reinterpret_cast<const volatile uint8_t *>(v->pwrup);
     const auto *want=reinterpret_cast<const uint8_t *>(a6ci_post_image);
     for(unsigned n=0;n<4096;++n){if(actual[n]!=want[n]){rc=kIOReturnIOError;break;}s->post.checked=n+1;}
     s->post.page_hash=Ace6CpPostHash(want,4096);
    }
    if(!rc)rc=hakios_ace6_gpu_cp_memory_post_commit(a6ci_post_image,4096);
    if(Ace6CpPostComplete(s,rc))rc=kIOReturnIOError;
   }
   if(!rc&&h->memwrite){
    if(Ace6MemWriteBegin(&s->memwrite,s->post.done,h->resident(h->cookie),1)||
     hakios_ace6_gpu_cp_memory_memwrite_begin(s->post.done,1))rc=Ace6CpInitBad(s,29);
    if(!rc){
     s->step=23;uint32_t expected[23]={};(void)Ace6MemWriteExpected(expected);
     a6ci_lock(nullptr);rc=ring.submit(expected+12,4,&out->mw_seq);a6ci_unlock(nullptr);
     if(Ace6MemWriteSubmitted(&s->memwrite,rc,out->mw_seq,ring.submissions(),ring.writeIndex()))rc=Ace6CpInitBad(s,29);
    }
    if(!rc){
     const NativeAdrenoRingClock clock={nullptr,a6ci_now,a6mw_poll_idle};
     const auto waited=ring.wait(out->mw_seq,&clock,100000,&out->mw_observed);
     out->mw_retired_fence=ring.completedFence();
     if(waited!=NativeAdrenoRingFenceComplete)rc=Ace6CpInitBad(s,29);
    }
    if(!rc){
     a6ci_lock(nullptr);rc=cp.waitIdle(100000);a6ci_unlock(nullptr);
     out->mw_idle=rc?0:1;out->mw_shadow=ring.memptrs()[0];out->mw_bv=ring.memptrs()[2];
     out->mw_scratch=*reinterpret_cast<const volatile uint32_t *>(v->scratch);
     if(!rc&&(a6ci_rd(nullptr,A8XX_RBBM_INT_0_MASK,&s->mw_irq_mask)||
      a6ci_rd(nullptr,A8XX_CP_SCRATCH_GLOBAL(2),&s->mw_scratch_reg)))rc=kIOReturnIOError;
     if(!rc&&(s->mw_irq_mask||s->mw_scratch_reg!=1||Ace6MemWriteCompleted(&s->memwrite,1,
      out->mw_retired_fence,out->mw_observed,s->mw_rptr,out->mw_shadow,out->mw_bv,out->mw_scratch)))rc=kIOReturnIOError;
     if(!rc)s->step=30;
    }
    out->mw_rc=static_cast<uint32_t>(rc);
    if(rc){(void)Ace6MemWriteBad(&s->memwrite,9);(void)Ace6CpInitBad(s,29);}
   }
   if(!rc&&h->coherence)rc=a6coh_commands(ring,cp,s,v,h);
   if(!rc&&fixed){
    if(fixed->run(fixed->cookie,&ring,s,v))rc=Ace6CpInitBad(s,32);
    const unsigned goal_fence=s->command_goal_fence?s->command_goal_fence:2;
    const unsigned goal_wptr=Ace6CpStopWptr(s);
    if(!Ace6CpValidStopTarget(s->command_dynamic_goal,goal_fence,goal_wptr))rc=Ace6CpInitBad(s,32);
    if(!rc&&(!a6ci_command_gate||s->command_phase!=1||!s->command_drained||s->step!=30||
     ring.lastSubmitted()!=goal_fence||ring.writeIndex()!=goal_wptr))rc=Ace6CpInitBad(s,32);
    if(!rc){uint32_t observed=0;const NativeAdrenoRingClock clock={nullptr,a6ci_now,nullptr};
     if(ring.wait(goal_fence,&clock,0,&observed)!=NativeAdrenoRingFenceComplete||observed!=goal_fence)rc=Ace6CpInitBad(s,32);
     out->nop_fence=observed;out->nop_wptr=ring.writeIndex();}
    if(!rc){a6ci_lock(nullptr);rc=cp.waitIdle(100000);
     if(!rc&&(a6ci_rd(nullptr,A8XX_CP_RB_RPTR,&out->nop_rptr)||a6ci_rd(nullptr,A8XX_CP_SCRATCH_GLOBAL(2),&out->nop_scratch)||a6ci_rd(nullptr,A8XX_RBBM_INT_0_MASK,&out->nop_mask)))rc=kIOReturnIOError;
     a6ci_unlock(nullptr);out->nop_idle=rc?0:1;
     if(rc||out->nop_rptr!=goal_wptr||out->nop_scratch!=goal_fence||out->nop_mask)rc=Ace6CpInitBad(s,32);}
   }
   if(!rc)rc=Ace6CpInitStop(o,s);
   if(!rc&&fixed&&(fixed->stopped(fixed->cookie,s,out)||s->command_phase!=2))rc=Ace6CpInitBad(s,33);
   if(!rc&&h->memwrite){
    if(Ace6MemWriteStopped(&s->memwrite,out->mw_idle,s->stop_done,s->gx_ack,s->client_ack,s->arb_ack,s->mw_irq_mask==0))
     rc=Ace6CpInitBad(s,29);
    if(!rc&&h->coherence){
     if(hakios_ace6_gpu_coherence_leaf_remove(s->stop_done)||
      Ace6CoherenceCommandsStopped(&s->coherence,s->stop_done,s->gx_ack,s->client_ack,s->arb_ack,1)||
      hakios_ace6_gpu_cp_memory_coherence_stopped(s->coherence.sample[8].retired,s->coherence.rptr,
       s->coherence.sample[8].idle,s->gx_ack,s->client_ack,s->arb_ack,s->coherence.mask==0))rc=Ace6CpInitBad(s,30);
    }else if(!fixed&&!rc&&hakios_ace6_gpu_cp_memory_memwrite_stopped(out->mw_retired_fence,s->mw_rptr,out->mw_idle,
      s->gx_ack,s->client_ack,s->arb_ack,s->mw_irq_mask==0))rc=Ace6CpInitBad(s,29);
   }
   if(!rc&&h->authenticate)rc=hakios_ace6_gpu_cp_memory_secure_stopped(s->secure_done,s->stop_done);
   if(!rc)rc=hakios_ace6_gpu_cp_memory_execution_stopped(s->exec_done,s->stop_done);
  }
 }
 const auto &f=cp.failure();
 out->setup_rc=static_cast<uint32_t>(rc);out->microcode_done=s->microcode_done;out->ring_done=s->ring_done;
 out->rptr=cp.record().rptr_at_start;out->wptr=cp.record().wptr_at_start;
 if(rc){out->step=f.step;out->reason=f.reason;out->reg_lo=(uint32_t)f.reg;out->reg_hi=(uint32_t)(f.reg>>32);
  out->value_lo=(uint32_t)f.value;out->value_hi=(uint32_t)(f.value>>32);out->expect_lo=(uint32_t)f.expect;out->expect_hi=(uint32_t)(f.expect>>32);}
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
 if(fixed&&ace6_native_client_iokit_cp_scope_end()&&!rc){rc=Ace6CpInitBad(s,34);out->setup_rc=(uint32_t)rc;}
#endif
 if(!rc){rc=ring.detach();if(!rc)out->ring_detached=1;else out->setup_rc=static_cast<uint32_t>(rc);}
 if(!rc&&h&&h->authenticate){
  rc=h->shutdown(h->cookie,s->stop_done&&s->secure_done);
  if(!rc)out->zap_shutdown=1;else{out->setup_rc=static_cast<uint32_t>(rc);(void)Ace6CpInitBad(s,25);}
 }
 const unsigned depth=a6ci_binding.depth;a6ci_live_cp=nullptr;a6ci_binding={};
 return rc||depth||!s->ring_done||!out->ring_detached?Ace6CpInitBad(s,16):0;
}
extern "C" int hakios_ace6_gpu_cp_setup(const Ace6CpControlOps *o,Ace6CpInitLease *s,const Ace6CpSetupView *v,Ace6CpHwInitReport *out)
{return a6ci_configure(o,s,v,nullptr,out);}
extern "C" int hakios_ace6_gpu_cp_execute(const Ace6CpControlOps *o,Ace6CpInitLease *s,const Ace6CpSetupView *v,const Ace6CpExecutionHooks *h,Ace6CpHwInitReport *out)
{return h?a6ci_configure(o,s,v,h,out):-1;}
extern "C" int hakios_ace6_gpu_cp_execute_fixed_nop(const Ace6CpControlOps *o,Ace6CpInitLease *s,const Ace6CpSetupView *v,const Ace6CpExecutionHooks *h,const Ace6CpFixedNopHooks *fixed,Ace6CpHwInitReport *out)
{return h&&fixed?a6ci_configure(o,s,v,h,out,fixed):-1;}

extern "C" int hakios_ace6_gpu_cp_commands_idle(void){if(!a6ci_live_cp||!a6ci_binding.lease||a6ci_binding.depth||a6ci_binding.lease->phase!=1||a6ci_binding.lease->step!=25)return 0;a6ci_lock(nullptr);const auto result=a6ci_live_cp->waitIdle(100000);a6ci_unlock(nullptr);return result==kIOReturnSuccess?1:0;}
