/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <string.h>
/* Include Sm8750Rpmh.h first. This adapter adds common-lock serialization,
 * register journaling and fail-closed ownership to the unchanged transaction
 * body. It cannot undo effective HLOS rail/bandwidth votes. */
typedef struct {
    void *cookie;
    int (*thread_ok)(void *);
    int (*try_lock)(void *);
    void (*unlock)(void *);
    void (*wait)(void *,unsigned);
} Ace6RpmhLockOps;
typedef int (*Ace6RpmhRaw)(const Sm8750RpmhIo *,const Sm8750RpmhCmd *,unsigned,uint32_t,Sm8750RpmhResult *);
enum {Ace6RpmhJournalMax=52,Ace6RpmhLockPolls=200};
typedef struct {uint32_t reg,value;} Ace6RpmhSaved;
typedef struct {
    const Sm8750RpmhIo *io;
    uint32_t major,ncmd,wait,control,status,enable,msgid,stride;
    uint32_t count,denied,triggered,restored;
    Ace6RpmhSaved saved[Ace6RpmhJournalMax];
} Ace6RpmhJournal;
typedef struct {
    uint32_t phase,closing,background; /* phase: 0 idle, 1 operation, 2 retained */
    uint32_t calls,locks,busy,transactions,restores,quarantines,waits;
    int original_status,last_status;
    uint32_t retained_tcs;
    Ace6RpmhJournal journal;
} Ace6RpmhBridge;
static inline int Ace6RpmhCanReturn(const Ace6RpmhBridge *s)
{
    return !__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE)&&!__atomic_load_n(&s->background,__ATOMIC_ACQUIRE);
}
static inline int Ace6RpmhPrepareReturn(Ace6RpmhBridge *s)
{
    __atomic_store_n(&s->closing,1,__ATOMIC_RELEASE);
    return Ace6RpmhCanReturn(s);
}
static inline int Ace6RpmhBackgroundBegin(Ace6RpmhBridge *s)
{
    if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE))return 0;
    __atomic_fetch_add(&s->background,1,__ATOMIC_ACQ_REL);
    if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE)){
        __atomic_fetch_sub(&s->background,1,__ATOMIC_RELEASE);return 0;
    }return 1;
}
static inline void Ace6RpmhBackgroundEnd(Ace6RpmhBridge *s)
{
    __atomic_fetch_sub(&s->background,1,__ATOMIC_RELEASE);
}
/* kind: 1 normal writable config, 2 W1C IRQ clear, 3 readable status. */
static inline unsigned Ace6RpmhRegister(const Ace6RpmhJournal *j,uint32_t reg)
{
    if(reg==0 || reg==12)return 3;
    if(j->major!=2&&j->major!=3)return 0;
    if(reg==Sm8750RpmhTcsBase)return 1;
    if(reg==Sm8750RpmhTcsBase+4)return 3;
    if(reg==Sm8750RpmhTcsBase+8)return 2;
    if(reg<Sm8750RpmhTcsBase)return 0;
    const uint32_t delta=reg-Sm8750RpmhTcsBase,slot=delta/Sm8750RpmhTcsStride,off=delta%Sm8750RpmhTcsStride;
    if(slot>=Sm8750RpmhActiveTcs)return 0;
    if(off==j->control||off==j->wait||off==j->enable)return 1;
    if(off==j->status)return 3;
    if(off<j->msgid)return 0;
    const uint32_t command=(off-j->msgid)/j->stride,field=(off-j->msgid)%j->stride;
    if(command>=j->ncmd)return 0;
    return field<=8&&!(field&3)?1:field==12?3:0;
}
static uint32_t Ace6RpmhRead(void *cookie,uint32_t reg)
{
    Ace6RpmhJournal *j=(Ace6RpmhJournal *)cookie;
    const unsigned kind=Ace6RpmhRegister(j,reg);
    if(j->denied||!kind||kind==2){j->denied++;return UINT32_MAX;}
    const uint32_t value=j->io->read(j->io->context,reg);
    if(reg==0) {
        j->major=(value>>16)&255;
        if(j->major==2){j->wait=0x10;j->control=0x14;j->status=0x18;j->enable=0x1c;j->msgid=0x30;j->stride=20;}
        if(j->major==3){j->wait=0x20;j->control=0x24;j->status=0x28;j->enable=0x2c;j->msgid=0x34;j->stride=24;}
    }
    if(reg==12)j->ncmd=(value>>27)&31;
    return value;
}
static void Ace6RpmhWrite(void *cookie,uint32_t reg,uint32_t value)
{
    Ace6RpmhJournal *j=(Ace6RpmhJournal *)cookie;
    const unsigned kind=Ace6RpmhRegister(j,reg);
    if(j->denied||(kind!=1&&kind!=2)){j->denied++;return;}
    if(kind==1) {
        unsigned n=0;while(n<j->count&&j->saved[n].reg!=reg)++n;
        if(n==j->count){
            if(n==Ace6RpmhJournalMax){j->denied++;return;}
            const uint32_t before=j->io->read(j->io->context,reg);
            if(before==UINT32_MAX){j->denied++;return;}
            j->saved[j->count++]=(Ace6RpmhSaved){reg,before};
        }
        if(reg>=Sm8750RpmhTcsBase&&(reg-Sm8750RpmhTcsBase)%Sm8750RpmhTcsStride==j->control &&
           (value&Sm8750RpmhAmcTrigger))j->triggered=1;
    }
    j->io->write(j->io->context,reg,value);
}
static void Ace6RpmhDelay(void *cookie,unsigned us)
{
    Ace6RpmhJournal *j=(Ace6RpmhJournal *)cookie;j->io->delay(j->io->context,us);
}
static inline int Ace6RpmhRestore(Ace6RpmhJournal *j,uint32_t slot)
{
    if(!j->count)return !j->denied;
    if(slot>=Sm8750RpmhActiveTcs)return 0;
    const Sm8750RpmhIo *io=j->io;const uint32_t b=Sm8750RpmhTcsBase+slot*Sm8750RpmhTcsStride,bit=1u<<slot;
    if(io->read(io->context,b+j->status)!=1||io->read(io->context,b+j->control)||
       io->read(io->context,b+j->enable)||io->read(io->context,b+j->wait)||
       (io->read(io->context,Sm8750RpmhTcsBase+4)&bit))return 0;
    for(unsigned n=j->count;n>0;--n) {
        const Ace6RpmhSaved *p=&j->saved[n-1];uint32_t value=p->value;
        if(p->reg==Sm8750RpmhTcsBase){
            const uint32_t current=io->read(io->context,p->reg);
            value=(current&~bit)|(value&bit); /* never restore unrelated IRQ bits */
        } else if((p->reg-Sm8750RpmhTcsBase)/Sm8750RpmhTcsStride!=slot)return 0;
        io->write(io->context,p->reg,value);
        unsigned tries=0;while(io->read(io->context,p->reg)!=value){
            if(++tries==Sm8750RpmhReadbackTries)return 0;io->delay(io->context,1);
        }
    }
    j->restored=1;return 1;
}
static inline int Ace6RpmhRun(Ace6RpmhBridge *s,const Ace6RpmhLockOps *ops,Ace6RpmhRaw raw,
                             const Sm8750RpmhIo *io,const Sm8750RpmhCmd *cmd,unsigned n,uint32_t wait,
                             Sm8750RpmhResult *out)
{
    if(!out)return Sm8750RpmhArgument;
    memset(out,0,sizeof *out);out->tcs=UINT32_MAX;
    if(!s||!ops||!raw||!ops->thread_ok||!ops->try_lock||!ops->unlock||!ops->wait||
       !io||!io->read||!io->write||!io->delay||!cmd||!n||n>Sm8750RpmhMaxCommands||!wait||
       (wait&~((1u<<n)-1u)))return Sm8750RpmhArgument;
    if(!ops->thread_ok(ops->cookie))return Sm8750RpmhUnsupported;
    __atomic_fetch_add(&s->calls,1,__ATOMIC_RELAXED);
    uint32_t idle=0;
    if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE)||
       !__atomic_compare_exchange_n(&s->phase,&idle,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)){
        __atomic_fetch_add(&s->busy,1,__ATOMIC_RELAXED);return Sm8750RpmhBusy;
    }
    unsigned attempts=0;
    while(!ops->try_lock(ops->cookie)){
        if(++attempts==Ace6RpmhLockPolls){
            __atomic_fetch_add(&s->busy,1,__ATOMIC_RELAXED);
            __atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return Sm8750RpmhBusy;
        }ops->wait(ops->cookie,1000);
    }
    __atomic_fetch_add(&s->locks,1,__ATOMIC_RELAXED);s->waits+=attempts;
    if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE)){
        ops->unlock(ops->cookie);__atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return Sm8750RpmhBusy;
    }
    memset(&s->journal,0,sizeof s->journal);s->journal.io=io;
    const Sm8750RpmhIo wrapped={&s->journal,Ace6RpmhRead,Ace6RpmhWrite,Ace6RpmhDelay};
    __atomic_fetch_add(&s->transactions,1,__ATOMIC_RELAXED);
    int rc=raw(&wrapped,cmd,n,wait,out);s->original_status=rc;
    const int clean=Ace6RpmhRestore(&s->journal,out->tcs);
    if(!clean){
        s->retained_tcs=out->tcs;__atomic_fetch_add(&s->quarantines,1,__ATOMIC_RELAXED);
        if(!rc)rc=Sm8750RpmhIoError;
    }else if(s->journal.restored)__atomic_fetch_add(&s->restores,1,__ATOMIC_RELAXED);
    s->last_status=rc;
    ops->unlock(ops->cookie);__atomic_store_n(&s->phase,clean?0u:2u,__ATOMIC_RELEASE);
    return rc;
}
