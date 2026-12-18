/* SPDX-License-Identifier: MIT */
#include "XnuMemoryFixture.h"
#include "NativeAdrenoMemory.h"
#include "NativeAdrenoPagePolicy.h"
#include <cassert>
#include <cstdio>
#include <map>
static std::map<uint64_t,bool> attributes;
static unsigned attr_calls;
IOReturn NativeAdrenoQueryCpu4K(NativeAdrenoCpuState *cpu)
{
    *cpu={};cpu->kernel_page_bytes=cpu->kernel_map_page_bytes=16384;
    cpu->tcr=(UINT64_C(1)<<30)|(UINT64_C(2)<<14);cpu->sctlr=1;cpu->ttbr1=0x900000000;
    return fixture.cpu_status;
}
IOReturn NativeAdrenoMaintainOwnedPages(void *mapping,size_t bytes,NativeAdrenoCacheOperation op)
{
    assert(mapping && bytes && !(((uintptr_t)mapping|bytes)&4095));
    fixture.cache_operations.push_back(op);++fixture.cache_calls;
    return fixture.cache_fail_call==fixture.cache_calls?kIOReturnIOError:kIOReturnSuccess;
}
IOReturn NativeAdrenoMaintainPhysicalPages(uint64_t physical,size_t bytes,NativeAdrenoCacheOperation)
{ assert(physical && bytes && !((physical|bytes)&4095));++fixture.physical_calls;return kIOReturnSuccess; }
IOReturn NativeAdrenoSetPagesCacheMode(const NativeAdrenoPhysicalSpan *spans,size_t count,bool wc)
{
    assert(spans && count);
    for(size_t n=0;n<count;n++)assert(NativeAdrenoWholeCpuSpan(spans[n].physical,spans[n].bytes,16384,0x10000000,0x70000000));
    for(size_t n=0;n<count;n++)for(uint64_t off=0;off<spans[n].bytes;off+=16384) {
        attributes[(spans[n].physical+off)>>14]=wc;++attr_calls;
    }
    return kIOReturnSuccess;
}
IOReturn NativeAdrenoReassertWriteCombined(const NativeAdrenoPhysicalSpan *spans,size_t count,uint32_t *reset)
{
    assert(spans && count && reset);
    for(size_t n=0;n<count;n++)assert(NativeAdrenoWholeCpuSpan(spans[n].physical,spans[n].bytes,16384,0x10000000,0x70000000));
    for(size_t n=0;n<count;n++)for(uint64_t off=0;off<spans[n].bytes;off+=16384) {
        auto &attr=attributes[(spans[n].physical+off)>>14];if(!attr){attr=true;*reset+=4;++attr_calls;}
    }
    return kIOReturnSuccess;
}
static void no_live() { assert(fixture.live.empty() && fixture.metadata.empty() && !fixture.imports_live); }
static void policy()
{
    for(unsigned page:{4096u,16384u})for(unsigned tg0=0;tg0<4;tg0++)for(unsigned tg1=0;tg1<4;tg1++) {
        uint64_t tcr=(uint64_t(tg1)<<30)|(uint64_t(tg0)<<14);
        bool expected=page==4096?(tg0==0&&tg1==2):((tg0==0||tg0==2)&&(tg1==1||tg1==2));
        assert(NativeAdrenoCpuPageLayout(page,page,page,tcr,1,0x900000000)==expected);
    }
    assert(!NativeAdrenoCpuPageLayout(16384,4096,16384,(1ull<<30)|(2ull<<14),1,0x900000000));
    assert(!NativeAdrenoCpuPageLayout(16384,16384,16384,(1ull<<30)|(2ull<<14),0,0x900000000));
    assert(!NativeAdrenoCpuPageLayout(16384,16384,16384,(1ull<<30)|(2ull<<14),1,0));
    assert(!NativeAdrenoCpuPageLayout(65536,65536,65536,0,1,0x900000000));
    assert(NativeAdrenoCpuPageLayout(16384,16384,16384,UINT64_C(0x22a51a251a),UINT64_C(0x3454599d),UINT64_C(0x900000000)));
    size_t backing=0;assert(NativeAdrenoBackingBytes(4096,16384,&backing)&&backing==16384);
    assert(NativeAdrenoBackingBytes(20480,16384,&backing)&&backing==32768);
    assert(!NativeAdrenoBackingBytes(SIZE_MAX&~size_t(4095),16384,&backing));
    assert(!NativeAdrenoBackingBytes(0,16384,&backing));
    assert(!NativeAdrenoWholeCpuSpan(0x30001000,4096,16384,0x10000000,0x70000000));
    assert(!NativeAdrenoWholeCpuSpan(0x30000000,4096,16384,0x10000000,0x70000000));
}
int main()
{
    policy();unsigned cases=0;
    for(size_t bytes:{size_t(4096),size_t(8192),size_t(12288),size_t(16384),size_t(20480),size_t(65536)})
    for(SegmentMode mode:{Contiguous,Scattered}) {
        fixture={};fixture.mode=mode;attributes.clear();attr_calls=0;
        NativeAdrenoMemory m;assert(m.allocate(bytes,40,mode==Contiguous,bytes)==kIOReturnSuccess);
        size_t backing=(bytes+16383)&~size_t(16383);assert(m.bytes()==bytes&&m.backingBytes()==backing);
        assert(m.descriptor()->getLength()==backing);assert(!((uintptr_t)m.mapping()&16383));
        size_t total=0;for(size_t i=0;i<m.spanCount();i++)total+=m.spans()[i].bytes;assert(total==bytes);
        auto p=static_cast<unsigned char *>(m.mapping());for(size_t i=0;i<backing;i++)assert(p[i]==0);
        assert(m.makeWriteCombined()==kIOReturnSuccess);assert(attr_calls==backing/16384);
        uint32_t reset=0;for(auto &it:attributes)it.second=false;
        assert(m.reassertWriteCombined(&reset)==kIOReturnSuccess&&reset==backing/4096);
        assert(m.holdForDevice()==kIOReturnSuccess);assert(m.release()==kIOReturnBusy);
        assert(m.retireAfterQuiescence()==kIOReturnSuccess);
        assert(m.release()==kIOReturnSuccess);for(auto it:attributes)assert(!it.second);no_live();++cases;
    }
    for(unsigned failure=0;failure<8;failure++) {
        fixture={};
        if(failure==0)fixture.allocation_fail=true;
        if(failure==1)fixture.prepare_fail=true;
        if(failure==2)fixture.metadata_fail=true;
        if(failure==3)fixture.null_mapping=true;
        if(failure==4)fixture.unaligned_mapping=true;
        if(failure==5)fixture.wrong_length=true;
        if(failure==6)fixture.cpu_status=kIOReturnUnsupported;
        if(failure==7)fixture.cache_fail_call=1;
        NativeAdrenoMemory m;assert(m.allocate(4096,40,false,4096)!=kIOReturnSuccess);
        assert(m.release()==kIOReturnSuccess);no_live();++cases;
    }
    fixture={};attributes.clear();attr_calls=0;NativeAdrenoMemory a,b;
    assert(a.allocate(4096,40,false,4096)==kIOReturnSuccess&&b.allocate(4096,40,false,4096)==kIOReturnSuccess);
    assert(a.spans()[0].physical/16384!=b.spans()[0].physical/16384);
    assert(a.makeWriteCombined()==kIOReturnSuccess&&attr_calls==1);assert(b.release()==kIOReturnSuccess);
    assert(attributes[a.spans()[0].physical>>14]);assert(a.release()==kIOReturnSuccess);no_live();
    fixture={};NativeAdrenoMemory imported;unsigned before=attr_calls;
    assert(imported.importTask(reinterpret_cast<void *>(2),0x50001000,4096,40,4096)==kIOReturnSuccess);
    assert(imported.makeWriteCombined()==kIOReturnNotReady&&attr_calls==before);
    assert(imported.release()==kIOReturnSuccess);no_live();
    fixture={};NativeAdrenoMemory retained;assert(retained.allocate(4096,40,false,4096)==kIOReturnSuccess);
    fixture.complete_fail=true;assert(retained.release()==kIOReturnIOError&&retained.quarantined()&&retained.backingBytes()==16384);
    /* The quarantine is deliberately retained; the host fixture may clean it only after this assertion. */
    for(auto *d:std::vector<IOBufferMemoryDescriptor *>(fixture.live))d->release();
    for(void *p:std::vector<void *>(fixture.metadata))fixtureMetadataFree(p);
    std::printf("PASS: %u native16 allocation/failure cases, exact logical GPU spans, zeroed padding, whole CPU-page WC/reset, neighbour/import isolation and quarantine\n",cases);
}
