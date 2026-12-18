/* SPDX-License-Identifier: MIT */
#ifndef ACE6_MEM_WRITE_CONTRACT_H
#define ACE6_MEM_WRITE_CONTRACT_H
#include "CpExecutionMemory.h"
/* Preparation only: no production callback binds this contract yet.
 * Fixed raw prefix 10+2, then CP_MEM_WRITE plus the pinned ring's 7-word
 * timestamp fence. No shader, IB, framed submission or arbitrary address.
 * IRQ-request bit stays in the upstream packet; GPU INT mask stays zero.
 * A polled completion is not proof of GPU-origin interrupt delivery. */
enum {Ace6MemWriteValue=0x08750830,Ace6MemWriteWords=23,Ace6MemWriteFence=1};
typedef struct {
 uint32_t phase,kicks,submitted,completed,stopped,retired,code;
} Ace6MemWriteLease;
static inline int Ace6MemWriteBad(Ace6MemWriteLease *s,unsigned code)
{if(!s->code)s->code=code;s->phase=5;return -1;}
static inline int Ace6MemWriteCanReturn(const Ace6MemWriteLease *s)
{return (s->phase==0||s->phase==4)&&!s->code;}
static inline int Ace6MemWriteExpected(uint32_t w[23])
{
 if(!w||Ace6CpSecurePacket(w)||AdrenoPM4Type7(A8XX_PM4_CP_MEM_WRITE,3,&w[12])!=AdrenoPM4Success||
  AdrenoPM4Type4(A8XX_CP_SCRATCH_GLOBAL(2),1,&w[16])!=AdrenoPM4Success||
  AdrenoPM4Type7(A8XX_PM4_CP_EVENT_WRITE7,4,&w[18])!=AdrenoPM4Success)return -1;
 w[13]=(uint32_t)A830_GPU_VA_SCRATCH;w[14]=0;w[15]=Ace6MemWriteValue;
 w[17]=1;w[19]=A8XX_EVENT_CACHE_CLEAN|A8XX_CP_EVENT_WRITE7_WRITE_ENABLED|A8XX_CP_EVENT_WRITE7_IRQ;
 w[20]=(uint32_t)A830_GPU_VA_MEMPTRS+4;w[21]=0;w[22]=1;return 0;
}
static inline int Ace6MemWriteBegin(Ace6MemWriteLease *s,int post_ready,int resident,int pinned)
{if(!s||s->phase||!post_ready||!resident||!pinned)return -1;s->phase=1;return 0;}
static inline int Ace6MemWriteCheckRing(const volatile uint32_t *ring,unsigned words)
{
 uint32_t expected[23]={};if(!ring||words!=8192||Ace6MemWriteExpected(expected))return -1;
 for(unsigned n=0;n<words;++n)if(ring[n]!=(n<23?expected[n]:0u))return -1;return 0;
}
static inline int Ace6MemWriteKick(Ace6MemWriteLease *s,const volatile uint32_t *ring,unsigned words,uint32_t wptr)
{
 if(s->phase!=1||s->kicks>=200||wptr!=23||Ace6MemWriteCheckRing(ring,words))return Ace6MemWriteBad(s,1);
 s->kicks++;return 0; /* Before I/O: a failed write may already be effective. */
}
static inline int Ace6MemWriteKickResult(Ace6MemWriteLease *s,int rc)
{return s->phase!=1?-1:(rc?Ace6MemWriteBad(s,2):0);}
static inline int Ace6MemWriteSubmitted(Ace6MemWriteLease *s,int rc,unsigned fence,unsigned submissions,unsigned wptr)
{
 if(s->phase!=1)return -1;
 if(rc||!s->kicks||fence!=1||submissions!=3||wptr!=23)return Ace6MemWriteBad(s,3);
 s->submitted=1;s->phase=2;return 0;
}
static inline int Ace6MemWriteCompleted(Ace6MemWriteLease *s,int wait_ok,unsigned retired_fence,unsigned observed,
 unsigned rptr,unsigned shadow,unsigned bv_shadow,unsigned scratch)
{
 if(s->phase!=2)return -1;
 if(!wait_ok||retired_fence!=1||observed!=1||rptr!=23||shadow!=23||bv_shadow>=8192||scratch!=Ace6MemWriteValue)
  return Ace6MemWriteBad(s,4);
 s->completed=1;return 0;
}
static inline int Ace6MemWriteStopped(Ace6MemWriteLease *s,int idle,int halt_written,unsigned gx,unsigned client,unsigned arb,int irq_mask_zero)
{
 if(s->phase!=2||!s->completed)return -1;
 if(!idle||!halt_written||!(gx&1)||!(client&1)||!(arb&2)||!irq_mask_zero)return Ace6MemWriteBad(s,5);
 s->stopped=1;s->phase=3;return 0;
}
static inline int Ace6MemWriteRetired(Ace6MemWriteLease *s,int roots_cleared,int data_checked,int resources_released)
{
 if(s->phase!=3||!s->stopped)return -1;
 if(!roots_cleared||!data_checked||!resources_released)return Ace6MemWriteBad(s,6);
 s->retired=1;s->phase=4;return 0;
}
/* Native16 packed offsets. All other bytes, including timestamp BV fence
 * +12, scratch padding and the committed power-up page, remain immutable. */
static inline int Ace6MemWriteMutableByte(unsigned off)
{return (off>=0x2c000&&off<0x2c00c)||(off>=0x34000&&off<0x34004);}
#endif
