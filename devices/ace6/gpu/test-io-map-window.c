/* SPDX-License-Identifier: MIT */
#include "generated/Ace6GpuInputs.h"
#include "PowerSurvey.h"
#include "IoMapWindow.h"
#include <assert.h>
#include <stdio.h>
typedef struct {
    uint64_t page,span[3];uintptr_t base[3];
    Ace6IoWindow window[3];
    unsigned block,live[3],allocations,releases,locked,reads,fail_read,fail_release;
} Model;
static uintptr_t allocate(void *p,uint64_t physical,uint64_t span)
{
    Model *m=p;unsigned b=m->block;assert(b<3&&!m->live[b]);
    assert(!(physical&(m->page-1))&&span&&!(span&(m->page-1)));
    m->base[b]=(uintptr_t)(0x10000000u+b*0x1000000u);m->span[b]=span;m->live[b]=1;m->allocations++;
    return m->base[b];
}
static int release(void *p,uintptr_t base,uint64_t span)
{
    Model *m=p;unsigned b=m->block;assert(b<3&&m->live[b]);
    /* This is the VM allocator contract, independently checked on release. */
    assert(base==m->base[b]&&span==m->span[b]&&!(base&(m->page-1))&&!(span&(m->page-1)));
    if(m->fail_release)return -1;
    m->live[b]=0;m->releases++;return 0;
}
static int lock(void *p){Model *m=p;assert(!m->locked);m->locked=1;return 1;}
static void unlock(void *p){Model *m=p;assert(m->locked);m->locked=0;}
static uintptr_t map(void *p,unsigned block,uint64_t pa,uint64_t bytes)
{
    Model *m=p;m->block=block;
    const Ace6IoWindowOps ops={m,allocate,release};
    return Ace6IoWindowOpen(&m->window[block],&ops,pa,bytes,m->page);
}
static void unmap(void *p,unsigned block,uintptr_t address,uint64_t bytes)
{
    Model *m=p;m->block=block;const Ace6IoWindowOps ops={m,allocate,release};
    assert(Ace6IoWindowClose(&m->window[block],&ops,address,bytes));
}
static int read32(void *p,unsigned block,uintptr_t address,uint32_t offset,uint32_t *out)
{
    Model *m=p;assert(m->live[block]&&address==m->window[block].address);
    assert(offset+4<=m->window[block].logical_bytes&&(block?!m->locked:m->locked));
    if(++m->reads==m->fail_read)return -1;
    *out=0;
    if(block==0) {
        if(offset==0)*out=3u<<16;
        if(offset==12)*out=8u<<27|8u<<12;
        if(offset>=0xd00&&(offset-0xd00)%0x2a0==0x28)*out=1;
    }else if(block==1&&offset==0x71004)*out=1;
    return 0;
}
int main(void)
{
    unsigned cases=0;
    for(unsigned page=4096;page<=65536;page*=4)for(unsigned f=0;f<6;++f){
        Model m={.page=page,.fail_read=(unsigned[]){0,1,113,117,120,147}[f]};
        const Ace6PowerSurveyOps ops={&m,lock,unlock,map,unmap,read32,NULL};
        Ace6PowerSurveyReport r;Ace6PowerSurveyRun(&ops,&r);
        assert(r.code==(f?Ace6SurveyReadFailed:Ace6SurveyComplete));
        assert(!m.locked&&m.allocations==m.releases);
        for(unsigned b=0;b<3;++b)assert(!m.live[b]&&!m.window[b].active&&!m.window[b].errors);
        if(!f&&page==16384){
            assert(m.window[0].span==0x10000&&m.window[1].span==0x1f8000&&m.window[2].span==0xc000);
            assert(m.window[1].logical_bytes==0x1f4200&&m.window[2].logical_bytes==0x9800);
        }++cases;
    }
    Model m={.page=16384};const Ace6IoWindowOps ops={&m,allocate,release};Ace6IoWindow w={0};
    uintptr_t va=Ace6IoWindowOpen(&w,&ops,0x3d91000,0x9800,m.page);
    assert(va==m.base[0]+0x1000&&w.physical_base==0x3d90000&&w.span==0xc000);
    assert(!Ace6IoWindowClose(&w,&ops,va+1,0x9800)&&w.active&&!m.releases);
    assert(Ace6IoWindowClose(&w,&ops,va,0x9800)&&m.releases==1&&!w.active);
    assert(!Ace6IoWindowClose(&w,&ops,va,0x9800)&&m.releases==1);
    for(unsigned f=0;f<5;++f){
        w=(Ace6IoWindow){0};const unsigned before=m.allocations;
        const uint64_t physical=(uint64_t[]){0,UINT64_MAX-7,UINT64_MAX-0x1000,0x100000,0x100000}[f];
        const uint64_t bytes=(uint64_t[]){8,16,0x1000,0,8}[f],page=(uint64_t[]){16384,16384,16384,16384,8193}[f];
        assert(!Ace6IoWindowOpen(&w,&ops,physical,bytes,page)&&!w.active&&w.errors==1&&m.allocations==before);
    }
    w=(Ace6IoWindow){0};va=Ace6IoWindowOpen(&w,&ops,0x100000,0x1f4200,m.page);assert(va);
    m.fail_release=1;assert(!Ace6IoWindowClose(&w,&ops,va,0x1f4200)&&w.active&&m.live[0]&&w.errors);
    printf("PASS: %u allocator-contract survey paths across 4K/16K/64K VM pages; exact GCC/GPUCC rounded spans; unaligned physical offset; bad/double release, overflow and retained-release-failure controls\n",cases);
}
