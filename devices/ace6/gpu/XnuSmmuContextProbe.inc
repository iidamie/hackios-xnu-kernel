/* SPDX-License-Identifier: MIT */
static Ace6IoWindow a6ct_window;
static Ace6SmmuReadReport a6ct_survey;
static unsigned a6ct_bad,a6ct_reads,a6ct_w32,a6ct_w64;
static int a6ct_read(void *p,uint32_t off,uint32_t *v)
{
 (void)p;int allowed=Ace6SmmuReadAllowed(&a6ct_survey,off);
 if(a6ct_survey.layout)for(unsigned bank=0;bank<3;bank+=2)
  if(off==(a6ct_survey.global_pages+bank)*4096+0x7f4)allowed=1;
 if(!v||!a6ct_window.active||off>=0x40000||!allowed){a6ct_bad++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("ldr %w0, [%1]" : "=&r"(*v) : "r"(a6ct_window.address+off) : "memory");
 __asm__ volatile("dsb sy":::"memory");a6ct_reads++;return 0;
}
static int a6ct_write32(void *p,uint32_t off,uint32_t v)
{
 (void)p;if(!a6ct_window.active||!a6gc_thread(NULL)||(!Ace6ContextWriteAllowed(&ace6_context_lease,off,4,v)&&!Ace6StreamWriteAllowed(&ace6_stream_lease,off,v))){a6ct_bad++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("str %w0, [%1]" : "+r"(v) : "r"(a6ct_window.address+off) : "memory");
 __asm__ volatile("dsb sy":::"memory");a6ct_w32++;return 0;
}
static uint32_t a6ce_context_base(void){return a6ct_survey.global_pages<<12;}
static int a6ce_context_read(void *p,uint32_t off,uint32_t *v)
{
 if(!a6gc_thread(NULL)||ace6_cp_init.phase!=1||ace6_cp_init.step!=20||!ace6_cp_init.exec_required||
  ace6_context_lease.enabled!=3||ace6_stream_lease.routed!=7)return -1;
 return a6ct_read(p,off,v);
}
static int a6ct_write64(void *p,uint32_t off,uint64_t v)
{
 (void)p;if(!a6ct_window.active||!a6gc_thread(NULL)||!Ace6ContextWriteAllowed(&ace6_context_lease,off,8,v)){a6ct_bad++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("str %0, [%1]" : "+r"(v) : "r"(a6ct_window.address+off) : "memory");
 __asm__ volatile("dsb sy":::"memory");a6ct_w64++;return 0;
}
static int a6ct_prepare(void *p,unsigned n,unsigned bits,Ace6SmmuBacking *b){(void)p;return hakios_ace6_gpu_smmu_memory_prepare(n,bits,b);}
static int a6ct_publish(void *p,unsigned n){(void)p;return hakios_ace6_gpu_smmu_memory_publish(n);}
static int a6ct_release(void *p,unsigned n){(void)p;
#ifdef HAKIOS_ACE6_GPU_NATIVE_VM
 if(!n&&hakios_ace6_gpu_native_vm_enabled()&&hakios_ace6_gpu_native_vm_retire())return -1;
#endif
 return hakios_ace6_gpu_smmu_memory_release(n);}
static int a6ct_describe(void *p,unsigned n,const Ace6SmmuBacking *b,ArmSmmu4KRange *ranges,unsigned capacity,unsigned *count)
{
 (void)p;const Ace6GmuImage *g=n?hakios_ace6_gpu_gmu_memory_profile():NULL;
 if(!count||!ranges||!capacity)return -1;
 if(!n&&hakios_ace6_gpu_cp_memory_enabled()){
  if(capacity<6)return -1;*count=6;for(unsigned k=0;k<6;++k){const Ace6CpRange *r=&Ace6CpRanges[k];ranges[k]=(ArmSmmu4KRange){r->iova,b->data_physical+r->offset,r->bytes,r->permissions,0,2};}
  if(hakios_ace6_gpu_coherence_enabled()){
   uint64_t pa=0;if(capacity<7||hakios_ace6_gpu_coherence_v9_range(&pa))return -1;
   ranges[6]=(ArmSmmu4KRange){0x404000,pa,4096,9,1,3};*count=7;
  }return 0;
 }
 if(g){if(g->regions>capacity)return -1;*count=g->regions;for(unsigned k=0;k<g->regions;++k){const Ace6GmuRegion *r=&g->region[k];ranges[k]=(ArmSmmu4KRange){r->iova,b->data_physical+r->offset,r->bytes,r->permissions,0,2};}}
 else {*count=1;ranges[0]=(ArmSmmu4KRange){n?0x4000:0x1000000,b->data_physical,b->data_bytes,11,0,2};}return 0;
}
static int a6coh_platform_ready(void *p){
 (void)p;const Ace6CoherenceReport *r=hakios_ace6_gpu_coherence_report();
 const Ace6CpInitLease *c=&ace6_cp_init;const Ace6SmmuContextBank *b=&ace6_context_lease.bank[0];
 if(!a6gc_thread(NULL)||!r->enabled||r->cpu_checked!=16||a6ct_survey.global_pages!=32||
  ace6_context_lease.phase!=1||ace6_context_lease.enabled!=3||ace6_stream_lease.routed!=7||
  b->bank||b->asid!=1||b->base!=0x20000||b->backing.table_bytes!=32768||
  b->backing.table_physical!=r->table_pa||!ace6_gx_lease.held_oob||!hakios_ace6_gpu_zap_resident())return 0;
 if(r->operation==1){if(c->phase!=1||c->step!=30||!c->post.done||!c->memwrite.completed)return 0;}
 else if(r->operation==2){if(c->phase!=3||c->step!=50||!c->stop_done||!(c->gx_ack&1)||!(c->client_ack&1)||!(c->arb_ack&2))return 0;}
 else return 0;
 uint32_t ctl=0,lo=0,hi=0;
 if(a6ct_read(NULL,0x20000,&ctl)||a6ct_read(NULL,0x20020,&lo)||a6ct_read(NULL,0x20024,&hi)||
  ctl!=b->want.sctlr||((uint64_t)hi<<32|lo)!=b->want.ttbr0)return 0;
 for(unsigned slot=0;slot<4;slot+=3){uint32_t smr=0,s2cr=0;
  if(a6ct_read(NULL,0x800+4*slot,&smr)||a6ct_read(NULL,0xc00+4*slot,&s2cr)||
   smr!=(slot?0x80000001u:0x80000000u)||(s2cr&0x030303ff)!=0x300)return 0;
 }return 1;
}
static int a6coh_platform_read(void *p,uint32_t off,uint32_t *v){
 return off!=0x207f4||!a6coh_platform_ready(p)?-1:a6ct_read(p,off,v);
}
static int a6coh_platform_write(void *p,uint32_t off,uint32_t value){
 if(value!=1||(off!=0x20610&&off!=0x207f0)||!a6coh_platform_ready(p))return -1;
 return a6ct_write32(p,off,value);
}
const Ace6CoherencePlatform *hakios_ace6_gpu_coherence_platform(void){
 static const Ace6CoherencePlatform ops={NULL,a6coh_platform_ready,a6coh_platform_read,a6coh_platform_write,a6sec_now,a6gc_delay_us};return &ops;
}
static int a6ct_owns_range(void *p,unsigned n,const ArmSmmu4KRange *r){
 (void)p;uint64_t pa=0;
 return !n&&r&&hakios_ace6_gpu_coherence_enabled()&&!hakios_ace6_gpu_coherence_v9_range(&pa)&&
  r->iova==0x404000&&r->physical==pa&&r->bytes==4096&&r->permissions==9&&r->writeback==1&&r->shareability==3;
}
#include "XnuNativeVmPlatform.inc"
static const Ace6SmmuContextOps a6ct_ops={NULL,0x40000,a6gc_thread,a6ct_read,a6ct_write32,a6ct_write64,a6sec_now,a6gc_delay_us,a6ct_prepare,a6ct_publish,a6ct_release,a6ct_describe,a6ct_owns_range,a6nv_topology};
static int ace6_gpu_context_work(void)
{
 int rc=Ace6ContextPrerequisite;uint32_t mode=0;PE_parse_boot_argn("ace6_gpu_clock",&mode,sizeof mode);
 int image_ready=(mode<7||mode>23)||!hakios_ace6_gpu_gmu_memory_enable();
 uint32_t native_vm=0;PE_parse_boot_argn("ace6_gpu_native_vm",&native_vm,sizeof native_vm);
 if(native_vm){
#ifdef HAKIOS_ACE6_GPU_NATIVE_VM
  if(native_vm!=1||!(mode==6||(mode==23&&Ace6FixedNopProfile()))||a6nv_begin()||hakios_ace6_gpu_cp_memory_enable())image_ready=0;
#else
  image_ready=0;
#endif
 }
 uint32_t coherence=0;PE_parse_boot_argn("ace6_gpu_coherence",&coherence,sizeof coherence);
 const int coherence_opt=Ace6CoherenceDiagnosticOptIn(mode,coherence);
 if(coherence_opt<0)image_ready=0;
 if(native_vm&&coherence)image_ready=0;
 if(coherence_opt==1&&image_ready){
  image_ready=!hakios_ace6_gpu_coherence_enable();
  if(image_ready)a6ci_coherence_requested=1;
 }
 if((mode==9||mode==10||mode==11||mode==12||mode==13||mode==14||mode==15||mode==16||mode==17||mode==18||mode==19||mode==20||mode==21||mode==22||mode==23)&&image_ready)image_ready=!hakios_ace6_gpu_hfi_tables_prepare()&&!hakios_ace6_gpu_hfi_memory_enable();
 if((mode==11||mode==12||mode==13||mode==14||mode==15||mode==16||mode==17||mode==18||mode==19||mode==20||mode==21||mode==22||mode==23)&&image_ready)image_ready=!hakios_ace6_gpu_hfi_initial_vote_enable();
 if((mode==17||mode==18||mode==19||mode==20||mode==21||mode==22||mode==23)&&image_ready&&!hakios_ace6_gpu_cp_memory_enabled())image_ready=!hakios_ace6_gpu_cp_memory_enable();
 if(mode>=6&&mode<=23)(void)a6st_master_open();
 if(image_ready&&a6sec_pass&&(int32_t)a6sec_init.x0==0&&Ace6IoWindowOpen(&a6ct_window,&a6gc_map_ops,0x3da0000,0x40000,PAGE_SIZE)){
  rc=Ace6ContextRunStages(&a6ct_ops,&ace6_context_lease,&a6ct_survey,ace6_tree_lease.phase==1,(mode>=6&&mode<=23)?&a6st_stage:NULL);
  if(Ace6ContextCanReturn(&ace6_context_lease)&&Ace6StreamCanReturn(&ace6_stream_lease)&&!hakios_ace6_gpu_smmu_memory_active())
   (void)Ace6IoWindowClose(&a6ct_window,&a6gc_map_ops,a6ct_window.address,0x40000);
 }
 if(a6ci_memwrite_requested&&a6mw_retire(!rc&&Ace6ContextCanReturn(&ace6_context_lease)&&
  Ace6StreamCanReturn(&ace6_stream_lease)))rc=Ace6ContextIo;
 a6coh_report_log();
 const int boot_safe=(mode!=8&&mode!=9&&mode!=10&&mode!=11&&mode!=12&&mode!=13&&mode!=14&&mode!=15&&mode!=16&&mode!=17&&mode!=18&&mode!=19&&mode!=20&&mode!=21&&mode!=22&&mode!=23)||a6gb_finish();
 const int masters_safe=boot_safe&&((mode<6||mode>23)||a6st_master_close());
 if(mode>=6&&mode<=23)a6st_report();
 if(mode>=7&&mode<=23)a6gm_report();
#ifdef HAKIOS_ACE6_GPU_NATIVE_VM
 if(hakios_ace6_gpu_native_vm_enabled())a6nv_report();
#endif
 if(mode==8||mode==9||mode==10||mode==11||mode==12||mode==13||mode==14||mode==15||mode==16||mode==17||mode==18||mode==19||mode==20||mode==21||mode==22||mode==23)a6gb_report();
 if(mode==17||mode==18||mode==19||mode==20||mode==21||mode==22||mode==23){const Ace6CpMemoryReport *c=hakios_ace6_gpu_cp_memory_report();
  hakios_tl("ace6-cpmem: phase=%u enabled=%u prepared=%u published=%u checked=%u released=%u code=%u active=%u\n",c->phase,c->enabled,c->prepared,c->published,c->checked,c->released,c->code,c->active);
  hakios_tl("ace6-cpmem: bytes=%u tables=%u sqe=%u aqe=%u table-pa=%x:%x data-pa=%x:%x\n",c->bytes,c->table_bytes,c->sqe_bytes,c->aqe_bytes,c->table_hi,c->table_lo,c->data_hi,c->data_lo);
  if(mode==20||mode==21||mode==22||mode==23)hakios_tl("ace6-cpmem: execution-armed=%u stopped=%u immutable=%u mutable=%u\n",c->execution_armed,c->execution_stopped,c->immutable_checked,c->mutable_bytes);
  if(mode==21||mode==22||mode==23)hakios_tl("ace6-cpmem: secure-armed=%u secure-completed=%u\n",c->secure_armed,c->secure_completed);
  if(mode==22||mode==23){
   hakios_tl("ace6-cpmem: post-armed=%u committed=%u checked=%u hash=%x\n",c->post_armed,c->post_committed,c->post_checked,c->post_hash);
   hakios_tl("ace6-cpmem: post-retired=%u retire-hash=%x immutable=%u mutable=%u\n",c->post_retired,c->post_retire_hash,c->immutable_checked,c->mutable_bytes);
  }
  for(unsigned k=0;k<6;++k){const Ace6CpRange *r=&Ace6CpRanges[k];hakios_tl("ace6-cpmem: range=%u iova=%llx bytes=%x offset=%x perm=%x\n",k,(unsigned long long)r->iova,r->bytes,r->offset,r->permissions);}
 }
 const Ace6SmmuContextLease *s=&ace6_context_lease;
 for(unsigned n=0;n<2;++n){const Ace6SmmuContextBank *b=&s->bank[n];
  hakios_tl("ace6-gpu-context: bank=%u asid=%u iova=%llx tables=%llx data=%llx table-pages=%lu leaf-pages=%lu walked=%u cleared=%u\n",b->bank,b->asid,(unsigned long long)b->iova,(unsigned long long)b->backing.table_physical,(unsigned long long)b->backing.data_physical,(unsigned long)b->tables.table_pages,(unsigned long)b->tables.leaf_pages,b->walked,b->cleared);
  hakios_tl("ace6-gpu-context: bank=%u SCTLR=%x TCR=%x TCR2=%x CBAR=%x CBA2R=%x TTBR0=%llx TTBR1=%llx MAIR=%x:%x ACTLR=%x FSR=%x mismatch=%x\n",b->bank,b->seen.sctlr,b->seen.tcr,b->seen.tcr2,b->seen.cbar,b->seen.cba2r,(unsigned long long)b->seen.ttbr0,(unsigned long long)b->seen.ttbr1,b->seen.mair1,b->seen.mair0,b->actlr,b->fsr,b->mismatch);
 }
 hakios_tl("ace6-gpu-context: rc=%d step=%u phase=%u groups=%u prepared=%x mutated=%x enabled=%x completed=%x released=%u syncs=%u polls=%u quarantine=%u last=%x got=%x expected=%x\n",rc,s->step,s->phase,a6ct_survey.groups,s->prepared,s->mutated,s->enabled,s->completed,s->released,s->syncs,s->polls,s->quarantines,s->last_offset,s->last_value,s->expected);
 hakios_tl("ace6-gpu-context: reads=%u writes32=%u writes64=%u denied=%u maps=%u releases=%u active=%u errors=%u memory=%u can-return=%u stream-writes=%u fault-clears=0\n",a6ct_reads,a6ct_w32,a6ct_w64,a6ct_bad,a6ct_window.maps,a6ct_window.releases,a6ct_window.active,a6ct_window.errors,hakios_ace6_gpu_smmu_memory_active(),Ace6ContextCanReturn(s),ace6_stream_lease.writes);
 const int safe=masters_safe&&Ace6ContextCanReturn(s)&&Ace6StreamCanReturn(&ace6_stream_lease)&&Ace6GmuStageCanReturn(&ace6_gmu_stage)&&!hakios_ace6_gpu_smmu_memory_active()&&!a6ct_window.active;
 const int pass=!rc&&s->completed==3&&s->released==2&&s->syncs==4&&!a6ct_bad&&!a6ct_window.errors&&safe;
 if(mode>=6&&mode<=23)hakios_tl("ACE6 GPU SMMU CONTEXT %s; two banks cycled; stream lifecycle reported separately.\n",pass?"PASS":"BLOCKED");
 else hakios_tl("ACE6 GPU SMMU CONTEXT %s; two banks cycled; no streams routed or GPU submission.\n",pass?"PASS":"BLOCKED");return safe;
}
