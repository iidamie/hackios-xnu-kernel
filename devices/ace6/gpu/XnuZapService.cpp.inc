/* SPDX-License-Identifier: MIT */
#include "ZapSession.h"
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <mach/mach_types.h>
static Ace6ZapSession a6zap_session;
static IOMemoryDescriptor *a6zap_descriptor;
static IOMemoryMap *a6zap_mapping;
/* PAS uses only the fixed 4 KiB window physically qualified in V96.
 * The legacy IOKit mapper below remains mode14 translation-test-only. */
static IOReturn a6zap_region_map(void *,uint64_t phys,uint64_t bytes,volatile uint8_t **out)
{
 if(!out||phys!=UINT64_C(0x9b09a000)||bytes!=4096||a6zap_descriptor||a6zap_mapping)return kIOReturnBadArgument;
 *out=nullptr;
 a6zap_descriptor=IOMemoryDescriptor::withAddressRange(phys,bytes,
  static_cast<IOOptionBits>(kIODirectionInOut)|static_cast<IOOptionBits>(kIOMemoryMapperNone),TASK_NULL);
 if(!a6zap_descriptor)return kIOReturnNoMemory;
 a6zap_mapping=a6zap_descriptor->createMappingInTask(kernel_task,0,kIOMapAnywhere|kIOMapWriteCombineCache);
 if(!a6zap_mapping)return kIOReturnNoMemory; /* failed map retains descriptor and blocks return */
 *out=reinterpret_cast<volatile uint8_t *>(a6zap_mapping->getVirtualAddress());
 return *out?kIOReturnSuccess:kIOReturnNoMemory;
}
static int a6zap_region_unmap(void *)
{
 if(!a6zap_mapping||!a6zap_descriptor)return -1;
 a6zap_mapping->release();a6zap_mapping=nullptr;
 a6zap_descriptor->release();a6zap_descriptor=nullptr;return 0;
}
static void a6zap_barrier(void *){__asm__ volatile("dsb sy":::"memory");}
#include "ZapExactRegion.cpp.inc"
#include "XnuZapMapProbe.cpp.inc"
extern "C" int hakios_ace6_gpu_zap_run(const Sm8750ScmOps *ops,int ready)
{
 const uint8_t *fw=nullptr;size_t bytes=0;
 if(!ready||a6zap_descriptor||a6zap_mapping||a6zap_auth_window||
  hakios_ace6_zap_window_report()->phase!=0||!hakios_ace6_zap_window_can_return()||
  hakios_ace6_gpu_zap_image(&fw,&bytes))return -1;
 return a6zap_session.run(fw,bytes,ops,&a6zap_auth_region,ready);
}
extern "C" int hakios_ace6_gpu_zap_authenticate(const Sm8750ScmOps *ops,int ready)
{
 const uint8_t *fw=nullptr;size_t bytes=0;
 if(!ready||a6zap_descriptor||a6zap_mapping||a6zap_auth_window||
  hakios_ace6_zap_window_report()->phase!=0||!hakios_ace6_zap_window_can_return()||
  hakios_ace6_gpu_zap_image(&fw,&bytes))return -1;
 return a6zap_session.authenticate(fw,bytes,ops,&a6zap_auth_region,ready,true);
}
extern "C" int hakios_ace6_gpu_zap_resident(void)
{return a6zap_session.resident()&&!a6zap_auth_window&&!a6zap_descriptor&&!a6zap_mapping&&hakios_ace6_zap_window_can_return();}
extern "C" int hakios_ace6_gpu_zap_shutdown(const Sm8750ScmOps *ops,int cp_stopped)
{
 if(!hakios_ace6_gpu_zap_resident())return -1;
 return a6zap_session.shutdown(ops,cp_stopped!=0);
}
extern "C" int hakios_ace6_gpu_zap_can_return(void)
{return a6zap_session.canReturn()&&Ace6ZapMapCanReturn(&a6zap_map_report)&&hakios_ace6_zap_window_can_return()&&!a6zap_descriptor&&!a6zap_mapping;}
extern "C" int hakios_ace6_gpu_zap_prepare_return(void)
{const int session=a6zap_session.prepareReturn(),mapping=Ace6ZapMapPrepareReturn(&a6zap_map_report),exact=hakios_ace6_zap_window_prepare_return();return session&&mapping&&exact&&!a6zap_descriptor&&!a6zap_mapping;}
extern "C" int hakios_ace6_gpu_zap_authorize(const uint64_t regs[8])
{return a6zap_session.authorize(regs);}
extern "C" void hakios_ace6_gpu_zap_observe(const uint64_t regs[8])
{a6zap_session.observe(regs);}
extern "C" const Ace6ZapSessionReport *hakios_ace6_gpu_zap_report(void)
{return a6zap_session.report();}
