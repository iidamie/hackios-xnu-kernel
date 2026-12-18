/* SPDX-License-Identifier: MIT */
extern int hakios_ace6_gpu_host_rails_ready(void);
static Ace6IoWindow a6cx_windows[2];
static unsigned a6cx_reads,a6cx_writes,a6cx_denied;
static int a6cx_allowed(unsigned block,uint32_t offset)
{
    if(block==Ace6CxGcc)return offset==0x71004;
    return block==Ace6CxGpuCc&&(offset==0||offset==4||offset==0x907c||offset==0x9314||
        offset==0x9080||offset==0x9084||offset==0x9094);
}
static int a6cx_read(void *p,unsigned block,uint32_t offset,uint32_t *out)
{
    (void)p;
    if(!out||!a6cx_allowed(block,offset)||!a6cx_windows[block].active){a6cx_denied++;return -1;}
    __asm__ volatile("dsb sy":::"memory");
    *out=*(volatile const uint32_t *)(a6cx_windows[block].address+offset);
    __asm__ volatile("dsb sy":::"memory");a6cx_reads++;return 0;
}
static int a6cx_write(void *p,unsigned block,uint32_t offset,uint32_t mask,uint32_t value)
{
    uint32_t current;
    if(block!=Ace6CxGpuCc||offset!=0x9080||!mask||(mask&~Ace6CxMask)||
       __atomic_load_n(&ace6_cx_lease.phase,__ATOMIC_ACQUIRE)!=3||a6cx_read(p,block,offset,&current)||current==UINT32_MAX){a6cx_denied++;return -1;}
    /* Status bits are live: merge only documented request/timing fields. */
    value=(current&~mask)|(value&mask);
    *(volatile uint32_t *)(a6cx_windows[block].address+offset)=value;
    __asm__ volatile("dsb sy":::"memory");a6cx_writes++;return 0;
}
static const Ace6CxOps a6cx_io={NULL,(uintptr_t)&a6cx_windows,a6gc_thread,a6cx_read,a6cx_write,a6gc_delay_us};
static void ace6_gpu_cx_probe(void)
{
    if(!hakios_ace6_gpu_rpmh_background_begin()){hakios_tl("ACE6 GPU CX DOMAIN BLOCKED; admission closed.\n");return;}
    const int rails=hakios_ace6_gpu_host_rails_ready();
    int on=Ace6CxPrerequisite,off=Ace6CxPrerequisite;uint32_t ahb=0;
    if(rails&&Ace6IoWindowOpen(&a6cx_windows[0],&a6gc_map_ops,0x100000,0x1f4200,PAGE_SIZE)&&
       !a6cx_read(NULL,0,0x71004,&ahb)&&ahb!=UINT32_MAX&&(ahb&1u)&&
       Ace6IoWindowOpen(&a6cx_windows[1],&a6gc_map_ops,0x3d90000,0x9800,PAGE_SIZE)){
        on=Ace6CxAcquire(&ace6_cx_lease,&a6cx_io,rails);
        /* Even an incomplete acquire must unwind its possibly changed fields. */
        off=Ace6CxRelease(&ace6_cx_lease,&a6cx_io);
    }
    if(Ace6CxCanReturn(&ace6_cx_lease))for(unsigned n=2;n>0;--n){
        Ace6IoWindow *w=&a6cx_windows[n-1];
        if(w->active)(void)Ace6IoWindowClose(w,&a6gc_map_ops,w->address,w->logical_bytes);
    }
    unsigned maps=0,releases=0,active=0,errors=0;
    for(unsigned n=0;n<2;++n){maps+=a6cx_windows[n].maps;releases+=a6cx_windows[n].releases;active+=a6cx_windows[n].active;errors+=a6cx_windows[n].errors;}
    if(!active)hakios_ace6_gpu_rpmh_background_end();
    const Ace6CxLease *s=&ace6_cx_lease;
    const int pass=rails&&!on&&!off&&s->valid==7&&s->restored&&s->power_on_seen&&!a6cx_denied&&
        !s->quarantines&&maps==2&&releases==2&&!active&&!errors&&hakios_ace6_gpu_clock_can_return()&&hakios_ace6_gpu_rpmh_can_return();
    hakios_tl("ace6-gpu-cx: rails=%u on=%d release=%d phase=%u restored=%u valid=%x\n",rails,on,off,__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE),s->restored,s->valid);
    hakios_tl("ace6-gpu-cx: AHB=%x CX_RESET=%x GMU_RESET=%x PLL_MODE=%x PLL_OPMODE=%x\n",s->ahb,s->cx_reset,s->gmu_reset,s->pll_mode,s->pll_opmode);
    hakios_tl("ace6-gpu-cx: GDSCR before=%x on=%x after=%x owned=%x borrowed=%u\n",s->before,s->on,s->after,s->last_owned,s->borrowed);
    hakios_tl("ace6-gpu-cx: HW before=%x on=%x CFG after=%x PWR_ON=%u polls=%u quarantines=%u\n",s->hw_before,s->hw_on,s->cfg_after,s->power_on_seen,s->polls,s->quarantines);
    hakios_tl("ace6-gpu-cx: MMIO reads=%u writes=%u denied=%u maps=%u releases=%u active=%u errors=%u can-return=%u\n",a6cx_reads,a6cx_writes,a6cx_denied,maps,releases,active,errors,hakios_ace6_gpu_clock_can_return());
    hakios_tl("ACE6 GPU CX DOMAIN %s; CX request fields restored; no PLL, RCG, GMU or GPU execution.\n",pass?"PASS":"BLOCKED");
    hakios_ace6_gpu_inputs_schedule_return();
}
