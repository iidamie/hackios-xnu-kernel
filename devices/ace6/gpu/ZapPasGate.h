/* SPDX-License-Identifier: MIT */
#pragma once
#include "ScmGate.h"
/* Private, unbound PAS13 diagnostic gate. Sm8750Scm.h must precede this
 * header. No new operation is admitted by the existing GPU security gate.
 * A future binding must hold its outer SCM owner, the entire native16 WC
 * metadata page and board reserved-region ownership before Begin.
 * Only INIT_IMAGE -> MEM_SETUP -> AUTH_AND_RESET -> SHUTDOWN is admitted.
 * The unchanged SCM engine may resume INTERRUPTED/WAITQ and retry EBUSY,
 * but a finished failed call is quarantined and never restarted.
 */
#define ACE6_ZAP_PAS_SHUTDOWN SM8750_SCM_FID(0,Sm8750ScmSvcPil,6)
typedef struct {
 Ace6ScmGate transport;
 uint64_t metadata;
 uint32_t stage,attempted,completed,quarantined;
} Ace6ZapPasGate;
static inline uint32_t Ace6ZapPasFid(unsigned stage)
{
 const uint32_t f[]={0,SM8750_SCM_PAS_INIT_IMAGE,SM8750_SCM_PAS_MEM_SETUP,SM8750_SCM_PAS_AUTH_AND_RESET,ACE6_ZAP_PAS_SHUTDOWN};
 return stage<=4?f[stage]:0;
}
static inline int Ace6ZapPasBegin(Ace6ZapPasGate *s,uint64_t metadata,int ready,int thread_ok)
{
 if(!s||s->stage||s->quarantined||!metadata||(metadata&16383)||metadata>((UINT64_C(1)<<36)-16384))return 0;
 if(!Ace6ScmBegin(&s->transport,ready,thread_ok))return 0;
 s->metadata=metadata;s->stage=1;return 1;
}
static inline int Ace6ZapPasAuthorize(Ace6ZapPasGate *s,const uint64_t r[8])
{
 if(!s||!r)return 0;Ace6ScmGate *g=&s->transport;
 if(g->phase!=1||s->quarantined||s->stage<1||s->stage>4)goto deny;
 if(r[0]==1||r[0]==SM8750_SCM_WAITQ_GET_WQ_CTX||r[0]==SM8750_SCM_WAITQ_RESUME)
  return Ace6ScmAuthorize(g,r);
 if(g->interrupted||g->pending_wait||r[0]!=Ace6ZapPasFid(s->stage)||r[2]!=13||r[5]||r[6]||r[7])goto deny;
 if(s->stage==1){if(r[1]!=0x82||r[3]!=s->metadata||r[4])goto deny;}
 else if(s->stage==2){if(r[1]!=3||r[3]!=UINT64_C(0x9b09a000)||r[4]!=4096)goto deny;}
 else if(r[1]!=1||r[3]||r[4])goto deny;
 memcpy(g->request,r,sizeof g->request);g->calls++;s->attempted|=1u<<(s->stage-1);return 1;
deny:g->denied++;return 0;
}
static inline void Ace6ZapPasObserve(Ace6ZapPasGate *s,const uint64_t r[8])
{Ace6ScmObserve(&s->transport,r);}
static inline int Ace6ZapPasComplete(Ace6ZapPasGate *s,const Sm8750SmcResult *r)
{
 if(!s||!r||s->transport.phase!=1||s->stage<1||s->stage>4||s->quarantined)return 0;
 const uint32_t bit=1u<<(s->stage-1);
 if(!(s->attempted&bit)||r->fid!=Ace6ZapPasFid(s->stage)||r->status!=Sm8750ScmOk||r->x0||(uint32_t)r->x1||
  s->transport.pending_wait||s->transport.interrupted){
  s->quarantined=1;(void)Ace6ScmFinish(&s->transport,1);return 0;
 }
 s->completed|=bit;s->stage++;
 if(s->stage==5)return Ace6ScmFinish(&s->transport,0);return 1;
}
static inline int Ace6ZapPasCanReturn(const Ace6ZapPasGate *s)
{return s&&!s->quarantined&&Ace6ScmCanReturn(&s->transport)&&(s->stage==0||s->stage==5);}
static inline int Ace6ZapPasPrepareReturn(Ace6ZapPasGate *s)
{if(!s)return 0;(void)Ace6ScmPrepareReturn(&s->transport);return Ace6ZapPasCanReturn(s);}
