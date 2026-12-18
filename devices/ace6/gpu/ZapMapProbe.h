/* SPDX-License-Identifier: MIT */
#ifndef ACE6_ZAP_MAP_PROBE_H
#define ACE6_ZAP_MAP_PROBE_H
#include <stdint.h>
typedef struct {
 uint32_t phase,step,code,mapped,unmapped,rw_mask,fault_mask,page_bytes,length,offset;
 uint64_t va,base,tcr,par[4],after[4];
 uint32_t va_lo,va_hi,base_lo,base_hi,tcr_lo,tcr_hi;
 uint32_t par_lo[4],par_hi[4],after_lo[4],after_hi[4];
} Ace6ZapMapReport;
typedef struct {
 void *cookie;int (*cpu)(void *,uint64_t *);
 int (*map)(void *,uint64_t,uint32_t,uint64_t *,uint32_t *);
 int (*translate_write)(void *,uint64_t,uint64_t *);
 int (*unmap)(void *);
} Ace6ZapMapOps;
static inline int Ace6ZapMapCanReturn(const Ace6ZapMapReport *r)
{uint32_t p=__atomic_load_n(&r->phase,__ATOMIC_ACQUIRE);return p==0||p==2;}
static inline int Ace6ZapMapPrepareReturn(Ace6ZapMapReport *r)
{uint32_t p=0;(void)__atomic_compare_exchange_n(&r->phase,&p,2,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);return Ace6ZapMapCanReturn(r);}
/* This interface has no physical load/store callback. AT/PAR inspects CPU
 * translation only. The map intentionally observes the native-page cover,
 * including its adjacent IPA aliases; it never grants ownership of them. */
static inline int Ace6ZapMapRun(const Ace6ZapMapOps *o,Ace6ZapMapReport *r)
{
 if(!o||!r||!o->cpu||!o->map||!o->translate_write||!o->unmap)return -1;
 uint32_t p=0;if(!__atomic_compare_exchange_n(&r->phase,&p,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
 r->step=1;
 if(o->cpu(o->cookie,&r->tcr)){r->code=1;__atomic_store_n(&r->phase,2,__ATOMIC_RELEASE);return -1;}
 const uint32_t tg=(uint32_t)((r->tcr>>30)&3);
 r->tcr_lo=(uint32_t)r->tcr;r->tcr_hi=(uint32_t)(r->tcr>>32);
 r->page_bytes=tg==2?4096:(tg==1?16384:0);
 if(!r->page_bytes){r->code=2;__atomic_store_n(&r->phase,2,__ATOMIC_RELEASE);return -1;}
 r->step=10;r->offset=8192;
 if(o->map(o->cookie,UINT64_C(0x9b09a000),4096,&r->va,&r->length)){
  r->code=3;__atomic_store_n(&r->phase,4,__ATOMIC_RELEASE);return -1;
 }
 r->mapped=1;
 r->va_lo=(uint32_t)r->va;r->va_hi=(uint32_t)(r->va>>32);
 if(r->va<r->offset||((r->va-r->offset)&16383)||r->length!=4096){r->code=4;}
 else{
  r->base=r->va-r->offset;r->base_lo=(uint32_t)r->base;r->base_hi=(uint32_t)(r->base>>32);r->step=20;
  for(unsigned n=0;n<4;++n){
   r->par[n]=UINT64_MAX;
   if(o->translate_write(o->cookie,r->base+4096u*n,&r->par[n])){if(!r->code)r->code=5;continue;}
   r->par_lo[n]=(uint32_t)r->par[n];r->par_hi[n]=(uint32_t)(r->par[n]>>32);
   if(!(r->par[n]&1)&&((r->par[n]>>56)&255)==0x44&&
    (r->par[n]&UINT64_C(0x0000fffffffff000))==UINT64_C(0x9b098000)+4096u*n)r->rw_mask|=1u<<n;
  }
  if(r->rw_mask!=15&&!r->code)r->code=6;
 }
 r->step=30;
 if(o->unmap(o->cookie)){r->code=7;__atomic_store_n(&r->phase,4,__ATOMIC_RELEASE);return -1;}
 r->unmapped=1;
 /* A late VA reuse can make this observation fail. Never remove or touch
  * the new mapping: this is evidence only and does not authorize cleanup. */
 if(r->base)for(unsigned n=0;n<4;++n){
  r->after[n]=0;
  if(!o->translate_write(o->cookie,r->base+4096u*n,&r->after[n])&&(r->after[n]&1))r->fault_mask|=1u<<n;
  r->after_lo[n]=(uint32_t)r->after[n];r->after_hi[n]=(uint32_t)(r->after[n]>>32);
 }
 if(r->fault_mask!=15&&!r->code)r->code=8;
 r->step=40;__atomic_store_n(&r->phase,2,__ATOMIC_RELEASE);return r->code?-1:0;
}
#endif
