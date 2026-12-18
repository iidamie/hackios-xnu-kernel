/* SPDX-License-Identifier: MIT */
#include "CxDomainLease.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <pthread.h>
#include <sched.h>
typedef struct {
    uint32_t gdsc,ahb,cx_reset,gmu_reset,pll_mode,pll_opmode,now,on_at,never_on,other_voter,irq;
    unsigned reads,writes,delays,fail_read,fail_write,fail_delay,effective_failed_write,drop_restore,close_on_read;
    Ace6CxLease *lease;
    unsigned pause_release,paused,resume;
} Model;
static int thread_ok(void *p){return !((Model *)p)->irq;}
static int read32(void *p,unsigned b,uint32_t off,uint32_t *v)
{
    Model *m=p;assert(m->lease->phase==3);
    if(m->pause_release){
        m->pause_release=0;__atomic_store_n(&m->paused,1,__ATOMIC_RELEASE);
        while(!__atomic_load_n(&m->resume,__ATOMIC_ACQUIRE))sched_yield();
    }
    if(++m->reads==m->fail_read)return -1;
    if(m->close_on_read==m->reads)assert(!Ace6CxPrepareReturn(m->lease));
    if(b==Ace6CxGcc){assert(off==0x71004);*v=m->ahb;return 0;}
    assert(b==Ace6CxGpuCc&&(m->ahb&1));
    switch(off){
    case 0:*v=m->pll_mode;break;case 4:*v=m->pll_opmode;break;
    case 0x907c:*v=m->cx_reset;break;case 0x9314:*v=m->gmu_reset;break;
    case 0x9080:*v=m->gdsc;break;
    case 0x9094:*v=0x2a00010a|((!m->never_on&&(!(m->gdsc&1)||m->other_voter)&&m->now>=m->on_at)?0x80000000u:0);break;
    case 0x9084:*v=(m->gdsc&1)&&!m->other_voter?0x8000:0;break;
    default:assert(!"read outside cold CX allowlist");
    }return 0;
}
static int write32(void *p,unsigned b,uint32_t off,uint32_t mask,uint32_t value)
{
    Model *m=p;assert(m->lease->phase==3&&b==Ace6CxGpuCc&&off==0x9080&&mask&&!(mask&~Ace6CxMask));
    const int fail=++m->writes==m->fail_write;
    if(fail&&!m->effective_failed_write)return -1;
    if(m->drop_restore&&(value&1))return 0;
    const uint32_t old=m->gdsc;
    m->gdsc=(old&~mask)|(value&mask);
    if((old&1)&&!(m->gdsc&1))m->on_at=m->now+5;
    return fail?-1:0;
}
static int delay(void *p,unsigned us){Model *m=p;if(++m->delays==m->fail_delay)return -1;m->now+=us;return 0;}
static Ace6CxOps io(Model *m){return (Ace6CxOps){m,(uintptr_t)m,thread_ok,read32,write32,delay};}
static void init(Model *m,Ace6CxLease *s,uint32_t gdsc)
{
    memset(s,0,sizeof *s);*m=(Model){.gdsc=gdsc,.ahb=0x88000003,.pll_mode=0x100,.lease=s};
}
typedef struct {Ace6CxLease *lease;Ace6CxOps *ops;int result;} ReleaseThread;
static void *release_thread(void *p){ReleaseThread *t=p;t->result=Ace6CxRelease(t->lease,t->ops);return NULL;}
int main(void)
{
    Model m;Ace6CxLease s;unsigned profiles=0,injections=0,release_injections=0;
    for(unsigned borrow=0;borrow<2;++borrow)for(unsigned ff=0;ff<2;++ff)for(unsigned voter=0;voter<2;++voter){
        const uint32_t original=0x222f000u|(borrow?0u:1u)|(ff?0x800u:0);
        init(&m,&s,original);m.other_voter=voter;Ace6CxOps o=io(&m);
        assert(!Ace6CxAcquire(&s,&o,1)&&s.phase==1&&s.power_on_seen&&s.valid==3&&s.borrowed==borrow);
        assert(!Ace6CxCanReturn(&s));const unsigned reads=m.reads,writes=m.writes;
        assert(Ace6CxAcquire(&s,&o,1)==Ace6CxBusy&&m.reads==reads&&m.writes==writes);
        m.gdsc^=0x1000000; /* an unrelated live bit changes during the lease */
        assert(!Ace6CxRelease(&s,&o)&&s.restored&&s.valid==7&&Ace6CxCanReturn(&s));
        assert(m.gdsc==(original^0x1000000)&&(!borrow||!m.writes)&&!s.quarantines);
        assert(!Ace6CxRelease(&s,&o));
        assert(!Ace6CxAcquire(&s,&o,1)&&!Ace6CxRelease(&s,&o));++profiles;
    }
    for(unsigned bad=0;bad<8;++bad){
        init(&m,&s,0x222f801);Ace6CxOps o=io(&m);
        if(bad==0)m.ahb=0;if(bad==1)m.cx_reset=1;if(bad==2)m.gmu_reset=1;
        if(bad==3)m.pll_mode|=1;if(bad==4)m.pll_opmode=1;
        if(bad==5)m.gdsc=UINT32_MAX;if(bad==6)m.irq=1;
        assert(Ace6CxAcquire(&s,&o,bad!=7)&&!m.writes&&Ace6CxCanReturn(&s));
    }
    init(&m,&s,0x222f801);Ace6CxOps o=io(&m);
    assert(!Ace6CxAcquire(&s,&o,1));
    const unsigned acquire_reads=m.reads,acquire_writes=m.writes,acquire_delays=m.delays;
    assert(!Ace6CxRelease(&s,&o));
    const unsigned release_reads=m.reads-acquire_reads,release_writes=m.writes-acquire_writes,release_delays=m.delays-acquire_delays;
    for(unsigned kind=0;kind<3;++kind)for(unsigned n=1;n<=(kind==0?acquire_reads:kind==1?acquire_writes:acquire_delays);++n){
        for(unsigned effective=0;effective<(kind==1?2u:1u);++effective){
            init(&m,&s,0x222f801);o=io(&m);
            if(kind==0)m.fail_read=n;if(kind==1)m.fail_write=n;if(kind==2)m.fail_delay=n;
            m.effective_failed_write=effective;assert(Ace6CxAcquire(&s,&o,1));
            assert(!Ace6CxRelease(&s,&o)&&Ace6CxCanReturn(&s)&&m.gdsc==0x222f801);++injections;
        }
    }
    for(unsigned kind=0;kind<3;++kind)for(unsigned n=1;n<=(kind==0?release_reads:kind==1?release_writes:release_delays);++n){
        init(&m,&s,0x222f801);o=io(&m);assert(!Ace6CxAcquire(&s,&o,1));
        if(kind==0)m.fail_read=m.reads+n;if(kind==1)m.fail_write=m.writes+n;
        if(kind==2)m.fail_delay=m.delays+n;
        assert(Ace6CxRelease(&s,&o)&&s.phase==2&&s.quarantines==1&&!Ace6CxCanReturn(&s));
        const unsigned writes=m.writes;assert(Ace6CxRelease(&s,&o)==Ace6CxQuarantine&&m.writes==writes);
        ++release_injections;
    }
    init(&m,&s,0x222f801);o=io(&m);assert(!Ace6CxAcquire(&s,&o,1));m.drop_restore=1;
    assert(Ace6CxRelease(&s,&o)==Ace6CxRestore&&!Ace6CxCanReturn(&s));
    init(&m,&s,0x222f801);o=io(&m);m.never_on=1;
    assert(Ace6CxAcquire(&s,&o,1)==Ace6CxTimeout&&s.polls==2001);
    assert(!Ace6CxRelease(&s,&o)&&m.gdsc==0x222f801&&Ace6CxCanReturn(&s));
    init(&m,&s,0x222f801);o=io(&m);assert(!Ace6CxAcquire(&s,&o,1));
    Ace6CxOps other=o;other.domain++;assert(Ace6CxRelease(&s,&other)==Ace6CxBusy);
    assert(!Ace6CxPrepareReturn(&s)&&!Ace6CxRelease(&s,&o)&&Ace6CxPrepareReturn(&s));
    assert(Ace6CxAcquire(&s,&o,1)==Ace6CxClosed);
    init(&m,&s,0x222f801);o=io(&m);m.close_on_read=1;
    assert(Ace6CxAcquire(&s,&o,1)==Ace6CxClosed&&!m.writes&&Ace6CxCanReturn(&s));
    init(&m,&s,0x222f801);o=io(&m);assert(!Ace6CxAcquire(&s,&o,1));
    m.pause_release=1;ReleaseThread t={&s,&o,-999};pthread_t worker;assert(!pthread_create(&worker,NULL,release_thread,&t));
    while(!__atomic_load_n(&m.paused,__ATOMIC_ACQUIRE))sched_yield();
    assert(Ace6CxRelease(&s,&o)==Ace6CxBusy&&!Ace6CxPrepareReturn(&s));
    __atomic_store_n(&m.resume,1,__ATOMIC_RELEASE);assert(!pthread_join(worker,NULL));
    assert(!t.result&&Ace6CxCanReturn(&s)&&m.gdsc==0x222f801);
    assert(Ace6CxAcquire(NULL,&o,1)==Ace6CxArgument);
    printf("PASS: %u inherited/retain/other-voter profiles; %u acquire and %u release operation failure injections; bounded PWR_ON timeout rollback; request-only masked restoration; borrowed domain untouched; failed restore quarantine; lease identity and concurrent release/return closure\n",profiles,injections,release_injections);
}
