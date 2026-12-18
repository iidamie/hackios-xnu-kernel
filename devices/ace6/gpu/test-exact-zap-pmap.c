/* SPDX-License-Identifier: MIT */
/* Host model of the exact included pmap implementation; no source-function
 * reimplementation. The model's primitives check locking, VA ownership,
 * NOENTER-only expansion and TLB publication. Faults exercise the full helper. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint64_t pt_entry_t;
typedef uint64_t vm_offset_t;
typedef int kern_return_t;
typedef struct {unsigned page_size;} pt_attr_t;
static pt_attr_t attr={4096};
static void *kernel_map=(void *)1,*kernel_pmap=(void *)2;
#define PAGE_SIZE 16384
#define TEST_PAGE_RATIO_4 1
#define XNU_MONITOR 0
#define PMAP_LOCK_EXCLUSIVE 1
#define KERN_SUCCESS 0
#define KMA_PAGEABLE 1
#define KMA_DATA 2
#define VM_KERN_MEMORY_IOKIT 4
#define VM_PROT_READ 1
#define VM_PROT_NONE 0
#define VM_WIMG_WCOMB 3
#define FALSE 0
#define PMAP_OPTIONS_NOENTER 0x80000000
#define ARM_PTE_TYPE_FAULT 0
#define ARM_PTE_TYPE 3ull
#define ARM_PTE_AF (1ull<<10)
#define ARM_PTE_NX (1ull<<54)
#define ARM_PTE_PNX (1ull<<53)
#define ARM_PTE_AP(x) ((uint64_t)(x)<<6)
#define ARM_PTE_ATTRINDX(x) ((uint64_t)(x)<<2)
#define ARM_PTE_SH(x) ((uint64_t)(x)<<8)
#define CACHE_ATTRINDX_WRITECOMB 1
#define AP_RWNA 0
#define SH_OUTER_MEMORY 2
#define __ARM_KERNEL_PROTECT__ 0
#define pa_to_pte(x) (x)
static struct {
 _Alignas(32) uint64_t pte[4];
 unsigned op,fail,effective,allocated,locked,stores,tlbs,barriers,freed,expand,mode;
 unsigned writes[4];uint64_t va;
} host;
static int tick(void){return ++host.op==host.fail;}
static const pt_attr_t *pmap_get_pt_attr(void *p){assert(p==kernel_pmap);return &attr;}
static unsigned pt_attr_page_size(const pt_attr_t *p){return p->page_size;}
static int ml_at_interrupt_context(void){return host.mode==1;}
static int ml_get_interrupts_enabled(void){return host.mode!=2;}
static int pa_valid(uint64_t pa){assert(pa==0x9b09a000||pa==0x9b098000);return host.mode==3;}
static kern_return_t kmem_alloc(void *map,vm_offset_t *va,unsigned bytes,unsigned flags,unsigned tag){
 assert(map==kernel_map&&bytes==16384&&flags==(KMA_PAGEABLE|KMA_DATA)&&tag==VM_KERN_MEMORY_IOKIT&&!host.allocated);
 if(tick())return -1;host.allocated=1;host.va=0xfffffff020000000ull;*va=host.va;return 0;
}
static kern_return_t pmap_enter_options_addr(void *p,uint64_t va,uint64_t pa,unsigned prot,unsigned fault,unsigned wimg,unsigned wired,unsigned options,void *arg){
 assert(p==kernel_pmap&&host.allocated&&va==host.va&&!pa&&prot==VM_PROT_READ&&!fault&&wimg==VM_WIMG_WCOMB&&!wired&&options==PMAP_OPTIONS_NOENTER&&!arg);
 assert(!host.pte[0]&&!host.pte[1]&&!host.pte[2]&&!host.pte[3]);
 if(tick())return -1;host.expand++;return 0;
}
static int pmap_lock_preempt(void *p,unsigned mode){assert(p==kernel_pmap&&mode==PMAP_LOCK_EXCLUSIVE&&!host.locked);if(tick())return 0;host.locked=1;return 1;}
static void pmap_unlock(void *p,unsigned mode){assert(p==kernel_pmap&&mode==PMAP_LOCK_EXCLUSIVE&&host.locked);host.locked=0;}
static pt_entry_t *pmap_pte(void *p,uint64_t va){assert(p==kernel_pmap&&va==host.va&&host.locked);return tick()?NULL:host.pte;}
static uint64_t load(uint64_t *p){assert(host.locked&&p>=host.pte&&p<host.pte+4);return tick()?UINT64_MAX:*p;}
static void store(uint64_t *p,uint64_t v){
 assert(host.locked&&p==host.pte&&host.allocated&&host.expand);int f=tick();
 host.stores++;host.writes[p-host.pte]++;if(f&&!host.effective)return;*p=v;
}
static void barrier(void){assert(host.locked);host.barriers++;}
static void tlbi(void *p,uint64_t lo,uint64_t hi,bool strong,bool sync){assert(p==kernel_pmap&&host.locked&&lo==host.va&&hi==lo+16384&&!strong&&sync&&host.barriers);host.tlbs++;}
static void kmem_free(void *map,uint64_t va,unsigned bytes){
 assert(map==kernel_map&&va==host.va&&bytes==16384&&host.allocated&&!host.locked&&host.tlbs==2);
 for(unsigned n=0;n<4;++n)assert(!host.pte[n]);host.allocated=0;host.freed++;
}
#define A6ZW_PTE_LOAD(p) load(p)
#define A6ZW_PTE_STORE(p,v) store(p,v)
#define A6ZW_DSB() barrier()
#define FLUSH_PTE_STRONG() barrier()
#define PMAP_UPDATE_TLBS(p,lo,hi,a,b) tlbi(p,lo,hi,a,b)
#include "exact-zap-pmap-implementation.inc"
static void setup(void){memset(&host,0,sizeof host);memset(&a6zw,0,sizeof a6zw);a6zw_ptep=NULL;attr.page_size=4096;}
static int run(void){uint64_t va=0;if(hakios_ace6_zap_window_open(&va))return -1;assert(va==host.va&&a6zw.mapped&&!hakios_ace6_zap_window_can_return());return hakios_ace6_zap_window_close();}
int main(void){
 setup();assert(hakios_ace6_zap_window_can_return());assert(!run());unsigned count=host.op;
 assert(a6zw.phase==2&&a6zw.step==60&&a6zw.mapped==0&&a6zw.unmapped&&a6zw.freed&&host.freed==1);
 assert(host.stores==2&&host.tlbs==2&&host.writes[0]==2&&!host.writes[1]&&!host.writes[2]&&!host.writes[3]);
 assert((a6zw.expected&0x0000fffffffff000ull)==0x9b09a000&&(a6zw.expected&0x60000000000000ull)==0x60000000000000ull);
 for(unsigned n=0;n<4;++n)assert(!a6zw.before[n]&&!a6zw.after[n]&&(n?a6zw.live[n]==0:a6zw.live[n]==a6zw.expected));
 assert(hakios_ace6_zap_window_can_return()&&hakios_ace6_zap_window_prepare_return());unsigned controls=0,effective_clean=0;
 for(unsigned effect=0;effect<2;++effect)for(unsigned n=1;n<=count;++n){
  setup();host.fail=n;host.effective=effect;int rc=run();controls++;
  if(!rc){assert(effect&&a6zw.phase==2&&!host.allocated&&host.freed);effective_clean++;}
  else{assert(a6zw.phase==4&&!host.locked&&!hakios_ace6_zap_window_can_return()&&!hakios_ace6_zap_window_prepare_return());if(host.allocated)assert(!host.freed);}
  const unsigned ops=host.op;uint64_t va;assert(hakios_ace6_zap_window_open(&va)&&hakios_ace6_zap_window_close()&&host.op==ops);
  assert(!host.writes[1]&&!host.writes[2]&&!host.writes[3]);
 }
 for(unsigned mode=1;mode<=3;++mode){setup();host.mode=mode;uint64_t va;assert(hakios_ace6_zap_window_open(&va)&&!host.allocated&&!host.op);}
 setup();attr.page_size=16384;uint64_t va;assert(hakios_ace6_zap_window_open(&va)&&!host.allocated);
 setup();assert(hakios_ace6_zap_window_prepare_return()&&hakios_ace6_zap_window_open(&va)&&!host.op);
 setup();assert(!hakios_ace6_zap_window_open(&va));host.pte[2]=0x123;assert(hakios_ace6_zap_window_close()&&a6zw.phase==4&&host.allocated&&host.stores==1&&!host.freed);
 setup();assert(!hakios_ace6_zap_window_open(&va));host.pte[0]^=4096;assert(hakios_ace6_zap_window_close()&&a6zw.phase==4&&host.allocated&&host.stores==1);
 printf("PASS: actual exact-ZAP pmap helper; only fixed PA 9b09a000 in one leaf, three guard leaves always zero, private native16 VA and NOENTER expansion; %u operation faults (%u effective writes completed safely); four CPU/managed/granule refusals, foreign PTE retention and return race; locked single-leaf publication and two synchronized TLB invalidations; model only\n",controls,effective_clean);return 0;
}
