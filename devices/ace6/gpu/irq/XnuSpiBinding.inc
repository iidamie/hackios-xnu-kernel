/* SPDX-License-Identifier: MIT */
#include <IOKit/IOLib.h>
#include <machine/machine_routines.h>
#include <mach/mach_types.h>
extern "C" {
kern_return_t gic_v3_spi_snapshot(uint32_t,gic_v3_spi_state *);
kern_return_t gic_v3_spi_install_masked(uint32_t,bool,void (*)(void *,uint32_t),void *,uint32_t *);
kern_return_t gic_v3_spi_set_enabled_checked(uint32_t,bool);
kern_return_t gic_v3_spi_remove_checked(uint32_t);
kern_return_t gic_v3_spi_restore(const gic_v3_spi_state *);
kern_return_t gic_v3_spi_diagnostic_pend(uint32_t,uint64_t *);
kern_return_t gic_v3_spi_platform_info(uint32_t,uint32_t *,uint32_t *,uint32_t *);
uint64_t gic_v3_spi_count(uint32_t);
IOReturn armcpu_spi_attach(uint32_t,bool,void (*)(void *),void *,uint32_t *,uint64_t *);
IOReturn armcpu_spi_disable(uint32_t);
IOReturn armcpu_spi_enable(uint32_t);
uint64_t armcpu_spi_count(uint32_t);
IOReturn hakios_ace6_gpu_spi_detach(uint32_t);
int hakios_ace6_gpu_irq_can_return(void);
}
static int ace6_spi_result(kern_return_t r) {
    switch(r){case KERN_SUCCESS:return Ace6SpiOk;case KERN_INVALID_ARGUMENT:return Ace6SpiArgument;
    case KERN_NAME_EXISTS:return Ace6SpiBusy;case KERN_RESOURCE_SHORTAGE:return Ace6SpiNoResources;
    case KERN_OPERATION_TIMED_OUT:return Ace6SpiTimeout;default:return Ace6SpiIo;}
}
static IOReturn ace6_spi_ior(int r) {
    switch(r){case Ace6SpiOk:return kIOReturnSuccess;case Ace6SpiArgument:return kIOReturnBadArgument;
    case Ace6SpiBusy:return kIOReturnBusy;case Ace6SpiNoResources:return kIOReturnNoResources;
    case Ace6SpiNotReady:return kIOReturnNotReady;case Ace6SpiTimeout:return kIOReturnTimeout;default:return kIOReturnIOError;}
}
static int ace6_spi_snapshot(void *,uint32_t id,gic_v3_spi_state *s){return ace6_spi_result(gic_v3_spi_snapshot(id,s));}
static int ace6_spi_install(void *,uint32_t id,bool edge,void (*h)(void *,uint32_t),void *context,uint32_t *claimed){return ace6_spi_result(gic_v3_spi_install_masked(id,edge,h,context,claimed));}
static int ace6_spi_enabled(void *,uint32_t id,bool on){return ace6_spi_result(gic_v3_spi_set_enabled_checked(id,on));}
static int ace6_spi_remove(void *,uint32_t id){return ace6_spi_result(gic_v3_spi_remove_checked(id));}
static int ace6_spi_restore(void *,const gic_v3_spi_state *s){return ace6_spi_result(gic_v3_spi_restore(s));}
static uint64_t ace6_spi_count(void *,uint32_t id){return gic_v3_spi_count(id);}
static void ace6_spi_relax(void *){__asm__ volatile("yield");}
static const Ace6SpiOps ace6_spi_ops={nullptr,ace6_spi_snapshot,ace6_spi_install,ace6_spi_enabled,ace6_spi_remove,ace6_spi_restore,ace6_spi_count,ace6_spi_relax};
static Ace6SpiBridge ace6_spi_bridge(&ace6_spi_ops);
extern "C" IOReturn armcpu_spi_attach(uint32_t id,bool edge,void (*h)(void *),void *context,uint32_t *bits,uint64_t *router){
    if(ml_at_interrupt_context())return kIOReturnUnsupported;
    return ace6_spi_ior(ace6_spi_bridge.attach(id,edge,h,context,bits,router));
}
extern "C" IOReturn armcpu_spi_disable(uint32_t id){return ace6_spi_ior(ace6_spi_bridge.enabled(id,false));}
extern "C" IOReturn armcpu_spi_enable(uint32_t id){return ace6_spi_ior(ace6_spi_bridge.enabled(id,true));}
extern "C" uint64_t armcpu_spi_count(uint32_t id){return ace6_spi_bridge.count(id);}
extern "C" IOReturn hakios_ace6_gpu_spi_detach(uint32_t id){
    if(ml_at_interrupt_context())return kIOReturnUnsupported;
    return ace6_spi_ior(ace6_spi_bridge.detach(id));
}
extern "C" int hakios_ace6_gpu_irq_can_return(void){return ace6_spi_bridge.can_return()?1:0;}
