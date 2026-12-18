/* SPDX-License-Identifier: MIT */
/* Explicit compile-only entries; no production call site or phone execution. */
#include "NativeClientSession.h"
#include "CpNopReadback.h"
extern "C" IOReturn ace6_fixed_nop_target_open(void *task,Ace6NativeClientSession *s,const Ace6NativeClientEnvironment *e,NativeAdrenoRing *ring,Ace6FrozenNopIb *ib){
 if(!task||!s||!e||!ring||!ib)return kIOReturnBadArgument;
 return s->open(task,*e,0x800000,0x800000,ring,ib);
}
extern "C" int ace6_fixed_nop_target_readback(unsigned action,Ace6CpNopReadback *r,Ace6CpInitLease *s,const volatile void *data,size_t bytes,const Ace6CpNopProofs *proofs,const Ace6CpCommandDoorbell *gate,unsigned ptr,unsigned scratch,unsigned mask,int idle){
 if(!r||!s||!proofs||!gate)return -1;
 return action?r->verify(*gate,ptr,scratch,mask,idle):r->capture(s,data,bytes,*proofs);
}
