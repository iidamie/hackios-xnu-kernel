/* SPDX-License-Identifier: MIT */
#ifndef ACE6_COHERENCE_DIAGNOSTICS_H
#define ACE6_COHERENCE_DIAGNOSTICS_H
#include "CoherenceCommands.h"
#include "CoherenceService.h"
#include "CpMemoryService.h"
/* Saved observations only: no hardware access and no cleanup authority.
 * One 64-bit field is sampled atomically; different fields may span updates. */
#define A6CD(x) __atomic_load_n(&(x),__ATOMIC_RELAXED)
static inline int Ace6CoherenceDiagnosticWords(unsigned page,const Ace6CoherenceReport *r,
 const Ace6CoherenceCommands *s,const Ace6CpMemoryReport *m,uint32_t v[4])
{
 if(!r||!s||!m||!v||page<111||page>158)return 0;
 if(page>=122&&page<=129){
  const unsigned i=(page-122)*2;
  const uint64_t a=A6CD(r->par[i]),b=A6CD(r->par[i+1]);
  v[0]=(uint32_t)a;v[1]=(uint32_t)(a>>32);v[2]=(uint32_t)b;v[3]=(uint32_t)(b>>32);return 1;
 }
 if(page>=130&&page<=156){
  const Ace6CoherenceSample *a=&s->sample[(page-130)/3];
  switch((page-130)%3){
   case 0:v[0]=A6CD(a->sequence);v[1]=A6CD(a->target);v[2]=A6CD(a->observed);v[3]=A6CD(a->retired);break;
   case 1:v[0]=A6CD(a->rptr);v[1]=A6CD(a->shadow);v[2]=A6CD(a->bv);v[3]=A6CD(a->mask);break;
   default:v[0]=A6CD(a->scratch);v[1]=A6CD(a->hash);v[2]=A6CD(a->words);v[3]=A6CD(a->idle);break;
  }return 1;
 }
 const uint64_t table=A6CD(r->table_pa),v4=A6CD(r->v4_pa),v9=A6CD(r->v9_pa),leaf=A6CD(r->leaf_value);
 switch(page){
  case 111:v[0]=A6CD(r->phase);v[1]=A6CD(r->enabled);v[2]=A6CD(r->code);v[3]=A6CD(r->active);break;
  case 112:v[0]=A6CD(r->cpu_checked);v[1]=A6CD(r->leaf_phase);v[2]=A6CD(r->leaf_step);v[3]=A6CD(r->leaf_code);break;
  case 113:v[0]=A6CD(r->leaf_stores);v[1]=A6CD(r->leaf_cleans);v[2]=A6CD(r->leaf_syncs);v[3]=A6CD(r->leaf_polls);break;
  case 114:v[0]=A6CD(r->rounds);v[1]=A6CD(r->read_phase);v[2]=A6CD(r->padding_checked);v[3]=A6CD(r->operation);break;
  case 115:v[0]=A6CD(s->phase);v[1]=A6CD(s->code);v[2]=A6CD(s->pending);v[3]=A6CD(s->done);break;
  case 116:v[0]=A6CD(s->kicks);v[1]=A6CD(s->total_kicks);v[2]=A6CD(s->stopped);v[3]=A6CD(s->retired);break;
  case 117:v[0]=A6CD(s->rptr);v[1]=A6CD(s->bv);v[2]=A6CD(s->mask);v[3]=A6CD(s->scratch);break;
  case 118:v[0]=A6CD(s->rbbm);v[1]=A6CD(s->irq);v[2]=A6CD(s->global);v[3]=A6CD(s->cx);break;
  case 119:v[0]=(uint32_t)table;v[1]=(uint32_t)(table>>32);v[2]=(uint32_t)v4;v[3]=(uint32_t)(v4>>32);break;
  case 120:v[0]=(uint32_t)v9;v[1]=(uint32_t)(v9>>32);v[2]=A6CD(m->coherence_armed);v[3]=A6CD(m->coherence_retired);break;
  case 121:v[0]=A6CD(m->memwrite_fence);v[1]=A6CD(m->memwrite_rptr);v[2]=A6CD(m->memwrite_shadow);v[3]=A6CD(m->memwrite_bv);break;
  case 157:v[0]=A6CD(r->leaf_index);v[1]=(uint32_t)leaf;v[2]=(uint32_t)(leaf>>32);v[3]=A6CD(m->memwrite_stopped);break;
  case 158:v[0]=A6CD(m->phase);v[1]=A6CD(m->released);v[2]=A6CD(m->immutable_checked);v[3]=A6CD(m->mutable_bytes);break;
  default:return 0;
 }return 1;
}
#undef A6CD
static inline int Ace6CoherenceDiagnosticOptIn(unsigned mode,unsigned requested)
{return requested>1||(requested&&mode!=23)?-1:(int)requested;}
#endif
