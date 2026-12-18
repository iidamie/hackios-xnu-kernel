/* SPDX-License-Identifier: MIT */
static Ace6IoWindow a6st_master_windows[2];
static unsigned a6st_master_reads;
static uint32_t a6st_reset,a6st_gx;
static int a6st_master_open(void)
{return Ace6IoWindowOpen(&a6st_master_windows[0],&a6gc_map_ops,0x3d7e000,4,PAGE_SIZE)&&Ace6IoWindowOpen(&a6st_master_windows[1],&a6gc_map_ops,0x3d68000,0x1000,PAGE_SIZE);}
static int a6st_master_idle(void *p)
{
 (void)p;if(!a6gc_thread(NULL)||ace6_tree_lease.phase!=1||!a6st_master_windows[0].active||!a6st_master_windows[1].active)return 0;
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("ldr %w0, [%1]" : "=&r"(a6st_reset) : "r"(a6st_master_windows[0].address) : "memory");
 __asm__ volatile("ldr %w0, [%1]" : "=&r"(a6st_gx) : "r"(a6st_master_windows[1].address+0x24) : "memory");
 __asm__ volatile("dsb sy":::"memory");a6st_master_reads+=2;
 return a6st_reset!=UINT32_MAX&&(a6st_reset&1)&&a6st_gx!=UINT32_MAX&&!(a6st_gx&0x80000000u);
}
static const Ace6StreamMasterOps a6st_master_ops={NULL,a6st_master_idle};
#ifdef HAKIOS_ACE6_GPU_NATIVE_VM
static int a6nv_body(void *);
#endif
static int a6st_context_cycle(void *p,const Ace6SmmuContextOps *o,Ace6SmmuContextLease *c,const Ace6SmmuReadReport *r)
{
 (void)p;uint32_t mode=0;PE_parse_boot_argn("ace6_gpu_clock",&mode,sizeof mode);
#ifdef HAKIOS_ACE6_GPU_NATIVE_VM
 if(hakios_ace6_gpu_native_vm_enabled()){
  int native_rc=Ace6StreamRunWithBody(o,&a6st_master_ops,&ace6_stream_lease,c,r,a6nv_body,c);
  return native_rc?Ace6ContextIo:0;
 }
#endif
 int rc=Ace6StreamRunWithBody(o,&a6st_master_ops,&ace6_stream_lease,c,r,(mode==8||mode==9||mode==10||mode==11||mode==12||mode==13||mode==14||mode==15||mode==16||mode==17||mode==18||mode==19||mode==20||mode==21||mode==22||mode==23)?a6gb_body:NULL,c);
 if(rc&&!Ace6StreamCanReturn(&ace6_stream_lease))return Ace6ContextIo;
 if(!rc&&mode==7&&!ace6_gpu_gmu_stage_work(c))return Ace6ContextIo;return 0;
}
static const Ace6ContextStage a6st_stage={NULL,a6st_context_cycle};
static int a6st_master_close(void)
{
 if(!Ace6ContextCanReturn(&ace6_context_lease)||!Ace6StreamCanReturn(&ace6_stream_lease)||!Ace6GmuStageCanReturn(&ace6_gmu_stage)||!Ace6GmuBootCanReturn(&ace6_gmu_boot)||hakios_ace6_gpu_smmu_memory_active())return 0;
 for(unsigned n=2;n>0;--n){Ace6IoWindow *w=&a6st_master_windows[n-1];if(w->active)(void)Ace6IoWindowClose(w,&a6gc_map_ops,w->address,w->logical_bytes);}
 return !a6st_master_windows[0].active&&!a6st_master_windows[1].active;
}
static void a6st_report(void)
{
 const Ace6SmmuStreamLease *s=&ace6_stream_lease;
 for(unsigned n=0;n<3;++n){const Ace6SmmuStream *x=&s->stream[n];
  hakios_tl("ace6-gpu-stream: slot=%u sid=%u bank=%u BEFORE=%x:%x CLAIM=%x:%x LIVE=%x:%x FAULT=%x DETACH=%x:%x\n",x->slot,x->sid,x->bank,x->before_smr,x->before_s2cr,x->claimed_smr,x->claimed_s2cr,x->live_smr,x->live_s2cr,x->fault_s2cr,x->detached_smr,x->detached_s2cr);
 }
 unsigned maps=0,releases=0,active=0,errors=0;
 for(unsigned n=0;n<2;++n){maps+=a6st_master_windows[n].maps;releases+=a6st_master_windows[n].releases;active+=a6st_master_windows[n].active;errors+=a6st_master_windows[n].errors;}
 hakios_tl("ace6-gpu-stream: proof reset=%x gx-gdscr=%x checks=%u reads=%u maps=%u releases=%u active=%u errors=%u\n",a6st_reset,a6st_gx,s->master_checks,a6st_master_reads,maps,releases,active,errors);
 hakios_tl("ace6-gpu-stream: rc=%u step=%u phase=%u groups=%u selected=%x touched=%x claimed=%x routed=%x faulted=%x detached=%x writes=%u reads=%u denied=%u quarantines=%u\n",s->code,s->step,s->phase,s->groups,s->selected,s->touched,s->claimed,s->routed,s->faulted,s->detached,s->writes,s->reads,s->denied,s->quarantines);
 hakios_tl("ace6-gpu-stream: tail last=%x got=%x expected=%x retained-fault=1\n",s->last_offset,s->last_value,s->expected);
 const int pass=!s->code&&s->step==60&&s->detached==7&&s->routed==7&&s->faulted==7&&s->writes==15&&!s->quarantines&&!s->denied&&maps==2&&releases==2&&!active&&!errors&&Ace6StreamCanReturn(s);
 if(Ace6FixedWriteProfile())hakios_tl("ACE6 GPU SMMU STREAM ACTIVE %s; three routes detached after fixed GPU write.\n",pass?"PASS":"BLOCKED");
 else if(Ace6FixedNopProfile())hakios_tl("ACE6 GPU SMMU STREAM ACTIVE %s; three routes detached after fixed NOP.\n",pass?"PASS":"BLOCKED");
 else hakios_tl("ACE6 GPU SMMU STREAM %s; three routes cycled and detached; no GPU submission.\n",pass?"PASS":"BLOCKED");
}
