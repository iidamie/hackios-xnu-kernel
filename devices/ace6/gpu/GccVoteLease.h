/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
enum {Ace6GccMask=0x18000u,Ace6GccLockTries=5000,Ace6GccReadbackTries=100};
enum {Ace6GccOk,Ace6GccArgument=-1,Ace6GccBusy=-2,Ace6GccIo=-3,Ace6GccReadback=-4,
      Ace6GccQuarantined=-5,Ace6GccClosed=-6,Ace6GccContext=-7,Ace6GccOwnerLost=-8};
typedef struct {
    void *cookie;uintptr_t domain;
    int (*thread_ok)(void *);
    int (*try_lock)(void *);
    int (*unlock)(void *);
    int (*read)(void *,uint32_t *);
    int (*write)(void *,uint32_t);
    int (*wait)(void *,unsigned);
} Ace6GccVoteOps;
typedef struct {
    uint32_t phase,sequence,closing,active,owned,borrowed,last_owned,last_borrowed;
    uint32_t before,on,after,valid,last_read,reads,writes,locks,busy,waits,quarantines,unrelated_changes;
    int last;
    uintptr_t domain; /* operation-owned, never exposed by the status query */
} Ace6GccVoteLease;
#define A6G_GET(s,f) __atomic_load_n(&(s)->f,__ATOMIC_ACQUIRE)
#define A6G_SET(s,f,v) __atomic_store_n(&(s)->f,(v),__ATOMIC_RELEASE)
#define A6G_INC(s,f) __atomic_fetch_add(&(s)->f,1,__ATOMIC_RELAXED)
static inline int Ace6GccCanReturn(const Ace6GccVoteLease *s){return !A6G_GET(s,phase)&&!A6G_GET(s,active);}
static inline int Ace6GccPrepareReturn(Ace6GccVoteLease *s){A6G_SET(s,closing,1);return Ace6GccCanReturn(s);}
static inline int Ace6GccObserve(Ace6GccVoteLease *s,const Ace6GccVoteOps *ops,uint32_t *value)
{
    A6G_INC(s,reads);if(ops->read(ops->cookie,value))return Ace6GccIo;
    A6G_SET(s,last_read,*value);return *value==UINT32_MAX?Ace6GccIo:Ace6GccOk;
}
static inline int Ace6GccVerify(Ace6GccVoteLease *s,const Ace6GccVoteOps *ops,uint32_t mask,uint32_t desired,uint32_t *seen)
{
    for(unsigned n=0;n<Ace6GccReadbackTries;++n){
        const int rc=Ace6GccObserve(s,ops,seen);if(rc)return rc;
        if((*seen&mask)==desired)return Ace6GccOk;
        if(ops->wait(ops->cookie,1))return Ace6GccIo;
    }return Ace6GccReadback;
}
static inline int Ace6GccVote(Ace6GccVoteLease *s,const Ace6GccVoteOps *ops,uint32_t requested)
{
    if(!s||!ops||!ops->domain||!ops->thread_ok||!ops->try_lock||!ops->unlock||!ops->read||!ops->write||!ops->wait||
       (requested&&requested!=Ace6GccMask))return Ace6GccArgument;
    if(!ops->thread_ok(ops->cookie))return Ace6GccContext;
    if(requested&&A6G_GET(s,closing))return Ace6GccClosed;
    uint32_t idle=0;
    if(!__atomic_compare_exchange_n(&s->phase,&idle,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
        return idle==2?Ace6GccQuarantined:Ace6GccBusy;
    A6G_INC(s,sequence);
    int rc=Ace6GccOk,locked=0,retain=0;uint32_t current=0,seen=0;
    if(requested&&A6G_GET(s,closing)){rc=Ace6GccClosed;goto done;}
    if(A6G_GET(s,active)&&s->domain!=ops->domain){rc=Ace6GccArgument;goto done;}
    if(!requested&&!A6G_GET(s,active))goto done;
    for(unsigned n=0;n<Ace6GccLockTries;++n){
        if(ops->try_lock(ops->cookie)){locked=1;A6G_INC(s,locks);break;}
        A6G_INC(s,waits);if(ops->wait(ops->cookie,10)){rc=Ace6GccIo;retain=A6G_GET(s,active)!=0;goto done;}
    }
    if(!locked){A6G_INC(s,busy);rc=Ace6GccBusy;goto done;}
    if(requested&&A6G_GET(s,closing)){rc=Ace6GccClosed;goto done;}
    rc=Ace6GccObserve(s,ops,&current);
    if(rc){retain=A6G_GET(s,active)!=0;goto done;}
    if(requested){
        if(A6G_GET(s,active)){
            if((current&Ace6GccMask)!=Ace6GccMask){rc=Ace6GccReadback;retain=1;}
            goto done; /* idempotent while this session owns the request */
        }
        A6G_SET(s,before,current);A6G_SET(s,valid,1);
        A6G_SET(s,owned,Ace6GccMask&~current);A6G_SET(s,borrowed,current&Ace6GccMask);
        A6G_SET(s,last_owned,A6G_GET(s,owned));A6G_SET(s,last_borrowed,A6G_GET(s,borrowed));
        s->domain=ops->domain;A6G_SET(s,active,1);
        seen=current;
        if(A6G_GET(s,owned)){
            A6G_INC(s,writes);
            if(ops->write(ops->cookie,current|Ace6GccMask)){rc=Ace6GccIo;retain=1;goto done;}
            rc=Ace6GccVerify(s,ops,Ace6GccMask,Ace6GccMask,&seen);
            if(rc){retain=1;goto done;}
        }
        A6G_SET(s,on,seen);__atomic_fetch_or(&s->valid,2,__ATOMIC_RELEASE);
    }else{
        const uint32_t owned=A6G_GET(s,owned);
        seen=current;
        if(current&owned){
            A6G_INC(s,writes);
            if(ops->write(ops->cookie,current&~owned)){rc=Ace6GccIo;retain=1;goto done;}
            rc=Ace6GccVerify(s,ops,owned,0,&seen);
            if(rc){retain=1;goto done;}
        }
        A6G_SET(s,after,seen);__atomic_fetch_or(&s->valid,4,__ATOMIC_RELEASE);
        A6G_SET(s,active,0);A6G_SET(s,owned,0);A6G_SET(s,borrowed,0);s->domain=0;
    }
    if((seen^current)&~Ace6GccMask)A6G_INC(s,unrelated_changes);
done:
    if(locked&&!ops->unlock(ops->cookie)){rc=Ace6GccOwnerLost;retain=1;}
    if(retain)A6G_INC(s,quarantines);
    A6G_SET(s,last,rc);A6G_SET(s,phase,retain?2u:0u);A6G_INC(s,sequence);
    return rc;
}
/* Atomic fields plus the sequence exclude mixed USB snapshots without
 * taking the operation lease or temporarily blocking loader return. */
static inline int Ace6GccSnapshot(const Ace6GccVoteLease *s,unsigned page,uint32_t out[7])
{
    if(!s||!out||page>3)return 0;
    uint32_t seq=A6G_GET(s,sequence);if((seq&1)||A6G_GET(s,phase)==1)return 0;
    if(page==0){out[0]=A6G_GET(s,phase);out[1]=A6G_GET(s,active);out[2]=A6G_GET(s,owned);out[3]=A6G_GET(s,borrowed);out[4]=(uint32_t)A6G_GET(s,last);out[5]=A6G_GET(s,closing);out[6]=0;}
    if(page==1){out[0]=A6G_GET(s,before);out[1]=A6G_GET(s,on);out[2]=A6G_GET(s,after);out[3]=A6G_GET(s,valid);out[4]=A6G_GET(s,writes);out[5]=A6G_GET(s,reads);out[6]=0;}
    if(page==2){out[0]=A6G_GET(s,last_owned);out[1]=A6G_GET(s,last_borrowed);out[2]=A6G_GET(s,locks);out[3]=A6G_GET(s,busy);out[4]=A6G_GET(s,quarantines);out[5]=A6G_GET(s,unrelated_changes);out[6]=0;}
    if(page==3){out[0]=A6G_GET(s,waits);out[1]=seq;out[2]=A6G_GET(s,last_read);out[3]=A6G_GET(s,valid);out[4]=0;out[5]=0;out[6]=0;}
    return seq==A6G_GET(s,sequence);
}
