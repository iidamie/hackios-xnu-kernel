/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <string.h>
/* Sm8750Scm.h first. Restrict this bring-up to capability queries, PAS13
 * support and GPU_INIT_REGS(9). No PAS start, memory argument or aperture grant. */
typedef struct {
 uint32_t phase,closing,pending_wait,interrupted,call_ctx,wq_ctx,calls,denied,init_issued;
 uint64_t request[8],session;
} Ace6ScmGate;
static inline int Ace6ScmCanReturn(const Ace6ScmGate *s){return !__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);}
static inline int Ace6ScmPrepareReturn(Ace6ScmGate *s){__atomic_store_n(&s->closing,1,__ATOMIC_RELEASE);return Ace6ScmCanReturn(s);}
static inline int Ace6ScmBegin(Ace6ScmGate *s,int clocks,int thread_ok)
{
 if(!clocks||!thread_ok||__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE))return 0;
 uint32_t zero=0;if(!__atomic_compare_exchange_n(&s->phase,&zero,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return 0;
 if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE)){__atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return 0;}
 s->pending_wait=s->interrupted=0;return 1;
}
static inline int Ace6ScmAuthorize(Ace6ScmGate *s,const uint64_t r[8])
{
 if(__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE)!=1)goto deny;
 if(r[0]==1){
  if(!s->interrupted||r[6]!=s->session)goto deny;
  for(unsigned n=1;n<8;++n)if(n!=6&&r[n]!=s->request[n])goto deny;
  s->calls++;return 1;
 }
 if(s->interrupted||r[5]||r[6]||r[7])goto deny;
 if(s->pending_wait==1&&r[0]!=SM8750_SCM_WAITQ_GET_WQ_CTX&&r[0]!=SM8750_SCM_WAITQ_RESUME)goto deny;
 if(s->pending_wait==2&&r[0]!=SM8750_SCM_WAITQ_ACK)goto deny;
 if(r[0]==SM8750_SCM_WAITQ_GET_INFO||r[0]==SM8750_SCM_WAITQ_GET_WQ_CTX){
  if(r[1]||r[2]||r[3]||r[4])goto deny;
 }else if(r[0]==SM8750_SCM_WAITQ_RESUME||r[0]==SM8750_SCM_WAITQ_ACK){
  if(s->pending_wait!=(r[0]==SM8750_SCM_WAITQ_RESUME?1u:2u)||r[1]!=1||r[2]!=s->call_ctx||r[3]||r[4])goto deny;
 }else if(r[0]==SM8750_SCM_IS_CALL_AVAIL){
  if(r[1]!=1||r[3]||r[4]||(r[2]!=0x02002801&&r[2]!=0x02000c1b&&r[2]!=0x02000207))goto deny;
 }else if(r[0]==SM8750_SCM_PAS_IS_SUPPORTED){
  if(r[1]!=1||r[2]!=13||r[3]||r[4])goto deny;
 }else if(r[0]==SM8750_SCM_GPU_INIT_REGS){
  if(r[1]!=1||r[2]!=9||r[3]||r[4])goto deny;
  s->init_issued++;
 }else goto deny;
 memcpy(s->request,r,sizeof s->request);s->calls++;return 1;
deny:
 s->denied++;return 0;
}
static inline void Ace6ScmObserve(Ace6ScmGate *s,const uint64_t r[8])
{
 if((int64_t)r[0]==Sm8750ScmX0Interrupted){s->interrupted=1;s->session=r[6];return;}
 s->interrupted=0;
 if((int64_t)r[0]==Sm8750ScmX0WaitqSleep||(int64_t)r[0]==Sm8750ScmX0WaitqWake){
  s->pending_wait=(int64_t)r[0]==Sm8750ScmX0WaitqSleep?1u:2u;s->wq_ctx=(uint32_t)r[1];s->call_ctx=(uint32_t)r[2];return;
 }
 if(s->request[0]==SM8750_SCM_WAITQ_RESUME||s->request[0]==SM8750_SCM_WAITQ_ACK)s->pending_wait=0;
}
static inline int Ace6ScmFinish(Ace6ScmGate *s,int retain)
{
 const int unsafe=retain||s->pending_wait||s->interrupted;
 __atomic_store_n(&s->phase,unsafe?2u:0u,__ATOMIC_RELEASE);return !unsafe;
}
