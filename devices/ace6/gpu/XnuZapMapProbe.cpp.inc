/* SPDX-License-Identifier: MIT */
#include "ZapMapProbe.h"
#include "ZapExactProbe.h"
#include "ExactZapWindow.h"
#include <machine/machine_routines.h>
static Ace6ZapMapReport a6zap_map_report;
static int a6zap_map_cpu(void *,uint64_t *out)
{if(PAGE_SIZE!=16384||ml_at_interrupt_context()||!ml_get_interrupts_enabled())return -1;__asm__ volatile("mrs %0, tcr_el1":"=r"(*out));return 0;}
static int a6zap_map_create(void *,uint64_t pa,uint32_t bytes,uint64_t *va,uint32_t *length)
{
 volatile uint8_t *ignored=nullptr;IOReturn rc=a6zap_region_map(nullptr,pa,bytes,&ignored);
 if(rc)return -1;
 *va=(uint64_t)(uintptr_t)ignored;*length=(uint32_t)a6zap_mapping->getLength();return 0;
}
static int a6zap_map_translate(void *,uint64_t va,uint64_t *par)
{
 /* Only AT/PAR: no dereference of the mapped ZAP or IPA addresses. Keep the
  * CPU-local PAR read adjacent to AT, without an interrupt or migration. */
 const boolean_t enabled=ml_set_interrupts_enabled(FALSE);
 __asm__ volatile("dsb sy\nat s1e1w, %1\nisb\nmrs %0, par_el1":"=r"(*par):"r"(va):"memory");
 (void)ml_set_interrupts_enabled(enabled);return 0;
}
static int a6zap_map_destroy(void *)
{
 if(!a6zap_mapping||!a6zap_descriptor||a6zap_mapping->unmap()!=kIOReturnSuccess)return -1;
 return a6zap_region_unmap(nullptr);
}
static const Ace6ZapMapOps a6zap_map_ops={nullptr,a6zap_map_cpu,a6zap_map_create,a6zap_map_translate,a6zap_map_destroy};
extern "C" int hakios_ace6_gpu_zap_mapping_probe(void);
extern "C" int hakios_ace6_gpu_zap_mapping_probe(void)
{if(!a6zap_session.canReturn()||a6zap_descriptor||a6zap_mapping)return -1;return Ace6ZapMapRun(&a6zap_map_ops,&a6zap_map_report);}
extern "C" const Ace6ZapMapReport *hakios_ace6_gpu_zap_mapping_report(void);
extern "C" const Ace6ZapMapReport *hakios_ace6_gpu_zap_mapping_report(void){return &a6zap_map_report;}
static int a6zap_exact_create(void *,uint64_t pa,uint32_t bytes,uint64_t *va,uint32_t *length)
{
 if(pa!=UINT64_C(0x9b09a000)||bytes!=4096||!va||!length)return -1;
 if(hakios_ace6_zap_window_open(va))return -1;
 *length=4096;return 0;
}
static int a6zap_exact_destroy(void *){return hakios_ace6_zap_window_close();}
static const Ace6ZapMapOps a6zap_exact_ops={nullptr,a6zap_map_cpu,a6zap_exact_create,a6zap_map_translate,a6zap_exact_destroy};
extern "C" int hakios_ace6_gpu_zap_exact_mapping_probe(void)
{
 if(!a6zap_session.canReturn()||a6zap_descriptor||a6zap_mapping)return -1;
 return Ace6ZapExactMapRun(&a6zap_exact_ops,&a6zap_map_report);
}
