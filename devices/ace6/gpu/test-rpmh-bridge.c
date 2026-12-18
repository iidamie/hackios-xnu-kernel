/* SPDX-License-Identifier: MIT */
#define ACE6_GPU_RPMH_HOST 1
#include "../drivers/gpu/hakios.ace6_gpu_rpmh.c"
#include "RpmhRamModel.h"
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
static pthread_mutex_t common=PTHREAD_MUTEX_INITIALIZER;
static _Thread_local unsigned owned;
static unsigned irq_context,holder_ready,holder_release;
static int host_thread(void *p){(void)p;return !irq_context;}
static int host_try(void *p){(void)p;if(pthread_mutex_trylock(&common))return 0;owned=1;return 1;}
static void host_unlock(void *p){(void)p;assert(owned);owned=0;assert(!pthread_mutex_unlock(&common));}
static void host_wait(void *p,unsigned us){(void)p;(void)us;sched_yield();}
const Ace6RpmhLockOps ace6_rpmh_ops={NULL,host_thread,host_try,host_unlock,host_wait};
static int model_owned(void *p){(void)p;return owned;}
static Ace6RpmhRam model;
static void model_init(unsigned major,unsigned count)
{
    Ace6RpmhRamInit(&model,major,count);model.lock_owned=model_owned;model.irq_extra=1u<<15;
}
static int run(Ace6RpmhBridge *s,unsigned commands,Sm8750RpmhResult *out)
{
    Sm8750RpmhCmd cmd[16];for(unsigned i=0;i<commands;++i)cmd[i]=(Sm8750RpmhCmd){0x5000c,0x60000001};
    const Sm8750RpmhIo io={&model,Ace6RpmhRamRead,Ace6RpmhRamWrite,Ace6RpmhRamDelay};
    return Ace6RpmhRun(s,&ace6_rpmh_ops,ace6_rpmh_raw_write,&io,cmd,commands,(1u<<commands)-1u,out);
}
static void *holder(void *p)
{
    (void)p;assert(!pthread_mutex_lock(&common));
    __atomic_store_n(&holder_ready,1,__ATOMIC_RELEASE);
    while(!__atomic_load_n(&holder_release,__ATOMIC_ACQUIRE))sched_yield();
    assert(!pthread_mutex_unlock(&common));return NULL;
}
static unsigned close_tries,close_unlocked;
static Ace6RpmhBridge *closing_state;
static int close_try(void *p){(void)p;return ++close_tries>1;}
static void close_wait(void *p,unsigned us){(void)p;(void)us;assert(!Ace6RpmhPrepareReturn(closing_state));}
static void close_unlock(void *p){(void)p;++close_unlocked;}
static int foreign_raw(const Sm8750RpmhIo *io,const Sm8750RpmhCmd *c,unsigned n,uint32_t w,Sm8750RpmhResult *r)
{
    (void)c;(void)n;(void)w;
    /* Establish layout, then attempt a write outside the three ACTIVE TCSes. */
    (void)io->read(io->context,0);(void)io->read(io->context,12);
    io->write(io->context,Sm8750RpmhTcsBase+3*Sm8750RpmhTcsStride+0x24,0);
    r->tcs=0;return Sm8750RpmhIoError;
}
int main(void)
{
    unsigned profiles=0;Sm8750RpmhResult out;
    for(unsigned major=2;major<=3;++major)for(unsigned mode=0;mode<3;++mode)for(unsigned slot=0;slot<3;++slot) {
        Ace6RpmhBridge s={0};model_init(major,16);
        for(unsigned i=0;i<slot;++i)model.regs[(Sm8750RpmhTcsBase+i*Sm8750RpmhTcsStride+model.status)/4]=0;
        const unsigned commands=(unsigned[]){1,3,16}[mode];
        assert(run(&s,commands,&out)==0&&out.tcs==slot&&s.restores==1&&s.phase==0);
        assert(s.journal.count==1+3+3*commands&&s.journal.restored&&model.assertions&&model.triggers==1);
        assert(Ace6RpmhRamRestored(&model,16)&&Ace6RpmhCanReturn(&s));++profiles;
    }
    /* Exercise the public Send -> WriteActive wrapper, not just the core. */
    model_init(3,8);
    const Sm8750RpmhIo io={&model,Ace6RpmhRamRead,Ace6RpmhRamWrite,Ace6RpmhRamDelay};
    Sm8750RpmhRequest request={0};request.count=1;request.wait_mask=1;request.cmd[0]=(Sm8750RpmhCmd){0x5000c,0x60000001};
    assert(!Sm8750RpmhSend(&io,&request,&out)&&Ace6RpmhRamRestored(&model,8));
    assert(hakios_ace6_gpu_rpmh_state()->restores==1);
    Ace6RpmhBridge s={0};model_init(3,8);irq_context=1;
    assert(run(&s,1,&out)==Sm8750RpmhUnsupported&&!model.reads&&!model.writes&&!s.locks);irq_context=0;
    s=(Ace6RpmhBridge){0};model_init(3,8);
    pthread_t t;assert(!pthread_create(&t,NULL,holder,NULL));
    while(!__atomic_load_n(&holder_ready,__ATOMIC_ACQUIRE))sched_yield();
    assert(run(&s,1,&out)==Sm8750RpmhBusy&&!model.reads&&!model.writes&&s.busy==1);
    __atomic_store_n(&holder_release,1,__ATOMIC_RELEASE);assert(!pthread_join(t,NULL));
    assert(!run(&s,1,&out)&&Ace6RpmhRamRestored(&model,8));
    for(unsigned partial=0;partial<2;++partial) {
        s=(Ace6RpmhBridge){0};model_init(3,8);model.timeout=!partial;model.partial=partial;
        assert(run(&s,3,&out)==Sm8750RpmhTimeout&&s.phase==2&&s.quarantines==1&&s.journal.count);
        assert(!Ace6RpmhCanReturn(&s)&&!Ace6RpmhPrepareReturn(&s)&&s.retained_tcs==0);
        const unsigned reads=model.reads,writes=model.writes;
        assert(run(&s,1,&out)==Sm8750RpmhBusy&&model.reads==reads&&model.writes==writes);
    }
    s=(Ace6RpmhBridge){0};model_init(3,8);
    model.drop_reg=Sm8750RpmhTcsBase+model.msgid;model.drop_value=model.regs[model.drop_reg/4];
    assert(run(&s,1,&out)==Sm8750RpmhIoError&&s.original_status==0&&s.phase==2&&!Ace6RpmhCanReturn(&s));
    assert(s.journal.count&&!s.journal.restored&&s.quarantines==1);
    s=(Ace6RpmhBridge){0};model_init(3,8);model.regs[0]=4u<<16;
    assert(run(&s,1,&out)==Sm8750RpmhUnsupported&&!model.writes&&Ace6RpmhCanReturn(&s));
    s=(Ace6RpmhBridge){0};model_init(3,8);
    assert(Ace6RpmhBackgroundBegin(&s)&&!Ace6RpmhPrepareReturn(&s)&&!Ace6RpmhCanReturn(&s));
    Ace6RpmhBackgroundEnd(&s);assert(Ace6RpmhPrepareReturn(&s)&&!Ace6RpmhBackgroundBegin(&s));
    assert(run(&s,1,&out)==Sm8750RpmhBusy&&!model.reads&&!model.writes);
    s=(Ace6RpmhBridge){0};model_init(3,8);s.phase=1;
    assert(run(&s,1,&out)==Sm8750RpmhBusy&&!model.reads&&!model.writes&&s.phase==1);
    /* Invalid commands are refused by the original validator before I/O. */
    s=(Ace6RpmhBridge){0};model_init(3,8);request.cmd[0].addr=1;
    assert(Ace6RpmhRun(&s,&ace6_rpmh_ops,ace6_rpmh_raw_write,&io,request.cmd,1,1,&out)==Sm8750RpmhArgument&&!model.reads&&!model.writes);
    s=(Ace6RpmhBridge){0};model_init(3,8);closing_state=&s;
    const Ace6RpmhLockOps close_ops={NULL,host_thread,close_try,close_unlock,close_wait};
    assert(Ace6RpmhRun(&s,&close_ops,ace6_rpmh_raw_write,&io,request.cmd,1,1,&out)==Sm8750RpmhBusy);
    assert(!model.reads&&!model.writes&&close_unlocked==1&&s.closing&&Ace6RpmhCanReturn(&s));
    s=(Ace6RpmhBridge){0};model_init(3,8);request.cmd[0].addr=0x5000c;
    assert(Ace6RpmhRun(&s,&ace6_rpmh_ops,foreign_raw,&io,request.cmd,1,1,&out)==Sm8750RpmhIoError);
    assert(!model.writes&&s.journal.denied&&s.phase==2&&!Ace6RpmhCanReturn(&s));
    assert(hakios_ace6_gpu_rpmh_prepare_return()&&hakios_ace6_gpu_rpmh_can_return());
    printf("PASS: %u layout/count/slot profiles; public Send wrapper; pthread common-lock contention; IRQ rejection; timeout/partial and restore quarantine; shutdown admission and close-while-waiting; foreign-TCS refusal; invalid-command controls\n",profiles);
}
