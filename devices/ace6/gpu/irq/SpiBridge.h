/* SPDX-License-Identifier: MIT */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <arm64/gic_v3_spi_state.h>
enum Ace6SpiResult {Ace6SpiOk, Ace6SpiArgument, Ace6SpiBusy, Ace6SpiNoResources, Ace6SpiNotReady, Ace6SpiIo, Ace6SpiTimeout};
struct Ace6SpiOps {
    void *cookie;
    int (*snapshot)(void *,uint32_t,gic_v3_spi_state *);
    int (*install_masked)(void *,uint32_t,bool,void (*)(void *,uint32_t),void *,uint32_t *);
    int (*enabled)(void *,uint32_t,bool);
    int (*remove)(void *,uint32_t);
    int (*restore)(void *,const gic_v3_spi_state *);
    uint64_t (*count)(void *,uint32_t);
    void (*relax)(void *);
};
class Ace6SpiBridge {
    enum : uint32_t {Free,Installing,Active,Removing,Quarantined};
    struct Slot {
        uint32_t id=0,phase=Free,controls=0,generation=0;
        void (*handler)(void *)=nullptr;void *context=nullptr;
        gic_v3_spi_state original{};
        bool installed=false;
    };
    const Ace6SpiOps *ops_;
    Slot slots_[48]{};
    uint32_t registry_=0;
    bool enter() {uint32_t zero=0;return __atomic_compare_exchange_n(&registry_,&zero,1,false,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED);}
    void leave() {__atomic_store_n(&registry_,0,__ATOMIC_RELEASE);}
    bool valid() const {return ops_&&ops_->snapshot&&ops_->install_masked&&ops_->enabled&&ops_->remove&&ops_->restore&&ops_->count;}
    static void callback(void *cookie,uint32_t id) {
        Slot *s=static_cast<Slot *>(cookie);
        uint32_t phase=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);
        if((phase==Installing || phase==Active) && __atomic_load_n(&s->id,__ATOMIC_ACQUIRE)==id && s->handler)s->handler(s->context);
    }
    Slot *hold(uint32_t id) {
        for(auto &s:slots_)if(__atomic_load_n(&s.id,__ATOMIC_ACQUIRE)==id && __atomic_load_n(&s.phase,__ATOMIC_ACQUIRE)==Active) {
            uint32_t generation=__atomic_load_n(&s.generation,__ATOMIC_ACQUIRE);
            __atomic_fetch_add(&s.controls,1,__ATOMIC_ACQUIRE);
            if(__atomic_load_n(&s.phase,__ATOMIC_ACQUIRE)==Active && __atomic_load_n(&s.id,__ATOMIC_ACQUIRE)==id &&
               __atomic_load_n(&s.generation,__ATOMIC_ACQUIRE)==generation)return &s;
            __atomic_fetch_sub(&s.controls,1,__ATOMIC_RELEASE);
        }
        return nullptr;
    }
    static void drop(Slot *s) {__atomic_fetch_sub(&s->controls,1,__ATOMIC_RELEASE);}
    void free_slot(Slot &s) {
        s.handler=nullptr;s.context=nullptr;s.installed=false;
        __atomic_store_n(&s.id,0,__ATOMIC_RELEASE);__atomic_store_n(&s.phase,Free,__ATOMIC_RELEASE);
    }
    int cleanup(Slot &s) {
        __atomic_store_n(&s.phase,Removing,__ATOMIC_RELEASE);
        unsigned n=0;for(;n<200000;n++) {
            if(!__atomic_load_n(&s.controls,__ATOMIC_ACQUIRE))break;
            if(ops_->relax)ops_->relax(ops_->cookie);
        }
        int rc=n==200000?Ace6SpiTimeout:Ace6SpiOk;
        if(!rc && s.installed){rc=ops_->remove(ops_->cookie,s.original.intid);if(!rc)s.installed=false;}
        if(!rc)rc=ops_->restore(ops_->cookie,&s.original);
        gic_v3_spi_state after{};
        if(!rc)rc=ops_->snapshot(ops_->cookie,s.original.intid,&after);
        if(!rc && !same(s.original,after))rc=Ace6SpiIo;
        if(rc){__atomic_store_n(&s.phase,Quarantined,__ATOMIC_RELEASE);return rc;}
        free_slot(s);return Ace6SpiOk;
    }
public:
    explicit constexpr Ace6SpiBridge(const Ace6SpiOps *ops):ops_(ops) {}
    static uint32_t readback(const gic_v3_spi_state &s) {
        return (s.group?1u:0u)|(s.enabled?2u:0u)|((s.config&2u)?4u:0u)|((s.priority&255u)<<8);
    }
    static bool same(const gic_v3_spi_state &a,const gic_v3_spi_state &b) {
        return a.intid==b.intid&&a.group==b.group&&a.modifier==b.modifier&&a.enabled==b.enabled&&a.pending==b.pending&&
               a.active==b.active&&a.config==b.config&&a.priority==b.priority&&a.router==b.router&&a.owned==b.owned;
    }
    int attach(uint32_t id,bool edge,void (*handler)(void *),void *context,uint32_t *bits,uint64_t *router) {
        if(bits)*bits=0;if(router)*router=0;
        if(!valid()||id<32||id>=1020||!handler)return Ace6SpiArgument;
        if(!enter())return Ace6SpiBusy;
        Slot *slot=nullptr;
        for(auto &s:slots_) {
            if(__atomic_load_n(&s.id,__ATOMIC_ACQUIRE)==id && __atomic_load_n(&s.phase,__ATOMIC_ACQUIRE)!=Free){leave();return Ace6SpiBusy;}
            if(!slot && __atomic_load_n(&s.phase,__ATOMIC_ACQUIRE)==Free && !__atomic_load_n(&s.controls,__ATOMIC_ACQUIRE))slot=&s;
        }
        if(!slot){leave();return Ace6SpiNoResources;}
        gic_v3_spi_state before{};int rc=ops_->snapshot(ops_->cookie,id,&before);
        if(rc || before.owned || before.active || (before.enabled&&before.pending)){leave();return rc?rc:Ace6SpiNotReady;}
        slot->original=before;slot->handler=handler;slot->context=context;slot->installed=false;
        __atomic_add_fetch(&slot->generation,1,__ATOMIC_ACQ_REL);
        __atomic_store_n(&slot->id,id,__ATOMIC_RELEASE);__atomic_store_n(&slot->phase,Installing,__ATOMIC_RELEASE);
        uint32_t claimed=0;rc=ops_->install_masked(ops_->cookie,id,edge,callback,slot,&claimed);slot->installed=claimed!=0;
        if(!rc && !claimed)rc=Ace6SpiIo;
        if(rc) {
            int cleaned=slot->installed?cleanup(*slot):(free_slot(*slot),Ace6SpiOk);
            leave();return cleaned?cleaned:rc;
        }
        gic_v3_spi_state configured{};rc=ops_->snapshot(ops_->cookie,id,&configured);
        if(!rc && (!configured.owned || configured.modifier || (readback(configured)&0xff07u)!=(edge?0xa005u:0xa001u)))rc=Ace6SpiIo;
        if(!rc) {
            __atomic_store_n(&slot->phase,Active,__ATOMIC_RELEASE);
            rc=ops_->enabled(ops_->cookie,id,true);
        }
        gic_v3_spi_state actual{};if(!rc)rc=ops_->snapshot(ops_->cookie,id,&actual);
        if(rc) {int cleaned=cleanup(*slot);leave();return cleaned?cleaned:rc;}
        if(bits)*bits=readback(actual);if(router)*router=actual.router;
        leave();return Ace6SpiOk;
    }
    int enabled(uint32_t id,bool enabled) {
        if(!valid())return Ace6SpiNotReady;
        Slot *s=hold(id);if(!s)return Ace6SpiNotReady;
        int rc=ops_->enabled(ops_->cookie,id,enabled);drop(s);return rc;
    }
    uint64_t count(uint32_t id) {
        if(!valid())return 0;Slot *s=hold(id);if(!s)return 0;
        uint64_t n=ops_->count(ops_->cookie,id);drop(s);return n;
    }
    int detach(uint32_t id) {
        if(!valid())return Ace6SpiNotReady;if(!enter())return Ace6SpiBusy;
        for(auto &s:slots_)if(__atomic_load_n(&s.id,__ATOMIC_ACQUIRE)==id && __atomic_load_n(&s.phase,__ATOMIC_ACQUIRE)!=Free) {
            int rc=cleanup(s);leave();return rc;
        }
        leave();return Ace6SpiNotReady;
    }
    bool can_return() const {
        if(__atomic_load_n(&registry_,__ATOMIC_ACQUIRE))return false;
        for(const auto &s:slots_)if(__atomic_load_n(&s.phase,__ATOMIC_ACQUIRE)!=Free || __atomic_load_n(&s.controls,__ATOMIC_ACQUIRE))return false;
        return true;
    }
};
