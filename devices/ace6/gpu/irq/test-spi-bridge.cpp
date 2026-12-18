/* SPDX-License-Identifier: MIT */
#include "SpiBridge.h"
#include <cassert>
#include <initializer_list>
#include <cstdio>
struct Model {
    struct Node {gic_v3_spi_state s{};void (*handler)(void *,uint32_t)=nullptr;void *context=nullptr;uint64_t count=0;} node[1020]{};
    unsigned snapshots=0,installs=0,enables=0,removes=0,restores=0;
    unsigned fail_snapshot=0;int fail_install=0;bool fail_enable=false,fail_remove=false,fail_restore=false,corrupt_config=false,corrupt_restore=false,immediate=false;
    bool reenter_attach=false,detach_in_control=false;int reenter_result=0;Ace6SpiBridge *bridge=nullptr;
    uint64_t route=UINT64_C(0x0500030201);
    Model() {for(unsigned i=32;i<1020;i++){node[i].s.intid=i;node[i].s.group=1;node[i].s.priority=0x40;node[i].s.router=0x10100;}}
    static Model &m(void *p){return *static_cast<Model *>(p);}
    static int snapshot(void *p,uint32_t id,gic_v3_spi_state *s){auto &x=m(p);if(++x.snapshots==x.fail_snapshot)return Ace6SpiIo;*s=x.node[id].s;return 0;}
    static int install(void *p,uint32_t id,bool edge,void (*handler)(void *,uint32_t),void *context,uint32_t *claimed){
        auto &x=m(p);++x.installs;*claimed=0;if(x.fail_install==1)return Ace6SpiBusy;
        auto &n=x.node[id];n.handler=handler;n.context=context;n.count=0;n.s.owned=1;*claimed=1;
        n.s.enabled=n.s.pending=0;n.s.group=1;n.s.modifier=0;n.s.config=edge?2:0;n.s.priority=x.corrupt_config?0x80:0xa0;n.s.router=x.route;
        if(x.reenter_attach)x.reenter_result=x.bridge->attach(id+1,false,noop,nullptr,nullptr,nullptr);
        return x.fail_install==2?Ace6SpiIo:0;
    }
    static void noop(void *){}
    void fire(uint32_t id){auto &n=node[id];if(!n.s.enabled||!n.s.pending||!n.s.owned)return;n.s.active=1;n.s.pending=0;++n.count;n.handler(n.context,id);n.s.active=0;}
    static int enabled(void *p,uint32_t id,bool on){auto &x=m(p);++x.enables;if(x.fail_enable&&on)return Ace6SpiIo;
        if(x.detach_in_control){x.detach_in_control=false;x.reenter_result=x.bridge->detach(id);return 0;}
        x.node[id].s.enabled=on;if(on&&x.immediate){x.node[id].s.pending=1;x.fire(id);}return 0;}
    static int remove(void *p,uint32_t id){auto &x=m(p);++x.removes;if(x.fail_remove)return Ace6SpiTimeout;auto &n=x.node[id];n.s.enabled=n.s.pending=n.s.active=n.s.owned=0;n.handler=nullptr;n.context=nullptr;return 0;}
    static int restore(void *p,const gic_v3_spi_state *s){auto &x=m(p);++x.restores;if(x.fail_restore)return Ace6SpiIo;x.node[s->intid].s=*s;if(x.corrupt_restore)x.node[s->intid].s.priority^=0x20;return 0;}
    static uint64_t count(void *p,uint32_t id){return m(p).node[id].count;}
    static void relax(void *){__atomic_signal_fence(__ATOMIC_SEQ_CST);}
    Ace6SpiOps ops(){return{this,snapshot,install,enabled,remove,restore,count,relax};}
};
struct Client {Ace6SpiBridge *bridge;unsigned calls=0;int masked=-1;bool mask=false;uint32_t id=332;};
static void client_irq(void *p){auto &c=*static_cast<Client *>(p);++c.calls;if(c.mask)c.masked=c.bridge->enabled(c.id,false);}
static void happy(bool edge,bool immediate,uint64_t route){
    Model m;auto ops=m.ops();Ace6SpiBridge b(&ops);m.bridge=&b;m.immediate=immediate;m.route=route;Client c{&b,0,-1,immediate};
    auto original=m.node[332].s;uint32_t bits=0;uint64_t router=0;
    assert(b.attach(332,edge,client_irq,&c,&bits,&router)==0);assert(!b.can_return());
    assert(bits==(immediate?(edge?0xa005u:0xa001u):(edge?0xa007u:0xa003u)));assert(router==route);
    if(immediate)assert(c.calls==1&&c.masked==0);
    else {assert(b.enabled(332,false)==0&&!m.node[332].s.enabled);m.node[332].s.pending=1;assert(b.enabled(332,true)==0);m.fire(332);assert(c.calls==1);}
    assert(b.count(332)==1);assert(b.attach(332,false,Model::noop,nullptr,nullptr,nullptr)==Ace6SpiBusy);
    assert(b.detach(332)==0&&b.can_return());assert(Ace6SpiBridge::same(original,m.node[332].s));assert(b.count(332)==0);assert(b.enabled(332,true)==Ace6SpiNotReady);
}
int main(){
    unsigned profiles=0;for(bool edge:{false,true})for(bool immediate:{false,true})for(uint64_t route:{UINT64_C(0),UINT64_C(0x100),UINT64_C(0x10100),UINT64_C(0x0500030201)}){happy(edge,immediate,route);profiles++;}
    {Model m;auto ops=m.ops();Ace6SpiBridge b(&ops);assert(b.attach(31,false,Model::noop,nullptr,nullptr,nullptr)==Ace6SpiArgument);assert(b.attach(1020,false,Model::noop,nullptr,nullptr,nullptr)==Ace6SpiArgument);assert(b.attach(332,false,nullptr,nullptr,nullptr,nullptr)==Ace6SpiArgument);assert(!m.snapshots&&b.can_return());}
    {Ace6SpiBridge b(nullptr);assert(b.attach(332,false,Model::noop,nullptr,nullptr,nullptr)==Ace6SpiArgument);assert(b.enabled(332,false)==Ace6SpiNotReady);assert(b.can_return());}
    for(unsigned inherited=0;inherited<3;inherited++){Model m;auto ops=m.ops();Ace6SpiBridge b(&ops);auto &s=m.node[332].s;if(inherited==0)s.owned=1;if(inherited==1)s.active=1;if(inherited==2)s.pending=s.enabled=1;assert(b.attach(332,false,Model::noop,nullptr,nullptr,nullptr)==Ace6SpiNotReady);assert(m.installs==0&&b.can_return());}
    unsigned failures=0;for(unsigned failure=0;failure<10;failure++){
        Model m;auto ops=m.ops();Ace6SpiBridge b(&ops);m.bridge=&b;Client c{&b};auto original=m.node[332].s;
        if(failure==0)m.fail_snapshot=1;if(failure==1)m.fail_install=1;if(failure==2)m.fail_install=2;if(failure==3)m.corrupt_config=true;
        if(failure==4)m.fail_enable=true;if(failure==5)m.fail_snapshot=3;
        if(failure==6){m.corrupt_config=true;m.fail_remove=true;}
        if(failure==7){m.corrupt_config=true;m.fail_restore=true;}
        if(failure==8){m.corrupt_config=true;m.corrupt_restore=true;}
        if(failure==9)m.fail_snapshot=2;
        assert(b.attach(332,false,client_irq,&c,nullptr,nullptr)!=0);
        bool retained=failure>=6&&failure<=8;assert(b.can_return()!=retained);
        if(retained){m.fail_remove=m.fail_restore=m.corrupt_restore=false;m.fail_snapshot=0;assert(b.detach(332)==0&&b.can_return());}
        assert(Ace6SpiBridge::same(original,m.node[332].s));if(failure==1)assert(!m.removes&&!m.restores);failures++;
    }
    {Model m;auto ops=m.ops();Ace6SpiBridge b(&ops);m.bridge=&b;m.reenter_attach=true;assert(b.attach(332,false,Model::noop,nullptr,nullptr,nullptr)==0);assert(m.reenter_result==Ace6SpiBusy);m.detach_in_control=true;assert(b.enabled(332,false)==0);assert(m.reenter_result==Ace6SpiTimeout&&!b.can_return());assert(b.detach(332)==0&&b.can_return());}
    {Model m;auto ops=m.ops();Ace6SpiBridge b(&ops);for(unsigned i=0;i<48;i++)assert(b.attach(32+i,false,Model::noop,nullptr,nullptr,nullptr)==0);assert(b.attach(80,false,Model::noop,nullptr,nullptr,nullptr)==Ace6SpiNoResources);for(unsigned i=0;i<48;i++)assert(b.detach(32+i)==0);assert(b.can_return());}
    std::printf("PASS: %u SPI level/edge/route/ISR-mask profiles; %u attach/cleanup failure controls; foreign ownership, reentrancy, retained timeout and 48-slot recovery\n",profiles,failures);
}
