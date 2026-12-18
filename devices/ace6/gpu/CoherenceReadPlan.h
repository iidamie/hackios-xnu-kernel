/* SPDX-License-Identifier: MIT */
#ifndef ACE6_COHERENCE_READ_PLAN_H
#define ACE6_COHERENCE_READ_PLAN_H
#include "MemWriteContract.h"
#include "ArmSmmu4K.h"
#include <string.h>
/* Preparation only. V4 needs a live-leaf transaction, barrier-only visibility
 * and bounded TLB maintenance; building an inactive table does not test V4.
 * V9a needs eight dirty CPU writes with NO clean during its readback rounds.
 * This contract never grants write-coherent mappings or a coherence level. */
enum {
 Ace6CoherenceNativeBytes=16384,Ace6CoherenceGpuBytes=4096,
 Ace6CoherenceV4Iova=0x400000,Ace6CoherenceV9Iova=0x404000,
 Ace6CoherenceV4Words=16,Ace6CoherenceLines=64,Ace6CoherenceRounds=8,
 Ace6CoherenceV4CopyWords=97,Ace6CoherenceV9CopyWords=387,
 Ace6CoherenceV4End=127,Ace6CoherenceFinalEnd=3279
};
static inline uint32_t Ace6CoherenceV4Pattern(unsigned);
static inline uint32_t Ace6CoherenceV9Pattern(unsigned,unsigned,unsigned);
static inline int Ace6CoherenceCopy(unsigned,uint32_t *,unsigned);
static inline unsigned Ace6CoherenceCopyWords(unsigned);
/* XNU's default WB CPU mapping is SH=2 (outer shareable); SH=3 is also
 * shareable. Neither CPU attribute is proof of GPU coherence. The device
 * V9a leaf remains WB+IS, and only the measured copies can qualify reads. */
static inline int Ace6CoherenceCpuParMatches(uint64_t par,uint64_t physical)
{
 const unsigned sh=(unsigned)((par>>7)&3);
 return !(par&1)&&(par>>56)==0xff&&(sh==2||sh==3)&&
  (par&UINT64_C(0x0000000ffffff000))==physical;
}
static inline int Ace6CoherenceAppendFence(uint32_t *ring,unsigned *at,unsigned sequence)
{
 if(!ring||!at||*at>8192-7||AdrenoPM4Type4(A8XX_CP_SCRATCH_GLOBAL(2),1,&ring[*at])!=AdrenoPM4Success)return -1;
 ring[*at+1]=sequence;
 if(AdrenoPM4Type7(A8XX_PM4_CP_EVENT_WRITE7,4,&ring[*at+2])!=AdrenoPM4Success)return -1;
 ring[*at+3]=A830_FENCE_EVENT_IRQ;ring[*at+4]=(uint32_t)A830_GPU_VA_MEMPTRS+A830_MEMPTRS_FENCE;
 ring[*at+5]=0;ring[*at+6]=sequence;*at+=7;return 0;
}
static inline int Ace6CoherenceExpectedRing(uint32_t *ring,unsigned capacity,unsigned *end)
{
 if(!ring||!end||capacity<8192)return -1;for(unsigned n=0;n<8192;++n)ring[n]=0;
 uint32_t mem[23]={};if(Ace6MemWriteExpected(mem))return -1;
 for(unsigned n=0;n<23;++n)ring[n]=mem[n];unsigned at=23;
 for(unsigned submission=0;submission<9;++submission){
  uint32_t words[Ace6CoherenceV9CopyWords]={};const unsigned which=submission?1:0;
  const int count=Ace6CoherenceCopy(which,words,Ace6CoherenceV9CopyWords);if(count<0||(unsigned)count!=Ace6CoherenceCopyWords(which))return -1;
  if(at+(unsigned)count+7>8192)return -1;memcpy(ring+at,words,(unsigned)count*4);at+=(unsigned)count;
  if(Ace6CoherenceAppendFence(ring,&at,submission+2))return -1;
 }
 *end=at;return at==Ace6CoherenceFinalEnd?0:-1;
}
static inline int Ace6CoherenceExpectedScratch(uint32_t *out,unsigned capacity,int complete)
{
 if(!out||capacity<1024)return -1;for(unsigned n=0;n<1024;++n)out[n]=0;
 out[0]=Ace6MemWriteValue;if(!complete)return 0;
 for(unsigned n=0;n<16;++n)out[0x100/4+n]=Ace6CoherenceV4Pattern(n);
 for(unsigned n=0;n<64;++n)out[0x200/4+n]=Ace6CoherenceV9Pattern(7,n,0);
 return 0;
}
static inline int Ace6CoherenceCheckRingThrough(const volatile uint32_t *ring,unsigned capacity,unsigned submissions)
{
 if(!ring||capacity!=8192||submissions>9)return -1;uint32_t prefix[23]={};if(Ace6MemWriteExpected(prefix))return -1;
 for(unsigned n=0;n<23;++n)if(ring[n]!=prefix[n])return -1;unsigned at=23;
 for(unsigned submission=0;submission<submissions;++submission){
  uint32_t words[394]={};const int count=Ace6CoherenceCopy(submission?1:0,words,387);if(count<0)return -1;
  unsigned end=(unsigned)count;if(Ace6CoherenceAppendFence(words,&end,submission+2))return -1;
  for(unsigned n=0;n<end;++n)if(ring[at+n]!=words[n])return -1;at+=end;
 }
 if(at!=(submissions?127+394*(submissions-1):23))return -1;
 for(;at<8192;++at)if(ring[at])return -1;return 0;
}
static inline int Ace6CoherenceCheckRing(const volatile uint32_t *ring,unsigned capacity)
{return Ace6CoherenceCheckRingThrough(ring,capacity,9);}
static inline uint32_t Ace6CoherenceScratchWord(unsigned n)
{
 if(n==0)return Ace6MemWriteValue;
 if(n>=0x100/4&&n<0x100/4+16)return Ace6CoherenceV4Pattern(n-0x100/4);
 if(n>=0x200/4&&n<0x200/4+64)return Ace6CoherenceV9Pattern(7,n-0x200/4,0);
 return 0;
}
static inline int Ace6CoherenceMutableByte(unsigned off)
{return (off>=0x2c000&&off<0x2c00c)||(off>=0x34000&&off<0x34004)||(off>=0x34100&&off<0x34140)||(off>=0x34200&&off<0x34300);}
static inline uint32_t Ace6CoherenceV4Pattern(unsigned word)
{return 0x4f4f0000u|word*0x111u;}
static inline uint32_t Ace6CoherenceV9Pattern(unsigned round,unsigned line,unsigned word)
{return 0xa9000000u|(round<<20)|(line<<8)|word;}
static inline ArmSmmu4KRange Ace6CoherenceRange(unsigned which,uint64_t physical)
{
 ArmSmmu4KRange r={which?Ace6CoherenceV9Iova:Ace6CoherenceV4Iova,physical,4096,
  ArmSmmu4KRead|ArmSmmu4KPrivileged,which?1u:0u,which?3u:2u};return r;
}
static inline int Ace6CoherenceAllocationPair(uint64_t a,uint64_t b,unsigned bits)
{
 if(bits!=36||!a||!b||((a|b)&16383)||a>((UINT64_C(1)<<36)-16384)||b>((UINT64_C(1)<<36)-16384))return 0;
 return a+16384<=b||b+16384<=a;
}
static inline unsigned Ace6CoherenceCopyWords(unsigned which)
{return which?387:97;}
static inline int Ace6CoherenceCopy(unsigned which,uint32_t *out,unsigned capacity)
{
 if(which>1||!out||capacity<Ace6CoherenceCopyWords(which))return -1;
 unsigned at=0;
 if(which){if(AdrenoPM4Type7(A8XX_PM4_CP_EVENT_WRITE7,1,&out[at++])!=AdrenoPM4Success)return -1;out[at++]=A8XX_EVENT_CACHE_INVALIDATE7;}
 const unsigned count=which?64:16,stride=which?64:4,source=which?0x404000:0x400000,dest=which?0x302200:0x302100;
 for(unsigned n=0;n<count;++n){
  if(AdrenoPM4Type7(A8XX_PM4_CP_MEM_TO_MEM,5,&out[at++])!=AdrenoPM4Success)return -1;
  out[at++]=0;out[at++]=dest+4*n;out[at++]=0;out[at++]=source+stride*n;out[at++]=0;
 }
 if(AdrenoPM4Type7(A8XX_PM4_CP_WAIT_MEM_WRITES,0,&out[at++])!=AdrenoPM4Success)return -1;
 return at==Ace6CoherenceCopyWords(which)?(int)at:-1;
}
typedef struct {
 unsigned phase,rounds,v4_checked,v9_checked,code;
} Ace6CoherenceReadLease;
static inline int Ace6CoherenceReadBad(Ace6CoherenceReadLease *s,unsigned code)
{if(!s->code)s->code=code;s->phase=5;return -1;}
static inline int Ace6CoherenceReadBegin(Ace6CoherenceReadLease *s,int native_pinned,int live_leaf_owner,int resident)
{if(!s||s->phase||!native_pinned||!live_leaf_owner||!resident)return -1;s->phase=1;return 0;}
static inline int Ace6CoherenceV4Observed(Ace6CoherenceReadLease *s,const volatile uint32_t *out,
 unsigned fence,unsigned target,int wait_ok,int table_cleaned)
{
 if(s->phase!=1)return -1;
 if(!out||!wait_ok||fence!=2||target!=127||table_cleaned)return Ace6CoherenceReadBad(s,1);
 for(unsigned n=0;n<16;++n)if(out[n]!=Ace6CoherenceV4Pattern(n))return Ace6CoherenceReadBad(s,2);
 s->v4_checked=16;s->phase=2;return 0;
}
static inline int Ace6CoherenceV9Observed(Ace6CoherenceReadLease *s,unsigned round,
 const volatile uint32_t *out,unsigned fence,unsigned target,int wait_ok,int cpu_cleaned)
{
 if(s->phase!=2||round!=s->rounds||round>=8)return Ace6CoherenceReadBad(s,3);
 if(!out||!wait_ok||fence!=3+round||target!=127+394*(round+1)||cpu_cleaned)return Ace6CoherenceReadBad(s,4);
 for(unsigned n=0;n<64;++n)if(out[n]!=Ace6CoherenceV9Pattern(round,n,0))return Ace6CoherenceReadBad(s,5);
 s->v9_checked+=64;s->rounds++;if(s->rounds==8)s->phase=3;return 0;
}
static inline int Ace6CoherenceReadRetired(Ace6CoherenceReadLease *s,int halted,int unmapped,int tlb_synced,int backing_released)
{
 if(s->phase!=3||!s->v4_checked||s->rounds!=8)return -1;
 if(!halted||!unmapped||!tlb_synced||!backing_released)return Ace6CoherenceReadBad(s,6);
 s->phase=4;return 0;
}
#endif
