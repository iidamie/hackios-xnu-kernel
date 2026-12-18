/* SPDX-License-Identifier: MIT */
static unsigned a6tr_reads,a6tr_writes,a6tr_denied;
static int a6tr_read(void *p,unsigned block,uint32_t offset,uint32_t *out)
{
 (void)p;
 if(!out||!Ace6TreeReadAllowed(block,offset)||block>=2||!a6cx_windows[block].active||
    (block==0&&offset==0x52000&&__atomic_load_n(&sm8750_gcc_vote_owner,__ATOMIC_ACQUIRE)!=Ace6GccLeaseOwner)){a6tr_denied++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 *out=*(volatile const uint32_t *)(a6cx_windows[block].address+offset);
 __asm__ volatile("dsb sy":::"memory");a6tr_reads++;return 0;
}
static int a6tr_write(void *p,unsigned block,uint32_t offset,uint32_t value)
{
 uint32_t current;const int n=Ace6TreeIndex(block,offset);
 const uint32_t mask=n>=0?Ace6TreeFields[n].mask:(block==0&&offset==0x52000)?0x18000u:0;
 if(!mask||__atomic_load_n(&ace6_tree_lease.phase,__ATOMIC_ACQUIRE)!=3||a6tr_read(p,block,offset,&current)||current==UINT32_MAX){a6tr_denied++;return -1;}
 value=(current&~mask)|(value&mask);
 *(volatile uint32_t *)(a6cx_windows[block].address+offset)=value;
 __asm__ volatile("dsb sy":::"memory");a6tr_writes++;return 0;
}
static int a6tr_gpll_idle(void *p){(void)p;return Ace6GccCanReturn(&ace6_gcc_lease);}
static const Sm8750GpuPowerIo a6tr_base={NULL,a6tr_read,a6tr_write,a6gc_delay_us};
static const Ace6TreeOps a6tr_ops={NULL,(uintptr_t)&ace6_tree_lease,&a6tr_base,a6gc_thread,a6tr_gpll_idle,
 Sm8750GpuPowerOn,Sm8750GpuPowerOff};
static void ace6_gpu_tree_probe(void)
{
 uint32_t mode=0;PE_parse_boot_argn("ace6_gpu_clock",&mode,sizeof mode);
 if(!hakios_ace6_gpu_rpmh_background_begin()){hakios_tl("ACE6 GPU CLOCK TREE BLOCKED; admission closed.\n");return;}
 const int rails=hakios_ace6_gpu_host_rails_ready();uint32_t ahb=0;
 int cx_on=Ace6CxPrerequisite,on=Ace6TreePrerequisite,off=Ace6TreePrerequisite,cx_off=Ace6CxPrerequisite;
 if(rails&&Ace6IoWindowOpen(&a6cx_windows[0],&a6gc_map_ops,0x100000,0x1f4200,PAGE_SIZE)&&
    !a6cx_read(NULL,0,0x71004,&ahb)&&ahb!=UINT32_MAX&&(ahb&1u)&&
    Ace6IoWindowOpen(&a6cx_windows[1],&a6gc_map_ops,0x3d90000,0x9800,PAGE_SIZE)){
  cx_on=Ace6CxAcquire(&ace6_cx_lease,&a6cx_io,rails);
  if(!cx_on)on=Ace6TreeAcquire(&ace6_tree_lease,&a6tr_ops,ace6_cx_lease.power_on_seen);
  int security_safe=1;
  if(!on&&(mode>=4&&mode<=23))security_safe=ace6_gpu_security_work();
  if(!on&&security_safe&&(mode>=5&&mode<=23))security_safe=ace6_gpu_context_work();
  if(security_safe)off=Ace6TreeRelease(&ace6_tree_lease,&a6tr_ops);
  if(security_safe&&Ace6TreeCanReturn(&ace6_tree_lease)&&Ace6GccCanReturn(&ace6_gcc_lease))cx_off=Ace6CxRelease(&ace6_cx_lease,&a6cx_io);
 }
 if(hakios_ace6_gpu_clock_can_return())for(unsigned n=2;n>0;--n){Ace6IoWindow *w=&a6cx_windows[n-1];if(w->active)(void)Ace6IoWindowClose(w,&a6gc_map_ops,w->address,w->logical_bytes);}
 unsigned maps=0,releases=0,active=0,errors=0;
 for(unsigned n=0;n<2;++n){maps+=a6cx_windows[n].maps;releases+=a6cx_windows[n].releases;active+=a6cx_windows[n].active;errors+=a6cx_windows[n].errors;}
 if(!active)hakios_ace6_gpu_rpmh_background_end();
 const Ace6TreeLease *s=&ace6_tree_lease;
 const int pass=rails&&!cx_on&&!on&&!off&&!cx_off&&s->on_trace.step==Sm8750GpuStepDone&&s->off_trace.step==Sm8750GpuStepOffDone&&
  s->parked==3&&s->restored==22&&!s->quarantines&&!s->denied&&!a6tr_denied&&!a6cx_denied&&maps==2&&releases==2&&!active&&!errors&&
  hakios_ace6_gpu_clock_can_return()&&hakios_ace6_gpu_rpmh_can_return();
 hakios_tl("ace6-gpu-tree: rails=%u cx-on=%d on=%d off=%d cx-off=%d phase=%u\n",rails,cx_on,on,off,cx_off,__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE));
 hakios_tl("ace6-gpu-tree: ON step=%u block=%u offset=%x value=%x reads=%u writes=%u\n",s->on_trace.step,s->on_trace.block,s->on_trace.offset,s->on_trace.value,s->on_trace.reads,s->on_trace.writes);
 hakios_tl("ace6-gpu-tree: LIVE PLL_MODE=%x OPMODE=%x GMU_CFG=%x HUB_CFG=%x\n",s->on_pll_mode,s->on_pll_opmode,s->on_gmu_cfg,s->on_hub_cfg);
 hakios_tl("ace6-gpu-tree: OFF step=%u block=%u offset=%x value=%x warnings=%x parked=%x restored=%u\n",s->off_trace.step,s->off_trace.block,s->off_trace.offset,s->off_trace.value,s->off_trace.warnings,s->parked,s->restored);
 hakios_tl("ace6-gpu-tree: dirty=%x borrowed-branches=%x retained-critical=%x denied=%u quarantines=%u last=%d last-reg=%u/%x/%x\n",s->dirty,s->borrowed_branches,s->retained_critical,s->denied,s->quarantines,s->last,s->last_block,s->last_offset,s->last_value);
 hakios_tl("ace6-gpu-tree: CX before=%x on=%x after=%x owned=%x restored=%u phase=%u\n",ace6_cx_lease.before,ace6_cx_lease.on,ace6_cx_lease.after,ace6_cx_lease.last_owned,ace6_cx_lease.restored,__atomic_load_n(&ace6_cx_lease.phase,__ATOMIC_ACQUIRE));
 hakios_tl("ace6-gpu-tree: MMIO reads=%u writes=%u denied=%u maps=%u releases=%u active=%u errors=%u can-return=%u\n",a6tr_reads,a6tr_writes,a6tr_denied,maps,releases,active,errors,hakios_ace6_gpu_clock_can_return());
 if(Ace6FixedWriteProfile())hakios_tl("ACE6 GPU CLOCK TREE ACTIVE %s; roots parked after fixed GPU write.\n",pass?"PASS":"BLOCKED");
 else if(Ace6FixedNopProfile())hakios_tl("ACE6 GPU CLOCK TREE ACTIVE %s; roots parked after fixed NOP.\n",pass?"PASS":"BLOCKED");
 else hakios_tl("ACE6 GPU CLOCK TREE %s; roots parked before source release; no GMU firmware or GPU submission.\n",pass?"PASS":"BLOCKED");
 hakios_ace6_gpu_inputs_schedule_return();
}
