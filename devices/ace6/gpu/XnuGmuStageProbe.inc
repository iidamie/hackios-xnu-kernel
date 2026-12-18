/* SPDX-License-Identifier: MIT */
static int a6st_master_idle(void *);
static Ace6IoWindow a6gm_tcm_window;
static unsigned a6gm_bad;
static int a6gm_address_allowed(uint32_t at)
{
 const Ace6GmuStageLease *s=&ace6_gmu_stage;
 if(!a6gm_tcm_window.active||s->phase!=1||!s->image||s->block_index>=s->image->count||at<0x3d6d000||at-0x3d6d000>=0x8000||at&3)return 0;
 const Ace6GmuBlock *b=&s->image->block[s->block_index];const uint32_t base=Ace6GmuTcmPhysical(b);
 return b->target<2&&b->bytes>=4&&at>=base&&at-base<=b->bytes-4;
}
static int a6gm_read(void *p,uint32_t at,uint32_t *value)
{
 (void)p;if(!value||!a6gm_address_allowed(at)){a6gm_bad++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("ldr %w0, [%1]" : "=&r"(*value) : "r"(a6gm_tcm_window.address+at-0x3d6d000) : "memory");
 __asm__ volatile("dsb sy":::"memory");return 0;
}
static int a6gm_write(void *p,uint32_t at,uint32_t value)
{
 (void)p;if(!a6gc_thread(NULL)||!a6gm_address_allowed(at)||!Ace6GmuStageWriteAllowed(&ace6_gmu_stage,at,value)){a6gm_bad++;return -1;}
 __asm__ volatile("dsb sy":::"memory");
 __asm__ volatile("str %w0, [%1]" : "+r"(value) : "r"(a6gm_tcm_window.address+at-0x3d6d000) : "memory");
 __asm__ volatile("dsb sy":::"memory");return 0;
}
static const Ace6GmuStageOps a6gm_ops={NULL,a6st_master_idle,a6gm_read,a6gm_write};
static int ace6_gpu_gmu_stage_work(Ace6SmmuContextLease *c)
{
 const Ace6GmuImage *g=hakios_ace6_gpu_gmu_memory_profile();
 const int detached=Ace6StreamCanReturn(&ace6_stream_lease)&&ace6_stream_lease.step==60;
 const int retained=ace6_stream_lease.phase==1&&ace6_stream_lease.step==30&&ace6_stream_lease.routed==7&&!ace6_stream_lease.faulted;
 if(!g||(!detached&&!retained)||c->enabled!=3||c->prepared!=3)return 1;
 if(Ace6IoWindowOpen(&a6gm_tcm_window,&a6gc_map_ops,0x3d6d000,0x8000,PAGE_SIZE))
  (void)Ace6GmuStageRun(&a6gm_ops,&ace6_gmu_stage,g,(const uint8_t *)c->bank[1].backing.data,c->bank[1].backing.data_bytes);
 if(Ace6GmuStageCanReturn(&ace6_gmu_stage)&&a6gm_tcm_window.active)
  (void)Ace6IoWindowClose(&a6gm_tcm_window,&a6gc_map_ops,a6gm_tcm_window.address,0x8000);
 return Ace6GmuStageCanReturn(&ace6_gmu_stage)&&!a6gm_tcm_window.active;
}
static void a6gm_report(void)
{
 const Ace6GmuImage *g=hakios_ace6_gpu_gmu_memory_profile();const Ace6GmuStageLease *s=&ace6_gmu_stage;
 if(g)for(unsigned n=0;n<g->regions;++n){const Ace6GmuRegion *r=&g->region[n];
  hakios_tl("ace6-gmu-stage: region=%u iova=%x bytes=%x offset=%x perm=%x physical=%llx\n",n,r->iova,r->bytes,r->offset,r->permissions,(unsigned long long)(ace6_context_lease.bank[1].backing.data_physical+r->offset));
 }
 hakios_tl("ace6-gmu-stage: image=%u blocks=%u metadata=%u data=%u regions=%u backing=%u tables=%u\n",g?g->bytes:0,g?g->count:0,g?g->metadata:0,g?g->data:0,g?g->regions:0,g?g->data_bytes:0,g?g->table_bytes:0);
 hakios_tl("ace6-gmu-stage: rc=%u step=%u phase=%u tcm-blocks=%u writes=%u reads=%u verified=%u ddr-checked=%u idle-checks=%u\n",s->code,s->step,s->phase,s->blocks,s->writes,s->reads,s->verified,s->ddr_checked,s->idle_checks);
 hakios_tl("ace6-gmu-stage: core=%x pwr=%x hfi=%x denied=%u quarantine=%u last=%x got=%x expected=%x\n",s->core,s->pwr,s->hfi,a6gm_bad,s->quarantines,s->last_offset,s->got,s->expected);
 hakios_tl("ace6-gmu-stage: maps=%u releases=%u active=%u errors=%u memory=%u reset-writes=0 executed=0\n",a6gm_tcm_window.maps,a6gm_tcm_window.releases,a6gm_tcm_window.active,a6gm_tcm_window.errors,hakios_ace6_gpu_smmu_memory_active());
 const int pass=g&&s->step==4&&!s->code&&s->writes&&s->writes==s->verified&&s->reads==s->verified&&s->ddr_checked==g->data_bytes&&!s->quarantines&&!a6gm_bad&&a6gm_tcm_window.maps==1&&a6gm_tcm_window.releases==1&&!a6gm_tcm_window.active&&!a6gm_tcm_window.errors&&!hakios_ace6_gpu_smmu_memory_active()&&Ace6GmuStageCanReturn(s);
 hakios_tl("ACE6 GMU STAGING %s; firmware read back; CM3 held in reset.\n",pass?"PASS":"BLOCKED");
}
