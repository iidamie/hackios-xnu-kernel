/* SPDX-License-Identifier: MIT */
#define ACE6_GPU_RPMH_HOST 1
#include "../drivers/gpu/hakios.ace6_gpu_rpmh.c"
#include "RpmhRamModel.h"
#include "HostRailProbe.h"
#include <assert.h>
#include <stdio.h>
static unsigned locked,busy,irq;
static int thread_ok(void *p){(void)p;return !irq;}
static int take(void *p){(void)p;if(busy)return 0;assert(!locked);locked=1;return 1;}
static void drop(void *p){(void)p;assert(locked);locked=0;}
static void wait_us(void *p,unsigned us){(void)p;(void)us;}
const Ace6RpmhLockOps ace6_rpmh_ops={NULL,thread_ok,take,drop,wait_us};
static int owned(void *p){(void)p;return locked;}
static Ace6RpmhRam model;
static Sm8750RpmhResources res;
static const Sm8750RpmhIo io={&model,Ace6RpmhRamRead,Ace6RpmhRamWrite,Ace6RpmhRamDelay};
static void init(unsigned major,unsigned slot)
{
    memset(&ace6_rpmh_bridge,0,sizeof ace6_rpmh_bridge);
    Ace6RpmhRamInit(&model,major,16);model.lock_owned=owned;model.irq_extra=0x8000;
    for(unsigned s=0;s<slot;++s)model.regs[(Sm8750RpmhTcsBase+s*Sm8750RpmhTcsStride+model.status)/4]=0;
    memset(&res,0,sizeof res);
    res.mx=(Sm8750RpmhArc){.addr=0x30004,.vlvl={0,0x40,0x80,0xc0},.count=4,.present=1};
    res.cx=(Sm8750RpmhArc){.addr=0x30008,.vlvl={0,0x40,0x100},.count=3,.present=1};
}
int main(void)
{
    Sm8750RpmhHost host;Ace6HostRailReport r;unsigned profiles=0;
    for(unsigned major=2;major<=3;++major)for(unsigned slot=0;slot<3;++slot){
        init(major,slot);Sm8750RpmhHostInit(&host,&io,&res);
        assert(!Ace6HostRailRun(&host,&r)&&r.passed&&r.mx==3&&r.cx==2&&r.mx_vlvl==0xc0&&r.cx_vlvl==0x100);
        assert(host.sent==1&&r.idempotent&&model.triggers==1&&host.last.tcs==slot&&ace6_rpmh_bridge.restores==1);
        assert(Ace6RpmhRamRestored(&model,16)&&hakios_ace6_gpu_rpmh_can_return());
        const unsigned writes=model.writes;assert(Ace6HostRailRun(&host,&r)==Sm8750RpmhBusy&&model.writes==writes);++profiles;
    }
    for(unsigned fault=0;fault<5;++fault){
        init(3,0);if(fault==0)res.mx.present=0;
        if(fault==1)res.mx.count=0;
        if(fault==2)res.mx.vlvl[1]=res.mx.vlvl[2]=res.mx.vlvl[3]=1;
        if(fault==3)res.cx.addr=res.mx.addr;
        if(fault==4)res.cx.present=0;
        Sm8750RpmhHostInit(&host,&io,&res);
        assert(Ace6HostRailRun(&host,&r)&&!host.sent&&!model.reads&&!model.writes);
    }
    init(3,0);Sm8750RpmhHostInit(&host,&io,&res);busy=1;
    assert(Ace6HostRailRun(&host,&r)==Sm8750RpmhBusy&&!host.held&&!model.reads&&!model.writes);busy=0;
    init(3,0);Sm8750RpmhHostInit(&host,&io,&res);irq=1;
    assert(Ace6HostRailRun(&host,&r)==Sm8750RpmhUnsupported&&!host.held&&!model.reads&&!model.writes);irq=0;
    for(unsigned partial=0;partial<2;++partial){
        init(3,0);Sm8750RpmhHostInit(&host,&io,&res);model.timeout=!partial;model.partial=partial;
        assert(Ace6HostRailRun(&host,&r)==Sm8750RpmhTimeout&&!host.held&&ace6_rpmh_bridge.phase==2&&!hakios_ace6_gpu_rpmh_can_return());
        const unsigned writes=model.writes;assert(Ace6HostRailRun(&host,&r)==Sm8750RpmhBusy&&model.writes==writes);
    }
    init(3,0);Sm8750RpmhHostInit(&host,&io,&res);
    model.drop_reg=Sm8750RpmhTcsBase+model.msgid;model.drop_value=model.regs[model.drop_reg/4];
    assert(Ace6HostRailRun(&host,&r)==Sm8750RpmhIoError&&!host.held&&!hakios_ace6_gpu_rpmh_can_return());
    assert(profiles==6);
    puts("PASS: six layout/slot profiles; actual HostRails/Send/owned journal; top levels; idempotence; five zero-I/O malformed-resource refusals; busy/IRQ refusals; timeout/partial and restore quarantine; no vote revocation");
    return 0;
}
