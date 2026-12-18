/* SPDX-License-Identifier: MIT */
#ifndef ACE6_COHERENCE_COMMANDS_H
#define ACE6_COHERENCE_COMMANDS_H
#include "CoherenceReadPlan.h"
/* Fixed sequential diagnostic. One V4 read and eight dirty V9a reads.
 * Never admits arbitrary addresses, ring wrap, interrupts or a failed retry.
 * Stage the journal BEFORE the first possible effective WPTR write. */
typedef struct {
 uint32_t sequence,target,observed,retired,rptr,shadow,bv,mask,scratch,hash,words,idle;
} Ace6CoherenceSample;
typedef struct {
 uint32_t phase,code,pending,done,kicks,total_kicks,stopped,retired;
 uint32_t rptr,bv,mask,scratch,rbbm,irq,global,cx;
 Ace6CoherenceSample sample[9];
} Ace6CoherenceCommands;
static inline int Ace6CoherenceCommandsBad(Ace6CoherenceCommands *s,unsigned code)
{if(!s->code)s->code=code;s->phase=5;return -1;}
static inline int Ace6CoherenceCommandsCanReturn(const Ace6CoherenceCommands *s)
{return (s->phase==0||s->phase==4)&&!s->code;}
static inline unsigned Ace6CoherenceCommandEnd(unsigned n)
{return n?127+394*n:127;}
static inline int Ace6CoherenceCommandsBegin(Ace6CoherenceCommands *s,int prior_complete,int resident,int pinned)
{
 if(!s||s->phase||!prior_complete||!resident||!pinned)return -1;
 s->phase=1;return 0;
}
static inline int Ace6CoherenceCommandPrepare(Ace6CoherenceCommands *s,unsigned n)
{
 if(s->phase!=1||s->pending||n!=s->done||n>=9)return Ace6CoherenceCommandsBad(s,1);
 s->pending=1;s->kicks=0;return 0;
}
static inline int Ace6CoherenceCommandKick(Ace6CoherenceCommands *s,const volatile uint32_t *ring,unsigned capacity,unsigned wptr)
{
 if(s->phase!=1||s->pending!=1||s->done>=9||s->kicks>=200||
  wptr!=Ace6CoherenceCommandEnd(s->done)||Ace6CoherenceCheckRingThrough(ring,capacity,s->done+1))
  return Ace6CoherenceCommandsBad(s,2);
 s->kicks++;s->total_kicks++;return 0;
}
static inline int Ace6CoherenceCommandKickResult(Ace6CoherenceCommands *s,int rc)
{return s->phase!=1||s->pending!=1?-1:(rc?Ace6CoherenceCommandsBad(s,3):0);}
static inline int Ace6CoherenceCommandSubmitted(Ace6CoherenceCommands *s,int rc,unsigned sequence,unsigned submissions,unsigned target)
{
 if(s->phase!=1||s->pending!=1)return -1;
 if(rc||!s->kicks||sequence!=s->done+2||submissions!=s->done+4||target!=Ace6CoherenceCommandEnd(s->done))
  return Ace6CoherenceCommandsBad(s,4);
 s->pending=2;return 0;
}
static inline int Ace6CoherenceCommandCompleted(Ace6CoherenceCommands *s,int wait_ok,unsigned sequence,
 unsigned observed,unsigned retired,unsigned target,unsigned shadow,unsigned bv,int idle,
 const volatile uint32_t *output,unsigned words)
{
 if(s->phase!=1||s->pending!=2||s->done>=9)return -1;
 const unsigned n=s->done,count=n?64:16;
 if(!wait_ok||sequence!=n+2||observed!=sequence||retired!=sequence||
  target!=Ace6CoherenceCommandEnd(n)||s->rptr!=target||shadow!=target||bv>=8192||
  !idle||s->mask||s->scratch!=sequence||!output||words!=count)return Ace6CoherenceCommandsBad(s,5);
 uint32_t hash=2166136261u;
 for(unsigned i=0;i<count;++i){
  const uint32_t want=n?Ace6CoherenceV9Pattern(n-1,i,0):Ace6CoherenceV4Pattern(i);
  if(output[i]!=want)return Ace6CoherenceCommandsBad(s,6);
  hash=(hash^output[i])*16777619u;
 }
 s->sample[n]=(Ace6CoherenceSample){sequence,target,observed,retired,s->rptr,shadow,bv,s->mask,s->scratch,hash,count,1};
 s->done++;s->pending=0;if(s->done==9)s->phase=2;return 0;
}
static inline int Ace6CoherenceCommandsStopped(Ace6CoherenceCommands *s,int halted,unsigned gx,unsigned client,unsigned arb,int leaf_removed)
{
 if(s->phase!=2||s->done!=9||s->pending)return -1;
 if(!halted||gx==UINT32_MAX||client==UINT32_MAX||arb==UINT32_MAX||
  !(gx&1)||!(client&1)||!(arb&2)||!leaf_removed)return Ace6CoherenceCommandsBad(s,7);
 s->stopped=1;s->phase=3;return 0;
}
static inline int Ace6CoherenceCommandsRetired(Ace6CoherenceCommands *s,int root_detached,int memory_checked,int released)
{
 if(s->phase!=3||!s->stopped)return -1;
 if(!root_detached||!memory_checked||!released)return Ace6CoherenceCommandsBad(s,8);
 s->retired=1;s->phase=4;return 0;
}
#endif
