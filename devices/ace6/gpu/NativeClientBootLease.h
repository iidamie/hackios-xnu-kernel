/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_CLIENT_BOOT_LEASE_H
#define ACE6_NATIVE_CLIENT_BOOT_LEASE_H
#include <stdint.h>
typedef struct {uint32_t word;} Ace6NativeClientBootLease;
static inline int Ace6ClientBootProfileValid(uint32_t client,uint32_t mode,uint32_t vm,uint32_t coherence){return vm==1&&!coherence&&(((client==1||client==6||client==7||client==8||client==9||client==12||client==13||client==16)&&mode==6)||((client==2||client==3||client==4||client==5||client==10||client==11||client==14||client==15||client==17||client==18)&&mode==23));}
enum {Ace6ClientBootIdle=0,Ace6ClientBootQueued=1,Ace6ClientBootRunning=2,Ace6ClientBootFinished=3,Ace6ClientBootFailed=4,Ace6ClientBootClosing=128};
static inline uint32_t Ace6ClientBootWord(const Ace6NativeClientBootLease *s){return __atomic_load_n(&s->word,__ATOMIC_ACQUIRE);}
static inline int Ace6ClientBootStart(Ace6NativeClientBootLease *s){uint32_t idle=0;return __atomic_compare_exchange_n(&s->word,&idle,Ace6ClientBootQueued,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);}
static inline int Ace6ClientBootBegin(Ace6NativeClientBootLease *s){
 uint32_t queued=Ace6ClientBootQueued;if(__atomic_compare_exchange_n(&s->word,&queued,Ace6ClientBootRunning,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return 1;
 queued=Ace6ClientBootQueued|Ace6ClientBootClosing;
 (void)__atomic_compare_exchange_n(&s->word,&queued,Ace6ClientBootFinished|Ace6ClientBootClosing,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);return 0;
}
static inline int Ace6ClientBootCanReturn(const Ace6NativeClientBootLease *s){const uint32_t p=Ace6ClientBootWord(s)&127;return p==Ace6ClientBootIdle||p==Ace6ClientBootFinished;}
/* Automatic return starts only after a successful worker acknowledgement.
 * A manual return owns Closing and must not arm another timer. */
static inline int Ace6ClientBootTimerReady(const Ace6NativeClientBootLease *s){return Ace6ClientBootWord(s)==Ace6ClientBootFinished;}
static inline int Ace6ClientBootPrepareReturn(Ace6NativeClientBootLease *s){__atomic_fetch_or(&s->word,Ace6ClientBootClosing,__ATOMIC_ACQ_REL);return Ace6ClientBootCanReturn(s);}
static inline int Ace6ClientBootStopRequested(const Ace6NativeClientBootLease *s){return (Ace6ClientBootWord(s)&Ace6ClientBootClosing)!=0;}
static inline int Ace6ClientBootFinish(Ace6NativeClientBootLease *s,int safe){
 uint32_t old=Ace6ClientBootWord(s);for(;;){if((old&127)!=Ace6ClientBootRunning)return 0;
  const uint32_t next=(old&Ace6ClientBootClosing)|(safe?Ace6ClientBootFinished:Ace6ClientBootFailed);
  if(__atomic_compare_exchange_n(&s->word,&old,next,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return safe!=0;}
}
static inline void Ace6ClientBootFail(Ace6NativeClientBootLease *s){__atomic_fetch_or(&s->word,Ace6ClientBootClosing,__ATOMIC_ACQ_REL);__atomic_store_n(&s->word,Ace6ClientBootFailed|Ace6ClientBootClosing,__ATOMIC_RELEASE);}
#endif
