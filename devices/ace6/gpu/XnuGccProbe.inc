/* SPDX-License-Identifier: MIT */
#include <mach/mach_types.h>
#include <mach/vm_param.h>
#include <machine/machine_routines.h>
#include <kern/clock.h>
#include <vm/memory_types.h>
#include <arm/memory_types.h>
#include <pexpert/pexpert.h>
extern vm_offset_t ml_io_map_unmappable(vm_offset_t,vm_size_t,unsigned int);
extern void ml_io_unmap(vm_offset_t,vm_size_t);
extern void hakios_tl(const char *,...) __printflike(1,2);
extern int hakios_ace6_gpu_rpmh_background_begin(void);
extern void hakios_ace6_gpu_rpmh_background_end(void);
extern int hakios_ace6_gpu_rpmh_can_return(void);
extern void hakios_ace6_gpu_inputs_schedule_return(void);
static Ace6IoWindow a6gc_window;
static unsigned a6gc_reads,a6gc_writes,a6gc_bad;
static uintptr_t a6gc_alloc(void *p,uint64_t pa,uint64_t bytes){(void)p;return ml_io_map_unmappable(pa,bytes,VM_WIMG_IO);}
static int a6gc_free(void *p,uintptr_t base,uint64_t bytes){(void)p;ml_io_unmap(base,bytes);return 0;}
static const Ace6IoWindowOps a6gc_map_ops={NULL,a6gc_alloc,a6gc_free};
static int a6gc_mmio_read(void *p,unsigned block,uint32_t offset,uint32_t *out)
{
    (void)p;
    if(!a6gc_window.active||block!=Sm8750GpuGcc||!out||(offset!=0&&offset!=0x10&&offset!=0x14&&offset!=0x52000)){a6gc_bad++;return -1;}
    if(offset==0x52000&&__atomic_load_n(&sm8750_gcc_vote_owner,__ATOMIC_ACQUIRE)!=Ace6GccLeaseOwner){a6gc_bad++;return -1;}
    __asm__ volatile("dsb sy":::"memory");*out=*(volatile const uint32_t *)(a6gc_window.address+offset);
    __asm__ volatile("dsb sy":::"memory");a6gc_reads++;return 0;
}
static int a6gc_mmio_write(void *p,unsigned block,uint32_t offset,uint32_t value)
{
    uint32_t before;
    if(block!=Sm8750GpuGcc||offset!=0x52000||a6gc_mmio_read(p,block,offset,&before)||((before^value)&~Ace6GccMask)){a6gc_bad++;return -1;}
    *(volatile uint32_t *)(a6gc_window.address+offset)=value;
    __asm__ volatile("dsb sy":::"memory");a6gc_writes++;return 0;
}
static int a6gc_delay_us(void *p,unsigned us){(void)p;delay_for_interval(us,NSEC_PER_USEC);return 0;}
static Sm8750GpuPowerIo a6gc_probe_io={&a6gc_window,a6gc_mmio_read,a6gc_mmio_write,a6gc_delay_us};
void hakios_ace6_gpu_clock_init(void);
static void ace6_gpu_cx_probe(void);
static void ace6_gpu_tree_probe(void);
void hakios_ace6_gpu_clock_init(void)
{
    uint32_t enabled=0;PE_parse_boot_argn("ace6_gpu_clock",&enabled,sizeof enabled);
    if(enabled==2){ace6_gpu_cx_probe();return;}
    if(enabled==3){ace6_gpu_tree_probe();return;}
    if(enabled==4){ace6_gpu_tree_probe();return;}
    if(enabled==5){ace6_gpu_tree_probe();return;}
    if(enabled==6){ace6_gpu_tree_probe();return;}
    if(enabled==7){ace6_gpu_tree_probe();return;}
    if(enabled==8||enabled==9||enabled==10||enabled==11||enabled==12||enabled==13||enabled==14||enabled==15||enabled==16||enabled==17||enabled==18||enabled==19||enabled==20||enabled==21||enabled==22||enabled==23){ace6_gpu_tree_probe();return;}
    if(enabled!=1)return;
    if(!hakios_ace6_gpu_rpmh_background_begin()){hakios_tl("ACE6 GCC VOTE BLOCKED; return admission closed.\n");return;}
    const uint64_t physical=0x100000,logical=0x1f4200;
    uintptr_t address=Ace6IoWindowOpen(&a6gc_window,&a6gc_map_ops,physical,logical,PAGE_SIZE);
    uint32_t mode=0,l=0,alpha=0;int prerequisites=0;
    if(address)prerequisites=!a6gc_mmio_read(NULL,0,0,&mode)&&!a6gc_mmio_read(NULL,0,0x10,&l)&&!a6gc_mmio_read(NULL,0,0x14,&alpha)&&
                               (mode&0x80000000u)&&(l&0xffff)==0x1f&&(alpha&0xffff)==0x4000;
    Sm8750GpuPowerTrace trace={0};trace.step=Sm8750GpuStepGpll0;
    Sm8750GpuPowerStatus on=Sm8750GpuPowerArgument,off=Sm8750GpuPowerArgument;
    if(prerequisites){
        on=Sm8750GpuGpll0VoteOwned(&a6gc_probe_io,&trace,Ace6GccMask);
        if(on==Sm8750GpuPowerOk){(void)a6gc_delay_us(NULL,10);off=Sm8750GpuGpll0VoteOwned(&a6gc_probe_io,&trace,0);}
    }
    uint32_t state[7]={0},vote[7]={0},stats[7]={0};
    int snapshot=Ace6GccSnapshot(&ace6_gcc_lease,0,state)&&Ace6GccSnapshot(&ace6_gcc_lease,1,vote)&&Ace6GccSnapshot(&ace6_gcc_lease,2,stats);
    if(hakios_ace6_gpu_clock_can_return()&&a6gc_window.active)(void)Ace6IoWindowClose(&a6gc_window,&a6gc_map_ops,address,logical);
    if(!a6gc_window.active)hakios_ace6_gpu_rpmh_background_end();
    const int pass=prerequisites&&!on&&!off&&snapshot&&vote[3]==7&&((vote[0]^vote[2])&Ace6GccMask)==0&&
                   (vote[1]&Ace6GccMask)==Ace6GccMask&&!state[0]&&!state[1]&&!state[2]&&!state[4]&&!stats[4]&&
                   !a6gc_bad&&!a6gc_window.active&&!a6gc_window.errors&&hakios_ace6_gpu_rpmh_can_return();
    hakios_tl("ace6-gpu-gcc: prerequisites=%u MODE=%x L=%x ALPHA=%x on=%u off=%u\n",prerequisites,mode,l,alpha,on,off);
    hakios_tl("ace6-gpu-gcc: before=%x on=%x after=%x valid=%x added=%x borrowed=%x writes=%u\n",vote[0],vote[1],vote[2],vote[3],stats[0],stats[1],vote[4]);
    hakios_tl("ace6-gpu-gcc: phase=%u held=%u own=%x rc=%d locks=%u busy=%u quarantines=%u peer=%x\n",state[0],state[1],state[2],(int32_t)state[4],stats[2],stats[3],stats[4],__atomic_load_n(&sm8750_gcc_vote_owner,__ATOMIC_ACQUIRE));
    hakios_tl("ace6-gpu-gcc: MMIO reads=%u writes=%u bad=%u MAP span=%llx releases=%u active=%u errors=%u can-return=%u\n",a6gc_reads,a6gc_writes,a6gc_bad,
              (unsigned long long)a6gc_window.span,a6gc_window.releases,a6gc_window.active,a6gc_window.errors,hakios_ace6_gpu_clock_can_return());
    hakios_tl("ACE6 GCC VOTE %s; requested bits restored, no GPU domain or GMU started.\n",pass?"PASS":"BLOCKED");
    hakios_ace6_gpu_inputs_schedule_return();
}
