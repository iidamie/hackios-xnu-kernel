/* SPDX-License-Identifier: MIT */
#pragma once
#include "GmuStage.h"
typedef struct {uint32_t armed,quiesced,changed,padding_checked,before[16],after[16];} Ace6GmuLiveMemory;
static inline uint32_t Ace6GmuMemoryCrc(const uint8_t *p,uint32_t bytes)
{uint32_t c=UINT32_MAX;for(uint32_t n=0;n<bytes;++n){c^=p[n];for(unsigned b=0;b<8;++b)c=(c>>1)^((c&1)?0xedb88320u:0u);}return ~c;}
static inline int Ace6GmuHfiInitialize(const Ace6GmuImage *g,uint8_t *data,uint32_t bytes)
{
 uint32_t at=0;if(!data||!Ace6GmuImageValid(g)||bytes!=g->data_bytes||!Ace6GmuOffset(g,0x60008000,16384,&at))return -1;
 uint32_t *h=(uint32_t *)(data+at);if((uintptr_t)h&3)return -1;memset(h,0,16384);
 h[1]=168;h[2]=6;h[3]=12;h[4]=3;h[5]=3;
 for(unsigned n=0;n<3;++n){uint32_t *q=h+6+12*n;
  q[0]=1;q[1]=0x60009000+0x1000*n;q[2]=0xa00|n;q[3]=1024;q[6]=1;q[7]=1;q[8]=1;
 }return 0;
}
static inline int Ace6GmuPaddingCheck(const Ace6GmuImage *g,const uint8_t *data,uint32_t bytes,uint32_t *checked)
{
 if(!data||!checked||!Ace6GmuImageValid(g)||bytes!=g->data_bytes)return -1;
 const Ace6GmuRegion *r=&g->region[g->regions-1];uint32_t start=r->offset+r->bytes;
 for(uint32_t n=start;n<bytes;++n)if(data[n])return -1;*checked=bytes-start;return 0;
}
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_gmu_memory_boot(unsigned);
const Ace6GmuLiveMemory *hakios_ace6_gpu_gmu_memory_live(void);
#ifdef __cplusplus
}
#endif
