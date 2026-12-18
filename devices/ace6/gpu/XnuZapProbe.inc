/* SPDX-License-Identifier: MIT */
static int a6zap_smc(void *p,uint64_t regs[8])
{
 (void)p;
 if(!a6gc_thread(NULL)||!a6sec_depth||!Ace6ScmCanReturn(&ace6_scm_gate)||
  !hakios_ace6_gpu_zap_authorize(regs))return -1;
 __asm__ volatile("dsb sy":::"memory");
 int rc=Sm8750ScmSmcInstruction(NULL,regs);
 __asm__ volatile("dsb sy":::"memory");
 if(!rc)hakios_ace6_gpu_zap_observe(regs);return rc;
}
static const Sm8750ScmOps a6zap_ops={NULL,a6zap_smc,a6sec_now,a6sec_sleep,a6sec_take,a6sec_drop,NULL,NULL};
static int a6zap_work(void)
{
 uint32_t mode=0;PE_parse_boot_argn("ace6_gpu_clock",&mode,sizeof mode);if(mode!=16)return -1;
 if(!a6gc_thread(NULL)||!a6sec_pass||ace6_tree_lease.phase!=1||
  !ace6_gmu_boot.protocol_done||ace6_gx_lease.phase!=1||ace6_gx_lease.step!=16||
  !ace6_gx_lease.request_cleared||ace6_context_lease.enabled!=3||ace6_stream_lease.routed!=7||
  !Ace6ScmPrepareReturn(&ace6_scm_gate))return -1;
 return hakios_ace6_gpu_zap_run(&a6zap_ops,1);
}
static int a6zap_resident_start(void *p)
{
 (void)p;
 if(!a6gc_thread(NULL)||!a6sec_pass||ace6_tree_lease.phase!=1||
  ace6_cp_init.phase!=1||ace6_cp_init.step!=30||!ace6_cp_init.exec_done||
  !ace6_gmu_boot.protocol_done||ace6_gx_lease.phase!=1||ace6_gx_lease.step!=16||
  !ace6_gx_lease.hold_oob||!ace6_gx_lease.held_oob||ace6_gx_lease.request_cleared||
  ace6_context_lease.enabled!=3||ace6_stream_lease.routed!=7||
  !Ace6ScmPrepareReturn(&ace6_scm_gate))return -1;
 return hakios_ace6_gpu_zap_authenticate(&a6zap_ops,1);
}
static int a6zap_resident_check(void *p){(void)p;return hakios_ace6_gpu_zap_resident();}
static int a6zap_resident_stop(void *p,int stopped)
{
 (void)p;const Ace6CpInitLease *s=&ace6_cp_init;
 if(!stopped||!a6gc_thread(NULL)||s->phase!=3||s->step!=50||!s->exec_done||!s->secure_done||
  !s->stop_done||!(s->gx_ack&1)||!(s->client_ack&1)||!(s->arb_ack&2)||
  s->denied||s->quarantines||s->code||!ace6_gx_lease.held_oob)return -1;
 return hakios_ace6_gpu_zap_shutdown(&a6zap_ops,1);
}
static void a6zap_report(void)
{
 const Ace6ZapSessionReport *r=hakios_ace6_gpu_zap_report();
 hakios_tl("ace6-zap: phase=%u step=%u code=%u metadata=%u gate=%u/%u attempted=%x completed=%x denied=%u\n",r->phase,r->step,r->code,r->metadata_phase,r->gate_phase,r->gate_stage,r->attempted,r->completed,r->denied);
 hakios_tl("ace6-zap: meta-pa=%llx bytes=%u span=%u loaded=%u padding=%u region=%u maps=%u/%u\n",(unsigned long long)r->metadata_phys,r->metadata_bytes,r->span,r->loaded_bytes,r->padding_checked,r->region_active,r->mapped,r->unmapped);
 hakios_tl("ace6-zap: smcs=%u waitq=%u interrupted=%u busy=%u elapsed-us=%u can-return=%u\n",r->calls,r->waitq,r->interrupted,r->busy,r->elapsed_us,hakios_ace6_gpu_zap_can_return());
 hakios_tl("ace6-zap: held-for-cp=%u authenticated=%u cp-stopped=%u shutdown=%u\n",r->hold_for_cp,r->authenticated,r->cp_stop_proven,r->shutdown_completed);
 for(unsigned n=0;n<4;++n){const Sm8750SmcResult *s=&r->result[n];
  hakios_tl("ace6-zap: call=%u fid=%x status=%u x0=%lld x1=%llx calls=%u\n",n,s->fid,s->status,(long long)s->x0,(unsigned long long)s->x1,s->calls);
 }
}
static void a6zap_map_report_log(void)
{
 const Ace6ZapMapReport *r=hakios_ace6_gpu_zap_mapping_report();
 hakios_tl("ace6-zmap: phase=%u step=%u code=%u maps=%u/%u rw=%x faults=%x hw-page=%u length=%u offset=%u\n",r->phase,r->step,r->code,r->mapped,r->unmapped,r->rw_mask,r->fault_mask,r->page_bytes,r->length,r->offset);
 hakios_tl("ace6-zmap: va=%llx base=%llx tcr=%llx\n",(unsigned long long)r->va,(unsigned long long)r->base,(unsigned long long)r->tcr);
 for(unsigned n=0;n<4;++n)hakios_tl("ace6-zmap: page=%u before=%llx after=%llx\n",n,(unsigned long long)r->par[n],(unsigned long long)r->after[n]);
 uint32_t mode=0;PE_parse_boot_argn("ace6_gpu_clock",&mode,sizeof mode);
 const int pass=r->phase==2&&r->step==40&&!r->code&&r->mapped==1&&r->unmapped==1&&r->rw_mask==(mode==15?1u:15u)&&r->fault_mask==15&&hakios_ace6_gpu_zap_can_return();
 if(mode==15)hakios_tl("ACE6 ZAP EXACT MAP PROBE %s; one page and three fault guards; no PAS or RAM access.\n",pass?"PASS":"BLOCKED");
 else hakios_tl("ACE6 ZAP MAP PROBE %s; translation only; no PAS or RAM access.\n",pass?"PASS":"BLOCKED");
 if(mode==15){const Ace6ExactZapReport *e=hakios_ace6_zap_window_report();
  hakios_tl("ace6-zwin: phase=%u step=%u code=%u allocated=%u mapped=%u unmapped=%u freed=%u\n",e->phase,e->step,e->code,e->allocated,e->mapped,e->unmapped,e->freed);
  hakios_tl("ace6-zwin: va=%llx pte=%llx expanded=%u stores=%u flushes=%u\n",(unsigned long long)e->va,(unsigned long long)e->expected,e->expanded,e->stores,e->flushes);
  for(unsigned n=0;n<4;++n)hakios_tl("ace6-zwin: leaf=%u before=%llx live=%llx after=%llx\n",n,(unsigned long long)e->before[n],(unsigned long long)e->live[n],(unsigned long long)e->after[n]);
 }
}
