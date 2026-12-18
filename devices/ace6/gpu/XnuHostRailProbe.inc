/* SPDX-License-Identifier: MIT */
#include <mach/mach_types.h>
#include <mach/vm_param.h>
#include <vm/memory_types.h>
#include <arm/memory_types.h>
extern vm_offset_t ml_io_map_unmappable(vm_offset_t,vm_size_t,unsigned int);
extern void ml_io_unmap(vm_offset_t,vm_size_t);
static Ace6IoWindow a6hr_db_window,a6hr_rsc_window;
static Sm8750CmdDb a6hr_db;
static Sm8750RpmhResources a6hr_resources;
static Sm8750RpmhHost a6hr_host;
static unsigned a6hr_reads,a6hr_writes,a6hr_denied,a6hr_delays;
static unsigned a6hr_ready;
int hakios_ace6_gpu_host_rails_ready(void);
int hakios_ace6_gpu_host_rails_ready(void)
{
    const Ace6RpmhBridge *s=hakios_ace6_gpu_rpmh_state();
    return __atomic_load_n(&a6hr_ready,__ATOMIC_ACQUIRE)&&!__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE)&&
           !__atomic_load_n(&s->quarantines,__ATOMIC_ACQUIRE);
}
static uintptr_t a6hr_map(void *p,uint64_t pa,uint64_t bytes){(void)p;return ml_io_map_unmappable(pa,bytes,VM_WIMG_IO);}
static int a6hr_unmap(void *p,uintptr_t base,uint64_t bytes){(void)p;ml_io_unmap(base,bytes);return 0;}
static const Ace6IoWindowOps a6hr_maps={NULL,a6hr_map,a6hr_unmap};
static uint32_t a6hr_db_read(void *p,uint32_t offset)
{
    (void)p;if(!a6hr_db_window.active||(offset&3)||offset>=Sm8750CmdDbBytes){a6hr_denied++;return UINT32_MAX;}
    __asm__ volatile("dsb sy":::"memory");
    const uint32_t value=*(volatile const uint32_t *)(a6hr_db_window.address+offset);
    __asm__ volatile("dsb sy":::"memory");return value;
}
static uint32_t a6hr_read(void *p,uint32_t offset)
{
    (void)p;lck_mtx_assert(&hakios_rsc_lock,LCK_MTX_ASSERT_OWNED);
    if(!a6hr_rsc_window.active||(offset&3)||offset>=0x1800){a6hr_denied++;return UINT32_MAX;}
    __asm__ volatile("dsb sy":::"memory");
    const uint32_t value=*(volatile const uint32_t *)(a6hr_rsc_window.address+offset);
    __asm__ volatile("dsb sy":::"memory");a6hr_reads++;return value;
}
static void a6hr_write(void *p,uint32_t offset,uint32_t value)
{
    (void)p;lck_mtx_assert(&hakios_rsc_lock,LCK_MTX_ASSERT_OWNED);
    const Ace6RpmhBridge *s=hakios_ace6_gpu_rpmh_state();
    const unsigned kind=Ace6RpmhRegister(&s->journal,offset);
    if(!a6hr_rsc_window.active||(offset&3)||offset>=0x1800||(kind!=1&&kind!=2)){a6hr_denied++;return;}
    *(volatile uint32_t *)(a6hr_rsc_window.address+offset)=value;
    __asm__ volatile("dsb sy":::"memory");a6hr_writes++;
}
static void a6hr_delay(void *p,unsigned us){(void)p;a6hr_delays++;delay_for_interval(us,NSEC_PER_USEC);}
static const Sm8750RpmhIo a6hr_rsc_io={NULL,a6hr_read,a6hr_write,a6hr_delay};
static void ace6_gpu_host_rail_probe(void)
{
    if(!hakios_ace6_gpu_rpmh_background_begin()){hakios_tl("ACE6 GPU HOST RAILS BLOCKED; admission closed.\n");return;}
    int copy=Sm8750RpmhIoError,parsed=Sm8750RpmhArgument,status=Sm8750RpmhArgument;
    Ace6HostRailReport report={0};
    uintptr_t db=Ace6IoWindowOpen(&a6hr_db_window,&a6hr_maps,0x81c60000,Sm8750CmdDbBytes,PAGE_SIZE);
    if(db){
        const Sm8750RpmhIo io={NULL,a6hr_db_read,NULL,NULL};
        copy=Sm8750CmdDbCopy(&io,&a6hr_db);
        if(!copy)parsed=Sm8750RpmhResourcesParse(&a6hr_db,&a6hr_resources);
        (void)Ace6IoWindowClose(&a6hr_db_window,&a6hr_maps,db,Sm8750CmdDbBytes);
    }
    bzero(&a6hr_db,sizeof a6hr_db);
    if(!copy&&!parsed&&!a6hr_db_window.active&&!a6hr_db_window.errors){
        if(Ace6IoWindowOpen(&a6hr_rsc_window,&a6hr_maps,0x16520000,0x10000,PAGE_SIZE)){
            Sm8750RpmhHostInit(&a6hr_host,&a6hr_rsc_io,&a6hr_resources);
            status=Ace6HostRailRun(&a6hr_host,&report);
        }
    }
    const Ace6RpmhBridge *s=hakios_ace6_gpu_rpmh_state();
    /* A retained/triggered TCS must keep its mapping and background admission. */
    if(!__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE)&&a6hr_rsc_window.active)
        (void)Ace6IoWindowClose(&a6hr_rsc_window,&a6hr_maps,a6hr_rsc_window.address,0x10000);
    if(!a6hr_db_window.active&&!a6hr_rsc_window.active)hakios_ace6_gpu_rpmh_background_end();
    const int pass=!copy&&!parsed&&!status&&report.passed&&!a6hr_denied&&s->transactions==1&&s->restores==1&&
        !s->quarantines&&!s->journal.denied&&!a6hr_db_window.errors&&!a6hr_rsc_window.errors&&hakios_ace6_gpu_rpmh_can_return();
    __atomic_store_n(&a6hr_ready,(unsigned)pass,__ATOMIC_RELEASE);
    hakios_tl("ace6-gpu-rails: db=%d parse=%d failed=%u rc=%d repeat=%d idempotent=%u\n",copy,parsed,a6hr_resources.failed,status,report.repeat,report.idempotent);
    hakios_tl("ace6-gpu-rails: MX addr=%x hlvl=%u vlvl=%x CX addr=%x hlvl=%u vlvl=%x held=%x sent=%u\n",a6hr_resources.mx.addr,report.mx,report.mx_vlvl,a6hr_resources.cx.addr,report.cx,report.cx_vlvl,a6hr_host.held,a6hr_host.sent);
    hakios_tl("ace6-gpu-rails: HW=%x CONFIG=%x tcs=%u step=%u status=%x commands=%x/%x polls=%u irq=%x\n",a6hr_host.last.hardware,a6hr_host.last.config,a6hr_host.last.tcs,a6hr_host.last.step,a6hr_host.last.status,a6hr_host.last.command[0],a6hr_host.last.command[1],a6hr_host.last.polls,a6hr_host.last.irq_status);
    hakios_tl("ace6-gpu-rails: phase=%u locks=%u transactions=%u restores=%u quarantines=%u journal=%u denied=%u background=%u\n",__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE),s->locks,s->transactions,s->restores,s->quarantines,s->journal.count,s->journal.denied,__atomic_load_n(&s->background,__ATOMIC_ACQUIRE));
    hakios_tl("ace6-gpu-rails: reads=%u writes=%u denied=%u waits=%u MAP db=%u/%u rsc=%u/%u active=%u errors=%u can-return=%u\n",a6hr_reads,a6hr_writes,a6hr_denied,a6hr_delays,a6hr_db_window.maps,a6hr_db_window.releases,a6hr_rsc_window.maps,a6hr_rsc_window.releases,a6hr_db_window.active+a6hr_rsc_window.active,a6hr_db_window.errors+a6hr_rsc_window.errors,hakios_ace6_gpu_rpmh_can_return());
    hakios_tl("ACE6 GPU HOST RAILS %s; TCS restored, shared top votes retained until reset; no GPU or GMU started.\n",pass?"PASS":"BLOCKED");
    hakios_ace6_gpu_inputs_schedule_return();
}
