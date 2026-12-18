/* SPDX-License-Identifier: MIT */
/* Included only at the end of arm/pmap/pmap.c, where kernel-pmap locking,
 * table expansion and architecture TLB primitives are available.
 *
 * This deliberately bypasses write_pte[_strong] and pmap_enter's final
 * write: TEST_PAGE_RATIO_4 makes them populate four physical subpages.
 * PMAP_OPTIONS_NOENTER is used solely to provision an empty table.
 * The kernel's unmanaged mapping path has no PV/PTD/ledger accounting;
 * kernel page tables are not reclaimed through user PTD refcounts.
 * We touch only a fixed unmanaged PA and a private reserved VA group.
 * No live mapping is replaced: zero -> one leaf -> zero, under exclusive
 * kernel-pmap lock with strong publication and native-range TLB invalidation.
 * Ordinary pmap_remove sees only zeros when the VA allocation is freed.
 */
#include "ace6_zap_window_abi.h"
#ifndef A6ZW_PTE_LOAD
#define A6ZW_PTE_LOAD(p) os_atomic_load((p), acquire)
#define A6ZW_PTE_STORE(p, v) os_atomic_store((p), (v), release)
#endif
#ifndef A6ZW_DSB
#define A6ZW_DSB() __builtin_arm_dsb(DSB_SY)
#endif
static Ace6ExactZapReport a6zw;
static pt_entry_t *a6zw_ptep;
static int a6zw_bad(uint32_t code)
{a6zw.code=code;__atomic_store_n(&a6zw.phase,4,__ATOMIC_RELEASE);return -1;}
static void a6zw_capture(uint64_t out[4],uint32_t lo[4],uint32_t hi[4],pt_entry_t *p)
{for(unsigned n=0;n<4;++n){out[n]=A6ZW_PTE_LOAD(p+n);lo[n]=(uint32_t)out[n];hi[n]=(uint32_t)(out[n]>>32);}}
int hakios_ace6_zap_window_can_return(void)
{uint32_t p=__atomic_load_n(&a6zw.phase,__ATOMIC_ACQUIRE);return (p==0||p==2)&&!a6zw.allocated&&!a6zw.mapped;}
int hakios_ace6_zap_window_prepare_return(void)
{uint32_t p=0;(void)__atomic_compare_exchange_n(&a6zw.phase,&p,2,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);return hakios_ace6_zap_window_can_return();}
const Ace6ExactZapReport *hakios_ace6_zap_window_report(void){return &a6zw;}
int hakios_ace6_zap_window_open(uint64_t *out)
{
 if(!out)return -1;*out=0;uint32_t phase=0;
 if(!__atomic_compare_exchange_n(&a6zw.phase,&phase,1,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
 a6zw.step=1;
#if XNU_MONITOR
 return a6zw_bad(1); /* Never bypass PPL. This Ace6 build is non-PPL. */
#else
 const pt_attr_t *attr=pmap_get_pt_attr(kernel_pmap);
 if(PAGE_SIZE!=16384||!TEST_PAGE_RATIO_4||pt_attr_page_size(attr)!=4096||
  ml_at_interrupt_context()||!ml_get_interrupts_enabled()||pa_valid(UINT64_C(0x9b09a000))||
  pa_valid(UINT64_C(0x9b098000)))return a6zw_bad(2);
 a6zw.step=10;vm_offset_t va=0;
 /* XNU 23G90 forbids pageable private data allocations on arm64.
  * Reserve VA only so the VM allocator installs no backing pages. */
 kern_return_t kr=kmem_alloc(kernel_map,&va,PAGE_SIZE,KMA_VAONLY|KMA_KOBJECT|KMA_DATA,VM_KERN_MEMORY_IOKIT);
 if(kr!=KERN_SUCCESS||!va)return a6zw_bad(3);
 a6zw.va=va;a6zw.va_lo=(uint32_t)va;a6zw.va_hi=(uint32_t)(va>>32);a6zw.allocated=1;
 if(va&(PAGE_SIZE-1))return a6zw_bad(4);
 a6zw.step=11;
 /* pmap_enter_options_internal returns immediately after expansion when
  * NOENTER is set, before PV, ledger, PTE or unmanaged-WIMG work. */
 kr=pmap_enter_options_addr(kernel_pmap,va,0,VM_PROT_READ,VM_PROT_NONE,
  VM_WIMG_WCOMB,FALSE,PMAP_OPTIONS_NOENTER,NULL,PMAP_MAPPING_TYPE_INFER);
 if(kr!=KERN_SUCCESS)return a6zw_bad(5);a6zw.expanded=1;
 a6zw.step=12;
 if(!pmap_lock_preempt(kernel_pmap,PMAP_LOCK_EXCLUSIVE))return a6zw_bad(6);
 pt_entry_t *p=pmap_pte(kernel_pmap,va);
 if(!p||((uintptr_t)p&31)){pmap_unlock(kernel_pmap,PMAP_LOCK_EXCLUSIVE);return a6zw_bad(7);}
 a6zw_capture(a6zw.before,a6zw.before_lo,a6zw.before_hi,p);
 for(unsigned n=0;n<4;++n)if(a6zw.before[n]!=ARM_PTE_TYPE_FAULT){pmap_unlock(kernel_pmap,PMAP_LOCK_EXCLUSIVE);return a6zw_bad(8);}
 pt_entry_t pte=pa_to_pte(UINT64_C(0x9b09a000))|ARM_PTE_TYPE_VALID|ARM_PTE_AF|ARM_PTE_NX|ARM_PTE_PNX|
  ARM_PTE_AP(AP_RWNA)|ARM_PTE_ATTRINDX(CACHE_ATTRINDX_WRITECOMB)|ARM_PTE_SH(SH_OUTER_MEMORY);
#if __ARM_KERNEL_PROTECT__
 pte|=ARM_PTE_NG;
#endif
 a6zw.expected=pte;a6zw.pte_lo=(uint32_t)pte;a6zw.pte_hi=(uint32_t)(pte>>32);
 a6zw_ptep=p;a6zw.step=20;a6zw.mapped=1;a6zw.stores++;
 A6ZW_PTE_STORE(p,pte); /* exactly one hardware leaf, never PAGE_RATIO writes */
 FLUSH_PTE_STRONG();
 PMAP_UPDATE_TLBS(kernel_pmap,va,va+PAGE_SIZE,false,true);a6zw.flushes++;
 a6zw_capture(a6zw.live,a6zw.live_lo,a6zw.live_hi,p);
 const int valid=a6zw.live[0]==pte&&!a6zw.live[1]&&!a6zw.live[2]&&!a6zw.live[3];
 pmap_unlock(kernel_pmap,PMAP_LOCK_EXCLUSIVE);
 if(!valid)return a6zw_bad(9);
 a6zw.step=30;*out=va;return 0;
#endif
}
int hakios_ace6_zap_window_close(void)
{
 if(__atomic_load_n(&a6zw.phase,__ATOMIC_ACQUIRE)!=1||a6zw.step!=30||!a6zw.allocated||
  !a6zw.mapped||!a6zw_ptep||ml_at_interrupt_context()||!ml_get_interrupts_enabled())return -1;
 a6zw.step=40;
 if(!pmap_lock_preempt(kernel_pmap,PMAP_LOCK_EXCLUSIVE))return a6zw_bad(10);
 pt_entry_t *p=pmap_pte(kernel_pmap,a6zw.va);
 if(p!=a6zw_ptep){pmap_unlock(kernel_pmap,PMAP_LOCK_EXCLUSIVE);return a6zw_bad(11);}
 if(A6ZW_PTE_LOAD(p)!=a6zw.expected||A6ZW_PTE_LOAD(p+1)||A6ZW_PTE_LOAD(p+2)||A6ZW_PTE_LOAD(p+3)){
  pmap_unlock(kernel_pmap,PMAP_LOCK_EXCLUSIVE);return a6zw_bad(12);
 }
 A6ZW_DSB();
 A6ZW_PTE_STORE(p,ARM_PTE_TYPE_FAULT);a6zw.stores++;
 FLUSH_PTE_STRONG();
 PMAP_UPDATE_TLBS(kernel_pmap,a6zw.va,a6zw.va+PAGE_SIZE,false,true);a6zw.flushes++;
 a6zw_capture(a6zw.after,a6zw.after_lo,a6zw.after_hi,p);
 const int empty=!a6zw.after[0]&&!a6zw.after[1]&&!a6zw.after[2]&&!a6zw.after[3];
 pmap_unlock(kernel_pmap,PMAP_LOCK_EXCLUSIVE);
 if(!empty)return a6zw_bad(13);
 a6zw.mapped=0;a6zw.unmapped=1;a6zw.step=50;
 kmem_free(kernel_map,a6zw.va,PAGE_SIZE);a6zw.allocated=0;a6zw.freed=1;a6zw_ptep=NULL;
 a6zw.step=60;__atomic_store_n(&a6zw.phase,2,__ATOMIC_RELEASE);return 0;
}
