/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_POST_LEASE_H
#define ACE6_CP_POST_LEASE_H
#include <stdint.h>
#include "A830Regs.h"
#include "CpPostWords.h"
typedef struct {
 uint32_t required,done,index,samples,aperture,gmem,reads,writes,barriers,all_ones;
 uint32_t checked,page_hash;
 uint32_t values[Ace6CpPostSampleCount];
} Ace6CpPostState;
static inline int Ace6CpPostAllowed(const Ace6CpPostState *p,unsigned kind,uint32_t reg,uint32_t value)
{
 if(!p->required||p->done||p->index>=Ace6CpPostOpCount)return 0;
 const Ace6CpPostOp *op=&Ace6CpPostOps[p->index];
 return op->kind==kind&&op->reg==reg&&op->aperture==p->aperture&&(kind!=1||op->value==value);
}
static inline int Ace6CpPostDataRead(const Ace6CpPostState *p,uint32_t reg)
{return Ace6CpPostAllowed(p,2,reg,0)&&Ace6CpPostOps[p->index].capture!=0;}
static inline int Ace6CpPostRead(Ace6CpPostState *p,uint32_t reg,uint32_t value)
{
 if(!Ace6CpPostAllowed(p,2,reg,0))return -1;
 const unsigned capture=Ace6CpPostOps[p->index].capture;
 if(capture){if(capture!=p->samples+1||capture>Ace6CpPostSampleCount)return -1;p->values[p->samples++]=value;if(value==UINT32_MAX)p->all_ones++;}
 else if(reg==A8XX_RB_GC_GMEM_PROTECT)p->gmem=value;
 p->reads++;p->index++;return 0;
}
static inline int Ace6CpPostWrite(Ace6CpPostState *p,uint32_t reg,uint32_t value)
{
 if(!Ace6CpPostAllowed(p,1,reg,value))return -1;
 if(reg==A8XX_CP_APERTURE_CNTL_HOST)p->aperture=value;
 p->writes++;p->index++;return 0;
}
static inline int Ace6CpPostBarrier(Ace6CpPostState *p)
{if(!Ace6CpPostAllowed(p,3,0,0))return -1;p->barriers++;p->index++;return 0;}
static inline uint32_t Ace6CpPostHash(const uint8_t *p,unsigned bytes)
{uint32_t h=2166136261u;for(unsigned n=0;n<bytes;++n){h^=p[n];h*=16777619u;}return h;}
static inline int Ace6CpPostExpected(const Ace6CpPostState *p,uint32_t page[1024])
{
 if(!p||!page||p->index!=Ace6CpPostOpCount||p->samples!=Ace6CpPostSampleCount||p->aperture||p->gmem!=0x0c000000)return -1;
 for(unsigned n=0;n<1024;++n)page[n]=0;
 for(unsigned n=0;n<Ace6CpPostImageBytes/4;++n){
  const Ace6CpPostImageWord *w=&Ace6CpPostImage[n];
  if(w->capture>Ace6CpPostSampleCount)return -1;
  page[n]=w->capture?p->values[w->capture-1]:w->value;
 }return 0;
}
#endif
