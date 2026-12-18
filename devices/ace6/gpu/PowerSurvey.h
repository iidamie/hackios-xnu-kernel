/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
/* Register facts: pinned MIT Sm8750GpuPower.c / Sm8750Rpmh.c.
 * No write/SMC/delay operation exists in this interface. GPU, GMU, SMMU and
 * CX_MISC windows are never mapped. GPUCC is its AHB configuration block. */
enum {Ace6SurveyRsc,Ace6SurveyGcc,Ace6SurveyGpuCc,Ace6SurveyBlocks};
enum {Ace6SurveyComplete,Ace6SurveyArgument,Ace6SurveyLockBusy,Ace6SurveyMapFailed,Ace6SurveyReadFailed};
static const uint32_t Ace6SurveyGccRegs[]={0,0x10,0x14,0x52000,0x71004,0x71010,0x71150};
static const uint32_t Ace6SurveyGpuCcRegs[]={
    0,4,0x10,0x14,0x18,0x1c,0x907c,0x9080,0x9084,0x9094,0x9314,0x9318,0x931c,0x93ec,0x93f0,
    0x9004,0x9008,0x9064,0x90cc,0x93a4,0x93a8,0x90bc,0x9010,0x90d4,0x90e4,0x93e8,0x90e8,0x7000
};
enum {Ace6SurveyGccCount=sizeof Ace6SurveyGccRegs/sizeof Ace6SurveyGccRegs[0],
      Ace6SurveyGpuCcCount=sizeof Ace6SurveyGpuCcRegs/sizeof Ace6SurveyGpuCcRegs[0],
      Ace6SurveyGccAhbIndex=4};
typedef struct {
    void *cookie;
    int (*lock)(void *);
    void (*unlock)(void *);
    uintptr_t (*map)(void *,unsigned,uint64_t,uint64_t);
    void (*unmap)(void *,unsigned,uintptr_t,uint64_t);
    int (*read32)(void *,unsigned,uintptr_t,uint32_t,uint32_t *);
    void (*phase)(void *,unsigned);
} Ace6PowerSurveyOps;
typedef struct {
    uint32_t wait,control,status,enable,idle_candidate;
    uint32_t command[16][4]; /* MSGID, address, data, observed CMD_STATUS */
} Ace6SurveyTcs;
typedef struct {
    uint32_t code,phase,maps,unmaps,reads,denied,lock_acquired,lock_released;
    uint32_t fault_block,fault_offset;
    uint32_t rsc_id,rsc_config,major,ntcs,ncmd,layout_supported,irq_enable,irq_status;
    uint32_t rsc_metadata_count,rsc_complete,gcc_count,gpucc_count;
    Ace6SurveyTcs tcs[3];
    uint32_t gcc[Ace6SurveyGccCount],gpucc[Ace6SurveyGpuCcCount];
    uint32_t gpucc_read,gpucc_skipped_ahb_enable_not_observed;
} Ace6PowerSurveyReport;
typedef struct {uint64_t physical,bytes;} Ace6SurveyWindow;
static inline int Ace6PowerSurveyAllowed(const Ace6PowerSurveyReport *r,unsigned block,uint32_t offset)
{
    if(offset&3)return 0;
    if(block==Ace6SurveyGcc){
        for(unsigned n=0;n<Ace6SurveyGccCount;++n)if(offset==Ace6SurveyGccRegs[n])return 1;
    }else if(block==Ace6SurveyGpuCc){
        if(!r->gpucc_read)return 0;
        for(unsigned n=0;n<Ace6SurveyGpuCcCount;++n)if(offset==Ace6SurveyGpuCcRegs[n])return 1;
    }else if(block==Ace6SurveyRsc){
        if(offset==0||offset==12)return 1;
        if(!r->layout_supported)return 0;
        if(offset==0xd00||offset==0xd04)return 1;
        if(offset<0xd00)return 0;
        uint32_t delta=offset-0xd00,slot=delta/0x2a0,off=delta%0x2a0;
        if(slot>=3)return 0;
        const uint32_t wait=r->major==2?0x10:0x20,msg=r->major==2?0x30:0x34,stride=r->major==2?20:24;
        if(off>=wait&&off<=wait+12&&!(off&3))return 1;
        if(off>=msg&&(off-msg)/stride<r->ncmd&&(off-msg)%stride<=12&&!((off-msg)%stride&3))return 1;
    }return 0;
}
static inline int Ace6PowerSurveyRead(const Ace6PowerSurveyOps *ops,Ace6PowerSurveyReport *r,
                                    unsigned block,uintptr_t address,uint32_t offset,uint32_t *value)
{
    r->fault_block=block;r->fault_offset=offset;
    if(!Ace6PowerSurveyAllowed(r,block,offset)||r->reads>=512){r->denied++;return 0;}
    r->reads++;
    return !ops->read32(ops->cookie,block,address,offset,value);
}
static inline void Ace6PowerSurveyRun(const Ace6PowerSurveyOps *ops,Ace6PowerSurveyReport *r)
{
    static const Ace6SurveyWindow windows[]={ACE6_GPU_WINDOW_RSC_DRV2,ACE6_GPU_WINDOW_GCC,ACE6_GPU_WINDOW_GPUCC};
    if(!r)return;
    memset(r,0,sizeof *r);r->code=Ace6SurveyArgument;
    if(!ops||!ops->lock||!ops->unlock||!ops->map||!ops->unmap||!ops->read32)return;
    r->code=Ace6SurveyLockBusy;if(!ops->lock(ops->cookie))return;r->lock_acquired=1;
    r->phase=1;if(ops->phase)ops->phase(ops->cookie,1);
    uintptr_t address=ops->map(ops->cookie,Ace6SurveyRsc,windows[0].physical,windows[0].bytes);
    int ok=0;
    if(address){
        r->maps++;
        ok=Ace6PowerSurveyRead(ops,r,0,address,0,&r->rsc_id);
        if(ok){r->rsc_metadata_count++;ok=Ace6PowerSurveyRead(ops,r,0,address,12,&r->rsc_config);}
        if(ok)r->rsc_metadata_count++;
        r->major=(r->rsc_id>>16)&255;r->ntcs=(r->rsc_config>>12)&63;r->ncmd=(r->rsc_config>>27)&31;
        r->layout_supported=ok&&(r->major==2||r->major==3)&&r->ntcs>=3&&r->ntcs<=16&&r->ncmd>=3&&r->ncmd<=16;
        if(ok&&r->layout_supported) {
            ok=Ace6PowerSurveyRead(ops,r,0,address,0xd00,&r->irq_enable)&&Ace6PowerSurveyRead(ops,r,0,address,0xd04,&r->irq_status);
            for(unsigned s=0;ok&&s<3;++s){
                const uint32_t b=0xd00+s*0x2a0,w=r->major==2?0x10:0x20,msg=r->major==2?0x30:0x34,stride=r->major==2?20:24;
                Ace6SurveyTcs *t=&r->tcs[s];
                ok=Ace6PowerSurveyRead(ops,r,0,address,b+w,&t->wait)&&Ace6PowerSurveyRead(ops,r,0,address,b+w+4,&t->control)&&
                   Ace6PowerSurveyRead(ops,r,0,address,b+w+8,&t->status)&&Ace6PowerSurveyRead(ops,r,0,address,b+w+12,&t->enable);
                t->idle_candidate=ok&&!t->wait&&!t->control&&!t->enable&&t->status==1&&!(r->irq_status&(1u<<s));
                for(unsigned n=0;ok&&n<r->ncmd;++n)for(unsigned f=0;ok&&f<4;++f)
                    ok=Ace6PowerSurveyRead(ops,r,0,address,b+msg+n*stride+4*f,&t->command[n][f]);
            }
        }
        r->rsc_complete=ok;
        ops->unmap(ops->cookie,0,address,windows[0].bytes);r->unmaps++;
    }
    ops->unlock(ops->cookie);r->lock_released=1;
    if(!address){r->code=Ace6SurveyMapFailed;return;}
    if(!ok){r->code=Ace6SurveyReadFailed;return;}
    for(unsigned block=Ace6SurveyGcc;block<=Ace6SurveyGpuCc;++block){
        if(block==Ace6SurveyGpuCc){
            const uint32_t cfg=r->gcc[Ace6SurveyGccAhbIndex];
            /* Critical/hwcg branch: CLK_OFF is recorded, not a gate.
             * No enable bit is written when it was not observed. */
            if(cfg==UINT32_MAX||!(cfg&1u)){r->gpucc_skipped_ahb_enable_not_observed=1;break;}
            r->gpucc_read=1;
        }
        r->phase=block+1;if(ops->phase)ops->phase(ops->cookie,block+1);
        address=ops->map(ops->cookie,block,windows[block].physical,windows[block].bytes);
        if(!address){r->code=Ace6SurveyMapFailed;return;}r->maps++;
        const uint32_t *regs=block==Ace6SurveyGcc?Ace6SurveyGccRegs:Ace6SurveyGpuCcRegs;
        uint32_t *values=block==Ace6SurveyGcc?r->gcc:r->gpucc;
        const unsigned count=block==Ace6SurveyGcc?Ace6SurveyGccCount:Ace6SurveyGpuCcCount;
        ok=1;for(unsigned n=0;ok&&n<count;++n){
            ok=Ace6PowerSurveyRead(ops,r,block,address,regs[n],&values[n]);
            if(ok){if(block==Ace6SurveyGcc)r->gcc_count++;else r->gpucc_count++;}
        }
        ops->unmap(ops->cookie,block,address,windows[block].bytes);r->unmaps++;
        if(!ok){r->code=Ace6SurveyReadFailed;return;}
    }
    r->phase=4;r->code=Ace6SurveyComplete;if(ops->phase)ops->phase(ops->cookie,4);
}
