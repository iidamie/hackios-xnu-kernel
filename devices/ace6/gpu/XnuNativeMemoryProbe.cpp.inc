/* SPDX-License-Identifier: MIT */
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <pexpert/pexpert.h>
#include <mach/vm_param.h>
#include <vm/memory_types.h>
#include <arm/memory_types.h>
extern "C" unsigned int pmap_cache_attributes(ppnum_t);
extern "C" void hakios_tl(const char *,...) __printflike(1,2);
extern "C" void hakios_ace6_gpu_inputs_schedule_return(void);
struct Ace6GpuNativeMemoryCase {
    uint64_t bytes,backing,physical[4];
    uint32_t spans,pages,zeros,pattern,wc,reset,busy,default_pages;
    IOReturn allocation,clean,invalidate,make_wc,reassert,release;
};
static NativeAdrenoMemory ace6_native_memory[3];
static Ace6GpuNativeMemoryCase ace6_native_case[3];
static bool ace6_native_run_case(unsigned index,size_t bytes)
{
    auto &m=ace6_native_memory[index];auto &r=ace6_native_case[index];r.bytes=bytes;
    r.allocation=m.allocate(bytes,36,false,bytes);if(r.allocation)return false;
    r.backing=m.backingBytes();r.spans=(uint32_t)m.spanCount();
    if(m.bytes()!=bytes || r.backing!=((bytes+PAGE_SIZE-1)&~size_t(PAGE_SIZE-1)) ||
       r.backing>sizeof(r.physical)/sizeof(r.physical[0])*PAGE_SIZE || !m.mapping() ||
       ((uintptr_t)m.mapping()&(PAGE_SIZE-1)))return false;
    uint64_t total=0;for(size_t i=0;i<m.spanCount();i++)total+=m.spans()[i].bytes;
    if(total!=bytes)return false;
    auto *mapping=static_cast<volatile uint8_t *>(m.mapping());r.zeros=1;
    for(size_t n=0;n<r.backing;n++)if(mapping[n]){r.zeros=0;return false;}
    for(size_t n=0;n<bytes;n++)mapping[n]=(uint8_t)((n*131u)^(n>>8)^0xa6u);
    r.clean=m.publishForDevice(0,bytes,false);if(r.clean)return false;
    /* No GPU was programmed: verify the CPU's own published DRAM pattern. */
    r.invalidate=m.acquireDeviceWrites(0,bytes);if(r.invalidate)return false;
    r.pattern=1;for(size_t n=0;n<bytes;n++)if(mapping[n]!=(uint8_t)((n*131u)^(n>>8)^0xa6u)){r.pattern=0;return false;}
    r.make_wc=m.makeWriteCombined();if(r.make_wc)return false;
    for(size_t n=0;n<r.backing;n+=PAGE_SIZE) {
        IOByteCount available=0;const uint64_t physical=m.descriptor()->getPhysicalSegment(n,&available,kIOMemoryMapperNone);
        if(!physical || (physical&(PAGE_SIZE-1)) || available<PAGE_SIZE)return false;
        r.physical[r.pages++]=physical;
        if((pmap_cache_attributes((ppnum_t)(physical>>PAGE_SHIFT))&VM_WIMG_MASK)!=VM_WIMG_WCOMB)return false;
    }
    r.wc=1;r.reset=0;r.reassert=m.reassertWriteCombined(&r.reset);if(r.reassert || r.reset)return false;
    if(m.holdForDevice())return false;
    r.busy=m.release()==kIOReturnBusy;
    if(!r.busy)return false;
    if(m.retireAfterQuiescence())return false;
    return true;
}
extern "C" void hakios_ace6_gpu_native_memory_init(void);
extern "C" void hakios_ace6_gpu_native_memory_init(void)
{
    uint32_t enabled=0;PE_parse_boot_argn("ace6_gpu_memory",&enabled,sizeof(enabled));if(enabled!=1)return;
    NativeAdrenoCpuState cpu{};IOReturn status=NativeAdrenoQueryCpu4K(&cpu);
    hakios_tl("ace6-gpu-memory: cpu=%x compiled=%u page=%llu map-page=%llu tcr=%llx sctlr=%llx\n",
              status,(unsigned)PAGE_SIZE,(unsigned long long)cpu.kernel_page_bytes,(unsigned long long)cpu.kernel_map_page_bytes,
              (unsigned long long)cpu.tcr,(unsigned long long)cpu.sctlr);
    bool pass=status==kIOReturnSuccess && PAGE_SIZE==16384;
    const size_t sizes[]={4096,20480,65536};
    for(unsigned i=0;pass&&i<3;i++) {
        hakios_tl("ace6-gpu-memory: case=%u begin logical=%llu\n",i,(unsigned long long)sizes[i]);
        pass=ace6_native_run_case(i,sizes[i]);
        auto &m=ace6_native_memory[i];auto &r=ace6_native_case[i];
        r.release=m.release();if(r.release)pass=false;
        for(unsigned n=0;n<r.pages;n++)
            if((pmap_cache_attributes((ppnum_t)(r.physical[n]>>PAGE_SHIFT))&VM_WIMG_MASK)==VM_WIMG_DEFAULT)r.default_pages++;
        if(r.default_pages!=r.pages || m.backed() || m.deviceReferences() || m.quarantined())pass=false;
        hakios_tl("ace6-gpu-memory: case=%u logical=%llu backing=%llu spans=%u pages=%u zero=%u pattern=%u wc=%u busy=%u default=%u\n",
                  i,(unsigned long long)r.bytes,(unsigned long long)r.backing,r.spans,r.pages,r.zeros,r.pattern,r.wc,r.busy,r.default_pages);
        hakios_tl("ace6-gpu-memory: case=%u alloc=%x clean=%x invalidate=%x wc=%x reassert=%x reset=%u release=%x\n",
                  i,r.allocation,r.clean,r.invalidate,r.make_wc,r.reassert,r.reset,r.release);
    }
    hakios_tl("ACE6 GPU NATIVE16 MEMORY %s; CPU backing only, no GPU DMA or register access.\n",pass?"PASS":"BLOCKED");
    hakios_ace6_gpu_inputs_schedule_return();
}
