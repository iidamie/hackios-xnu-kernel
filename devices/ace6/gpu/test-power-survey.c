/* SPDX-License-Identifier: MIT */
#include "generated/Ace6GpuInputs.h"
#include "PowerSurvey.h"
#include <assert.h>
#include <stdio.h>
typedef struct {
    uint32_t major,ncmd,ntcs,ahb,lock_busy,locked,locks,unlocks,maps,unmaps,active,fail_map,reads,fail_read;
    uint32_t gpucc_maps;
} Model;
static int lock(void *p){Model *m=p;assert(!m->locked);if(m->lock_busy)return 0;m->locked=1;m->locks++;return 1;}
static void unlock(void *p){Model *m=p;assert(m->locked);m->locked=0;m->unlocks++;}
static uintptr_t map(void *p,unsigned block,uint64_t physical,uint64_t bytes)
{
    static const Ace6SurveyWindow windows[]={ACE6_GPU_WINDOW_RSC_DRV2,ACE6_GPU_WINDOW_GCC,ACE6_GPU_WINDOW_GPUCC};
    Model *m=p;assert(!m->active&&block<3&&physical==windows[block].physical&&bytes==windows[block].bytes);
    assert(block? !m->locked:m->locked);m->maps++;
    if(m->fail_map==m->maps)return 0;
    if(block==Ace6SurveyGpuCc){assert(m->ahb!=UINT32_MAX&&(m->ahb&1));m->gpucc_maps++;}
    m->active=block+1;return 0x100000u*(block+1);
}
static void unmap(void *p,unsigned block,uintptr_t address,uint64_t bytes)
{
    (void)bytes;Model *m=p;assert(m->active==block+1&&address==0x100000u*(block+1));m->active=0;m->unmaps++;
}
static int read32(void *p,unsigned block,uintptr_t address,uint32_t offset,uint32_t *out)
{
    Model *m=p;assert(m->active==block+1&&address==0x100000u*(block+1)&&!(offset&3));
    assert(block?!m->locked:m->locked);
    if(++m->reads==m->fail_read)return -1;
    *out=0x12340000u|offset;
    if(block==0){
        if(offset==0)*out=m->major<<16;
        if(offset==12)*out=m->ncmd<<27|m->ntcs<<12;
        if(offset==0xd00)*out=0x87;
        if(offset==0xd04)*out=0;
        const uint32_t w=m->major==2?0x10:0x20,off=(offset-0xd00)%0x2a0;
        if(offset>=0xd00&&(off==w||off==w+4||off==w+12))*out=0;
        if(offset>=0xd00&&off==w+8)*out=1;
    }else if(block==1&&offset==0x71004)*out=m->ahb;
    return 0;
}
static Ace6PowerSurveyReport run(Model *m)
{
    Ace6PowerSurveyReport r;const Ace6PowerSurveyOps ops={m,lock,unlock,map,unmap,read32,NULL};
    Ace6PowerSurveyRun(&ops,&r);assert(!m->active&&!m->locked&&m->locks==m->unlocks&&r.maps==r.unmaps);
    return r;
}
int main(void)
{
    unsigned profiles=0;
    for(unsigned major=2;major<=3;++major)for(unsigned nc=3;nc<=16;nc+=nc==3?5:8)
        for(unsigned mode=0;mode<4;++mode){
            Model m={.major=major,.ncmd=nc,.ntcs=8,.ahb=(uint32_t[]){0,1,0x80000001u,UINT32_MAX}[mode]};
            Ace6PowerSurveyReport r=run(&m);
            assert(r.code==Ace6SurveyComplete&&r.layout_supported&&r.rsc_complete&&!r.denied);
            const unsigned permitted=mode==1||mode==2;
            assert(r.maps==2+permitted&&r.gpucc_count==(permitted?Ace6SurveyGpuCcCount:0));
            assert(r.gpucc_skipped_ahb_enable_not_observed==!permitted&&m.gpucc_maps==permitted);
            assert(r.reads==4+3*(4+4*nc)+Ace6SurveyGccCount+(permitted?Ace6SurveyGpuCcCount:0));
            for(unsigned n=0;n<3;++n)assert(r.tcs[n].idle_candidate);
            assert(!Ace6PowerSurveyAllowed(&r,0,0xd08)); /* W1C not exposed */
            assert(!Ace6PowerSurveyAllowed(&r,0,0xd00+3*0x2a0+0x20));
            assert(!Ace6PowerSurveyAllowed(&r,0,0xd01)&&!Ace6PowerSurveyAllowed(&r,2,0x6000));
            ++profiles;
        }
    for(unsigned unsupported=0;unsupported<3;++unsupported){
        Model m={.major=unsupported==0?4:3,.ncmd=unsupported==1?17:8,.ntcs=unsupported==2?2:8,.ahb=0};
        Ace6PowerSurveyReport r=run(&m);assert(r.code==Ace6SurveyComplete&&!r.layout_supported&&r.reads==2+Ace6SurveyGccCount);
    }
    for(unsigned failure=1;failure<=3;++failure){
        Model m={.major=3,.ncmd=8,.ntcs=8,.ahb=1,.fail_map=failure};
        Ace6PowerSurveyReport r=run(&m);assert(r.code==Ace6SurveyMapFailed&&r.maps==failure-1);
    }
    const unsigned total=4+3*(4+4*8)+Ace6SurveyGccCount+Ace6SurveyGpuCcCount;
    for(unsigned fault=1;fault<=total;++fault){
        Model m={.major=3,.ncmd=8,.ntcs=8,.ahb=1,.fail_read=fault};
        Ace6PowerSurveyReport r=run(&m);assert(r.code==Ace6SurveyReadFailed&&r.reads==fault&&!r.denied);
    }
    Model m={.major=3,.ncmd=8,.ntcs=8,.ahb=1,.lock_busy=1};
    Ace6PowerSurveyReport r=run(&m);assert(r.code==Ace6SurveyLockBusy&&!m.maps&&!m.reads&&!r.lock_acquired);
    r=(Ace6PowerSurveyReport){0};const Ace6PowerSurveyOps ops={&m,lock,unlock,map,unmap,read32,NULL};
    assert(!Ace6PowerSurveyRead(&ops,&r,1,0,0x71005,&r.rsc_id)&&r.denied==1&&!r.reads);
    printf("PASS: %u layout/command/AHB profiles, 3 unsupported layouts, 3 map failures, %u per-read failure cleanups, busy-lock zero-I/O and offset/W1C/foreign-slot denials\n",profiles,total);
}
