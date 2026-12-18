/* SPDX-License-Identifier: MIT */
#include <pexpert/pexpert.h>
extern "C" void hakios_tl(const char *,...) __printflike(1,2);
extern "C" void hakios_ace6_gpu_inputs_schedule_return(void);
struct Ace6SpiPulse {
    uint32_t id,hits,irq_context;
    uint64_t mpidr;
    IOReturn mask_status;
};
static Ace6SpiPulse ace6_spi_pulse[2];
static void ace6_spi_pulse_handler(void *p){
    auto *r=static_cast<Ace6SpiPulse *>(p);
    __atomic_store_n(&r->mask_status,armcpu_spi_disable(r->id),__ATOMIC_RELEASE);
    __atomic_store_n(&r->mpidr,__builtin_arm_rsr64("MPIDR_EL1"),__ATOMIC_RELEASE);
    __atomic_store_n(&r->irq_context,ml_at_interrupt_context()?1u:0u,__ATOMIC_RELEASE);
    __atomic_fetch_add(&r->hits,1,__ATOMIC_RELEASE);
}
static bool ace6_spi_probe_cycle(unsigned cycle,uint32_t id,const gic_v3_spi_state &original){
    bool edge=cycle!=0;auto &event=ace6_spi_pulse[cycle];event.id=id;
    uint32_t bits=0;uint64_t router=0,writer=0;
    IOReturn attach=armcpu_spi_attach(id,edge,ace6_spi_pulse_handler,&event,&bits,&router);
    IOReturn disable=kIOReturnNotReady,enable=kIOReturnNotReady;int pend=Ace6SpiNotReady;
    gic_v3_spi_state queued{},after{};uint64_t count=0;bool pass=attach==kIOReturnSuccess;
    if(pass)pass=bits==(edge?0xa007u:0xa003u)&&!__atomic_load_n(&event.hits,__ATOMIC_ACQUIRE);
    if(pass){disable=armcpu_spi_disable(id);pass=disable==kIOReturnSuccess;}
    if(pass){pend=ace6_spi_result(gic_v3_spi_diagnostic_pend(id,&writer));pass=pend==Ace6SpiOk;}
    if(pass)pass=gic_v3_spi_snapshot(id,&queued)==KERN_SUCCESS&&queued.owned&&!queued.enabled&&queued.pending&&!queued.active;
    if(pass){
        enable=armcpu_spi_enable(id);pass=enable==kIOReturnSuccess;
        for(unsigned n=0;pass&&n<200&&!__atomic_load_n(&event.hits,__ATOMIC_ACQUIRE);n++)IOSleep(1);
        count=armcpu_spi_count(id);
        pass=pass&&__atomic_load_n(&event.hits,__ATOMIC_ACQUIRE)==1&&count==1&&__atomic_load_n(&event.mask_status,__ATOMIC_ACQUIRE)==kIOReturnSuccess&&__atomic_load_n(&event.irq_context,__ATOMIC_ACQUIRE);
    }
    int detached=attach==kIOReturnSuccess?(int)hakios_ace6_gpu_spi_detach(id):(int)kIOReturnNotReady;
    bool restored=gic_v3_spi_snapshot(id,&after)==KERN_SUCCESS&&Ace6SpiBridge::same(original,after);
    pass=pass&&detached==Ace6SpiOk&&restored&&ace6_spi_bridge.can_return();
    const uint64_t affinity=UINT64_C(0xff00ffffff);
    bool route_match=!(router&(UINT64_C(1)<<31))&&(router&affinity)==(__atomic_load_n(&event.mpidr,__ATOMIC_ACQUIRE)&affinity);
    hakios_tl("ace6-gpu-irq: cycle=%u id=%u edge=%u attach=%x readback=%x router=%llx\n",cycle,id,edge?1u:0u,attach,bits,(unsigned long long)router);
    hakios_tl("ace6-gpu-irq: cycle=%u disable=%x pend=%d queued=%u/%u enable=%x hits=%u count=%llu\n",cycle,disable,pend,queued.enabled,queued.pending,enable,__atomic_load_n(&event.hits,__ATOMIC_ACQUIRE),(unsigned long long)count);
    hakios_tl("ace6-gpu-irq: cycle=%u in_irq=%u mask=%x MPIDR=%llx detach=%d restored=%u pass=%u\n",cycle,__atomic_load_n(&event.irq_context,__ATOMIC_ACQUIRE),__atomic_load_n(&event.mask_status,__ATOMIC_ACQUIRE),(unsigned long long)__atomic_load_n(&event.mpidr,__ATOMIC_ACQUIRE),detached,restored?1u:0u,pass?1u:0u);
    hakios_tl("ace6-gpu-irq: cycle=%u writer=%llx router_affinity_match=%u (observation only)\n",cycle,(unsigned long long)writer,route_match?1u:0u);
    return pass;
}
extern "C" void hakios_ace6_gpu_irq_init(void);
extern "C" void hakios_ace6_gpu_irq_init(void){
    uint32_t enabled=0;PE_parse_boot_argn("ace6_gpu_irq",&enabled,sizeof(enabled));if(enabled!=1)return;
    const uint32_t id=ACE6_GPU_IRQ_GPU;gic_v3_spi_state original{};
    kern_return_t status=gic_v3_spi_snapshot(id,&original);
    uint32_t ctlr=0,typer=0,targets=0;kern_return_t info=gic_v3_spi_platform_info(id,&ctlr,&typer,&targets);
    hakios_tl("ace6-gpu-irq: platform status=%d CTLR=%x TYPER=%x TARGETS=%x ICC_CTLR=%llx\n",info,ctlr,typer,targets,(unsigned long long)__builtin_arm_rsr64("ICC_CTLR_EL1"));
    hakios_tl("ace6-gpu-irq: initial id=%u status=%d G=%u M=%u E=%u P=%u A=%u C=%u priority=%x router=%llx owned=%u\n",
              id,status,original.group,original.modifier,original.enabled,original.pending,original.active,original.config,original.priority,(unsigned long long)original.router,original.owned);
    bool pass=status==KERN_SUCCESS&&!original.enabled&&!original.pending&&!original.active&&!original.owned;
    if(pass)pass=ace6_spi_probe_cycle(0,id,original);
    if(pass)pass=ace6_spi_probe_cycle(1,id,original);
    hakios_tl("ACE6 GPU IRQ BRIDGE %s; GIC software pulses only, no GPU source enabled.\n",pass?"PASS":"BLOCKED");
    hakios_tl("ace6-gpu-irq: can_return=%u GPU-origin interrupt not tested.\n",ace6_spi_bridge.can_return()?1u:0u);
    hakios_ace6_gpu_inputs_schedule_return();
}
