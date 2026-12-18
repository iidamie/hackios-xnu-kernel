/* SPDX-License-Identifier: MIT */
#include "GccVoteLease.h"
#include "GccVoteQuery.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef struct {
    uint32_t value,locked,busy,reads,writes,fail_read,fail_write,ignore_write,lose_owner,irq,delay_error,extra;
} Model;
static int thread_ok(void *p){return !((Model *)p)->irq;}
static int lock(void *p){Model *m=p;if(m->busy)return 0;assert(!m->locked);m->locked=1;return 1;}
static int unlock(void *p){Model *m=p;assert(m->locked);m->locked=0;return !m->lose_owner;}
static int read32(void *p,uint32_t *out){Model *m=p;assert(m->locked);if(++m->reads==m->fail_read)return -1;*out=m->value;return 0;}
static int write32(void *p,uint32_t value){
    Model *m=p;assert(m->locked);assert(!((m->value^value)&~Ace6GccMask));
    if(++m->writes==m->fail_write)return -1;
    if(!m->ignore_write)m->value=value|m->extra;
    return 0;
}
static int delay(void *p,unsigned us){(void)us;return ((Model *)p)->delay_error?-1:0;}
static Ace6GccVoteOps ops(Model *m){return (Ace6GccVoteOps){m,(uintptr_t)m,thread_ok,lock,unlock,read32,write32,delay};}
int main(void)
{
    unsigned profiles=0;
    for(unsigned inherited=0;inherited<4;++inherited)for(unsigned other=0;other<3;++other){
        Model m={.value=(inherited<<15)|(uint32_t[]){0,0x60257f,0xfff02000}[other]};
        const uint32_t original=m.value,added=Ace6GccMask&~original;
        Ace6GccVoteOps io=ops(&m);Ace6GccVoteLease s={0};
        assert(!Ace6GccVote(&s,&io,Ace6GccMask)&&s.active&&s.owned==added&&s.borrowed==(original&Ace6GccMask));
        assert(!Ace6GccCanReturn(&s)&&!Ace6GccVote(&s,&io,Ace6GccMask)); /* idempotent */
        m.value^=1u<<22;const uint32_t changed=m.value&~Ace6GccMask;
        assert(!Ace6GccVote(&s,&io,0)&&!s.active&&!s.owned&&Ace6GccCanReturn(&s));
        assert((m.value&Ace6GccMask)==(original&Ace6GccMask)&&(m.value&~Ace6GccMask)==changed);
        assert(m.writes==(added?2u:0u)&&s.valid==7&&s.last_owned==added&&!s.quarantines);
        uint32_t v[7];char output[56];
        for(unsigned n=0;n<4;++n){assert(Ace6GccSnapshot(&s,n,v));assert(Ace6GccQueryFormat(n,v,output,sizeof output));}
        assert(!Ace6GccVote(&s,&io,0));++profiles;
    }
    Model m={.value=0x60257f,.busy=1};Ace6GccVoteOps io=ops(&m);Ace6GccVoteLease s={0};
    assert(Ace6GccVote(&s,&io,Ace6GccMask)==Ace6GccBusy&&!m.reads&&!m.writes&&s.waits==5000&&Ace6GccCanReturn(&s));
    m=(Model){.value=0x60257f,.irq=1};s=(Ace6GccVoteLease){0};io=ops(&m);
    assert(Ace6GccVote(&s,&io,Ace6GccMask)==Ace6GccContext&&!m.reads&&!m.writes);
    m=(Model){.value=0x60257f,.fail_read=1};s=(Ace6GccVoteLease){0};io=ops(&m);
    assert(Ace6GccVote(&s,&io,Ace6GccMask)==Ace6GccIo&&!m.writes&&Ace6GccCanReturn(&s));
    m=(Model){.value=UINT32_MAX};s=(Ace6GccVoteLease){0};io=ops(&m);
    assert(Ace6GccVote(&s,&io,Ace6GccMask)==Ace6GccIo&&!m.writes&&Ace6GccCanReturn(&s)&&s.last_read==UINT32_MAX);
    for(unsigned failure=0;failure<3;++failure){
        m=(Model){.value=0x60257f,.fail_write=failure==0?1:0,.ignore_write=failure==1,.fail_read=failure==2?2:0};
        s=(Ace6GccVoteLease){0};io=ops(&m);
        assert(Ace6GccVote(&s,&io,Ace6GccMask)!=0&&s.phase==2&&s.active&&!Ace6GccCanReturn(&s));
        unsigned reads=m.reads,writes=m.writes;
        assert(Ace6GccVote(&s,&io,0)==Ace6GccQuarantined&&m.reads==reads&&m.writes==writes);
    }
    m=(Model){.value=0x60257f};s=(Ace6GccVoteLease){0};io=ops(&m);
    assert(!Ace6GccVote(&s,&io,Ace6GccMask));assert(!Ace6GccPrepareReturn(&s));
    assert(Ace6GccVote(&s,&io,Ace6GccMask)==Ace6GccClosed);
    assert(!Ace6GccVote(&s,&io,0)&&Ace6GccPrepareReturn(&s)); /* release allowed after closure */
    m=(Model){.value=0x60257f};s=(Ace6GccVoteLease){0};io=ops(&m);
    assert(!Ace6GccVote(&s,&io,Ace6GccMask));io.domain++;
    assert(Ace6GccVote(&s,&io,0)==Ace6GccArgument&&s.active);io.domain--;
    m.fail_write=2;assert(Ace6GccVote(&s,&io,0)==Ace6GccIo&&s.phase==2&&!Ace6GccCanReturn(&s));
    m=(Model){.value=0x60257f,.lose_owner=1};s=(Ace6GccVoteLease){0};io=ops(&m);
    assert(Ace6GccVote(&s,&io,Ace6GccMask)==Ace6GccOwnerLost&&s.phase==2);
    m=(Model){.value=0x60257f,.busy=1,.delay_error=1};s=(Ace6GccVoteLease){0};io=ops(&m);
    assert(Ace6GccVote(&s,&io,Ace6GccMask)==Ace6GccIo&&!m.reads&&!m.writes);
    s=(Ace6GccVoteLease){0};uint32_t v[7]={0};char output[56];
    s.phase=1;assert(!Ace6GccSnapshot(&s,0,v));s.phase=0;s.sequence=1;assert(!Ace6GccSnapshot(&s,0,v));
    assert(!Ace6GccQueryFormat(4,v,output,56)&&!Ace6GccQueryFormat(0,v,output,1)&&!Ace6GccQueryFormat(0,v,output,57));
    puts("PASS: 12 inherited/unrelated-bit profiles; idempotence; zero-I/O busy/IRQ rejection; I/O/readback/owner quarantine; closure release; binding identity; bounded USB snapshots");
    assert(profiles==12);
}
