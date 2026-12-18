#define NATIVE_ADRENO_XNU16K 1
#define HAKIOS_ACE6_GPU_NATIVE_VM 1
#define HAKIOS_ACE6_GPU_NATIVE_CLIENT 1
/* Input: hakios/devices/ace6/gpu/XnuNativeClientIokit.cpp.inc */
/* SPDX-License-Identifier: MIT */
/* Input: hakios/devices/ace6/gpu/NativeClientIokit.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_CLIENT_IOKIT_H
#define ACE6_NATIVE_CLIENT_IOKIT_H
/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoVm.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_VM_H
#define NATIVE_ADRENO_VM_H
/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoSmmuContext.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_SMMU_CONTEXT_H
#define NATIVE_ADRENO_SMMU_CONTEXT_H
/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoSmmuMemory.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_SMMU_MEMORY_H
#define NATIVE_ADRENO_SMMU_MEMORY_H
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

/* Input: references/UniXNU-A830-kitset/kits/ArmSmmu4K/ArmSmmu4KLive.h */
/* SPDX-License-Identifier: MIT */
#ifndef ARM_SMMU_4K_LIVE_H
#define ARM_SMMU_4K_LIVE_H
/* Input: references/UniXNU-A830-kitset/kits/ArmSmmu4K/ArmSmmu4KProgram.h */
/* SPDX-License-Identifier: MIT */
#ifndef ARM_SMMU_4K_PROGRAM_H
#define ARM_SMMU_4K_PROGRAM_H
/* Input: references/UniXNU-A830-kitset/kits/ArmSmmu4K/ArmSmmu4KContext.h */
/* SPDX-License-Identifier: MIT */
#ifndef ARM_SMMU_4K_CONTEXT_H
#define ARM_SMMU_4K_CONTEXT_H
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

#ifdef __cplusplus
extern "C" {
#endif
/* Byte offsets are relative to one real, owned SMMUv2 MMIO mapping. All I/O
 * callbacks return 0 on success. read/write64 must perform actual aligned
 * 64-bit TTBR accesses; barrier orders table visibility and device writes.
 * A barrier is NOT cache cleaning. No callback may silently fake success. */
typedef struct {
    void *cookie;
    size_t register_bytes;
    int (*read32)(void *,size_t,uint32_t *);
    int (*read64)(void *,size_t,uint64_t *);
    int (*write32)(void *,size_t,uint32_t);
    int (*write64)(void *,size_t,uint64_t);
    int (*barrier)(void *);
} ArmSmmu4KIo;
typedef struct {
    uint64_t context_offset;
    uint32_t id0,id1,id2,phase,writes,poll_reads,fault_status;
    uint32_t readback_valid,enabled,disabled_verified,tlb_synchronized,must_retain_tables;
    ArmSmmu4KContextImage readback;
} ArmSmmu4KProgramResult;

/* REAL register programming primitive, not a device-discovery/ownership layer.
 * Caller MUST hold an exclusive bank/ASID/stream lease, keep the device powered
 * and clocked, quiesce/fault its streams, install its fault interrupt handler,
 * establish platform ACTLR/security requirements, and clean/publish real owned
 * native4K tables before calling. Every argument/result must be disjoint.
 * Reads actual ID0/ID1/ID2 through I/O and overrides config's supplied IDs.
 * Refuses enabled banks before any write. Enables SCTLR only after register
 * readback and bounded ASID invalidation/synchronization. No global reset,
 * stream reassignment or other bank is touched. On failure attempts disable
 * and sync; must_retain_tables stays set unless both are confirmed. Success
 * also retains table ownership while the installed context is active.
 * This does not walk tables or establish actual GPU execution/correctness. */
ArmSmmu4KStatus ArmSmmu4KProgramDisabledContext(const ArmSmmu4KIo *,unsigned bank,
    const ArmSmmu4KContextConfig *,unsigned poll_budget,ArmSmmu4KProgramResult *);
/* Read-only observation of actual IDs and all owned context registers. Requires
 * exact enabled native4K image and no pending context fault. Does not walk the
 * physical tables or establish ownership. Readback is a momentary observation;
 * callers retain resources, quiescence/exclusive lease and fault handling. */
ArmSmmu4KStatus ArmSmmu4KObserveOwnedContext(const ArmSmmu4KIo *,unsigned bank,
    const ArmSmmu4KContextConfig *,ArmSmmu4KProgramResult *);
/* Publish already cleaned descriptor changes with a real ASID invalidation
 * and bounded context TLBSYNC. Observe the complete enabled native4K image and
 * faults before and after. Caller exclusively owns this bank/ASID, serializes
 * all page-table updates and keeps every master quiesced. A barrier is not a
 * cache clean. No SCTLR/TTBR/stream writes or recovery/reset are performed.
 * Any failure retains all mappings/resources; success is not a GPU fence. */
ArmSmmu4KStatus ArmSmmu4KSynchronizeOwnedContext(const ArmSmmu4KIo *,unsigned bank,
    const ArmSmmu4KContextConfig *,unsigned poll_budget,ArmSmmu4KProgramResult *);
/* TLBIASID (or, with all set, TLBIALL) and the bounded TLBSYNC of the context bank at context_offset alone: no image or fault
 * observation. For a caller that observed this owned bank's image at that offset already and keeps it owned (the live updater
 * between its whole-verification updates). */
ArmSmmu4KStatus ArmSmmu4KSyncContextTlb(const ArmSmmu4KIo *,uint64_t context_offset,unsigned asid,unsigned all,
    unsigned poll_budget,ArmSmmu4KProgramResult *);
/* As ArmSmmu4KSyncContextTlb, but TLBIVAL of every page of the given ranges (4K aligned, at most ArmSmmu4KTlbPageLimit pages) for the ASID
 * instead of TLBIASID, then the bounded TLBSYNC: an unmap drops the translations it removed and keeps every other cached one, as
 * Linux's io-pgtable unmap does (TLBIASID on each unmap emptied the GPU's whole TLB). For leaf changes only. */
enum {ArmSmmu4KTlbPageLimit=512};
ArmSmmu4KStatus ArmSmmu4KSyncContextTlbPages(const ArmSmmu4KIo *,uint64_t context_offset,unsigned asid,
    const ArmSmmu4KRange *ranges,size_t count,unsigned poll_budget,ArmSmmu4KProgramResult *);
/* As ArmSmmu4KSynchronizeOwnedContext, but with TLBIALL for the bank instead of TLBIASID: every cached translation of the bank goes,
 * whatever ASID it was tagged with. */
ArmSmmu4KStatus ArmSmmu4KInvalidateAllOwnedContext(const ArmSmmu4KIo *,unsigned bank,
    const ArmSmmu4KContextConfig *,unsigned poll_budget,ArmSmmu4KProgramResult *);
/* Disable only if actual stage/format/roots/ASID/attributes still match the
 * expected owned context. Retain bank, mappings and tables on any uncertainty.
 * Does not release the caller's lease or power/stream/interrupt resources. */
ArmSmmu4KStatus ArmSmmu4KDisableOwnedContext(const ArmSmmu4KIo *,unsigned bank,
    const ArmSmmu4KContextConfig *,unsigned poll_budget,ArmSmmu4KProgramResult *);
#ifdef __cplusplus
}
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    ArmSmmu4KConfig config;
    uint64_t iova,bytes;              /* Bounded native VA aperture, no conversion. */
    unsigned upper_region;
    volatile uint64_t *mapping;       /* Real writable CPU mapping of owned pool. */
    size_t capacity_pages;
    /* Optional caller-owned scratch for the physical-alias checks (one entry per range of the smaller compared side), used by one
     * call at a time; absent or too small, those checks compare pairwise. Never read as state. */
    uint32_t *alias_scratch;
    size_t alias_scratch_entries;
} ArmSmmu4KLiveArena;
typedef struct {
    ArmSmmu4KResult tables;
    uint64_t generation;
    unsigned prepared,poisoned;
    /* The context bank's register offset the last whole-verification update observed its image at; 0 before the first. */
    uint64_t context_offset;
} ArmSmmu4KLiveState;
typedef struct {
    void *cookie;
    /* Clean/publish the actual mapped table page for device walks. Required
     * even for coherent walks (where the platform may use ordering alone).
     * Return zero only after visibility is established. No fake success. */
    int (*publish_table_page)(void *,volatile uint64_t *,size_t bytes);
} ArmSmmu4KLiveVisibility;
typedef struct {
    const ArmSmmu4KLiveArena *arena;
    ArmSmmu4KLiveState *state;
    const ArmSmmu4KRange *ranges;
    size_t count;
} ArmSmmu4KLiveRegion;
typedef struct {
    size_t descriptor_reads,descriptor_writes,published_pages;
    unsigned complete,translation_removed,must_retain_resources;
    unsigned whole_verification;   /* this update proved the whole region (a region's first) */
    ArmSmmu4KProgramResult synchronization;
} ArmSmmu4KLiveResult;
/* Prepare an INACTIVE empty native4K arena. Preallocate only real intermediate
 * table pages; all leaf slots remain invalid. No MMIO, TLB, allocator or cache
 * operations. The explicit leaf budget bounds aperture size and traversal.
 * state must be zero initialized and never reset while a context can access
 * the pool. Capacity errors do not write tables. Caller must publish all used
 * pages before enabling a context with &state->tables. This is not activation.
 * The pool uses a fixed owned topology; no shadow/rebuilt translation exists. */
ArmSmmu4KStatus ArmSmmu4KLivePrepare(const ArmSmmu4KLiveArena *,ArmSmmu4KLiveState *);
/* Read-only exact graph check, including reserved empty intermediate tables.
 * Use before context activation and while masters are quiesced. This neither
 * observes a context/streams nor clears poison or authorizes resource release. */
ArmSmmu4KStatus ArmSmmu4KLiveAudit(const ArmSmmu4KLiveArena *,const ArmSmmu4KLiveState *,
    const ArmSmmu4KRange *ranges,size_t count,ArmSmmu4KLiveResult *);
/* Incrementally map (map=1) an entirely invalid range, or unmap (map=0) an
 * exactly matching mapped range. Replacement requires unmap then map; valid
 * descriptors are never overwritten with different valid descriptors.
 * before describes ALL currently mapped resources, sorted by native IOVA.
 * Exact physical graph checks precede/follow changes to the actual pool.
 * No copies/reference table graphs, block mappings or table retirement.
 *
 * Requires a SINGLE enabled region rooted in this arena, an exclusive powered
 * bank/ASID/stream lease, installed fault handling, and ALL masters quiesced
 * until successful completion. Caller establishes/retains actual CPU->PA
 * ownership, attributes, object references, data-cache ordering and queue
 * serialization. Metadata, arrays, state/results and table storage are disjoint
 * and immutable during each call except the explicit outputs/table writes.
 * These conditions are platform responsibilities, not caller boolean proofs.
 * On any uncertain context/table/cache/TLB failure the state is poisoned and
 * all old/new resources and tables must remain owned until an independently
 * verified quiesce/fault/disable/reset. No automatic rollback/replay occurs.
 * Successful unmap removes translation only; it does not generate a GPU fence
 * or establish completion of previous DMA. No hardware ownership is inferred
 * from declared addresses. The software tests are not hardware qualification. */
ArmSmmu4KStatus ArmSmmu4KLiveUpdate(const ArmSmmu4KLiveArena *,ArmSmmu4KLiveState *,
    const ArmSmmu4KIo *,unsigned bank,const ArmSmmu4KContextConfig *,
    const ArmSmmu4KLiveVisibility *,const ArmSmmu4KRange *before,size_t count,
    const ArmSmmu4KRange *change,unsigned map,unsigned poll_budget,ArmSmmu4KLiveResult *);
/* Full enabled-context variant: supply exactly its enabled lower/upper regions.
 * Both actual pool graphs are audited; cross-pool resource access, pool CPU/PA
 * aliases and inconsistent cross-region physical aliases refuse before writes.
 * Context roots/configs must match the actual supplied arena/state pairs.
 * AuditContext is read-only and does not observe hardware or release anything.
 * UpdateContext edits only the selected region, publishes its changed pages,
 * synchronizes the actual shared ASID and rechecks BOTH graphs. Any uncertainty
 * poisons both states and retains all resources. All ownership/quiescence/cache
 * preconditions of LiveUpdate apply to the entire context. No context switch,
 * TTBR change, copied/converted/shadow mapping or GPU fence is implemented. */
ArmSmmu4KStatus ArmSmmu4KLiveAuditContext(const ArmSmmu4KContextConfig *,
    const ArmSmmu4KLiveRegion *lower,const ArmSmmu4KLiveRegion *upper,ArmSmmu4KLiveResult *);
ArmSmmu4KStatus ArmSmmu4KLiveUpdateContext(const ArmSmmu4KIo *,unsigned bank,
    const ArmSmmu4KContextConfig *,const ArmSmmu4KLiveRegion *lower,
    const ArmSmmu4KLiveRegion *upper,unsigned change_upper,
    const ArmSmmu4KLiveVisibility *,const ArmSmmu4KRange *change,unsigned map,
    unsigned poll_budget,ArmSmmu4KLiveResult *);
/* UpdateContext for several ranges of one region in one transaction: changes are
 * sorted by native IOVA and disjoint; map wants each entirely invalid, unmap
 * each exactly mapped. Every check of UpdateContext covers all of them before
 * the first store; their leaf pages are published once, the ASID synchronized
 * once and both graphs rechecked once. A buffer of scattered physical pages is
 * one change per page, so its mapping costs one transaction, not one per page.
 * The changes may lie inside the target region's ranges (an unmap). */
ArmSmmu4KStatus ArmSmmu4KLiveUpdateContextBatch(const ArmSmmu4KIo *,unsigned bank,
    const ArmSmmu4KContextConfig *,const ArmSmmu4KLiveRegion *lower,
    const ArmSmmu4KLiveRegion *upper,unsigned change_upper,
    const ArmSmmu4KLiveVisibility *,const ArmSmmu4KRange *changes,size_t change_count,
    unsigned map,unsigned poll_budget,ArmSmmu4KLiveResult *);
/* UpdateContextBatch for a map whose physical pages the caller owns exclusively: no other range of either region can name them, so
 * the changes are not checked for cache-attribute aliases against the existing ranges (they still are against each other). Every
 * other check stays. Those alias passes walked every existing range per class on each map (i568: 52609 ranges, 0.4 ms a map). */
ArmSmmu4KStatus ArmSmmu4KLiveMapContextBatchExclusive(const ArmSmmu4KIo *,unsigned bank,
    const ArmSmmu4KContextConfig *,const ArmSmmu4KLiveRegion *lower,
    const ArmSmmu4KLiveRegion *upper,unsigned change_upper,
    const ArmSmmu4KLiveVisibility *,const ArmSmmu4KRange *changes,size_t change_count,
    unsigned poll_budget,ArmSmmu4KLiveResult *);
#ifdef __cplusplus
}
#endif
#endif

/* Bind the actual contiguous raw-PA backing allocation to an INACTIVE native
 * arena, publish its used table pages and take a device-lifetime reference.
 * Caller retains memory/arena/state/visibility under an exclusive resource
 * gate; all outputs and the backing pool are disjoint. State starts zeroed.
 * Never invoke on an active or foreign table pool. This does not program a
 * context, route streams, allocate MMIO/IRQs or establish power/security.
 * On success the memory reference remains held until real masters are stopped,
 * streams faulted, context disabled and native TLB synchronization completes.
 * On prepare/publication failure no context has been exposed; caller retains
 * allocation and poisoned state and handles cleanup. No automatic replay.
 * The table walk of the A830 SMMU is coherent (IDR0.CTTW, DT dma-coherent, inner write-back walk attributes): the pages are
 * still cleaned to PoC here and on every change until the S8 self-test V4 proved it (ARCHITECTURE 4.6.1, 4.14.2). */
IOReturn NativeAdrenoPrepareSmmuMemory(NativeAdrenoMemory *,unsigned input_bits,
    unsigned output_bits,uint64_t iova,uint64_t bytes,unsigned upper_region,
    size_t leaf_budget,ArmSmmu4KLiveArena *,ArmSmmu4KLiveState *,ArmSmmu4KLiveVisibility *);
/* Bind only the native PoC publisher to an already retained contiguous table
 * allocation. No caller-supplied success callback or page-table copy. */
IOReturn NativeAdrenoBindSmmuVisibility(NativeAdrenoMemory *,ArmSmmu4KLiveVisibility *);
/* M10: the same binding for a proved coherent table walk: a changed page takes only dsb ishst (NativeAdrenoStoreBarrier), the
 * page's bounds are checked as for the PoC publisher. */
IOReturn NativeAdrenoBindSmmuVisibilityCoherent(NativeAdrenoMemory *,ArmSmmu4KLiveVisibility *);
/* One zeroed 4 KiB table page that translates nothing (the TTBR1 guard of CB0, ARCHITECTURE 4.5.4 step 9): allocated physically
 * below 2^output_bits, cleaned to PoC, held for the device for the context's life. */
IOReturn NativeAdrenoPrepareGuardTable(NativeAdrenoMemory *,unsigned output_bits);
#endif

/* Input: references/UniXNU-A830-kitset/kits/ArmSmmu4K/ArmSmmu4KStreams.h */
/* SPDX-License-Identifier: MIT */
#ifndef ARM_SMMU_4K_STREAMS_H
#define ARM_SMMU_4K_STREAMS_H
/* Already included: ArmSmmu4KProgram.h */
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {unsigned slot;uint16_t sid;} ArmSmmu4KStream;
typedef struct {
    unsigned attempted,attached,poisoned,count,bank;
    uint32_t id0,scr0;
    ArmSmmu4KStream streams[8];
} ArmSmmu4KStreamState;
typedef struct {
    unsigned phase,reads,writes,streams_verified,streams_faulted,must_retain_resources;
    uint32_t id0,scr0,global_fault;
    ArmSmmu4KProgramResult context;
} ArmSmmu4KStreamResult;
/* Read-only preflight of global fault policy, target faulting slots and all
 * conflicting live routes, including unrelated SIDs using the selected bank.
 * Intended before programming a disabled context under the same global lease. */
ArmSmmu4KStatus ArmSmmu4KCheckFaultedStreams(const ArmSmmu4KIo *,const ArmSmmu4KStream *,
    unsigned count,unsigned bank,ArmSmmu4KStreamResult *);
/* Native SMMUv2 exact stream matching (SMS), both legacy and EXIDS layouts.
 * Caller owns the listed slots, bank/ASID, mappings and a global configuration
 * lock. All client masters MUST remain quiesced until successful attachment.
 * Requires live powered MMIO and installed context/global fault handlers,
 * active native4K context/tables with verified physical ownership/coherence,
 * and global fault-on-unmatched (no bypass). Global setup/quirks and context
 * creation belong to the platform; no global reset or mask probing occurs.
 * All target S2CRs must already fault; valid target SMRs must be exact matches.
 * Every other active SMR is checked for overlapping requested SIDs. No masked
 * attachment, bypass, privilege override, implicit slot selection or context
 * reassignment is supported. Reads actual ID0 and enabled context registers.
 * Inputs/state/result must be disjoint; state is zero-initialized and remains
 * exclusively owned. Configuration/tables remain immutable while attached.
 * Writes S2CR before publishing SMR; EXIDS keeps EXIDVALID clear until the
 * exact SMR has been read back. Success rereads actual context/stream state.
 * Any failure after a mutation attempt faults only the leased touched slots,
 * poisons state and forbids replay. Resources are retained on EVERY outcome.
 * Successful software I/O fixtures are not proof of active hardware tables. */
ArmSmmu4KStatus ArmSmmu4KAttachStreams(const ArmSmmu4KIo *,ArmSmmu4KStreamState *,
    const ArmSmmu4KStream *,unsigned count,unsigned bank,const ArmSmmu4KContextConfig *,ArmSmmu4KStreamResult *);
/* Read-only, checks all routes/conflicts/global fault policy and complete
 * enabled native4K context image. No fault clear or recovery is synthesized. */
ArmSmmu4KStatus ArmSmmu4KObserveStreams(const ArmSmmu4KIo *,const ArmSmmu4KStreamState *,
    const ArmSmmu4KContextConfig *,ArmSmmu4KStreamResult *);
/* Read-only, the global fault policy, the complete enabled native4K context
 * image and the exact owned routes, without the scan of every other slot for
 * conflicting routes: a fixed read count however many slots the SMMU has. A
 * route another agent added later is only seen by ArmSmmu4KObserveStreams,
 * which a caller observing this way must still run at a bounded interval. */
ArmSmmu4KStatus ArmSmmu4KObserveOwnedStreams(const ArmSmmu4KIo *,const ArmSmmu4KStreamState *,
    const ArmSmmu4KContextConfig *,ArmSmmu4KStreamResult *);
/* Require exact owned active routes before changing them to FAULT. SMRs stay
 * valid, so those SIDs remain blocked. Does not drain transactions/TLBs, stop
 * devices, disable context, release ownership or authorize freeing tables.
 * Failure poisons state; external real reset/recovery is required. */
ArmSmmu4KStatus ArmSmmu4KFaultStreams(const ArmSmmu4KIo *,ArmSmmu4KStreamState *,ArmSmmu4KStreamResult *);
#ifdef __cplusplus
}
#endif
#endif


/* The board's SMMU register programmer, injected into a context (ARCHITECTURE 2.2): the context keeps the qualified table pool
 * preparation of the kit (ArmSmmu4KLivePrepare through NativeAdrenoPrepareSmmuMemory) and the kit's image encoder, and asks the
 * programmer to put that image into a context bank and to route streams to it under the board's own rules. On the 13T this is
 * A830Smmu (ARCHITECTURE 4.5.4-4.5.7): FAULT-first stream claims, the tolerance rules of a hypervisor-emulated global space, a
 * TTBR1 guard table, record-only fault status. It never calls ArmSmmu4KProgramDisabledContext or ArmSmmu4KAttachStreams, whose
 * exact-value preconditions (S2CR 0x00020000, sGFSR 0, exact ACTLR) the hardware does not meet.
 * Every callback returns kIOReturnSuccess or the step's error; a failed callback leaves its resources retained. */
struct NativeAdrenoSmmuProgramReport {
    ArmSmmu4KContextImage want;      /* what the programmer wrote (the kit's image with the board's TTBR1/TCR changes) */
    ArmSmmu4KContextImage got;       /* the readback after the enable (ARCHITECTURE 4.5.4 step 14) */
    uint32_t actlr;                  /* written, and as read back (record only) */
    uint32_t actlr_read;
    uint32_t fsr;                    /* FSR after the enable (record only, step 16) */
    uint32_t mismatch;               /* fields beyond the tolerance rules: bit 0 CBAR, 1 CBA2R, 2 TCR, 3 TCR2, 4 MAIR0, 5 MAIR1,
                                        6 TTBR0, 7 TTBR1, 8 SCTLR */
    uint32_t step;                   /* last step started (ARCHITECTURE 8.3 numbering of the programmer) */
    uint32_t writes;                 /* register writes issued */
    uint64_t context_offset;         /* the bank's byte offset in the SMMU window */
};
struct NativeAdrenoSmmuProgrammer {
    void *cookie;
    /* The I/O the context's VM gives the kit's table transactions: only TLB maintenance of this bank goes through it after the
     * VM's attach (TLBIVA* as one 64-bit store, TLBIASID/TLBIALL/TLBSYNC as 32-bit stores, TLBSTATUS polled under the board's
     * time budget), plus the read-only fault registers of NativeAdrenoVm::faultState. */
    const ArmSmmu4KIo *io;
    uint32_t id0,id1,id2;            /* the SMMU's IDR0/IDR1/IDR2 as read by the programmer, for the kit's encoder */
    /* ARCHITECTURE 4.5.4 steps 1-2: the stream's S2CR to FAULT, then its exact SMR. */
    IOReturn (*claim)(void *cookie,unsigned bank,const ArmSmmu4KStream *stream);
    /* Steps 3-14: program and enable bank from image (TTBR1 replaced by ttbr1: 0, or ASID<<48 | a zeroed guard table, which
     * also sets the TTBR1 walk fields with EPD1 kept set). report is filled on every outcome. */
    IOReturn (*program)(void *cookie,unsigned bank,const ArmSmmu4KContextImage *image,uint64_t ttbr1,
                        NativeAdrenoSmmuProgramReport *report);
    /* Steps 15-16: the claimed stream's S2CR to translate to bank. */
    IOReturn (*route)(void *cookie,unsigned bank,const ArmSmmu4KStream *stream);
    /* Read-only: every stream routes to bank, the bank is enabled with this programmer's image (tolerance rules applied). */
    IOReturn (*verify)(void *cookie,unsigned bank,const ArmSmmu4KStream *streams,size_t count);
    /* The streams' S2CR back to FAULT, their SMRs kept valid so the SIDs stay blocked (ARCHITECTURE 4.5.7). */
    IOReturn (*fault)(void *cookie,unsigned bank,const ArmSmmu4KStream *streams,size_t count);
    /* SCTLR = 0, TLBIALL and TLBSYNC; only after fault. Tables may be freed only when this succeeded. */
    IOReturn (*disable)(void *cookie,unsigned bank);
    /* true: the VM follows every successful map with one invalidation of the bank's ASID and its TLBSYNC through io
     * (ArmSmmu4KSyncContextTlb, all = 0). A830Smmu sets it in the annibale profile, whose table I/O sends that as TLBIASID +
     * TLBSYNC = 1: the K90 port invalidated after a map too (kernel-sequences 7.5, section 14 row 12). false: a map issues
     * no TLB maintenance (ARCHITECTURE 4.6.4: an SMMU caches no invalid translation and the tables above the leaves are
     * fixed). */
    bool sync_after_map;
};
/* What a NativeAdrenoVm needs to update the tables of a programmed, routed context (NativeAdrenoSmmuContext::binding). */
struct NativeAdrenoSmmuBinding {
    const NativeAdrenoSmmuProgrammer *programmer;
    ArmSmmu4KContextConfig *context;   /* the kit configuration the regions were prepared with */
    unsigned bank;
    uint64_t context_offset;           /* from the programmer's report */
    const ArmSmmu4KStream *streams;    /* every stream routed to the bank */
    size_t stream_count;
};

/* One single-region GPU SMMU context (lower/TTBR0, as the GMU's 0..2 GiB space or the GPU's 0..4 GiB space, or upper/TTBR1),
 * composed from the qualified kits and an injected programmer: prepare an inactive native4K table pool, claim the streams and
 * program the bank through the programmer, then route the streams. Every step is separate and can only run in order; a failure
 * leaves the earlier state retained and marks this object unusable for further programming. The bank number, ASID and stream
 * slots are required inputs and are never guessed. No power, clock, reset or global SMMU setup is performed here. */
class NativeAdrenoSmmuContext final {
    NativeAdrenoMemory *tables_=nullptr;
    ArmSmmu4KLiveArena arena_{};
    ArmSmmu4KLiveState state_{};
    ArmSmmu4KLiveVisibility visibility_{};
    ArmSmmu4KContextConfig config_{};
    NativeAdrenoSmmuProgrammer programmer_{};
    NativeAdrenoSmmuProgramReport report_{};
    ArmSmmu4KStream streams_[8]{};
    size_t stream_count_=0,routed_=0;
    uint64_t upper_guard_=0;
    unsigned bank_=0,poll_budget_=0;
    bool prepared_=false,programmed_=false,attached_=false,poisoned_=false,disabled_=false;
public:
    NativeAdrenoSmmuContext()=default;
    ~NativeAdrenoSmmuContext()=default;
    NativeAdrenoSmmuContext(const NativeAdrenoSmmuContext &)=delete;
    NativeAdrenoSmmuContext &operator=(const NativeAdrenoSmmuContext &)=delete;
    /* A 16 GiB lower aperture (the GPU's by default, ARCHITECTURE 4.6.1) is 4194304 leaves, the 4 GiB one (pagani-gpu-va=4) 1048576;
     * the GMU's 2 GiB is 524288. */
    enum : size_t {MaxLeaves=size_t(1)<<22};
    enum : size_t {MaxStreams=8};
    /* iova/bytes describe the aperture in the chosen region; the pool must be contiguous.
     * output_bits: the context's output size, at most the SMMU's ID2.OAS (Linux uses OAS for stage 1). input_bits: the context's
     * input size (32..48, at most ID2.UBS, the stage-1 input bound the kit checks; T0SZ = 64 - input_bits), the aperture lies
     * below 2^input_bits. */
    IOReturn prepare(NativeAdrenoMemory *tables,unsigned upper,uint64_t iova,size_t bytes,
        size_t leaf_budget,unsigned bank,unsigned asid,unsigned poll_budget,unsigned output_bits=40,unsigned input_bits=32);
    /* The TTBR1 guard of a lower context (CB0, ARCHITECTURE 4.5.4 step 9): the physical address of one zeroed, published,
     * 4 KiB-aligned table page below 2^output_bits. Only after prepare and before program; 0 keeps TTBR1 = 0 (CB2). */
    IOReturn setUpperGuard(uint64_t physical);
    /* Claims each stream (steps 1-2), then programs and enables the bank (steps 3-14) through programmer. */
    IOReturn program(const NativeAdrenoSmmuProgrammer *programmer,const ArmSmmu4KStream *streams,size_t count);
    /* Routes the claimed streams to the enabled bank (steps 15-16). */
    IOReturn attach();
    /* One more stream on the enabled, attached bank: claim then route (the LPAC stream, ARCHITECTURE 4.5.5). */
    IOReturn addStream(const ArmSmmu4KStream &stream);
    /* Read-only observation of the owned routes and enabled context through the programmer. */
    IOReturn observe() const;
    /* Only after attach: the streams FAULT (SMRs kept), then the bank is disabled with a TLB invalidation and sync. The tables
     * stay owned by the caller until this succeeded. */
    IOReturn disable();
    bool prepared() const {return prepared_;}
    bool programmed() const {return programmed_;}
    bool attached() const {return attached_;}
    bool poisoned() const {return poisoned_;}
    unsigned bank() const {return bank_;}
    unsigned asid() const {return config_.asid;}
    const ArmSmmu4KContextConfig *configuration() const {return &config_;}
    const ArmSmmu4KLiveArena *arena() const {return &arena_;}
    /* Handles for a NativeAdrenoVm that will map buffers through this bank. */
    ArmSmmu4KLiveArena *arenaHandle() {return &arena_;}
    /* Scratch the kit's physical-alias checks sort in (ArmSmmu4KLiveArena::alias_scratch), owned by the caller for this context's
     * lifetime; without it those checks compare pairwise. Only after prepare. */
    void setAliasScratch(uint32_t *entries,size_t count) {arena_.alias_scratch=entries;arena_.alias_scratch_entries=entries?count:0;}
    ArmSmmu4KLiveState *stateHandle() {return &state_;}
    ArmSmmu4KContextConfig *configHandle() {return &config_;}
    /* Only after attach: the VM binding (programmer, kit configuration, bank, its register offset, the routed streams). */
    NativeAdrenoSmmuBinding binding();
    /* The programmer's report of the last program step (zero before it ran). */
    const NativeAdrenoSmmuProgramReport *programReport() const {return &report_;}
    const ArmSmmu4KStream *streams() const {return streams_;}
    size_t streamCount() const {return stream_count_;}
    uint64_t upperGuard() const {return upper_guard_;}
};
#endif

/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoHandleIndex.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_HANDLE_INDEX_H
#define NATIVE_ADRENO_HANDLE_INDEX_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <IOKit/IOLib.h>
/* Handle -> slot of a fixed table whose handles are never 0: open addressing over twice the slots with linear probing, deletion by
 * backward shift (no tombstones), so a lookup is a few probes instead of a walk over every slot. i567: the submit path looked each IB's
 * handle up three times by walking a 4096-entry table, and the table had to grow to 16384 entries. */
template<size_t Slots> class NativeAdrenoHandleIndex {
    static_assert(Slots && !(Slots&(Slots-1)) && Slots<=(size_t(1)<<23),"a power of two the 24-bit hash covers twice");
    struct Cell {uint64_t key;uint32_t value;};
    Cell *cells_=nullptr;
    /* Twice the slots of the last allocate() (Slots is only the bound): a connection of a small Metal client indexes 4096 objects in
     * 128 KiB, not the render server's 16384 in 512 KiB (2026-10-30, 32 connection slots). */
    size_t size_=0,mask_=0;
    size_t home(uint64_t key) const {return (size_t)((key*UINT64_C(0x9e3779b97f4a7c15))>>40)&mask_;}
public:
    /* slots: a power of two up to Slots, the most keys present at a time. */
    bool allocate(size_t slots=Slots)
    {
        if(!slots || slots>Slots || (slots&(slots-1)))return false;
        if(cells_ && size_!=slots*2)release();
        if(!cells_) {
            cells_=IONewData(Cell,slots*2);
            if(!cells_)return false;
            size_=slots*2;mask_=size_-1;
        }
        memset(cells_,0,sizeof(Cell)*size_);
        return true;
    }
    void release() {if(cells_)IODeleteData(cells_,Cell,size_);cells_=nullptr;size_=mask_=0;}
    /* The slots of the last allocate() (0 while released). */
    size_t capacity() const {return size_/2;}
    /* UINT32_MAX: not present. */
    uint32_t find(uint64_t key) const
    {
        if(!cells_ || !key)return UINT32_MAX;
        for(size_t i=home(key),n=0;n<size_;i=(i+1)&mask_,++n) {
            if(!cells_[i].key)return UINT32_MAX;
            if(cells_[i].key==key)return cells_[i].value;
        }
        return UINT32_MAX;
    }
    /* At most capacity() keys are ever present, so a free cell always exists. */
    void insert(uint64_t key,uint32_t value)
    {
        if(!cells_ || !key)return;
        size_t i=home(key);
        while(cells_[i].key && cells_[i].key!=key)i=(i+1)&mask_;
        cells_[i]={key,value};
    }
    void erase(uint64_t key)
    {
        if(!cells_ || !key)return;
        size_t i=home(key);
        for(size_t n=0;;i=(i+1)&mask_,++n) {
            if(n==size_ || !cells_[i].key)return;
            if(cells_[i].key==key)break;
        }
        /* Pull back each later cell of the run whose home is not cyclically inside (i, j]. */
        for(size_t j=i;;) {
            j=(j+1)&mask_;
            if(!cells_[j].key)break;
            const size_t k=home(cells_[j].key);
            if(i<=j?(i<k && k<=j):(i<k || k<=j))continue;
            cells_[i]=cells_[j];i=j;
        }
        cells_[i]={0,0};
    }
};
/* M10 (ARCHITECTURE 6.5 step 2): user-client handle slots recycled first in, first out and quarantined. A freed slot is handed out
 * again only after at least Quarantine further allocations, so a handle a client thread still holds in a sparse array it has not
 * cleared yet cannot name a new buffer soon after (the Turnip darwin_bo_finish race of 6.5). The handle encodes slot + 1 in the
 * low 32 bits (Turnip indexes its sparse array with them) and the slot's generation in the high 32 bits. Slots never used before
 * come first, in order. Serialized by the owner's lock. */
template<size_t Slots,size_t Quarantine=4096> class NativeAdrenoHandleSlots {
    static_assert(Slots && Slots<UINT32_MAX,"slot numbers fit 32 bits");
    struct Free {uint32_t slot;uint64_t freed_at;};
    Free *queue_=nullptr;              /* ring of free slots, oldest first */
    uint32_t *generation_=nullptr;
    size_t head_=0,count_=0;
    uint64_t allocations_=0;
public:
    bool allocate()
    {
        if(!queue_)queue_=IONewData(Free,Slots);
        if(!generation_)generation_=IONewData(uint32_t,Slots);
        if(!queue_ || !generation_) {release();return false;}
        for(size_t i=0;i<Slots;++i) {queue_[i]={uint32_t(i),0};generation_[i]=0;}
        head_=0;count_=Slots;allocations_=Quarantine;   /* never-used slots are past any quarantine */
        return true;
    }
    void release()
    {
        if(queue_)IODeleteData(queue_,Free,Slots);
        if(generation_)IODeleteData(generation_,uint32_t,Slots);
        queue_=nullptr;generation_=nullptr;head_=count_=0;
    }
    /* The oldest free slot past its quarantine, or UINT32_MAX (none free, or the oldest freed too recently). */
    uint32_t take()
    {
        if(!queue_ || !count_)return UINT32_MAX;
        const Free &front=queue_[head_];
        if(allocations_-front.freed_at<Quarantine)return UINT32_MAX;
        const uint32_t slot=front.slot;
        head_=(head_+1)%Slots;--count_;++allocations_;
        return slot;
    }
    /* Back to the queue; its next handle has the next generation. */
    bool give(uint32_t slot)
    {
        if(!queue_ || slot>=Slots || count_>=Slots)return false;
        ++generation_[slot];
        queue_[(head_+count_)%Slots]={slot,allocations_};++count_;
        return true;
    }
    uint64_t handleFor(uint32_t slot) const {return slot<Slots && generation_?encode(slot,generation_[slot]):0;}
    static uint64_t encode(uint32_t slot,uint32_t generation) {return uint64_t(generation)<<32|(uint64_t(slot)+1);}
    /* UINT32_MAX for a handle no slot of this table can have issued. */
    static uint32_t slotOf(uint64_t handle)
    {
        const uint32_t low=uint32_t(handle);
        return low && low<=Slots?low-1:UINT32_MAX;
    }
    /* Whether handle is the current one of its slot (a stale generation is not). */
    bool current(uint64_t handle) const
    {
        const uint32_t slot=slotOf(handle);
        return slot!=UINT32_MAX && generation_ && generation_[slot]==uint32_t(handle>>32);
    }
    size_t freeSlots() const {return count_;}
    uint64_t allocations() const {return allocations_;}
};
#endif

struct NativeAdrenoVmRegion {
    NativeAdrenoMemory *tables;
    ArmSmmu4KLiveArena *arena;
    ArmSmmu4KLiveState *state;
};
struct NativeAdrenoVmResult {
    ArmSmmu4KStatus operation,quarantine;
    size_t completed_spans;
    bool complete;
};
/* Kernel-owned BO mapping transactions of one context bank, not a userspace ABI or GPU scheduler.
 * Attach under the actual bank/ASID/streams of a programmed, routed context (NativeAdrenoSmmuContext::binding) with empty
 * native4K arenas. Attach proves the whole of both regions once (the kit's table audit) and the routes and context through the
 * board's programmer (A830Smmu::verifyRoutes); after it the table transactions read no SMMU register: a map writes leaves and
 * publishes their pages (a clean to PoC, or only dsb ishst once the coherent table walk was proved, ARCHITECTURE 4.6.1/4.14.2),
 * an unmap clears leaves and invalidates their pages (<= 512 by TLBIVAL, else TLBIASID) with one TLBSYNC (4.6.4). A programmer
 * with sync_after_map (A830Smmu's annibale profile) has every map end with one TLBIASID of the bank and its TLBSYNC too. No fault
 * status, sGFSR or route is polled per operation: a client's page fault never poisons the shared VM (ARCHITECTURE 4.12.3).
 * A table transaction that cannot be proved poisons the VM, keeps every old/new BO reference and FAULTs the owned streams.
 * The real table allocations, context/streams and BO objects remain retained by the owning driver. No implicit destructor
 * cleanup; detach must succeed. Every method serializes on the VM's own lock (ARCHITECTURE 5.4, the M10 lock split); callers
 * may hold their own locks around it but never call back into the VM from a hook. A buffer is unmapped only once the fence of
 * its last use completed (noteUse/setFenceSource) and no job holds it: the GPU is not idled globally. */
/* One table for every client's mappings: 1024 filled up once the render server primed its shaders (int-237: BoMap refused with
 * kIOReturnNoResources at objects=1024, Turnip wrote through a NULL command stream and backboardd crashed), and 4096 after a few app
 * switches (i567: both backboardd crashes came at objects=4096, after it held about 4000 for minutes). 32768 since every app may be a
 * Metal client (2026-10-30): 2.5 MiB of records and a 1 MiB index, allocated once at attach. */
enum : size_t {NativeAdrenoVmMaxObjects=32768,NativeAdrenoVmMaxWindows=4};
/* What a mapping of any client but the render server must leave free in the shared tables (mapClient's keep arguments, 2026-10-30):
 * a refusal there costs one app a VK_ERROR_OUT_OF_DEVICE_MEMORY, the render server's own refusal the whole interface (int-237).
 * backboardd held about 4000 objects for minutes (i567); all clients together held 52609 table ranges once (i568). */
enum : size_t {NativeAdrenoVmRenderReserveObjects=8192,NativeAdrenoVmRenderReserveSpans=32768};
/* Mappings refused for the render server's reserve: [0] for objects, [1] for table ranges. */
extern "C" volatile uint32_t native_adreno_vm_reserve_refused[2];
/* Coherence level (ARCHITECTURE 4.14.1, 3.6 pagani-gpu-coherent): 0 every GPU mapping non-cacheable; 1 GPU-read-only imports
 * write-back inner-shareable (needs V9a); 2 also GPU-written imports and own BOs a client maps write-back (CachedCoherent, needs
 * V9b and V9c). The effective level is native_adreno_io_coherent; the board sets it once S8 decided (NativeAdrenoVm::setCoherence). */
enum NativeAdrenoVmCoherence : unsigned {NativeAdrenoCoherenceOff=0,NativeAdrenoCoherenceReadImports=1,NativeAdrenoCoherenceCached=2};
extern "C" volatile uint32_t native_adreno_io_coherent;
/* Board hook for sampleWord(): reads one aligned word of physical memory through a fresh uncached mapping; 0 on success. */
extern "C" int (*native_adreno_dram_read32)(uint64_t physical,uint32_t *value);
/* The board's reader through the kernel's cacheable physical aperture (null on the host: the BO's own mapping is read). */
extern "C" int (*native_adreno_cached_read32)(uint64_t physical,uint32_t *value);
/* Board hook for auditRange(): [physical, physical+bytes), whole 64-byte lines inside one page, as the cacheable physical aperture and
 * DRAM (a fresh uncached mapping) read it. A line that differs is cleaned and invalidated and DRAM read again: when DRAM then holds the
 * cached copy the line was dirty (*dirty), when DRAM is unchanged it was a stale clean copy (*stale). 0 on success. */
extern "C" int (*native_adreno_line_audit)(uint64_t physical,size_t bytes,uint32_t *dirty,uint32_t *stale);
class NativeAdrenoVm final {
    struct Mapping {
        NativeAdrenoMemory *memory=nullptr;
        uint64_t handle=0,iova=0,last_use=0;
        size_t spans=0,mapped_spans=0;
        unsigned permissions=0,writeback=0,shareability=0,jobs=0;
        uint32_t prev=UINT32_MAX,next=UINT32_MAX;   /* the maintained list (GPU-read-only imports mapped non-cacheable) */
        bool maintained=false;
    };
    Mapping *mappings_=nullptr;
    NativeAdrenoHandleIndex<NativeAdrenoVmMaxObjects> index_;   /* live handle -> its mappings_ slot */
    size_t free_hint_=0;   /* no free mappings_ slot below it */
    size_t high_=0;   /* no live mappings_ slot at or above it: the walks over every mapping stop there */
    size_t class_spans_[16]{};   /* ranges_ per alias class, so a map counts the other classes without a walk */
    size_t import_spans_[16]{};   /* the imported mappings' ranges per alias class */
    uint32_t maintained_head_=UINT32_MAX;
    size_t maintained_count_=0;
    NativeAdrenoVmRegion regions_[2]{};
    ArmSmmu4KLiveVisibility visibility_[2]{};
    ArmSmmu4KIo io_{};
    ArmSmmu4KContextConfig *context_=nullptr;
    /* The routes and the programmer: a board programmer (verify, fault), or the kit's stream state of the legacy attach. */
    NativeAdrenoSmmuProgrammer programmer_{};
    bool has_programmer_=false;
    bool sync_after_map_=false;   /* the programmer's sync_after_map: each map ends with the bank's ASID invalidation */
    ArmSmmu4KStreamState *kit_streams_=nullptr;
    ArmSmmu4KStream streams_[NativeAdrenoSmmuContext::MaxStreams]{};
    size_t stream_count_=0;
    unsigned bank_=0;
    uint64_t context_offset_=0;
    struct Window {uint64_t iova,bytes;unsigned upper;} windows_[NativeAdrenoVmMaxWindows]{};
    size_t window_count_=0;
    const volatile uint32_t *fence_=nullptr;
    void *lock_=nullptr;
    ArmSmmu4KRange *ranges_=nullptr;
    size_t capacity_=0,lower_count_=0,upper_count_=0,objects_=0;
    uint64_t bytes_=0;   /* bytes of every live mapping (own, pooled, imported, scanout): the MEM row's vm */
    unsigned budget_=0;
    uint64_t next_handle_=1;
    bool attached_=false,poisoned_=false,distrust_write_combined_=false,coherent_walk_=false;
    NativeAdrenoVmResult result_{};
    ArmSmmu4KLiveRegion region(unsigned) const;
    IOReturn fail(ArmSmmu4KStatus);
    Mapping *find(uint64_t);
    const Mapping *find(uint64_t) const;
    size_t rangeAt(uint64_t iova) const;
    void insert(size_t,unsigned);
    void erase(size_t,size_t,unsigned);
    IOReturn preflight(const NativeAdrenoMemory *,unsigned,uint64_t,unsigned,unsigned,unsigned,bool exclusive) const;
    bool exclusivePages(const NativeAdrenoMemory *,unsigned cls) const;
    bool forbidden(uint64_t iova,uint64_t bytes) const;
    bool completed(uint64_t fence) const;
    void linkMaintained(Mapping &);
    void unlinkMaintained(Mapping &);
    IOReturn attachCommon(const ArmSmmu4KIo *,ArmSmmu4KContextConfig *,const NativeAdrenoVmRegion *,const NativeAdrenoVmRegion *,
        size_t,unsigned);
    IOReturn verifyAndSeed();
    IOReturn mapLocked(NativeAdrenoMemory *,unsigned,uint64_t,unsigned,unsigned,unsigned,uint64_t *);
    void lock() const;
    void unlock() const;
public:
    NativeAdrenoVm()=default;
    ~NativeAdrenoVm()=default;
    NativeAdrenoVm(const NativeAdrenoVm &)=delete;
    NativeAdrenoVm &operator=(const NativeAdrenoVm &)=delete;
    /* The board's path: the binding of a programmed, routed NativeAdrenoSmmuContext. Proves both regions (the kit's table audit)
     * and the routes and context (the programmer's verify), then records each region as proved for the kit's later transactions. */
    IOReturn attach(const NativeAdrenoSmmuBinding &smmu,const NativeAdrenoVmRegion *lower,const NativeAdrenoVmRegion *upper,
        size_t max_spans,unsigned poll_budget);
    /* The kit's own route state (contexts the kit programmed through ArmSmmu4KAttachStreams, as the software peers of the older
     * tests): the routes and context are proved once with ArmSmmu4KObserveStreams, a failure FAULTs them with ArmSmmu4KFaultStreams. */
    IOReturn attach(const ArmSmmu4KIo *,ArmSmmu4KContextConfig *,ArmSmmu4KStreamState *,
        const NativeAdrenoVmRegion *lower,const NativeAdrenoVmRegion *upper,
        size_t max_spans,unsigned poll_budget);
    /* Frees CPU metadata only, with no BOs remaining. Never releases roots,
     * disables a bank or returns the platform lease; board lifecycle owns it. */
    IOReturn detach();
    /* A GPU address window no mapping may touch, before any map (the null guard 0..0x100000 and the 12 MiB GMEM window at
     * 0x4000000 of ARCHITECTURE 4.6.2). findAddress skips them. */
    IOReturn reserveWindow(uint64_t iova,uint64_t bytes);
    IOReturn findAddress(unsigned upper,size_t bytes,uint64_t alignment,uint64_t *iova) const;
    /* A mapping with exactly these attributes (kernel buffers: privileged ring/memptrs, firmware, GMU memory). */
    IOReturn map(NativeAdrenoMemory *,unsigned upper,uint64_t iova,
        unsigned permissions,unsigned writeback,unsigned shareability,uint64_t *handle);
    /* A client mapping (BoMap): the attributes of ARCHITECTURE 4.14.1 for this memory at the current coherence level replace the
     * requested ones (attributes()); a GPU-read-only import mapped non-cacheable joins the maintained list. keep_objects and keep_spans
     * (0 for the render server) are mapping records and table ranges this mapping must leave free, checked under the VM's lock: else
     * kIOReturnNoResources and native_adreno_vm_reserve_refused counts it. */
    IOReturn mapClient(NativeAdrenoMemory *,uint64_t iova,unsigned permissions,unsigned writeback,unsigned shareability,
        uint64_t *handle,size_t keep_objects=0,size_t keep_spans=0);
    /* Live mapping records and table ranges this VM can still take (no lock: a figure for the status rows and tests). */
    size_t freeObjects() const {return NativeAdrenoVmMaxObjects>objects_?NativeAdrenoVmMaxObjects-objects_:0;}
    size_t freeSpans() const {return capacity_>spanCount()?capacity_-spanCount():0;}
    /* ARCHITECTURE 4.14.1: own BOs (pool or scattered) non-cacheable, unless the level is 2 and the client asked write-back;
     * GPU-read-only imports write-back inner-shareable from level 1; GPU-written imports write-back from level 2; the scanout
     * import always non-cacheable. Non-cacheable mappings are outer shareable. */
    static void attributes(const NativeAdrenoMemory &memory,unsigned permissions,unsigned requested_writeback,
        unsigned requested_shareability,unsigned *writeback,unsigned *shareability);
    /* The effective coherence level (min of pagani-gpu-coherent or the S8 default and the proved ceiling), for new mappings. */
    static void setCoherence(unsigned level);
    static unsigned coherence();
    /* Refused (kIOReturnBusy) while a job holds the mapping or the fence of its last use has not completed. */
    IOReturn unmap(uint64_t handle);
    IOReturn holdJob(uint64_t handle);
    /* Only a scheduler's actual successful GPU completion may call this.
     * A timeout, interrupt bit alone or CPU-written timestamp is insufficient. */
    IOReturn retireJobAfterCompletion(uint64_t handle);
    /* The fence the CP writes when a submission completed (memptrs + 4, the BR fence; 32 bits wrap) for unmap and idle. Null:
     * a mapping that was ever used counts as busy. */
    void setFenceSource(const volatile uint32_t *completed);
    /* The submission with this fence reads or writes the mapping (Submit, per buffer, before it is queued). */
    IOReturn noteUse(uint64_t handle,uint64_t fence);
    /* The fence of the last use (0: never used) and whether it completed. */
    uint64_t lastUse(uint64_t handle) const;
    bool idle(uint64_t handle) const;
    /* Before a submission: cleans the CPU caches over the maintained list only (GPU-read-only imports mapped non-cacheable; empty
     * from coherence level 1). Own write-combined BOs and GPU-written imports take no maintenance per submission (4.14.1). */
    IOReturn cleanForSubmission();
    size_t maintainedCount() const;
    /* The previous names of the submission and completion maintenance: publishMapped() is cleanForSubmission(); acquireImported()
     * does nothing (GPU-written imports were cleaned and invalidated once when mapped, ARCHITECTURE 4.14.1). */
    IOReturn publishMapped();
    IOReturn acquireImported();
    /* M10 (ARCHITECTURE 4.6.1): once V4 proved the table walk coherent, a changed table page takes only dsb ishst (true); false
     * goes back to cleaning it to PoC. Applies to the following transactions. */
    IOReturn setTableWalkCoherent(bool coherent);
    bool tableWalkCoherent() const {return coherent_walk_;}
    /* TLBIALL for the context bank plus TLBSYNC: drops every cached translation of the bank whatever its ASID (recovery). */
    IOReturn invalidateTlb();
    /* The submit path saw a CPU-cached word that DRAM did not hold yet in a client's BO: from now on write-combined BOs are maintained
     * like any other (sticky; the safe behaviour of int-070..097). */
    void distrustWriteCombined() {distrust_write_combined_=true;}
    bool writeCombinedTrusted() const {return !distrust_write_combined_;}
    /* Diagnostic, never a proof of coherence: the 32-bit word at a mapped GPU address as the kernel's cacheable alias reads it
     * and, when the board installed native_adreno_dram_read32, as DRAM reads it through an uncached mapping (else ~0). */
    IOReturn sampleWord(uint64_t iova,uint32_t *cached,uint32_t *dram) const;
    /* Before a submission while write-combined BOs are trusted: every page of every mapped write-combined BO that XNU set back to the
     * default attribute is write-combined again (and its lines written back); *reset counts the pages. */
    IOReturn reassertWriteCombined(uint32_t *reset) const;
    /* Every line of [iova, iova+bytes) that lies in a write-combined BO, through native_adreno_line_audit: *dirty counts lines a CPU
     * cache held newer than DRAM, *stale clean copies, *lines the lines compared. kIOReturnUnsupported without a board hook. */
    IOReturn auditRange(uint64_t iova,size_t bytes,uint32_t *lines,uint32_t *dirty,uint32_t *stale) const;
    /* Read-only description of a live mapping; never pins or extends it. */
    IOReturn describe(uint64_t handle,uint64_t *iova,size_t *bytes,unsigned *permissions) const;
    /* Up to `count` dwords of a mapped kernel-owned BO at a GPU address (through the kernel's own mapping), for the board log. */
    IOReturn peekWords(uint64_t iova,uint32_t *out,size_t count) const;
    /* The same after cleaning and invalidating the CPU cache lines over the words. */
    IOReturn peekWordsUncached(uint64_t iova,uint32_t *out,size_t count) const;
    /* The context bank's fault record for the board log: FSR, FAR (lo, hi) and FSYNR0. Reads only; never clears a fault. */
    IOReturn faultState(uint32_t out[4]) const;
    /* Map handles count up and are never reused, so they order mappings in time: the next one, and the one over a GPU address (0: none). */
    uint64_t nextHandle() const {return next_handle_;}
    uint64_t handleAt(uint64_t iova) const;
    bool poisoned() const {return poisoned_;}
    bool attached() const {return attached_;}
    size_t objectCount() const {return objects_;}
    uint64_t mappedBytes() const {return __atomic_load_n(&bytes_,__ATOMIC_RELAXED);}   /* read without the VM lock (status row) */
    size_t spanCount() const {return lower_count_+upper_count_;}
    NativeAdrenoVmResult lastResult() const {return result_;}
    unsigned bank() const {return bank_;}
};
#endif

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

/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoABI.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_ABI_H
#define NATIVE_ADRENO_ABI_H
#include <stdint.h>

/* Versioned kernel/user-client wire ABI for the native Adreno driver. This is
 * NOT the Metal, IOKit or Turnip ABI and it does not describe an ioctl. The
 * IOKit service will copy exactly these fixed-size records across its external
 * methods. All fields are little endian; both participants are ARM64. Every
 * array is inside one fixed record so a caller cannot pass a length that
 * disagrees with the storage. Unknown versions, methods and flags are refused
 * rather than ignored. */
enum {
    NativeAdrenoAbiVersion = 2,
    NativeAdrenoAbiMaxBuffers = 128,   /* a frame's IBs in one submission (Turnip splits a larger one) */
    NativeAdrenoAbiMaxBoBytesShift = 28, /* 256MiB per object */
    NativeAdrenoMethodQuery = 1,
    NativeAdrenoMethodBoAlloc = 2,
    NativeAdrenoMethodBoMap = 3,
    NativeAdrenoMethodBoFree = 4,
    NativeAdrenoMethodSubmit = 5,
    NativeAdrenoMethodWaitFence = 6,
    NativeAdrenoMethodGetTimestamp = 7,
    NativeAdrenoMethodGetStatus = 8,
    NativeAdrenoMethodSetMetadata = 9,
    NativeAdrenoMethodGetMetadata = 10,
    NativeAdrenoMethodCreateQueue = 11,
    NativeAdrenoMethodCloseQueue = 12,
    NativeAdrenoMethodBoCpuMap = 13,
    NativeAdrenoMethodBoCpuUnmap = 14,
    NativeAdrenoMethodGetDeviceInfo = 15,
    NativeAdrenoMethodBoImport = 16,
    NativeAdrenoAbiMetadataBytes = 64,
    NativeAdrenoAbiMaxQueues = 8
};
struct NativeAdrenoAbiParams {
    uint32_t abi_version;
    uint32_t input_bits;          /* GPU VA bits below 2^input_bits */
    uint32_t output_bits;         /* physical address bits */
    uint32_t flags;               /* NativeAdrenoParamsHostImport or zero */
    uint64_t max_bo_bytes;
};
enum {
    NativeAdrenoParamsHostImport = 1  /* BoImport pins the caller's own pages (an IOSurface's) as a BO */
};
struct NativeAdrenoAbiBoAlloc {
    uint64_t bytes;               /* 4KiB multiple, <= max_bo_bytes */
    uint32_t align_log2;          /* 12..24 */
    uint32_t contiguous;          /* 1 requires one raw physical span */
};
struct NativeAdrenoAbiBoAllocReply {
    uint64_t handle;              /* opaque to userspace, nonzero */
};
/* Pins [address, address + bytes) of the CALLING task and makes it a BO (reply: NativeAdrenoAbiBoAllocReply). The pages stay wired
 * until BoFree; they keep the caller's own CPU mapping and cache mode, so the caller cleans its caches before GPU use and invalidates
 * them after GPU writes (the GPU maps them non-cacheable). An imported BO has no CPU-map token. */
struct NativeAdrenoAbiBoImport {
    uint64_t address;             /* 4KiB aligned */
    uint64_t bytes;               /* 4KiB multiple, <= max_bo_bytes */
};
struct NativeAdrenoAbiBoMap {
    uint64_t handle;
    uint64_t iova;                /* 4KiB aligned, inside the mounted aperture */
    uint32_t permissions;         /* bit0 read, bit1 write; read required */
    uint32_t writeback;           /* 0 normal non-coherent, 1 WB/WA */
    uint32_t shareability;        /* 2 outer, 3 inner */
    uint32_t reserved;            /* zero */
};
struct NativeAdrenoAbiBoMapReply {
    uint64_t iova;
};
struct NativeAdrenoAbiBoFree {
    uint64_t handle;
};
struct NativeAdrenoAbiSubmitBuffer {
    uint64_t handle;
    uint64_t iova;
    uint64_t bytes;               /* 4-byte multiple, dword count = bytes/4 */
};
struct NativeAdrenoAbiSubmit {
    uint32_t buffer_count;        /* 1..NativeAdrenoAbiMaxBuffers */
    uint32_t reserved;            /* zero */
    uint64_t queue;               /* open queue; 0 is created by open() */
    uint64_t wait_fence;          /* zero or an earlier fence of this client */
    uint64_t wait_timeout_ns;     /* used only when wait_fence is nonzero */
    NativeAdrenoAbiSubmitBuffer buffers[NativeAdrenoAbiMaxBuffers];
};
struct NativeAdrenoAbiMetadata {
    uint64_t handle;              /* object identity */
    uint32_t bytes;               /* set: length; get: requested capacity */
    uint32_t reserved;            /* zero */
    char text[NativeAdrenoAbiMetadataBytes]; /* raw bytes, not NUL terminated */
};
struct NativeAdrenoAbiSubmitReply {
    uint64_t fence;               /* nonzero CP timestamp value */
};
struct NativeAdrenoAbiWaitFence {
    uint64_t fence;
    uint64_t timeout_ns;          /* 0 polls once */
};
struct NativeAdrenoAbiTimestamp {
    uint64_t ticks;               /* GPU always-on counter value */
};
struct NativeAdrenoAbiBoCpuMap {
    uint64_t handle;
};
struct NativeAdrenoAbiBoCpuMapReply {
    uint32_t token;               /* clientMemoryForType selector */
    uint32_t reserved;            /* zero */
    uint64_t bytes;               /* bytes the mapping covers */
};
struct NativeAdrenoAbiBoCpuUnmap {
    uint64_t handle;
    uint32_t token;               /* exactly the token returned by map */
    uint32_t reserved;            /* zero */
};
struct NativeAdrenoAbiQueue {
    uint64_t queue;               /* zero for create, an open id for close */
};
struct NativeAdrenoAbiQueueReply {
    uint64_t queue;               /* nonzero id of the created queue */
};
struct NativeAdrenoAbiStatus {
    uint64_t faults;              /* monotonic; change means context lost */
    uint64_t suspends;            /* monotonic suspend/reset count */
};
/* Fixed facts of the mounted GPU that the Vulkan driver needs and cannot derive: all come from the board code, which takes
 * them from the pinned sources (a6xx catalog, UBWC config, the programmed UCHE ranges), never from a guess. */
enum {
    NativeAdrenoDeviceClientIova = 1,     /* flags: the client chooses BO addresses (BoMap iova) */
    NativeAdrenoDeviceCachedCoherent = 2  /* flags: unused until IO-coherent BO memory exists */
};
struct NativeAdrenoAbiDeviceInfo {
    uint32_t chip_id;             /* ADRENO_CHIPID, e.g. 0x43050a01 */
    uint32_t gmem_bytes;
    uint64_t gmem_base;           /* UCHE GMEM window start (GPU address) */
    uint64_t uche_trap_base;
    uint64_t va_start;            /* first GPU address the client may map */
    uint64_t va_size;
    uint32_t highest_bank_bit;
    uint32_t ubwc_swizzle;        /* bit0 level 1, bit1 level 2, bit2 level 3 */
    uint32_t macrotile_mode;      /* 0 four channel, 1 eight channel */
    uint32_t ubwc_version;        /* encoder version, 4 for UBWC 4.0 */
    uint32_t flags;
    uint32_t reserved;            /* zero */
};
#if defined(__cplusplus)
static_assert(sizeof(NativeAdrenoAbiDeviceInfo) == 64, "ABI device info layout");
static_assert(sizeof(NativeAdrenoAbiParams) == 24, "ABI params layout");
static_assert(sizeof(NativeAdrenoAbiBoAlloc) == 16, "ABI alloc layout");
static_assert(sizeof(NativeAdrenoAbiBoMap) == 32, "ABI map layout");
static_assert(sizeof(NativeAdrenoAbiBoImport) == 16, "ABI import layout");
static_assert(sizeof(NativeAdrenoAbiSubmitBuffer) == 24, "ABI buffer layout");
static_assert(sizeof(NativeAdrenoAbiSubmit) == 32 + 24 * NativeAdrenoAbiMaxBuffers, "ABI submit layout");
static_assert(sizeof(NativeAdrenoAbiBoCpuMap) == 8, "ABI cpu map layout");
static_assert(sizeof(NativeAdrenoAbiBoCpuMapReply) == 16, "ABI cpu map reply layout");
static_assert(sizeof(NativeAdrenoAbiBoCpuUnmap) == 16, "ABI cpu unmap layout");
static_assert(sizeof(NativeAdrenoAbiQueue) == 8, "ABI queue layout");
static_assert(sizeof(NativeAdrenoAbiQueueReply) == 8, "ABI queue reply layout");
static_assert(sizeof(NativeAdrenoAbiMetadata) == 80, "ABI metadata layout");
static_assert(sizeof(NativeAdrenoAbiWaitFence) == 16, "ABI wait layout");
static_assert(sizeof(NativeAdrenoAbiTimestamp) == 8, "ABI timestamp layout");
static_assert(sizeof(NativeAdrenoAbiStatus) == 16, "ABI status layout");
#endif
#endif

/* Private one-shot diagnostic publication. The existing VM owner thread calls
 * start/pump/stop while its live-root/stream leases remain held. No new worker
 * is created. Call stop until success, pumping accepted work between Busy
 * answers. Uncertain channel/VM/view ownership blocks return, never retries
 * a failed mutation. Single active connection owns the diagnostic window. */
class Ace6TurnipSubmitCapture;
class Ace6LeasedCommandRoute;
struct Ace6NativeClientIokitPlatform {void *cookie;NativeAdrenoVm *(*live_vm)(void *);const NativeAdrenoAbiDeviceInfo *device_info=nullptr;Ace6TurnipSubmitCapture *capture=nullptr;bool leased_admission_probe=false;Ace6LeasedCommandRoute *leased_route=nullptr;bool leased_clients=false;bool leased_gpu=false;};
/* Kernel-only proofs, called on the publishing worker. The caller retains
 * the ring, matching VM/fence source and CP resources through stop acknowledgement. */
struct Ace6NativeClientCommandProofs {
 void *cookie;int (*running)(void *);int (*stopped)(void *);
 int (*completed)(void *)=nullptr;
 int (*idle)(void *)=nullptr;
 int (*available)(void *)=nullptr;
};
class Ace6FrozenNopIb;
extern "C" IOReturn ace6_native_client_iokit_start_fixed_nop(const Ace6NativeClientIokitPlatform *,NativeAdrenoRing *,const Ace6NativeClientCommandProofs *,Ace6FrozenNopIb *);
extern "C" IOReturn ace6_native_client_iokit_fixed_nop_retired(void);
struct Ace6NativeClientIokitReport {
 uint32_t published,closing,finished,lost,opens,closes,map_calls,map_denied,maps_revoked,views_created,views_closed,task_holds,task_drops,channel_state,active,deaths,write_verified,device_info_queries,bo_allocs,bo_maps,bo_frees,submit_attempts;
 uint32_t bo_imports=0;
 uint32_t leased_opens=0,leased_closes=0,leased_active=0,leased_peak=0,leased_queries=0,leased_deaths=0;
 uint32_t leased_submits=0,leased_completed=0,leased_busy=0,leased_queues_retired=0,leased_held=0,leased_retired=0;
};
extern "C" IOReturn ace6_native_client_iokit_start(const Ace6NativeClientIokitPlatform *);
extern "C" IOReturn ace6_native_client_iokit_start_commands(const Ace6NativeClientIokitPlatform *,NativeAdrenoRing *,const Ace6NativeClientCommandProofs *);
extern "C" IOReturn ace6_native_client_iokit_commands_stopped(void);
/* Called before the CP stack ring goes out of scope, also on failure. */
extern "C" IOReturn ace6_native_client_iokit_cp_scope_end(void);
/* Platform bridge: uses the currently attached native VM owner, never a VM
 * supplied by userspace. Attach precedes CP start; stop ack precedes detach. */
extern "C" IOReturn ace6_native_vm_start_commands(NativeAdrenoRing *,const Ace6NativeClientCommandProofs *);
extern "C" IOReturn ace6_native_client_iokit_pump(uint32_t wait_us);
extern "C" IOReturn ace6_native_client_iokit_stop(void);
extern "C" int ace6_native_client_iokit_can_return(void);
extern "C" int ace6_native_client_iokit_report(Ace6NativeClientIokitReport *);
#endif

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

/* Input: hakios/devices/ace6/gpu/NativeClientSession.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_CLIENT_SESSION_H
#define ACE6_NATIVE_CLIENT_SESSION_H
/* Already included: NativeVmGeometry.h */
/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoUserClient.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_USERCLIENT_H
#define NATIVE_ADRENO_USERCLIENT_H
/* Already included: NativeAdrenoABI.h */
/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoSubmit.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_SUBMIT_H
#define NATIVE_ADRENO_SUBMIT_H
/* Already included: NativeAdrenoRing.h */
/* Already included: NativeAdrenoVm.h */
/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoStatus.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_STATUS_H
#define NATIVE_ADRENO_STATUS_H
#include <IOKit/IOTypes.h>
#include <stdint.h>

/* IOReturn values the shared (host-tested) code returns beyond the host fixture's set. They carry the kernel's own values
 * (IOKit/IOReturn.h); host tests compare against these names, the kernel build checks them against IOReturn.h below. */
static constexpr IOReturn NativeAdrenoReturnNotResponding=IOReturn(0xe00002edu);   /* kIOReturnNotResponding: the device is lost */
static constexpr IOReturn NativeAdrenoReturnAborted=IOReturn(0xe00002ebu);          /* kIOReturnAborted: the connection is closing */
static constexpr IOReturn NativeAdrenoReturnNotPermitted=IOReturn(0xe00002e2u);     /* kIOReturnNotPermitted: a name refused for hangs */
#if defined(kIOReturnNotResponding) && defined(kIOReturnAborted)
static_assert(NativeAdrenoReturnNotResponding==kIOReturnNotResponding && NativeAdrenoReturnAborted==kIOReturnAborted,
              "NativeAdreno status codes are IOReturn.h's");
#endif
#if defined(kIOReturnNotPermitted)
static_assert(NativeAdrenoReturnNotPermitted==kIOReturnNotPermitted,"NativeAdreno status codes are IOReturn.h's");
#endif

/* Monotonic fault and suspend counters of ONE connection, for Turnip's device_check_status and device_get_suspend_count (GetStatus).
 * Turnip compares the fault count with the value it saw last: a change means its context is lost (vk_device_set_lost). Counts are
 * per connection from M7 on (ARCHITECTURE 4.13.4, 6.3): a GPU page fault is counted only on the connection whose GPU window holds
 * the faulting address, a global fault (hang class) on every connection, and a recovery counts a suspend on every connection and a
 * fault on each one that had work in flight. A connection starts at zero when it is mounted (attachStatus). This object only counts
 * what the publish shell tells it; it performs no detection, reset or recovery and never clears a count, so a client cannot hide a
 * fault by re-reading. Interrupt bottom halves count while GetStatus reads, so every access is a relaxed atomic. */
struct NativeAdrenoStatusCounts {
    uint64_t faults;
    uint64_t suspends;
};
class NativeAdrenoStatus final {
    uint64_t faults_=0,suspends_=0;
public:
    void noteFault() {__atomic_fetch_add(&faults_,1,__ATOMIC_RELAXED);}
    void noteSuspend() {__atomic_fetch_add(&suspends_,1,__ATOMIC_RELAXED);}
    uint64_t faults() const {return __atomic_load_n(&faults_,__ATOMIC_RELAXED);}
    uint64_t suspends() const {return __atomic_load_n(&suspends_,__ATOMIC_RELAXED);}
    NativeAdrenoStatusCounts counts() const {return {faults(),suspends()};}
};

/* Device-level fault plumbing of the publish shell (NativeAdrenoPublish.cpp), for the GPU interrupt and SMMU bottom halves, the
 * watchdog and the recovery (ARCHITECTURE 4.12.3, 4.13.4). All of them run in thread context (thread_call or a kernel thread),
 * never in an interrupt handler: they take the publish shell's locks. Before native_adreno_publish() they only count. */
#ifdef __cplusplus
extern "C" {
#endif
/* An SMMU context fault on the GPU bank (CB0) at GPU address far: the connection whose window holds far gets faults += 1 (that
 * process alone loses its device; the GPU keeps serving everybody else). Returns true when a connection took it, false for an
 * address below 0x20000000 (kernel buffers), outside every window, or in a free window: those are only recorded (smmu_faults in
 * adreno830_status is the SMMU code's). Faults on the GMU bank (CB2) must not come here. Never makes the device lost. completed and
 * issued: the completed fence and the last one issued as the interrupt's top half read them (sampled; false for a fault the poll
 * found): the jobs in flight between them are compared with the FAR window and counted (M14 P0, NativeAdrenoFaultVerdictFor,
 * native_adreno_fault_attribution), never charged. */
bool native_adreno_note_page_fault(uint64_t far,uint32_t completed,uint32_t issued,bool sampled);
/* Global device loss, hang class only (RBBM HANG_DETECT, CP_HW_ERROR, the 2 s software watchdog, GMU CM3 fault / watchdog bite,
 * the WPTR fenced write failing 200 times; ARCHITECTURE 4.13.4): every connection's faults += 1, every later submission fails with
 * kIOReturnNotResponding, waiters return it, and newUserClient refuses new GPU connections. reason is an A830Reason (recorded).
 * From M10 the orchestrator tries native_adreno_recovery_begin/end first and calls this only when recovery is not possible. */
void native_adreno_device_lost(uint32_t reason);
/* M10 minimal recovery (ARCHITECTURE 4.13.4), around the GPU restart that A830Recovery performs:
 * begin: no new submission reaches the ring (submitters wait, at most their 200 ms bound, then get Busy), new connections wait, and
 *        every connection with a job in flight gets faults += 1 (its jobs are lost), whatever the cause. Call it before halting GBIF.
 *        charge_culprit: the cause is one a client's job can produce (RBBM hang detect, CP_HW_ERROR, the software watchdog;
 *        A830FaultBlamesClient), so the process whose job the CP stood in (NativeAdrenoSubmit::halt) is charged one hang against
 *        NativeAdrenoClientHangLimit; a GMU, HFI, fenced-write, slumber, wake or self-test fault charges nobody.
 * end(true): after the ring was restarted and the memptrs fence set to the last issued seqno: every job's references are released
 *        (the GPU was power cycled, nothing of them runs any more), every connection gets suspends += 1, and submissions and
 *        connections are accepted again. end(false): the recovery failed or was the third in 60 s; the loss becomes permanent
 *        (native_adreno_device_lost semantics). */
void native_adreno_recovery_begin(bool charge_culprit);
void native_adreno_recovery_end(bool recovered);
/* retire_call of the GPU interrupt (fence interrupt, ARCHITECTURE 4.12.3 step 3 and 5.4 "回收"): releases the BO references of every
 * job the CP has passed, so completed work never pins buffers or job slots. Cheap when nothing completed. */
void native_adreno_retire_completed(void);
#ifdef __cplusplus
}
#endif
#endif


/* IBs of one submission: a whole frame, so the ring prologue (cache flush, idle wait, thread switch) runs once per frame. */
enum : size_t {NativeAdrenoSubmitMaxBuffers=128};
/* Job slots of the one shared ring (ARCHITECTURE 5.4): every client range (queue / NativeAdrenoSubmitRangeQueues = 0..31, the
 * connection slots of the publish shell, NativeAdrenoMaxClients) owns one reserved slot, the other twelve are shared. Range 0, the
 * render server's, may also take the shared ones; every other range has at most its reserved job in flight (admission control in
 * place of preemption, ARCHITECTURE 4.17). So a caller with nothing in flight always finds its own slot free and is never told Busy
 * for want of a slot. 32 ranges since 2026-10-30 (every app may be a Metal client); a recovery's range masks are 32 bits. */
enum : uint32_t {
    NativeAdrenoSubmitJobs=44,
    NativeAdrenoSubmitRanges=32,
    NativeAdrenoSubmitRangeQueues=8,                       /* NativeAdrenoAbiMaxQueues: one client's queues */
    NativeAdrenoSubmitSharedJobs=NativeAdrenoSubmitJobs-NativeAdrenoSubmitRanges,
    NativeAdrenoSubmitRetryLimitUs=200000,                 /* the longest in-kernel wait for ring space (ARCHITECTURE 5.4) */
    NativeAdrenoSubmitHistory=64,                          /* fences whose client range is remembered (page-fault attribution) */
};
/* Internal status, never returned to user space: the ring has no room for this submission now and the caller has nothing in flight,
 * so it must not be told Busy (Turnip could only spin 64 x 100 us and then declare the device lost). The caller of submit() drops
 * every lock, sleeps until *retry_fence completes (or its 200 ms bound passes) and submits again; NativeAdrenoSubmitWithRetry below is
 * that loop. The value is kIOReturnNoSpace's, so a leak would still be an error, never a success. */
static constexpr IOReturn NativeAdrenoSubmitRetry=IOReturn(0xe00002dbu);
#if defined(kIOReturnNoSpace)
static_assert(NativeAdrenoSubmitRetry==kIOReturnNoSpace,"NativeAdrenoSubmitRetry is kIOReturnNoSpace's value");
#endif
struct NativeAdrenoSubmitBuffer {
    uint64_t handle;
    uint64_t iova;
    size_t bytes;      /* Complete indirect-buffer range in bytes. */
};
struct NativeAdrenoSubmitStats {
    uint32_t submissions,completed,timeouts,poisoned_jobs;
    uint32_t busy,retries,abandoned,sweeps;   /* Busy answers, NativeAdrenoSubmitRetry answers, jobs dropped by recover(), on-demand retires */
    size_t references_held,references_retired,peak_jobs;
};
/* The M10 lock split (ARCHITECTURE 5.4): the publish shell installs IOLock hooks; without hooks nothing is serialised here (host
 * tests, or a caller that serialises everything itself). Ring covers this object's job slots and every submission into the ring
 * (held for microseconds; never while sleeping). Memory covers the BO pool behind NativeAdrenoMemory, which the user-client cores
 * share (a pooled BO's allocation and release), and user imports; a BO outside the pool is allocated, write-combined and released
 * without it (NativeAdrenoMemory::allocatePooled: it touches nothing shared). The VM serialises itself (NativeAdrenoVm's own lock)
 * and is called with or without these. Order: a connection's own lock, then Ring or Memory (never both), then the VM's. */
enum NativeAdrenoSubmitLock : uint32_t {NativeAdrenoSubmitLockRing,NativeAdrenoSubmitLockMemory};
struct NativeAdrenoSubmitLocks {
    void *cookie;
    void (*lock)(void *cookie,NativeAdrenoSubmitLock which);
    void (*unlock)(void *cookie,NativeAdrenoSubmitLock which);
};
/* Kernel-side execbuf: turns validated indirect buffers into one framed ring submission and owns a device reference per distinct
 * buffer until the timestamp fence is actually observed (the CP-written memptrs fence, read with acquire semantics; the one ring
 * completes fences in sequence). Each buffer's mapping also learns the fence of its use (NativeAdrenoVm::noteUse). This is not a
 * userspace ABI and not a scheduler: one in-order ring, no reordering or isolation between queues. Buffers may be sub-ranges of a
 * live VM mapping but never a different IOVA, an unmapped handle, a table pool or a range that includes unreadable bytes. The
 * submit path does no TLB invalidation, no logging, no CPU wait and no cache maintenance beyond the VM's maintained list (GPU-read-
 * only imports mapped non-cacheable, empty from coherence level 1; ARCHITECTURE 2.2, 4.14.1, 5.4): IB validation, references,
 * the ring words and the fenced WPTR write. A failed ring commit that poisons the ring keeps every reference and the submit object
 * unusable until recover() (M10). */
class NativeAdrenoSubmit final {
    struct Job {
        uint32_t fence=0;
        uint32_t queue=0;
        uint32_t count=0;
        bool active=false;
        uint64_t handles[NativeAdrenoSubmitMaxBuffers]{};
    } jobs_[NativeAdrenoSubmitJobs];
    NativeAdrenoVm *vm_=nullptr;
    NativeAdrenoRing *ring_=nullptr;
    NativeAdrenoSubmitLocks locks_{};
    NativeAdrenoSubmitStats stats_{};
    bool attached_=false,poisoned_=false,halted_=false;
    /* submit()'s distinct buffers and ring words, used under the Ring lock: too large for the kernel stack at 128 IBs */
    uint64_t scratch_handles_[NativeAdrenoSubmitMaxBuffers]{};
    uint32_t scratch_words_[NativeAdrenoSubmitMaxBuffers*4]{};
    /* The client range of the latest NativeAdrenoSubmitHistory fences this object issued, at fence % NativeAdrenoSubmitHistory:
     * fence | range << 32 | 1 << 63 (0: none). Written and read under the Ring lock; kept across completion and recovery. */
    uint64_t history_[NativeAdrenoSubmitHistory]{};
    /* The unlocked bodies; every public method takes the Ring lock around one of them. */
    Job *findLocked(uint32_t fence);
    Job *slotLocked(uint32_t range);
    bool rangeOutstandingLocked(uint32_t first,uint32_t count) const;
    size_t outstandingLocked() const;
    IOReturn releaseLocked(Job &);
    IOReturn retireCompletedLocked();
    IOReturn poison();
    void dropReferences(const uint64_t *handles,size_t count);
    /* The CP's completed fence (memptrs + 4) and a fence's state without waiting: Complete, Timeout (not yet) or Argument (never
     * issued). Lock-free reads: the ring publishes its issued count atomically. */
    uint32_t completedValue() const;
    NativeAdrenoRingFence state(uint32_t fence,uint32_t *observed) const;
public:
    NativeAdrenoSubmit()=default;
    ~NativeAdrenoSubmit()=default;
    NativeAdrenoSubmit(const NativeAdrenoSubmit &)=delete;
    NativeAdrenoSubmit &operator=(const NativeAdrenoSubmit &)=delete;
    IOReturn attach(NativeAdrenoVm *,NativeAdrenoRing *);
    /* Refuses while jobs are outstanding or poisoned; the caller must have stopped the GPU and observed every fence before calling this. */
    IOReturn detach();
    /* Installs (or with null clears) the lock hooks; only while no job is outstanding. */
    IOReturn attachLocks(const NativeAdrenoSubmitLocks *);
    void lock(NativeAdrenoSubmitLock which) const {if(locks_.lock)locks_.lock(locks_.cookie,which);}
    void unlock(NativeAdrenoSubmitLock which) const {if(locks_.unlock)locks_.unlock(locks_.cookie,which);}
    /* One submission into the ring for client range queue / NativeAdrenoSubmitRangeQueues (0..NativeAdrenoSubmitRanges - 1, i.e. 0..31;
     * queue is bookkeeping, it never reorders). Returns:
     *   kIOReturnSuccess, *fence nonzero;
     *   kIOReturnBusy: no job slot or no ring room, and the caller's range HAS a job in flight (Turnip waits for its oldest fence);
     *   NativeAdrenoSubmitRetry: no ring room and the caller's range has nothing in flight; *retry_fence (when given) is the fence
     *     whose completion frees room: sleep on it without any lock, then submit again (at most NativeAdrenoSubmitRetryLimitUs);
     *   kIOReturnNoResources: the submission cannot fit even into the empty ring (never for <= 128 IBs and a ring >= 8 KiB);
     *   kIOReturnBadArgument / NotReady / IOError (poisoned) as before. Nothing is referenced or written unless it succeeds.
     * context (nonzero) is the submitting client's GPU context: NativeAdrenoRing::useContext runs under the Ring lock right before
     * the words, so a client switch carries the ring's context entry exactly in front of that client's submission. source
     * (NativeAdrenoRingSourceRender for the render server's connections, else External) goes with the words to the ring's stamp:
     * the queue meter's attribution (ARCHITECTURE 4.13.5); it changes nothing else. */
    IOReturn submit(const NativeAdrenoSubmitBuffer *,size_t,uint32_t queue,uint32_t *fence,uint32_t *retry_fence=nullptr,
        uint32_t context=0,uint32_t source=NativeAdrenoRingSourceExternal);
    bool queueOutstanding(uint32_t queue) const;
    /* Queues [first, first+count): whether any of their jobs is outstanding, and a wait for every one of them (oldest first) that
     * leaves other queues' jobs alone. Each client of the shared ring owns one such range. The waits poll with the clock's idle hook
     * between zero-timeout checks and hold no lock while idle (connection teardown only; fence waits of clients sleep on the fence
     * event in the publish shell instead). */
    bool rangeOutstanding(uint32_t first,uint32_t count) const;
    IOReturn waitRange(uint32_t first,uint32_t count,const NativeAdrenoRingClock *,uint32_t timeout_us);
    /* Retires (without waiting) every job whose fence the CP has already passed, so completed work never pins buffers or job slots
     * just because nobody called wait(). The fence interrupt's retire_call runs it (native_adreno_retire_completed). */
    IOReturn retireCompleted();
    /* Waits for every outstanding job in submission order and retires its references. */
    IOReturn waitAll(const NativeAdrenoRingClock *,uint32_t timeout_us);
    /* Checks the fence (timeout_us 0: once, which is all the kernel's WaitFence does after its lock-free sleep) and on completion
     * retires the job's references. A fence whose job was already retired succeeds once the CP has passed it; a fence the ring never
     * issued is kIOReturnBadArgument. */
    IOReturn wait(uint32_t fence,const NativeAdrenoRingClock *,uint32_t timeout_us);
    /* Whether the ring issued this fence (nonzero, at most the newest handed out): the only check a submission's wait_fence needs, as
     * the one ring executes in order and every framed submission starts with the BR/BV sync (ARCHITECTURE 4.13.3). */
    bool issued(uint64_t fence) const;
    /* Whether the CP has passed the fence (false for a fence never issued). */
    bool completed(uint32_t fence) const;
    uint32_t lastSubmitted() const;
    /* The jobs in flight when a GPU page fault's top half read the completed fence and the last one issued (M14 P0, ARCHITECTURE
     * 4.12.3): *ranges gets bit r for the client range of every fence in (completed, issued] (0 when the interval is empty: nothing
     * was in flight). kIOReturnUnsupported when the interval is longer than NativeAdrenoSubmitHistory or holds a fence this object
     * did not issue or no longer remembers (a kernel submission, an older numbering): nothing can be said then. Ring lock; thread
     * context only (the fault's bottom half). */
    IOReturn rangesInFlight(uint32_t completed,uint32_t issued,uint32_t *ranges) const;
    /* M10 recovery (ARCHITECTURE 4.13.4). halt(): from now on submit() queues nothing (NativeAdrenoSubmitRetry without a retry
     * fence, or Busy for a range with a job in flight) until resume(); *ranges_in_flight gets bit r for every client range with a job
     * in flight at that moment, under the same lock, so no submission slips between the snapshot and the halt. recover(), after the
     * GPU was power cycled and the ring restarted (nothing of the outstanding jobs runs any more): every job is dropped and its
     * references released, and a poisoned submit object becomes usable again; *abandoned_ranges gets bit r for every client range
     * that lost a job. Both are refused (NotReady) while not attached. *oldest_range (optional) gets the range of the job the CP stands
     * in: the nearest one after the completed fence (on the one in-order ring, the job a hang stopped in), never a job the CP already
     * passed nor a poisoned commit's (fence 0, never issued); UINT32_MAX without such a job. A poisoned object retires nothing first,
     * so its passed jobs and the poisoned commit still count in *ranges_in_flight (recover() drops them). */
    IOReturn halt(uint32_t *ranges_in_flight,uint32_t *oldest_range=nullptr);
    void resume();
    bool halted() const {return __atomic_load_n(&halted_,__ATOMIC_ACQUIRE);}
    IOReturn recover(uint32_t *abandoned_ranges);
    bool poisoned() const {return poisoned_;}
    size_t outstanding() const;
    NativeAdrenoSubmitStats stats() const {return stats_;}
};
/* RAII hold of one of the submit object's locks (Memory for the user-client core's pooled BOs and imports; a null submit object
 * holds none, for a BO outside the pool). */
class NativeAdrenoSubmitGuard final {
    const NativeAdrenoSubmit *submit_;
    NativeAdrenoSubmitLock which_;
public:
    NativeAdrenoSubmitGuard(const NativeAdrenoSubmit *submit,NativeAdrenoSubmitLock which):submit_(submit),which_(which)
    {if(submit_)submit_->lock(which_);}
    ~NativeAdrenoSubmitGuard() {if(submit_)submit_->unlock(which_);}
    NativeAdrenoSubmitGuard(const NativeAdrenoSubmitGuard &)=delete;
    NativeAdrenoSubmitGuard &operator=(const NativeAdrenoSubmitGuard &)=delete;
};
/* The bounded wait of ARCHITECTURE 5.4 around one submission: call(&retry_fence) submits under the caller's locks and returns the
 * status; on NativeAdrenoSubmitRetry, sleep(retry_fence, deadline_us) waits without any lock (on the fence event in the kernel) and
 * the submission is made again, until it is something else or limit_us passed since the first attempt, which turns it into
 * kIOReturnBusy. now() is microseconds. NativeAdrenoSubmitRetry never leaves this function. */
template<class Call,class Sleep,class Now>
static __attribute__((unused)) inline IOReturn NativeAdrenoSubmitWithRetry(Call call,Sleep sleep,Now now,uint64_t limit_us=NativeAdrenoSubmitRetryLimitUs)
{
    const uint64_t began=now();
    for(;;) {
        uint32_t retry_fence=0;
        const IOReturn status=call(&retry_fence);
        if(status!=NativeAdrenoSubmitRetry)return status;
        const uint64_t at=now();
        if(at-began>=limit_us)return kIOReturnBusy;
        sleep(retry_fence,began+limit_us);
    }
}
#endif

/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoTimer.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_TIMER_H
#define NATIVE_ADRENO_TIMER_H
#include <IOKit/IOTypes.h>
#include <stdint.h>

/* GPU always-on counter reader for the user-visible timestamp (GetTimestamp, ARCHITECTURE 1.3 #5 and 4.13.3). Two sources
 * are distinguished because their address spaces differ:
 *  - GMU window (default): byte offsets inside the bound gmu@3d37000 window. A830 reads the GMUCX AO counter, dword
 *    0x1F840 (low) and 0x1F841 (high) of the GPU space, as KGSL gen8_read_alwayson does: byte offset
 *    (0x1F840 << 2) - (0x03D37000 - 0x03D00000) = 0x47100 for the low word, 0x47104 for the high word (physical
 *    0x3D7E100/0x3D7E104). It is in CX, so it stays readable with GX off (IFPC, slumber with CX kept).
 *  - CP window: dword register indices in the GPU register window, Gen8 CP_ALWAYS_ON_COUNTER at 0x8E7 (high 0x8E8), a GX
 *    register: only under OOB_GPU, used by S8 to compare both counters (ARCHITECTURE 9.2 #5).
 * Both count at 19.2 MHz. The caller binds exactly one already powered window; this object performs no power, reset or
 * window discovery. A read is high, low, high: when the high word moved, the low word is read again and paired with the
 * second high word (a rollover then cannot tear the value). A failed access reports an I/O error and never fabricates
 * ticks. */
enum NativeAdrenoTimeSource { NativeAdrenoTimeGmu = 0, NativeAdrenoTimeCp = 1 };
struct NativeAdrenoTimeIo {
    void *cookie;
    int (*read32)(void *,uint32_t address,uint32_t *value);
};
class NativeAdrenoTimer final {
    NativeAdrenoTimeIo io_{};
    uint32_t source_=NativeAdrenoTimeGmu;
    bool attached_=false;
public:
    NativeAdrenoTimer()=default;
    ~NativeAdrenoTimer()=default;
    NativeAdrenoTimer(const NativeAdrenoTimer &)=delete;
    NativeAdrenoTimer &operator=(const NativeAdrenoTimer &)=delete;
    /* Source is a numeric ABI boundary value and is range-checked. */
    IOReturn attach(const NativeAdrenoTimeIo *,uint32_t source);
    IOReturn detach();
    IOReturn read(uint64_t *ticks) const;
    bool attached() const {return attached_;}
    uint32_t source() const {return source_;}
    static uint32_t gmuLowOffset();      /* 0x47100 */
    static uint32_t gmuHighOffset();     /* 0x47104 */
    static uint32_t cpLowRegister();     /* 0x8E7 */
    static uint32_t cpHighRegister();    /* 0x8E8 */
    static uint64_t frequencyHz() {return 19200000;}
};
#endif

/* Already included: NativeAdrenoStatus.h */
/* Already included: NativeAdrenoHandleIndex.h */
class IOMemoryDescriptor;

/* Kernel-side body of the Adreno user client (one per connection), deliberately free of IOKit so it can be exercised on a host. The
 * IOKit wrapper (NativeAdrenoPublish.cpp) only copies one fixed ABI record in and out and calls these methods under the connection's
 * own lock; it adds no policy. Handles are this object's own identities, never VM, IOVA or pointer values. A mapping is retirable
 * only through freeBo, which unmaps first and then releases the backing object; both steps must succeed. The shared objects are
 * reached under their own serialisation, never this object's: the BO pool (a pooled BO's allocation and release) and imports under
 * the submit object's Memory lock (a BO outside the pool takes no lock: its pages are its own), the submit object under its Ring
 * lock (NativeAdrenoSubmitLocks), the VM under its own lock.
 * Up to NativeAdrenoClientMaxObjects live objects; the submit object's job-slot policy applies (ARCHITECTURE 5.4). */
/* The most objects one connection can hold (i567: backboardd crashed twice at 4096); open() takes a smaller power of two for a client
 * that is not the render server (NativeAdrenoClientObjectsFor, NativeAdrenoPublish.h), so 32 connections do not each pin 4 MiB. */
enum : size_t {NativeAdrenoClientMaxObjects=16384,NativeAdrenoClientMinObjects=256,NativeAdrenoClientContiguousFirstBytes=65536};
/* A BO outside the pool asks for one contiguous run from NativeAdrenoClientContiguousFirstBytes (scattered pages cost a span each) up to
 * NativeAdrenoClientContiguousMaxBytes, and after a failure no request of that size or larger asks for NativeAdrenoClientContiguousBackoffUs,
 * whichever connection failed (pagani-gpu-kopt bit 1; allocBoInner). Without the bit every size asks, every time. */
enum : uint64_t {NativeAdrenoClientContiguousMaxBytes=131072,NativeAdrenoClientContiguousBackoffUs=5000000};
/* The backoff: [0] the smallest size that failed (0: none), [1] when, in the clock's microseconds. */
extern "C" volatile uint64_t native_adreno_contig_backoff[2];
/* Object slots are recycled first in, first out, and a freed slot is reused only after this many allocations of the connection
 * (ARCHITECTURE 6.5 step 2, M10): a token (slot + 1, the clientMemoryForType selector) and, once the slot encoding is on, a handle's
 * low word stay unused long after their object is gone. Only when no fresh slot is left is the oldest freed one taken earlier. */
enum : uint32_t {NativeAdrenoClientSlotQuarantine=4096};
/* Handle encoding (ARCHITECTURE 6.5): 0 (default) monotonic handles 1, 2, 3, ... as Turnip's darwin_bo_finish order requires today;
 * 1 = low 32 bits slot + 1 (<= 16384), high 32 bits the slot's generation. Switch it on only after the Turnip fix (user-space patch
 * M10) and the FIFO quarantine ran on the device (M10 step 3). Read at each allocation. */
extern "C" volatile uint32_t native_adreno_slot_handles;
/* 0 keeps user BOs cacheable (maintained by their user); the board's GPU context reads it to write-combine the BO pool. Default 1. */
extern "C" volatile uint32_t native_adreno_wc_enabled;
/* {count, last size KiB, last end MiB} of the BoMaps refused for falling outside the client's window, one row per submit range (the
 * publish shell's connection slot); the shell's once-a-second tick sums the counts for the ramoops meter line (M14 P0). */
extern "C" volatile uint32_t native_adreno_window_overflow[NativeAdrenoSubmitRanges][3];
/* The display hand-off scanout (memory type 0x5343) as one task maps it (M9, ARCHITECTURE 5.3.2): [start, start + bytes) in task,
 * backed by memory (the presenter's IODeviceMemory; outside the XNU memory window, so its pages cannot be wired as user pages). */
struct NativeAdrenoScanoutMapping {
    void *task;
    uint64_t start,bytes;
    IOMemoryDescriptor *memory;
};
class NativeAdrenoUserClient final {
    struct Queue {uint32_t id=0;bool active=false;};
    struct Entry {
        NativeAdrenoMemory memory;
        uint64_t handle=0;
        uint64_t mapped=0;
        uint64_t iova=0;
        uint64_t freed_at=0;          /* allocation count when the slot was last freed (FIFO quarantine) */
        uint32_t generation=0;        /* times the slot was handed out */
        bool used=false;
        bool mapped_state=false;
        bool unreleasable=false;
        bool imported=false;
        bool scanout=false;           /* imported from the hand-off scanout (GPU writes it non-cacheable, never coherent) */
        uint32_t metadata_bytes=0;
        uint32_t token=0;
        uint32_t mapping_leases=0;
        char metadata[NativeAdrenoAbiMetadataBytes]{};
    };
    /* Allocated at open(), all-zero is the free state. */
    Entry *entries_=nullptr;
    size_t entry_count_=0;
    NativeAdrenoHandleIndex<NativeAdrenoClientMaxObjects> index_;   /* live handle -> its entries_ index */
    /* FIFO of freed slots (entry indices) and the slots never handed out yet: fresh_ is the first of them. */
    uint32_t *fifo_=nullptr;
    size_t fifo_head_=0,fifo_count_=0,fresh_=0,live_=0;
    uint64_t allocations_=0,early_reuses_=0;
    /* Bytes of the live objects by kind (ARCHITECTURE 8.4, the MEM row's client figures): own BOs from the BO pool, own BOs outside it
     * (contiguous or scattered fallbacks), imports (task pages and the scanout). Written under the connection's lock, read by the
     * publish shell's once-a-second tick without it (relaxed atomics). */
    uint64_t pool_bytes_=0,other_bytes_=0,import_bytes_=0;
    void account(const Entry &,bool add);
    Queue queues_[NativeAdrenoAbiMaxQueues]{};
    NativeAdrenoVm *vm_=nullptr;
    NativeAdrenoSubmit *submit_=nullptr;
    NativeAdrenoRing *ring_=nullptr;
    const NativeAdrenoTimer *timer_=nullptr;
    const NativeAdrenoStatus *status_=nullptr;
    const NativeAdrenoAbiDeviceInfo *info_=nullptr;
    NativeAdrenoScanoutMapping scanout_{};
    uint32_t input_bits_=0,output_bits_=0;
    /* Scope on the shared ring and GPU space: this client's queues are the submit object's queues [queue_base_, +MaxQueues), and with a
     * window (window_bytes_ nonzero) every mapping must lie inside [window_start_, +window_bytes_), which GetDeviceInfo reports as the
     * VA and the publish shell uses to attribute a GPU page fault to this connection. */
    uint32_t queue_base_=0;
    uint32_t context_=0;   /* this client's GPU context for NativeAdrenoRing::useContext */
    uint32_t source_=NativeAdrenoRingSourceExternal;   /* whose jobs the queue meter counts them as (setRenderServer) */
    /* A client owns a queue range once setScope() gave it one or it has submitted into the default one (a single client that never scopes
     * owns range 0). Before either, queue_base_ is only the default 0, which a scoped client may own, so a check of "this client's own
     * range" would test someone else's jobs. */
    bool scoped_=false,used_=false;
    NativeAdrenoSubmitBuffer submit_buffers_[NativeAdrenoAbiMaxBuffers]{};   /* submit()'s list: too large for the kernel stack */
    NativeAdrenoAbiSubmit submit_request_{};   /* the submit request as copied in, for the same reason */
    uint32_t retry_fence_=0;   /* after a submit answered NativeAdrenoSubmitRetry: the fence to sleep on */
    uint64_t window_start_=0,window_bytes_=0,window_peak_=0;
    /* setReserve(): what this client's mappings leave of the VM's tables, and BO pool bytes its allocations leave (0: none kept). */
    size_t keep_objects_=0,keep_spans_=0,keep_pool_=0;
    uint64_t next_handle_=1;
    bool open_=false;
    Entry *find(uint64_t);
    const Entry *find(uint64_t) const;
    Entry *free();
    void clear(Entry &);
    void publish(Entry &);
    IOReturn allocBoInner(const NativeAdrenoAbiBoAlloc *,NativeAdrenoAbiBoAllocReply *,const NativeAdrenoRingClock *);
    IOReturn zeroPooled(Entry &,const NativeAdrenoRingClock *);   /* a pooled BO's zero fill, timed for the call meter */
    void releaseEntry(Entry &);   /* a failed allocation/import: release what it left, quarantine the slot if that fails */
public:
    NativeAdrenoUserClient()=default;
    ~NativeAdrenoUserClient()=default;
    NativeAdrenoUserClient(const NativeAdrenoUserClient &)=delete;
    NativeAdrenoUserClient &operator=(const NativeAdrenoUserClient &)=delete;
    /* Mounts one already-qualified context. input/output bits describe the GPU address space and the SMMU output range (IDR2.OAS, 36
     * on SM8750) and are reported, never guessed; output_bits also bounds every BO's physical address. objects: the most live objects
     * (a power of two from NativeAdrenoClientMinObjects to NativeAdrenoClientMaxObjects; its tables are allocated here). */
    IOReturn open(uint32_t abi_version,NativeAdrenoVm *,NativeAdrenoSubmit *,
        NativeAdrenoRing *,uint32_t input_bits,uint32_t output_bits,size_t objects=NativeAdrenoClientMaxObjects);
    /* The objects this connection can hold (0 while closed). */
    size_t capacity() const {return entry_count_;}
    /* For every client but the render server (2026-10-30, every app a Metal client): its BoMaps leave keep_objects mapping records and
     * keep_spans table ranges of the shared VM free (NativeAdrenoVm::mapClient), its BoAllocs take from the BO pool only while
     * keep_pool bytes stay free in it (else contiguous or scattered pages, as when the pool is full). Only while open. */
    IOReturn setReserve(size_t keep_objects,size_t keep_spans,size_t keep_pool);
    /* One client of several on the same VM, submit object and ring: its queue range (queue_base a multiple of NativeAdrenoAbiMaxQueues) and
     * GPU address window (4 KiB aligned, inside the input range; bytes 0 = unrestricted). Only while open with no live object or job. */
    IOReturn setScope(uint32_t queue_base,uint64_t window_start,uint64_t window_bytes);
    /* The publish shell names the render server's connections (whatever slot they got): their submissions go to the ring as the
     * render server's, every other client's as an external process's (the queue meter's attribution, ARCHITECTURE 4.13.5; nothing
     * else changes). Only while open; open() starts every connection as external. */
    void setRenderServer(bool render_server)
    {if(open_)source_=render_server?NativeAdrenoRingSourceRender:NativeAdrenoRingSourceExternal;}
    uint32_t source() const {return source_;}
    /* Highest end address (exclusive) any mapping of this client has reached, 0 before the first. */
    uint64_t windowPeak() const {return window_peak_;}
    uint64_t windowStart() const {return window_start_;}
    uint64_t windowBytes() const {return window_bytes_;}
    uint32_t queueBase() const {return queue_base_;}
    /* Whether a GPU address lies in this client's window (never without a window): the page-fault attribution of ARCHITECTURE 4.12.3. */
    bool windowContains(uint64_t iova) const {return window_bytes_ && iova>=window_start_ && iova-window_start_<window_bytes_;}
    /* Whether any job is unobserved in the range this client owns (never, while it owns none). */
    bool ownRangeOutstanding() const;
    /* Refuses while any object is live or any of this client's jobs is unobserved. */
    IOReturn close();
    /* Connection teardown: waits for every outstanding job, then unmaps and frees every object, closes every queue and
     * closes the client. An object that refuses (never released objects, a release that failed) stays live and the call answers the
     * first refusal, but every other object is still freed: one refusal no longer keeps every later object of the connection for
     * the rest of the boot. A refused wait frees nothing; nothing is forced. */
    IOReturn releaseAll(const NativeAdrenoRingClock *,uint32_t timeout_us);
    /* Backing object of a token returned by cpuMap while its lease is held (clientMemoryForType); null otherwise. */
    NativeAdrenoMemory *memoryForToken(uint32_t token);
    /* CPU mappings of the BO of this token that BoCpuMap handed out and BoCpuUnmap has not given back; 0 for no such BO. */
    uint32_t mappingLeases(uint32_t token) const;
    /* The token (clientMemoryForType selector) of a live handle, 0 for none: the IOKit wrapper drops the token's CPU view whenever
     * its BO is freed, so no view outlives its pages. */
    uint32_t tokenOf(uint64_t handle) const;
    /* Bytes of the live objects: own BOs from the BO pool, own BOs outside it, imports. Any thread (relaxed reads). */
    void usage(uint64_t *pool,uint64_t *other,uint64_t *imported) const;
    IOReturn query(NativeAdrenoAbiParams *);
    /* clock (dispatch's; optional): the contiguous backoff's time and the zero fill's. Without one nothing is remembered or timed. */
    IOReturn allocBo(const NativeAdrenoAbiBoAlloc *,NativeAdrenoAbiBoAllocReply *,const NativeAdrenoRingClock *clock=nullptr);
    IOReturn mapBo(const NativeAdrenoAbiBoMap *,NativeAdrenoAbiBoMapReply *);
    /* BoImport: pins the caller's pages. Only the IOKit wrapper can call it, with the calling task; dispatch() refuses the method
     * because it has no task (the kernel mailbox path cannot import). An address range inside the task's scanout mapping (setScanout)
     * becomes a BO of the scanout's own physical range instead (M9): nothing is wired, the GPU maps it non-cacheable and writes it. */
    IOReturn importBo(const NativeAdrenoAbiBoImport *,void *task,NativeAdrenoAbiBoAllocReply *);
    /* M9: the scanout mapping of the calling task, as the wrapper found it right before an import (memory null or bytes 0: none). */
    void setScanout(const NativeAdrenoScanoutMapping *);
    /* Whether [address, address + bytes) of task lies inside its scanout mapping; *offset is then its offset in the scanout. */
    bool isScanoutAddress(void *task,uint64_t address,uint64_t bytes,uint64_t *offset) const;
    /* Unmaps if still mapped, then releases the backing object. A failure at
     * either step keeps the entry live and unmapped where possible. */
    IOReturn freeBo(const NativeAdrenoAbiBoFree *);
    /* A submission. wait_fence is only validated (validateWaitFence): the ring orders it, there is no CPU wait. Besides the ABI's
     * answers it can return NativeAdrenoSubmitRetry (the caller has nothing in flight and the ring is full): the IOKit wrapper sleeps
     * on retryFence() without any lock and submits again (NativeAdrenoSubmitWithRetry); that status never reaches user space. */
    IOReturn submit(const NativeAdrenoAbiSubmit *,NativeAdrenoAbiSubmitReply *,const NativeAdrenoRingClock *);
    uint32_t retryFence() const {return retry_fence_;}
    /* A submission's wait_fence: zero, or a fence the ring already issued (at most the newest handed out); anything else is refused. */
    IOReturn validateWaitFence(uint64_t fence) const;
    IOReturn cpuMap(const NativeAdrenoAbiBoCpuMap *,NativeAdrenoAbiBoCpuMapReply *);
    IOReturn cpuUnmap(const NativeAdrenoAbiBoCpuUnmap *);
    IOReturn createQueue(NativeAdrenoAbiQueueReply *);
    IOReturn closeQueue(const NativeAdrenoAbiQueue *);
    IOReturn setMetadata(const NativeAdrenoAbiMetadata *);
    IOReturn getMetadata(const NativeAdrenoAbiMetadata *,NativeAdrenoAbiMetadata *);
    /* Checks the fence (timeout 0: once) and retires its job when passed. The kernel calls it only with timeout 0, after its lock-free
     * sleep on the fence event (ARCHITECTURE 4.13.3); a nonzero timeout polls with the clock's idle hook (host tests). */
    IOReturn waitFence(const NativeAdrenoAbiWaitFence *,const NativeAdrenoRingClock *);
    /* One external-method entry: exact record sizes are required, unknown
     * methods are unsupported and no output byte is modified on failure. The
     * IOKit wrapper should only copy these buffers and call this function. */
    IOReturn dispatch(uint32_t method,const void *input,size_t input_size,
        void *output,size_t output_size,const NativeAdrenoRingClock *);
    static size_t inputSize(uint32_t method);
    static size_t outputSize(uint32_t method);
    size_t liveObjects() const;
    /* Allocations so far and slot reuses that came before the quarantine passed (no fresh slot left). */
    uint64_t allocations() const {return allocations_;}
    uint64_t earlyReuses() const {return early_reuses_;}
    /* Optional GPU timestamp source; absent means the method stays unsupported. */
    IOReturn attachTimer(const NativeAdrenoTimer *);
    IOReturn timestamp(NativeAdrenoAbiTimestamp *);
    /* This connection's fault/suspend counters (the wrapper mounts one per connection); absent means the status method stays unsupported. */
    IOReturn attachStatus(const NativeAdrenoStatus *);
    IOReturn status(NativeAdrenoAbiStatus *);
    /* Optional constant device facts; absent means the method stays unsupported. */
    IOReturn attachDeviceInfo(const NativeAdrenoAbiDeviceInfo *);
    IOReturn deviceInfo(NativeAdrenoAbiDeviceInfo *);
    bool mapped(uint64_t handle);
    /* Backing object of a live handle, for the IOKit wrapper's clientMemoryForType and for kernel self-tests;
     * null for an unknown or unreleasable handle. The client keeps ownership. */
    NativeAdrenoMemory *memoryOf(uint64_t handle);
};
#endif

/* Input: hakios/devices/ace6/gpu/NativeAdrenoCpuView.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_ADRENO_CPU_VIEW_H
#define ACE6_NATIVE_ADRENO_CPU_VIEW_H
/* Already included: NativeAdrenoMemory.h */
/* Build a CPU mapping view over every native page owned by a BO.
 * GPU spans intentionally keep the ABI's 4 KiB granularity. */
static __attribute__((unused)) inline int Ace6NativeAdrenoCpuView(const NativeAdrenoMemory *memory,
 const NativeAdrenoPhysicalSpan **spans,size_t *count,size_t *bytes)
{
 if(spans)*spans=nullptr;
 if(count)*count=0;
 if(bytes)*bytes=0;
 if(!memory||!spans||!count||!bytes||!memory->backed()||!memory->mapping()||
  memory->quarantined()||memory->imported()||memory->scanout()||
  !memory->bytes()||(memory->bytes()&4095))return -1;
 const size_t n=memory->cpuSpanCount(),total=memory->cpuViewBytes();
 const auto *p=memory->cpuSpans();
 if(!n||!p||!total||(total&16383))return -1;
 size_t covered=0;
 for(size_t i=0;i<n;++i){
  if(p[i].offset!=covered||!p[i].bytes||(p[i].physical&16383)||
   (p[i].bytes&16383)||p[i].physical>UINT64_MAX-p[i].bytes||
   covered>total||p[i].bytes>total-covered)return -1;
  covered+=p[i].bytes;
 }
 if(covered!=total||memory->bytes()>total)return -1;
 *spans=p;*count=n;*bytes=total;return 0;
}
#endif

/* Input: hakios/devices/ace6/gpu/FrozenNopIb.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_FROZEN_NOP_IB_H
#define ACE6_FROZEN_NOP_IB_H
/* Already included: NativeAdrenoVm.h */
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

/* Input: hakios/devices/ace6/gpu/FixedWriteContract.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_FIXED_WRITE_CONTRACT_H
#define ACE6_FIXED_WRITE_CONTRACT_H
#include <stdint.h>
enum {Ace6FixedWriteOffset=0x100,Ace6FixedWriteWords=16,Ace6FixedWriteBytes=64,Ace6FixedWriteIbWords=19,Ace6FixedWriteIbBytes=76};
enum {Ace6FixedRepeatRounds=8};
static __attribute__((unused)) inline unsigned Ace6FixedFinalFence(unsigned rounds){return rounds+1;}
static __attribute__((unused)) inline unsigned Ace6FixedFinalWptr(unsigned rounds){return 97+46*(rounds-1);}
static __attribute__((unused)) inline uint32_t Ace6FixedWritePattern(unsigned n){return 0x83a50000u^(n*0x01010101u);}
static __attribute__((unused)) inline unsigned Ace6FixedWriteBoBytes(int cross){return cross?20480u:4096u;}
static __attribute__((unused)) inline unsigned Ace6FixedWriteGuardBytes(int cross){return cross?32768u:16384u;}
static __attribute__((unused)) inline unsigned Ace6FixedWriteTargetOffset(int cross){return cross?0x3ff0u:0x100u;}
#endif

/* Input: hakios/devices/ace6/gpu/FrozenTurnipFill.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_FROZEN_TURNIP_FILL_H
#define ACE6_FROZEN_TURNIP_FILL_H
/* Input: hakios/devices/ace6/gpu/TurnipSubmitCapture.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_TURNIP_SUBMIT_CAPTURE_H
#define ACE6_TURNIP_SUBMIT_CAPTURE_H
/* Already included: NativeAdrenoUserClient.h */
#include <string.h>

/* Observation only. This object has no ring, doorbell, MMIO or fence source.
 * The publishing worker serializes it with its own session/VM. Captured words
 * are not executable authority. Two equal reads are an observation of stability,
 * not a guarantee that the user mapping can never change. */
struct Ace6CaptureMapping {uint64_t handle=0,iova=0,bytes=0;};
class Ace6TurnipSubmitCapture final {
public:
 enum : unsigned {MaxIbs=8,MaxBytes=65536,MaxBos=NativeAdrenoClientMinObjects,MaxBacking=2097152,MaxExportLog=61440};
 struct Ib {uint64_t handle=0,iova=0,bytes=0;uint32_t offset=0;};
 unsigned attempts=0,valid=0,code=0,ib_count=0,byte_count=0,bo_count=0;
 Ib ibs[MaxIbs]{};
 Ace6CaptureMapping bos[MaxBos]{};
 uint32_t words[MaxBytes/4]{};
 bool backing_enabled=false;
 unsigned backing_limit=262144,backing_valid=0,backing_bytes=0,backing_offsets[MaxBos]{};
 uint64_t backing_fnv=0;
 unsigned char backing[MaxBacking]{};
 bool enableBacking(unsigned limit=262144){if(attempts||limit<4096||limit>MaxBacking||(limit&4095))return false;backing_limit=limit;backing_enabled=true;return true;}
 unsigned zeroRunBytes(unsigned offset)const{
  if(!backing_valid||(offset&63)||offset>=backing_bytes||(backing_bytes&63))return 0;
  unsigned end=offset;
  while(end<backing_bytes){bool zero=true;for(unsigned j=0;j<64;++j)if(backing[end+j]){zero=false;break;}
   if(!zero)break;end+=64;}
  return end-offset;
 }
 /* Reserve the existing log's preserved head. Oversized exports are refused
  * rather than extending the log/ring or silently omitting snapshot bytes. */
 unsigned exportLogBytes()const{
  if(!backing_valid||(backing_bytes&63))return UINT32_MAX;
  unsigned total=0;for(unsigned at=0;at<backing_bytes;){const unsigned zero=zeroRunBytes(at);
   if(zero){total+=40;at+=zero;}else{total+=110;at+=64;}}
  return total;
 }
 /* Fixed 64-byte chunks fit in a single bounded kernel-log line. */
 bool encodeChunk(unsigned offset,char out[89])const{
  static const char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  if(!backing_valid||!out||(offset&63)||offset>=backing_bytes)return false;
  const unsigned count=backing_bytes-offset<64?backing_bytes-offset:64;unsigned at=0;
  for(unsigned n=0;n<count;n+=3){const unsigned remain=count-n;
   const uint32_t v=(uint32_t(backing[offset+n])<<16)|(remain>1?uint32_t(backing[offset+n+1])<<8:0)|(remain>2?backing[offset+n+2]:0);
   out[at++]=alphabet[(v>>18)&63];out[at++]=alphabet[(v>>12)&63];
   out[at++]=remain>1?alphabet[(v>>6)&63]:'=';out[at++]=remain>2?alphabet[v&63]:'=';
  }
  out[at]=0;return true;
 }
 /* One capture per publication. No fence reply is produced, even on success. */
 IOReturn observe(NativeAdrenoUserClient &core,NativeAdrenoVm &vm,
  const NativeAdrenoAbiSubmit &in,const Ace6CaptureMapping *maps,
  void (*between_reads)(void *)=nullptr,void *test_cookie=nullptr){
  if(attempts++)return kIOReturnUnsupported;
  if(!maps||!in.buffer_count||in.buffer_count>MaxIbs||in.reserved||in.queue||in.wait_fence||in.wait_timeout_ns){code=1;return kIOReturnBadArgument;}
  for(unsigned n=0;n<MaxBos;++n){const auto &b=maps[n];if(!b.handle)continue;
   const auto *m=core.memoryOf(b.handle);uint64_t va=0;size_t bytes=0;unsigned permissions=0;
   if(core.tokenOf(b.handle)!=n+1||!core.mapped(b.handle)||!m||m->imported()||!m->mapping()||
    m->bytes()!=b.bytes||vm.describe(vm.handleAt(b.iova),&va,&bytes,&permissions)||
    va!=b.iova||bytes!=b.bytes||!(permissions&1)){code=2;return kIOReturnBadArgument;}
   bos[bo_count++]=b;
  }
  if(backing_enabled){
   /* Bound the complete allocation set before reading any payload. Device
    * execution is absent and the session worker prevents map/free races. */
   for(unsigned n=0;n<bo_count;++n){if(bos[n].bytes>backing_limit-backing_bytes){code=6;return kIOReturnNoResources;}
    backing_offsets[n]=backing_bytes;backing_bytes+=(unsigned)bos[n].bytes;}
   for(unsigned n=0;n<bo_count;++n){const auto *m=core.memoryOf(bos[n].handle);
    const auto *p=static_cast<const volatile unsigned char *>(m->mapping());
    for(unsigned j=0;j<bos[n].bytes;++j)backing[backing_offsets[n]+j]=p[j];}
  }
  for(unsigned n=0;n<in.buffer_count;++n){const auto &b=in.buffers[n];const unsigned token=core.tokenOf(b.handle);
   if(!token||token>MaxBos||!b.bytes||((b.iova|b.bytes)&3)||b.bytes>MaxBytes-byte_count){code=3;return kIOReturnBadArgument;}
   const auto &map=maps[token-1];const auto *m=core.memoryOf(b.handle);
   if(map.handle!=b.handle||!m||m->imported()||!m->mapping()||!core.mapped(b.handle)||
    b.iova<map.iova||b.iova-map.iova>=map.bytes||b.bytes>map.bytes-(b.iova-map.iova)){code=4;return kIOReturnBadArgument;}
   ibs[n]={b.handle,b.iova,b.bytes,byte_count};
   if(backing_enabled){unsigned index=0;while(index<bo_count&&bos[index].handle!=b.handle)++index;
    if(index==bo_count){code=4;return kIOReturnBadArgument;}
    memcpy(words+byte_count/4,backing+backing_offsets[index]+(b.iova-map.iova),(size_t)b.bytes);
   }else{const auto *p=reinterpret_cast<const volatile uint32_t *>(static_cast<const unsigned char *>(m->mapping())+(b.iova-map.iova));
    for(unsigned j=0;j<b.bytes/4;++j)words[byte_count/4+j]=p[j];}
   byte_count+=(unsigned)b.bytes;++ib_count;
  }
  if(between_reads)between_reads(test_cookie);
  if(backing_enabled){
   for(unsigned n=0;n<bo_count;++n){const auto *p=static_cast<const volatile unsigned char *>(core.memoryOf(bos[n].handle)->mapping());
    for(unsigned j=0;j<bos[n].bytes;++j)if(backing[backing_offsets[n]+j]!=p[j]){code=7;return kIOReturnBadArgument;}}
   backing_fnv=UINT64_C(0xcbf29ce484222325);for(unsigned n=0;n<backing_bytes;++n)backing_fnv=(backing_fnv^backing[n])*UINT64_C(0x100000001b3);
   backing_valid=1;
  }
  for(unsigned n=0;n<ib_count;++n){const auto &b=ibs[n];const auto &map=maps[core.tokenOf(b.handle)-1];
   const auto *m=core.memoryOf(b.handle);
   const auto *p=reinterpret_cast<const volatile uint32_t *>(static_cast<const unsigned char *>(m->mapping())+(b.iova-map.iova));
   for(unsigned j=0;j<b.bytes/4;++j)if(words[b.offset/4+j]!=p[j]){code=5;return kIOReturnBadArgument;}
  }
  valid=1;return kIOReturnUnsupported;
 }
};
#endif

/* Input: hakios/devices/ace6/gpu/TurnipTransferContracts.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_TURNIP_TRANSFER_CONTRACTS_H
#define ACE6_TURNIP_TRANSFER_CONTRACTS_H
/* Input: hakios/devices/ace6/gpu/generated/TurnipFillGolden.h */
/* SPDX-License-Identifier: MIT */
/* Generated from qualified V122 streams; one standard-fill diagnostic only. */
#ifndef ACE6_TURNIP_FILL_GOLDEN_H
#define ACE6_TURNIP_FILL_GOLDEN_H
#include <stdint.h>
static constexpr uint32_t Ace6FillOriginal[]={
 0x70970001u,0x3u,0x70460001u,0x19u,0x70460001u,0x18u,0x70460001u,0x28u,
 0x70460001u,0x33u,0x70268000u,0x48ab1f01u,0x3fu,0x70268000u,0x48822801u,0x0u,
 0x40822901u,0x0u,0x40822a01u,0x0u,0x48822b01u,0x0u,0x40822c01u,0x0u,
 0x48822d01u,0x0u,0x48881801u,0x0u,0x40881901u,0x0u,0x40881a01u,0x0u,
 0x48881b01u,0x0u,0x40881c01u,0x0u,0x48881d01u,0x0u,0x48881e01u,0x0u,
 0x48889901u,0x0u,0x4088f101u,0x1u,0x48ab0101u,0x0u,0x48ab0201u,0x0u,
 0x48ab2301u,0x0u,0x48b18201u,0x4u,0x40b18301u,0x0u,0x48980b01u,0x800280u,
 0x409b0001u,0x3f00u,0x48813001u,0x9510840u,0x40813101u,0xa62u,0x40ae0f01u,0x3fu,
 0x40ab0901u,0x0u,0x48b18201u,0x0u,0x40a9a801u,0x0u,0x40ab0001u,0x5u,
 0x48a00901u,0x3u,0x48881101u,0x10u,0x40821301u,0x2u,0x48881801u,0x0u,
 0x40931001u,0x0u,0x48931201u,0x0u,0x48930501u,0x1u,0x40b18301u,0x0u,
 0x40823401u,0x0u,0x40b30901u,0x10a2u,0x40a9cb01u,0xfcu,0x40a00701u,0x0u,
 0x40886401u,0x0u,0x48aa0c01u,0x0u,0x48b30202u,0x804200u,0x0u,0x40b18002u,
 0x804200u,0x0u,0x40981401u,0x40000u,0x48981501u,0x4040u,0x40a98001u,0x0u,
 0x40a82701u,0x102u,0x40931301u,0x0u,0x488c3401u,0x0u,0x4088e501u,0x87009f0u,
 0x70dc8012u,0x9314u,0x20000u,0x9315u,0xb10000u,0x9b16u,0x20000u,0x9316u,
 0x10000u,0x9317u,0xab0000u,0x9b17u,0x10000u,0x9319u,0xbd0000u,0x9318u,
 0x8000u,0x9b18u,0x8000u,0x70438003u,0x40000u,0x0u,0x0u,0x709b0002u,
 0x2u,0x1u,0x70970001u,0x8000001u,0x70d58003u,0x828000u,0x0u,0x10007du,
 0x70970001u,0x2u,0x70d58003u,0x8281f4u,0x0u,0x100077u,0x70970001u,0x3u,
 0x70b98003u,0x82000000u,0x18u,0x10u,0x70d58003u,0x0u,0x0u,0x0u,
 0x70d58003u,0x0u,0x0u,0x200000u,0x70970001u,0x8000001u,0x488c0101u,0x0u,
 0x408c0001u,0x7f04b80u,0x40850001u,0x7f04b80u,0x48b2d201u,0x20000000u,0x40a9bf01u,0xf25cu,
 0x488c2c04u,0x6ace0120u,0x0u,0x0u,0x0u,0x408c1704u,0x4bu,0x82d000u,
 0x0u,0x0u,0x40850502u,0x0u,0xfffu,0x702c0001u,0x3u,0x70460001u,
 0x21u,0x70460001u,0x20u,
};
static constexpr uint32_t Ace6FillPrivate[]={
 0x70970001u,0x3u,0x70460001u,0x19u,0x70460001u,0x18u,0x70460001u,0x28u,
 0x70460001u,0x33u,0x70268000u,0x48ab1f01u,0x3fu,0x70268000u,0x48822801u,0x0u,
 0x40822901u,0x0u,0x40822a01u,0x0u,0x48822b01u,0x0u,0x40822c01u,0x0u,
 0x48822d01u,0x0u,0x48881801u,0x0u,0x40881901u,0x0u,0x40881a01u,0x0u,
 0x48881b01u,0x0u,0x40881c01u,0x0u,0x48881d01u,0x0u,0x48881e01u,0x0u,
 0x48889901u,0x0u,0x4088f101u,0x1u,0x48ab0101u,0x0u,0x48ab0201u,0x0u,
 0x48ab2301u,0x0u,0x48b18201u,0x4u,0x40b18301u,0x0u,0x48980b01u,0x800280u,
 0x409b0001u,0x3f00u,0x48813001u,0x9510840u,0x40813101u,0xa62u,0x40ae0f01u,0x3fu,
 0x40ab0901u,0x0u,0x48b18201u,0x0u,0x40a9a801u,0x0u,0x40ab0001u,0x5u,
 0x48a00901u,0x3u,0x48881101u,0x10u,0x40821301u,0x2u,0x48881801u,0x0u,
 0x40931001u,0x0u,0x48931201u,0x0u,0x48930501u,0x1u,0x40b18301u,0x0u,
 0x40823401u,0x0u,0x40b30901u,0x10a2u,0x40a9cb01u,0xfcu,0x40a00701u,0x0u,
 0x40886401u,0x0u,0x48aa0c01u,0x0u,0x48b30202u,0x804200u,0x0u,0x40b18002u,
 0x804200u,0x0u,0x40981401u,0x40000u,0x48981501u,0x4040u,0x40a98001u,0x0u,
 0x40a82701u,0x102u,0x40931301u,0x0u,0x488c3401u,0x0u,0x4088e501u,0x87009f0u,
 0x70dc8012u,0x9314u,0x20000u,0x9315u,0xb10000u,0x9b16u,0x20000u,0x9316u,
 0x10000u,0x9317u,0xab0000u,0x9b17u,0x10000u,0x9319u,0xbd0000u,0x9318u,
 0x8000u,0x9b18u,0x8000u,0x70438003u,0x40000u,0x0u,0x0u,0x709b0002u,
 0x2u,0x1u,0x70970001u,0x8000001u,0x70d58003u,0xff0330u,0x0u,0x10007du,
 0x70970001u,0x2u,0x70d58003u,0xff0530u,0x0u,0x100077u,0x70970001u,0x3u,
 0x70b98003u,0x82000000u,0x18u,0x10u,0x70d58003u,0x0u,0x0u,0x0u,
 0x70d58003u,0x0u,0x0u,0x200000u,0x70970001u,0x8000001u,0x488c0101u,0x0u,
 0x408c0001u,0x7f04b80u,0x40850001u,0x7f04b80u,0x48b2d201u,0x20000000u,0x40a9bf01u,0xf25cu,
 0x488c2c04u,0x6ace0120u,0x0u,0x0u,0x0u,0x408c1704u,0x4bu,0x82d000u,
 0x0u,0x0u,0x40850502u,0x0u,0xfffu,0x702c0001u,0x3u,0x70460001u,
 0x21u,0x70460001u,0x20u,0x0u,0x48822801u,0x0u,0x40822901u,0x0u,
 0x40822a01u,0x0u,0x48822b01u,0x0u,0x40822c01u,0x0u,0x48822d01u,0x0u,
 0x48881801u,0x0u,0x40881901u,0x0u,0x40881a01u,0x0u,0x48881b01u,0x0u,
 0x40881c01u,0x0u,0x48881d01u,0x0u,0x48881e01u,0x0u,0x48889901u,0x0u,
 0x4088f101u,0x1u,0x48ab0101u,0x0u,0x48ab0201u,0x0u,0x48ab2301u,0x0u,
 0x48b18201u,0x4u,0x40b18301u,0x0u,0x48980b01u,0x800280u,0x409b0001u,0x3f00u,
 0x48813001u,0x9510840u,0x40813101u,0xa62u,0x40ae0f01u,0x3fu,0x40ab0901u,0x0u,
 0x48b18201u,0x0u,0x40a9a801u,0x0u,0x40ab0001u,0x5u,0x48a00901u,0x3u,
 0x48881101u,0x10u,0x40821301u,0x2u,0x48881801u,0x0u,0x40931001u,0x0u,
 0x48931201u,0x0u,0x48930501u,0x1u,0x40b18301u,0x0u,0x40823401u,0x0u,
 0x40b30901u,0x10a2u,0x40a9cb01u,0xfcu,0x40a00701u,0x0u,0x40886401u,0x0u,
 0x48aa0c01u,0x0u,0x48b30202u,0x804200u,0x0u,0x40b18002u,0x804200u,0x0u,
 0x40981401u,0x40000u,0x48981501u,0x4040u,0x40a98001u,0x0u,0x40a82701u,0x102u,
 0x4088e501u,0x9cccb4cu,0x70dc8012u,0x9314u,0xc000u,0x9315u,0xb88000u,0x9b16u,
 0xc000u,0x9316u,0x6000u,0x9317u,0xb64000u,0x9b17u,0x6000u,0x9319u,
 0xbd0000u,0x9318u,0x8000u,0x9b18u,0x8000u,0x48881201u,0x0u,0x4888e401u,
 0x1u,0x0u,0x0u,0x0u,0x48822801u,0x0u,0x40822901u,0x0u,
 0x40822a01u,0x0u,0x48822b01u,0x0u,0x40822c01u,0x0u,0x48822d01u,0x0u,
 0x48881801u,0x0u,0x40881901u,0x0u,0x40881a01u,0x0u,0x48881b01u,0x0u,
 0x40881c01u,0x0u,0x48881d01u,0x0u,0x48881e01u,0x0u,0x48889901u,0x0u,
 0x4088f101u,0x1u,0x48ab0101u,0x0u,0x48ab0201u,0x0u,0x48ab2301u,0x0u,
 0x48b18201u,0x4u,0x40b18301u,0x0u,0x48980b01u,0x800280u,0x409b0001u,0x3f00u,
 0x48813001u,0x9510840u,0x40813101u,0xa62u,0x40ae0f01u,0x3fu,0x40ab0901u,0x0u,
 0x48b18201u,0x0u,0x40a9a801u,0x0u,0x40ab0001u,0x5u,0x48a00901u,0x3u,
 0x48881101u,0x10u,0x40821301u,0x2u,0x48881801u,0x0u,0x40931001u,0x0u,
 0x48931201u,0x0u,0x48930501u,0x1u,0x40b18301u,0x0u,0x40823401u,0x0u,
 0x40b30901u,0x10a2u,0x40a9cb01u,0xfcu,0x40a00701u,0x0u,0x40886401u,0x0u,
 0x48aa0c01u,0x0u,0x48b30202u,0x804200u,0x0u,0x40b18002u,0x804200u,0x0u,
 0x40981401u,0x40000u,0x48981501u,0x4040u,0x40a98001u,0x0u,0x40a82701u,0x102u,
 0x70dc8012u,0x9314u,0xc000u,0x9315u,0xb88000u,0x9b16u,0xc000u,0x9316u,
 0x6000u,0x9317u,0xb64000u,0x9b17u,0x6000u,0x9319u,0xbd0000u,0x9318u,
 0x8000u,0x9b18u,0x8000u,
};
static constexpr uint32_t Ace6FillBoVa[]={
 0x800000u,0x808000u,0x828000u,0x82c000u,0x83c000u,
};
static constexpr uint32_t Ace6FillBoBytes[]={
 0x8000u,0x20000u,0x4000u,0x10000u,0x4000u,
};
static constexpr uint32_t Ace6FillCodeOffsets[]={
 0x0u,0x330u,0x530u,
};
static constexpr uint32_t Ace6FillCodeBytes[]={
 0x32cu,0x1f4u,0x1dcu,
};
#endif

/* Input: hakios/devices/ace6/gpu/generated/TurnipCopyGolden.h */
/* SPDX-License-Identifier: MIT */
/* Generated from qualified V126 streams; one standard-copy diagnostic only. */
#ifndef ACE6_TURNIP_COPY_GOLDEN_H
#define ACE6_TURNIP_COPY_GOLDEN_H
#include <stdint.h>
static constexpr uint32_t Ace6CopyOriginal[]={
 0x70970001u,0x3u,0x70460001u,0x19u,0x70460001u,0x18u,0x70460001u,0x28u,
 0x70460001u,0x33u,0x70268000u,0x48ab1f01u,0x3fu,0x70268000u,0x48822801u,0x0u,
 0x40822901u,0x0u,0x40822a01u,0x0u,0x48822b01u,0x0u,0x40822c01u,0x0u,
 0x48822d01u,0x0u,0x48881801u,0x0u,0x40881901u,0x0u,0x40881a01u,0x0u,
 0x48881b01u,0x0u,0x40881c01u,0x0u,0x48881d01u,0x0u,0x48881e01u,0x0u,
 0x48889901u,0x0u,0x4088f101u,0x1u,0x48ab0101u,0x0u,0x48ab0201u,0x0u,
 0x48ab2301u,0x0u,0x48b18201u,0x4u,0x40b18301u,0x0u,0x48980b01u,0x800280u,
 0x409b0001u,0x3f00u,0x48813001u,0x9510840u,0x40813101u,0xa62u,0x40ae0f01u,0x3fu,
 0x40ab0901u,0x0u,0x48b18201u,0x0u,0x40a9a801u,0x0u,0x40ab0001u,0x5u,
 0x48a00901u,0x3u,0x48881101u,0x10u,0x40821301u,0x2u,0x48881801u,0x0u,
 0x40931001u,0x0u,0x48931201u,0x0u,0x48930501u,0x1u,0x40b18301u,0x0u,
 0x40823401u,0x0u,0x40b30901u,0x10a2u,0x40a9cb01u,0xfcu,0x40a00701u,0x0u,
 0x40886401u,0x0u,0x48aa0c01u,0x0u,0x48b30202u,0x804200u,0x0u,0x40b18002u,
 0x804200u,0x0u,0x40981401u,0x40000u,0x48981501u,0x4040u,0x40a98001u,0x0u,
 0x40a82701u,0x102u,0x40931301u,0x0u,0x488c3401u,0x0u,0x4088e501u,0x87009f0u,
 0x70dc8012u,0x9314u,0x20000u,0x9315u,0xb10000u,0x9b16u,0x20000u,0x9316u,
 0x10000u,0x9317u,0xab0000u,0x9b17u,0x10000u,0x9319u,0xbd0000u,0x9318u,
 0x8000u,0x9b18u,0x8000u,0x70438003u,0x40000u,0x0u,0x0u,0x709b0002u,
 0x2u,0x1u,0x70970001u,0x8000001u,0x70d58003u,0x828000u,0x0u,0x10007du,
 0x70970001u,0x2u,0x70d58003u,0x8281f4u,0x0u,0x100077u,0x70970001u,0x3u,
 0x70b98003u,0x82000000u,0x18u,0x10u,0x70d58003u,0x0u,0x0u,0x0u,
 0x70d58003u,0x0u,0x0u,0x200000u,0x70970001u,0x8000001u,0x488c0101u,0x0u,
 0x408c0001u,0x7f08300u,0x40850001u,0x7f08300u,0x48b2d201u,0x20000000u,0x40a9bf01u,0xf41cu,
 0x48b2c085u,0x500083u,0x8400u,0x82d000u,0x0u,0x0u,0x408c1704u,0x83u,
 0x83e000u,0x0u,0x0u,0x40850502u,0x0u,0x3ffu,0x48850104u,0x0u,
 0x3ff00u,0x0u,0x0u,0x702c0001u,0x3u,0x70460001u,0x21u,0x70460001u,
 0x20u,
};
static constexpr uint32_t Ace6CopyPrivate[]={
 0x70970001u,0x3u,0x70460001u,0x19u,0x70460001u,0x18u,0x70460001u,0x28u,
 0x70460001u,0x33u,0x70268000u,0x48ab1f01u,0x3fu,0x70268000u,0x48822801u,0x0u,
 0x40822901u,0x0u,0x40822a01u,0x0u,0x48822b01u,0x0u,0x40822c01u,0x0u,
 0x48822d01u,0x0u,0x48881801u,0x0u,0x40881901u,0x0u,0x40881a01u,0x0u,
 0x48881b01u,0x0u,0x40881c01u,0x0u,0x48881d01u,0x0u,0x48881e01u,0x0u,
 0x48889901u,0x0u,0x4088f101u,0x1u,0x48ab0101u,0x0u,0x48ab0201u,0x0u,
 0x48ab2301u,0x0u,0x48b18201u,0x4u,0x40b18301u,0x0u,0x48980b01u,0x800280u,
 0x409b0001u,0x3f00u,0x48813001u,0x9510840u,0x40813101u,0xa62u,0x40ae0f01u,0x3fu,
 0x40ab0901u,0x0u,0x48b18201u,0x0u,0x40a9a801u,0x0u,0x40ab0001u,0x5u,
 0x48a00901u,0x3u,0x48881101u,0x10u,0x40821301u,0x2u,0x48881801u,0x0u,
 0x40931001u,0x0u,0x48931201u,0x0u,0x48930501u,0x1u,0x40b18301u,0x0u,
 0x40823401u,0x0u,0x40b30901u,0x10a2u,0x40a9cb01u,0xfcu,0x40a00701u,0x0u,
 0x40886401u,0x0u,0x48aa0c01u,0x0u,0x48b30202u,0x804200u,0x0u,0x40b18002u,
 0x804200u,0x0u,0x40981401u,0x40000u,0x48981501u,0x4040u,0x40a98001u,0x0u,
 0x40a82701u,0x102u,0x40931301u,0x0u,0x488c3401u,0x0u,0x4088e501u,0x87009f0u,
 0x70dc8012u,0x9314u,0x20000u,0x9315u,0xb10000u,0x9b16u,0x20000u,0x9316u,
 0x10000u,0x9317u,0xab0000u,0x9b17u,0x10000u,0x9319u,0xbd0000u,0x9318u,
 0x8000u,0x9b18u,0x8000u,0x70438003u,0x40000u,0x0u,0x0u,0x709b0002u,
 0x2u,0x1u,0x70970001u,0x8000001u,0x70d58003u,0xff0350u,0x0u,0x10007du,
 0x70970001u,0x2u,0x70d58003u,0xff0550u,0x0u,0x100077u,0x70970001u,0x3u,
 0x70b98003u,0x82000000u,0x18u,0x10u,0x70d58003u,0x0u,0x0u,0x0u,
 0x70d58003u,0x0u,0x0u,0x200000u,0x70970001u,0x8000001u,0x488c0101u,0x0u,
 0x408c0001u,0x7f08300u,0x40850001u,0x7f08300u,0x48b2d201u,0x20000000u,0x40a9bf01u,0xf41cu,
 0x48b2c085u,0x500083u,0x8400u,0x82d000u,0x0u,0x0u,0x408c1704u,0x83u,
 0x83e000u,0x0u,0x0u,0x40850502u,0x0u,0x3ffu,0x48850104u,0x0u,
 0x3ff00u,0x0u,0x0u,0x702c0001u,0x3u,0x70460001u,0x21u,0x70460001u,
 0x20u,0x0u,0x0u,0x0u,0x48822801u,0x0u,0x40822901u,0x0u,
 0x40822a01u,0x0u,0x48822b01u,0x0u,0x40822c01u,0x0u,0x48822d01u,0x0u,
 0x48881801u,0x0u,0x40881901u,0x0u,0x40881a01u,0x0u,0x48881b01u,0x0u,
 0x40881c01u,0x0u,0x48881d01u,0x0u,0x48881e01u,0x0u,0x48889901u,0x0u,
 0x4088f101u,0x1u,0x48ab0101u,0x0u,0x48ab0201u,0x0u,0x48ab2301u,0x0u,
 0x48b18201u,0x4u,0x40b18301u,0x0u,0x48980b01u,0x800280u,0x409b0001u,0x3f00u,
 0x48813001u,0x9510840u,0x40813101u,0xa62u,0x40ae0f01u,0x3fu,0x40ab0901u,0x0u,
 0x48b18201u,0x0u,0x40a9a801u,0x0u,0x40ab0001u,0x5u,0x48a00901u,0x3u,
 0x48881101u,0x10u,0x40821301u,0x2u,0x48881801u,0x0u,0x40931001u,0x0u,
 0x48931201u,0x0u,0x48930501u,0x1u,0x40b18301u,0x0u,0x40823401u,0x0u,
 0x40b30901u,0x10a2u,0x40a9cb01u,0xfcu,0x40a00701u,0x0u,0x40886401u,0x0u,
 0x48aa0c01u,0x0u,0x48b30202u,0x804200u,0x0u,0x40b18002u,0x804200u,0x0u,
 0x40981401u,0x40000u,0x48981501u,0x4040u,0x40a98001u,0x0u,0x40a82701u,0x102u,
 0x4088e501u,0x9cccb4cu,0x70dc8012u,0x9314u,0xc000u,0x9315u,0xb88000u,0x9b16u,
 0xc000u,0x9316u,0x6000u,0x9317u,0xb64000u,0x9b17u,0x6000u,0x9319u,
 0xbd0000u,0x9318u,0x8000u,0x9b18u,0x8000u,0x48881201u,0x0u,0x4888e401u,
 0x1u,0x0u,0x0u,0x0u,0x48822801u,0x0u,0x40822901u,0x0u,
 0x40822a01u,0x0u,0x48822b01u,0x0u,0x40822c01u,0x0u,0x48822d01u,0x0u,
 0x48881801u,0x0u,0x40881901u,0x0u,0x40881a01u,0x0u,0x48881b01u,0x0u,
 0x40881c01u,0x0u,0x48881d01u,0x0u,0x48881e01u,0x0u,0x48889901u,0x0u,
 0x4088f101u,0x1u,0x48ab0101u,0x0u,0x48ab0201u,0x0u,0x48ab2301u,0x0u,
 0x48b18201u,0x4u,0x40b18301u,0x0u,0x48980b01u,0x800280u,0x409b0001u,0x3f00u,
 0x48813001u,0x9510840u,0x40813101u,0xa62u,0x40ae0f01u,0x3fu,0x40ab0901u,0x0u,
 0x48b18201u,0x0u,0x40a9a801u,0x0u,0x40ab0001u,0x5u,0x48a00901u,0x3u,
 0x48881101u,0x10u,0x40821301u,0x2u,0x48881801u,0x0u,0x40931001u,0x0u,
 0x48931201u,0x0u,0x48930501u,0x1u,0x40b18301u,0x0u,0x40823401u,0x0u,
 0x40b30901u,0x10a2u,0x40a9cb01u,0xfcu,0x40a00701u,0x0u,0x40886401u,0x0u,
 0x48aa0c01u,0x0u,0x48b30202u,0x804200u,0x0u,0x40b18002u,0x804200u,0x0u,
 0x40981401u,0x40000u,0x48981501u,0x4040u,0x40a98001u,0x0u,0x40a82701u,0x102u,
 0x70dc8012u,0x9314u,0xc000u,0x9315u,0xb88000u,0x9b16u,0xc000u,0x9316u,
 0x6000u,0x9317u,0xb64000u,0x9b17u,0x6000u,0x9319u,0xbd0000u,0x9318u,
 0x8000u,0x9b18u,0x8000u,
};
static constexpr uint32_t Ace6CopyBoVa[]={
 0x800000u,0x808000u,0x828000u,0x82c000u,0x83c000u,0x84c000u,
};
static constexpr uint32_t Ace6CopyBoBytes[]={
 0x8000u,0x20000u,0x4000u,0x10000u,0x10000u,0x4000u,
};
static constexpr uint32_t Ace6CopyCodeOffsets[]={
 0x0u,0x350u,0x550u,
};
static constexpr uint32_t Ace6CopyCodeBytes[]={
 0x344u,0x1f4u,0x1dcu,
};
#endif

/* Input: hakios/devices/ace6/gpu/generated/TurnipRenderGolden.h */
/* SPDX-License-Identifier: MIT */
/* Exact qualified V128 offscreen fixture; sparse original backing plus audited pointer relocations. */
#ifndef ACE6_TURNIP_RENDER_GOLDEN_H
#define ACE6_TURNIP_RENDER_GOLDEN_H
#include <stdint.h>
struct Ace6RenderSparseWord {uint32_t index,value;};
static constexpr Ace6RenderSparseWord Ace6RenderInput[]={
 {0x1u,0x204cc003u},
 {0x2u,0x3f800000u},
 {0x3u,0x204cc004u},
 {0x4u,0x10u},
 {0x5u,0x202cc007u},
 {0x6u,0x30001004u},
 {0x7u,0x64800901u},
 {0x8u,0x30021006u},
 {0x9u,0x64800905u},
 {0xbu,0x3000000u},
 {0x20u,0x6u},
 {0x21u,0x3820000u},
 {0x22u,0x5u},
 {0x23u,0x2820000u},
 {0x24u,0xfffffffu},
 {0x25u,0x204cc0c0u},
 {0x27u,0x1000u},
 {0x28u,0x1800180u},
 {0x29u,0xc7060020u},
 {0x2bu,0x14021000u},
 {0x2cu,0x10200400u},
 {0x2du,0x4b900000u},
 {0x2fu,0x204cc008u},
 {0x30u,0x3f800000u},
 {0x31u,0x204cc009u},
 {0x33u,0x204cc005u},
 {0x35u,0x200u},
 {0x36u,0x67b000u},
 {0x37u,0xc0260001u},
 {0x38u,0x401u},
 {0x39u,0x300cc006u},
 {0x3au,0x402u},
 {0x3bu,0x200cc007u},
 {0x3du,0x3000000u},
 {0x60u,0x3u},
 {0x61u,0x202cc001u},
 {0x62u,0x2u},
 {0x63u,0x202cc004u},
 {0x64u,0x3f800000u},
 {0x65u,0x204cc005u},
 {0x66u,0x30001004u},
 {0x67u,0x64800902u},
 {0x69u,0x3000000u},
 {0x80u,0x2000u},
 {0x81u,0x473080fcu},
 {0x83u,0x13000000u},
 {0xa0u,0x4002000u},
 {0xa1u,0x47308a02u},
 {0xa3u,0x500u},
 {0xa4u,0x5u},
 {0xa5u,0xa0c15f05u},
 {0xa7u,0x13000000u},
 {0xc0u,0x4002000u},
 {0xc1u,0x47308904u},
 {0xc2u,0x404u},
 {0xc3u,0x2008c003u},
 {0xc6u,0x404u},
 {0xc7u,0x20054904u},
 {0xc9u,0x500u},
 {0xcau,0x3u},
 {0xcbu,0xe4050006u},
 {0xccu,0x9u},
 {0xcdu,0xa0805f06u},
 {0xcfu,0x13000000u},
 {0xe1u,0x3000000u},
 {0x101u,0x202cc000u},
 {0x102u,0x1u},
 {0x103u,0x202cc001u},
 {0x104u,0x2u},
 {0x105u,0x202cc002u},
 {0x106u,0x3u},
 {0x107u,0x202cc003u},
 {0x109u,0x3000000u},
 {0x121u,0x202cc000u},
 {0x122u,0x1u},
 {0x123u,0x202cc001u},
 {0x124u,0x2u},
 {0x125u,0x202cc002u},
 {0x126u,0x3u},
 {0x127u,0x202cc003u},
 {0x128u,0x4u},
 {0x129u,0x202cc004u},
 {0x12au,0x5u},
 {0x12bu,0x202cc005u},
 {0x12cu,0x6u},
 {0x12du,0x202cc006u},
 {0x12eu,0x7u},
 {0x12fu,0x202cc007u},
 {0x131u,0x3000000u},
 {0x141u,0x202cc000u},
 {0x142u,0x1u},
 {0x143u,0x202cc001u},
 {0x144u,0x2u},
 {0x145u,0x202cc002u},
 {0x146u,0x3u},
 {0x147u,0x202cc003u},
 {0x148u,0x4u},
 {0x149u,0x202cc004u},
 {0x14au,0x5u},
 {0x14bu,0x202cc005u},
 {0x14cu,0x6u},
 {0x14du,0x202cc006u},
 {0x14eu,0x7u},
 {0x14fu,0x202cc007u},
 {0x150u,0x8u},
 {0x151u,0x202cc008u},
 {0x152u,0x9u},
 {0x153u,0x202cc009u},
 {0x154u,0xau},
 {0x155u,0x202cc00au},
 {0x156u,0xbu},
 {0x157u,0x202cc00bu},
 {0x159u,0x3000000u},
 {0x181u,0x202cc000u},
 {0x182u,0x1u},
 {0x183u,0x202cc001u},
 {0x184u,0x2u},
 {0x185u,0x202cc002u},
 {0x186u,0x3u},
 {0x187u,0x202cc003u},
 {0x188u,0x4u},
 {0x189u,0x202cc004u},
 {0x18au,0x5u},
 {0x18bu,0x202cc005u},
 {0x18cu,0x6u},
 {0x18du,0x202cc006u},
 {0x18eu,0x7u},
 {0x18fu,0x202cc007u},
 {0x190u,0x8u},
 {0x191u,0x202cc008u},
 {0x192u,0x9u},
 {0x193u,0x202cc009u},
 {0x194u,0xau},
 {0x195u,0x202cc00au},
 {0x196u,0xbu},
 {0x197u,0x202cc00bu},
 {0x198u,0xcu},
 {0x199u,0x202cc00cu},
 {0x19au,0xdu},
 {0x19bu,0x202cc00du},
 {0x19cu,0xeu},
 {0x19du,0x202cc00eu},
 {0x19eu,0xfu},
 {0x19fu,0x202cc00fu},
 {0x1a1u,0x3000000u},
 {0x1c1u,0x202cc000u},
 {0x1c2u,0x1u},
 {0x1c3u,0x202cc001u},
 {0x1c4u,0x2u},
 {0x1c5u,0x202cc002u},
 {0x1c6u,0x3u},
 {0x1c7u,0x202cc003u},
 {0x1c8u,0x4u},
 {0x1c9u,0x202cc004u},
 {0x1cau,0x5u},
 {0x1cbu,0x202cc005u},
 {0x1ccu,0x6u},
 {0x1cdu,0x202cc006u},
 {0x1ceu,0x7u},
 {0x1cfu,0x202cc007u},
 {0x1d0u,0x8u},
 {0x1d1u,0x202cc008u},
 {0x1d2u,0x9u},
 {0x1d3u,0x202cc009u},
 {0x1d4u,0xau},
 {0x1d5u,0x202cc00au},
 {0x1d6u,0xbu},
 {0x1d7u,0x202cc00bu},
 {0x1d8u,0xcu},
 {0x1d9u,0x202cc00cu},
 {0x1dau,0xdu},
 {0x1dbu,0x202cc00du},
 {0x1dcu,0xeu},
 {0x1ddu,0x202cc00eu},
 {0x1deu,0xfu},
 {0x1dfu,0x202cc00fu},
 {0x1e0u,0x10u},
 {0x1e1u,0x202cc010u},
 {0x1e2u,0x11u},
 {0x1e3u,0x202cc011u},
 {0x1e4u,0x12u},
 {0x1e5u,0x202cc012u},
 {0x1e6u,0x13u},
 {0x1e7u,0x202cc013u},
 {0x1e9u,0x3000000u},
 {0x201u,0x202cc000u},
 {0x202u,0x1u},
 {0x203u,0x202cc001u},
 {0x204u,0x2u},
 {0x205u,0x202cc002u},
 {0x206u,0x3u},
 {0x207u,0x202cc003u},
 {0x208u,0x4u},
 {0x209u,0x202cc004u},
 {0x20au,0x5u},
 {0x20bu,0x202cc005u},
 {0x20cu,0x6u},
 {0x20du,0x202cc006u},
 {0x20eu,0x7u},
 {0x20fu,0x202cc007u},
 {0x210u,0x8u},
 {0x211u,0x202cc008u},
 {0x212u,0x9u},
 {0x213u,0x202cc009u},
 {0x214u,0xau},
 {0x215u,0x202cc00au},
 {0x216u,0xbu},
 {0x217u,0x202cc00bu},
 {0x218u,0xcu},
 {0x219u,0x202cc00cu},
 {0x21au,0xdu},
 {0x21bu,0x202cc00du},
 {0x21cu,0xeu},
 {0x21du,0x202cc00eu},
 {0x21eu,0xfu},
 {0x21fu,0x202cc00fu},
 {0x220u,0x10u},
 {0x221u,0x202cc010u},
 {0x222u,0x11u},
 {0x223u,0x202cc011u},
 {0x224u,0x12u},
 {0x225u,0x202cc012u},
 {0x226u,0x13u},
 {0x227u,0x202cc013u},
 {0x228u,0x14u},
 {0x229u,0x202cc014u},
 {0x22au,0x15u},
 {0x22bu,0x202cc015u},
 {0x22cu,0x16u},
 {0x22du,0x202cc016u},
 {0x22eu,0x17u},
 {0x22fu,0x202cc017u},
 {0x231u,0x3000000u},
 {0x241u,0x202cc000u},
 {0x242u,0x1u},
 {0x243u,0x202cc001u},
 {0x244u,0x2u},
 {0x245u,0x202cc002u},
 {0x246u,0x3u},
 {0x247u,0x202cc003u},
 {0x248u,0x4u},
 {0x249u,0x202cc004u},
 {0x24au,0x5u},
 {0x24bu,0x202cc005u},
 {0x24cu,0x6u},
 {0x24du,0x202cc006u},
 {0x24eu,0x7u},
 {0x24fu,0x202cc007u},
 {0x250u,0x8u},
 {0x251u,0x202cc008u},
 {0x252u,0x9u},
 {0x253u,0x202cc009u},
 {0x254u,0xau},
 {0x255u,0x202cc00au},
 {0x256u,0xbu},
 {0x257u,0x202cc00bu},
 {0x258u,0xcu},
 {0x259u,0x202cc00cu},
 {0x25au,0xdu},
 {0x25bu,0x202cc00du},
 {0x25cu,0xeu},
 {0x25du,0x202cc00eu},
 {0x25eu,0xfu},
 {0x25fu,0x202cc00fu},
 {0x260u,0x10u},
 {0x261u,0x202cc010u},
 {0x262u,0x11u},
 {0x263u,0x202cc011u},
 {0x264u,0x12u},
 {0x265u,0x202cc012u},
 {0x266u,0x13u},
 {0x267u,0x202cc013u},
 {0x268u,0x14u},
 {0x269u,0x202cc014u},
 {0x26au,0x15u},
 {0x26bu,0x202cc015u},
 {0x26cu,0x16u},
 {0x26du,0x202cc016u},
 {0x26eu,0x17u},
 {0x26fu,0x202cc017u},
 {0x270u,0x18u},
 {0x271u,0x202cc018u},
 {0x272u,0x19u},
 {0x273u,0x202cc019u},
 {0x274u,0x1au},
 {0x275u,0x202cc01au},
 {0x276u,0x1bu},
 {0x277u,0x202cc01bu},
 {0x279u,0x3000000u},
 {0x2a1u,0x202cc000u},
 {0x2a2u,0x1u},
 {0x2a3u,0x202cc001u},
 {0x2a4u,0x2u},
 {0x2a5u,0x202cc002u},
 {0x2a6u,0x3u},
 {0x2a7u,0x202cc003u},
 {0x2a8u,0x4u},
 {0x2a9u,0x202cc004u},
 {0x2aau,0x5u},
 {0x2abu,0x202cc005u},
 {0x2acu,0x6u},
 {0x2adu,0x202cc006u},
 {0x2aeu,0x7u},
 {0x2afu,0x202cc007u},
 {0x2b0u,0x8u},
 {0x2b1u,0x202cc008u},
 {0x2b2u,0x9u},
 {0x2b3u,0x202cc009u},
 {0x2b4u,0xau},
 {0x2b5u,0x202cc00au},
 {0x2b6u,0xbu},
 {0x2b7u,0x202cc00bu},
 {0x2b8u,0xcu},
 {0x2b9u,0x202cc00cu},
 {0x2bau,0xdu},
 {0x2bbu,0x202cc00du},
 {0x2bcu,0xeu},
 {0x2bdu,0x202cc00eu},
 {0x2beu,0xfu},
 {0x2bfu,0x202cc00fu},
 {0x2c0u,0x10u},
 {0x2c1u,0x202cc010u},
 {0x2c2u,0x11u},
 {0x2c3u,0x202cc011u},
 {0x2c4u,0x12u},
 {0x2c5u,0x202cc012u},
 {0x2c6u,0x13u},
 {0x2c7u,0x202cc013u},
 {0x2c8u,0x14u},
 {0x2c9u,0x202cc014u},
 {0x2cau,0x15u},
 {0x2cbu,0x202cc015u},
 {0x2ccu,0x16u},
 {0x2cdu,0x202cc016u},
 {0x2ceu,0x17u},
 {0x2cfu,0x202cc017u},
 {0x2d0u,0x18u},
 {0x2d1u,0x202cc018u},
 {0x2d2u,0x19u},
 {0x2d3u,0x202cc019u},
 {0x2d4u,0x1au},
 {0x2d5u,0x202cc01au},
 {0x2d6u,0x1bu},
 {0x2d7u,0x202cc01bu},
 {0x2d8u,0x1cu},
 {0x2d9u,0x202cc01cu},
 {0x2dau,0x1du},
 {0x2dbu,0x202cc01du},
 {0x2dcu,0x1eu},
 {0x2ddu,0x202cc01eu},
 {0x2deu,0x1fu},
 {0x2dfu,0x202cc01fu},
 {0x2e1u,0x3000000u},
 {0x1056u,0x1u},
 {0x1059u,0xffffffffu},
 {0x10c3u,0x3f800000u},
 {0x10c5u,0xffff0000u},
 {0x10c7u,0x7fff0000u},
 {0x10c9u,0x3c000000u},
 {0x10cau,0x80000000u},
 {0x10cbu,0xf000u},
 {0x10ccu,0xff000000u},
 {0x10cdu,0x7f000000u},
 {0x10ceu,0xc0000000u},
 {0x10d1u,0x3c000000u},
 {0x10e3u,0x1u},
 {0x10e9u,0x10000u},
 {0x1100u,0x3f800000u},
 {0x1101u,0x3f800000u},
 {0x1102u,0x3f800000u},
 {0x1103u,0x3f800000u},
 {0x1104u,0xffffffffu},
 {0x1105u,0xffffffffu},
 {0x1106u,0x7fff7fffu},
 {0x1107u,0x7fff7fffu},
 {0x1108u,0x3c003c00u},
 {0x1109u,0x3c003c00u},
 {0x110au,0xffffffffu},
 {0x110bu,0xffffu},
 {0x110cu,0xffffffffu},
 {0x110du,0x7f7f7f7fu},
 {0x110eu,0xffffffffu},
 {0x110fu,0xffffffu},
 {0x1110u,0x3c003c00u},
 {0x1111u,0x3c003c00u},
 {0x1120u,0x1u},
 {0x1121u,0x1u},
 {0x1122u,0x1u},
 {0x1123u,0x1u},
 {0x1128u,0x10001u},
 {0x1129u,0x10001u},
 {0x2000u,0x40a00201u},
 {0x2001u,0xfcfcu},
 {0x2020u,0x48a00302u},
 {0x2021u,0xfcfcfcfcu},
 {0x2022u,0xfcu},
 {0x2040u,0x48a00501u},
 {0x2041u,0xfcfcu},
 {0x2061u,0x3000000u},
 {0x2080u,0x70dc8018u},
 {0x2081u,0xa980u},
 {0x2082u,0x81000000u},
 {0x2083u,0x881fu},
 {0x2085u,0xab05u},
 {0x2086u,0x1u},
 {0x2087u,0xa982u},
 {0x2089u,0xa983u},
 {0x208au,0x808180u},
 {0x208bu,0xa984u},
 {0x208du,0xa985u},
 {0x208fu,0xa986u},
 {0x2091u,0xa987u},
 {0x2093u,0xa988u},
 {0x2095u,0xa9a9u},
 {0x2097u,0xaa01u},
 {0x2099u,0x48a00601u},
 {0x209bu,0x409b0601u},
 {0x209du,0x40821301u},
 {0x209eu,0x2u},
 {0x209fu,0x40a99e01u},
 {0x20a0u,0x1ff7fc8u},
 {0x20a1u,0x40a9c785u},
 {0x20a2u,0x7u},
 {0x20a3u,0xfcfcfcfcu},
 {0x20a4u,0xfcfcfcfcu},
 {0x20a5u,0xfcfcfcfcu},
 {0x20a6u,0xfcfcu},
 {0x20a7u,0x48886601u},
 {0x20a8u,0x7u},
 {0x20a9u,0x40a9ae01u},
 {0x20aau,0x300u},
 {0x20abu,0x48a9c601u},
 {0x20adu,0x48808001u},
 {0x20afu,0x48880902u},
 {0x20b2u,0x40881001u},
 {0x20b4u,0x40810201u},
 {0x20b6u,0x48810901u},
 {0x20b8u,0x48925204u},
 {0x20b9u,0xffffffffu},
 {0x20bau,0xffffffffu},
 {0x20bbu,0xffffffffu},
 {0x20bcu,0xffffffffu},
 {0x20bdu,0x48930301u},
 {0x20beu,0xff00ff00u},
 {0x20bfu,0x40a98c01u},
 {0x20c0u,0xfcfcfc00u},
 {0x20c1u,0x48a98b01u},
 {0x20c3u,0x40aa0202u},
 {0x20c6u,0x40880b01u},
 {0x20c8u,0x40880d01u},
 {0x2101u,0x3000000u},
 {0x2120u,0x70dc8018u},
 {0x2121u,0xa980u},
 {0x2122u,0x81000000u},
 {0x2123u,0x881fu},
 {0x2125u,0xab05u},
 {0x2126u,0x1u},
 {0x2127u,0xa982u},
 {0x2129u,0xa983u},
 {0x212au,0x808400u},
 {0x212bu,0xa984u},
 {0x212du,0xa985u},
 {0x212fu,0xa986u},
 {0x2131u,0xa987u},
 {0x2133u,0xa988u},
 {0x2135u,0xa9a9u},
 {0x2137u,0xaa01u},
 {0x2139u,0x48a00601u},
 {0x213bu,0x409b0601u},
 {0x213du,0x40821301u},
 {0x213eu,0x2u},
 {0x213fu,0x40a99e01u},
 {0x2140u,0x1ff7fc8u},
 {0x2141u,0x40a9c785u},
 {0x2142u,0x7u},
 {0x2143u,0xfcfcfcfcu},
 {0x2144u,0xfcfcfcfcu},
 {0x2145u,0xfcfcfcfcu},
 {0x2146u,0xfcfcu},
 {0x2147u,0x48886601u},
 {0x2148u,0x7u},
 {0x2149u,0x40a9ae01u},
 {0x214au,0x300u},
 {0x214bu,0x48a9c601u},
 {0x214du,0x48808001u},
 {0x214fu,0x48880902u},
 {0x2152u,0x40881001u},
 {0x2154u,0x40810201u},
 {0x2156u,0x48810901u},
 {0x2158u,0x48925204u},
 {0x2159u,0xffffffffu},
 {0x215au,0xffffffffu},
 {0x215bu,0xffffffffu},
 {0x215cu,0xffffffffu},
 {0x215du,0x48930301u},
 {0x215eu,0xff00ff00u},
 {0x215fu,0x40a98c01u},
 {0x2160u,0xfcfcfc00u},
 {0x2161u,0x48a98b01u},
 {0x2163u,0x40aa0202u},
 {0x2166u,0x40880b01u},
 {0x2168u,0x40880d01u},
 {0x21a0u,0x6u},
 {0x21a1u,0x3820000u},
 {0x21a2u,0x5u},
 {0x21a3u,0x2820000u},
 {0x21a5u,0x204888f5u},
 {0x21a7u,0x1000u},
 {0x21a8u,0xe78000u},
 {0x21a9u,0xc0360202u},
 {0x21abu,0x14021000u},
 {0x21acu,0x20020400u},
 {0x21adu,0x4ed00000u},
 {0x21afu,0x204cc003u},
 {0x21b0u,0x3f800000u},
 {0x21b1u,0x204cc004u},
 {0x21b4u,0x400u},
 {0x21b5u,0x200d0000u},
 {0x21b7u,0x200u},
 {0x21b8u,0x400u},
 {0x21b9u,0x201100f4u},
 {0x21bbu,0x500u},
 {0x21bcu,0xc00u},
 {0x21bdu,0x200cc001u},
 {0x21beu,0xc01u},
 {0x21bfu,0x200ce002u},
 {0x21c1u,0x3000000u},
 {0x21e0u,0xbf800000u},
 {0x21e1u,0xbf800000u},
 {0x21e4u,0x40400000u},
 {0x21e5u,0xbf800000u},
 {0x21e8u,0xbf800000u},
 {0x21e9u,0x40400000u},
 {0x2200u,0x6u},
 {0x2201u,0x3820000u},
 {0x2202u,0x5u},
 {0x2203u,0x2820000u},
 {0x2205u,0x204888f5u},
 {0x2207u,0x1000u},
 {0x2208u,0xe78000u},
 {0x2209u,0xc0360202u},
 {0x220bu,0x14021000u},
 {0x220cu,0x20020400u},
 {0x220du,0x4ed00000u},
 {0x220fu,0x204cc003u},
 {0x2210u,0x3f800000u},
 {0x2211u,0x204cc004u},
 {0x2214u,0x400u},
 {0x2215u,0x200d0000u},
 {0x2217u,0x200u},
 {0x2218u,0x400u},
 {0x2219u,0x201100f4u},
 {0x221bu,0x500u},
 {0x221cu,0xc00u},
 {0x221du,0x200cc001u},
 {0x221eu,0xc01u},
 {0x221fu,0x200ce002u},
 {0x2221u,0x3000000u},
 {0x2240u,0xbf800000u},
 {0x2241u,0xbf800000u},
 {0x2244u,0x40400000u},
 {0x2245u,0xbf800000u},
 {0x2248u,0xbf800000u},
 {0x2249u,0x40400000u},
 {0x2260u,0x70dc0016u},
 {0x2261u,0xa800u},
 {0x2262u,0x304100u},
 {0x2263u,0xa824u},
 {0x2264u,0x2u},
 {0x2265u,0xa81bu},
 {0x2267u,0xa81cu},
 {0x2268u,0x808680u},
 {0x2269u,0xa81du},
 {0x226bu,0xa81eu},
 {0x226du,0xa81fu},
 {0x226fu,0xa820u},
 {0x2271u,0xa821u},
 {0x2273u,0xa825u},
 {0x2275u,0xa82du},
 {0x2277u,0x409b0901u},
 {0x2278u,0x6u},
 {0x2279u,0x40a00801u},
 {0x227au,0x6u},
 {0x227bu,0x40931a01u},
 {0x227cu,0x6u},
 {0x227du,0x4090c101u},
 {0x227fu,0x48a00001u},
 {0x2281u,0x409b0c01u},
 {0x2282u,0x40u},
 {0x2283u,0x40a00101u},
 {0x2284u,0xfcfcfc00u},
 {0x2285u,0x70328005u},
 {0x2286u,0x608001u},
 {0x2289u,0x808780u},
 {0x228au,0x80000u},
 {0x228bu,0x70dc0016u},
 {0x228cu,0xa800u},
 {0x228du,0x304100u},
 {0x228eu,0xa824u},
 {0x228fu,0x2u},
 {0x2290u,0xa81bu},
 {0x2292u,0xa81cu},
 {0x2293u,0x808800u},
 {0x2294u,0xa81du},
 {0x2296u,0xa81eu},
 {0x2298u,0xa81fu},
 {0x229au,0xa820u},
 {0x229cu,0xa821u},
 {0x229eu,0xa825u},
 {0x22a0u,0xa82du},
 {0x22a2u,0x409b0901u},
 {0x22a3u,0x6u},
 {0x22a4u,0x40a00801u},
 {0x22a5u,0x6u},
 {0x22a6u,0x40931a01u},
 {0x22a7u,0x6u},
 {0x22a8u,0x4090c101u},
 {0x22aau,0x48a00001u},
 {0x22acu,0x409b0c01u},
 {0x22adu,0x40u},
 {0x22aeu,0x40a00101u},
 {0x22afu,0xfcfcfc00u},
 {0x22b0u,0x70328005u},
 {0x22b1u,0x608001u},
 {0x22b4u,0x808900u},
 {0x22b5u,0x80000u},
 {0x22b6u,0x70dc8006u},
 {0x22b7u,0x9180u},
 {0x22b9u,0x9304u},
 {0x22bbu,0x9b0bu},
 {0x22bdu,0x70dc8012u},
 {0x22beu,0xa803u},
 {0x22bfu,0xf01u},
 {0x22c0u,0xa813u},
 {0x22c2u,0x9300u},
 {0x22c3u,0xff0004u},
 {0x22c4u,0x9307u},
 {0x22c5u,0xffff00u},
 {0x22c6u,0x8201u},
 {0x22c8u,0x9b02u},
 {0x22c9u,0x4u},
 {0x22cau,0xa802u},
 {0x22cbu,0x1u},
 {0x22ccu,0x930au},
 {0x22cdu,0xffffffu},
 {0x22ceu,0x820eu},
 {0x2400u,0x8u},
 {0x2401u,0x3820000u},
 {0x2402u,0x7u},
 {0x2403u,0x2820000u},
 {0x2404u,0x3d800000u},
 {0x2405u,0x204cc0c0u},
 {0x2407u,0x1000u},
 {0x2408u,0x1800180u},
 {0x2409u,0xc7060000u},
 {0x240bu,0xe4158002u},
 {0x240cu,0x3f800000u},
 {0x240du,0xe4158003u},
 {0x240fu,0x14021000u},
 {0x2411u,0x8000002u},
 {0x2412u,0x400u},
 {0x2413u,0x200c4900u},
 {0x2415u,0x100u},
 {0x2416u,0x10000400u},
 {0x2417u,0x40700900u},
 {0x2419u,0x100u},
 {0x241au,0x400u},
 {0x241bu,0x2004c900u},
 {0x241du,0x200u},
 {0x241eu,0x4010400u},
 {0x241fu,0x43f80800u},
 {0x2420u,0x20080400u},
 {0x2421u,0x43980800u},
 {0x2422u,0x20000400u},
 {0x2423u,0x42bd4800u},
 {0x2424u,0x2001u},
 {0x2425u,0x42400008u},
 {0x2426u,0x400u},
 {0x2427u,0x20084006u},
 {0x2429u,0x100u},
 {0x242au,0x408u},
 {0x242bu,0x20084005u},
 {0x242du,0x3000000u},
 {0x2440u,0x70dc8018u},
 {0x2441u,0xa980u},
 {0x2442u,0x91004100u},
 {0x2443u,0x881fu},
 {0x2445u,0xab05u},
 {0x2446u,0x2u},
 {0x2447u,0xa982u},
 {0x2449u,0xa983u},
 {0x244au,0x809000u},
 {0x244bu,0xa984u},
 {0x244du,0xa985u},
 {0x244fu,0xa986u},
 {0x2451u,0xa987u},
 {0x2453u,0xa988u},
 {0x2455u,0xa9a9u},
 {0x2457u,0xaa01u},
 {0x2459u,0x48a00601u},
 {0x245bu,0x409b0601u},
 {0x245du,0x40821301u},
 {0x245eu,0x2u},
 {0x245fu,0x40a99e01u},
 {0x2460u,0x1ff7fc8u},
 {0x2461u,0x40a9c785u},
 {0x2462u,0x7u},
 {0x2463u,0xfcfcfcfcu},
 {0x2464u,0xfcfcfcfcu},
 {0x2465u,0x200fcfcu},
 {0x2466u,0xfcfcu},
 {0x2467u,0x48886601u},
 {0x2468u,0x7u},
 {0x2469u,0x40a9ae01u},
 {0x246au,0x304u},
 {0x246bu,0x48a9c601u},
 {0x246du,0x48808001u},
 {0x246eu,0xc0u},
 {0x246fu,0x48880902u},
 {0x2470u,0xc0u},
 {0x2472u,0x40881001u},
 {0x2474u,0x40810201u},
 {0x2476u,0x48810901u},
 {0x2478u,0x48925204u},
 {0x2479u,0xffffffffu},
 {0x247au,0xffffffffu},
 {0x247bu,0xffffffffu},
 {0x247cu,0xffffffffu},
 {0x247du,0x48930301u},
 {0x247eu,0xff00ff00u},
 {0x247fu,0x40a98c01u},
 {0x2480u,0xfcfcfc00u},
 {0x2481u,0x48a98e01u},
 {0x2482u,0x5u},
 {0x2483u,0x48a98b01u},
 {0x2484u,0xfu},
 {0x2485u,0x40aa0202u},
 {0x2486u,0x1u},
 {0x2487u,0xcu},
 {0x2488u,0x40880b01u},
 {0x248au,0x40880d01u},
 {0x248bu,0xfu},
 {0x24c0u,0x70dc8018u},
 {0x24c1u,0xab00u},
 {0x24c2u,0x5u},
 {0x24c3u,0xab1fu},
 {0x24c4u,0x1fu},
 {0x24c5u,0xa827u},
 {0x24c6u,0x102u},
 {0x24c7u,0xa83fu},
 {0x24c9u,0xa867u},
 {0x24cbu,0xa898u},
 {0x24cdu,0xab03u},
 {0x24ceu,0x101u},
 {0x24cfu,0xa823u},
 {0x24d0u,0x100u},
 {0x24d1u,0xa83bu},
 {0x24d3u,0xa863u},
 {0x24d5u,0xa894u},
 {0x24d7u,0xab04u},
 {0x24d8u,0x100u},
 {0x24d9u,0x70dc8006u},
 {0x24dau,0x9180u},
 {0x24dcu,0x9304u},
 {0x24deu,0x9b0bu},
 {0x24e0u,0x70dc8012u},
 {0x24e1u,0xa803u},
 {0x24e2u,0xf01u},
 {0x24e3u,0xa813u},
 {0x24e5u,0x9300u},
 {0x24e6u,0xff0004u},
 {0x24e7u,0x9307u},
 {0x24e8u,0xffff00u},
 {0x24e9u,0x8201u},
 {0x24ebu,0x9b02u},
 {0x24ecu,0x4u},
 {0x24edu,0xa802u},
 {0x24eeu,0x1u},
 {0x24efu,0x930au},
 {0x24f0u,0xffffffu},
 {0x24f1u,0x820eu},
 {0x24f3u,0x48823001u},
 {0x24f5u,0x70dc001au},
 {0x24f6u,0x82d0u},
 {0x24f7u,0x42000000u},
 {0x24f8u,0x82d1u},
 {0x24f9u,0x42000000u},
 {0x24fau,0x82d2u},
 {0x24fbu,0x42000000u},
 {0x24fcu,0x82d3u},
 {0x24fdu,0x42000000u},
 {0x24feu,0x82d4u},
 {0x2500u,0x82d5u},
 {0x2501u,0x3f800000u},
 {0x2502u,0x8270u},
 {0x2504u,0x8271u},
 {0x2505u,0x3f003fu},
 {0x2506u,0x80c0u},
 {0x2508u,0x80c1u},
 {0x2509u,0x3f800000u},
 {0x250au,0x88b0u},
 {0x250cu,0x88c0u},
 {0x250du,0x3f800000u},
 {0x250eu,0x8205u},
 {0x250fu,0x7fdffu},
 {0x2510u,0x40824002u},
 {0x2512u,0x3f003fu},
 {0x2513u,0x40823701u},
 {0x2515u,0x40880401u},
 {0x2517u,0x48808a83u},
 {0x251bu,0x40a98901u},
 {0x251cu,0x100u},
 {0x251du,0x48886501u},
 {0x251eu,0xffff0100u},
 {0x251fu,0x40882002u},
 {0x2520u,0x780u},
 {0x2522u,0x40aa0401u},
 {0x2523u,0x780u},
 {0x2524u,0x48a98d01u},
 {0x2525u,0x1u},
 {0x2526u,0x48880c01u},
 {0x2527u,0x1u},
 {0x2528u,0x48886004u},
 {0x252du,0x48820901u},
 {0x252eu,0x2010u},
 {0x252fu,0x48820c01u},
 {0x2531u,0x48820001u},
 {0x2532u,0xe0u},
 {0x2533u,0x40930e01u},
 {0x2534u,0x3u},
 {0x2535u,0x40981201u},
 {0x2536u,0x3u},
 {0x2537u,0x48821101u},
 {0x2538u,0x3u},
 {0x2539u,0x48930601u},
 {0x253au,0x3u},
 {0x253bu,0x40930d01u},
 {0x253du,0x40880101u},
 {0x253fu,0x40808801u},
 {0x2541u,0x48a9aa01u},
 {0x2543u,0x489b0801u},
 {0x2545u,0x40820d01u},
 {0x2547u,0x48820a02u},
 {0x2548u,0xffc00001u},
 {0x2549u,0x10u},
 {0x254au,0x40888001u},
 {0x254cu,0x40808701u},
 {0x254eu,0x48888801u},
 {0x2550u,0x40888901u},
 {0x2552u,0x48888701u},
 {0x2554u,0x48887101u},
 {0x2556u,0x48808601u},
 {0x2558u,0x48887802u},
 {0x255bu,0x4088f401u},
 {0x255du,0x40a9ad01u},
 {0x255fu,0x40820801u},
 {0xa000u,0x48822801u},
 {0xa002u,0x40822901u},
 {0xa004u,0x40822a01u},
 {0xa006u,0x48822b01u},
 {0xa008u,0x40822c01u},
 {0xa00au,0x48822d01u},
 {0xa00cu,0x48881801u},
 {0xa00eu,0x40881901u},
 {0xa010u,0x40881a01u},
 {0xa012u,0x48881b01u},
 {0xa014u,0x40881c01u},
 {0xa016u,0x48881d01u},
 {0xa018u,0x48881e01u},
 {0xa01au,0x48889901u},
 {0xa01cu,0x4088f101u},
 {0xa01du,0x1u},
 {0xa01eu,0x48ab0101u},
 {0xa020u,0x48ab0201u},
 {0xa022u,0x48ab2301u},
 {0xa024u,0x48b18201u},
 {0xa025u,0x4u},
 {0xa026u,0x40b18301u},
 {0xa028u,0x48980b01u},
 {0xa029u,0x800280u},
 {0xa02au,0x409b0001u},
 {0xa02bu,0x3f00u},
 {0xa02cu,0x48813001u},
 {0xa02du,0x9510840u},
 {0xa02eu,0x40813101u},
 {0xa02fu,0xa62u},
 {0xa030u,0x40ae0f01u},
 {0xa031u,0x3fu},
 {0xa032u,0x40ab0901u},
 {0xa034u,0x48b18201u},
 {0xa036u,0x40a9a801u},
 {0xa038u,0x40ab0001u},
 {0xa039u,0x5u},
 {0xa03au,0x48a00901u},
 {0xa03bu,0x3u},
 {0xa03cu,0x48881101u},
 {0xa03du,0x10u},
 {0xa03eu,0x40821301u},
 {0xa03fu,0x2u},
 {0xa040u,0x48881801u},
 {0xa042u,0x40931001u},
 {0xa044u,0x48931201u},
 {0xa046u,0x48930501u},
 {0xa047u,0x1u},
 {0xa048u,0x40b18301u},
 {0xa04au,0x40823401u},
 {0xa04cu,0x40b30901u},
 {0xa04du,0x10a2u},
 {0xa04eu,0x40a9cb01u},
 {0xa04fu,0xfcu},
 {0xa050u,0x40a00701u},
 {0xa052u,0x40886401u},
 {0xa054u,0x48aa0c01u},
 {0xa056u,0x48b30202u},
 {0xa057u,0x804200u},
 {0xa059u,0x40b18002u},
 {0xa05au,0x804200u},
 {0xa05cu,0x40981401u},
 {0xa05du,0x40000u},
 {0xa05eu,0x48981501u},
 {0xa05fu,0x4040u},
 {0xa060u,0x40a98001u},
 {0xa062u,0x40a82701u},
 {0xa063u,0x102u},
 {0xa064u,0x4088e501u},
 {0xa065u,0x9cccb4cu},
 {0xa066u,0x70dc8012u},
 {0xa067u,0x9314u},
 {0xa068u,0xc000u},
 {0xa069u,0x9315u},
 {0xa06au,0xb88000u},
 {0xa06bu,0x9b16u},
 {0xa06cu,0xc000u},
 {0xa06du,0x9316u},
 {0xa06eu,0x6000u},
 {0xa06fu,0x9317u},
 {0xa070u,0xb64000u},
 {0xa071u,0x9b17u},
 {0xa072u,0x6000u},
 {0xa073u,0x9319u},
 {0xa074u,0xbd0000u},
 {0xa075u,0x9318u},
 {0xa076u,0x8000u},
 {0xa077u,0x9b18u},
 {0xa078u,0x8000u},
 {0xa079u,0x48881201u},
 {0xa07bu,0x4888e401u},
 {0xa07cu,0x1u},
 {0xa07du,0x48822801u},
 {0xa07fu,0x40822901u},
 {0xa081u,0x40822a01u},
 {0xa083u,0x48822b01u},
 {0xa085u,0x40822c01u},
 {0xa087u,0x48822d01u},
 {0xa089u,0x48881801u},
 {0xa08bu,0x40881901u},
 {0xa08du,0x40881a01u},
 {0xa08fu,0x48881b01u},
 {0xa091u,0x40881c01u},
 {0xa093u,0x48881d01u},
 {0xa095u,0x48881e01u},
 {0xa097u,0x48889901u},
 {0xa099u,0x4088f101u},
 {0xa09au,0x1u},
 {0xa09bu,0x48ab0101u},
 {0xa09du,0x48ab0201u},
 {0xa09fu,0x48ab2301u},
 {0xa0a1u,0x48b18201u},
 {0xa0a2u,0x4u},
 {0xa0a3u,0x40b18301u},
 {0xa0a5u,0x48980b01u},
 {0xa0a6u,0x800280u},
 {0xa0a7u,0x409b0001u},
 {0xa0a8u,0x3f00u},
 {0xa0a9u,0x48813001u},
 {0xa0aau,0x9510840u},
 {0xa0abu,0x40813101u},
 {0xa0acu,0xa62u},
 {0xa0adu,0x40ae0f01u},
 {0xa0aeu,0x3fu},
 {0xa0afu,0x40ab0901u},
 {0xa0b1u,0x48b18201u},
 {0xa0b3u,0x40a9a801u},
 {0xa0b5u,0x40ab0001u},
 {0xa0b6u,0x5u},
 {0xa0b7u,0x48a00901u},
 {0xa0b8u,0x3u},
 {0xa0b9u,0x48881101u},
 {0xa0bau,0x10u},
 {0xa0bbu,0x40821301u},
 {0xa0bcu,0x2u},
 {0xa0bdu,0x48881801u},
 {0xa0bfu,0x40931001u},
 {0xa0c1u,0x48931201u},
 {0xa0c3u,0x48930501u},
 {0xa0c4u,0x1u},
 {0xa0c5u,0x40b18301u},
 {0xa0c7u,0x40823401u},
 {0xa0c9u,0x40b30901u},
 {0xa0cau,0x10a2u},
 {0xa0cbu,0x40a9cb01u},
 {0xa0ccu,0xfcu},
 {0xa0cdu,0x40a00701u},
 {0xa0cfu,0x40886401u},
 {0xa0d1u,0x48aa0c01u},
 {0xa0d3u,0x48b30202u},
 {0xa0d4u,0x804200u},
 {0xa0d6u,0x40b18002u},
 {0xa0d7u,0x804200u},
 {0xa0d9u,0x40981401u},
 {0xa0dau,0x40000u},
 {0xa0dbu,0x48981501u},
 {0xa0dcu,0x4040u},
 {0xa0ddu,0x40a98001u},
 {0xa0dfu,0x40a82701u},
 {0xa0e0u,0x102u},
 {0xa0e1u,0x70dc8012u},
 {0xa0e2u,0x9314u},
 {0xa0e3u,0xc000u},
 {0xa0e4u,0x9315u},
 {0xa0e5u,0xb88000u},
 {0xa0e6u,0x9b16u},
 {0xa0e7u,0xc000u},
 {0xa0e8u,0x9316u},
 {0xa0e9u,0x6000u},
 {0xa0eau,0x9317u},
 {0xa0ebu,0xb64000u},
 {0xa0ecu,0x9b17u},
 {0xa0edu,0x6000u},
 {0xa0eeu,0x9319u},
 {0xa0efu,0xbd0000u},
 {0xa0f0u,0x9318u},
 {0xa0f1u,0x8000u},
 {0xa0f2u,0x9b18u},
 {0xa0f3u,0x8000u},
 {0x11000u,0x70970001u},
 {0x11001u,0x3u},
 {0x11002u,0x70460001u},
 {0x11003u,0x19u},
 {0x11004u,0x70460001u},
 {0x11005u,0x18u},
 {0x11006u,0x70460001u},
 {0x11007u,0x28u},
 {0x11008u,0x70460001u},
 {0x11009u,0x33u},
 {0x1100au,0x70268000u},
 {0x1100bu,0x48ab1f01u},
 {0x1100cu,0x3fu},
 {0x1100du,0x70268000u},
 {0x1100eu,0x48822801u},
 {0x11010u,0x40822901u},
 {0x11012u,0x40822a01u},
 {0x11014u,0x48822b01u},
 {0x11016u,0x40822c01u},
 {0x11018u,0x48822d01u},
 {0x1101au,0x48881801u},
 {0x1101cu,0x40881901u},
 {0x1101eu,0x40881a01u},
 {0x11020u,0x48881b01u},
 {0x11022u,0x40881c01u},
 {0x11024u,0x48881d01u},
 {0x11026u,0x48881e01u},
 {0x11028u,0x48889901u},
 {0x1102au,0x4088f101u},
 {0x1102bu,0x1u},
 {0x1102cu,0x48ab0101u},
 {0x1102eu,0x48ab0201u},
 {0x11030u,0x48ab2301u},
 {0x11032u,0x48b18201u},
 {0x11033u,0x4u},
 {0x11034u,0x40b18301u},
 {0x11036u,0x48980b01u},
 {0x11037u,0x800280u},
 {0x11038u,0x409b0001u},
 {0x11039u,0x3f00u},
 {0x1103au,0x48813001u},
 {0x1103bu,0x9510840u},
 {0x1103cu,0x40813101u},
 {0x1103du,0xa62u},
 {0x1103eu,0x40ae0f01u},
 {0x1103fu,0x3fu},
 {0x11040u,0x40ab0901u},
 {0x11042u,0x48b18201u},
 {0x11044u,0x40a9a801u},
 {0x11046u,0x40ab0001u},
 {0x11047u,0x5u},
 {0x11048u,0x48a00901u},
 {0x11049u,0x3u},
 {0x1104au,0x48881101u},
 {0x1104bu,0x10u},
 {0x1104cu,0x40821301u},
 {0x1104du,0x2u},
 {0x1104eu,0x48881801u},
 {0x11050u,0x40931001u},
 {0x11052u,0x48931201u},
 {0x11054u,0x48930501u},
 {0x11055u,0x1u},
 {0x11056u,0x40b18301u},
 {0x11058u,0x40823401u},
 {0x1105au,0x40b30901u},
 {0x1105bu,0x10a2u},
 {0x1105cu,0x40a9cb01u},
 {0x1105du,0xfcu},
 {0x1105eu,0x40a00701u},
 {0x11060u,0x40886401u},
 {0x11062u,0x48aa0c01u},
 {0x11064u,0x48b30202u},
 {0x11065u,0x804200u},
 {0x11067u,0x40b18002u},
 {0x11068u,0x804200u},
 {0x1106au,0x40981401u},
 {0x1106bu,0x40000u},
 {0x1106cu,0x48981501u},
 {0x1106du,0x4040u},
 {0x1106eu,0x40a98001u},
 {0x11070u,0x40a82701u},
 {0x11071u,0x102u},
 {0x11072u,0x40931301u},
 {0x11074u,0x488c3401u},
 {0x11076u,0x4088e501u},
 {0x11077u,0x87009f0u},
 {0x11078u,0x70dc8012u},
 {0x11079u,0x9314u},
 {0x1107au,0x20000u},
 {0x1107bu,0x9315u},
 {0x1107cu,0xb10000u},
 {0x1107du,0x9b16u},
 {0x1107eu,0x20000u},
 {0x1107fu,0x9316u},
 {0x11080u,0x10000u},
 {0x11081u,0x9317u},
 {0x11082u,0xab0000u},
 {0x11083u,0x9b17u},
 {0x11084u,0x10000u},
 {0x11085u,0x9319u},
 {0x11086u,0xbd0000u},
 {0x11087u,0x9318u},
 {0x11088u,0x8000u},
 {0x11089u,0x9b18u},
 {0x1108au,0x8000u},
 {0x1108bu,0x70438003u},
 {0x1108cu,0x40000u},
 {0x1108fu,0x709b0002u},
 {0x11090u,0x2u},
 {0x11091u,0x1u},
 {0x11092u,0x70970001u},
 {0x11093u,0x8000001u},
 {0x11094u,0x70d58003u},
 {0x11095u,0x828000u},
 {0x11097u,0x10007du},
 {0x11098u,0x70970001u},
 {0x11099u,0x2u},
 {0x1109au,0x70d58003u},
 {0x1109bu,0x8281f4u},
 {0x1109du,0x100077u},
 {0x1109eu,0x70970001u},
 {0x1109fu,0x3u},
 {0x110a0u,0x70b98003u},
 {0x110a1u,0x82000000u},
 {0x110a2u,0x18u},
 {0x110a3u,0x10u},
 {0x110a4u,0x70d58003u},
 {0x110a8u,0x70d58003u},
 {0x110abu,0x200000u},
 {0x110acu,0x70970001u},
 {0x110adu,0x8000001u},
 {0x110aeu,0x48821201u},
 {0x110b0u,0x40810b01u},
 {0x110b2u,0x70dc0010u},
 {0x110b3u,0x8104u},
 {0x110b5u,0x8105u},
 {0x110b7u,0x8108u},
 {0x110b9u,0x8106u},
 {0x110bbu,0x8107u},
 {0x110bdu,0x810fu},
 {0x110bfu,0x8101u},
 {0x110c1u,0x8110u},
 {0x110c3u,0x70970001u},
 {0x110c4u,0x8000001u},
 {0x110c5u,0x70b98003u},
 {0x110c6u,0x82000000u},
 {0x110c7u,0x4u},
 {0x110c9u,0x48823502u},
 {0x110cbu,0x3f003fu},
 {0x110ccu,0x48850702u},
 {0x110ceu,0x3f003fu},
 {0x110cfu,0x70dc800au},
 {0x110d0u,0x8890u},
 {0x110d2u,0x88d4u},
 {0x110d4u,0xab07u},
 {0x110d6u,0xb307u},
 {0x110d8u,0xb2d1u},
 {0x110dau,0x40823101u},
 {0x110dbu,0x30000000u},
 {0x110dcu,0x48880001u},
 {0x110ddu,0x30000000u},
 {0x110deu,0x70dc001au},
 {0x110dfu,0xb304u},
 {0x110e1u,0xb2d6u},
 {0x110e3u,0xab06u},
 {0x110e5u,0x8930u},
 {0x110e7u,0x8931u},
 {0x110e9u,0x8932u},
 {0x110ebu,0x8933u},
 {0x110edu,0x8934u},
 {0x110efu,0x8935u},
 {0x110f1u,0x8936u},
 {0x110f3u,0x8937u},
 {0x110f5u,0x8813u},
 {0x110f7u,0x8814u},
 {0x110f9u,0x4088d301u},
 {0x110fbu,0x48881201u},
 {0x110fcu,0x3ffu},
 {0x110fdu,0x4888e401u},
 {0x110ffu,0x70e50001u},
 {0x11100u,0x1u},
 {0x11101u,0x709d0001u},
 {0x11103u,0x70460001u},
 {0x11104u,0x21u},
 {0x11105u,0x70460001u},
 {0x11106u,0x19u},
 {0x11107u,0x70268000u},
 {0x11108u,0x70640001u},
 {0x11109u,0x1u},
 {0x1110au,0x70e30001u},
 {0x1110cu,0x48820601u},
 {0x1110eu,0x4888f501u},
 {0x11110u,0x70bf8003u},
 {0x11111u,0x848000u},
 {0x11113u,0x131u},
 {0x11114u,0x709d0001u},
 {0x11116u,0x48821201u},
 {0x11118u,0x40810b01u},
 {0x1111au,0x70460001u},
 {0x1111bu,0x26u},
 {0x1111cu,0x70460004u},
 {0x1111du,0x9040001u},
 {0x1111eu,0x5u},
 {0x11121u,0x70438003u},
 {0x11122u,0x40000u},
 {0x11125u,0x70460001u},
 {0x11126u,0x21u},
 {0x11127u,0x70460001u},
 {0x11128u,0x33u},
 {0x11129u,0x70268000u},
 {0x1112au,0x488c0101u},
 {0x1112cu,0x408c0001u},
 {0x1112du,0xf03000u},
 {0x1112eu,0x40850001u},
 {0x1112fu,0xf03000u},
 {0x11130u,0x48b2d201u},
 {0x11131u,0x20000000u},
 {0x11132u,0x40a9bf01u},
 {0x11133u,0xf180u},
 {0x11134u,0x48b2c085u},
 {0x11135u,0x501330u},
 {0x11136u,0x200040u},
 {0x11137u,0x82d000u},
 {0x11139u,0x800u},
 {0x1113au,0x48b2ca83u},
 {0x1113bu,0x82c000u},
 {0x1113du,0x4001u},
 {0x1113eu,0x408c1704u},
 {0x1113fu,0x30u},
 {0x11140u,0x835000u},
 {0x11142u,0x4u},
 {0x11143u,0x40850502u},
 {0x11145u,0x3f003fu},
 {0x11146u,0x48850104u},
 {0x11148u,0x3f00u},
 {0x1114au,0x3f00u},
 {0x1114bu,0x702c0001u},
 {0x1114cu,0x3u},
 {0x1114du,0x70460001u},
 {0x1114eu,0x21u},
 {0x1114fu,0x70460001u},
 {0x11150u,0x20u},
 {0x12000u,0x70c70002u},
 {0x12001u,0x3c000000u},
 {0x12002u,0x1bu},
 {0x12003u,0x4888d102u},
 {0x12005u,0x3f003fu},
 {0x12006u,0x4088df04u},
 {0x12007u,0xff000000u},
 {0x1200bu,0x4088d501u},
 {0x1200du,0x4088d001u},
 {0x1200fu,0x4088e301u},
 {0x12010u,0xf2u},
 {0x12011u,0x4888d704u},
 {0x12012u,0x1807u},
 {0x12013u,0x82d000u},
 {0x12015u,0x4u},
 {0x12016u,0x4088dc83u},
 {0x12017u,0x82c000u},
 {0x12019u,0x4001u},
 {0x1201au,0x4088d601u},
 {0x1201cu,0x70460001u},
 {0x1201du,0x1eu},
 {0x1201eu,0x70460001u},
 {0x1201fu,0x1fu},
 {0x12020u,0x48887286u},
 {0x12027u,0x40808d01u},
 {0x12029u,0x48888101u},
 {0x1202bu,0x70dc8082u},
 {0x1202cu,0x8822u},
 {0x1202du,0xb30u},
 {0x1202eu,0x8823u},
 {0x1202fu,0x4u},
 {0x12030u,0x8824u},
 {0x12031u,0x100u},
 {0x12032u,0x8825u},
 {0x12033u,0x82d000u},
 {0x12034u,0x8826u},
 {0x12036u,0x8827u},
 {0x12038u,0xa996u},
 {0x12039u,0x30u},
 {0x1203au,0x8903u},
 {0x1203bu,0x82c000u},
 {0x1203cu,0x8904u},
 {0x1203eu,0x8905u},
 {0x1203fu,0x4001u},
 {0x12040u,0x882au},
 {0x12042u,0x882bu},
 {0x12044u,0x882cu},
 {0x12046u,0x882du},
 {0x12048u,0x882eu},
 {0x1204au,0x882fu},
 {0x1204cu,0xa997u},
 {0x1204eu,0x8832u},
 {0x12050u,0x8833u},
 {0x12052u,0x8834u},
 {0x12054u,0x8835u},
 {0x12056u,0x8836u},
 {0x12058u,0x8837u},
 {0x1205au,0xa998u},
 {0x1205cu,0x883au},
 {0x1205eu,0x883bu},
 {0x12060u,0x883cu},
 {0x12062u,0x883du},
 {0x12064u,0x883eu},
 {0x12066u,0x883fu},
 {0x12068u,0xa999u},
 {0x1206au,0x8842u},
 {0x1206cu,0x8843u},
 {0x1206eu,0x8844u},
 {0x12070u,0x8845u},
 {0x12072u,0x8846u},
 {0x12074u,0x8847u},
 {0x12076u,0xa99au},
 {0x12078u,0x884au},
 {0x1207au,0x884bu},
 {0x1207cu,0x884cu},
 {0x1207eu,0x884du},
 {0x12080u,0x884eu},
 {0x12082u,0x884fu},
 {0x12084u,0xa99bu},
 {0x12086u,0x8852u},
 {0x12088u,0x8853u},
 {0x1208au,0x8854u},
 {0x1208cu,0x8855u},
 {0x1208eu,0x8856u},
 {0x12090u,0x8857u},
 {0x12092u,0xa99cu},
 {0x12094u,0x885au},
 {0x12096u,0x885bu},
 {0x12098u,0x885cu},
 {0x1209au,0x885du},
 {0x1209cu,0x885eu},
 {0x1209eu,0x885fu},
 {0x120a0u,0xa99du},
 {0x120a2u,0x8103u},
 {0x120a3u,0x30u},
 {0x120a4u,0x880eu},
 {0x120a6u,0xa9acu},
 {0x120a8u,0x880fu},
 {0x120aau,0xa98au},
 {0x120acu,0x8204u},
 {0x120aeu,0x40808e02u},
 {0x120b1u,0x48809201u},
 {0x120b3u,0x40809002u},
 {0x120b6u,0x70460001u},
 {0x120b7u,0x29u},
 {0x120b8u,0x70438006u},
 {0x120b9u,0xf220000u},
 {0x120bcu,0x10420000u},
 {0x120bfu,0x489b0101u},
 {0x120c1u,0x48930f01u},
 {0x120c3u,0x409b1201u},
 {0x120c5u,0x70dc800cu},
 {0x120c6u,0xb300u},
 {0x120c8u,0xb301u},
 {0x120c9u,0x4u},
 {0x120cau,0x8232u},
 {0x120ccu,0x8233u},
 {0x120cdu,0x4u},
 {0x120ceu,0x8802u},
 {0x120d0u,0x8803u},
 {0x120d1u,0x4u},
 {0x120d2u,0x7043805au},
 {0x120d3u,0x700019u},
 {0x120d4u,0x809300u},
 {0x120d6u,0x161002bu},
 {0x120d7u,0x808980u},
 {0x120d9u,0x2110045u},
 {0x120dau,0x808a2cu},
 {0x120dcu,0x3710002u},
 {0x120ddu,0x808000u},
 {0x120dfu,0x4710003u},
 {0x120e0u,0x808080u},
 {0x120e2u,0x5710002u},
 {0x120e3u,0x808100u},
 {0x120e5u,0x6130000u},
 {0x120e8u,0x861004cu},
 {0x120e9u,0x809100u},
 {0x120ebu,0x760001au},
 {0x120ecu,0x809364u},
 {0x120eeu,0x12700002u},
 {0x120efu,0x8093ccu},
 {0x120f1u,0xa720000u},
 {0x120f2u,0x84c034u},
 {0x120f4u,0xb700002u},
 {0x120f5u,0x84c034u},
 {0x120f7u,0xc630000u},
 {0x120fau,0x9720000u},
 {0x120fdu,0xd700003u},
 {0x120feu,0x84c000u},
 {0x12100u,0xe720000u},
 {0x12103u,0x1170000au},
 {0x12104u,0x84c00cu},
 {0x12106u,0x1370001bu},
 {0x12107u,0x8093d4u},
 {0x12109u,0x14700003u},
 {0x1210au,0x809440u},
 {0x1210cu,0x1570001du},
 {0x1210du,0x8094b4u},
 {0x1210fu,0x16700004u},
 {0x12110u,0x80945cu},
 {0x12112u,0x17700005u},
 {0x12113u,0x8094a0u},
 {0x12115u,0x1870000au},
 {0x12116u,0x809528u},
 {0x12118u,0x19700007u},
 {0x12119u,0x809550u},
 {0x1211bu,0x1a700004u},
 {0x1211cu,0x80944cu},
 {0x1211eu,0x1b720000u},
 {0x1211fu,0x8093d4u},
 {0x12121u,0x1c70000du},
 {0x12122u,0x80946cu},
 {0x12124u,0x1d720000u},
 {0x12125u,0x8093d4u},
 {0x12127u,0x1e720000u},
 {0x12128u,0x84c00cu},
 {0x1212au,0x1f700006u},
 {0x1212bu,0x80956cu},
 {0x1212du,0x70388003u},
 {0x1212eu,0xd84u},
 {0x1212fu,0x1u},
 {0x12130u,0x3u},
 {0x13000u,0x40a00e02u},
 {0x13003u,0x48821201u},
 {0x13005u,0x40810b01u},
 {0x13007u,0x40889801u},
 {0x13009u,0x48808901u},
 {0x1300bu,0x40887001u},
 {0x1300du,0x48ab1f01u},
};
static constexpr Ace6RenderSparseWord Ace6RenderRelocations[]={
 {0x208au,0xc08180u},
 {0x212au,0xc08400u},
 {0x2268u,0xc08680u},
 {0x2289u,0xc08780u},
 {0x2293u,0xc08800u},
 {0x22b4u,0xc08900u},
 {0x244au,0xc09000u},
 {0xa057u,0xc04200u},
 {0xa05au,0xc04200u},
 {0xa0d4u,0xc04200u},
 {0xa0d7u,0xc04200u},
 {0x11065u,0xc04200u},
 {0x11068u,0xc04200u},
 {0x11095u,0xc28000u},
 {0x1109bu,0xc281f4u},
 {0x11111u,0xc48000u},
 {0x120d4u,0xc09300u},
 {0x120d7u,0xc08980u},
 {0x120dau,0xc08a2cu},
 {0x120ddu,0xc08000u},
 {0x120e0u,0xc08080u},
 {0x120e3u,0xc08100u},
 {0x120e9u,0xc09100u},
 {0x120ecu,0xc09364u},
 {0x120efu,0xc093ccu},
 {0x120f2u,0xc4c034u},
 {0x120f5u,0xc4c034u},
 {0x120feu,0xc4c000u},
 {0x12104u,0xc4c00cu},
 {0x12107u,0xc093d4u},
 {0x1210au,0xc09440u},
 {0x1210du,0xc094b4u},
 {0x12110u,0xc0945cu},
 {0x12113u,0xc094a0u},
 {0x12116u,0xc09528u},
 {0x12119u,0xc09550u},
 {0x1211cu,0xc0944cu},
 {0x1211fu,0xc093d4u},
 {0x12122u,0xc0946cu},
 {0x12125u,0xc093d4u},
 {0x12128u,0xc4c00cu},
 {0x1212bu,0xc0956cu},
};
static constexpr uint32_t Ace6RenderBoVa[]={
 0x800000u,0x808000u,0x828000u,0x82c000u,0x834000u,0x844000u,0x848000u,0x84c000u,
};
static constexpr uint32_t Ace6RenderBoBytes[]={
 0x8000u,0x20000u,0x4000u,0x8000u,0x10000u,0x4000u,0x4000u,0x4000u,
};
static constexpr uint32_t Ace6RenderBoOffsets[]={
 0x0u,0x8000u,0x28000u,0x2c000u,0x34000u,0x44000u,0x48000u,0x4c000u,
};
#endif

struct Ace6TransferContract {
 bool copy;unsigned bo_count,output_index,input_index,root_bytes,target_offset,input_offset,transfer_bytes;
 const uint32_t *bo_va,*bo_bytes,*original,*private_words,*code_offsets,*code_bytes;size_t private_count;
 bool render=false;uint64_t private_iova=0xff0000;uint32_t private_bytes=4096,root_offset=0,writable_mask=0;
 const uint32_t *bo_offsets=nullptr;const Ace6RenderSparseWord *sparse_input=nullptr;size_t sparse_count=0;
 const Ace6RenderSparseWord *relocations=nullptr;size_t relocation_count=0;
 unsigned root_index=UINT32_MAX;
};
static __attribute__((unused)) inline const Ace6TransferContract &Ace6TransferContractFor(bool copy,bool render=false){
 static const Ace6TransferContract fill={false,5,3,0,812,4096,0,16384,Ace6FillBoVa,Ace6FillBoBytes,Ace6FillOriginal,Ace6FillPrivate,Ace6FillCodeOffsets,Ace6FillCodeBytes,sizeof(Ace6FillPrivate)/4};
 static const Ace6TransferContract copied={true,6,4,3,836,8192,4096,16384,Ace6CopyBoVa,Ace6CopyBoBytes,Ace6CopyOriginal,Ace6CopyPrivate,Ace6CopyCodeOffsets,Ace6CopyCodeBytes,sizeof(Ace6CopyPrivate)/4};
 static const Ace6TransferContract rendered={false,8,4,0,1348,4096,0,16384,Ace6RenderBoVa,Ace6RenderBoBytes,nullptr,nullptr,nullptr,nullptr,0,true,0xc00000,327680,0x44000,(1u<<3)|(1u<<4),Ace6RenderBoOffsets,Ace6RenderInput,sizeof(Ace6RenderInput)/sizeof(Ace6RenderInput[0]),Ace6RenderRelocations,sizeof(Ace6RenderRelocations)/sizeof(Ace6RenderRelocations[0]),5};
 return render?rendered:copy?copied:fill;
}
static __attribute__((unused)) inline uint32_t Ace6TransferCopyPattern(unsigned word){return 0xa6c00000u^(word*0x9e3779b9u);}
#endif

/* Input: hakios/devices/ace6/gpu/AutomaticSubmission.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_AUTOMATIC_SUBMISSION_H
#define ACE6_AUTOMATIC_SUBMISSION_H
/* Already included: TurnipSubmitCapture.h */
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
#include "RuntimeSubmissionPlan.h"
#else
/* Input: hakios/devices/ace6/gpu/RuntimeSubmissionPlan.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_RUNTIME_SUBMISSION_PLAN_H
#define ACE6_RUNTIME_SUBMISSION_PLAN_H
#ifndef NATIVE_ADRENO_ABI_H
/* Already included: NativeAdrenoABI.h */
#endif
/* Already included: NativeVmGeometry.h */
#ifndef ADRENO_PM4_H
/* Already included: AdrenoPM4.h */
#endif
/* Input: hakios/devices/ace6/gpu/generated/A8xxRuntimePolicy.h */
/* SPDX-License-Identifier: MIT */
/* Hardware register metadata from pinned Mesa A8xx definitions; no captured workload bytes. */
#ifndef ACE6_A8XX_RUNTIME_POLICY_H
#define ACE6_A8XX_RUNTIME_POLICY_H
#include <stdint.h>
struct Ace6RuntimeAddressRegister {uint16_t reg,alignment;uint8_t role;};
static constexpr uint32_t Ace6RuntimeScalarRegisters[]={
 0x0u,0x0u,0x0u,0x0u,0x404ffc1u,0x0u,0xffffffffu,0x0u,
 0x1ff0eu,0x30000u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0xfffffu,0xfff3f3fu,0xffffffffu,0xffff0000u,0x8000ffffu,0xffffffu,0xffff0000u,0xffffffffu,
 0xffffffffu,0xffffu,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x1ffu,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x3f0001u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x3f0005u,0x3f000fu,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0xff7fffffu,0x9f9f9f9fu,0x9f9f9f9fu,0x39f007fu,0x30303cfu,0xffff8000u,0xccffffffu,0x33007fu,
 0x4924924u,0xff0000u,0x3f0000u,0x3fu,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x24800003u,0x10f024u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x1fff07d2u,0x28000000u,0x30000u,0x1800000u,0x0u,0x0u,0x0u,0x0u,
 0x3f00ffu,0x200u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x3u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x3870e1c3u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x3cffffu,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x7fdffffu,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x11u,0x0u,0x0u,0xfff0000u,0xfff0001u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0xfff0027u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x3c0807u,0x0u,0x0u,0x0u,0x1u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x1ef3f7fu,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x1u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x802717u,0xffff001cu,0x90000u,0x18u,0x0u,0x0u,0x0u,0x0u,
 0xffffu,0x9u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0xccccc3ffu,0xccccccccu,0xccccccccu,0xccccccccu,0xffffccccu,0xffffffffu,0xffffffffu,0xffffu,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0xffff0001u,0x1e000000u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x4fffffffu,0xfe4fa0feu,0x4fffffffu,0xffff01feu,0x3fc9fffu,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0xffffff27u,0xfe4f7fffu,0xfff02fedu,0x0u,
 0x1fffu,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x40000u,
 0xf00003ffu,0xffff0008u,0xffffffffu,0xffffffffu,0xffffffffu,0xffffu,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x3ef9fffu,0xfc270000u,0x40000u,0x5a3c3fu,0xffffffffu,0xfu,0x3fu,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x3000cu,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0xc61093u,0x0u,
 0x10293u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x7fffffd5u,0xfffffu,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x9u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x9u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x1u,0x0u,0x0u,0x0u,
 0x3f0100u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
 0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,0x0u,
};
static constexpr Ace6RuntimeAddressRegister Ace6RuntimeAddressRegisters[]={
 {32912u,1u,3u}, /* GRAS_QUALITY_BUFFER_BASE */
 {33028u,256u,3u}, /* GRAS_LRZ_BUFFER_BASE */
 {33030u,64u,3u}, /* GRAS_LRZ_FAST_CLEAR_BUFFER_BASE */
 {34853u,1u,3u}, /* RB_MRT[0].BASE */
 {34861u,1u,3u}, /* RB_MRT[1].BASE */
 {34869u,1u,3u}, /* RB_MRT[2].BASE */
 {34877u,1u,3u}, /* RB_MRT[3].BASE */
 {34885u,1u,3u}, /* RB_MRT[4].BASE */
 {34893u,1u,3u}, /* RB_MRT[5].BASE */
 {34901u,1u,3u}, /* RB_MRT[6].BASE */
 {34909u,1u,3u}, /* RB_MRT[7].BASE */
 {34933u,64u,3u}, /* RB_DEPTH_BUFFER_BASE */
 {34948u,64u,3u}, /* RB_STENCIL_BUFFER_BASE */
 {35032u,64u,3u}, /* RB_RESOLVE_SYSTEM_BUFFER_BASE */
 {35036u,64u,3u}, /* RB_RESOLVE_SYSTEM_FLAG_BUFFER_BASE */
 {35072u,64u,3u}, /* RB_DEPTH_FLAG_BUFFER_BASE */
 {35075u,64u,3u}, /* RB_COLOR_FLAG_BUFFER[0].ADDR */
 {35078u,64u,3u}, /* RB_COLOR_FLAG_BUFFER[1].ADDR */
 {35081u,64u,3u}, /* RB_COLOR_FLAG_BUFFER[2].ADDR */
 {35084u,64u,3u}, /* RB_COLOR_FLAG_BUFFER[3].ADDR */
 {35087u,64u,3u}, /* RB_COLOR_FLAG_BUFFER[4].ADDR */
 {35090u,64u,3u}, /* RB_COLOR_FLAG_BUFFER[5].ADDR */
 {35093u,64u,3u}, /* RB_COLOR_FLAG_BUFFER[6].ADDR */
 {35096u,64u,3u}, /* RB_COLOR_FLAG_BUFFER[7].ADDR */
 {35111u,16u,3u}, /* RB_SAMPLE_COUNTER_BASE */
 {35864u,64u,3u}, /* RB_A2D_DEST_BUFFER_BASE */
 {35867u,64u,3u}, /* RB_A2D_DEST_BUFFER_BASE_1 */
 {35870u,64u,3u}, /* RB_A2D_DEST_BUFFER_BASE_2 */
 {35872u,64u,3u}, /* RB_A2D_DEST_FLAG_BUFFER_BASE */
 {35875u,64u,3u}, /* RB_A2D_DEST_FLAG_BUFFER_BASE_1 */
 {37250u,32u,3u}, /* VPC_SO_QUERY_BASE */
 {37252u,32u,3u}, /* VPC_SO[0].BUFFER_BASE */
 {37257u,32u,3u}, /* VPC_SO[0].FLUSH_BASE */
 {37259u,32u,3u}, /* VPC_SO[1].BUFFER_BASE */
 {37264u,32u,3u}, /* VPC_SO[1].FLUSH_BASE */
 {37266u,32u,3u}, /* VPC_SO[2].BUFFER_BASE */
 {37271u,32u,3u}, /* VPC_SO[2].FLUSH_BASE */
 {37273u,32u,3u}, /* VPC_SO[3].BUFFER_BASE */
 {37278u,32u,3u}, /* VPC_SO[3].FLUSH_BASE */
 {38402u,1u,3u}, /* VPC_CONTEXT_SWITCH_SO_SAVE_ADDR */
 {38934u,32u,3u}, /* PC_TESS_BASE */
 {40454u,1u,2u}, /* PC_DMA_BASE */
 {40462u,32u,3u}, /* PC_PVIS_STREAM_BIN_BASE */
 {40464u,32u,3u}, /* PC_DVIS_STREAM_BIN_BASE */
 {40976u,1u,2u}, /* VFD_VERTEX_BUFFER[0].BASE */
 {40980u,1u,2u}, /* VFD_VERTEX_BUFFER[1].BASE */
 {40984u,1u,2u}, /* VFD_VERTEX_BUFFER[2].BASE */
 {40988u,1u,2u}, /* VFD_VERTEX_BUFFER[3].BASE */
 {40992u,1u,2u}, /* VFD_VERTEX_BUFFER[4].BASE */
 {40996u,1u,2u}, /* VFD_VERTEX_BUFFER[5].BASE */
 {41000u,1u,2u}, /* VFD_VERTEX_BUFFER[6].BASE */
 {41004u,1u,2u}, /* VFD_VERTEX_BUFFER[7].BASE */
 {41008u,1u,2u}, /* VFD_VERTEX_BUFFER[8].BASE */
 {41012u,1u,2u}, /* VFD_VERTEX_BUFFER[9].BASE */
 {41016u,1u,2u}, /* VFD_VERTEX_BUFFER[10].BASE */
 {41020u,1u,2u}, /* VFD_VERTEX_BUFFER[11].BASE */
 {41024u,1u,2u}, /* VFD_VERTEX_BUFFER[12].BASE */
 {41028u,1u,2u}, /* VFD_VERTEX_BUFFER[13].BASE */
 {41032u,1u,2u}, /* VFD_VERTEX_BUFFER[14].BASE */
 {41036u,1u,2u}, /* VFD_VERTEX_BUFFER[15].BASE */
 {41040u,1u,2u}, /* VFD_VERTEX_BUFFER[16].BASE */
 {41044u,1u,2u}, /* VFD_VERTEX_BUFFER[17].BASE */
 {41048u,1u,2u}, /* VFD_VERTEX_BUFFER[18].BASE */
 {41052u,1u,2u}, /* VFD_VERTEX_BUFFER[19].BASE */
 {41056u,1u,2u}, /* VFD_VERTEX_BUFFER[20].BASE */
 {41060u,1u,2u}, /* VFD_VERTEX_BUFFER[21].BASE */
 {41064u,1u,2u}, /* VFD_VERTEX_BUFFER[22].BASE */
 {41068u,1u,2u}, /* VFD_VERTEX_BUFFER[23].BASE */
 {41072u,1u,2u}, /* VFD_VERTEX_BUFFER[24].BASE */
 {41076u,1u,2u}, /* VFD_VERTEX_BUFFER[25].BASE */
 {41080u,1u,2u}, /* VFD_VERTEX_BUFFER[26].BASE */
 {41084u,1u,2u}, /* VFD_VERTEX_BUFFER[27].BASE */
 {41088u,1u,2u}, /* VFD_VERTEX_BUFFER[28].BASE */
 {41092u,1u,2u}, /* VFD_VERTEX_BUFFER[29].BASE */
 {41096u,1u,2u}, /* VFD_VERTEX_BUFFER[30].BASE */
 {41100u,1u,2u}, /* VFD_VERTEX_BUFFER[31].BASE */
 {43036u,32u,1u}, /* SP_VS_BASE */
 {43039u,32u,3u}, /* SP_VS_PVT_MEM_BASE */
 {43060u,32u,1u}, /* SP_HS_BASE */
 {43063u,32u,3u}, /* SP_HS_PVT_MEM_BASE */
 {43100u,32u,1u}, /* SP_DS_BASE */
 {43103u,32u,3u}, /* SP_DS_PVT_MEM_BASE */
 {43149u,32u,1u}, /* SP_GS_BASE */
 {43152u,32u,3u}, /* SP_GS_PVT_MEM_BASE */
 {43168u,16u,4u}, /* SP_VS_SAMPLER_BASE */
 {43170u,16u,4u}, /* SP_HS_SAMPLER_BASE */
 {43172u,16u,4u}, /* SP_DS_SAMPLER_BASE */
 {43174u,16u,4u}, /* SP_GS_SAMPLER_BASE */
 {43176u,64u,4u}, /* SP_VS_TEXMEMOBJ_BASE */
 {43178u,64u,4u}, /* SP_HS_TEXMEMOBJ_BASE */
 {43180u,64u,4u}, /* SP_DS_TEXMEMOBJ_BASE */
 {43182u,64u,4u}, /* SP_GS_TEXMEMOBJ_BASE */
 {43395u,32u,1u}, /* SP_PS_BASE */
 {43398u,32u,3u}, /* SP_PS_PVT_MEM_BASE */
 {43444u,32u,1u}, /* SP_CS_BASE */
 {43447u,32u,3u}, /* SP_CS_PVT_MEM_BASE */
 {43488u,16u,4u}, /* SP_PS_SAMPLER_BASE */
 {43490u,16u,4u}, /* SP_CS_SAMPLER_BASE */
 {43492u,64u,4u}, /* SP_PS_TEXMEMOBJ_BASE */
 {43494u,64u,4u}, /* SP_CS_TEXMEMOBJ_BASE */
 {43496u,1u,5u}, /* SP_CS_BINDLESS_BASE[0].DESCRIPTOR */
 {43498u,1u,5u}, /* SP_CS_BINDLESS_BASE[1].DESCRIPTOR */
 {43500u,1u,5u}, /* SP_CS_BINDLESS_BASE[2].DESCRIPTOR */
 {43502u,1u,5u}, /* SP_CS_BINDLESS_BASE[3].DESCRIPTOR */
 {43504u,1u,5u}, /* SP_CS_BINDLESS_BASE[4].DESCRIPTOR */
 {43506u,1u,5u}, /* SP_CS_BINDLESS_BASE[5].DESCRIPTOR */
 {43508u,1u,5u}, /* SP_CS_BINDLESS_BASE[6].DESCRIPTOR */
 {43510u,1u,5u}, /* SP_CS_BINDLESS_BASE[7].DESCRIPTOR */
 {43512u,16u,2u}, /* SP_CS_UAV_BASE */
 {43786u,1u,5u}, /* SP_GFX_BINDLESS_BASE[0].DESCRIPTOR */
 {43788u,1u,5u}, /* SP_GFX_BINDLESS_BASE[1].DESCRIPTOR */
 {43790u,1u,5u}, /* SP_GFX_BINDLESS_BASE[2].DESCRIPTOR */
 {43792u,1u,5u}, /* SP_GFX_BINDLESS_BASE[3].DESCRIPTOR */
 {43794u,1u,5u}, /* SP_GFX_BINDLESS_BASE[4].DESCRIPTOR */
 {43796u,1u,5u}, /* SP_GFX_BINDLESS_BASE[5].DESCRIPTOR */
 {43798u,1u,5u}, /* SP_GFX_BINDLESS_BASE[6].DESCRIPTOR */
 {43800u,1u,5u}, /* SP_GFX_BINDLESS_BASE[7].DESCRIPTOR */
 {43802u,16u,2u}, /* SP_GFX_UAV_BASE */
 {45440u,128u,1u}, /* TPL1_CS_BORDER_COLOR_BASE */
 {45762u,1u,2u}, /* TPL1_A2D_SRC_TEXTURE_BASE */
 {45765u,16u,2u}, /* TPL1_A2D_SRC_TEXTURE_BASE_1 */
 {45768u,16u,2u}, /* TPL1_A2D_SRC_TEXTURE_BASE_2 */
 {45770u,16u,2u}, /* TPL1_A2D_SRC_TEXTURE_FLAG_BASE */
 {45826u,128u,1u}, /* TPL1_GFX_BORDER_COLOR_BASE */
 {47137u,16u,2u}, /* HLSQ_LOAD_STATE_GEOM_EXT_SRC_ADDR */
 {47521u,16u,2u}, /* HLSQ_LOAD_STATE_FRAG_EXT_SRC_ADDR */
};
static constexpr uint32_t Ace6RuntimeTimestampRegister=0x8e7u;
static constexpr uint32_t Ace6RuntimeGmemBytes=0xc00000u;
#endif

#include <string.h>
#ifndef KERNEL
#include <new>
#endif
struct Ace6RuntimeBo {uint64_t handle,iova,bytes;uint32_t permissions,roles;bool imported=false;};
/* Runtime grammar for a bounded A8xx submission subset. Hardware
 * metadata defines register kinds; no captured command, address, shader or
 * pixel oracle participates. This is not shader-ISA validation or a complete
 * Vulkan command interpreter. Persistent/heap storage only. */
class Ace6RuntimeSubmissionPlan final {
public:
 enum:unsigned {MaxBuffers=2048,MaxNodes=8192,MaxEdges=32768,MaxPatches=32768,
                MaxTables=2048,MaxPrefetches=2048,MaxTypedDescriptors=262144};
private:
 static_assert(MaxBuffers<=UINT16_MAX&&MaxNodes<=UINT16_MAX&&MaxEdges<=UINT16_MAX&&MaxPatches<=UINT16_MAX);
 static_assert((MaxNodes&(MaxNodes-1))==0&&(MaxPatches&(MaxPatches-1))==0);
 static_assert(MaxTables<=UINT16_MAX&&MaxPrefetches<=UINT16_MAX);
 static_assert((MaxTables&(MaxTables-1))==0&&(MaxPrefetches&(MaxPrefetches-1))==0);
 struct Node {uint32_t offset,bytes;uint16_t head,indegree;};
 struct Patch {uint32_t offset,value;};
 struct Edge {uint16_t next,to;};
 struct Table {uint32_t va;uint16_t next;uint8_t slot;};
 struct Prefetch {uint32_t offset,units,where;uint8_t slot,kind;};
 /* Graph lookup slots and list heads use zero for empty and one-based indices
  * for entries. The buffer order stores zero-based indices into bos_. */
 struct Workspace {
  uint16_t buffer_order[MaxBuffers];
  uint32_t snapshot_offsets[MaxBuffers];
  Node nodes[MaxNodes];Patch patches[MaxPatches];Edge edges[MaxEdges];
  uint16_t node_index[MaxNodes*2],patch_index[MaxPatches*2],queue[MaxNodes];
  Table tables[MaxTables];Prefetch prefetches[MaxPrefetches];
  uint16_t table_index[MaxTables*2],prefetch_index[MaxPrefetches*2],table_heads[8];
 };
 static_assert(sizeof(Workspace)<1024*1024);
 Workspace *workspace_=nullptr;
 unsigned edge_count_=0,current_=UINT32_MAX;
 Ace6RuntimeBo *bos_=nullptr;unsigned bos_count_=0;const unsigned char *input_=nullptr;
 void (*freeze_)(void *,unsigned)=nullptr;
 void (*freeze_packed_)(void *,unsigned,uint32_t)=nullptr;
 void *freeze_context_=nullptr;
 uint32_t user_start_=UserStart,user_bytes_=UserBytes,private_start_=PrivateStart;
 uint32_t packed_capacity_=0,packed_used_=0;
 unsigned node_count_=0,patch_count_=0;uint32_t code_=0,where_=0,detail_=0;
 static uint32_t mix(uint32_t x){x^=x>>16;x*=0x7feb352du;x^=x>>15;x*=0x846ca68bu;return x^(x>>16);}
 /* CP copies of validated CPU-authored indirect counts must read the same
  * private snapshot as EXEC_CS_INDIRECT. Defer copy-source roles until all
  * nodes and descriptors have established their immutable/data roles. */
 struct CountRange {uint64_t va;};
 CountRange count_ranges_[512]{};unsigned count_ranges_count_=0;
 bool copySources(){
  /* Revisit already validated immutable streams instead of bounding an
   * unrelated number of data-copy operands with a relocation-array limit.
   * All nodes and descriptors have established their BO roles by now. */
  for(unsigned node=0;node<node_count_;++node){
   const auto &stream=workspace_->nodes[node];uint32_t at=0;
   while(at<stream.bytes){
    const uint32_t offset=stream.offset+at;
    uint32_t type=0,id=0,n=0;
    if(!decode(offset,stream.bytes-at,type,id,n))return fail(70,offset);
    if(type==7&&id==0x73){
     const uint32_t p=offset+4,bytes=word(p)&(1u<<29)?8:4;
     for(unsigned k=1;k<=(n-3)/2;++k){
      const uint32_t operand=p+4+k*8;
      const uint64_t va=(uint64_t(word(operand+4))<<32)|word(operand);
      const int ownerIndex=owner(va,bytes);
      if(ownerIndex<0)return fail(2,operand,uint32_t(va));
      bool frozen=false;
      if(bos_[ownerIndex].roles&1)for(unsigned j=0;j<count_ranges_count_;++j){
       const uint64_t start=count_ranges_[j].va;
       if(va>=start&&va-start<12&&bytes<=12-(va-start)){frozen=true;break;}
      }
      if(!reference(operand,va,bytes,frozen?1:2,frozen))return false;
     }
    }
    at+=(n+1)*4;
   }
  }return true;
 }
 unsigned table_count_=0,prefetch_count_=0;
 bool fail(unsigned code,uint32_t where,uint32_t detail=0){if(!code_){code_=code;where_=where;detail_=detail;}return false;}
 uint32_t word(uint32_t at)const{uint32_t v=0;memcpy(&v,input_+at,4);return v;}
 void sortBufferOrder(uint64_t Ace6RuntimeBo::*key){
  auto *order=workspace_->buffer_order;
  // Sort indices in place without moving records or allocating on the submit path.
  const auto sift=[&](unsigned root,unsigned end){
   const uint16_t record=order[root];
   for(unsigned child=2*root+1;child<end;child=2*root+1){
    if(child+1<end&&bos_[order[child]].*key<bos_[order[child+1]].*key)++child;
    if(bos_[record].*key>=bos_[order[child]].*key)break;
    order[root]=order[child];
    root=child;
   }
   order[root]=record;
  };
  for(unsigned n=bos_count_/2;n>0;--n)sift(n-1,bos_count_);
  for(unsigned end=bos_count_-1;end>0;--end){
   const uint16_t last=order[end];
   order[end]=order[0];
   order[0]=last;
   sift(0,end);
  }
 }
 bool indexBuffers(){
  auto *order=workspace_->buffer_order;
  for(unsigned n=0;n<bos_count_;++n)order[n]=uint16_t(n);
  sortBufferOrder(&Ace6RuntimeBo::handle);
  for(unsigned n=1;n<bos_count_;++n){
   const unsigned previous=order[n-1],current=order[n];
   if(bos_[previous].handle==bos_[current].handle)return fail(39,previous>current?previous:current);
  }
  sortBufferOrder(&Ace6RuntimeBo::iova);
  for(unsigned n=1;n<bos_count_;++n){
   const unsigned previous=order[n-1],current=order[n];
   if(bos_[previous].iova+bos_[previous].bytes>bos_[current].iova)
    return fail(39,previous>current?previous:current);
  }
  return true;
 }
 int owner(uint64_t va,uint64_t bytes)const{
  if(!bytes)return -1;
  const auto *order=workspace_->buffer_order;
  unsigned first=0,end=bos_count_;
  while(first<end){
   const unsigned middle=first+(end-first)/2;
   if(bos_[order[middle]].iova<=va)first=middle+1;
   else end=middle;
  }
  if(!first)return -1;
  const unsigned index=order[first-1];
  const auto &bo=bos_[index];
  const uint64_t offset=va-bo.iova;
  return offset<bo.bytes&&bytes<=bo.bytes-offset?int(index):-1;
 }
 bool reference(uint32_t at,uint64_t va,uint64_t bytes,unsigned role,bool patch,unsigned tag=0,uint32_t *offset=nullptr){
  const int n=owner(va,bytes);if(n<0)return fail(2,at,uint32_t(va));auto &bo=bos_[n];
  /* Imported task pages are data only. There is no kernel snapshot to parse
   * and no imported command/shader/descriptor may reach the private image. */
  if(bo.imported&&(role&1))return fail(62,at,unsigned(n));
  if(!(bo.permissions&1)||((role&4)&&!(bo.permissions&2)))return fail(3,at,bo.permissions);
  const unsigned combined=bo.roles|role;
  /* Turnip packs shader code, state and constants into GPU-read-only
   * pipeline BOs. Code/state references use the immutable private image;
   * reads of data can still use the owned, GPU-read-only original mapping.
   * Writable or imported buffers may not mix these two roles. */
  if((combined&1)&&(combined&6)&&((combined&4)||bo.permissions!=1||bo.imported))
   return fail(4,at,unsigned(n)|(bo.roles<<8)|(role<<12)|(bo.permissions<<16));
  if((role&1)&&!(bo.roles&1)){
   if(freeze_packed_){
    // Preserve the low address bits used by page and packet alignment.
    const uint32_t start=(packed_used_+16383u)&~16383u;
    const uint32_t pos=start+uint32_t(bo.iova&16383u);
    if(pos>packed_capacity_||bo.bytes>packed_capacity_-pos)return fail(76,at,unsigned(n));
    workspace_->snapshot_offsets[n]=pos;
    packed_used_=pos+uint32_t(bo.bytes);
    freeze_packed_(freeze_context_,unsigned(n),pos);
   }else if(freeze_)freeze_(freeze_context_,unsigned(n));
  }
  bo.roles=combined;
  if(!patch&&!offset)return true;
  const uint32_t pos=freeze_packed_?workspace_->snapshot_offsets[n]+uint32_t(va-bo.iova):uint32_t(va-user_start_);
  if(offset)*offset=pos;
  if(patch){const uint32_t value=(private_start_+pos)|tag;
   constexpr unsigned mask=MaxPatches*2-1;
   unsigned slot=mix(at>>2)&mask;
   for(;workspace_->patch_index[slot];slot=(slot+1)&mask){const auto &p=workspace_->patches[workspace_->patch_index[slot]-1];if(p.offset==at)return p.value==value||fail(5,at);}
   if(patch_count_==MaxPatches)return fail(6,at,MaxPatches);
   workspace_->patches[patch_count_++]={at,value};workspace_->patch_index[slot]=uint16_t(patch_count_);}
  return true;
 }
 bool codeReference(uint32_t at,uint64_t va,uint64_t bytes,bool visit,bool store=true,uint32_t *root_offset=nullptr){
  uint32_t offset=0;
  if((va|bytes)&3)return fail(7,at);if(!reference(at,va,bytes,1,store,0,&offset))return false;
  if(root_offset)*root_offset=offset;
  if(!visit)return true;if(!bytes||bytes>MaxStreamBytes)return fail(8,at,bytes);
  constexpr unsigned mask=MaxNodes*2-1;
  unsigned slot=mix((offset>>2)^mix(uint32_t(bytes)>>2))&mask,index;
  auto &s=*workspace_;
  for(;s.node_index[slot];slot=(slot+1)&mask){const auto &node=s.nodes[s.node_index[slot]-1];if(node.offset==offset&&node.bytes==bytes)break;}
  if(s.node_index[slot])index=s.node_index[slot]-1;
  else {
   if(node_count_==MaxNodes)return fail(9,at,MaxNodes);
   index=node_count_++;s.nodes[index]={offset,uint32_t(bytes),0,0};s.node_index[slot]=uint16_t(node_count_);
  }
  if(current_!=UINT32_MAX){
   if(edge_count_==MaxEdges)return fail(41,at,MaxEdges);
   auto &from=s.nodes[current_];
   s.edges[edge_count_++]={from.head,uint16_t(index)};from.head=uint16_t(edge_count_);
   ++s.nodes[index].indegree;
  }
  return true;
 }
 bool acyclic(){unsigned first=0,last=0;auto &s=*workspace_;
  for(unsigned n=0;n<node_count_;++n)if(!s.nodes[n].indegree)s.queue[last++]=uint16_t(n);
  while(first<last){for(unsigned e=s.nodes[s.queue[first++]].head;e;e=s.edges[e-1].next){const auto &edge=s.edges[e-1];if(!--s.nodes[edge.to].indegree)s.queue[last++]=edge.to;}}
  return last==node_count_||fail(42,0);
 }
 bool decode(uint32_t offset,uint32_t remaining,uint32_t &type,uint32_t &id,uint32_t &count)const{
  if(remaining<4)return false;const uint32_t h=word(offset);type=h>>28;uint32_t rebuilt=0;
  if(type==4){id=(h>>8)&0x3ffff;count=h&127;if(AdrenoPM4Type4(id,count,&rebuilt)!=AdrenoPM4Success)return false;}
  else if(type==7){id=(h>>16)&127;count=h&0x3fff;if(AdrenoPM4Type7(id,count,&rebuilt)!=AdrenoPM4Success)return false;}
  else return false;return rebuilt==h&&count<=(remaining-4)/4;
 }
 bool boundary(const Node &node,uint32_t target)const{if(target>node.bytes)return false;uint32_t at=0;while(at<target){uint32_t t=0,id=0,n=0;if(!decode(node.offset+at,node.bytes-at,t,id,n))return false;at+=(n+1)*4;}return at==target;}
 const Ace6RuntimeAddressRegister *addressRegister(uint32_t reg)const{
  size_t low=0,high=sizeof(Ace6RuntimeAddressRegisters)/sizeof(Ace6RuntimeAddressRegisters[0]);while(low<high){const size_t mid=(low+high)/2;if(Ace6RuntimeAddressRegisters[mid].reg<reg)low=mid+1;else high=mid;}
  return low<sizeof(Ace6RuntimeAddressRegisters)/sizeof(Ace6RuntimeAddressRegisters[0])&&Ace6RuntimeAddressRegisters[low].reg==reg?&Ace6RuntimeAddressRegisters[low]:nullptr;
 }
 bool scalar(uint32_t reg)const{return reg>=0x8000&&reg<0xc000&&(Ace6RuntimeScalarRegisters[(reg-0x8000)/32]&(1u<<((reg-0x8000)%32)));}
 bool sampler(uint32_t at)const{
  /* Nearest, normalized, no mip/anisotropy or external border-color table. */
  if((word(at)&~0x7fc3u)||(word(at+4)&~0x5c000000u)||(word(at+8)&~7u)||word(at+12))return false;
  for(unsigned n=4;n<16;++n)if(word(at+n*4))return false;return true;
 }
 bool storageBuffer(uint32_t at){
  /* A8XX_TEX_MEMOBJ DESC_BUFFER, emitted by fdl6_buffer_view_init.
   * The compiler may use the same descriptor for reads and writes. Require
   * both permissions and retain the whole encoded extent, not one texel.
   * Descriptors stay immutable; their data addresses stay in the user VA. */
  const uint32_t high=word(at+4),elements=word(at+8),format=word(at+12)&255;
  const unsigned bytes=format==0x05?1:format==0x18?2:format==0x4b?4:0;
  const uint64_t base=(uint64_t(high&0x1ffff)<<32)|word(at);
  if(!bytes||!base||(base&(bytes-1))||high>>20!=1||((high>>17)&7)!=4||
     !elements||elements>1048576||(word(at+12)&~0x3fffffu))return fail(64,at,format);
  for(unsigned n=4;n<16;++n)if(word(at+n*4))return fail(64,at,n);
  if(!reference(at,base,uint64_t(elements)*bytes,6,false))return false;
  ++storage_descriptors;return true;
 }
 bool texture(uint32_t at){
  if(((word(at+4)>>17)&7)==4)return storageBuffer(at);
  const uint32_t lo=word(at),hi=word(at+4),dim=word(at+8),fmt=word(at+12),pitch=word(at+24);
  const uint32_t width=dim&0x7fff,height=(dim>>15)&0x7fff,tile=word(at+16)&3;
  /* A8xx GMEM descriptors contain an on-chip byte offset (zero is valid)
   * and a byte pitch. FDL sysmem descriptors encode their pitch in bits.
   * Neither the GMEM offset nor the texels are relocated into a BO. */
  const bool gmem=tile==2,tiled=tile==3;const uint32_t row=gmem?pitch&0xffffff:(pitch&0xffffff)/8;
  const uint64_t base=(uint64_t(hi&0x1ffff)<<32)|lo;
  if((!gmem&&!base)||(lo&63)||((hi>>17)&7)!=1||(hi>>20)!=1||!width||!height||dim>>30||
    (fmt&255)!=0x30||(fmt&~0x3fffffu)||word(at+16)&~(gmem?2u:tiled?0x13u:0x10u)||word(at+20)||
    pitch>>28||(pitch&7)||row<uint64_t(width)*4||word(at+28)&~0x7fffffu||word(at+32)||word(at+36))return fail(46,at,word(at+16));
  for(unsigned n=10;n<16;++n)if(word(at+n*4))return fail(46,at,n);
  if(gmem){
   if((row&63)||pitch&0xff000000u||word(at+28)||base>=Ace6RuntimeGmemBytes||
      uint64_t(row)*height>Ace6RuntimeGmemBytes-base)return fail(61,at,pitch);
   ++gmem_textures;
  }else if(tiled){
   /* A8XX_TEX_MEMOBJ and fdl6_tile_alignment: uncompressed, one-level,
    * one-layer RGBA8 uses a 4 KiB base, at least 256-byte row alignment,
    * and 16-row tiles. ARRAY_SLICE_OFFSET is in 4 KiB units. Prove the
    * complete encoded slice belongs to one live data BO, including padding.
    * FLAG/PRT/sRGB, extra planes, mipmaps and alternate ASO units stay out
    * of this grammar; no compressed auxiliary address is inferred. */
   const unsigned alignment=(pitch>>24)&15;
   const uint64_t minimum=uint64_t(row)*((uint64_t(height)+15)&~uint64_t(15));
   const uint64_t slice=uint64_t(word(at+28))<<12;
   if((base&4095)||alignment<2||(row&((1u<<(alignment+6))-1))||
      !slice||slice<minimum)return fail(63,at,pitch);
   if(!reference(at,base,slice,2,false))return false;
   ++tiled_textures;
  }else if(!reference(at,base,uint64_t(row)*(height-1)+uint64_t(width)*4,2,false))return false;
  ++texture_descriptors;return true;
 }
 bool indirectTextures(uint32_t at,uint64_t va,uint64_t bytes){
  uint32_t base=0;
  if((va&63)||!bytes||(bytes&63)||bytes>4096||!reference(at,va,bytes,1,true,0,&base))return fail(59,at);
  for(uint32_t n=0;n<bytes;n+=64){const uint32_t pos=base+n;bool empty=true;for(unsigned k=0;k<16;++k)if(word(pos+k*4))empty=false;if(!empty&&!texture(pos))return false;}
  ++indirect_tables;return true;
 }
 static constexpr uint32_t BlitDescriptorBytes=56;
 bool blitDescriptors(uint32_t offset,uint32_t remaining,uint32_t payloadWords){
  /* A8xx Turnip blits load one sampler and one texture, each followed
   * by its base register. Both loads and both bases use the same frozen
   * allocation. The texture's data address remains in its owned mapping. */
  if(payloadWords!=3||remaining<BlitDescriptorBytes||word(offset+4)!=0x520000)
   return fail(71,offset);
  uint32_t type,id,count;
  if(!decode(offset+16,remaining-16,type,id,count)||type!=4||id!=0xa9e0||count!=2||
     !decode(offset+28,remaining-28,type,id,count)||type!=7||id!=0x34||count!=3||
     word(offset+32)!=0x524000||
     !decode(offset+44,remaining-44,type,id,count)||type!=4||id!=0xa9e4||count!=2)
   return fail(71,offset);
  const uint64_t samp=(uint64_t(word(offset+12))<<32)|word(offset+8);
  const uint64_t tex=(uint64_t(word(offset+40))<<32)|word(offset+36);
  if((tex&63)||samp<tex||samp-tex!=64||
     word(offset+20)!=word(offset+8)||word(offset+24)!=word(offset+12)||
     word(offset+48)!=word(offset+36)||word(offset+52)!=word(offset+40))
   return fail(71,offset);
  uint32_t texOffset=0;
  if(!reference(offset+36,tex,128,1,true,0,&texOffset))return false;
  const uint32_t sampOffset=texOffset+64;
  /* Turnip emits clamp-to-edge, no mipmapping, and unnormalized nearest
   * or linear filtering. A legacy A8xx sampler has four descriptor words. */
  const uint32_t filter=word(sampOffset);
  if((filter!=0x1242&&filter!=0x1256)||word(sampOffset+4)!=0x80000000||
     word(sampOffset+8)||word(sampOffset+12))return fail(72,sampOffset,filter);
  if(((word(texOffset+4)>>17)&7)!=1)return fail(46,texOffset);
  if(!texture(texOffset)||!reference(offset+8,samp,16,1,true)||
     !reference(offset+20,samp,16,1,true)||!reference(offset+48,tex,64,1,true))return false;
  ++sampler_descriptors;
  ++indirect_tables;
  return true;
 }
 bool descriptorTable(uint32_t lowAt,uint32_t highAt,uint32_t reg){
  const uint64_t raw=(uint64_t(word(highAt))<<32)|word(lowAt);if(!raw)return true;
  const uint64_t va=raw&~uint64_t(3);if((raw&3)!=3||(va&63))return fail(43,lowAt,reg);
  const bool gfx=reg>=0xab0a&&reg<0xab1a,compute=reg>=0xa9e8&&reg<0xa9f8;
  if(!gfx&&!compute)return fail(43,lowAt,reg);const unsigned slot=(reg-(gfx?0xab0a:0xa9e8))/2;
  if(!reference(lowAt,va,64,1,true,3))return false;
  /* reference() proved that the aligned base fits in this 32-bit client window. */
  auto &s=*workspace_;constexpr unsigned mask=MaxTables*2-1;
  unsigned k=mix((uint32_t(va)>>6)*8+slot)&mask;
  for(;s.table_index[k];k=(k+1)&mask){const auto &table=s.tables[s.table_index[k]-1];
   if(table.va==va&&table.slot==slot)return true;}
  if(table_count_==MaxTables)return fail(44,lowAt,MaxTables);
  s.tables[table_count_++]={uint32_t(va),s.table_heads[slot],uint8_t(slot)};
  s.table_index[k]=s.table_heads[slot]=uint16_t(table_count_);return true;
 }
 bool descriptorPrefetch(uint32_t offset,unsigned units,uint32_t where,unsigned slot,unsigned kind){
  auto &s=*workspace_;constexpr unsigned mask=MaxPrefetches*2-1;
  unsigned k=mix((offset>>4)^mix((units*8+slot)*4+kind))&mask;
  for(;s.prefetch_index[k];k=(k+1)&mask){const auto &p=s.prefetches[s.prefetch_index[k]-1];
   if(p.offset==offset&&p.units==units&&p.slot==slot&&p.kind==kind)return true;}
  if(prefetch_count_==MaxPrefetches)return fail(74,where,MaxPrefetches);
  s.prefetches[prefetch_count_++]={offset,units,where,uint8_t(slot),uint8_t(kind)};
  s.prefetch_index[k]=uint16_t(prefetch_count_);return true;
 }
 bool descriptors(){
  /* Turnip suballocates commands and descriptors in one BO. A base binding
   * does not type every byte of that BO. Validate the bounded typed ranges
   * explicitly loaded by the compiled pipeline. The entire source BO remains
   * immutable in the private snapshot; this is not shader-ISA validation. */
  const auto &s=*workspace_;
  for(unsigned n=0;n<prefetch_count_;++n){const auto &p=s.prefetches[n];
   if(!s.table_heads[p.slot])return fail(49,p.where,p.slot);
   for(unsigned j=s.table_heads[p.slot];j;j=s.tables[j-1].next){
    /* Keep the same set of typed ranges, with a cap on total work per submit. */
    if(p.units>MaxTypedDescriptors-typed_descriptors)return fail(75,p.where,MaxTypedDescriptors);
    const uint64_t table=s.tables[j-1].va,skip=uint64_t(p.offset)*4,bytes=uint64_t(p.units)*64;
    // Hardware adds the prefetch offset to the relocated table base; the
    // corresponding bytes must still be in that same backing allocation.
    if(freeze_packed_&&owner(table,skip+bytes)<0)return fail(77,p.where,uint32_t(table));
    uint32_t base=0;
    if(!reference(p.where,table+skip,bytes,1,false,0,&base))return false;
    for(unsigned k=0;k<p.units;++k){const uint32_t at=base+k*64;
     if(p.kind==0){if(!sampler(at))return fail(48,at);++sampler_descriptors;}
     else if(p.kind==3){if(!storageBuffer(at))return false;}
     else if(!texture(at))return false;
     ++typed_descriptors;
    }
   }
  }return true;
 }
 bool registerWrite(uint32_t reg,uint32_t lowAt,bool haveHigh,uint32_t highAt,bool &consumed){
  consumed=false;const auto *meta=addressRegister(reg);if(!meta)return scalar(reg)||fail(10,lowAt,reg);
  if(!haveHigh)return fail(11,lowAt,reg);consumed=true;const uint64_t va=(uint64_t(word(highAt))<<32)|word(lowAt);if(!va)return true;
  if(meta->role==5)return descriptorTable(lowAt,highAt,reg);
  if(meta->alignment&&(va%meta->alignment))return fail(12,lowAt,reg);
  /* Border-color entries are texel data in Turnip's shared global BO,
   * alongside GPU-written compute driver parameters. They are not command,
   * descriptor or shader bytes. Keep the address in the owned live window;
   * the sampler grammar still excludes external border-table lookups. */
  if(reg==0xb180||reg==0xb302)return reference(lowAt,va,128,2,false);
  if(meta->role==4){if(reg==0xa9e4)return indirectTextures(lowAt,va,64);return fail(13,lowAt,reg);}return reference(lowAt,va,meta->role==1?32:4,meta->role==1?1:meta->role==3?4:2,meta->role==1);
 }
 bool parse(const Node &node){
  for(uint32_t at=0;at<node.bytes;){const uint32_t offset=node.offset+at;uint32_t type=0,id=0,n=0;if(!decode(offset,node.bytes-at,type,id,n))return fail(14,offset);const uint32_t p=offset+4;
   if(type==4){for(unsigned k=0;k<n;++k){bool consumed=false;if(!registerWrite(id+k,p+k*4,k+1<n,p+(k+1)*4,consumed))return false;if(consumed)++k;}}
   else {switch(id){
    case 0x10:break; /* CP_NOP: opaque payload, no execution or memory operand. */
    case 0x12:case 0x13:{
     if(n)return fail(52,offset);
     break;}
    case 0x59:{
     if(n!=1||word(p)!=1)return fail(58,offset);
     ++query_barriers;break;}
    case 0x5c:{
     if(n%2)return fail(15,offset);
     for(unsigned k=0;k<n;k+=2){const uint32_t reg=word(p+k*4);const bool high=k+3<n&&word(p+(k+2)*4)==reg+1;bool consumed=false;if(!registerWrite(reg,p+(k+1)*4,high,p+(k+3)*4,consumed))return false;if(consumed)k+=2;}
     break;}
    case 0x43:{
     if(n%3)return fail(16,offset);
     for(unsigned k=0;k<n;k+=3){const uint32_t flags=word(p+k*4),count=flags&0xffff;const uint64_t va=(uint64_t(word(p+(k+2)*4))<<32)|word(p+(k+1)*4);if(va){if(!codeReference(p+(k+1)*4,va,count?count*4:4,count!=0))return false;}else if(count)return fail(17,offset);}
     break;}
    case 0x3f:case 0x37:case 0x57:case 0x55:{if(n!=3)return fail(18,offset);const uint64_t va=(uint64_t(word(p+4))<<32)|word(p);const uint32_t control=word(p+8),count=id==0x55?control&0xfffff:control;
     if(id==0x55&&((control>>22)||((control>>20)&3)==3))return fail(19,offset);if(!count){if(va)return fail(20,offset);}else if(!codeReference(p,va,count*uint64_t(4),true))return false;break;}
    case 0x32:case 0x34:case 0x36:{if(n<3)return fail(21,offset);const uint32_t control=word(p),kind=(control>>14)&3,source=(control>>16)&3,block=(control>>18)&15,units=control>>22;
     if(id==0x34&&source==2&&kind==0&&block==4){
      if(!blitDescriptors(offset,node.bytes-at,n))return false;
      at+=BlitDescriptorBytes;
      packets+=4;
      continue;
     }
     if(source==2&&kind==1&&block==4){const uint64_t va=(uint64_t(word(p+8))<<32)|word(p+4);if(n!=3||(units&1)||!indirectTextures(p+4,va,uint64_t(units)*32))return fail(60,offset,control);break;}
     if(source==1){const uint32_t spec=word(p+4),slot=spec>>28,start=spec&0xfffffff;
      const bool computeStorage=kind==3&&block==13&&id==0x34;
      if(n!=3||(!computeStorage&&(kind>1||block>5))||!units||slot>7||word(p+8)||(start&15))return fail(47,offset,control);
      if(!descriptorPrefetch(start,units,offset,slot,kind))return false;break;}
     /* Turnip may load indirect-dispatch driver constants from the same
      * argument BO. Freeze this typed constant range with the commands;
      * it must never alias GPU-writable storage or imported task pages. */
     if(source==2&&kind==1&&block==13&&id==0x34){
      const uint64_t va=(uint64_t(word(p+8))<<32)|word(p+4);
      if(n!=3||!units||units>64||(control&0x3fff)+units>1024||(va&15)||
         !reference(p+4,va,uint64_t(units)*16,1,true))return fail(66,offset);
      break;
     }
     if(source!=0||word(p+4)||word(p+8)||block<8||block>13||!units)return fail(22,offset,control);
     if(kind==1){if(n!=3+units*4)return fail(23,offset);}
     else if(kind==2){if(units>64||n!=3+units*2)return fail(24,offset);for(unsigned k=0;k<units;++k){const uint32_t lo=p+(3+k*2)*4,hi=word(lo+4),vec4s=hi>>16;const uint64_t va=(uint64_t(hi&0xffff)<<32)|word(lo);if(!va&&!vec4s)continue;/* Compute UBO descriptors name data, including GPU-written driver
       * parameter scratch. The descriptor is immutable; the target stays
       * in its owned data window. Graphics UBO handling is unchanged. */
      const bool computeData=id==0x34&&block==13;
      if(!vec4s||(computeData&&(va&15))||
         !reference(lo,va,uint64_t(vec4s)*16,computeData?2:1,!computeData))return fail(25,lo);}}
     else return fail(26,offset,control);break;}
    case 0x47:{if(n!=2)return fail(27,offset);const unsigned mode=word(p)>>28;if(mode!=1&&mode!=3&&mode!=5)return fail(28,offset);const uint32_t skip=word(p+4)&0xffffff;if(!boundary(node,at+(n+1)*4+uint64_t(skip)*4))return fail(29,offset);break;}
    case 0x46:if(n==1){if(word(p)>127)return fail(30,offset);}else if(n!=4||word(p)!=0x09040001||word(p+4)>15||word(p+8)||word(p+12))return fail(31,offset);break;
    case 0x26:if(n)return fail(32,offset);break;
    /* A7xx/A8xx CCHE invalidation has no payload or address operand.
     * Turnip orders it after WAIT_FOR_IDLE for compute dependencies. */
    case 0x3a:if(n)return fail(32,offset);break;
    case 0x39:if(n!=3||word(p)!=0x82000000)return fail(33,offset);break;
    case 0x38:{
     if(n!=3&&n!=7)return fail(34,offset,n);
     const uint32_t control=word(p),instances=word(p+4),count=word(p+8);
     const unsigned source=(control>>6)&3;
     if(!instances||!count||instances>1048576||count>1048576)
      return fail(34,offset,control);
     if(n==3){
      if(source!=2)return fail(34,offset,control);
      break;
     }
     /* CP_DRAW_INDX_OFFSET DMA form. MAX_INDICES limits hardware reads
      * relative to INDX_BASE and is expressed in elements, not bytes. */
     const unsigned primitive=control&63,indexSize=(control>>10)&3;
     const uint32_t first=word(p+12),maxIndices=word(p+24);
     const uint64_t base=(uint64_t(word(p+20))<<32)|word(p+16);
     const uint32_t dmaDrawFields=0x3f|(1u<<8)|(3u<<10);
     if((control&~dmaDrawFields)||indexSize>2||
        ((primitive<2||primitive>6)&&primitive!=9)||
        first>maxIndices||count>maxIndices-first)
      return fail(34,offset,control);
     const unsigned indexBytes=1u<<indexSize;
     if(base&(indexBytes-1))return fail(34,offset,control);
     if(!reference(p+16,base,uint64_t(maxIndices)*indexBytes,2,false))return false;
     break;
    }
    case 0x33:{
     /* Direct Turnip dispatch only; no indirect address or opaque flags.
      * Bound the product in 64 bits before allowing the dispatch. */
     if(n!=4||word(p))return fail(65,offset);
     const uint32_t x=word(p+4),y=word(p+8),z=word(p+12);
     if(!x||!y||!z||x>65535||y>65535||z>65535||uint64_t(x)*y*z>1048576)return fail(65,offset);
     ++compute_dispatches;break;}
    case 0x41:{
     /* CPU-authored VkDispatchIndirectCommand only. Bounds are checked in
      * the immutable snapshot, and the packet points to that private copy.
      * A GPU write to this BO conflicts with its command role and is refused. */
     if(n!=4||word(p)||(word(p+12)&3))return fail(67,offset);
     const uint64_t va=(uint64_t(word(p+8))<<32)|word(p+4);
     uint32_t args=0;
     if((va&3)||!reference(p+4,va,12,1,true,0,&args))return fail(67,offset);
     const uint32_t x=word(args),y=word(args+4),z=word(args+8),local=word(p+12);
     const uint32_t lx=((local>>2)&1023)+1,ly=((local>>12)&1023)+1,lz=(local>>22)+1;
     if(!x||!y||!z||x>65535||y>65535||z>65535||
        uint64_t(x)*y*z>1048576||uint64_t(lx)*ly*lz>1024)return fail(67,offset);
     if(count_ranges_count_==512)return fail(68,offset);
     count_ranges_[count_ranges_count_++]={va};
     ++compute_indirect_dispatches;break;}
    case 0x2c:if(n!=1||word(p)>3)return fail(35,offset);break;
    case 0x3d:{
     if(n<3)return fail(50,offset);const uint64_t va=(uint64_t(word(p+4))<<32)|word(p);
     if((va&3)||!reference(p,va,uint64_t(n-2)*4,4,false))return fail(51,offset);
     ++memory_writes;break;}
    case 0x3e:{
     if(n!=3||word(p)!=(Ace6RuntimeTimestampRegister|(2u<<18)|(1u<<30)))return fail(53,offset);
     const uint64_t va=(uint64_t(word(p+8))<<32)|word(p+4);
     if((va&7)||!reference(p+4,va,8,4,false))return fail(54,offset);
     ++timestamp_reads;break;}
    case 0x73:{
     if(n!=5&&n!=7&&n!=9)return fail(55,offset);const uint32_t flags=word(p),sources=(n-3)/2;
     if((flags&~0x60000007u)||(flags&7)>=(1u<<sources))return fail(56,offset);
     const unsigned bytes=flags&(1u<<29)?8:4;
     for(unsigned k=0;k<=sources;++k){const uint32_t at=p+4+k*8;const uint64_t va=(uint64_t(word(at+4))<<32)|word(at);if((va&(bytes-1))||!reference(at,va,bytes,k?0:4,false))return fail(57,offset);}
     ++memory_copies;break;}
    case 0x17:case 0x65:case 0x1d:case 0x64:case 0x63:if(n!=1)return fail(35,offset);break;
    case 0x1b:if(n!=2)return fail(36,offset);break;
    default:return fail(37,offset,id);
   }}
   ++packets;at+=(n+1)*4;
  }return true;
 }
public:
 Ace6RuntimeSubmissionPlan()=default;
 ~Ace6RuntimeSubmissionPlan(){delete workspace_;}
 Ace6RuntimeSubmissionPlan(const Ace6RuntimeSubmissionPlan &)=delete;
 Ace6RuntimeSubmissionPlan &operator=(const Ace6RuntimeSubmissionPlan &)=delete;
 /* CP_INDIRECT_BUFFER.IB_SIZE is 20 bits in dwords, matching the owned
  * NativeAdrenoSubmit layer. BO ownership/extent and graph limits still apply. */
 enum:uint32_t {UserStart=0x800000,UserBytes=0x400000,PrivateStart=0xc00000,Delta=0x400000,MaxStreamBytes=0xfffffu*4u};
 /* Kernel-selected client windows. The VM owner must reserve both ranges
  * before publication; this configures parsing/relocation, not a mapping.
  * Distinct clients need distinct owned windows and serialized submission. */
 bool configureWindow(uint32_t start,uint32_t bytes,uint32_t private_start){
  if(node_count_||root_count||!Ace6ClientCommandWindowValid({start,bytes,private_start}))return false;
  user_start_=start;user_bytes_=bytes;private_start_=private_start;packed_capacity_=0;return true;
 }
 bool configureWide(){return configureWindow(Ace6WideClientStart,Ace6WideAutoBytes,Ace6WidePrivateStart);}
 bool configurePackedWindow(uint32_t start,uint32_t bytes,uint32_t private_start,uint32_t capacity){
  if(!capacity||(capacity&16383u)||uint64_t(private_start)+capacity>Ace6WideVmAperture||
     !configureWindow(start,bytes,private_start))return false;
  packed_capacity_=capacity;return true;
 }
 uint32_t userStart()const{return user_start_;}uint32_t userBytes()const{return user_bytes_;}uint32_t privateStart()const{return private_start_;}
 uint32_t snapshotCapacity()const{return packed_capacity_?packed_capacity_:user_bytes_;}
 uint32_t snapshotOffset(unsigned index)const{return packed_capacity_?workspace_->snapshot_offsets[index]:uint32_t(bos_[index].iova-user_start_);}
 uint32_t roots[NativeAdrenoAbiMaxBuffers]{},root_bytes[NativeAdrenoAbiMaxBuffers]{},root_count=0,packets=0,texture_descriptors=0,sampler_descriptors=0,memory_writes=0,timestamp_reads=0,memory_copies=0,query_barriers=0,indirect_tables=0,gmem_textures=0,tiled_textures=0,typed_descriptors=0,storage_descriptors=0,compute_dispatches=0,compute_indirect_dispatches=0;
 unsigned descriptorTables()const{return table_count_;}
 unsigned code()const{return code_;}uint32_t where()const{return where_;}uint32_t detail()const{return detail_;}unsigned nodes()const{return node_count_;}unsigned relocations()const{return patch_count_;}
 // Optional lazy snapshots must copy the entire buffer before the planner
 // reads it. No data-only or imported buffer is used as planner input.
 bool build(Ace6RuntimeBo *bos,unsigned count,const void *snapshot,const NativeAdrenoAbiSubmit &request,
            void (*freeze)(void *,unsigned)=nullptr,void *freeze_context=nullptr,
            void (*freeze_packed)(void *,unsigned,uint32_t)=nullptr){
  node_count_=patch_count_=edge_count_=code_=where_=detail_=root_count=packets=0;current_=UINT32_MAX;bos_=bos;bos_count_=count;input_=static_cast<const unsigned char *>(snapshot);
  freeze_=freeze;freeze_context_=freeze_context;freeze_packed_=freeze_packed;packed_used_=0;
  table_count_=prefetch_count_=texture_descriptors=sampler_descriptors=memory_writes=timestamp_reads=memory_copies=query_barriers=indirect_tables=gmem_textures=tiled_textures=typed_descriptors=0;
  storage_descriptors=compute_dispatches=compute_indirect_dispatches=0;
  count_ranges_count_=0;
  if(!bos||!snapshot||!count||count>MaxBuffers||!request.buffer_count||request.buffer_count>NativeAdrenoAbiMaxBuffers||request.reserved||request.queue||request.wait_fence||request.wait_timeout_ns||
     bool(freeze_packed)!=bool(packed_capacity_)||(freeze_packed&&freeze))return fail(1,0);
  for(unsigned n=0;n<count;++n){auto &b=bos[n];b.roles=0;if(!b.handle||!b.bytes||((b.iova|b.bytes)&4095)||b.iova<user_start_||b.iova-user_start_>=user_bytes_||b.bytes>user_bytes_-(b.iova-user_start_))return fail(38,n);}
  /* Allocate only when a queue actually submits commands. Keeping these
   * arrays out of statically initialized queues preserves loader headroom. */
  if(!workspace_){
#ifdef KERNEL
   workspace_=new Workspace;
#else
   workspace_=new(std::nothrow) Workspace;
#endif
   if(!workspace_)return fail(73,0,sizeof(Workspace));
  }
  if(!indexBuffers())return false;
  memset(workspace_->node_index,0,sizeof(workspace_->node_index));
  memset(workspace_->patch_index,0,sizeof(workspace_->patch_index));
  memset(workspace_->table_index,0,sizeof(workspace_->table_index));
  memset(workspace_->prefetch_index,0,sizeof(workspace_->prefetch_index));
  memset(workspace_->table_heads,0,sizeof(workspace_->table_heads));
  for(unsigned n=0;n<request.buffer_count;++n){const auto &root=request.buffers[n];
   if(!root.bytes)return fail(40,n,1);
   if(root.bytes>MaxStreamBytes)return fail(40,n,2);
   const int b=owner(root.iova,root.bytes);
   if(b<0)return fail(40,n,3);
   if(bos[b].handle!=root.handle)return fail(40,n,4);
   uint32_t offset=0;
   if(!codeReference(uint32_t(root.iova-user_start_),root.iova,root.bytes,true,false,&offset))return false;
   roots[root_count]=private_start_+offset;root_bytes[root_count++]=uint32_t(root.bytes);}
  for(unsigned n=0;n<node_count_;++n){current_=n;if(!parse(workspace_->nodes[n]))return false;}current_=UINT32_MAX;return acyclic()&&descriptors()&&copySources();
 }
 void apply(void *snapshot)const{auto *bytes=static_cast<unsigned char *>(snapshot);for(unsigned n=0;n<patch_count_;++n){const auto &p=workspace_->patches[n];memcpy(bytes+p.offset,&p.value,4);}}
};
#endif

#endif
/* Input: hakios/devices/ace6/gpu/ClientCommandWindowPool.h */
// SPDX-License-Identifier: MIT
/* Already included: NativeVmGeometry.h */
#include <stddef.h>
// Kernel-only VA bookkeeping, serialized by the VM owner. This neither maps
// memory nor authenticates tasks. The owner supplies retained task identities,
// idle completion and mapping/view retirement proofs, never ABI-supplied flags.
// Storage capacity and aperture are selected by the owner, not fixed here.
class Ace6ClientCommandWindowPool final {
public:
 struct Lease {const Ace6ClientCommandWindowPool *pool=nullptr;uint64_t token=0;};
 struct Slot {
  Ace6ClientCommandWindow window{};
  const void *owner=nullptr,*client=nullptr;
  uint64_t token=0,job=0,last_job=0;
  enum {Free=0,Live=1,Closing=2,Quarantined=3};
  unsigned state=Free;
 };
private:
 Slot *slots_=nullptr;size_t capacity_=0,live_=0;
 uint32_t start_=0,end_=0;uint64_t next_=1;
 Slot *find(Lease lease,const void *owner)const{
  if(lease.pool!=this||!lease.token||!owner)return nullptr;
  for(size_t i=0;i<capacity_;++i)
   if(slots_[i].state!=Slot::Free&&slots_[i].token==lease.token&&slots_[i].owner==owner)return slots_+i;
  return nullptr;
 }
public:
 Ace6ClientCommandWindowPool()=default;
 Ace6ClientCommandWindowPool(const Ace6ClientCommandWindowPool&)=delete;
 Ace6ClientCommandWindowPool&operator=(const Ace6ClientCommandWindowPool&)=delete;
 bool configure(Slot *storage,size_t capacity,uint32_t start,uint32_t end){
  if(slots_||!storage||!capacity||((start|end)&16383u)||start<Ace6WideClientStart||
    end>Ace6WideVmAperture||uint64_t(start)+32768>end)return false;
  for(size_t i=0;i<capacity;++i){const auto &s=storage[i];
   if(s.state||s.owner||s.client||s.token||s.job||s.last_job||s.window.bytes||s.window.user_start||s.window.private_start)return false;
  }
  slots_=storage;capacity_=capacity;start_=start;end_=end;return true;
 }
 bool acquire(const void *owner,uint32_t bytes,Lease *lease){
  if(!slots_||!owner||!lease||!bytes||(bytes&16383u)||next_==UINT64_MAX)return false;
  size_t free=capacity_;for(size_t i=0;i<capacity_;++i)if(slots_[i].state==Slot::Free){free=i;break;}
  if(free==capacity_)return false;
  uint64_t at=start_,span=uint64_t(bytes)*2;
  for(;;){
   if(at+span>end_)return false;
   bool overlap=false;
   for(size_t i=0;i<capacity_;++i)if(slots_[i].state!=Slot::Free){
    const auto &w=slots_[i].window;const uint64_t last=uint64_t(w.private_start)+w.bytes;
    if(at<last&&uint64_t(w.user_start)<at+span){at=last;overlap=true;break;}
   }
   if(!overlap)break;
  }
  Ace6ClientCommandWindow window{uint32_t(at),bytes,uint32_t(at+bytes)};
  if(!Ace6ClientCommandWindowValid(window))return false;
  auto &s=slots_[free];s.window=window;s.owner=owner;s.token=next_++;s.state=Slot::Live;
  ++live_;*lease={this,s.token};return true;
 }
 bool describe(Lease lease,const void *owner,Ace6ClientCommandWindow *window)const{
  auto *s=find(lease,owner);if(!s||!window)return false;*window=s->window;return true;
 }
 bool admitting(Lease lease,const void *owner)const{auto *s=find(lease,owner);return s&&s->state==Slot::Live;}
 bool usable(Lease lease,const void *owner)const{auto *s=find(lease,owner);return s&&(s->state==Slot::Live||s->state==Slot::Closing);}
 // One retained kernel session may own the client mappings in a lease.
 // Neither a duplicate session nor external retirement may reuse its window.
 bool claimClient(Lease lease,const void *owner,const void *client){
  auto *s=find(lease,owner);if(!s||s->state!=Slot::Live||s->client||s->job||!client)return false;
  s->client=client;return true;
 }
 bool boundTo(Lease lease,const void *owner,const void *client)const{
  auto *s=find(lease,owner);return s&&client&&s->client==client;
 }
 bool unclaimAfterUnmap(Lease lease,const void *owner,const void *client,bool mappings_retired,bool cpu_views_retired){
  auto *s=find(lease,owner);
  if(!s||!client||s->client!=client||!usable(lease,owner)||s->job||!mappings_retired||!cpu_views_retired)return false;
  s->client=nullptr;return true;
 }
 // At most one outstanding submission per client. The shared ring owner
 // serializes actual dispatch; a ticket may not be replayed after completion.
 bool beginUse(Lease lease,const void *owner,uint64_t ticket){
  auto *s=find(lease,owner);if(!s||s->state!=Slot::Live||s->job||!ticket||ticket<=s->last_job)return false;
  s->job=s->last_job=ticket;return true;
 }
 bool completeAfterIdle(Lease lease,const void *owner,uint64_t ticket,bool idle){
  auto *s=find(lease,owner);
  if(!s||s->state==Slot::Quarantined||!ticket||s->job!=ticket||!idle)return false;
  s->job=0;return true;
 }
 bool closeAdmission(Lease lease,const void *owner){
  auto *s=find(lease,owner);if(!s||s->state==Slot::Quarantined)return false;s->state=Slot::Closing;return true;
 }
 bool quarantine(Lease lease,const void *owner){
  auto *s=find(lease,owner);if(!s)return false;s->state=Slot::Quarantined;return true;
 }
 bool releaseAfterUnmap(Lease lease,const void *owner,bool mappings_retired,bool cpu_views_retired){
  auto *s=find(lease,owner);
  if(!s||s->state!=Slot::Closing||s->job||s->client||!mappings_retired||!cpu_views_retired)return false;
  *s=Slot{};--live_;return true;
 }
 size_t live()const{return live_;}
 bool canReturn()const{return slots_&&live_==0;}
};

/* Input: hakios/devices/ace6/gpu/CompletedSubmitDependency.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_COMPLETED_SUBMIT_DEPENDENCY_H
#define ACE6_COMPLETED_SUBMIT_DEPENDENCY_H
/* Bounded ABI subset: only this queue's latest, explicitly retired fence.
 * Global fence ordering alone never proves ownership. Pending dependencies
 * must be retired through WaitFence before resubmission and FIFO admission. */
static __attribute__((unused)) inline bool Ace6CompletedSubmitDependency(uint64_t requested,uint64_t ns,
 uint32_t latest,uint32_t completed,bool outstanding){
 if(!requested)return ns==0;
 return ns<=100000000 && latest>=2 && requested==latest &&
  completed==latest && !outstanding;
}
#endif

/* Input: hakios/devices/ace6/gpu/OwnedFenceTimeline.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_OWNED_FENCE_TIMELINE_H
#define ACE6_OWNED_FENCE_TIMELINE_H
/* The physical ring is shared. Numeric ordering alone does not prove that a
 * fence belongs to this queue. Retain exact ownership for the connection's
 * lifetime, merging consecutive fences but never filling another queue's gap.
 * Metadata is reserved before any DMA publication; allocation failure cannot
 * leave an accepted job without a corresponding ownership record.
 * All access is serialized by the VM owner / publisher's call lock. */
class Ace6OwnedFenceTimeline final {
 struct Range {uint32_t first=0,last=0;Range *next=nullptr;};
 Range *head_=nullptr,*tail_=nullptr;
 uint32_t completed_=1;
public:
 Ace6OwnedFenceTimeline()=default;
 Ace6OwnedFenceTimeline(const Ace6OwnedFenceTimeline&)=delete;
 Ace6OwnedFenceTimeline&operator=(const Ace6OwnedFenceTimeline&)=delete;
 ~Ace6OwnedFenceTimeline(){while(head_){auto *next=head_->next;delete head_;head_=next;}}
 class Reservation final {
  Ace6OwnedFenceTimeline &owner_;Range *range_;
 public:
  explicit Reservation(Ace6OwnedFenceTimeline &owner):owner_(owner),range_(new Range){}
  Reservation(const Reservation&)=delete;
  Reservation&operator=(const Reservation&)=delete;
  ~Reservation(){delete range_;}
  bool ready()const{return range_!=nullptr;}
  bool publish(uint32_t fence){
   if(!range_||fence<2||(owner_.tail_&&fence<=owner_.tail_->last))return false;
   if(owner_.tail_&&owner_.tail_->last==fence-1)owner_.tail_->last=fence;
   else{range_->first=range_->last=fence;
    if(owner_.tail_)owner_.tail_->next=range_;else owner_.head_=range_;
    owner_.tail_=range_;range_=nullptr;}
   return true;
  }
 };
 bool owns(uint64_t fence)const{
  if(fence<2||fence>UINT32_MAX)return false;
  for(const Range *r=head_;r;r=r->next){
   if(fence<r->first)return false;if(fence<=r->last)return true;
  }return false;
 }
 bool completed(uint64_t fence)const{return owns(fence)&&fence<=completed_;}
 bool complete(uint32_t fence){
  if(!owns(fence)||fence<completed_)return false;completed_=fence;return true;
 }
};
#endif

/* Single in-order diagnostic queue. Per-submit snapshots and planning happen
 * here, not in a host capture script. Shader ISA is supplied by the trusted
 * Vulkan compiler; the supported command/descriptor subset is explicit. */
class Ace6AutomaticSubmission final {
 NativeAdrenoMemory gpu_,mirror_;NativeAdrenoVm *vm_=nullptr;uint64_t handle_=0;
 void *cookie_=nullptr;int (*owner_)(void *)=nullptr;int (*stopped_)(void *)=nullptr;
 NativeAdrenoMemory *scanout_=nullptr;void *scanout_cookie_=nullptr;
 int (*scanout_owned_)(void *,const NativeAdrenoMemory *)=nullptr;
 Ace6ClientCommandWindowPool *pool_=nullptr;Ace6ClientCommandWindowPool::Lease lease_{};
 const void *task_=nullptr;int (*idle_)(void *)=nullptr;uint64_t lease_job_=0;
 NativeAdrenoMemory *owners_[256]{};uint64_t jobs_[256]{};Ace6RuntimeBo records_[256]{};unsigned count_=0;
 NativeAdrenoSubmitBuffer roots_[NativeAdrenoAbiMaxBuffers]{};Ace6RuntimeSubmissionPlan plan_;
 Ace6OwnedFenceTimeline timeline_;
 unsigned phase_=0,code_=0;bool active_=false,snapshot_=false,wide_=false;uint32_t completed_fence_=1;uint32_t *diagnostic_=nullptr;
 bool owner()const{return owner_&&owner_(cookie_)==1;}
 bool reserved()const{if(!pool_)return true;Ace6ClientCommandWindow w{};
  return pool_->usable(lease_,task_)&&pool_->describe(lease_,task_,&w)&&w.user_start==plan_.userStart()&&w.bytes==plan_.userBytes()&&w.private_start==plan_.privateStart();}
 IOReturn bad(unsigned code){if(!code_)code_=code;if(pool_)pool_->quarantine(lease_,task_);note(0xffff,code);return kIOReturnNotReady;}
 void note(unsigned stage,unsigned reason=0,uint64_t a=0,uint64_t b=0,uint64_t c=0){if(!diagnostic_)return;const uint32_t v[]={stage,reason,uint32_t(a),uint32_t(a>>32),uint32_t(b),uint32_t(b>>32),uint32_t(c),uint32_t(c>>32),submits,fence,held,retired,waits,timed_waits,code_,verified()?1u:0u};for(unsigned n=0;n<16;++n)__atomic_store_n(diagnostic_+n,v[n],__ATOMIC_RELEASE);
  /* A later successful wait must not erase the previous submit refusal.
   * Keep reason/where/detail/count and a bounded snapshot window separately.
   * Global fixed diagnostics add 16 words: USB pages 16/17 and 18..21. */
  if(stage==200||stage==201){
   __atomic_store_n(diagnostic_+48,0,__ATOMIC_RELEASE);
   for(unsigned n=1;n<8;++n)__atomic_store_n(diagnostic_+48+n,v[n],__ATOMIC_RELEASE);
   for(unsigned n=0;n<16;++n)__atomic_store_n(diagnostic_+56+n,0,__ATOMIC_RELEASE);
   __atomic_store_n(diagnostic_+48,stage,__ATOMIC_RELEASE);
  }
 }
 bool same()const{if(!snapshot_||!gpu_.mapping()||!mirror_.mapping())return false;const auto *g=static_cast<const volatile uint32_t *>(gpu_.mapping());const auto *m=static_cast<const uint32_t *>(mirror_.mapping());
  if(!wide_){for(unsigned n=0;n<plan_.userBytes()/4;++n)if(g[n]!=m[n])return false;return true;}
  for(unsigned b=0;b<count_;++b)if(records_[b].roles&1){const size_t first=size_t(records_[b].iova-plan_.userStart())/4,last=first+size_t(records_[b].bytes)/4;for(size_t n=first;n<last;++n)if(g[n]!=m[n])return false;}return true;
 }

public:
 bool boundClient(NativeAdrenoVm *vm,Ace6ClientCommandWindowPool *pool,
  Ace6ClientCommandWindowPool::Lease lease,const void *task)const{
  return pool&&pool_==pool&&lease_.pool==lease.pool&&lease_.token==lease.token&&task_==task&&ready(vm);
 }
 enum : unsigned {DiagnosticWords=72};
 unsigned submits=0,completed=0,waits=0,timed_waits=0,held=0,retired=0,rejections=0,total_nodes=0,total_relocations=0;
 unsigned descriptor_tables=0,texture_descriptors=0,sampler_descriptors=0,memory_writes=0,timestamp_reads=0,memory_copies=0,query_barriers=0,indirect_tables=0,gmem_textures=0,tiled_textures=0,typed_descriptors=0;
 unsigned imported_jobs=0,imported_reads=0,imported_writes=0,imported_acquired=0;
 uint32_t fence=0;uint64_t copied_bytes=0;
 uint32_t userStart()const{return plan_.userStart();}uint32_t privateBytes()const{return plan_.userBytes();}
 /* Internal caller provides at least DiagnosticWords words. */
 void watch(uint32_t *p){diagnostic_=p;note(0);}
 unsigned code()const{return code_;}unsigned boCount()const{return count_;}bool outstanding()const{return active_||held!=retired;}
 bool ownsLatestFence(uint64_t requested)const{return submits&&fence>=2&&requested==fence;}
 bool ownsFence(uint64_t requested)const{return timeline_.owns(requested);}
 bool fenceCompleted(uint64_t requested)const{return !code_&&timeline_.completed(requested);}
 uint32_t completedFence()const{return completed_fence_;}
 bool verified()const{return submits&&completed==submits&&!outstanding()&&!code_;}
 uint64_t commandIova()const{return plan_.root_count?plan_.roots[0]:plan_.privateStart();}
 size_t commandBytes()const{return plan_.root_count?plan_.root_bytes[0]:0;}
 bool canReturn()const{return !code_&&!outstanding()&&(phase_==0||phase_==3)&&!gpu_.backed()&&!mirror_.backed();}
 bool ready(NativeAdrenoVm *vm)const{uint64_t va=0;size_t bytes=0;unsigned permissions=0;return phase_==2&&!code_&&owner()&&reserved()&&vm==vm_&&!vm_->poisoned()&&handle_&&gpu_.writeCombined()&&gpu_.mapping()&&mirror_.mapping()&&!vm_->describe(handle_,&va,&bytes,&permissions)&&va==plan_.privateStart()&&bytes==plan_.userBytes()&&permissions==1;}
 bool matches(NativeAdrenoVm *vm,uint64_t va,size_t bytes)const{if(!ready(vm)||!snapshot_)return false;for(unsigned n=0;n<plan_.root_count;++n)if(va==plan_.roots[n]&&bytes==plan_.root_bytes[n])return same();return false;}
 // One immutable image is shared by every root. Check its complete contents
 // once per doorbell attempt, after proving the exact ordered root list.
 bool matchesBatch(NativeAdrenoVm *vm,const uint32_t *payload,unsigned count)const{
  if(!ready(vm)||!snapshot_||!payload||count!=plan_.root_count)return false;
  for(unsigned n=0;n<count;++n){const auto *p=payload+4*n;
   if(((uint64_t(p[2])<<32)|p[1])!=plan_.roots[n]||uint64_t(p[3])*4!=plan_.root_bytes[n])return false;
  }
  return same();
 }
 uint64_t handle()const{return phase_==2&&!code_?handle_:0;}
 /* The display owner alone binds one already-imported device object, with a
  * live exclusive lease. Never inferred from a user VA or physical address.
  * The owner retains descriptor/spans until unbind succeeds after real idle. */
 IOReturn bindScanoutTarget(NativeAdrenoMemory *memory,void *cookie,int (*owned)(void *,const NativeAdrenoMemory *)){
  if(!ready(vm_)||outstanding()||scanout_||!memory||!memory->scanout()||memory->imported()||
   !memory->backed()||memory->quarantined()||!memory->spanCount()||memory->mapping()||!owned||owned(cookie,memory)!=1)return kIOReturnNotReady;
  if(memory->holdForDevice())return kIOReturnNotReady;
  scanout_=memory;scanout_cookie_=cookie;scanout_owned_=owned;return 0;
 }
 IOReturn unbindScanoutTarget(NativeAdrenoMemory *memory,int (*idle)(void *),void *cookie){
  if(!ready(vm_)||outstanding()||!memory||memory!=scanout_||!idle||idle(cookie)!=1||
   !scanout_owned_||scanout_owned_(scanout_cookie_,memory)!=1)return kIOReturnNotReady;
  if(memory->retireAfterQuiescence())return bad(14);
  scanout_=nullptr;scanout_cookie_=nullptr;scanout_owned_=nullptr;return 0;
 }
private:
 int prepareConfigured(NativeAdrenoVm *vm,void *cookie,int (*owns)(void *),int (*stopped)(void *),bool wide,const Ace6ClientCommandWindow *window){
  if(phase_||!vm||!owns||!stopped||owns(cookie)!=1||
    (stopped(cookie)!=1&&(!window||!idle_||idle_(cookie)!=1)))return -1;
  phase_=1;wide_=wide;
  if(window?!plan_.configureWindow(window->user_start,window->bytes,window->private_start):(wide_&&!plan_.configureWide()))return -1;
  vm_=vm;cookie_=cookie;owner_=owns;stopped_=stopped;
  if(gpu_.allocate(plan_.userBytes(),36,false,plan_.userBytes())||gpu_.makeWriteCombined()||mirror_.allocate(plan_.userBytes(),36,false,plan_.userBytes())||!gpu_.mapping()||!mirror_.mapping()||vm_->mapClient(&gpu_,plan_.privateStart(),1,0,2,&handle_)||!handle_){bad(1);return -1;}
  phase_=2;return 0;
 }
public:
 int prepare(NativeAdrenoVm *vm,void *cookie,int (*owns)(void *),int (*stopped)(void *),bool wide=false){
  return prepareConfigured(vm,cookie,owns,stopped,wide,nullptr);
 }
 // Kernel VM owner only. Caller serializes all clients and retains the pool,
 // lease, task and real idle proof through retirement. No new ABI selector.
 int prepareClient(NativeAdrenoVm *vm,void *cookie,int (*owns)(void *),int (*stopped)(void *),
   Ace6ClientCommandWindowPool *pool,Ace6ClientCommandWindowPool::Lease lease,const void *task,int (*idle)(void *)){
  Ace6ClientCommandWindow w{};
  if(phase_||pool_||!vm||!owns||!stopped||!idle||owns(cookie)!=1||
    (stopped(cookie)!=1&&idle(cookie)!=1)||!pool||
    !pool->admitting(lease,task)||!pool->describe(lease,task,&w))return -1;
  pool_=pool;lease_=lease;task_=task;idle_=idle;
  return prepareConfigured(vm,cookie,owns,stopped,true,&w);
 }
 IOReturn submit(NativeAdrenoUserClient &core,const Ace6CaptureMapping *maps,const NativeAdrenoAbiSubmit &request,NativeAdrenoSubmit &submit,uint32_t *out,int (*idle)(void *),void *idle_cookie){
  if(!out||!maps||!ready(vm_)||outstanding()||!idle)return kIOReturnNotReady;
  if(pool_&&!pool_->admitting(lease_,task_))return kIOReturnNotReady;
  Ace6OwnedFenceTimeline::Reservation ownership(timeline_);
  if(!ownership.ready())return kIOReturnNoResources;
  /* The previous private image is not overwritten until actual hardware idle,
   * even when the preceding fence was already observed. */
  if(idle(idle_cookie)!=1||(pool_&&idle_(cookie_)!=1)){note(201,1);return kIOReturnBusy;}note(1);
  if(!request.buffer_count||request.buffer_count>NativeAdrenoAbiMaxBuffers||request.reserved||request.queue||
   request.wait_timeout_ns>100000000||(!request.wait_fence&&request.wait_timeout_ns)||
   (request.wait_fence&&!timeline_.completed(request.wait_fence))){++rejections;note(200,1);return kIOReturnUnsupported;}
  /* The previous image is immutable until its real completion and idle.
   * Verify it before reusing the candidate mirror or planner. From here the
   * candidate has never been submitted: a parse refusal may retire safely,
   * without comparing the old private image against new candidate bytes. */
  if(snapshot_&&!same())return bad(7);
  snapshot_=false;
  count_=0;
  memset(mirror_.mapping(),0,plan_.userBytes());
  uint64_t bytes_copied=0;
  for(unsigned n=0;n<256;++n){const auto &b=maps[n];if(!b.handle)continue;auto *m=core.memoryOf(b.handle);uint64_t va=0;size_t bytes=0;unsigned permissions=0;const uint64_t job=vm_->handleAt(b.iova);
   if(core.tokenOf(b.handle)!=n+1||!core.mapped(b.handle)||!m||m->quarantined()||!m->spanCount()||m->bytes()!=b.bytes||b.iova<plan_.userStart()||b.iova-plan_.userStart()>=plan_.userBytes()||b.bytes>plan_.userBytes()-(b.iova-plan_.userStart())||vm_->describe(job,&va,&bytes,&permissions)||va!=b.iova||bytes!=b.bytes){++rejections;note(200,2,b.iova,b.bytes,n);return kIOReturnUnsupported;}
   const bool external=m->imported()||m->scanout();
   if(m->scanout()&&(m!=scanout_||!scanout_owned_||scanout_owned_(scanout_cookie_,m)!=1||permissions!=3)){++rejections;note(200,4,b.iova,b.bytes,n);return kIOReturnUnsupported;}
   if(external?((permissions&2)&&m->readOnly()):(!m->mapping()||!m->writeCombined())){++rejections;note(200,3,b.iova,b.bytes,n);return kIOReturnUnsupported;}
   owners_[count_]=m;jobs_[count_]=job;records_[count_++]={b.handle,b.iova,b.bytes,permissions,0,external};
   if(!external){bytes_copied+=b.bytes;memcpy(static_cast<unsigned char *>(mirror_.mapping())+(b.iova-plan_.userStart()),m->mapping(),size_t(b.bytes));}
  }
  /* Queue-local dependency was proven above. The pure PM4 planner accepts
   * command roots only and must never infer fence ownership from a number. */
  auto executable=request;executable.wait_fence=0;executable.wait_timeout_ns=0;
  if(!plan_.build(records_,count_,mirror_.mapping(),executable)){
   ++rejections;
   if(diagnostic_&&plan_.code()==46&&plan_.where()<=plan_.userBytes()-64){const auto *v=static_cast<const uint32_t *>(mirror_.mapping())+plan_.where()/4;for(unsigned k=0;k<16;++k)__atomic_store_n(diagnostic_+32+k,v[k],__ATOMIC_RELEASE);}
   note(200,100+plan_.code(),plan_.where(),plan_.detail(),count_);
   if(diagnostic_&&plan_.where()<plan_.userBytes()){
    __atomic_store_n(diagnostic_+48,0,__ATOMIC_RELEASE);
    uint32_t at=plan_.where()&~3u;at=at>=16?at-16:0;
    if(at>plan_.userBytes()-64)at=plan_.userBytes()-64;
    const auto *v=static_cast<const uint32_t *>(mirror_.mapping())+at/4;
    for(unsigned k=0;k<16;++k)__atomic_store_n(diagnostic_+56+k,v[k],__ATOMIC_RELEASE);
    if(plan_.code()==40&&plan_.where()<request.buffer_count){
     const auto &root=request.buffers[plan_.where()];
     const uint32_t meta[]={0x524f4f54u,plan_.where(),uint32_t(root.handle),uint32_t(root.handle>>32),
      uint32_t(root.iova),uint32_t(root.iova>>32),uint32_t(root.bytes),uint32_t(root.bytes>>32),
      Ace6RuntimeSubmissionPlan::MaxStreamBytes,request.buffer_count,0,0,0,0,0,0};
     for(unsigned k=0;k<16;++k)__atomic_store_n(diagnostic_+56+k,meta[k],__ATOMIC_RELEASE);
    }
    __atomic_store_n(diagnostic_+48,200,__ATOMIC_RELEASE);
   }
   return kIOReturnUnsupported;
  }
  /* An imported persistent scanout may be unused by an offscreen frame. It
   * remains pinned but cannot be read or executed; an actual use is write-only. */
  for(unsigned n=0;n<count_;++n)if(owners_[n]->scanout()&&records_[n].roles&&records_[n].roles!=4){++rejections;note(200,5,records_[n].iova,records_[n].roles,n);return kIOReturnUnsupported;}
  plan_.apply(mirror_.mapping());
  if(pool_){if(lease_job_==UINT64_MAX||!pool_->beginUse(lease_,task_,lease_job_+1))return bad(15);++lease_job_;}
  for(unsigned n=0;n<count_;++n){if(vm_->holdJob(jobs_[n]))return bad(2);++held;if(owners_[n]->publishForDevice(0,owners_[n]->bytes(),(records_[n].roles&4)!=0,false))return bad(3);
   if(records_[n].imported){++imported_jobs;if(records_[n].roles&2)++imported_reads;if(records_[n].roles&4)++imported_writes;}}
  if(wide_){for(unsigned n=0;n<count_;++n)if(records_[n].roles&1){const size_t offset=size_t(records_[n].iova-plan_.userStart());memcpy(static_cast<unsigned char *>(gpu_.mapping())+offset,static_cast<unsigned char *>(mirror_.mapping())+offset,size_t(records_[n].bytes));}}
  else memcpy(gpu_.mapping(),mirror_.mapping(),plan_.userBytes());snapshot_=true;
  if(gpu_.publishForDevice(0,plan_.userBytes(),false,false)||!same())return bad(4);
  for(unsigned n=0;n<plan_.root_count;++n)roots_[n]={handle_,plan_.roots[n],plan_.root_bytes[n]};
  active_=true;uint32_t next=0;note(10);const IOReturn status=submit.submit(roots_,plan_.root_count,0,&next);if(status||!next){note(10,uint32_t(status));return bad(5);}
  if(!ownership.publish(next))return bad(17);
  fence=next;++submits;copied_bytes+=bytes_copied;total_nodes+=plan_.nodes();total_relocations+=plan_.relocations();
  descriptor_tables+=plan_.descriptorTables();texture_descriptors+=plan_.texture_descriptors;sampler_descriptors+=plan_.sampler_descriptors;
  memory_writes+=plan_.memory_writes;
  timestamp_reads+=plan_.timestamp_reads;memory_copies+=plan_.memory_copies;
  query_barriers+=plan_.query_barriers;indirect_tables+=plan_.indirect_tables;gmem_textures+=plan_.gmem_textures;typed_descriptors+=plan_.typed_descriptors;
  tiled_textures+=plan_.tiled_textures;
  for(unsigned n=0;n<count_;++n)if(vm_->noteUse(jobs_[n],fence))return bad(6);*out=fence;note(11,0,count_,plan_.nodes(),plan_.relocations());return 0;
 }
 IOReturn wait(NativeAdrenoSubmit &submit,uint64_t requested,uint64_t ns,const NativeAdrenoRingClock &clock,int (*completion)(void *),void *cookie){
  if(code_||!owner()||!completion||!timeline_.owns(requested)||ns>100000000)return kIOReturnBadArgument;++waits;if(ns)++timed_waits;
  if(timeline_.completed(requested)){note(12);return 0;}if(!active_||requested!=fence)return kIOReturnBadArgument;
  const auto status=submit.wait(uint32_t(requested),&clock,uint32_t((ns+999)/1000));if(status){note(13,uint32_t(status));return status;}
  if(!same())return bad(7);if(completion(cookie))return bad(8);
  if(pool_&&idle_(cookie_)!=1)return kIOReturnBusy;
  for(unsigned n=0;n<count_;++n)if(owners_[n]->scanout()&&(!scanout_owned_||scanout_owned_(scanout_cookie_,owners_[n])!=1))return bad(13);
  /* Keep every job and pin through the actual fence and post-DMA physical
   * cache maintenance. An uncertain cache operation retains the whole job. */
  for(unsigned n=0;n<count_;++n)if(records_[n].imported&&(records_[n].roles&4)){
   if(owners_[n]->acquireDeviceWrites(0,owners_[n]->bytes()))return bad(12);++imported_acquired;}
  for(unsigned n=0;n<count_;++n){if(vm_->retireJobAfterCompletion(jobs_[n]))return bad(9);++retired;owners_[n]=nullptr;jobs_[n]=0;}
  if(pool_&&!pool_->completeAfterIdle(lease_,task_,lease_job_,true))return bad(16);
  if(!timeline_.complete(fence))return bad(17);
  active_=false;completed_fence_=fence;++completed;note(16,0,completed,total_nodes,total_relocations);return 0;
 }
 IOReturn closeReady(NativeAdrenoSubmit &submit,const NativeAdrenoRingClock &clock,int (*completion)(void *),void *cookie){if(code_)return kIOReturnNotReady;return active_?wait(submit,fence,0,clock,completion,cookie):kIOReturnSuccess;}
 int retire(){
  if(!ready(vm_)||scanout_||!stopped_||outstanding()||!vm_->idle(handle_)||(snapshot_&&!same()))return -1;
  if(pool_){if(pool_->admitting(lease_,task_)||!idle_||idle_(cookie_)!=1)return -1;}
  else if(stopped_(cookie_)!=1)return -1;
  if(vm_->unmap(handle_)){bad(10);return -1;}handle_=0;if(gpu_.deviceReferences()||gpu_.release()||mirror_.release()){bad(11);return -1;}phase_=3;return 0;
 }
};
#endif

struct Ace6FillProofs {void *cookie;int (*owner)(void *);int (*stopped)(void *);};
/* Observed exact fill/copy/render contracts. All executable code and shader data
 * are private and immutable; only the declared data BO addresses stay in the
 * task's mapping. This class never receives a wire physical address. */
class Ace6FrozenTurnipFill final {
 Ace6AutomaticSubmission auto_;bool automatic_=false;
 void syncAuto(){submits=auto_.submits;waits=auto_.waits;timed_waits=auto_.timed_waits;held=auto_.held;retired=auto_.retired;fence=auto_.fence;}
 NativeAdrenoMemory memory_;NativeAdrenoVm *vm_=nullptr;Ace6FillProofs proofs_{};
 NativeAdrenoMemory *owners_[NativeAdrenoClientMinObjects]{};uint64_t jobs_[NativeAdrenoClientMinObjects]{},candidates_[NativeAdrenoClientMinObjects]{};uint64_t handle_=0;
 unsigned phase_=0,code_=0;bool staged_=false,verified_=false,copy_=false,render_=false;
 const Ace6TransferContract &contract()const{return Ace6TransferContractFor(copy_,render_);}
 uint32_t mismatch_[3]{};
 bool content(unsigned index,bool after,uint64_t *hash){const auto &c=contract();const auto *p=static_cast<const volatile uint32_t *>(owners_[index]->mapping());uint64_t h=UINT64_C(0xcbf29ce484222325);
  for(unsigned n=0;n<c.bo_bytes[index]/4;++n){uint32_t want=0;if(c.copy&&index==c.input_index&&n>=c.input_offset/4&&n<(c.input_offset+c.transfer_bytes)/4)want=Ace6TransferCopyPattern(n-c.input_offset/4);else if(after&&index==c.output_index&&n>=c.target_offset/4&&n<(c.target_offset+c.transfer_bytes)/4)want=c.render?((((n-c.target_offset/4)%64)^((n-c.target_offset/4)/64))&8?0xff00ff00u:0xff0000ffu):c.copy?Ace6TransferCopyPattern(n-c.target_offset/4):0x6ace0120;const uint32_t v=p[n];if(v!=want){mismatch_[0]=n*4;mismatch_[1]=v;mismatch_[2]=want;return false;}if(hash)for(unsigned j=0;j<4;++j)h=(h^((v>>(j*8))&255))*UINT64_C(0x100000001b3);}
  if(hash)*hash=h;return true;
 }uint32_t *diagnostic_=nullptr;
 void note(unsigned stage,unsigned reason=0,uint64_t a=0,uint64_t b=0,uint64_t c=0){if(!diagnostic_)return;const uint32_t v[]={stage,reason,(uint32_t)a,(uint32_t)(a>>32),(uint32_t)b,(uint32_t)(b>>32),(uint32_t)c,(uint32_t)(c>>32),submits,fence,held,retired,waits,timed_waits,code_,verified_?1u:0u};for(unsigned n=0;n<16;++n)__atomic_store_n(diagnostic_+n,v[n],__ATOMIC_RELEASE);}
 IOReturn reject(unsigned reason,uint64_t a=0,uint64_t b=0,uint64_t c=0){note(200,reason,a,b,c);return kIOReturnBadArgument;}
 IOReturn bad(unsigned code){if(!code_)code_=code;if(diagnostic_){__atomic_store_n(diagnostic_,0xffffu,__ATOMIC_RELEASE);__atomic_store_n(diagnostic_+14,code_,__ATOMIC_RELEASE);}return kIOReturnNotReady;}
 bool owner()const{return proofs_.owner&&proofs_.owner(proofs_.cookie)==1;}
 bool image(bool staged)const{
  if(!memory_.mapping())return false;const auto *p=static_cast<const volatile uint32_t *>(memory_.mapping());
  if(contract().render){const auto &c=contract();size_t input=0,relocation=0;for(unsigned n=0;n<memory_.backingBytes()/4;++n){uint32_t want=0;if(staged){if(input<c.sparse_count&&c.sparse_input[input].index==n)want=c.sparse_input[input++].value;if(relocation<c.relocation_count&&c.relocations[relocation].index==n)want=c.relocations[relocation++].value;}if(p[n]!=want)return false;}return true;}
  for(unsigned n=0;n<memory_.backingBytes()/4;++n){const uint32_t want=staged&&n<contract().private_count?contract().private_words[n]:0;if(p[n]!=want)return false;}return true;
 }
public:
 enum:uint64_t {Iova=0xff0000,CommandBytes=812};
 unsigned submits=0,waits=0,timed_waits=0,held=0,retired=0;uint32_t fence=0;uint64_t output_fnv=0,source_fnv=0;
 bool automaticMode()const{return automatic_;}const Ace6AutomaticSubmission &automatic()const{return auto_;}
 IOReturn bindScanoutTarget(NativeAdrenoMemory *m,void *p,int (*owned)(void *,const NativeAdrenoMemory *)){
  return automatic_?auto_.bindScanoutTarget(m,p,owned):kIOReturnUnsupported;
 }
 IOReturn unbindScanoutTarget(NativeAdrenoMemory *m,int (*idle)(void *),void *p){
  return automatic_?auto_.unbindScanoutTarget(m,idle,p):kIOReturnUnsupported;
 }
 void watch(uint32_t *p){if(automatic_){auto_.watch(p);return;}diagnostic_=p;note(0);}
 bool renderMode()const{return render_;}uint64_t commandIova()const{return automatic_?auto_.commandIova():contract().private_iova+contract().root_offset;}unsigned privateBytes()const{return automatic_?auto_.privateBytes():contract().private_bytes;}
 bool copyMode()const{return copy_;}unsigned boCount()const{return automatic_?auto_.boCount():contract().bo_count;}size_t commandBytes()const{return automatic_?auto_.commandBytes():contract().root_bytes;}
 unsigned code()const{return automatic_?auto_.code():code_;}bool verified()const{return automatic_?auto_.verified():verified_;}bool outstanding()const{return automatic_?auto_.outstanding():held!=retired;}
 bool canReturn()const{if(automatic_)return auto_.canReturn();return !code_&&!outstanding()&&(phase_==0||phase_==3)&&!memory_.backed();}
 bool ready(NativeAdrenoVm *vm)const{
  if(automatic_)return auto_.ready(vm);
  uint64_t va=0;size_t bytes=0;unsigned perm=0;
  return phase_==2&&!code_&&owner()&&vm==vm_&&!vm_->poisoned()&&handle_&&memory_.backed()&&!memory_.imported()&&memory_.writeCombined()&&
   !vm_->describe(handle_,&va,&bytes,&perm)&&va==contract().private_iova&&bytes==contract().private_bytes&&perm==1;
 }
 bool matches(NativeAdrenoVm *vm,uint64_t va,size_t bytes)const{if(automatic_)return auto_.matches(vm,va,bytes);return ready(vm)&&staged_&&va==commandIova()&&bytes==contract().root_bytes&&image(true);}
 uint64_t handle()const{if(automatic_)return auto_.handle();return phase_==2&&!code_?handle_:0;}
 int prepare(NativeAdrenoVm *vm,const Ace6FillProofs &proofs,bool copy=false,bool render=false,bool automatic=false,bool wide=false){
  if(automatic){if(phase_||automatic_||copy||render)return -1;automatic_=true;return auto_.prepare(vm,proofs.cookie,proofs.owner,proofs.stopped,wide);}
  if(phase_||!vm||!proofs.owner||!proofs.stopped||proofs.owner(proofs.cookie)!=1||proofs.stopped(proofs.cookie)!=1)return -1;
  copy_=copy;render_=render;const auto &c=contract();if(!c.bo_count||c.bo_count>NativeAdrenoClientMinObjects||c.private_count*4>c.private_bytes||c.output_index>=c.bo_count||!c.private_bytes||(c.private_bytes&4095)||c.root_offset>c.private_bytes||c.root_bytes>c.private_bytes-c.root_offset)return -1;
  phase_=1;vm_=vm;proofs_=proofs;
  if(memory_.allocate(c.private_bytes,36,true,c.private_bytes)||memory_.makeWriteCombined()||!image(false)||vm_->mapClient(&memory_,c.private_iova,1,0,2,&handle_)||!handle_){bad(1);return -1;}
  phase_=2;return 0;
 }
 IOReturn submit(NativeAdrenoUserClient &core,const Ace6CaptureMapping *maps,const NativeAdrenoAbiSubmit &in,NativeAdrenoSubmit &submit,uint32_t *out,int (*idle)(void *)=nullptr,void *idle_cookie=nullptr){
  if(automatic_){const auto status=auto_.submit(core,maps,in,submit,out,idle,idle_cookie);syncAuto();return status;}
  const auto &c=contract();
  if(!out||!maps||!ready(vm_)||staged_||in.buffer_count!=1||in.reserved||in.queue||in.wait_fence||in.wait_timeout_ns)return reject(1,in.buffer_count,in.queue,in.wait_fence);
  note(1);
  unsigned found=0;uint64_t *handles=candidates_;memset(handles,0,c.bo_count*sizeof(*handles));
  for(unsigned n=0;n<NativeAdrenoClientMinObjects;++n){const auto &b=maps[n];if(!b.handle)continue;unsigned index=0;while(index<c.bo_count&&c.bo_va[index]!=b.iova)++index;
   if(index==c.bo_count||b.bytes!=c.bo_bytes[index]||handles[index]||core.tokenOf(b.handle)!=n+1||!core.mapped(b.handle))return reject(2,b.iova,b.bytes,index);
   auto *m=core.memoryOf(b.handle);uint64_t va=0;size_t bytes=0;unsigned perm=0;const uint64_t job=vm_->handleAt(b.iova);
   const auto described=vm_->describe(job,&va,&bytes,&perm);
   if(diagnostic_&&index<8){const uint32_t v[]={uint32_t(b.iova),uint32_t(m?m->bytes():0),uint32_t(m?m->backingBytes():0),perm};for(unsigned k=0;k<4;++k)__atomic_store_n(diagnostic_+20+index*4+k,v[k],__ATOMIC_RELEASE);}
   if(!m||m->imported()||!m->writeCombined()||!m->mapping()||m->bytes()!=b.bytes||m->backingBytes()!=b.bytes||
    described||va!=b.iova||bytes!=b.bytes||(perm!=1&&perm!=3)||(((c.writable_mask?c.writable_mask:(1u<<c.output_index))&(1u<<index))&&perm!=3))return reject(3,index,m?m->bytes():0,m?m->backingBytes():0);
   handles[index]=b.handle;owners_[index]=m;jobs_[index]=job;++found;
  }
  const unsigned root_index=c.root_index==UINT32_MAX?c.bo_count-1:c.root_index;
  const auto &wire=in.buffers[0];if(found!=c.bo_count||wire.handle!=handles[root_index]||wire.iova!=c.bo_va[root_index]||wire.bytes!=c.root_bytes)return reject(4,wire.iova,wire.bytes,found);
  if(c.render){size_t next=0;for(unsigned index=0;index<c.bo_count;++index){const auto *p=static_cast<const volatile uint32_t *>(owners_[index]->mapping());for(unsigned n=0;n<c.bo_bytes[index]/4;++n){const unsigned word=c.bo_offsets[index]/4+n;uint32_t expected=0;if(next<c.sparse_count&&c.sparse_input[next].index==word)expected=c.sparse_input[next++].value;if(p[n]!=expected)return reject(11,c.bo_offsets[index]+n*4,p[n],expected);}}if(next!=c.sparse_count)return reject(12,next,c.sparse_count);}
  else{
  const auto *root=static_cast<const volatile uint32_t *>(owners_[c.bo_count-1]->mapping());for(unsigned n=0;n<c.root_bytes/4;++n)if(root[n]!=c.original[n])return reject(5,n*4,root[n],c.original[n]);
  const auto *amble=static_cast<const volatile uint32_t *>(owners_[2]->mapping());
  for(unsigned n=0;n<c.code_bytes[1]/4;++n)if(amble[n]!=contract().private_words[c.code_offsets[1]/4+n])return reject(6,n*4,amble[n],contract().private_words[c.code_offsets[1]/4+n]);
  for(unsigned n=0;n<c.code_bytes[2]/4;++n)if(amble[c.code_bytes[1]/4+n]!=contract().private_words[c.code_offsets[2]/4+n])return reject(7,n*4,amble[c.code_bytes[1]/4+n],contract().private_words[c.code_offsets[2]/4+n]);
  }
  if(!content(c.output_index,false,nullptr))return reject(8,mismatch_[0],mismatch_[1],mismatch_[2]);
  if(c.copy&&!content(c.input_index,false,nullptr))return reject(10,mismatch_[0],mismatch_[1],mismatch_[2]);
  auto *p=static_cast<uint32_t *>(memory_.mapping());if(c.render){for(size_t n=0;n<c.sparse_count;++n)p[c.sparse_input[n].index]=c.sparse_input[n].value;for(size_t n=0;n<c.relocation_count;++n)p[c.relocations[n].index]=c.relocations[n].value;}else for(unsigned n=0;n<contract().private_count;++n)p[n]=contract().private_words[n];staged_=true;note(7);
  for(unsigned n=0;n<contract().bo_count;++n){note(8,0,n);if(vm_->holdJob(jobs_[n]))return bad(2);++held;
   if(owners_[n]->publishForDevice(0,owners_[n]->bytes(),((c.writable_mask?c.writable_mask:(1u<<c.output_index))&(1u<<n))!=0,false))return bad(3);}
  if(memory_.publishForDevice(0,c.private_bytes,false,false)||!matches(vm_,commandIova(),c.root_bytes))return bad(4);
  const NativeAdrenoSubmitBuffer ib{handle_,commandIova(),c.root_bytes};uint32_t next=0;
  note(10);const auto submitted=submit.submit(&ib,1,0,&next);if(submitted||!next){note(10,(uint32_t)submitted);return bad(5);}fence=next;++submits;note(11);
  for(unsigned n=0;n<contract().bo_count;++n)if(vm_->noteUse(jobs_[n],fence))return bad(6);
  *out=fence;return 0;
 }
 IOReturn wait(NativeAdrenoSubmit &submit,uint64_t requested,uint64_t ns,const NativeAdrenoRingClock &clock,int (*completed)(void *),void *cookie){
  if(automatic_){const auto status=auto_.wait(submit,requested,ns,clock,completed,cookie);syncAuto();return status;}
  if(code_||!owner()||!fence||requested!=fence||ns>100000000||!completed)return kIOReturnBadArgument;
  const auto &c=contract();
  ++waits;if(ns)++timed_waits;note(12,0,ns);if(verified_)return 0;
  const IOReturn status=submit.wait(fence,&clock,(uint32_t)((ns+999)/1000));if(status){note(13,(uint32_t)status,ns);return status;}
  if(!matches(vm_,commandIova(),c.root_bytes)||!owners_[c.output_index]||owners_[c.output_index]->acquireDeviceWrites(0,c.bo_bytes[c.output_index]))return bad(7);
  if(!content(c.output_index,true,&output_fnv)){note(14,8,mismatch_[0],mismatch_[1],mismatch_[2]);return bad(8);}
  if(c.copy){if(!owners_[c.input_index]||owners_[c.input_index]->acquireDeviceWrites(0,c.bo_bytes[c.input_index]))return bad(7);if(!content(c.input_index,true,&source_fnv)){note(14,13,mismatch_[0],mismatch_[1],mismatch_[2]);return bad(8);}}
  note(15,0,output_fnv,source_fnv);if(completed(cookie))return bad(9);
  for(unsigned n=0;n<contract().bo_count;++n){if(vm_->retireJobAfterCompletion(jobs_[n]))return bad(10);++retired;owners_[n]=nullptr;jobs_[n]=0;}
  verified_=true;note(16);return 0;
 }
 IOReturn closeReady(NativeAdrenoSubmit &submit,const NativeAdrenoRingClock &clock,int (*completed)(void *),void *cookie){
  if(automatic_){const auto status=auto_.closeReady(submit,clock,completed,cookie);syncAuto();return status;}
  if(code_)return kIOReturnNotReady;if(!staged_)return 0;if(!fence)return kIOReturnNotReady;return wait(submit,fence,0,clock,completed,cookie);
 }
 int retire(){
  if(automatic_)return auto_.retire();
  if(!ready(vm_)||proofs_.stopped(proofs_.cookie)!=1||outstanding()||!vm_->idle(handle_)||!image(staged_))return -1;
  if(vm_->unmap(handle_)){bad(11);return -1;}handle_=0;
  if(memory_.deviceReferences()||memory_.release()){bad(12);return -1;}phase_=3;return 0;
 }
};
#endif

struct Ace6FrozenNopProofs {void *cookie;int (*owner)(void *);int (*stopped)(void *);};
/* Private kernel allocation, never handed to clientMemoryForType or imported
 * from a task. One bounded first-command profile, not a general IB validator. */
class Ace6FrozenNopIb final {
 NativeAdrenoMemory memory_;NativeAdrenoVm *vm_=nullptr;Ace6FrozenNopProofs proofs_{};
 uint64_t handle_=0;unsigned phase_=0,code_=0;
 bool write_mode_=false,cross_page_=false,repeat_=false,fill_mode_=false;
 Ace6FrozenTurnipFill fill_;
 int bad(){code_=1;if(memory_.backed())memory_.quarantine();return -1;}
 bool owner()const{return proofs_.owner&&proofs_.owner(proofs_.cookie)==1;}
public:
 enum:uint64_t {Iova=0xff0000,Bytes=8};
 static uint32_t header(){uint32_t h=0;if(AdrenoPM4Type7(A8XX_PM4_CP_NOP,1,&h)!=AdrenoPM4Success)return 0;return h;}
 bool automaticMode()const{return fill_mode_&&fill_.automaticMode();}
 bool renderMode()const{return fill_mode_&&fill_.renderMode();}
 bool copyMode()const{return fill_mode_&&fill_.copyMode();}
 bool fillMode()const{return fill_mode_;}
 Ace6FrozenTurnipFill *fill(){return fill_mode_?&fill_:nullptr;}
 bool ready(NativeAdrenoVm *vm)const{return fill_mode_?fill_.ready(vm):matches(vm,Iova,commandBytes());}
 bool canReturn()const{if(fill_mode_)return fill_.canReturn();return !code_&&(phase_==0||phase_==3)&&!memory_.backed();}
 bool writeMode()const{return write_mode_;}
 bool crossPage()const{return cross_page_;}
 bool repeatMode()const{return repeat_;}
 unsigned rounds()const{if(automaticMode())return UINT32_MAX;return repeat_?Ace6FixedRepeatRounds:1u;}
 unsigned boBytes()const{return Ace6FixedWriteBoBytes(cross_page_);}
 unsigned guardBytes()const{return Ace6FixedWriteGuardBytes(cross_page_);}
 unsigned targetOffset()const{return Ace6FixedWriteTargetOffset(cross_page_);}
 size_t commandBytes()const{if(fill_mode_)return fill_.commandBytes();return write_mode_?(size_t)Ace6FixedWriteIbBytes:(size_t)Bytes;}
 static uint32_t writeHeader(){uint32_t h=0;if(AdrenoPM4Type7(A8XX_PM4_CP_MEM_WRITE,18,&h)!=AdrenoPM4Success)return 0;return h;}
 int prepare(NativeAdrenoVm *vm,const Ace6FrozenNopProofs &proofs,bool write_mode=false,bool cross_page=false,bool repeat=false,bool fill_mode=false,bool copy_mode=false,bool render_mode=false,bool automatic_mode=false,bool wide_mode=false){
  if((copy_mode||render_mode||automatic_mode)&&!fill_mode)return -1;
  if(fill_mode){if(phase_||fill_mode_||write_mode||cross_page||repeat)return -1;fill_mode_=true;return fill_.prepare(vm,{proofs.cookie,proofs.owner,proofs.stopped},copy_mode,render_mode,automatic_mode,wide_mode);}
  if(phase_||!vm||vm->poisoned()||!proofs.owner||!proofs.stopped||
   proofs.owner(proofs.cookie)!=1||proofs.stopped(proofs.cookie)!=1)return -1;
  if((cross_page&&!write_mode)||(repeat&&(!write_mode||!cross_page)))return -1;
  vm_=vm;proofs_=proofs;phase_=1;write_mode_=write_mode;cross_page_=cross_page;repeat_=repeat;
  if(memory_.allocate(4096,36,true,4096)||memory_.makeWriteCombined()||!memory_.mapping())return bad();
  auto *p=static_cast<uint32_t *>(memory_.mapping());p[0]=write_mode_?writeHeader():header();p[1]=write_mode_?0x800000+targetOffset():0;if(!p[0])return bad();
  if(write_mode_){p[2]=0;for(unsigned n=0;n<Ace6FixedWriteWords;++n)p[n+3]=Ace6FixedWritePattern(n);}
  if(vm_->mapClient(&memory_,Iova,1,0,2,&handle_)||!handle_)return bad();
  phase_=2;return 0;
 }
 bool matches(NativeAdrenoVm *vm,uint64_t iova,size_t bytes)const{
  if(fill_mode_)return fill_.matches(vm,iova,bytes);
  if(phase_!=2||code_||!owner()||vm!=vm_||vm_->poisoned()||iova!=Iova||bytes!=commandBytes()||
   !handle_||!memory_.backed()||memory_.imported()||!memory_.writeCombined()||!memory_.mapping())return false;
  const auto *p=static_cast<const volatile uint32_t *>(memory_.mapping());
  if(write_mode_){if(p[0]!=writeHeader()||p[1]!=0x800000+targetOffset()||p[2])return false;
   for(unsigned n=0;n<Ace6FixedWriteWords;++n)if(p[n+3]!=Ace6FixedWritePattern(n))return false;
  }else if(p[0]!=header()||p[1])return false;
  const auto *b=static_cast<const volatile unsigned char *>(memory_.mapping());
  for(size_t i=commandBytes();i<memory_.backingBytes();++i)if(b[i])return false;
  uint64_t address=0;size_t size=0;unsigned permissions=0;
  return !vm_->describe(handle_,&address,&size,&permissions)&&address==Iova&&size==4096&&permissions==1;
 }
 uint64_t handle()const{if(fill_mode_)return fill_.handle();return phase_==2&&!code_?handle_:0;}
 int retire(){
  if(fill_mode_)return fill_.retire();
  if(phase_!=2||code_||!owner()||proofs_.stopped(proofs_.cookie)!=1||!matches(vm_,Iova,commandBytes())||!vm_->idle(handle_))return -1;
  if(vm_->unmap(handle_))return bad();handle_=0;
  if(memory_.deviceReferences()||memory_.release())return bad();phase_=3;return 0;
 }
};
#endif

/* Already included: TurnipSubmitCapture.h */
/* Input: hakios/devices/ace6/gpu/NativeClientScanout.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_CLIENT_SCANOUT_H
#define ACE6_NATIVE_CLIENT_SCANOUT_H
/* Already included: NativeAdrenoUserClient.h */
/* Already included: FrozenTurnipFill.h */
#ifndef ADRENO830_HOST_TEST
#include <IOKit/IOMemoryDescriptor.h>
#endif
/* Kernel-owned task mapping and display callbacks. All operations run on the
 * existing VM owner. The shell retains this record and the borrowed physical
 * descriptor until end succeeds, including client death and failed transport.
 * No physical address, descriptor, proof or task arrives in a wire record. */
struct Ace6NativeClientScanout {
 NativeAdrenoScanoutMapping mapping{};void *cookie=nullptr;
 int (*owned)(void *)=nullptr;
 int (*imported)(void *)=nullptr;
 int (*submitted)(void *,uint64_t)=nullptr;
 int (*completed)(void *,uint64_t,int)=nullptr;
 int (*unimported)(void *,int)=nullptr;
 int (*end)(void *,int,int)=nullptr;
};
class Ace6NativeScanoutSession final {
 const Ace6NativeClientScanout *display_=nullptr;NativeAdrenoMemory *target_=nullptr;
 uint64_t handle_=0,fence_=0;bool imported_=false,pending_=false,failed_=false;
 static int ownedTarget(void *p,const NativeAdrenoMemory *memory){
  auto &s=*static_cast<Ace6NativeScanoutSession *>(p);
  return !s.failed_&&s.target_==memory&&s.display_&&s.display_->owned(s.display_->cookie)==1;
 }
 IOReturn fail(){failed_=true;return kIOReturnNotReady;}
public:
 bool attached()const{return display_!=nullptr;}bool failed()const{return failed_;}
 bool valid(const Ace6NativeClientScanout *d,void *task)const{
  return d&&d->mapping.task==task&&task&&d->mapping.memory&&d->mapping.start&&
   d->mapping.bytes&&!((d->mapping.start|d->mapping.bytes)&16383)&&
   d->mapping.start<=UINT64_MAX-d->mapping.bytes&&d->mapping.memory->getLength()==d->mapping.bytes&&
   d->owned&&d->imported&&d->submitted&&d->completed&&d->unimported&&d->end&&d->owned(d->cookie)==1;
 }
 IOReturn attach(NativeAdrenoUserClient &core,const Ace6NativeClientScanout *d,void *task){
  if(display_||failed_||!valid(d,task))return kIOReturnBadArgument;
  display_=d;core.setScanout(&display_->mapping);return 0;
 }
 bool overlaps(const NativeAdrenoAbiBoImport &in)const{
  if(!display_||!in.bytes)return false;
  if(in.address>UINT64_MAX-in.bytes)return true;
  return in.address<display_->mapping.start+display_->mapping.bytes&&
   display_->mapping.start<in.address+in.bytes;
 }
 IOReturn import(NativeAdrenoUserClient &core,Ace6FrozenTurnipFill &queue,
                 const NativeAdrenoAbiBoImport &in,void *task,NativeAdrenoAbiBoAllocReply *out){
  if(failed_||!display_||handle_||imported_||in.address!=display_->mapping.start||in.bytes!=display_->mapping.bytes||
   display_->owned(display_->cookie)!=1)return kIOReturnBadArgument;
  if(display_->imported(display_->cookie))return fail();imported_=true;
  const auto status=core.importBo(&in,task,out);
  if(status){if(display_->unimported(display_->cookie,1))return fail();imported_=false;return status;}
  handle_=out->handle;target_=core.memoryOf(handle_);
  if(!target_||!target_->scanout()||queue.bindScanoutTarget(target_,this,ownedTarget))return fail();
  return 0;
 }
 IOReturn submitted(uint64_t fence){
  if(!display_||!handle_)return 0;
  if(failed_||pending_||!fence||fence<=fence_||display_->submitted(display_->cookie,fence))return fail();
  fence_=fence;pending_=true;return 0;
 }
 IOReturn completed(int (*idle)(void *),void *cookie){
  if(failed_)return kIOReturnNotReady;if(!pending_)return 0;
  if(!idle||idle(cookie)!=1||display_->completed(display_->cookie,fence_,1))return fail();
  pending_=false;return 0;
 }
 bool target(uint64_t handle)const{return handle_&&handle_==handle;}
 IOReturn unbind(Ace6FrozenTurnipFill &queue,int (*idle)(void *),void *cookie){
  if(failed_||pending_)return kIOReturnNotReady;if(!target_)return 0;
  if(queue.unbindScanoutTarget(target_,idle,cookie))return fail();target_=nullptr;return 0;
 }
 IOReturn released(){
  if(failed_||target_||pending_)return kIOReturnNotReady;
  if(imported_&&display_->unimported(display_->cookie,1))return fail();
  handle_=0;imported_=false;return 0;
 }
 IOReturn end(int mappings_revoked,int (*idle)(void *),void *cookie){
  if(!display_)return 0;
  if(failed_||target_||handle_||imported_||pending_||mappings_revoked!=1||!idle||idle(cookie)!=1||
   display_->end(display_->cookie,1,1))return fail();
  display_=nullptr;return 0;
 }
};
#endif

/* Input: hakios/devices/ace6/gpu/ClientDeviceInfo.h */
// SPDX-License-Identifier: MIT
/* Already included: NativeAdrenoABI.h */
/* Already included: ClientCommandWindowPool.h */
// VM-owner thread only. Preserve board facts, expose only this session's live
// user window, and never disclose the adjacent private command image range.
static __attribute__((unused)) inline bool Ace6ClientDeviceInfo(const NativeAdrenoAbiDeviceInfo &facts,
 const Ace6ClientCommandWindowPool &pool,Ace6ClientCommandWindowPool::Lease lease,
 const void *task,const void *client,NativeAdrenoAbiDeviceInfo *out){
 if(!out)return false;
 auto info=facts;*out={};Ace6ClientCommandWindow window{};
 if(info.reserved||!info.chip_id||info.flags!=NativeAdrenoDeviceClientIova||
  !pool.admitting(lease,task)||!pool.boundTo(lease,task,client)||
  !pool.describe(lease,task,&window)||!Ace6ClientCommandWindowValid(window))return false;
 info.va_start=window.user_start;info.va_size=window.bytes;*out=info;return true;
}

/* Input: hakios/devices/ace6/gpu/LeasedCommandRoute.h */
// SPDX-License-Identifier: MIT
/* Already included: AutomaticSubmission.h */
// VM-worker-only, bounded registration on the shared ring. Only the currently
// registered queue's immutable private snapshot is admitted. The ring guard
// still proves exact framing, hardware RPTR/fence and stop independently.
class Ace6LeasedCommandRoute final {
 NativeAdrenoVm *vm_=nullptr;Ace6AutomaticSubmission *queue_=nullptr;
 void *cookie_=nullptr;int (*owner_)(void *)=nullptr;
 int (*idle_)(void *)=nullptr;int (*ack_)(void *)=nullptr;
 int (*available_)(void *)=nullptr;
 uint32_t last_ack_=0;unsigned completions_=0;bool failed_=false;
 Ace6AutomaticSubmission *waiting_[2]{};unsigned wait_idle_start_[2]{};unsigned count_=0;
 bool fair_=false;unsigned queued_=0,handoffs_=0,deferrals_=0,cancelled_=0;
 unsigned unrouted_idle_deferrals_=0,unrouted_idle_cancellations_=0;
 bool owner()const{return owner_&&owner_(cookie_)==1;}
 bool hardwareAvailable()const{return vm_&&!failed_&&!queue_&&owner()&&idle_(cookie_)==1&&(!available_||available_(cookie_)==1);}
 bool queueWaiter(Ace6AutomaticSubmission *queue){
  for(unsigned n=0;n<count_;++n)if(waiting_[n]==queue)return true;
  if(count_==2)return false;wait_idle_start_[count_]=unrouted_idle_deferrals_;
  waiting_[count_++]=queue;++queued_;return true;
 }
public:
 bool configure(NativeAdrenoVm *vm,void *cookie,int (*owner)(void *),int (*idle)(void *),int (*ack)(void *),int (*available)(void *)=nullptr,bool fair=false){
  if(vm_||!vm||!owner||!idle||!ack||owner(cookie)!=1||idle(cookie)!=1)return false;
  vm_=vm;cookie_=cookie;owner_=owner;idle_=idle;ack_=ack;available_=available;fair_=fair;return true;
 }
 bool active()const{return queue_!=nullptr;}
 unsigned completions()const{return completions_;}
 bool canReturn()const{return !queue_&&!count_&&!failed_;}
 unsigned waiting()const{return count_;}
 unsigned queued()const{return queued_;}unsigned handoffs()const{return handoffs_;}
 unsigned deferrals()const{return deferrals_;}unsigned cancelled()const{return cancelled_;}
 unsigned unroutedIdleDeferrals()const{return unrouted_idle_deferrals_;}
 unsigned unroutedIdleCancellations()const{return unrouted_idle_cancellations_;}
 bool owns(const Ace6AutomaticSubmission *queue)const{return queue&&queue_==queue;}
 bool available()const{return hardwareAvailable()&&!count_;}
 // The legacy Metal queue shares the ring without registering a leased
 // snapshot. It must also yield to queued leases, including the interval
 // after the previous owner acknowledged completion but before FIFO handoff.
 // An unconfigured route preserves the legacy profile's idle/gate checks.
 bool admitsUnrouted(bool hardware_idle,bool gate_available){
  if(!failed_&&!queue_&&count_&&hardware_idle&&gate_available)
   ++unrouted_idle_deferrals_;
  return !failed_&&!queue_&&!count_&&hardware_idle&&gate_available;
 }
 bool cancelWait(Ace6AutomaticSubmission *queue){
  if(!owner()||failed_||!queue)return false;
  for(unsigned n=0;n<count_;++n)if(waiting_[n]==queue){
   // Diagnostic only: this waiter blocked the unrouted Metal path while the
   // hardware and gate were idle, and is now cancelled before any handoff.
   if(hardwareAvailable()&&unrouted_idle_deferrals_>wait_idle_start_[n])++unrouted_idle_cancellations_;
   for(unsigned j=n+1;j<count_;++j){waiting_[j-1]=waiting_[j];wait_idle_start_[j-1]=wait_idle_start_[j];}
   waiting_[--count_]=nullptr;wait_idle_start_[count_]=0;++cancelled_;break;
  }
  return true;
 }
 bool canClose(const Ace6AutomaticSubmission *queue)const{
  return vm_&&!failed_&&owner()&&idle_(cookie_)==1&&
   (queue_?(queue_==queue||(queue&&queue->ready(vm_)&&!queue->outstanding())):(!available_||available_(cookie_)==1));
 }
 bool bind(Ace6AutomaticSubmission *queue){
  if(!vm_||failed_||!owner()||!queue||!queue->ready(vm_)||queue->outstanding())return false;
  if(fair_){
   if(!hardwareAvailable()||(count_&&waiting_[0]!=queue)){
    if(!queueWaiter(queue))return false;
    if(!queue_&&count_&&waiting_[0]!=queue)++deferrals_;
    return false;
   }
   if(count_){for(unsigned n=1;n<count_;++n){waiting_[n-1]=waiting_[n];wait_idle_start_[n-1]=wait_idle_start_[n];}
    waiting_[--count_]=nullptr;wait_idle_start_[count_]=0;++handoffs_;}
  }else if(!hardwareAvailable())return false;
  queue_=queue;return true;
 }
 bool matches(uint64_t va,size_t bytes)const{
  return !failed_&&owner()&&queue_&&queue_->matches(vm_,va,bytes);
 }
 bool matchesBatch(const uint32_t *payload,unsigned count)const{
  return !failed_&&owner()&&queue_&&queue_->matchesBatch(vm_,payload,count);
 }
 int completed(){
  if(failed_||!owner()||!queue_||!queue_->outstanding()||
   !queue_->fence||queue_->fence<=last_ack_||idle_(cookie_)!=1)return -1;
  if(ack_(cookie_)){failed_=true;return -1;}
  last_ack_=queue_->fence;++completions_;return 0;
 }
 bool unbind(Ace6AutomaticSubmission *queue){
  if(failed_||!owner()||!queue||queue_!=queue||idle_(cookie_)!=1||
   queue->outstanding()||!queue->verified()||(available_&&available_(cookie_)!=1))return false;
  queue_=nullptr;return true;
 }
 // A parser refusal before publication has no completion to acknowledge.
 // Keep any poisoned or possibly published queue registered and retained.
 bool cancel(Ace6AutomaticSubmission *queue){
  if(failed_||!owner()||!queue||queue_!=queue||idle_(cookie_)!=1||
   !queue->ready(vm_)||queue->outstanding()||(available_&&available_(cookie_)!=1))return false;
  queue_=nullptr;return true;
 }
};

#include <string.h>

/* Private diagnostic boundary, not an accelerator publication API. The IOKit
 * shell must authenticate the opening task, capture it from the kernel and
 * retain the session until canReturn(). Never accept a task pointer from ABI
 * records. All callbacks below are kernel-only. The default open admits no
 * commands. An explicit kernel-owned ring binding admits submit/fence polling;
 * its owner must keep the ring and hardware alive until this session closes. */
struct Ace6NativeClientEnvironment {
 void *cookie;
 NativeAdrenoVm *(*live_vm)(void *);
 int (*on_worker)(void *);
 /* Synchronous, exactly once; returns zero only after callback completion.
  * Nonzero/uncertain delivery quarantines the persistent request and session.
  * The callback/request may not outlive a successful execute(). */
 int (*execute)(void *,void (*)(void *),void *);
 int (*hold_task)(void *,void *);
 void (*drop_task)(void *,void *);
 /* Make/cache an owned native16 descriptor for this token. Ranges are only
  * valid during this callback; no view may outlive the core's CPU lease. */
 IOReturn (*make_view)(void *,void *,uint32_t,const NativeAdrenoPhysicalSpan *,size_t,size_t);
 /* Remove all IOMemoryMaps, then cached descriptors, before answering zero.
  * token==0 means every view; absence of a view is an idempotent success.
  * Failed/uncertain removal must retain the descriptor and its backing. */
 IOReturn (*drop_views)(void *,void *,uint32_t);
 NativeAdrenoRingClock clock;
 int (*command_completed)(void *)=nullptr;
 const NativeAdrenoAbiDeviceInfo *device_info=nullptr;
 Ace6TurnipSubmitCapture *capture=nullptr;
 int (*command_idle)(void *)=nullptr;
 const Ace6NativeClientScanout *scanout=nullptr;
 // Kernel-owned, VM-owner-serialized reservation. Currently memory-only:
 // automatic command routing is bound separately before exposing submission.
 Ace6ClientCommandWindowPool *window_pool=nullptr;
 Ace6ClientCommandWindowPool::Lease window_lease{};
 Ace6AutomaticSubmission *automatic_queue=nullptr;
 Ace6LeasedCommandRoute *automatic_route=nullptr;
 int (*command_available)(void *)=nullptr;
 void (*allocation_failure)(void *,const char *,IOReturn,uint64_t,uint64_t,
                            uint64_t,uint64_t,uint64_t,size_t,size_t)=nullptr;
};
struct Ace6NativeClientSessionReport {
 uint32_t phase=0,code=0,task_held=0,opens=0,closes=0,calls=0,denied=0;
 uint32_t imports=0,views=0,worker_calls=0;
};
class Ace6NativeClientSession final {
 // The opt-in kernel diagnostic stages only its own unviewed BOs on the VM
 // worker. This grants no external method or userspace memory capability.
 friend class Ace6ClientAdmissionProbe;
 enum {New=0,Opening=1,Live=2,Closing=3,Closed=4,Quarantined=5};
 enum {Open=1,Call=2,View=3,Close=4,BindScanout=5};
 struct Request {
  uint32_t operation=0,selector=0,token=0,entered=0,done=0;
  size_t input_bytes=0,output_bytes=0;IOReturn result=kIOReturnNotReady;
  alignas(uint64_t) unsigned char input[sizeof(NativeAdrenoAbiSubmit)]{},output[128]{};
 } request_;
 Ace6NativeClientEnvironment env_{};
 Ace6NativeScanoutSession scanout_;
 const Ace6NativeClientScanout *scanout_request_=nullptr;
 Ace6NativeClientSessionReport report_{};
 NativeAdrenoUserClient core_;NativeAdrenoRing inert_ring_;NativeAdrenoSubmit inert_submit_;
 NativeAdrenoRing *command_ring_=nullptr;
 Ace6FrozenNopIb *fixed_ib_=nullptr;uint64_t fixed_fence_=0,fixed_source_=0;
 NativeAdrenoAbiSubmit fixed_request_{};
 uint64_t fixed_target_=0;bool fixed_write_verified_=false;
 unsigned fixed_submissions_=0,fixed_verified_count_=0;
 Ace6CaptureMapping capture_maps_[NativeAdrenoClientMinObjects]{};
 NativeAdrenoAbiDeviceInfo device_info_{};bool has_device_info_=false;
 bool window_claimed_=false;
 void *task_=nullptr;NativeAdrenoVm *bound_vm_=nullptr;uint64_t start_=0,bytes_=0;
 mutable uint32_t busy_=0;uint32_t transport_lost_=0;bool core_open_=false,submit_attached_=false,admission_closed_=false;
 bool lost()const{return __atomic_load_n(&transport_lost_,__ATOMIC_ACQUIRE)!=0;}
 bool take()const{uint32_t free=0;return __atomic_compare_exchange_n(&busy_,&free,1,false,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED);}
 void give()const{__atomic_store_n(&busy_,0,__ATOMIC_RELEASE);}
 IOReturn quarantine(uint32_t code){
  if(!report_.code)report_.code=code;report_.phase=Quarantined;
  // A rejected/uncertain executor must never mutate the owner-serialized pool
  // from a producer thread. Its retained claim already prevents window reuse.
  if(window_claimed_&&env_.window_pool&&env_.on_worker&&env_.on_worker(env_.cookie)==1)
   (void)env_.window_pool->quarantine(env_.window_lease,task_);
  return kIOReturnNotReady;
 }
 bool known(uint32_t selector)const{
  switch(selector){case NativeAdrenoMethodQuery:case NativeAdrenoMethodBoAlloc:
   case NativeAdrenoMethodBoImport:case NativeAdrenoMethodBoMap:case NativeAdrenoMethodBoFree:
   case NativeAdrenoMethodBoCpuMap:case NativeAdrenoMethodBoCpuUnmap:return true;
   case NativeAdrenoMethodSubmit:return command_ring_!=nullptr||env_.capture;
   case NativeAdrenoMethodWaitFence:return command_ring_!=nullptr;
   case NativeAdrenoMethodGetDeviceInfo:return has_device_info_;
   case NativeAdrenoMethodSetMetadata:case NativeAdrenoMethodGetMetadata:return has_device_info_;
   default:return false;}
 }
 void logAllocationFailure(const char *stage,IOReturn status,uint64_t bytes){
  if(!env_.allocation_failure)return;
  uint64_t pool=0,other=0,imported=0;core_.usage(&pool,&other,&imported);
  env_.allocation_failure(env_.cookie,stage,status,bytes,bytes_,pool,other,imported,
                          core_.liveObjects(),core_.capacity());
 }
 IOReturn budget(size_t bytes){
  uint64_t pool=0,other=0,imported=0;core_.usage(&pool,&other,&imported);
  if(!bytes||bytes>bytes_||pool>bytes_||other>bytes_-pool||imported>bytes_-pool-other||
   bytes>bytes_-pool-other-imported){
   logAllocationFailure("window",kIOReturnNoResources,bytes);
   return kIOReturnNoResources;
  }
  return kIOReturnSuccess;
 }
 void resetRequest(){memset(&request_,0,sizeof(request_));request_.result=kIOReturnNotReady;}
 bool closeIdle(){
  const uint64_t began=env_.clock.now_us(env_.clock.cookie);uint64_t previous=began;
  // The deadline handles normal clocks; a finite work budget also bounds a
  // broken/stalled clock. No retirement is permitted on either failure.
  for(unsigned polls=0;polls<1000000;++polls){
   const int idle=env_.command_idle(env_.cookie);
   const uint64_t now=env_.clock.now_us(env_.clock.cookie);
   if(now<previous||now-began>=100000||idle<0||idle>1)return false;
   if(idle==1)return true;
   previous=now;
   if(env_.clock.idle&&env_.clock.idle(env_.clock.cookie))return false;
  }
  return false;
 }
 IOReturn finishFixedWrite(){
  if(!fixed_target_)return fixed_write_verified_?kIOReturnSuccess:kIOReturnNotReady;
  IOReturn result=inert_submit_.wait((uint32_t)fixed_fence_,&env_.clock,0);if(result)return result;
  auto *m=core_.memoryOf(fixed_source_);if(!m||m->imported()||m->bytes()!=fixed_ib_->boBytes()||m->backingBytes()!=fixed_ib_->guardBytes()||
   !m->mapping()||core_.mappingLeases(core_.tokenOf(fixed_source_))||m->acquireDeviceWrites(0,m->bytes()))return quarantine(14);
  const auto *p=static_cast<const volatile uint32_t *>(m->mapping());
  for(unsigned n=0;n<fixed_ib_->guardBytes()/4;++n){uint32_t want=n==0?Ace6FrozenNopIb::header():0;
   if(n>=fixed_ib_->targetOffset()/4&&n<fixed_ib_->targetOffset()/4+Ace6FixedWriteWords)want=Ace6FixedWritePattern(n-fixed_ib_->targetOffset()/4);
   if(p[n]!=want)return quarantine(14);}
  if(env_.command_completed&&env_.command_completed(env_.cookie))return quarantine(14);
  if(bound_vm_->retireJobAfterCompletion(fixed_target_))return quarantine(14);
  fixed_target_=0;fixed_write_verified_=true;++fixed_verified_count_;return 0;
 }
 IOReturn waitAutomatic(uint64_t fence,uint64_t timeout){
  const auto status=env_.automatic_queue->wait(inert_submit_,fence,timeout,env_.clock,env_.command_completed,env_.cookie);
  if(!status&&env_.automatic_route&&env_.automatic_route->owns(env_.automatic_queue)&&
   !env_.automatic_queue->outstanding()&&!env_.automatic_route->unbind(env_.automatic_queue))return quarantine(19);
  return status;
 }
 IOReturn callInner(){
  auto &q=request_;
  if(env_.automatic_queue&&q.selector==NativeAdrenoMethodSubmit){
   memcpy(&fixed_request_,q.input,sizeof(fixed_request_));
   const auto &in=fixed_request_;
   // A dependency belongs to this queue, never to a global ring fence. A
   // pending predecessor is retired through the same proof as WaitFence.
   // Timeout or uncertain completion retains the route and every DMA hold.
   if(in.wait_timeout_ns>100000000||(!in.wait_fence&&in.wait_timeout_ns)||
    (in.wait_fence&&!env_.automatic_queue->ownsFence(in.wait_fence)))return kIOReturnUnsupported;
   if(in.wait_fence&&!env_.automatic_queue->fenceCompleted(in.wait_fence)){
    if(!in.buffer_count||in.buffer_count>NativeAdrenoAbiMaxBuffers||in.reserved||in.queue)return kIOReturnUnsupported;
    if(env_.automatic_route&&!env_.automatic_route->owns(env_.automatic_queue))return quarantine(19);
    const auto status=waitAutomatic(in.wait_fence,in.wait_timeout_ns);if(status)return status;
   }
   // An older dependency may already be done while a newer private image is
   // still in flight. Its completion does not make that image reusable.
   if(env_.automatic_queue->outstanding())return kIOReturnBusy;
   // Retirement does not grant a new turn: bind preserves queued peers' FIFO.
   if(env_.automatic_route&&!env_.automatic_route->bind(env_.automatic_queue))return kIOReturnBusy;
   uint32_t fence=0;
   const auto status=env_.automatic_queue->submit(core_,capture_maps_,fixed_request_,inert_submit_,&fence,env_.command_idle,env_.cookie);
   if(status&&env_.automatic_route&&!env_.automatic_queue->outstanding()&&
    !env_.automatic_route->cancel(env_.automatic_queue))return quarantine(19);
   if(!status){NativeAdrenoAbiSubmitReply out{fence};memcpy(q.output,&out,sizeof(out));}
   return status;
  }
  if(env_.capture&&q.selector==NativeAdrenoMethodSubmit){
   memcpy(&fixed_request_,q.input,sizeof(fixed_request_));
   return env_.capture->observe(core_,*bound_vm_,fixed_request_,capture_maps_);
  }
  const bool tracked=env_.capture||env_.automatic_queue||(fixed_ib_&&fixed_ib_->fillMode());
  if(fixed_ib_&&fixed_ib_->fillMode()&&q.selector==NativeAdrenoMethodSubmit){
   if(fixed_ib_->automaticMode()){
    const auto &queue=fixed_ib_->fill()->automatic();
    // Hardware can be idle while the previous fence still owns the private
    // command image. Report backpressure so the caller waits for retirement.
    if(!queue.code()&&queue.outstanding())return kIOReturnBusy;
   }
   if(env_.command_available&&env_.command_available(env_.cookie)!=1)return kIOReturnBusy;
   memcpy(&fixed_request_,q.input,sizeof(fixed_request_));uint32_t fence=0;const auto status=fixed_ib_->fill()->submit(core_,capture_maps_,fixed_request_,inert_submit_,&fence,env_.command_idle,env_.cookie);
   if(!status){if(scanout_.submitted(fence))return quarantine(16);NativeAdrenoAbiSubmitReply out{fence};memcpy(q.output,&out,sizeof(out));}return status;
  }
  uint32_t capture_freed=0;
  if(tracked&&q.selector==NativeAdrenoMethodBoFree){NativeAdrenoAbiBoFree in{};memcpy(&in,q.input,sizeof(in));capture_freed=core_.tokenOf(in.handle);}
  if(fixed_ib_&&q.selector==NativeAdrenoMethodSubmit){
   memcpy(&fixed_request_,q.input,sizeof(fixed_request_));const auto *in=&fixed_request_;
   if(fixed_target_||fixed_submissions_>=fixed_ib_->rounds()||
    (fixed_submissions_&&(!fixed_ib_->repeatMode()||fixed_submissions_!=fixed_verified_count_))||
    in->buffer_count!=1||in->reserved||in->queue||in->wait_fence||in->wait_timeout_ns||
    !fixed_source_||in->buffers[0].handle!=fixed_source_||in->buffers[0].iova!=start_||in->buffers[0].bytes!=8)return kIOReturnBadArgument;
   auto *memory=core_.memoryOf(fixed_source_);
   if(!memory||memory->imported()||!memory->mapping()||!core_.mapped(fixed_source_)||
    !fixed_ib_->matches(bound_vm_,Ace6FrozenNopIb::Iova,fixed_ib_->commandBytes()))return kIOReturnBadArgument;
   const auto *words=static_cast<const volatile uint32_t *>(memory->mapping());
   if(words[0]!=Ace6FrozenNopIb::header()||words[1])return kIOReturnBadArgument;
   if(fixed_ib_->writeMode()){
    const uint32_t token=core_.tokenOf(fixed_source_);uint64_t va=0;size_t bytes=0;unsigned perm=0;
    if(memory->bytes()!=fixed_ib_->boBytes()||memory->backingBytes()!=fixed_ib_->guardBytes()||!memory->writeCombined()||core_.mappingLeases(token)||env_.drop_views(env_.cookie,task_,token))return kIOReturnBadArgument;
    const auto *p=static_cast<const volatile unsigned char *>(memory->mapping());for(unsigned n=8;n<fixed_ib_->guardBytes();++n)if(p[n])return kIOReturnBadArgument;
    const uint64_t target=bound_vm_->handleAt(start_);
    if(!target||bound_vm_->describe(target,&va,&bytes,&perm)||va!=start_||bytes!=fixed_ib_->boBytes()||perm!=3||bound_vm_->holdJob(target))return kIOReturnBadArgument;
    fixed_target_=target;
   }
   const uint32_t before=command_ring_->lastSubmitted();
   NativeAdrenoSubmitBuffer buffer{fixed_ib_->handle(),Ace6FrozenNopIb::Iova,fixed_ib_->commandBytes()};uint32_t fence=0;
   const IOReturn status=inert_submit_.submit(&buffer,1,0,&fence);
   if(!status){fixed_fence_=fence;++fixed_submissions_;if(fixed_target_&&bound_vm_->noteUse(fixed_target_,fence))return quarantine(14);NativeAdrenoAbiSubmitReply out{fence};memcpy(q.output,&out,sizeof(out));}
   else if(fixed_target_){if(inert_submit_.poisoned()||command_ring_->poisoned()||bound_vm_->poisoned()||command_ring_->lastSubmitted()!=before)return quarantine(14);
    if(bound_vm_->retireJobAfterCompletion(fixed_target_))return quarantine(14);fixed_target_=0;}
   return status;
  }
  if(q.selector==NativeAdrenoMethodWaitFence){
   NativeAdrenoAbiWaitFence in{};memcpy(&in,q.input,sizeof(in));
   if(env_.automatic_queue){
    return waitAutomatic(in.fence,in.timeout_ns);
   }
   /* This diagnostic worker only polls. Sleeping completion needs the
    * platform's event/stop ownership before it can be admitted. */
   if(fixed_ib_&&fixed_ib_->fillMode()){
    const auto status=fixed_ib_->fill()->wait(inert_submit_,in.fence,in.timeout_ns,env_.clock,env_.command_completed,env_.cookie);
    if(!status&&!fixed_ib_->fill()->outstanding()&&scanout_.completed(env_.command_idle,env_.cookie))return quarantine(16);
    return status;
   }
   if(in.timeout_ns)return kIOReturnUnsupported;
   if(fixed_ib_){if(!fixed_fence_||in.fence!=fixed_fence_)return kIOReturnBadArgument;
    return fixed_ib_->writeMode()?finishFixedWrite():inert_submit_.wait((uint32_t)fixed_fence_,&env_.clock,0);}
  }
  if(fixed_target_&&q.selector==NativeAdrenoMethodBoCpuMap)return kIOReturnBusy;
  if(fixed_ib_&&!fixed_ib_->fillMode()&&q.selector==NativeAdrenoMethodBoMap){NativeAdrenoAbiBoMap in{};memcpy(&in,q.input,sizeof(in));
   if(in.iova!=start_||(fixed_source_&&fixed_source_!=in.handle))return kIOReturnBadArgument;}
  if(q.selector==NativeAdrenoMethodBoImport){
   NativeAdrenoAbiBoImport in{};NativeAdrenoAbiBoAllocReply out{};memcpy(&in,q.input,sizeof(in));
   if(in.bytes>SIZE_MAX)return kIOReturnBadArgument;
   IOReturn s=budget((size_t)in.bytes);if(!s){
    s=scanout_.overlaps(in)?scanout_.import(core_,*fixed_ib_->fill(),in,task_,&out):core_.importBo(&in,task_,&out);
    if(scanout_.failed())return quarantine(16);
   }
   if(!s){memcpy(q.output,&out,sizeof(out));report_.imports++;}return s;
  }
  if(q.selector==NativeAdrenoMethodBoAlloc){
   NativeAdrenoAbiBoAlloc in{};memcpy(&in,q.input,sizeof(in));
   if(in.bytes>SIZE_MAX)return kIOReturnBadArgument;
   const IOReturn s=budget((size_t)in.bytes);if(s)return s;
  }
  if(q.selector==NativeAdrenoMethodBoCpuUnmap){
   NativeAdrenoAbiBoCpuUnmap in{};memcpy(&in,q.input,sizeof(in));
   if(in.reserved||core_.tokenOf(in.handle)!=in.token||!in.token||!core_.mappingLeases(in.token))return kIOReturnBadArgument;
   if(core_.mappingLeases(in.token)==1){const IOReturn s=env_.drop_views(env_.cookie,task_,in.token);if(s)return quarantine(8);}
  }
  if(q.selector==NativeAdrenoMethodBoFree){
   NativeAdrenoAbiBoFree in{};memcpy(&in,q.input,sizeof(in));const uint32_t token=core_.tokenOf(in.handle);
   if(!token)return kIOReturnBadArgument;if(core_.mappingLeases(token))return kIOReturnBusy;
   const IOReturn s=env_.drop_views(env_.cookie,task_,token);if(s)return quarantine(9);
   if(scanout_.target(in.handle)){
    if(fixed_ib_->fill()->outstanding())return kIOReturnBusy;
    if(scanout_.unbind(*fixed_ib_->fill(),env_.command_idle,env_.cookie))return quarantine(16);
    const auto status=core_.freeBo(&in);if(status||scanout_.released())return quarantine(16);
    if(tracked&&capture_freed&&capture_freed<=NativeAdrenoClientMinObjects)capture_maps_[capture_freed-1]={};
    return 0;
   }
  }
  IOReturn s=core_.dispatch(q.selector,q.input,q.input_bytes,q.output,q.output_bytes,&env_.clock);
  if(s&&q.selector==NativeAdrenoMethodBoAlloc&&env_.allocation_failure){
   NativeAdrenoAbiBoAlloc in{};memcpy(&in,q.input,sizeof(in));
   const bool slots_full=s==kIOReturnNoResources&&core_.liveObjects()==core_.capacity();
   logAllocationFailure(slots_full?"object-slots":"backing",s,in.bytes);
  }
  if(!s&&tracked&&q.selector==NativeAdrenoMethodBoMap){NativeAdrenoAbiBoMap in{};memcpy(&in,q.input,sizeof(in));
   const unsigned token=core_.tokenOf(in.handle);auto *m=core_.memoryOf(in.handle);
   if(!token||token>NativeAdrenoClientMinObjects||!m)return quarantine(15);
   capture_maps_[token-1]={in.handle,in.iova,m->bytes()};}
  if(!s&&capture_freed&&capture_freed<=NativeAdrenoClientMinObjects)capture_maps_[capture_freed-1]={};
  if(!s&&fixed_ib_&&!fixed_ib_->fillMode()&&q.selector==NativeAdrenoMethodBoMap){NativeAdrenoAbiBoMap in{};memcpy(&in,q.input,sizeof(in));fixed_source_=in.handle;}
  if(!s&&fixed_ib_&&!fixed_ib_->fillMode()&&q.selector==NativeAdrenoMethodBoFree){NativeAdrenoAbiBoFree in{};memcpy(&in,q.input,sizeof(in));if(in.handle==fixed_source_)fixed_source_=0;}
  if(!s&&q.selector==NativeAdrenoMethodQuery){NativeAdrenoAbiParams out{};memcpy(&out,q.output,sizeof(out));
   out.max_bo_bytes=bytes_;memcpy(q.output,&out,sizeof(out));}
  return s;
 }
 static void worker(void *p){static_cast<Ace6NativeClientSession *>(p)->work();}
 void work(){
  auto &q=request_;
  uint32_t fresh=0;
  if(lost()||!__atomic_compare_exchange_n(&q.entered,&fresh,1,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)){
   __atomic_store_n(&transport_lost_,1,__ATOMIC_RELEASE);return;}
  report_.worker_calls++;
  if(!env_.on_worker(env_.cookie)){q.result=quarantine(2);__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;}
  NativeAdrenoVm *vm=env_.live_vm(env_.cookie);
  if(!vm||vm->poisoned()||(bound_vm_&&vm!=bound_vm_)){q.result=quarantine(3);__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;}
  if(q.operation==Open)bound_vm_=vm;
  if(env_.window_pool&&q.operation!=Open&&q.operation!=Close){
   NativeAdrenoAbiDeviceInfo current{};
   if(!window_claimed_||!Ace6ClientDeviceInfo(device_info_,*env_.window_pool,env_.window_lease,task_,this,&current)||
    current.va_start!=start_||current.va_size!=bytes_){
    q.result=kIOReturnNotReady;__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;
   }
  }
  if(q.operation==Open){
   if(env_.window_pool){
    auto &pool=*env_.window_pool;
    if(env_.automatic_queue&&!env_.automatic_queue->boundClient(vm,&pool,env_.window_lease,task_)){
     q.result=kIOReturnNotReady;__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;
    }
    if(!pool.claimClient(env_.window_lease,task_,this)){
     q.result=kIOReturnNotReady;__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;
    }
    window_claimed_=true;
    if(!Ace6ClientDeviceInfo(device_info_,pool,env_.window_lease,task_,this,&device_info_)||
     device_info_.va_start!=start_||device_info_.va_size!=bytes_){
     if(!pool.unclaimAfterUnmap(env_.window_lease,task_,this,true,true))q.result=quarantine(17);
     else{window_claimed_=false;q.result=kIOReturnBadArgument;}
     __atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;
    }
   }
   if(fixed_ib_&&!fixed_ib_->ready(vm)){q.result=kIOReturnNotReady;__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;}
   NativeAdrenoRing *ring=command_ring_?command_ring_:&inert_ring_;
   q.result=inert_submit_.attach(vm,ring);
   if(!q.result){submit_attached_=true;q.result=core_.open(NativeAdrenoAbiVersion,vm,&inert_submit_,ring,39,36,NativeAdrenoClientMinObjects);}
   if(!q.result){core_open_=true;q.result=core_.setScope(0,start_,bytes_);}
   if(!q.result&&has_device_info_)q.result=core_.attachDeviceInfo(&device_info_);
   if(!q.result&&env_.scanout)q.result=scanout_.attach(core_,env_.scanout,task_);
   if(q.result){
    if(core_open_){if(core_.close())q.result=quarantine(4);else core_open_=false;}
    if(submit_attached_&&!core_open_){if(inert_submit_.detach())q.result=quarantine(4);else submit_attached_=false;}
    if(window_claimed_&&!core_open_&&!submit_attached_&&report_.phase!=Quarantined){
     if(!env_.window_pool->unclaimAfterUnmap(env_.window_lease,task_,this,true,true))q.result=quarantine(17);
     else window_claimed_=false;
    }
   }
  }else if(q.operation==Call){q.result=callInner();
  }else if(q.operation==View){
   NativeAdrenoMemory *m=core_.memoryForToken(q.token);
   const NativeAdrenoPhysicalSpan *spans=nullptr;size_t count=0,bytes=0;
   q.result=Ace6NativeAdrenoCpuView(m,&spans,&count,&bytes)?kIOReturnBadArgument:
    env_.make_view(env_.cookie,task_,q.token,spans,count,bytes);
   if(!q.result)report_.views++;else if(m)q.result=quarantine(13);
  }else if(q.operation==BindScanout){
   q.result=scanout_.attach(core_,scanout_request_,task_);
  }else if(q.operation==Close){
   // The dying task cannot retry a close RPC. Keep the whole queue and all
   // mappings pinned while the VM owner polls real idle for a bounded time.
   if(env_.automatic_route&&env_.automatic_route->owns(env_.automatic_queue)&&env_.automatic_queue->outstanding()){
    if(!closeIdle()){
     q.result=quarantine(20);__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;
    }
   }
   if(env_.automatic_route&&!env_.automatic_route->cancelWait(env_.automatic_queue)){
    q.result=quarantine(19);__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;
   }
   if(env_.automatic_route&&!env_.automatic_route->canClose(env_.automatic_queue)){
    q.result=kIOReturnBusy;__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;
   }
   if(env_.window_pool&&(!window_claimed_||!env_.window_pool->boundTo(env_.window_lease,task_,this)||
    !env_.window_pool->closeAdmission(env_.window_lease,task_))){
    q.result=quarantine(17);__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);return;
   }
   q.result=env_.automatic_queue?env_.automatic_queue->closeReady(inert_submit_,env_.clock,env_.command_completed,env_.cookie):kIOReturnSuccess;
   if(!q.result&&env_.automatic_route&&env_.automatic_route->owns(env_.automatic_queue)&&
    !env_.automatic_route->unbind(env_.automatic_queue))q.result=quarantine(19);
   if(!q.result)q.result=env_.drop_views(env_.cookie,task_,0);
   if(!q.result&&fixed_ib_&&fixed_ib_->fillMode())q.result=fixed_ib_->fill()->closeReady(inert_submit_,env_.clock,env_.command_completed,env_.cookie);
   if(!q.result&&scanout_.attached()){
    if(scanout_.completed(env_.command_idle,env_.cookie)||scanout_.unbind(*fixed_ib_->fill(),env_.command_idle,env_.cookie))q.result=quarantine(16);
   }
   if(!q.result&&fixed_target_){q.result=finishFixedWrite();if(q.result)q.result=quarantine(14);}
   if(q.result)q.result=quarantine(5);
   else{q.result=core_.releaseAll(&env_.clock,0);
    if(q.result)q.result=quarantine(6);
    else{core_open_=false;
     if(scanout_.attached()&&(scanout_.released()||scanout_.end(1,env_.command_idle,env_.cookie)))q.result=quarantine(16);
     if(!q.result){q.result=inert_submit_.detach();if(q.result)q.result=quarantine(7);else submit_attached_=false;}}}
   if(!q.result&&window_claimed_){
    if(env_.automatic_queue&&env_.automatic_queue->retire())q.result=quarantine(18);
   }
   if(!q.result&&window_claimed_){
    if(!env_.window_pool->unclaimAfterUnmap(env_.window_lease,task_,this,true,true))q.result=quarantine(17);
    else window_claimed_=false;
   }
  }else q.result=quarantine(10);
  if(vm->poisoned())q.result=quarantine(11);__atomic_store_n(&q.done,1,__ATOMIC_RELEASE);
 }
 IOReturn run(){
  const int transport=env_.execute(env_.cookie,worker,this);
  if(transport||lost()||__atomic_load_n(&request_.entered,__ATOMIC_ACQUIRE)!=1||__atomic_load_n(&request_.done,__ATOMIC_ACQUIRE)!=1){
   // A timed-out callback may still run: never touch its non-atomic report,
   // core or request. The publisher retains this whole instance permanently.
   __atomic_store_n(&transport_lost_,1,__ATOMIC_RELEASE);return kIOReturnNotReady;}
  if(report_.phase==Quarantined)return kIOReturnNotReady;
  return request_.result;
 }
 bool authorized(void *task){if(!task||task!=task_){report_.denied++;return false;}return true;}
 IOReturn closeHeld(){
  if(report_.phase!=Live)return kIOReturnNotReady;
  report_.phase=Closing;resetRequest();request_.operation=Close;const IOReturn status=run();
  if(status==kIOReturnBusy&&report_.phase==Closing)report_.phase=Live;
  if(!status&&!lost()){report_.phase=Closed;report_.closes++;env_.drop_task(env_.cookie,task_);task_=nullptr;report_.task_held=0;}
  return status;
 }
public:
 // VM worker only, independent of any userspace WaitFence. A zero-time poll
 // uses the same immutable-image, real ring/gate, idle and cache proofs.
 IOReturn pollAutomaticCompletion(){
  if(!env_.on_worker||env_.on_worker(env_.cookie)!=1)return kIOReturnNotPermitted;
  if(!take())return kIOReturnBusy;
  IOReturn status=kIOReturnNotReady;
  if(!lost()&&report_.phase==Live&&!admission_closed_&&env_.automatic_queue){
   status=0;
   if(env_.automatic_queue->outstanding()){
    if(env_.automatic_route&&!env_.automatic_route->owns(env_.automatic_queue))status=quarantine(19);
    else status=waitAutomatic(env_.automatic_queue->fence,0);
   }
  }
  give();return status;
 }
 unsigned fixedWritesVerified()const{if(!take())return 0;if(lost()){give();return 0;}const unsigned count=fixed_verified_count_;give();return count;}
 bool fixedWriteVerified()const{if(!take())return false;if(lost()){give();return false;}const bool ok=fixed_write_verified_;give();return ok;}
 Ace6NativeClientSession()=default;
 Ace6NativeClientSession(const Ace6NativeClientSession&)=delete;
 Ace6NativeClientSession&operator=(const Ace6NativeClientSession&)=delete;
 // A quarantined instance, request and task reference must remain allocated.
 bool transportLost()const{return lost();}
 bool canReturn()const{if(!take())return false;if(lost()){give();return false;}const bool ok=(report_.phase==New||report_.phase==Closed)&&!report_.task_held;give();return ok;}
 /* Close admission permanently before draining the publisher. close() is
  * still admitted; a quarantined session and its request remain allocated. */
 bool seal(){if(!take())return false;if(lost()){give();return false;}admission_closed_=true;if(report_.phase==New)report_.phase=Closed;
  const bool ok=report_.phase==Closed&&!report_.task_held;give();return ok;}
 bool snapshot(Ace6NativeClientSessionReport *out)const{if(!out||!take())return false;if(lost()){give();return false;}*out=report_;give();return true;}
 IOReturn open(void *task,const Ace6NativeClientEnvironment &env,uint64_t start,uint64_t bytes,NativeAdrenoRing *command_ring=nullptr,Ace6FrozenNopIb *fixed_ib=nullptr){
  if(!take())return kIOReturnBusy;
  if(lost()){give();return kIOReturnNotReady;}
  if(report_.phase!=New||admission_closed_){give();return kIOReturnBusy;}
  if((env.automatic_route&&!env.automatic_queue)||(!env.window_pool&&(env.window_lease.pool||env.window_lease.token||env.automatic_queue))||
   (env.window_pool&&(!env.device_info||fixed_ib||env.capture||env.scanout||
    (env.automatic_queue?(!command_ring||!env.command_idle||!env.command_completed):command_ring!=nullptr)||
    env.window_lease.pool!=env.window_pool||!env.window_lease.token||start>UINT32_MAX||bytes>UINT32_MAX||
    ((start|bytes)&16383u)))){give();return kIOReturnBadArgument;}
  if(env.capture&&(command_ring||fixed_ib||!env.device_info)){give();return kIOReturnBadArgument;}
  if(fixed_ib&&!command_ring){give();return kIOReturnBadArgument;}
  if(env.scanout&&(!fixed_ib||!fixed_ib->automaticMode()||env.capture||!env.command_idle||!scanout_.valid(env.scanout,task))){give();return kIOReturnBadArgument;}
  if(fixed_ib&&(fixed_ib->repeatMode()||fixed_ib->fillMode())&&!env.command_completed){give();return kIOReturnBadArgument;}
  if(fixed_ib&&fixed_ib->writeMode()&&start!=0x800000){give();return kIOReturnBadArgument;}
  if(command_ring&&(!command_ring->attached()||command_ring->poisoned())){give();return kIOReturnNotReady;}
  if(!task||!env.live_vm||!env.on_worker||!env.execute||!env.hold_task||!env.drop_task||!env.make_view||!env.drop_views||
   !env.clock.now_us||start<0x800000||!bytes||((start|bytes)&4095)||
   !(env.window_pool||(start<=0x1000000&&bytes<=0x1000000-start)||
    ((!command_ring&&env.device_info&&start==Ace6WideClientStart&&bytes==Ace6WideClientBytes)||
     (command_ring&&fixed_ib&&fixed_ib->automaticMode()&&env.device_info&&start==Ace6WideClientStart&&bytes==Ace6WideAutoBytes&&fixed_ib->fill()->privateBytes()==bytes)))){give();return kIOReturnBadArgument;}
  if(env.device_info){const auto &info=*env.device_info;
   if(info.reserved||!info.chip_id||info.flags!=NativeAdrenoDeviceClientIova||
    (!env.window_pool&&(info.va_start!=start||info.va_size!=bytes||((info.va_start|info.va_size)&4095)))){give();return kIOReturnBadArgument;}
   device_info_=info;has_device_info_=true;
  }
  env_=env;task_=task;start_=start;bytes_=bytes;command_ring_=command_ring;fixed_ib_=fixed_ib;
  if(env_.hold_task(env_.cookie,task_)){task_=nullptr;give();return kIOReturnNoResources;}
  report_.task_held=1;report_.phase=Opening;resetRequest();request_.operation=Open;
  const IOReturn status=run();
  if(lost()){give();return status;}
  if(!status){report_.phase=Live;report_.opens++;}
  else if(report_.phase!=Quarantined){env_.drop_task(env_.cookie,task_);task_=nullptr;report_.task_held=0;report_.phase=Closed;}
  give();return status;
 }
 IOReturn call(void *task,uint32_t method,const void *input,size_t input_bytes,void *output,size_t output_bytes){
  if(!take())return kIOReturnBusy;
  if(lost()){give();return kIOReturnNotReady;}
  if(!authorized(task)){give();return kIOReturnNotPermitted;}
  if(report_.phase!=Live){give();return kIOReturnNotReady;}
  if(!known(method)){report_.denied++;give();return kIOReturnUnsupported;}
  if(admission_closed_){give();return kIOReturnNotReady;}
  const size_t ni=NativeAdrenoUserClient::inputSize(method),no=NativeAdrenoUserClient::outputSize(method);
  if(input_bytes!=ni||output_bytes!=no||ni>sizeof(request_.input)||no>sizeof(request_.output)||
   (ni&&!input)||(no&&!output)){give();return kIOReturnBadArgument;}
  resetRequest();request_.operation=Call;request_.selector=method;request_.input_bytes=ni;request_.output_bytes=no;
  if(ni)memcpy(request_.input,input,ni);const IOReturn status=run();
  if(lost()){give();return status;}
  if(!status&&no)memcpy(output,request_.output,no);report_.calls++;give();return status;
 }
 IOReturn view(void *task,uint32_t token){
  if(!take())return kIOReturnBusy;if(lost()){give();return kIOReturnNotReady;}if(!authorized(task)){give();return kIOReturnNotPermitted;}
  if(report_.phase!=Live||admission_closed_){give();return kIOReturnNotReady;}
  resetRequest();request_.operation=View;request_.token=token;const IOReturn status=run();give();return status;
 }
 IOReturn bindScanout(void *task,const Ace6NativeClientScanout *display){
  if(!take())return kIOReturnBusy;if(lost()){give();return kIOReturnNotReady;}
  if(!authorized(task)){give();return kIOReturnNotPermitted;}
  if(report_.phase!=Live||admission_closed_||scanout_.attached()||!fixed_ib_||!fixed_ib_->automaticMode()||
   env_.capture||!env_.command_idle||!display){give();return kIOReturnNotReady;}
  scanout_request_=display;resetRequest();request_.operation=BindScanout;const auto status=run();
  if(!lost())scanout_request_=nullptr;give();return status;
 }
 IOReturn close(void *task){
  if(!take())return kIOReturnBusy;if(lost()){give();return kIOReturnNotReady;}if(!authorized(task)){give();return kIOReturnNotPermitted;}
  const IOReturn status=closeHeld();
  give();return status;
 }
 /* Kernel-owned publisher teardown/clientDied path. It does not infer an
  * owner from current_task() and is never a userspace external method. */
 IOReturn shutdown(){
  if(!take())return kIOReturnBusy;if(lost()){give();return kIOReturnNotReady;}admission_closed_=true;
  if(report_.phase==New)report_.phase=Closed;
  const IOReturn status=report_.phase==Closed?kIOReturnSuccess:closeHeld();give();return status;
 }
};
#endif

/* Input: hakios/devices/ace6/gpu/ClientAdmissionProbe.h */
// SPDX-License-Identifier: MIT
/* Already included: NativeClientSession.h */
/* Already included: LeasedCommandRoute.h */
/* Input: hakios/devices/ace6/gpu/StandardSessionContract.h */
// SPDX-License-Identifier: MIT
// Each Vulkan program enumerates with a temporary connection, then opens its
// logical device. Every standard connection runs the same admission probe.
namespace Ace6StandardSession {
enum : unsigned {
 Programs=2,
 SessionsPerProgram=2,
 SessionGoal=Programs*SessionsPerProgram,
 AdmissionJobsPerSession=3,
 AdmissionJobs=SessionGoal*AdmissionJobsPerSession
};
}

// Bounded, opt-in admission diagnostic on the existing VM worker. Own storage
// and sessions persist on failure. Optional kernel-bound queues exercise real
// GPU writes; no CPU user view or host-authored submission is used.
class Ace6ClientAdmissionProbe final {
 Ace6ClientCommandWindowPool pool_;
 Ace6ClientCommandWindowPool::Slot slots_[2]{};
 Ace6ClientCommandWindowPool::Lease leases_[2]{};
 Ace6NativeClientSession sessions_[2];
 Ace6AutomaticSubmission queues_[2];
 Ace6ClientCommandWindow windows_[2]{};
 uint64_t commands_[2]{},targets_[2]{};
 uint32_t expected_[2]{},fences_[3]{};
 unsigned gpu_jobs_=0,stage_=0;
 bool passed_=false;
 NativeAdrenoMemory *memory(unsigned n,uint64_t handle,const Ace6NativeClientEnvironment &env){
  auto &s=sessions_[n];
  if(!env.on_worker||env.on_worker(env.cookie)!=1||!env.command_idle||
   env.command_idle(env.cookie)!=1||s.lost()||s.report_.phase!=Ace6NativeClientSession::Live||
   !pool_.boundTo(leases_[n],s.task_,&s)||queues_[n].outstanding())return nullptr;
  auto *m=s.core_.memoryOf(handle);
  if(!m||m->imported()||m->scanout()||m->quarantined()||!m->mapping()||
   !m->writeCombined()||m->bytes()!=16384||m->backingBytes()!=16384||
   m->deviceReferences()!=1||!s.core_.mapped(handle)||
   s.core_.mappingLeases(s.core_.tokenOf(handle)))return nullptr;
  return m;
 }
 bool verify(unsigned n,const Ace6NativeClientEnvironment &env){
  auto *m=memory(n,targets_[n],env);
  if(!m||m->acquireDeviceWrites(0,m->bytes()))return false;
  const auto *words=static_cast<const volatile uint32_t *>(m->mapping());
  for(unsigned i=0;i<4096;++i)if(words[i]!=(i==1024?expected_[n]:0))return false;
  return true;
 }
 bool write(unsigned n,uint32_t value,void *task,const Ace6NativeClientEnvironment &env,Ace6LeasedCommandRoute *route){
  stage_=10+gpu_jobs_;
  auto *m=memory(n,commands_[n],env);if(!m)return false;
  auto *words=static_cast<uint32_t *>(m->mapping());uint32_t header=0;
  if(AdrenoPM4Type7(0x3d,3,&header)!=AdrenoPM4Success)return false;
  memset(words,0,m->bytes());words[0]=header;
  words[1]=windows_[n].user_start+16384+4096;words[2]=0;words[3]=value;
  if(m->publishForDevice(0,m->bytes(),false,false)||!route->bind(queues_+n))return false;
  NativeAdrenoAbiSubmit request{};NativeAdrenoAbiSubmitReply reply{};
  request.buffer_count=1;request.buffers[0]={commands_[n],windows_[n].user_start,16};
  if(sessions_[n].call(task,NativeAdrenoMethodSubmit,&request,sizeof request,&reply,sizeof reply)||!reply.fence)return false;
  NativeAdrenoAbiWaitFence wait{reply.fence,100000000};
  if(sessions_[n].call(task,NativeAdrenoMethodWaitFence,&wait,sizeof wait,nullptr,0)||
   !route->unbind(queues_+n))return false;
  expected_[n]=value;
  if(!verify(n,env))return false;
  fences_[gpu_jobs_++]=uint32_t(reply.fence);return true;
 }
 bool runGpu(void *task,const Ace6NativeClientEnvironment &base,NativeAdrenoRing *ring,
  Ace6LeasedCommandRoute *route,int (*stopped)(void *)){
  if(!ring||!route||!stopped||!base.command_completed||!base.command_idle)return false;
  auto *vm=base.live_vm(base.cookie);const size_t before=vm->objectCount();
  if(!pool_.configure(slots_,2,0x50000000,0x52000000))return false;stage_=1;
  for(unsigned n=0;n<2;++n){
   if(!pool_.acquire(task,0x400000,leases_+n)||!pool_.describe(leases_[n],task,windows_+n)||
    queues_[n].prepareClient(vm,base.cookie,base.on_worker,stopped,&pool_,leases_[n],task,base.command_idle))return false;
   auto env=base;env.window_pool=&pool_;env.window_lease=leases_[n];
   env.capture=nullptr;env.scanout=nullptr;env.automatic_queue=queues_+n;
   auto &s=sessions_[n];
   if(s.open(task,env,windows_[n].user_start,windows_[n].bytes,ring))return false;
   NativeAdrenoAbiBoAlloc alloc{16384,12,0};NativeAdrenoAbiBoAllocReply cmd{},target{};
   if(s.call(task,NativeAdrenoMethodBoAlloc,&alloc,sizeof alloc,&cmd,sizeof cmd)||
    s.call(task,NativeAdrenoMethodBoAlloc,&alloc,sizeof alloc,&target,sizeof target))return false;
   commands_[n]=cmd.handle;targets_[n]=target.handle;
   NativeAdrenoAbiBoMap map{cmd.handle,windows_[n].private_start,1,0,2,0};NativeAdrenoAbiBoMapReply reply{};
   if(s.call(task,NativeAdrenoMethodBoMap,&map,sizeof map,&reply,sizeof reply)!=kIOReturnBadArgument)return false;
   map.iova=windows_[1-n].user_start;
   if(n&&s.call(task,NativeAdrenoMethodBoMap,&map,sizeof map,&reply,sizeof reply)!=kIOReturnBadArgument)return false;
   map.iova=windows_[n].user_start;
   if(s.call(task,NativeAdrenoMethodBoMap,&map,sizeof map,&reply,sizeof reply))return false;
   map={target.handle,windows_[n].user_start+16384,3,0,2,0};
   if(s.call(task,NativeAdrenoMethodBoMap,&map,sizeof map,&reply,sizeof reply)||!verify(n,base))return false;
  }
  stage_=2;if(vm->objectCount()!=before+6)return false;
  if(!write(0,0xa6c10001,task,base,route)||!verify(1,base)||
   !write(1,0xb6c20002,task,base,route)||!verify(0,base))return false;
  stage_=20;
  if(sessions_[0].shutdown()||!sessions_[0].canReturn()||!queues_[0].canReturn()||
   !pool_.releaseAfterUnmap(leases_[0],task,true,true)||vm->objectCount()!=before+3)return false;
  NativeAdrenoAbiDeviceInfo live{};
  if(sessions_[1].call(task,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&live,sizeof live)||
   live.va_start!=windows_[1].user_start||!write(1,0xb6c20003,task,base,route))return false;
  stage_=21;
  if(sessions_[1].shutdown()||!sessions_[1].canReturn()||!queues_[1].canReturn()||
   !pool_.releaseAfterUnmap(leases_[1],task,true,true))return false;
  passed_=gpu_jobs_==Ace6StandardSession::AdmissionJobsPerSession&&
   vm->objectCount()==before&&pool_.canReturn()&&route->canReturn()&&
   queues_[0].verified()&&queues_[1].verified()&&queues_[0].submits==1&&queues_[1].submits==2&&
   fences_[1]==fences_[0]+1&&fences_[2]==fences_[1]+1;
  stage_=22;return canReturn();
 }
public:
 unsigned stage()const{return stage_;}unsigned gpuJobs()const{return gpu_jobs_;}
 uint32_t fence(unsigned n)const{return n<gpu_jobs_?fences_[n]:0;}
 bool canReturn()const{return passed_&&pool_.canReturn()&&sessions_[0].canReturn()&&sessions_[1].canReturn()&&queues_[0].canReturn()&&queues_[1].canReturn();}
 bool run(void *task,const Ace6NativeClientEnvironment &base,NativeAdrenoRing *ring=nullptr,
  Ace6LeasedCommandRoute *route=nullptr,int (*stopped)(void *)=nullptr){
  if(!task||!base.on_worker||base.on_worker(base.cookie)!=1||!base.device_info||!base.live_vm)return false;
  auto *vm=base.live_vm(base.cookie);if(!vm||vm->poisoned())return false;
  if(ring||route||stopped)return runGpu(task,base,ring,route,stopped);
  const size_t before=vm->objectCount();
  if(!pool_.configure(slots_,2,0x50000000,0x52000000))return false;
  Ace6ClientCommandWindow windows[2]{};
  NativeAdrenoAbiDeviceInfo infos[2]{};
  for(unsigned n=0;n<2;++n){
   if(!pool_.acquire(task,0x400000,leases_+n)||!pool_.describe(leases_[n],task,windows+n))return false;
   auto env=base;env.window_pool=&pool_;env.window_lease=leases_[n];
   env.capture=nullptr;env.scanout=nullptr;env.automatic_queue=nullptr;
   auto &s=sessions_[n];
   if(s.open(task,env,windows[n].user_start,windows[n].bytes)||
    s.call(task,NativeAdrenoMethodGetDeviceInfo,nullptr,0,infos+n,sizeof(infos[n]))||
    infos[n].va_start!=windows[n].user_start||infos[n].va_size!=windows[n].bytes)return false;
   NativeAdrenoAbiBoAlloc alloc{16384,12,0};NativeAdrenoAbiBoAllocReply bo{};
   if(s.call(task,NativeAdrenoMethodBoAlloc,&alloc,sizeof alloc,&bo,sizeof bo))return false;
   NativeAdrenoAbiBoMap map{bo.handle,windows[n].private_start,3,0,2,0};NativeAdrenoAbiBoMapReply reply{};
   if(s.call(task,NativeAdrenoMethodBoMap,&map,sizeof map,&reply,sizeof reply)!=kIOReturnBadArgument)return false;
   map.iova=windows[n].user_start;
   if(s.call(task,NativeAdrenoMethodBoMap,&map,sizeof map,&reply,sizeof reply)||reply.iova!=map.iova)return false;
  }
  if(infos[0].va_start==infos[1].va_start||vm->objectCount()!=before+2)return false;
  for(unsigned n=0;n<2;++n){
   if(sessions_[n].shutdown()||!sessions_[n].canReturn()||
    !pool_.releaseAfterUnmap(leases_[n],task,true,true))return false;
   if(n==0){NativeAdrenoAbiDeviceInfo live{};
    if(sessions_[1].call(task,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&live,sizeof live)||
     live.va_start!=infos[1].va_start)return false;
   }
  }
  passed_=vm->objectCount()==before&&pool_.canReturn();return canReturn();
 }
};

/* Input: hakios/devices/ace6/gpu/LeasedClientWire.h */
// SPDX-License-Identifier: MIT
// Board diagnostic open type. Method records remain NativeAdreno ABI v2.
// Each opted-in connection has a kernel-owned automatic queue and snapshot.
#define ACE6_LEASED_CLIENT_TYPE 0x4c534532u
// Opt-in completion service on an authenticated leased GPU connection.
// Status only reads the software timeline; it never acknowledges GPU DMA.
enum : unsigned { Ace6LeasedCompletionEnable=0x7300, Ace6LeasedCompletionQuery=0x7301, Ace6LeasedCompletionWait=0x7302 };
// Empty authenticated request. Opts native Submit into bounded caller-side
// admission sleep (100 ms), retaining the shared ring's existing FIFO.
enum : unsigned { Ace6LeasedSubmitAdmissionEnable=0x7303 };
// Explicit opt-in for a longer FIFO admission budget. The legacy empty
// Enable retains 100 ms. Configure accepts 1..2,000,000,000 ns, only while
// this authenticated connection has no pending admission or outstanding job.
enum : unsigned { Ace6LeasedSubmitAdmissionConfigure=0x7304 };
struct Ace6LeasedSubmitAdmissionConfig { unsigned long long timeout_ns; };
static_assert(sizeof(Ace6LeasedSubmitAdmissionConfig)==8,"admission budget wire size");
// Waits for this connection's latest submitted fence. Timeout is bounded to
// 100 ms; zero is a passive nonblocking check. No GPU acknowledgement here.
struct Ace6LeasedCompletionWaitRequest { unsigned long long fence,timeout_ns; };
static_assert(sizeof(Ace6LeasedCompletionWaitRequest)==16,"completion wait wire size");
struct Ace6LeasedCompletionStatus {
 unsigned long long submitted,completed,autonomous_retirements;
 unsigned outstanding,enabled;
};
static_assert(sizeof(Ace6LeasedCompletionStatus)==32,"completion wire size");

/* Input: hakios/devices/ace6/gpu/NativeClientExecutor.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_CLIENT_EXECUTOR_H
#define ACE6_NATIVE_CLIENT_EXECUTOR_H
#include <stdint.h>
/* One persistent synchronous handoff to the already-owned diagnostic thread.
 * The publisher serializes producers. Uncertain delivery/timeouts retain the
 * channel, callback argument, session and task; there is no reset/force-free.
 * wait_changed may wake spuriously but must not outlive its absolute deadline.
 * The platform must use a monotonic microsecond clock and retain the worker
 * until it acknowledges exit. This does not create or migrate that worker. */
struct Ace6NativeClientExecutorOps {
 void *cookie;uint64_t (*now_us)(void *);int (*on_worker)(void *);
 int (*wake_worker)(void *);int (*wait_changed)(void *,uint64_t);
 void (*notify_done)(void *);
 // Optional worker-only preparation while the publisher's producer lock is
 // still held. Failure quarantines the accepted request before its action.
 int (*before_action)(void *)=nullptr;
};
class Ace6NativeClientExecutor final {
 enum {Idle=0,Preparing=1,Pending=2,Running=3,Done=4,Closed=5,Quarantined=6};
 uint32_t state_=Idle;void (*action_)(void *)=nullptr;void *argument_=nullptr;
 uint32_t failure_=0,failure_state_=0;
 Ace6NativeClientExecutorOps ops_{};bool configured_=false;
 int fail(unsigned reason){uint32_t zero=0;if(__atomic_compare_exchange_n(&failure_,&zero,reason,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))__atomic_store_n(&failure_state_,state(),__ATOMIC_RELEASE);__atomic_store_n(&state_,Quarantined,__ATOMIC_RELEASE);return -1;}
public:
 Ace6NativeClientExecutor()=default;
 Ace6NativeClientExecutor(const Ace6NativeClientExecutor&)=delete;
 Ace6NativeClientExecutor&operator=(const Ace6NativeClientExecutor&)=delete;
 int configure(const Ace6NativeClientExecutorOps &ops){
  if(configured_||state_!=Idle||!ops.now_us||!ops.on_worker||!ops.wake_worker||!ops.wait_changed||!ops.notify_done)return -1;
  ops_=ops;configured_=true;return 0;
 }
 uint32_t state()const{return __atomic_load_n(&state_,__ATOMIC_ACQUIRE);}
 uint32_t failure()const{return __atomic_load_n(&failure_,__ATOMIC_ACQUIRE);}
 uint32_t failureState()const{return __atomic_load_n(&failure_state_,__ATOMIC_ACQUIRE);}
 bool canReturn()const{return state()==Closed;}
 bool seal(){uint32_t idle=Idle;return __atomic_compare_exchange_n(&state_,&idle,Closed,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)||idle==Closed;}
 int run(void (*action)(void *),void *argument,uint64_t timeout_us){
  if(!configured_||!action||!argument||!timeout_us||timeout_us>2000000||ops_.on_worker(ops_.cookie))return -1;
  const uint64_t now=ops_.now_us(ops_.cookie);if(now>UINT64_MAX-timeout_us)return -1;const uint64_t deadline=now+timeout_us;
  uint32_t idle=Idle;if(!__atomic_compare_exchange_n(&state_,&idle,Preparing,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
  action_=action;argument_=argument;__atomic_store_n(&state_,Pending,__ATOMIC_RELEASE);
  if(ops_.wake_worker(ops_.cookie))return fail(1);
  for(;;){
   const uint32_t observed=state();
   if(observed==Done){action_=nullptr;argument_=nullptr;__atomic_store_n(&state_,Idle,__ATOMIC_RELEASE);return 0;}
   if(observed==Quarantined)return -1;
   if(ops_.now_us(ops_.cookie)>=deadline)return fail(2);
   const int waited=ops_.wait_changed(ops_.cookie,deadline);
   // Completion can precede wait registration: check it even after timeout.
   if(waited&&state()!=Done)return fail(3);
  }
 }
 int poll(){
  if(!configured_||!ops_.on_worker(ops_.cookie))return -1;
  uint32_t pending=Pending;
  if(!__atomic_compare_exchange_n(&state_,&pending,Running,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return pending==Quarantined?-1:1;
  if(!action_||!argument_)return fail(4);
  if(ops_.before_action&&ops_.before_action(ops_.cookie)){
   fail(5);ops_.notify_done(ops_.cookie);return -1;
  }
  action_(argument_);
  uint32_t running=Running;const bool complete=__atomic_compare_exchange_n(&state_,&running,Done,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
  ops_.notify_done(ops_.cookie);return complete?0:-1;
 }
};
#endif

/* Input: hakios/devices/ace6/gpu/DisplayLease.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_DISPLAY_LEASE_H
#define ACE6_DISPLAY_LEASE_H
/* Input: hakios/devices/ace6/gpu/ScanoutLease.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_SCANOUT_LEASE_H
#define ACE6_SCANOUT_LEASE_H
#include <stdint.h>
#include <stddef.h>

/* Kernel-only ownership of an existing firmware framebuffer. The display's
 * gate serializes these operations with every CPU presenter/helper. A timeout
 * or client death never proves DMA stopped: the lease remains until the GPU
 * owner supplies completion and mapping retirement. No hardware mode setting. */
class Ace6ScanoutLease final {
public:
 struct Mode {uint64_t physical,bytes,mapped_bytes;uint32_t width,height,stride;};
 enum Phase : unsigned {Idle,Owned,InFlight,Complete,Retired,Quarantined};
private:
 Mode mode_{};void *owner_=nullptr;uint64_t sequence_=0,fence_=0;
 Phase phase_=Idle;unsigned imports_=0;
 static bool modeValid(const Mode &m){
  if(!m.physical||(m.physical&16383)||!m.width||!m.height||m.width>16384||m.height>16384||
   uint64_t(m.width)*4>m.stride||(m.stride&3)||m.bytes!=uint64_t(m.stride)*m.height||
   m.bytes>256u*1024u*1024u||m.bytes>UINT64_MAX-16383)return false;
  const uint64_t rounded=(m.bytes+16383)&~uint64_t(16383);
  return m.mapped_bytes==rounded&&m.physical<=UINT64_MAX-rounded;
 }
 bool owns(void *p,uint64_t s)const{return p&&p==owner_&&s&&s==sequence_;}
public:
 Phase phase()const{return phase_;}bool cpuMayWrite()const{return phase_==Idle;}
 uint64_t sequence()const{return sequence_;}uint64_t fence()const{return fence_;}
 unsigned imports()const{return imports_;}const Mode &mode()const{return mode_;}
 bool begin(void *owner,const Mode &mode,uint64_t *sequence){
  if(!owner||!sequence||phase_!=Idle||!modeValid(mode)||sequence_==UINT64_MAX)return false;
  owner_=owner;mode_=mode;fence_=0;imports_=0;phase_=Owned;*sequence=++sequence_;return true;
 }
 bool import(void *owner,uint64_t sequence,uint64_t offset,uint64_t bytes){
  if(!owns(owner,sequence)||(phase_!=Owned&&phase_!=Complete)||!bytes||((offset|bytes)&16383)||
   offset>=mode_.mapped_bytes||bytes>mode_.mapped_bytes-offset||imports_==UINT32_MAX)return false;
  ++imports_;return true;
 }
 bool submit(void *owner,uint64_t sequence,uint64_t fence){
  if(!owns(owner,sequence)||(phase_!=Owned&&phase_!=Complete)||!imports_||!fence||fence<=fence_)return false;
  fence_=fence;phase_=InFlight;return true;
 }
 bool complete(void *owner,uint64_t sequence,uint64_t fence,bool device_idle){
  if(!owns(owner,sequence)||phase_!=InFlight||fence!=fence_||!device_idle)return false;
  phase_=Complete;return true;
 }
 bool unimport(void *owner,uint64_t sequence,bool tlb_retired){
  if(!owns(owner,sequence)||(phase_!=Owned&&phase_!=Complete)||!imports_||!tlb_retired)return false;
  --imports_;return true;
 }
 bool retire(void *owner,uint64_t sequence,bool mappings_revoked,bool device_idle){
  if(!owns(owner,sequence)||(phase_!=Owned&&phase_!=Complete)||imports_||!mappings_revoked||!device_idle)return false;
  phase_=Retired;return true;
 }
 bool restored(void *owner,uint64_t sequence,bool pixels_verified){
  if(!owns(owner,sequence)||phase_!=Retired||!pixels_verified)return false;
  owner_=nullptr;mode_={};phase_=Idle;return true;
 }
 bool quarantine(void *owner,uint64_t sequence){
  if(!owns(owner,sequence)||phase_==Idle)return false;phase_=Quarantined;return true;
 }
};
#endif

/* Kernel-only framebuffer adapter. No task/physical address is accepted from
 * userspace. Returned descriptor is borrowed until End succeeds. It describes
 * only the firmware framebuffer's native-page-rounded prefix. */
class IOMemoryDescriptor;
struct Ace6DisplayLeaseInfo {
 uint64_t sequence;Ace6ScanoutLease::Mode mode;IOMemoryDescriptor *memory;
};
extern "C" int Ace6DisplayLeaseBegin(void *owner,Ace6DisplayLeaseInfo *);
extern "C" int Ace6DisplayLeaseImport(void *owner,uint64_t sequence,uint64_t offset,uint64_t bytes);
extern "C" int Ace6DisplayLeaseSubmit(void *owner,uint64_t sequence,uint64_t fence);
extern "C" int Ace6DisplayLeaseComplete(void *owner,uint64_t sequence,uint64_t fence,int device_idle);
extern "C" int Ace6DisplayLeaseUnimport(void *owner,uint64_t sequence,int tlb_retired);
extern "C" int Ace6DisplayLeaseOwned(void *owner,uint64_t sequence);
extern "C" int Ace6DisplayLeaseEnd(void *owner,uint64_t sequence,int mappings_revoked,int device_idle);
#endif

/* Input: hakios/devices/ace6/gpu/DisplayClientWire.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_DISPLAY_CLIENT_WIRE_H
#define ACE6_DISPLAY_CLIENT_WIRE_H
#include <stdint.h>
/* Device-local diagnostic extension, outside the unchanged native v2 ABI.
 * Acquire uses the already-authenticated GPU connection; kernel captures the
 * task and returns its single noncacheable map. No physical address is public.
 * It leases the firmware scanout; it is not a desktop swap/vblank protocol. */
enum {Ace6DisplayMethodAcquire=0x7100,Ace6DisplayClientVersion=1,Ace6DisplayBGRX8888=1};
struct Ace6DisplayClientInfo {
 uint32_t version,format;uint64_t sequence,address,bytes,visible_bytes;
 uint32_t width,height,stride,reserved;
};
static_assert(sizeof(Ace6DisplayClientInfo)==56,"Ace6 private display wire");
#endif

/* Input: hakios/devices/ace6/gpu/DesktopRenderWire.h */
/* SPDX-License-Identifier: MIT */
#define ACE6_DESKTOP_RENDER_TYPE 0x43415232u
#define ACE6_DESKTOP_RENDER_TYPE_TEXT "0x43415232"

#ifdef ACE6_CLIENT_IOKIT_HOST
/* Input: hakios/devices/ace6/gpu/NativeClientIokitHost.h */
/* SPDX-License-Identifier: MIT */
/* Authored host peers for the actual diagnostic shell, not XNU definitions. */
#ifndef ACE6_NATIVE_CLIENT_IOKIT_HOST_H
#define ACE6_NATIVE_CLIENT_IOKIT_HOST_H
#include <atomic>
#include <chrono>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <vector>
#include <cstdlib>
using UInt32=uint32_t;using IOVirtualAddress=uintptr_t;using AbsoluteTime=uint64_t;using thread_t=void *;
struct IOAddressRange {uint64_t address,length;};
constexpr unsigned kIOMemoryTypePhysical64=0x100000,kIOMap64Bit=0x08000000,kIOMapReference=0x02000000,kIOMapAnywhere=1,kIOMapCacheMask=0xf00,kIOMapWriteCombineCache=0x400,kIOServiceSynchronous=1;
constexpr unsigned kIOMapUnique=0x04000000,kIOMapStatic=0x01000000;
inline bool host_scanout_enabled=false;
constexpr unsigned THREAD_UNINT=0,THREAD_TIMED_OUT=1,kMicrosecondScale=1000;
inline const char *kIOClientPrivilegeAdministrator="administrator";
inline bool host_admin=true,host_init_fail=false,host_attach_fail=false,host_set_fail=false,host_unmap_fail=false;
inline bool host_iterator_fail=false,host_base_reference_fail=false;
inline std::atomic<unsigned> host_objects{0},host_maps{0},host_task_refs{0};
inline thread_local void *host_task=reinterpret_cast<void *>(2);inline thread_local unsigned host_thread_token;
inline task_t current_task(){return host_task;}inline thread_t current_thread(){return &host_thread_token;}
inline void task_reference(task_t t){if(!t)std::abort();host_task_refs++;}
inline void task_deallocate(task_t t){if(!t||!host_task_refs.load())std::abort();host_task_refs--;}
// Test-owned clock injection; the actual IOKit shell still reads its ordinary
// mach_absolute_time/nowUs path. Never included by a phone kernel build.
inline uint64_t (*host_time_source)()=nullptr;
inline uint64_t mach_absolute_time(){return host_time_source?host_time_source():std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
inline void absolutetime_to_nanoseconds(uint64_t t,uint64_t *out){*out=t;}
inline void clock_interval_to_deadline(uint32_t n,uint32_t scale,AbsoluteTime *out){*out=mach_absolute_time()+uint64_t(n)*scale;}
struct IOLock {std::mutex mutex;std::condition_variable changed;};
inline IOLock *IOLockAlloc(){return new IOLock;}inline void IOLockFree(IOLock *p){delete p;}
inline void IOLockLock(IOLock *p){p->mutex.lock();}inline void IOLockUnlock(IOLock *p){p->mutex.unlock();}inline bool IOLockTryLock(IOLock *p){return p->mutex.try_lock();}
inline void IOLockWakeup(IOLock *p,void *,bool){p->changed.notify_all();}
inline int IOLockSleepDeadline(IOLock *p,void *,AbsoluteTime deadline,unsigned){
 std::unique_lock<std::mutex> l(p->mutex,std::adopt_lock);const bool timeout=p->changed.wait_until(l,std::chrono::steady_clock::time_point(std::chrono::nanoseconds(deadline)))==std::cv_status::timeout;l.release();return timeout?THREAD_TIMED_OUT:0;}
class OSObject {
 std::atomic<unsigned> refs_{1};
public:OSObject(){host_objects++;}virtual ~OSObject(){host_objects--;}
 virtual void retain(){refs_++;}virtual void release(){if(refs_.fetch_sub(1)==1)free();}virtual void free(){delete this;}
};
#define OSDeclareDefaultStructors(name)
#define OSDefineMetaClassAndStructors(name,base)
#define OSDynamicCast(type,value) dynamic_cast<type *>(value)
class OSSet : public OSObject {
 std::vector<OSObject *> items_;
public:static OSSet *withCapacity(unsigned){return new OSSet;}
 unsigned getCount()const{return (unsigned)items_.size();}OSObject *getAnyObject(){return items_.empty()?nullptr:items_[0];}
 bool containsObject(OSObject *p)const{for(auto *q:items_)if(q==p)return true;return false;}
 OSObject *hostObjectAt(unsigned at){return at<items_.size()?items_[at]:nullptr;}
 bool setObject(OSObject *p){if(host_set_fail)return false;for(auto *q:items_)if(q==p)return true;p->retain();items_.push_back(p);return true;}
 void removeObject(OSObject *p){for(auto i=items_.begin();i!=items_.end();++i)if(*i==p){items_.erase(i);p->release();return;}}
 ~OSSet(){for(auto *p:items_)p->release();}
};
class OSCollectionIterator : public OSObject {
 OSSet *set_;unsigned at_=0;
public:explicit OSCollectionIterator(OSSet *set):set_(set){set_->retain();}
 ~OSCollectionIterator(){set_->release();}
 static OSCollectionIterator *withCollection(OSSet *set){return host_iterator_fail?nullptr:new OSCollectionIterator(set);}
 OSObject *getNextObject(){return set_->hostObjectAt(at_++);}
};
class IOGeneralMemoryDescriptor;
class IOMemoryMap : public OSObject {
 IOGeneralMemoryDescriptor *memory_=nullptr;task_t task_;uint64_t size_,address_;IOOptionBits options_;bool mapped_=false;
 inline static uint64_t next_=0x700000000;
public:IOMemoryMap(task_t task,uint64_t bytes,IOOptionBits flags,uint64_t address=0):task_(task),size_(bytes),address_(address?address:(next_+=0x10000)),options_(flags){}
 void bind(IOGeneralMemoryDescriptor *p);~IOMemoryMap();
 task_t getAddressTask(){return task_;}uint64_t getSize(){return size_;}IOOptionBits getMapOptions(){return options_;}
 uint64_t getAddress(){return address_;}
 IOGeneralMemoryDescriptor *getMemoryDescriptor(){return memory_;}
 IOReturn unmap(){if(host_unmap_fail)return kIOReturnIOError;if(mapped_){mapped_=false;host_maps--;}address_=0;return 0;}
};
class IOGeneralMemoryDescriptor : public IOMemoryDescriptor,public OSObject {
 uint64_t length_=0;std::vector<IOMemoryMap *> maps_;std::vector<IOAddressRange> ranges_;
public:
 void retain()override{OSObject::retain();}void release()override{OSObject::release();}void free()override{OSObject::free();}
 bool initWithOptions(void *raw,UInt32 count,UInt32 offset,task_t,IOOptionBits,void *){
  if(host_init_fail||offset)return false;auto *r=static_cast<IOAddressRange *>(raw);for(unsigned i=0;i<count;++i){length_+=r[i].length;ranges_.push_back(r[i]);}return true;}
 uint64_t getLength()override{return length_;}
 uint64_t getPhysicalSegment(size_t offset,size_t *length,unsigned)override{
  for(const auto &r:ranges_){if(offset<r.length){*length=size_t(r.length-offset);return r.address+offset;}offset-=size_t(r.length);}*length=0;return 0;
 }
 virtual IOMemoryMap *makeMapping(IOMemoryDescriptor *,task_t task,IOVirtualAddress address,IOOptionBits options,IOByteCount,IOByteCount){
  auto *m=reinterpret_cast<IOMemoryMap *>(address);if(options&kIOMapReference){if(!host_base_reference_fail)for(auto *old:maps_)if(old->getAddress()&&old->getAddress()==m->getAddress()&&old->getAddressTask()==task){old->retain();m->release();return old;}m->release();return nullptr;}
  m->bind(this);maps_.push_back(m);return m;}
 void removeHostMap(IOMemoryMap *m){for(auto i=maps_.begin();i!=maps_.end();++i)if(*i==m){maps_.erase(i);return;}}
 IOMemoryMap *createMappingInTask(task_t task,uint64_t address,IOOptionBits flags,uint64_t offset=0,uint64_t bytes=0)override{
  auto *m=new IOMemoryMap(task,bytes?bytes:length_,flags,address);return makeMapping(this,task,reinterpret_cast<uintptr_t>(m),flags|kIOMap64Bit,(size_t)offset,0);}
};
inline void IOMemoryMap::bind(IOGeneralMemoryDescriptor *p){memory_=p;p->retain();mapped_=true;host_maps++;}
inline IOMemoryMap::~IOMemoryMap(){if(mapped_)host_maps--;if(memory_){memory_->removeHostMap(this);memory_->release();}}
class OSDictionary : public OSObject {};class IOUserClient;struct IOExternalMethodDispatch{};
struct IOExternalMethodArguments {uint32_t scalarInputCount=0,scalarOutputCount=0,asyncWakePort=0;void *structureInputDescriptor=nullptr,*structureOutputDescriptor=nullptr;const void *structureInput=nullptr;size_t structureInputSize=0;void *structureOutput=nullptr;size_t structureOutputSize=0;};
class IOService : public OSObject {
 IOService *provider_=nullptr;
public:const char *name=nullptr;bool registered=false,fixed_nop_property=false,fixed_write_property=false,fixed_cross_property=false,fixed_repeat_property=false;
 virtual bool init(){return !host_init_fail;}virtual bool attach(IOService *p){if(host_attach_fail)return false;provider_=p;return true;}
 virtual bool start(IOService *){return true;}virtual void detach(IOService *){provider_=nullptr;}
 virtual bool terminate(unsigned=0){registered=false;provider_=nullptr;return true;}
 virtual IOReturn newUserClient(task_t,void *,UInt32,OSDictionary *,IOUserClient **){return kIOReturnUnsupported;}
 void setName(const char *n){name=n;}void registerService(){registered=true;}static IOService *getPlatform(){static IOService platform;return &platform;}
 void setProperty(const char *key,bool value){if(std::string(key)=="Ace6FixedNop")fixed_nop_property=value;else if(std::string(key)=="Ace6FixedWrite")fixed_write_property=value;else if(std::string(key)=="Ace6FixedCross")fixed_cross_property=value;else if(std::string(key)=="Ace6FixedRepeat")fixed_repeat_property=value;else std::abort();}
};
class IOUserClient : public IOService {
public:
 virtual bool initWithTask(task_t,void *,UInt32,OSDictionary *){return !host_init_fail;}
 static IOReturn clientHasPrivilege(task_t,const char *){return host_admin?kIOReturnSuccess:kIOReturnNotPermitted;}
 virtual IOReturn externalMethod(uint32_t,IOExternalMethodArguments *,IOExternalMethodDispatch *,OSObject *,void *){return kIOReturnUnsupported;}
 virtual IOReturn clientMemoryForType(UInt32,IOOptionBits *,IOMemoryDescriptor **){return kIOReturnUnsupported;}
 virtual IOReturn clientClose(){return 0;}virtual IOReturn clientDied(){return clientClose();}
 IOMemoryMap *mapClientMemory64(UInt32 token,task_t task,IOOptionBits flags){
  IOOptionBits options=0;IOMemoryDescriptor *descriptor=nullptr;if(clientMemoryForType(token,&options,&descriptor)||!descriptor)return nullptr;
  auto *map=descriptor->createMappingInTask(task,0,flags);descriptor->release();return map;}
};
#endif

#else
#include <IOKit/IOUserClient.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <libkern/c++/OSSet.h>
#include <libkern/c++/OSCollectionIterator.h>
#include <kern/task.h>
#include <kern/thread.h>
#include <kern/clock.h>
#include <pexpert/pexpert.h>
#include <sys/mount.h>
#include <sys/proc.h>
#include <sys/vnode.h>
#endif
class Ace6NativeVmDiagnosticService;class Ace6NativeVmDiagnosticClient;
extern "C" void hakios_tl(const char *,...);
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
extern "C" int hakios_ace6_gpu_fill_diagnostic(unsigned, uint32_t [4]);
#endif
namespace {
struct Publication {
 IOLock *calls=nullptr,*events=nullptr;thread_t owner=nullptr;
 Ace6NativeClientExecutor channel;Ace6NativeClientIokitPlatform platform{};
 Ace6NativeVmDiagnosticService *service=nullptr;Ace6NativeVmDiagnosticClient *active=nullptr;
 Ace6NativeVmDiagnosticClient *leased[2]{};
 Ace6ClientCommandWindowPool leased_pool;
 Ace6ClientCommandWindowPool::Slot leased_slots[2]{};
 uint32_t leased_opens=0,leased_closes=0,leased_peak=0,leased_queries=0,leased_deaths=0;
 uint32_t leased_submits=0,leased_completed=0,leased_busy=0,leased_queues_retired=0,leased_held=0,leased_retired=0;
 uint32_t autonomous_completed=0,autonomous_dispatch_retired=0;
 uint32_t completion_waits=0,completion_sleeps=0,completion_timeouts=0;
 uint32_t native_wait_calls=0,native_wait_completed=0,native_wait_enabled=0;
 uint32_t dependent_submits=0,dependent_waits=0,dependent_completed=0;
 uint32_t historical_waits=0,historical_dependencies=0;
 uint32_t admission_calls=0,admission_completed=0,admission_sleeps=0,admission_timeouts=0;
 uint32_t completion_poll_ticks=0,admission_epoch_retries=0;
 uint32_t last_timeout_method=0,last_timeout_status=0;
 uint32_t published=0,closing=0,finished=0,lost=0,opens=0,closes=0,map_calls=0,map_denied=0,maps_revoked=0,views_created=0,views_closed=0,task_holds=0,task_drops=0,deaths=0;
 unsigned request_event=0,reply_event=0,completion_event=0;uint32_t initialized=0;
 NativeAdrenoRing *command_ring=nullptr;NativeAdrenoVm *command_vm=nullptr;
 Ace6FrozenNopIb *fixed_ib=nullptr;uint32_t fixed_retired=0;
 uint32_t write_verified=0,device_info_queries=0;
 uint32_t bo_allocs=0,bo_maps=0,bo_frees=0,submit_attempts=0,bo_imports=0;
 Ace6NativeClientCommandProofs command_proofs{};uint32_t command_stopped=0;
 uint32_t command_scope_ended=0;
 const volatile uint32_t *command_memptrs=nullptr;uint64_t command_iova=0,command_fence_iova=0;size_t command_bytes=0;
} g;
int serviceBeforeDispatch(void *);
void add(uint32_t *p){__atomic_add_fetch(p,1,__ATOMIC_RELAXED);}
uint32_t get(const uint32_t *p){return __atomic_load_n(p,__ATOMIC_ACQUIRE);}
bool desktopRenderCaller(task_t task){
#ifdef ACE6_CLIENT_IOKIT_HOST
 (void)task;return false;
#else
 uint32_t enabled=0,profile=0;
 if(!PE_parse_boot_argn("ace6_desktop_metal",&enabled,sizeof enabled)||enabled!=1||
    !PE_parse_boot_argn("ace6_gpu_client",&profile,sizeof profile)||profile!=18)return false;
 // MiniAMFI exposes the embedded entitlement without enforcing a signature
 // policy. Bind this capability to the executable on the read-only system
 // mount as well, using the kernel's view of the path.
 auto *proc=current_proc();if(!proc)return false;
 auto executable=proc_getexecutablevnode(proc);if(!executable)return false;
 auto *mount=vnode_mount(executable);
 vnode_t expected=nullptr;
 const bool identity=mount&&vfs_isrdonly(mount)&&(vfs_flags(mount)&MNT_ROOTFS)&&
  !vnode_lookup("/usr/libexec/backboardd",0,&expected,vfs_context_kernel())&&expected==executable;
 if(expected)vnode_put(expected);
 vnode_put(executable);
 if(!identity){hakios_tl("ACE6 DESKTOP RENDER OPEN refused=system-image-identity\n");return false;}
 auto entitlement=IOUserClient::copyClientEntitlement(task,"com.apple.backboardd");
 const bool allowed=entitlement==kOSBooleanTrue;
 if(entitlement)entitlement->release();
 if(!allowed)hakios_tl("ACE6 DESKTOP RENDER OPEN refused=entitlement\n");
 return allowed;
#endif
}
bool desktopRenderMethod(uint32_t method){
 switch(method){
 case NativeAdrenoMethodQuery:case NativeAdrenoMethodGetDeviceInfo:
 case NativeAdrenoMethodBoAlloc:case NativeAdrenoMethodBoImport:case NativeAdrenoMethodBoMap:
 case NativeAdrenoMethodBoFree:case NativeAdrenoMethodBoCpuMap:case NativeAdrenoMethodBoCpuUnmap:
 case NativeAdrenoMethodSubmit:case NativeAdrenoMethodWaitFence:
 case NativeAdrenoMethodSetMetadata:case NativeAdrenoMethodGetMetadata:return true;
 default:return false;
 }
}
void lose(){__atomic_store_n(&g.lost,1,__ATOMIC_RELEASE);}
uint64_t nowUs(void *){uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time(),&ns);return ns/1000;}
int onOwner(void *){return current_thread()==g.owner;}
void taskHold(task_t task){task_reference(task);add(&g.task_holds);}
void taskDrop(task_t task){task_deallocate(task);add(&g.task_drops);}
int holdTask(void *,void *task){if(!task||task==kernel_task)return -1;taskHold(static_cast<task_t>(task));return 0;}
void dropTask(void *,void *task){taskDrop(static_cast<task_t>(task));}
int wakeOwner(void *){IOLockLock(g.events);IOLockWakeup(g.events,&g.request_event,false);IOLockUnlock(g.events);return 0;}
void notifyDone(void *){IOLockLock(g.events);IOLockWakeup(g.events,&g.reply_event,false);IOLockUnlock(g.events);}
void notifyCompletion(){IOLockLock(g.events);add(&g.completion_event);IOLockWakeup(g.events,&g.completion_event,false);IOLockUnlock(g.events);}
int waitDone(void *,uint64_t limit){
 const uint64_t now=nowUs(nullptr);if(now>=limit)return -1;AbsoluteTime deadline=0;
 clock_interval_to_deadline((uint32_t)(limit-now),kMicrosecondScale,&deadline);
 IOLockLock(g.events);int result=0;const uint32_t state=g.channel.state();
 if(state!=4&&state!=6)result=IOLockSleepDeadline(g.events,&g.reply_event,deadline,THREAD_UNINT)==THREAD_TIMED_OUT?-1:0;
 IOLockUnlock(g.events);return result;
}
int execute(void *,void (*fn)(void *),void *argument){if(onOwner(nullptr)){fn(argument);return 0;}const int result=g.channel.run(fn,argument,2000000);if(result)hakios_tl("ACE6 EXECUTOR FAILURE reason=%u observed-state=%u state=%u deadline-us=2000000 retained=1\n",g.channel.failure(),g.channel.failureState(),g.channel.state());return result;}
unsigned leasedCount(){return unsigned(g.leased[0]!=nullptr)+unsigned(g.leased[1]!=nullptr);}
bool commandIdentity(){return g.command_ring&&g.command_ring->attached()&&
 g.command_ring->memptrs()==g.command_memptrs&&g.command_ring->ringIova()==g.command_iova&&
 g.command_ring->memptrsIova()==g.command_fence_iova&&g.command_ring->ringBytes()==g.command_bytes;}
NativeAdrenoVm *liveVm(void *){
 if(!onOwner(nullptr)||!g.platform.live_vm)return nullptr;
 if(g.command_ring&&(get(&g.finished)||get(&g.command_scope_ended)))return nullptr;
 auto *vm=g.platform.live_vm(g.platform.cookie);
 if(g.command_ring&&(!commandIdentity()||g.command_ring->poisoned()||vm!=g.command_vm||
  get(&g.command_stopped)||g.command_proofs.running(g.command_proofs.cookie)!=1))return nullptr;
 return vm;
}
}

/* The descriptor guards the actual makeMapping entry, after IOUserClient
 * applies user-supplied flags. clientMemoryForType options alone cannot
 * constrain target tasks/cache mode. Reference requests may only look up an
 * already-owned map (IOConnectUnmapMemory64); unique/static aliases are refused.
 * Every resulting map is independently retained until revocation. */
class Ace6NativeVmDiagnosticView final : public IOGeneralMemoryDescriptor {
 OSDeclareDefaultStructors(Ace6NativeVmDiagnosticView);
 IOLock *lock_=nullptr;OSSet *maps_=nullptr;task_t task_=nullptr;bool closed_=true;
 IOMemoryMap *uncertain_=nullptr;
public:
 bool initialize(task_t task,const NativeAdrenoPhysicalSpan *spans,size_t count,size_t bytes){
  if(!task||task==kernel_task||!spans||!count||count>bytes/16384||count>Ace6WideClientBytes/16384||!bytes||(bytes&16383))return false;
  lock_=IOLockAlloc();maps_=OSSet::withCapacity(2);if(!lock_||!maps_)return false;
  IOAddressRange *ranges=IONewData(IOAddressRange,count);if(!ranges)return false;size_t covered=0;bool valid=true;
  for(size_t i=0;i<count;++i){if(spans[i].offset!=covered||!spans[i].bytes||((spans[i].physical|spans[i].bytes)&16383)||
   spans[i].physical>UINT64_MAX-spans[i].bytes||covered>bytes||spans[i].bytes>bytes-covered){valid=false;break;}
   ranges[i]={spans[i].physical,spans[i].bytes};covered+=spans[i].bytes;}
  const bool ok=valid&&covered==bytes&&IOGeneralMemoryDescriptor::initWithOptions(ranges,(UInt32)count,0,nullptr,
   static_cast<IOOptionBits>(kIODirectionInOut)|kIOMemoryTypePhysical64|kIOMemoryMapperNone,nullptr);
  IODeleteData(ranges,IOAddressRange,count);if(!ok||getLength()!=bytes)return false;
  task_=task;taskHold(task_);closed_=false;add(&g.views_created);return true;
 }
 IOMemoryMap *makeMapping(IOMemoryDescriptor *owner,task_t task,IOVirtualAddress address,IOOptionBits options,IOByteCount offset,IOByteCount length) override {
  add(&g.map_calls);if(!lock_){add(&g.map_denied);return nullptr;}IOLockLock(lock_);
  auto *incoming=reinterpret_cast<IOMemoryMap *>(address);
  const bool reference=(options&kIOMapReference)!=0;
  const IOOptionBits allowed=kIOMap64Bit|kIOMapAnywhere|(reference?kIOMapReference:kIOMapCacheMask);
  if(closed_||uncertain_||owner!=this||task!=task_||current_task()!=task_||!(options&kIOMap64Bit)||
   (options&~allowed)||(!reference&&(options&kIOMapCacheMask)!=kIOMapWriteCombineCache)||offset||length||!incoming||
   incoming->getAddressTask()!=task_||incoming->getSize()!=getLength()||(!reference&&maps_->getCount()>=16)){
   add(&g.map_denied);if(incoming&&(options&kIOMap64Bit))incoming->release();IOLockUnlock(lock_);return nullptr;}
  if(reference){
   /* The unmap RPC asks for a reference, not a new VM alias. Resolve it
    * against our retained maps with the exact address, rather than the
    * superclass's broader compatible/Anywhere lookup. */
   IOMemoryMap *found=nullptr;auto *iterator=OSCollectionIterator::withCollection(maps_);
   if(iterator){while(auto *object=iterator->getNextObject()){
    auto *candidate=OSDynamicCast(IOMemoryMap,object);
    if(candidate&&candidate->getAddress()&&candidate->getAddress()==incoming->getAddress()&&
       candidate->getAddressTask()==task_&&candidate->getSize()==getLength()&&
       candidate->getMemoryDescriptor()==this&&
       (candidate->getMapOptions()&kIOMapCacheMask)==kIOMapWriteCombineCache){found=candidate;found->retain();break;}
   }iterator->release();}
   if(!found)add(&g.map_denied);incoming->release();IOLockUnlock(lock_);return found;
  }
  IOMemoryMap *map=IOGeneralMemoryDescriptor::makeMapping(owner,task,address,options,offset,length);
  if(map&&!maps_->setObject(map)){
   if(map->unmap()){uncertain_=map;closed_=true;lose();}else map->release();map=nullptr;
  }
  IOLockUnlock(lock_);return map;
 }
 IOReturn revoke(){
  if(!lock_)return kIOReturnSuccess;IOLockLock(lock_);
  if(uncertain_){IOLockUnlock(lock_);return kIOReturnNotReady;}
  const bool was_open=!closed_;closed_=true;
  while(maps_&&maps_->getCount()){
   auto *map=OSDynamicCast(IOMemoryMap,maps_->getAnyObject());if(!map){lose();IOLockUnlock(lock_);return kIOReturnNotReady;}
   map->retain();const IOReturn status=map->unmap();if(status){map->release();lose();IOLockUnlock(lock_);return status;}
   add(&g.maps_revoked);maps_->removeObject(map);map->release();
  }
  if(task_){taskDrop(task_);task_=nullptr;}if(was_open)add(&g.views_closed);IOLockUnlock(lock_);return kIOReturnSuccess;
 }
 void free() override {
  if(revoke()){lose();return;}if(maps_){maps_->release();maps_=nullptr;}if(lock_){IOLockFree(lock_);lock_=nullptr;}IOGeneralMemoryDescriptor::free();
 }
};
OSDefineMetaClassAndStructors(Ace6NativeVmDiagnosticView,IOGeneralMemoryDescriptor);

class Ace6NativeVmDiagnosticClient final : public IOUserClient {
 OSDeclareDefaultStructors(Ace6NativeVmDiagnosticClient);
 Ace6NativeClientSession *session_=nullptr;task_t owner_=nullptr;uint32_t closing_=0;
 Ace6NativeVmDiagnosticView *views_[NativeAdrenoClientMinObjects]{};
 Ace6NativeVmDiagnosticView *display_view_=nullptr;IOMemoryMap *display_map_=nullptr;
 Ace6DisplayLeaseInfo display_info_{};Ace6NativeClientScanout display_binding_{};
 bool display_leased_=false;
 bool leased_client_=false,leased_held_=false,leased_uncertain_=false,desktop_render_=false;
 unsigned desktop_failures_logged_=0;
 bool desktop_submit_busy_logged_=false;
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
 unsigned desktop_submits_logged_=0,desktop_waits_logged_=0;
 uint64_t desktop_last_wait_logged_=0;
 uint32_t desktop_window_failures_=0,desktop_backing_failures_=0;
 static void logDesktopAllocation(void *v,const char *stage,IOReturn status,
  uint64_t requested,uint64_t window,uint64_t pool,uint64_t other,uint64_t imported,
  size_t live,size_t capacity){
  auto *self=static_cast<Ace6NativeVmDiagnosticClient *>(v);
  auto &failures=strcmp(stage,"window")==0?self->desktop_window_failures_:self->desktop_backing_failures_;
  const uint32_t count=++failures;
  if(count&&(count&(count-1))==0)
   hakios_tl("ACE6 DESKTOP BO stage=%s failure=%u status=%x bytes=%llu window=%llu pool=%llu other=%llu imported=%llu objects=%lu/%lu\n",
    stage,count,status,(unsigned long long)requested,(unsigned long long)window,
    (unsigned long long)pool,(unsigned long long)other,(unsigned long long)imported,
    (unsigned long)live,(unsigned long)capacity);
 }
#endif
 bool died_=false;
 bool autonomous_completion_=false;uint32_t autonomous_retired_=0;
 bool admission_enabled_=false,admission_pending_=false,admission_cancelled_=false;
 uint64_t admission_budget_us_=100000;
 Ace6AutomaticSubmission *leased_queue_=nullptr;
 Ace6ClientCommandWindowPool::Lease lease_{};
 IOReturn leased_result_=kIOReturnNotReady;
 static void openLeased(void *v){
  auto *s=static_cast<Ace6NativeVmDiagnosticClient *>(v);
  if(g.platform.leased_gpu&&(!g.platform.leased_route||!g.platform.leased_route->available())){
   s->leased_result_=kIOReturnBusy;return;
  }
  if(!onOwner(nullptr)||!g.platform.device_info||!g.leased_pool.acquire(s->owner_,0x400000,&s->lease_))return;
  s->leased_held_=true;Ace6ClientCommandWindow window{};
  if(!g.leased_pool.describe(s->lease_,s->owner_,&window))return;
  Ace6NativeClientEnvironment env={s,liveVm,onOwner,execute,holdTask,dropTask,makeView,dropViews,{nullptr,nowUs,nullptr},
   nullptr,g.platform.device_info};
  env.window_pool=&g.leased_pool;env.window_lease=s->lease_;
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
  if(s->desktop_render_)env.allocation_failure=logDesktopAllocation;
#endif
  if(g.platform.leased_gpu){
   if(!g.platform.leased_route||!g.command_ring||!g.command_proofs.idle||!g.command_proofs.stopped||
    !g.platform.leased_route->available())return;
   s->leased_queue_=new Ace6AutomaticSubmission;if(!s->leased_queue_)return;
   if(s->leased_queue_->prepareClient(liveVm(nullptr),nullptr,onOwner,
    +[](void *){return g.command_proofs.stopped(g.command_proofs.cookie);},
    &g.leased_pool,s->lease_,s->owner_,+[](void *){return g.command_proofs.idle(g.command_proofs.cookie);}))return;
   env.automatic_queue=s->leased_queue_;env.automatic_route=g.platform.leased_route;
   env.command_idle=+[](void *){return g.command_proofs.idle(g.command_proofs.cookie);};
   env.command_completed=+[](void *){return g.platform.leased_route->completed();};
   env.clock.idle=+[](void *){
#ifdef ACE6_CLIENT_IOKIT_HOST
    std::this_thread::yield();
#else
    __asm__ volatile("yield" ::: "memory");
#endif
    return 0;};
  }
  s->leased_result_=s->session_->open(s->owner_,env,window.user_start,window.bytes,s->leased_queue_?g.command_ring:nullptr);
  if(s->leased_result_&&s->session_->canReturn()){
   if(g.leased_pool.closeAdmission(s->lease_,s->owner_)&&
    (!s->leased_queue_||!s->leased_queue_->retire())&&g.leased_pool.releaseAfterUnmap(s->lease_,s->owner_,true,true))s->leased_held_=false;
  }
 }
 static void releaseLeased(void *v){
  auto *s=static_cast<Ace6NativeVmDiagnosticClient *>(v);s->leased_result_=kIOReturnNotReady;
  if(onOwner(nullptr)&&s->session_->canReturn()&&
   (!s->leased_queue_||s->leased_queue_->canReturn())&&
   g.leased_pool.releaseAfterUnmap(s->lease_,s->owner_,true,true)){
   if(s->leased_queue_){
    if(s->died_)hakios_tl("ACE6 LEASE EXIT RETIRED jobs=%u completed=%u held=%u retired=%u outstanding=%u queue-safe=%u\n",
     s->leased_queue_->submits,s->leased_queue_->completed,s->leased_queue_->held,s->leased_queue_->retired,s->leased_queue_->outstanding(),s->leased_queue_->canReturn());
    g.leased_submits+=s->leased_queue_->submits;g.leased_completed+=s->leased_queue_->completed;
    g.leased_held+=s->leased_queue_->held;g.leased_retired+=s->leased_queue_->retired;++g.leased_queues_retired;
   }
   s->leased_held_=false;s->leased_result_=0;
  }
 }
 IOReturn endDisplay(){
  if(!display_leased_)return 0;
  if(display_view_){const auto status=display_view_->revoke();if(status)return status;
   if(display_map_){display_map_->release();display_map_=nullptr;}display_view_->release();display_view_=nullptr;}
  if(Ace6DisplayLeaseEnd(this,display_info_.sequence,1,1))return kIOReturnNotReady;
  display_leased_=false;return 0;
 }
 IOReturn acquireDisplay(Ace6DisplayClientInfo *out){
  if(!out||display_leased_||display_view_||!g.fixed_ib||!g.fixed_ib->automaticMode()||!g.command_proofs.idle)return kIOReturnNotReady;
#ifdef ACE6_CLIENT_IOKIT_HOST
  if(!host_scanout_enabled)return kIOReturnUnsupported;
#else
  uint32_t enabled=0;if(!PE_parse_boot_argn("ace6_gpu_scanout",&enabled,sizeof enabled)||enabled!=1)return kIOReturnUnsupported;
#endif
  if(Ace6DisplayLeaseBegin(this,&display_info_))return kIOReturnNotReady;display_leased_=true;
  const auto &mode=display_info_.mode;
  display_view_=new Ace6NativeVmDiagnosticView;
  const NativeAdrenoPhysicalSpan span{0,mode.physical,size_t(mode.mapped_bytes)};
  /* Match the existing console's VM_WIMG_WCOMB mapping exactly. Creating a
   * Device-memory alias of its Normal-NC pages would change the memory type. */
  if(!display_view_||!display_view_->initialize(owner_,&span,1,size_t(mode.mapped_bytes)))goto failed;
  display_map_=display_view_->createMappingInTask(owner_,0,kIOMapAnywhere|kIOMapWriteCombineCache);
  if(!display_map_||!display_map_->getAddress()||display_map_->getSize()!=mode.mapped_bytes)goto failed;
  display_binding_={{owner_,display_map_->getAddress(),mode.mapped_bytes,display_info_.memory},this,
   [](void *p){auto *s=static_cast<Ace6NativeVmDiagnosticClient *>(p);return Ace6DisplayLeaseOwned(s,s->display_info_.sequence);},
   [](void *p){auto *s=static_cast<Ace6NativeVmDiagnosticClient *>(p);return Ace6DisplayLeaseImport(s,s->display_info_.sequence,0,s->display_info_.mode.mapped_bytes);},
   [](void *p,uint64_t f){auto *s=static_cast<Ace6NativeVmDiagnosticClient *>(p);return Ace6DisplayLeaseSubmit(s,s->display_info_.sequence,f);},
   [](void *p,uint64_t f,int idle){auto *s=static_cast<Ace6NativeVmDiagnosticClient *>(p);return Ace6DisplayLeaseComplete(s,s->display_info_.sequence,f,idle);},
   [](void *p,int retired){auto *s=static_cast<Ace6NativeVmDiagnosticClient *>(p);return Ace6DisplayLeaseUnimport(s,s->display_info_.sequence,retired);},
   [](void *p,int revoked,int idle){auto *s=static_cast<Ace6NativeVmDiagnosticClient *>(p);return revoked==1&&idle==1?int(s->endDisplay()):int(kIOReturnNotReady);}};
  {const auto status=session_->bindScanout(owner_,&display_binding_);
   if(status){if(session_->transportLost()){lose();return status;}goto failed;}}
  *out={Ace6DisplayClientVersion,Ace6DisplayBGRX8888,display_info_.sequence,display_map_->getAddress(),mode.mapped_bytes,mode.bytes,mode.width,mode.height,mode.stride,0};return 0;
failed:
  if(endDisplay())lose();return kIOReturnNotReady;
 }
 unsigned write_counted_=0;
 void observeWrite(){if(session_){const unsigned count=session_->fixedWritesVerified();while(write_counted_<count){++write_counted_;add(&g.write_verified);}}}
 static IOReturn makeView(void *p,void *task,uint32_t token,const NativeAdrenoPhysicalSpan *spans,size_t count,size_t bytes){
  auto *self=static_cast<Ace6NativeVmDiagnosticClient *>(p);if(!onOwner(nullptr)||task!=self->owner_||!token||token>NativeAdrenoClientMinObjects)return kIOReturnBadArgument;
  if(self->views_[token-1])return kIOReturnSuccess;
  auto *view=new Ace6NativeVmDiagnosticView;if(!view)return kIOReturnNoMemory;
  if(!view->initialize(self->owner_,spans,count,bytes)){view->release();return kIOReturnNoMemory;}self->views_[token-1]=view;return 0;
 }
 static IOReturn dropViews(void *p,void *task,uint32_t token){
  auto *self=static_cast<Ace6NativeVmDiagnosticClient *>(p);if(!onOwner(nullptr)||task!=self->owner_||token>NativeAdrenoClientMinObjects)return kIOReturnBadArgument;
  for(unsigned i=0;i<NativeAdrenoClientMinObjects;++i)if((!token||token==i+1)&&self->views_[i]){
   const IOReturn status=self->views_[i]->revoke();if(status)return status;self->views_[i]->release();self->views_[i]=nullptr;}
  return 0;
 }
public:
 bool initWithTask(task_t task,void *security,UInt32 type,OSDictionary *properties) override {
  if(!IOUserClient::initWithTask(task,security,type,properties))return false;owner_=task;session_=new Ace6NativeClientSession;return session_!=nullptr;
 }
 Ace6ClientAdmissionProbe *admission_probe_=nullptr;
 static void probeAdmission(void *v){
  auto *self=static_cast<Ace6NativeVmDiagnosticClient *>(v);
  if(g.platform.leased_route&&!g.platform.leased_route->available()){self->leased_result_=kIOReturnBusy;return;}
  self->leased_result_=0;
  const Ace6NativeClientEnvironment env={self,liveVm,onOwner,execute,holdTask,dropTask,makeView,dropViews,{nullptr,nowUs,nullptr},
   g.platform.leased_route?+[](void *){return g.platform.leased_route->completed();}:nullptr,g.platform.device_info,nullptr,
   g.command_proofs.idle?+[](void *){return g.command_proofs.idle(g.command_proofs.cookie);}:nullptr};
  if(!self->admission_probe_->run(self->owner_,env,g.platform.leased_route?g.command_ring:nullptr,g.platform.leased_route,
   g.platform.leased_route?+[](void *){return g.command_proofs.stopped(g.command_proofs.cookie);}:nullptr)){
   hakios_tl("ACE6 IOCLIENT LEASE ADMISSION BLOCKED stage=%u jobs=%u\n",self->admission_probe_->stage(),self->admission_probe_->gpuJobs());lose();return;}
  hakios_tl("ACE6 IOCLIENT LEASE ADMISSION PASS; two live sessions, scoped maps, independent close, all mappings retired.\n");
  if(g.platform.leased_route)hakios_tl("ACE6 IOCLIENT LEASE GPU PASS jobs=%u fences=%u,%u,%u words=12288 sessions=2 independent-close=1 all-retired=1\n",
   self->admission_probe_->gpuJobs(),self->admission_probe_->fence(0),self->admission_probe_->fence(1),self->admission_probe_->fence(2));
 }
 IOReturn openSession(){
  if(leased_client_){
   if(execute(this,openLeased,this)){leased_uncertain_=true;lose();return kIOReturnNotReady;}
   if(leased_result_&&!safe())lose();return leased_result_;
  }
  if(g.platform.leased_admission_probe){
   admission_probe_=new Ace6ClientAdmissionProbe;
   if(!admission_probe_||execute(this,probeAdmission,this)){lose();return kIOReturnNotReady;}
   if(leased_result_==kIOReturnBusy){delete admission_probe_;admission_probe_=nullptr;return kIOReturnBusy;}
   if(get(&g.lost)||!admission_probe_->canReturn()){lose();return kIOReturnNotReady;}
   delete admission_probe_;admission_probe_=nullptr;
  }
  Ace6NativeClientEnvironment env={this,liveVm,onOwner,execute,holdTask,dropTask,makeView,dropViews,{nullptr,nowUs,g.fixed_ib&&g.fixed_ib->fillMode()?+[](void *){
#ifdef ACE6_CLIENT_IOKIT_HOST
 std::this_thread::yield();
#else
 __asm__ volatile("yield" ::: "memory");
#endif
 return 0;}:nullptr},g.command_proofs.completed?+[](void *){return g.command_proofs.completed(g.command_proofs.cookie);}:nullptr,g.platform.device_info,g.platform.capture,g.command_proofs.idle?+[](void *){return g.command_proofs.idle(g.command_proofs.cookie);}:nullptr};
  env.command_available=g.command_proofs.available?+[](void *){return g.command_proofs.available(g.command_proofs.cookie);}:nullptr;
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
  if(desktop_render_)env.allocation_failure=logDesktopAllocation;
#endif
  return session_->open(owner_,env,g.platform.device_info?g.platform.device_info->va_start:0x800000,g.platform.device_info?g.platform.device_info->va_size:0x800000,g.command_ring,g.fixed_ib);}
 void leasedClient(){leased_client_=true;}
 void desktopRenderClient(){desktop_render_=true;}
 bool isLeasedClient()const{return leased_client_;}
 // Only inspect client state while g.calls excludes methods and close.
 bool needsCompletionPoll()const{return admission_pending_||
  (autonomous_completion_&&leased_queue_&&leased_queue_->outstanding());}
 // g.calls excludes client methods and close while the VM owner polls.
 IOReturn serviceCompletion(){
  if(!autonomous_completion_||get(&closing_)||!leased_queue_||!leased_queue_->outstanding())return 0;
  const auto status=session_->pollAutomaticCompletion();
  if(!status&&!leased_queue_->outstanding()){++autonomous_retired_;++g.autonomous_completed;notifyCompletion();}
  return status==kIOReturnBusy||status==kIOReturnTimeout?0:status;
 }
 bool safe()const{return !leased_uncertain_&&!leased_held_&&(!leased_queue_||leased_queue_->canReturn())&&!admission_probe_&&session_&&session_->canReturn();}
 IOReturn drain(){
  __atomic_store_n(&closing_,1,__ATOMIC_RELEASE);if(!session_)return 0;(void)session_->seal();
  const IOReturn status=session_->shutdown();
  if(status==kIOReturnBusy){__atomic_store_n(&closing_,0,__ATOMIC_RELEASE);return status;}
  if(status||!session_->canReturn()||display_leased_||display_view_||display_map_){lose();return status?status:kIOReturnNotReady;}
  if(leased_held_){
   if(execute(this,releaseLeased,this)){leased_uncertain_=true;lose();return kIOReturnNotReady;}
   if(leased_result_){lose();return leased_result_;}
  }
  observeWrite();notifyCompletion();return 0;
 }
 // Called with g.calls held. Sleep releases it so the VM owner can retire
 // DMA and other clients can submit/close. events is acquired before dropping
 // calls: completion cannot slip between the predicate and sleep registration.
 IOReturn waitCompletion(const Ace6LeasedCompletionWaitRequest &request,Ace6LeasedCompletionStatus *out){
  if(current_task()!=owner_)return kIOReturnNotPermitted;
  if(!leased_client_||!leased_queue_||!autonomous_completion_)return kIOReturnUnsupported;
  if(!request.fence||request.timeout_ns>100000000)return kIOReturnBadArgument;
  const uint64_t limit=nowUs(nullptr)+(request.timeout_ns+999)/1000;
  ++g.completion_waits;
  for(;;){
   if(get(&closing_)||get(&g.closing)||get(&g.lost))return kIOReturnNotReady;
   if(!leased_queue_->ownsFence(request.fence))return kIOReturnBadArgument;
   if(leased_queue_->fenceCompleted(request.fence)){
    *out={leased_queue_->fence,leased_queue_->completedFence(),autonomous_retired_,0,1};return 0;
   }
   const uint64_t now=nowUs(nullptr);
   if(now>=limit){++g.completion_timeouts;return kIOReturnTimeout;}
   AbsoluteTime deadline=0;clock_interval_to_deadline(uint32_t(limit-now),kMicrosecondScale,&deadline);
   IOLockLock(g.events);++g.completion_sleeps;IOLockUnlock(g.calls);
   (void)IOLockSleepDeadline(g.events,&g.completion_event,deadline,THREAD_UNINT);
   IOLockUnlock(g.events);IOLockLock(g.calls);
   // Spurious wakeups and timeout races always recheck the owned timeline.
  }
 }
 static void cancelAdmission(void *v){
  auto *s=static_cast<Ace6NativeVmDiagnosticClient *>(v);
  s->admission_cancelled_=onOwner(nullptr)&&g.platform.leased_route&&
   g.platform.leased_route->cancelWait(s->leased_queue_);
 }
 // g.calls held, copied request only. A Busy result published no work.
 // Sleep on the RPC caller, allowing the VM worker to acknowledge DMA and
 // serve peers. Retry validation and FIFO binding on that worker each time.
 IOReturn submitAdmission(const NativeAdrenoAbiSubmit &request,void *out,size_t bytes){
  if(admission_pending_)return kIOReturnBusy;
  admission_pending_=true;++g.admission_calls;
  const uint64_t limit=nowUs(nullptr)+admission_budget_us_;IOReturn status=kIOReturnNotReady;
  for(;;){
   if(get(&closing_)||get(&g.closing)||get(&g.lost)){status=kIOReturnNotReady;break;}
   const uint32_t epoch=get(&g.completion_event);
   status=session_->call(current_task(),NativeAdrenoMethodSubmit,&request,sizeof request,out,bytes);
   if(status!=kIOReturnBusy)break;
   const uint64_t now=nowUs(nullptr);
   if(now>=limit){++g.admission_timeouts;status=kIOReturnTimeout;break;}
   AbsoluteTime deadline=0;clock_interval_to_deadline(uint32_t(limit-now),kMicrosecondScale,&deadline);
   IOLockLock(g.events);
   // The worker can retire another queue during this RPC's before-action.
   // Do not sleep through that notification after observing Busy.
   if(epoch!=get(&g.completion_event)){++g.admission_epoch_retries;IOLockUnlock(g.events);continue;}
   ++g.admission_sleeps;IOLockUnlock(g.calls);
   (void)IOLockSleepDeadline(g.events,&g.completion_event,deadline,THREAD_UNINT);
   IOLockUnlock(g.events);IOLockLock(g.calls);
  }
  if(!status)++g.admission_completed;
  else if(!get(&g.lost)&&!get(&closing_)&&!get(&g.closing)){
   // An expired/refused request must not leave a stale FIFO reservation.
   // Executor uncertainty retains the session and blocks safe return.
   admission_cancelled_=false;
   if(execute(this,cancelAdmission,this)||!admission_cancelled_){
    leased_uncertain_=true;lose();status=kIOReturnNotReady;
   }else notifyCompletion();
  }
  admission_pending_=false;return status;
 }
 IOReturn externalMethod(uint32_t method,IOExternalMethodArguments *args,IOExternalMethodDispatch *,OSObject *,void *) override {
  if(get(&closing_)||get(&g.closing)||get(&g.lost))return kIOReturnNotReady;
  if(desktop_render_&&!desktopRenderMethod(method))return kIOReturnUnsupported;
  if(!args||args->scalarInputCount||args->scalarOutputCount||args->asyncWakePort||args->structureInputDescriptor||args->structureOutputDescriptor)return kIOReturnBadArgument;
  if(method==Ace6DisplayMethodAcquire){
   if(leased_client_)return kIOReturnUnsupported;
   if(args->structureInputSize||args->structureOutputSize!=sizeof(Ace6DisplayClientInfo)||!args->structureOutput)return kIOReturnBadArgument;
   IOLockLock(g.calls);IOReturn status=kIOReturnNotReady;
   if(current_task()!=owner_)status=kIOReturnNotPermitted;
   else if(!get(&closing_)&&!get(&g.closing)&&!get(&g.lost)){
    Ace6DisplayClientInfo info{};status=acquireDisplay(&info);if(!status)memcpy(args->structureOutput,&info,sizeof info);}
   IOLockUnlock(g.calls);return status;
  }
  IOLockLock(g.calls);IOReturn status=kIOReturnNotReady;
  if(!get(&closing_)&&!get(&g.closing)&&!get(&g.lost)){
   // A userspace native WaitFence must not occupy the VM owner until DMA
   // completes. Kernel-owner diagnostic calls retain the synchronous path:
   // the owner cannot sleep waiting for its own completion service.
   if(method==NativeAdrenoMethodWaitFence&&leased_queue_&&!onOwner(nullptr)){
    if(current_task()!=owner_)status=kIOReturnNotPermitted;
    else if(args->structureInputSize!=sizeof(NativeAdrenoAbiWaitFence)||!args->structureInput||args->structureOutputSize)status=kIOReturnBadArgument;
    else{NativeAdrenoAbiWaitFence request{};memcpy(&request,args->structureInput,sizeof request);
     if(request.timeout_ns>100000000||!leased_queue_->ownsFence(request.fence))status=kIOReturnBadArgument;
     else{++g.native_wait_calls;
      if(!autonomous_completion_){autonomous_completion_=true;++g.native_wait_enabled;}
      Ace6LeasedCompletionStatus out{};
      status=waitCompletion({request.fence,request.timeout_ns},&out);
      if(!status){++g.native_wait_completed;
       if(!leased_queue_->ownsLatestFence(request.fence))++g.historical_waits;}
     }
    }
   }else if(method==NativeAdrenoMethodSubmit&&leased_queue_&&!onOwner(nullptr)){
    if(current_task()!=owner_)status=kIOReturnNotPermitted;
    else if(args->structureInputSize!=sizeof(NativeAdrenoAbiSubmit)||!args->structureInput||
      args->structureOutputSize!=sizeof(NativeAdrenoAbiSubmitReply)||!args->structureOutput)status=kIOReturnBadArgument;
    else{
     NativeAdrenoAbiSubmit request{};memcpy(&request,args->structureInput,sizeof request);
     if(request.wait_timeout_ns>100000000||(!request.wait_fence&&request.wait_timeout_ns)||
       (request.wait_fence&&!leased_queue_->ownsFence(request.wait_fence)))status=kIOReturnUnsupported;
     else{
      status=0;
      // An unfinished predecessor must not pin the VM owner in callInner.
      // Only the caller sleeps. After wake, the session still validates the
      // complete request and reacquires its fair turn on the shared ring.
      if(request.wait_fence&&!leased_queue_->fenceCompleted(request.wait_fence)){
       if(!request.buffer_count||request.buffer_count>NativeAdrenoAbiMaxBuffers||request.reserved||request.queue)status=kIOReturnUnsupported;
       else{
        autonomous_completion_=true;++g.dependent_waits;Ace6LeasedCompletionStatus out{};
        status=waitCompletion({request.wait_fence,request.wait_timeout_ns},&out);
        if(!status)++g.dependent_completed;
       }
      }
      if(!status){
       const bool historical=request.wait_fence&&!leased_queue_->ownsLatestFence(request.wait_fence);
       status=admission_enabled_?submitAdmission(request,args->structureOutput,args->structureOutputSize):
        session_->call(current_task(),method,&request,sizeof request,args->structureOutput,args->structureOutputSize);
       if(!status&&request.wait_fence)++g.dependent_submits;
       if(!status&&historical)++g.historical_dependencies;
      }
     }
    }
   }else if(method==0x7304){
    if(current_task()!=owner_)status=kIOReturnNotPermitted;
    else if(!leased_client_||!leased_queue_||onOwner(nullptr))status=kIOReturnUnsupported;
    else if(args->structureInputSize!=sizeof(uint64_t)||!args->structureInput||args->structureOutputSize)status=kIOReturnBadArgument;
    else if(admission_pending_||leased_queue_->outstanding())status=kIOReturnBusy;
    else{uint64_t budget=0;memcpy(&budget,args->structureInput,sizeof budget);
     if(!budget||budget>2000000000ull)status=kIOReturnBadArgument;
     else{admission_budget_us_=(budget+999)/1000;admission_enabled_=true;autonomous_completion_=true;status=0;}}
   }else if(method==Ace6LeasedSubmitAdmissionEnable){
    if(current_task()!=owner_)status=kIOReturnNotPermitted;
    else if(!leased_client_||!leased_queue_||onOwner(nullptr))status=kIOReturnUnsupported;
    else if(args->structureInputSize||args->structureOutputSize)status=kIOReturnBadArgument;
    else if(admission_pending_||leased_queue_->outstanding())status=kIOReturnBusy;
    else{admission_enabled_=true;autonomous_completion_=true;status=0;}
   }else if(method==Ace6LeasedCompletionWait){
    if(args->structureInputSize!=sizeof(Ace6LeasedCompletionWaitRequest)||!args->structureInput||
       args->structureOutputSize!=sizeof(Ace6LeasedCompletionStatus)||!args->structureOutput)status=kIOReturnBadArgument;
    else{Ace6LeasedCompletionWaitRequest request{};memcpy(&request,args->structureInput,sizeof request);
     Ace6LeasedCompletionStatus out{};status=waitCompletion(request,&out);if(!status)memcpy(args->structureOutput,&out,sizeof out);}
   }else if(method==Ace6LeasedCompletionEnable||method==Ace6LeasedCompletionQuery){
    if(current_task()!=owner_)status=kIOReturnNotPermitted;
    else if(!leased_client_||!leased_queue_)status=kIOReturnUnsupported;
    else if(args->structureInputSize)status=kIOReturnBadArgument;
    else if(method==Ace6LeasedCompletionEnable){
     if(args->structureOutputSize)status=kIOReturnBadArgument;
     else if(leased_queue_->outstanding())status=kIOReturnBusy;
     else{autonomous_completion_=true;status=0;}
    }else if(args->structureOutputSize!=sizeof(Ace6LeasedCompletionStatus)||!args->structureOutput)status=kIOReturnBadArgument;
    else{const Ace6LeasedCompletionStatus out{leased_queue_->fence,leased_queue_->completedFence(),autonomous_retired_,unsigned(leased_queue_->outstanding()),unsigned(autonomous_completion_)};
     memcpy(args->structureOutput,&out,sizeof out);status=0;}
   }else status=session_->call(current_task(),method,args->structureInput,args->structureInputSize,args->structureOutput,args->structureOutputSize);
  }
  if(status==kIOReturnTimeout){g.last_timeout_method=method;g.last_timeout_status=uint32_t(status);hakios_tl("ACE6 CLIENT TIMEOUT method=%u status=%x admission=%u completion=%u\n",method,unsigned(status),g.admission_timeouts,g.completion_timeouts);}
  if(desktop_render_&&method==NativeAdrenoMethodWaitFence&&status==kIOReturnTimeout&&
     current_task()==owner_&&args->structureInput&&args->structureInputSize==sizeof(NativeAdrenoAbiWaitFence)){
   NativeAdrenoAbiWaitFence request{};
   memcpy(&request,args->structureInput,sizeof request);
   hakios_tl("ACE6 DESKTOP FENCE TIMEOUT fence=%llu budget_ns=%llu\n",request.fence,request.timeout_ns);
  }
  if(desktop_render_&&method==NativeAdrenoMethodSubmit&&status==kIOReturnBusy){
   if(!desktop_submit_busy_logged_){
    desktop_submit_busy_logged_=true;
    hakios_tl("ACE6 DESKTOP SUBMIT RETRY reason=busy\n");
   }
  }else if(desktop_render_&&status&&status!=kIOReturnTimeout&&desktop_failures_logged_<12){
   ++desktop_failures_logged_;
   hakios_tl("ACE6 DESKTOP RPC FAILURE method=%u status=%x\n",method,unsigned(status));
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
   if(method==NativeAdrenoMethodBoAlloc&&current_task()==owner_&&args->structureInput&&
      args->structureInputSize==sizeof(NativeAdrenoAbiBoAlloc)){
    NativeAdrenoAbiBoAlloc request{};
    memcpy(&request,args->structureInput,sizeof request);
    hakios_tl("ACE6 DESKTOP ALLOC FAILURE bytes=%llu align_log2=%u contiguous=%u status=%x\n",
     request.bytes,request.align_log2,request.contiguous,unsigned(status));
   }
   // The fixed queue preserves its PM4 rejection independently of later waits.
   if(method==NativeAdrenoMethodSubmit&&status==kIOReturnUnsupported){
    uint32_t reason[4]{},detail[4]{};
    if(hakios_ace6_gpu_fill_diagnostic(16,reason)&&reason[0]==200&&
       hakios_ace6_gpu_fill_diagnostic(17,detail)){
     hakios_tl("ACE6 DESKTOP SUBMIT REJECT reason=%u where=0x%08x%08x detail=0x%08x%08x count=0x%08x%08x\n",
      reason[1],reason[3],reason[2],detail[1],detail[0],detail[3],detail[2]);
    }
   }
#endif
  }
  if(!leased_client_&&method==NativeAdrenoMethodSubmit)add(&g.submit_attempts);
  if(leased_client_&&method==NativeAdrenoMethodSubmit&&status==kIOReturnBusy)add(&g.leased_busy);
  if(!status){
#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
   if(desktop_render_&&method==NativeAdrenoMethodSubmit&&desktop_submits_logged_<16){
    NativeAdrenoAbiSubmitReply reply{};
    memcpy(&reply,args->structureOutput,sizeof reply);
    ++desktop_submits_logged_;
    hakios_tl("ACE6 DESKTOP SUBMIT ACCEPT fence=%llu\n",reply.fence);
   }
   if(desktop_render_&&method==NativeAdrenoMethodWaitFence&&desktop_waits_logged_<16){
    NativeAdrenoAbiWaitFence request{};
    memcpy(&request,args->structureInput,sizeof request);
    if(request.fence>desktop_last_wait_logged_){
     desktop_last_wait_logged_=request.fence;
     ++desktop_waits_logged_;
     hakios_tl("ACE6 DESKTOP FENCE COMPLETE fence=%llu\n",request.fence);
    }
   }
#endif
   if(leased_client_){if(method==NativeAdrenoMethodGetDeviceInfo)add(&g.leased_queries);}
   else{observeWrite();if(method==NativeAdrenoMethodGetDeviceInfo)add(&g.device_info_queries);if(method==NativeAdrenoMethodBoAlloc)add(&g.bo_allocs);if(method==NativeAdrenoMethodBoImport)add(&g.bo_imports);if(method==NativeAdrenoMethodBoMap)add(&g.bo_maps);if(method==NativeAdrenoMethodBoFree)add(&g.bo_frees);}
  }if(session_->transportLost())lose();IOLockUnlock(g.calls);return status;
 }
 IOReturn clientMemoryForType(UInt32 token,IOOptionBits *options,IOMemoryDescriptor **memory) override {
  if(memory)*memory=nullptr;if(!memory||!options)return kIOReturnBadArgument;
  if(get(&closing_)||get(&g.closing)||get(&g.lost))return kIOReturnNotReady;
  IOLockLock(g.calls);IOReturn status=kIOReturnNotReady;
  if(!get(&closing_)&&!get(&g.closing)&&!get(&g.lost)){
   status=session_->view(current_task(),token);if(!status&&token&&token<=NativeAdrenoClientMinObjects&&views_[token-1]){
    views_[token-1]->retain();*memory=views_[token-1];*options=kIOMapAnywhere|kIOMapWriteCombineCache;}else if(!status)status=kIOReturnNotReady;
  }
  if(session_->transportLost())lose();IOLockUnlock(g.calls);return status;
 }
 IOReturn clientClose() override {
  if(get(&closing_))return 0;IOLockLock(g.calls);const IOReturn status=drain();bool drop=false;
  if(!status&&g.active==this){g.active=nullptr;add(&g.closes);drop=true;}
  if(!status&&leased_client_)for(auto &client:g.leased)if(client==this){client=nullptr;add(&g.leased_closes);drop=true;break;}
  IOLockUnlock(g.calls);
  if(!status)terminate();if(drop)release();return status;
 }
 IOReturn clientDied() override {if(!get(&closing_)){died_=true;add(leased_client_?&g.leased_deaths:&g.deaths);}return clientClose();}
 void free() override {
  if(leased_uncertain_||leased_held_||(leased_queue_&&!leased_queue_->canReturn())||admission_probe_||display_leased_||display_view_||display_map_||(session_&&!session_->canReturn())){lose();return;}if(leased_queue_){delete leased_queue_;leased_queue_=nullptr;}if(session_){delete session_;session_=nullptr;}IOUserClient::free();
 }
};
OSDefineMetaClassAndStructors(Ace6NativeVmDiagnosticClient,IOUserClient);
namespace {
int serviceBeforeDispatch(void *){
 // Every executor producer holds g.calls until its synchronous action returns.
 // The VM owner can therefore service peer queues here without acquiring that
 // lock, before notifying the producer. The target session's own take() may
 // already be held; Busy safely defers it. An idle tick services the last job.
 if(!onOwner(nullptr)||get(&g.lost))return -1;
 // Stop may already have sealed admission while an accepted action is still
 // awaiting dispatch. Let that action drain through the original stop path.
 if(get(&g.closing))return 0;
 const uint32_t before=g.autonomous_completed;
 for(auto *client:g.leased)if(client&&client->serviceCompletion()){
  lose();return -1;
 }
 g.autonomous_dispatch_retired+=g.autonomous_completed-before;return 0;
}
}

class Ace6NativeVmDiagnosticService final : public IOService {
 OSDeclareDefaultStructors(Ace6NativeVmDiagnosticService);
public:
 IOReturn newUserClient(task_t task,void *security,UInt32 type,OSDictionary *properties,IOUserClient **handler) override {
  const bool leased=type==ACE6_LEASED_CLIENT_TYPE,desktop=type==ACE6_DESKTOP_RENDER_TYPE;
  if(handler)*handler=nullptr;if(!handler||(type!=NativeAdrenoAbiVersion&&!desktop&&(!leased||!g.platform.leased_clients)))return kIOReturnBadArgument;
  if(!task||task==kernel_task||task!=current_task())return kIOReturnNotPermitted;
  if(desktop){if(!desktopRenderCaller(task))return kIOReturnNotPermitted;}
  else{const IOReturn privilege=IOUserClient::clientHasPrivilege(task,kIOClientPrivilegeAdministrator);if(privilege)return privilege;}
  if(!get(&g.published)||get(&g.closing)||get(&g.lost)||get(&g.command_scope_ended))return kIOReturnNotReady;
  auto *client=new Ace6NativeVmDiagnosticClient;if(!client)return kIOReturnNoMemory;
  if(!client->initWithTask(task,security,type,properties)){client->release();return kIOReturnNoMemory;}
  if(leased)client->leasedClient();
  if(desktop)client->desktopRenderClient();
  const bool attached=client->attach(this);if(!attached||!client->start(this)){if(attached)client->detach(this);client->release();return kIOReturnNotReady;}
  IOLockLock(g.calls);IOReturn status=kIOReturnBusy;bool held=false;
  if(leased&&!get(&g.closing)&&!get(&g.lost)){
   for(auto &slot:g.leased)if(!slot){
    slot=client;client->retain();held=true;status=client->openSession();
    if(!status){add(&g.leased_opens);const unsigned count=leasedCount();if(count>g.leased_peak)g.leased_peak=count;}
    if(status&&client->safe()){slot=nullptr;held=false;client->release();}break;
   }
  }else if(!leased&&!g.active&&!get(&g.closing)&&!get(&g.lost)){
   g.active=client;client->retain();held=true;status=client->openSession();if(!status)add(&g.opens);
   if(status&&client->safe()){g.active=nullptr;held=false;client->release();}
  }
  IOLockUnlock(g.calls);
  if(desktop)hakios_tl("ACE6 DESKTOP RENDER OPEN status=%x\n",unsigned(status));
  if(status){if(!held)client->detach(this);client->release();return status;}*handler=client;return 0;
 }
};
OSDefineMetaClassAndStructors(Ace6NativeVmDiagnosticService,IOService);

#ifdef HAKIOS_ACE6_GPU_COMMON_LOADER
extern "C" bool Ace6DesktopPresentCaller(task_t task){
 return task==current_task()&&desktopRenderCaller(task);
}
#endif

extern "C" IOReturn ace6_native_client_iokit_start(const Ace6NativeClientIokitPlatform *platform){
 if(get(&g.initialized)||!platform||!platform->live_vm||!platform->live_vm(platform->cookie))return kIOReturnBadArgument;
 if(platform->leased_gpu&&(!platform->leased_clients||!platform->leased_route||!g.command_ring||
  !g.command_proofs.idle||!g.command_proofs.stopped))return kIOReturnBadArgument;
 __atomic_store_n(&g.initialized,1,__ATOMIC_RELEASE);g.owner=current_thread();g.platform=*platform;g.calls=IOLockAlloc();g.events=IOLockAlloc();
 if(!g.calls||!g.events){lose();return kIOReturnNoMemory;}
 if(platform->leased_clients&&(!platform->device_info||!g.leased_pool.configure(g.leased_slots,2,0x54000000,0x56000000))){lose();return kIOReturnNotReady;}
 if(g.channel.configure({nullptr,nowUs,onOwner,wakeOwner,waitDone,notifyDone,serviceBeforeDispatch})){lose();return kIOReturnNotReady;}
 auto *service=new Ace6NativeVmDiagnosticService;if(!service||!service->init()||!service->attach(IOService::getPlatform())){
  if(service)service->release();lose();return kIOReturnNoMemory;}
 g.service=service;service->setName("Ace6NativeVmDiagnostic");
 if(g.fixed_ib)service->setProperty("Ace6FixedNop",true);
 if(g.fixed_ib&&g.fixed_ib->writeMode())service->setProperty("Ace6FixedWrite",true);
 if(g.fixed_ib&&g.fixed_ib->crossPage())service->setProperty("Ace6FixedCross",true);
 if(g.fixed_ib&&g.fixed_ib->repeatMode())service->setProperty("Ace6FixedRepeat",true);
 __atomic_store_n(&g.published,1,__ATOMIC_RELEASE);service->registerService();return 0;
}
extern "C" IOReturn ace6_native_client_iokit_pump(uint32_t wait_us){
 if(!get(&g.initialized)||!onOwner(nullptr)||wait_us>100000)return kIOReturnBadArgument;
 // Completion is polled, not interrupt driven. An active queue must not
 // inherit the idle 100ms wait (the caller admission budget is also 100ms).
 // Never block on calls: its owner may be waiting for this worker's RPC.
 bool poll=false;
 if(IOLockTryLock(g.calls)){
  for(auto *client:g.leased)if(client&&client->needsCompletionPoll()){poll=true;break;}
  IOLockUnlock(g.calls);
 }else poll=true;
 if(poll&&wait_us>1000){wait_us=1000;++g.completion_poll_ticks;}
 IOLockLock(g.events);if(g.channel.state()!=2&&wait_us&&!get(&g.lost)){AbsoluteTime deadline=0;clock_interval_to_deadline(wait_us,kMicrosecondScale,&deadline);
  (void)IOLockSleepDeadline(g.events,&g.request_event,deadline,THREAD_UNINT);}IOLockUnlock(g.events);
 const int result=g.channel.poll();if(result<0){lose();return kIOReturnNotReady;}
 // Never block on calls: a producer may hold it while awaiting this channel.
 // A missed lock acquisition is serviced at the next bounded worker tick.
 if(!get(&g.closing)&&!get(&g.lost)&&IOLockTryLock(g.calls)){
  IOReturn status=0;
  for(auto *client:g.leased)if(client&&(status=client->serviceCompletion()))break;
  IOLockUnlock(g.calls);if(status){lose();return status;}
 }
 return 0;
}
extern "C" IOReturn ace6_native_client_iokit_stop(void){
 if(!get(&g.initialized)||!onOwner(nullptr))return kIOReturnBadArgument;if(get(&g.finished))return 0;
 __atomic_store_n(&g.closing,1,__ATOMIC_RELEASE);if(get(&g.lost))return kIOReturnNotReady;
 if(!IOLockTryLock(g.calls))return kIOReturnBusy;Ace6NativeVmDiagnosticClient *client=g.active;
 if(client){const IOReturn status=client->drain();if(status){IOLockUnlock(g.calls);return status;}g.active=nullptr;add(&g.closes);}
 Ace6NativeVmDiagnosticClient *leased[2]{};
 for(unsigned n=0;n<2;++n)if(g.leased[n]){
  auto *c=g.leased[n];const IOReturn status=c->drain();if(status){IOLockUnlock(g.calls);return status;}
  leased[n]=c;
 }
 if((g.platform.leased_clients&&!g.leased_pool.canReturn())||!g.channel.seal()){lose();IOLockUnlock(g.calls);return kIOReturnNotReady;}
 if(g.autonomous_completed)hakios_tl("ACE6 LEASE AUTONOMOUS COMPLETION retired=%u worker-poll=1 user-wait-required=0\n",g.autonomous_completed);
 if(g.autonomous_completed)hakios_tl("ACE6 LEASE AUTONOMOUS DISPATCH retired=%u before-action=1\n",g.autonomous_dispatch_retired);
 if(g.completion_waits)hakios_tl("ACE6 LEASE COMPLETION WAIT calls=%u sleeps=%u timeouts=%u worker-retired=%u\n",g.completion_waits,g.completion_sleeps,g.completion_timeouts,g.autonomous_completed);
 if(g.native_wait_calls)hakios_tl("ACE6 NATIVE WAIT FENCE calls=%u completed=%u automatic-enable=%u worker-free=1\n",g.native_wait_calls,g.native_wait_completed,g.native_wait_enabled);
 if(g.admission_calls)hakios_tl("ACE6 SUBMIT ADMISSION calls=%u sleeps=%u completed=%u timeouts=%u worker-free=1 fifo=1\n",g.admission_calls,g.admission_sleeps,g.admission_completed,g.admission_timeouts);
 if(g.admission_calls)hakios_tl("ACE6 COMPLETION POLL active-ticks=%u cap-us=1000 idle-us=100000 epoch-retries=%u\n",g.completion_poll_ticks,g.admission_epoch_retries);
 if(g.dependent_submits||g.dependent_waits)hakios_tl("ACE6 DEPENDENT SUBMIT accepted=%u waits=%u completed=%u worker-free=1 fifo=1\n",g.dependent_submits,g.dependent_waits,g.dependent_completed);
 if(g.historical_waits||g.historical_dependencies)hakios_tl("ACE6 OWNED FENCE TIMELINE waits=%u dependencies=%u exact-owner=1 lifetime=connection\n",g.historical_waits,g.historical_dependencies);
 for(unsigned n=0;n<2;++n)if(leased[n]){g.leased[n]=nullptr;add(&g.leased_closes);}
 IOLockUnlock(g.calls);
 for(auto *c:leased)if(c){c->terminate();c->release();}
 if(client){client->terminate();client->release();}if(g.service){g.service->terminate(kIOServiceSynchronous);g.service->detach(IOService::getPlatform());g.service->release();g.service=nullptr;}
 __atomic_store_n(&g.published,0,__ATOMIC_RELEASE);__atomic_store_n(&g.finished,1,__ATOMIC_RELEASE);return 0;
}
extern "C" int ace6_native_client_iokit_can_return(void){return (!g.fixed_ib||get(&g.fixed_retired))&&(!g.command_ring||get(&g.command_stopped))&&(!get(&g.initialized)||(get(&g.finished)&&!get(&g.lost)&&g.channel.canReturn()));}
extern "C" IOReturn ace6_native_client_iokit_start_fixed_nop(const Ace6NativeClientIokitPlatform *p,NativeAdrenoRing *ring,const Ace6NativeClientCommandProofs *proofs,Ace6FrozenNopIb *fixed){
 if(get(&g.initialized)||g.fixed_ib||g.command_ring||!p||!p->live_vm||!ring||!fixed||!proofs||!proofs->running||!proofs->stopped||
  !ring->attached()||ring->poisoned()||ring->writeIndex()!=23||ring->lastSubmitted()!=1||ring->completedFence()!=1||
  !ring->memptrs()||ring->memptrs()[0]!=23||ring->memptrs()[1]!=1||
  proofs->running(proofs->cookie)!=1||proofs->stopped(proofs->cookie)!=0||
  !fixed->ready(p->live_vm(p->cookie)))return kIOReturnNotReady;
 g.fixed_ib=fixed;return ace6_native_client_iokit_start_commands(p,ring,proofs);
}
extern "C" IOReturn ace6_native_client_iokit_fixed_nop_retired(void){
 if(!onOwner(nullptr)||!g.fixed_ib||!get(&g.finished)||get(&g.lost)||!get(&g.command_stopped)||!g.fixed_ib->canReturn())return kIOReturnNotReady;
 __atomic_store_n(&g.fixed_retired,1,__ATOMIC_RELEASE);return 0;
}
extern "C" IOReturn ace6_native_client_iokit_start_commands(const Ace6NativeClientIokitPlatform *p,NativeAdrenoRing *ring,const Ace6NativeClientCommandProofs *proofs){
 if(get(&g.initialized)||g.command_ring||!p||!p->live_vm||!proofs||!proofs->running||!proofs->stopped||
  !ring||!ring->attached()||ring->poisoned()||!ring->memptrs()||proofs->running(proofs->cookie)!=1||
  proofs->stopped(proofs->cookie)!=0)return kIOReturnNotReady;
 auto *vm=p->live_vm(p->cookie);if(!vm||vm->poisoned())return kIOReturnNotReady;
 g.command_ring=ring;g.command_vm=vm;g.command_proofs=*proofs;g.command_memptrs=ring->memptrs();
 g.command_iova=ring->ringIova();g.command_fence_iova=ring->memptrsIova();g.command_bytes=ring->ringBytes();
 return ace6_native_client_iokit_start(p);
}
extern "C" IOReturn ace6_native_client_iokit_commands_stopped(void){
 if(!onOwner(nullptr))return kIOReturnNotReady;
 if(get(&g.command_stopped))return 0;
 if(get(&g.command_scope_ended))return kIOReturnNotReady;
 if(!onOwner(nullptr)||!g.command_ring||!get(&g.finished)||!get(&g.closing)||get(&g.lost)||g.active||leasedCount()||(g.platform.leased_clients&&!g.leased_pool.canReturn())||
  !g.channel.canReturn()||!commandIdentity()||g.command_proofs.running(g.command_proofs.cookie)!=0||
  g.command_proofs.stopped(g.command_proofs.cookie)!=1)return kIOReturnNotReady;
 __atomic_store_n(&g.command_stopped,1,__ATOMIC_RELEASE);return 0;
}
extern "C" IOReturn ace6_native_client_iokit_cp_scope_end(void){
 if(!g.command_ring)return 0;
 if(!onOwner(nullptr))return kIOReturnNotReady;
 __atomic_store_n(&g.command_scope_ended,1,__ATOMIC_RELEASE);
 return get(&g.finished)&&get(&g.command_stopped)&&!get(&g.lost)?0:kIOReturnNotReady;
}
extern "C" int ace6_native_client_iokit_report(Ace6NativeClientIokitReport *out){
 if(!out||!g.calls||!IOLockTryLock(g.calls))return 0;
 *out={get(&g.published),get(&g.closing),get(&g.finished),get(&g.lost),get(&g.opens),get(&g.closes),get(&g.map_calls),get(&g.map_denied),get(&g.maps_revoked),get(&g.views_created),get(&g.views_closed),get(&g.task_holds),get(&g.task_drops),g.channel.state(),(g.active?1u:0u)+leasedCount(),get(&g.deaths),get(&g.write_verified),get(&g.device_info_queries),get(&g.bo_allocs),get(&g.bo_maps),get(&g.bo_frees),get(&g.submit_attempts),get(&g.bo_imports),
  get(&g.leased_opens),get(&g.leased_closes),leasedCount(),get(&g.leased_peak),get(&g.leased_queries),get(&g.leased_deaths),
  get(&g.leased_submits),get(&g.leased_completed),get(&g.leased_busy),get(&g.leased_queues_retired),get(&g.leased_held),get(&g.leased_retired)};
 IOLockUnlock(g.calls);return 1;
}
/* Gate/event locks intentionally outlive stale, already-closed Mach ports.
 * No BO, CPU map, task reference or live VM lease may outlive successful stop. */

extern "C" void ace6_native_client_executor_diagnostic(uint32_t out[4]){out[0]=g.channel.failure();out[1]=g.channel.failureState();out[2]=g.channel.state();out[3]=get(&g.lost);}
extern "C" void ace6_native_client_wait_diagnostic(uint32_t out[4]){out[0]=get(&g.admission_timeouts);out[1]=get(&g.completion_timeouts);out[2]=get(&g.last_timeout_method);out[3]=get(&g.last_timeout_status);}
