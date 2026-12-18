/* SPDX-License-Identifier: MIT */
#include "CoherenceDiagnostics.h"
static Ace6IoWindow a6ci_gpu_window;
static Ace6CpHwInitReport a6ci_report;
static unsigned a6ci_bad;
static unsigned a6ci_setup_requested;
static unsigned a6ci_execution_requested;
static unsigned a6ci_secure_requested;
static unsigned a6ci_post_requested;
static unsigned a6ci_memwrite_requested;
static unsigned a6ci_coherence_requested;
static int a6ce_context_read(void *,uint32_t,uint32_t *);
static uint32_t a6ce_context_base(void);
static uintptr_t a6ci_address(uint32_t reg)
{
 if(reg<0x10000&&a6ci_gpu_window.active)return a6ci_gpu_window.address+4u*reg;
 if(reg>=0x1b400&&reg<0x27c00)return a6gb_address(0x3d00000u+4u*reg);
 return 0;
}
static int a6ci_admitted(void)
{return a6gc_thread(NULL)&&ace6_gx_lease.phase==1&&ace6_gx_lease.step==16&&
 ace6_gx_lease.hold_oob&&ace6_gx_lease.held_oob&&!ace6_gx_lease.request_cleared&&
 ace6_gmu_boot.protocol_done&&ace6_context_lease.enabled==3&&ace6_stream_lease.routed==7&&
 (hakios_ace6_gpu_cp_memory_active()==2||hakios_ace6_gpu_cp_memory_active()==4);}
#ifndef ACE6_GPU_CP_INIT_HOST
static int a6ci_raw_read(void *p,uint32_t r,uint32_t *v)
{
 (void)p;uintptr_t at=a6ci_address(r);
 if(!v||!at||!a6ci_admitted()||!Ace6CpInitReadAllowed(&ace6_cp_init,r)){a6ci_bad++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("ldr %w0, [%1]":"=&r"(*v):"r"(at):"memory");
 __asm__ volatile("dsb sy":::"memory");return 0;
}
static int a6ci_raw_write(void *p,uint32_t r,uint32_t v)
{
 (void)p;uintptr_t at=a6ci_address(r);
 if(!at||!a6ci_admitted()||!Ace6CpInitWriteAllowed(&ace6_cp_init,r,v)){a6ci_bad++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("str %w0, [%1]":"+r"(v):"r"(at):"memory");
 __asm__ volatile("dsb sy":::"memory");return 0;
}
static int a6ci_raw_barrier(void *p){(void)p;if(!a6ci_admitted())return -1;__asm__ volatile("dsb sy":::"memory");return 0;}
#endif
static const Ace6CpControlOps a6ci_ops={NULL,a6ci_raw_read,a6ci_raw_write,a6ci_raw_barrier,a6sec_now,a6gc_delay_us};
static int a6ci_work_with_fixed(const Ace6CpFixedNopHooks *fixed)
{
 if(!a6ci_admitted()||Ace6CpInitBegin(&ace6_cp_init,1))return -1;
 if(!Ace6IoWindowOpen(&a6ci_gpu_window,&a6gc_map_ops,0x3d00000,0x40000,PAGE_SIZE))return Ace6CpInitBad(&ace6_cp_init,10);
 if(hakios_ace6_gpu_cp_hwinit(&a6ci_ops,&ace6_cp_init,&a6ci_report))return -1;
 if(a6ci_setup_requested){
  Ace6CpSetupView v={};
  if(hakios_ace6_gpu_cp_memory_setup_view(&v))return Ace6CpInitBad(&ace6_cp_init,17);
  if(a6ci_execution_requested){
   const Ace6CpExecutionHooks h={NULL,a6ce_context_base(),a6ce_context_read,
    a6ci_secure_requested?a6zap_resident_start:NULL,a6ci_secure_requested?a6zap_resident_check:NULL,a6ci_secure_requested?a6zap_resident_stop:NULL,a6ci_post_requested,a6ci_memwrite_requested,a6ci_coherence_requested};
   if(fixed?hakios_ace6_gpu_cp_execute_fixed_nop(&a6ci_ops,&ace6_cp_init,&v,&h,fixed,&a6ci_report):
    hakios_ace6_gpu_cp_execute(&a6ci_ops,&ace6_cp_init,&v,&h,&a6ci_report))return -1;
  }else if(hakios_ace6_gpu_cp_setup(&a6ci_ops,&ace6_cp_init,&v,&a6ci_report))return -1;
 }
 if(!ace6_cp_init.stop_done&&Ace6CpInitStop(&a6ci_ops,&ace6_cp_init))return -1;
 if(!Ace6IoWindowClose(&a6ci_gpu_window,&a6gc_map_ops,a6ci_gpu_window.address,0x40000))return Ace6CpInitBad(&ace6_cp_init,11);
 if(Ace6GxReleaseHeldOob(&a6gx_ops,&ace6_gx_lease,ace6_cp_init.stop_done))return Ace6CpInitBad(&ace6_cp_init,12);
 return Ace6CpInitFinish(&ace6_cp_init,!a6ci_gpu_window.active,ace6_gx_lease.request_cleared&&!ace6_gx_lease.held_oob);
}
static int a6ci_work(void){return a6ci_work_with_fixed(NULL);}
int hakios_ace6_gpu_cp_work_fixed_nop(const Ace6CpFixedNopHooks *fixed){
 if(!fixed||!a6ci_setup_requested||!a6ci_execution_requested||!a6ci_secure_requested||
  !a6ci_post_requested||!a6ci_memwrite_requested||a6ci_coherence_requested)return -1;
 return a6ci_work_with_fixed(fixed);
}
static int a6mw_retire(int cleared)
{
 if(!a6ci_memwrite_requested)return 0;
 const Ace6CpMemoryReport *m=hakios_ace6_gpu_cp_memory_report();
 if(!cleared||m->phase!=2||!m->released||m->active||
  m->immutable_checked!=(a6ci_coherence_requested?229040u:229360u)||
  m->mutable_bytes!=(a6ci_coherence_requested?336u:16u)||!m->post_retired)return Ace6CpInitBad(&ace6_cp_init,29);
 if(a6ci_coherence_requested){
  const Ace6CoherenceReport *r=hakios_ace6_gpu_coherence_report();
  if(!m->coherence_retired||r->phase!=4||r->active||r->padding_checked!=24576||
   !hakios_ace6_gpu_coherence_can_return()||Ace6CoherenceCommandsRetired(&ace6_cp_init.coherence,1,1,1))
   return Ace6CpInitBad(&ace6_cp_init,30);
 }
 return Ace6MemWriteRetired(&ace6_cp_init.memwrite,1,1,1)?Ace6CpInitBad(&ace6_cp_init,29):0;
}
static void a6coh_report_log(void)
{
 if(!a6ci_coherence_requested)return;
 const Ace6CoherenceReport *r=hakios_ace6_gpu_coherence_report();
 const Ace6CpMemoryReport *m=hakios_ace6_gpu_cp_memory_report();
 const Ace6CoherenceCommands *s=&ace6_cp_init.coherence;
 for(unsigned page=111;page<=158;++page){uint32_t v[4]={0};
  if(Ace6CoherenceDiagnosticWords(page,r,s,m,v))
   hakios_tl("ace6-coh: page=%u a=%x b=%x c=%x d=%x\n",page,v[0],v[1],v[2],v[3]);
 }
 const int pass=Ace6CoherenceCommandsCanReturn(s)&&s->phase==4&&s->done==9&&
  r->phase==4&&!r->code&&!r->active&&r->padding_checked==24576&&m->coherence_retired&&
  m->phase==2&&!m->active&&m->immutable_checked==229040&&m->mutable_bytes==336&&
  hakios_ace6_gpu_coherence_can_return();
 hakios_tl("ACE6 COHERENCE READ %s; V4 and eight V9a rounds; no rendering.\n",pass?"PASS":"BLOCKED");
}
static void a6ci_report_log(void)
{
 const Ace6CpInitLease *s=&ace6_cp_init;
 if(a6ci_memwrite_requested){
  const Ace6CpHwInitReport *r=&a6ci_report;
  hakios_tl("ace6-memwrite: phase=%u code=%u kicks=%u submitted=%u completed=%u stopped=%u retired=%u\n",s->memwrite.phase,s->memwrite.code,s->memwrite.kicks,s->memwrite.submitted,s->memwrite.completed,s->memwrite.stopped,s->memwrite.retired);
  hakios_tl("ace6-memwrite: rc=%x fence=%u observed=%u retired-fence=%u scratch=%x\n",r->mw_rc,r->mw_seq,r->mw_observed,r->mw_retired_fence,r->mw_scratch);
  hakios_tl("ace6-memwrite: rptr=%u shadow=%u bv=%u mask=%x scratch-reg=%x idle=%u\n",s->mw_rptr,r->mw_shadow,r->mw_bv,s->mw_irq_mask,s->mw_scratch_reg,r->mw_idle);
  const Ace6CpMemoryReport *c=hakios_ace6_gpu_cp_memory_report();
  hakios_tl("ace6-memwrite: memory=%u phase=%u active=%u immutable=%u mutable=%u post=%u\n",s->memwrite.retired,c->phase,c->active,c->immutable_checked,c->mutable_bytes,c->post_retired);
 }
 hakios_tl("ace6-cpinit: phase=%u step=%u code=%u index=%u initialized=%u stopped=%u denied=%u quarantine=%u\n",s->phase,s->step,s->code,s->init_index,s->init_done,s->stop_done,s->denied+a6ci_bad,s->quarantines);
 hakios_tl("ace6-cpinit: rc=%x failure-step=%x reason=%u reg=%x:%x value=%x:%x expect=%x:%x hw-inits=%u\n",a6ci_report.rc,a6ci_report.step,a6ci_report.reason,a6ci_report.reg_hi,a6ci_report.reg_lo,a6ci_report.value_hi,a6ci_report.value_lo,a6ci_report.expect_hi,a6ci_report.expect_lo,a6ci_report.hw_inits);
 hakios_tl("ace6-cpinit: reads=%u writes=%u barriers=%u polls=%u sqe=%x gx-ack=%x client-ack=%x arb-ack=%x aperture=%x\n",s->reads,s->writes,s->barriers,s->polls,s->sqe_after,s->gx_ack,s->client_ack,s->arb_ack,s->aperture_after);
 hakios_tl("ace6-cpinit: maps=%u/%u active=%u errors=%u held-oob=%u cleared=%u\n",a6ci_gpu_window.maps,a6ci_gpu_window.releases,a6ci_gpu_window.active,a6ci_gpu_window.errors,ace6_gx_lease.held_oob,ace6_gx_lease.request_cleared);
 const int pass=s->phase==2&&s->step==60&&!s->code&&s->init_index==Ace6CpInitWordCount&&s->init_done&&s->stop_done&&!s->denied&&!s->quarantines&&!a6ci_bad&&!a6ci_report.rc&&a6ci_report.hw_inits==1&&a6ci_gpu_window.maps==1&&a6ci_gpu_window.releases==1&&!a6ci_gpu_window.active&&!a6ci_gpu_window.errors&&!ace6_gx_lease.held_oob&&ace6_gx_lease.request_cleared;
 if(!a6ci_execution_requested)hakios_tl("ACE6 CP INIT %s; registers initialized and halted; no SQE start or command submitted.\n",pass?"PASS":"BLOCKED");
 if(a6ci_setup_requested){
  hakios_tl("ace6-cpsetup: required=%u index=%u microcode=%u ring=%u rc=%x detached=%u rptr=%x wptr=%x\n",s->setup_required,s->setup_index,s->microcode_done,s->ring_done,a6ci_report.setup_rc,a6ci_report.ring_detached,a6ci_report.rptr,a6ci_report.wptr);
  if(!a6ci_execution_requested)hakios_tl("ACE6 CP SETUP %s; microcode and ring configured; no SQE start or command submitted.\n",
   pass&&s->setup_required&&s->setup_index==11&&s->microcode_done&&s->ring_done&&!a6ci_report.setup_rc&&a6ci_report.ring_detached?"PASS":"BLOCKED");
 }
 if(a6ci_execution_requested){
  const Ace6CpHwInitReport *r=&a6ci_report;
  hakios_tl("ace6-cpexec: required=%u sqe-writes=%u wptr-writes=%u completed=%u rc=%x starts=%u target=%u shadow=%u\n",s->exec_required,s->exec_sqe_writes,s->exec_wptr_writes,s->exec_done,r->exec_rc,r->cp_starts,r->target,r->shadow);
  hakios_tl("ace6-cpexec: sqe=%x rptr=%x bv=%x bv-shadow=%x rbbm=%x irq=%x global=%x cx=%x fence=%x\n",s->exec_sqe,s->exec_rptr,s->exec_bv,r->bv_shadow,s->exec_rbbm,s->exec_irq,s->exec_global,s->exec_cx,s->exec_fence);
  hakios_tl("ace6-cpexec: route=%x sgfsr-before=%x after=%x sticky=%x cb0=%x cb2=%x health-reads=%u\n",r->route,r->sgfsr_before,r->sgfsr_after,r->sticky_gfsr,r->sticky_cb0,r->sticky_cb2,r->health_reads);
  hakios_tl("ace6-cpexec: idle-us=%u gmu-info=%x gmu-init=%x detached=%u\n",r->idle_us,r->gmu_info,r->gmu_init,r->ring_detached);
  if(!a6ci_secure_requested)hakios_tl("ACE6 CP ME INIT %s; one command consumed and CP halted; no secure exit or rendering.\n",pass&&s->exec_done&&r->cp_starts==1&&r->target==10&&r->shadow==10&&r->ring_detached?"PASS":"BLOCKED");
  if(a6ci_secure_requested){
   hakios_tl("ace6-cpsecure: required=%u wptr-writes=%u completed=%u rc=%x exits=%u target=%u shadow=%u\n",s->secure_required,s->secure_wptr_writes,s->secure_done,r->secure_rc,r->secure_exits,r->secure_target,r->secure_shadow);
   hakios_tl("ace6-cpsecure: rptr=%x bv=%x bv-shadow=%x rbbm=%x irq=%x global=%x cx=%x fence=%x\n",s->secure_rptr,s->secure_bv,r->secure_bv_shadow,s->secure_rbbm,s->secure_irq,s->secure_global,s->secure_cx,s->secure_fence);
   hakios_tl("ace6-cpsecure: idle-us=%u authenticated=%u resident=%u shutdown=%u detached=%u\n",r->secure_idle_us,r->zap_authenticated,r->zap_resident_seen,r->zap_shutdown,r->ring_detached);
   hakios_tl("ACE6 CP SECURE EXIT %s; command consumed and CP halted; ZAP shut down; no rendering.\n",pass&&s->secure_done&&r->secure_exits==1&&r->secure_target==12&&r->secure_shadow==12&&r->zap_authenticated&&r->zap_resident_seen&&r->zap_shutdown&&r->ring_detached?"PASS":"BLOCKED");
  }
  if(a6ci_post_requested){
   const Ace6CpPostState *p=&s->post;
   hakios_tl("ace6-cppost: required=%u completed=%u index=%u samples=%u aperture=%x gmem=%x\n",p->required,p->done,p->index,p->samples,p->aperture,p->gmem);
   hakios_tl("ace6-cppost: reads=%u writes=%u barriers=%u all-ones=%u\n",p->reads,p->writes,p->barriers,p->all_ones);
   hakios_tl("ace6-cppost: checked=%u hash=%x image=%u padding=%u\n",p->checked,p->page_hash,Ace6CpPostImageBytes,4096-Ace6CpPostImageBytes);
   hakios_tl("ACE6 CP POST CONFIG %s; GMEM read back and power-up page verified; no HWCG or rendering.\n",pass&&p->done&&p->index==Ace6CpPostOpCount&&p->samples==Ace6CpPostSampleCount&&p->gmem==0x0c000000&&p->checked==4096?"PASS":"BLOCKED");
  }
 }
}
