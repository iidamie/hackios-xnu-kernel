/* SPDX-License-Identifier: MIT */
static Ace6IoWindow a6gb_windows[5];
static unsigned a6gb_bad,a6gb_maps,a6gb_releases;
static const uint32_t a6gb_base[]={0x3d7d000,0x3d0f000,0x3d50000,0x3d68024,0x3d90000};
static const uint32_t a6gb_bytes[]={0x12000,0x200,0x10000,8,0x10000};
static uintptr_t a6gb_address(uint32_t at)
{for(unsigned n=0;n<5;++n)if(a6gb_windows[n].active&&at>=a6gb_base[n]&&at-a6gb_base[n]<=a6gb_bytes[n]-4)return a6gb_windows[n].address+at-a6gb_base[n];return 0;}
static int a6gb_read(void *p,uint32_t at,uint32_t *v)
{
 (void)p;uintptr_t address=a6gb_address(at);if(!address||!v||!a6gc_thread(NULL)||!Ace6GmuBootReadAllowed(at)){a6gb_bad++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("ldr %w0, [%1]" : "=&r"(*v) : "r"(address) : "memory");
 __asm__ volatile("dsb sy":::"memory");return 0;
}
static int a6gb_write(void *p,uint32_t at,uint32_t v)
{
 (void)p;uintptr_t address=a6gb_address(at);if(!address||!a6gc_thread(NULL)||!Ace6GmuBootWriteAllowed(&ace6_gmu_boot,at,v)){a6gb_bad++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("str %w0, [%1]" : "+r"(v) : "r"(address) : "memory");
 __asm__ volatile("dsb sy":::"memory");return 0;
}
static int a6gx_memory(unsigned);
static int a6gb_memory(void *p,unsigned op){(void)p;if(op==4||op==5)return a6gx_memory(op);return op==3?hakios_ace6_gpu_hfi_run():hakios_ace6_gpu_gmu_memory_boot(op);}
static const Ace6GmuBootOps a6gb_ops={NULL,a6st_master_idle,a6gb_read,a6gb_write,a6sec_now,a6gc_delay_us,a6gb_memory};
static int a6gb_hfi_read(void *p,uint32_t at,uint32_t *v)
{(void)p;return ace6_gmu_boot.phase==1&&ace6_gmu_boot.step==26?Ace6GmuBootRead(&a6gb_ops,&ace6_gmu_boot,at,v):-1;}
static int a6gb_hfi_write(void *p,uint32_t at,uint32_t v)
{(void)p;return ace6_gmu_boot.phase==1&&ace6_gmu_boot.step==26?Ace6GmuBootPut(&a6gb_ops,&ace6_gmu_boot,at,v):-1;}
#include "XnuGxPowerProbe.inc"
static int a6gb_body(void *p)
{
 Ace6SmmuContextLease *c=p;
 if(!ace6_gpu_gmu_stage_work(c))return -1;
 if(ace6_gmu_stage.step!=4||ace6_gmu_stage.code)return 0;
 for(unsigned n=0;n<5;++n)if(!Ace6IoWindowOpen(&a6gb_windows[n],&a6gc_map_ops,a6gb_base[n],a6gb_bytes[n],PAGE_SIZE))return 0;
 uint32_t mode=0;PE_parse_boot_argn("ace6_gpu_clock",&mode,sizeof mode);
 if(mode==9||mode==10||mode==11||mode==12||mode==13||mode==14||mode==15||mode==16||mode==17||mode==18||mode==19||mode==20||mode==21||mode==22||mode==23){const Ace6HfiOps hfi={NULL,a6gb_hfi_read,a6gb_hfi_write,a6sec_now,a6gc_delay_us};
  if(hakios_ace6_gpu_hfi_bind(&hfi))return 0;ace6_gmu_boot.protocol_enabled=1;ace6_gmu_boot.cycle_enabled=(mode==10||mode==11||mode==12||mode==13||mode==14||mode==15||mode==16||mode==17||mode==18||mode==19||mode==20||mode==21||mode==22||mode==23);ace6_gmu_boot.gx_enabled=(mode==12||mode==13||mode==14||mode==15||mode==16||mode==17||mode==18||mode==19||mode==20||mode==21||mode==22||mode==23);}
 if(mode==18||mode==19||mode==20||mode==21||mode==22||mode==23)ace6_gx_lease.hold_oob=1;
 (void)Ace6GmuBootRun(&a6gb_ops,&ace6_gmu_boot);
 if((mode==9||mode==10||mode==11||mode==12||mode==13||mode==14||mode==15||mode==16||mode==17||mode==18||mode==19||mode==20||mode==21||mode==22||mode==23)&&(Ace6GmuBootStopped(&ace6_gmu_boot)||Ace6GmuBootCanReturn(&ace6_gmu_boot)))hakios_ace6_gpu_hfi_stop();
 return Ace6GmuBootStopped(&ace6_gmu_boot)||Ace6GmuBootCanReturn(&ace6_gmu_boot)?0:-1;
}
static int a6gb_finish(void)
{
 if(!Ace6ContextCanReturn(&ace6_context_lease)||!Ace6StreamCanReturn(&ace6_stream_lease)||hakios_ace6_gpu_smmu_memory_active())return 0;
 if(Ace6GmuBootStopped(&ace6_gmu_boot)){if(Ace6GmuBootFinish(&a6gb_ops,&ace6_gmu_boot))return 0;}
 else if(!Ace6GmuBootCanReturn(&ace6_gmu_boot))return 0;
 if(ace6_gmu_boot.gx_attempted&&ace6_gx_lease.phase!=3)return 0;
 for(unsigned n=5;n>0;--n){Ace6IoWindow *w=&a6gb_windows[n-1];if(w->active&&!Ace6IoWindowClose(w,&a6gc_map_ops,w->address,w->logical_bytes))return 0;}
 if(ace6_gmu_boot.gx_attempted&&Ace6GxFinish(&ace6_gx_lease))return 0;
 if(ace6_gmu_boot.phase==3&&ace6_gmu_boot.completed)__atomic_store_n(&ace6_gmu_boot.phase,0,__ATOMIC_RELEASE);return Ace6GmuBootCanReturn(&ace6_gmu_boot);
}
static void a6gb_report(void)
{
 uint32_t mode=0;PE_parse_boot_argn("ace6_gpu_clock",&mode,sizeof mode);if(mode==13||mode==16||mode==21||mode==22||mode==23)a6zap_report();if(mode==18||mode==19||mode==20||mode==21||mode==22||mode==23)a6ci_report_log();if(mode==14||mode==15)a6zap_map_report_log();
 if(ace6_gmu_boot.gx_enabled)a6gx_report();
 const Ace6GmuBootLease *s=&ace6_gmu_boot;const Ace6GmuLiveMemory *m=hakios_ace6_gpu_gmu_memory_live();
 unsigned maps=0,releases=0,active=0,errors=0;for(unsigned n=0;n<5;++n){maps+=a6gb_windows[n].maps;releases+=a6gb_windows[n].releases;active+=a6gb_windows[n].active;errors+=a6gb_windows[n].errors;}
 a6gb_maps=maps;a6gb_releases=releases;
 hakios_tl("ace6-gmu-boot: rc=%u stop=%u step=%u phase=%u configs=%u release=%u init=%u hfi=%u stopped=%u completed=%u\n",s->code,s->stop_code,s->step,s->phase,s->configs,s->release_attempted,s->init_done,s->hfi_done,s->stopped,s->completed);
 hakios_tl("ace6-gmu-boot: init-result=%x init-us=%u hfi-status=%x hfi-us=%u info=%x ao=%x\n",s->init_result,s->init_us,s->hfi_status,s->hfi_us,s->info,s->ao);
 if(s->protocol_enabled){const Ace6HfiReport *h=hakios_ace6_gpu_hfi_report();
  hakios_tl("ace6-gmu-hfi: phase=%u rc=%x sent=%u acks=%u timeouts=%u io-failed=%u locks=%u done=%u\n",h->phase,h->rc,h->sent,h->acks,h->timeouts,h->io_failed,h->locks,s->protocol_done);
  hakios_tl("ace6-gmu-hfi: step=%u reason=%u hdr=%x value=%x expected=%x\n",h->step,h->reason,h->hdr,h->value,h->expected);
  hakios_tl("ace6-gmu-hfi: raw-acks=%u stale-acks=%u matched=%u\n",h->raw_acks,h->stale_acks,h->acks);
  if(h->vote_enabled){hakios_tl("ace6-hfi-vote: enabled=%u level=%u bus=%u khz=%u\n",h->vote_enabled,h->vote_level,h->vote_bus,h->vote_khz);
   hakios_tl("ace6-hfi-vote: votes=%u header=%x gx-vote=%x dep-vote=%x\n",h->votes,h->vote_header,h->gx_vote,h->dep_vote);}
  for(unsigned n=0;n<10;++n)hakios_tl("ace6-gmu-hfi: message=%u status=%x\n",n,h->status[n]);}
 hakios_tl("ace6-gmu-boot: reset=%x gx=%x halt-ack=%x rsc-before=%x rsc-after=%x tcs-idle=%x seq-busy=%x\n",s->reset,s->gx,s->halt_ack,s->rsc_before,s->rsc_after,s->tcs_idle,s->seq_busy);
 hakios_tl("ace6-gmu-boot: reads=%u writes=%u polls=%u denied=%u quarantine=%u last=%x got=%x expected=%x\n",s->reads,s->writes,s->polls,s->denied+a6gb_bad,s->quarantines,s->last_offset,s->last_value,s->expected);
 hakios_tl("ace6-gmu-boot: maps=%u releases=%u active=%u errors=%u memory=%u armed=%u quiesced=%u changed=%x padding=%u\n",maps,releases,active,errors,hakios_ace6_gpu_smmu_memory_active(),m->armed,m->quiesced,m->changed,m->padding_checked);
 for(unsigned n=0;n<7;++n)hakios_tl("ace6-gmu-boot: region=%u before-crc=%x after-crc=%x\n",n,m->before[n],m->after[n]);
 if(s->cycle_enabled){
  hakios_tl("ace6-rscc-cycle: enabled=%u phase=%u completed=%u denied=%u\n",s->cycle_enabled,s->cycle_phase,s->cycle_completed,s->cycle_denied);
  hakios_tl("ace6-rscc-cycle: first-seq=%x wake-ack=%x awake-seq=%x wake-status=%x\n",s->cycle_first_seq,s->cycle_wake_ack,s->cycle_awake_seq,s->cycle_wake_status);
  hakios_tl("ace6-rscc-cycle: resleep=%x final-seq=%x final-status=%x reset=%x\n",s->cycle_resleep_status,s->cycle_final_seq,s->cycle_final_status,s->cycle_reset);
  hakios_tl("ace6-rscc-cycle: wake-before=%x sleep-before=%x wake-us=%u resleep-us=%u\n",s->cycle_request_before,s->cycle_sleep_before,s->cycle_wake_us,s->cycle_resleep_us);
 }
 const int pass=s->init_done&&s->hfi_done&&(!s->protocol_enabled||s->protocol_done)&&(!s->cycle_enabled||s->cycle_completed)&&!s->code&&!s->stop_code&&s->stopped&&s->completed&&s->configs==22&&!s->quarantines&&!s->denied&&!a6gb_bad&&maps==5&&releases==5&&!active&&!errors&&m->armed&&m->quiesced&&m->padding_checked==8192&&!hakios_ace6_gpu_smmu_memory_active()&&Ace6GmuBootCanReturn(s);
 if(Ace6FixedWriteProfile())hakios_tl("ACE6 GMU BOOT ACTIVE %s; bounded stop after fixed GPU write.\n",pass?"PASS":"BLOCKED");
 else if(Ace6FixedNopProfile())hakios_tl("ACE6 GMU BOOT ACTIVE %s; bounded stop after fixed NOP.\n",pass?"PASS":"BLOCKED");
 else hakios_tl("ACE6 GMU BOOT %s; firmware handshake and bounded stop; no GPU submission.\n",pass?"PASS":"BLOCKED");
}
