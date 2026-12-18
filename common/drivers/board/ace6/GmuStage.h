/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
enum {Ace6GmuMaxBlocks=64,Ace6GmuMaxRegions=16};
typedef struct {uint32_t addr,bytes,offset,target;} Ace6GmuBlock;
typedef struct {uint32_t iova,bytes,offset,permissions,kind;} Ace6GmuRegion;
typedef struct {
 const uint8_t *image;uint32_t bytes,count,metadata,data,regions,data_bytes,table_bytes,core,pwr,hfi;
 Ace6GmuBlock block[Ace6GmuMaxBlocks];Ace6GmuRegion region[Ace6GmuMaxRegions];
} Ace6GmuImage;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_gmu_image(const Ace6GmuImage **);
int hakios_ace6_gpu_gmu_memory_enable(void);
const Ace6GmuImage *hakios_ace6_gpu_gmu_memory_profile(void);
#ifdef __cplusplus
}
#endif
static inline uint32_t Ace6GmuLe32(const uint8_t *p)
{return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static inline int Ace6GmuOffset(const Ace6GmuImage *g,uint32_t addr,uint32_t bytes,uint32_t *out)
{
 for(unsigned n=0;n<g->regions;++n){const Ace6GmuRegion *r=&g->region[n];
  if(addr>=r->iova&&addr-r->iova<=r->bytes&&bytes<=r->bytes-(addr-r->iova)){*out=r->offset+addr-r->iova;return 1;}
 }return 0;
}
static inline int Ace6GmuImageValid(const Ace6GmuImage *g)
{
 if(!g||!g->image||!g->bytes||g->bytes>1048576||!g->count||g->count>Ace6GmuMaxBlocks||
    !g->regions||g->regions>Ace6GmuMaxRegions||!g->data_bytes||g->data_bytes>1048576||
    (g->data_bytes&16383)||g->table_bytes!=65536)return 0;
 uint64_t end=0,offset=0;
 for(unsigned n=0;n<g->regions;++n){const Ace6GmuRegion *r=&g->region[n];
  if(!r->bytes||((r->iova|r->bytes|r->offset)&4095)||r->iova<end||r->offset!=offset||r->offset>g->data_bytes||r->bytes>g->data_bytes-r->offset||
     (r->permissions!=15&&r->permissions!=11)||r->kind>3)return 0;
  end=(uint64_t)r->iova+r->bytes;offset+=r->bytes;if(end>UINT64_C(0x100000000))return 0;
 }
 if((offset+16383u)/16384u*16384u!=g->data_bytes)return 0;
 unsigned data=0;
 for(unsigned n=0;n<g->count;++n){const Ace6GmuBlock *b=&g->block[n];if(!b->bytes)continue;data++;
  if(b->offset>g->bytes||b->bytes>g->bytes-b->offset||b->target>2)return 0;
  const uint64_t endb=(uint64_t)b->addr+b->bytes;
  if(b->target<2){const uint32_t base=b->target?0x10004000:0;if(((b->addr|b->bytes)&3)||b->addr<base||endb>(uint64_t)base+16384)return 0;}
  else {uint32_t at;if(!Ace6GmuOffset(g,b->addr,b->bytes,&at))return 0;}
  for(unsigned k=0;k<n;++k){const Ace6GmuBlock *a=&g->block[k];if(a->bytes&&b->addr<(uint64_t)a->addr+a->bytes&&a->addr<endb)return 0;}
 }return data==g->data&&data>0;
}
static inline int Ace6GmuFillDdr(const Ace6GmuImage *g,uint8_t *data,uint32_t bytes,uint32_t *copied)
{
 if(!data||!copied||!Ace6GmuImageValid(g)||bytes!=g->data_bytes)return -1;
 memset(data,0,bytes);*copied=0;
 for(unsigned n=0;n<g->count;++n){const Ace6GmuBlock *b=&g->block[n];if(!b->bytes||b->target!=2)continue;uint32_t at=0;
  if(!Ace6GmuOffset(g,b->addr,b->bytes,&at))return -1;memcpy(data+at,g->image+b->offset,b->bytes);*copied+=b->bytes;
 }return 0;
}
static inline int Ace6GmuCheckDdr(const Ace6GmuImage *g,const uint8_t *data,uint32_t bytes,uint32_t *checked)
{
 if(!data||!checked||!Ace6GmuImageValid(g)||bytes!=g->data_bytes)return -1;*checked=0;
 struct {uint32_t at,source,bytes;} spans[Ace6GmuMaxBlocks];unsigned count=0;
 for(unsigned n=0;n<g->count;++n){const Ace6GmuBlock *b=&g->block[n];if(!b->bytes||b->target!=2)continue;uint32_t at=0;
  if(!Ace6GmuOffset(g,b->addr,b->bytes,&at))return -1;spans[count].at=at;spans[count].source=b->offset;spans[count].bytes=b->bytes;count++;
 }
 for(unsigned n=1;n<count;++n)for(unsigned k=n;k>0&&spans[k].at<spans[k-1].at;--k){uint32_t at=spans[k].at,source=spans[k].source,size=spans[k].bytes;spans[k]=spans[k-1];spans[k-1].at=at;spans[k-1].source=source;spans[k-1].bytes=size;}
 uint32_t cursor=0;for(unsigned n=0;n<count;++n){if(spans[n].at<cursor)return -1;for(;cursor<spans[n].at;++cursor)if(data[cursor])return -1;
  if(memcmp(data+cursor,g->image+spans[n].source,spans[n].bytes))return -1;cursor+=spans[n].bytes;
 }for(;cursor<bytes;++cursor)if(data[cursor])return -1;*checked=bytes;return 0;
}
typedef struct {
 uint32_t phase,code,step,block_index,armed,offset,value,writes,reads,verified,blocks,idle_checks,ddr_checked;
 uint32_t last_offset,got,expected,quarantines,denied,core,pwr,hfi;
 const Ace6GmuImage *image;
} Ace6GmuStageLease;
typedef struct {void *cookie;int (*idle)(void *);int (*read)(void *,uint32_t,uint32_t *);int (*write)(void *,uint32_t,uint32_t);} Ace6GmuStageOps;
static inline int Ace6GmuStageCanReturn(const Ace6GmuStageLease *s)
{uint32_t p=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);return (p==0||p==2)&&!s->armed;}
static inline int Ace6GmuStagePrepareReturn(Ace6GmuStageLease *s)
{uint32_t p=0;return (__atomic_compare_exchange_n(&s->phase,&p,2,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)||p==2)&&!s->armed;}
static inline uint32_t Ace6GmuTcmPhysical(const Ace6GmuBlock *b)
{return b->target?0x3d71000u+b->addr-0x10004000u:0x3d6d000u+b->addr;}
static inline int Ace6GmuStageWriteAllowed(const Ace6GmuStageLease *s,uint32_t at,uint32_t value)
{
 if(__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE)!=1||!s->armed||!s->image||s->block_index>=s->image->count||at!=s->offset||value!=s->value)return 0;
 const Ace6GmuBlock *b=&s->image->block[s->block_index];const uint32_t base=Ace6GmuTcmPhysical(b);
 return b->bytes&&b->target<2&&!(at&3)&&at>=base&&at-base<=b->bytes-4&&value==Ace6GmuLe32(s->image->image+b->offset+at-base);
}
static inline int Ace6GmuStageRun(const Ace6GmuStageOps *o,Ace6GmuStageLease *s,const Ace6GmuImage *g,const uint8_t *data,uint32_t bytes)
{
 if(!o||!o->idle||!o->read||!o->write||!s||!Ace6GmuImageValid(g))return -1;
 uint32_t p=0;if(!__atomic_compare_exchange_n(&s->phase,&p,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
 s->image=g;s->step=1;s->idle_checks++;int rc=-1;
 if(o->idle(o->cookie)!=1||Ace6GmuCheckDdr(g,data,bytes,&s->ddr_checked))goto failed;
 for(unsigned n=0;n<g->count;++n){const Ace6GmuBlock *b=&g->block[n];if(!b->bytes||b->target==2)continue;
  s->block_index=n;s->step=2;s->idle_checks++;if(o->idle(o->cookie)!=1)goto failed;
  for(uint32_t at=0;at<b->bytes;at+=4){uint32_t got=0;s->offset=Ace6GmuTcmPhysical(b)+at;s->value=Ace6GmuLe32(g->image+b->offset+at);s->expected=s->value;s->last_offset=s->offset;s->armed=1;
   if(!Ace6GmuStageWriteAllowed(s,s->offset,s->value)){s->denied++;s->armed=0;goto failed;}
   s->writes++;rc=o->write(o->cookie,s->offset,s->value);s->armed=0;if(rc)goto failed;
   s->reads++;if(o->read(o->cookie,s->offset,&got))goto failed;s->got=got;if(got!=s->expected)goto failed;s->verified++;
   if(s->offset==0x3d74fe0)s->core=got;else if(s->offset==0x3d74fe8)s->pwr=got;else if(s->offset==0x3d74ff0)s->hfi=got;
  }s->blocks++;
 }
 s->step=3;s->idle_checks++;if(o->idle(o->cookie)!=1||Ace6GmuCheckDdr(g,data,bytes,&s->ddr_checked))goto failed;
 s->step=4;s->code=0;__atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return 0;
failed:
 s->armed=0;s->code=1;if(s->writes){s->quarantines++;__atomic_store_n(&s->phase,4,__ATOMIC_RELEASE);}else __atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return -1;
}
