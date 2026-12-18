/* SPDX-License-Identifier: MIT */
#include <mach/mach_types.h>
#include <mach/vm_param.h>
#include <machine/machine_routines.h>
#include <vm/memory_types.h>
#include <arm/memory_types.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/clock.h>
#include <pexpert/pexpert.h>
extern lck_mtx_t hakios_rsc_lock;
extern vm_offset_t ml_io_map_unmappable(vm_offset_t,vm_size_t,unsigned int);
extern void ml_io_unmap(vm_offset_t,vm_size_t);
extern void hakios_tl(const char *,...) __printflike(1,2);
extern int hakios_ace6_gpu_rpmh_background_begin(void);
extern void hakios_ace6_gpu_rpmh_background_end(void);
extern int hakios_ace6_gpu_rpmh_can_return(void);
extern void hakios_ace6_gpu_inputs_schedule_return(void);
static Ace6PowerSurveyReport ace6_power_survey;
static Ace6IoWindow aps_windows[Ace6SurveyBlocks];
static uintptr_t aps_allocate(void *p,uint64_t pa,uint64_t bytes)
{
    (void)p;return ml_io_map_unmappable(pa,bytes,VM_WIMG_IO);
}
static int aps_release(void *p,uintptr_t base,uint64_t span)
{
    (void)p;ml_io_unmap(base,span);return 0;
}
static const Ace6IoWindowOps aps_window_ops={NULL,aps_allocate,aps_release};
static int aps_lock(void *p)
{
    (void)p;if(ml_at_interrupt_context()||!ml_get_interrupts_enabled())return 0;
    for(unsigned n=0;n<200;++n){
        if(lck_mtx_try_lock(&hakios_rsc_lock))return 1;
        assert_wait_timeout((event_t)&ace6_power_survey,THREAD_UNINT,1,NSEC_PER_MSEC);
        thread_block(THREAD_CONTINUE_NULL);
    }return 0;
}
static void aps_unlock(void *p){(void)p;lck_mtx_unlock(&hakios_rsc_lock);}
static uintptr_t aps_map(void *p,unsigned block,uint64_t pa,uint64_t bytes)
{
    (void)p;if(block>=Ace6SurveyBlocks)return 0;
    return Ace6IoWindowOpen(&aps_windows[block],&aps_window_ops,pa,bytes,PAGE_SIZE);
}
static void aps_unmap(void *p,unsigned block,uintptr_t address,uint64_t bytes)
{
    (void)p;if(block>=Ace6SurveyBlocks)return;
    (void)Ace6IoWindowClose(&aps_windows[block],&aps_window_ops,address,bytes);
}
static int aps_read(void *p,unsigned block,uintptr_t va,uint32_t offset,uint32_t *out)
{
    (void)p;if(block==Ace6SurveyRsc)lck_mtx_assert(&hakios_rsc_lock,LCK_MTX_ASSERT_OWNED);
    __asm__ volatile("dsb sy":::"memory");*out=*(volatile const uint32_t *)(va+offset);
    __asm__ volatile("dsb sy":::"memory");return 0;
}
static void aps_phase(void *p,unsigned phase)
{
    (void)p;hakios_tl("ace6-gpu-survey: phase=%u (1=locked-RSC 2=GCC 3=enabled-AHB-GPUCC 4=released)\n",phase);
}
void hakios_ace6_gpu_power_survey_init(void);
void hakios_ace6_gpu_power_survey_init(void)
{
    uint32_t enabled=0;PE_parse_boot_argn("ace6_gpu_survey",&enabled,sizeof enabled);if(enabled!=1)return;
    if(!hakios_ace6_gpu_rpmh_background_begin()){
        hakios_tl("ACE6 GPU POWER SURVEY BLOCKED; return admission closed.\n");return;
    }
    const Ace6PowerSurveyOps ops={NULL,aps_lock,aps_unlock,aps_map,aps_unmap,aps_read,aps_phase};
    Ace6PowerSurveyRun(&ops,&ace6_power_survey);const Ace6PowerSurveyReport *r=&ace6_power_survey;
    if(r->rsc_metadata_count==2)hakios_tl("ace6-gpu-survey: RSC id=%x config=%x major=%u ntcs=%u ncmd=%u layout=%u\n",
              r->rsc_id,r->rsc_config,r->major,r->ntcs,r->ncmd,r->layout_supported);
    else hakios_tl("ace6-gpu-survey: RSC metadata incomplete valid=%u\n",r->rsc_metadata_count);
    if(r->rsc_complete&&r->layout_supported)hakios_tl("ace6-gpu-survey: RSC irq-enable=%x irq-status=%x\n",r->irq_enable,r->irq_status);
    if(r->rsc_complete&&r->layout_supported)for(unsigned s=0;s<3;++s){
        const Ace6SurveyTcs *t=&r->tcs[s];
        hakios_tl("ace6-gpu-survey: TCS=%u wait=%x control=%x status=%x enable=%x idle-candidate=%u\n",s,t->wait,t->control,t->status,t->enable,t->idle_candidate);
        for(unsigned n=0;n<r->ncmd;++n)hakios_tl("ace6-gpu-survey: TCS=%u CMD=%u msg=%x addr=%x data=%x status=%x\n",
            s,n,t->command[n][0],t->command[n][1],t->command[n][2],t->command[n][3]);
    }
    for(unsigned n=0;n<r->gcc_count;++n)
        hakios_tl("ace6-gpu-survey: GCC offset=%x value=%x\n",Ace6SurveyGccRegs[n],r->gcc[n]);
    for(unsigned n=0;n<r->gpucc_count;++n)
        hakios_tl("ace6-gpu-survey: GPUCC offset=%x value=%x\n",Ace6SurveyGpuCcRegs[n],r->gpucc[n]);
    unsigned active=0,errors=0;
    for(unsigned block=0;block<Ace6SurveyBlocks;++block){
        const Ace6IoWindow *w=&aps_windows[block];active+=w->active;errors+=w->errors;
        if(w->maps)hakios_tl("ace6-gpu-survey: MAP block=%u page=%llu physical=%llx logical=%llx span=%llx offset=%llx maps=%u releases=%u active=%u errors=%u\n",
            block,(unsigned long long)w->page_bytes,(unsigned long long)w->physical_base,
            (unsigned long long)w->logical_bytes,(unsigned long long)w->span,(unsigned long long)w->offset,
            w->maps,w->releases,w->active,w->errors);
    }
    if(!active)hakios_ace6_gpu_rpmh_background_end();
    hakios_tl("ace6-gpu-survey: valid RSC=%u GCC=%u GPUCC=%u\n",r->rsc_complete,r->gcc_count,r->gpucc_count);
    hakios_tl("ace6-gpu-survey: code=%u phase=%u maps=%u/%u reads=%u denied=%u common-lock=%u/%u gpucc-allowed=%u skipped-ahb=%u can-return=%u\n",
              r->code,r->phase,r->maps,r->unmaps,r->reads,r->denied,r->lock_acquired,r->lock_released,
              r->gpucc_read,r->gpucc_skipped_ahb_enable_not_observed,hakios_ace6_gpu_rpmh_can_return());
    hakios_tl("ACE6 GPU POWER SURVEY %s; read-only observations, no clock or rail changes.\n",
              r->code==Ace6SurveyComplete&&r->maps==r->unmaps&&!r->denied&&!active&&!errors&&hakios_ace6_gpu_rpmh_can_return()?"COMPLETE":"BLOCKED");
    hakios_ace6_gpu_inputs_schedule_return();
}
