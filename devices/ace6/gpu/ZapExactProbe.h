/* SPDX-License-Identifier: MIT */
#pragma once
#include "ZapMapProbe.h"
/* Same translation-only primitives as V95, but the window must be aligned,
 * expose exactly one 4K fixed-PA leaf and three translation-fault guards. */
static inline int Ace6ZapExactMapRun(const Ace6ZapMapOps *o,Ace6ZapMapReport *r)
{
 if(!o||!r||!o->cpu||!o->map||!o->translate_write||!o->unmap)return -1;
 uint32_t p=0;if(!__atomic_compare_exchange_n(&r->phase,&p,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
 r->step=1;
 if(o->cpu(o->cookie,&r->tcr)){r->code=1;__atomic_store_n(&r->phase,2,__ATOMIC_RELEASE);return -1;}
 r->tcr_lo=(uint32_t)r->tcr;r->tcr_hi=(uint32_t)(r->tcr>>32);r->page_bytes=4096;
 if(((r->tcr>>30)&3)!=2){r->code=2;__atomic_store_n(&r->phase,2,__ATOMIC_RELEASE);return -1;}
 r->step=10;r->offset=0;
 if(o->map(o->cookie,UINT64_C(0x9b09a000),4096,&r->va,&r->length)){
  r->code=3;__atomic_store_n(&r->phase,4,__ATOMIC_RELEASE);return -1;
 }
 r->mapped=1;r->va_lo=(uint32_t)r->va;r->va_hi=(uint32_t)(r->va>>32);
 if((r->va&16383)||!r->va||r->length!=4096){r->code=4;}
 else{
  r->base=r->va;r->base_lo=(uint32_t)r->base;r->base_hi=(uint32_t)(r->base>>32);r->step=20;
  for(unsigned n=0;n<4;++n){
   r->par[n]=UINT64_MAX;
   if(o->translate_write(o->cookie,r->base+4096u*n,&r->par[n])){if(!r->code)r->code=5;continue;}
   r->par_lo[n]=(uint32_t)r->par[n];r->par_hi[n]=(uint32_t)(r->par[n]>>32);
   if(!n){
    if(!(r->par[n]&1)&&((r->par[n]>>56)&255)==0x44&&
     (r->par[n]&UINT64_C(0x0000fffffffff000))==UINT64_C(0x9b09a000))r->rw_mask=1;
    else if(!r->code)r->code=6;
   }else if(!(r->par[n]&1)&&!r->code)r->code=6;
  }
  if(r->rw_mask!=1&&!r->code)r->code=6;
 }
 r->step=30;
 if(o->unmap(o->cookie)){r->code=7;__atomic_store_n(&r->phase,4,__ATOMIC_RELEASE);return -1;}
 r->unmapped=1;
 if(r->base)for(unsigned n=0;n<4;++n){
  r->after[n]=0;
  if(!o->translate_write(o->cookie,r->base+4096u*n,&r->after[n])&&(r->after[n]&1))r->fault_mask|=1u<<n;
  r->after_lo[n]=(uint32_t)r->after[n];r->after_hi[n]=(uint32_t)(r->after[n]>>32);
 }
 if(r->fault_mask!=15&&!r->code)r->code=8;
 r->step=40;__atomic_store_n(&r->phase,2,__ATOMIC_RELEASE);return r->code?-1:0;
}
