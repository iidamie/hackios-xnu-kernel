#define NATIVE_ADRENO_XNU16K 1
#define HAKIOS_ACE6_GPU_NATIVE_VM 1
#define HAKIOS_ACE6_GPU_NATIVE_CLIENT 1
/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoMemory.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_MEMORY_H
#define NATIVE_ADRENO_MEMORY_H
#include <IOKit/IOTypes.h>
#include <stddef.h>
#include <stdint.h>
class IOBufferMemoryDescriptor;
class IOMemoryDescriptor;
struct NativeAdrenoPhysicalSpan {uint64_t offset,physical,bytes;};
struct NativeAdrenoCpuState {
    uint64_t tcr,ttbr0,ttbr1,sctlr;
    uint64_t kernel_page_bytes,kernel_map_page_bytes;
};
IOReturn NativeAdrenoQueryCpu4K(NativeAdrenoCpuState *);
enum NativeAdrenoCacheOperation {NativeAdrenoClean,NativeAdrenoCleanInvalidate,NativeAdrenoInvalidate};
IOReturn NativeAdrenoMaintainOwnedPages(void *,size_t,NativeAdrenoCacheOperation);
/* dsb ishst: orders stores to cacheable page-table memory before a coherent table walker reads them (ARCHITECTURE 4.6.1, M10:
 * once V4 proved the walk coherent, a changed table page takes this instead of a clean to PoC). */
static __attribute__((unused)) inline void NativeAdrenoStoreBarrier(void)
{
#if defined(__aarch64__)
    __asm__ volatile("dsb ishst" ::: "memory");
#else
    __atomic_thread_fence(__ATOMIC_RELEASE);
#endif
}
/* The same over whole physical pages of DRAM, through the kernel's physical aperture: data cache lines are physically tagged, so this
 * reaches lines another task's mapping left (an imported IOSurface). Apple's sys_dcache_flush is only a DSB, so user space cannot. */
IOReturn NativeAdrenoMaintainPhysicalPages(uint64_t physical,size_t bytes,NativeAdrenoCacheOperation);
/* NativeAdrenoMaintainOwnedPages' loop (pagani-gpu-kopt bit 3; upstream Adreno740 2c3df1e): whole pages in runs of at most run_bytes (a
 * multiple of 4096), each with the CPU pinned, its own line size and a barrier on either side, the closing one on the core that
 * issued the run completing it. Between two runs the thread may be preempted or migrate: the next run is whole on its own core.
 * Ops: pin(), unpin(), lineBytes(), barrier(), maintain(address). A line size above a page is refused with the CPU unpinned. */
enum : size_t {NativeAdrenoMaintainRunBytes=size_t(64)*4096};
template<class Ops>
static __attribute__((unused)) inline IOReturn NativeAdrenoMaintainRuns(uintptr_t address,size_t bytes,size_t run_bytes,Ops &ops)
{
    const uintptr_t end=address+bytes;
    while(address<end) {
        ops.pin();
        const size_t line=ops.lineBytes();
        if(line>4096) {ops.unpin();return kIOReturnUnsupported;}
        const uintptr_t stop=size_t(end-address)>run_bytes?address+run_bytes:end;
        ops.barrier();
        for(;address<stop;address+=line)ops.maintain(address);
        ops.barrier();
        ops.unpin();
    }
    return kIOReturnSuccess;
}
/* Every CPU mapping of the spans' pages becomes write-combined (true) or takes the default cacheable attribute again (false). */
IOReturn NativeAdrenoSetPagesCacheMode(const NativeAdrenoPhysicalSpan *,size_t count,bool write_combined);
/* int-100 found a write-combined BO's page back at the default (cacheable) attribute with dirty IB lines: XNU's view machinery sets a page's
 * attribute when it populates or tears down a device-pager view. Every page of the spans no longer write-combined is made so again (the pmap
 * then rewrites every mapping it tracks and writes the page's cache lines back); *reset counts them. */
IOReturn NativeAdrenoReassertWriteCombined(const NativeAdrenoPhysicalSpan *,size_t count,uint32_t *reset);

/* Native XNU backing store, not a Metal device or user ABI. No IOMMU mapper,
 * Linux fd/ioctl, hardware address, guessed PA or implicit destructor cleanup.
 * Driver owns this object until release() succeeds; do not destroy/copy it
 * with outstanding memory. Serialize every call under the queue/resource gate.
 * Every published mapping/job must hold a device reference BEFORE publication,
 * and retire it only after actual DMA quiescence and completed native TLB unmap.
 * References are lifetime accounting, never fences or proof of quiescence. */
class NativeAdrenoMemory final {
    IOBufferMemoryDescriptor *descriptor_=nullptr;
    IOMemoryDescriptor *imported_=nullptr;
    bool read_only_=false,device_=false,live_import_=false;
    void *mapping_=nullptr;
    NativeAdrenoPhysicalSpan *spans_=nullptr;
    size_t bytes_=0,span_count_=0,span_capacity_=0;
    uint32_t device_references_=0;
    bool prepared_=false,quarantined_=false,write_combined_=false,pooled_=false;
    bool unzeroed_=false;   /* from the pool, still holding what its last owner left: no device reference until finishPooled succeeded */
    size_t pool_offset_=0;
    /* Exclusive native-page backing for a logical 4 KiB-granular BO. */
    NativeAdrenoPhysicalSpan *cpu_spans_=nullptr;
    size_t cpu_span_count_=0,cpu_span_capacity_=0,backing_bytes_=0;
    IOReturn maintainImported(size_t offset,size_t bytes,NativeAdrenoCacheOperation);
    IOReturn takePooled(size_t bytes,uint64_t limit);
public:
    NativeAdrenoMemory()=default;
    ~NativeAdrenoMemory()=default;
    NativeAdrenoMemory(const NativeAdrenoMemory &)=delete;
    NativeAdrenoMemory &operator=(const NativeAdrenoMemory &)=delete;
    /* Explicit driver budget; bounded to 256MiB per backing object for now.
     * Error may retain quarantined allocation state if complete() fails.
     * Caller always keeps this object and checks quarantined(), even on error.
     * CPU native4K state and kernel page ABI are checked before allocation.
     * prepare(), raw unmapped physical segments, span/PA bounds and optional
     * physical contiguity are verified before zeroing/PoC publication. */
    /* `pooled`: take the bytes from the BO pool when one is reserved and has room. Only user BOs do: the pool is write-combined for
     * the CPU (writeCombinePool), and the kernel's own objects (SMMU tables, ring, fence and firmware pages) are walked or read by the
     * CPU through their cacheable mapping (int-153: page tables from the write-combined pool made each map's table update 2.6x slower). */
    IOReturn allocate(size_t bytes,unsigned output_bits,bool contiguous,size_t byte_budget,bool pooled=false);
    /* allocate()'s pool step alone: the bytes from the BO pool, or kIOReturnNoResources without a pool or room in it (nothing else
     * is tried). The pool's free list and figures are shared: the caller holds the Memory lock (NativeAdrenoSubmitLockMemory). A BO
     * outside the pool (allocate with pooled false: the contiguous attempt, the scattered pages, makeWriteCombined, release) touches
     * nothing shared but atomic figures, so the user-client cores allocate and release it without that lock (int-152: 3 ms a BO,
     * 90-130 ms a surface-sized one, of page attribute changes). The BO is not zeroed yet: finishPooled does that. */
    IOReturn allocatePooled(size_t bytes,unsigned output_bits);
    /* allocatePooled's zero fill (allocate(..., pooled=true) calls it itself): the pages are this object's alone, so it needs no lock
     * and the caller drops the Memory lock first (pagani-gpu-kopt bit 0): every process's BoAlloc, BoImport and BoFree waited for the
     * write-combined zeros of the largest BO anyone asked for. Until it succeeded holdForDevice refuses, so a BO whose fill was forgotten
     * or failed cannot reach the GPU. That gate is the device's alone: a client's CPU view does not look at it, a client is kept out
     * by the user client publishing the BO only after this succeeded. On a failure the caller releases the object (under the Memory
     * lock, as ever for a pooled BO). Nothing to do for any other object, or twice. */
    IOReturn finishPooled();
    /* One physically contiguous block taken from the VM early (while memory is not yet fragmented) and cut into BOs afterwards: a BO from it is
     * one span of the GPU's table instead of one per scattered page (int-137: 59474 spans for 332 MiB, the 65536 span capacity ran out,
     * BoMap failed, the translator answered out of device memory and the compositor fell back to the CPU; each map also walked every span, 167 ms).
     * allocate(..., pooled=true) uses the pool when one is reserved and has room, else the scattered path. Only the board calls this.
     * Best fit over free extents kept sorted and merged; the extent table never overflows (a BO comes from the pool only while fewer
     * than 16383 pooled BOs are alive, and those leave at most one gap more than their number), so every release returns its pages:
     * native_adreno_pool_shape counts the extents, the pooled BOs alive and the allocations the bound sent elsewhere. */
    static IOReturn reservePool(unsigned output_bits,size_t bytes);
    /* ARCHITECTURE 3.4 S3: the pool of pagani-gpu-pool (512 MiB) while memory is still unfragmented, halved until a reservation
     * succeeds, never below min_mib; *reserved_mib is what was reserved (0: none, not an error). With write_combined the pool's
     * pages become write-combined once (writeCombinePool). A pool already reserved is kept and reported. */
    static IOReturn reservePoolBestEffort(unsigned output_bits,uint32_t mib,uint32_t min_mib,bool write_combined,
        uint32_t *reserved_mib);
    static size_t poolBytes();
    /* Pool bytes not handed out (0 without a pool). Read under the Memory lock by an allocation that must leave part of the pool to the
     * render server (NativeAdrenoUserClient::setReserve). */
    static size_t poolFreeBytes();
    static size_t poolAllocationBytes(size_t logical);
    /* The pool's first physical byte (0 without a pool): its pages belong to pooled BOs alone. */
    static uint64_t poolPhysical();
    /* The status page's MEM row (ARCHITECTURE 8.4): pool MiB, pool MiB in use, live imports (task and device). */
    static void usage(uint32_t *pool_mib,uint32_t *used_mib,uint32_t *imports);
    /* The whole pool write-combined once, for good: a pooled BO then takes no page-attribute change on allocation or release.
     * Board only, after reservePool, when user BOs are write-combined. */
    static IOReturn writeCombinePool();
    /* pagani-gpu-kopt (NativeAdrenoKopt.h): S0 stores the accepted bits, before anything reads them. */
    static void setKopt(uint32_t bits);
    /* Pins bytes at address in task (a user task's own pages) instead of allocating; prepare() wires them until release().
     * There is no kernel mapping: the owner keeps its CPU mapping and does its own cache maintenance around GPU use, so
     * publishForDevice/acquireDeviceWrites have nothing to do for this object. Spans and PA bounds are checked as for allocate. */
    IOReturn importTask(void *task,uint64_t address,size_t bytes,unsigned output_bits,size_t byte_budget);
    /* M9 (ARCHITECTURE 4.14.1, IMPLEMENTATION_PLAN M9): the scanout buffer of the display hand-off as a BO, from the physical
     * segments of the presenter's IODeviceMemory at [offset, offset + bytes) (page aligned). Device memory is not wired and has no
     * kernel mapping here; the descriptor is not retained (the presenter's scanout memory lives for the boot) and must outlive the
     * BO. The GPU maps it non-cacheable for writing (NativeAdrenoVm::attributes); no CPU cache maintenance applies to it. */
    IOReturn importDevice(IOMemoryDescriptor *scanout,uint64_t offset,size_t bytes);
    bool imported() const {return imported_!=nullptr;}
    bool scanout() const {return device_;}
    bool pooled() const {return pooled_;}
    /* An import of memory the owner maps read-only (the kernel could pin it for reading only): the GPU may read it, never write it. */
    bool readOnly() const {return read_only_;}
    /* After allocate(), before any device or client mapping: cleans and invalidates the pages and makes every CPU mapping of them
     * write-combined, so publishForDevice/acquireDeviceWrites have nothing left to do. release() restores the default attribute. */
    IOReturn makeWriteCombined();
    bool writeCombined() const {return write_combined_;}
    /* NativeAdrenoReassertWriteCombined over this object's pages; nothing for an object that is not write-combined, nor for one from the
     * BO pool: XNU set scattered BOs' pages back to the default attribute (int-160: 123847 pages), never a pool page (int-161: none in
     * 1280 submissions, while walking the pool's pages took 0.65 ms of each). The submissions' line audit still covers every object. */
    IOReturn reassertWriteCombined(uint32_t *reset) const
    {return write_combined_ && span_count_ && !pooled_?NativeAdrenoReassertWriteCombined(cpu_spans_?cpu_spans_:spans_,cpu_spans_?cpu_span_count_:span_count_,reset):kIOReturnSuccess;}
    bool backed() const {return descriptor_ || imported_ || pooled_ || device_;}
    /* Refuses device references/quarantine; only clears ownership after real
     * descriptor complete() succeeds. No automatic reset or resource recycling. */
    IOReturn release();
    IOReturn holdForDevice();
    IOReturn retireAfterQuiescence();
    void quarantine() {quarantined_=true;}
    /* Requires real CPU/device exclusion and retained ownership. Before GPU
     * writes, clean+invalidate; after genuine completion, invalidate only.
     * CPU must not dirty these pages while the device owns access. */
    /* A write-combined object is skipped unless include_write_combined: then its pages are maintained through the physical aperture,
     * for a client whose view turned out to be cacheable after all (NativeAdrenoVm::distrustWriteCombined). */
    IOReturn publishForDevice(size_t offset,size_t bytes,bool device_writes,bool include_write_combined=false);
    IOReturn acquireDeviceWrites(size_t offset,size_t bytes);
    bool quarantined() const {return quarantined_;}
    uint32_t deviceReferences() const {return device_references_;}
    size_t bytes() const {return bytes_;}
    size_t backingBytes() const {return backing_bytes_?backing_bytes_:bytes_;}
    size_t spanCount() const {return span_count_;}
    const NativeAdrenoPhysicalSpan *spans() const {return spans_;}
    /* CPU mapping descriptors cover whole native pages; GPU spans keep 4 KiB granularity. */
    size_t cpuSpanCount() const {return cpu_span_count_?cpu_span_count_:span_count_;}
    const NativeAdrenoPhysicalSpan *cpuSpans() const {return cpu_spans_?cpu_spans_:spans_;}
    size_t cpuViewBytes() const {return backingBytes();}
    void *mapping() const {return mapping_;}
    /* Borrowed descriptor, never release independently or expose table pools
     * through clientMemoryForType. Sharing requires a separate owner/task ABI. */
    IOBufferMemoryDescriptor *descriptor() const {return descriptor_;}
};
#endif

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

/* SPDX-License-Identifier: MIT */

#include <stdint.h>
typedef struct {void *cookie;int (*read)(void *,uint32_t,uint32_t *);int (*write)(void *,uint32_t,uint32_t);uint64_t (*now)(void *);int (*delay)(void *,uint32_t);} Ace6HfiOps;
typedef struct {uint32_t phase,rc,sent,acks,step,reason,hdr,value,expected,io_failed,locks,timeouts,status[10],raw_acks,stale_acks;
 uint32_t vote_enabled,vote_level,vote_bus,vote_khz,votes,vote_header,gx_vote,dep_vote;} Ace6HfiReport;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_hfi_tables_prepare(void);
const void *hakios_ace6_gpu_hfi_tables(void);
int hakios_ace6_gpu_hfi_memory_enable(void);
int hakios_ace6_gpu_hfi_initial_vote_enable(void);
int hakios_ace6_gpu_hfi_bind(const Ace6HfiOps *);
int hakios_ace6_gpu_hfi_can_return(void);
int hakios_ace6_gpu_hfi_prepare_return(void);
int hakios_ace6_gpu_hfi_initialize(void *,uint32_t);
int hakios_ace6_gpu_hfi_run(void);
void hakios_ace6_gpu_hfi_stop(void);
const Ace6HfiReport *hakios_ace6_gpu_hfi_report(void);
#ifdef __cplusplus
}
#endif


/* SPDX-License-Identifier: MIT */

#ifndef ACE6_SMMU_CONTEXT_MEMORY_H
#define ACE6_SMMU_CONTEXT_MEMORY_H
#include <stdint.h>
typedef struct {
 uintptr_t tables,data;
 uint64_t table_physical,data_physical;
 uint32_t table_bytes,data_bytes;
} Ace6SmmuBacking;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_smmu_memory_prepare(unsigned,unsigned,Ace6SmmuBacking *);
int hakios_ace6_gpu_smmu_memory_publish(unsigned);
int hakios_ace6_gpu_smmu_memory_release(unsigned);
unsigned hakios_ace6_gpu_smmu_memory_active(void);
#ifdef __cplusplus
}
#endif
#endif

/* SPDX-License-Identifier: MIT */

#include <stdint.h>
#include <stddef.h>
#include <string.h>
enum {Ace6GmuMaxBlocks=64,Ace6GmuMaxRegions=16};
typedef struct {uint32_t addr,bytes,offset,target;} Ace6GmuBlock;
typedef struct {uint32_t iova,bytes,offset,permissions,kind;} Ace6GmuRegion;
typedef struct {
 const uint8_t *image;uint32_t bytes,count,metadata,data,regions,data_bytes,table_bytes,core,pwr,hfi;
 Ace6GmuBlock block[Ace6GmuMaxBlocks];Ace6GmuRegion region[Ace6GmuMaxRegions];
} Ace6GmuImage;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_gmu_image(const Ace6GmuImage **);
int hakios_ace6_gpu_gmu_memory_enable(void);
const Ace6GmuImage *hakios_ace6_gpu_gmu_memory_profile(void);
#ifdef __cplusplus
}
#endif
static __attribute__((unused)) inline uint32_t Ace6GmuLe32(const uint8_t *p)
{return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static __attribute__((unused)) inline int Ace6GmuOffset(const Ace6GmuImage *g,uint32_t addr,uint32_t bytes,uint32_t *out)
{
 for(unsigned n=0;n<g->regions;++n){const Ace6GmuRegion *r=&g->region[n];
  if(addr>=r->iova&&addr-r->iova<=r->bytes&&bytes<=r->bytes-(addr-r->iova)){*out=r->offset+addr-r->iova;return 1;}
 }return 0;
}
static __attribute__((unused)) inline int Ace6GmuImageValid(const Ace6GmuImage *g)
{
 if(!g||!g->image||!g->bytes||g->bytes>1048576||!g->count||g->count>Ace6GmuMaxBlocks||
    !g->regions||g->regions>Ace6GmuMaxRegions||!g->data_bytes||g->data_bytes>1048576||
    (g->data_bytes&16383)||g->table_bytes!=65536)return 0;
 uint64_t end=0,offset=0;
 for(unsigned n=0;n<g->regions;++n){const Ace6GmuRegion *r=&g->region[n];
  if(!r->bytes||((r->iova|r->bytes|r->offset)&4095)||r->iova<end||r->offset!=offset||r->offset>g->data_bytes||r->bytes>g->data_bytes-r->offset||
     (r->permissions!=15&&r->permissions!=11)||r->kind>3)return 0;
  end=(uint64_t)r->iova+r->bytes;offset+=r->bytes;if(end>UINT64_C(0x100000000))return 0;
 }
 if((offset+16383u)/16384u*16384u!=g->data_bytes)return 0;
 unsigned data=0;
 for(unsigned n=0;n<g->count;++n){const Ace6GmuBlock *b=&g->block[n];if(!b->bytes)continue;data++;
  if(b->offset>g->bytes||b->bytes>g->bytes-b->offset||b->target>2)return 0;
  const uint64_t endb=(uint64_t)b->addr+b->bytes;
  if(b->target<2){const uint32_t base=b->target?0x10004000:0;if(((b->addr|b->bytes)&3)||b->addr<base||endb>(uint64_t)base+16384)return 0;}
  else {uint32_t at;if(!Ace6GmuOffset(g,b->addr,b->bytes,&at))return 0;}
  for(unsigned k=0;k<n;++k){const Ace6GmuBlock *a=&g->block[k];if(a->bytes&&b->addr<(uint64_t)a->addr+a->bytes&&a->addr<endb)return 0;}
 }return data==g->data&&data>0;
}
static __attribute__((unused)) inline int Ace6GmuFillDdr(const Ace6GmuImage *g,uint8_t *data,uint32_t bytes,uint32_t *copied)
{
 if(!data||!copied||!Ace6GmuImageValid(g)||bytes!=g->data_bytes)return -1;
 memset(data,0,bytes);*copied=0;
 for(unsigned n=0;n<g->count;++n){const Ace6GmuBlock *b=&g->block[n];if(!b->bytes||b->target!=2)continue;uint32_t at=0;
  if(!Ace6GmuOffset(g,b->addr,b->bytes,&at))return -1;memcpy(data+at,g->image+b->offset,b->bytes);*copied+=b->bytes;
 }return 0;
}
static __attribute__((unused)) inline int Ace6GmuCheckDdr(const Ace6GmuImage *g,const uint8_t *data,uint32_t bytes,uint32_t *checked)
{
 if(!data||!checked||!Ace6GmuImageValid(g)||bytes!=g->data_bytes)return -1;*checked=0;
 struct {uint32_t at,source,bytes;} spans[Ace6GmuMaxBlocks];unsigned count=0;
 for(unsigned n=0;n<g->count;++n){const Ace6GmuBlock *b=&g->block[n];if(!b->bytes||b->target!=2)continue;uint32_t at=0;
  if(!Ace6GmuOffset(g,b->addr,b->bytes,&at))return -1;spans[count].at=at;spans[count].source=b->offset;spans[count].bytes=b->bytes;count++;
 }
 for(unsigned n=1;n<count;++n)for(unsigned k=n;k>0&&spans[k].at<spans[k-1].at;--k){uint32_t at=spans[k].at,source=spans[k].source,size=spans[k].bytes;spans[k]=spans[k-1];spans[k-1].at=at;spans[k-1].source=source;spans[k-1].bytes=size;}
 uint32_t cursor=0;for(unsigned n=0;n<count;++n){if(spans[n].at<cursor)return -1;for(;cursor<spans[n].at;++cursor)if(data[cursor])return -1;
  if(memcmp(data+cursor,g->image+spans[n].source,spans[n].bytes))return -1;cursor+=spans[n].bytes;
 }for(;cursor<bytes;++cursor)if(data[cursor])return -1;*checked=bytes;return 0;
}
typedef struct {
 uint32_t phase,code,step,block_index,armed,offset,value,writes,reads,verified,blocks,idle_checks,ddr_checked;
 uint32_t last_offset,got,expected,quarantines,denied,core,pwr,hfi;
 const Ace6GmuImage *image;
} Ace6GmuStageLease;
typedef struct {void *cookie;int (*idle)(void *);int (*read)(void *,uint32_t,uint32_t *);int (*write)(void *,uint32_t,uint32_t);} Ace6GmuStageOps;
static __attribute__((unused)) inline int Ace6GmuStageCanReturn(const Ace6GmuStageLease *s)
{uint32_t p=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);return (p==0||p==2)&&!s->armed;}
static __attribute__((unused)) inline int Ace6GmuStagePrepareReturn(Ace6GmuStageLease *s)
{uint32_t p=0;return (__atomic_compare_exchange_n(&s->phase,&p,2,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)||p==2)&&!s->armed;}
static __attribute__((unused)) inline uint32_t Ace6GmuTcmPhysical(const Ace6GmuBlock *b)
{return b->target?0x3d71000u+b->addr-0x10004000u:0x3d6d000u+b->addr;}
static __attribute__((unused)) inline int Ace6GmuStageWriteAllowed(const Ace6GmuStageLease *s,uint32_t at,uint32_t value)
{
 if(__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE)!=1||!s->armed||!s->image||s->block_index>=s->image->count||at!=s->offset||value!=s->value)return 0;
 const Ace6GmuBlock *b=&s->image->block[s->block_index];const uint32_t base=Ace6GmuTcmPhysical(b);
 return b->bytes&&b->target<2&&!(at&3)&&at>=base&&at-base<=b->bytes-4&&value==Ace6GmuLe32(s->image->image+b->offset+at-base);
}
static __attribute__((unused)) inline int Ace6GmuStageRun(const Ace6GmuStageOps *o,Ace6GmuStageLease *s,const Ace6GmuImage *g,const uint8_t *data,uint32_t bytes)
{
 if(!o||!o->idle||!o->read||!o->write||!s||!Ace6GmuImageValid(g))return -1;
 uint32_t p=0;if(!__atomic_compare_exchange_n(&s->phase,&p,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
 s->image=g;s->step=1;s->idle_checks++;int rc=-1;
 if(o->idle(o->cookie)!=1||Ace6GmuCheckDdr(g,data,bytes,&s->ddr_checked))goto failed;
 for(unsigned n=0;n<g->count;++n){const Ace6GmuBlock *b=&g->block[n];if(!b->bytes||b->target==2)continue;
  s->block_index=n;s->step=2;s->idle_checks++;if(o->idle(o->cookie)!=1)goto failed;
  for(uint32_t at=0;at<b->bytes;at+=4){uint32_t got=0;s->offset=Ace6GmuTcmPhysical(b)+at;s->value=Ace6GmuLe32(g->image+b->offset+at);s->expected=s->value;s->last_offset=s->offset;s->armed=1;
   if(!Ace6GmuStageWriteAllowed(s,s->offset,s->value)){s->denied++;s->armed=0;goto failed;}
   s->writes++;rc=o->write(o->cookie,s->offset,s->value);s->armed=0;if(rc)goto failed;
   s->reads++;if(o->read(o->cookie,s->offset,&got))goto failed;s->got=got;if(got!=s->expected)goto failed;s->verified++;
   if(s->offset==0x3d74fe0)s->core=got;else if(s->offset==0x3d74fe8)s->pwr=got;else if(s->offset==0x3d74ff0)s->hfi=got;
  }s->blocks++;
 }
 s->step=3;s->idle_checks++;if(o->idle(o->cookie)!=1||Ace6GmuCheckDdr(g,data,bytes,&s->ddr_checked))goto failed;
 s->step=4;s->code=0;__atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return 0;
failed:
 s->armed=0;s->code=1;if(s->writes){s->quarantines++;__atomic_store_n(&s->phase,4,__ATOMIC_RELEASE);}else __atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return -1;
}

/* SPDX-License-Identifier: MIT */

/* GMU view inlined above. */
typedef struct {uint32_t armed,quiesced,changed,padding_checked,before[16],after[16];} Ace6GmuLiveMemory;
static __attribute__((unused)) inline uint32_t Ace6GmuMemoryCrc(const uint8_t *p,uint32_t bytes)
{uint32_t c=UINT32_MAX;for(uint32_t n=0;n<bytes;++n){c^=p[n];for(unsigned b=0;b<8;++b)c=(c>>1)^((c&1)?0xedb88320u:0u);}return ~c;}
static __attribute__((unused)) inline int Ace6GmuHfiInitialize(const Ace6GmuImage *g,uint8_t *data,uint32_t bytes)
{
 uint32_t at=0;if(!data||!Ace6GmuImageValid(g)||bytes!=g->data_bytes||!Ace6GmuOffset(g,0x60008000,16384,&at))return -1;
 uint32_t *h=(uint32_t *)(data+at);if((uintptr_t)h&3)return -1;memset(h,0,16384);
 h[1]=168;h[2]=6;h[3]=12;h[4]=3;h[5]=3;
 for(unsigned n=0;n<3;++n){uint32_t *q=h+6+12*n;
  q[0]=1;q[1]=0x60009000+0x1000*n;q[2]=0xa00|n;q[3]=1024;q[6]=1;q[7]=1;q[8]=1;
 }return 0;
}
static __attribute__((unused)) inline int Ace6GmuPaddingCheck(const Ace6GmuImage *g,const uint8_t *data,uint32_t bytes,uint32_t *checked)
{
 if(!data||!checked||!Ace6GmuImageValid(g)||bytes!=g->data_bytes)return -1;
 const Ace6GmuRegion *r=&g->region[g->regions-1];uint32_t start=r->offset+r->bytes;
 for(uint32_t n=start;n<bytes;++n)if(data[n])return -1;*checked=bytes-start;return 0;
}
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_gmu_memory_boot(unsigned);
const Ace6GmuLiveMemory *hakios_ace6_gpu_gmu_memory_live(void);
#ifdef __cplusplus
}
#endif

/* SPDX-License-Identifier: MIT */
/* ABI inlined above. */
/* GMU view inlined above. */
/* Live memory inlined above. */
/* HFI ABI inlined above. */
#define NATIVE_ADRENO_XNU16K 1
#define HAKIOS_ACE6_GPU_NATIVE_VM 1
#define HAKIOS_ACE6_GPU_NATIVE_CLIENT 1
/* Input: hakios/devices/ace6/gpu/CpMemoryService.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_MEMORY_SERVICE_H
#define ACE6_CP_MEMORY_SERVICE_H
#include <stdint.h>
#include <stddef.h>
/* Input: hakios/devices/ace6/gpu/CoherenceService.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_COHERENCE_SERVICE_H
#define ACE6_COHERENCE_SERVICE_H
#include <stdint.h>
typedef struct {
 uint32_t phase,enabled,operation,code,active,cpu_checked,leaf_phase,leaf_step,leaf_code;
 uint32_t leaf_stores,leaf_cleans,leaf_syncs,leaf_polls,rounds,read_phase,padding_checked;
 uint64_t table_pa,v4_pa,v9_pa,par[16];
 uint32_t leaf_index;
 uint64_t leaf_value;
} Ace6CoherenceReport;
typedef struct {
 void *cookie;int (*ready)(void *);
 int (*read32)(void *,uint32_t,uint32_t *);int (*write32)(void *,uint32_t,uint32_t);
 uint64_t (*now_us)(void *);int (*delay_us)(void *,unsigned);
} Ace6CoherencePlatform;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_coherence_enable(void);
int hakios_ace6_gpu_coherence_enabled(void);
unsigned hakios_ace6_gpu_coherence_active(void);
int hakios_ace6_gpu_coherence_can_return(void);
int hakios_ace6_gpu_coherence_prepare_return(void);
int hakios_ace6_gpu_coherence_sources_check(void);
int hakios_ace6_gpu_coherence_v9_range(uint64_t *);
int hakios_ace6_gpu_coherence_leaf_insert(void);
int hakios_ace6_gpu_coherence_leaf_remove(int);
int hakios_ace6_gpu_coherence_observe_v4(unsigned,unsigned,int);
int hakios_ace6_gpu_coherence_dirty_v9(unsigned);
int hakios_ace6_gpu_coherence_observe_v9(unsigned,unsigned,unsigned,int);
const Ace6CoherenceReport *hakios_ace6_gpu_coherence_report(void);
const Ace6CoherencePlatform *hakios_ace6_gpu_coherence_platform(void);
#ifdef __cplusplus
}
#endif
#endif

typedef struct {
 uint32_t phase,enabled,prepared,published,checked,released,code,active;
 uint32_t bytes,table_bytes,sqe_bytes,aqe_bytes,table_lo,table_hi,data_lo,data_hi;
 uint32_t execution_armed,execution_stopped,immutable_checked,mutable_bytes;
 uint32_t secure_armed,secure_completed;
 uint32_t post_armed,post_committed,post_checked,post_hash,post_retired,post_retire_hash;
 uint32_t memwrite_armed,memwrite_stopped,memwrite_fence,memwrite_scratch,memwrite_rptr,memwrite_shadow,memwrite_bv;
 uint32_t coherence_armed,coherence_retired;
 uint32_t nop_armed,nop_stopped,nop_checked;
} Ace6CpMemoryReport;
/* Private fixed-buffer view; native ABI remains unchanged. Available only
 * while the published backing is pinned; no allocation or mapping occurs. */
typedef struct {uintptr_t ring,memptrs;uint32_t ring_bytes,memptrs_bytes;uintptr_t pwrup;uint32_t pwrup_bytes;uintptr_t scratch;uint32_t scratch_bytes;} Ace6CpSetupView;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_cp_images(const uint8_t **,size_t *,const uint8_t **,size_t *);
int hakios_ace6_gpu_cp_memory_enable(void);
int hakios_ace6_gpu_cp_memory_enabled(void);
unsigned hakios_ace6_gpu_cp_memory_active(void);
int hakios_ace6_gpu_cp_memory_prepare(void *,unsigned);
int hakios_ace6_gpu_cp_memory_publish(void);
int hakios_ace6_gpu_cp_memory_release(int);
int hakios_ace6_gpu_cp_memory_can_return(void);
int hakios_ace6_gpu_cp_memory_prepare_return(void);
const Ace6CpMemoryReport *hakios_ace6_gpu_cp_memory_report(void);
int hakios_ace6_gpu_cp_memory_setup_view(Ace6CpSetupView *);
int hakios_ace6_gpu_cp_memory_execution_begin(void);
int hakios_ace6_gpu_cp_memory_execution_stopped(int,int);
int hakios_ace6_gpu_cp_memory_secure_begin(void);
int hakios_ace6_gpu_cp_memory_secure_stopped(int,int);
int hakios_ace6_gpu_cp_memory_post_begin(int);
int hakios_ace6_gpu_cp_memory_post_commit(const void *,unsigned);
int hakios_ace6_gpu_cp_memory_memwrite_begin(int,int);
int hakios_ace6_gpu_cp_memory_memwrite_stopped(unsigned,unsigned,int,unsigned,unsigned,unsigned,int);
int hakios_ace6_gpu_cp_memory_coherence_begin(void);
int hakios_ace6_gpu_cp_memory_coherence_retired(int);
int hakios_ace6_gpu_cp_memory_coherence_stopped(unsigned,unsigned,int,unsigned,unsigned,unsigned,int);
#ifdef __cplusplus
}
#endif
#endif


static NativeAdrenoMemory a6ct_tables[2],a6ct_data[2];
static unsigned a6ct_held[2],a6ct_published[2];
static const Ace6GmuImage *a6ct_gmu_profile;
static Ace6GmuLiveMemory a6ct_live;
static unsigned a6ct_protocol;
extern "C" int hakios_ace6_gpu_hfi_memory_enable(void){if(hakios_ace6_gpu_smmu_memory_active())return -1;a6ct_protocol=1;return 0;}
extern "C" const Ace6GmuLiveMemory *hakios_ace6_gpu_gmu_memory_live(void){return &a6ct_live;}
extern "C" int hakios_ace6_gpu_gmu_memory_boot(unsigned op)
{
 const Ace6GmuImage *g=a6ct_gmu_profile;auto &d=a6ct_data[1];
 if(!g||!d.backed()||a6ct_held[1]!=3||!a6ct_published[1])return -1;
 auto *p=static_cast<uint8_t *>(d.mapping());if(!p||d.bytes()!=g->data_bytes)return -1;
 if(op==1){if(a6ct_live.armed)return -1;
  if(a6ct_protocol){uint32_t at=0;if(!d.writeCombined()||!Ace6GmuOffset(g,0x60008000,16384,&at)||hakios_ace6_gpu_hfi_initialize(p+at,g->hfi))return -1;}
  else if(Ace6GmuHfiInitialize(g,p,(uint32_t)d.bytes()))return -1;
  for(unsigned n=0;n<g->regions;++n){const Ace6GmuRegion *r=&g->region[n];a6ct_live.before[n]=Ace6GmuMemoryCrc(p+r->offset,r->bytes);}
  a6ct_live.armed=1;return d.publishForDevice(0,d.bytes(),false)?-1:0;
 }
 /* Called only with CM3 reset, GBIF arbiter halt acknowledged, idle TCSs,
  * completed RSCC sleep and GX power-off proof while all backing is pinned. */
 if(op==2){if(!a6ct_live.armed||a6ct_live.quiesced||d.acquireDeviceWrites(0,d.bytes())||
   Ace6GmuPaddingCheck(g,p,(uint32_t)d.bytes(),&a6ct_live.padding_checked))return -1;
  for(unsigned n=0;n<g->regions;++n){const Ace6GmuRegion *r=&g->region[n];a6ct_live.after[n]=Ace6GmuMemoryCrc(p+r->offset,r->bytes);if(a6ct_live.after[n]!=a6ct_live.before[n])a6ct_live.changed|=1u<<n;}
  a6ct_live.quiesced=1;if(a6ct_protocol)hakios_ace6_gpu_hfi_stop();return 0;
 }return -1;
}
extern "C" const Ace6GmuImage *hakios_ace6_gpu_gmu_memory_profile(void){return a6ct_gmu_profile;}
extern "C" int hakios_ace6_gpu_gmu_memory_enable(void)
{
 const Ace6GmuImage *g=nullptr;if(hakios_ace6_gpu_smmu_memory_active()||hakios_ace6_gpu_gmu_image(&g)||!Ace6GmuImageValid(g))return -1;a6ct_gmu_profile=g;return 0;
}
static uint8_t a6ct_pattern(unsigned n,unsigned at){return (uint8_t)(0x82u+17*n+at*13u+(at>>8));}
extern "C" unsigned hakios_ace6_gpu_smmu_memory_active(void)
{return hakios_ace6_gpu_cp_memory_active()+(unsigned)a6ct_tables[0].backed()+(unsigned)a6ct_tables[1].backed()+(unsigned)a6ct_data[0].backed()+(unsigned)a6ct_data[1].backed();}
extern "C" int hakios_ace6_gpu_smmu_memory_prepare(unsigned n,unsigned bits,Ace6SmmuBacking *out)
{
 if(n==0&&hakios_ace6_gpu_cp_memory_enabled())return hakios_ace6_gpu_cp_memory_prepare(out,bits);
 if(n>1||!out||PAGE_SIZE!=16384||a6ct_tables[n].backed()||a6ct_data[n].backed())return -1;
 auto &t=a6ct_tables[n];auto &d=a6ct_data[n];
 const Ace6GmuImage *g=n?a6ct_gmu_profile:nullptr;const uint32_t tb=g?g->table_bytes:16384,db=g?g->data_bytes:16384;
 IOReturn rc=t.allocate(tb,bits,true,tb);if(rc)return -1;
 rc=d.allocate(db,bits,true,db);
 if(rc){(void)t.release();return -1;}
 if(!t.mapping()||!d.mapping()||t.spanCount()!=1||d.spanCount()!=1||t.backingBytes()!=tb||d.backingBytes()!=db||
    t.spans()[0].bytes!=tb||d.spans()[0].bytes!=db||((t.spans()[0].physical|d.spans()[0].physical)&16383)){
  (void)d.release();(void)t.release();return -1;
 }
 auto *p=static_cast<uint8_t *>(d.mapping());
 if(g){uint32_t copied=0;if(Ace6GmuFillDdr(g,p,db,&copied)){(void)d.release();(void)t.release();return -1;}}
 else for(unsigned at=0;at<db;++at)p[at]=a6ct_pattern(n,at);
 if(g&&a6ct_protocol&&d.makeWriteCombined()){(void)d.release();(void)t.release();return -1;}
 *out={reinterpret_cast<uintptr_t>(t.mapping()),reinterpret_cast<uintptr_t>(d.mapping()),t.spans()[0].physical,d.spans()[0].physical,tb,db};return 0;
}
extern "C" int hakios_ace6_gpu_smmu_memory_publish(unsigned n)
{
 if(n==0&&hakios_ace6_gpu_cp_memory_enabled())return hakios_ace6_gpu_cp_memory_publish();
 if(n>1||a6ct_held[n]||!a6ct_tables[n].backed()||!a6ct_data[n].backed())return -1;
 auto &t=a6ct_tables[n];auto &d=a6ct_data[n];
 if(t.publishForDevice(0,t.bytes(),false)||d.publishForDevice(0,d.bytes(),false))return -1;
 if(t.holdForDevice())return -1;a6ct_held[n]=1;
 if(d.holdForDevice())return -1;a6ct_held[n]|=2;a6ct_published[n]=1;return 0;
}
extern "C" int hakios_ace6_gpu_smmu_memory_release(unsigned n)
{
 if(n==0&&hakios_ace6_gpu_cp_memory_enabled())return hakios_ace6_gpu_cp_memory_release(!a6ct_live.armed||a6ct_live.quiesced);
 if(n>1)return -1;auto &t=a6ct_tables[n];auto &d=a6ct_data[n];
 if(d.backed()){
  if(a6ct_published[n]&&d.acquireDeviceWrites(0,d.bytes()))return -1;
  const auto *p=static_cast<const uint8_t *>(d.mapping());
  if(n&&a6ct_gmu_profile){uint32_t checked=0;
   if(a6ct_live.armed){if(!a6ct_live.quiesced||Ace6GmuPaddingCheck(a6ct_gmu_profile,p,(uint32_t)d.bytes(),&checked))return -1;}
   else if(Ace6GmuCheckDdr(a6ct_gmu_profile,p,(uint32_t)d.bytes(),&checked))return -1;
  }
  else for(unsigned at=0;at<d.bytes();++at)if(p[at]!=a6ct_pattern(n,at))return -1;
 }
 if((a6ct_held[n]&2)&&d.retireAfterQuiescence())return -1;a6ct_held[n]&=~2u;
 if((a6ct_held[n]&1)&&t.retireAfterQuiescence())return -1;a6ct_held[n]&=~1u;
 if(d.release()||t.release())return -1;a6ct_published[n]=0;return 0;
}

#define NATIVE_ADRENO_XNU16K 1
#define HAKIOS_ACE6_GPU_NATIVE_VM 1
#define HAKIOS_ACE6_GPU_NATIVE_CLIENT 1
/* Input: hakios/devices/ace6/gpu/XnuZapService.cpp.inc */
/* SPDX-License-Identifier: MIT */
/* Input: hakios/devices/ace6/gpu/ZapSession.h */
/* SPDX-License-Identifier: MIT */
/* Input: hakios/devices/ace6/gpu/ZapMetadata.h */
/* SPDX-License-Identifier: MIT */
/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoMemory.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_MEMORY_H
#define NATIVE_ADRENO_MEMORY_H
#include <IOKit/IOTypes.h>
#include <stddef.h>
#include <stdint.h>
class IOBufferMemoryDescriptor;
class IOMemoryDescriptor;
struct NativeAdrenoPhysicalSpan {uint64_t offset,physical,bytes;};
struct NativeAdrenoCpuState {
    uint64_t tcr,ttbr0,ttbr1,sctlr;
    uint64_t kernel_page_bytes,kernel_map_page_bytes;
};
IOReturn NativeAdrenoQueryCpu4K(NativeAdrenoCpuState *);
enum NativeAdrenoCacheOperation {NativeAdrenoClean,NativeAdrenoCleanInvalidate,NativeAdrenoInvalidate};
IOReturn NativeAdrenoMaintainOwnedPages(void *,size_t,NativeAdrenoCacheOperation);
/* dsb ishst: orders stores to cacheable page-table memory before a coherent table walker reads them (ARCHITECTURE 4.6.1, M10:
 * once V4 proved the walk coherent, a changed table page takes this instead of a clean to PoC). */
static __attribute__((unused)) inline void NativeAdrenoStoreBarrier(void)
{
#if defined(__aarch64__)
    __asm__ volatile("dsb ishst" ::: "memory");
#else
    __atomic_thread_fence(__ATOMIC_RELEASE);
#endif
}
/* The same over whole physical pages of DRAM, through the kernel's physical aperture: data cache lines are physically tagged, so this
 * reaches lines another task's mapping left (an imported IOSurface). Apple's sys_dcache_flush is only a DSB, so user space cannot. */
IOReturn NativeAdrenoMaintainPhysicalPages(uint64_t physical,size_t bytes,NativeAdrenoCacheOperation);
/* NativeAdrenoMaintainOwnedPages' loop (pagani-gpu-kopt bit 3; upstream Adreno740 2c3df1e): whole pages in runs of at most run_bytes (a
 * multiple of 4096), each with the CPU pinned, its own line size and a barrier on either side, the closing one on the core that
 * issued the run completing it. Between two runs the thread may be preempted or migrate: the next run is whole on its own core.
 * Ops: pin(), unpin(), lineBytes(), barrier(), maintain(address). A line size above a page is refused with the CPU unpinned. */
enum : size_t {NativeAdrenoMaintainRunBytes=size_t(64)*4096};
template<class Ops>
static __attribute__((unused)) inline IOReturn NativeAdrenoMaintainRuns(uintptr_t address,size_t bytes,size_t run_bytes,Ops &ops)
{
    const uintptr_t end=address+bytes;
    while(address<end) {
        ops.pin();
        const size_t line=ops.lineBytes();
        if(line>4096) {ops.unpin();return kIOReturnUnsupported;}
        const uintptr_t stop=size_t(end-address)>run_bytes?address+run_bytes:end;
        ops.barrier();
        for(;address<stop;address+=line)ops.maintain(address);
        ops.barrier();
        ops.unpin();
    }
    return kIOReturnSuccess;
}
/* Every CPU mapping of the spans' pages becomes write-combined (true) or takes the default cacheable attribute again (false). */
IOReturn NativeAdrenoSetPagesCacheMode(const NativeAdrenoPhysicalSpan *,size_t count,bool write_combined);
/* int-100 found a write-combined BO's page back at the default (cacheable) attribute with dirty IB lines: XNU's view machinery sets a page's
 * attribute when it populates or tears down a device-pager view. Every page of the spans no longer write-combined is made so again (the pmap
 * then rewrites every mapping it tracks and writes the page's cache lines back); *reset counts them. */
IOReturn NativeAdrenoReassertWriteCombined(const NativeAdrenoPhysicalSpan *,size_t count,uint32_t *reset);

/* Native XNU backing store, not a Metal device or user ABI. No IOMMU mapper,
 * Linux fd/ioctl, hardware address, guessed PA or implicit destructor cleanup.
 * Driver owns this object until release() succeeds; do not destroy/copy it
 * with outstanding memory. Serialize every call under the queue/resource gate.
 * Every published mapping/job must hold a device reference BEFORE publication,
 * and retire it only after actual DMA quiescence and completed native TLB unmap.
 * References are lifetime accounting, never fences or proof of quiescence. */
class NativeAdrenoMemory final {
    IOBufferMemoryDescriptor *descriptor_=nullptr;
    IOMemoryDescriptor *imported_=nullptr;
    bool read_only_=false,device_=false,live_import_=false;
    void *mapping_=nullptr;
    NativeAdrenoPhysicalSpan *spans_=nullptr;
    size_t bytes_=0,span_count_=0,span_capacity_=0;
    uint32_t device_references_=0;
    bool prepared_=false,quarantined_=false,write_combined_=false,pooled_=false;
    bool unzeroed_=false;   /* from the pool, still holding what its last owner left: no device reference until finishPooled succeeded */
    size_t pool_offset_=0;
    /* Exclusive native-page backing for a logical 4 KiB-granular BO. */
    NativeAdrenoPhysicalSpan *cpu_spans_=nullptr;
    size_t cpu_span_count_=0,cpu_span_capacity_=0,backing_bytes_=0;
    IOReturn maintainImported(size_t offset,size_t bytes,NativeAdrenoCacheOperation);
    IOReturn takePooled(size_t bytes,uint64_t limit);
public:
    NativeAdrenoMemory()=default;
    ~NativeAdrenoMemory()=default;
    NativeAdrenoMemory(const NativeAdrenoMemory &)=delete;
    NativeAdrenoMemory &operator=(const NativeAdrenoMemory &)=delete;
    /* Explicit driver budget; bounded to 256MiB per backing object for now.
     * Error may retain quarantined allocation state if complete() fails.
     * Caller always keeps this object and checks quarantined(), even on error.
     * CPU native4K state and kernel page ABI are checked before allocation.
     * prepare(), raw unmapped physical segments, span/PA bounds and optional
     * physical contiguity are verified before zeroing/PoC publication. */
    /* `pooled`: take the bytes from the BO pool when one is reserved and has room. Only user BOs do: the pool is write-combined for
     * the CPU (writeCombinePool), and the kernel's own objects (SMMU tables, ring, fence and firmware pages) are walked or read by the
     * CPU through their cacheable mapping (int-153: page tables from the write-combined pool made each map's table update 2.6x slower). */
    IOReturn allocate(size_t bytes,unsigned output_bits,bool contiguous,size_t byte_budget,bool pooled=false);
    /* allocate()'s pool step alone: the bytes from the BO pool, or kIOReturnNoResources without a pool or room in it (nothing else
     * is tried). The pool's free list and figures are shared: the caller holds the Memory lock (NativeAdrenoSubmitLockMemory). A BO
     * outside the pool (allocate with pooled false: the contiguous attempt, the scattered pages, makeWriteCombined, release) touches
     * nothing shared but atomic figures, so the user-client cores allocate and release it without that lock (int-152: 3 ms a BO,
     * 90-130 ms a surface-sized one, of page attribute changes). The BO is not zeroed yet: finishPooled does that. */
    IOReturn allocatePooled(size_t bytes,unsigned output_bits);
    /* allocatePooled's zero fill (allocate(..., pooled=true) calls it itself): the pages are this object's alone, so it needs no lock
     * and the caller drops the Memory lock first (pagani-gpu-kopt bit 0): every process's BoAlloc, BoImport and BoFree waited for the
     * write-combined zeros of the largest BO anyone asked for. Until it succeeded holdForDevice refuses, so a BO whose fill was forgotten
     * or failed cannot reach the GPU. That gate is the device's alone: a client's CPU view does not look at it, a client is kept out
     * by the user client publishing the BO only after this succeeded. On a failure the caller releases the object (under the Memory
     * lock, as ever for a pooled BO). Nothing to do for any other object, or twice. */
    IOReturn finishPooled();
    /* One physically contiguous block taken from the VM early (while memory is not yet fragmented) and cut into BOs afterwards: a BO from it is
     * one span of the GPU's table instead of one per scattered page (int-137: 59474 spans for 332 MiB, the 65536 span capacity ran out,
     * BoMap failed, the translator answered out of device memory and the compositor fell back to the CPU; each map also walked every span, 167 ms).
     * allocate(..., pooled=true) uses the pool when one is reserved and has room, else the scattered path. Only the board calls this.
     * Best fit over free extents kept sorted and merged; the extent table never overflows (a BO comes from the pool only while fewer
     * than 16383 pooled BOs are alive, and those leave at most one gap more than their number), so every release returns its pages:
     * native_adreno_pool_shape counts the extents, the pooled BOs alive and the allocations the bound sent elsewhere. */
    static IOReturn reservePool(unsigned output_bits,size_t bytes);
    /* ARCHITECTURE 3.4 S3: the pool of pagani-gpu-pool (512 MiB) while memory is still unfragmented, halved until a reservation
     * succeeds, never below min_mib; *reserved_mib is what was reserved (0: none, not an error). With write_combined the pool's
     * pages become write-combined once (writeCombinePool). A pool already reserved is kept and reported. */
    static IOReturn reservePoolBestEffort(unsigned output_bits,uint32_t mib,uint32_t min_mib,bool write_combined,
        uint32_t *reserved_mib);
    static size_t poolBytes();
    /* Pool bytes not handed out (0 without a pool). Read under the Memory lock by an allocation that must leave part of the pool to the
     * render server (NativeAdrenoUserClient::setReserve). */
    static size_t poolFreeBytes();
    static size_t poolAllocationBytes(size_t logical);
    /* The pool's first physical byte (0 without a pool): its pages belong to pooled BOs alone. */
    static uint64_t poolPhysical();
    /* The status page's MEM row (ARCHITECTURE 8.4): pool MiB, pool MiB in use, live imports (task and device). */
    static void usage(uint32_t *pool_mib,uint32_t *used_mib,uint32_t *imports);
    /* The whole pool write-combined once, for good: a pooled BO then takes no page-attribute change on allocation or release.
     * Board only, after reservePool, when user BOs are write-combined. */
    static IOReturn writeCombinePool();
    /* pagani-gpu-kopt (NativeAdrenoKopt.h): S0 stores the accepted bits, before anything reads them. */
    static void setKopt(uint32_t bits);
    /* Pins bytes at address in task (a user task's own pages) instead of allocating; prepare() wires them until release().
     * There is no kernel mapping: the owner keeps its CPU mapping and does its own cache maintenance around GPU use, so
     * publishForDevice/acquireDeviceWrites have nothing to do for this object. Spans and PA bounds are checked as for allocate. */
    IOReturn importTask(void *task,uint64_t address,size_t bytes,unsigned output_bits,size_t byte_budget);
    /* M9 (ARCHITECTURE 4.14.1, IMPLEMENTATION_PLAN M9): the scanout buffer of the display hand-off as a BO, from the physical
     * segments of the presenter's IODeviceMemory at [offset, offset + bytes) (page aligned). Device memory is not wired and has no
     * kernel mapping here; the descriptor is not retained (the presenter's scanout memory lives for the boot) and must outlive the
     * BO. The GPU maps it non-cacheable for writing (NativeAdrenoVm::attributes); no CPU cache maintenance applies to it. */
    IOReturn importDevice(IOMemoryDescriptor *scanout,uint64_t offset,size_t bytes);
    bool imported() const {return imported_!=nullptr;}
    bool scanout() const {return device_;}
    bool pooled() const {return pooled_;}
    /* An import of memory the owner maps read-only (the kernel could pin it for reading only): the GPU may read it, never write it. */
    bool readOnly() const {return read_only_;}
    /* After allocate(), before any device or client mapping: cleans and invalidates the pages and makes every CPU mapping of them
     * write-combined, so publishForDevice/acquireDeviceWrites have nothing left to do. release() restores the default attribute. */
    IOReturn makeWriteCombined();
    bool writeCombined() const {return write_combined_;}
    /* NativeAdrenoReassertWriteCombined over this object's pages; nothing for an object that is not write-combined, nor for one from the
     * BO pool: XNU set scattered BOs' pages back to the default attribute (int-160: 123847 pages), never a pool page (int-161: none in
     * 1280 submissions, while walking the pool's pages took 0.65 ms of each). The submissions' line audit still covers every object. */
    IOReturn reassertWriteCombined(uint32_t *reset) const
    {return write_combined_ && span_count_ && !pooled_?NativeAdrenoReassertWriteCombined(cpu_spans_?cpu_spans_:spans_,cpu_spans_?cpu_span_count_:span_count_,reset):kIOReturnSuccess;}
    bool backed() const {return descriptor_ || imported_ || pooled_ || device_;}
    /* Refuses device references/quarantine; only clears ownership after real
     * descriptor complete() succeeds. No automatic reset or resource recycling. */
    IOReturn release();
    IOReturn holdForDevice();
    IOReturn retireAfterQuiescence();
    void quarantine() {quarantined_=true;}
    /* Requires real CPU/device exclusion and retained ownership. Before GPU
     * writes, clean+invalidate; after genuine completion, invalidate only.
     * CPU must not dirty these pages while the device owns access. */
    /* A write-combined object is skipped unless include_write_combined: then its pages are maintained through the physical aperture,
     * for a client whose view turned out to be cacheable after all (NativeAdrenoVm::distrustWriteCombined). */
    IOReturn publishForDevice(size_t offset,size_t bytes,bool device_writes,bool include_write_combined=false);
    IOReturn acquireDeviceWrites(size_t offset,size_t bytes);
    bool quarantined() const {return quarantined_;}
    uint32_t deviceReferences() const {return device_references_;}
    size_t bytes() const {return bytes_;}
    size_t backingBytes() const {return backing_bytes_?backing_bytes_:bytes_;}
    size_t spanCount() const {return span_count_;}
    const NativeAdrenoPhysicalSpan *spans() const {return spans_;}
    /* CPU mapping descriptors cover whole native pages; GPU spans keep 4 KiB granularity. */
    size_t cpuSpanCount() const {return cpu_span_count_?cpu_span_count_:span_count_;}
    const NativeAdrenoPhysicalSpan *cpuSpans() const {return cpu_spans_?cpu_spans_:spans_;}
    size_t cpuViewBytes() const {return backingBytes();}
    void *mapping() const {return mapping_;}
    /* Borrowed descriptor, never release independently or expose table pools
     * through clientMemoryForType. Sharing requires a separate owner/task ABI. */
    IOBufferMemoryDescriptor *descriptor() const {return descriptor_;}
};
#endif

/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoFirmware.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_FIRMWARE_H
#define NATIVE_ADRENO_FIRMWARE_H
#include <IOKit/IOTypes.h>
#include <stddef.h>
#include <stdint.h>
struct NativeAdrenoFirmwareRules {
    uint64_t bytes;
    uint8_t sha256[32];
};
struct NativeAdrenoFirmwareView {
    const uint8_t *bytes;
    size_t length;
    uint8_t sha256[32];
};
/* The four gen80000 images of this phone (ARCHITECTURE 4.7.1, 4.9, 4.11), in Adreno830Board order. */
enum NativeAdrenoFirmwareImage : unsigned {
    NativeAdrenoFirmwareGmu,   /* gen80000_gmu.bin  88896 bytes, GMU blocks (A830GmuFirmware) */
    NativeAdrenoFirmwareSqe,   /* gen80000_sqe.fw  111892 bytes, copied from offset 4 to GPU VA 0x100000 */
    NativeAdrenoFirmwareAqe,   /* gen80000_aqe.fw   25340 bytes, copied from offset 4 to GPU VA 0x180000 */
    NativeAdrenoFirmwareZap,   /* gen80000_zap.mbn  12088 bytes, MDT for PAS 13 (A830Zap) */
    NativeAdrenoFirmwareCount
};
/* The pins: exact length and sha256 of each image as shipped on PKX110 (the same values as the device repository's
 * scripts/data/sm8750-gpu-inputs.json). header_bytes is what the CP loader skips (adreno_fw_create_bo copies size-4). */
struct NativeAdrenoFirmwarePin {
    const char *name;
    uint64_t bytes;
    uint8_t sha256[32];
    uint32_t header_bytes;
};
/* Validated view of an in-image firmware blob. The exact byte count is checked before any hashing, then SHA-256 must match.
 * Refusal never returns a view and never copies the image; the caller keeps ownership and lifetime. This proves the bytes
 * handed to a loader are the pinned ones; it does not prove the payload is loadable. */
class NativeAdrenoFirmware final {
    NativeAdrenoFirmware()=delete;
public:
    static IOReturn validate(const uint8_t *image,uint64_t length,
        const NativeAdrenoFirmwareRules *rules,NativeAdrenoFirmwareView *view);
    /* The driver's pin of one image; null for an index out of range. */
    static const NativeAdrenoFirmwarePin *pin(unsigned image);
    /* The pin as validation rules (kIOReturnBadArgument for an unknown image). */
    static IOReturn pinnedRules(unsigned image,NativeAdrenoFirmwareRules *rules);
    /* validate() against the driver's own pin of that image. */
    static IOReturn validatePinned(unsigned image,const uint8_t *bytes,uint64_t length,NativeAdrenoFirmwareView *view);
    /* True when board rules (length and sha256 the board was generated with) equal the driver's pin of that image: a board
     * built for other firmware is refused in S0 before any image is used. */
    static bool matchesPin(unsigned image,const NativeAdrenoFirmwareRules &rules);
};
#endif

/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/A830Zap.h */
/* SPDX-License-Identifier: MIT */
#ifndef A830_ZAP_H
#define A830_ZAP_H
#include <IOKit/IOTypes.h>
#include <stddef.h>
#include <stdint.h>
#include "Sm8750Scm.h"

/* The ZAP shader of S7 (ARCHITECTURE 4.11, PLAN M5) and its resume (4.13.4, 4.17 P1; PLAN M10, M13).
 *
 * The CP comes out of reset in secure mode; it may leave it (CP_SET_SECURE_MODE 0) only once TrustZone has authenticated
 * the signed ZAP shader through the peripheral authentication service, PAS id 13. RBBM_SECVID_TRUST_CNTL is never
 * written: with a ZAP present it is secure-only and a write is an XPU violation. Once per boot, as Linux
 * (a6xx_zap_shader_init "loaded", qcom_mdt_load, zap_shader_load_mdt) and KGSL (adreno_zap_shader_load, zap_loaded):
 *   1  parse gen80000_zap.mbn as a Qualcomm MDT/ELF32 image: exactly one loadable PT_LOAD segment, the hash segment
 *      (p_flags type 2), the lowest load address 4 KiB aligned, the load span within the reserved region, the
 *      metadata (ELF header part + hash segment) at most one 4 KiB page;
 *   2  metadata = file[0, phdr[0].p_filesz) + the hash segment (0x94 + 0xF38 = 0xFCC bytes for PKX110's file), written
 *      through a write-combined CPU mapping into one physically contiguous, 4 KiB aligned page (TZ puts an XPU over it
 *      during the calls: no dirty CPU line may reach it later), then dsb sy;
 *   3  PAS_INIT_IMAGE(13, metadata PA)
 *   4  PAS_MEM_SETUP(13, 0x9B09A000, span) when the loadable segment is relocatable (QCOM_MDT_RELOCATABLE);
 *   5  write-combined CPU mapping of the region, the loadable segment copied to region + (p_paddr - lowest p_paddr)
 *      (not relocatable: p_paddr - region), the rest of the span zeroed, dsb sy;
 *   6  PAS_AUTH_AND_RESET(13); the region's CPU mapping is removed right after it returns (on success the region now
 *      belongs to TZ; on failure no later step needs it and TZ may already protect it);
 *   7  the metadata page is freed once AUTH_AND_RESET succeeded; when any PAS call failed it stays allocated until the
 *      next cold boot (TZ may still hold its XPU), and no further load is attempted this boot.
 * Steps 8-12 belong to A830Cp and the orchestrator (CP_SET_SECURE_MODE 0 and idle, RB_GC_GMEM_PROTECT, pwrup list,
 * HWCG, OOB_GPU clear); the status step numbers of S7 follow 4.11 throughout (ARCHITECTURE 8.3).
 * SMC calls go through Sm8750Scm (INTERRUPTED resumes, WAITQ sleep/wake through INTID 994 or 1 ms GET_WQ_CTX polls,
 * EBUSY 20 x 30 ms, 1 s per call); a PAS call succeeds only with x0 == 0 && x1[31:0] == 0. No memory assignment
 * (hyp_assign) is made: under Gunyah the hypervisor itself creates the SHM bridges of a PIL call issued at EL1
 * (Linux qcom_scm_pas_init_image and qcom_scm_pas_prepare_and_auth_reset), and the zap path of Linux and KGSL assigns
 * nothing.
 *
 * After the first load the ZAP stays resident: a GPU recovery (CX kept, 4.13.4) and, by default, a slumber wake only send
 * CP_SET_SECURE_MODE 0 again (KGSL gen8 never reloads; Linux a6xx+ loads once). A830ZapResumeRemoteState adds
 * SET_REMOTE_STATE(0, 13) (Linux a5xx_zap_shader_resume) for a wake after a power collapse that lost the ZAP's state,
 * the alternative ARCHITECTURE 4.17 P1 allows. */

enum : uint32_t {
    A830ZapPasId=13,                    /* GPU_PAS_ID */
    A830ZapRegionPhys=0x9B09A000,       /* DT reserved-memory gpu-microcode@9b09a000, no-map (board->zap) */
    A830ZapRegionBytes=0x2000,
    A830ZapMetadataMax=0x1000,          /* one 4 KiB page */
    A830ZapPageBytes=0x1000,
    A830ZapMaxProgramHeaders=64,
    A830ZapMdtTypeMask=7u<<24,          /* QCOM_MDT_TYPE_MASK in p_flags */
    A830ZapMdtTypeHash=2u<<24,          /* QCOM_MDT_TYPE_HASH */
    A830ZapMdtRelocatable=1u<<27,       /* QCOM_MDT_RELOCATABLE */
};

/* S7 step numbers (ARCHITECTURE 4.11 and 8.3); 13 is the resume of 4.17 P1. */
enum A830ZapStep : uint16_t {
    A830ZapStepNone,
    A830ZapStepParse=1,A830ZapStepMetadata=2,A830ZapStepInitImage=3,A830ZapStepMemSetup=4,A830ZapStepLoad=5,
    A830ZapStepAuthReset=6,A830ZapStepRelease=7,
    A830ZapStepSecureMode=8,A830ZapStepGmemProtect=9,A830ZapStepPwrup=10,A830ZapStepHwcg=11,A830ZapStepOobClear=12,
    A830ZapStepRemoteState=13,
};

/* Why parseMdt refused an image (A830ZapImage::error, A830ZapReport::error). */
enum A830ZapError : uint16_t {
    A830ZapErrorNone,
    A830ZapErrorShort,          /* smaller than an ELF32 header */
    A830ZapErrorIdent,          /* not "\177ELF", ELFCLASS32, ELFDATA2LSB, EV_CURRENT */
    A830ZapErrorHeaders,        /* e_phentsize != 32, too many headers, or a header table outside the file */
    A830ZapErrorFirstHeader,    /* fewer than two program headers, or the first one is PT_LOAD */
    A830ZapErrorHash,           /* no hash segment after the first program header */
    A830ZapErrorMetadata,       /* ELF header part or hash segment outside the file, or metadata above 4 KiB */
    A830ZapErrorLoad,           /* not exactly one loadable PT_LOAD segment */
    A830ZapErrorSegment,        /* p_filesz > p_memsz, or the segment's file part outside the file */
    A830ZapErrorAlignment,      /* lowest load address not 4 KiB aligned */
    A830ZapErrorSpan,           /* the segments do not fit the reserved region */
};

/* A loadable segment (mdt_phdr_loadable: PT_LOAD, not the hash type, p_memsz != 0). */
struct A830ZapSegment {uint32_t index,offset,paddr,filesz,memsz,flags;};

/* What parseMdt found; the bytes stay owned by the caller (the embedded firmware image). */
struct A830ZapImage {
    const uint8_t *bytes;
    size_t length;
    uint32_t entry,phnum;
    uint32_t header_bytes;      /* phdr[0].p_filesz: the ELF header part of the metadata (0x94) */
    uint32_t hash_index,hash_offset,hash_bytes;   /* first program header with the hash type (2, 0x2000, 0xF38) */
    A830ZapSegment load;        /* the loadable segment (1, 0x1000, 0x1000, 0x3B4, 0x3B4, 0x08000007) */
    uint32_t loads;             /* loadable segments seen */
    uint64_t min_paddr,max_paddr;   /* lowest p_paddr; highest end rounded up to 4 KiB (qcom_mdt_get_size) */
    uint32_t span;              /* max_paddr - min_paddr: the PAS_MEM_SETUP size (0x1000) */
    uint32_t metadata_bytes;    /* header_bytes + hash_bytes (0xFCC) */
    bool relocatable;           /* QCOM_MDT_RELOCATABLE on a loadable segment */
    uint16_t error;             /* A830ZapError */
};

/* How resume() brings the ZAP back after the first load. */
enum A830ZapResume : uint32_t {
    A830ZapResumeSecureMode,    /* default: nothing through TZ, the CP only leaves secure mode again (KGSL gen8) */
    A830ZapResumeRemoteState,   /* SET_REMOTE_STATE(0, 13) first, for a wake after the ZAP's state was lost */
};

/* Memory the sequence needs. The kernel binding (A830ZapKernelMemory) uses one write-combined page of
 * NativeAdrenoMemory and a write-combined IOMemoryDescriptor mapping of the region; host tests use a model. */
struct A830ZapMemoryOps {
    void *cookie;
    /* bytes (<= one page) of physically contiguous, 4 KiB aligned memory, CPU mapped write-combined: *cpu, *phys and a
     * handle for metadataFree. */
    IOReturn (*metadataAlloc)(void *cookie,size_t bytes,void **cpu,uint64_t *phys,void **handle);
    void (*metadataFree)(void *cookie,void *handle);
    /* A write-combined CPU mapping of [phys, phys + bytes) of the reserved region, and its removal. */
    IOReturn (*regionMap)(void *cookie,uint64_t phys,uint64_t bytes,void **cpu,void **handle);
    void (*regionUnmap)(void *cookie,void *handle);
    void (*barrier)(void *cookie);       /* dsb sy: the CPU's stores have reached memory */
};

/* Result of the last load() or resume(), kept for the status block and the diagnostic page
 * ("ZAP x0 <x0> x1 <x1> step <n> wq <n>", ARCHITECTURE 8.4). */
struct A830ZapReport {
    uint16_t step;              /* A830ZapStep reached; on failure the step that failed */
    uint16_t error;             /* A830ZapError of a refused image */
    int32_t scm;                /* Sm8750ScmStatus of the deciding call (the failing one, else the last) */
    uint32_t fid;               /* its function id */
    int64_t x0;                 /* its final x0 */
    uint64_t x1;                /* its final x1 */
    uint32_t smcs;              /* SMC instructions of the PAS calls: INTERRUPTED resumes, WAITQ resumes, GET_WQ_CTX polls */
    uint32_t waitq,interrupted,busy;
    uint32_t elapsed_us;        /* the PAS calls together */
    uint64_t metadata_phys;
    uint32_t metadata_bytes;
    uint32_t span;
    uint32_t loads;             /* 1 once the ZAP is authenticated */
    uint32_t resumes,resume_failures;   /* SET_REMOTE_STATE resumes */
    bool metadata_held;         /* a PAS call failed: the metadata page stays allocated until the next cold boot */
};

/* What the orchestrator's failure record gets (Adreno830Start Failure, ARCHITECTURE 8.3): reason A830ReasonFirmware for
 * a refused image (reg = A830ZapError, value = file length), A830ReasonNoMemory for the metadata page or the region
 * mapping (reg = bytes or region PA), A830ReasonSmc for a PAS call (reg = function id, value = x0, or x1 when x0 == 0),
 * A830ReasonUnexpectedState for a resume without a loaded ZAP or a load after a failed one. */
struct A830ZapFailure {uint16_t step,reason;uint64_t reg,value,expect;};

/* The S7 words of adreno830_status (ARCHITECTURE 8.4 S6/S7 page, third row; A830Cp keeps aux[0..3] for the CP rows):
 *   aux[A830ZapAuxX0]   = x0 of the deciding SMC
 *   aux[A830ZapAuxWord] = x1[31:0] | step << 32 | min(waitq, 255) << 40 | min(smcs, 0xffff) << 48 */
enum : unsigned {A830ZapAuxX0=4,A830ZapAuxWord=5};

class A830Zap {
public:
    /* Step 1 (pure): ELF32/MDT checks of ARCHITECTURE 4.11 and Linux mdt_header_valid, qcom_mdt_read_metadata,
     * qcom_mdt_get_size. kIOReturnBadArgument with out->error set when the image is refused. */
    static IOReturn parseMdt(const uint8_t *image,size_t length,A830ZapImage *out);
    /* Step 2 (pure): the metadata bytes into out[0, *bytes); the rest of capacity is zeroed. */
    static IOReturn buildMetadata(const A830ZapImage &image,uint8_t *out,size_t capacity,size_t *bytes);
    /* Step 5 (pure apart from the stores): the loadable segment into a CPU mapping of [region_phys, + region_bytes),
     * relocated as qcom_mdt_load_no_init does, then zeros over the rest of the span. */
    static IOReturn loadSegments(const A830ZapImage &image,volatile uint8_t *region,uint64_t region_phys,uint64_t region_bytes);

    /* scm: the boot's SCM instance (S2 attached its wait-queue interrupt when it could). */
    IOReturn init(Sm8750Scm *scm,const A830ZapMemoryOps *memory);
    /* Steps 1-7 once per boot; a second call after success returns success without SMCs, after a failed PAS call
     * kIOReturnNotReady. region/bytes: board->zap (0x9B09A000, 0x2000). Writes the S7 step and status words. */
    IOReturn load(const uint8_t *image,size_t length,uint64_t region,uint64_t bytes);
    /* Steps 2-7 for a parsed image; out[0..2] get INIT_IMAGE, MEM_SETUP (fid 0 when not issued) and AUTH_AND_RESET. */
    IOReturn authenticate(const A830ZapImage &image,uint64_t region,uint64_t bytes,Sm8750SmcResult out[3]);
    /* After the first load, before CP_SET_SECURE_MODE 0 of a recovery or a slumber wake: kIOReturnNotReady without a
     * loaded ZAP; A830ZapResumeSecureMode issues nothing; A830ZapResumeRemoteState issues SET_REMOTE_STATE(0, 13). */
    IOReturn resume(A830ZapResume mode);

    bool loaded() const {return loaded_;}
    const A830ZapReport &report() const {return report_;}
    void failure(A830ZapFailure *out) const;
    /* The step and the aux words above into adreno830_status (load() does it itself; a recovery may call it). */
    void noteStatus() const;

private:
    Sm8750Scm *scm_=nullptr;
    const A830ZapMemoryOps *memory_=nullptr;
    void *metadata_handle_=nullptr;
    A830ZapReport report_={};
    uint64_t failed_reg_=0,failed_value_=0;
    uint16_t failed_reason_=0;
    bool loaded_=false,poisoned_=false;
    void fail(uint16_t step,uint16_t reason,uint64_t reg,uint64_t value);
    void account(const Sm8750SmcResult &result);
    IOReturn smcFailed(uint16_t step,int status,const Sm8750SmcResult &result);
};

/* Kernel binding (not built for host tests): one page of NativeAdrenoMemory made write-combined (cleaned and invalidated
 * first, then every CPU mapping of it WC; 40-bit output, XNU's DRAM starts at 0x9_8000_0000) for the metadata, freed with
 * NativeAdrenoMemory::release (the default attribute comes back); a physical IOMemoryDescriptor of the region mapped
 * kIOMapWriteCombineCache into the kernel task, released on unmap; dsb sy as the barrier. The SCM instance and its
 * kernel services (SMC #0, mutex, sleep, wait-queue interrupt) are the orchestrator's (S2). */
extern "C" const A830ZapMemoryOps *A830ZapKernelMemory(void);
#endif

/* Input: hakios/devices/ace6/gpu/generated/Ace6GpuFirmwarePins.h */
// SPDX-License-Identifier: MIT
// Hashes only; vendor firmware stays outside the source repository.
#define ACE6_GPU_FW_GMU_BYTES 88896ULL
#define ACE6_GPU_FW_GMU_SHA256 {0x1a, 0xd8, 0x17, 0x5e, 0x6c, 0xd0, 0x1e, 0xa7, 0x6c, 0x64, 0xd2, 0x0b, 0x83, 0x60, 0x00, 0x38, 0xc5, 0x2d, 0xd2, 0x98, 0x44, 0xb4, 0x8d, 0x57, 0xb1, 0x1b, 0x76, 0x9b, 0x03, 0x88, 0x63, 0xa5}
#define ACE6_GPU_FW_SQE_BYTES 111892ULL
#define ACE6_GPU_FW_SQE_SHA256 {0x9c, 0x8f, 0x00, 0x9b, 0xea, 0x11, 0x2d, 0x7c, 0x06, 0xdd, 0x2c, 0xcb, 0x67, 0xe8, 0x89, 0x99, 0x94, 0x59, 0xe5, 0x3b, 0x92, 0xf0, 0xf4, 0x85, 0x9f, 0x5e, 0xa0, 0xdb, 0x06, 0x7a, 0xd6, 0xb5}
#define ACE6_GPU_FW_AQE_BYTES 25340ULL
#define ACE6_GPU_FW_AQE_SHA256 {0xf0, 0x4c, 0xb9, 0x7e, 0x1e, 0x62, 0x9b, 0x90, 0x03, 0xa2, 0x6c, 0x56, 0x70, 0xb8, 0xf7, 0xe5, 0xb7, 0xbf, 0xec, 0xa9, 0x5d, 0x35, 0xb2, 0xab, 0xd5, 0x81, 0xfd, 0x86, 0x72, 0xef, 0xed, 0x20}
#define ACE6_GPU_FW_ZAP_BYTES 12088ULL
#define ACE6_GPU_FW_ZAP_SHA256 {0xd6, 0x4b, 0xc7, 0xbd, 0x40, 0xd6, 0x21, 0x33, 0xed, 0xde, 0x89, 0x99, 0x1a, 0x6b, 0xd0, 0x3a, 0x53, 0x1c, 0xeb, 0x54, 0xb2, 0x59, 0xa3, 0x4b, 0x02, 0x97, 0xfa, 0x1e, 0x24, 0x40, 0xe0, 0xa3}

#include <string.h>
/* Private, currently unbound native16 metadata owner. A 4 KiB TZ payload
 * owns an entire 16 KiB native allocation; no neighbouring allocation shares
 * a potentially XPU-protected page. All mappings become WC before filling,
 * the whole page is published and pinned before PAS. No CPU read or write
 * occurs after sealForPas until successful AUTH and SHUTDOWN are supplied.
 * Neither an error nor a destructor frees uncertain TZ-owned memory.
 */
class Ace6ZapMetadata final {
 NativeAdrenoMemory memory_;
 A830ZapImage image_{};
 uint32_t phase_=0; /* 0 empty, 1 prepared, 2 handed to PAS, 3 released, 4 retained */
 uint64_t physical_=0;
 IOReturn retain(IOReturn rc){phase_=4;memory_.quarantine();return rc;}
 IOReturn release(){
  if(memory_.deviceReferences()&&memory_.retireAfterQuiescence())return retain(kIOReturnIOError);
  const IOReturn rc=memory_.release();if(rc)return retain(rc);
  physical_=0;phase_=3;return kIOReturnSuccess;
 }
public:
 IOReturn prepare(const uint8_t *bytes,size_t length){
  if(phase_||memory_.backed())return kIOReturnBusy;
  const NativeAdrenoFirmwareRules rules={ACE6_GPU_FW_ZAP_BYTES,ACE6_GPU_FW_ZAP_SHA256};
  NativeAdrenoFirmwareView view{};
  IOReturn rc=NativeAdrenoFirmware::validate(bytes,length,&rules,&view);if(rc)return rc;
  rc=A830Zap::parseMdt(view.bytes,view.length,&image_);if(rc)return rc;
  if(image_.metadata_bytes!=4044||image_.span!=4096||image_.loads!=1||!image_.relocatable)return kIOReturnUnsupported;
  rc=memory_.allocate(16384,36,true,16384);if(rc){if(memory_.backed())return retain(rc);return rc;}
  if(!memory_.mapping()||memory_.spanCount()!=1||memory_.backingBytes()!=16384||
   memory_.spans()[0].bytes!=16384||(memory_.spans()[0].physical&16383))return retain(kIOReturnUnsupported);
  rc=memory_.makeWriteCombined();if(rc)return retain(rc);
  size_t built=0;rc=A830Zap::buildMetadata(image_,static_cast<uint8_t *>(memory_.mapping()),16384,&built);
  if(rc||built!=image_.metadata_bytes)return retain(kIOReturnBadArgument);
  /* buildMetadata zeroes the full native page, including the 12 KiB outside
   * the payload page. This happens before any PAS instruction is possible. */
  rc=memory_.holdForDevice();if(rc)return retain(rc);
  rc=memory_.publishForDevice(0,16384,false);if(rc)return retain(rc);
  physical_=memory_.spans()[0].physical;phase_=1;return kIOReturnSuccess;
 }
 uint64_t physical()const{return phase_==1||phase_==2?physical_:0;}
 uint32_t phase()const{return phase_;}
 bool backed()const{return memory_.backed();}
 bool canReturn()const{return (phase_==0||phase_==3)&&!memory_.backed();}
 /* Inspection is deliberately unavailable after PAS may protect the page. */
 const uint8_t *preparedBytes()const{return phase_==1?static_cast<const uint8_t *>(memory_.mapping()):nullptr;}
 const A830ZapImage *image()const{return phase_==1?&image_:nullptr;}
 IOReturn cancel(){return phase_==1?release():kIOReturnNotReady;}
 IOReturn sealForPas(){if(phase_!=1||!physical_||memory_.deviceReferences()!=1)return kIOReturnNotReady;phase_=2;return kIOReturnSuccess;}
 IOReturn failedPas(){if(phase_!=2)return kIOReturnNotReady;return retain(kIOReturnIOError);}
 IOReturn releaseAfterPasShutdown(const Sm8750SmcResult &auth,const Sm8750SmcResult &stop){
  /* PIL shutdown command 6, one PAS13 argument. The future SCM gate must
   * prove the original request arguments and serialize the entire session.
   * This memory helper alone does not qualify that transport or shutdown. */
  if(phase_!=2)return kIOReturnNotReady;
  if(auth.fid!=SM8750_SCM_PAS_AUTH_AND_RESET||auth.status!=Sm8750ScmOk||auth.x0||(uint32_t)auth.x1||
   stop.fid!=SM8750_SCM_FID(0,Sm8750ScmSvcPil,6)||stop.status!=Sm8750ScmOk||stop.x0||(uint32_t)stop.x1)return retain(kIOReturnIOError);
  return release();
 }
};

/* Input: hakios/devices/ace6/gpu/ZapPasGate.h */
/* SPDX-License-Identifier: MIT */
/* Input: hakios/devices/ace6/gpu/ScmGate.h */
/* SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <string.h>
/* Sm8750Scm.h first. Restrict this bring-up to capability queries, PAS13
 * support and GPU_INIT_REGS(9). No PAS start, memory argument or aperture grant. */
typedef struct {
 uint32_t phase,closing,pending_wait,interrupted,call_ctx,wq_ctx,calls,denied,init_issued;
 uint64_t request[8],session;
} Ace6ScmGate;
static __attribute__((unused)) inline int Ace6ScmCanReturn(const Ace6ScmGate *s){return !__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);}
static __attribute__((unused)) inline int Ace6ScmPrepareReturn(Ace6ScmGate *s){__atomic_store_n(&s->closing,1,__ATOMIC_RELEASE);return Ace6ScmCanReturn(s);}
static __attribute__((unused)) inline int Ace6ScmBegin(Ace6ScmGate *s,int clocks,int thread_ok)
{
 if(!clocks||!thread_ok||__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE))return 0;
 uint32_t zero=0;if(!__atomic_compare_exchange_n(&s->phase,&zero,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return 0;
 if(__atomic_load_n(&s->closing,__ATOMIC_ACQUIRE)){__atomic_store_n(&s->phase,0,__ATOMIC_RELEASE);return 0;}
 s->pending_wait=s->interrupted=0;return 1;
}
static __attribute__((unused)) inline int Ace6ScmAuthorize(Ace6ScmGate *s,const uint64_t r[8])
{
 if(__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE)!=1)goto deny;
 if(r[0]==1){
  if(!s->interrupted||r[6]!=s->session)goto deny;
  for(unsigned n=1;n<8;++n)if(n!=6&&r[n]!=s->request[n])goto deny;
  s->calls++;return 1;
 }
 if(s->interrupted||r[5]||r[6]||r[7])goto deny;
 if(s->pending_wait&&r[0]!=SM8750_SCM_WAITQ_GET_WQ_CTX&&r[0]!=SM8750_SCM_WAITQ_RESUME)goto deny;
 if(r[0]==SM8750_SCM_WAITQ_GET_INFO||r[0]==SM8750_SCM_WAITQ_GET_WQ_CTX){
  if(r[1]||r[2]||r[3]||r[4])goto deny;
 }else if(r[0]==SM8750_SCM_WAITQ_RESUME){
  if(!s->pending_wait||r[1]!=1||r[2]!=s->call_ctx||r[3]||r[4])goto deny;
 }else if(r[0]==SM8750_SCM_IS_CALL_AVAIL){
  if(r[1]!=1||r[3]||r[4]||(r[2]!=0x02002801&&r[2]!=0x02000c1b&&r[2]!=0x02000207))goto deny;
 }else if(r[0]==SM8750_SCM_PAS_IS_SUPPORTED){
  if(r[1]!=1||r[2]!=13||r[3]||r[4])goto deny;
 }else if(r[0]==SM8750_SCM_GPU_INIT_REGS){
  if(r[1]!=1||r[2]!=9||r[3]||r[4])goto deny;
  s->init_issued++;
 }else goto deny;
 memcpy(s->request,r,sizeof s->request);s->calls++;return 1;
deny:
 s->denied++;return 0;
}
static __attribute__((unused)) inline void Ace6ScmObserve(Ace6ScmGate *s,const uint64_t r[8])
{
 if((int64_t)r[0]==Sm8750ScmX0Interrupted){s->interrupted=1;s->session=r[6];return;}
 s->interrupted=0;
 if((int64_t)r[0]==Sm8750ScmX0WaitqSleep){
  s->pending_wait=1;s->wq_ctx=(uint32_t)r[1];s->call_ctx=(uint32_t)r[2];return;
 }
 if(s->request[0]==SM8750_SCM_WAITQ_RESUME)s->pending_wait=0;
}
static __attribute__((unused)) inline int Ace6ScmFinish(Ace6ScmGate *s,int retain)
{
 const int unsafe=retain||s->pending_wait||s->interrupted;
 __atomic_store_n(&s->phase,unsafe?2u:0u,__ATOMIC_RELEASE);return !unsafe;
}

/* Private, unbound PAS13 diagnostic gate. Sm8750Scm.h must precede this
 * header. No new operation is admitted by the existing GPU security gate.
 * A future binding must hold its outer SCM owner, the entire native16 WC
 * metadata page and board reserved-region ownership before Begin.
 * Only INIT_IMAGE -> MEM_SETUP -> AUTH_AND_RESET -> SHUTDOWN is admitted.
 * The unchanged SCM engine may resume INTERRUPTED/WAITQ and retry EBUSY,
 * but a finished failed call is quarantined and never restarted.
 */
#define ACE6_ZAP_PAS_SHUTDOWN SM8750_SCM_FID(0,Sm8750ScmSvcPil,6)
typedef struct {
 Ace6ScmGate transport;
 uint64_t metadata;
 uint32_t stage,attempted,completed,quarantined;
} Ace6ZapPasGate;
static __attribute__((unused)) inline uint32_t Ace6ZapPasFid(unsigned stage)
{
 const uint32_t f[]={0,SM8750_SCM_PAS_INIT_IMAGE,SM8750_SCM_PAS_MEM_SETUP,SM8750_SCM_PAS_AUTH_AND_RESET,ACE6_ZAP_PAS_SHUTDOWN};
 return stage<=4?f[stage]:0;
}
static __attribute__((unused)) inline int Ace6ZapPasBegin(Ace6ZapPasGate *s,uint64_t metadata,int ready,int thread_ok)
{
 if(!s||s->stage||s->quarantined||!metadata||(metadata&16383)||metadata>((UINT64_C(1)<<36)-16384))return 0;
 if(!Ace6ScmBegin(&s->transport,ready,thread_ok))return 0;
 s->metadata=metadata;s->stage=1;return 1;
}
static __attribute__((unused)) inline int Ace6ZapPasAuthorize(Ace6ZapPasGate *s,const uint64_t r[8])
{
 if(!s||!r)return 0;Ace6ScmGate *g=&s->transport;
 if(g->phase!=1||s->quarantined||s->stage<1||s->stage>4)goto deny;
 if(r[0]==1||r[0]==SM8750_SCM_WAITQ_GET_WQ_CTX||r[0]==SM8750_SCM_WAITQ_RESUME)
  return Ace6ScmAuthorize(g,r);
 if(g->interrupted||g->pending_wait||r[0]!=Ace6ZapPasFid(s->stage)||r[2]!=13||r[5]||r[6]||r[7])goto deny;
 if(s->stage==1){if(r[1]!=0x82||r[3]!=s->metadata||r[4])goto deny;}
 else if(s->stage==2){if(r[1]!=3||r[3]!=UINT64_C(0x9b09a000)||r[4]!=4096)goto deny;}
 else if(r[1]!=1||r[3]||r[4])goto deny;
 memcpy(g->request,r,sizeof g->request);g->calls++;s->attempted|=1u<<(s->stage-1);return 1;
deny:g->denied++;return 0;
}
static __attribute__((unused)) inline void Ace6ZapPasObserve(Ace6ZapPasGate *s,const uint64_t r[8])
{Ace6ScmObserve(&s->transport,r);}
static __attribute__((unused)) inline int Ace6ZapPasComplete(Ace6ZapPasGate *s,const Sm8750SmcResult *r)
{
 if(!s||!r||s->transport.phase!=1||s->stage<1||s->stage>4||s->quarantined)return 0;
 const uint32_t bit=1u<<(s->stage-1);
 if(!(s->attempted&bit)||r->fid!=Ace6ZapPasFid(s->stage)||r->status!=Sm8750ScmOk||r->x0||(uint32_t)r->x1||
  s->transport.pending_wait||s->transport.interrupted){
  s->quarantined=1;(void)Ace6ScmFinish(&s->transport,1);return 0;
 }
 s->completed|=bit;s->stage++;
 if(s->stage==5)return Ace6ScmFinish(&s->transport,0);return 1;
}
static __attribute__((unused)) inline int Ace6ZapPasCanReturn(const Ace6ZapPasGate *s)
{return s&&!s->quarantined&&Ace6ScmCanReturn(&s->transport)&&(s->stage==0||s->stage==5);}
static __attribute__((unused)) inline int Ace6ZapPasPrepareReturn(Ace6ZapPasGate *s)
{if(!s)return 0;(void)Ace6ScmPrepareReturn(&s->transport);return Ace6ZapPasCanReturn(s);}

/* Input: hakios/devices/ace6/gpu/ZapService.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_ZAP_SERVICE_H
#define ACE6_ZAP_SERVICE_H
#include "Sm8750Scm.h"
#include <stdint.h>
#include <stddef.h>
/* Input: hakios/devices/ace6/gpu/ZapMapProbe.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_ZAP_MAP_PROBE_H
#define ACE6_ZAP_MAP_PROBE_H
#include <stdint.h>
typedef struct {
 uint32_t phase,step,code,mapped,unmapped,rw_mask,fault_mask,page_bytes,length,offset;
 uint64_t va,base,tcr,par[4],after[4];
 uint32_t va_lo,va_hi,base_lo,base_hi,tcr_lo,tcr_hi;
 uint32_t par_lo[4],par_hi[4],after_lo[4],after_hi[4];
} Ace6ZapMapReport;
typedef struct {
 void *cookie;int (*cpu)(void *,uint64_t *);
 int (*map)(void *,uint64_t,uint32_t,uint64_t *,uint32_t *);
 int (*translate_write)(void *,uint64_t,uint64_t *);
 int (*unmap)(void *);
} Ace6ZapMapOps;
static __attribute__((unused)) inline int Ace6ZapMapCanReturn(const Ace6ZapMapReport *r)
{uint32_t p=__atomic_load_n(&r->phase,__ATOMIC_ACQUIRE);return p==0||p==2;}
static __attribute__((unused)) inline int Ace6ZapMapPrepareReturn(Ace6ZapMapReport *r)
{uint32_t p=0;(void)__atomic_compare_exchange_n(&r->phase,&p,2,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);return Ace6ZapMapCanReturn(r);}
/* This interface has no physical load/store callback. AT/PAR inspects CPU
 * translation only. The map intentionally observes the native-page cover,
 * including its adjacent IPA aliases; it never grants ownership of them. */
static __attribute__((unused)) inline int Ace6ZapMapRun(const Ace6ZapMapOps *o,Ace6ZapMapReport *r)
{
 if(!o||!r||!o->cpu||!o->map||!o->translate_write||!o->unmap)return -1;
 uint32_t p=0;if(!__atomic_compare_exchange_n(&r->phase,&p,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
 r->step=1;
 if(o->cpu(o->cookie,&r->tcr)){r->code=1;__atomic_store_n(&r->phase,2,__ATOMIC_RELEASE);return -1;}
 const uint32_t tg=(uint32_t)((r->tcr>>30)&3);
 r->tcr_lo=(uint32_t)r->tcr;r->tcr_hi=(uint32_t)(r->tcr>>32);
 r->page_bytes=tg==2?4096:(tg==1?16384:0);
 if(!r->page_bytes){r->code=2;__atomic_store_n(&r->phase,2,__ATOMIC_RELEASE);return -1;}
 r->step=10;r->offset=8192;
 if(o->map(o->cookie,UINT64_C(0x9b09a000),4096,&r->va,&r->length)){
  r->code=3;__atomic_store_n(&r->phase,4,__ATOMIC_RELEASE);return -1;
 }
 r->mapped=1;
 r->va_lo=(uint32_t)r->va;r->va_hi=(uint32_t)(r->va>>32);
 if(r->va<r->offset||((r->va-r->offset)&16383)||r->length!=4096){r->code=4;}
 else{
  r->base=r->va-r->offset;r->base_lo=(uint32_t)r->base;r->base_hi=(uint32_t)(r->base>>32);r->step=20;
  for(unsigned n=0;n<4;++n){
   r->par[n]=UINT64_MAX;
   if(o->translate_write(o->cookie,r->base+4096u*n,&r->par[n])){if(!r->code)r->code=5;continue;}
   r->par_lo[n]=(uint32_t)r->par[n];r->par_hi[n]=(uint32_t)(r->par[n]>>32);
   if(!(r->par[n]&1)&&((r->par[n]>>56)&255)==0x44&&
    (r->par[n]&UINT64_C(0x0000fffffffff000))==UINT64_C(0x9b098000)+4096u*n)r->rw_mask|=1u<<n;
  }
  if(r->rw_mask!=15&&!r->code)r->code=6;
 }
 r->step=30;
 if(o->unmap(o->cookie)){r->code=7;__atomic_store_n(&r->phase,4,__ATOMIC_RELEASE);return -1;}
 r->unmapped=1;
 /* A late VA reuse can make this observation fail. Never remove or touch
  * the new mapping: this is evidence only and does not authorize cleanup. */
 if(r->base)for(unsigned n=0;n<4;++n){
  r->after[n]=0;
  if(!o->translate_write(o->cookie,r->base+4096u*n,&r->after[n])&&(r->after[n]&1))r->fault_mask|=1u<<n;
  r->after_lo[n]=(uint32_t)r->after[n];r->after_hi[n]=(uint32_t)(r->after[n]>>32);
 }
 if(r->fault_mask!=15&&!r->code)r->code=8;
 r->step=40;__atomic_store_n(&r->phase,2,__ATOMIC_RELEASE);return r->code?-1:0;
}
#endif

/* Input: hakios/devices/ace6/gpu/ExactZapWindow.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_EXACT_ZAP_WINDOW_H
#define ACE6_EXACT_ZAP_WINDOW_H
#include <stdint.h>
typedef struct {
 uint32_t phase,step,code,allocated,expanded,mapped,unmapped,freed,stores,flushes;
 uint32_t va_lo,va_hi,pte_lo,pte_hi;
 uint32_t before_lo[4],before_hi[4],live_lo[4],live_hi[4],after_lo[4],after_hi[4];
 uint64_t va,expected,before[4],live[4],after[4];
} Ace6ExactZapReport;
#ifdef __cplusplus
extern "C" {
#endif
/* Fixed PA 0x9b09a000, length 4096, WC RW/NX. No caller-supplied physical
 * address, PTE pointer or protection bits. One lease per boot. */
int hakios_ace6_zap_window_open(uint64_t *);
int hakios_ace6_zap_window_close(void);
int hakios_ace6_zap_window_can_return(void);
int hakios_ace6_zap_window_prepare_return(void);
const Ace6ExactZapReport *hakios_ace6_zap_window_report(void);
#ifdef __cplusplus
}
#endif
#endif

typedef struct {
 uint32_t phase,step,code,metadata_phase,gate_stage,gate_phase,attempted,completed,denied;
 uint32_t region_active,mapped,unmapped,metadata_bytes,span,loaded_bytes;
 uint32_t padding_checked,calls,waitq,interrupted,busy,elapsed_us;
 uint64_t metadata_phys;
 Sm8750SmcResult result[4];
 uint32_t meta_lo,meta_hi,fid[4],status[4],x0_lo[4],x0_hi[4],x1_lo[4],x1_hi[4],n_calls[4];
 uint32_t hold_for_cp,authenticated,cp_stop_proven,shutdown_completed;
} Ace6ZapSessionReport;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_zap_image(const uint8_t **,size_t *);
int hakios_ace6_gpu_zap_run(const Sm8750ScmOps *,int);
int hakios_ace6_gpu_zap_authenticate(const Sm8750ScmOps *,int);
int hakios_ace6_gpu_zap_resident(void);
int hakios_ace6_gpu_zap_shutdown(const Sm8750ScmOps *,int);
int hakios_ace6_gpu_zap_can_return(void);
int hakios_ace6_gpu_zap_prepare_return(void);
int hakios_ace6_gpu_zap_authorize(const uint64_t [8]);
void hakios_ace6_gpu_zap_observe(const uint64_t [8]);
const Ace6ZapSessionReport *hakios_ace6_gpu_zap_report(void);
int hakios_ace6_gpu_zap_mapping_probe(void);
const Ace6ZapMapReport *hakios_ace6_gpu_zap_mapping_report(void);
int hakios_ace6_gpu_zap_exact_mapping_probe(void);
#ifdef __cplusplus
}
#endif
#endif

/* Bounded, one-shot PAS13 diagnostic. Region callbacks must map only the
 * board-validated reserved range as WC, keep its descriptor while active,
 * and unmap immediately after AUTH (including failed AUTH). No region or
 * metadata access follows handoff until TZ explicitly permits retirement.
 * SCM callbacks hold the isolated outer lock and call authorize/observe.
 * Authentication may remain resident across a caller-owned CP secure exit.
 * That profile refuses SHUTDOWN until the caller supplies a CP stop proof.
 * No CP register, command buffer, aperture grant or memory assignment exists.
 */
struct Ace6ZapRegionOps {
 void *cookie;
 IOReturn (*map)(void *,uint64_t,uint64_t,volatile uint8_t **);
 int (*unmap)(void *);
 void (*barrier)(void *);
};
template <typename Metadata>
class Ace6ZapSessionWithMetadata final {
 Metadata metadata_;
 Ace6ZapPasGate gate_{};
 Ace6ZapSessionReport report_{};
 void snapshot(){
  report_.metadata_phase=metadata_.phase();report_.gate_stage=gate_.stage;report_.gate_phase=gate_.transport.phase;
  report_.attempted=gate_.attempted;report_.completed=gate_.completed;report_.denied=gate_.transport.denied;
 }
 int failed(int code,bool handed){
  report_.code=(uint32_t)code;
  uint32_t phase=4;
  if(handed)(void)metadata_.failedPas();
  else if(metadata_.phase()==1){if(!metadata_.cancel())phase=2;}
  else phase=metadata_.canReturn()?2:4;
  snapshot();__atomic_store_n(&report_.phase,phase,__ATOMIC_RELEASE);return -1;
 }
 void account(const Sm8750SmcResult &r,unsigned n){
  report_.calls+=r.calls;report_.waitq+=r.waitq;report_.interrupted+=r.interrupted;
  report_.busy+=r.busy;report_.elapsed_us+=r.elapsed_us;
  report_.fid[n]=r.fid;report_.status[n]=(uint32_t)r.status;report_.n_calls[n]=r.calls;
  report_.x0_lo[n]=(uint32_t)r.x0;report_.x0_hi[n]=(uint32_t)((uint64_t)r.x0>>32);
  report_.x1_lo[n]=(uint32_t)r.x1;report_.x1_hi[n]=(uint32_t)(r.x1>>32);
 }
public:
 const Ace6ZapSessionReport *report()const{return &report_;}
 bool canReturn()const {
  const uint32_t phase=__atomic_load_n(&report_.phase,__ATOMIC_ACQUIRE);
  return (phase==0||phase==2)&&!report_.region_active&&metadata_.canReturn()&&Ace6ZapPasCanReturn(&gate_);
 }
 bool prepareReturn(){
  uint32_t p=0;(void)__atomic_compare_exchange_n(&report_.phase,&p,2,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
  (void)Ace6ZapPasPrepareReturn(&gate_);return canReturn();
 }
 int authorize(const uint64_t r[8]){return report_.phase==1&&Ace6ZapPasAuthorize(&gate_,r);}
 void observe(const uint64_t r[8]){Ace6ZapPasObserve(&gate_,r);}
 bool resident()const{
  return __atomic_load_n(&report_.phase,__ATOMIC_ACQUIRE)==3&&report_.step==7&&
   report_.authenticated&&!report_.region_active&&report_.mapped==1&&report_.unmapped==1&&
   metadata_.phase()==2&&gate_.stage==4&&gate_.completed==7&&!gate_.quarantined;
 }
 int authenticate(const uint8_t *fw,size_t bytes,const Sm8750ScmOps *ops,const Ace6ZapRegionOps *region,int ready,bool hold_for_cp=true){
  if(!ops||!ops->smc||!ops->now_us||!ops->sleep_us||!ops->lock||!ops->unlock||
   !region||!region->map||!region->unmap||!region->barrier||!ready)return -1;
  uint32_t p=0;if(!__atomic_compare_exchange_n(&report_.phase,&p,1,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
  report_.hold_for_cp=hold_for_cp?1:0;
  report_.step=1;if(metadata_.prepare(fw,bytes))return failed(1,false);
  report_.metadata_phys=metadata_.physical();const A830ZapImage image=*metadata_.image();
  report_.meta_lo=(uint32_t)report_.metadata_phys;report_.meta_hi=(uint32_t)(report_.metadata_phys>>32);
  report_.metadata_bytes=image.metadata_bytes;report_.span=image.span;
  if(!Ace6ZapPasBegin(&gate_,metadata_.physical(),1,1))return failed(2,false);
  /* No operation may fail between sealing the page and its first PAS call
   * without retaining it: TZ can protect the whole native allocation. */
  if(metadata_.sealForPas())return failed(3,true);
  Sm8750Scm scm;Sm8750ScmInit(&scm,ops);
  report_.step=3;int rc=Sm8750ScmPasInitImage(&scm,13,report_.metadata_phys,&report_.result[0]);
  account(report_.result[0],0);
  if(rc||!Ace6ZapPasComplete(&gate_,&report_.result[0]))return failed(4,true);
  report_.step=4;rc=Sm8750ScmPasMemSetup(&scm,13,UINT64_C(0x9b09a000),image.span,&report_.result[1]);
  account(report_.result[1],1);
  if(rc||!Ace6ZapPasComplete(&gate_,&report_.result[1]))return failed(5,true);
  report_.step=5;volatile uint8_t *mapping=nullptr;
  report_.region_active=1;
  if(region->map(region->cookie,UINT64_C(0x9b09a000),image.span,&mapping)||!mapping)return failed(6,true);
  report_.mapped++;
  const IOReturn load=A830Zap::loadSegments(image,mapping,UINT64_C(0x9b09a000),image.span);
  region->barrier(region->cookie);
  if(load)return failed(7,true);
  report_.loaded_bytes=image.load.filesz;
  /* Bounded CPU readback, before AUTH can install an XPU. */
  for(uint32_t n=0;n<image.span;++n){
   const uint8_t expected=n<image.load.filesz?fw[image.load.offset+n]:0;
   if(mapping[n]!=expected)return failed(8,true);
   if(n>=image.load.filesz)report_.padding_checked++;
  }
  report_.step=6;rc=Sm8750ScmPasAuthAndReset(&scm,13,&report_.result[2]);
  account(report_.result[2],2);
  if(region->unmap(region->cookie))return failed(9,true);
  report_.region_active=0;report_.unmapped++;
  if(rc||!Ace6ZapPasComplete(&gate_,&report_.result[2]))return failed(10,true);
  report_.authenticated=1;snapshot();report_.step=7;
  __atomic_store_n(&report_.phase,3,__ATOMIC_RELEASE);return resident()?0:failed(13,true);
 }
 int shutdown(const Sm8750ScmOps *ops,bool cp_stopped){
  if(!ops||!ops->smc||!ops->now_us||!ops->sleep_us||!ops->lock||!ops->unlock||
   !resident()||(report_.hold_for_cp&&!cp_stopped))return -1;
  uint32_t p=3;if(!__atomic_compare_exchange_n(&report_.phase,&p,1,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
  report_.cp_stop_proven=cp_stopped?1:0;
  Sm8750Scm scm;Sm8750ScmInit(&scm,ops);
  report_.step=8;const uint64_t args[4]={13,0,0,0};
  int rc=Sm8750ScmCall(&scm,ACE6_ZAP_PAS_SHUTDOWN,1,args,&report_.result[3]);
  account(report_.result[3],3);
  if(rc||!Ace6ZapPasComplete(&gate_,&report_.result[3]))return failed(11,true);
  report_.shutdown_completed=1;
  report_.step=9;
  if(metadata_.releaseAfterPasShutdown(report_.result[2],report_.result[3]))return failed(12,true);
  snapshot();report_.step=10;__atomic_store_n(&report_.phase,2,__ATOMIC_RELEASE);return canReturn()?0:-1;
 }
 int run(const uint8_t *fw,size_t bytes,const Sm8750ScmOps *ops,const Ace6ZapRegionOps *region,int ready){
  if(authenticate(fw,bytes,ops,region,ready,false))return -1;
  return shutdown(ops,true);
 }
};
using Ace6ZapSession = Ace6ZapSessionWithMetadata<Ace6ZapMetadata>;

#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <mach/mach_types.h>
static Ace6ZapSession a6zap_session;
static IOMemoryDescriptor *a6zap_descriptor;
static IOMemoryMap *a6zap_mapping;
/* PAS uses only the fixed 4 KiB window physically qualified in V96.
 * The legacy IOKit mapper below remains mode14 translation-test-only. */
static IOReturn a6zap_region_map(void *,uint64_t phys,uint64_t bytes,volatile uint8_t **out)
{
 if(!out||phys!=UINT64_C(0x9b09a000)||bytes!=4096||a6zap_descriptor||a6zap_mapping)return kIOReturnBadArgument;
 *out=nullptr;
 a6zap_descriptor=IOMemoryDescriptor::withAddressRange(phys,bytes,
  static_cast<IOOptionBits>(kIODirectionInOut)|static_cast<IOOptionBits>(kIOMemoryMapperNone),TASK_NULL);
 if(!a6zap_descriptor)return kIOReturnNoMemory;
 a6zap_mapping=a6zap_descriptor->createMappingInTask(kernel_task,0,kIOMapAnywhere|kIOMapWriteCombineCache);
 if(!a6zap_mapping)return kIOReturnNoMemory; /* failed map retains descriptor and blocks return */
 *out=reinterpret_cast<volatile uint8_t *>(a6zap_mapping->getVirtualAddress());
 return *out?kIOReturnSuccess:kIOReturnNoMemory;
}
static int a6zap_region_unmap(void *)
{
 if(!a6zap_mapping||!a6zap_descriptor)return -1;
 a6zap_mapping->release();a6zap_mapping=nullptr;
 a6zap_descriptor->release();a6zap_descriptor=nullptr;return 0;
}
static void a6zap_barrier(void *){__asm__ volatile("dsb sy":::"memory");}
/* Input: hakios/devices/ace6/gpu/ZapExactRegion.cpp.inc */
/* SPDX-License-Identifier: MIT */
/* Shared by the kernel service and the combined native16/pmap/SCM test.
 * Only the verified fixed-PA one-shot helper may supply this pointer.
 * No IOKit physical descriptor or broad native16 RAM alias is used. */
static uint64_t a6zap_auth_window;
static IOReturn a6zap_auth_region_map(void *,uint64_t phys,uint64_t bytes,volatile uint8_t **out)
{
 if(!out||phys!=UINT64_C(0x9b09a000)||bytes!=4096||a6zap_auth_window)return kIOReturnBadArgument;
 *out=nullptr;uint64_t va=0;
 if(hakios_ace6_zap_window_open(&va))return kIOReturnNoMemory;
 if(!va||(va&16383))return kIOReturnUnsupported; /* retained by the window lease */
 a6zap_auth_window=va;*out=reinterpret_cast<volatile uint8_t *>((uintptr_t)va);return kIOReturnSuccess;
}
static int a6zap_auth_region_unmap(void *)
{
 if(!a6zap_auth_window||hakios_ace6_zap_window_close())return -1;
 a6zap_auth_window=0;return 0;
}
static const Ace6ZapRegionOps a6zap_auth_region={nullptr,a6zap_auth_region_map,a6zap_auth_region_unmap,a6zap_barrier};

/* Input: hakios/devices/ace6/gpu/XnuZapMapProbe.cpp.inc */
/* SPDX-License-Identifier: MIT */
/* Already included: ZapMapProbe.h */
/* Input: hakios/devices/ace6/gpu/ZapExactProbe.h */
/* SPDX-License-Identifier: MIT */
/* Already included: ZapMapProbe.h */
/* Same translation-only primitives as V95, but the window must be aligned,
 * expose exactly one 4K fixed-PA leaf and three translation-fault guards. */
static __attribute__((unused)) inline int Ace6ZapExactMapRun(const Ace6ZapMapOps *o,Ace6ZapMapReport *r)
{
 if(!o||!r||!o->cpu||!o->map||!o->translate_write||!o->unmap)return -1;
 uint32_t p=0;if(!__atomic_compare_exchange_n(&r->phase,&p,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
 r->step=1;
 if(o->cpu(o->cookie,&r->tcr)){r->code=1;__atomic_store_n(&r->phase,2,__ATOMIC_RELEASE);return -1;}
 r->tcr_lo=(uint32_t)r->tcr;r->tcr_hi=(uint32_t)(r->tcr>>32);r->page_bytes=4096;
 if(((r->tcr>>30)&3)!=2){r->code=2;__atomic_store_n(&r->phase,2,__ATOMIC_RELEASE);return -1;}
 r->step=10;r->offset=0;
 if(o->map(o->cookie,UINT64_C(0x9b09a000),4096,&r->va,&r->length)){
  r->code=3;__atomic_store_n(&r->phase,4,__ATOMIC_RELEASE);return -1;
 }
 r->mapped=1;r->va_lo=(uint32_t)r->va;r->va_hi=(uint32_t)(r->va>>32);
 if((r->va&16383)||!r->va||r->length!=4096){r->code=4;}
 else{
  r->base=r->va;r->base_lo=(uint32_t)r->base;r->base_hi=(uint32_t)(r->base>>32);r->step=20;
  for(unsigned n=0;n<4;++n){
   r->par[n]=UINT64_MAX;
   if(o->translate_write(o->cookie,r->base+4096u*n,&r->par[n])){if(!r->code)r->code=5;continue;}
   r->par_lo[n]=(uint32_t)r->par[n];r->par_hi[n]=(uint32_t)(r->par[n]>>32);
   if(!n){
    if(!(r->par[n]&1)&&((r->par[n]>>56)&255)==0x44&&
     (r->par[n]&UINT64_C(0x0000fffffffff000))==UINT64_C(0x9b09a000))r->rw_mask=1;
    else if(!r->code)r->code=6;
   }else if(!(r->par[n]&1)&&!r->code)r->code=6;
  }
  if(r->rw_mask!=1&&!r->code)r->code=6;
 }
 r->step=30;
 if(o->unmap(o->cookie)){r->code=7;__atomic_store_n(&r->phase,4,__ATOMIC_RELEASE);return -1;}
 r->unmapped=1;
 if(r->base)for(unsigned n=0;n<4;++n){
  r->after[n]=0;
  if(!o->translate_write(o->cookie,r->base+4096u*n,&r->after[n])&&(r->after[n]&1))r->fault_mask|=1u<<n;
  r->after_lo[n]=(uint32_t)r->after[n];r->after_hi[n]=(uint32_t)(r->after[n]>>32);
 }
 if(r->fault_mask!=15&&!r->code)r->code=8;
 r->step=40;__atomic_store_n(&r->phase,2,__ATOMIC_RELEASE);return r->code?-1:0;
}

/* Already included: ExactZapWindow.h */
#include <machine/machine_routines.h>
static Ace6ZapMapReport a6zap_map_report;
static int a6zap_map_cpu(void *,uint64_t *out)
{if(PAGE_SIZE!=16384||ml_at_interrupt_context()||!ml_get_interrupts_enabled())return -1;__asm__ volatile("mrs %0, tcr_el1":"=r"(*out));return 0;}
static int a6zap_map_create(void *,uint64_t pa,uint32_t bytes,uint64_t *va,uint32_t *length)
{
 volatile uint8_t *ignored=nullptr;IOReturn rc=a6zap_region_map(nullptr,pa,bytes,&ignored);
 if(rc)return -1;
 *va=(uint64_t)(uintptr_t)ignored;*length=(uint32_t)a6zap_mapping->getLength();return 0;
}
static int a6zap_map_translate(void *,uint64_t va,uint64_t *par)
{
 /* Only AT/PAR: no dereference of the mapped ZAP or IPA addresses. Keep the
  * CPU-local PAR read adjacent to AT, without an interrupt or migration. */
 const boolean_t enabled=ml_set_interrupts_enabled(FALSE);
 __asm__ volatile("dsb sy\nat s1e1w, %1\nisb\nmrs %0, par_el1":"=r"(*par):"r"(va):"memory");
 (void)ml_set_interrupts_enabled(enabled);return 0;
}
static int a6zap_map_destroy(void *)
{
 if(!a6zap_mapping||!a6zap_descriptor||a6zap_mapping->unmap()!=kIOReturnSuccess)return -1;
 return a6zap_region_unmap(nullptr);
}
static const Ace6ZapMapOps a6zap_map_ops={nullptr,a6zap_map_cpu,a6zap_map_create,a6zap_map_translate,a6zap_map_destroy};
extern "C" int hakios_ace6_gpu_zap_mapping_probe(void);
extern "C" int hakios_ace6_gpu_zap_mapping_probe(void)
{if(!a6zap_session.canReturn()||a6zap_descriptor||a6zap_mapping)return -1;return Ace6ZapMapRun(&a6zap_map_ops,&a6zap_map_report);}
extern "C" const Ace6ZapMapReport *hakios_ace6_gpu_zap_mapping_report(void);
extern "C" const Ace6ZapMapReport *hakios_ace6_gpu_zap_mapping_report(void){return &a6zap_map_report;}
static int a6zap_exact_create(void *,uint64_t pa,uint32_t bytes,uint64_t *va,uint32_t *length)
{
 if(pa!=UINT64_C(0x9b09a000)||bytes!=4096||!va||!length)return -1;
 if(hakios_ace6_zap_window_open(va))return -1;
 *length=4096;return 0;
}
static int a6zap_exact_destroy(void *){return hakios_ace6_zap_window_close();}
static const Ace6ZapMapOps a6zap_exact_ops={nullptr,a6zap_map_cpu,a6zap_exact_create,a6zap_map_translate,a6zap_exact_destroy};
extern "C" int hakios_ace6_gpu_zap_exact_mapping_probe(void)
{
 if(!a6zap_session.canReturn()||a6zap_descriptor||a6zap_mapping)return -1;
 return Ace6ZapExactMapRun(&a6zap_exact_ops,&a6zap_map_report);
}

extern "C" int hakios_ace6_gpu_zap_run(const Sm8750ScmOps *ops,int ready)
{
 const uint8_t *fw=nullptr;size_t bytes=0;
 if(!ready||a6zap_descriptor||a6zap_mapping||a6zap_auth_window||
  hakios_ace6_zap_window_report()->phase!=0||!hakios_ace6_zap_window_can_return()||
  hakios_ace6_gpu_zap_image(&fw,&bytes))return -1;
 return a6zap_session.run(fw,bytes,ops,&a6zap_auth_region,ready);
}
extern "C" int hakios_ace6_gpu_zap_authenticate(const Sm8750ScmOps *ops,int ready)
{
 const uint8_t *fw=nullptr;size_t bytes=0;
 if(!ready||a6zap_descriptor||a6zap_mapping||a6zap_auth_window||
  hakios_ace6_zap_window_report()->phase!=0||!hakios_ace6_zap_window_can_return()||
  hakios_ace6_gpu_zap_image(&fw,&bytes))return -1;
 return a6zap_session.authenticate(fw,bytes,ops,&a6zap_auth_region,ready,true);
}
extern "C" int hakios_ace6_gpu_zap_resident(void)
{return a6zap_session.resident()&&!a6zap_auth_window&&!a6zap_descriptor&&!a6zap_mapping&&hakios_ace6_zap_window_can_return();}
extern "C" int hakios_ace6_gpu_zap_shutdown(const Sm8750ScmOps *ops,int cp_stopped)
{
 if(!hakios_ace6_gpu_zap_resident())return -1;
 return a6zap_session.shutdown(ops,cp_stopped!=0);
}
extern "C" int hakios_ace6_gpu_zap_can_return(void)
{return a6zap_session.canReturn()&&Ace6ZapMapCanReturn(&a6zap_map_report)&&hakios_ace6_zap_window_can_return()&&!a6zap_descriptor&&!a6zap_mapping;}
extern "C" int hakios_ace6_gpu_zap_prepare_return(void)
{const int session=a6zap_session.prepareReturn(),mapping=Ace6ZapMapPrepareReturn(&a6zap_map_report),exact=hakios_ace6_zap_window_prepare_return();return session&&mapping&&exact&&!a6zap_descriptor&&!a6zap_mapping;}
extern "C" int hakios_ace6_gpu_zap_authorize(const uint64_t regs[8])
{return a6zap_session.authorize(regs);}
extern "C" void hakios_ace6_gpu_zap_observe(const uint64_t regs[8])
{a6zap_session.observe(regs);}
extern "C" const Ace6ZapSessionReport *hakios_ace6_gpu_zap_report(void)
{return a6zap_session.report();}


#define NATIVE_ADRENO_XNU16K 1
#define HAKIOS_ACE6_GPU_NATIVE_VM 1
#define HAKIOS_ACE6_GPU_NATIVE_CLIENT 1
/* Input: hakios/devices/ace6/gpu/XnuCpMemoryService.cpp.inc */
/* SPDX-License-Identifier: MIT */
/* Input: hakios/devices/ace6/gpu/CpBacking.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_BACKING_H
#define ACE6_CP_BACKING_H
/* Input: hakios/devices/ace6/gpu/NativeVmGeometry.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_VM_GEOMETRY_H
#define ACE6_NATIVE_VM_GEOMETRY_H
#include <stdint.h>
/* Board-owned VA geometry, independent of the RAM allocation window. The wide
 * client area avoids the CP slices and 12 MiB GMEM aperture. A separate upper
 * range is left for future private command snapshots; no mapping is implied. */
enum {Ace6WideVmAperture=0x80000000u,Ace6WideClientStart=0x10000000u,
 Ace6WideClientBytes=0x20000000u,Ace6WideTableBytes=0x404000u,
 Ace6WideTablePages=1027u,Ace6WideSpanCapacity=65536u,Ace6WideAutoBytes=0x10000000u,
 Ace6WidePrivateStart=0x30000000u,Ace6WidePrivateDelta=0x20000000u};
#ifdef __cplusplus
struct Ace6ClientCommandWindow {uint32_t user_start=0,bytes=0,private_start=0;};
static __attribute__((unused)) inline bool Ace6ClientCommandWindowValid(const Ace6ClientCommandWindow &w){
 return w.bytes&&!((w.user_start|w.bytes|w.private_start)&16383u)&&
  w.user_start>=Ace6WideClientStart&&w.private_start>=Ace6WideClientStart&&
  uint64_t(w.user_start)+w.bytes<=w.private_start&&
  uint64_t(w.private_start)+w.bytes<=Ace6WideVmAperture;
}
#endif
static __attribute__((unused)) inline int Ace6NativeVmGeometry(uint64_t leaves,uint32_t bytes,unsigned *l2,unsigned *l3){
 if(!l2||!l3||!((leaves==4096&&bytes==49152)||
   (leaves==Ace6WideVmAperture/4096&&bytes==Ace6WideTableBytes)))return 0;
 *l3=(unsigned)((leaves+511)/512);*l2=(*l3+511)/512;return 1;
}
#endif

/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoMemory.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_MEMORY_H
#define NATIVE_ADRENO_MEMORY_H
#include <IOKit/IOTypes.h>
#include <stddef.h>
#include <stdint.h>
class IOBufferMemoryDescriptor;
class IOMemoryDescriptor;
struct NativeAdrenoPhysicalSpan {uint64_t offset,physical,bytes;};
struct NativeAdrenoCpuState {
    uint64_t tcr,ttbr0,ttbr1,sctlr;
    uint64_t kernel_page_bytes,kernel_map_page_bytes;
};
IOReturn NativeAdrenoQueryCpu4K(NativeAdrenoCpuState *);
enum NativeAdrenoCacheOperation {NativeAdrenoClean,NativeAdrenoCleanInvalidate,NativeAdrenoInvalidate};
IOReturn NativeAdrenoMaintainOwnedPages(void *,size_t,NativeAdrenoCacheOperation);
/* dsb ishst: orders stores to cacheable page-table memory before a coherent table walker reads them (ARCHITECTURE 4.6.1, M10:
 * once V4 proved the walk coherent, a changed table page takes this instead of a clean to PoC). */
static __attribute__((unused)) inline void NativeAdrenoStoreBarrier(void)
{
#if defined(__aarch64__)
    __asm__ volatile("dsb ishst" ::: "memory");
#else
    __atomic_thread_fence(__ATOMIC_RELEASE);
#endif
}
/* The same over whole physical pages of DRAM, through the kernel's physical aperture: data cache lines are physically tagged, so this
 * reaches lines another task's mapping left (an imported IOSurface). Apple's sys_dcache_flush is only a DSB, so user space cannot. */
IOReturn NativeAdrenoMaintainPhysicalPages(uint64_t physical,size_t bytes,NativeAdrenoCacheOperation);
/* NativeAdrenoMaintainOwnedPages' loop (pagani-gpu-kopt bit 3; upstream Adreno740 2c3df1e): whole pages in runs of at most run_bytes (a
 * multiple of 4096), each with the CPU pinned, its own line size and a barrier on either side, the closing one on the core that
 * issued the run completing it. Between two runs the thread may be preempted or migrate: the next run is whole on its own core.
 * Ops: pin(), unpin(), lineBytes(), barrier(), maintain(address). A line size above a page is refused with the CPU unpinned. */
enum : size_t {NativeAdrenoMaintainRunBytes=size_t(64)*4096};
template<class Ops>
static __attribute__((unused)) inline IOReturn NativeAdrenoMaintainRuns(uintptr_t address,size_t bytes,size_t run_bytes,Ops &ops)
{
    const uintptr_t end=address+bytes;
    while(address<end) {
        ops.pin();
        const size_t line=ops.lineBytes();
        if(line>4096) {ops.unpin();return kIOReturnUnsupported;}
        const uintptr_t stop=size_t(end-address)>run_bytes?address+run_bytes:end;
        ops.barrier();
        for(;address<stop;address+=line)ops.maintain(address);
        ops.barrier();
        ops.unpin();
    }
    return kIOReturnSuccess;
}
/* Every CPU mapping of the spans' pages becomes write-combined (true) or takes the default cacheable attribute again (false). */
IOReturn NativeAdrenoSetPagesCacheMode(const NativeAdrenoPhysicalSpan *,size_t count,bool write_combined);
/* int-100 found a write-combined BO's page back at the default (cacheable) attribute with dirty IB lines: XNU's view machinery sets a page's
 * attribute when it populates or tears down a device-pager view. Every page of the spans no longer write-combined is made so again (the pmap
 * then rewrites every mapping it tracks and writes the page's cache lines back); *reset counts them. */
IOReturn NativeAdrenoReassertWriteCombined(const NativeAdrenoPhysicalSpan *,size_t count,uint32_t *reset);

/* Native XNU backing store, not a Metal device or user ABI. No IOMMU mapper,
 * Linux fd/ioctl, hardware address, guessed PA or implicit destructor cleanup.
 * Driver owns this object until release() succeeds; do not destroy/copy it
 * with outstanding memory. Serialize every call under the queue/resource gate.
 * Every published mapping/job must hold a device reference BEFORE publication,
 * and retire it only after actual DMA quiescence and completed native TLB unmap.
 * References are lifetime accounting, never fences or proof of quiescence. */
class NativeAdrenoMemory final {
    IOBufferMemoryDescriptor *descriptor_=nullptr;
    IOMemoryDescriptor *imported_=nullptr;
    bool read_only_=false,device_=false,live_import_=false;
    void *mapping_=nullptr;
    NativeAdrenoPhysicalSpan *spans_=nullptr;
    size_t bytes_=0,span_count_=0,span_capacity_=0;
    uint32_t device_references_=0;
    bool prepared_=false,quarantined_=false,write_combined_=false,pooled_=false;
    bool unzeroed_=false;   /* from the pool, still holding what its last owner left: no device reference until finishPooled succeeded */
    size_t pool_offset_=0;
    /* Exclusive native-page backing for a logical 4 KiB-granular BO. */
    NativeAdrenoPhysicalSpan *cpu_spans_=nullptr;
    size_t cpu_span_count_=0,cpu_span_capacity_=0,backing_bytes_=0;
    IOReturn maintainImported(size_t offset,size_t bytes,NativeAdrenoCacheOperation);
    IOReturn takePooled(size_t bytes,uint64_t limit);
public:
    NativeAdrenoMemory()=default;
    ~NativeAdrenoMemory()=default;
    NativeAdrenoMemory(const NativeAdrenoMemory &)=delete;
    NativeAdrenoMemory &operator=(const NativeAdrenoMemory &)=delete;
    /* Explicit driver budget; bounded to 256MiB per backing object for now.
     * Error may retain quarantined allocation state if complete() fails.
     * Caller always keeps this object and checks quarantined(), even on error.
     * CPU native4K state and kernel page ABI are checked before allocation.
     * prepare(), raw unmapped physical segments, span/PA bounds and optional
     * physical contiguity are verified before zeroing/PoC publication. */
    /* `pooled`: take the bytes from the BO pool when one is reserved and has room. Only user BOs do: the pool is write-combined for
     * the CPU (writeCombinePool), and the kernel's own objects (SMMU tables, ring, fence and firmware pages) are walked or read by the
     * CPU through their cacheable mapping (int-153: page tables from the write-combined pool made each map's table update 2.6x slower). */
    IOReturn allocate(size_t bytes,unsigned output_bits,bool contiguous,size_t byte_budget,bool pooled=false);
    /* allocate()'s pool step alone: the bytes from the BO pool, or kIOReturnNoResources without a pool or room in it (nothing else
     * is tried). The pool's free list and figures are shared: the caller holds the Memory lock (NativeAdrenoSubmitLockMemory). A BO
     * outside the pool (allocate with pooled false: the contiguous attempt, the scattered pages, makeWriteCombined, release) touches
     * nothing shared but atomic figures, so the user-client cores allocate and release it without that lock (int-152: 3 ms a BO,
     * 90-130 ms a surface-sized one, of page attribute changes). The BO is not zeroed yet: finishPooled does that. */
    IOReturn allocatePooled(size_t bytes,unsigned output_bits);
    /* allocatePooled's zero fill (allocate(..., pooled=true) calls it itself): the pages are this object's alone, so it needs no lock
     * and the caller drops the Memory lock first (pagani-gpu-kopt bit 0): every process's BoAlloc, BoImport and BoFree waited for the
     * write-combined zeros of the largest BO anyone asked for. Until it succeeded holdForDevice refuses, so a BO whose fill was forgotten
     * or failed cannot reach the GPU. That gate is the device's alone: a client's CPU view does not look at it, a client is kept out
     * by the user client publishing the BO only after this succeeded. On a failure the caller releases the object (under the Memory
     * lock, as ever for a pooled BO). Nothing to do for any other object, or twice. */
    IOReturn finishPooled();
    /* One physically contiguous block taken from the VM early (while memory is not yet fragmented) and cut into BOs afterwards: a BO from it is
     * one span of the GPU's table instead of one per scattered page (int-137: 59474 spans for 332 MiB, the 65536 span capacity ran out,
     * BoMap failed, the translator answered out of device memory and the compositor fell back to the CPU; each map also walked every span, 167 ms).
     * allocate(..., pooled=true) uses the pool when one is reserved and has room, else the scattered path. Only the board calls this.
     * Best fit over free extents kept sorted and merged; the extent table never overflows (a BO comes from the pool only while fewer
     * than 16383 pooled BOs are alive, and those leave at most one gap more than their number), so every release returns its pages:
     * native_adreno_pool_shape counts the extents, the pooled BOs alive and the allocations the bound sent elsewhere. */
    static IOReturn reservePool(unsigned output_bits,size_t bytes);
    /* ARCHITECTURE 3.4 S3: the pool of pagani-gpu-pool (512 MiB) while memory is still unfragmented, halved until a reservation
     * succeeds, never below min_mib; *reserved_mib is what was reserved (0: none, not an error). With write_combined the pool's
     * pages become write-combined once (writeCombinePool). A pool already reserved is kept and reported. */
    static IOReturn reservePoolBestEffort(unsigned output_bits,uint32_t mib,uint32_t min_mib,bool write_combined,
        uint32_t *reserved_mib);
    static size_t poolBytes();
    /* Pool bytes not handed out (0 without a pool). Read under the Memory lock by an allocation that must leave part of the pool to the
     * render server (NativeAdrenoUserClient::setReserve). */
    static size_t poolFreeBytes();
    static size_t poolAllocationBytes(size_t logical);
    /* The pool's first physical byte (0 without a pool): its pages belong to pooled BOs alone. */
    static uint64_t poolPhysical();
    /* The status page's MEM row (ARCHITECTURE 8.4): pool MiB, pool MiB in use, live imports (task and device). */
    static void usage(uint32_t *pool_mib,uint32_t *used_mib,uint32_t *imports);
    /* The whole pool write-combined once, for good: a pooled BO then takes no page-attribute change on allocation or release.
     * Board only, after reservePool, when user BOs are write-combined. */
    static IOReturn writeCombinePool();
    /* pagani-gpu-kopt (NativeAdrenoKopt.h): S0 stores the accepted bits, before anything reads them. */
    static void setKopt(uint32_t bits);
    /* Pins bytes at address in task (a user task's own pages) instead of allocating; prepare() wires them until release().
     * There is no kernel mapping: the owner keeps its CPU mapping and does its own cache maintenance around GPU use, so
     * publishForDevice/acquireDeviceWrites have nothing to do for this object. Spans and PA bounds are checked as for allocate. */
    IOReturn importTask(void *task,uint64_t address,size_t bytes,unsigned output_bits,size_t byte_budget);
    /* M9 (ARCHITECTURE 4.14.1, IMPLEMENTATION_PLAN M9): the scanout buffer of the display hand-off as a BO, from the physical
     * segments of the presenter's IODeviceMemory at [offset, offset + bytes) (page aligned). Device memory is not wired and has no
     * kernel mapping here; the descriptor is not retained (the presenter's scanout memory lives for the boot) and must outlive the
     * BO. The GPU maps it non-cacheable for writing (NativeAdrenoVm::attributes); no CPU cache maintenance applies to it. */
    IOReturn importDevice(IOMemoryDescriptor *scanout,uint64_t offset,size_t bytes);
    bool imported() const {return imported_!=nullptr;}
    bool scanout() const {return device_;}
    bool pooled() const {return pooled_;}
    /* An import of memory the owner maps read-only (the kernel could pin it for reading only): the GPU may read it, never write it. */
    bool readOnly() const {return read_only_;}
    /* After allocate(), before any device or client mapping: cleans and invalidates the pages and makes every CPU mapping of them
     * write-combined, so publishForDevice/acquireDeviceWrites have nothing left to do. release() restores the default attribute. */
    IOReturn makeWriteCombined();
    bool writeCombined() const {return write_combined_;}
    /* NativeAdrenoReassertWriteCombined over this object's pages; nothing for an object that is not write-combined, nor for one from the
     * BO pool: XNU set scattered BOs' pages back to the default attribute (int-160: 123847 pages), never a pool page (int-161: none in
     * 1280 submissions, while walking the pool's pages took 0.65 ms of each). The submissions' line audit still covers every object. */
    IOReturn reassertWriteCombined(uint32_t *reset) const
    {return write_combined_ && span_count_ && !pooled_?NativeAdrenoReassertWriteCombined(cpu_spans_?cpu_spans_:spans_,cpu_spans_?cpu_span_count_:span_count_,reset):kIOReturnSuccess;}
    bool backed() const {return descriptor_ || imported_ || pooled_ || device_;}
    /* Refuses device references/quarantine; only clears ownership after real
     * descriptor complete() succeeds. No automatic reset or resource recycling. */
    IOReturn release();
    IOReturn holdForDevice();
    IOReturn retireAfterQuiescence();
    void quarantine() {quarantined_=true;}
    /* Requires real CPU/device exclusion and retained ownership. Before GPU
     * writes, clean+invalidate; after genuine completion, invalidate only.
     * CPU must not dirty these pages while the device owns access. */
    /* A write-combined object is skipped unless include_write_combined: then its pages are maintained through the physical aperture,
     * for a client whose view turned out to be cacheable after all (NativeAdrenoVm::distrustWriteCombined). */
    IOReturn publishForDevice(size_t offset,size_t bytes,bool device_writes,bool include_write_combined=false);
    IOReturn acquireDeviceWrites(size_t offset,size_t bytes);
    bool quarantined() const {return quarantined_;}
    uint32_t deviceReferences() const {return device_references_;}
    size_t bytes() const {return bytes_;}
    size_t backingBytes() const {return backing_bytes_?backing_bytes_:bytes_;}
    size_t spanCount() const {return span_count_;}
    const NativeAdrenoPhysicalSpan *spans() const {return spans_;}
    /* CPU mapping descriptors cover whole native pages; GPU spans keep 4 KiB granularity. */
    size_t cpuSpanCount() const {return cpu_span_count_?cpu_span_count_:span_count_;}
    const NativeAdrenoPhysicalSpan *cpuSpans() const {return cpu_spans_?cpu_spans_:spans_;}
    size_t cpuViewBytes() const {return backingBytes();}
    void *mapping() const {return mapping_;}
    /* Borrowed descriptor, never release independently or expose table pools
     * through clientMemoryForType. Sharing requires a separate owner/task ABI. */
    IOBufferMemoryDescriptor *descriptor() const {return descriptor_;}
};
#endif

/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoFirmware.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_FIRMWARE_H
#define NATIVE_ADRENO_FIRMWARE_H
#include <IOKit/IOTypes.h>
#include <stddef.h>
#include <stdint.h>
struct NativeAdrenoFirmwareRules {
    uint64_t bytes;
    uint8_t sha256[32];
};
struct NativeAdrenoFirmwareView {
    const uint8_t *bytes;
    size_t length;
    uint8_t sha256[32];
};
/* The four gen80000 images of this phone (ARCHITECTURE 4.7.1, 4.9, 4.11), in Adreno830Board order. */
enum NativeAdrenoFirmwareImage : unsigned {
    NativeAdrenoFirmwareGmu,   /* gen80000_gmu.bin  88896 bytes, GMU blocks (A830GmuFirmware) */
    NativeAdrenoFirmwareSqe,   /* gen80000_sqe.fw  111892 bytes, copied from offset 4 to GPU VA 0x100000 */
    NativeAdrenoFirmwareAqe,   /* gen80000_aqe.fw   25340 bytes, copied from offset 4 to GPU VA 0x180000 */
    NativeAdrenoFirmwareZap,   /* gen80000_zap.mbn  12088 bytes, MDT for PAS 13 (A830Zap) */
    NativeAdrenoFirmwareCount
};
/* The pins: exact length and sha256 of each image as shipped on PKX110 (the same values as the device repository's
 * scripts/data/sm8750-gpu-inputs.json). header_bytes is what the CP loader skips (adreno_fw_create_bo copies size-4). */
struct NativeAdrenoFirmwarePin {
    const char *name;
    uint64_t bytes;
    uint8_t sha256[32];
    uint32_t header_bytes;
};
/* Validated view of an in-image firmware blob. The exact byte count is checked before any hashing, then SHA-256 must match.
 * Refusal never returns a view and never copies the image; the caller keeps ownership and lifetime. This proves the bytes
 * handed to a loader are the pinned ones; it does not prove the payload is loadable. */
class NativeAdrenoFirmware final {
    NativeAdrenoFirmware()=delete;
public:
    static IOReturn validate(const uint8_t *image,uint64_t length,
        const NativeAdrenoFirmwareRules *rules,NativeAdrenoFirmwareView *view);
    /* The driver's pin of one image; null for an index out of range. */
    static const NativeAdrenoFirmwarePin *pin(unsigned image);
    /* The pin as validation rules (kIOReturnBadArgument for an unknown image). */
    static IOReturn pinnedRules(unsigned image,NativeAdrenoFirmwareRules *rules);
    /* validate() against the driver's own pin of that image. */
    static IOReturn validatePinned(unsigned image,const uint8_t *bytes,uint64_t length,NativeAdrenoFirmwareView *view);
    /* True when board rules (length and sha256 the board was generated with) equal the driver's pin of that image: a board
     * built for other firmware is refused in S0 before any image is used. */
    static bool matchesPin(unsigned image,const NativeAdrenoFirmwareRules &rules);
};
#endif

/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/A830Cp.h */
/* SPDX-License-Identifier: MIT */
#ifndef A830_CP_H
#define A830_CP_H
#include <IOKit/IOTypes.h>
#include <stddef.h>
#include <stdint.h>
/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoRing.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_RING_H
#define NATIVE_ADRENO_RING_H
#include <IOKit/IOTypes.h>
#include <stddef.h>
#include <stdint.h>

/* Gen8 (A830) command processor ring and timestamp fence, not a scheduler (ARCHITECTURE 4.9, 4.10, 4.13).
 * Register indices are GPU-space dword offsets; the platform adds the MMIO base and multiplies by four. The ring object only
 * owns the ring memory, the memptrs page and the write pointer: A830Cp::startRing programs CP_RB_BASE/CNTL/RPTR_ADDR(_BV)
 * (KGSL gen8_rb_start order) and A830Cp::startCp starts the SQE. attach() binds and clears the memory and never touches a
 * register; the hardware RPTR/WPTR found at start are only recorded by A830Cp (ARCHITECTURE 10 #1).
 * Ring and memptrs CPU addresses must be write-combined (or otherwise non-cacheable) views of the same IOVAs mapped in the GPU
 * context (ARCHITECTURE 4.14.1): publication is a barrier before the WPTR write, never a cache clean of the ring. The memptrs
 * page is struct msm_rbmemptrs: +0 BR RPTR shadow, +4 completed fence, +8 BV RPTR shadow, +12 BV fence (ARCHITECTURE 4.13.1).
 * Every WPTR write is the KGSL fenced write (gen8_fenced_write, ARCHITECTURE 4.13.2): write, barrier, read the GMU AHB fence
 * status, and while WRITEDROPPED0 is set wait 10 us and write again, at most 200 times; the 200th failure is an error that
 * leaves the ring poisoned for the recovery (never a silent success).
 * Completion waits are A830Fence's (ARCHITECTURE 4.13.3): with a waiter installed, wait() sleeps in it; without one (host
 * tests, early bring-up) it polls the memptrs fence with the caller's clock. Nothing on the submit path logs, cleans caches or
 * reads registers other than through the fenced WPTR write. */
struct NativeAdrenoRingIo {
    void *cookie;
    /* Return zero only on a completed access. */
    int (*write32)(void *,uint32_t reg,uint32_t value);
    int (*read32)(void *,uint32_t reg,uint32_t *value);
    int (*barrier)(void *);   /* dsb sy */
    /* Optional: the GMU AHB fence status (GMUAO_AHB_FENCE_STATUS, bit 0 WRITEDROPPED0: a write to a fenced GPU register was
     * dropped while the GX domain was not ready); clear != 0 also clears it. Without it, WPTR writes are not checked. */
    void *fence_cookie;
    int (*fence_status)(void *,int clear,uint32_t *status);
    /* Optional: busy-wait between fenced WPTR retries (IODelay); without it the retries follow each other directly. */
    void (*delay_us)(void *,uint32_t us);
};
struct NativeAdrenoRingCache {
    void *cookie;
    /* Both optional (write-combined memory needs neither). publish cleans exactly the ring words a submission wrote (two calls
     * when it wraps) before the device reads them; acquire invalidates the memptrs page before the CPU reads it. */
    int (*publish)(void *,const volatile uint32_t *words,size_t bytes);
    int (*acquire)(void *,volatile uint32_t *words,size_t bytes);
};
struct NativeAdrenoRingClock {
    void *cookie;
    uint64_t (*now_us)(void *);
    /* Optional; may sleep. Never used before a successful submit. */
    int (*idle)(void *);
};
/* The completion wait of A830Fence (ARCHITECTURE 4.13.3): sleep until the memptrs fence reaches fence or timeout_us passes.
 * Returns kIOReturnSuccess (passed), kIOReturnTimeout (not yet; also when the sleep was interrupted) or any other error for a
 * lost device. observed receives the last completed fence seen. Called without any ring lock held.
 * stamp (optional; A830Fence::ringStamp, the queue meter of 4.13.5): called with the ring lock held for every kernel and framed
 * submission, after its words are written and published and right before the barrier and the WPTR write that hand fence to
 * the CP, so the stamp is in memory before the CP can complete the work. flags: whose work it is (NativeAdrenoRingSource*: the
 * kernel's for submit(), the source submitFramed() was given) and NativeAdrenoRingStampContext when it starts with the context
 * entry. It must not block. */
enum : uint32_t {
    NativeAdrenoRingSourceKernel=0,      /* submit(): the driver's own work */
    NativeAdrenoRingSourceRender=1,      /* submitFramed() for the render server (backboardd) */
    NativeAdrenoRingSourceExternal=2,    /* submitFramed() for any other process */
    NativeAdrenoRingSourceMask=3,
    NativeAdrenoRingStampContext=1u<<2   /* the submission carries the context entry (a client switch, ARCHITECTURE 4.10) */
};
struct NativeAdrenoRingWaiter {
    void *cookie;
    IOReturn (*wait)(void *,uint32_t fence,uint32_t timeout_us,uint32_t *observed);
    void (*stamp)(void *,uint32_t fence,uint32_t flags);
};
/* The ring lock (ARCHITECTURE 5.4, M10): serializes submissions, kick and recover between user clients and the recovery
 * thread; may sleep. Without one the callers serialize every method. Waits never take it. */
struct NativeAdrenoRingLock {
    void *cookie;
    void (*lock)(void *);
    void (*unlock)(void *);
};
enum NativeAdrenoRingFence {
    NativeAdrenoRingFenceComplete = 0,
    NativeAdrenoRingFenceTimeout,
    NativeAdrenoRingFencePoisoned,
    NativeAdrenoRingFenceArgument,
    NativeAdrenoRingFenceLost        /* the waiter reported a lost device (A830Fence: kIOReturnNotResponding) */
};
enum : uint32_t {NativeAdrenoRingStallWords = 22};   /* NativeAdrenoRing::stallState */
/* The registers the ring emits into packets or reads, as GPU-space dword offsets (Gen8 values in NativeAdrenoRingGen8Regs). */
struct NativeAdrenoRingRegs {
    uint32_t base,cntl,rptr_addr,bv_rptr_addr;           /* CP_RB_BASE 0x800, CP_RB_CNTL 0x802, CP_RB_RPTR_ADDR 0x804,
                                                            CP_RB_RPTR_ADDR_BV 0x808 (A830Cp::startRing; never SQE_CNTL) */
    uint32_t rptr,wptr,bv_rptr;                          /* CP_RB_RPTR 0x806, CP_RB_WPTR 0x807, CP_RB_RPTR_BV 0x80A */
    uint32_t scratch;                                    /* CP_SCRATCH_GLOBAL[2] 0x82C: each fence's number (A7XX 0x885) */
    uint32_t sram_init,slice_sram_init,sram_init_status; /* 0x449, 0x5E8 (0: none), 0x19F (A7XX 0x50E, -, 0x50F) */
    /* stallState(): global registers only (no CP_APERTURE_CNTL_HOST), in this order (Gen8):
     *  0 RBBM_STATUS 0x12, 1 RBBM_STATUS1 0x13, 2 RBBM_GFX_STATUS 0x15, 3 RBBM_GFX_STATUS1 0x16, 4 RBBM_INT_0_STATUS 0x6A,
     *  5 CP_INTERRUPT_STATUS_GLOBAL 0x8B5, 6 CP_CP2GMU_STATUS 0x822, 7 CP_RL_ERROR_DETAILS_0 0x840, 8 CP_RB_RPTR 0x806,
     *  9 CP_RB_WPTR 0x807, 10 RBBM_GFX_BR_STATUS 0x1A, 11 RBBM_GFX_BV_STATUS 0x1C, 12 RBBM_MISC_STATUS 0x1E,
     *  13 CP_RL_ERROR_DETAILS_1 0x841, 14 RBBM_INT_0_MASK 0x62, 15 CP_SQE_CNTL 0x815, 16 CP_RB_RPTR_BV 0x80A,
     *  17 CP_SCRATCH_GLOBAL[2] 0x82C, 18/19 CP_ALWAYS_ON_COUNTER 0x8E7/0x8E8, 20 RBBM_LPAC_STATUS 0x18,
     *  21 RBBM_SW_FUSE_INT_STATUS 0x71. Index 8 and 16 are the BR and BV read pointers ibBefore() takes. The per-pipe
     *  registers (IB1/IB2, fault status, SQE PC) need the aperture and are read by A830Cp::dumpStall/readProgress. */
    uint32_t stall[NativeAdrenoRingStallWords];
};
extern const NativeAdrenoRingRegs NativeAdrenoRingGen8Regs;
struct NativeAdrenoRingWptrStats {
    uint32_t writes;     /* fenced WPTR writes */
    uint32_t dropped;    /* writes the fence dropped at least once */
    uint32_t retries;    /* repeated writes in total */
    uint32_t slow;       /* writes that needed more than NativeAdrenoRingWptrSlowAfter retries (recorded, ARCHITECTURE 4.13.2) */
    uint32_t failures;   /* writes still dropped after the last retry: the ring is poisoned, the device goes to recovery */
};
enum : uint32_t {
    NativeAdrenoRingPrologueWords = 11,      /* framed prologue without the context entry */
    NativeAdrenoRingResetWords = 28,         /* a6xx_set_pagetable()'s A8XX context entry (two SRAM init writes) */
    NativeAdrenoRingFenceWords = 7,          /* kernel submissions: CP_SCRATCH_GLOBAL[2] + CACHE_CLEAN|IRQ timestamp */
    NativeAdrenoRingFramedFenceWords = 31,   /* user submissions: scratch, BV timestamp, BR wait, ring timestamp */
    NativeAdrenoRingGapWords = 8,            /* never filled: a full ring is never mistaken for an empty one */
    NativeAdrenoRingWptrRetries = 200,       /* KGSL GMU_CORE_LONG_WAKEUP_RETRY_LIMIT */
    NativeAdrenoRingWptrSlowAfter = 100,     /* KGSL GMU_CORE_SHORT_WAKEUP_RETRY_LIMIT: recorded */
    NativeAdrenoRingWptrDelayUs = 10,        /* KGSL GMU_CORE_WAKEUP_DELAY_US */
    NativeAdrenoRingFenceBvOffset = 12       /* msm_rbmemptrs.bv_fence */
};
class NativeAdrenoRing final {
    NativeAdrenoRingIo io_{};
    NativeAdrenoRingCache cache_{};
    NativeAdrenoRingWaiter waiter_{};
    NativeAdrenoRingLock lock_{};
    NativeAdrenoRingRegs regs_{};
    NativeAdrenoRingWptrStats wptr_{};
    volatile uint32_t *ring_=nullptr,*fence_=nullptr;
    size_t ring_bytes_=0,fence_bytes_=0;
    uint64_t ring_iova_=0,fence_iova_=0;
    uint32_t next_=0,rptr_shadow_=0,seqno_=0,completed_=0,submissions_=0;
    bool attached_=false,poisoned_=false,reset_pending_=false;
    uint32_t context_=0;
    IOReturn poison();
    void enter() const;
    void leave() const;
    IOReturn writeWptr(uint32_t value);
    uint32_t readShadow();
    IOReturn emitPrologue(uint32_t at,bool reset,uint32_t *end);
    IOReturn emitFence(uint32_t at,uint32_t seqno,uint32_t *end);
    IOReturn emitFramedFence(uint32_t at,uint32_t seqno,uint32_t *end);
    IOReturn publish(uint32_t from,uint32_t to);
    uint32_t extraWords(bool framed,bool reset) const;
    IOReturn submitWords(const uint32_t *words,size_t word_count,uint32_t *fence,int kind,uint32_t source);
    NativeAdrenoRingFence poll(uint32_t fence,const NativeAdrenoRingClock *,uint32_t timeout_us,uint32_t *observed,bool retire);
    void noteCompleted(uint32_t value);
public:
    NativeAdrenoRing()=default;
    ~NativeAdrenoRing()=default;
    NativeAdrenoRing(const NativeAdrenoRing &)=delete;
    NativeAdrenoRing &operator=(const NativeAdrenoRing &)=delete;
    /* ring_bytes is a power of two in [8KiB,1MiB]; ring_iova must be aligned to ring_bytes. fence_bytes >=64 and fence_iova
     * 8-aligned. regs null means NativeAdrenoRingGen8Regs. All inputs are validated before the ring words and the memptrs
     * page are cleared; no register is written (A830Cp::startRing programs the ring). Software pointers start at 0 and the
     * first framed submission carries the context entry (Linux emits it for the first context after hw_init). */
    IOReturn attach(const NativeAdrenoRingIo *,const NativeAdrenoRingCache *,
        void *ring,size_t ring_bytes,uint64_t ring_iova,
        void *fence,size_t fence_bytes,uint64_t fence_iova,const NativeAdrenoRingRegs *regs=nullptr);
    /* Programs nothing. Refuses while submissions are unobserved or poisoned, because only the caller can establish real GPU
     * quiescence and unmap. */
    IOReturn detach();
    /* Optional hooks (copied; null clears). */
    void setWaiter(const NativeAdrenoRingWaiter *);
    void setLock(const NativeAdrenoRingLock *);
    /* Kernel command stream followed by the 7-word timestamp fence (CP_SCRATCH_GLOBAL[2], CP_EVENT_WRITE7 CACHE_CLEAN with
     * IRQ to memptrs+4), committed with one fenced WPTR update. Returns a nonzero fence on success. The words are copied.
     * kIOReturnBusy: the ring is full now (retry after a completion, see waitForSpace); kIOReturnNoResources: the stream can
     * never fit this ring. */
    IOReturn submit(const uint32_t *words,size_t word_count,uint32_t *fence);
    /* User command buffers: Linux a7xx_submit() framing (BR/BV threads, CCU invalidates, BV timestamp, BR wait) and, on a
     * context change, the A8XX context entry of a6xx_set_pagetable() with both SRAM init writes and the 0x19F wait. source
     * (NativeAdrenoRingSourceRender or External) changes no word: it only goes to the stamp, for the queue meter's attribution. */
    IOReturn submitFramed(const uint32_t *words,size_t word_count,uint32_t *fence,uint32_t source=NativeAdrenoRingSourceExternal);
    /* Packets without a timestamp fence (CP_ME_INIT, CP_SET_SECURE_MODE: KGSL/Linux spin on RPTR == WPTR instead). wptr
     * receives the new write index, which the CP has consumed everything at when CP_RB_RPTR equals it (A830Cp::waitIdle). */
    IOReturn submitRaw(const uint32_t *words,size_t word_count,uint32_t *wptr);
    /* The next framed submission starts with the context entry (a new user client, as Linux does per context). */
    void requestContextReset() {reset_pending_=true;}
    /* The client whose submission comes next; a change of client is a context switch (a6xx_set_pagetable()). */
    void useContext(uint32_t context) {if(context!=context_) {context_=context;reset_pending_=true;}}
    /* Completion of an issued fence: the waiter's sleep when installed, else polling the memptrs fence with the clock (each
     * round calls clock->idle). Never writes registers and never advances the ring. Timeout is not poison. Retires: the
     * completed fence advances. */
    NativeAdrenoRingFence wait(uint32_t fence,const NativeAdrenoRingClock *,uint32_t timeout_us,uint32_t *observed);
    /* The same check without retiring anything (a later submission may wait on an earlier batch). Only fence values this
     * ring issued are accepted. */
    NativeAdrenoRingFence observeFence(uint32_t fence,const NativeAdrenoRingClock *,uint32_t timeout_us,uint32_t *observed);
    /* Until word_count more words (framed or not) fit: sleeps on the next completion through the waiter, or polls with the
     * clock. kIOReturnTimeout when they still do not fit; kIOReturnNoResources when they never can. */
    IOReturn waitForSpace(size_t word_count,bool framed,const NativeAdrenoRingClock *,uint32_t timeout_us);
    /* Reads regs.stall into out[NativeAdrenoRingStallWords]. Never writes a register; a failed read is poison. */
    IOReturn stallState(uint32_t *out);
    /* Writes CP_RB_WPTR again (fenced) with the value already published: diagnostics and the recovery only, never a normal
     * wait (ARCHITECTURE 4.13.4). */
    IOReturn kick();
    /* After the recovery re-initialized the GPU (ARCHITECTURE 4.13.4, M10): ring words and pointers back to 0, memptrs RPTR
     * shadows 0, the memptrs fences set to the last fence issued so every waiter wakes, the poison lifted, and the next
     * framed submission carries the context entry. The fence numbering continues. last receives the last fence issued: every
     * fence in (completed before, last] belongs to a job the recovery failed. Call before A830Cp::startRing/startCp. */
    IOReturn recover(uint32_t *last);
    /* The CP_INDIRECT_BUFFER packet that ends just before ring index rptr (what a thread whose read pointer is rptr executes):
     * its GPU address and size in dwords. kIOReturnUnsupported when the words there are not that packet. */
    IOReturn ibBefore(uint32_t rptr,uint64_t *iova,uint32_t *dwords) const;
    bool attached() const {return attached_;}
    bool poisoned() const {return poisoned_;}
    uint32_t outstanding() const {return seqno_-__atomic_load_n(&completed_,__ATOMIC_ACQUIRE);}
    uint32_t lastSubmitted() const {return __atomic_load_n(&seqno_,__ATOMIC_ACQUIRE);}   /* the newest fence handed out */
    uint32_t completedFence() const {return __atomic_load_n(&completed_,__ATOMIC_ACQUIRE);}
    uint32_t submissions() const {return submissions_;}
    uint32_t readPointer() const {return rptr_shadow_;}       /* the BR RPTR shadow last read */
    uint32_t writeIndex() const {return next_;}               /* the WPTR last published */
    size_t ringBytes() const {return ring_bytes_;}
    uint64_t ringIova() const {return ring_iova_;}
    uint64_t memptrsIova() const {return fence_iova_;}
    /* The memptrs page (A830Fence reads +4 with acquire semantics; A830Cp::waitIdle reads +0). Null before attach. */
    const volatile uint32_t *memptrs() const {return fence_;}
    const NativeAdrenoRingWptrStats &wptrStats() const {return wptr_;}
    const NativeAdrenoRingRegs &regs() const {return regs_;}
};
#endif

struct Adreno830Status;

/* The Gen8 (A830) command processor (ARCHITECTURE 4.8-4.11, 4.13.4, 4.15; PLAN M4, M5, M10, M11, M13): hardware init (S6
 * steps 1-17 with 9a), the SQE/AQE bases, the ring registers, the SQE start and CP_ME_INIT, the idle criterion, the stall dump,
 * and after the ZAP authentication (S7) the secure exit, the GMEM protect rewrite, the power-up list and the clock gating.
 * The recovery (A830Recovery, M10) reuses every step: haltSqe/haltGbif before the GMU is forced off, then hwInit, startRing,
 * startCp and finishSecure again (the ZAP stays resident, so only CP_SET_SECURE_MODE is sent).
 *
 * Preconditions are the stage machine's (ARCHITECTURE 3.4): OOB_GPU set and GX confirmed on (S5) before any call that touches
 * a GX register; CB0 and the LPAC route enabled (S3) before startCp. Register values are the generated tables (A830HwInit.h)
 * and A830Regs.h; the order is Linux hw_init/a8xx_cp_init with KGSL gen8_start values. Pipe registers are written with
 * CP_APERTURE_CNTL_HOST = pipe << 12 and the aperture is back at 0 when a step ends; hwInit, the pipe reads and the dumps hold
 * the device MMIO lock (io.lock) so nothing else moves the aperture (the GPU interrupt top half never touches it).
 * Read-back rule of the design profile (ARCHITECTURE 10 #1): CP_SQE_CNTL, CP_RB_RPTR/WPTR at start, sGFSR/FSR,
 * RBBM_CGC_P2S_STATUS and GPU_CX_BUSY_STATUS are recorded, never gates. The gates are the LPAC route, the idle criterion
 * and the fenced WPTR write.
 *
 * Bring-up profile (A830Profile.h, read at every call). The annibale profile (the default) does what the REDMI K90 port
 * proved on the same SoC (annibale kernel-sequences 9.2, 9.4, 9.7; section 14 rows 29, 32, 33, 35):
 *  - hwInit writes annibale's list in annibale's order: GBIF halts released, RBBM_INT_0_MASK = 0 (no GPU interrupt, every
 *    wait polls), the design steps 3-15 without the CCHE trap/write-through bases, the RBBM/slice/CP perfcounter enables,
 *    bicubic TABLE_0 and the GMEM save/restore enable, CP_INTERRUPT_STATUS_MASK_GLOBAL, the SECVID range last, then a
 *    barrier and annibale's status check (RBBM_INT_0_STATUS & 0x33C002C2, CP_INTERRUPT_STATUS_GLOBAL & 0x007F007F, both 0).
 *    No RBBM_INT_CLEAR_CMD. Every CP_APERTURE_CNTL_HOST write and both halt releases are read back and must match.
 *  - loadMicrocode and startRing read every base and ring register back (must match); startRing writes base, control,
 *    BR and BV shadow addresses in that order and requires CP_RB_RPTR = CP_RB_WPTR = 0 first; startCp requires CP_SQE_CNTL
 *    to read back 1 and, with the A830CpHealth hook, fails on sGFSR bits that appear across the SQE start.
 *  - Every idle wait uses annibale's criterion (see waitIdle) and CP_ME_INIT is bounded by 2000 polls of 100 us (200 ms).
 *  - finishSecure leaves the clock gating as inherited; an explicit enableHwcg polls P2S 3 x 1 us and fails without TXDONE.
 * The design profile (A830ProfileDesign) is ARCHITECTURE 4.8-4.11 as written above. */

/* reg: GPU-space dword index as in A830Regs.h (physical = 0x03D00000 + 4 * reg). The board's implementation maps the GX/GBIF
 * block (reg < 0x10000) through the GPU window and the GMUCX_/GMUAO_ blocks (0x1B400..0x27BFF) through the GMU window
 * (byte offset 4 * reg - 0x37000). */
struct A830CpIo {
    void *cookie;
    int (*write32)(void *cookie,uint32_t reg,uint32_t value);   /* zero on a completed access */
    int (*read32)(void *cookie,uint32_t reg,uint32_t *value);
    int (*barrier)(void *cookie);                                 /* dsb sy */
    void (*sleep_us)(void *cookie,uint32_t us);                   /* may block: the 100 us steps of the bring-up waits */
    void (*delay_us)(void *cookie,uint32_t us);                   /* spins: the 1 us steps of the P2S poll */
    uint64_t (*now_us)(void *cookie);                             /* monotonic; bounds every wait */
    void (*lock)(void *cookie);                                   /* optional: the device MMIO (aperture) lock */
    void (*unlock)(void *cookie);
};
/* The SMMU side of the start check (A830Smmu, ARCHITECTURE 4.5.5, 4.9). */
struct A830CpSmmu {
    void *cookie;
    /* Gate: the LPAC stream (SID1 -> slot 3 -> CB0) reads back routed ((S2CR & 0x030303FF) == 0x300 | cb). readback receives
     * the S2CR value. Anything but kIOReturnSuccess stops S6 before the SQE starts. */
    IOReturn (*lpacRoute)(void *cookie,uint32_t *readback);
    /* Record only: read sGFSR and the CB0/CB2 FSR, write the FSRs back to clear them, store into the status sticky words. */
    void (*recordSticky)(void *cookie);
};
/* Optional checks of the annibale profile that need other modules (A830Cp::setHealth; annibale 9.7 steps 5, 6 and 9). Each
 * hook may be null (that check is then skipped); the design profile never calls them. Neither is called with the device
 * MMIO lock held. */
struct A830CpHealth {
    void *cookie;
    /* The GPU SMMU's global fault status sGFSR (0x03DA0048), read only, never written back; zero on a completed read.
     * Sampled before and after the SQE start: bits set before are recorded (a stale value under Gunyah), bits that appear
     * across the start are fatal. Also sampled into the stall dump. */
    int (*global_fault)(void *cookie,uint32_t *sgfsr);
    /* Nonzero when the GMU side has seen a fault (annibale polls HFI in every round of its waits): checked by the status
     * check that closes hwInit and in every round of the idle wait; nonzero is fatal (A830ReasonGmuFault). */
    int (*gmu_fault)(void *cookie);
};
/* S6 inputs (board values and the M11 LLCC result). */
struct A830HwInitConfig {
    uint32_t ubwc_mode;          /* qcom,ubwc-mode: 5 (UBWC 5.0); 3 and 4 are encoded as KGSL does */
    uint32_t highest_bank_bit;   /* 16 (13..17) */
    uint32_t min_access_length;  /* qcom,min-access-length: 32 (64 sets mal) */
    uint64_t gmem_base;          /* UCHE_CCHE/SP_HLSQ GC GMEM range minimum: A830_GMEM_BASE (64 MiB) */
    uint64_t uche_trap_base;     /* UCHE trap and write-through bases: A830_UCHE_TRAP_ADDR */
    uint32_t llcc_scid;          /* step 9a: the active LLCC GPU slice id (9), 0 = LLCC off (pagani-gpu-llcc=0) */
};
/* The board defaults of ARCHITECTURE 4.8/4.14.3 (LLCC off). */
A830HwInitConfig A830HwInitDefaults();

/* Step numbers in the status block (ARCHITECTURE 8.3), written so the overlay's two hex digits read as the design's step:
 * S6 step n of 4.8 is 0x0n/0x1n (step 10 = 0x10, 9a = 0x9A), 0x18 the annibale status check that closes hwInit, 0x30-0x32
 * microcode/ring/LPAC check, 0x40 SQE start, 0x41 the ME_INIT idle wait; S7 step n of 4.11 likewise (8 = 0x08, 11 = 0x11).
 * Recovery steps 0x50-0x52. */
enum : uint16_t {
    A830CpStepClearHalt=0x01,A830CpStepSecvid=0x02,A830CpStepBusyMask=0x03,A830CpStepGmemRange=0x04,A830CpStepTrapBase=0x05,
    A830CpStepCounters=0x06,A830CpStepUbwc=0x07,A830CpStepBicubic=0x08,A830CpStepClientPf=0x09,A830CpStepScache=0x9A,
    A830CpStepNonctxt=0x10,A830CpStepHangDetect=0x11,A830CpStepGmuCounters=0x12,A830CpStepProtect=0x13,
    A830CpStepGmemSaveRestore=0x14,A830CpStepPipeMasks=0x15,A830CpStepIrqMasks=0x16,A830CpStepHealth=0x18,
    A830CpStepMicrocode=0x30,A830CpStepRing=0x31,A830CpStepLpacRoute=0x32,A830CpStepSqeStart=0x40,A830CpStepMeInit=0x41,
    A830CpStepSecureMode=0x08,A830CpStepGmemProtect=0x09,A830CpStepPwrup=0x10,A830CpStepHwcg=0x11,
    A830CpStepHaltSqe=0x50,A830CpStepHaltGbif=0x51,A830CpStepHaltGbifGx=0x52,
};
/* What a failed call reports for adreno830_status_fail (reg is the physical address of the last register touched). */
struct A830CpFailure {
    uint16_t step,reason;   /* A830Cp step, A830Reason */
    uint64_t reg,value,expect;
};
/* The 4.9 timeout dump, also used for the S6/S7 diagnostic page and the recovery snapshot. The annibale profile adds the
 * rest of annibale's timeout dump (kernel-sequences 9.7 step 10); those fields stay 0 in the design profile. */
struct A830CpStallPipe {
    uint32_t hw_fault,interrupt,pipe_status,sqe_status,protect_status;   /* 0x8B3, 0x8B7, 0x8B9, 0x8BB, 0x84F */
    uint32_t sqe_stat[16];                                               /* CP_SQE_STAT 0..15; [0] is the SQE PC */
    uint32_t icache_cntl;                                                /* annibale: CP_SQE_ICACHE_CNTL_PIPE 0x8B0 */
};
struct A830CpStall {
    uint32_t rbbm_status,rbbm_status1,int0_status,int0_unmasked;   /* 0x12, 0x13, 0x6A, GMUAO 0x23B15 (unmasked shadow) */
    uint32_t rptr,wptr,bv_rptr,shadow_rptr,shadow_bv_rptr;          /* registers and the memptrs shadows */
    uint32_t rl_error[2],cp2gmu,global_status,cx_busy;              /* 0x840/0x841, 0x822, 0x8B5, GMUAO 0x23B0C */
    A830CpStallPipe pipe[2];                                         /* BR, BV */
    /* annibale: RBBM_GFX_STATUS 0x15, GFX_BR/BV_STATUS 0x1A/0x1C, RBBM_MISC_STATUS 0x1E (bit 0: SMMU stalled on a fault),
     * CP_RB_CNTL, CP_SQE_INSTR_BASE, CP_RB_BASE, and sGFSR through the A830CpHealth hook. */
    uint32_t gfx_status,gfx_br_status,gfx_bv_status,misc_status,rb_cntl,sgfsr;
    uint64_t sqe_base,rb_base;
    bool valid;
};
/* The software watchdog's progress sample (ARCHITECTURE 4.13.4): any change of any field is progress. */
struct A830CpProgress {
    uint32_t fence;          /* memptrs completed fence */
    uint32_t rptr,bv_rptr;   /* CP_RB_RPTR, CP_RB_RPTR_BV */
    uint64_t ib1_base;       /* BR CP_IB1_BASE (aperture BR) */
    uint32_t ib1_rem;        /* BR CP_IB1_REM_SIZE */
};
/* CP_HW_ERROR detail (Linux a8xx_cp_hw_err_irq), read in the interrupt bottom half under the MMIO lock. */
struct A830CpFault {
    uint32_t global;                  /* CP_INTERRUPT_STATUS_GLOBAL */
    uint8_t pipes;                    /* bit p: pipe p reported a hardware or software fault */
    uint32_t hw[8],sw[8];             /* CP_HW_FAULT_STATUS_PIPE, CP_INTERRUPT_STATUS_PIPE of each reported pipe */
    uint32_t opcode[8],protect[8];    /* CP_SQE_STAT[1] when sw bit 8 (opcode error), CP_PROTECT_STATUS_PIPE when sw bit 10 */
};
/* Per-boot counters and records (never gates). */
struct A830CpRecord {
    uint32_t rptr_at_start,wptr_at_start;   /* CP_RB_RPTR/WPTR read in startRing */
    uint32_t sqe_cntl_readback;             /* CP_SQE_CNTL after the start write */
    uint32_t lpac_route;                    /* the LPAC S2CR the SMMU callback read */
    uint32_t gbif_halt,rbbm_gbif_halt;      /* the read-back of the halt clears in step 1 */
    uint32_t cx_busy_idle;                  /* GMUAO GPU_CX_BUSY_STATUS at the last idle */
    uint32_t p2s_status,hwcg_timeouts;      /* RBBM_CGC_P2S_STATUS, P2S polls that timed out */
    uint32_t idle_us;                       /* the last waitIdle's duration */
    uint32_t gbif_ack[3];                   /* recovery halt acknowledges: RBBM GX, client, arbiter */
    uint32_t hw_inits,cp_starts,secure_exits;
    uint32_t sgfsr_before,sgfsr_after;      /* annibale with the A830CpHealth hook: sGFSR around the SQE start */
};

class A830Cp final {
    A830CpIo io_{};
    A830CpSmmu smmu_{};
    A830CpHealth health_{};
    NativeAdrenoRing *ring_=nullptr;
    A830CpFailure failure_{};
    A830CpStall stall_{};
    A830CpRecord record_{};
    uint32_t aperture_=0xffffffffu;   /* cached CP_APERTURE_CNTL_HOST; unknown until the first write */
    uint32_t gmem_protect_=0;
    bool attached_=false,pwrup_patched_=false,io_error_=false,secure_=true;
    IOReturn fail(uint16_t step,uint16_t reason,uint32_t reg,uint64_t value,uint64_t expect,IOReturn result);
    IOReturn write(uint16_t step,uint32_t reg,uint32_t value);
    IOReturn read(uint16_t step,uint32_t reg,uint32_t *value);
    IOReturn write64(uint16_t step,uint32_t reg,uint64_t value);
    IOReturn writeChecked(uint16_t step,uint32_t reg,uint32_t value);
    IOReturn aperture(uint16_t step,uint32_t pipe);
    IOReturn pipeWrite(uint16_t step,uint32_t pipe,uint32_t reg,uint32_t value);
    IOReturn pipeRead(uint16_t step,uint32_t pipe,uint32_t reg,uint32_t *value);
    IOReturn barrier(uint16_t step);
    void lock();
    void unlock();
    uint64_t now() const;
    IOReturn initLocked(const A830HwInitConfig &);
    IOReturn checkStatus(uint16_t step);
    IOReturn globalFault(uint16_t step,uint32_t *sgfsr);
    IOReturn idleState(uint32_t target,bool *idle);
    IOReturn idle(uint32_t timeout_us,uint16_t step);
    IOReturn idleAnnibale(uint32_t polls,uint16_t step);
    void dumpLocked();
public:
    A830Cp()=default;
    A830Cp(const A830Cp &)=delete;
    A830Cp &operator=(const A830Cp &)=delete;
    /* Binds the MMIO callbacks, the ring this CP executes (attached or attached later, before startRing) and the SMMU check
     * (may be null: startCp then has no LPAC gate, for host tests only). No register access. */
    IOReturn attach(const A830CpIo *,NativeAdrenoRing *,const A830CpSmmu *smmu=nullptr);
    /* The annibale profile's optional hooks (copied; null clears); independent of attach. */
    void setHealth(const A830CpHealth *);
    /* S6 steps 1-17 (ARCHITECTURE 4.8) under the MMIO lock; the aperture is 0 at the end. Re-runnable (recovery). The
     * annibale profile writes annibale's list instead (see the top of this file) and ends with its status check (step 0x18,
     * outside the lock): an error bit is A830ReasonCpFault (A830ReasonHang for HANG_DETECT), a read-back that differs is
     * A830ReasonReadback at the register concerned. */
    IOReturn hwInit(const A830HwInitConfig &);
    /* One pipe register: aperture = pipe << 12, the write, aperture back to 0, under the MMIO lock. An access error is kept
     * in failure() and fails the next step that checks it. */
    void writePipe(uint8_t pipe,uint32_t reg,uint32_t value);
    IOReturn readPipe(uint8_t pipe,uint32_t reg,uint32_t *value);
    /* S4 helper: the CP image of a pinned SQE/AQE file (ARCHITECTURE 4.9): bytes [4, fw_bytes) into dst, the rest of dst
     * zeroed, then the caller's barrier. dst_bytes must hold the image (SQE 0x1B510 into 0x1C000, AQE 0x62F8 into 0x7000). */
    static IOReturn stageMicrocode(const uint8_t *fw,uint64_t fw_bytes,void *dst,size_t dst_bytes,size_t *copied);
    /* CP_SQE_INSTR_BASE = sqe_iova (0x100000) and, when aqe_iova != 0, CP_AQE_INSTR_BASE_0 = aqe_iova (0x180000); AQE_1 is
     * never written (no LPAC). 4 KiB aligned, below 2^48. annibale: each base followed by a barrier and read back equal. */
    IOReturn loadMicrocode(uint64_t sqe_iova,uint64_t aqe_iova);
    /* KGSL gen8_rb_start on a fresh ring (write index 0: NativeAdrenoRing::attach or ::recover cleared the ring words and
     * the memptrs page; anything else is kIOReturnNotReady): CP_RB_RPTR_ADDR = memptrs + 0, CP_RB_RPTR_ADDR_BV (0x808) =
     * memptrs + 8, CP_RB_CNTL = BUFSZ | BLKSZ 2 (0x20C for 32 KiB), CP_RB_BASE = ring; then reads CP_RB_RPTR/WPTR into
     * record() (no criterion). The IOVAs must be the attached ring's. Writes no memory.
     * annibale (9.7 steps 3-4): CP_RB_RPTR and CP_RB_WPTR are read first and must both be 0 (else kIOReturnNotReady,
     * A830ReasonUnexpectedState), then CP_RB_BASE, CP_RB_CNTL, CP_RB_RPTR_ADDR, CP_RB_RPTR_ADDR_BV, each half written,
     * fenced by a barrier and read back equal. */
    IOReturn startRing(uint64_t ring_iova,uint64_t ring_bytes,uint64_t memptrs_iova);
    template<class Buffer> IOReturn startRing(const Buffer &ring,const Buffer &memptrs)   /* NativeAdrenoGpuBuffer */
    {return startRing(ring.iova,ring.bytes,memptrs.iova);}
    /* The LPAC route gate and the sticky record (SMMU callback), CP_SQE_CNTL = 1 (read back only recorded), then
     * CP_THREAD_CONTROL(CONCURRENT_BIN_DISABLE) + CP_ME_INIT {0x14B, 3, 0x20000000, 2, pwrup lo, hi, BIT(31)} as 10 ring
     * words with a fenced WPTR write, then waitIdle(2 s). fence receives the ring index the CP must reach (10 on a fresh
     * ring). pwrup_iova (0x301000) may point at a zero page: the list is filled after the ZAP (patchPwrup).
     * annibale (9.7 steps 5-9): sGFSR sampled before the start and after its barrier (A830CpHealth; new bits are
     * A830ReasonSmmuFault), CP_SQE_CNTL must read back 1 (A830ReasonReadback, nothing written to the ring), and the wait is
     * annibale's criterion for at most 2000 polls of 100 us (200 ms). */
    IOReturn startCp(uint64_t pwrup_iova,uint32_t *fence);
    /* The 4.9 criterion, 100 us sleeps up to timeout_us: CP_RB_RPTR and the memptrs RPTR shadow equal the ring's write
     * index, RBBM_STATUS has no bit but bit 0, RBBM_INT_0_STATUS has no HANG_DETECT (bit 23). GPU_CX_BUSY_STATUS is only
     * recorded. kIOReturnTimeout leaves the reason in failure() (dumpStall gives the detail).
     * annibale (9.7 step 9), ceil(timeout_us / 100) polls with a 100 us sleep after each: every poll first runs the status
     * check (the A830CpHealth GMU hook, RBBM_INT_0_STATUS & 0x33C002C2, CP_INTERRUPT_STATUS_GLOBAL & 0x007F007F; any is fatal
     * at once, kIOReturnIOError), CP_RB_RPTR, CP_RB_RPTR_BV and both memptrs shadows must lie inside the ring (else fatal),
     * and the GPU is idle when CP_RB_RPTR and the BR shadow equal the write index, GPU_CX_BUSY_STATUS bit 23 is clear and
     * RBBM_STATUS & ~1 is 0, confirmed by one more status check. */
    IOReturn waitIdle(uint32_t timeout_us);
    /* The 4.9 timeout dump into stall() (MMIO lock, aperture BR/BV, back to 0) and, when status is not null, the S6/S7 page:
     * aux[0] = CP_RB_RPTR | CP_RB_WPTR << 32, aux[1] = RBBM_STATUS | BR CP_HW_FAULT_STATUS_PIPE << 32,
     * aux[2] = BR SQE PC | BV SQE PC << 32, aux[3] = BR CP_PROTECT_STATUS_PIPE | RBBM_INT unmasked shadow << 32.
     * (aux[4..5] stay for the ZAP row: x0/x1, step and WAITQ count.) The annibale profile also fills the annibale fields. */
    void dumpStall(Adreno830Status *status);
    /* S7 step 8: CP_SET_SECURE_MODE 0 through the ring (fenced WPTR), then waitIdle(timeout_us) (annibale: its criterion). */
    IOReturn exitSecure(uint32_t timeout_us);
    /* S7 step 9: RB_GC_GMEM_PROTECT (BR) = the non-context table's value (0x0C000000) once the GPU is non-secure; aperture 0. */
    IOReturn programGmemProtect();
    /* S7 step 10 (a8xx_patch_pwrup_reglist): reads the IFPC and pwrup lists (aperture 0) and the dynamic list for every pipe
     * BR..DDE_BV in its mask (aperture = pipe), then packs page (4096 bytes, the CPU view of GPU VA 0x301000) with
     * NativeAdrenoPwrup::buildGen8 and a barrier. */
    IOReturn patchPwrup(void *page);
    /* S7 step 11 (a8xx_set_hwcg on): RBBM_CGC_0_PC = 0x702, the AO HWCG table (GMU), RBBM_CLOCK_CNTL_GLOBAL = 1,
     * RBBM_CGC_GLOBAL_LOAD_CMD = 1, RBBM_CGC_P2S_TRIG_CMD = 1, RBBM_CGC_P2S_STATUS bit 0 polled 10 x 1 us, then
     * RBBM_CLOCK_CNTL_GLOBAL = 0. A P2S timeout is only counted (record().hwcg_timeouts) and, as in Linux and KGSL, leaves the
     * global clock override on (kIOReturnSuccess). Access errors are returned and kept in failure().
     * annibale (9.4): a barrier after the trigger, P2S polled 3 times with 1 us before each; without TXDONE the override stays
     * on and the result is kIOReturnTimeout (A830ReasonTimeout at RBBM_CGC_P2S_STATUS), as annibale treats it as fatal. */
    IOReturn enableHwcg();
    /* Clock gating off (a8xx_set_hwcg off): AO HWCG 0, RBBM_CLOCK_CNTL_GLOBAL = 1, RBBM_CGC_GLOBAL_LOAD_CMD = 0, and the GBIF
     * CX clock gating bit (GBIF_CX_CONFIG bit 0) cleared; for the recovery's diagnostics and the M13 experiments. */
    IOReturn disableHwcg();
    /* S7 steps 8-11 in order: exitSecure, programGmemProtect, patchPwrup (first time only; pwrup_page may be null to skip it),
     * enableHwcg. The OOB_GPU clear (step 12) is the GMU's. annibale (section 14 row 35): steps 8-10 only, the clock gating
     * stays as inherited in the first round. */
    IOReturn finishSecure(void *pwrup_page,uint32_t timeout_us);
    /* Recovery (ARCHITECTURE 4.13.4): CP_SQE_CNTL = 3 halts the SQE (Linux a8xx_recover when GX is on). */
    IOReturn haltSqe();
    /* Recovery: a8xx_bus_clear_pending_transactions with the GX side: RBBM_GBIF_HALT = 1 until RBBM_GBIF_HALT_ACK bit 0,
     * GBIF_HALT = 1 until GBIF_HALT_ACK bit 0, GBIF_HALT = 2 until bit 1, then GBIF_HALT = 0; each wait timeout_us at most
     * (100 ms, A830_T_GBIF_HALT_US). The acknowledges are recorded; a timeout is returned (the caller forces the GMU off anyway). */
    IOReturn haltGbif(uint32_t timeout_us);
    /* The watchdog sample (MMIO lock for the BR aperture). */
    IOReturn readProgress(A830CpProgress *);
    /* The CP_HW_ERROR detail (MMIO lock, apertures of the reported pipes, back to 0). */
    IOReturn readFault(A830CpFault *);
    bool attached() const {return attached_;}
    bool secure() const {return secure_;}                 /* true until exitSecure succeeded once */
    bool pwrupPatched() const {return pwrup_patched_;}
    uint32_t gmemProtect() const {return gmem_protect_;}
    const A830CpFailure &failure() const {return failure_;}
    const A830CpStall &stall() const {return stall_;}
    const A830CpRecord &record() const {return record_;}
    /* CP_ME_INIT payload word 0 (ARCHITECTURE 4.9): multiple contexts, error detection, default reset, no perfcounter
     * save/restore, power-up list with spinlock. */
    static uint32_t meInitMask() {return 0x0000014Bu;}
};
#endif

/* Input: hakios/devices/ace6/gpu/generated/Ace6GpuFirmwarePins.h */
// SPDX-License-Identifier: MIT
// Hashes only; vendor firmware stays outside the source repository.
#define ACE6_GPU_FW_GMU_BYTES 88896ULL
#define ACE6_GPU_FW_GMU_SHA256 {0x1a, 0xd8, 0x17, 0x5e, 0x6c, 0xd0, 0x1e, 0xa7, 0x6c, 0x64, 0xd2, 0x0b, 0x83, 0x60, 0x00, 0x38, 0xc5, 0x2d, 0xd2, 0x98, 0x44, 0xb4, 0x8d, 0x57, 0xb1, 0x1b, 0x76, 0x9b, 0x03, 0x88, 0x63, 0xa5}
#define ACE6_GPU_FW_SQE_BYTES 111892ULL
#define ACE6_GPU_FW_SQE_SHA256 {0x9c, 0x8f, 0x00, 0x9b, 0xea, 0x11, 0x2d, 0x7c, 0x06, 0xdd, 0x2c, 0xcb, 0x67, 0xe8, 0x89, 0x99, 0x94, 0x59, 0xe5, 0x3b, 0x92, 0xf0, 0xf4, 0x85, 0x9f, 0x5e, 0xa0, 0xdb, 0x06, 0x7a, 0xd6, 0xb5}
#define ACE6_GPU_FW_AQE_BYTES 25340ULL
#define ACE6_GPU_FW_AQE_SHA256 {0xf0, 0x4c, 0xb9, 0x7e, 0x1e, 0x62, 0x9b, 0x90, 0x03, 0xa2, 0x6c, 0x56, 0x70, 0xb8, 0xf7, 0xe5, 0xb7, 0xbf, 0xec, 0xa9, 0x5d, 0x35, 0xb2, 0xab, 0xd5, 0x81, 0xfd, 0x86, 0x72, 0xef, 0xed, 0x20}
#define ACE6_GPU_FW_ZAP_BYTES 12088ULL
#define ACE6_GPU_FW_ZAP_SHA256 {0xd6, 0x4b, 0xc7, 0xbd, 0x40, 0xd6, 0x21, 0x33, 0xed, 0xde, 0x89, 0x99, 0x1a, 0x6b, 0xd0, 0x3a, 0x53, 0x1c, 0xeb, 0x54, 0xb2, 0x59, 0xa3, 0x4b, 0x02, 0x97, 0xfa, 0x1e, 0x24, 0x40, 0xe0, 0xa3}

/* Input: hakios/devices/ace6/gpu/CpBufferLayout.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_BUFFER_LAYOUT_H
#define ACE6_CP_BUFFER_LAYOUT_H
#include <stdint.h>
/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/A830Regs.h */
/* SPDX-License-Identifier: MIT */
/*
 * A830Regs.h：A830（Gen8，chip id 0x44050001，DT "qcom,adreno-gpu-gen8-0-1"）/ SM8750 / 一加 13T PKX110
 * 的唯一寄存器头文件。驱动的每个模块（A830Smmu、A830Gmu、A830Hfi、A830Votes、A830Cp、A830Zap、A830Irq、
 * A830Fence、A830Dcvs、Adreno830Start、参数化后的 NativeAdreno* 与主机测试）都从这里取硬件事实。
 *
 * 由下列输入合并、去重、统一命名而来（docs/ARCHITECTURE.md 0.4、2.2；IMPLEMENTATION_PLAN M0）：
 *   docs/inputs/power-gmu/A830PowerGmuRegs.h  电源、时钟、GMU、HFI、RSCC、CX_MISC、RPMh 编码、超时
 *   docs/inputs/perf/a830_perf_regs.h         中断、忙计数、LLCC、DPU、面板
 *   docs/inputs/regs/a8xx_regs.txt、a8xx_gmu_regs.txt（Mesa 寄存器 XML 导出）与 ARCHITECTURE 第 4 节用到的
 *   CP/RBBM/UCHE/GBIF/SMMU/GMU 偏移和取值。
 * 只放硬件事实（地址、偏移、位、取值、编码、超时上限），不含流程代码；流程见 ARCHITECTURE 第 4 节。
 *
 * 来源标注（每组注释里写明）：
 *   [MESA] freedreno 寄存器 XML（MIT）：a6xx.xml、a6xx_gmu.xml、adreno_pm4.xml 的 A8XX 变体
 *   [KGSL] 本机型 KGSL gen8：gen8_reg.h、adreno_gen8*.c、adreno_hfi.h、kgsl_gmu_core.h、adreno-gpulist.h（gen8_0_1）
 *   [LNX]  Linux drm/msm a8xx_gpu.c、a6xx_gmu.c、a6xx_gpu.c、a8xx_catalog.c；iommu/arm-smmu.h；soc/qcom/llcc-qcom.c；dpu1
 *   [CLK]  Linux clk/qcom gpucc-sm8750.c、gcc-sm8750.c、gxclkctl-kaanapali.c
 *   [DT]   本机运行时设备树（live.dts）
 *   [HW]   本机实测（PKX110）；[SOC] 同 SoC 实测（annibale、hummer）
 *   [ARCH] docs/ARCHITECTURE.md 的取值（括号内为节号）；两个来源冲突时注释写明取哪个、为什么
 *   GPL 源码（KGSL、Linux）只用来核对事实，这里的名字、组织和注释都是自写的。
 *
 * 命名与约定：
 *   A8XX_<名>         GPU 地址空间的 dword 偏移（物理地址 = 0x03D00000 + 4×dword，ARCH 0.3）。GPU 块用 Mesa A8XX
 *                     的名字；GMU 块用 KGSL gen8 的 GMUCX_/GMUAO_ 写法（Mesa 的 GMU 名字按代际混用，A8XX 版本不全）；
 *                     CX_MISC 用 KGSL 的 GPU 空间偏移（0x27800 起）。名字带 _PIPE 的寄存器按管线分组，访问前先写
 *                     A8XX_CP_APERTURE_CNTL_HOST 选管线（ARCH 4.8），用完写回 0。
 *   reg64             <名> 是低 32 位，<名>_HI 是高 32 位（低地址 +1）；SMMU 的 64 位寄存器同理（字节 +4）。
 *   A8XX_RSCC_*       GPU RSCC 块内 dword 偏移（相对 0x03D50000）。
 *   A830_SMMU_*       GPU SMMU（MMU-500，0x03DA0000）块内字节偏移、位与取值。
 *   SM8750_GCC_*、SM8750_GPUCC_*  时钟控制器块内字节偏移。
 *   A830_*            本机/本驱动专有的取值、地址布局、编码、超时；SM8750_* 为 SoC 级窗口与非 GPU 块。
 *   位字段宏           <寄存器宏名>_<字段名>；取值宏 A830_<寄存器>_VALUE 或按用途命名。
 * 电源域：A8XX_RBBM_*、A8XX_CP_*、A8XX_UCHE_*、GRAS/RB/SP/TPL1 属 GX，只能在 OOB_GPU 应答且
 *   GMUCX_GFX_PWR_CLK_STATUS[1:0]==0 之后访问（ARCH 4.7.8），否则同步外部中止；GBIF（0x3C00 起）、GMU、RSCC、
 *   CX_MISC 属 CX，S1 第 9 步之后可访问（ARCH 4.2.2）。
 * 访问宽度：全部 32 位，唯一例外是 SMMU 的 TLBIVA/TLBIVAA/TLBIVAL/TLBIVAAL，必须单条 64 位存储（ARCH 4.5.2）。
 * 只记录、不作判据（ARCH 第 10 节）：sGFSR、CB FSR、CP_RB_RPTR/WPTR 初值、CP_SQE_CNTL 读回、GMU AO bit3/bit5、
 *   GMU2HOST bit23、GPU_CX_BUSY_STATUS、CX_MISC_GFX_PWR_CLK_STATUS、SW_FUSE_VALUE；这些宏的注释里标“只记录”。
 *
 * 不在这里的东西：非上下文表、保护表、GBIF CX 表、AO HWCG 表、双三次权重、pwrup/ifpc/dyn 表在生成的 A830HwInit.h；
 *   各 bin 档位表、DDR/CNOC/GMU 档表在 platform/sm8750/Sm8750GpuLevels.h（生成，经 Adreno830Board 传入）；
 *   SMC 功能号在 platform/sm8750/Sm8750Scm.h（SM8750_SCM_*）；apps DRV-2 的 TCS 布局在 platform/sm8750/Sm8750Rpmh.h。
 *
 * 本文件可独立用 C11 与 C++17（及内核的 gnu17、gnu++2b）编译，只依赖 <stdint.h>，不定义任何对象或函数。
 */
#ifndef A830_REGS_H
#define A830_REGS_H
#include <stdint.h>

#if defined(__cplusplus)
#define A830_STATIC_ASSERT(expr, why) static_assert((expr), why)
#else
#define A830_STATIC_ASSERT(expr, why) _Static_assert((expr), why)
#endif

/* ===================================================================================================================
 * 1. 物理窗口与地址换算 [DT][ARCH 0.3、3.2]
 *    运行期一律用 Adreno830Board 传入的窗口；这里的值是生成器与主机测试比对用的期望值，也是换算宏的基准。
 * =================================================================================================================== */
#define A830_GPU_PHYS                   0x03D00000ull  /* kgsl_3d0_reg_memory：GX 寄存器与 CX 侧 GBIF */
#define A830_GPU_BYTES                  0x00040000u
#define A830_GMU_PHYS                   0x03D37000ull  /* gmu@3d37000 "gmu"：GMU CX、GMU AO（经 dword 偏移换算） */
#define A830_GMU_BYTES                  0x00068000u
#define A830_GMU_AO_PHYS                0x03D40000ull  /* "gmu_ao_blk_dec0"（KGSL 单独映射；本驱动经 gmu 窗口访问 GMUAO） */
#define A830_GMU_AO_BYTES               0x00010000u
#define A830_RSCC_PHYS                  0x03D50000ull  /* GPU 节点 "rscc" */
#define A830_RSCC_BYTES                 0x00010000u
#define A830_CX_DBGC_PHYS               0x03D61000ull  /* "cx_dbgc" */
#define A830_CX_DBGC_BYTES              0x00003000u
#define A830_GX_GDSCR_PHYS              0x03D68024ull  /* gx_clkctl_gx_gdsc 的 GDSCR [DT][CLK] */
#define A830_GX_CFG_GDSCR_PHYS          0x03D68028ull  /* CFG_GDSCR = GDSCR + 4 */
#define A830_GPUCC_PHYS                 0x03D90000ull  /* clock-controller@3d90000 */
#define A830_GPUCC_BYTES                0x00009800u
#define A830_CX_MISC_PHYS               0x03D9E000ull  /* GPU 节点 "cx_misc" */
#define A830_CX_MISC_BYTES              0x00002000u
#define A830_SMMU_PHYS                  0x03DA0000ull  /* kgsl-smmu@3da0000 */
#define A830_SMMU_BYTES                 0x00040000u
#define A830_ZAP_PHYS                   0x9B09A000ull  /* gpu-microcode@9b09a000，no-map */
#define A830_ZAP_BYTES                  0x00002000u
#define SM8750_GCC_PHYS                 0x00100000ull
#define SM8750_GCC_BYTES                0x001F4200u
#define SM8750_RSC_DRV2_PHYS            0x16520000ull  /* apps_rsc "drv-2"：tcs-offset 0xD00、tcs-distance 0x2A0 [DT][HW] */
#define SM8750_RSC_DRV2_BYTES           0x00010000u
#define SM8750_CMD_DB_PHYS              0x81C60000ull  /* aop_cmd_db_region */
#define SM8750_CMD_DB_BYTES             0x00020000u
#define SM8750_SMEM_PHYS                0x81D00000ull  /* 只允许读 [0x1000,0x9E000) 与 [0x1FF000,0x200000) [HW] */
#define SM8750_SMEM_BYTES               0x00200000u
#define SM8750_QFPROM_PHYS              0x221C8000ull  /* qfprom 中含 GPU 速度档的页 */
#define SM8750_QFPROM_BYTES             0x00001000u
#define SM8750_QFPROM_GPU_SPEED_BIN     0x00000138u    /* gpu_speed_bin@138：reg <0x138 2>，bits [8:0] */
#define SM8750_GPU_SPEED_BIN_MASK       0x000001FFu
#define SM8750_AOSS_QMP_PHYS            0x0C300000ull  /* aoss_qmp 消息区 */
#define SM8750_AOSS_QMP_BYTES           0x00000400u
#define SM8750_IPCC_PHYS                0x00406000ull  /* ipcc_mproc */
#define SM8750_IPCC_BYTES               0x00001000u
#define SM8750_TSENS2_TM_PHYS           0x0C22A000ull  /* tsens2 第一段（TM） */
#define SM8750_TSENS2_TM_BYTES          0x000001FFu

/* GPU 空间 dword 偏移的换算。GMU 与 CX_MISC 的寄存器沿用 KGSL 的 GPU 空间偏移，经各自窗口访问。 */
#define A830_GPU_REG_BYTE(dw)           (4u * (uint32_t)(dw))                              /* GPU 窗口内字节偏移 */
#define A830_GPU_REG_PHYS(dw)           (A830_GPU_PHYS + 4ull * (uint64_t)(dw))            /* 物理地址 */
#define A830_GMU_WIN_DELTA              0x00037000u    /* A830_GMU_PHYS - A830_GPU_PHYS */
#define A830_GMU_REG_BYTE(dw)           (4u * (uint32_t)(dw) - A830_GMU_WIN_DELTA)         /* gmu 窗口内字节偏移 */
#define A830_CX_MISC_WIN_DELTA          0x0009E000u    /* A830_CX_MISC_PHYS - A830_GPU_PHYS */
#define A830_CX_MISC_REG_BYTE(dw)       (4u * (uint32_t)(dw) - A830_CX_MISC_WIN_DELTA)     /* cx_misc 窗口内字节偏移 */
#define A830_RSCC_REG_BYTE(dw)          (4u * (uint32_t)(dw))                              /* rscc 窗口内字节偏移 */
#define A830_RSCC_REG_PHYS(dw)          (A830_RSCC_PHYS + 4ull * (uint64_t)(dw))
#define A830_GPU_REG_IN_WINDOW(dw)      ((uint32_t)(dw) < A830_GPU_BYTES / 4u)
#define A830_GMU_REG_IN_WINDOW(dw)      ((uint32_t)(dw) >= A830_GMU_WIN_DELTA / 4u && \
                                         (uint32_t)(dw) < (A830_GMU_WIN_DELTA + A830_GMU_BYTES) / 4u)
#define A830_CX_MISC_REG_IN_WINDOW(dw)  ((uint32_t)(dw) >= A830_CX_MISC_WIN_DELTA / 4u && \
                                         (uint32_t)(dw) < (A830_CX_MISC_WIN_DELTA + A830_CX_MISC_BYTES) / 4u)

/* ===================================================================================================================
 * 2. RBBM [MESA][KGSL gen8_reg.h]（GX 域）
 * =================================================================================================================== */
#define A8XX_RBBM_GBIF_HALT             0x0000Au       /* GX 侧 GBIF 停机；bit0 = 停 GX 客户端 */
#define A8XX_RBBM_GBIF_HALT_ACK         0x0000Bu
#define A8XX_RBBM_STATUS                0x00012u
#define A8XX_RBBM_STATUS1               0x00013u       /* 超时转储 */
#define A8XX_RBBM_GFX_STATUS            0x00015u       /* 超时转储 */
#define A8XX_RBBM_INTERFACE_HANG_INT_CNTL 0x0002Fu
#define A8XX_RBBM_INT_CLEAR_CMD         0x00061u       /* 写 1 清 */
#define A8XX_RBBM_INT_0_MASK            0x00062u
#define A8XX_RBBM_INT_0_STATUS          0x0006Au       /* 屏蔽后的状态；未屏蔽影子见 A8XX_GMUAO_RBBM_INT_UNMASKED_STATUS_SHADOW */
#define A8XX_RBBM_SW_FUSE_INT_STATUS    0x00071u
#define A8XX_RBBM_SW_FUSE_INT_MASK      0x00072u
#define A8XX_RBBM_CLOCK_CNTL_GLOBAL     0x0009Au
#define A8XX_RBBM_CGC_GLOBAL_LOAD_CMD   0x0009Bu
#define A8XX_RBBM_CGC_P2S_TRIG_CMD      0x0009Cu
#define A8XX_RBBM_CGC_P2S_STATUS        0x0009Fu
#define A8XX_RBBM_CGC_0_PC              0x0010Bu
#define A8XX_RBBM_PERFCTR_GPU_BUSY_MASKED 0x0019Eu
#define A8XX_RBBM_PERFCTR_SRAM_INIT_STATUS 0x0019Fu    /* A7XX 是 0x50F */
#define A8XX_RBBM_PERFCTR_CP(i)         (0x001B0u + 2u * (uint32_t)(i))   /* reg64 数组，14 个；CP0 由 CP_PERFCTR_CP_SEL[0]=1 计周期 */
#define A8XX_RBBM_PERFCTR_CP_COUNT      14u
#define A8XX_RBBM_PERFCTR_SRAM_INIT_CMD 0x00449u       /* A7XX 是 0x50E */
#define A8XX_RBBM_PERFCTR_CNTL          0x00460u
#define A8XX_RBBM_SLICE_PERFCTR_CNTL    0x00500u
#define A8XX_RBBM_SLICE_INTERFACE_HANG_INT_CNTL 0x0058Fu
#define A8XX_RBBM_SLICE_PERFCTR_SRAM_INIT_CMD 0x005E8u
#define A8XX_RBBM_SECVID_TRUST_CNTL     0x0F400u       /* 决不直接写：ZAP 可用时受安全保护，写即 XPU 违规（ARCH 4.11） */
#define A8XX_RBBM_SECVID_TSB_TRUSTED_BASE 0x0F800u     /* reg64 */
#define A8XX_RBBM_SECVID_TSB_TRUSTED_BASE_HI 0x0F801u
#define A8XX_RBBM_SECVID_TSB_TRUSTED_SIZE 0x0F802u
#define A8XX_RBBM_SECVID_TSB_CNTL       0x0F803u

/* RBBM_INT_0_STATUS / _MASK / INT_CLEAR_CMD 的位 [MESA A6XX_RBBM_INT_0_MASK][KGSL GEN8_INT_*] */
#define A8XX_RBBM_INT_0_GPU_IDLE        (1u << 0)
#define A8XX_RBBM_INT_0_CP_AHB_ERROR    (1u << 1)
#define A8XX_RBBM_INT_0_ATB_ASYNCFIFO_OVERFLOW (1u << 6)
#define A8XX_RBBM_INT_0_GPC_ERROR       (1u << 7)
#define A8XX_RBBM_INT_0_CP_SW           (1u << 8)
#define A8XX_RBBM_INT_0_CP_HW_ERROR     (1u << 9)
#define A8XX_RBBM_INT_0_PM4CPINTERRUPT  (1u << 15)     /* 正常事件，只计数 */
#define A8XX_RBBM_INT_0_CP_RB_DONE_TS   (1u << 17)     /* 正常事件，只计数 */
#define A8XX_RBBM_INT_0_CP_CACHE_FLUSH_TS (1u << 20)   /* 环栅栏 CP_EVENT_WRITE7(CACHE_CLEAN|IRQ) 完成 */
#define A8XX_RBBM_INT_0_ATB_BUS_OVERFLOW (1u << 22)
#define A8XX_RBBM_INT_0_HANG_DETECT     (1u << 23)
#define A8XX_RBBM_INT_0_UCHE_OOB_ACCESS (1u << 24)
#define A8XX_RBBM_INT_0_UCHE_TRAP       (1u << 25)
#define A8XX_RBBM_INT_0_TSB_WRITE_ERROR (1u << 28)
#define A8XX_RBBM_INT_0_SW_FUSE_VIOLATION (1u << 29)
/* A8XX_INT_MASK = Linux A8XX_INT_MASK = KGSL GEN8_INT_MASK（ARCH 4.8 第 16 步）：位 1,6,7,8,9,15,17,20,22,23,24,25,28,29 */
#define A8XX_INT_MASK                   0x33D283C2u
/* 错误位：INT_MASK 去掉 bit15、bit17 两个正常事件与 bit20 栅栏（ARCH 4.12.3 第 4 步，含 bit8 CP_SW；
 * docs/inputs/perf 的 A8XX_INT_ERRORS 漏了 bit8，以 ARCH 为准） */
#define A8XX_INT_ERRORS                 0x33C003C2u
#define A8XX_INT_FATAL                  (A8XX_RBBM_INT_0_CP_HW_ERROR | A8XX_RBBM_INT_0_HANG_DETECT)  /* 上半部立即降掩码 */
#define A830_INT_MASK_FENCE_ONLY        A8XX_RBBM_INT_0_CP_CACHE_FLUSH_TS   /* 致命错误后只留栅栏中断：0x00100000 */

/* RBBM_STATUS [MESA A8XX]：空闲判据 = 除 bit0 外全 0，且 RBBM_INT_0_STATUS 的 HANG_DETECT 为 0（ARCH 4.9） */
#define A8XX_RBBM_STATUS_CP_AHB_BUSY_CX_MASTER (1u << 0)
#define A8XX_RBBM_STATUS_CP_BUSY        (1u << 2)
#define A8XX_RBBM_STATUS_GPU_BUSY_IGN_AHB (1u << 23)
#define A8XX_RBBM_STATUS_BUSY_MASK      (~A8XX_RBBM_STATUS_CP_AHB_BUSY_CX_MASTER)
#define A8XX_RBBM_CGC_P2S_STATUS_TXDONE (1u << 0)      /* 轮询上限 10 µs，超时只记录（ARCH 4.11 第 11 步） */
#define A8XX_RBBM_PERFCTR_SRAM_INIT_STATUS_DONE (1u << 0)
#define A8XX_RBBM_GBIF_HALT_GX          (1u << 0)

/* hw_init 取值（ARCH 4.8）[LNX a8xx hw_init][KGSL gen8_start] */
#define A8XX_RBBM_INTERFACE_HANG_INT_CNTL_EN (1u << 30)
#define A830_HANG_DETECT_CYCLES         0x00CFFFFFu    /* KGSL gen8_0_1 hang_detect_cycles */
#define A830_RBBM_INTERFACE_HANG_INT_CNTL_VALUE 0x40CFFFFFu
#define A830_RBBM_SLICE_INTERFACE_HANG_INT_CNTL_VALUE 0x40000000u
#define A830_RBBM_PERFCTR_GPU_BUSY_MASKED_VALUE 0xFFFFFFFFu
#define A830_RBBM_PERFCTR_CNTL_VALUE    0x00000001u    /* RBBM_PERFCTR_CNTL 与 RBBM_SLICE_PERFCTR_CNTL 都写 1 */
/* HWCG（ARCH 4.11 第 11 步） */
#define A830_RBBM_CGC_0_PC_VALUE        0x00000702u

/* ===================================================================================================================
 * 3. CP [MESA][KGSL gen8_reg.h]（GX 域）
 *    注意：Gen8 的 CP_SQE_CNTL 是 0x815，0x808 在 Gen8 上是 CP_RB_RPTR_ADDR_BV（A7XX 的 0x808 才是 SQE_CNTL），决不能写 0x808
 *    当作启动 SQE（ARCH 2.2、4.9）。
 * =================================================================================================================== */
#define A8XX_CP_RB_BASE                 0x00800u       /* reg64 */
#define A8XX_CP_RB_BASE_HI              0x00801u
#define A8XX_CP_RB_CNTL                 0x00802u
#define A8XX_CP_RB_RPTR_WR              0x00803u
#define A8XX_CP_RB_RPTR_ADDR            0x00804u       /* reg64：BR 的 RPTR 影子 = memptrs+0 */
#define A8XX_CP_RB_RPTR_ADDR_HI         0x00805u
#define A8XX_CP_RB_RPTR                 0x00806u       /* 启动前读到的值只记录 */
#define A8XX_CP_RB_WPTR                 0x00807u       /* 只用围栏写（ARCH 4.13.2） */
#define A8XX_CP_RB_RPTR_ADDR_BV         0x00808u       /* reg64：BV 的 RPTR 影子 = memptrs+8 */
#define A8XX_CP_RB_RPTR_ADDR_BV_HI      0x00809u
#define A8XX_CP_RB_RPTR_BV              0x0080Au
#define A8XX_CP_SMMU_STREAM_ID_LPAC     0x00814u       /* 非上下文表第一项，写 0x101：LPAC 用 SID1 取微码（ARCH 4.5.5） */
#define A8XX_CP_SQE_CNTL                0x00815u       /* 写 1 启动 SQE；读回只记录 */
#define A8XX_CP_SQE_INSTR_BASE          0x00816u       /* reg64 */
#define A8XX_CP_SQE_INSTR_BASE_HI       0x00817u
#define A8XX_CP_AQE_INSTR_BASE_0        0x00818u       /* reg64 */
#define A8XX_CP_AQE_INSTR_BASE_0_HI     0x00819u
#define A8XX_CP_AQE_INSTR_BASE_1        0x0081Au       /* reg64：只在开 LPAC 时写，首版不写 */
#define A8XX_CP_AQE_INSTR_BASE_1_HI     0x0081Bu
#define A8XX_CP_APERTURE_CNTL_HOST      0x0081Cu       /* 主机访问 _PIPE 寄存器前选管线；中断上半部从不碰 */
#define A8XX_CP_APERTURE_CNTL_GMU       0x0081Du
#define A8XX_CP_APERTURE_CNTL_CD        0x0081Eu
#define A8XX_CP_CP2GMU_STATUS           0x00822u       /* 超时转储；bit0 IFPC */
#define A8XX_CP_SCRATCH_GLOBAL(i)       (0x0082Au + (uint32_t)(i))        /* 4 个；[2] = 0x82C 存栅栏序号（A7XX 是 0x885） */
#define A8XX_CP_SCRATCH_GLOBAL_COUNT    4u
#define A8XX_CP_SCRATCH_PIPE(i)         (0x00830u + (uint32_t)(i))        /* 5 个，按管线 */
#define A8XX_CP_SCRATCH_PIPE_COUNT      5u
#define A8XX_CP_RL_ERROR_DETAILS_0      0x00840u       /* 超时转储 */
#define A8XX_CP_RL_ERROR_DETAILS_1      0x00841u
#define A8XX_CP_APRIV_CNTL_PIPE         0x0084Du
#define A8XX_CP_PROTECT_CNTL_PIPE       0x0084Eu       /* BR、BV 各写一次 */
#define A8XX_CP_PROTECT_STATUS_PIPE     0x0084Fu
#define A8XX_CP_PROTECT_GLOBAL(i)       (0x00850u + (uint32_t)(i))        /* 64 个；表来自 A830HwInit.h */
#define A8XX_CP_PROTECT_GLOBAL_COUNT    64u
#define A8XX_CP_PROTECT_PIPE(i)         (0x008A0u + (uint32_t)(i))        /* 16 个；只写 [15]（last span，BR、BV） */
#define A8XX_CP_PROTECT_PIPE_COUNT      16u
#define A8XX_CP_HW_FAULT_STATUS_PIPE    0x008B3u
#define A8XX_CP_HW_FAULT_STATUS_MASK_PIPE 0x008B4u
#define A8XX_CP_INTERRUPT_STATUS_GLOBAL 0x008B5u
#define A8XX_CP_INTERRUPT_STATUS_MASK_GLOBAL 0x008B6u
#define A8XX_CP_INTERRUPT_STATUS_PIPE   0x008B7u
#define A8XX_CP_INTERRUPT_STATUS_MASK_PIPE 0x008B8u
#define A8XX_CP_PIPE_STATUS_PIPE        0x008B9u
#define A8XX_CP_SQE_STATUS_PIPE         0x008BBu
#define A8XX_CP_PERFCTR_CP_SEL(i)       (0x008D0u + (uint32_t)(i))        /* 21 个 */
#define A8XX_CP_PERFCTR_CP_SEL_COUNT    21u
#define A8XX_CP_ALWAYS_ON_COUNTER       0x008E7u       /* reg64；S8 与 GMU AO 计数器比对（ARCH 1.3 第 5 条） */
#define A8XX_CP_ALWAYS_ON_COUNTER_HI    0x008E8u
#define A8XX_CP_SQE_STAT_ADDR_PIPE      0x008F0u       /* 超时转储 0–15 号 */
#define A8XX_CP_SQE_STAT_DATA_PIPE      0x008F1u
#define A8XX_CP_IB1_BASE                0x00900u       /* reg64，按管线（KGSL 名 CP_IB1_BASE_LO_PIPE）；看门狗读 BR */
#define A8XX_CP_IB1_BASE_HI             0x00901u
#define A8XX_CP_IB1_REM_SIZE            0x00902u
#define A8XX_CP_IB2_BASE                0x00904u       /* reg64，按管线 */
#define A8XX_CP_IB2_BASE_HI             0x00905u
#define A8XX_CP_IB2_REM_SIZE            0x00906u

/* CP_RB_CNTL [MESA AXXX_CP_RB_CNTL]：BUFSZ = log2(环字节/8)，BLKSZ = log2(块字节/8) */
#define A8XX_CP_RB_CNTL_BUFSZ(log2_qw)  ((uint32_t)(log2_qw) & 0x3Fu)
#define A8XX_CP_RB_CNTL_BLKSZ(log2_qw)  (((uint32_t)(log2_qw) & 0x3Fu) << 8)
#define A8XX_CP_RB_CNTL_NO_UPDATE       (1u << 27)     /* 不写 RPTR 影子；本驱动不用 */
#define A830_RING_BYTES                 0x00008000u    /* 32 KiB = 8192 dword */
#define A830_RING_DWORDS                (A830_RING_BYTES / 4u)
#define A830_RING_BLOCK_BYTES           32u
#define A830_CP_RB_CNTL_VALUE           0x0000020Cu    /* BUFSZ 12、BLKSZ 2（ARCH 4.9；KGSL GEN8_CP_RB_CNTL_DEFAULT） */
#define A830_CP_SQE_CNTL_START          0x00000001u

/* CP_APERTURE_CNTL_HOST [MESA a8xx_aperture_cntl]：PIPEID [15:12]、SLICEID [18:16]、USESLICEID bit23 */
#define A8XX_CP_APERTURE_CNTL_HOST_PIPE(p) (((uint32_t)(p) & 0xFu) << 12)
#define A8XX_PIPE_NONE                  0u             /* 写 0 即清 aperture */
#define A8XX_PIPE_BR                    1u
#define A8XX_PIPE_BV                    2u
#define A8XX_PIPE_LPAC                  3u             /* hw_init 跳过 */
#define A8XX_PIPE_AQE0                  4u
#define A8XX_PIPE_AQE1                  5u
#define A8XX_PIPE_DDE_BR                6u
#define A8XX_PIPE_DDE_BV                7u

/* CP_APRIV_CNTL_PIPE [MESA a6xx_cp_apriv_cntl] */
#define A8XX_CP_APRIV_ICACHE            (1u << 0)
#define A8XX_CP_APRIV_RBFETCH           (1u << 1)
#define A8XX_CP_APRIV_RBPRIVLEVEL       (1u << 2)
#define A8XX_CP_APRIV_RBRPWB            (1u << 3)
#define A8XX_CP_APRIV_SCRATCHWT         (1u << 4)
#define A8XX_CP_APRIV_CDREAD            (1u << 5)
#define A8XX_CP_APRIV_CDWRITE           (1u << 6)
#define A830_CP_APRIV_BR_VALUE          0x0000006Fu    /* BR：ICACHE|RBFETCH|RBPRIVLEVEL|RBRPWB|CDREAD|CDWRITE */
#define A830_CP_APRIV_VALUE             0x0000000Fu    /* BV、AQE0/1、DDE_BR/BV */

/* CP_PROTECT_CNTL_PIPE [MESA a8xx_cp_protect_cntl] 与保护表项编码 [LNX A6XX_PROTECT_*] */
#define A8XX_CP_PROTECT_CNTL_ACCESS_PROT_EN (1u << 0)
#define A8XX_CP_PROTECT_CNTL_ACCESS_FAULT_ON_VIOL_EN (1u << 1)
#define A8XX_CP_PROTECT_CNTL_LAST_SPAN_INF_RANGE (1u << 3)
#define A8XX_CP_PROTECT_CNTL_HALT_SQE_RANGE 0xFFFF0000u
#define A830_CP_PROTECT_CNTL_VALUE      0xFFFF000Bu
/* 表项：起始 dword [17:0]、长度（end-start）[30:18]、bit31 = 读写都禁止（0 = 允许读） */
#define A8XX_CP_PROTECT_REG(start, len, noaccess) \
    (((uint32_t)(start) & 0x3FFFFu) | (((uint32_t)(len) & 0x1FFFu) << 18) | ((noaccess) ? (1u << 31) : 0u))
#define A830_CP_PROTECT_LAST_VALUE      0x80027C02u    /* KGSL gen8_0_0 第 63 项，同时写 CP_PROTECT_PIPE[15] */

/* 中断掩码（ARCH 4.8 第 15、16 步）[MESA A8XX_CP_GLOBAL_INT_MASK 等] */
#define A8XX_CP_GLOBAL_INT_HWFAULT(p)   (1u << ((uint32_t)(p) - 1u))       /* p = A8XX_PIPE_BR..DDE_BV */
#define A8XX_CP_GLOBAL_INT_SWFAULT(p)   (1u << ((uint32_t)(p) + 15u))
#define A830_CP_INTERRUPT_STATUS_MASK_GLOBAL_VALUE 0x007F007Fu
#define A830_CP_INTERRUPT_STATUS_MASK_PIPE_VALUE   0x07E83F7Fu   /* CSF*WRAP、OPCODE/VSD/REGPROT/ILLEGAL/SMMU/VBIF、RTWROVF、LRZ* */
#define A830_CP_HW_FAULT_STATUS_MASK_PIPE_VALUE    0x0000077Fu   /* CSF*FAULT、SQEREADBURSTOVF、EVENTENGINEOVF、UCODEERROR */
#define A830_CP_SMMU_STREAM_ID_LPAC_VALUE 0x00000101u
#define A830_CP_PERFCTR_CP_SEL0_VALUE   0x00000001u    /* CP0 恒计周期 */

/* PM4 操作码与事件 [MESA adreno_pm4.xml，A7XX- 变体；A8XX 未改] */
#define A8XX_PM4_CP_NOP                 0x10u
#define A8XX_PM4_CP_WAIT_TIMESTAMP      0x14u
#define A8XX_PM4_CP_THREAD_CONTROL      0x17u
#define A8XX_PM4_CP_RESET_CONTEXT_STATE 0x1Fu
#define A8XX_PM4_CP_WAIT_FOR_IDLE       0x26u
#define A8XX_PM4_CP_WAIT_REG_MEM        0x3Cu
#define A8XX_PM4_CP_MEM_WRITE           0x3Du
#define A8XX_PM4_CP_INDIRECT_BUFFER     0x3Fu
#define A8XX_PM4_CP_EVENT_WRITE7        0x46u
#define A8XX_PM4_CP_ME_INIT             0x48u
#define A8XX_PM4_CP_SMMU_TABLE_UPDATE   0x53u          /* 按进程页表，M14 */
#define A8XX_PM4_CP_SET_MARKER          0x65u
#define A8XX_PM4_CP_SET_SECURE_MODE     0x66u
#define A8XX_PM4_CP_MEM_TO_MEM          0x73u
#define A8XX_EVENT_CCU_INVALIDATE_DEPTH 0x18u
#define A8XX_EVENT_CCU_INVALIDATE_COLOR 0x19u
#define A8XX_EVENT_LRZ_CACHE_FLUSH      0x26u          /* A5XX/A6XX 的 LRZ_FLUSH_INVALIDATE 同号 */
#define A8XX_EVENT_CACHE_CLEAN          0x31u          /* A6XX 的 0x31 是 CACHE_INVALIDATE */
#define A8XX_EVENT_CACHE_FLUSH7         0x32u
#define A8XX_EVENT_CACHE_INVALIDATE7    0x33u
#define A8XX_CP_EVENT_WRITE7_WRITE_SRC(v) (((uint32_t)(v) & 7u) << 20)
#define A8XX_CP_EVENT_WRITE7_WRITE_DST_ONCHIP (1u << 24)
#define A8XX_CP_EVENT_WRITE7_WRITE_ENABLED (1u << 27)
#define A8XX_CP_EVENT_WRITE7_IRQ        (1u << 31)
#define A8XX_CP_THREAD_BR               1u
#define A8XX_CP_THREAD_BV               2u
#define A8XX_CP_THREAD_BOTH             3u
#define A8XX_CP_THREAD_CONCURRENT_BIN_DISABLE (1u << 27)
#define A8XX_CP_THREAD_SYNC             (1u << 31)
#define A830_CP_SET_MARKER_IFPC_ENABLE  0x00000100u    /* 每次提交末尾（Linux a7xx_submit） */
#define A830_CP_SET_MARKER_IFPC_DISABLE 0x00000101u
#define A830_FENCE_EVENT                0x08000031u    /* CACHE_CLEAN|WRITE_ENABLED：BV 栅栏（ARCH 4.10） */
#define A830_FENCE_EVENT_IRQ            0x88000031u    /* 再加 IRQ：BR 栅栏，完成后 RBBM_INT_0 bit20 */

/* CP_INIT（ARCH 4.9）：环里一次写入 10 个 dword，完成判据 CP_RB_RPTR == 10 [LNX a8xx_cp_init][KGSL] */
#define A830_CP_THREAD_CONTROL_INIT     A8XX_CP_THREAD_CONCURRENT_BIN_DISABLE   /* 0x08000000 */
#define A830_CP_ME_INIT_DWORDS          7u
#define A830_CP_ME_INIT_MULTI_CONTEXT   (1u << 0)
#define A830_CP_ME_INIT_ERROR_DETECTION (1u << 1)
#define A830_CP_ME_INIT_DEFAULT_RESET   (1u << 3)
#define A830_CP_ME_INIT_NO_PERFCTR_SAVE (1u << 6)
#define A830_CP_ME_INIT_PWRUP_LIST      (1u << 8)
#define A830_CP_ME_INIT_FEATURES        0x0000014Bu
#define A830_CP_ME_INIT_HW_CONTEXTS     0x00000003u
#define A830_CP_ME_INIT_ERROR_DETECT    0x20000000u
#define A830_CP_ME_INIT_OPERATION_MODE  0x00000002u
#define A830_CP_ME_INIT_DYN_TRIPLETS    0x80000000u    /* 动态上电表是 {偏移, 值, 管线} 三元组 */
#define A830_CP_INIT_RING_DWORDS        10u            /* THREAD_CONTROL 2 + ME_INIT 8 */

/* ===================================================================================================================
 * 4. UCHE、GMEM、UBWC（ARCH 4.8 第 4–9 步、4.14.3–4.14.4）[MESA][LNX a8xx_set_ubwc_config][KGSL]
 * =================================================================================================================== */
#define A8XX_UCHE_WRITE_THRU_BASE       0x00E06u       /* reg64 */
#define A8XX_UCHE_WRITE_THRU_BASE_HI    0x00E07u
#define A8XX_UCHE_TRAP_BASE             0x00E08u       /* reg64 */
#define A8XX_UCHE_TRAP_BASE_HI          0x00E09u
#define A8XX_UCHE_CLIENT_PF             0x00E11u
#define A8XX_UCHE_CCHE_WRITE_THRU_BASE  0x00F04u       /* reg64 */
#define A8XX_UCHE_CCHE_WRITE_THRU_BASE_HI 0x00F05u
#define A8XX_UCHE_CCHE_TRAP_BASE        0x00F06u       /* reg64 */
#define A8XX_UCHE_CCHE_TRAP_BASE_HI     0x00F07u
#define A8XX_UCHE_CCHE_GC_GMEM_RANGE_MIN 0x00F08u      /* reg64 */
#define A8XX_UCHE_CCHE_GC_GMEM_RANGE_MIN_HI 0x00F09u
#define A8XX_SP_HLSQ_GC_GMEM_RANGE_MIN  0x0AE10u       /* reg64 */
#define A8XX_SP_HLSQ_GC_GMEM_RANGE_MIN_HI 0x0AE11u
#define A8XX_GRAS_NC_MODE_CNTL          0x08700u       /* BR、BV 各写 */
#define A8XX_RB_CCU_NC_MODE_CNTL        0x08E08u       /* BR */
#define A8XX_RB_GC_GMEM_PROTECT         0x08E09u       /* BR；退出安全模式后再写一次（ARCH 4.11 第 9 步） */
#define A8XX_RB_CONTEXT_SWITCH_GMEM_SAVE_RESTORE_ENABLE 0x08E50u   /* BR */
#define A8XX_RB_CMP_NC_MODE_CNTL        0x08F00u       /* BR */
#define A8XX_SP_NC_MODE_CNTL            0x0AE02u
#define A8XX_TPL1_NC_MODE_CNTL          0x0B604u
#define A8XX_TPL1_BICUBIC_WEIGHTS_TABLE(i) (0x0B606u + (uint32_t)(i))     /* 硬件 25 个，写前 20 个；值在 A830HwInit.h */
#define A8XX_TPL1_BICUBIC_WEIGHTS_TABLE_COUNT 25u
#define A830_TPL1_BICUBIC_WEIGHTS_WRITTEN 20u

#define A830_GMEM_BASE                  0x0000000004000000ull   /* uche_gmem_alignment 64 MiB；DeviceInfo.gmem_base */
#define A830_GMEM_BYTES                 0x00C00000u    /* 12 MiB */
#define A830_UCHE_TRAP_ADDR             0x0001FFFFFFFFF000ull   /* 超出 32 位输入，天然不可映射 */
#define A830_UCHE_CLIENT_PF_VALUE       0x00000081u    /* BIT(7) | 1 */
#define A830_RB_GC_GMEM_PROTECT_VALUE   0x0C000000u
#define A830_RB_CONTEXT_SWITCH_GMEM_SAVE_RESTORE_VALUE 0x00000001u

/* UBWC 5.0（DT qcom,ubwc-mode=5；ubwc_5_0_hbb16）：DeviceInfo 必须报同一组（ARCH 4.14.3） */
#define A830_UBWC_VERSION               5u
#define A830_HIGHEST_BANK_BIT           16u
#define A830_MIN_ACCESS_LENGTH          32u            /* 所以 min_acc_len_64b = 0 */
#define A830_UBWC_SWIZZLE               6u             /* 二级、三级 swizzle 都开（bit1|bit2） */
#define A830_UBWC_MACROTILE_MODE        1u
#define A830_UBWC_HBB                   (A830_HIGHEST_BANK_BIT - 13u)   /* 3 */
#define A830_UBWC_HBB_LO                (A830_UBWC_HBB & 3u)
#define A830_UBWC_HBB_HI                (A830_UBWC_HBB >> 2)
#define A830_UBWC_MODE_TAG              4u             /* qcom_ubwc_version_tag */
#define A830_UBWC_UAVFLAGPRD_INV        2u
#define A830_UBWC_AMSBC                 1u
#define A830_UBWC_RGB565_PREDICATOR     1u
#define A830_GRAS_NC_MODE_CNTL_VALUE    0x00000060u    /* hbb<<5 */
#define A830_RB_CCU_NC_MODE_CNTL_VALUE  0x00000006u    /* hbb_hi<<3 | hbb_lo<<1 */
#define A830_RB_CMP_NC_MODE_CNTL_VALUE  0x00020006u    /* mode<<15 | rgb565<<2 | amsbc<<1 */
#define A830_SP_NC_MODE_CNTL_VALUE      0x00000026u    /* uavflagprd_inv<<4 | hbb_lo<<1 */
#define A830_TPL1_NC_MODE_CNTL_VALUE    0x00000006u    /* hbb_lo<<1 */

/* ===================================================================================================================
 * 5. GBIF（CX 侧，GPU 空间）[MESA][KGSL gen8_0_0_gbif_cx_regs]
 * =================================================================================================================== */
#define A8XX_GBIF_CX_CONFIG             0x03C00u
#define A8XX_GBIF_SCACHE_CNTL0          0x03C01u
#define A8XX_GBIF_SCACHE_CNTL1          0x03C02u
#define A8XX_GBIF_QSB_SIDE(i)           (0x03C03u + (uint32_t)(i))        /* SIDE0..3 */
#define A8XX_GBIF_QSB_SIDE0             0x03C03u
#define A8XX_GBIF_QSB_SIDE3             0x03C06u
#define A8XX_GBIF_HALT                  0x03C45u
#define A8XX_GBIF_HALT_ACK              0x03C46u
#define A8XX_GBIF_HALT_CLIENT           (1u << 0)
#define A8XX_GBIF_HALT_ARB              (1u << 1)
#define A830_GBIF_HALT_BOOT_VALUE       (1u << 3)      /* GMU 启动前写 BIT(3)（KGSL gen8_gmu_register_config） */
#define A830_GBIF_CX_CONFIG_VALUE       0x20023000u
#define A830_GBIF_QSB_SIDE_VALUE        0x00071E20u
#define A830_GMU_MRC_GBIF_QOS_VALUE     0x00000033u
/* GBIF_SCACHE：GPU 用 LLCC 切片 SCID（M11）。CNTL1 = 5 个 6 位字段；CNTL0 = [15:10]、[21:16]、[27:22] 三个字段 | BIT(8)
 * [KGSL _llc_configure_gpu_scid] */
#define A8XX_GBIF_SCACHE_CNTL1_SCID(s) \
    ((((uint32_t)(s) & 0x3Fu) << 24) | (((uint32_t)(s) & 0x3Fu) << 18) | (((uint32_t)(s) & 0x3Fu) << 12) | \
     (((uint32_t)(s) & 0x3Fu) << 6) | ((uint32_t)(s) & 0x3Fu))
#define A8XX_GBIF_SCACHE_CNTL0_SCID(s) \
    ((((uint32_t)(s) & 0x3Fu) << 10) | (((uint32_t)(s) & 0x3Fu) << 16) | (((uint32_t)(s) & 0x3Fu) << 22) | (1u << 8))
#define A830_GBIF_SCACHE_CNTL1_SCID9    0x09249249u
#define A830_GBIF_SCACHE_CNTL0_SCID9    0x02492500u

/* ===================================================================================================================
 * 6. GMU（GPU 空间 dword，经 gmu 窗口：字节偏移 = 4×dword − 0x37000）[KGSL gen8_reg.h][MESA a6xx_gmu.xml A8XX][BIN]
 * =================================================================================================================== */
#define A8XX_GMU_CM3_ITCM_START         0x1B400u       /* 物理 0x3D6D000；GMU VA [0x0,0x4000) */
#define A8XX_GMU_CM3_DTCM_START         0x1C400u       /* 物理 0x3D71000；GMU VA [0x10004000,0x10008000) */
#define A8XX_GMU_TCM_DWORDS             0x01000u       /* ITCM、DTCM 各 16 KiB */
#define A8XX_GMU_DTCM_CORE_FW_VERSION   (A8XX_GMU_CM3_DTCM_START + 0xFF8u)   /* 0x1D3F8；本机 0x50010019 */
#define A8XX_GMU_DTCM_PWR_FW_VERSION    (A8XX_GMU_CM3_DTCM_START + 0xFFAu)   /* 本机 0x50000112 */
#define A8XX_GMU_DTCM_HFI_VERSION       (A8XX_GMU_CM3_DTCM_START + 0xFFCu)   /* 本机 0x20070001 = HFI 2.7.1 */
#define A8XX_GMUCX_ICACHE_CONFIG        0x1F400u
#define A8XX_GMUCX_DCACHE_CONFIG        0x1F401u
#define A8XX_GMUCX_SYS_BUS_CONFIG       0x1F40Fu
#define A8XX_GMUCX_MRC_GBIF_QOS_CTRL    0x1F50Bu
#define A8XX_GMUCX_PWR_COL_KEEPALIVE    0x1F7E4u
#define A8XX_GMUCX_PWR_COL_PREEMPTION_KEEPALIVE 0x1F7E5u
#define A8XX_GMUCX_GFX_PWR_CLK_STATUS   0x1F7E8u       /* GX 上电确认的门槛（ARCH 4.7.8） */
#define A8XX_GMUCX_RPMH_POWER_STATE     0x1F7E9u
#define A8XX_GMUCX_CX_FAL_INTF          0x1F7ECu
#define A8XX_GMUCX_CX_FALNEXT_INTF      0x1F7EDu
#define A8XX_GMUCX_CM3_SYSRESET         0x1F800u       /* 物理 0x3D7E000，gmu 窗口 +0x47000；1 = 复位 */
#define A8XX_GMUCX_CM3_BOOT_CONFIG      0x1F801u
#define A8XX_GMUCX_WDOG_CTRL            0x1F813u
#define A8XX_GMUCX_CM3_FW_INIT_RESULT   0x1F81Cu
#define A8XX_GMUCX_CM3_CFG              0x1F82Du
#define A8XX_GMUCX_AO_COUNTER_LO        0x1F840u       /* GetTimestamp：19.2 MHz，高-低-高读（ARCH 1.3 第 5 条） */
#define A8XX_GMUCX_AO_COUNTER_HI        0x1F841u
#define A8XX_GMUCX_HFI_CTRL_STATUS      0x1F980u
#define A8XX_GMUCX_HFI_QTBL_INFO        0x1F984u
#define A8XX_GMUCX_HFI_QTBL_ADDR        0x1F985u
#define A8XX_GMUCX_HFI_CTRL_INIT        0x1F986u
#define A8XX_GMUCX_GMU2HOST_INTR_SET    0x1F990u
#define A8XX_GMUCX_GMU2HOST_INTR_CLR    0x1F991u       /* 写 1 清 */
#define A8XX_GMUCX_GMU2HOST_INTR_INFO   0x1F992u       /* 原始状态，不受 MASK 影响 */
#define A8XX_GMUCX_GMU2HOST_INTR_MASK   0x1F993u       /* 1 = 屏蔽 */
#define A8XX_GMUCX_HOST2GMU_INTR_SET    0x1F994u       /* 只写：bit0 HFI 门铃，bit28..31 OOB */
#define A8XX_GMUCX_HOST2GMU_INTR_CLR    0x1F995u
#define A8XX_GMUCX_HOST2GMU_INTR_RAW_INFO 0x1F996u
#define A8XX_GMUCX_GENERAL_8            0x1F9C8u       /* 日志：GMU VA[31:12] | (字节/4K − 1) */
#define A8XX_GMUCX_GENERAL_9            0x1F9C9u       /* 日志写指针保留值，冷启动 0 */
#define A8XX_GMUCX_GENERAL_10           0x1F9CAu       /* GMU chip id */
#define A8XX_GMUCX_GENERAL_11           0x1F9CBu       /* VRB 地址（RB 模式不用） */
#define A8XX_GMUCX_POWER_COUNTER_ENABLE 0x1FC10u       /* A7XX 的 0x1F840 在 A8XX 上是 AO 计数器，不能照搬 */
#define A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_0 0x1FC40u
#define A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_1 0x1FC41u
#define A8XX_GMUCX_POWER_COUNTER_XOCLK_L_0 0x1FCA0u    /* DCVS 忙计数：19.2 MHz tick，先 H 再 L 再 H */
#define A8XX_GMUCX_POWER_COUNTER_XOCLK_H_0 0x1FCA1u
#define A8XX_GMUAO_AO_INTERRUPT_EN      0x23B03u
#define A8XX_GMUAO_AO_HOST_INTERRUPT_CLR 0x23B04u
#define A8XX_GMUAO_AO_HOST_INTERRUPT_STATUS 0x23B05u
#define A8XX_GMUAO_AO_HOST_INTERRUPT_MASK 0x23B06u
#define A8XX_GMUAO_RSCC_CONTROL_REQ     0x23B07u
#define A8XX_GMUAO_RSCC_CONTROL_ACK     0x23B08u
#define A8XX_GMUAO_CGC_MODE_CNTL        0x23B09u
#define A8XX_GMUAO_CGC_DELAY_CNTL       0x23B0Au
#define A8XX_GMUAO_CGC_HYST_CNTL        0x23B0Bu
#define A8XX_GMUAO_GPU_CX_BUSY_STATUS   0x23B0Cu       /* 只记录：bit30（KGSL gen8）与 bit23（Linux）【分歧】 */
#define A8XX_GMUAO_GPU_CX_BUSY_STATUS2  0x23B0Du
#define A8XX_GMUAO_GPU_CX_BUSY_MASK     0x23B0Eu
#define A8XX_GMUAO_AHB_FENCE_CTRL       0x23B10u
#define A8XX_GMUAO_AHB_FENCE_RANGE_0    0x23B11u
#define A8XX_GMUAO_AHB_FENCE_STATUS     0x23B13u       /* WPTR 围栏写检查：gmu 窗口 +0x57C4C */
#define A8XX_GMUAO_AHB_FENCE_STATUS_CLR 0x23B14u
#define A8XX_GMUAO_RBBM_INT_UNMASKED_STATUS_SHADOW 0x23B15u   /* 诊断看它，不看屏蔽后的 RBBM_INT_0_STATUS */

/* 位与取值 */
#define A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_GDSC_OFF (1u << 0)
#define A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_CLK_OFF  (1u << 1)
#define A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_OFF      0x00000003u   /* [1:0]==0 才算 GX 开 */
#define A830_GMU_RPMH_POWER_STATE_ACTIVE 0x0u
#define A830_GMU_RPMH_POWER_STATE_IFPC  0x3u
#define A830_GMU_RPMH_POWER_STATE_SLUMBER 0xFu          /* B6 先写 0xF */
#define A830_GMU_CX_FAL_VETO            0x1u            /* CX_FAL_INTF、CX_FALNEXT_INTF 写 1 */
#define A830_GMU_CM3_SYSRESET_ASSERT    0x1u
#define A830_GMU_CM3_SYSRESET_RELEASE   0x0u
#define A830_GMU_CM3_BOOT_CONFIG_VALUE  0x00000002u
#define A830_GMU_CM3_CFG_VALUE          0x00004052u
#define A830_GMU_CM3_CFG_NMI            (1u << 9)       /* 必须为 0 */
#define A830_GMU_FW_INIT_MASK           0x000001FFu     /* core 版本 > 0x20010004 的判据 */
#define A830_GMU_FW_INIT_READY          0x00000100u
#define A830_GMU_FW_INIT_NMI_MASK       0x00000E00u     /* 非 0 = GMU 复位/NMI 中，立即失败 */
#define A830_GMU_HFI_CTRL_STATUS_READY  (1u << 0)
#define A830_GMU_HFI_QTBL_INFO_VALUE    0x00000001u
#define A830_GMU_HFI_CTRL_INIT_VALUE    0x00000001u
#define A830_GMU_CACHE_CONFIG_VALUE     0x00000001u     /* ICACHE、DCACHE、SYS_BUS_CONFIG 都写 1 */
#define A830_GMU_CHIPID                 0x08000100u     /* GENERAL_10：ADRENO_GMU_REV(8.0.1) [KGSL] = gmu_chipid [LNX] = [BIN] */
#define A830_GMU_LOG_CFG(va, bytes)     (((uint32_t)(va) & 0xFFFFF000u) | (((uint32_t)(bytes) / 0x1000u - 1u) & 0xFFu))
#define A830_GMU_PWRCNT_XOCLK0_GPU_BUSY 0x00000020u     /* SELECT_XOCLK_0 [7:0] |= 0x20 */
#define A830_GMU_PWRCNT_XOCLK1_IFPC     0x00000004u     /* SELECT_XOCLK_1 [7:0] = 0x04 */
#define A830_GMU_PWRCNT_SELECT_MASK     0x000000FFu
#define A830_GMU_POWER_COUNTER_ENABLE_VALUE 0x00000001u
#define A830_GMU_CX_BUSY_MASK_VALUE     0xFF000000u
#define A830_GMU_CX_BUSY_KGSL           (1u << 30)      /* CXGXCPUBUSYIGNAHB [KGSL gen8] */
#define A830_GMU_CX_BUSY_LINUX          (1u << 23)      /* GPUBUSYIGNAHB [LNX] */
#define A830_GMU_CGC_MODE_VALUE         0x00020000u     /* KGSL gen8_ao_hwcg_regs */
#define A830_GMU_CGC_DELAY_VALUE        0x00010111u
#define A830_GMU_CGC_HYST_VALUE         0x00005555u
#define A830_GMU_RSCC_CONTROL_SLEEP     (1u << 0)
#define A830_GMU_RSCC_CONTROL_WAKE      (1u << 1)       /* ACK 也看 bit1 */

/* GMU2HOST_INTR_*（HFI 中断 336）[KGSL adreno_hfi.h][LNX] */
#define A830_GMU2HOST_MSGQ              (1u << 0)       /* HFI 消息到达；默认不开中断，HFI 等待用睡眠轮询 */
#define A830_GMU2HOST_SIDEMSGQ          (1u << 1)
#define A830_GMU2HOST_DBGQ              (1u << 2)
#define A830_GMU2HOST_CM3_FAULT         (1u << 15)      /* KGSL：致命 */
#define A830_GMU2HOST_CM3_FAULT_LINUX   (1u << 23)      /* Linux 定义：只记录（ARCH 1.3 第 13 条） */
#define A830_GMU2HOST_OOB_MASK          0xFFFF0000u     /* bit16..31 是 OOB 应答区 */
#define A830_GMU2HOST_MASK_RUN          0xFF7F7FF9u     /* 开放 bit1、bit2、bit15、bit23 */
#define A830_GMU2HOST_IRQ_CLEAR         0x00808006u     /* 336 上半部无条件写 CLR（ARCH 4.12.3） */
#define A830_HOST2GMU_HFI_DOORBELL      (1u << 0)

/* AO_HOST_INTERRUPT_*（GMU 中断 337）[KGSL kgsl_gmu_core.h] */
#define A830_GMU_AO_WDOG_BITE           (1u << 0)       /* 致命 */
#define A830_GMU_AO_RSCC_COMP           (1u << 1)
#define A830_GMU_AO_FENCE_ERR           (1u << 3)       /* 只记录 */
#define A830_GMU_AO_DBD_WAKEUP          (1u << 4)
#define A830_GMU_AO_HOST_AHB_BUS_ERR    (1u << 5)       /* 只记录 */
#define A830_GMU_AO_MASK_RUN            0xFFFFFFD6u     /* 开放 bit0、bit3、bit5 */

/* AHB 围栏（ARCH 1.3 第 12 条：默认 KGSL 下界 0x8A0，IFPC 关时不生效） */
#define A830_AHB_FENCE_RANGE(lo)        ((1u << 31) | (0x32u << 18) | ((uint32_t)(lo) & 0x3FFFFu))
#define A830_AHB_FENCE_RANGE_KGSL       0x80C808A0u
#define A830_AHB_FENCE_RANGE_LINUX      0x80C808C0u     /* Linux a8xx = [BIN] */
#define A830_AHB_FENCE_CTRL_ALLOW       0x0u
#define A830_AHB_FENCE_STATUS_WRITEDROPPED0 (1u << 0)
#define A830_AHB_FENCE_STATUS_WRITEDROPPED1 (1u << 1)
#define A830_AHB_FENCE_STATUS_CLR_VALUE 0x00000007u

/* OOB（gen8 非 legacy 位：set = BIT(30 − 2·req)，ack = BIT(31 − req)，clear = BIT(31 − 2·req)）[KGSL][LNX][BIN]
 * req 0 = GPU，1 = perfcounter；gen8 不支持 boot_slumber、dcvs（req ≥ 6）。set/clear 写 HOST2GMU_INTR_SET，
 * ack 在 GMU2HOST_INTR_INFO，处理完写 GMU2HOST_INTR_CLR 清除。 */
#define A830_OOB_REQ_GPU                0u
#define A830_OOB_REQ_PERFCNTR           1u
#define A830_OOB_SET(req)               (1u << (30u - 2u * (uint32_t)(req)))
#define A830_OOB_ACK(req)               (1u << (31u - (uint32_t)(req)))
#define A830_OOB_CLEAR(req)             (1u << (31u - 2u * (uint32_t)(req)))
#define A830_OOB_GPU_SET                (1u << 30)
#define A830_OOB_GPU_ACK                (1u << 31)
#define A830_OOB_GPU_CLEAR              (1u << 31)
#define A830_OOB_PERFCNTR_SET           (1u << 28)
#define A830_OOB_PERFCNTR_ACK           (1u << 30)
#define A830_OOB_PERFCNTR_CLEAR         (1u << 29)

/* ===================================================================================================================
 * 7. GPU RSCC（相对 0x03D50000 的 dword）[KGSL gen8_reg.h]
 *    主机不编程 RSCC 序列器与 PDC（ARCH 4.7）；只在强制关断、slumber、RSCC 唤醒时读这些状态。
 * =================================================================================================================== */
#define A8XX_RSCC_RSC_STATUS0_DRV0      0x00004u       /* 物理 0x3D50010 */
#define A8XX_RSCC_SEQ_BUSY_DRV0         0x00101u       /* 物理 0x3D50404 */
#define A8XX_RSCC_TCS0_DRV0_STATUS      0x0034Au       /* 物理 0x3D50D28 */
#define A8XX_RSCC_TCS_STRIDE            0x000A8u
#define A8XX_RSCC_TCS_COUNT             10u
#define A8XX_RSCC_TCS_DRV0_STATUS(n)    (A8XX_RSCC_TCS0_DRV0_STATUS + A8XX_RSCC_TCS_STRIDE * (uint32_t)(n))
#define A8XX_RSCC_TCS_IDLE              (1u << 0)
/* Mesa 表（docs/inputs/regs/a8xx_gmu_regs.txt）写的是 0x346 起，那是 A6XX/A7XX 第一版的位置；A740 族与 A8XX 要再加
 * 4（Linux a6xx_gmu_rpmh_off 的 seqmem_off），等于 KGSL gen8 的 0x34A。 */
#define A8XX_RSCC_MESA_TCS_DELTA        4u
#define A830_RSCC_SLEEP_DONE            (1u << 16)      /* RSC_STATUS0_DRV0：A830 用 bit16，A840/A850 族用 bit30 [LNX] */

/* ===================================================================================================================
 * 8. CX_MISC（KGSL 的 GPU 空间 dword；经 cx_misc 窗口：字节偏移 = 4×dword − 0x9E000）[KGSL][MESA A6XX_CX_MISC]
 * =================================================================================================================== */
#define A8XX_CX_MISC_CX_AHB_AON_CNTL    0x27810u       /* 物理 0x3D9E040；..0x27814 依次 AON/GMU/CP/VBIF_SMMU/HOST（M13） */
#define A8XX_CX_MISC_CX_AHB_GMU_CNTL    0x27811u
#define A8XX_CX_MISC_CX_AHB_CP_CNTL     0x27812u
#define A8XX_CX_MISC_CX_AHB_VBIF_SMMU_CNTL 0x27813u
#define A8XX_CX_MISC_CX_AHB_HOST_CNTL   0x27814u
#define A8XX_CX_MISC_INT_CLEAR_CMD      0x27831u       /* 可选：写全 1 */
#define A8XX_CX_MISC_INT_0_MASK         0x27833u       /* 可选：只开 bit31 GPU_CC 限频事件（INTID 112） */
#define A8XX_CX_MISC_INT_0_STATUS       0x27834u
#define A8XX_CX_MISC_TCM_RET_CNTL       0x27839u       /* 只读（A830 由 AOP 管），不写 */
#define A8XX_CX_MISC_AO_COUNTER_LO      0x27880u       /* S4 第一步用 CNTVCT 播种，每次开机一次（ARCH 4.4.2） */
#define A8XX_CX_MISC_AO_COUNTER_HI      0x27881u
#define A8XX_CX_MISC_GFX_PWR_CLK_STATUS 0x27883u       /* 只记录：bit3 GX_GDSC_POWER_OFF，bit4 GX_CLK_OFF；不作门槛 */
#define A8XX_CX_MISC_SW_FUSE_VALUE      0x27C00u       /* 只记录：SCM 之后读 */
#define A8XX_CX_MISC_SW_FUSE_FREQ_LIMIT_STATUS 0x27C05u /* 只记录：[8:0] FINALFREQLIMIT，bit24 SOFTSKUDISABLED */
#define A8XX_CX_MISC_INT_GPU_CC_IRQ     (1u << 31)
#define A8XX_CX_MISC_SW_FUSE_FASTBLEND  (1u << 0)
#define A8XX_CX_MISC_SW_FUSE_LPAC       (1u << 1)
#define A8XX_CX_MISC_SW_FUSE_RAYTRACING (1u << 2)
#define A8XX_CX_MISC_GFX_PWR_CLK_STATUS_GX_GDSC_OFF (1u << 3)
#define A8XX_CX_MISC_GFX_PWR_CLK_STATUS_GX_CLK_OFF  (1u << 4)
#define A8XX_CX_MISC_FREQ_LIMIT_MASK    0x000001FFu
#define A8XX_CX_MISC_SOFT_SKU_DISABLED  (1u << 24)
/* CX_AHB_*_CNTL = ADRENO_AHB_CNTL_DEFAULT（bit8/9/11/12）| 超时 log2(周期) [4:0]。ARCH 4.4.2 写 0x1B12（超时 2^18 周期）；
 * KGSL 对 gen8_0_1（hub 200 MHz、NOC 超时 3410 µs）按公式算出 19，即 0x1B13。两者都短于 NOC 超时、长于 1 ms 下限，
 * 这里按 ARCH 取 0x1B12，M13 实现时再定（见报告的未决问题）。 */
#define A8XX_CX_MISC_CX_AHB_CNTL_DEFAULT 0x00001B00u
#define A8XX_CX_MISC_CX_AHB_CNTL_TIMEOUT(log2_cycles) ((uint32_t)(log2_cycles) & 0x1Fu)
#define A830_CX_AHB_CNTL_VALUE          0x00001B12u

/* ===================================================================================================================
 * 9. 时钟与电源：GCC（相对 0x00100000）、GPUCC（相对 0x03D90000）、GX clkctl [CLK][HW]
 *    上电序列在 platform/sm8750/Sm8750GpuPower.c（其内部常量与此一致）；这里供断电、强制关断与主机测试引用。
 * =================================================================================================================== */
#define SM8750_GCC_GPLL0_MODE           0x00000u       /* bit31 LOCK_DET；本机 L[15:0]=0x1F、ALPHA[15:0]=0x4000 = 600 MHz */
#define SM8750_GCC_GPLL0_L_VAL          0x00010u
#define SM8750_GCC_GPLL0_ALPHA_VAL      0x00014u
#define SM8750_GCC_APCS_CLOCK_BRANCH_ENA_VOTE 0x52000u /* bit15 gcc_gpu_gpll0_clk_src，bit16 gcc_gpu_gpll0_div_clk_src */
#define SM8750_GCC_APCS_GPLL_ENA_VOTE   0x52020u       /* bit0 GPLL0 投票（系统持有，不碰） */
#define SM8750_GCC_GPU_CFG_AHB_CBCR     0x71004u       /* 关键常开，只置位；带 hwcg，CLK_OFF 不可作判据 */
#define SM8750_GCC_GPU_GEMNOC_GFX_CBCR  0x71010u       /* HALT_VOTED + hwcg；本机读到 0x80000003，因 HW_CTL 放行 [HW] */
#define SM8750_GCC_DDRSS_GPU_AXI_CBCR   0x71150u       /* HALT_SKIP，只置位 */
#define SM8750_GCC_GPLL0_VOTE_GPU       ((1u << 15) | (1u << 16))
#define SM8750_GPUCC_PLL0_MODE          0x0000u        /* bit0 OUTCTRL，bit2 RESET_N，bit31 LOCK_DET */
#define SM8750_GPUCC_PLL0_OPMODE        0x0004u        /* 0 STANDBY，1 RUN */
#define SM8750_GPUCC_PLL0_L_VAL         0x0010u
#define SM8750_GPUCC_PLL0_ALPHA_VAL     0x0014u
#define SM8750_GPUCC_PLL0_USER_CTL      0x0018u        /* 使能后 |= 0x7 */
#define SM8750_GPUCC_PLL0_USER_CTL_U    0x001Cu
#define SM8750_GPUCC_PLL0_CONFIG_CTL    0x0020u
#define SM8750_GPUCC_PLL0_CONFIG_CTL_U  0x0024u
#define SM8750_GPUCC_PLL0_CONFIG_CTL_U1 0x0028u
#define SM8750_GPUCC_HLOS1_VOTE_SMMU_CBCR 0x7000u      /* HALT_VOTED */
#define SM8750_GPUCC_XO_BCR             0x9000u
#define SM8750_GPUCC_RSCC_XO_AON_CBCR   0x9004u        /* 关键：只置位，不回读 */
#define SM8750_GPUCC_CXO_AON_CBCR       0x9008u        /* 关键：只置位，置位后读到 0x80000000 [HW] */
#define SM8750_GPUCC_DEMET_CBCR         0x9010u        /* HALT_VOTED；Linux/KGSL 不开，首版沿用实测（ARCH 1.3 第 14 条） */
#define SM8750_GPUCC_GX_BCR             0x905Cu
#define SM8750_GPUCC_GX_AHB_FF_CBCR     0x9064u        /* 关键：只置位 */
#define SM8750_GPUCC_CX_BCR             0x907Cu        /* bit0=1 表示处于复位 */
#define SM8750_GPUCC_CX_GDSCR           0x9080u
#define SM8750_GPUCC_CX_CFG_GDSCR       0x9084u        /* bit16 POWER_UP_COMPLETE，bit15 POWER_DOWN_COMPLETE */
#define SM8750_GPUCC_CX_GDS_HW_CTRL     0x9094u        /* bit31 PWR_ON：上电轮询只看这里 [HW] */
#define SM8750_GPUCC_AHB_CBCR           0x90BCu        /* HALT_DELAY：置位后延时 10 µs，不轮询 */
#define SM8750_GPUCC_SLEEP_CBCR         0x90CCu        /* 关键：只置位 */
#define SM8750_GPUCC_CX_GMU_CBCR        0x90D4u
#define SM8750_GPUCC_CXO_CBCR           0x90E4u
#define SM8750_GPUCC_HUB_CX_INT_CBCR    0x90E8u
#define SM8750_GPUCC_GMU_BCR            0x9314u
#define SM8750_GPUCC_GMU_CMD_RCGR       0x9318u        /* CFG = +4；500 MHz：CFG=0x201（源 2 = PLL0_OUT_EVEN，/1） */
#define SM8750_GPUCC_CB_BCR             0x93A0u
#define SM8750_GPUCC_CB_CBCR            0x93A4u        /* 关键：只置位 */
#define SM8750_GPUCC_RSCC_HUB_AON_CBCR  0x93A8u        /* 关键：只置位 */
#define SM8750_GPUCC_FAST_HUB_BCR       0x93E4u
#define SM8750_GPUCC_HUB_AON_CBCR       0x93E8u        /* HALT_VOTED（可选，同 demet） */
#define SM8750_GPUCC_HUB_CMD_RCGR       0x93ECu        /* CFG = +4；200 MHz：CFG=0x505（源 5 = GPLL0，/3） */
#define SM8750_RCG_CFG_OFFSET           0x0004u        /* CFG_RCGR = CMD_RCGR + 4 */
#define SM8750_GPUCC_PLL0_L_VALUE       0x00440034u    /* L=0x34、CAL_L=0x44：VCO 1000 MHz，EVEN 500 MHz */
#define SM8750_GPUCC_PLL0_ALPHA_VALUE   0x00001555u
#define SM8750_GPUCC_PLL0_USER_CTL_VALUE 0x00000400u   /* EVEN 后分频 /2 */
#define SM8750_GPUCC_PLL0_USER_CTL_U_VALUE 0x00000002u
#define SM8750_GPUCC_PLL0_CONFIG_CTL_VALUE 0x19660387u
#define SM8750_GPUCC_PLL0_CONFIG_CTL_U_VALUE 0x098060A0u
#define SM8750_GPUCC_PLL0_CONFIG_CTL_U1_VALUE 0xB416CB20u
#define SM8750_GPUCC_PLL0_OUTPUTS       0x00000007u    /* USER_CTL |= 0x7 */
#define SM8750_GPUCC_GMU_RCG_CFG_500MHZ 0x00000201u
#define SM8750_GPUCC_HUB_RCG_CFG_200MHZ 0x00000505u
#define SM8750_CBCR_ENABLE              (1u << 0)
#define SM8750_CBCR_HW_CTL              (1u << 1)      /* hwcg 开：跳过 halt 检查 */
#define SM8750_CBCR_NOC_FSM_STATUS(v)   (((uint32_t)(v) >> 28) & 7u)   /* == SM8750_CBCR_NOC_FSM_ON 视为已开 */
#define SM8750_CBCR_NOC_FSM_ON          2u
#define SM8750_CBCR_CLK_OFF             (1u << 31)
#define SM8750_RCG_CMD_UPDATE           (1u << 0)
#define SM8750_RCG_CMD_ROOT_EN          (1u << 1)
#define SM8750_RCG_CMD_ROOT_OFF         (1u << 31)
#define SM8750_RCG_CFG_MASK             0x0010371Fu    /* SRC_DIV[4:0] | SRC_SEL[10:8] | MODE[13:12] | HW_CLK_CTRL[20] */
#define SM8750_GDSC_SW_COLLAPSE         (1u << 0)
#define SM8750_GDSC_HW_CONTROL          (1u << 1)
#define SM8750_GDSC_SW_OVERRIDE         (1u << 2)
#define SM8750_GDSC_RETAIN_FF_ENABLE    (1u << 11)
#define SM8750_GDSC_WAIT_FIELDS_MASK    0x00FFF000u
#define SM8750_GDSC_CX_WAIT_VALUES      0x00228000u    /* EN_REST=2、EN_FEW=2、CLK_DIS=8（gpu_cc_cx_gdsc）[CLK][HW] */
#define SM8750_GDSC_CX_WRITE_MASK       0x00FFF007u    /* 写 CX GDSCR 时的掩码（ARCH 4.2.1 第 4 步） */
#define SM8750_GDSC_PWR_ON              (1u << 31)
#define SM8750_GDSC_CFG_POWER_UP_COMPLETE (1u << 16)
#define SM8750_GDSC_CFG_POWER_DOWN_COMPLETE (1u << 15)   /* GX 强制关断时轮询 CFG_GDSCR 的这一位（ARCH 4.7.9 第 6 步） */
#define SM8750_PLL_MODE_OUTCTRL         (1u << 0)
#define SM8750_PLL_MODE_RESET_N         (1u << 2)
#define SM8750_PLL_MODE_LOCK_DET        (1u << 31)
#define SM8750_PLL_OPMODE_RUN           1u

/* ===================================================================================================================
 * 10. GPU SMMU（ARM MMU-500，0x03DA0000，块内字节偏移）[LNX arm-smmu.h][SOC][ARCH 4.5]
 *     全局空间由 Gunyah 仿真：写可能被忽略、回读只记录；SMR/S2CR 路由与 CB 的 SCTLR.M 才是功能门槛。
 * =================================================================================================================== */
#define A830_SMMU_PAGE_BYTES            0x1000u
#define A830_SMMU_GR0_SCR0              0x000u
#define A830_SMMU_GR0_SACR              0x010u
#define A830_SMMU_GR0_IDR0              0x020u
#define A830_SMMU_GR0_IDR1              0x024u
#define A830_SMMU_GR0_IDR2              0x028u
#define A830_SMMU_GR0_SGFAR             0x040u         /* 64 位：低 +0x40，高 +0x44 */
#define A830_SMMU_GR0_SGFAR_HI          0x044u
#define A830_SMMU_GR0_SGFSR             0x048u         /* 只记录：读到的值写回清除，复读也只记录 */
#define A830_SMMU_GR0_SGFSRRESTORE      0x04Cu
#define A830_SMMU_GR0_SGFSYNR0          0x050u
#define A830_SMMU_GR0_SGFSYNR1          0x054u
#define A830_SMMU_GR0_SGFSYNR2          0x058u
#define A830_SMMU_GR0_STLBGSYNC         0x070u
#define A830_SMMU_GR0_STLBGSTATUS       0x074u
#define A830_SMMU_GR0_SMR(n)            (0x800u + 4u * (uint32_t)(n))       /* 物理 0x3DA0800 + 4n */
#define A830_SMMU_GR0_S2CR(n)           (0xC00u + 4u * (uint32_t)(n))       /* 物理 0x3DA0C00 + 4n */
#define A830_SMMU_GR1                   0x1000u                              /* 物理 0x3DA1000 */
#define A830_SMMU_GR1_CBAR(n)           (A830_SMMU_GR1 + 4u * (uint32_t)(n))
#define A830_SMMU_GR1_CBFRSYNRA(n)      (A830_SMMU_GR1 + 0x400u + 4u * (uint32_t)(n))   /* 低 16 位 = 故障 SID */
#define A830_SMMU_GR1_CBA2R(n)          (A830_SMMU_GR1 + 0x800u + 4u * (uint32_t)(n))
/* 上下文 bank：CBn = (全局页数 + n) × 4 KiB，全局页数 = 2 << IDR1[30:28]；SM8750 为 32 页，CB0 0x3DC0000、CB2 0x3DC2000 */
#define A830_SMMU_GLOBAL_PAGES(idr1)    (2u << (((uint32_t)(idr1) >> 28) & 7u))
#define A830_SMMU_CB_OFF(global_pages, n) (((uint32_t)(global_pages) + (uint32_t)(n)) * A830_SMMU_PAGE_BYTES)
#define A830_SMMU_CB_SCTLR              0x000u
#define A830_SMMU_CB_ACTLR              0x004u
#define A830_SMMU_CB_RESUME             0x008u
#define A830_SMMU_CB_TCR2               0x010u
#define A830_SMMU_CB_TTBR0              0x020u         /* 64 位；SCTLR.M=0 时可拆两次 32 位写 */
#define A830_SMMU_CB_TTBR0_HI           0x024u
#define A830_SMMU_CB_TTBR1              0x028u
#define A830_SMMU_CB_TTBR1_HI           0x02Cu
#define A830_SMMU_CB_TCR                0x030u         /* 先于 TTBR 写 */
#define A830_SMMU_CB_CONTEXTIDR         0x034u
#define A830_SMMU_CB_MAIR0              0x038u
#define A830_SMMU_CB_MAIR1              0x03Cu
#define A830_SMMU_CB_PAR                0x050u
#define A830_SMMU_CB_FSR                0x058u         /* 只记录（复位时写 1 清）；中断处理按 FAULT 掩码判断 */
#define A830_SMMU_CB_FSRRESTORE         0x05Cu
#define A830_SMMU_CB_FAR                0x060u         /* 64 位 */
#define A830_SMMU_CB_FAR_HI             0x064u
#define A830_SMMU_CB_FSYNR0             0x068u
#define A830_SMMU_CB_FSYNR1             0x06Cu
#define A830_SMMU_CB_TLBIVA             0x600u         /* 64 位：必须单条 64 位存储（写即失效） */
#define A830_SMMU_CB_TLBIVAA            0x608u         /* 64 位：同上 */
#define A830_SMMU_CB_TLBIASID           0x610u         /* 32 位 */
#define A830_SMMU_CB_TLBIALL            0x618u         /* 32 位 */
#define A830_SMMU_CB_TLBIVAL            0x620u         /* 64 位：必须单条 64 位存储 */
#define A830_SMMU_CB_TLBIVAAL           0x628u         /* 64 位：同上 */
#define A830_SMMU_CB_TLBSYNC            0x7F0u
#define A830_SMMU_CB_TLBSTATUS          0x7F4u

/* sCR0 / sACR / IDR [LNX][SOC 实测值] */
#define A830_SMMU_SCR0_CLIENTPD         (1u << 0)      /* = 1 时拒绝启动（所有流旁路） */
#define A830_SMMU_SCR0_GFRE             (1u << 1)
#define A830_SMMU_SCR0_GFIE             (1u << 2)
#define A830_SMMU_SCR0_USFCFG           (1u << 10)     /* = 0 时记录警告 */
#define A830_SMMU_SACR_CACHE_LOCK       (1u << 26)     /* MMU-500：= 1 时写回清零后的值，回读只记录 */
#define A830_SMMU_IDR0_S1TS             (1u << 30)
#define A830_SMMU_IDR0_SMS              (1u << 27)
#define A830_SMMU_IDR0_CTTW             (1u << 14)
#define A830_SMMU_IDR0_NUMSMRG(v)       ((uint32_t)(v) & 0xFFu)
#define A830_SMMU_IDR1_PAGESIZE_64K     (1u << 31)     /* 必须为 0（4K 页） */
#define A830_SMMU_IDR1_NUMPAGENDXB(v)   (((uint32_t)(v) >> 28) & 7u)
#define A830_SMMU_IDR1_NUMS2CB(v)       (((uint32_t)(v) >> 16) & 0xFFu)
#define A830_SMMU_IDR1_NUMCB(v)         ((uint32_t)(v) & 0xFFu)
#define A830_SMMU_IDR2_PTFS_4K          (1u << 12)
#define A830_SMMU_IDR2_OAS(v)           (((uint32_t)(v) >> 4) & 0xFu)
#define A830_SMMU_IDR2_IAS(v)           ((uint32_t)(v) & 0xFu)            /* 第二级输入（IPA）位数，不约束第一级上下文 */
#define A830_SMMU_IDR2_UBS(v)           (((uint32_t)(v) >> 8) & 0xFu)     /* 上游总线位数 = 第一级上下文输入上限（套件按它检查） */
#define A830_SMMU_OAS_BITS(enc)         ((enc) == 0u ? 32u : (enc) == 1u ? 36u : (enc) == 2u ? 40u : \
                                         (enc) == 3u ? 42u : (enc) == 4u ? 44u : 48u)
#define A830_SMMU_OUTPUT_BITS_MAX       40u            /* NativeAdrenoGpuContext 的上限；SM8750 实际 36 */
#define A830_SMMU_SCR0_SM8750           0x002E0406u    /* [SOC] 开机值 */
#define A830_SMMU_IDR0_SM8750           0x4C017E18u    /* [SOC] S1TS、SMS、CTTW，NUMSMRG 24，无硬件 ATOS */
#define A830_SMMU_IDR1_SM8750           0x40000015u    /* [SOC] 4K 页，NUMPAGENDXB 4，NUMCB 21，NUMS2CB 0 */
#define A830_SMMU_IDR2_SM8750           0x00005511u    /* [SOC] IAS = OAS = 36 位，UBS = 48 位 */
#define A830_SMMU_SGFSR_USF             (1u << 1)      /* 未识别流（例如漏了 SID1）；结合 CP 是否挂住判断 */

/* SMR / S2CR（15 位流 ID）[LNX][ARCH 4.5.3–4.5.5] */
#define A830_SMMU_SMR_VALID             (1u << 31)
#define A830_SMMU_SMR_ID_MASK           0x00007FFFu
#define A830_SMMU_SMR(sid, mask)        (A830_SMMU_SMR_VALID | (((uint32_t)(mask) & 0x7FFFu) << 16) | ((uint32_t)(sid) & 0x7FFFu))
#define A830_SMMU_SMR_MASK_OF(smr)      (((uint32_t)(smr) >> 16) & 0x7FFFu)
#define A830_SMMU_SMR_COVERS(smr, sid)  ((((uint32_t)(smr) & A830_SMMU_SMR_VALID) != 0u) && \
    (((((uint32_t)(smr) ^ (uint32_t)(sid)) & 0x7FFFu) & ~A830_SMMU_SMR_MASK_OF(smr)) == 0u))
#define A830_SMMU_S2CR_CBNDX(v)         ((uint32_t)(v) & 0xFFu)
#define A830_SMMU_S2CR_SHCFG_NSH        (3u << 8)
#define A830_SMMU_S2CR_TYPE(v)          (((uint32_t)(v) >> 16) & 3u)
#define A830_SMMU_S2CR_TYPE_TRANS       0u
#define A830_SMMU_S2CR_TYPE_BYPASS      1u
#define A830_SMMU_S2CR_TYPE_FAULT       2u
#define A830_SMMU_S2CR_TYPE_MASK        0x00030000u
#define A830_SMMU_S2CR_PRIVCFG(v)       (((uint32_t)(v) >> 24) & 3u)
#define A830_SMMU_S2CR_FAULT_NSH        0x00020300u    /* 认领：FAULT|SHCFG=NSH；读回 (v & TYPE_MASK) == 0x20000 */
#define A830_SMMU_S2CR_TRANS_NSH(cb)    (0x00000300u | ((uint32_t)(cb) & 0xFFu))   /* 路由：translate|NSH|cb */
#define A830_SMMU_S2CR_CHECK_MASK       0x030303FFu    /* PRIVCFG|TYPE|SHCFG|CBNDX：读回按它比 */
#define A830_SMMU_S2CR_BOOT_SM8750      0x03000018u    /* [SOC][HW] 开机 24 个 S2CR 都是它（因 SMR 无效而不生效） */

/* CBAR / CBA2R / SCTLR / TCR2 / TCR / MAIR / FSR（ARCH 4.5.4 表） */
#define A830_SMMU_CBAR_TYPE_S1_TRANS_S2_BYPASS (1u << 16)
#define A830_SMMU_CBAR_S1_MEMATTR_WB    (0xFu << 12)
#define A830_SMMU_CBAR_S1_BPSHCFG_NSH   (3u << 8)
#define A830_SMMU_CBAR_VALUE            0x0001F300u    /* S1 翻译 S2 旁路、MEMATTR=WB、BPSHCFG=NSH、VMID 0 */
#define A830_SMMU_CBA2R_VA64            (1u << 0)
#define A830_SMMU_SCTLR_M               (1u << 0)
#define A830_SMMU_SCTLR_TRE             (1u << 1)
#define A830_SMMU_SCTLR_AFE             (1u << 2)
#define A830_SMMU_SCTLR_CFRE            (1u << 5)
#define A830_SMMU_SCTLR_CFIE            (1u << 6)
#define A830_SMMU_SCTLR_HUPCF           (1u << 8)
#define A830_SMMU_SCTLR_ASIDPNE         (1u << 12)     /* [SOC] 不保留 */
#define A830_SMMU_SCTLR_ENABLE          0x00001167u    /* 终止模式；中断前提 CFIE */
#define A830_SMMU_SCTLR_READBACK        0x00000167u    /* 读回容忍 bit12 为 0 */
#define A830_SMMU_TCR2_PASIZE_36        1u
#define A830_SMMU_TCR2_AS               (1u << 4)      /* 16 位 ASID */
#define A830_SMMU_TCR2_TBI0             (1u << 5)      /* [SOC] 只读为 1：读回容忍 bit5/6 */
#define A830_SMMU_TCR2_TBI1             (1u << 6)
#define A830_SMMU_TCR2_SEP_UPSTREAM     (7u << 15)
#define A830_SMMU_TCR2_VALUE            0x00038011u
#define A830_SMMU_TCR_T0SZ(n)           ((uint32_t)(n) & 0x3Fu)
#define A830_SMMU_TCR_EPD0              (1u << 7)
#define A830_SMMU_TCR_IRGN0(v)          (((uint32_t)(v) & 3u) << 8)
#define A830_SMMU_TCR_ORGN0(v)          (((uint32_t)(v) & 3u) << 10)
#define A830_SMMU_TCR_SH0(v)            (((uint32_t)(v) & 3u) << 12)
#define A830_SMMU_TCR_TG0_4K            (0u << 14)
#define A830_SMMU_TCR_T1SZ(n)           (((uint32_t)(n) & 0x3Fu) << 16)
#define A830_SMMU_TCR_A1                (1u << 22)
#define A830_SMMU_TCR_EPD1              (1u << 23)     /* GPU 运行后 CB0 的 EPD1 会被清（推测 SQE 经 aperture 写），巡检容忍 */
#define A830_SMMU_TCR_IRGN1(v)          (((uint32_t)(v) & 3u) << 24)
#define A830_SMMU_TCR_ORGN1(v)          (((uint32_t)(v) & 3u) << 26)
#define A830_SMMU_TCR_SH1(v)            (((uint32_t)(v) & 3u) << 28)
#define A830_SMMU_TCR_TG1_4K            (2u << 30)
#define A830_SMMU_RGN_WBWA              1u
#define A830_SMMU_SH_IS                 3u
#define A830_SMMU_TCR_CB0_VALUE         0xB5A03520u    /* T0SZ=T1SZ=32、WBWA、IS、4K/4K、EPD1=1（上半区空表保护） */
#define A830_SMMU_TCR_CB2_VALUE         0x80803520u    /* T0SZ=32、WBWA、IS、TG1=4K、EPD1=1 */
#define A830_SMMU_MAIR_IDX_NC           0u             /* 0x44 */
#define A830_SMMU_MAIR_IDX_WB           1u             /* 0xFF */
#define A830_SMMU_MAIR0_VALUE           0x0000FF44u    /* 与套件 ArmSmmu4KResult.mair 一致 */
#define A830_SMMU_FSR_TF                (1u << 1)
#define A830_SMMU_FSR_AFF               (1u << 2)
#define A830_SMMU_FSR_PF                (1u << 3)
#define A830_SMMU_FSR_EF                (1u << 4)
#define A830_SMMU_FSR_TLBMCF            (1u << 5)
#define A830_SMMU_FSR_TLBLKF            (1u << 6)
#define A830_SMMU_FSR_ASF               (1u << 7)
#define A830_SMMU_FSR_UUT               (1u << 8)
#define A830_SMMU_FSR_FORMAT_MASK       (3u << 9)      /* 读到 0x400 是格式字段，不是故障 */
#define A830_SMMU_FSR_SS                (1u << 30)     /* 仅 stall 模式：写 RESUME=1 终止事务 */
#define A830_SMMU_FSR_MULTI             (1u << 31)
#define A830_SMMU_FSR_FAULT_MASK        0xC00001FEu    /* 有效故障位，也是复位时写 1 清的值 */
#define A830_SMMU_RESUME_TERMINATE      1u
#define A830_SMMU_TLBSTATUS_SACTIVE     (1u << 0)
#define A830_SMMU_TLBI_ALL_VALUE        0xFFFFFFFFu    /* TLBIALL 写入值（ARCH 4.5.4 第 12 步） */
#define A830_SMMU_TLBI_PAGE_LIMIT       512u           /* ≤512 页逐页 TLBIVAL，更多用 TLBIASID（ARCH 4.6.4） */
#define A830_SMMU_TTBR(asid, pa)        ((((uint64_t)(asid) & 0xFFFFull) << 48) | ((uint64_t)(pa) & 0x0000FFFFFFFFFFFFull))
#define A830_SMMU_TLBIVA_VALUE(iova, asid) ((((uint64_t)(iova) >> 12) & 0x00000FFFFFFFFFFFull) | \
                                            (((uint64_t)(asid) & 0xFFFFull) << 48))
#define A830_SMMU_ACTLR_DEFAULT         0x00000303u    /* [SOC] 可写回；pagani-gpu-actlr 可改 */
#define A830_SMMU_ACTLR_DT              0x0000032Bu    /* DT qcom,actlr；作者写它并要求原样读回而失败 */
#define A830_SMMU_APERTURE_ARG(cb)      (0xFFFF0000u | ((uint32_t)(cb) & 0xFFFFu))   /* CP_SMMU_APERTURE 的 x2；x3..x5 = 0xFFFFFFFF */
/* 流与 bank（板级输入的期望值，ARCH 1.3 第 1、3 条）：ASID = CB 号 + 1 */
#define A830_SID_GPU                    0u             /* gfx3d_user */
#define A830_SID_LPAC                   1u             /* gfx3d_lpac：必须路由到 CB0，否则 BR/BV 卡在 PC 0xE3/0x4A */
#define A830_SID_GMU                    5u
#define A830_SMMU_SLOT_GPU              0u
#define A830_SMMU_SLOT_LPAC             3u
#define A830_SMMU_SLOT_GMU              1u
#define A830_SMMU_SLOT_RESERVED         2u             /* 留给 TZ 的安全流，顺延时跳过 */
#define A830_SMMU_CB_GPU                0u
#define A830_SMMU_CB_GMU                2u             /* 避开 CB1（annibale 写 CB1 触发同步外部中止） */
#define A830_SMMU_ASID(cb)              ((uint32_t)(cb) + 1u)

/* ===================================================================================================================
 * 11. GPU 地址空间（CB0）、PTE 与 memptrs（ARCH 4.6、4.13.1）
 * =================================================================================================================== */
#define A830_GPU_VA_SQE                 0x0000000000100000ull  /* 0x0–0xFFFFF 不映射（空指针保护） */
#define A830_GPU_VA_SQE_BYTES           0x0001C000u
#define A830_GPU_VA_AQE                 0x0000000000180000ull
#define A830_GPU_VA_AQE_BYTES           0x00007000u
#define A830_GPU_VA_RING                0x0000000000200000ull  /* 按大小对齐 */
#define A830_GPU_VA_RING_BYTES          A830_RING_BYTES
#define A830_GPU_VA_MEMPTRS             0x0000000000300000ull
#define A830_GPU_VA_PWRUP               0x0000000000301000ull
#define A830_GPU_VA_SCRATCH             0x0000000000302000ull
#define A830_GPU_VA_KERNEL_PAGE_BYTES   0x00001000u            /* memptrs、pwrup、scratch 各一页 */
#define A830_GPU_VA_GMEM                A830_GMEM_BASE         /* 0x0400_0000–0x04BF_FFFF：严禁映射 */
#define A830_GPU_VA_CLIENT_BASE         0x0000000020000000ull
#define A830_GPU_VA_CLIENT_END_4G       0x0000000100000000ull  /* pagani-gpu-va=4 与默认的退路：4 GiB 光圈（不含） */
#define A830_GPU_VA_CLIENT_END_2G       0x0000000080000000ull  /* pagani-gpu-va=2 回退 */
#define A830_GPU_VA_CLIENT_END_16G      0x0000000400000000ull  /* 默认（pagani-gpu-va=16）：34 位输入（须 IDR2.UBS ≥ 34 位，SM8750 为 48），32 个客户端窗口 */
#define A830_GPU_VA_UCHE_TRAP           A830_UCHE_TRAP_ADDR
/* PTE（4K 页描述符；ARCH 4.6.3） */
#define A830_PTE_PAGE                   0x3ull                 /* bits[1:0] = 0b11 */
#define A830_PTE_ATTRINDX(i)            (((uint64_t)(i) & 7ull) << 2)
#define A830_PTE_AP_EL0                 (1ull << 6)            /* AP[1]：非特权可访问 */
#define A830_PTE_AP_RDONLY              (1ull << 7)            /* AP[2] */
#define A830_PTE_SH_OUTER               (2ull << 8)
#define A830_PTE_SH_INNER               (3ull << 8)
#define A830_PTE_AF                     (1ull << 10)
#define A830_PTE_NG                     (1ull << 11)           /* 必须置 1 */
#define A830_PTE_PXN                    (1ull << 53)
#define A830_PTE_XN                     (1ull << 54)
#define A830_PTE_USER_RW_NC             0x0060000000000E43ull  /* WC 缓冲、GPU 写的导入页 */
#define A830_PTE_USER_RO_NC             0x0060000000000EC3ull
#define A830_PTE_KERNEL_RW_NC           0x0060000000000E03ull  /* memptrs、pwrup、scratch */
#define A830_PTE_KERNEL_RO_NC           0x0060000000000E83ull  /* ring */
#define A830_PTE_UCODE                  0x0000000000000EC3ull  /* 只读、可执行、非特权可读 */
#define A830_PTE_COHERENT_RO            0x0060000000000FC7ull  /* WB+IS */
#define A830_PTE_COHERENT_RW            0x0060000000000F47ull
/* memptrs 页（Linux struct msm_rbmemptrs 布局） */
#define A830_MEMPTRS_RPTR               0x00u                  /* BR RPTR 影子 */
#define A830_MEMPTRS_FENCE              0x04u                  /* BR 完成序号 */
#define A830_MEMPTRS_BV_RPTR            0x08u
#define A830_MEMPTRS_BV_FENCE           0x0Cu
#define A830_MEMPTRS_STATS              0x10u
/* 本机钉选固件的尺寸（只供校验与测试；哈希在 DEV/scripts/data/sm8750-gpu-inputs.json） */
#define A830_FW_HEADER_BYTES            4u                     /* SQE/AQE 文件去掉首 4 字节再拷 */
#define A830_SQE_FW_FILE_BYTES          111892u                /* gen80000_sqe.fw */
#define A830_SQE_IMAGE_BYTES            (A830_SQE_FW_FILE_BYTES - A830_FW_HEADER_BYTES)   /* 0x1B510 */
#define A830_AQE_FW_FILE_BYTES          25340u                 /* gen80000_aqe.fw */
#define A830_AQE_IMAGE_BYTES            (A830_AQE_FW_FILE_BYTES - A830_FW_HEADER_BYTES)   /* 0x62F8 */
#define A830_GMU_FW_FILE_BYTES          88896u                 /* gen80000_gmu.bin */
#define A830_ZAP_FW_FILE_BYTES          12088u                 /* gen80000_zap.mbn = 0x2F38 */
#define A830_ZAP_PAS_ID                 13u
#define A830_ZAP_MEM_SETUP_BYTES        0x00001000u            /* PAS_MEM_SETUP(13, 0x9B09A000, 0x1000) */
#define A830_ZAP_METADATA_BYTES         0x00000FCCu            /* [0,0x94) + [0x2000,0x2F38) */

/* ===================================================================================================================
 * 12. GMU 地址空间（CB2，经 SID5）与固件格式（ARCH 4.7.1–4.7.2）[KGSL gen8_gmu_parse_fw]
 * =================================================================================================================== */
#define A830_GMU_VA_ITCM                0x00000000u            /* TCM，寄存器写入，不映射 */
#define A830_GMU_ITCM_BYTES             0x00004000u
#define A830_GMU_VA_DTCM                0x10004000u            /* TCM，寄存器写入，不映射 */
#define A830_GMU_DTCM_BYTES             0x00004000u
#define A830_GMU_VA_PERSIST             0x60000000u            /* 覆盖两块 PERSIST（各 4K），只在首次分配时清零 */
#define A830_GMU_PERSIST_BYTES          0x00004000u
#define A830_GMU_VA_LOG                 0x60004000u            /* 16 KiB（Linux/作者）；KGSL 用 64 KiB */
#define A830_GMU_LOG_BYTES              0x00004000u
#define A830_GMU_VA_HFI                 0x60008000u            /* 队列表 + 3 个队列 */
#define A830_GMU_HFI_BYTES              0x00004000u
#define A830_GMU_VA_DEBUG               0x60400000u            /* 28 KiB，固件不要求，不分配 */
#define A830_GMU_FW_BLOCK_HDR_BYTES     16u                    /* {u32 addr, size, type, value} */
#define A830_GMU_FW_TYPE_PREALLOC       1u                     /* size==0 的元数据块：GMU VA addr 处要 value 字节 */
#define A830_GMU_FW_TYPE_PREALLOC_PERSIST 7u
#define A830_GMU_FW_PAD_VALUE           0xEFBEADDEu            /* 数据块的 type/value 填充值，忽略 */
#define A830_GMU_ITCM_BOOT_WORD0        0x10007F80u            /* 引导桩初始 SP；ITCM 前 4 字 0x10007F80 0x105 0x145 0x159 */
#define A830_GMU_ITCM_BOOT_WORD1        0x00000105u            /* 复位向量 */
#define A830_GMU_CORE_FW_VERSION        0x50010019u            /* 5.1.25 */
#define A830_GMU_PWR_FW_VERSION         0x50000112u
#define A830_GMU_HFI_VERSION            0x20070001u            /* HFI 2.7.1 */
#define A830_GMU_VER_MAJOR(v)           (((uint32_t)(v) >> 28) & 0xFu)
#define A830_GMU_VER_MINOR(v)           (((uint32_t)(v) >> 16) & 0xFFFu)
#define A830_GMU_VER_STEP(v)            ((uint32_t)(v) & 0xFFFFu)
#define A830_GMU_CORE_NEW_INIT_AFTER    0x20010004u            /* core 大于它：FW_INIT_RESULT 用 (v & 0x1FF) == 0x100 */
#define A830_GMU_HFI_TABLE_FORMAT_MIN   0x20060001u            /* HFI ≥ 它：H2F_MSG_TABLE 表格式 */
#define A830_GMU_HFI_V5_MINOR_ABOVE     4u                     /* HFI 小版本 > 4：FEATURE/GET/SET 应答为 v5 格式 */

/* ===================================================================================================================
 * 13. HFI（共享内存在 GMU VA 0x60008000，16 KiB）[KGSL adreno_hfi.h、adreno_gen8_hfi.c][LNX a6xx_hfi.*][ARCH 4.7.5–4.7.6]
 * =================================================================================================================== */
#define A830_HFI_HDR(id, type, dwords, seq) \
    ((((uint32_t)(seq) & 0xFFFu) << 20) | (((uint32_t)(type) & 0xFu) << 16) | \
     (((uint32_t)(dwords) & 0xFFu) << 8) | ((uint32_t)(id) & 0xFFu))
#define A830_HFI_HDR_ID(h)              ((uint32_t)(h) & 0xFFu)
#define A830_HFI_HDR_DWORDS(h)          (((uint32_t)(h) >> 8) & 0xFFu)     /* 含头，最大 255 */
#define A830_HFI_HDR_TYPE(h)            (((uint32_t)(h) >> 16) & 0xFu)
#define A830_HFI_HDR_SEQ(h)             (((uint32_t)(h) >> 20) & 0xFFFu)
#define A830_HFI_HDR_RECORD             (1u << 19)              /* 比较 ACK 头前两边都先清掉 */
#define A830_HFI_MSG_CMD                0u
#define A830_HFI_MSG_ACK                1u
/* 消息号（H2F 主机发，F2H 固件发）。不发 INIT(0)、FW_VER(1)、PERF_TBL(4)（只属 legacy 或 HFI < 2.6.1） */
#define A830_HFI_H2F_BW_VOTE_TBL        3u
#define A830_HFI_H2F_ACD_TBL            7u
#define A830_HFI_H2F_CLX_TBL            8u
#define A830_HFI_H2F_START              10u
#define A830_HFI_H2F_FEATURE_CTRL       11u
#define A830_HFI_H2F_GET_VALUE          12u
#define A830_HFI_H2F_SET_VALUE          13u
#define A830_HFI_H2F_CORE_FW_START      14u
#define A830_HFI_H2F_TABLE              15u
#define A830_HFI_H2F_GX_BW_PERF_VOTE    30u
#define A830_HFI_H2F_FW_HALT            32u
#define A830_HFI_H2F_PREPARE_SLUMBER    33u
#define A830_HFI_F2H_MEM_ALLOC          20u             /* RB 模式不支持：收到即以原因码 22 失败 */
#define A830_HFI_F2H_ERR                100u            /* {hdr, code, data[16]}，致命 */
#define A830_HFI_F2H_DEBUG              101u
#define A830_HFI_F2H_LOG_BLOCK          102u
#define A830_HFI_F2H_GMU_CNTR_REGISTER  110u            /* RB 模式不支持：同 MEM_ALLOC */
#define A830_HFI_F2H_GMU_CNTR_RELEASE   111u
#define A830_HFI_TABLE_BW_VOTE          0u
#define A830_HFI_TABLE_GPU_PERF         1u
#define A830_HFI_TABLE_ACD              3u
#define A830_HFI_FEATURE_IFPC           9u
#define A830_HFI_FEATURE_BCL            11u
#define A830_HFI_FEATURE_ACD            12u
#define A830_HFI_FEATURE_CLX            21u
#define A830_HFI_VALUE_LOG_EVENT_ON     112u
#define A830_HFI_VALUE_GMU_AB_VOTE      122u            /* GET_VALUE：v5 word2==1 表示支持 AB 投票 */
/* v5 应答（FEATURE_CTRL/GET_VALUE/SET_VALUE，HFI 小版本 > 4）：word2 返回值、word3 错误码；其他消息 word2 是错误码 */
#define A830_HFI_V5_SUCCESS             0u
#define A830_HFI_V5_ERROR_TIMEOUT       6u
#define A830_HFI_V5_ERROR_NOT_SUPPORTED 7u
#define A830_HFI_V5_ERROR_NO_ENTRY      8u              /* 未定义的消息（ARCH 4.7.5 说的“8 不支持”即此值） */
#define A830_HFI_IFPC_HYSTERESIS        0x00001680u     /* 5760 XO = 300 µs（P2 才开 IFPC） */
#define A830_HFI_INVALID_DCVS_IDX       0xFFu           /* freq = 0xFF 表示不变 */
#define A830_HFI_BW_NO_AB               0xFFFF0000u     /* bw 字段高 16 位：AB 无效 */
#define A830_HFI_BW_UNCHANGED           0xFFFF00FFu     /* bw = 它表示不变 */
#define A830_HFI_GX_BW_PERF_ACK_BLOCK   1u              /* GX_BW_PERF_VOTE 的 ack_type */
/* 消息长度（dword，含头）与设计给出的头（ARCH 4.7.6） */
#define A830_HFI_PERF_TABLE_DWORDS(n_gx, n_cx) (3u + 2u + 3u * (uint32_t)(n_gx) + 2u + 2u * (uint32_t)(n_cx))  /* 12 档 + CX 3 档 = 49 */
#define A830_HFI_BW_TABLE_DWORDS        160u            /* 1 + 5 + 6 + 2×6 + 8 + 16×8 */
#define A830_HFI_BW_MAX_CNOC_CMDS       6u
#define A830_HFI_BW_MAX_CNOC_LEVELS     2u
#define A830_HFI_BW_MAX_DDR_CMDS        8u
#define A830_HFI_BW_MAX_LEVELS          16u
#define A830_HFI_ACD_TABLE_DWORDS       37u             /* {hdr, version=1, enable_by_level, stride=1, num_levels, data[32]} */
#define A830_HFI_ACD_ENABLE_BY_LEVEL    0x00000FF0u     /* 11 档表：GMU 档 4..11 有 ACD 值 */
#define A830_HFI_FEATURE_CTRL_DWORDS    4u
#define A830_HFI_GET_VALUE_DWORDS       3u
#define A830_HFI_CORE_FW_START_DWORDS   2u
#define A830_HFI_START_DWORDS           1u
#define A830_HFI_GX_BW_PERF_VOTE_DWORDS 4u              /* {hdr, ack_type, freq, bw} */
/* 队列表（本驱动默认布局；只在首个 ACK 都收不到时改试 KGSL 布局） */
#define A830_HFI_QTBL_HDR_DWORDS        6u              /* version 0, size, qhdr0_offset 6, qhdr_size 12, num_q 3, num_active_q 3 */
#define A830_HFI_QTBL_SIZE_BYTES        168u            /* Linux 写字节数：(6 + 3×12)×4；固件不依赖 */
#define A830_HFI_QHDR_DWORDS            12u
#define A830_HFI_QHDR_STATUS            0u              /* 队列头字段下标 */
#define A830_HFI_QHDR_START_ADDR        1u
#define A830_HFI_QHDR_TYPE              2u
#define A830_HFI_QHDR_QUEUE_SIZE        3u
#define A830_HFI_QHDR_MSG_SIZE          4u
#define A830_HFI_QHDR_DROPPED           5u
#define A830_HFI_QHDR_RX_WATERMARK      6u
#define A830_HFI_QHDR_TX_WATERMARK      7u
#define A830_HFI_QHDR_RX_REQUEST        8u
#define A830_HFI_QHDR_TX_REQUEST        9u
#define A830_HFI_QHDR_READ_INDEX        10u
#define A830_HFI_QHDR_WRITE_INDEX       11u
#define A830_HFI_QUEUE_COUNT            3u
#define A830_HFI_QUEUE_DWORDS           1024u           /* 4 KiB */
#define A830_HFI_QUEUE_ID_CMD           0u
#define A830_HFI_QUEUE_ID_MSG           1u
#define A830_HFI_QUEUE_ID_DBG           2u
#define A830_HFI_QUEUE_PRIORITY         10u
#define A830_HFI_QUEUE_TYPE(prio, id)   ((((uint32_t)(prio) & 0xFFu) << 8) | ((uint32_t)(id) & 0xFFu))   /* 0xA00/0xA01/0xA02 */
#define A830_HFI_QUEUE_OFFSET(id)       (0x1000u + 0x1000u * (uint32_t)(id))     /* cmd +0x1000、msg +0x2000、dbg +0x3000 */
#define A830_HFI_KGSL_QUEUE_OFFSET(id)  (848u + 4096u * (uint32_t)(id))          /* 备选布局（KGSL） */
#define A830_HFI_QUEUE_ENABLED          1u
#define A830_HFI_FILL_WORD              0xFAFAFAFAu     /* 不足 4 dword 的倍数时填充 */

/* ===================================================================================================================
 * 14. RPMh 票的编码与 DDR 档（ARCH 4.3.2、4.7.7）[LNX tcs.h、bcm-voter.c、sm8750.c][KGSL adreno_rpmh.c、adreno_gen8_rpmh.c]
 *     发送与 cmd-db 解析在 platform/sm8750/Sm8750Rpmh.*；两种 BCM 用途（GMU 带宽表、主机票）不能混用。
 * =================================================================================================================== */
#define A830_BCM_TCS_CMD(commit, valid, x, y) \
    ((((uint32_t)(commit) & 1u) << 30) | (((uint32_t)(valid) & 1u) << 29) | \
     (((uint32_t)(x) & 0x3FFFu) << 14) | ((uint32_t)(y) & 0x3FFFu))
#define A830_BCM_VOTE_MAX               0x00003FFFu
#define A830_ARC_VOTE(pri_idx, sec_idx, vlvl) \
    ((((uint32_t)(vlvl) & 0xFFFFu) << 16) | (((uint32_t)(sec_idx) & 0xFFu) << 8) | ((uint32_t)(pri_idx) & 0xFFu))
#define A830_DEP_VOTE(cx_idx, mx_idx)   (0xFFFFC000u | (((uint32_t)(mx_idx) & 0x3Fu) << 8) | ((uint32_t)(cx_idx) & 0xFFu))  /* KGSL，默认 */
#define A830_DEP_VOTE_LINUX(cx_idx, mx_idx) (0x0FFFC000u | (((uint32_t)(mx_idx) & 0x3Fu) << 8) | ((uint32_t)(cx_idx) & 0xFFu))  /* pagani-gpu-hfi bit0 */
#define A830_DEP_VOTE_OFF               0xFFFFFFFFu     /* GMU 档 0（关）的依赖票 */
#define A830_DEP_CX_NONE                0xFFu           /* 本机 DT 没有 qcom,cx-level */
#define A830_ARC_LOW_SVS                0x40u           /* pagani-gpu-rails=0 时取首个 vlvl ≥ 它的 hlvl */
#define A830_ACV_GPU_PERFMODE           (1u << 2)       /* 只用于 GMU 带宽表（第 7 级起） */
#define A830_ACV_HLOS_ENABLE            (1u << 0)       /* 只用于主机票（Linux sm8750 bcm_acv.enable_mask） */
#define A830_ACV_PERFMODE_KBPS          10687500u       /* MHZ_TO_KBPS(2736, 4) = DDR 第 7 级 */
#define A830_CN0_VOTE_ON                0x60000001u     /* 主机 CN0 票 = GMU CNOC 表第 1 级 */
#define A830_CN0_VOTE_OFF               0x40000000u     /* 只出现在 GMU CNOC 表第 0 级，主机票里永不出现 */
#define A830_SH0_BUSWIDTH               16u             /* Linux a8xx_catalog A830 bcms */
#define A830_MC0_BUSWIDTH               4u
#define A830_DDR_LEVELS                 12u
#define A830_DDR_BOOT_LEVEL             11u             /* pagani-gpu-ddr 默认（作者实测）；底线默认等于它 */
#define A830_DDR_TOP_KBPS               18597656u       /* 第 11 级 */
#define A830_DDR_CHANNELS               4u              /* KGSL num_ddr_channels：AB 量化用 */
#define A830_GMU_COMMON_LEVELS          11u             /* 各 bin 共有的 ≤900 MHz 档 */
#define A830_GMU_INITIAL_LEVEL          2u              /* 222 MHz；GMU 档 = 11 − DT 序号，档 0 = 关 */
#define A830_GMU_INITIAL_BUS            2u
#define A830_XO_HZ                      19200000u

/* ===================================================================================================================
 * 15. SCM 取值（ARCH 4.4.1；SMC 功能号与调用层在 platform/sm8750/Sm8750Scm.h）
 * =================================================================================================================== */
#define A830_SCM_GPU_REQ_ALWAYS_EN      (1u << 0)
#define A830_SCM_GPU_REQ_BCL_EN         (1u << 1)       /* 先不请求（需要配套 HFI 表） */
#define A830_SCM_GPU_REQ_CLX_EN         (1u << 2)       /* 先不请求 */
#define A830_SCM_GPU_REQ_TSENSE_EN      (1u << 3)
#define A830_SCM_GPU_INIT_REQ           0x00000009u     /* ALWAYS_EN|TSENSE_EN；成功 x0 ∈ {0, −4}，不看 x1 [HW] */

/* ===================================================================================================================
 * 16. 中断（GIC INTID = SPI + 32；板级输入的期望值）[DT][ARCH 4.12.2]
 * =================================================================================================================== */
#define A830_IRQ_GPU                    332u            /* kgsl_3d0_irq，电平；唯一硬依赖 */
#define A830_IRQ_CX_HOST                112u            /* cx_host_irq，电平，可选 */
#define A830_IRQ_GMU_HFI                336u            /* 电平，可选 */
#define A830_IRQ_GMU                    337u            /* 电平，可选 */
#define A830_IRQ_SMMU_GLOBAL            706u            /* 首版不挂 */
#define A830_IRQ_SMMU_CB(n)             (710u + (uint32_t)(n))   /* CB0..CB3 = 710..713，电平，可选 */
#define A830_IRQ_SCM_WAITQ              994u            /* 边沿，可选 */
#define A830_IRQ_MDSS                   115u            /* 显示 TE（M12，显示侧） */
#define A830_IRQ_STORM_GPU              1000u           /* 连续无进展次数阈值：332 */
#define A830_IRQ_STORM_OTHER            64u             /* 其余电平中断 */

/* ===================================================================================================================
 * 17. 等待上限与步进（微秒）[ARCH 3.4、4.x][KGSL][LNX]；全部为睡眠轮询，启动期之外不忙等
 * =================================================================================================================== */
#define A830_T_GDSC_US                  2000u
#define A830_T_PLL_LOCK_US              1500u
#define A830_T_RCG_US                   500u
#define A830_T_BRANCH_US                500u
#define A830_T_RPMH_TCS_POLL_US         1000u           /* apps DRV-2 TCS：每 1 ms 一次，最多 2000 次 */
#define A830_T_RPMH_TCS_POLLS           2000u
#define A830_T_SCM_US                   1000000u        /* 每个 SMC 请求总预算 */
#define A830_T_SCM_EBUSY_SLEEP_US       30000u
#define A830_SCM_EBUSY_RETRIES          20u
#define A830_T_SMMU_TLBSYNC_US          10000u          /* 先自旋 10 次，再 1/2/4… µs 退避 */
#define A830_SMMU_TLBSYNC_SPINS         10u
#define A830_T_FW_INIT_US               100000u         /* B7 */
#define A830_T_HFI_INIT_US              100000u         /* B8，设计档 */
#define A830_T_HFI_INIT_ANNIBALE_US     500000u         /* B8，annibale 档（kernel-sequences 5.2 第 4 步、第 14 节第 22 行，K/adreno8_hfi.c:345） */
#define A830_T_HFI_ACK_US               1000000u        /* 每条 HFI（KGSL HFI_RSP_TIMEOUT） */
#define A830_T_OOB_US                   100000u
#define A830_T_GX_ON_US                 1000u           /* OOB 后 GX 上电确认，10 µs 步进 */
#define A830_T_GX_ON_STEP_US            10u
#define A830_T_RSCC_US                  100000u         /* RSCC 睡眠/唤醒各步 */
#define A830_T_RSCC_TCS_FORCE_OFF_US    1000u           /* 强制关断：TCS0..9 各等 ≤1 ms，超时不判失败 */
#define A830_T_RSCC_TCS_SLUMBER_US      2000u           /* slumber（P1）：各 2 ms */
#define A830_T_GX_GDSC_OFF_US           2000u           /* 强制关断第 6 步轮询 CFG_GDSCR bit15 */
#define A830_T_GBIF_HALT_US             100000u
#define A830_T_LOWEST_IDLE_US           100000u
#define A830_T_CX_IDLE_US               100000u
#define A830_T_CP_IDLE_US               2000000u        /* CP_ME_INIT、SET_SECURE_MODE 后的空闲判据 */
#define A830_T_CGC_P2S_US               10u
#define A830_T_SELFTEST_US              100000u         /* S8 栅栏中断自检、V9b/V9c 各项 */
#define A830_T_LLCC_US                  100u            /* LLCC_STATUS_READ_DELAY */
#define A830_WPTR_FENCE_RETRY_US        10u             /* WPTR 围栏写：WRITEDROPPED0 置位就 10 µs 后重写 */
#define A830_WPTR_FENCE_RETRIES         200u            /* 200 次仍失败返回错误并进入恢复 */
#define A830_WPTR_FENCE_LOG_AFTER       100u
#define A830_POLL_STEP_US               100u            /* 通用睡眠轮询步进 */
#define A830_FENCE_WAIT_SLICE_US        16000u          /* 栅栏等待的保险时钟，只防丢中断 */
#define A830_FENCE_POLL_SLICE_US        1000u           /* 332 未挂、被风暴保护关掉或退回轮询时，栅栏等待按此间隔轮询 */

/* ===================================================================================================================
 * 18. 其他 SoC 块：LLCC v6（M11）、TSENS（M11）、AOSS QMP（M3 可选）[LNX llcc-qcom.c、tsens-v2.c、qcom_aoss.c][DT][ARCH 4.15–4.17]
 *     平台层（platform/sm8750）保持自包含，可以不包含本文件；这里的值是同一组事实的唯一记录。
 * =================================================================================================================== */
#define SM8750_LLCC0_PHYS               0x24800000ull   /* 4 个通道：0x24800000、0x25800000、0x24C00000、0x25C00000，各 2 MiB */
#define SM8750_LLCC_BCAST_OR_PHYS       0x26800000ull
#define SM8750_LLCC_BCAST_AND_PHYS      0x26C00000ull
#define SM8750_LLCC_WINDOW_BYTES        0x00200000u
#define SM8750_LLCC_V6_COMMON_HW_INFO   0x64000u        /* 广播 OR 上读，期望 ≥ 0x06000000 */
#define SM8750_LLCC_V6_COMMON_STATUS0   0x6400Cu        /* llcc0 上读，[31:28] = bank 数（期望 4） */
#define SM8750_LLCC_VERSION_6           0x06000000u
#define SM8750_LLCC_NUM_BANKS(status0)  (((uint32_t)(status0) >> 28) & 0xFu)
#define SM8750_LLCC_V6_ATTR0(s)         (0x41000u + 64u * (uint32_t)(s))   /* res_ways */
#define SM8750_LLCC_V6_ATTR1(s)         (0x41008u + 64u * (uint32_t)(s))   /* bonus_ways */
#define SM8750_LLCC_V6_ATTR2(s)         (0x41010u + 64u * (uint32_t)(s))   /* cache_mode | probe<<4 | fixed<<8 | prio<<12 */
#define SM8750_LLCC_V6_ATTR3(s)         (0x41014u + 64u * (uint32_t)(s))   /* max_cap 字节 / bank 数 >> 6 */
#define SM8750_LLCC_V6_WRS_EN           0x42080u        /* 位 = 切片号 */
#define SM8750_LLCC_V6_WRS_CACHEABLE_EN 0x42088u
#define SM8750_LLCC_TRP_ACT_CTRL(s)     (0x1000u * (uint32_t)(s))          /* 写 0x3（ACTIVATE<<1|TRIG），再写 0x2 */
#define SM8750_LLCC_TRP_STATUS(s)       (0x1000u * (uint32_t)(s) + 4u)     /* AND 基址 bit4 ACT_COMPLETE；OR 基址 bit1 DEACTIVATE 清零 */
#define SM8750_LLCC_TRP_ACT_CLEAR(s)    (0x1000u * (uint32_t)(s) + 8u)     /* 写 1 */
#define SM8750_LLCC_ACT_TRIG            (1u << 0)
#define SM8750_LLCC_ACT_OPCODE_ACTIVATE (1u << 1)       /* opcode 1 << 1 */
#define SM8750_LLCC_STATUS_ACT_COMPLETE (1u << 4)
#define SM8750_LLCC_STATUS_DEACTIVATE   (1u << 1)
#define SM8750_LLCC_ATTR2_FIXED_SIZE    (1u << 8)
#define SM8750_LLCC_ATTR2_PRIORITY(p)   (((uint32_t)(p) & 7u) << 12)
#define SM8750_LLCC_ATTR3_MAX_CAP(kib, banks) (((uint32_t)(kib) * 1024u / (uint32_t)(banks)) >> 6)
#define SM8750_LLCC_SCID_CPUSS          1u              /* 5120 KiB，固件 activate_on_init（只读看状态） */
#define SM8750_LLCC_SCID_GPU            9u              /* 5632 KiB，prio 1，fixed，bonus 全开，write_scid(_cacheable)_en */
#define SM8750_LLCC_SCID_GPUHTW         11u             /* 512 KiB，prio 1，fixed，bonus 全开 */
#define SM8750_LLCC_SCID_WRCACHE        31u
#define SM8750_LLCC_GPU_MAX_CAP_KIB     5632u
#define SM8750_LLCC_GPUHTW_MAX_CAP_KIB  512u
#define SM8750_LLCC_ATTR2_GPU_VALUE     0x00001100u     /* fixed<<8 | prio(1)<<12 */
#define SM8750_LLCC_ATTR3_GPU_VALUE     0x00005800u     /* 5632 KiB / 4 bank */
#define SM8750_LLCC_ATTR3_GPUHTW_VALUE  0x00000800u
#define SM8750_TSENS_TM_SN_STATUS(n)    (0xA0u + 4u * (uint32_t)(n))       /* gpuss-0..7 = tsens2 传感器 1..8 */
#define SM8750_TSENS_STATUS_VALID       (1u << 21)
#define SM8750_TSENS_STATUS_TEMP_MASK   0x00000FFFu     /* 有符号 12 位，单位 0.1 °C */
#define SM8750_TSENS_GPU_SENSOR_FIRST   1u
#define SM8750_TSENS_GPU_SENSOR_LAST    8u
#define SM8750_AOSS_QMP_MAGIC           0x4D41494Cu     /* 描述符 +0x00 */
#define SM8750_AOSS_QMP_VERSION         1u              /* 描述符 +0x04 */
#define SM8750_AOSS_QMP_MCORE_MBOX_SIZE 0x34u           /* 描述符内字节偏移 */
#define SM8750_AOSS_QMP_MCORE_MBOX_OFFSET 0x38u
#define SM8750_AOSS_QMP_MSG_BYTES       64u             /* 零填充字符串写到 mbox+4，长度写 mbox+0（Linux QMP_MSG_LEN） */
#define SM8750_IPCC_SEND_ID             0x0Cu           /* AOSS 门铃：写 client 0 / signal 0 = 0 */

/* ===================================================================================================================
 * 19. 显示（DPU 12.0）与 PKX110 面板：本驱动不访问；供 PD 的 DpuProbe、D0/D2 翻页参考 [DPU][DT][ARCH 5.3]
 *     LDT 的 qcom,sde-kms 以 0xAE00000 为基，Linux 目录以 0xAE01000 为基，二者绝对地址一致。
 * =================================================================================================================== */
#define SM8750_MDSS_PHYS                0x0AE00000ull
#define SM8750_MDSS_HW_INTR_STATUS      0x010u          /* bit0 = MDP */
#define SM8750_MDP_PHYS                 0x0AE01000ull
#define SM8750_MDP_INTR_EN              0x010u
#define SM8750_MDP_INTR_STATUS          0x014u
#define SM8750_MDP_INTR_CLEAR           0x018u
#define SM8750_MDP_INTR_INTF1_UNDERRUN  (1u << 26)
#define SM8750_MDP_INTR_INTF1_VSYNC     (1u << 27)
#define SM8750_MDP_SSPP_VIG(n)          (0x04000u + 0x2000u * (uint32_t)(n))   /* MDP 内偏移；n=0..3：0xAE05000.. */
#define SM8750_MDP_SSPP_DMA(n)          (0x24000u + 0x2000u * (uint32_t)(n))   /* n=0..5：0xAE25000.. */
#define SM8750_SSPP_SRC_SIZE            0x000u
#define SM8750_SSPP_SRC_XY              0x008u
#define SM8750_SSPP_OUT_SIZE            0x00Cu
#define SM8750_SSPP_SRC0_ADDR           0x014u
#define SM8750_SSPP_SRC1_ADDR           0x018u
#define SM8750_SSPP_SRC_YSTRIDE0        0x024u
#define SM8750_SSPP_SRC_FORMAT          0x030u
#define SM8750_SSPP_SRC_OP_MODE         0x038u
#define SM8750_SSPP_FETCH_CONFIG        0x048u
#define SM8750_SSPP_SRC_ADDR_SW_STATUS  0x070u
#define SM8750_SSPP_SRC_XY_REC1         0x168u
#define SM8750_SSPP_SRC_SIZE_REC1       0x16Cu
#define SM8750_SSPP_MULTIRECT_OPMODE    0x170u
#define SM8750_MDP_CTL(n)               (0x15000u + 0x1000u * (uint32_t)(n))   /* CTL0 = 0xAE16000 */
#define SM8750_CTL_TOP                  0x014u
#define SM8750_CTL_FLUSH                0x018u
#define SM8750_CTL_START                0x01Cu
#define SM8750_CTL_INTF_ACTIVE          0x0F4u
#define SM8750_CTL_FETCH_PIPE_ACTIVE    0x0FCu
#define SM8750_CTL_PIPE_ACTIVE          0x12Cu          /* DPU ≥ 12 */
#define SM8750_CTL_LAYER_ACTIVE         0x130u          /* DPU ≥ 12 */
#define SM8750_CTL_FLUSH_VIG0           (1u << 0)
#define SM8750_CTL_FLUSH_VIG1           (1u << 1)
#define SM8750_CTL_FLUSH_VIG2           (1u << 2)
#define SM8750_CTL_FLUSH_VIG3           (1u << 18)
#define SM8750_CTL_FLUSH_DMA0           (1u << 11)
#define SM8750_CTL_FLUSH_DMA1           (1u << 12)
#define SM8750_CTL_FLUSH_DMA2           (1u << 24)
#define SM8750_CTL_FLUSH_DMA3           (1u << 25)
#define SM8750_CTL_FLUSH_DMA4           (1u << 13)
#define SM8750_CTL_FLUSH_DMA5           (1u << 14)
#define SM8750_MDP_INTF1                0x35000u        /* = 0xAE36000，DSI0（sde-intf-off 0x36000） */
#define SM8750_INTF_TIMING_ENGINE_EN    0x000u
#define SM8750_INTF_CONFIG              0x004u
#define SM8750_INTF_FRAME_LINE_COUNT_EN 0x0A8u
#define SM8750_INTF_FRAME_COUNT         0x0ACu
#define SM8750_INTF_LINE_COUNT          0x0B0u
#define SM8750_INTF_STATUS              0x26Cu
#define SM8750_INTF_TEAR_MDP_VSYNC_SEL  0x280u
#define SM8750_INTF_TEAR_TEAR_CHECK_EN  0x284u
#define SM8750_INTF_TEAR_SYNC_CONFIG_VSYNC 0x288u       /* [18:0] vsync_count，bit19 计数使能，bit20 外部 TE */
#define SM8750_INTF_TEAR_SYNC_CONFIG_HEIGHT 0x28Cu
#define SM8750_INTF_TEAR_VSYNC_INIT_VAL 0x294u
#define SM8750_INTF_TEAR_INT_COUNT_VAL  0x298u          /* [31:16] 读指针帧计数（每个 TE +1），[15:0] 行计数 */
#define SM8750_INTF_TEAR_START_POS      0x2A0u
#define SM8750_INTF_TEAR_RD_PTR_IRQ     0x2A4u
#define SM8750_INTF_TEAR_LINE_COUNT     0x2B0u          /* 写指针行计数 */
#define SM8750_INTF_TEAR_AUTOREFRESH_CONFIG 0x2B4u      /* bit31 使能，[15:0] 每几个 TE 传一帧 */
#define SM8750_MDP_INTF1_INTR_EN        0x351C0u        /* = 0xAE361C0 */
#define SM8750_MDP_INTF1_TEAR_INTR_EN   0x35800u        /* = 0xAE36800 */
#define SM8750_MDP_INTF1_TEAR_INTR_STATUS 0x35804u
#define SM8750_MDP_INTF1_TEAR_INTR_CLEAR 0x35808u
#define SM8750_TEAR_INTR_RD_PTR         (1u << 2)
#define SM8750_DSI0_PHYS                0x0AE94000ull
#define SM8750_DSI_INT_CTRL             0x110u          /* 状态 W1C + 使能位 */
#define PKX110_PANEL_WIDTH              1216u
#define PKX110_PANEL_HEIGHT             2640u
#define PKX110_PANEL_STRIDE             (PKX110_PANEL_WIDTH * 4u)          /* 4864；以 PE_Video.v_rowBytes 为准 */
#define PKX110_PANEL_FRAME_BYTES        (PKX110_PANEL_STRIDE * PKX110_PANEL_HEIGHT)   /* 0xC3F000 */
#define PKX110_PANEL_TRANSFER_US_120    6800u           /* qcom,mdss-mdp-transfer-time-us */
#define PKX110_SPLASH_PHYS              0xFC800000ull   /* GOP 帧缓冲 */
#define PKX110_SPLASH_BYTES             0x02B00000u     /* splash_region，可放 3 帧 */
#define PKX110_SCANOUT_BUF(k)           (PKX110_SPLASH_PHYS + (uint64_t)(k) * PKX110_PANEL_FRAME_BYTES)   /* k = 0,1,2 */

/* ===================================================================================================================
 * 20. 编译期断言：设计（ARCHITECTURE/IMPLEMENTATION_PLAN）点名的取值，以及合成值与位字段的一致性
 * =================================================================================================================== */
/* 任务与设计点名的偏移 */
A830_STATIC_ASSERT(A8XX_CP_SQE_CNTL == 0x815u, "Gen8 CP_SQE_CNTL is 0x815 (ARCH 2.2, 4.9)");
A830_STATIC_ASSERT(A8XX_CP_RB_RPTR_ADDR_BV == 0x808u, "0x808 is CP_RB_RPTR_ADDR_BV on Gen8, never SQE_CNTL");
A830_STATIC_ASSERT(A8XX_CP_SCRATCH_GLOBAL(2) == 0x82Cu, "fence scratch CP_SCRATCH_GLOBAL[2] (ARCH 4.10)");
A830_STATIC_ASSERT(A8XX_RBBM_INT_0_STATUS == 0x6Au, "RBBM_INT_0_STATUS (ARCH 4.12.3)");
A830_STATIC_ASSERT(A8XX_RBBM_INT_CLEAR_CMD == 0x61u, "RBBM_INT_CLEAR_CMD (ARCH 4.12.3)");
A830_STATIC_ASSERT(A8XX_RBBM_INT_0_MASK == 0x62u, "RBBM_INT_0_MASK (ARCH 4.12.3)");
A830_STATIC_ASSERT(A8XX_GMUCX_AO_COUNTER_LO == 0x1F840u && A8XX_GMUCX_AO_COUNTER_HI == 0x1F841u, "GMU AO counter (ARCH 1.3 #5)");
A830_STATIC_ASSERT(A8XX_GMUCX_CM3_SYSRESET == 0x1F800u, "CM3_SYSRESET (ARCH 0.3)");
A830_STATIC_ASSERT(A8XX_RBBM_PERFCTR_SRAM_INIT_CMD == 0x449u && A8XX_RBBM_SLICE_PERFCTR_SRAM_INIT_CMD == 0x5E8u &&
                   A8XX_RBBM_PERFCTR_SRAM_INIT_STATUS == 0x19Fu, "SRAM init registers (ARCH 2.2, 4.10)");
A830_STATIC_ASSERT(A8XX_CP_SQE_INSTR_BASE == 0x816u && A8XX_CP_AQE_INSTR_BASE_0 == 0x818u && A8XX_CP_AQE_INSTR_BASE_1 == 0x81Au,
                   "microcode bases (ARCH 4.9)");
A830_STATIC_ASSERT(A8XX_CP_RB_BASE == 0x800u && A8XX_CP_RB_CNTL == 0x802u && A8XX_CP_RB_RPTR_ADDR == 0x804u &&
                   A8XX_CP_RB_RPTR == 0x806u && A8XX_CP_RB_WPTR == 0x807u, "ring registers (ARCH 4.9)");
A830_STATIC_ASSERT(A8XX_CP_APERTURE_CNTL_HOST == 0x81Cu && A8XX_RBBM_GBIF_HALT == 0x0Au && A8XX_GBIF_HALT == 0x3C45u,
                   "first GX writes of hw_init (ARCH 4.7.8, 4.8 step 1)");
A830_STATIC_ASSERT(A8XX_CP_SMMU_STREAM_ID_LPAC == 0x814u && A830_CP_SMMU_STREAM_ID_LPAC_VALUE == 0x101u, "LPAC stream (ARCH 4.5.5)");
A830_STATIC_ASSERT(A8XX_RB_GC_GMEM_PROTECT == 0x8E09u && A8XX_RBBM_SECVID_TRUST_CNTL == 0xF400u, "ARCH 4.11");
A830_STATIC_ASSERT(A8XX_CP_PROTECT_GLOBAL(63) == 0x88Fu && A8XX_CP_PROTECT_PIPE(15) == 0x8AFu, "protect slots (ARCH 4.8 step 13)");
A830_STATIC_ASSERT(A8XX_TPL1_BICUBIC_WEIGHTS_TABLE(0) == 0xB606u && A8XX_CP_PERFCTR_CP_SEL(0) == 0x8D0u, "ARCH 4.8 steps 6, 8");
A830_STATIC_ASSERT(A8XX_GMUAO_AHB_FENCE_STATUS == 0x23B13u && A8XX_GMUAO_RBBM_INT_UNMASKED_STATUS_SHADOW == 0x23B15u,
                   "ARCH 4.9, 4.13.2");
A830_STATIC_ASSERT(A8XX_GMUCX_POWER_COUNTER_ENABLE == 0x1FC10u && A8XX_GMUCX_POWER_COUNTER_XOCLK_L_0 == 0x1FCA0u, "ARCH 4.16");
A830_STATIC_ASSERT(A8XX_GMU_DTCM_CORE_FW_VERSION == 0x1D3F8u, "Mesa GMU_CORE_FW_VERSION");

/* 窗口与换算（ARCH 0.3） */
A830_STATIC_ASSERT(A830_GMU_PHYS - A830_GPU_PHYS == A830_GMU_WIN_DELTA, "GMU window delta");
A830_STATIC_ASSERT(A830_CX_MISC_PHYS - A830_GPU_PHYS == A830_CX_MISC_WIN_DELTA, "CX_MISC window delta");
A830_STATIC_ASSERT(A830_GMU_REG_BYTE(A8XX_GMUCX_CM3_SYSRESET) == 0x47000u, "CM3_SYSRESET at gmu window +0x47000");
A830_STATIC_ASSERT(A830_GMU_REG_BYTE(A8XX_GMUCX_AO_COUNTER_LO) == 0x47100u &&
                   A830_GMU_REG_BYTE(A8XX_GMUCX_AO_COUNTER_HI) == 0x47104u, "AO counter at gmu window +0x47100/+0x47104");
A830_STATIC_ASSERT(A830_GMU_REG_BYTE(A8XX_GMUAO_AHB_FENCE_STATUS) == 0x57C4Cu, "AHB fence status at gmu window +0x57C4C");
A830_STATIC_ASSERT(A830_GMU_REG_IN_WINDOW(A8XX_GMU_CM3_ITCM_START) && A830_GMU_REG_IN_WINDOW(A8XX_GMUAO_RBBM_INT_UNMASKED_STATUS_SHADOW),
                   "GMU registers inside the gmu window");
A830_STATIC_ASSERT(A830_CX_MISC_REG_IN_WINDOW(A8XX_CX_MISC_CX_AHB_AON_CNTL) && A830_CX_MISC_REG_IN_WINDOW(A8XX_CX_MISC_SW_FUSE_FREQ_LIMIT_STATUS),
                   "CX_MISC registers inside the cx_misc window");
A830_STATIC_ASSERT(A830_GPU_REG_IN_WINDOW(A8XX_RBBM_SECVID_TSB_CNTL) && A830_GPU_REG_IN_WINDOW(A8XX_GBIF_HALT_ACK), "GPU window");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_RBBM_INT_0_STATUS) == 0x03D001A8ull && A830_GPU_REG_PHYS(A8XX_RBBM_INT_CLEAR_CMD) == 0x03D00184ull &&
                   A830_GPU_REG_PHYS(A8XX_RBBM_INT_0_MASK) == 0x03D00188ull, "RBBM interrupt registers (perf input)");
/* B1–B8、OOB、强制关断里出现的物理地址（ARCH 4.7.3、4.7.8、4.7.9） */
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_CM3_SYSRESET) == 0x03D7E000ull, "B1");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_GMU2HOST_INTR_CLR) == 0x03D7E644ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AO_HOST_INTERRUPT_CLR) == 0x03D8EC10ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_GMU2HOST_INTR_MASK) == 0x03D7E64Cull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AO_HOST_INTERRUPT_MASK) == 0x03D8EC18ull, "B2");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUAO_RSCC_CONTROL_REQ) == 0x03D8EC1Cull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_RSCC_CONTROL_ACK) == 0x03D8EC20ull &&
                   A830_RSCC_REG_PHYS(A8XX_RSCC_SEQ_BUSY_DRV0) == 0x03D50404ull, "B3");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMU_CM3_ITCM_START) == 0x03D6D000ull &&
                   A830_GPU_REG_PHYS(A8XX_GMU_CM3_DTCM_START) == 0x03D71000ull, "B4");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMU_DTCM_CORE_FW_VERSION) == 0x03D74FE0ull &&
                   A830_GPU_REG_PHYS(A8XX_GMU_DTCM_HFI_VERSION) == 0x03D74FF0ull, "B5");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_RPMH_POWER_STATE) == 0x03D7DFA4ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_CX_FALNEXT_INTF) == 0x03D7DFB4ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_CX_FAL_INTF) == 0x03D7DFB0ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_CM3_FW_INIT_RESULT) == 0x03D7E070ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_CM3_BOOT_CONFIG) == 0x03D7E004ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_HFI_QTBL_ADDR) == 0x03D7E614ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_HFI_QTBL_INFO) == 0x03D7E610ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AHB_FENCE_RANGE_0) == 0x03D8EC44ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_CM3_CFG) == 0x03D7E0B4ull, "B6 (1)");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GBIF_QSB_SIDE0) == 0x03D0F00Cull && A830_GPU_REG_PHYS(A8XX_GBIF_QSB_SIDE3) == 0x03D0F018ull &&
                   A830_GPU_REG_PHYS(A8XX_GBIF_CX_CONFIG) == 0x03D0F000ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_MRC_GBIF_QOS_CTRL) == 0x03D7D42Cull &&
                   A830_GPU_REG_PHYS(A8XX_GBIF_HALT) == 0x03D0F114ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_GENERAL_9) == 0x03D7E724ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_GENERAL_10) == 0x03D7E728ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_GENERAL_8) == 0x03D7E720ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_SYS_BUS_CONFIG) == 0x03D7D03Cull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_ICACHE_CONFIG) == 0x03D7D000ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_DCACHE_CONFIG) == 0x03D7D004ull, "B6 (2)");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_GMU2HOST_INTR_INFO) == 0x03D7E648ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AO_HOST_INTERRUPT_STATUS) == 0x03D8EC14ull, "B7");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_HFI_CTRL_INIT) == 0x03D7E618ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_HFI_CTRL_STATUS) == 0x03D7E600ull, "B8");
A830_STATIC_ASSERT(A830_RSCC_REG_PHYS(A8XX_RSCC_RSC_STATUS0_DRV0) == 0x03D50010ull, "RSCC sleep (ARCH 4.7.4)");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_HOST2GMU_INTR_SET) == 0x03D7E650ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_GFX_PWR_CLK_STATUS) == 0x03D7DFA0ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_GPU_CX_BUSY_MASK) == 0x03D8EC38ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_0) == 0x03D7F100ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_1) == 0x03D7F104ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_POWER_COUNTER_ENABLE) == 0x03D7F040ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_CGC_MODE_CNTL) == 0x03D8EC24ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_CGC_DELAY_CNTL) == 0x03D8EC28ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_CGC_HYST_CNTL) == 0x03D8EC2Cull, "OOB and GX confirmation (ARCH 4.7.8)");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_PWR_COL_KEEPALIVE) == 0x03D7DF90ull &&
                   A830_RSCC_REG_PHYS(A8XX_RSCC_TCS_DRV0_STATUS(0)) == 0x03D50D28ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AHB_FENCE_STATUS_CLR) == 0x03D8EC50ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AHB_FENCE_CTRL) == 0x03D8EC40ull &&
                   A830_GPU_REG_PHYS(A8XX_GBIF_HALT_ACK) == 0x03D0F118ull, "force off (ARCH 4.7.9)");
A830_STATIC_ASSERT(A8XX_RSCC_TCS_DRV0_STATUS(9) == 0x932u, "KGSL GEN8_RSCC_TCS9_DRV0_STATUS");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUAO_GPU_CX_BUSY_STATUS) == 0x03D8EC30ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_POWER_COUNTER_XOCLK_L_0) == 0x03D7F280ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_POWER_COUNTER_XOCLK_H_0) == 0x03D7F284ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AHB_FENCE_STATUS) == 0x03D8EC4Cull, "ARCH 4.9, 4.16");
/* CX_MISC（ARCH 4.4.2、4.7.8） */
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_CX_MISC_SW_FUSE_VALUE) == 0x03D9F000ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_SW_FUSE_FREQ_LIMIT_STATUS) == 0x03D9F014ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_TCM_RET_CNTL) == 0x03D9E0E4ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_AO_COUNTER_LO) == 0x03D9E200ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_AO_COUNTER_HI) == 0x03D9E204ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_CX_AHB_AON_CNTL) == 0x03D9E040ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_CX_AHB_HOST_CNTL) == 0x03D9E050ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_INT_CLEAR_CMD) == 0x03D9E0C4ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_INT_0_MASK) == 0x03D9E0CCull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_GFX_PWR_CLK_STATUS) == 0x03D9E20Cull, "CX_MISC physical addresses");
A830_STATIC_ASSERT(A830_CX_MISC_REG_BYTE(A8XX_CX_MISC_SW_FUSE_VALUE) == 0x1000u &&
                   A830_CX_MISC_REG_BYTE(A8XX_CX_MISC_TCM_RET_CNTL) == 0x0E4u, "Linux cx_mem offsets 0x400 and 0x39");
A830_STATIC_ASSERT(A830_GX_CFG_GDSCR_PHYS == A830_GX_GDSCR_PHYS + 4u, "GX CFG_GDSCR = GDSCR + 4 (ARCH 4.7.9 step 6)");
/* SMMU 地址（ARCH 4.5.2） */
A830_STATIC_ASSERT(A830_SMMU_PHYS + A830_SMMU_GR1 == 0x03DA1000ull && A830_SMMU_PHYS + A830_SMMU_GR0_SMR(0) == 0x03DA0800ull &&
                   A830_SMMU_PHYS + A830_SMMU_GR0_S2CR(0) == 0x03DA0C00ull, "SMMU global addresses");
A830_STATIC_ASSERT(A830_SMMU_GLOBAL_PAGES(A830_SMMU_IDR1_SM8750) == 32u &&
                   A830_SMMU_PHYS + A830_SMMU_CB_OFF(A830_SMMU_GLOBAL_PAGES(A830_SMMU_IDR1_SM8750), 0) == 0x03DC0000ull &&
                   A830_SMMU_PHYS + A830_SMMU_CB_OFF(A830_SMMU_GLOBAL_PAGES(A830_SMMU_IDR1_SM8750), 2) == 0x03DC2000ull,
                   "CB0 0x3DC0000, CB2 0x3DC2000");
A830_STATIC_ASSERT(A830_SMMU_IDR1_NUMCB(A830_SMMU_IDR1_SM8750) == 21u && A830_SMMU_IDR0_NUMSMRG(A830_SMMU_IDR0_SM8750) == 24u &&
                   (A830_SMMU_IDR0_SM8750 & (A830_SMMU_IDR0_S1TS | A830_SMMU_IDR0_SMS | A830_SMMU_IDR0_CTTW)) ==
                   (A830_SMMU_IDR0_S1TS | A830_SMMU_IDR0_SMS | A830_SMMU_IDR0_CTTW) &&
                   A830_SMMU_OAS_BITS(A830_SMMU_IDR2_OAS(A830_SMMU_IDR2_SM8750)) == 36u &&
                   A830_SMMU_OAS_BITS(A830_SMMU_IDR2_UBS(A830_SMMU_IDR2_SM8750)) == 48u &&
                   (A830_SMMU_IDR2_SM8750 & A830_SMMU_IDR2_PTFS_4K) != 0u &&
                   (A830_SMMU_IDR1_SM8750 & A830_SMMU_IDR1_PAGESIZE_64K) == 0u, "SM8750 SMMU ID registers (ARCH 4.5.1)");
/* SMMU 取值（ARCH 4.5.4） */
A830_STATIC_ASSERT(A830_SMMU_S2CR_FAULT_NSH == ((A830_SMMU_S2CR_TYPE_FAULT << 16) | A830_SMMU_S2CR_SHCFG_NSH), "S2CR fault");
A830_STATIC_ASSERT(A830_SMMU_S2CR_TRANS_NSH(2) == 0x302u && A830_SMMU_S2CR_TRANS_NSH(0) == 0x300u, "S2CR routes read back 0x302/0x300");
A830_STATIC_ASSERT(A830_SMMU_S2CR_TYPE(A830_SMMU_S2CR_BOOT_SM8750) == A830_SMMU_S2CR_TYPE_TRANS &&
                   A830_SMMU_S2CR_CBNDX(A830_SMMU_S2CR_BOOT_SM8750) == 24u &&
                   A830_SMMU_S2CR_PRIVCFG(A830_SMMU_S2CR_BOOT_SM8750) == 3u, "boot S2CR translate->CB24, PRIVCFG 3");
A830_STATIC_ASSERT(A830_SMMU_SMR(A830_SID_GMU, 0) == 0x80000005u && A830_SMMU_SMR(A830_SID_LPAC, 0) == 0x80000001u &&
                   A830_SMMU_SMR_COVERS(0x80000005u, 5u) && !A830_SMMU_SMR_COVERS(0x80000005u, 1u) &&
                   A830_SMMU_SMR_COVERS(A830_SMMU_SMR(0, 7), 5u) && !A830_SMMU_SMR_COVERS(0x00000005u, 5u), "SMR encoding and match");
A830_STATIC_ASSERT(A830_SMMU_CBAR_VALUE == (A830_SMMU_CBAR_TYPE_S1_TRANS_S2_BYPASS | A830_SMMU_CBAR_S1_MEMATTR_WB |
                                            A830_SMMU_CBAR_S1_BPSHCFG_NSH), "CBAR 0x1F300");
A830_STATIC_ASSERT(A830_SMMU_SCTLR_ENABLE == (A830_SMMU_SCTLR_M | A830_SMMU_SCTLR_TRE | A830_SMMU_SCTLR_AFE | A830_SMMU_SCTLR_CFRE |
                                              A830_SMMU_SCTLR_CFIE | A830_SMMU_SCTLR_HUPCF | A830_SMMU_SCTLR_ASIDPNE) &&
                   A830_SMMU_SCTLR_READBACK == (A830_SMMU_SCTLR_ENABLE & ~A830_SMMU_SCTLR_ASIDPNE), "SCTLR 0x1167, reads 0x167");
A830_STATIC_ASSERT(A830_SMMU_TCR2_VALUE == (A830_SMMU_TCR2_SEP_UPSTREAM | A830_SMMU_TCR2_AS | A830_SMMU_TCR2_PASIZE_36) &&
                   (A830_SMMU_TCR2_VALUE | A830_SMMU_TCR2_TBI0 | A830_SMMU_TCR2_TBI1) == 0x00038071u, "TCR2 0x38011, reads 0x38071");
A830_STATIC_ASSERT(A830_SMMU_TCR_CB0_VALUE == (A830_SMMU_TCR_T0SZ(32) | A830_SMMU_TCR_IRGN0(A830_SMMU_RGN_WBWA) |
                   A830_SMMU_TCR_ORGN0(A830_SMMU_RGN_WBWA) | A830_SMMU_TCR_SH0(A830_SMMU_SH_IS) | A830_SMMU_TCR_TG0_4K |
                   A830_SMMU_TCR_T1SZ(32) | A830_SMMU_TCR_EPD1 | A830_SMMU_TCR_IRGN1(A830_SMMU_RGN_WBWA) |
                   A830_SMMU_TCR_ORGN1(A830_SMMU_RGN_WBWA) | A830_SMMU_TCR_SH1(A830_SMMU_SH_IS) | A830_SMMU_TCR_TG1_4K),
                   "CB0 TCR 0xB5A03520");
A830_STATIC_ASSERT(A830_SMMU_TCR_CB2_VALUE == (A830_SMMU_TCR_T0SZ(32) | A830_SMMU_TCR_IRGN0(A830_SMMU_RGN_WBWA) |
                   A830_SMMU_TCR_ORGN0(A830_SMMU_RGN_WBWA) | A830_SMMU_TCR_SH0(A830_SMMU_SH_IS) | A830_SMMU_TCR_EPD1 |
                   A830_SMMU_TCR_TG1_4K), "CB2 TCR 0x80803520");
A830_STATIC_ASSERT(A830_SMMU_FSR_FAULT_MASK == (A830_SMMU_FSR_MULTI | A830_SMMU_FSR_SS | A830_SMMU_FSR_UUT | A830_SMMU_FSR_ASF |
                   A830_SMMU_FSR_TLBLKF | A830_SMMU_FSR_TLBMCF | A830_SMMU_FSR_EF | A830_SMMU_FSR_PF | A830_SMMU_FSR_AFF |
                   A830_SMMU_FSR_TF) && (0x400u & A830_SMMU_FSR_FAULT_MASK) == 0u, "FSR fault mask 0xC00001FE; 0x400 is format");
A830_STATIC_ASSERT(A830_SMMU_TTBR(A830_SMMU_ASID(A830_SMMU_CB_GPU), 0x987654000ull) == 0x0001000987654000ull &&
                   A830_SMMU_ASID(A830_SMMU_CB_GMU) == 3u, "TTBR = ASID<<48 | root; GPU ASID 1, GMU ASID 3");
A830_STATIC_ASSERT(A830_SMMU_TLBIVA_VALUE(0x20001000ull, 1u) == 0x0001000000020001ull, "TLBIVAL value = iova>>12 | ASID<<48");
A830_STATIC_ASSERT(A830_SMMU_APERTURE_ARG(0) == 0xFFFF0000u, "CP_SMMU_APERTURE x2 for CB0 (ARCH 4.4.1)");
/* PTE（ARCH 4.6.3） */
A830_STATIC_ASSERT(A830_PTE_USER_RW_NC == (A830_PTE_PAGE | A830_PTE_ATTRINDX(A830_SMMU_MAIR_IDX_NC) | A830_PTE_AP_EL0 | A830_PTE_SH_OUTER |
                   A830_PTE_AF | A830_PTE_NG | A830_PTE_PXN | A830_PTE_XN), "user RW NC");
A830_STATIC_ASSERT(A830_PTE_USER_RO_NC == (A830_PTE_USER_RW_NC | A830_PTE_AP_RDONLY), "user RO NC");
A830_STATIC_ASSERT(A830_PTE_KERNEL_RW_NC == (A830_PTE_USER_RW_NC & ~A830_PTE_AP_EL0) &&
                   A830_PTE_KERNEL_RO_NC == (A830_PTE_KERNEL_RW_NC | A830_PTE_AP_RDONLY), "kernel privileged NC");
A830_STATIC_ASSERT(A830_PTE_UCODE == (A830_PTE_USER_RO_NC & ~(A830_PTE_PXN | A830_PTE_XN)), "microcode: executable");
A830_STATIC_ASSERT(A830_PTE_COHERENT_RW == (A830_PTE_PAGE | A830_PTE_ATTRINDX(A830_SMMU_MAIR_IDX_WB) | A830_PTE_AP_EL0 |
                   A830_PTE_SH_INNER | A830_PTE_AF | A830_PTE_NG | A830_PTE_PXN | A830_PTE_XN) &&
                   A830_PTE_COHERENT_RO == (A830_PTE_COHERENT_RW | A830_PTE_AP_RDONLY), "coherent WB+IS");
/* 中断与 CP 取值（ARCH 4.8、4.12） */
A830_STATIC_ASSERT(A8XX_INT_MASK == (A8XX_RBBM_INT_0_CP_AHB_ERROR | A8XX_RBBM_INT_0_ATB_ASYNCFIFO_OVERFLOW | A8XX_RBBM_INT_0_GPC_ERROR |
                   A8XX_RBBM_INT_0_CP_SW | A8XX_RBBM_INT_0_CP_HW_ERROR | A8XX_RBBM_INT_0_PM4CPINTERRUPT |
                   A8XX_RBBM_INT_0_CP_RB_DONE_TS | A8XX_RBBM_INT_0_CP_CACHE_FLUSH_TS | A8XX_RBBM_INT_0_ATB_BUS_OVERFLOW |
                   A8XX_RBBM_INT_0_HANG_DETECT | A8XX_RBBM_INT_0_UCHE_OOB_ACCESS | A8XX_RBBM_INT_0_UCHE_TRAP |
                   A8XX_RBBM_INT_0_TSB_WRITE_ERROR | A8XX_RBBM_INT_0_SW_FUSE_VIOLATION), "A8XX_INT_MASK 0x33D283C2");
A830_STATIC_ASSERT(A8XX_INT_ERRORS == (A8XX_INT_MASK & ~(A8XX_RBBM_INT_0_PM4CPINTERRUPT | A8XX_RBBM_INT_0_CP_RB_DONE_TS |
                   A8XX_RBBM_INT_0_CP_CACHE_FLUSH_TS)), "error bits = mask minus normal events and the fence");
A830_STATIC_ASSERT(A830_INT_MASK_FENCE_ONLY == 0x00100000u && (A8XX_INT_FATAL & A8XX_INT_ERRORS) == A8XX_INT_FATAL, "ARCH 4.12.3");
A830_STATIC_ASSERT(A8XX_CP_GLOBAL_INT_HWFAULT(A8XX_PIPE_BR) == (1u << 0) && A8XX_CP_GLOBAL_INT_HWFAULT(A8XX_PIPE_DDE_BV) == (1u << 6) &&
                   A8XX_CP_GLOBAL_INT_SWFAULT(A8XX_PIPE_BR) == (1u << 16) && A8XX_CP_GLOBAL_INT_SWFAULT(A8XX_PIPE_DDE_BV) == (1u << 22) &&
                   A830_CP_INTERRUPT_STATUS_MASK_GLOBAL_VALUE == (0x7Fu | (0x7Fu << 16)), "HW and SW fault bits of BR..DDE_BV");
A830_STATIC_ASSERT(A830_CP_INTERRUPT_STATUS_MASK_PIPE_VALUE == (0x7Fu | (0x3Fu << 8) | (1u << 19) | (0x3Fu << 21)),
                   "pipe interrupt mask 0x07E83F7F");
A830_STATIC_ASSERT(A830_CP_HW_FAULT_STATUS_MASK_PIPE_VALUE == (0x7Fu | (7u << 8)), "pipe HW fault mask 0x77F");
A830_STATIC_ASSERT(A830_CP_APRIV_VALUE == (A8XX_CP_APRIV_ICACHE | A8XX_CP_APRIV_RBFETCH | A8XX_CP_APRIV_RBPRIVLEVEL |
                   A8XX_CP_APRIV_RBRPWB) && A830_CP_APRIV_BR_VALUE == (A830_CP_APRIV_VALUE | A8XX_CP_APRIV_CDREAD |
                   A8XX_CP_APRIV_CDWRITE), "APRIV BR 0x6F, others 0x0F (ARCH 4.6.2, 4.8 step 15)");
A830_STATIC_ASSERT(A830_CP_PROTECT_CNTL_VALUE == (A8XX_CP_PROTECT_CNTL_ACCESS_PROT_EN | A8XX_CP_PROTECT_CNTL_ACCESS_FAULT_ON_VIOL_EN |
                   A8XX_CP_PROTECT_CNTL_LAST_SPAN_INF_RANGE | A8XX_CP_PROTECT_CNTL_HALT_SQE_RANGE), "CP_PROTECT_CNTL 0xFFFF000B");
A830_STATIC_ASSERT(A8XX_CP_PROTECT_REG(0x27C02u, 0u, 1) == A830_CP_PROTECT_LAST_VALUE, "last protect entry 0x80027C02");
A830_STATIC_ASSERT(A8XX_CP_APERTURE_CNTL_HOST_PIPE(A8XX_PIPE_BR) == 0x1000u && A8XX_CP_APERTURE_CNTL_HOST_PIPE(A8XX_PIPE_DDE_BV) == 0x7000u,
                   "aperture = pipe << 12 (ARCH 4.8)");
A830_STATIC_ASSERT(A830_CP_RB_CNTL_VALUE == (A8XX_CP_RB_CNTL_BUFSZ(12) | A8XX_CP_RB_CNTL_BLKSZ(2)) &&
                   (1u << 12) * 8u == A830_RING_BYTES && (1u << 2) * 8u == A830_RING_BLOCK_BYTES, "CP_RB_CNTL 0x20C for 32 KiB");
A830_STATIC_ASSERT(A830_CP_ME_INIT_FEATURES == (A830_CP_ME_INIT_MULTI_CONTEXT | A830_CP_ME_INIT_ERROR_DETECTION |
                   A830_CP_ME_INIT_DEFAULT_RESET | A830_CP_ME_INIT_NO_PERFCTR_SAVE | A830_CP_ME_INIT_PWRUP_LIST) &&
                   A830_CP_THREAD_CONTROL_INIT == 0x08000000u && A830_CP_INIT_RING_DWORDS == 2u + 1u + A830_CP_ME_INIT_DWORDS,
                   "CP_ME_INIT payload (ARCH 4.9)");
A830_STATIC_ASSERT(A830_FENCE_EVENT == (A8XX_EVENT_CACHE_CLEAN | A8XX_CP_EVENT_WRITE7_WRITE_ENABLED) &&
                   A830_FENCE_EVENT_IRQ == (A830_FENCE_EVENT | A8XX_CP_EVENT_WRITE7_IRQ), "fence events (ARCH 4.10)");
A830_STATIC_ASSERT(A830_RBBM_INTERFACE_HANG_INT_CNTL_VALUE == (A8XX_RBBM_INTERFACE_HANG_INT_CNTL_EN | A830_HANG_DETECT_CYCLES) &&
                   A830_RBBM_SLICE_INTERFACE_HANG_INT_CNTL_VALUE == A8XX_RBBM_INTERFACE_HANG_INT_CNTL_EN, "hang detect (ARCH 4.8 step 11)");
/* UCHE/UBWC/GBIF（ARCH 4.8、4.14、4.15） */
A830_STATIC_ASSERT(A830_GMEM_BASE == 0x4000000ull && A830_GMEM_BASE % 0x4000000ull == 0u &&
                   A830_GMEM_BASE + A830_GMEM_BYTES <= A830_GPU_VA_CLIENT_BASE, "GMEM window 0x4000000, 12 MiB");
A830_STATIC_ASSERT(A830_UCHE_CLIENT_PF_VALUE == ((1u << 7) | 1u), "UCHE_CLIENT_PF 0x81");
A830_STATIC_ASSERT(A830_UBWC_HBB == 3u && A830_GRAS_NC_MODE_CNTL_VALUE == (A830_UBWC_HBB << 5) &&
                   A830_RB_CCU_NC_MODE_CNTL_VALUE == ((A830_UBWC_HBB_HI << 3) | (A830_UBWC_HBB_LO << 1)) &&
                   A830_RB_CMP_NC_MODE_CNTL_VALUE == ((A830_UBWC_MODE_TAG << 15) | (A830_UBWC_RGB565_PREDICATOR << 2) |
                                                      (A830_UBWC_AMSBC << 1)) &&
                   A830_SP_NC_MODE_CNTL_VALUE == ((A830_UBWC_HBB_HI << 10) | (A830_UBWC_UAVFLAGPRD_INV << 4) | (A830_UBWC_HBB_LO << 1)) &&
                   A830_TPL1_NC_MODE_CNTL_VALUE == ((A830_UBWC_HBB_HI << 4) | (A830_UBWC_HBB_LO << 1)), "UBWC NC_MODE values (ARCH 4.8 step 7)");
A830_STATIC_ASSERT(A8XX_GBIF_SCACHE_CNTL1_SCID(SM8750_LLCC_SCID_GPU) == A830_GBIF_SCACHE_CNTL1_SCID9 &&
                   A8XX_GBIF_SCACHE_CNTL0_SCID(SM8750_LLCC_SCID_GPU) == A830_GBIF_SCACHE_CNTL0_SCID9, "GBIF_SCACHE for SCID 9 (ARCH 4.8 step 9a)");
A830_STATIC_ASSERT(SM8750_LLCC_ATTR3_MAX_CAP(SM8750_LLCC_GPU_MAX_CAP_KIB, 4u) == SM8750_LLCC_ATTR3_GPU_VALUE &&
                   SM8750_LLCC_ATTR3_MAX_CAP(SM8750_LLCC_GPUHTW_MAX_CAP_KIB, 4u) == SM8750_LLCC_ATTR3_GPUHTW_VALUE &&
                   SM8750_LLCC_ATTR2_GPU_VALUE == (SM8750_LLCC_ATTR2_FIXED_SIZE | SM8750_LLCC_ATTR2_PRIORITY(1)) &&
                   SM8750_LLCC_BCAST_OR_PHYS + SM8750_LLCC_V6_ATTR0(SM8750_LLCC_SCID_GPU) == 0x26841240ull,
                   "LLCC slice attributes (ARCH 4.15)");
/* GMU 取值（ARCH 4.7） */
A830_STATIC_ASSERT(A830_GMU2HOST_IRQ_CLEAR == (A830_GMU2HOST_SIDEMSGQ | A830_GMU2HOST_DBGQ | A830_GMU2HOST_CM3_FAULT |
                   A830_GMU2HOST_CM3_FAULT_LINUX) && A830_GMU2HOST_MASK_RUN == (uint32_t)~A830_GMU2HOST_IRQ_CLEAR,
                   "GMU2HOST mask 0xFF7F7FF9 opens exactly the bits 336 clears (ARCH 4.7.3 B2, 4.12.3)");
A830_STATIC_ASSERT((A830_GMU2HOST_IRQ_CLEAR & A830_GMU2HOST_OOB_MASK) == A830_GMU2HOST_CM3_FAULT_LINUX &&
                   (A830_GMU2HOST_IRQ_CLEAR & A830_OOB_GPU_ACK) == 0u, "336 never clears the OOB ack bit31");
A830_STATIC_ASSERT(A830_GMU_AO_MASK_RUN == (uint32_t)~(A830_GMU_AO_WDOG_BITE | A830_GMU_AO_FENCE_ERR | A830_GMU_AO_HOST_AHB_BUS_ERR),
                   "AO mask 0xFFFFFFD6");
A830_STATIC_ASSERT(A830_OOB_SET(A830_OOB_REQ_GPU) == A830_OOB_GPU_SET && A830_OOB_ACK(A830_OOB_REQ_GPU) == A830_OOB_GPU_ACK &&
                   A830_OOB_CLEAR(A830_OOB_REQ_GPU) == A830_OOB_GPU_CLEAR && A830_OOB_SET(A830_OOB_REQ_PERFCNTR) == A830_OOB_PERFCNTR_SET &&
                   A830_OOB_ACK(A830_OOB_REQ_PERFCNTR) == A830_OOB_PERFCNTR_ACK &&
                   A830_OOB_CLEAR(A830_OOB_REQ_PERFCNTR) == A830_OOB_PERFCNTR_CLEAR, "OOB bits (ARCH 4.7.8)");
A830_STATIC_ASSERT(A830_AHB_FENCE_RANGE(0x8A0u) == A830_AHB_FENCE_RANGE_KGSL && A830_AHB_FENCE_RANGE(0x8C0u) == A830_AHB_FENCE_RANGE_LINUX,
                   "AHB fence range (ARCH 1.3 #12)");
A830_STATIC_ASSERT(A830_GMU_LOG_CFG(A830_GMU_VA_LOG, A830_GMU_LOG_BYTES) == 0x60004003u, "GENERAL_8 = 0x60004003 (ARCH 4.7.2)");
A830_STATIC_ASSERT(A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_OFF == (A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_GDSC_OFF |
                   A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_CLK_OFF), "GX on = [1:0] == 0");
A830_STATIC_ASSERT((A830_GMU_FW_INIT_READY & ~A830_GMU_FW_INIT_MASK) == 0u && (A830_GMU_FW_INIT_NMI_MASK & A830_GMU_FW_INIT_MASK) == 0u &&
                   (A830_GMU_CM3_CFG_VALUE & A830_GMU_CM3_CFG_NMI) == 0u, "init result fields; CM3_CFG NMI bit clear");
A830_STATIC_ASSERT(A830_GMU_VER_MAJOR(A830_GMU_HFI_VERSION) == 2u && A830_GMU_VER_MINOR(A830_GMU_HFI_VERSION) == 7u &&
                   A830_GMU_VER_STEP(A830_GMU_HFI_VERSION) == 1u && A830_GMU_VER_MINOR(A830_GMU_CORE_FW_VERSION) == 1u &&
                   A830_GMU_VER_STEP(A830_GMU_CORE_FW_VERSION) == 25u && A830_GMU_CORE_FW_VERSION > A830_GMU_CORE_NEW_INIT_AFTER &&
                   A830_GMU_HFI_VERSION >= A830_GMU_HFI_TABLE_FORMAT_MIN &&
                   A830_GMU_VER_MINOR(A830_GMU_HFI_VERSION) > A830_GMU_HFI_V5_MINOR_ABOVE, "firmware versions (ARCH 4.7.3 B5)");
A830_STATIC_ASSERT(A830_GMU_VA_ITCM + A830_GMU_ITCM_BYTES == 0x4000u && A830_GMU_VA_DTCM + A830_GMU_DTCM_BYTES == 0x10008000u &&
                   A830_GMU_ITCM_BYTES == A8XX_GMU_TCM_DWORDS * 4u && A8XX_GMU_CM3_DTCM_START - A8XX_GMU_CM3_ITCM_START == A8XX_GMU_TCM_DWORDS &&
                   A830_GMU_VA_PERSIST + A830_GMU_PERSIST_BYTES == A830_GMU_VA_LOG &&
                   A830_GMU_VA_LOG + A830_GMU_LOG_BYTES == A830_GMU_VA_HFI, "GMU VA layout (ARCH 4.7.2)");
/* HFI（ARCH 4.7.5–4.7.6） */
A830_STATIC_ASSERT(A830_HFI_PERF_TABLE_DWORDS(12u, 3u) == 49u &&
                   A830_HFI_HDR(A830_HFI_H2F_TABLE, A830_HFI_MSG_CMD, 49u, 1u) == 0x0010310Fu, "M1 header 0x0010310F");
A830_STATIC_ASSERT(A830_HFI_BW_TABLE_DWORDS == 1u + 5u + A830_HFI_BW_MAX_CNOC_CMDS + A830_HFI_BW_MAX_CNOC_LEVELS * A830_HFI_BW_MAX_CNOC_CMDS +
                   A830_HFI_BW_MAX_DDR_CMDS + A830_HFI_BW_MAX_LEVELS * A830_HFI_BW_MAX_DDR_CMDS &&
                   A830_HFI_HDR(A830_HFI_H2F_BW_VOTE_TBL, A830_HFI_MSG_CMD, A830_HFI_BW_TABLE_DWORDS, 2u) == 0x0020A003u,
                   "M2 header 0x0020A003");
A830_STATIC_ASSERT((A830_HFI_HDR(A830_HFI_H2F_FEATURE_CTRL, 0u, A830_HFI_FEATURE_CTRL_DWORDS, 0u) == 0x40Bu) &&
                   (A830_HFI_HDR(A830_HFI_H2F_CORE_FW_START, 0u, A830_HFI_CORE_FW_START_DWORDS, 0u) == 0x20Eu) &&
                   (A830_HFI_HDR(A830_HFI_H2F_GET_VALUE, 0u, A830_HFI_GET_VALUE_DWORDS, 0u) == 0x30Cu) &&
                   (A830_HFI_HDR(A830_HFI_H2F_START, 0u, A830_HFI_START_DWORDS, 0u) == 0x10Au) &&
                   (A830_HFI_HDR(A830_HFI_H2F_GX_BW_PERF_VOTE, 0u, A830_HFI_GX_BW_PERF_VOTE_DWORDS, 0u) == 0x41Eu),
                   "M5/M6/M7/M8/M9 headers");
A830_STATIC_ASSERT(A830_HFI_ACD_TABLE_DWORDS == 5u + 32u && A830_HFI_ACD_ENABLE_BY_LEVEL == (((1u << 12) - 1u) & ~((1u << 4) - 1u)),
                   "ACD table 37 dwords, levels 4..11");
A830_STATIC_ASSERT(A830_HFI_QTBL_SIZE_BYTES == (A830_HFI_QTBL_HDR_DWORDS + A830_HFI_QUEUE_COUNT * A830_HFI_QHDR_DWORDS) * 4u &&
                   A830_HFI_QUEUE_TYPE(A830_HFI_QUEUE_PRIORITY, A830_HFI_QUEUE_ID_DBG) == 0xA02u &&
                   A830_HFI_QUEUE_OFFSET(A830_HFI_QUEUE_ID_DBG) + A830_HFI_QUEUE_DWORDS * 4u == A830_GMU_HFI_BYTES,
                   "HFI queue table fits the 16 KiB HFI region");
A830_STATIC_ASSERT(A830_HFI_IFPC_HYSTERESIS == A830_XO_HZ / 1000u * 300u / 1000u, "IFPC hysteresis = 300 us of XO");
/* RPMh 与 SCM（ARCH 4.3.2、4.4.1、4.7.7） */
A830_STATIC_ASSERT(A830_CN0_VOTE_ON == A830_BCM_TCS_CMD(1, 1, 0, 1) && A830_CN0_VOTE_OFF == A830_BCM_TCS_CMD(1, 0, 0, 0),
                   "CN0 votes 0x60000001 / 0x40000000");
A830_STATIC_ASSERT(A830_DEP_VOTE(A830_DEP_CX_NONE, 3u) == 0xFFFFC3FFu && A830_DEP_VOTE_LINUX(A830_DEP_CX_NONE, 3u) == 0x0FFFC3FFu,
                   "dependency vote, KGSL and Linux forms");
A830_STATIC_ASSERT(A830_ARC_VOTE(2u, 1u, 0x80u) == 0x00800102u, "ARC vote = vlvl<<16 | sec<<8 | pri");
A830_STATIC_ASSERT(A830_SCM_GPU_INIT_REQ == (A830_SCM_GPU_REQ_ALWAYS_EN | A830_SCM_GPU_REQ_TSENSE_EN), "GPU_INIT_REGS x2 = 0x9");
/* GPU VA 与固件（ARCH 4.6.2、4.9、4.11） */
A830_STATIC_ASSERT(A830_SQE_IMAGE_BYTES == 0x1B510u && A830_SQE_IMAGE_BYTES <= A830_GPU_VA_SQE_BYTES &&
                   A830_AQE_IMAGE_BYTES == 0x62F8u && A830_AQE_IMAGE_BYTES <= A830_GPU_VA_AQE_BYTES, "microcode fits its VA");
A830_STATIC_ASSERT(A830_GPU_VA_SQE + A830_GPU_VA_SQE_BYTES <= A830_GPU_VA_AQE && A830_GPU_VA_AQE + A830_GPU_VA_AQE_BYTES <= A830_GPU_VA_RING &&
                   A830_GPU_VA_RING % A830_GPU_VA_RING_BYTES == 0u && A830_GPU_VA_RING + A830_GPU_VA_RING_BYTES <= A830_GPU_VA_MEMPTRS &&
                   A830_GPU_VA_PWRUP == A830_GPU_VA_MEMPTRS + A830_GPU_VA_KERNEL_PAGE_BYTES &&
                   A830_GPU_VA_SCRATCH == A830_GPU_VA_PWRUP + A830_GPU_VA_KERNEL_PAGE_BYTES &&
                   A830_GPU_VA_SCRATCH + A830_GPU_VA_KERNEL_PAGE_BYTES <= A830_GPU_VA_GMEM, "CB0 kernel layout");
A830_STATIC_ASSERT(A830_GPU_VA_UCHE_TRAP >= 0x100000000ull && A830_GPU_VA_CLIENT_END_4G == 0x100000000ull, "trap beyond 32-bit input");
A830_STATIC_ASSERT(A830_GPU_VA_UCHE_TRAP >= A830_GPU_VA_CLIENT_END_16G && A830_GPU_VA_CLIENT_END_16G == 0x400000000ull,
                   "trap beyond the 34-bit input of pagani-gpu-va=16");
A830_STATIC_ASSERT(A830_ZAP_FW_FILE_BYTES == 0x2F38u && A830_ZAP_METADATA_BYTES == 0x94u + (0x2F38u - 0x2000u) &&
                   A830_ZAP_METADATA_BYTES <= 0x1000u && A830_ZAP_MEM_SETUP_BYTES <= A830_ZAP_BYTES, "ZAP image (ARCH 4.11)");
A830_STATIC_ASSERT(A830_MEMPTRS_BV_RPTR == 8u && A830_MEMPTRS_BV_FENCE == 12u, "memptrs layout (ARCH 4.13.1)");
/* DPU 与面板（ARCH 5.3.3–5.3.4） */
A830_STATIC_ASSERT(SM8750_MDP_PHYS + SM8750_MDP_INTF1 == 0x0AE36000ull && SM8750_MDP_PHYS + SM8750_MDP_CTL(0) == 0x0AE16000ull &&
                   SM8750_MDP_PHYS + SM8750_MDP_SSPP_VIG(0) == 0x0AE05000ull && SM8750_MDP_PHYS + SM8750_MDP_SSPP_DMA(5) == 0x0AE2F000ull &&
                   SM8750_MDP_PHYS + SM8750_MDP_INTF1_INTR_EN == 0x0AE361C0ull &&
                   SM8750_MDP_PHYS + SM8750_MDP_INTF1_TEAR_INTR_CLEAR == 0x0AE36808ull, "DPU addresses");
A830_STATIC_ASSERT(PKX110_PANEL_FRAME_BYTES == 0xC3F000u && PKX110_SCANOUT_BUF(2) == 0xFE07E000ull &&
                   PKX110_SCANOUT_BUF(3) <= PKX110_SPLASH_PHYS + PKX110_SPLASH_BYTES, "three scanout buffers fit the splash region");

/* ===================================================================================================================
 * 21. 集成时并入的补充（各模块实现时在本地“A830Regs.h additions”块里补的事实，集成步骤统一移到这里）
 *     来源同上：[MESA] a8xx_regs.txt / adreno_pm4.xml / a6xx_enums.xml，[KGSL] gen8_reg.h、adreno_hfi.h，
 *     [LNX] a8xx_gpu.c、a6xx_gmu.c、qcom_aoss.c。寄存器偏移已加进 tests/test_a830regs.c 的 Mesa 逐项比对。
 * =================================================================================================================== */
/* RBBM 状态与 SECVID（GX）[MESA][KGSL GEN8_RBBM_SECVID_TSB_STATUS_LO/HI] */
#define A8XX_RBBM_GFX_STATUS1           0x00016u
#define A8XX_RBBM_LPAC_STATUS           0x00018u
#define A8XX_RBBM_GFX_BR_STATUS         0x0001Au
#define A8XX_RBBM_GFX_BV_STATUS         0x0001Cu
#define A8XX_RBBM_MISC_STATUS           0x0001Eu
#define A8XX_RBBM_MISC_STATUS_SMMU_STALLED_ON_FAULT (1u << 0)   /* 挂死时 SMMU 正 stall：不判挂死（Linux） */
#define A8XX_RBBM_SECVID_TSB_STATUS     0x0FC00u       /* reg64：TSB 写错误地址 */
#define A8XX_RBBM_SECVID_TSB_STATUS_HI  0x0FC01u       /* [16:0] 地址 48:32，[31:23] MID */
/* CP 故障与恢复 [LNX a8xx_recover、a8xx_cp_hw_err_irq][KGSL CP_SW_*] */
#define A830_CP_SQE_CNTL_HALT           0x00000003u    /* 恢复：GX 在电时停 SQE */
#define A8XX_CP_SQE_STAT_PC             0u             /* CP_SQE_STAT_ADDR_PIPE 下标 0：SQE PC */
#define A8XX_CP_SQE_STAT_OPCODE         1u             /* 下标 1：出错的操作码 */
#define A8XX_CP_SW_FAULT_OPCODE_ERROR   (1u << 8)      /* CP_INTERRUPT_STATUS_PIPE */
#define A8XX_CP_SW_FAULT_REG_PROTECTION (1u << 10)
#define A8XX_GBIF_CX_CONFIG_CLOCK_GATING (1u << 0)     /* GMU 启动时置位；HWCG 关时清（Linux） */
/* GMU 冷启动与中断接线 [LNX a6xx_gmu_start][ARCH 4.7.9、4.12.1] */
#define A830_GMU_LEGACY_INIT_DONE       0xBABEFACEu    /* 核版本 ≤ 0x20010004 的 CM3_FW_INIT_RESULT */
#define A830_SPI_LEVEL_READBACK         0xA003u        /* armcpu_spi_attach 读回：电平、Group1、使能、优先级 0xA0 */
#define A830_SPI_READBACK_MASK          0xFF07u
#define A830_AHB_FENCE_POLLS            100u           /* IFPC：AHB_FENCE_CTRL 轮询次数，间隔 1 µs [KGSL gen8_irq_poll_fence] */
/* HFI 布局 [KGSL adreno_hfi.h][ARCH 0.3、4.7.5] */
#define A830_HFI_KGSL_QTBL_HEADERS      17u            /* KGSL HFI_QUEUE_HDR_MAX：848 = ALIGN(24 + 17×48, 16) */
#define A830_HFI_KGSL_DBG_PRIORITY      40u            /* KGSL HFI_DBG_PRI（Linux 布局三条队列都是 10） */
#define A830_HFI_MAX_PAYLOAD            254u           /* 头的 size 字段 8 位：含头 255 dword */
/* hfi_bwtable_cmd 的 dword 下标（头 = 0）与 ACD 表 [KGSL adreno_hfi.h、gen8_gmu_acd_probe] */
#define A830_HFI_BW_LEVEL_NUM           1u
#define A830_HFI_BW_CNOC_CMDS           2u
#define A830_HFI_BW_DDR_CMDS            3u
#define A830_HFI_BW_CNOC_WAIT           4u
#define A830_HFI_BW_DDR_WAIT            5u
#define A830_HFI_BW_CNOC_ADDRS          6u                                                        /* [6] */
#define A830_HFI_BW_CNOC_DATA           (A830_HFI_BW_CNOC_ADDRS + A830_HFI_BW_MAX_CNOC_CMDS)      /* [2][6] */
#define A830_HFI_BW_DDR_ADDRS           (A830_HFI_BW_CNOC_DATA + A830_HFI_BW_MAX_CNOC_LEVELS * A830_HFI_BW_MAX_CNOC_CMDS)  /* [8] */
#define A830_HFI_BW_DDR_DATA            (A830_HFI_BW_DDR_ADDRS + A830_HFI_BW_MAX_DDR_CMDS)        /* [16][8] */
#define A830_HFI_ACD_VERSION_IDX        1u
#define A830_HFI_ACD_ENABLE_IDX         2u
#define A830_HFI_ACD_STRIDE_IDX         3u
#define A830_HFI_ACD_LEVELS_IDX         4u
#define A830_HFI_ACD_DATA_IDX           5u
#define A830_HFI_ACD_TABLE_VERSION      1u
#define A830_HFI_ACD_TABLE_STRIDE       1u
/* AOSS QMP 描述符的其余偏移与链路状态 [LNX qcom_aoss.c]；平台层 Sm8750AossQmp.h 自带同值枚举，测试逐项比对 */
#define SM8750_AOSS_QMP_DESC_FEATURES   0x08u
#define SM8750_AOSS_QMP_UCORE_LINK_STATE 0x0Cu
#define SM8750_AOSS_QMP_UCORE_LINK_STATE_ACK 0x10u
#define SM8750_AOSS_QMP_UCORE_CH_STATE  0x14u
#define SM8750_AOSS_QMP_UCORE_CH_STATE_ACK 0x18u
#define SM8750_AOSS_QMP_UCORE_MBOX_SIZE 0x1Cu
#define SM8750_AOSS_QMP_UCORE_MBOX_OFFSET 0x20u
#define SM8750_AOSS_QMP_MCORE_LINK_STATE 0x24u
#define SM8750_AOSS_QMP_MCORE_LINK_STATE_ACK 0x28u
#define SM8750_AOSS_QMP_MCORE_CH_STATE  0x2Cu
#define SM8750_AOSS_QMP_MCORE_CH_STATE_ACK 0x30u
#define SM8750_AOSS_QMP_STATE_UP        0x0000FFFFu
#define SM8750_AOSS_QMP_STATE_DOWN      0xFFFF0000u
/* S8 V9c：A8XX 2D 引擎（A2D）实心填充，照 Turnip r2d 路径（tu_clear_blit.cc）[MESA a8xx_regs.txt、adreno_pm4.xml] */
#define A8XX_PM4_CP_WAIT_MEM_WRITES     0x12u
#define A8XX_PM4_CP_BLIT                0x2Cu          /* 负载：OP [3:0] */
#define A8XX_CP_BLIT_OP_SCALE           3u
#define A8XX_EVENT_CCU_CLEAN_COLOR      0x21u          /* vgt_event_type（A7XX 起） */
#define A8XX_GRAS_A2D_BLT_CNTL          0x08500u
#define A8XX_GRAS_A2D_DEST_TL           0x08505u       /* a6xx_reg_xy：X [13:0]，Y [29:16] */
#define A8XX_GRAS_A2D_DEST_BR           0x08506u
#define A8XX_RB_CCU_CACHE_CNTL          0x088E5u       /* COLOR_OFFSET [13:0]>>12、COLOR_CACHE_SIZE [15:14]、DEPTH_OFFSET [29:16]>>12、DEPTH_CACHE_SIZE [31:30] */
#define A8XX_RB_A2D_BLT_CNTL            0x08C00u
#define A8XX_RB_A2D_PIXEL_CNTL          0x08C01u
#define A8XX_RB_A2D_DEST_BUFFER_INFO    0x08C17u       /* COLOR_FORMAT [7:0]、TILE_MODE [9:8]、COLOR_SWAP [11:10] */
#define A8XX_RB_A2D_DEST_BUFFER_BASE    0x08C18u       /* reg64，64 字节对齐 */
#define A8XX_RB_A2D_DEST_BUFFER_PITCH   0x08C1Au       /* 字节 >> 6；单行缓冲为 0 */
#define A8XX_RB_A2D_CLEAR_COLOR_DW0     0x08C2Cu       /* DW0..DW3 */
#define A8XX_SP_A2D_OUTPUT_INFO         0x0A9BFu       /* HALF [0]、IFMT_TYPE [2:1]、COLOR_FORMAT [10:3]、SRGB [11]、MASK [15:12] */
#define A8XX_TPL1_A2D_BLT_CNTL          0x0B2D2u       /* RAW_COPY [0]、TYPE [31:29] */
#define A8XX_FMT6_32_UINT               0x4Bu          /* a6xx_enums.xml */
#define A8XX_R2D_INT32                  7u
#define A8XX_OUTPUT_IFMT_2D_UINT        2u
#define A8XX_TEX_2D                     1u
#define A8XX_A2D_BLT_CNTL(fmt, ifmt)    ((1u << 7) | (((uint32_t)(fmt) & 0xFFu) << 8) | (0xFu << 20) | (((uint32_t)(ifmt) & 7u) << 24))
#define A8XX_SP_A2D_OUTPUT_INFO_VALUE(type, fmt) ((((uint32_t)(type) & 3u) << 1) | (((uint32_t)(fmt) & 0xFFu) << 3) | (0xFu << 12))
#define A8XX_TPL1_A2D_BLT_CNTL_TYPE(t)  (((uint32_t)(t) & 7u) << 29)
#define A8XX_REG_XY(x, y)               (((uint32_t)(x) & 0x3FFFu) | (((uint32_t)(y) & 0x3FFFu) << 16))
/* A830 sysmem 的 CCU 布局（Mesa fd6_calc_gmem_cache_offsets，A830：6 个 CCU、12 MiB GMEM）：深度 0x870000、颜色 0x9F0000 */
#define A830_CCU_SYSMEM_DEPTH_OFFSET    0x00870000u
#define A830_CCU_SYSMEM_COLOR_OFFSET    0x009F0000u
#define A830_RB_CCU_CACHE_CNTL_SYSMEM   ((A830_CCU_SYSMEM_COLOR_OFFSET >> 12) | ((A830_CCU_SYSMEM_DEPTH_OFFSET >> 12) << 16))

A830_STATIC_ASSERT(A830_RB_CCU_CACHE_CNTL_SYSMEM == 0x087009F0u, "A8XX RB_CCU_CACHE_CNTL for sysmem");
A830_STATIC_ASSERT(A8XX_A2D_BLT_CNTL(A8XX_FMT6_32_UINT, A8XX_R2D_INT32) == 0x07F04B80u, "A2D_BLT_CNTL: solid R32_UINT, mask 0xf");
A830_STATIC_ASSERT(A830_HFI_BW_DDR_DATA + A830_HFI_BW_MAX_LEVELS * A830_HFI_BW_MAX_DDR_CMDS == A830_HFI_BW_TABLE_DWORDS,
                   "hfi_bwtable_cmd field indexes span the 160-dword table");
A830_STATIC_ASSERT(A830_HFI_KGSL_QUEUE_OFFSET(0) == ((24u + A830_HFI_KGSL_QTBL_HEADERS * 48u + 15u) & ~15u),
                   "KGSL queue table: 17 headers before the first queue");
A830_STATIC_ASSERT(A8XX_CP_SW_FAULT_OPCODE_ERROR == (1u << 8) && A8XX_RBBM_MISC_STATUS == 0x1Eu, "CP/RBBM fault bits");

#endif /* A830_REGS_H */

/* IOVAs and permissions follow pinned NativeAdrenoGpuContext. Each CPU
 * backing offset starts at a native16 boundary; holes are not GPU-mapped. */
typedef struct {uint64_t iova;uint32_t bytes,offset,permissions;} Ace6CpRange;
static const Ace6CpRange Ace6CpRanges[6]={
 {A830_GPU_VA_SQE,A830_GPU_VA_SQE_BYTES,0,5},
 {A830_GPU_VA_AQE,A830_GPU_VA_AQE_BYTES,0x1c000,5},
 {A830_GPU_VA_RING,A830_GPU_VA_RING_BYTES,0x24000,9},
 {A830_GPU_VA_MEMPTRS,A830_GPU_VA_KERNEL_PAGE_BYTES,0x2c000,11},
 {A830_GPU_VA_PWRUP,A830_GPU_VA_KERNEL_PAGE_BYTES,0x30000,11},
 {A830_GPU_VA_SCRATCH,A830_GPU_VA_KERNEL_PAGE_BYTES,0x34000,11}
};
enum {Ace6CpBackingBytes=0x38000,Ace6CpTableBytes=0x4000};
#endif

/* Input: hakios/devices/ace6/gpu/CpExecutionMemory.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_EXECUTION_MEMORY_H
#define ACE6_CP_EXECUTION_MEMORY_H
/* Already included: A830Regs.h */
/* Input: references/UniXNU-A830-kitset/kits/AdrenoPM4/AdrenoPM4.h */
/* SPDX-License-Identifier: MIT */
#ifndef ADRENO_PM4_H
#define ADRENO_PM4_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    AdrenoPM4Success = 0,
    AdrenoPM4InvalidArgument,
    AdrenoPM4InvalidHeader,
    AdrenoPM4Truncated,
    AdrenoPM4Capacity
} AdrenoPM4Status;

typedef struct {
    size_t header_word;
    uint32_t type;          /* 4 (register sequence) or 7 (opcode). */
    uint32_t identifier;    /* Register index or opcode; NOT authorization. */
    uint32_t payload_words;
} AdrenoPM4Packet;

/* Supported emission profile: 18-bit registers, 1..127 values; 7-bit
 * opcodes, 0..16383 values. No silent masking. Failure preserves *header. */
AdrenoPM4Status AdrenoPM4Type4(uint32_t reg, uint32_t count, uint32_t *header);
AdrenoPM4Status AdrenoPM4Type7(uint32_t opcode, uint32_t count, uint32_t *header);

/* Structural decoding only. A successful plan DOES NOT authorize register
 * writes, addresses, opcodes, indirect buffers or hardware submission.
 * Input is an immutable array of logical 32-bit words (little-endian on
 * the target). All extents must be real caller-owned accessible storage.
 * Input, output and count must not alias; input must remain immutable.
 * Validate the whole input and capacity before writing any packet record.
 * On failure, *count=0 and output is untouched. Empty input succeeds.
 * No allocation, recursion, payload interpretation, MMIO or completion. */
AdrenoPM4Status AdrenoPM4Plan(const uint32_t *words, size_t word_count,
    AdrenoPM4Packet *output, size_t capacity, size_t *count);
#ifdef __cplusplus
}
#endif
#endif

/* This one-shot experiment has exactly THREAD_CONTROL + CP_ME_INIT.
 * Compare CPU-produced ring words independently of the ring implementation.
 * Only two pointer shadows and the mapped 4 KiB pwrup page may be written
 * by the device. Every firmware byte, gap, scratch byte and other ring word
 * remains immutable. Acceptance is meaningful only after true DMA halt. */
static __attribute__((unused)) inline int Ace6CpExecutionPacket(uint32_t words[10])
{
 if(!words||AdrenoPM4Type7(A8XX_PM4_CP_THREAD_CONTROL,1,&words[0])!=AdrenoPM4Success||
  AdrenoPM4Type7(A8XX_PM4_CP_ME_INIT,A830_CP_ME_INIT_DWORDS,&words[2])!=AdrenoPM4Success)return -1;
 words[1]=A830_CP_THREAD_CONTROL_INIT;words[3]=A830_CP_ME_INIT_FEATURES;
 words[4]=A830_CP_ME_INIT_HW_CONTEXTS;words[5]=A830_CP_ME_INIT_ERROR_DETECT;
 words[6]=A830_CP_ME_INIT_OPERATION_MODE;words[7]=(uint32_t)A830_GPU_VA_PWRUP;
 words[8]=0;words[9]=A830_CP_ME_INIT_DYN_TRIPLETS;return 0;
}
static __attribute__((unused)) inline int Ace6CpExecutionMutable(uint32_t offset)
{
 return (offset>=0x30000&&offset<0x31000)||
  (offset>=0x2c000&&offset<0x2c004)||(offset>=0x2c008&&offset<0x2c00c);
}
static __attribute__((unused)) inline int Ace6CpSecurePacket(uint32_t words[12])
{
 if(!words||Ace6CpExecutionPacket(words)||
  AdrenoPM4Type7(A8XX_PM4_CP_SET_SECURE_MODE,1,&words[10])!=AdrenoPM4Success)return -1;
 words[11]=0;return 0;
}
#endif

/* Input: hakios/devices/ace6/gpu/MemWriteContract.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_MEM_WRITE_CONTRACT_H
#define ACE6_MEM_WRITE_CONTRACT_H
/* Already included: CpExecutionMemory.h */
/* Preparation only: no production callback binds this contract yet.
 * Fixed raw prefix 10+2, then CP_MEM_WRITE plus the pinned ring's 7-word
 * timestamp fence. No shader, IB, framed submission or arbitrary address.
 * IRQ-request bit stays in the upstream packet; GPU INT mask stays zero.
 * A polled completion is not proof of GPU-origin interrupt delivery. */
enum {Ace6MemWriteValue=0x08750830,Ace6MemWriteWords=23,Ace6MemWriteFence=1};
typedef struct {
 uint32_t phase,kicks,submitted,completed,stopped,retired,code;
} Ace6MemWriteLease;
static __attribute__((unused)) inline int Ace6MemWriteBad(Ace6MemWriteLease *s,unsigned code)
{if(!s->code)s->code=code;s->phase=5;return -1;}
static __attribute__((unused)) inline int Ace6MemWriteCanReturn(const Ace6MemWriteLease *s)
{return (s->phase==0||s->phase==4)&&!s->code;}
static __attribute__((unused)) inline int Ace6MemWriteExpected(uint32_t w[23])
{
 if(!w||Ace6CpSecurePacket(w)||AdrenoPM4Type7(A8XX_PM4_CP_MEM_WRITE,3,&w[12])!=AdrenoPM4Success||
  AdrenoPM4Type4(A8XX_CP_SCRATCH_GLOBAL(2),1,&w[16])!=AdrenoPM4Success||
  AdrenoPM4Type7(A8XX_PM4_CP_EVENT_WRITE7,4,&w[18])!=AdrenoPM4Success)return -1;
 w[13]=(uint32_t)A830_GPU_VA_SCRATCH;w[14]=0;w[15]=Ace6MemWriteValue;
 w[17]=1;w[19]=A8XX_EVENT_CACHE_CLEAN|A8XX_CP_EVENT_WRITE7_WRITE_ENABLED|A8XX_CP_EVENT_WRITE7_IRQ;
 w[20]=(uint32_t)A830_GPU_VA_MEMPTRS+4;w[21]=0;w[22]=1;return 0;
}
static __attribute__((unused)) inline int Ace6MemWriteBegin(Ace6MemWriteLease *s,int post_ready,int resident,int pinned)
{if(!s||s->phase||!post_ready||!resident||!pinned)return -1;s->phase=1;return 0;}
static __attribute__((unused)) inline int Ace6MemWriteCheckRing(const volatile uint32_t *ring,unsigned words)
{
 uint32_t expected[23]={};if(!ring||words!=8192||Ace6MemWriteExpected(expected))return -1;
 for(unsigned n=0;n<words;++n)if(ring[n]!=(n<23?expected[n]:0u))return -1;return 0;
}
static __attribute__((unused)) inline int Ace6MemWriteKick(Ace6MemWriteLease *s,const volatile uint32_t *ring,unsigned words,uint32_t wptr)
{
 if(s->phase!=1||s->kicks>=200||wptr!=23||Ace6MemWriteCheckRing(ring,words))return Ace6MemWriteBad(s,1);
 s->kicks++;return 0; /* Before I/O: a failed write may already be effective. */
}
static __attribute__((unused)) inline int Ace6MemWriteKickResult(Ace6MemWriteLease *s,int rc)
{return s->phase!=1?-1:(rc?Ace6MemWriteBad(s,2):0);}
static __attribute__((unused)) inline int Ace6MemWriteSubmitted(Ace6MemWriteLease *s,int rc,unsigned fence,unsigned submissions,unsigned wptr)
{
 if(s->phase!=1)return -1;
 if(rc||!s->kicks||fence!=1||submissions!=3||wptr!=23)return Ace6MemWriteBad(s,3);
 s->submitted=1;s->phase=2;return 0;
}
static __attribute__((unused)) inline int Ace6MemWriteCompleted(Ace6MemWriteLease *s,int wait_ok,unsigned retired_fence,unsigned observed,
 unsigned rptr,unsigned shadow,unsigned bv_shadow,unsigned scratch)
{
 if(s->phase!=2)return -1;
 if(!wait_ok||retired_fence!=1||observed!=1||rptr!=23||shadow!=23||bv_shadow>=8192||scratch!=Ace6MemWriteValue)
  return Ace6MemWriteBad(s,4);
 s->completed=1;return 0;
}
static __attribute__((unused)) inline int Ace6MemWriteStopped(Ace6MemWriteLease *s,int idle,int halt_written,unsigned gx,unsigned client,unsigned arb,int irq_mask_zero)
{
 if(s->phase!=2||!s->completed)return -1;
 if(!idle||!halt_written||!(gx&1)||!(client&1)||!(arb&2)||!irq_mask_zero)return Ace6MemWriteBad(s,5);
 s->stopped=1;s->phase=3;return 0;
}
static __attribute__((unused)) inline int Ace6MemWriteRetired(Ace6MemWriteLease *s,int roots_cleared,int data_checked,int resources_released)
{
 if(s->phase!=3||!s->stopped)return -1;
 if(!roots_cleared||!data_checked||!resources_released)return Ace6MemWriteBad(s,6);
 s->retired=1;s->phase=4;return 0;
}
/* Native16 packed offsets. All other bytes, including timestamp BV fence
 * +12, scratch padding and the committed power-up page, remain immutable. */
static __attribute__((unused)) inline int Ace6MemWriteMutableByte(unsigned off)
{return (off>=0x2c000&&off<0x2c00c)||(off>=0x34000&&off<0x34004);}
#endif

/* Input: hakios/devices/ace6/gpu/CoherenceReadPlan.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_COHERENCE_READ_PLAN_H
#define ACE6_COHERENCE_READ_PLAN_H
/* Already included: MemWriteContract.h */
/* Input: references/UniXNU-A830-kitset/kits/ArmSmmu4K/ArmSmmu4K.h */
/* SPDX-License-Identifier: MIT */
#ifndef ARM_SMMU_4K_H
#define ARM_SMMU_4K_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ArmSmmu4KSuccess = 0, ArmSmmu4KArgument, ArmSmmu4KBadRange,
    ArmSmmu4KOverlap, ArmSmmu4KCapacity, ArmSmmu4KBudget,
    ArmSmmu4KUnsupported, ArmSmmu4KStateMismatch,
    ArmSmmu4KIoError, ArmSmmu4KTimeout, ArmSmmu4KBusy, ArmSmmu4KFault
} ArmSmmu4KStatus;
typedef struct {
    unsigned input_bits;           /* 32..48, low-address TTBR0 profile. */
    unsigned output_bits;          /* 32,36,40,42,44,48. */
    uint64_t table_physical;        /* Caller-owned contiguous pool, aligned 4K. */
    size_t leaf_budget;            /* Explicit upper bound on mapping work. */
} ArmSmmu4KConfig;
enum {ArmSmmu4KRead=1,ArmSmmu4KWrite=2,ArmSmmu4KExecute=4,ArmSmmu4KPrivileged=8};
typedef struct {
    uint64_t iova, physical, bytes;
    unsigned permissions;          /* Read required; optional Write/Execute/Privileged. */
    unsigned writeback;            /* 0=normal NC, 1=normal WB/WA. */
    unsigned shareability;         /* 2=outer, 3=inner; explicit, no default. */
} ArmSmmu4KRange;
typedef struct {
    uint64_t root_physical;
    uint64_t mair;                 /* NC at index 0, WB/WA at index 1. */
    size_t table_pages, leaf_pages;
    unsigned start_level;
    unsigned upper_region;        /* 0=Build TTBR0, 1=BuildUpper TTBR1. */
} ArmSmmu4KResult;

/* Build inactive ARM LPAE stage-1 tables with ONLY 4K level-3 leaves.
 * Sorted disjoint low IOVA ranges; no sign extension or input conversion.
 * No resource may map the table pool. Conflicting cache/shareability/privilege
 * aliases refuse. Default 1/3 retains unprivileged PXN/UXN behavior. Execute
 * and Privileged explicitly describe DEVICE-stage1 accesses (e.g. firmware),
 * never CPU permissions or authorization to execute unauthenticated images.
 * All validation/capacity checks precede table writes. Failure zeros result
 * and leaves tables untouched. Success writes only result.table_pages pages.
 * Caller guarantees real accessible, disjoint storage, immutable inputs,
 * native-endian uint64_t table storage aligned to at least 8 bytes, actual
 * physical ownership and matching CPU attributes/cache maintenance.
 * NO MMIO, allocation, barriers, TLB operations or activation. This does NOT
 * prove hardware support, coherent walks or a live isolated GPU context. */
ArmSmmu4KStatus ArmSmmu4KBuild(const ArmSmmu4KConfig *config,
    const ArmSmmu4KRange *ranges, size_t range_count, uint64_t *tables,
    size_t table_capacity_pages, ArmSmmu4KResult *result);
/* Same native 4K format for TTBR1's upper, sign-extended address region.
 * IOVAs must already be in [2^64-2^input_bits,2^64); truncated low addresses
 * refuse. Uses the architectural partial-root index width. No lower-region
 * remapping, page-size conversion, MMIO or translation activation occurs. */
ArmSmmu4KStatus ArmSmmu4KBuildUpper(const ArmSmmu4KConfig *config,
    const ArmSmmu4KRange *ranges, size_t range_count, uint64_t *tables,
    size_t table_capacity_pages, ArmSmmu4KResult *result);
#ifdef __cplusplus
}
#endif
#endif

#include <string.h>
/* Preparation only. V4 needs a live-leaf transaction, barrier-only visibility
 * and bounded TLB maintenance; building an inactive table does not test V4.
 * V9a needs eight dirty CPU writes with NO clean during its readback rounds.
 * This contract never grants write-coherent mappings or a coherence level. */
enum {
 Ace6CoherenceNativeBytes=16384,Ace6CoherenceGpuBytes=4096,
 Ace6CoherenceV4Iova=0x400000,Ace6CoherenceV9Iova=0x404000,
 Ace6CoherenceV4Words=16,Ace6CoherenceLines=64,Ace6CoherenceRounds=8,
 Ace6CoherenceV4CopyWords=97,Ace6CoherenceV9CopyWords=387,
 Ace6CoherenceV4End=127,Ace6CoherenceFinalEnd=3279
};
static __attribute__((unused)) inline uint32_t Ace6CoherenceV4Pattern(unsigned);
static __attribute__((unused)) inline uint32_t Ace6CoherenceV9Pattern(unsigned,unsigned,unsigned);
static __attribute__((unused)) inline int Ace6CoherenceCopy(unsigned,uint32_t *,unsigned);
static __attribute__((unused)) inline unsigned Ace6CoherenceCopyWords(unsigned);
/* XNU's default WB CPU mapping is SH=2 (outer shareable); SH=3 is also
 * shareable. Neither CPU attribute is proof of GPU coherence. The device
 * V9a leaf remains WB+IS, and only the measured copies can qualify reads. */
static __attribute__((unused)) inline int Ace6CoherenceCpuParMatches(uint64_t par,uint64_t physical)
{
 const unsigned sh=(unsigned)((par>>7)&3);
 return !(par&1)&&(par>>56)==0xff&&(sh==2||sh==3)&&
  (par&UINT64_C(0x0000000ffffff000))==physical;
}
static __attribute__((unused)) inline int Ace6CoherenceAppendFence(uint32_t *ring,unsigned *at,unsigned sequence)
{
 if(!ring||!at||*at>8192-7||AdrenoPM4Type4(A8XX_CP_SCRATCH_GLOBAL(2),1,&ring[*at])!=AdrenoPM4Success)return -1;
 ring[*at+1]=sequence;
 if(AdrenoPM4Type7(A8XX_PM4_CP_EVENT_WRITE7,4,&ring[*at+2])!=AdrenoPM4Success)return -1;
 ring[*at+3]=A830_FENCE_EVENT_IRQ;ring[*at+4]=(uint32_t)A830_GPU_VA_MEMPTRS+A830_MEMPTRS_FENCE;
 ring[*at+5]=0;ring[*at+6]=sequence;*at+=7;return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceExpectedRing(uint32_t *ring,unsigned capacity,unsigned *end)
{
 if(!ring||!end||capacity<8192)return -1;for(unsigned n=0;n<8192;++n)ring[n]=0;
 uint32_t mem[23]={};if(Ace6MemWriteExpected(mem))return -1;
 for(unsigned n=0;n<23;++n)ring[n]=mem[n];unsigned at=23;
 for(unsigned submission=0;submission<9;++submission){
  uint32_t words[Ace6CoherenceV9CopyWords]={};const unsigned which=submission?1:0;
  const int count=Ace6CoherenceCopy(which,words,Ace6CoherenceV9CopyWords);if(count<0||(unsigned)count!=Ace6CoherenceCopyWords(which))return -1;
  if(at+(unsigned)count+7>8192)return -1;memcpy(ring+at,words,(unsigned)count*4);at+=(unsigned)count;
  if(Ace6CoherenceAppendFence(ring,&at,submission+2))return -1;
 }
 *end=at;return at==Ace6CoherenceFinalEnd?0:-1;
}
static __attribute__((unused)) inline int Ace6CoherenceExpectedScratch(uint32_t *out,unsigned capacity,int complete)
{
 if(!out||capacity<1024)return -1;for(unsigned n=0;n<1024;++n)out[n]=0;
 out[0]=Ace6MemWriteValue;if(!complete)return 0;
 for(unsigned n=0;n<16;++n)out[0x100/4+n]=Ace6CoherenceV4Pattern(n);
 for(unsigned n=0;n<64;++n)out[0x200/4+n]=Ace6CoherenceV9Pattern(7,n,0);
 return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceCheckRingThrough(const volatile uint32_t *ring,unsigned capacity,unsigned submissions)
{
 if(!ring||capacity!=8192||submissions>9)return -1;uint32_t prefix[23]={};if(Ace6MemWriteExpected(prefix))return -1;
 for(unsigned n=0;n<23;++n)if(ring[n]!=prefix[n])return -1;unsigned at=23;
 for(unsigned submission=0;submission<submissions;++submission){
  uint32_t words[394]={};const int count=Ace6CoherenceCopy(submission?1:0,words,387);if(count<0)return -1;
  unsigned end=(unsigned)count;if(Ace6CoherenceAppendFence(words,&end,submission+2))return -1;
  for(unsigned n=0;n<end;++n)if(ring[at+n]!=words[n])return -1;at+=end;
 }
 if(at!=(submissions?127+394*(submissions-1):23))return -1;
 for(;at<8192;++at)if(ring[at])return -1;return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceCheckRing(const volatile uint32_t *ring,unsigned capacity)
{return Ace6CoherenceCheckRingThrough(ring,capacity,9);}
static __attribute__((unused)) inline uint32_t Ace6CoherenceScratchWord(unsigned n)
{
 if(n==0)return Ace6MemWriteValue;
 if(n>=0x100/4&&n<0x100/4+16)return Ace6CoherenceV4Pattern(n-0x100/4);
 if(n>=0x200/4&&n<0x200/4+64)return Ace6CoherenceV9Pattern(7,n-0x200/4,0);
 return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceMutableByte(unsigned off)
{return (off>=0x2c000&&off<0x2c00c)||(off>=0x34000&&off<0x34004)||(off>=0x34100&&off<0x34140)||(off>=0x34200&&off<0x34300);}
static __attribute__((unused)) inline uint32_t Ace6CoherenceV4Pattern(unsigned word)
{return 0x4f4f0000u|word*0x111u;}
static __attribute__((unused)) inline uint32_t Ace6CoherenceV9Pattern(unsigned round,unsigned line,unsigned word)
{return 0xa9000000u|(round<<20)|(line<<8)|word;}
static __attribute__((unused)) inline ArmSmmu4KRange Ace6CoherenceRange(unsigned which,uint64_t physical)
{
 ArmSmmu4KRange r={which?Ace6CoherenceV9Iova:Ace6CoherenceV4Iova,physical,4096,
  ArmSmmu4KRead|ArmSmmu4KPrivileged,which?1u:0u,which?3u:2u};return r;
}
static __attribute__((unused)) inline int Ace6CoherenceAllocationPair(uint64_t a,uint64_t b,unsigned bits)
{
 if(bits!=36||!a||!b||((a|b)&16383)||a>((UINT64_C(1)<<36)-16384)||b>((UINT64_C(1)<<36)-16384))return 0;
 return a+16384<=b||b+16384<=a;
}
static __attribute__((unused)) inline unsigned Ace6CoherenceCopyWords(unsigned which)
{return which?387:97;}
static __attribute__((unused)) inline int Ace6CoherenceCopy(unsigned which,uint32_t *out,unsigned capacity)
{
 if(which>1||!out||capacity<Ace6CoherenceCopyWords(which))return -1;
 unsigned at=0;
 if(which){if(AdrenoPM4Type7(A8XX_PM4_CP_EVENT_WRITE7,1,&out[at++])!=AdrenoPM4Success)return -1;out[at++]=A8XX_EVENT_CACHE_INVALIDATE7;}
 const unsigned count=which?64:16,stride=which?64:4,source=which?0x404000:0x400000,dest=which?0x302200:0x302100;
 for(unsigned n=0;n<count;++n){
  if(AdrenoPM4Type7(A8XX_PM4_CP_MEM_TO_MEM,5,&out[at++])!=AdrenoPM4Success)return -1;
  out[at++]=0;out[at++]=dest+4*n;out[at++]=0;out[at++]=source+stride*n;out[at++]=0;
 }
 if(AdrenoPM4Type7(A8XX_PM4_CP_WAIT_MEM_WRITES,0,&out[at++])!=AdrenoPM4Success)return -1;
 return at==Ace6CoherenceCopyWords(which)?(int)at:-1;
}
typedef struct {
 unsigned phase,rounds,v4_checked,v9_checked,code;
} Ace6CoherenceReadLease;
static __attribute__((unused)) inline int Ace6CoherenceReadBad(Ace6CoherenceReadLease *s,unsigned code)
{if(!s->code)s->code=code;s->phase=5;return -1;}
static __attribute__((unused)) inline int Ace6CoherenceReadBegin(Ace6CoherenceReadLease *s,int native_pinned,int live_leaf_owner,int resident)
{if(!s||s->phase||!native_pinned||!live_leaf_owner||!resident)return -1;s->phase=1;return 0;}
static __attribute__((unused)) inline int Ace6CoherenceV4Observed(Ace6CoherenceReadLease *s,const volatile uint32_t *out,
 unsigned fence,unsigned target,int wait_ok,int table_cleaned)
{
 if(s->phase!=1)return -1;
 if(!out||!wait_ok||fence!=2||target!=127||table_cleaned)return Ace6CoherenceReadBad(s,1);
 for(unsigned n=0;n<16;++n)if(out[n]!=Ace6CoherenceV4Pattern(n))return Ace6CoherenceReadBad(s,2);
 s->v4_checked=16;s->phase=2;return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceV9Observed(Ace6CoherenceReadLease *s,unsigned round,
 const volatile uint32_t *out,unsigned fence,unsigned target,int wait_ok,int cpu_cleaned)
{
 if(s->phase!=2||round!=s->rounds||round>=8)return Ace6CoherenceReadBad(s,3);
 if(!out||!wait_ok||fence!=3+round||target!=127+394*(round+1)||cpu_cleaned)return Ace6CoherenceReadBad(s,4);
 for(unsigned n=0;n<64;++n)if(out[n]!=Ace6CoherenceV9Pattern(round,n,0))return Ace6CoherenceReadBad(s,5);
 s->v9_checked+=64;s->rounds++;if(s->rounds==8)s->phase=3;return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceReadRetired(Ace6CoherenceReadLease *s,int halted,int unmapped,int tlb_synced,int backing_released)
{
 if(s->phase!=3||!s->v4_checked||s->rounds!=8)return -1;
 if(!halted||!unmapped||!tlb_synced||!backing_released)return Ace6CoherenceReadBad(s,6);
 s->phase=4;return 0;
}
#endif

#include <string.h>
/* Native16 packed backing for the pinned CP's six fixed GPU ranges.
 * Permissions match NativeAdrenoGpuContext: RX microcode, privileged RO
 * ring, privileged RW data. CPU native pages never mix these objects.
 * This class does not map an SMMU, write MMIO or start SQE/CP. */
class Ace6CpBacking final {
 NativeAdrenoMemory tables_,data_;
 uint32_t phase_=0,held_=0;
 size_t table_bytes_=Ace6CpTableBytes;
 size_t sqe_bytes_=0,aqe_bytes_=0;
 NativeAdrenoFirmwareView sqe_{},aqe_{};
 IOReturn retain(IOReturn rc){phase_=4;if(data_.backed())data_.quarantine();if(tables_.backed())tables_.quarantine();return rc;}
 IOReturn release(){
  if((held_&2)&&data_.retireAfterQuiescence())return retain(kIOReturnIOError);held_&=~2u;
  if((held_&1)&&tables_.retireAfterQuiescence())return retain(kIOReturnIOError);held_&=~1u;
  if(data_.release()||tables_.release())return retain(kIOReturnIOError);phase_=3;return kIOReturnSuccess;
 }
public:
 bool canReturn()const{return (phase_==0||phase_==3)&&!data_.backed()&&!tables_.backed();}
 uint32_t phase()const{return phase_;}
 const NativeAdrenoMemory &data()const{return data_;}
 const NativeAdrenoMemory &tables()const{return tables_;}
 NativeAdrenoMemory &ownedTables(){return tables_;}
 NativeAdrenoMemory &ownedData(){return data_;}
 IOReturn prepare(const uint8_t *sqe,size_t sn,const uint8_t *aqe,size_t an,size_t table_bytes=Ace6CpTableBytes){
  if(phase_||data_.backed()||tables_.backed())return kIOReturnBusy;
  if(table_bytes!=16384&&table_bytes!=32768&&table_bytes!=49152&&table_bytes!=Ace6WideTableBytes)return kIOReturnBadArgument;table_bytes_=table_bytes;
  const NativeAdrenoFirmwareRules sr={ACE6_GPU_FW_SQE_BYTES,ACE6_GPU_FW_SQE_SHA256},ar={ACE6_GPU_FW_AQE_BYTES,ACE6_GPU_FW_AQE_SHA256};
  IOReturn rc=NativeAdrenoFirmware::validate(sqe,sn,&sr,&sqe_);if(rc)return rc;
  rc=NativeAdrenoFirmware::validate(aqe,an,&ar,&aqe_);if(rc)return rc;
  rc=tables_.allocate(table_bytes_,36,true,table_bytes_);if(rc){if(tables_.backed())return retain(rc);return rc;}
  rc=data_.allocate(Ace6CpBackingBytes,36,true,Ace6CpBackingBytes);
  if(rc){if(data_.backed())return retain(rc);if(tables_.release())return retain(rc);return rc;}
  if(!tables_.mapping()||!data_.mapping()||tables_.spanCount()!=1||data_.spanCount()!=1||
   tables_.backingBytes()!=table_bytes_||data_.backingBytes()!=Ace6CpBackingBytes||
   tables_.spans()[0].bytes!=table_bytes_||data_.spans()[0].bytes!=Ace6CpBackingBytes||
   ((tables_.spans()[0].physical|data_.spans()[0].physical)&16383))return retain(kIOReturnUnsupported);
  rc=data_.makeWriteCombined();if(rc)return retain(rc);
  auto *p=static_cast<uint8_t *>(data_.mapping());memset(p,0,Ace6CpBackingBytes);
  rc=A830Cp::stageMicrocode(sqe,sn,p,Ace6CpRanges[0].bytes,&sqe_bytes_);if(rc)return retain(rc);
  rc=A830Cp::stageMicrocode(aqe,an,p+Ace6CpRanges[1].offset,Ace6CpRanges[1].bytes,&aqe_bytes_);if(rc)return retain(rc);
  phase_=1;return kIOReturnSuccess;
 }
 bool check(bool quiesced=false)const{
  if((phase_!=1&&!(phase_==2&&quiesced))||!data_.mapping()||sqe_bytes_!=sqe_.length-4||aqe_bytes_!=aqe_.length-4)return false;
  const auto *p=static_cast<const uint8_t *>(data_.mapping());
  for(uint32_t n=0;n<Ace6CpBackingBytes;++n){
   uint8_t want=0;
   if(n<sqe_bytes_)want=sqe_.bytes[n+4];
   else if(n>=Ace6CpRanges[1].offset&&n-Ace6CpRanges[1].offset<aqe_bytes_)want=aqe_.bytes[n-Ace6CpRanges[1].offset+4];
   if(p[n]!=want)return false;
  }return true;
 }
 bool coldCheckAfterQuiescence(){
  return phase_==2&&!data_.acquireDeviceWrites(0,data_.bytes())&&check(true);
 }
 bool armExecution(){return phase_==2&&check(true)&&!data_.publishForDevice(0,Ace6CpBackingBytes,true);}
 bool executionCheckAfterQuiescence(bool cp_completed,bool bus_halted,bool secure=false){
  if(phase_!=2||!cp_completed||!bus_halted||!data_.mapping()||
   data_.acquireDeviceWrites(0,data_.bytes())||sqe_bytes_!=sqe_.length-4||aqe_bytes_!=aqe_.length-4)return false;
  const auto *p=static_cast<const uint8_t *>(data_.mapping());uint32_t packet[12]={};
  if(secure?Ace6CpSecurePacket(packet):Ace6CpExecutionPacket(packet))return false;
  const unsigned command_bytes=secure?48:40,target=secure?12:10;
  uint32_t br=0,bv=0;memcpy(&br,p+0x2c000,4);memcpy(&bv,p+0x2c008,4);
  if(br!=target||bv>=A830_GPU_VA_RING_BYTES/4)return false;
  for(uint32_t n=0;n<Ace6CpBackingBytes;++n){
   if(Ace6CpExecutionMutable(n))continue;
   uint8_t want=0;
   if(n<sqe_bytes_)want=sqe_.bytes[n+4];
   else if(n>=0x1c000&&n-0x1c000<aqe_bytes_)want=aqe_.bytes[n-0x1c000+4];
   else if(n>=0x24000&&n<0x24000+command_bytes)want=reinterpret_cast<const uint8_t *>(packet)[n-0x24000];
   if(p[n]!=want)return false;
  }return true;
 }
 IOReturn publish(){
  if(phase_!=1||held_||!check())return kIOReturnNotReady;
  if(tables_.publishForDevice(0,table_bytes_,false)||data_.publishForDevice(0,Ace6CpBackingBytes,false))return retain(kIOReturnIOError);
  if(tables_.holdForDevice())return retain(kIOReturnIOError);held_=1;
  if(data_.holdForDevice())return retain(kIOReturnIOError);held_|=2;phase_=2;return kIOReturnSuccess;
 }
 bool memWriteArmCheck()const{
  if(phase_!=2||!data_.mapping())return false;
  const auto *p=static_cast<const uint8_t *>(data_.mapping());uint32_t prefix[12]={},br=0,fence=0,scratch=0;
  if(Ace6CpSecurePacket(prefix)||memcmp(p+0x24000,prefix,sizeof prefix))return false;
  for(unsigned n=sizeof prefix;n<0x8000;++n)if(p[0x24000+n])return false;
  memcpy(&br,p+0x2c000,4);memcpy(&fence,p+0x2c004,4);memcpy(&scratch,p+0x34000,4);
  return br==12&&!fence&&!scratch;
 }
 bool armMemWrite(){return phase_==2&&memWriteArmCheck();}
 bool armCoherence(){return phase_==2;}
 bool memWriteCheckAfterQuiescence(bool complete,bool halted,bool coherence=false){
  if(phase_!=2||!complete||!halted||!data_.mapping()||data_.acquireDeviceWrites(0,data_.bytes()))return false;
  return memWriteImage(coherence);
 }
 /* Snapshot only after the fixed CP fence and idle observation. This does
  * not grant stop/free permission and does not replace final acquisition. */
 bool nopBaselineAfterFixedIdle(bool completed,bool idle){
  return phase_==2&&completed&&idle&&data_.mapping()&&
   !data_.acquireDeviceWrites(0,data_.bytes())&&memWriteImage(false);
 }
 bool memWriteImage(bool coherence=false)const{
  if(phase_!=2||!data_.mapping())return false;
  const auto *p=static_cast<const uint8_t *>(data_.mapping());uint32_t packet[23]={},br=0,bv=0,fence=0,scratch=0;
  if(Ace6MemWriteExpected(packet))return false;
  memcpy(&br,p+0x2c000,4);memcpy(&fence,p+0x2c004,4);memcpy(&bv,p+0x2c008,4);memcpy(&scratch,p+0x34000,4);
  if(br!=(coherence?Ace6CoherenceFinalEnd:23)||bv>=8192||fence!=(coherence?10u:1u)||scratch!=Ace6MemWriteValue)return false;
  if(coherence){
   if(Ace6CoherenceCheckRing(reinterpret_cast<const volatile uint32_t *>(p+0x24000),8192))return false;
   const auto *s=reinterpret_cast<const volatile uint32_t *>(p+0x34000);
   for(unsigned n=0;n<1024;++n)if(s[n]!=Ace6CoherenceScratchWord(n))return false;
  }
  for(unsigned n=0;n<Ace6CpBackingBytes;++n){
   if((coherence?Ace6CoherenceMutableByte(n):Ace6MemWriteMutableByte(n))||(n>=0x30000&&n<0x31000)||
    (coherence&&n>=0x24000&&n<0x2c000))continue;
   uint8_t want=0;
   if(n<sqe_bytes_)want=sqe_.bytes[n+4];
   else if(n>=0x1c000&&n-0x1c000<aqe_bytes_)want=aqe_.bytes[n-0x1c000+4];
   else if(n>=0x24000&&n<0x24000+sizeof packet)want=reinterpret_cast<const uint8_t *>(packet)[n-0x24000];
   if(p[n]!=want)return false;
  }return true;
 }
 /* Before any CP start: table programming alone never permits device-memory
  * release. A future orchestrator must prove unmap/TLBI and master quiescence
  * before using finish; a failed fence/stop must retain this entire object. */
 IOReturn finish(bool mappings_cleared,bool masters_quiesced){
  if(phase_!=2||!mappings_cleared||!masters_quiesced)return kIOReturnBusy;
  return release();
 }
 IOReturn cancel(){if(phase_!=1||held_)return kIOReturnNotReady;if(!check())return retain(kIOReturnIOError);return release();}
 IOReturn failedDevice(){return retain(kIOReturnIOError);}
};
#endif

/* Input: hakios/devices/ace6/gpu/NativeClientBoot.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_CLIENT_BOOT_H
#define ACE6_NATIVE_CLIENT_BOOT_H
#ifdef __cplusplus
extern "C" {
#endif
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
int hakios_ace6_gpu_client_bootstrap(void);
int hakios_ace6_gpu_client_profile(void);
int hakios_ace6_gpu_client_enum_profile(void);
int hakios_ace6_gpu_client_device_profile(void);
int hakios_ace6_gpu_client_wide_profile(void);
int hakios_ace6_gpu_client_capture_profile(void);
int hakios_ace6_gpu_client_backing_profile(void);
unsigned hakios_ace6_gpu_client_capture_limit(void);
int hakios_ace6_gpu_client_render_profile(void);
int hakios_ace6_gpu_client_automatic_profile(void);
int hakios_ace6_gpu_client_fixed_profile(void);
int hakios_ace6_gpu_client_write_profile(void);
int hakios_ace6_gpu_client_cross_profile(void);
int hakios_ace6_gpu_client_repeat_profile(void);
int hakios_ace6_gpu_client_stop_requested(void);
int hakios_ace6_gpu_client_prepare_return(void);
int hakios_ace6_gpu_client_can_return(void);
int hakios_ace6_gpu_client_timed_return_ready(void);
#else
static __attribute__((unused)) inline int hakios_ace6_gpu_client_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_enum_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_device_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_wide_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_capture_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_backing_profile(void){return 0;}
static __attribute__((unused)) inline unsigned hakios_ace6_gpu_client_capture_limit(void){return 262144;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_render_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_fixed_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_write_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_cross_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_repeat_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_stop_requested(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_prepare_return(void){return 1;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_can_return(void){return 1;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_timed_return_ready(void){return 1;}
#endif
#ifdef __cplusplus
}
#endif
#endif

/* Input: hakios/devices/ace6/gpu/CpMemoryService.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_MEMORY_SERVICE_H
#define ACE6_CP_MEMORY_SERVICE_H
#include <stdint.h>
#include <stddef.h>
/* Input: hakios/devices/ace6/gpu/CoherenceService.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_COHERENCE_SERVICE_H
#define ACE6_COHERENCE_SERVICE_H
#include <stdint.h>
typedef struct {
 uint32_t phase,enabled,operation,code,active,cpu_checked,leaf_phase,leaf_step,leaf_code;
 uint32_t leaf_stores,leaf_cleans,leaf_syncs,leaf_polls,rounds,read_phase,padding_checked;
 uint64_t table_pa,v4_pa,v9_pa,par[16];
 uint32_t leaf_index;
 uint64_t leaf_value;
} Ace6CoherenceReport;
typedef struct {
 void *cookie;int (*ready)(void *);
 int (*read32)(void *,uint32_t,uint32_t *);int (*write32)(void *,uint32_t,uint32_t);
 uint64_t (*now_us)(void *);int (*delay_us)(void *,unsigned);
} Ace6CoherencePlatform;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_coherence_enable(void);
int hakios_ace6_gpu_coherence_enabled(void);
unsigned hakios_ace6_gpu_coherence_active(void);
int hakios_ace6_gpu_coherence_can_return(void);
int hakios_ace6_gpu_coherence_prepare_return(void);
int hakios_ace6_gpu_coherence_sources_check(void);
int hakios_ace6_gpu_coherence_v9_range(uint64_t *);
int hakios_ace6_gpu_coherence_leaf_insert(void);
int hakios_ace6_gpu_coherence_leaf_remove(int);
int hakios_ace6_gpu_coherence_observe_v4(unsigned,unsigned,int);
int hakios_ace6_gpu_coherence_dirty_v9(unsigned);
int hakios_ace6_gpu_coherence_observe_v9(unsigned,unsigned,unsigned,int);
const Ace6CoherenceReport *hakios_ace6_gpu_coherence_report(void);
const Ace6CoherencePlatform *hakios_ace6_gpu_coherence_platform(void);
#ifdef __cplusplus
}
#endif
#endif

typedef struct {
 uint32_t phase,enabled,prepared,published,checked,released,code,active;
 uint32_t bytes,table_bytes,sqe_bytes,aqe_bytes,table_lo,table_hi,data_lo,data_hi;
 uint32_t execution_armed,execution_stopped,immutable_checked,mutable_bytes;
 uint32_t secure_armed,secure_completed;
 uint32_t post_armed,post_committed,post_checked,post_hash,post_retired,post_retire_hash;
 uint32_t memwrite_armed,memwrite_stopped,memwrite_fence,memwrite_scratch,memwrite_rptr,memwrite_shadow,memwrite_bv;
 uint32_t coherence_armed,coherence_retired;
 uint32_t nop_armed,nop_stopped,nop_checked;
} Ace6CpMemoryReport;
/* Private fixed-buffer view; native ABI remains unchanged. Available only
 * while the published backing is pinned; no allocation or mapping occurs. */
typedef struct {uintptr_t ring,memptrs;uint32_t ring_bytes,memptrs_bytes;uintptr_t pwrup;uint32_t pwrup_bytes;uintptr_t scratch;uint32_t scratch_bytes;} Ace6CpSetupView;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_cp_images(const uint8_t **,size_t *,const uint8_t **,size_t *);
int hakios_ace6_gpu_cp_memory_enable(void);
int hakios_ace6_gpu_cp_memory_enabled(void);
unsigned hakios_ace6_gpu_cp_memory_active(void);
int hakios_ace6_gpu_cp_memory_prepare(void *,unsigned);
int hakios_ace6_gpu_cp_memory_publish(void);
int hakios_ace6_gpu_cp_memory_release(int);
int hakios_ace6_gpu_cp_memory_can_return(void);
int hakios_ace6_gpu_cp_memory_prepare_return(void);
const Ace6CpMemoryReport *hakios_ace6_gpu_cp_memory_report(void);
int hakios_ace6_gpu_cp_memory_setup_view(Ace6CpSetupView *);
int hakios_ace6_gpu_cp_memory_execution_begin(void);
int hakios_ace6_gpu_cp_memory_execution_stopped(int,int);
int hakios_ace6_gpu_cp_memory_secure_begin(void);
int hakios_ace6_gpu_cp_memory_secure_stopped(int,int);
int hakios_ace6_gpu_cp_memory_post_begin(int);
int hakios_ace6_gpu_cp_memory_post_commit(const void *,unsigned);
int hakios_ace6_gpu_cp_memory_memwrite_begin(int,int);
int hakios_ace6_gpu_cp_memory_memwrite_stopped(unsigned,unsigned,int,unsigned,unsigned,unsigned,int);
int hakios_ace6_gpu_cp_memory_coherence_begin(void);
int hakios_ace6_gpu_cp_memory_coherence_retired(int);
int hakios_ace6_gpu_cp_memory_coherence_stopped(unsigned,unsigned,int,unsigned,unsigned,unsigned,int);
#ifdef __cplusplus
}
#endif
#endif

/* Input: hakios/devices/ace6/gpu/SmmuContextMemory.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_SMMU_CONTEXT_MEMORY_H
#define ACE6_SMMU_CONTEXT_MEMORY_H
#include <stdint.h>
typedef struct {
 uintptr_t tables,data;
 uint64_t table_physical,data_physical;
 uint32_t table_bytes,data_bytes;
} Ace6SmmuBacking;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_smmu_memory_prepare(unsigned,unsigned,Ace6SmmuBacking *);
int hakios_ace6_gpu_smmu_memory_publish(unsigned);
int hakios_ace6_gpu_smmu_memory_release(unsigned);
unsigned hakios_ace6_gpu_smmu_memory_active(void);
#ifdef __cplusplus
}
#endif
#endif

/* Input: hakios/devices/ace6/gpu/NativeVmService.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_VM_SERVICE_H
#define ACE6_NATIVE_VM_SERVICE_H
/* Already included: SmmuContextMemory.h */
/* Input: references/UniXNU-A830-kitset/kits/ArmSmmu4K/ArmSmmu4KContext.h */
/* SPDX-License-Identifier: MIT */
#ifndef ARM_SMMU_4K_CONTEXT_H
#define ARM_SMMU_4K_CONTEXT_H
/* Already included: ArmSmmu4K.h */
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    /* A config/result pair from Build, BuildUpper or LivePrepare; NULL pair disables it.
     * A live arena may have zero mapped leaves while retaining its table topology.
     * Both enabled regions need distinct physical pools and equal OAS/MAIR.
     * The trusted caller retains actual pool ownership and immutable results. */
    const ArmSmmu4KConfig *lower, *upper;
    const ArmSmmu4KResult *lower_tables, *upper_tables;
    uint32_t id0, id2;       /* Raw SMMUv2 identification register values. */
    unsigned asid;          /* 0..65535, ownership managed by the caller. */
    unsigned coherent_walk; /* Explicit: 1=inner WBWA, 0=outer NC. */
    unsigned stall_on_fault, continue_after_fault; /* Each 0 or 1. */
} ArmSmmu4KContextConfig;
typedef struct {
    uint32_t cbar, cba2r, tcr, tcr2, mair0, mair1, sctlr, reserved_zero;
    uint64_t ttbr0, ttbr1;
} ArmSmmu4KContextImage;

/* Encode AArch64 stage1, stage2-bypass native4K SMMUv2 context registers.
 * Capability/width/result/refusal checks precede publishing an image. Failure
 * zeros it. Both TG0/TG1 select 4K even for a disabled region. No MMIO, power,
 * stream/context assignment, cache barriers, TLB operations or activation.
 * ID inputs are not proof that the caller read actual hardware. Inputs,
 * their pointed-to configs/results, and output must be disjoint and immutable
 * throughout the call; this is a trusted kernel integration boundary. */
ArmSmmu4KStatus ArmSmmu4KEncodeContext(const ArmSmmu4KContextConfig *,
    ArmSmmu4KContextImage *);
/* Compare all supplied readback fields with the freshly encoded expected
 * image. Caller must read real hardware and independently walk its actual
 * TTBR tables, verify ownership/coherency and handle faults/TLB lifetime.
 * Matching caller-supplied values alone never qualify an active GPU mapping. */
ArmSmmu4KStatus ArmSmmu4KValidateContextReadback(const ArmSmmu4KContextConfig *,
    const ArmSmmu4KContextImage *);
#ifdef __cplusplus
}
#endif
#endif

typedef struct {
 void *cookie;
 int (*thread)(void *);int (*owned)(void *,uint64_t,size_t);
 int (*inactive)(void *,uint64_t,size_t);int (*stopped)(void *);
 int (*retired)(void *,uint64_t);
 int (*read32)(void *,uint32_t,uint32_t *);
 int (*write32)(void *,uint32_t,uint32_t);int (*write64)(void *,uint32_t,uint64_t);
 int (*barrier)(void *);
} Ace6NativeVmPlatform;
typedef struct {
 uint32_t enabled,phase,code,prepared,attached,detached,retired;
 uint32_t kernel_objects,kernel_leaves,table_pages,holds,clients,client_bytes,cpu_bytes;
 uint32_t live_checks,reads,writes32,writes64,denied,fault_calls,faulted;
 uint64_t table_pa,data_pa;
} Ace6NativeVmDeviceReport;
#ifdef __cplusplus
extern "C" {
#endif
#ifdef HAKIOS_ACE6_GPU_NATIVE_VM
int hakios_ace6_gpu_native_vm_enable(void);
int hakios_ace6_gpu_native_vm_enabled(void);
int hakios_ace6_gpu_native_vm_prepare(const Ace6NativeVmPlatform *,uint32_t,uint32_t,uint32_t,const Ace6SmmuBacking *,ArmSmmu4KConfig *,ArmSmmu4KResult *);
int hakios_ace6_gpu_native_vm_run(void);
/* Split lifecycle for a CP owner: attach before starting masters, drain the
 * service and prove full master stop before detach, clear roots before retire. */
int hakios_ace6_gpu_native_vm_attach(void);
int hakios_ace6_gpu_native_vm_detach_stopped(void);
void *hakios_ace6_gpu_native_vm_live(void);
int hakios_ace6_gpu_native_vm_retire(void);
int hakios_ace6_gpu_native_vm_can_return(void);
int hakios_ace6_gpu_native_vm_prepare_return(void);
const Ace6NativeVmDeviceReport *hakios_ace6_gpu_native_vm_report(void);
void *hakios_ace6_gpu_cp_native_owner(unsigned);
#else
static __attribute__((unused)) inline int hakios_ace6_gpu_native_vm_enabled(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_native_vm_can_return(void){return 1;}
static __attribute__((unused)) inline int hakios_ace6_gpu_native_vm_prepare_return(void){return 1;}
#endif
#ifdef __cplusplus
}
#endif
#endif

/* Input: hakios/devices/ace6/gpu/CpNopMemory.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_NOP_MEMORY_H
#define ACE6_CP_NOP_MEMORY_H
/* Input: hakios/devices/ace6/gpu/CpNopReadback.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_NOP_READBACK_H
#define ACE6_CP_NOP_READBACK_H
/* Input: hakios/devices/ace6/gpu/CpCommandDoorbell.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_COMMAND_DOORBELL_H
#define ACE6_CP_COMMAND_DOORBELL_H
/* Already included: NativeAdrenoRing.h */
/* Input: hakios/devices/ace6/gpu/CpInitLease.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_INIT_LEASE_H
#define ACE6_CP_INIT_LEASE_H
#include <stdint.h>
/* Already included: A830Regs.h */
/* Input: hakios/devices/ace6/gpu/CpInitWords.h */
/* SPDX-License-Identifier: MIT */
/* Generated from unchanged A830Cp::hwInit, Annibale 5/16/32, LLCC off. */
#ifndef ACE6_CP_INIT_WORDS_H
#define ACE6_CP_INIT_WORDS_H
#include <stdint.h>
typedef struct {uint32_t reg,value;} Ace6CpInitWord;
static const Ace6CpInitWord Ace6CpInitWords[]={
 {0x81cu,0x0u},
 {0x3c45u,0x0u},
 {0xau,0x0u},
 {0x62u,0x0u},
 {0x19eu,0xffffffffu},
 {0xf08u,0x4000000u},
 {0xf09u,0x0u},
 {0xae10u,0x4000000u},
 {0xae11u,0x0u},
 {0xe08u,0xfffff000u},
 {0xe09u,0x1ffffu},
 {0xe06u,0xfffff000u},
 {0xe07u,0x1ffffu},
 {0x1fc41u,0x4u},
 {0x81cu,0x2000u},
 {0x8700u,0x60u},
 {0x81cu,0x1000u},
 {0x8700u,0x60u},
 {0x8e08u,0x6u},
 {0x8f00u,0x20006u},
 {0x81cu,0x0u},
 {0xae02u,0x26u},
 {0xb604u,0x6u},
 {0xb607u,0x3fe05ff4u},
 {0xb608u,0x3fa0ebeeu},
 {0xb609u,0x3f5193edu},
 {0xb60au,0x3f0243f0u},
 {0xb60bu,0x0u},
 {0xb60cu,0x3fd093e8u},
 {0xb60du,0x3f4133dcu},
 {0xb60eu,0x3ea1dfdbu},
 {0xb60fu,0x3e0283e0u},
 {0xb610u,0xac2bu},
 {0xb611u,0xf01du},
 {0xb612u,0x114412u},
 {0xb613u,0x21980au},
 {0xb614u,0x51ec05u},
 {0xb615u,0x380eu},
 {0xb616u,0x3ff09001u},
 {0xb617u,0x3fc10bfau},
 {0xb618u,0x3f9193f7u},
 {0xb619u,0x3f7227f7u},
 {0xe11u,0x81u},
 {0x814u,0x101u},
 {0xe12u,0x10240e0u},
 {0x8u,0x22122212u},
 {0x440u,0x1u},
 {0x5ecu,0x1u},
 {0x10u,0x30u},
 {0x11u,0x30u},
 {0x9du,0x40u},
 {0xae0fu,0x3fu},
 {0xae08u,0x44000000u},
 {0xae09u,0xc00000u},
 {0xae0au,0x300000u},
 {0xae6bu,0x80u},
 {0xb600u,0x10100000u},
 {0xb602u,0x724u},
 {0xe01u,0x80000u},
 {0xf01u,0x1000u},
 {0xf02u,0x800u},
 {0xe04u,0x80000u},
 {0xe16u,0x100u},
 {0xe10u,0x20u},
 {0xdf0u,0x800u},
 {0x81cu,0x1000u},
 {0x8702u,0x800u},
 {0x9e0au,0x1u},
 {0x9e0du,0x10010000u},
 {0x9e64u,0x2u},
 {0x9e50u,0x3u},
 {0x9f20u,0x200u},
 {0x9e22u,0x400000u},
 {0x9e23u,0x500050u},
 {0x8e07u,0x68u},
 {0x8e09u,0xc000000u},
 {0x8f01u,0x7u},
 {0x8f02u,0x4000u},
 {0xa600u,0x8000u},
 {0xa639u,0x500050u},
 {0xa63au,0x600060u},
 {0xa63bu,0x200020u},
 {0xa63cu,0x100020u},
 {0x9741u,0x1u},
 {0x81cu,0x2000u},
 {0x8702u,0x800u},
 {0x9e0au,0x1u},
 {0x9e0du,0x10010000u},
 {0x9e64u,0x2u},
 {0x9e50u,0x3u},
 {0x9f20u,0x200u},
 {0x9e22u,0x400000u},
 {0x9e23u,0x500050u},
 {0xa600u,0x8000u},
 {0xa639u,0x500050u},
 {0xa63au,0x600060u},
 {0xa63bu,0x200020u},
 {0xa63cu,0x100020u},
 {0x9741u,0x1u},
 {0x81cu,0x0u},
 {0x2fu,0x40cfffffu},
 {0x58fu,0x40000000u},
 {0x23b0eu,0xff000000u},
 {0x1fc40u,0x20u},
 {0x1fc10u,0x1u},
 {0x81cu,0x1000u},
 {0x84eu,0xffff000bu},
 {0x81cu,0x2000u},
 {0x84eu,0xffff000bu},
 {0x81cu,0x0u},
 {0x850u,0xe8c0000u},
 {0x851u,0x22c03b4u},
 {0x852u,0x807c0440u},
 {0x853u,0x17c0580u},
 {0x854u,0x847c05e0u},
 {0x855u,0x14074au},
 {0x856u,0x980759u},
 {0x857u,0x789u},
 {0x858u,0x4c078cu},
 {0x859u,0x80a40800u},
 {0x85au,0x82bc0837u},
 {0x85bu,0x32408e7u},
 {0x85cu,0x830c08ecu},
 {0x85du,0x894009b1u},
 {0x85eu,0x40ce0u},
 {0x85fu,0xdf0u},
 {0x860u,0x80000df1u},
 {0x861u,0x80000e01u},
 {0x862u,0xfffc0e03u},
 {0x863u,0x83143c00u},
 {0x864u,0x7ffc3cc6u},
 {0x865u,0x87fc8600u},
 {0x866u,0x83fc8e00u},
 {0x867u,0x8f00u},
 {0x868u,0x86f88f01u},
 {0x869u,0x87fc9600u},
 {0x86au,0xb94981au},
 {0x86bu,0x87fc9e00u},
 {0x86cu,0x87fca600u},
 {0x86du,0x8000ae00u},
 {0x86eu,0x8010ae02u},
 {0x86fu,0x8018ae08u},
 {0x870u,0x8dbcae10u},
 {0x871u,0xfffcb600u},
 {0x872u,0xfffcdc00u},
 {0x873u,0x7ffcfc00u},
 {0x874u,0x80fd8400u},
 {0x875u,0x4fd8440u},
 {0x876u,0xfffd8580u},
 {0x877u,0xfffdb400u},
 {0x878u,0x91ddf400u},
 {0x879u,0x1e1df878u},
 {0x87au,0x8ca5f930u},
 {0x87bu,0xfffe0000u},
 {0x87cu,0x81fe7800u},
 {0x87du,0xe067880u},
 {0x87eu,0x80067882u},
 {0x88fu,0x80027c02u},
 {0x81cu,0x1000u},
 {0x8afu,0x80027c02u},
 {0x81cu,0x2000u},
 {0x8afu,0x80027c02u},
 {0x81cu,0x0u},
 {0x81cu,0x1000u},
 {0x84du,0x6fu},
 {0x8b8u,0x7e83f7fu},
 {0x8b4u,0x77fu},
 {0x81cu,0x2000u},
 {0x84du,0xfu},
 {0x8b8u,0x7e83f7fu},
 {0x8b4u,0x77fu},
 {0x81cu,0x4000u},
 {0x84du,0xfu},
 {0x8b8u,0x7e83f7fu},
 {0x8b4u,0x77fu},
 {0x81cu,0x5000u},
 {0x84du,0xfu},
 {0x8b8u,0x7e83f7fu},
 {0x8b4u,0x77fu},
 {0x81cu,0x6000u},
 {0x84du,0xfu},
 {0x8b8u,0x7e83f7fu},
 {0x8b4u,0x77fu},
 {0x81cu,0x7000u},
 {0x84du,0xfu},
 {0x8b8u,0x7e83f7fu},
 {0x8b4u,0x77fu},
 {0x81cu,0x0u},
 {0x8b6u,0x7f007fu},
 {0xf803u,0x0u},
 {0xf800u,0x0u},
 {0xf801u,0x0u},
 {0xf802u,0x0u},
};
static const uint32_t Ace6CpInitReads[]={
 0xau,
 0x6au,
 0x81cu,
 0x8b5u,
 0x3c45u,
 0x1fc40u,
};
enum {Ace6CpInitWordCount=sizeof Ace6CpInitWords/sizeof Ace6CpInitWords[0],Ace6CpInitReadCount=sizeof Ace6CpInitReads/sizeof Ace6CpInitReads[0]};
#endif

/* Input: hakios/devices/ace6/gpu/CpPostLease.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_POST_LEASE_H
#define ACE6_CP_POST_LEASE_H
#include <stdint.h>
/* Already included: A830Regs.h */
/* Input: hakios/devices/ace6/gpu/CpPostWords.h */
/* SPDX-License-Identifier: MIT */
/* Generated from pinned programGmemProtect/patchPwrup and explicit readback. */
#ifndef ACE6_CP_POST_WORDS_H
#define ACE6_CP_POST_WORDS_H
#include <stdint.h>
typedef struct {uint32_t kind,reg,value,aperture,capture;} Ace6CpPostOp;
static const Ace6CpPostOp Ace6CpPostOps[]={
 {1,0x81cu,0x1000u,0x0u,0},
 {3,0x0u,0x0u,0x1000u,0},
 {2,0x81cu,0x0u,0x1000u,0},
 {1,0x8e09u,0xc000000u,0x1000u,0},
 {1,0x81cu,0x0u,0x1000u,0},
 {3,0x0u,0x0u,0x0u,0},
 {2,0x81cu,0x0u,0x0u,0},
 {1,0x81cu,0x1000u,0x0u,0},
 {3,0x0u,0x0u,0x1000u,0},
 {2,0x81cu,0x0u,0x1000u,0},
 {2,0x8e09u,0x0u,0x1000u,0},
 {1,0x81cu,0x0u,0x1000u,0},
 {3,0x0u,0x0u,0x0u,0},
 {2,0x81cu,0x0u,0x0u,0},
 {1,0x81cu,0x0u,0x0u,0},
 {3,0x0u,0x0u,0x0u,0},
 {2,0x81cu,0x0u,0x0u,0},
 {2,0x440u,0x0u,0x0u,1},
 {2,0x58fu,0x0u,0x0u,2},
 {2,0x5ecu,0x0u,0x0u,3},
 {2,0xae02u,0x0u,0x0u,4},
 {2,0xae12u,0x0u,0x0u,5},
 {2,0xae13u,0x0u,0x0u,6},
 {2,0xae08u,0x0u,0x0u,7},
 {2,0xae09u,0x0u,0x0u,8},
 {2,0xae0au,0x0u,0x0u,9},
 {2,0xae0fu,0x0u,0x0u,10},
 {2,0xae6cu,0x0u,0x0u,11},
 {2,0x8b6u,0x0u,0x0u,12},
 {2,0x460u,0x0u,0x0u,13},
 {2,0x850u,0x0u,0x0u,14},
 {2,0x851u,0x0u,0x0u,15},
 {2,0x852u,0x0u,0x0u,16},
 {2,0x853u,0x0u,0x0u,17},
 {2,0x854u,0x0u,0x0u,18},
 {2,0x855u,0x0u,0x0u,19},
 {2,0x856u,0x0u,0x0u,20},
 {2,0x857u,0x0u,0x0u,21},
 {2,0x858u,0x0u,0x0u,22},
 {2,0x859u,0x0u,0x0u,23},
 {2,0x85au,0x0u,0x0u,24},
 {2,0x85bu,0x0u,0x0u,25},
 {2,0x85cu,0x0u,0x0u,26},
 {2,0x85du,0x0u,0x0u,27},
 {2,0x85eu,0x0u,0x0u,28},
 {2,0x85fu,0x0u,0x0u,29},
 {2,0x860u,0x0u,0x0u,30},
 {2,0x861u,0x0u,0x0u,31},
 {2,0x862u,0x0u,0x0u,32},
 {2,0x863u,0x0u,0x0u,33},
 {2,0x864u,0x0u,0x0u,34},
 {2,0x865u,0x0u,0x0u,35},
 {2,0x866u,0x0u,0x0u,36},
 {2,0x867u,0x0u,0x0u,37},
 {2,0x868u,0x0u,0x0u,38},
 {2,0x869u,0x0u,0x0u,39},
 {2,0x86au,0x0u,0x0u,40},
 {2,0x86bu,0x0u,0x0u,41},
 {2,0x86cu,0x0u,0x0u,42},
 {2,0x86du,0x0u,0x0u,43},
 {2,0x86eu,0x0u,0x0u,44},
 {2,0x86fu,0x0u,0x0u,45},
 {2,0x870u,0x0u,0x0u,46},
 {2,0x871u,0x0u,0x0u,47},
 {2,0x872u,0x0u,0x0u,48},
 {2,0x873u,0x0u,0x0u,49},
 {2,0x874u,0x0u,0x0u,50},
 {2,0x875u,0x0u,0x0u,51},
 {2,0x876u,0x0u,0x0u,52},
 {2,0x877u,0x0u,0x0u,53},
 {2,0x878u,0x0u,0x0u,54},
 {2,0x879u,0x0u,0x0u,55},
 {2,0x87au,0x0u,0x0u,56},
 {2,0x87bu,0x0u,0x0u,57},
 {2,0x87cu,0x0u,0x0u,58},
 {2,0x87du,0x0u,0x0u,59},
 {2,0x87eu,0x0u,0x0u,60},
 {2,0x87fu,0x0u,0x0u,61},
 {2,0x880u,0x0u,0x0u,62},
 {2,0x881u,0x0u,0x0u,63},
 {2,0x882u,0x0u,0x0u,64},
 {2,0x883u,0x0u,0x0u,65},
 {2,0x884u,0x0u,0x0u,66},
 {2,0x885u,0x0u,0x0u,67},
 {2,0x886u,0x0u,0x0u,68},
 {2,0x887u,0x0u,0x0u,69},
 {2,0x888u,0x0u,0x0u,70},
 {2,0x889u,0x0u,0x0u,71},
 {2,0x88au,0x0u,0x0u,72},
 {2,0x88bu,0x0u,0x0u,73},
 {2,0x88cu,0x0u,0x0u,74},
 {2,0x88du,0x0u,0x0u,75},
 {2,0x88eu,0x0u,0x0u,76},
 {2,0x88fu,0x0u,0x0u,77},
 {2,0xe01u,0x0u,0x0u,78},
 {2,0xe10u,0x0u,0x0u,79},
 {2,0xe12u,0x0u,0x0u,80},
 {2,0xe04u,0x0u,0x0u,81},
 {2,0xf01u,0x0u,0x0u,82},
 {2,0xf02u,0x0u,0x0u,83},
 {2,0xf08u,0x0u,0x0u,84},
 {2,0xf09u,0x0u,0x0u,85},
 {2,0xf0au,0x0u,0x0u,86},
 {2,0xf0bu,0x0u,0x0u,87},
 {2,0xf06u,0x0u,0x0u,88},
 {2,0xf07u,0x0u,0x0u,89},
 {2,0xf04u,0x0u,0x0u,90},
 {2,0xf05u,0x0u,0x0u,91},
 {2,0xe16u,0x0u,0x0u,92},
 {2,0xe06u,0x0u,0x0u,93},
 {2,0xe07u,0x0u,0x0u,94},
 {2,0xe08u,0x0u,0x0u,95},
 {2,0xe09u,0x0u,0x0u,96},
 {2,0xe11u,0x0u,0x0u,97},
 {2,0xdf0u,0x0u,0x0u,98},
 {2,0x8f00u,0x0u,0x0u,99},
 {2,0xae6bu,0x0u,0x0u,100},
 {2,0xae10u,0x0u,0x0u,101},
 {2,0xae11u,0x0u,0x0u,102},
 {2,0xae6du,0x0u,0x0u,103},
 {2,0xb604u,0x0u,0x0u,104},
 {2,0xb600u,0x0u,0x0u,105},
 {2,0xb602u,0x0u,0x0u,106},
 {2,0xb606u,0x0u,0x0u,107},
 {2,0xb607u,0x0u,0x0u,108},
 {2,0xb608u,0x0u,0x0u,109},
 {2,0xb609u,0x0u,0x0u,110},
 {2,0xb60au,0x0u,0x0u,111},
 {2,0xb60bu,0x0u,0x0u,112},
 {2,0xb60cu,0x0u,0x0u,113},
 {2,0xb60du,0x0u,0x0u,114},
 {2,0xb60eu,0x0u,0x0u,115},
 {2,0xb60fu,0x0u,0x0u,116},
 {2,0xb610u,0x0u,0x0u,117},
 {2,0xb611u,0x0u,0x0u,118},
 {2,0xb612u,0x0u,0x0u,119},
 {2,0xb613u,0x0u,0x0u,120},
 {2,0xb614u,0x0u,0x0u,121},
 {2,0xb615u,0x0u,0x0u,122},
 {2,0xb616u,0x0u,0x0u,123},
 {2,0xb617u,0x0u,0x0u,124},
 {2,0xb618u,0x0u,0x0u,125},
 {2,0xb619u,0x0u,0x0u,126},
 {1,0x81cu,0x1000u,0x0u,0},
 {3,0x0u,0x0u,0x1000u,0},
 {2,0x81cu,0x0u,0x1000u,0},
 {2,0x8b4u,0x0u,0x1000u,127},
 {2,0x8b8u,0x0u,0x1000u,128},
 {2,0x84eu,0x0u,0x1000u,129},
 {2,0x8afu,0x0u,0x1000u,130},
 {2,0x8600u,0x0u,0x1000u,131},
 {2,0x8700u,0x0u,0x1000u,132},
 {2,0x8702u,0x0u,0x1000u,133},
 {2,0x8e07u,0x0u,0x1000u,134},
 {2,0x8e06u,0x0u,0x1000u,135},
 {2,0x8e08u,0x0u,0x1000u,136},
 {2,0x8f00u,0x0u,0x1000u,137},
 {2,0x8f01u,0x0u,0x1000u,138},
 {2,0x8f02u,0x0u,0x1000u,139},
 {2,0x8e09u,0x0u,0x1000u,140},
 {2,0x8e50u,0x0u,0x1000u,141},
 {2,0x9741u,0x0u,0x1000u,142},
 {2,0x9e50u,0x0u,0x1000u,143},
 {2,0x9f20u,0x0u,0x1000u,144},
 {2,0x9e22u,0x0u,0x1000u,145},
 {2,0x9e23u,0x0u,0x1000u,146},
 {2,0x9e0au,0x0u,0x1000u,147},
 {2,0x9e0du,0x0u,0x1000u,148},
 {2,0x9e64u,0x0u,0x1000u,149},
 {2,0xa639u,0x0u,0x1000u,150},
 {2,0xa63au,0x0u,0x1000u,151},
 {2,0xa63bu,0x0u,0x1000u,152},
 {2,0xa63cu,0x0u,0x1000u,153},
 {2,0xa600u,0x0u,0x1000u,154},
 {1,0x81cu,0x2000u,0x1000u,0},
 {3,0x0u,0x0u,0x2000u,0},
 {2,0x81cu,0x0u,0x2000u,0},
 {2,0x8b4u,0x0u,0x2000u,155},
 {2,0x8b8u,0x0u,0x2000u,156},
 {2,0x84eu,0x0u,0x2000u,157},
 {2,0x8afu,0x0u,0x2000u,158},
 {2,0x8600u,0x0u,0x2000u,159},
 {2,0x8700u,0x0u,0x2000u,160},
 {2,0x8702u,0x0u,0x2000u,161},
 {2,0x9741u,0x0u,0x2000u,162},
 {2,0x9e50u,0x0u,0x2000u,163},
 {2,0x9f20u,0x0u,0x2000u,164},
 {2,0x9e22u,0x0u,0x2000u,165},
 {2,0x9e23u,0x0u,0x2000u,166},
 {2,0x9e0au,0x0u,0x2000u,167},
 {2,0x9e0du,0x0u,0x2000u,168},
 {2,0x9e64u,0x0u,0x2000u,169},
 {2,0xa639u,0x0u,0x2000u,170},
 {2,0xa63au,0x0u,0x2000u,171},
 {2,0xa63bu,0x0u,0x2000u,172},
 {2,0xa63cu,0x0u,0x2000u,173},
 {2,0xa600u,0x0u,0x2000u,174},
 {1,0x81cu,0x3000u,0x2000u,0},
 {3,0x0u,0x0u,0x3000u,0},
 {2,0x81cu,0x0u,0x3000u,0},
 {2,0x8b4u,0x0u,0x3000u,175},
 {2,0x8b8u,0x0u,0x3000u,176},
 {2,0x84eu,0x0u,0x3000u,177},
 {2,0x8afu,0x0u,0x3000u,178},
 {1,0x81cu,0x4000u,0x3000u,0},
 {3,0x0u,0x0u,0x4000u,0},
 {2,0x81cu,0x0u,0x4000u,0},
 {2,0x8b4u,0x0u,0x4000u,179},
 {2,0x8b8u,0x0u,0x4000u,180},
 {1,0x81cu,0x5000u,0x4000u,0},
 {3,0x0u,0x0u,0x5000u,0},
 {2,0x81cu,0x0u,0x5000u,0},
 {2,0x8b4u,0x0u,0x5000u,181},
 {2,0x8b8u,0x0u,0x5000u,182},
 {1,0x81cu,0x6000u,0x5000u,0},
 {3,0x0u,0x0u,0x6000u,0},
 {2,0x81cu,0x0u,0x6000u,0},
 {2,0x8b4u,0x0u,0x6000u,183},
 {2,0x8b8u,0x0u,0x6000u,184},
 {1,0x81cu,0x7000u,0x6000u,0},
 {3,0x0u,0x0u,0x7000u,0},
 {2,0x81cu,0x0u,0x7000u,0},
 {2,0x8b4u,0x0u,0x7000u,185},
 {2,0x8b8u,0x0u,0x7000u,186},
 {1,0x81cu,0x0u,0x7000u,0},
 {3,0x0u,0x0u,0x0u,0},
 {2,0x81cu,0x0u,0x0u,0},
 {3,0x0u,0x0u,0x0u,0},
};
typedef struct {uint32_t value,capture;} Ace6CpPostImageWord;
static const Ace6CpPostImageWord Ace6CpPostImage[]={
 {0x0u,0},
 {0x0u,0},
 {0x0u,0},
 {0x3c314du,0},
 {0x440u,0},
 {0x0u,1},
 {0x58fu,0},
 {0x0u,2},
 {0x5ecu,0},
 {0x0u,3},
 {0xae02u,0},
 {0x0u,4},
 {0xae12u,0},
 {0x0u,5},
 {0xae13u,0},
 {0x0u,6},
 {0xae08u,0},
 {0x0u,7},
 {0xae09u,0},
 {0x0u,8},
 {0xae0au,0},
 {0x0u,9},
 {0xae0fu,0},
 {0x0u,10},
 {0xae6cu,0},
 {0x0u,11},
 {0x8b6u,0},
 {0x0u,12},
 {0x460u,0},
 {0x0u,13},
 {0x850u,0},
 {0x0u,14},
 {0x851u,0},
 {0x0u,15},
 {0x852u,0},
 {0x0u,16},
 {0x853u,0},
 {0x0u,17},
 {0x854u,0},
 {0x0u,18},
 {0x855u,0},
 {0x0u,19},
 {0x856u,0},
 {0x0u,20},
 {0x857u,0},
 {0x0u,21},
 {0x858u,0},
 {0x0u,22},
 {0x859u,0},
 {0x0u,23},
 {0x85au,0},
 {0x0u,24},
 {0x85bu,0},
 {0x0u,25},
 {0x85cu,0},
 {0x0u,26},
 {0x85du,0},
 {0x0u,27},
 {0x85eu,0},
 {0x0u,28},
 {0x85fu,0},
 {0x0u,29},
 {0x860u,0},
 {0x0u,30},
 {0x861u,0},
 {0x0u,31},
 {0x862u,0},
 {0x0u,32},
 {0x863u,0},
 {0x0u,33},
 {0x864u,0},
 {0x0u,34},
 {0x865u,0},
 {0x0u,35},
 {0x866u,0},
 {0x0u,36},
 {0x867u,0},
 {0x0u,37},
 {0x868u,0},
 {0x0u,38},
 {0x869u,0},
 {0x0u,39},
 {0x86au,0},
 {0x0u,40},
 {0x86bu,0},
 {0x0u,41},
 {0x86cu,0},
 {0x0u,42},
 {0x86du,0},
 {0x0u,43},
 {0x86eu,0},
 {0x0u,44},
 {0x86fu,0},
 {0x0u,45},
 {0x870u,0},
 {0x0u,46},
 {0x871u,0},
 {0x0u,47},
 {0x872u,0},
 {0x0u,48},
 {0x873u,0},
 {0x0u,49},
 {0x874u,0},
 {0x0u,50},
 {0x875u,0},
 {0x0u,51},
 {0x876u,0},
 {0x0u,52},
 {0x877u,0},
 {0x0u,53},
 {0x878u,0},
 {0x0u,54},
 {0x879u,0},
 {0x0u,55},
 {0x87au,0},
 {0x0u,56},
 {0x87bu,0},
 {0x0u,57},
 {0x87cu,0},
 {0x0u,58},
 {0x87du,0},
 {0x0u,59},
 {0x87eu,0},
 {0x0u,60},
 {0x87fu,0},
 {0x0u,61},
 {0x880u,0},
 {0x0u,62},
 {0x881u,0},
 {0x0u,63},
 {0x882u,0},
 {0x0u,64},
 {0x883u,0},
 {0x0u,65},
 {0x884u,0},
 {0x0u,66},
 {0x885u,0},
 {0x0u,67},
 {0x886u,0},
 {0x0u,68},
 {0x887u,0},
 {0x0u,69},
 {0x888u,0},
 {0x0u,70},
 {0x889u,0},
 {0x0u,71},
 {0x88au,0},
 {0x0u,72},
 {0x88bu,0},
 {0x0u,73},
 {0x88cu,0},
 {0x0u,74},
 {0x88du,0},
 {0x0u,75},
 {0x88eu,0},
 {0x0u,76},
 {0x88fu,0},
 {0x0u,77},
 {0xe01u,0},
 {0x0u,78},
 {0xe10u,0},
 {0x0u,79},
 {0xe12u,0},
 {0x0u,80},
 {0xe04u,0},
 {0x0u,81},
 {0xf01u,0},
 {0x0u,82},
 {0xf02u,0},
 {0x0u,83},
 {0xf08u,0},
 {0x0u,84},
 {0xf09u,0},
 {0x0u,85},
 {0xf0au,0},
 {0x0u,86},
 {0xf0bu,0},
 {0x0u,87},
 {0xf06u,0},
 {0x0u,88},
 {0xf07u,0},
 {0x0u,89},
 {0xf04u,0},
 {0x0u,90},
 {0xf05u,0},
 {0x0u,91},
 {0xe16u,0},
 {0x0u,92},
 {0xe06u,0},
 {0x0u,93},
 {0xe07u,0},
 {0x0u,94},
 {0xe08u,0},
 {0x0u,95},
 {0xe09u,0},
 {0x0u,96},
 {0xe11u,0},
 {0x0u,97},
 {0xdf0u,0},
 {0x0u,98},
 {0x8f00u,0},
 {0x0u,99},
 {0xae6bu,0},
 {0x0u,100},
 {0xae10u,0},
 {0x0u,101},
 {0xae11u,0},
 {0x0u,102},
 {0xae6du,0},
 {0x0u,103},
 {0xb604u,0},
 {0x0u,104},
 {0xb600u,0},
 {0x0u,105},
 {0xb602u,0},
 {0x0u,106},
 {0xb606u,0},
 {0x0u,107},
 {0xb607u,0},
 {0x0u,108},
 {0xb608u,0},
 {0x0u,109},
 {0xb609u,0},
 {0x0u,110},
 {0xb60au,0},
 {0x0u,111},
 {0xb60bu,0},
 {0x0u,112},
 {0xb60cu,0},
 {0x0u,113},
 {0xb60du,0},
 {0x0u,114},
 {0xb60eu,0},
 {0x0u,115},
 {0xb60fu,0},
 {0x0u,116},
 {0xb610u,0},
 {0x0u,117},
 {0xb611u,0},
 {0x0u,118},
 {0xb612u,0},
 {0x0u,119},
 {0xb613u,0},
 {0x0u,120},
 {0xb614u,0},
 {0x0u,121},
 {0xb615u,0},
 {0x0u,122},
 {0xb616u,0},
 {0x0u,123},
 {0xb617u,0},
 {0x0u,124},
 {0xb618u,0},
 {0x0u,125},
 {0xb619u,0},
 {0x0u,126},
 {0x1000u,0},
 {0x8b4u,0},
 {0x0u,127},
 {0x1000u,0},
 {0x8b8u,0},
 {0x0u,128},
 {0x1000u,0},
 {0x84eu,0},
 {0x0u,129},
 {0x1000u,0},
 {0x8afu,0},
 {0x0u,130},
 {0x1000u,0},
 {0x8600u,0},
 {0x0u,131},
 {0x1000u,0},
 {0x8700u,0},
 {0x0u,132},
 {0x1000u,0},
 {0x8702u,0},
 {0x0u,133},
 {0x1000u,0},
 {0x8e07u,0},
 {0x0u,134},
 {0x1000u,0},
 {0x8e06u,0},
 {0x0u,135},
 {0x1000u,0},
 {0x8e08u,0},
 {0x0u,136},
 {0x1000u,0},
 {0x8f00u,0},
 {0x0u,137},
 {0x1000u,0},
 {0x8f01u,0},
 {0x0u,138},
 {0x1000u,0},
 {0x8f02u,0},
 {0x0u,139},
 {0x1000u,0},
 {0x8e09u,0},
 {0x0u,140},
 {0x1000u,0},
 {0x8e50u,0},
 {0x0u,141},
 {0x1000u,0},
 {0x9741u,0},
 {0x0u,142},
 {0x1000u,0},
 {0x9e50u,0},
 {0x0u,143},
 {0x1000u,0},
 {0x9f20u,0},
 {0x0u,144},
 {0x1000u,0},
 {0x9e22u,0},
 {0x0u,145},
 {0x1000u,0},
 {0x9e23u,0},
 {0x0u,146},
 {0x1000u,0},
 {0x9e0au,0},
 {0x0u,147},
 {0x1000u,0},
 {0x9e0du,0},
 {0x0u,148},
 {0x1000u,0},
 {0x9e64u,0},
 {0x0u,149},
 {0x1000u,0},
 {0xa639u,0},
 {0x0u,150},
 {0x1000u,0},
 {0xa63au,0},
 {0x0u,151},
 {0x1000u,0},
 {0xa63bu,0},
 {0x0u,152},
 {0x1000u,0},
 {0xa63cu,0},
 {0x0u,153},
 {0x1000u,0},
 {0xa600u,0},
 {0x0u,154},
 {0x2000u,0},
 {0x8b4u,0},
 {0x0u,155},
 {0x2000u,0},
 {0x8b8u,0},
 {0x0u,156},
 {0x2000u,0},
 {0x84eu,0},
 {0x0u,157},
 {0x2000u,0},
 {0x8afu,0},
 {0x0u,158},
 {0x2000u,0},
 {0x8600u,0},
 {0x0u,159},
 {0x2000u,0},
 {0x8700u,0},
 {0x0u,160},
 {0x2000u,0},
 {0x8702u,0},
 {0x0u,161},
 {0x2000u,0},
 {0x9741u,0},
 {0x0u,162},
 {0x2000u,0},
 {0x9e50u,0},
 {0x0u,163},
 {0x2000u,0},
 {0x9f20u,0},
 {0x0u,164},
 {0x2000u,0},
 {0x9e22u,0},
 {0x0u,165},
 {0x2000u,0},
 {0x9e23u,0},
 {0x0u,166},
 {0x2000u,0},
 {0x9e0au,0},
 {0x0u,167},
 {0x2000u,0},
 {0x9e0du,0},
 {0x0u,168},
 {0x2000u,0},
 {0x9e64u,0},
 {0x0u,169},
 {0x2000u,0},
 {0xa639u,0},
 {0x0u,170},
 {0x2000u,0},
 {0xa63au,0},
 {0x0u,171},
 {0x2000u,0},
 {0xa63bu,0},
 {0x0u,172},
 {0x2000u,0},
 {0xa63cu,0},
 {0x0u,173},
 {0x2000u,0},
 {0xa600u,0},
 {0x0u,174},
 {0x3000u,0},
 {0x8b4u,0},
 {0x0u,175},
 {0x3000u,0},
 {0x8b8u,0},
 {0x0u,176},
 {0x3000u,0},
 {0x84eu,0},
 {0x0u,177},
 {0x3000u,0},
 {0x8afu,0},
 {0x0u,178},
 {0x4000u,0},
 {0x8b4u,0},
 {0x0u,179},
 {0x4000u,0},
 {0x8b8u,0},
 {0x0u,180},
 {0x5000u,0},
 {0x8b4u,0},
 {0x0u,181},
 {0x5000u,0},
 {0x8b8u,0},
 {0x0u,182},
 {0x6000u,0},
 {0x8b4u,0},
 {0x0u,183},
 {0x6000u,0},
 {0x8b8u,0},
 {0x0u,184},
 {0x7000u,0},
 {0x8b4u,0},
 {0x0u,185},
 {0x7000u,0},
 {0x8b8u,0},
 {0x0u,186},
};
enum {Ace6CpPostOpCount=228,Ace6CpPostVerifyEnd=14,Ace6CpPostSampleCount=186,Ace6CpPostImageBytes=1744,Ace6CpPostPageBytes=4096};
#endif

typedef struct {
 uint32_t required,done,index,samples,aperture,gmem,reads,writes,barriers,all_ones;
 uint32_t checked,page_hash;
 uint32_t values[Ace6CpPostSampleCount];
} Ace6CpPostState;
static __attribute__((unused)) inline int Ace6CpPostAllowed(const Ace6CpPostState *p,unsigned kind,uint32_t reg,uint32_t value)
{
 if(!p->required||p->done||p->index>=Ace6CpPostOpCount)return 0;
 const Ace6CpPostOp *op=&Ace6CpPostOps[p->index];
 return op->kind==kind&&op->reg==reg&&op->aperture==p->aperture&&(kind!=1||op->value==value);
}
static __attribute__((unused)) inline int Ace6CpPostDataRead(const Ace6CpPostState *p,uint32_t reg)
{return Ace6CpPostAllowed(p,2,reg,0)&&Ace6CpPostOps[p->index].capture!=0;}
static __attribute__((unused)) inline int Ace6CpPostRead(Ace6CpPostState *p,uint32_t reg,uint32_t value)
{
 if(!Ace6CpPostAllowed(p,2,reg,0))return -1;
 const unsigned capture=Ace6CpPostOps[p->index].capture;
 if(capture){if(capture!=p->samples+1||capture>Ace6CpPostSampleCount)return -1;p->values[p->samples++]=value;if(value==UINT32_MAX)p->all_ones++;}
 else if(reg==A8XX_RB_GC_GMEM_PROTECT)p->gmem=value;
 p->reads++;p->index++;return 0;
}
static __attribute__((unused)) inline int Ace6CpPostWrite(Ace6CpPostState *p,uint32_t reg,uint32_t value)
{
 if(!Ace6CpPostAllowed(p,1,reg,value))return -1;
 if(reg==A8XX_CP_APERTURE_CNTL_HOST)p->aperture=value;
 p->writes++;p->index++;return 0;
}
static __attribute__((unused)) inline int Ace6CpPostBarrier(Ace6CpPostState *p)
{if(!Ace6CpPostAllowed(p,3,0,0))return -1;p->barriers++;p->index++;return 0;}
static __attribute__((unused)) inline uint32_t Ace6CpPostHash(const uint8_t *p,unsigned bytes)
{uint32_t h=2166136261u;for(unsigned n=0;n<bytes;++n){h^=p[n];h*=16777619u;}return h;}
static __attribute__((unused)) inline int Ace6CpPostExpected(const Ace6CpPostState *p,uint32_t page[1024])
{
 if(!p||!page||p->index!=Ace6CpPostOpCount||p->samples!=Ace6CpPostSampleCount||p->aperture||p->gmem!=0x0c000000)return -1;
 for(unsigned n=0;n<1024;++n)page[n]=0;
 for(unsigned n=0;n<Ace6CpPostImageBytes/4;++n){
  const Ace6CpPostImageWord *w=&Ace6CpPostImage[n];
  if(w->capture>Ace6CpPostSampleCount)return -1;
  page[n]=w->capture?p->values[w->capture-1]:w->value;
 }return 0;
}
#endif

/* Already included: MemWriteContract.h */
/* Input: hakios/devices/ace6/gpu/CoherenceCommands.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_COHERENCE_COMMANDS_H
#define ACE6_COHERENCE_COMMANDS_H
/* Already included: CoherenceReadPlan.h */
/* Fixed sequential diagnostic. One V4 read and eight dirty V9a reads.
 * Never admits arbitrary addresses, ring wrap, interrupts or a failed retry.
 * Stage the journal BEFORE the first possible effective WPTR write. */
typedef struct {
 uint32_t sequence,target,observed,retired,rptr,shadow,bv,mask,scratch,hash,words,idle;
} Ace6CoherenceSample;
typedef struct {
 uint32_t phase,code,pending,done,kicks,total_kicks,stopped,retired;
 uint32_t rptr,bv,mask,scratch,rbbm,irq,global,cx;
 Ace6CoherenceSample sample[9];
} Ace6CoherenceCommands;
static __attribute__((unused)) inline int Ace6CoherenceCommandsBad(Ace6CoherenceCommands *s,unsigned code)
{if(!s->code)s->code=code;s->phase=5;return -1;}
static __attribute__((unused)) inline int Ace6CoherenceCommandsCanReturn(const Ace6CoherenceCommands *s)
{return (s->phase==0||s->phase==4)&&!s->code;}
static __attribute__((unused)) inline unsigned Ace6CoherenceCommandEnd(unsigned n)
{return n?127+394*n:127;}
static __attribute__((unused)) inline int Ace6CoherenceCommandsBegin(Ace6CoherenceCommands *s,int prior_complete,int resident,int pinned)
{
 if(!s||s->phase||!prior_complete||!resident||!pinned)return -1;
 s->phase=1;return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceCommandPrepare(Ace6CoherenceCommands *s,unsigned n)
{
 if(s->phase!=1||s->pending||n!=s->done||n>=9)return Ace6CoherenceCommandsBad(s,1);
 s->pending=1;s->kicks=0;return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceCommandKick(Ace6CoherenceCommands *s,const volatile uint32_t *ring,unsigned capacity,unsigned wptr)
{
 if(s->phase!=1||s->pending!=1||s->done>=9||s->kicks>=200||
  wptr!=Ace6CoherenceCommandEnd(s->done)||Ace6CoherenceCheckRingThrough(ring,capacity,s->done+1))
  return Ace6CoherenceCommandsBad(s,2);
 s->kicks++;s->total_kicks++;return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceCommandKickResult(Ace6CoherenceCommands *s,int rc)
{return s->phase!=1||s->pending!=1?-1:(rc?Ace6CoherenceCommandsBad(s,3):0);}
static __attribute__((unused)) inline int Ace6CoherenceCommandSubmitted(Ace6CoherenceCommands *s,int rc,unsigned sequence,unsigned submissions,unsigned target)
{
 if(s->phase!=1||s->pending!=1)return -1;
 if(rc||!s->kicks||sequence!=s->done+2||submissions!=s->done+4||target!=Ace6CoherenceCommandEnd(s->done))
  return Ace6CoherenceCommandsBad(s,4);
 s->pending=2;return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceCommandCompleted(Ace6CoherenceCommands *s,int wait_ok,unsigned sequence,
 unsigned observed,unsigned retired,unsigned target,unsigned shadow,unsigned bv,int idle,
 const volatile uint32_t *output,unsigned words)
{
 if(s->phase!=1||s->pending!=2||s->done>=9)return -1;
 const unsigned n=s->done,count=n?64:16;
 if(!wait_ok||sequence!=n+2||observed!=sequence||retired!=sequence||
  target!=Ace6CoherenceCommandEnd(n)||s->rptr!=target||shadow!=target||bv>=8192||
  !idle||s->mask||s->scratch!=sequence||!output||words!=count)return Ace6CoherenceCommandsBad(s,5);
 uint32_t hash=2166136261u;
 for(unsigned i=0;i<count;++i){
  const uint32_t want=n?Ace6CoherenceV9Pattern(n-1,i,0):Ace6CoherenceV4Pattern(i);
  if(output[i]!=want)return Ace6CoherenceCommandsBad(s,6);
  hash=(hash^output[i])*16777619u;
 }
 s->sample[n]=(Ace6CoherenceSample){sequence,target,observed,retired,s->rptr,shadow,bv,s->mask,s->scratch,hash,count,1};
 s->done++;s->pending=0;if(s->done==9)s->phase=2;return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceCommandsStopped(Ace6CoherenceCommands *s,int halted,unsigned gx,unsigned client,unsigned arb,int leaf_removed)
{
 if(s->phase!=2||s->done!=9||s->pending)return -1;
 if(!halted||gx==UINT32_MAX||client==UINT32_MAX||arb==UINT32_MAX||
  !(gx&1)||!(client&1)||!(arb&2)||!leaf_removed)return Ace6CoherenceCommandsBad(s,7);
 s->stopped=1;s->phase=3;return 0;
}
static __attribute__((unused)) inline int Ace6CoherenceCommandsRetired(Ace6CoherenceCommands *s,int root_detached,int memory_checked,int released)
{
 if(s->phase!=3||!s->stopped)return -1;
 if(!root_detached||!memory_checked||!released)return Ace6CoherenceCommandsBad(s,8);
 s->retired=1;s->phase=4;return 0;
}
#endif

/* Exact staged admission. Steps 10-12 configure the fixed hardware/ring;
 * step 20 admits one SQE start and WPTR=10. Optional step 21 admits only
 * WPTR=12, after the owner proves resident ZAP authentication. Optional
 * step 22 admits only the generated GMEM/readback/power-up transcript.
 * No generic submission, interrupt enable, HWCG or aperture SMC is admitted.
 * The owning diagnostic must prove a fresh held OOB, GX on, six-ACK HFI and
 * pinned/mapped CB0 backing before Begin. This guard is not that proof.
 * Failed access, comparison or barrier never grants teardown authorization.
 */
typedef struct {
 uint32_t phase,step,code,init_index,init_done,stop_done,quarantines,denied;
 uint32_t reads,writes,barriers,polls,armed,offset,value,select_valid,select_before;
 uint32_t sqe_after,gx_ack,client_ack,arb_ack,aperture_after;
 uint32_t setup_required,setup_index,microcode_done,ring_done;
 uint32_t exec_required,exec_sqe_writes,exec_wptr_writes,exec_done;
 uint32_t exec_sqe,exec_rptr,exec_bv,exec_rbbm,exec_irq,exec_global,exec_cx,exec_fence;
 uint32_t secure_required,secure_wptr_writes,secure_done;
 uint32_t secure_rptr,secure_bv,secure_rbbm,secure_irq,secure_global,secure_cx,secure_fence;
 Ace6CpPostState post;
 Ace6MemWriteLease memwrite;
 uint32_t mw_rptr,mw_irq_mask,mw_scratch_reg,mw_rbbm,mw_irq,mw_global,mw_cx;
 Ace6CoherenceCommands coherence;
 /* Explicit diagnostic command gate: 0 unused, 1 live, 2 stopped, 3 retired. */
 uint32_t command_phase,command_target,command_armed,command_drained;
 uint32_t command_goal_fence,command_goal_wptr,command_dynamic_goal;
} Ace6CpInitLease;
enum { Ace6CpProbeTarget=0, Ace6CpDynamicTarget=1, Ace6CpDesktopTarget=2 };
static __attribute__((unused)) inline int Ace6CpValidStopTarget(uint32_t mode,uint32_t fence,uint32_t wptr)
{
 if(mode==Ace6CpDesktopTarget){
  /* The seed MEM_WRITE is the whole ring if compositor initialization submits
   * nothing. A busy ring can wrap below the seed's WPTR. The callers still
   * check exact hardware cursors, fence and the full software ring mirror. */
  return fence==1?wptr==23:fence>=2&&wptr<8192;
 }
 if(mode==Ace6CpDynamicTarget)return fence>=2&&wptr>23&&wptr<8192;
 return mode==Ace6CpProbeTarget&&((fence==2&&wptr==97)||(fence==9&&wptr==419));
}
static __attribute__((unused)) inline uint32_t Ace6CpStopWptr(const Ace6CpInitLease *s)
{return (s->command_goal_wptr||s->command_dynamic_goal==Ace6CpDesktopTarget)?s->command_goal_wptr:97;}
static __attribute__((unused)) inline uint32_t Ace6CpCompletionShadow(uint32_t fence)
{return fence==1?0:fence;} /* Seed MEM_WRITE never writes the framed completion shadow. */
typedef struct {uint32_t reg,value;} Ace6CpSetupWord;
static const Ace6CpSetupWord Ace6CpSetupWords[11]={
 {A8XX_CP_SQE_INSTR_BASE,A830_GPU_VA_SQE},{A8XX_CP_SQE_INSTR_BASE+1,0},
 {A8XX_CP_AQE_INSTR_BASE_0,A830_GPU_VA_AQE},{A8XX_CP_AQE_INSTR_BASE_0+1,0},
 {A8XX_CP_RB_BASE,A830_GPU_VA_RING},{A8XX_CP_RB_BASE+1,0},{A8XX_CP_RB_CNTL,0x20c},
 {A8XX_CP_RB_RPTR_ADDR,A830_GPU_VA_MEMPTRS},{A8XX_CP_RB_RPTR_ADDR+1,0},
 {A8XX_CP_RB_RPTR_ADDR_BV,A830_GPU_VA_MEMPTRS+8},{A8XX_CP_RB_RPTR_ADDR_BV+1,0}
};
typedef struct {
 void *cookie;
 int (*read)(void *,uint32_t,uint32_t *);
 int (*write)(void *,uint32_t,uint32_t);
 int (*barrier)(void *);
 uint64_t (*now)(void *);
 int (*delay)(void *,uint32_t);
} Ace6CpControlOps;
static __attribute__((unused)) inline int Ace6CpInitCanReturn(const Ace6CpInitLease *s)
{uint32_t p=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);return (p==0||p==2)&&!s->armed&&
 (!s->command_phase||s->command_phase==3)&&Ace6CoherenceCommandsCanReturn(&s->coherence);}
/* Intermediate power-down proof, NOT permission to return/free memory.
 * GX/GMU must stop before context roots and the retained sources retire.
 * Whole-kernel returns continue to require the stricter predicate above. */
static __attribute__((unused)) inline int Ace6CpInitCanPowerDown(const Ace6CpInitLease *s)
{
 const uint32_t p=__atomic_load_n(&s->phase,__ATOMIC_ACQUIRE);
 if(s->command_phase&&s->command_phase!=2&&s->command_phase!=3)return 0;
 if(p==0)return !s->armed&&!s->coherence.phase&&!s->code;
 if(p!=2||s->step!=60||!s->init_done||!s->stop_done||s->armed||s->code||s->quarantines||s->denied)return 0;
 const Ace6CoherenceCommands *c=&s->coherence;
 return Ace6CoherenceCommandsCanReturn(c)||(c->phase==3&&!c->code&&!c->pending&&c->done==9&&c->stopped);
}
static __attribute__((unused)) inline int Ace6CpInitPrepareReturn(Ace6CpInitLease *s)
{uint32_t p=0;(void)__atomic_compare_exchange_n(&s->phase,&p,2,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);return Ace6CpInitCanReturn(s);}
static __attribute__((unused)) inline int Ace6CpInitBad(Ace6CpInitLease *s,unsigned code)
{if(!s->code)s->code=code;s->quarantines++;__atomic_store_n(&s->phase,4,__ATOMIC_RELEASE);return -1;}
static __attribute__((unused)) inline int Ace6CpInitBegin(Ace6CpInitLease *s,int ready)
{if(!s||!ready)return -1;uint32_t p=0;if(!__atomic_compare_exchange_n(&s->phase,&p,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;s->step=10;return 0;}
static __attribute__((unused)) inline int Ace6CpInitReadAllowed(const Ace6CpInitLease *s,uint32_t reg)
{
 if(s->phase!=1&&s->phase!=3)return 0;
 if(s->phase==1&&s->command_phase==1&&(s->step==25||s->step==30))return
  reg==A8XX_CP_SQE_CNTL||reg==A8XX_CP_RB_RPTR||reg==A8XX_CP_RB_RPTR_BV||reg==A8XX_RBBM_STATUS||
  reg==A8XX_RBBM_INT_0_STATUS||reg==A8XX_CP_INTERRUPT_STATUS_GLOBAL||reg==A8XX_GMUAO_GPU_CX_BUSY_STATUS||
  reg==A8XX_GMUAO_AHB_FENCE_STATUS||reg==A8XX_GMUCX_GMU2HOST_INTR_INFO||reg==A8XX_GMUCX_CM3_FW_INIT_RESULT||
  reg==A8XX_RBBM_INT_0_MASK||reg==A8XX_CP_SCRATCH_GLOBAL(2);
 if(s->phase==1&&s->step==10)for(unsigned n=0;n<Ace6CpInitReadCount;++n)if(reg==Ace6CpInitReads[n])return 1;
 if(s->phase==1&&s->step==11)for(unsigned n=0;n<4;++n)if(reg==Ace6CpSetupWords[n].reg)return 1;
 if(s->phase==1&&s->step==12){
  if(reg==A8XX_CP_RB_RPTR||reg==A8XX_CP_RB_WPTR)return 1;
  for(unsigned n=4;n<11;++n)if(reg==Ace6CpSetupWords[n].reg)return 1;
 }
 if(s->phase==1&&s->step==22)return Ace6CpPostAllowed(&s->post,2,reg,0);
 if(s->phase==1&&s->step==25)return reg==A8XX_CP_RB_RPTR||reg==A8XX_CP_RB_RPTR_BV||
  reg==A8XX_RBBM_STATUS||reg==A8XX_RBBM_INT_0_STATUS||reg==A8XX_RBBM_INT_0_MASK||
  reg==A8XX_CP_SCRATCH_GLOBAL(2)||reg==A8XX_GMUAO_AHB_FENCE_STATUS;
 if(s->phase==1&&(s->step==23||s->step==24)&&(reg==A8XX_RBBM_INT_0_MASK||reg==A8XX_CP_SCRATCH_GLOBAL(2)))return 1;
 if(s->phase==1&&(s->step==20||s->step==21||s->step==23||s->step==24))return reg==A8XX_CP_SQE_CNTL||reg==A8XX_CP_RB_RPTR||
  reg==A8XX_CP_RB_RPTR_BV||reg==A8XX_RBBM_STATUS||reg==A8XX_RBBM_INT_0_STATUS||
  reg==A8XX_CP_INTERRUPT_STATUS_GLOBAL||reg==A8XX_GMUAO_GPU_CX_BUSY_STATUS||
  reg==A8XX_GMUAO_AHB_FENCE_STATUS||reg==A8XX_GMUCX_GMU2HOST_INTR_INFO||
  reg==A8XX_GMUCX_CM3_FW_INIT_RESULT;
 if(s->phase==3)return reg==A8XX_CP_SQE_CNTL||reg==A8XX_RBBM_GBIF_HALT_ACK||
  reg==A8XX_GBIF_HALT_ACK||reg==A8XX_CP_APERTURE_CNTL_HOST;
 return 0;
}
static __attribute__((unused)) inline int Ace6CpInitWriteAllowed(const Ace6CpInitLease *s,uint32_t reg,uint32_t value)
{
 if(!s->armed||reg!=s->offset||value!=s->value)return 0;
 if(s->phase==1&&s->step==25)return s->command_phase==1&&s->command_armed&&
  !s->command_drained&&reg==A8XX_CP_RB_WPTR&&value==s->command_target;
 if(s->phase==1&&s->step==10&&s->init_index<Ace6CpInitWordCount){
  const Ace6CpInitWord *w=&Ace6CpInitWords[s->init_index];
  if(reg!=w->reg)return 0;
  if(reg==A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_0)
   return s->select_valid&&value==((s->select_before&~A830_GMU_PWRCNT_SELECT_MASK)|A830_GMU_PWRCNT_XOCLK0_GPU_BUSY);
  return value==w->value;
 }
 if(s->phase==1&&s->setup_required&&s->setup_index<11&&
  ((s->step==11&&s->setup_index<4)||(s->step==12&&s->setup_index>=4))){
  const Ace6CpSetupWord *w=&Ace6CpSetupWords[s->setup_index];return reg==w->reg&&value==w->value;
 }
 if(s->phase==3){
  if(s->step==40)return reg==A8XX_CP_SQE_CNTL&&value==A830_CP_SQE_CNTL_HALT;
  if(s->step==41)return reg==A8XX_RBBM_GBIF_HALT&&value==A8XX_RBBM_GBIF_HALT_GX;
  if(s->step==42)return reg==A8XX_GBIF_HALT&&value==A8XX_GBIF_HALT_CLIENT;
  if(s->step==43)return reg==A8XX_GBIF_HALT&&value==A8XX_GBIF_HALT_ARB;
  if(s->step==44)return reg==A8XX_GBIF_HALT&&value==0&&
   (s->gx_ack&A8XX_RBBM_GBIF_HALT_GX)&&(s->client_ack&A8XX_GBIF_HALT_CLIENT)&&(s->arb_ack&A8XX_GBIF_HALT_ARB);
 }
 if(s->phase==1&&s->step==20&&s->exec_required&&!s->exec_done){
  if(reg==A8XX_CP_SQE_CNTL)return value==A830_CP_SQE_CNTL_START&&!s->exec_sqe_writes;
  if(reg==A8XX_CP_RB_WPTR)return value==10&&s->exec_sqe_writes==1&&s->exec_wptr_writes<200;
 }
 if(s->phase==1&&s->step==21&&s->secure_required&&s->exec_done&&!s->secure_done)
  return reg==A8XX_CP_RB_WPTR&&value==12&&s->secure_wptr_writes<200;
 if(s->phase==1&&s->step==22)return Ace6CpPostAllowed(&s->post,1,reg,value);
 if(s->phase==1&&s->step==23)return reg==A8XX_CP_RB_WPTR&&value==23&&s->memwrite.phase==1&&s->memwrite.kicks>0&&s->memwrite.kicks<=200;
 if(s->phase==1&&s->step==24)return reg==A8XX_CP_RB_WPTR&&s->coherence.phase==1&&
  s->coherence.pending==1&&s->coherence.done<9&&value==Ace6CoherenceCommandEnd(s->coherence.done)&&
  s->coherence.kicks>0&&s->coherence.kicks<=200;
 return 0;
}
static __attribute__((unused)) inline int Ace6CpControlRead(const Ace6CpControlOps *o,Ace6CpInitLease *s,uint32_t reg,uint32_t *v)
{
 if(!v||!Ace6CpInitReadAllowed(s,reg)){s->denied++;return -1;}
 const int post_data=s->phase==1&&s->step==22&&Ace6CpPostDataRead(&s->post,reg);
 *v=UINT32_MAX;s->reads++;if(o->read(o->cookie,reg,v)||(*v==UINT32_MAX&&!post_data))return Ace6CpInitBad(s,1);
 if(s->phase==1&&s->step==22&&Ace6CpPostRead(&s->post,reg,*v))return Ace6CpInitBad(s,26);
 if(s->phase==1&&reg==A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_0){s->select_before=*v;s->select_valid=1;}
 if(s->phase==1&&s->step==20){
  if(reg==A8XX_CP_SQE_CNTL)s->exec_sqe=*v;
  if(reg==A8XX_CP_RB_RPTR)s->exec_rptr=*v;
  if(reg==A8XX_CP_RB_RPTR_BV)s->exec_bv=*v;
  if(reg==A8XX_RBBM_STATUS)s->exec_rbbm=*v;
  if(reg==A8XX_RBBM_INT_0_STATUS)s->exec_irq=*v;
  if(reg==A8XX_CP_INTERRUPT_STATUS_GLOBAL)s->exec_global=*v;
  if(reg==A8XX_GMUAO_GPU_CX_BUSY_STATUS)s->exec_cx=*v;
  if(reg==A8XX_GMUAO_AHB_FENCE_STATUS)s->exec_fence=*v;
 }
 if(s->phase==1&&s->step==21){
  if(reg==A8XX_CP_RB_RPTR)s->secure_rptr=*v;
  if(reg==A8XX_CP_RB_RPTR_BV)s->secure_bv=*v;
  if(reg==A8XX_RBBM_STATUS)s->secure_rbbm=*v;
  if(reg==A8XX_RBBM_INT_0_STATUS)s->secure_irq=*v;
  if(reg==A8XX_CP_INTERRUPT_STATUS_GLOBAL)s->secure_global=*v;
  if(reg==A8XX_GMUAO_GPU_CX_BUSY_STATUS)s->secure_cx=*v;
  if(reg==A8XX_GMUAO_AHB_FENCE_STATUS)s->secure_fence=*v;
 }
 if(s->phase==1&&s->step==23){
  if(reg==A8XX_CP_RB_RPTR)s->mw_rptr=*v;
  if(reg==A8XX_RBBM_INT_0_MASK)s->mw_irq_mask=*v;
  if(reg==A8XX_CP_SCRATCH_GLOBAL(2))s->mw_scratch_reg=*v;
  if(reg==A8XX_RBBM_STATUS)s->mw_rbbm=*v;
  if(reg==A8XX_RBBM_INT_0_STATUS)s->mw_irq=*v;
  if(reg==A8XX_CP_INTERRUPT_STATUS_GLOBAL)s->mw_global=*v;
  if(reg==A8XX_GMUAO_GPU_CX_BUSY_STATUS)s->mw_cx=*v;
 }
 if(s->phase==1&&s->step==24){
  Ace6CoherenceCommands *c=&s->coherence;
  if(reg==A8XX_CP_RB_RPTR)c->rptr=*v;
  if(reg==A8XX_CP_RB_RPTR_BV)c->bv=*v;
  if(reg==A8XX_RBBM_INT_0_MASK)c->mask=*v;
  if(reg==A8XX_CP_SCRATCH_GLOBAL(2))c->scratch=*v;
  if(reg==A8XX_RBBM_STATUS)c->rbbm=*v;
  if(reg==A8XX_RBBM_INT_0_STATUS)c->irq=*v;
  if(reg==A8XX_CP_INTERRUPT_STATUS_GLOBAL)c->global=*v;
  if(reg==A8XX_GMUAO_GPU_CX_BUSY_STATUS)c->cx=*v;
 }
 return 0;
}
static __attribute__((unused)) inline int Ace6CpControlWrite(const Ace6CpControlOps *o,Ace6CpInitLease *s,uint32_t reg,uint32_t value)
{
 s->offset=reg;s->value=value;s->armed=1;
 if(!Ace6CpInitWriteAllowed(s,reg,value)){s->denied++;s->armed=0;return Ace6CpInitBad(s,2);}
 s->writes++;int rc=o->write(o->cookie,reg,value);s->armed=0;
 if(rc)return Ace6CpInitBad(s,3);
 if(s->phase==1){if(s->step==10)s->init_index++;else if(s->step==11||s->step==12)s->setup_index++;
  else if(s->step==20){if(reg==A8XX_CP_SQE_CNTL)s->exec_sqe_writes++;else if(reg==A8XX_CP_RB_WPTR)s->exec_wptr_writes++;}
  else if(s->step==21&&reg==A8XX_CP_RB_WPTR)s->secure_wptr_writes++;
  else if(s->step==22&&Ace6CpPostWrite(&s->post,reg,value))return Ace6CpInitBad(s,26);}return 0;
}
static __attribute__((unused)) inline int Ace6CpControlBarrier(const Ace6CpControlOps *o,Ace6CpInitLease *s)
{
 if(s->phase!=1&&s->phase!=3)return -1;
 const int post=s->phase==1&&s->step==22;
 if(post&&!Ace6CpPostAllowed(&s->post,3,0,0))return Ace6CpInitBad(s,26);
 s->barriers++;if(o->barrier(o->cookie))return Ace6CpInitBad(s,4);
 return post&&Ace6CpPostBarrier(&s->post)?Ace6CpInitBad(s,26):0;
}
static __attribute__((unused)) inline int Ace6CpInitComplete(Ace6CpInitLease *s,int upstream_rc)
{if(s->phase!=1)return -1;if(upstream_rc||s->init_index!=Ace6CpInitWordCount||s->denied)return Ace6CpInitBad(s,5);s->init_done=1;s->step=30;return 0;}
static __attribute__((unused)) inline int Ace6CpSetupBegin(Ace6CpInitLease *s)
{if(s->phase!=1||s->step!=30||!s->init_done||s->setup_required)return -1;s->setup_required=1;s->step=11;return 0;}
static __attribute__((unused)) inline int Ace6CpMicrocodeComplete(Ace6CpInitLease *s,int rc)
{if(s->phase!=1||s->step!=11)return -1;if(rc||s->setup_index!=4||s->denied)return Ace6CpInitBad(s,13);s->microcode_done=1;s->step=12;return 0;}
static __attribute__((unused)) inline int Ace6CpRingComplete(Ace6CpInitLease *s,int rc)
{if(s->phase!=1||s->step!=12||!s->microcode_done)return -1;if(rc||s->setup_index!=11||s->denied)return Ace6CpInitBad(s,14);s->ring_done=1;s->step=30;return 0;}
static __attribute__((unused)) inline int Ace6CpExecutionBegin(Ace6CpInitLease *s)
{if(s->phase!=1||s->step!=30||!s->ring_done||s->exec_required)return -1;s->exec_required=1;s->step=20;return 0;}
static __attribute__((unused)) inline int Ace6CpExecutionComplete(Ace6CpInitLease *s,int rc,unsigned starts,unsigned submissions,unsigned target,unsigned shadow)
{
 if(s->phase!=1||s->step!=20)return -1;
 if(rc||starts!=1||submissions!=1||target!=10||shadow!=10||s->exec_sqe_writes!=1||
  !s->exec_wptr_writes||s->denied)return Ace6CpInitBad(s,18);
 s->exec_done=1;s->step=30;return 0;
}
static __attribute__((unused)) inline int Ace6CpSecureBegin(Ace6CpInitLease *s,int resident)
{if(s->phase!=1||s->step!=30||!s->exec_done||s->secure_required||!resident)return -1;s->secure_required=1;s->step=21;return 0;}
static __attribute__((unused)) inline int Ace6CpSecureComplete(Ace6CpInitLease *s,int rc,unsigned exits,unsigned submissions,unsigned target,unsigned shadow)
{
 if(s->phase!=1||s->step!=21)return -1;
 if(rc||exits!=1||submissions!=2||target!=12||shadow!=12||!s->secure_wptr_writes||s->denied)return Ace6CpInitBad(s,23);
 s->secure_done=1;s->step=30;return 0;
}
static __attribute__((unused)) inline int Ace6CpPostBegin(Ace6CpInitLease *s,int resident)
{
 if(s->phase!=1||s->step!=30||!s->secure_done||s->post.required||!resident)return -1;
 s->post.required=1;s->step=22;return 0;
}
static __attribute__((unused)) inline int Ace6CpPostComplete(Ace6CpInitLease *s,int rc)
{
 if(s->phase!=1||s->step!=22)return -1;
 if(rc||s->post.index!=Ace6CpPostOpCount||s->post.samples!=Ace6CpPostSampleCount||
  s->post.aperture||s->post.gmem!=0x0c000000||s->post.checked!=4096||s->denied)return Ace6CpInitBad(s,27);
 s->post.done=1;s->step=30;return 0;
}
static __attribute__((unused)) inline int Ace6CpControlPoll(const Ace6CpControlOps *o,Ace6CpInitLease *s,uint32_t reg,uint32_t mask,uint32_t *out)
{
 const uint64_t start=o->now(o->cookie);
 for(unsigned n=0;n<=10000;++n){s->polls++;
  if(Ace6CpControlRead(o,s,reg,out))return -1;if((*out&mask)==mask)return 0;
  if(o->now(o->cookie)-start>=A830_T_GBIF_HALT_US||o->delay(o->cookie,10))return Ace6CpInitBad(s,6);
 }return Ace6CpInitBad(s,6);
}
static __attribute__((unused)) inline int Ace6CpInitStop(const Ace6CpControlOps *o,Ace6CpInitLease *s)
{
 if(!o||!s||!o->read||!o->write||!o->barrier||!o->now||!o->delay||s->phase!=1||
  s->step!=30||!s->init_done||(s->setup_required&&(!s->microcode_done||!s->ring_done))||
  (s->exec_required&&!s->exec_done)||(s->secure_required&&!s->secure_done)||
  (s->post.required&&!s->post.done)||(s->memwrite.phase&&!s->memwrite.completed)||
  (s->command_phase&&!s->command_drained)||
  (s->coherence.phase&&(s->coherence.phase!=2||s->coherence.done!=9)))return -1;
 __atomic_store_n(&s->phase,3,__ATOMIC_RELEASE);
 s->step=40;if(Ace6CpControlWrite(o,s,A8XX_CP_SQE_CNTL,A830_CP_SQE_CNTL_HALT)||Ace6CpControlBarrier(o,s)||
  Ace6CpControlRead(o,s,A8XX_CP_SQE_CNTL,&s->sqe_after))return -1;
 /* SQE_CNTL is telemetry only. A completed halt write and the ordered bus
  * handshakes below are required. Executed profiles additionally require
  * completed CP_ME_INIT plus both the hardware BR pointer and its shadow. */
 s->step=41;if(Ace6CpControlWrite(o,s,A8XX_RBBM_GBIF_HALT,A8XX_RBBM_GBIF_HALT_GX)||Ace6CpControlBarrier(o,s)||
  Ace6CpControlPoll(o,s,A8XX_RBBM_GBIF_HALT_ACK,A8XX_RBBM_GBIF_HALT_GX,&s->gx_ack))return -1;
 s->step=42;if(Ace6CpControlWrite(o,s,A8XX_GBIF_HALT,A8XX_GBIF_HALT_CLIENT)||Ace6CpControlBarrier(o,s)||
  Ace6CpControlPoll(o,s,A8XX_GBIF_HALT_ACK,A8XX_GBIF_HALT_CLIENT,&s->client_ack))return -1;
 s->step=43;if(Ace6CpControlWrite(o,s,A8XX_GBIF_HALT,A8XX_GBIF_HALT_ARB)||Ace6CpControlBarrier(o,s)||
  Ace6CpControlPoll(o,s,A8XX_GBIF_HALT_ACK,A8XX_GBIF_HALT_ARB,&s->arb_ack))return -1;
 s->step=44;if(Ace6CpControlWrite(o,s,A8XX_GBIF_HALT,0)||Ace6CpControlBarrier(o,s)||
  Ace6CpControlRead(o,s,A8XX_CP_APERTURE_CNTL_HOST,&s->aperture_after))return -1;
 if(s->aperture_after)return Ace6CpInitBad(s,7);s->stop_done=1;s->step=50;return 0;
}
/* The outer layer closes GX MMIO maps and clears held OOB only after this
 * stop proof. Finish itself does not authorize page-table/backing release. */
static __attribute__((unused)) inline int Ace6CpInitFinish(Ace6CpInitLease *s,int maps_closed,int oob_released)
{
 if(s->phase!=3||!s->stop_done||!maps_closed||!oob_released)return -1;
 s->step=60;__atomic_store_n(&s->phase,2,__ATOMIC_RELEASE);return 0;
}
#endif

/* Heap/persistent storage, never kernel stack. One owner, sequential bounded
 * ring submission only; no context switching, arbitrary register write or
 * force-free. validate_ib must prove a stable kernel-owned command snapshot,
 * not merely that an address lies in the client aperture. It is rechecked on
 * every fenced-write retry. CP idle/residency is a separate platform proof.
 * The RAM mirror executes the pinned ring encoder, never a hardware callback. */
struct Ace6CpCommandChecks {
 void *cookie;int (*owner)(void *);int (*resident)(void *);
 int (*validate_ib)(void *,uint64_t,uint32_t);
 int (*roots_retired)(void *);
 // Optional exact ordered root list + full immutable image check. Called
 // anew on every doorbell attempt, including fenced-write retries.
 int (*validate_batch)(void *,const uint32_t *,unsigned)=nullptr;
};
class Ace6CpCommandDoorbell final {
 NativeAdrenoRing mirror_;
 uint32_t words_[8192]{},fences_[16]{},payload_[512]{};
 const volatile uint32_t *actual_=nullptr,*memptrs_=nullptr;
 Ace6CpInitLease *lease_=nullptr;const Ace6CpControlOps *io_=nullptr;
 Ace6CpCommandChecks checks_{};
 uint32_t pending_=0,last_=23,sequence_=1,kicks_=0,wraps_=0;
 bool pending_valid_=false,first_=true,failed_=false;
 static int wr(void *,uint32_t,uint32_t){return 0;}
 static int rd(void *,uint32_t,uint32_t *v){*v=0;return 0;}
 static int barrier(void *){return 0;}
 int bad(){failed_=true;return lease_?Ace6CpInitBad(lease_,31):-1;}
 bool owner()const{return checks_.owner&&checks_.owner(checks_.cookie)==1;}
 bool same()const{for(unsigned i=0;i<8192;++i)if(actual_[i]!=words_[i])return false;return true;}
public:
 // Hardware can already be idle while its last frame still needs the exact
 // completion acknowledgement. Queue ownership must not change in that gap.
 bool available()const{
  return lease_&&!failed_&&owner()&&lease_->phase==1&&lease_->step==25&&
   lease_->command_phase==1&&!lease_->command_drained&&!pending_valid_&&
   memptrs_[0]==last_&&memptrs_[1]==sequence_;
 }
 bool retired()const{return lease_&&!failed_&&lease_->command_phase==3;}
 unsigned wraps()const{return wraps_;}
 unsigned completedFrames()const{return sequence_-1;}
 bool stoppedRing(const volatile uint32_t *ring,uint32_t wptr,uint32_t fence)const{
  return lease_&&!failed_&&owner()&&lease_->command_phase==2&&lease_->stop_done&&
   actual_==ring&&!pending_valid_&&last_==wptr&&sequence_==fence&&same();
 }
 Ace6CpCommandDoorbell()=default;
 Ace6CpCommandDoorbell(const Ace6CpCommandDoorbell&)=delete;
 Ace6CpCommandDoorbell&operator=(const Ace6CpCommandDoorbell&)=delete;
 int begin(Ace6CpInitLease *s,const Ace6CpControlOps *io,const Ace6CpCommandChecks &checks,
  const volatile uint32_t *ring,const volatile uint32_t *memptrs){
  if(lease_||!s||!io||!io->write||!io->barrier||!checks.owner||!checks.resident||!checks.validate_ib||!checks.roots_retired||
   checks.owner(checks.cookie)!=1||checks.resident(checks.cookie)!=1||!ring||!memptrs||
   s->phase!=1||s->step!=30||!s->exec_done||!s->secure_done||!s->post.done||!s->memwrite.completed||
   s->command_phase||s->coherence.phase||s->code||memptrs[0]!=23||memptrs[1]!=1||Ace6MemWriteCheckRing(ring,8192))return -1;
  lease_=s;io_=io;checks_=checks;actual_=ring;memptrs_=memptrs;
  NativeAdrenoRingIo mock{nullptr,wr,rd,barrier,nullptr,nullptr,nullptr};NativeAdrenoRingCache cache{};
  if(mirror_.attach(&mock,&cache,words_,sizeof(words_),A830_GPU_VA_RING,fences_,sizeof(fences_),A830_GPU_VA_MEMPTRS))return bad();
  uint32_t seed[23]{},at=0;if(Ace6MemWriteExpected(seed)||mirror_.submitRaw(seed,10,&at)||at!=10||
   mirror_.submitRaw(seed+10,2,&at)||at!=12||mirror_.submit(seed+12,4,&at)||at!=1)return bad();
  fences_[0]=23;fences_[1]=1;uint32_t observed=0;
  if(mirror_.wait(1,nullptr,0,&observed)!=NativeAdrenoRingFenceComplete||!same())return bad();
  s->command_phase=1;s->step=25;return 0;
 }
 int write(uint32_t reg,uint32_t target){
  if(!lease_||failed_||!owner())return bad();
  auto *s=lease_;
  if(s->phase!=1||s->step!=25||s->command_phase!=1||s->command_drained||
   reg!=A8XX_CP_RB_WPTR||target>=8192||checks_.resident(checks_.cookie)!=1)return bad();
  if(!pending_valid_){
   if(memptrs_[0]!=last_||memptrs_[1]!=sequence_||target==last_)return bad();
   const uint32_t extra=NativeAdrenoRingPrologueWords+NativeAdrenoRingFramedFenceWords+(first_?NativeAdrenoRingResetWords:0);
   const uint32_t delta=(target-last_)&8191u;
   if(delta<=extra||(delta-extra)%4)return bad();
   const uint32_t count=(delta-extra)/4;if(!count||count>128)return bad();
   uint32_t header=0;if(AdrenoPM4Type7(A8XX_PM4_CP_INDIRECT_BUFFER,3,&header)!=AdrenoPM4Success)return bad();
   const uint32_t start=last_+NativeAdrenoRingPrologueWords+(first_?NativeAdrenoRingResetWords:0);
   for(unsigned n=0;n<count;++n){
    for(unsigned j=0;j<4;++j)payload_[4*n+j]=actual_[(start+4*n+j)&8191u];
    const auto *p=payload_+4*n;const uint64_t iova=(uint64_t(p[2])<<32)|p[1];
    if(p[0]!=header||!p[3]||p[3]>0xfffff||(iova&3)||(!checks_.validate_batch&&checks_.validate_ib(checks_.cookie,iova,p[3]*4)!=1))return bad();
   }
   fences_[0]=last_;fences_[1]=sequence_;uint32_t observed=0,next=0;
   if(mirror_.wait(sequence_,nullptr,0,&observed)!=NativeAdrenoRingFenceComplete||
    mirror_.submitFramed(payload_,count*4,&next)||next!=sequence_+1||mirror_.writeIndex()!=target||!same())return bad();
   pending_=target;pending_valid_=true;kicks_=0;
  }else if(target!=pending_||!same())return bad();
  // Also revalidate the stable IBs on retries; no user-writable IB is admitted.
  const unsigned extra=NativeAdrenoRingPrologueWords+NativeAdrenoRingFramedFenceWords+(first_?NativeAdrenoRingResetWords:0);
  const unsigned count=(((target-last_)&8191u)-extra)/4;
  if(checks_.validate_batch){if(checks_.validate_batch(checks_.cookie,payload_,count)!=1)return bad();}
  else for(unsigned n=0;n<count;++n){const auto *p=payload_+4*n;if(checks_.validate_ib(checks_.cookie,(uint64_t(p[2])<<32)|p[1],p[3]*4)!=1)return bad();}
  if(kicks_>=200)return bad();++kicks_;s->command_target=target;s->command_armed=1;
  const int result=Ace6CpControlWrite(io_,s,reg,target);s->command_armed=0;
  return result?bad():0;
 }
 int completed(){
  if(!lease_||failed_||!owner()||lease_->phase!=1||lease_->step!=25||!pending_valid_||!kicks_||memptrs_[0]!=pending_||memptrs_[1]!=sequence_+1)return bad();
  fences_[0]=pending_;fences_[1]=sequence_+1;uint32_t observed=0;
  if(mirror_.wait(sequence_+1,nullptr,0,&observed)!=NativeAdrenoRingFenceComplete)return bad();
  if(pending_<last_)++wraps_;
  last_=pending_;pending_=0;pending_valid_=false;++sequence_;first_=false;return 0;
 }
 int drain(){
  if(!lease_||failed_||!owner()||lease_->phase!=1||lease_->step!=25||lease_->command_phase!=1||lease_->command_drained||pending_valid_||memptrs_[0]!=last_||memptrs_[1]!=sequence_)return -1;
  lease_->command_drained=1;lease_->step=30;return 0;
 }
 int stopped(){
  if(!lease_||failed_||!owner()||!lease_->command_drained||!lease_->stop_done||lease_->phase!=3)return -1;
  lease_->command_phase=2;return 0;
 }
 int retire(){
  if(!lease_||failed_||!owner()||lease_->command_phase!=2||checks_.roots_retired(checks_.cookie)!=1)return -1;
  if(mirror_.detach())return bad();lease_->command_phase=3;return 0;
 }
};
/* Bind only inside the live CP execution callback; storage outlives CP stop
 * and root retirement. Release the binding after gate.retire() succeeds. */
extern "C" int hakios_ace6_gpu_cp_bind_commands(Ace6CpCommandDoorbell *,const Ace6CpCommandChecks *,NativeAdrenoRing *);
extern "C" int hakios_ace6_gpu_cp_release_commands(Ace6CpCommandDoorbell *);
#endif

struct Ace6CpNopProofs {void *cookie;int (*owner)(void *);int (*masters_stopped)(void *);
 int (*initial_image)(void *,const volatile void *,size_t);};
/* Persistent/heap only. Capture after post-config and the fixed fence-1 test,
 * before the first private NOP IB. Before verify, the platform must acquire
 * device writes over its still-pinned native backing after master quiescence.
 * No CPU mapping/descriptor, physical address or stop bit comes from user ABI. */
class Ace6CpNopReadback final {
 uint8_t saved_[0x38000]{};const volatile uint8_t *data_=nullptr;
 Ace6CpInitLease *lease_=nullptr;Ace6CpNopProofs proofs_{};unsigned phase_=0;
 int bad(){phase_=3;return -1;}
 uint32_t word(unsigned at)const{return *reinterpret_cast<const volatile uint32_t *>(data_+at);}
public:
 enum {Fence=2,Wptr=97,BackingBytes=0x38000,VerifiedBytes=0x38000-16};
 bool verified()const{return phase_==2;}
 int capture(Ace6CpInitLease *s,const volatile void *data,size_t bytes,const Ace6CpNopProofs &proofs){
  if(phase_||!s||!data||((uintptr_t)data&16383)||bytes!=BackingBytes||!proofs.owner||!proofs.masters_stopped||!proofs.initial_image||
   proofs.owner(proofs.cookie)!=1||s->phase!=1||s->step!=25||s->command_phase!=1||
   !s->post.done||!s->memwrite.completed||s->coherence.phase||s->code)return -1;
  /* Independently prove the pinned firmware and committed power-up image;
   * a snapshot by itself must never bless pre-existing corruption. */
  if(proofs.initial_image(proofs.cookie,data,bytes)!=1)return -1;
  data_=static_cast<const volatile uint8_t *>(data);lease_=s;proofs_=proofs;
  if(word(0x2c000)!=23||word(0x2c004)!=1||word(0x2c008)>=8192||word(0x2c00c)||
   word(0x34000)!=Ace6MemWriteValue||Ace6MemWriteCheckRing(reinterpret_cast<const volatile uint32_t *>(data_+0x24000),8192))return bad();
  for(unsigned i=0;i<BackingBytes;++i)saved_[i]=data_[i];phase_=1;return 0;
 }
 int verify(const Ace6CpCommandDoorbell &gate,unsigned hardware_rptr,unsigned scratch_reg,unsigned mask,int idle){
  if(phase_!=1||proofs_.owner(proofs_.cookie)!=1||proofs_.masters_stopped(proofs_.cookie)!=1||
   !lease_->stop_done||lease_->command_phase!=2||(lease_->phase!=3&&lease_->phase!=2))return -1;
  auto *ring=reinterpret_cast<const volatile uint32_t *>(data_+0x24000);
  const unsigned fence=lease_->command_goal_fence?lease_->command_goal_fence:Fence;
  const unsigned wptr=Ace6CpStopWptr(lease_);
  if(!Ace6CpValidStopTarget(lease_->command_dynamic_goal,fence,wptr))return bad();
  if(hardware_rptr!=wptr||scratch_reg!=fence||mask||idle!=1||word(0x2c000)!=wptr||
   word(0x2c004)!=fence||word(0x2c008)>=8192||word(0x2c00c)!=Ace6CpCompletionShadow(fence)||
   word(0x34000)!=Ace6MemWriteValue||!gate.stoppedRing(ring,wptr,fence))return bad();
  for(unsigned i=0;i<BackingBytes;++i){
   if((i>=0x24000&&i<0x2c000)||(i>=0x2c000&&i<0x2c010))continue;
   if(data_[i]!=saved_[i])return bad();
  }
  if(!gate.stoppedRing(ring,wptr,fence))return bad();phase_=2;return 0;
 }
};
#endif

/* Owner-only bridge. Capture uses the backing service's own pinned-firmware
 * and committed-power-up verifier; caller initial_image is never trusted. */
extern "C" int hakios_ace6_gpu_cp_memory_nop_begin(Ace6CpInitLease *,Ace6CpCommandDoorbell *,const Ace6CpNopProofs *,int fixed_idle);
extern "C" int hakios_ace6_gpu_cp_memory_nop_stopped(unsigned hardware_rptr,unsigned scratch_reg,unsigned mask,int idle);
#endif

static Ace6CpBacking a6cp_backing;
static Ace6CpMemoryReport a6cp_report;
static uint32_t a6cp_closing;
#ifdef HAKIOS_ACE6_GPU_NATIVE_VM
extern "C" void *hakios_ace6_gpu_cp_native_owner(unsigned n){
 if(n>1||a6cp_report.phase!=3||!a6cp_report.prepared||a6cp_report.released)return nullptr;
 return n?&a6cp_backing.ownedData():&a6cp_backing.ownedTables();
}
#endif
/* Input: hakios/devices/ace6/gpu/XnuCoherenceMemory.cpp.inc */
/* SPDX-License-Identifier: MIT */
/* Already included: CoherenceService.h */
/* Input: hakios/devices/ace6/gpu/NativeLiveV4Leaf.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_LIVE_V4_LEAF_H
#define ACE6_NATIVE_LIVE_V4_LEAF_H
/* Already included: NativeAdrenoMemory.h */
/* Input: hakios/devices/ace6/gpu/CoherenceSourcePages.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_COHERENCE_SOURCE_PAGES_H
#define ACE6_COHERENCE_SOURCE_PAGES_H
/* Already included: NativeAdrenoMemory.h */
/* Already included: CoherenceReadPlan.h */
/* Unbound cached-page owner. No MMIO/PTE/TLBI or coherence publication.
 * Mark a mapping attempt BEFORE the first live-table mutation; uncertain
 * mappings cannot use the pre-map cancellation path. V9a writes never clean.
 * Maintenance during retirement happens only after readback evaluation,
 * real stop, unmap and TLBI proof and cannot qualify any earlier readback. */
class Ace6CoherenceSourcePages final {
 NativeAdrenoMemory page_[2];uint32_t phase_=0,held_=0,rounds_=0,v4_clean_=0,padding_=0;
 int bad(){phase_=5;for(auto &p:page_)if(p.backed())p.quarantine();return -1;}
 static uint8_t canary(unsigned which,unsigned offset){return (uint8_t)(0x69u+which*31u+offset*13u+(offset>>8));}
 int release(){
  for(unsigned n=2;n>0;--n){unsigned i=n-1;if(held_&(1u<<i)){if(page_[i].retireAfterQuiescence())return bad();held_&=~(1u<<i);}
   if(page_[i].release())return bad();}
  phase_=4;return 0;
 }
public:
 unsigned phase()const{return phase_;}unsigned rounds()const{return rounds_;}unsigned paddingChecked()const{return padding_;}
 bool canReturn()const{return (phase_==0||phase_==4)&&!page_[0].backed()&&!page_[1].backed();}
 const NativeAdrenoMemory &memory(unsigned n)const{return page_[n<2?n:0];}
 int prepare(){
  if(phase_)return -1;
  for(unsigned n=0;n<2;++n){
   if(page_[n].allocate(16384,36,true,16384)){if(page_[n].backed())return bad();if(release())return -1;return -1;}
   if(!page_[n].mapping()||page_[n].spanCount()!=1||page_[n].backingBytes()!=16384||page_[n].spans()[0].bytes!=16384||page_[n].writeCombined())return bad();
   auto *p=static_cast<uint8_t *>(page_[n].mapping());for(unsigned i=0;i<16384;++i)p[i]=canary(n,i);
  }
  if(!Ace6CoherenceAllocationPair(page_[0].spans()[0].physical,page_[1].spans()[0].physical,36))return bad();
  for(unsigned n=0;n<2;++n){if(page_[n].publishForDevice(0,16384,false)||page_[n].holdForDevice())return bad();held_|=1u<<n;}
  phase_=1;return 0;
 }
 int cancelBeforeMap(){return phase_==1?release():-1;}
 int markMapAttempt(){if(phase_!=1||held_!=3)return -1;phase_=2;return 0;}
 int fillAndCleanV4(){
  if(phase_!=2||v4_clean_)return -1;auto *p=static_cast<uint32_t *>(page_[0].mapping());
  for(unsigned n=0;n<1024;++n)p[n]=n<16?Ace6CoherenceV4Pattern(n):0;
  if(page_[0].publishForDevice(0,4096,false))return bad();v4_clean_=1;return 0;
 }
 int dirtyV9(unsigned round){
  if(phase_!=2||!v4_clean_||round!=rounds_||round>=8)return -1;
  auto *p=static_cast<volatile uint32_t *>(page_[1].mapping());
  for(unsigned line=0;line<64;++line)for(unsigned word=0;word<16;++word)p[line*16+word]=Ace6CoherenceV9Pattern(round,line,word);
  __atomic_thread_fence(__ATOMIC_SEQ_CST);rounds_++;return 0;
 }
 int verifyReadSources()const{
  if(phase_!=2||rounds_!=8||!v4_clean_)return -1;
  const auto *v4=static_cast<const uint32_t *>(page_[0].mapping());
  const auto *v9=static_cast<const uint32_t *>(page_[1].mapping());
  for(unsigned n=0;n<1024;++n)if(v4[n]!=(n<16?Ace6CoherenceV4Pattern(n):0))return -1;
  for(unsigned line=0;line<64;++line)for(unsigned word=0;word<16;++word)
   if(v9[line*16+word]!=Ace6CoherenceV9Pattern(7,line,word))return -1;
  return 0;
 }
 int finish(int halted,int unmapped,int tlb_synced){
  if(phase_!=2)return -1;if(!halted||!unmapped||!tlb_synced||rounds_!=8||!v4_clean_)return bad();
  for(unsigned n=0;n<2;++n){
   // Post-experiment only: commit dirty CPU data, invalidate clean guard
   // lines separately, then verify the original 12 KiB guard region.
   if(page_[n].publishForDevice(0,4096,false)||page_[n].acquireDeviceWrites(4096,12288))return bad();
   const auto *p=static_cast<const uint8_t *>(page_[n].mapping());
   for(unsigned off=4096;off<16384;++off){if(p[off]!=canary(n,off))return bad();padding_++;}
  }return release();
 }
 int quarantine(){return bad();}
};
#endif

/* Input: hakios/devices/ace6/gpu/LiveV4Leaf.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_LIVE_V4_LEAF_H
#define ACE6_LIVE_V4_LEAF_H
#include <stdint.h>
/* Already included: CoherenceReadPlan.h */
/* Unbound one-shot CB0/ASID1 policy. Only V4's 0x400000 leaf may change.
 * Insert deliberately does not clean the table; remove must clean the
 * touched table page and finish TLBI before any backing can be retired.
 * Every uncertain operation retains ownership. No retry/force-free path. */
enum {Ace6LeafStoreBarrier=1,Ace6LeafCompletionBarrier=2};
typedef struct {
 void *cookie;
 int (*ready)(void *);
 int (*read_pte)(void *,unsigned,uint64_t *);
 int (*cas_pte)(void *,unsigned,uint64_t,uint64_t);
 int (*barrier)(void *,unsigned);
 int (*clean_table)(void *,unsigned,unsigned);
 int (*write32)(void *,uint32_t,uint32_t);
 int (*read32)(void *,uint32_t,uint32_t *);
 uint64_t (*now_us)(void *);
 int (*delay_us)(void *,unsigned);
} Ace6LiveLeafOps;
typedef struct {
 uint32_t phase,step,code,index,reads,stores,barriers,cleans,mmio_writes,polls,syncs;
 uint64_t table_pa,v4_pa,v9_pa,leaf;
} Ace6LiveLeaf;
static __attribute__((unused)) inline uint64_t Ace6LiveLeafImage(uint64_t pa,int cached)
{return pa|(UINT64_C(3)<<53)|(cached?0xf87u:0xe83u);}
static __attribute__((unused)) inline int Ace6LiveLeafBad(Ace6LiveLeaf *s,unsigned code)
{if(!s->code)s->code=code;s->phase=5;return -1;}
static __attribute__((unused)) inline int Ace6LiveLeafCanReturn(const Ace6LiveLeaf *s)
{return (s->phase==0||s->phase==4)&&!s->code;}
static __attribute__((unused)) inline int Ace6LiveLeafRead(const Ace6LiveLeafOps *o,Ace6LiveLeaf *s,unsigned index,uint64_t *value)
{if(index>=4096)return Ace6LiveLeafBad(s,1);s->reads++;return o->read_pte(o->cookie,index,value)?Ace6LiveLeafBad(s,2):0;}
static __attribute__((unused)) inline int Ace6LiveLeafLocate(const Ace6LiveLeafOps *o,Ace6LiveLeaf *s,int installed)
{
 uint64_t pa=s->table_pa,entry=0;const uint64_t mask=UINT64_C(0x0000000ffffff000);
 for(unsigned level=0;level<2;++level){
  if(pa<s->table_pa||pa-s->table_pa>=32768||(pa&4095))return Ace6LiveLeafBad(s,3);
  const unsigned index=(unsigned)((pa-s->table_pa)/8)+((0x400000u>>(30-9*level))&511);
  if(Ace6LiveLeafRead(o,s,index,&entry))return -1;
  if((entry&~mask)!=3)return Ace6LiveLeafBad(s,3);pa=entry&mask;
 }
 if(pa<s->table_pa||pa-s->table_pa>=32768||(pa&4095))return Ace6LiveLeafBad(s,3);
 s->index=(unsigned)((pa-s->table_pa)/8);
 for(unsigned n=0;n<8;++n){
  if(Ace6LiveLeafRead(o,s,s->index+n,&entry))return -1;
  const uint64_t want=n==0?(installed?s->leaf:0):n==4?Ace6LiveLeafImage(s->v9_pa,1):0;
  if(entry!=want)return Ace6LiveLeafBad(s,4);
 }return 0;
}
static __attribute__((unused)) inline int Ace6LiveLeafWriteAllowed(const Ace6LiveLeaf *s,unsigned index,uint64_t before,uint64_t after)
{return index==s->index&&((s->phase==1&&s->step==10&&!before&&after==s->leaf)||
 (s->phase==3&&s->step==20&&before==s->leaf&&!after));}
static __attribute__((unused)) inline int Ace6LiveLeafSync(const Ace6LiveLeafOps *o,Ace6LiveLeaf *s,unsigned step)
{
 s->step=step;s->mmio_writes++;if(o->write32(o->cookie,0x20610,1))return Ace6LiveLeafBad(s,5);
 s->step=step+1;s->mmio_writes++;if(o->write32(o->cookie,0x207f0,1))return Ace6LiveLeafBad(s,5);
 s->step=step+2;const uint64_t start=o->now_us(o->cookie);
 for(unsigned n=0;n<1024;++n){uint32_t v=UINT32_MAX;s->polls++;
  if(o->read32(o->cookie,0x207f4,&v)||v==UINT32_MAX)return Ace6LiveLeafBad(s,6);
  if(!(v&1)){s->syncs++;return 0;}
  if(o->now_us(o->cookie)-start>=10000||o->delay_us(o->cookie,n<10?1:16))return Ace6LiveLeafBad(s,7);
 }return Ace6LiveLeafBad(s,7);
}
static __attribute__((unused)) inline int Ace6LiveLeafBarrier(const Ace6LiveLeafOps *o,Ace6LiveLeaf *s,unsigned type)
{s->barriers++;return o->barrier(o->cookie,type)?Ace6LiveLeafBad(s,8):0;}
static __attribute__((unused)) inline int Ace6LiveLeafBegin(const Ace6LiveLeafOps *o,Ace6LiveLeaf *s,uint64_t table,uint64_t v4,uint64_t v9)
{
 if(!o||!s||s->phase||!o->ready||!o->read_pte||!o->cas_pte||!o->barrier||!o->clean_table||
  !o->write32||!o->read32||!o->now_us||!o->delay_us||!Ace6CoherenceAllocationPair(v4,v9,36)||
  !table||(table&16383)||table>((UINT64_C(1)<<36)-32768)||
  (v4<table+32768&&table<v4+16384)||(v9<table+32768&&table<v9+16384))return -1;
 s->phase=1;s->table_pa=table;s->v4_pa=v4;s->v9_pa=v9;s->leaf=Ace6LiveLeafImage(v4,0);
 if(!o->ready(o->cookie)||Ace6LiveLeafLocate(o,s,0))return Ace6LiveLeafBad(s,9);
 s->step=10;if(!o->ready(o->cookie)||!Ace6LiveLeafWriteAllowed(s,s->index,0,s->leaf))return Ace6LiveLeafBad(s,9);
 s->stores++;if(o->cas_pte(o->cookie,s->index,0,s->leaf))return Ace6LiveLeafBad(s,10);
 s->step=11;if(Ace6LiveLeafBarrier(o,s,Ace6LeafStoreBarrier)||Ace6LiveLeafSync(o,s,12))return -1;
 if(Ace6LiveLeafBarrier(o,s,Ace6LeafCompletionBarrier)||Ace6LiveLeafLocate(o,s,1))return -1;
 s->phase=2;s->step=16;return 0;
}
static __attribute__((unused)) inline int Ace6LiveLeafRemove(const Ace6LiveLeafOps *o,Ace6LiveLeaf *s,int cp_and_bus_stopped)
{
 if(!o||!s||s->phase!=2)return -1;
 if(!cp_and_bus_stopped||!o->ready(o->cookie)||Ace6LiveLeafLocate(o,s,1))return Ace6LiveLeafBad(s,11);
 s->phase=3;s->step=20;
 if(!Ace6LiveLeafWriteAllowed(s,s->index,s->leaf,0))return Ace6LiveLeafBad(s,11);
 s->stores++;if(o->cas_pte(o->cookie,s->index,s->leaf,0))return Ace6LiveLeafBad(s,10);
 s->step=21;s->cleans++;if(o->clean_table(o->cookie,(s->index/512)*4096,4096))return Ace6LiveLeafBad(s,12);
 s->step=22;if(Ace6LiveLeafBarrier(o,s,Ace6LeafCompletionBarrier)||Ace6LiveLeafSync(o,s,23)||
  Ace6LiveLeafBarrier(o,s,Ace6LeafCompletionBarrier)||Ace6LiveLeafLocate(o,s,0))return -1;
 s->phase=4;s->step=27;return 0;
}
#endif

/* Native CPU/table side only; no controller binding is installed.
 * Parent ready() must prove this is the live owned CB0/ASID1 root, CPU WB
 * attributes, CP idle, fresh OOB and resident ZAP. It must not clean tables.
 * Leaf removal does NOT unmap V9a or authorize source-owner retirement. */
struct Ace6NativeLiveV4Leaf {
 NativeAdrenoMemory *tables;
 Ace6CoherenceSourcePages *sources;
 Ace6LiveLeaf *lease;
 Ace6LiveLeafOps parent;
};
static __attribute__((unused)) inline int Ace6NativeLiveReady(void *cookie)
{
 auto *b=static_cast<Ace6NativeLiveV4Leaf *>(cookie);
 if(!b||!b->tables||!b->sources||!b->lease||!b->parent.ready||!b->parent.read32||
  !b->parent.write32||!b->parent.now_us||!b->parent.delay_us||b->sources->phase()!=2)return 0;
 auto &t=*b->tables;
 if(!t.backed()||!t.mapping()||t.bytes()!=32768||t.backingBytes()!=32768||t.writeCombined()||
  t.quarantined()||t.deviceReferences()!=1||t.spanCount()!=1||t.spans()[0].bytes!=32768||
  t.spans()[0].physical!=b->lease->table_pa)return 0;
 for(unsigned n=0;n<2;++n){const auto &m=b->sources->memory(n);
  if(m.writeCombined()||m.quarantined()||m.deviceReferences()!=1||m.spanCount()!=1||
   m.spans()[0].physical!=(n?b->lease->v9_pa:b->lease->v4_pa))return 0;}
 return b->parent.ready(b->parent.cookie);
}
static __attribute__((unused)) inline int Ace6NativeLiveRead(void *cookie,unsigned index,uint64_t *value)
{
 if(!value||index>=4096||!Ace6NativeLiveReady(cookie))return -1;
 auto *b=static_cast<Ace6NativeLiveV4Leaf *>(cookie);
 *value=__atomic_load_n(static_cast<uint64_t *>(b->tables->mapping())+index,__ATOMIC_ACQUIRE);return 0;
}
static __attribute__((unused)) inline int Ace6NativeLiveCas(void *cookie,unsigned index,uint64_t before,uint64_t after)
{
 auto *b=static_cast<Ace6NativeLiveV4Leaf *>(cookie);
 if(!Ace6NativeLiveReady(cookie)||!Ace6LiveLeafWriteAllowed(b->lease,index,before,after))return -1;
 return __atomic_compare_exchange_n(static_cast<uint64_t *>(b->tables->mapping())+index,&before,after,false,
  __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)?0:-1;
}
static __attribute__((unused)) inline int Ace6NativeLiveBarrier(void *cookie,unsigned type)
{
 if(!Ace6NativeLiveReady(cookie))return -1;
 if(type==Ace6LeafStoreBarrier)NativeAdrenoStoreBarrier();
 else if(type==Ace6LeafCompletionBarrier){
#if defined(__aarch64__)
  __asm__ volatile("dsb sy":::"memory");
#else
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
 }else return -1;return 0;
}
static __attribute__((unused)) inline int Ace6NativeLiveClean(void *cookie,unsigned offset,unsigned bytes)
{
 auto *b=static_cast<Ace6NativeLiveV4Leaf *>(cookie);
 if(!Ace6NativeLiveReady(cookie)||b->lease->phase!=3||b->lease->step!=21||
  offset!=(b->lease->index/512)*4096||bytes!=4096||offset>32768-bytes)return -1;
 return b->tables->publishForDevice(offset,bytes,false);
}
static __attribute__((unused)) inline int Ace6NativeLiveWrite32(void *cookie,uint32_t offset,uint32_t value)
{
 auto *b=static_cast<Ace6NativeLiveV4Leaf *>(cookie);if(!b||!b->lease)return -1;const auto *s=b->lease;
 if(!Ace6NativeLiveReady(cookie)||!b->parent.write32||value!=1||
  !((offset==0x20610&&((s->phase==1&&s->step==12)||(s->phase==3&&s->step==23)))||
    (offset==0x207f0&&((s->phase==1&&s->step==13)||(s->phase==3&&s->step==24)))))return -1;
 return b->parent.write32(b->parent.cookie,offset,value);
}
static __attribute__((unused)) inline int Ace6NativeLiveRead32(void *cookie,uint32_t offset,uint32_t *value)
{
 auto *b=static_cast<Ace6NativeLiveV4Leaf *>(cookie);
 if(!Ace6NativeLiveReady(cookie)||!b->parent.read32||offset!=0x207f4||
  !((b->lease->phase==1&&b->lease->step==14)||(b->lease->phase==3&&b->lease->step==25)))return -1;
 return b->parent.read32(b->parent.cookie,offset,value);
}
static __attribute__((unused)) inline uint64_t Ace6NativeLiveNow(void *cookie)
{auto *b=static_cast<Ace6NativeLiveV4Leaf *>(cookie);return b->parent.now_us(b->parent.cookie);}
static __attribute__((unused)) inline int Ace6NativeLiveDelay(void *cookie,unsigned us)
{auto *b=static_cast<Ace6NativeLiveV4Leaf *>(cookie);return !Ace6NativeLiveReady(cookie)||!b->parent.delay_us?-1:b->parent.delay_us(b->parent.cookie,us);}
static __attribute__((unused)) inline Ace6LiveLeafOps Ace6NativeLiveOps(Ace6NativeLiveV4Leaf *binding)
{
 const Ace6LiveLeafOps ops={binding,Ace6NativeLiveReady,Ace6NativeLiveRead,Ace6NativeLiveCas,Ace6NativeLiveBarrier,
  Ace6NativeLiveClean,Ace6NativeLiveWrite32,Ace6NativeLiveRead32,Ace6NativeLiveNow,Ace6NativeLiveDelay};return ops;
}
#endif

#ifndef ACE6_COHERENCE_HOST
#include <machine/machine_routines.h>
#endif
static Ace6CoherenceSourcePages a6coh_sources;
static Ace6LiveLeaf a6coh_leaf;
static Ace6CoherenceReport a6coh_report;
static Ace6NativeLiveV4Leaf a6coh_binding;
static Ace6CoherenceReadLease a6coh_read;
static const Ace6CoherencePlatform *a6coh_platform;
static unsigned a6coh_closing;
static int a6coh_bad(unsigned code){
 if(!a6coh_report.code)a6coh_report.code=code;
 (void)a6coh_sources.quarantine();a6coh_report.active=hakios_ace6_gpu_coherence_active();
 __atomic_store_n(&a6coh_report.phase,5,__ATOMIC_RELEASE);return -1;
}
extern "C" const Ace6CoherenceReport *hakios_ace6_gpu_coherence_report(void){return &a6coh_report;}
extern "C" unsigned hakios_ace6_gpu_coherence_active(void)
{return (unsigned)a6coh_sources.memory(0).backed()+(unsigned)a6coh_sources.memory(1).backed();}
extern "C" int hakios_ace6_gpu_coherence_enabled(void){return a6coh_report.enabled!=0;}
extern "C" int hakios_ace6_gpu_coherence_enable(void){
 if(a6coh_closing||a6coh_report.phase||a6coh_report.enabled)return -1;a6coh_report.enabled=1;return 0;
}
extern "C" int hakios_ace6_gpu_coherence_can_return(void)
{return (a6coh_report.phase==0||a6coh_report.phase==4)&&a6coh_sources.canReturn()&&Ace6LiveLeafCanReturn(&a6coh_leaf);}
extern "C" int hakios_ace6_gpu_coherence_prepare_return(void){a6coh_closing=1;return hakios_ace6_gpu_coherence_can_return();}
static int a6coh_prepare(){
 if(!a6coh_report.enabled||a6coh_report.phase||a6coh_closing)return -1;
 a6coh_report.phase=1;if(a6coh_sources.prepare())return a6coh_bad(1);
 a6coh_report.v4_pa=a6coh_sources.memory(0).spans()[0].physical;
 a6coh_report.v9_pa=a6coh_sources.memory(1).spans()[0].physical;a6coh_report.active=2;return 0;
}
static int a6coh_at(uintptr_t va,uint64_t *par){
#ifdef ACE6_COHERENCE_HOST
 return ace6_test_coherence_at(va,par);
#else
 const boolean_t enabled=ml_set_interrupts_enabled(FALSE);
 __asm__ volatile("dsb sy\nat s1e1r, %1\nisb\nmrs %0, par_el1":"=r"(*par):"r"(va):"memory");
 (void)ml_set_interrupts_enabled(enabled);return 0;
#endif
}
static int a6coh_audit(const NativeAdrenoMemory &table,const NativeAdrenoMemory &data){
 if(table.bytes()!=32768||table.writeCombined()||table.spanCount()!=1)return a6coh_bad(2);
 a6coh_report.table_pa=table.spans()[0].physical;
 const uint64_t dp=data.spans()[0].physical,db=data.bytes();
 for(unsigned n=0;n<2;++n){const auto &source=a6coh_sources.memory(n);const uint64_t p=source.spans()[0].physical;
  if((p<table.spans()[0].physical+32768&&table.spans()[0].physical<p+16384)||(p<dp+db&&dp<p+16384))return a6coh_bad(2);}
 const NativeAdrenoMemory *objects[3]={&table,&a6coh_sources.memory(0),&a6coh_sources.memory(1)};
 for(const auto *m:objects){for(unsigned off=0;off<m->bytes();off+=4096){
  uint64_t par=0;const unsigned i=a6coh_report.cpu_checked;
  if(i>=16||a6coh_at(reinterpret_cast<uintptr_t>(m->mapping())+off,&par))return a6coh_bad(3);
  a6coh_report.par[i]=par;
  if(!Ace6CoherenceCpuParMatches(par,m->spans()[0].physical+off))return a6coh_bad(3);
  a6coh_report.cpu_checked++;
 }}return a6coh_report.cpu_checked==16?0:a6coh_bad(3);
}
static int a6coh_publish(){
 if(a6coh_report.phase!=1||a6coh_sources.markMapAttempt()||a6coh_sources.fillAndCleanV4())return a6coh_bad(4);
 a6coh_report.phase=2;return 0;
}
extern "C" int hakios_ace6_gpu_coherence_v9_range(uint64_t *pa){
 const auto &m=a6coh_sources.memory(1);
 if(!pa||a6coh_report.phase!=1||a6coh_report.cpu_checked!=16||a6coh_sources.phase()!=1||
  !m.backed()||m.quarantined()||m.writeCombined()||m.deviceReferences()!=1||m.bytes()!=16384||
  m.spanCount()!=1||m.spans()[0].physical!=a6coh_report.v9_pa)return -1;
 *pa=a6coh_report.v9_pa;return 0;
}
static void a6coh_snapshot(){
 a6coh_report.leaf_phase=a6coh_leaf.phase;a6coh_report.leaf_step=a6coh_leaf.step;a6coh_report.leaf_code=a6coh_leaf.code;
 a6coh_report.leaf_stores=a6coh_leaf.stores;a6coh_report.leaf_cleans=a6coh_leaf.cleans;
 a6coh_report.leaf_syncs=a6coh_leaf.syncs;a6coh_report.leaf_polls=a6coh_leaf.polls;
 a6coh_report.leaf_index=a6coh_leaf.index;a6coh_report.leaf_value=a6coh_leaf.leaf;
}
static int a6coh_ready(void *){
 return a6coh_report.phase==2&&a6coh_report.cpu_checked==16&&a6coh_platform&&
  a6coh_platform->ready(a6coh_platform->cookie);
}
extern "C" int hakios_ace6_gpu_coherence_leaf_insert(void){
 if(a6coh_report.phase!=2||a6coh_leaf.phase)return -1;const auto *p=hakios_ace6_gpu_coherence_platform();
 if(!p||!p->ready||!p->read32||!p->write32||!p->now_us||!p->delay_us)return a6coh_bad(5);
 if(hakios_ace6_gpu_cp_memory_coherence_begin())return a6coh_bad(5);
 a6coh_report.operation=1;
 a6coh_platform=p;a6coh_binding.parent={p->cookie,a6coh_ready,nullptr,nullptr,nullptr,nullptr,p->write32,p->read32,p->now_us,p->delay_us};
 const auto ops=Ace6NativeLiveOps(&a6coh_binding);
 const int rc=Ace6LiveLeafBegin(&ops,&a6coh_leaf,a6coh_report.table_pa,a6coh_report.v4_pa,a6coh_report.v9_pa);a6coh_snapshot();
 if(rc||Ace6CoherenceReadBegin(&a6coh_read,1,1,1))return a6coh_bad(6);
 a6coh_report.read_phase=a6coh_read.phase;return 0;
}
extern "C" int hakios_ace6_gpu_coherence_sources_check(void)
{return a6coh_sources.verifyReadSources();}
extern "C" int hakios_ace6_gpu_coherence_leaf_remove(int stopped){
 if(a6coh_report.phase!=2||a6coh_leaf.phase!=2)return -1;a6coh_report.operation=2;
 const auto ops=Ace6NativeLiveOps(&a6coh_binding);const int rc=Ace6LiveLeafRemove(&ops,&a6coh_leaf,stopped);a6coh_snapshot();
 return rc?a6coh_bad(7):0;
}
static int a6coh_release(int masters_quiesced){
 if(a6coh_report.phase==1){if(a6coh_sources.cancelBeforeMap())return a6coh_bad(8);}
 else{
  if(a6coh_report.phase!=2||!masters_quiesced||a6coh_leaf.phase!=4||a6coh_read.phase!=3||
   a6coh_sources.verifyReadSources()||a6coh_sources.finish(1,1,1))return a6coh_bad(8);
  if(Ace6CoherenceReadRetired(&a6coh_read,1,1,1,1))return a6coh_bad(8);
 }
 a6coh_report.read_phase=a6coh_read.phase;
 a6coh_report.padding_checked=a6coh_sources.paddingChecked();a6coh_report.active=0;a6coh_report.phase=4;
 return 0;
}
extern "C" int hakios_ace6_gpu_coherence_observe_v4(unsigned fence,unsigned target,int completed){
 if(a6coh_report.phase!=2||a6coh_leaf.phase!=2||!a6coh_ready(nullptr))return -1;
 const auto *out=static_cast<const volatile uint32_t *>(a6cp_backing.data().mapping())+0x34100/4;
 if(Ace6CoherenceV4Observed(&a6coh_read,out,fence,target,completed,0))return a6coh_bad(9);
 a6coh_report.read_phase=a6coh_read.phase;return 0;
}
extern "C" int hakios_ace6_gpu_coherence_dirty_v9(unsigned round){
 if(a6coh_report.phase!=2||a6coh_read.phase!=2||round!=a6coh_read.rounds||!a6coh_ready(nullptr))return -1;
 if(a6coh_sources.dirtyV9(round))return a6coh_bad(10);return 0;
}
extern "C" int hakios_ace6_gpu_coherence_observe_v9(unsigned round,unsigned fence,unsigned target,int completed){
 if(a6coh_report.phase!=2||a6coh_sources.rounds()!=round+1||!a6coh_ready(nullptr))return -1;
 const auto *out=static_cast<const volatile uint32_t *>(a6cp_backing.data().mapping())+0x34200/4;
 if(Ace6CoherenceV9Observed(&a6coh_read,round,out,fence,target,completed,0))return a6coh_bad(11);
 a6coh_report.rounds=a6coh_read.rounds;a6coh_report.read_phase=a6coh_read.phase;return 0;
}

static uint8_t a6cp_post_expected[4096];
static Ace6CpNopReadback a6cp_nop_check;
static Ace6CpCommandDoorbell *a6cp_nop_gate;
static Ace6CpInitLease *a6cp_nop_lease;
static Ace6CpNopProofs a6cp_nop_outer;
static unsigned a6cp_nop_idle,a6cp_nop_rptr,a6cp_nop_scratch,a6cp_nop_mask;
static int a6cp_nop_owner(void *){return a6cp_nop_outer.owner(a6cp_nop_outer.cookie);}
static int a6cp_nop_masters(void *){return a6cp_nop_outer.masters_stopped(a6cp_nop_outer.cookie);}
static int a6cp_nop_initial(void *,const volatile void *base,size_t bytes){
 if(base!=a6cp_backing.data().mapping()||bytes!=Ace6CpBackingBytes||!a6cp_nop_lease||
  !a6cp_report.post_committed||!a6cp_backing.nopBaselineAfterFixedIdle(a6cp_nop_lease->memwrite.completed!=0,a6cp_nop_idle==1))return 0;
 const auto *p=static_cast<const volatile uint8_t *>(base)+0x30000;
 for(unsigned n=0;n<4096;++n)if(p[n]!=a6cp_post_expected[n])return 0;return 1;
}
static uint32_t a6cp_post_hash(const volatile uint8_t *p)
{uint32_t h=2166136261u;for(unsigned n=0;n<4096;++n){h^=p[n];h*=16777619u;}return h;}
static int a6cp_error(unsigned code)
{a6cp_report.code=code;a6cp_report.active=hakios_ace6_gpu_cp_memory_active();__atomic_store_n(&a6cp_report.phase,4,__ATOMIC_RELEASE);return -1;}
extern "C" unsigned hakios_ace6_gpu_cp_memory_active(void)
{return (unsigned)a6cp_backing.tables().backed()+(unsigned)a6cp_backing.data().backed()+hakios_ace6_gpu_coherence_active();}
extern "C" int hakios_ace6_gpu_cp_memory_enabled(void){return a6cp_report.enabled!=0;}
extern "C" const Ace6CpMemoryReport *hakios_ace6_gpu_cp_memory_report(void){return &a6cp_report;}
extern "C" int hakios_ace6_gpu_cp_memory_can_return(void)
{uint32_t p=__atomic_load_n(&a6cp_report.phase,__ATOMIC_ACQUIRE);return (p==0||p==2)&&a6cp_backing.canReturn()&&hakios_ace6_gpu_coherence_can_return();}
extern "C" int hakios_ace6_gpu_cp_memory_prepare_return(void)
{__atomic_store_n(&a6cp_closing,1,__ATOMIC_RELEASE);(void)hakios_ace6_gpu_coherence_prepare_return();uint32_t p=0;(void)__atomic_compare_exchange_n(&a6cp_report.phase,&p,2,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);return hakios_ace6_gpu_cp_memory_can_return();}
extern "C" int hakios_ace6_gpu_cp_memory_enable(void)
{if(__atomic_load_n(&a6cp_closing,__ATOMIC_ACQUIRE)||a6cp_report.phase||a6cp_report.enabled)return -1;a6cp_report.enabled=1;return 0;}
extern "C" int hakios_ace6_gpu_cp_memory_prepare(void *out,unsigned bits)
{
 if(!out||bits!=36||!a6cp_report.enabled||__atomic_load_n(&a6cp_closing,__ATOMIC_ACQUIRE))return -1;
 uint32_t p=0;if(!__atomic_compare_exchange_n(&a6cp_report.phase,&p,1,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
 const uint8_t *s=nullptr,*a=nullptr;size_t sn=0,an=0;
 const bool coh=hakios_ace6_gpu_coherence_enabled()!=0;
 if(coh&&a6coh_prepare())return a6cp_error(1);
 if(hakios_ace6_gpu_cp_images(&s,&sn,&a,&an)||a6cp_backing.prepare(s,sn,a,an,hakios_ace6_gpu_native_vm_enabled()?(hakios_ace6_gpu_client_wide_profile()?Ace6WideTableBytes:49152):coh?32768:16384))return a6cp_error(1);
 const auto &t=a6cp_backing.tables(),&d=a6cp_backing.data();
 if(coh&&a6coh_audit(t,d))return a6cp_error(1);
 if(coh)a6coh_binding={&a6cp_backing.ownedTables(),&a6coh_sources,&a6coh_leaf,{}};
 *static_cast<Ace6SmmuBacking *>(out)={reinterpret_cast<uintptr_t>(t.mapping()),reinterpret_cast<uintptr_t>(d.mapping()),t.spans()[0].physical,d.spans()[0].physical,(uint32_t)t.bytes(),Ace6CpBackingBytes};
 a6cp_report.prepared=1;a6cp_report.checked=Ace6CpBackingBytes;a6cp_report.bytes=Ace6CpBackingBytes;a6cp_report.table_bytes=(uint32_t)t.bytes();
 a6cp_report.sqe_bytes=(uint32_t)sn-4;a6cp_report.aqe_bytes=(uint32_t)an-4;
 a6cp_report.table_lo=(uint32_t)t.spans()[0].physical;a6cp_report.table_hi=(uint32_t)(t.spans()[0].physical>>32);
 a6cp_report.data_lo=(uint32_t)d.spans()[0].physical;a6cp_report.data_hi=(uint32_t)(d.spans()[0].physical>>32);
 a6cp_report.active=hakios_ace6_gpu_cp_memory_active();__atomic_store_n(&a6cp_report.phase,3,__ATOMIC_RELEASE);return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_publish(void)
{
 if(a6cp_report.phase!=3||a6cp_report.published)return -1;
 __atomic_store_n(&a6cp_report.phase,1,__ATOMIC_RELEASE);
 if(hakios_ace6_gpu_coherence_enabled()&&a6coh_publish())return a6cp_error(2);
 if(a6cp_backing.publish())return a6cp_error(2);
 a6cp_report.published=1;__atomic_store_n(&a6cp_report.phase,3,__ATOMIC_RELEASE);return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_setup_view(Ace6CpSetupView *out)
{
 if(!out)return -1;*out={};
 if(a6cp_report.phase!=3||!a6cp_report.published||a6cp_report.released||
  __atomic_load_n(&a6cp_closing,__ATOMIC_ACQUIRE)||a6cp_backing.phase()!=2||
  hakios_ace6_gpu_cp_memory_active()!=2+hakios_ace6_gpu_coherence_active()||!a6cp_backing.check(true))return -1;
 const uintptr_t base=reinterpret_cast<uintptr_t>(a6cp_backing.data().mapping());
 if(!base||(base&16383)||base>UINTPTR_MAX-Ace6CpBackingBytes)return -1;
 *out={base+Ace6CpRanges[2].offset,base+Ace6CpRanges[3].offset,
  Ace6CpRanges[2].bytes,Ace6CpRanges[3].bytes,base+Ace6CpRanges[4].offset,Ace6CpRanges[4].bytes,
  base+Ace6CpRanges[5].offset,Ace6CpRanges[5].bytes};return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_release(int masters_quiesced)
{
 /* Called only by the context release callback after root clearing/TLBI and
  * stream detach. Executed profiles supply both CP and GMU/master stop
  * proofs. A configured power-up page is checked against the independent
  * read-derived commit image after the same quiescence proof. */
 if(a6cp_report.phase!=3||!masters_quiesced)return -1;
 __atomic_store_n(&a6cp_report.phase,1,__ATOMIC_RELEASE);
 if(a6cp_report.published){
  bool checked=false;
  if(a6cp_report.nop_armed){
   checked=a6cp_report.nop_stopped&&a6cp_report.execution_stopped&&a6cp_nop_gate&&
    !a6cp_backing.ownedData().acquireDeviceWrites(0,Ace6CpBackingBytes)&&
    !a6cp_nop_check.verify(*a6cp_nop_gate,a6cp_nop_rptr,a6cp_nop_scratch,a6cp_nop_mask,(int)a6cp_nop_idle);
   if(checked){a6cp_report.nop_checked=Ace6CpBackingBytes;
    checked=!a6cp_nop_gate->retire()&&!hakios_ace6_gpu_cp_release_commands(a6cp_nop_gate);}
  }else checked=a6cp_report.memwrite_armed?
   a6cp_backing.memWriteCheckAfterQuiescence(a6cp_report.memwrite_stopped&&a6cp_report.execution_stopped,masters_quiesced!=0,a6cp_report.coherence_armed!=0):
   a6cp_report.execution_armed?
   a6cp_backing.executionCheckAfterQuiescence(a6cp_report.execution_stopped!=0&&
    (!a6cp_report.secure_armed||a6cp_report.secure_completed),masters_quiesced!=0,a6cp_report.secure_armed!=0):
   a6cp_backing.coldCheckAfterQuiescence();
  if(!checked){(void)a6cp_backing.failedDevice();return a6cp_error(3);}
  if(a6cp_report.post_armed){
   if(!a6cp_report.post_committed){(void)a6cp_backing.failedDevice();return a6cp_error(7);}
   const auto *p=static_cast<const volatile uint8_t *>(a6cp_backing.data().mapping())+0x30000;
   for(unsigned n=0;n<4096;++n)if(p[n]!=a6cp_post_expected[n]){(void)a6cp_backing.failedDevice();return a6cp_error(8);}
   a6cp_report.post_retire_hash=a6cp_post_hash(p);a6cp_report.post_retired=1;
  }
  if(hakios_ace6_gpu_coherence_enabled()&&a6coh_release(masters_quiesced))return a6cp_error(4);
  if(a6cp_report.coherence_armed)a6cp_report.coherence_retired=1;
  if(a6cp_backing.finish(true,true))return a6cp_error(4);
 }else{
  if(hakios_ace6_gpu_coherence_enabled()&&a6coh_release(masters_quiesced))return a6cp_error(5);
  if(a6cp_backing.cancel())return a6cp_error(5);
 }
 a6cp_report.mutable_bytes=a6cp_report.memwrite_armed?(a6cp_report.coherence_armed?336u:16u):
  (a6cp_report.execution_armed?(a6cp_report.post_armed?8u:4104u):0);
 a6cp_report.immutable_checked=Ace6CpBackingBytes-a6cp_report.mutable_bytes;
 a6cp_report.checked=a6cp_report.immutable_checked;a6cp_report.released=1;a6cp_report.active=0;
 __atomic_store_n(&a6cp_report.phase,2,__ATOMIC_RELEASE);return 0;
}
/* Fixed NOP snapshots use the service's own expected image, not a user image. */
extern "C" int hakios_ace6_gpu_cp_memory_nop_begin(Ace6CpInitLease *lease,Ace6CpCommandDoorbell *gate,const Ace6CpNopProofs *proofs,int idle){
 if(!lease||!gate||!proofs||!proofs->owner||!proofs->masters_stopped||proofs->owner(proofs->cookie)!=1||idle!=1||
  a6cp_report.phase!=3||!a6cp_report.memwrite_armed||a6cp_report.memwrite_stopped||a6cp_report.coherence_armed||
  !a6cp_report.post_committed||a6cp_report.nop_armed||__atomic_load_n(&a6cp_closing,__ATOMIC_ACQUIRE))return -1;
 a6cp_nop_outer=*proofs;a6cp_nop_lease=lease;a6cp_nop_gate=gate;a6cp_nop_idle=(unsigned)idle;
 const Ace6CpNopProofs own={nullptr,a6cp_nop_owner,a6cp_nop_masters,a6cp_nop_initial};
 if(a6cp_nop_check.capture(lease,a6cp_backing.data().mapping(),Ace6CpBackingBytes,own)){
  (void)a6cp_backing.failedDevice();return a6cp_error(20);}
 a6cp_report.nop_armed=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_nop_stopped(unsigned rptr,unsigned scratch,unsigned mask,int idle){
 if(a6cp_report.phase!=3||!a6cp_report.nop_armed||a6cp_report.nop_stopped||!a6cp_nop_gate||!a6cp_nop_lease||
  a6cp_nop_owner(nullptr)!=1||!a6cp_nop_lease->stop_done||a6cp_nop_lease->command_phase!=2)return -1;
 const auto *p=static_cast<const volatile uint32_t *>(a6cp_backing.data().mapping());
 const unsigned fence=a6cp_nop_lease->command_goal_fence?a6cp_nop_lease->command_goal_fence:2;
 const unsigned target=Ace6CpStopWptr(a6cp_nop_lease);
 if(!Ace6CpValidStopTarget(a6cp_nop_lease->command_dynamic_goal,fence,target)||rptr!=target||scratch!=fence||mask||idle!=1||p[0x2c000/4]!=target||p[0x2c004/4]!=fence||
  p[0x2c008/4]>=8192||p[0x2c00c/4]!=Ace6CpCompletionShadow(fence)||p[0x34000/4]!=Ace6MemWriteValue||
  !a6cp_nop_gate->stoppedRing(p+0x24000/4,target,fence)){
  (void)a6cp_backing.failedDevice();return a6cp_error(21);}
 a6cp_nop_rptr=rptr;a6cp_nop_scratch=scratch;a6cp_nop_mask=mask;a6cp_nop_idle=(unsigned)idle;
 a6cp_report.memwrite_fence=fence;a6cp_report.memwrite_rptr=target;a6cp_report.memwrite_shadow=target;
 a6cp_report.memwrite_bv=p[0x2c008/4];a6cp_report.memwrite_scratch=Ace6MemWriteValue;
 a6cp_report.memwrite_stopped=1;a6cp_report.nop_stopped=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_execution_begin(void)
{
 if(a6cp_report.phase!=3||!a6cp_report.published||a6cp_report.execution_armed||
  __atomic_load_n(&a6cp_closing,__ATOMIC_ACQUIRE)||!a6cp_backing.check(true))return -1;
 a6cp_report.execution_armed=1;
 if(!a6cp_backing.armExecution()){
  (void)a6cp_backing.failedDevice();return a6cp_error(6);
 }return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_execution_stopped(int cp_completed,int bus_halted)
{
 if(a6cp_report.phase!=3||!a6cp_report.execution_armed||a6cp_report.execution_stopped||
  !cp_completed||!bus_halted||(a6cp_report.secure_armed&&!a6cp_report.secure_completed)||
  (a6cp_report.post_armed&&!a6cp_report.post_committed)||(a6cp_report.memwrite_armed&&!a6cp_report.memwrite_stopped))return -1;
 a6cp_report.execution_stopped=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_secure_begin(void)
{
 if(a6cp_report.phase!=3||!a6cp_report.execution_armed||a6cp_report.execution_stopped||a6cp_report.secure_armed||
  __atomic_load_n(&a6cp_closing,__ATOMIC_ACQUIRE))return -1;
 a6cp_report.secure_armed=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_secure_stopped(int exited,int bus_halted)
{
 if(a6cp_report.phase!=3||!a6cp_report.secure_armed||a6cp_report.secure_completed||!exited||!bus_halted)return -1;
 a6cp_report.secure_completed=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_post_begin(int secure_idle)
{
 if(!secure_idle||a6cp_report.phase!=3||!a6cp_report.secure_armed||a6cp_report.execution_stopped||
  a6cp_report.post_armed||__atomic_load_n(&a6cp_closing,__ATOMIC_ACQUIRE))return -1;
 a6cp_report.post_armed=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_post_commit(const void *image,unsigned bytes)
{
 if(!image||bytes!=4096||a6cp_report.phase!=3||!a6cp_report.post_armed||a6cp_report.post_committed||
  a6cp_report.execution_stopped||!a6cp_backing.data().mapping())return -1;
 const auto *want=static_cast<const uint8_t *>(image);
 const auto *p=static_cast<const volatile uint8_t *>(a6cp_backing.data().mapping())+0x30000;
 for(unsigned n=0;n<4096;++n){if(p[n]!=want[n])return a6cp_error(9);a6cp_report.post_checked=n+1;}
 memcpy(a6cp_post_expected,image,4096);a6cp_report.post_hash=a6cp_post_hash(p);a6cp_report.post_committed=1;return 0;
}
/* Unbound preparation API. No production command adapter calls these yet.
 * The eventual owner must retain fresh OOB and ZAP, serialize the transaction
 * and supply real completed-fence/idle/halt observations before retirement. */
extern "C" int hakios_ace6_gpu_cp_memory_memwrite_begin(int post_ready,int resident)
{
 if(!post_ready||!resident||a6cp_report.phase!=3||!a6cp_report.execution_armed||!a6cp_report.secure_armed||
  !a6cp_report.post_committed||a6cp_report.execution_stopped||a6cp_report.memwrite_armed||
  __atomic_load_n(&a6cp_closing,__ATOMIC_ACQUIRE)||!a6cp_backing.armMemWrite())return -1;
 a6cp_report.memwrite_armed=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_coherence_begin(void)
{
 if(a6cp_report.phase!=3||!a6cp_report.memwrite_armed||a6cp_report.execution_stopped||
  a6cp_report.coherence_armed||__atomic_load_n(&a6cp_closing,__ATOMIC_ACQUIRE)||!a6cp_backing.armCoherence())return -1;
 a6cp_report.coherence_armed=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_coherence_retired(int stopped)
{
 if(!stopped||a6cp_report.phase!=3||!a6cp_report.coherence_armed||a6cp_report.coherence_retired)return -1;
 a6cp_report.coherence_retired=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_coherence_stopped(unsigned fence,unsigned rptr,int idle,
 unsigned gx,unsigned client,unsigned arb,int mask_zero)
{
 if(a6cp_report.phase!=3||!a6cp_report.coherence_armed||!a6cp_report.memwrite_armed||
  a6cp_report.memwrite_stopped||a6coh_report.phase!=2||a6coh_read.phase!=3||
  a6coh_report.rounds!=8||a6coh_leaf.phase!=4)return -1;
 if(fence!=10||rptr!=3279||!idle||!mask_zero||gx==UINT32_MAX||client==UINT32_MAX||arb==UINT32_MAX||
  !(gx&1)||!(client&1)||!(arb&2)){(void)a6cp_backing.failedDevice();return a6cp_error(12);}
 const auto *p=static_cast<const volatile uint32_t *>(a6cp_backing.data().mapping());
 a6cp_report.memwrite_fence=p[0x2c004/4];a6cp_report.memwrite_scratch=p[0x34000/4];
 a6cp_report.memwrite_shadow=p[0x2c000/4];a6cp_report.memwrite_bv=p[0x2c008/4];a6cp_report.memwrite_rptr=rptr;
 if(a6cp_report.memwrite_fence!=10||a6cp_report.memwrite_scratch!=Ace6MemWriteValue||
  a6cp_report.memwrite_shadow!=3279||a6cp_report.memwrite_bv>=8192){
  (void)a6cp_backing.failedDevice();return a6cp_error(13);
 }
 a6cp_report.memwrite_stopped=1;return 0;
}
extern "C" int hakios_ace6_gpu_cp_memory_memwrite_stopped(unsigned retired_fence,unsigned rptr,int idle,
 unsigned gx,unsigned client,unsigned arb,int mask_zero)
{
 if(a6cp_report.phase!=3||!a6cp_report.memwrite_armed||a6cp_report.memwrite_stopped)return -1;
 if(retired_fence!=1||rptr!=23||!idle||gx==UINT32_MAX||client==UINT32_MAX||arb==UINT32_MAX||
  !(gx&1)||!(client&1)||!(arb&2)||!mask_zero){(void)a6cp_backing.failedDevice();return a6cp_error(10);}
 const auto *p=static_cast<const volatile uint32_t *>(a6cp_backing.data().mapping());
 a6cp_report.memwrite_fence=p[0x2c004/4];a6cp_report.memwrite_scratch=p[0x34000/4];
 a6cp_report.memwrite_shadow=p[0x2c000/4];a6cp_report.memwrite_bv=p[0x2c008/4];a6cp_report.memwrite_rptr=rptr;
 if(a6cp_report.memwrite_fence!=1||a6cp_report.memwrite_scratch!=Ace6MemWriteValue||
  a6cp_report.memwrite_shadow!=23||a6cp_report.memwrite_bv>=8192){(void)a6cp_backing.failedDevice();return a6cp_error(11);}
 a6cp_report.memwrite_stopped=1;return 0;
}
