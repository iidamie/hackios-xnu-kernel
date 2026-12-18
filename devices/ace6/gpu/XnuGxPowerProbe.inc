/* SPDX-License-Identifier: MIT */
extern int hakios_ace6_gpu_gx_rails_retain(void);
static unsigned a6gx_denied,a6gx_halt_held;
static int a6gx_ready(void *p)
{
 (void)p;const Ace6HfiReport *h=hakios_ace6_gpu_hfi_report();
 return a6gc_thread(NULL)&&ace6_gmu_boot.phase==1&&ace6_gmu_boot.step==27&&
  ace6_gmu_boot.protocol_done&&h->phase==3&&h->vote_enabled&&h->votes==1&&h->sent==6&&h->acks==6&&
  !h->rc&&!h->io_failed&&!h->locks&&ace6_stream_lease.routed==7&&
  ace6_context_lease.enabled==3&&hakios_ace6_gpu_smmu_memory_active();
}
#ifndef ACE6_GPU_GX_HOST
static int a6gx_read(void *p,uint32_t at,uint32_t *v)
{
 (void)p;uintptr_t addr=a6gb_address(at);
 if(!addr||!v||!a6gc_thread(NULL)||!Ace6GxReadAllowed(at)){a6gx_denied++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("ldr %w0, [%1]":"=&r"(*v):"r"(addr):"memory");
 __asm__ volatile("dsb sy":::"memory");return 0;
}
static int a6gx_write(void *p,uint32_t at,uint32_t v)
{
 (void)p;uintptr_t addr=a6gb_address(at);
 if(!addr||!a6gc_thread(NULL)||!Ace6GxWriteAllowed(&ace6_gx_lease,at,v)){a6gx_denied++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("str %w0, [%1]":"+r"(v):"r"(addr):"memory");
 __asm__ volatile("dsb sy":::"memory");return 0;
}
#endif
static int a6gx_quiet(void *p)
{
 (void)p;Ace6GmuBootLease *s=&ace6_gmu_boot;uint32_t reset=0;
 if(!a6gc_thread(NULL)||s->phase!=1||s->step!=51||
  Ace6GmuBootRead(&a6gb_ops,s,A6GB_REG(A8XX_GMUCX_CM3_SYSRESET),&reset)||reset!=1||
  Ace6GmuBootTcsIdle(&a6gb_ops,s))return 0;
 s->step=44;a6gx_halt_held=1;
 if(Ace6GmuBootPut(&a6gb_ops,s,A6GB_REG(A8XX_GBIF_HALT),2)||
  Ace6GmuBootPoll(&a6gb_ops,s,A6GB_REG(A8XX_GBIF_HALT_ACK),2,2,100000,&s->halt_ack))return 0;
 s->step=51;return 1;
}
static int a6gx_rails(void *p){(void)p;return hakios_ace6_gpu_gx_rails_retain();}
static const Ace6GxOps a6gx_ops={NULL,a6gx_ready,a6gx_quiet,a6gx_rails,a6gx_read,a6gx_write,a6sec_now,a6gc_delay_us};
#ifndef ACE6_GPU_GX_HOST
#include "XnuZapProbe.inc"
#include "XnuCpInitProbe.inc"
#endif
static int a6gx_memory(unsigned op)
{
 if(op==4){int rc=Ace6GxStart(&a6gx_ops,&ace6_gx_lease);
#ifndef ACE6_GPU_GX_HOST
  uint32_t mode=0;PE_parse_boot_argn("ace6_gpu_clock",&mode,sizeof mode);if(!rc&&(mode==13||mode==16))rc=a6zap_work();if(!rc&&mode==14)rc=hakios_ace6_gpu_zap_mapping_probe();if(!rc&&mode==15)rc=hakios_ace6_gpu_zap_exact_mapping_probe();if(!rc&&(mode==18||mode==19||mode==20||mode==21||mode==22||mode==23)){a6ci_setup_requested=(mode==19||mode==20||mode==21||mode==22||mode==23);a6ci_execution_requested=(mode==20||mode==21||mode==22||mode==23);a6ci_secure_requested=(mode==21||mode==22||mode==23);a6ci_post_requested=(mode==22||mode==23);a6ci_memwrite_requested=(mode==23);
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
if(Ace6FixedNopProfile())rc=hakios_ace6_gpu_fixed_work();else
#endif
rc=a6ci_work();}
#endif
  return rc; }
#ifndef ACE6_GPU_GX_HOST
 if(!hakios_ace6_gpu_zap_can_return()||!Ace6CpInitCanPowerDown(&ace6_cp_init))return -1;
#endif
 if(op!=5)return -1;
 if(Ace6GxStop(&a6gx_ops,&ace6_gx_lease))return -1;
 /* RSCC sleep needs the fabric available. Only the owned arbiter request
  * is released after GX-off proof; final stop reclaims it before teardown. */
 ace6_gmu_boot.step=52;
 if(!a6gx_halt_held||Ace6GmuBootPut(&a6gb_ops,&ace6_gmu_boot,A6GB_REG(A8XX_GBIF_HALT),0))return -1;
 a6gx_halt_held=0;ace6_gmu_boot.step=51;return 0;
}
static void a6gx_report(void)
{
 const Ace6GxLease *s=&ace6_gx_lease;
 hakios_tl("ace6-gx: phase=%u step=%u code=%u ready=%u quiet=%u stopped=%u finished=%u\n",s->phase,s->step,s->code,s->ready,s->quiet,s->stopped,s->finished);
 hakios_tl("ace6-gx: before=%x ack=%x ack-us=%u gfx=%x on-us=%u cleared=%u\n",s->before_info,s->ack,s->ack_us,s->gx_status,s->gx_on_us,s->request_cleared);
 hakios_tl("ace6-gx: gdscr-before=%x after=%x cfg=%x off-us=%u rails-retained=%u\n",s->gdscr_before,s->gdscr_after,s->cfg_after,s->collapse_us,s->rails_retained);
 hakios_tl("ace6-gx: reads=%u writes=%u polls=%u denied=%u quarantine=%u halt-held=%u\n",s->reads,s->writes,s->polls,s->denied+a6gx_denied,s->quarantines,a6gx_halt_held);
}
