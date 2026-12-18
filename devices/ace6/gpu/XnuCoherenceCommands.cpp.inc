/* SPDX-License-Identifier: MIT */
static int a6coh_poll_idle(void *)
{
 if(a6ci_binding.ops->delay(a6ci_binding.ops->cookie,1000)){
  (void)Ace6CoherenceCommandsBad(&a6ci_binding.lease->coherence,9);
  return Ace6CpInitBad(a6ci_binding.lease,30);
 }return 0;
}
static int a6coh_commands(NativeAdrenoRing &ring,A830Cp &cp,Ace6CpInitLease *s,
 const Ace6CpSetupView *v,const Ace6CpExecutionHooks *h)
{
 auto *c=&s->coherence;
 if(!h->resident||!hakios_ace6_gpu_coherence_enabled()||s->phase!=1||s->step!=30||
  !s->memwrite.completed||ring.writeIndex()!=23||ring.lastSubmitted()!=1||ring.completedFence()!=1||
  Ace6CoherenceCheckRingThrough(reinterpret_cast<const volatile uint32_t *>(v->ring),8192,0)||
  Ace6CoherenceCommandsBegin(c,1,h->resident(h->cookie),1))return Ace6CpInitBad(s,30);
 if(hakios_ace6_gpu_coherence_leaf_insert())return Ace6CpInitBad(s,30);
 for(unsigned n=0;n<9;++n){
  // CPU source writes happen only between completed, idle submissions.
  // This callback performs no source clean, invalidate, or republishing.
  if(n&&hakios_ace6_gpu_coherence_dirty_v9(n-1))return Ace6CpInitBad(s,30);
  if(Ace6CoherenceCommandPrepare(c,n)||!h->resident(h->cookie))return Ace6CpInitBad(s,30);
  uint32_t words[387]={};
  const int count=Ace6CoherenceCopy(n?1:0,words,387);
  if(count<0)return Ace6CpInitBad(s,30);
  s->step=24;uint32_t sequence=0,observed=0;
  a6ci_lock(nullptr);const int submitted=ring.submit(words,(unsigned)count,&sequence);a6ci_unlock(nullptr);
  if(Ace6CoherenceCommandSubmitted(c,submitted,sequence,ring.submissions(),ring.writeIndex()))
   return Ace6CpInitBad(s,30);
  const NativeAdrenoRingClock clock={nullptr,a6ci_now,a6coh_poll_idle};
  const auto waited=ring.wait(sequence,&clock,100000,&observed);
  if(waited!=NativeAdrenoRingFenceComplete){
   (void)Ace6CoherenceCommandsBad(c,10);return Ace6CpInitBad(s,30);
  }
  a6ci_lock(nullptr);const int idle=cp.waitIdle(100000);a6ci_unlock(nullptr);
  if(idle||a6ci_rd(nullptr,A8XX_RBBM_INT_0_MASK,&c->mask)||
   a6ci_rd(nullptr,A8XX_CP_SCRATCH_GLOBAL(2),&c->scratch)){
   (void)Ace6CoherenceCommandsBad(c,11);return Ace6CpInitBad(s,30);
  }
  const auto *output=reinterpret_cast<const volatile uint32_t *>(v->scratch+(n?0x200:0x100));
  if(Ace6CoherenceCommandCompleted(c,1,sequence,observed,ring.completedFence(),ring.writeIndex(),
   ring.memptrs()[0],ring.memptrs()[2],1,output,n?64:16))return Ace6CpInitBad(s,30);
  s->step=30;
  // Native owner independently checks each result before the next dirty round.
  if(n?hakios_ace6_gpu_coherence_observe_v9(n-1,sequence,ring.writeIndex(),1):
   hakios_ace6_gpu_coherence_observe_v4(sequence,ring.writeIndex(),1))return Ace6CpInitBad(s,30);
 }
 if(hakios_ace6_gpu_coherence_sources_check())return Ace6CpInitBad(s,30);
 return 0;
}
