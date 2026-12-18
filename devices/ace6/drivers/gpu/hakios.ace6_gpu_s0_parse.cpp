/* Input: references/UniXNU-Adreno830/A830GmuFirmware.cpp */
/* SPDX-License-Identifier: MIT */
/* Input: references/UniXNU-Adreno830/A830GmuFirmware.h */
/* SPDX-License-Identifier: MIT */
#ifndef A830_GMU_FIRMWARE_H
#define A830_GMU_FIRMWARE_H
/* Input: references/UniXNU-Adreno830/NativeAdrenoGmuMemory.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_GMU_MEMORY_H
#define NATIVE_ADRENO_GMU_MEMORY_H
/* Input: references/UniXNU-Adreno830/NativeAdrenoMemory.h */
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
    {return write_combined_ && span_count_ && !pooled_?NativeAdrenoReassertWriteCombined(spans_,span_count_,reset):kIOReturnSuccess;}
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
    size_t spanCount() const {return span_count_;}
    const NativeAdrenoPhysicalSpan *spans() const {return spans_;}
    void *mapping() const {return mapping_;}
    /* Borrowed descriptor, never release independently or expose table pools
     * through clientMemoryForType. Sharing requires a separate owner/task ABI. */
    IOBufferMemoryDescriptor *descriptor() const {return descriptor_;}
};
#endif

/* Input: references/UniXNU-Adreno830/NativeAdrenoVm.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_VM_H
#define NATIVE_ADRENO_VM_H
/* Input: references/UniXNU-Adreno830/NativeAdrenoSmmuContext.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_SMMU_CONTEXT_H
#define NATIVE_ADRENO_SMMU_CONTEXT_H
/* Input: references/UniXNU-Adreno830/NativeAdrenoSmmuMemory.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_SMMU_MEMORY_H
#define NATIVE_ADRENO_SMMU_MEMORY_H
/* Already included: NativeAdrenoMemory.h */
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

/* Input: references/UniXNU-Adreno830/NativeAdrenoHandleIndex.h */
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


/* Backing store of the A830 GMU's own address space (context bank 2 through SID 5, ARCHITECTURE 4.7.2), driven by the
 * PREALLOC metadata of gen80000_gmu.bin (4.7.1) the way KGSL gen8_gmu_process_prealloc reserves it, instead of the
 * a6xx-era 16 MiB physically contiguous instruction cache:
 *  - every PREALLOC request inside the CACHE range [0x4000, 0x1000000) becomes one region rounded out to whole pages
 *    (PKX110: 0x4000-0x1A000, 0x100000-0x11C000, 0x200000-0x21F000, 0x300000-0x325000, 0x76000 bytes in all); a
 *    request inside an earlier region needs nothing (KGSL find_gmu_memdesc), a partial overlap is refused;
 *  - requests inside the TCMs need nothing: the TCMs are written through registers (A830GmuFirmware::load);
 *  - PREALLOC_PERSIST requests must lie inside the persistent region at 0x60000000 (16 KiB), always allocated;
 *  - the log (0x60004000, 16 KiB, GENERAL_8 = 0x60004003) and the HFI shared memory (0x60008000, 16 KiB) are added.
 * Every region is its own object, physically contiguous when the VM can give it (scattered pages otherwise): nothing has
 * to be contiguous across regions. Regions are zeroed once, at allocation, and their CPU view is then made write-combined
 * (the GMU maps them Normal non-cacheable, MAIR index 0), so firmware copies and HFI queue updates reach DRAM with a
 * barrier and no cache maintenance. A native4K table pool that translates the space can be kept here as before (it has no
 * IOVA); a plan with table_bytes 0 has none, for a GMU SMMU context that owns its own pool (NativeAdrenoGmuContext, which
 * then maps these regions through its map hook with mapInto). allocate() only assigns addresses; mapInto() maps the regions
 * privileged into the GMU VM: CACHE read, write and
 * execute (the GMU fetches its code from 0x4000 through SID 5), the others read and write, execute-never. Any failure
 * releases what was allocated and leaves no layout. Callers serialize every call (the start sequence owns the object). */
enum : uint64_t {GmuApertureBytes=0x80000000};   /* lower (TTBR0) region of the GMU context: the whole 2 GiB GMU space */
enum : uint32_t {
    NativeAdrenoGmuItcmIova=0x00000000,NativeAdrenoGmuItcmBytes=0x4000,
    NativeAdrenoGmuCacheIova=0x00004000,NativeAdrenoGmuCacheEnd=0x01000000,
    NativeAdrenoGmuDtcmIova=0x10004000,NativeAdrenoGmuDtcmBytes=0x4000,
    NativeAdrenoGmuUncachedIova=0x60000000,NativeAdrenoGmuUncachedEnd=0x80000000,
    NativeAdrenoGmuPersistIova=0x60000000,NativeAdrenoGmuPersistBytes=0x4000,
    NativeAdrenoGmuLogIova=0x60004000,NativeAdrenoGmuLogBytes=0x4000,
    NativeAdrenoGmuHfiIova=0x60008000,NativeAdrenoGmuHfiBytes=0x4000,
    NativeAdrenoGmuMaxRegions=16,                 /* CACHE regions + persist + log + HFI */
    NativeAdrenoGmuMaxCacheRegions=NativeAdrenoGmuMaxRegions-3,
    NativeAdrenoGmuPageBytes=0x1000,
};
/* Block types of the metadata (size 0) blocks that ask for backing memory (KGSL GMU_BLK_TYPE_PREALLOC_*). */
enum NativeAdrenoGmuRequestType : uint32_t {NativeAdrenoGmuRequestPrealloc=1,NativeAdrenoGmuRequestPersist=7};
/* One PREALLOC metadata block: the GMU wants `bytes` of backing store at GMU address `iova`. */
struct NativeAdrenoGmuRequest {uint32_t iova,bytes,type;};
enum NativeAdrenoGmuRegionKind : uint32_t {
    NativeAdrenoGmuRegionCache,NativeAdrenoGmuRegionPersist,NativeAdrenoGmuRegionLog,NativeAdrenoGmuRegionHfi,
    NativeAdrenoGmuRegionKinds
};
/* ArmSmmu4K permission bits of each kind: CACHE R|W|X|Priv (15), the others R|W|Priv (11). */
struct NativeAdrenoGmuRegion {uint32_t iova,bytes,kind,permissions;};
struct NativeAdrenoGmuPlan {
    NativeAdrenoGmuRegion region[NativeAdrenoGmuMaxRegions];
    uint32_t count;              /* CACHE regions in address order, then persist, log, HFI */
    uint32_t cache_bytes;        /* sum of the CACHE regions (PKX110: 0x76000) */
    uint32_t tcm_requests;       /* requests inside ITCM/DTCM: register-loaded, nothing to allocate */
    uint32_t persist_requests;   /* PREALLOC_PERSIST requests, all inside the persistent region */
    uint32_t covered;            /* requests inside an earlier region */
    size_t table_bytes;          /* native4K table pool, a 4 KiB multiple; 0 = no pool here */
};
/* Builds the plan from the PREALLOC requests of one firmware image. Refused (kIOReturnBadArgument): a zero-byte request, a
 * request that leaves its range or wraps, a CACHE request that overlaps an earlier region without being inside it, an
 * uncached request outside the persistent region, a request in no GMU range, more than NativeAdrenoGmuMaxCacheRegions
 * CACHE regions, or a table pool that is not a 4 KiB multiple. */
IOReturn NativeAdrenoGmuPlanRequests(const NativeAdrenoGmuRequest *requests,size_t count,size_t table_bytes,
    NativeAdrenoGmuPlan *plan);
struct NativeAdrenoGmuMemoryLayout {
    uint64_t persist_iova,log_iova,hfi_iova;
    uint64_t tables_iova;         /* 0: the table pool has no IOVA */
    size_t tables_bytes;          /* 0: no pool here */
    uint64_t end_iova;            /* first address after the highest region */
    uint32_t cache_bytes,regions;
};
class NativeAdrenoGmuMemory final {
    NativeAdrenoMemory region_[NativeAdrenoGmuMaxRegions],tables_;
    NativeAdrenoGmuPlan plan_{};
    NativeAdrenoGmuMemoryLayout layout_{};
    uint64_t handles_[NativeAdrenoGmuMaxRegions]{};
    uint32_t scattered_=0;
    bool ready_=false;
    IOReturn releaseAll();
    int indexOf(uint32_t kind) const;
public:
    NativeAdrenoGmuMemory()=default;
    ~NativeAdrenoGmuMemory()=default;
    NativeAdrenoGmuMemory(const NativeAdrenoGmuMemory &)=delete;
    NativeAdrenoGmuMemory &operator=(const NativeAdrenoGmuMemory &)=delete;
    /* Allocates every region of the plan below 2^address_bits (the SMMU output size, ID2.OAS) and the table pool when the plan
     * has one (physically contiguous). A region is tried physically contiguous first and then as scattered pages; scatteredRegions() counts the
     * second kind (each scattered page is one more VM span). kIOReturnBusy when already allocated. */
    IOReturn allocate(const NativeAdrenoGmuPlan &plan,unsigned address_bits=40);
    /* Maps every region into the VM's lower region at its GMU address (the VM must already be attached with a lower arena
     * covering the regions), GMU-side non-cacheable (writeback 0, MAIR index 0), outer shareable, privileged. Handles are
     * retained for unmapFrom. Defined here, so code that never maps (the firmware loader, the boot sequence) does not link
     * the VM. */
    IOReturn mapInto(NativeAdrenoVm *vm)
    {
        if(!ready_ || !vm)return kIOReturnBadArgument;
        for(uint64_t mapped:handles_)if(mapped)return kIOReturnBusy;
        /* The table pool is never mapped: its pages are the translation storage and the VM refuses such an overlap. */
        for(uint32_t i=0;i<plan_.count;++i) {
            const NativeAdrenoGmuRegion &r=plan_.region[i];
            const IOReturn status=vm->map(&region_[i],0,r.iova,r.permissions,0,2,&handles_[i]);
            if(status!=kIOReturnSuccess) {
                for(uint32_t previous=i;previous--;)
                    if(handles_[previous] && vm->unmap(handles_[previous])==kIOReturnSuccess)handles_[previous]=0;
                handles_[i]=0;
                return status;
            }
        }
        return kIOReturnSuccess;
    }
    /* Reverse order unmap; refuses while a mapping has outstanding jobs. */
    IOReturn unmapFrom(NativeAdrenoVm *vm)
    {
        if(!vm)return kIOReturnBadArgument;
        IOReturn status=kIOReturnSuccess;
        for(size_t index=NativeAdrenoGmuMaxRegions;index--;)if(handles_[index]) {
            const IOReturn unmapped=vm->unmap(handles_[index]);
            if(unmapped)status=unmapped;else handles_[index]=0;
        }
        return status;
    }
    /* Only when every object has been released; on any refusal nothing is destroyed and the caller keeps the quarantined
     * objects alive. */
    IOReturn release();
    bool ready() const {return ready_;}
    const NativeAdrenoGmuMemoryLayout &layout() const {return layout_;}
    const NativeAdrenoGmuPlan &plan() const {return plan_;}
    size_t regionCount() const {return ready_?plan_.count:0;}
    uint32_t scatteredRegions() const {return scattered_;}
    /* Region `index` (plan order) and its backing object; null past the end or before allocation. */
    const NativeAdrenoGmuRegion *region(size_t index) const {return index<regionCount()?&plan_.region[index]:nullptr;}
    NativeAdrenoMemory *memory(size_t index) {return index<regionCount()?&region_[index]:nullptr;}
    const NativeAdrenoMemory *memory(size_t index) const {return index<regionCount()?&region_[index]:nullptr;}
    /* VM handle of region `index` while mapped by mapInto, else 0. */
    uint64_t handle(size_t index) const {return index<NativeAdrenoGmuMaxRegions?handles_[index]:0;}
    /* Index of the region holding all of [iova, iova + bytes) (bytes > 0), or -1. */
    int find(uint64_t iova,uint64_t bytes) const;
    /* Write-combined CPU address of GMU address `iova` when [iova, iova + bytes) lies inside one region, else null. */
    void *cpu(uint64_t iova,uint64_t bytes) const;
    /* The fixed regions; null before allocation. */
    NativeAdrenoMemory *persist() {const int i=indexOf(NativeAdrenoGmuRegionPersist);return i<0?nullptr:&region_[i];}
    NativeAdrenoMemory *log() {const int i=indexOf(NativeAdrenoGmuRegionLog);return i<0?nullptr:&region_[i];}
    NativeAdrenoMemory *hfi() {const int i=indexOf(NativeAdrenoGmuRegionHfi);return i<0?nullptr:&region_[i];}
    NativeAdrenoMemory &tables() {return tables_;}
    const NativeAdrenoMemory &tables() const {return tables_;}
    /* Zeroes every region whose kind bit (1u << NativeAdrenoGmuRegionKind) is set, then completes the stores (dsb sy).
     * Allocation already zeroes everything once; the persistent region is never cleared again by the driver. */
    IOReturn clear(uint32_t kinds);
};
/* Former name of the class, kept for the GMU SMMU context (NativeAdrenoGmuContext). */
using NativeAdrenoGmuAllocator=NativeAdrenoGmuMemory;
#endif

#include <IOKit/IOTypes.h>
#include <stddef.h>
#include <stdint.h>

/* MMIO of the GMU block, shared by A830GmuFirmware, A830Gmu and A830Hfi (ARCHITECTURE 2.2: the window set is
 * {Gmu, GmuAo, Rscc, Gpu, CxMisc}, no PDC). Offsets are bytes inside the window:
 *   Gmu    gmu@3d37000 "gmu" (0x68000): GMUCX and GMUAO registers, A830_GMU_REG_BYTE(dword), the TCMs and the GX GDSC
 *          (0x3D68024) lie inside it as well;
 *   GmuAo  "gmu_ao_blk_dec0" 0x3D40000 (0x10000): optional, nothing here needs it (GMUAO is reached through Gmu);
 *   Rscc   GPU node "rscc" 0x3D50000 (0x10000): A830_RSCC_REG_BYTE(dword);
 *   Gpu    kgsl_3d0_reg_memory 0x3D00000 (0x40000): only the CX-side GBIF (0x3C00..) and, under OOB_GPU, GX registers;
 *   CxMisc GPU node "cx_misc" 0x3D9E000 (0x2000): A830_CX_MISC_REG_BYTE(dword).
 * read32/write32 return 0 on success and nonzero for an access outside a bound window (nothing is touched then); the
 * kernel adapter (A830GmuBindMmio) is a 32-bit Device-nGnRE access. barrier completes every earlier write (dsb sy). */
enum A830GmuWindow : unsigned {A830GmuWindowGmu,A830GmuWindowGmuAo,A830GmuWindowRscc,A830GmuWindowGpu,A830GmuWindowCxMisc,
                               A830GmuWindows};
struct A830GmuIo {
    void *cookie;
    int (*read32)(void *cookie,unsigned window,uint32_t offset,uint32_t *value);
    int (*write32)(void *cookie,unsigned window,uint32_t offset,uint32_t value);
    void (*barrier)(void *cookie);
};

/* gen80000_gmu.bin (ARCHITECTURE 4.7.1, KGSL gen8_gmu_parse_fw / gen8_gmu_load_fw): consecutive blocks, each a 16-byte
 * little-endian header {u32 addr, u32 size, u32 type, u32 value} followed by `size` bytes. size 0 marks a metadata block;
 * all of them precede the data blocks. Metadata type 1 (PREALLOC_REQ) and 7 (PREALLOC_PERSIST_REQ) ask for `value` bytes
 * of backing store at GMU address `addr`; other metadata types are counted and ignored. The type/value of a data block are
 * filler (0xEFBEADDE) and ignored. The PKX110 image (88896 bytes, sha256 1ad8175e...) has 11 metadata blocks and 4 data
 * blocks: ITCM 0x0 (0x1EC bytes, boot stub), CACHE 0x4000 (0x15824 bytes, main code), DTCM 0x10007F98 (0x28 bytes of 0),
 * DTCM 0x10007FDC (0x18 bytes, version words), ending at 0x15B40. */
enum : uint32_t {
    A830GmuMaxBlocks=64,
    A830GmuMaxRequests=32,
    A830GmuBlockHeaderBytes=16,
    A830GmuTypePrealloc=NativeAdrenoGmuRequestPrealloc,
    A830GmuTypePreallocPersist=NativeAdrenoGmuRequestPersist,
    /* DTCM addresses of the version words (KGSL gen8_gmu_version_info: DTCM_START + 0xFF8/0xFFA/0xFFC dwords) */
    A830GmuCoreVersionIova=0x10004000+4*0xFF8,A830GmuPwrVersionIova=0x10004000+4*0xFFA,A830GmuHfiVersionIova=0x10004000+4*0xFFC,
};
/* What load() writes. */
enum : unsigned {A830GmuLoadTcm=1u<<0,A830GmuLoadDdr=1u<<1,A830GmuLoadAll=A830GmuLoadTcm|A830GmuLoadDdr};
/* Where a block goes (ARCHITECTURE 4.7.1): ITCM [0,0x4000) and DTCM [0x10004000,0x10008000) through registers, anything
 * else into the region of NativeAdrenoGmuMemory holding it. */
enum A830GmuTarget : uint32_t {A830GmuTargetItcm,A830GmuTargetDtcm,A830GmuTargetDdr};
struct A830GmuBlock {
    uint32_t addr,size,type,value;
    uint32_t offset;           /* byte offset of the block's data in the image */
    uint32_t target;           /* A830GmuTarget of a data block (metadata: A830GmuTargetDdr, unused) */
};
struct A830GmuBlocks {
    const uint8_t *image;      /* the parsed image; must outlive every load() */
    size_t bytes;
    A830GmuBlock block[A830GmuMaxBlocks];
    uint32_t count,metadata,data;                 /* all blocks; the leading metadata ones; the data ones */
    uint32_t ignored_metadata;                    /* metadata blocks of other types */
    NativeAdrenoGmuRequest request[A830GmuMaxRequests];   /* PREALLOC requests, in image order */
    uint32_t requests;
    uint32_t itcm[4];          /* first 4 ITCM words of the image (B4 check): 0x10007F80 0x105 0x145 0x159 on PKX110 */
    uint32_t versions;         /* bit0 core, bit1 pwr, bit2 hfi: present in a DTCM data block */
    uint32_t core,pwr,hfi;     /* version words the image writes: 0x50010019, 0x50000112, 0x20070001 on PKX110 */
    uint32_t end;              /* offset after the last block (= bytes) */
};

/* What load() verified. Only the annibale profile (A830Profile.h) verifies: K/adreno8_gmu.c:470-554 (kernel-sequences 4.5
 * step 4, section 14 row 16) writes each TCM block, completes the stores (dsb sy) and reads every word of the block back,
 * and compares each DDR block with the image after the copy; any difference is fatal there and here. The design profile
 * only checks the first 4 ITCM words afterwards (checkItcm, record only) and leaves this structure zero. */
struct A830GmuLoadCheck {
    uint32_t tcm_words;        /* TCM words read back equal to the image */
    uint32_t ddr_bytes;        /* DDR bytes compared equal to the image */
    bool mismatch;             /* a word differed (load() returned kIOReturnIOError) */
    bool read_failed;          /* a TCM read-back access failed (kIOReturnIOError; read is 0xFFFFFFFF) */
    uint32_t addr;             /* GMU address of the word that differed or could not be read */
    uint32_t read,expect;      /* the word read there and the image's word */
};

/* Parse failures are kIOReturnBadArgument (A830ReasonFirmware): a header or data past the end, metadata after data, a zero
 * byte PREALLOC request, more than A830GmuMaxBlocks blocks or A830GmuMaxRequests requests, a data block outside every GMU
 * range or crossing a range end, a TCM block not 4-byte aligned in address and size, an empty image. Load failures:
 * kIOReturnNotReady (memory not allocated), kIOReturnBadArgument (a DDR block in no region: "falls in no area"; the annibale
 * profile without io.read32 for its TCM read-back), kIOReturnIOError (a TCM register write failed; annibale profile: a TCM
 * read failed or a TCM or DDR word read back differently, see A830GmuLoadCheck). Nothing here sleeps, allocates or logs. */
class A830GmuFirmware final {
public:
    static IOReturn parse(const uint8_t *image,size_t bytes,A830GmuBlocks *out);
    /* The memory plan of the image's PREALLOC requests (NativeAdrenoGmuPlanRequests). */
    static IOReturn plan(const A830GmuBlocks &blocks,size_t table_bytes,NativeAdrenoGmuPlan *out);
    /* Every data block of the kinds asked for: TCM blocks dword by dword through the Gmu window at CM3_ITCM_START /
     * CM3_DTCM_START (0x3D6D000 / 0x3D71000), DDR blocks copied into their region; then one barrier. TCM contents are lost
     * whenever CX loses power, so every GMU start loads again (B4). S4 may load the DDR blocks alone first. The annibale
     * profile verifies every block as it goes (A830GmuLoadCheck); `check` (may be null) gets what was verified. */
    static IOReturn load(const A830GmuBlocks &blocks,A830GmuIo &io,NativeAdrenoGmuMemory &memory,unsigned what=A830GmuLoadAll,
                         A830GmuLoadCheck *check=nullptr);
    /* B4 path check (record only): reads the first 4 ITCM words into `words`; returns kIOReturnSuccess when they equal the
     * image's, kIOReturnNotReady otherwise (or kIOReturnIOError when a read failed). */
    static IOReturn checkItcm(const A830GmuBlocks &blocks,A830GmuIo &io,uint32_t words[4]);
    /* Byte offset in the Gmu window of a TCM address, or ~0u when `addr` is in no TCM. */
    static uint32_t tcmOffset(uint32_t addr);
};
#endif

#include <string.h>
namespace {
uint32_t le32(const uint8_t *p) {return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;}
bool within(uint64_t start,uint64_t end,uint64_t base,uint64_t limit) {return start>=base && end<=limit && start<end;}

/* Where a data block of [start, end) goes; false when it lies in no GMU range or crosses a range end. The DDR ranges are the
 * CACHE range and the uncached kernel range (KGSL gen8_gmu_vma: GMU_CACHE 16K..16M, GMU_NONCACHED_KERNEL 0x60000000 +
 * 512 MiB); whether a region really backs the block is decided when it is loaded. */
bool target(uint64_t start,uint64_t end,uint32_t *out)
{
    if(within(start,end,NativeAdrenoGmuItcmIova,NativeAdrenoGmuItcmIova+NativeAdrenoGmuItcmBytes)) {*out=A830GmuTargetItcm;return true;}
    if(within(start,end,NativeAdrenoGmuDtcmIova,NativeAdrenoGmuDtcmIova+NativeAdrenoGmuDtcmBytes)) {*out=A830GmuTargetDtcm;return true;}
    if(within(start,end,NativeAdrenoGmuCacheIova,NativeAdrenoGmuCacheEnd) ||
        within(start,end,NativeAdrenoGmuUncachedIova,NativeAdrenoGmuUncachedEnd)) {*out=A830GmuTargetDdr;return true;}
    return false;
}

/* The word a TCM data block of the image writes at `addr`. */
bool imageWord(const A830GmuBlocks &b,uint32_t addr,uint32_t *value)
{
    for(uint32_t i=0;i<b.count;++i) {
        const A830GmuBlock &blk=b.block[i];
        if(!blk.size || blk.target==A830GmuTargetDdr)continue;
        if(addr>=blk.addr && uint64_t(addr)+4<=uint64_t(blk.addr)+blk.size) {
            *value=le32(b.image+blk.offset+(addr-blk.addr));
            return true;
        }
    }
    return false;
}

}
IOReturn A830GmuFirmware::parse(const uint8_t *image,size_t bytes,A830GmuBlocks *out)
{
    if(!out)return kIOReturnBadArgument;
    /* Parsed in place: the structure is about 2 KiB, too much for a 16 KiB kernel thread stack. */
    memset(out,0,sizeof *out);
    A830GmuBlocks &parsed=*out;
    auto refuse=[out] {memset(out,0,sizeof *out);return kIOReturnBadArgument;};
    if(!image || bytes<A830GmuBlockHeaderBytes || bytes>UINT32_MAX)return refuse();
    parsed.image=image;parsed.bytes=bytes;
    size_t offset=0;
    while(offset<bytes) {
        if(bytes-offset<A830GmuBlockHeaderBytes || parsed.count==A830GmuMaxBlocks)return refuse();
        const uint8_t *header=image+offset;
        A830GmuBlock blk={le32(header),le32(header+4),le32(header+8),le32(header+12),uint32_t(offset+A830GmuBlockHeaderBytes),
                          A830GmuTargetDdr};
        offset+=A830GmuBlockHeaderBytes;
        if(blk.size>bytes-offset)return refuse();
        if(!blk.size) {
            /* KGSL relies on every metadata block preceding the data; one after data would be silently skipped there. */
            if(parsed.data)return refuse();
            ++parsed.metadata;
            if(blk.type==A830GmuTypePrealloc || blk.type==A830GmuTypePreallocPersist) {
                if(!blk.value || uint64_t(blk.addr)+blk.value>0x100000000ull || parsed.requests==A830GmuMaxRequests)
                    return refuse();
                parsed.request[parsed.requests++]={blk.addr,blk.value,blk.type};
            } else ++parsed.ignored_metadata;
        } else {
            const uint64_t start=blk.addr,end=start+blk.size;
            if(!target(start,end,&blk.target))return refuse();
            if(blk.target!=A830GmuTargetDdr && ((blk.addr|blk.size)&3))return refuse();
            ++parsed.data;
            offset+=blk.size;
        }
        parsed.block[parsed.count++]=blk;
    }
    if(!parsed.data)return refuse();
    parsed.end=uint32_t(offset);
    for(uint32_t i=0;i<4;++i)(void)imageWord(parsed,NativeAdrenoGmuItcmIova+4*i,&parsed.itcm[i]);
    if(imageWord(parsed,A830GmuCoreVersionIova,&parsed.core))parsed.versions|=1u<<0;
    if(imageWord(parsed,A830GmuPwrVersionIova,&parsed.pwr))parsed.versions|=1u<<1;
    if(imageWord(parsed,A830GmuHfiVersionIova,&parsed.hfi))parsed.versions|=1u<<2;
    return kIOReturnSuccess;
}


namespace {
enum : uint32_t {PageMask=NativeAdrenoGmuPageBytes-1};
enum : unsigned {PermissionsCache=15u,PermissionsData=11u};
uint64_t pageDown(uint64_t value) {return value&~uint64_t(PageMask);}
uint64_t pageUp(uint64_t value) {return (value+PageMask)&~uint64_t(PageMask);}
NativeAdrenoGmuRegion fixedRegion(uint32_t iova,uint32_t bytes,uint32_t kind)
{
    return {iova,bytes,kind,PermissionsData};
}

}
IOReturn NativeAdrenoGmuPlanRequests(const NativeAdrenoGmuRequest *requests,size_t count,size_t table_bytes,
    NativeAdrenoGmuPlan *plan)
{
    if(!plan)return kIOReturnBadArgument;
    *plan={};
    if((count && !requests) || (table_bytes&PageMask))return kIOReturnBadArgument;
    NativeAdrenoGmuPlan built{};
    NativeAdrenoGmuRegion cache[NativeAdrenoGmuMaxCacheRegions]{};
    uint32_t caches=0;
    for(size_t i=0;i<count;++i) {
        const NativeAdrenoGmuRequest &request=requests[i];
        if(!request.bytes || (request.type!=NativeAdrenoGmuRequestPrealloc && request.type!=NativeAdrenoGmuRequestPersist))
            return kIOReturnBadArgument;
        const uint64_t start=request.iova,end=start+request.bytes;
        /* TCM requests: the TCMs are written through CM3_ITCM_START/CM3_DTCM_START, nothing to allocate (KGSL
         * gen8_gmu_process_prealloc returns early for GMU_ITCM/GMU_DTCM). */
        if(within(start,end,NativeAdrenoGmuItcmIova,NativeAdrenoGmuItcmIova+NativeAdrenoGmuItcmBytes) ||
            within(start,end,NativeAdrenoGmuDtcmIova,NativeAdrenoGmuDtcmIova+NativeAdrenoGmuDtcmBytes)) {
            ++built.tcm_requests;
            continue;
        }
        if(within(start,end,NativeAdrenoGmuCacheIova,NativeAdrenoGmuCacheEnd)) {
            const uint64_t low=pageDown(start),high=pageUp(end);
            if(low<NativeAdrenoGmuCacheIova || high>NativeAdrenoGmuCacheEnd)return kIOReturnBadArgument;
            bool covered=false;
            for(uint32_t c=0;c<caches;++c) {
                const uint64_t base=cache[c].iova,limit=base+cache[c].bytes;
                if(low>=base && high<=limit) {covered=true;break;}
                if(low<limit && high>base)return kIOReturnBadArgument;   /* partial overlap: no single region holds it */
            }
            if(covered) {++built.covered;continue;}
            if(caches==NativeAdrenoGmuMaxCacheRegions)return kIOReturnBadArgument;
            cache[caches++]={uint32_t(low),uint32_t(high-low),NativeAdrenoGmuRegionCache,PermissionsCache};
            continue;
        }
        /* Uncached kernel space: the fixed layout keeps 0x60000000-0x60004000 for persistent requests (two 4 KiB blocks on
         * PKX110); the log and the HFI follow at fixed addresses, so a request anywhere else cannot be backed. */
        if(within(start,end,NativeAdrenoGmuPersistIova,NativeAdrenoGmuPersistIova+NativeAdrenoGmuPersistBytes)) {
            if(request.type==NativeAdrenoGmuRequestPersist)++built.persist_requests;else ++built.covered;
            continue;
        }
        return kIOReturnBadArgument;
    }
    /* Address order: insertion sort of at most 13 entries. */
    for(uint32_t i=1;i<caches;++i)
        for(uint32_t j=i;j && cache[j-1].iova>cache[j].iova;--j) {
            const NativeAdrenoGmuRegion swap=cache[j-1];cache[j-1]=cache[j];cache[j]=swap;
        }
    for(uint32_t i=0;i<caches;++i) {
        built.region[built.count++]=cache[i];
        built.cache_bytes+=cache[i].bytes;
    }
    built.region[built.count++]=fixedRegion(NativeAdrenoGmuPersistIova,NativeAdrenoGmuPersistBytes,NativeAdrenoGmuRegionPersist);
    built.region[built.count++]=fixedRegion(NativeAdrenoGmuLogIova,NativeAdrenoGmuLogBytes,NativeAdrenoGmuRegionLog);
    built.region[built.count++]=fixedRegion(NativeAdrenoGmuHfiIova,NativeAdrenoGmuHfiBytes,NativeAdrenoGmuRegionHfi);
    built.table_bytes=table_bytes;
    *plan=built;
    return kIOReturnSuccess;
}


/* Input: references/UniXNU-Adreno830/A830Zap.h */
/* SPDX-License-Identifier: MIT */
#ifndef A830_ZAP_H
#define A830_ZAP_H
#include <IOKit/IOTypes.h>
#include <stddef.h>
#include <stdint.h>
/* Input: references/UniXNU-Adreno830/platform/sm8750/Sm8750Scm.h */
/* SPDX-License-Identifier: MIT */
#ifndef SM8750_SCM_H
#define SM8750_SCM_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Qualcomm secure channel manager (SCM) calls made by XNU at EL1, as Linux
 * drivers/firmware/qcom/qcom_scm-smc.c and qcom_scm.c make them (SMCCC, SMC64, SiP owner):
 *   x0 = function id, x1 = arginfo, x2..x5 = arguments; SMC #0; x0 = status, x1..x3 = results.
 *
 *  - INTERRUPTED (x0 = 1): reissue with x0 = 1, x1..x5 and x7 unchanged and x6 as returned
 *    (ARM_SMCCC_QUIRK_QCOM_A6 carries the session in x6).
 *  - WAITQ_SLEEP (x0 = 2, yielding calls): x1 = wait-queue context, x2 = call context. Wait until the
 *    TZ wait-queue interrupt (SPI 962 / INTID 994, edge) reports that context through the fast call
 *    GET_WQ_CTX, then continue with WAITQ_RESUME(call context). Without the interrupt, GET_WQ_CTX is
 *    polled every millisecond; with it, polling also starts once a wait has gone Sm8750ScmWaitqIrqGraceUs
 *    without our wake (an attached interrupt that is never delivered must not turn every wait into a
 *    timeout).
 *  - EBUSY (x0 = -12): release the lock, sleep 30 ms, reissue the request; at most 20 times.
 *  - Any other non-zero x0 is the request's error; x1 is the result of calls that return one (PAS).
 *    As in Linux, INTERRUPTED/WAITQ_SLEEP/EBUSY are compared as 64-bit values, but the final error code
 *    is the low 32 bits of x0 (qcom_scm_remap_error takes an int) and a PAS result is the low 32 bits
 *    of x1 (the PAS helpers return res.result[0] as an int).
 *
 * Yielding (standard) calls are serialised by the caller's lock and may sleep; interrupts stay enabled.
 * Fast calls take no lock and never sleep (usable from the interrupt handler). Every yielding request is
 * bounded by budget_us (default 1 s) and 10000 SMC instructions. The SMC instruction itself is an
 * injectable function, so the host tests drive every sequence; Sm8750ScmSmcInstruction is the real one. */

/* Function ids: ARM_SMCCC_CALL_VAL(type, SMC_64, OWNER_SIP, svc << 8 | cmd). */
#define SM8750_SCM_FID(fast, svc, cmd) \
    ((uint32_t)(((fast) ? 0x80000000u : 0u) | 0x40000000u | 0x02000000u | (((svc) & 0xffu) << 8) | ((cmd) & 0xffu)))
/* QCOM_SCM_ARGS: argument count in [3:0], the type of argument i in bits [5 + 2i : 4 + 2i]. */
#define SM8750_SCM_ARGS(count, t0, t1, t2, t3) \
    ((uint32_t)(((count) & 0xfu) | ((t0) & 3u) << 4 | ((t1) & 3u) << 6 | ((t2) & 3u) << 8 | ((t3) & 3u) << 10))

enum {
    Sm8750ScmVal = 0, Sm8750ScmRo = 1, Sm8750ScmRw = 2, Sm8750ScmBufVal = 3,       /* argument types */
    Sm8750ScmSvcBoot = 0x01, Sm8750ScmSvcPil = 0x02, Sm8750ScmSvcInfo = 0x06, Sm8750ScmSvcMp = 0x0c,
    Sm8750ScmSvcWaitq = 0x24, Sm8750ScmSvcGpu = 0x28,
    Sm8750ScmBootSetRemoteStateCmd = 0x0a,
    Sm8750ScmPasInitImageCmd = 0x01, Sm8750ScmPasMemSetupCmd = 0x02, Sm8750ScmPasAuthAndResetCmd = 0x05,
    Sm8750ScmPasIsSupportedCmd = 0x07, Sm8750ScmIsCallAvailCmd = 0x01, Sm8750ScmCpSmmuApertureCmd = 0x1b,
    Sm8750ScmWaitqResumeCmd = 0x02, Sm8750ScmWaitqGetWqCtxCmd = 0x03, Sm8750ScmWaitqGetInfoCmd = 0x04,
    Sm8750ScmGpuInitRegsCmd = 0x01,
    Sm8750ScmGpuPasId = 13,                                   /* GPU_PAS_ID (the ZAP shader) */
    Sm8750ScmZapShaderResume = 0,                             /* SCM_GPU_ZAP_SHADER_RESUME: SET_REMOTE_STATE state */
    /* gpu_req bits of GPU_INIT_REGS (include/linux/firmware/qcom/qcom_scm.h) */
    Sm8750ScmGpuAlwaysEn = 1u << 0, Sm8750ScmGpuBclEn = 1u << 1, Sm8750ScmGpuClxEn = 1u << 2,
    Sm8750ScmGpuTsenseEn = 1u << 3,
};
#define SM8750_SCM_GPU_INIT_REGS SM8750_SCM_FID(0, Sm8750ScmSvcGpu, Sm8750ScmGpuInitRegsCmd)          /* 0x42002801 */
#define SM8750_SCM_IS_CALL_AVAIL SM8750_SCM_FID(0, Sm8750ScmSvcInfo, Sm8750ScmIsCallAvailCmd)         /* 0x42000601 */
#define SM8750_SCM_CP_SMMU_APERTURE SM8750_SCM_FID(0, Sm8750ScmSvcMp, Sm8750ScmCpSmmuApertureCmd)     /* 0x42000c1b */
#define SM8750_SCM_PAS_INIT_IMAGE SM8750_SCM_FID(0, Sm8750ScmSvcPil, Sm8750ScmPasInitImageCmd)        /* 0x42000201 */
#define SM8750_SCM_PAS_MEM_SETUP SM8750_SCM_FID(0, Sm8750ScmSvcPil, Sm8750ScmPasMemSetupCmd)          /* 0x42000202 */
#define SM8750_SCM_PAS_AUTH_AND_RESET SM8750_SCM_FID(0, Sm8750ScmSvcPil, Sm8750ScmPasAuthAndResetCmd) /* 0x42000205 */
#define SM8750_SCM_PAS_IS_SUPPORTED SM8750_SCM_FID(0, Sm8750ScmSvcPil, Sm8750ScmPasIsSupportedCmd)    /* 0x42000207 */
#define SM8750_SCM_SET_REMOTE_STATE SM8750_SCM_FID(0, Sm8750ScmSvcBoot, Sm8750ScmBootSetRemoteStateCmd) /* 0x4200010a */
#define SM8750_SCM_WAITQ_RESUME SM8750_SCM_FID(0, Sm8750ScmSvcWaitq, Sm8750ScmWaitqResumeCmd)         /* 0x42002402 */
#define SM8750_SCM_WAITQ_GET_WQ_CTX SM8750_SCM_FID(1, Sm8750ScmSvcWaitq, Sm8750ScmWaitqGetWqCtxCmd)   /* 0xc2002403 */
#define SM8750_SCM_WAITQ_GET_INFO SM8750_SCM_FID(1, Sm8750ScmSvcWaitq, Sm8750ScmWaitqGetInfoCmd)      /* 0xc2002404 */

/* x0 values of the secure world (drivers/firmware/qcom/qcom_scm.h). */
enum {
    Sm8750ScmX0Ok = 0,
    Sm8750ScmX0Interrupted = 1,
    Sm8750ScmX0WaitqSleep = 2,
    Sm8750ScmX0Error = -1,
    Sm8750ScmX0InvalidArg = -2,
    Sm8750ScmX0InvalidAddr = -3,
    Sm8750ScmX0NotSupported = -4,
    Sm8750ScmX0NoMemory = -5,
    Sm8750ScmX0Busy = -12,
};
/* GET_WQ_CTX flags (QCOM_SMC_WAITQ_FLAG_WAKE_ONE / _WAKE_ALL). */
enum { Sm8750ScmWakeOne = 1u << 0, Sm8750ScmWakeAll = 1u << 1 };

enum {
    Sm8750ScmDefaultBudgetUs = 1000000,     /* per yielding request, EBUSY sleeps included */
    Sm8750ScmBusyRetries = 20,
    Sm8750ScmBusySleepUs = 30000,
    Sm8750ScmWaitqPollUs = 1000,
    Sm8750ScmWaitqIrqGraceUs = 10000,       /* interrupt mode: poll GET_WQ_CTX too once a wait is this old */
    Sm8750ScmMaxCalls = 10000,              /* SMC instructions per request */
    Sm8750ScmFastMaxCalls = 64,             /* fast calls: INTERRUPTED resumes are not expected */
    Sm8750ScmWaitqContexts = 16,            /* DT qcom,max-queues = 2 on PKX110 */
    Sm8750ScmIrqMaxContexts = 16,           /* GET_WQ_CTX rounds per interrupt (more_pending) */
    Sm8750ScmHistoryDepth = 8,
};

typedef struct {
    void *cookie;
    /* One SMC: regs[0..7] hold x0..x7 on entry and on return. Nonzero only if the call could not be issued
     * at all (host models); the kernel passes Sm8750ScmSmcInstruction. */
    int (*smc)(void *cookie, uint64_t regs[8]);
    uint64_t (*now_us)(void *cookie);                       /* monotonic */
    void (*sleep_us)(void *cookie, uint32_t microseconds);  /* blocks; WAITQ polling calls it with the lock held */
    /* Optional mutex around yielding calls (NULL: the caller serialises all SCM use). The holder may sleep
     * (WAITQ). */
    void (*lock)(void *cookie);
    void (*unlock)(void *cookie);
    /* Optional, needed once the wait-queue interrupt is attached: block until wake(event) or timeout
     * (assert_wait_timeout + thread_block / thread_wakeup). A lost wakeup only costs one timeout slice. */
    void (*wait)(void *cookie, const void *event, uint32_t timeout_us);
    void (*wake)(void *cookie, const void *event);
} Sm8750ScmOps;

typedef enum {
    Sm8750ScmOk,
    Sm8750ScmArgument,        /* bad parameters, missing ops, wrong call type for the entry point */
    Sm8750ScmIoError,         /* the smc op refused (host models only) */
    Sm8750ScmError,           /* the secure world returned an error in x0 (see x0) */
    Sm8750ScmBusy,            /* still EBUSY after the retries or the budget */
    Sm8750ScmTimeout,         /* budget or call limit reached while INTERRUPTED or in WAITQ */
    Sm8750ScmResultError,     /* x0 == 0 but the call's result in x1 is not (PAS) */
    Sm8750ScmWaitqError,      /* WAITQ_SLEEP with a bad context, or WAITQ_SLEEP from a fast call */
} Sm8750ScmStatus;

/* Outcome of one request; kept for the status block (x0/x1/calls/wq of the S2 and S7 rows). */
typedef struct {
    uint32_t fid, arginfo;
    uint64_t args[4];
    int64_t x0;                 /* final status from the secure world */
    uint64_t x1, x2, x3;        /* final results */
    uint32_t calls;             /* SMC instructions: resumes, WAITQ resumes and GET_WQ_CTX polls included */
    uint32_t interrupted;       /* INTERRUPTED continuations */
    uint32_t waitq;             /* WAITQ_SLEEP returns */
    uint32_t busy;              /* EBUSY retries (sleeps) */
    uint32_t wq_ctx, call_ctx;  /* the last WAITQ_SLEEP's contexts */
    uint32_t elapsed_us;
    int32_t status;             /* Sm8750ScmStatus */
} Sm8750SmcResult;

/* Probe bits (Sm8750ScmProbeGpu). */
enum {
    Sm8750ScmHasGpuInitRegs = 1u << 0,      /* 0x2801 */
    Sm8750ScmHasCpAperture = 1u << 1,       /* 0x0c1b */
    Sm8750ScmHasPasIsSupported = 1u << 2,   /* 0x0207 */
    Sm8750ScmProbed = 1u << 8,              /* every probe got an answer (x0 == 0) */
};

typedef struct {
    const Sm8750ScmOps *ops;
    uint32_t budget_us;                     /* per yielding request; 0 = Sm8750ScmDefaultBudgetUs */
    uint32_t irq_attached;                  /* Sm8750ScmSetIrqAttached */
    /* Wait-queue bookkeeping, updated with atomics by the interrupt handler or by GET_WQ_CTX polls. */
    uint32_t wakes[Sm8750ScmWaitqContexts];  /* wakes reported per wait-queue context */
    uint32_t irqs;                           /* wait-queue interrupts taken */
    uint32_t wq_errors, wq_bad_flags, wq_bad_ctx;
    int64_t wq_last_x0;                      /* last failing GET_WQ_CTX status */
    /* Written with the lock held. polls: GET_WQ_CTX polls of waiting threads; irq_fallbacks: interrupt-mode
     * waits that reached Sm8750ScmWaitqIrqGraceUs and polled as well (994 did not wake them in time: either
     * a long wait or an interrupt that is not delivered; irqs tells which). */
    uint32_t requests, smcs, polls, irq_fallbacks;
    uint32_t available;                     /* Sm8750ScmHas* | Sm8750ScmProbed from the last Sm8750ScmProbeGpu */
    Sm8750SmcResult last;
    Sm8750SmcResult history[Sm8750ScmHistoryDepth];
    uint32_t history_count;                 /* entries ever recorded; history[(n - 1) % depth] is the latest */
} Sm8750Scm;

void Sm8750ScmInit(Sm8750Scm *scm, const Sm8750ScmOps *ops);
/* Call once armcpu_spi_attach(994, edge, Sm8750ScmWaitqIrq, scm, ...) succeeded. */
void Sm8750ScmSetIrqAttached(Sm8750Scm *scm, int attached);

/* A yielding (standard) call: fid bit 31 clear, at most 4 arguments. Ok means x0 == 0; out may be NULL.
 * Busy: x0[31:0] is EBUSY after the retries; Error: any other nonzero x0. */
Sm8750ScmStatus Sm8750ScmCall(Sm8750Scm *scm, uint32_t fid, uint32_t arginfo, const uint64_t args[4],
                              Sm8750SmcResult *out);
/* A fast (atomic) call: fid bit 31 set. No lock, no sleep, not recorded in the history. */
Sm8750ScmStatus Sm8750ScmFastCall(Sm8750Scm *scm, uint32_t fid, uint32_t arginfo, const uint64_t args[4],
                                  Sm8750SmcResult *out);

/* INFO_IS_CALL_AVAIL(svc, cmd): *available = x0 == 0 && x1 != 0. */
Sm8750ScmStatus Sm8750ScmIsAvailable(Sm8750Scm *scm, uint32_t svc, uint32_t cmd, int *available, Sm8750SmcResult *out);
/* Probes GPU_INIT_REGS, CP_SMMU_APERTURE_ID and PAS_IS_SUPPORTED; *mask = Sm8750ScmHas* | Sm8750ScmProbed. */
Sm8750ScmStatus Sm8750ScmProbeGpu(Sm8750Scm *scm, uint32_t *mask);
/* WAITQ_GET_INFO (fast): queue count (x1[7:0]) and the wait-queue interrupt as a GIC INTID (x2[15:0]). */
Sm8750ScmStatus Sm8750ScmWaitqInfo(Sm8750Scm *scm, uint32_t *queues, uint32_t *intid, Sm8750SmcResult *out);

/* GPU_INIT_REGS(gpu_req), PKX110: ALWAYS_EN | TSENSE_EN. Ok for x0 == 0 and, as KGSL
 * gen8_scm_gpu_init_cx_regs does, for x0[31:0] == -4 (-EOPNOTSUPP after qcom_scm_remap_error); x1 is not
 * looked at. */
Sm8750ScmStatus Sm8750ScmGpuInitRegs(Sm8750Scm *scm, uint32_t gpu_req, Sm8750SmcResult *out);
/* CP_SMMU_APERTURE_ID for a context bank (qcom_scm_set_gpu_smmu_aperture): Ok for x0 == 0. */
Sm8750ScmStatus Sm8750ScmSetGpuSmmuAperture(Sm8750Scm *scm, uint32_t context_bank, Sm8750SmcResult *out);
/* PAS_IS_SUPPORTED(pas_id): *supported = x0 == 0 && x1 != 0. */
Sm8750ScmStatus Sm8750ScmPasIsSupported(Sm8750Scm *scm, uint32_t pas_id, int *supported, Sm8750SmcResult *out);
/* Peripheral authentication service as the ZAP loader (pas_id 13) needs it: metadata (4 KiB aligned,
 * physically contiguous), the relocatable region (0x9B09A000, 0x1000), authenticate and reset.
 * Ok only for x0 == 0 && x1[31:0] == 0 (Linux "ret ? : res.result[0]", returned as an int). */
Sm8750ScmStatus Sm8750ScmPasInitImage(Sm8750Scm *scm, uint32_t pas_id, uint64_t metadata_phys, Sm8750SmcResult *out);
Sm8750ScmStatus Sm8750ScmPasMemSetup(Sm8750Scm *scm, uint32_t pas_id, uint64_t phys, uint64_t bytes,
                                     Sm8750SmcResult *out);
Sm8750ScmStatus Sm8750ScmPasAuthAndReset(Sm8750Scm *scm, uint32_t pas_id, Sm8750SmcResult *out);
/* qcom_scm_set_remote_state(state, pas_id): BOOT_SET_REMOTE_STATE, ARGS(2) = {state, pas_id}; Ok only for x0 == 0 &&
 * x1[31:0] == 0 (Linux "ret ? : res.result[0]"). State Sm8750ScmZapShaderResume (0) re-initialises an already
 * authenticated ZAP shader (Linux a5xx_zap_shader_resume); the A830 driver uses it only to resume the ZAP after a
 * power collapse that lost its state (ARCHITECTURE 4.17 P1), never for the first load. */
Sm8750ScmStatus Sm8750ScmPasSetRemoteState(Sm8750Scm *scm, uint32_t state, uint32_t pas_id, Sm8750SmcResult *out);

/* The wait-queue interrupt handler (context = the Sm8750Scm). Primary interrupt context: GET_WQ_CTX fast
 * calls until no wake is pending, then one wake(). Edge-triggered, nothing to clear. */
void Sm8750ScmWaitqIrq(void *context);

#if defined(__aarch64__)
/* SMC #0 with x0..x7 in and out; x8..x17 clobbered (SMCCC). */
int Sm8750ScmSmcInstruction(void *cookie, uint64_t regs[8]);
#endif

#ifdef __cplusplus
}
#endif
#endif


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

namespace {
enum : uint32_t {ElfHeaderBytes=52,ProgramHeaderBytes=32,SectionHeaderBytes=40,PtLoad=1};

uint16_t rd16(const uint8_t *p) {return uint16_t(p[0]|p[1]<<8);}
uint32_t rd32(const uint8_t *p) {return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;}

struct ProgramHeader {uint32_t type,offset,vaddr,paddr,filesz,memsz,flags,align;};
ProgramHeader programHeader(const uint8_t *image,uint32_t phoff,uint32_t index)
{
    const uint8_t *p=image+phoff+size_t(index)*ProgramHeaderBytes;
    return {rd32(p),rd32(p+4),rd32(p+8),rd32(p+12),rd32(p+16),rd32(p+20),rd32(p+24),rd32(p+28)};
}

/* mdt_phdr_loadable */
bool loadable(const ProgramHeader &ph) {return ph.type==PtLoad && (ph.flags&A830ZapMdtTypeMask)!=A830ZapMdtTypeHash && ph.memsz;}

IOReturn refuse(A830ZapImage *out,A830ZapError error) {out->error=error;return kIOReturnBadArgument;}

uint64_t roundPage(uint64_t value) {return (value+A830ZapPageBytes-1)&~uint64_t(A830ZapPageBytes-1);}

/* Where the span of the image starts inside the region: relocatable images are moved to the region's start
 * (qcom_mdt_load_no_init: mem_reloc = lowest address), others keep their addresses (mem_reloc = the region). */
bool spanInRegion(const A830ZapImage &image,uint64_t region,uint64_t bytes,uint64_t *first,uint64_t *end)
{
    const uint64_t base=image.relocatable?image.min_paddr:region;
    if(image.min_paddr<base || image.max_paddr<image.min_paddr)return false;
    *first=image.min_paddr-base;
    *end=*first+(image.max_paddr-image.min_paddr);
    return *end<=bytes && *first<*end;
}

}
IOReturn A830Zap::parseMdt(const uint8_t *image,size_t length,A830ZapImage *out)
{
    if(!out)return kIOReturnBadArgument;
    *out={};
    out->bytes=image;out->length=length;
    if(!image)return refuse(out,A830ZapErrorShort);
    /* mdt_header_valid: an ELF32 header, 32-byte program headers inside the file, section headers (if any) inside it. */
    if(length<ElfHeaderBytes)return refuse(out,A830ZapErrorShort);
    if(image[0]!=0x7f || image[1]!='E' || image[2]!='L' || image[3]!='F' || image[4]!=1 /* ELFCLASS32 */ ||
       image[5]!=1 /* ELFDATA2LSB */ || image[6]!=1 /* EV_CURRENT */)return refuse(out,A830ZapErrorIdent);
    const uint32_t phoff=rd32(image+28),shoff=rd32(image+32);
    const uint32_t phentsize=rd16(image+42),phnum=rd16(image+44),shentsize=rd16(image+46),shnum=rd16(image+48);
    out->entry=rd32(image+24);out->phnum=phnum;
    if(phentsize!=ProgramHeaderBytes || phnum>A830ZapMaxProgramHeaders ||
       uint64_t(phoff)+uint64_t(phnum)*ProgramHeaderBytes>length)return refuse(out,A830ZapErrorHeaders);
    if((shentsize || shnum) &&
       (shentsize!=SectionHeaderBytes || uint64_t(shoff)+uint64_t(shnum)*SectionHeaderBytes>length))
        return refuse(out,A830ZapErrorHeaders);
    /* qcom_mdt_read_metadata: at least two headers, the first not PT_LOAD, the first hash-type header after it. */
    if(phnum<2 || programHeader(image,phoff,0).type==PtLoad)return refuse(out,A830ZapErrorFirstHeader);
    uint32_t hash=0;
    for(uint32_t i=1;i<phnum && !hash;++i)
        if((programHeader(image,phoff,i).flags&A830ZapMdtTypeMask)==A830ZapMdtTypeHash)hash=i;
    if(!hash)return refuse(out,A830ZapErrorHash);
    const ProgramHeader first=programHeader(image,phoff,0),hashHeader=programHeader(image,phoff,hash);
    out->header_bytes=first.filesz;
    out->hash_index=hash;out->hash_bytes=hashHeader.filesz;
    if(out->header_bytes>length)return refuse(out,A830ZapErrorMetadata);
    /* The hash follows the header part directly in a split image (header + hash is the whole file); otherwise it is
     * its own segment inside the file. A hash segment beyond the file (a split .bNN file) is not supported. */
    if(uint64_t(out->header_bytes)+out->hash_bytes==length)out->hash_offset=out->header_bytes;
    else if(uint64_t(hashHeader.offset)+out->hash_bytes<=length)out->hash_offset=hashHeader.offset;
    else return refuse(out,A830ZapErrorMetadata);
    const uint64_t metadata=uint64_t(out->header_bytes)+out->hash_bytes;
    if(metadata>A830ZapMetadataMax)return refuse(out,A830ZapErrorMetadata);
    out->metadata_bytes=uint32_t(metadata);
    /* qcom_mdt_get_size / __qcom_mdt_pas_init over the loadable segments; ARCHITECTURE 4.11 wants exactly one. */
    uint64_t low=UINT64_MAX,high=0;
    for(uint32_t i=0;i<phnum;++i) {
        const ProgramHeader ph=programHeader(image,phoff,i);
        if(!loadable(ph))continue;
        if(!out->loads)out->load={i,ph.offset,ph.paddr,ph.filesz,ph.memsz,ph.flags};
        ++out->loads;
        if(ph.flags&A830ZapMdtRelocatable)out->relocatable=true;
        if(ph.paddr<low)low=ph.paddr;
        const uint64_t end=roundPage(uint64_t(ph.paddr)+ph.memsz);
        if(end>high)high=end;
    }
    if(out->loads!=1)return refuse(out,A830ZapErrorLoad);
    const A830ZapSegment &load=out->load;
    if(load.filesz>load.memsz || (load.filesz && uint64_t(load.offset)+load.filesz>length))
        return refuse(out,A830ZapErrorSegment);
    if(low&(A830ZapPageBytes-1))return refuse(out,A830ZapErrorAlignment);
    out->min_paddr=low;out->max_paddr=high;
    if(high-low>A830ZapRegionBytes)return refuse(out,A830ZapErrorSpan);   /* no region of this SoC is larger */
    out->span=uint32_t(high-low);
    return kIOReturnSuccess;
}

IOReturn A830Zap::buildMetadata(const A830ZapImage &image,uint8_t *out,size_t capacity,size_t *bytes)
{
    if(bytes)*bytes=0;
    if(!out || !image.bytes || image.error || !image.metadata_bytes || image.metadata_bytes>capacity ||
       uint64_t(image.header_bytes)+image.hash_bytes!=image.metadata_bytes ||
       image.header_bytes>image.length || uint64_t(image.hash_offset)+image.hash_bytes>image.length)
        return kIOReturnBadArgument;
    memcpy(out,image.bytes,image.header_bytes);
    memcpy(out+image.header_bytes,image.bytes+image.hash_offset,image.hash_bytes);
    memset(out+image.metadata_bytes,0,capacity-image.metadata_bytes);
    if(bytes)*bytes=image.metadata_bytes;
    return kIOReturnSuccess;
}

IOReturn A830Zap::loadSegments(const A830ZapImage &image,volatile uint8_t *region,uint64_t region_phys,uint64_t region_bytes)
{
    uint64_t first=0,end=0;
    if(!region || !image.bytes || image.error || image.loads!=1 || !spanInRegion(image,region_phys,region_bytes,&first,&end))
        return kIOReturnBadArgument;
    const A830ZapSegment &load=image.load;
    const uint64_t base=image.relocatable?image.min_paddr:region_phys;
    const uint64_t at=load.paddr-base;
    if(load.paddr<base || at+load.memsz>region_bytes || load.filesz>load.memsz ||
       uint64_t(load.offset)+load.filesz>image.length)return kIOReturnBadArgument;
    /* The whole span is written: zeros first ("the rest zero-filled", ARCHITECTURE 4.11 step 5; qcom_mdt_load_no_init
     * zeroes p_memsz - p_filesz), then the file bytes. Byte stores: the mapping may be write-combined or Device. */
    for(uint64_t i=first;i<end;++i)region[i]=0;
    for(uint64_t i=0;i<load.filesz;++i)region[at+i]=image.bytes[load.offset+i];
    return kIOReturnSuccess;
}


/* Input: references/UniXNU-Adreno830/A830Regs.h */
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

/* Input: references/UniXNU-Adreno830/A830Cp.h */
/* SPDX-License-Identifier: MIT */
#ifndef A830_CP_H
#define A830_CP_H
#include <IOKit/IOTypes.h>
#include <stddef.h>
#include <stdint.h>
/* Input: references/UniXNU-Adreno830/NativeAdrenoRing.h */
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
 * Returns kIOReturnSuccess only when observed is at least fence, kIOReturnTimeout when not yet (also when the sleep was
 * interrupted), or any other error for a lost device. Ring callers independently verify observed before retiring work.
 * Called without any ring lock held.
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

IOReturn A830Cp::stageMicrocode(const uint8_t *fw,uint64_t fw_bytes,void *dst,size_t dst_bytes,size_t *copied)
{
    if(copied)*copied=0;
    if(!fw || !dst || fw_bytes<=A830_FW_HEADER_BYTES || fw_bytes-A830_FW_HEADER_BYTES>dst_bytes || (fw_bytes&3))
        return kIOReturnBadArgument;
    const size_t image=size_t(fw_bytes-A830_FW_HEADER_BYTES);
    memcpy(dst,fw+A830_FW_HEADER_BYTES,image);
    memset(static_cast<uint8_t *>(dst)+image,0,dst_bytes-image);
    if(copied)*copied=image;
    return kIOReturnSuccess;
}

/* SPDX-License-Identifier: MIT */
/* Already included: A830Cp.h */
/* Input: references/UniXNU-Adreno830/A830HwInit.h */
/* SPDX-License-Identifier: MIT */
/* Generated by scripts/derive-a830-hwinit.py --variant kgsl; do not edit. Regenerate, then check with --check.
 *
 * Gen8 (A830, gen8_0_0/gen8_0_1) hardware-init tables (ARCHITECTURE 2.2, 4.8, 4.11, 4.17). Values are the numeric facts
 * of the pinned sources below, cross-checked between KGSL and Linux by the generator; register offsets are GPU-space
 * dwords as in A830Regs.h. Pipe masks: bit p = A8XX_PIPE_* (0 NONE, 1 BR, 2 BV, 3 LPAC, 4 AQE0, 5 AQE1, 6 DDE_BR, 7 DDE_BV).
 * Sources (sha256):
 *   kgsl_gpulist   7faff3fd1afc101dd1db984a9ca632ce884e8406fa856d4f60632e281077f3f6
 *   kgsl_gen8      3379f615fd4f350cf22ef60920891df3b7f479044947f3a714e26d22c8e2b56e
 *   kgsl_regs      e85cb422ed221896433afcd6d931fd129f4c8e2edb730d15dfc1fc71c9aa51e2
 *   linux_catalog  a53ef7a20e0c0c9e765a78b9510efa2039671607b5dde7bbfc82f4521aa74afb
 *   linux_gpu      939e265b9cfb7bbf6afb821947d79c901c324ffb949f55ac5f2f2204aee09ff4
 *   mesa_regs      c87695cc36052a4a5fbdbbc5917c6492e199602acf2d45e70f19da0318312ffd
 * Differences between the two drivers (pinned in the generator; the tables below use the selected variant / KGSL):
 *   UCHE_CACHE_WAYS (0x00e04): KGSL 0x00080000, Linux absent
 *   RB_CCU_DBG_ECO_CNTL (0x08e06): KGSL absent, Linux 0x00002200
 *   TPL1_DBG_ECO_CNTL (0x0b600): KGSL 0x10100000, Linux 0x10000000
 *   TPL1_DBG_ECO_CNTL1 (0x0b602): KGSL 0x00000724, Linux 0x04000724
 *   AO HWCG GMUAO_CGC_MODE_CNTL: KGSL 0x00020000 (used), Linux 0x00000000
 *   AO HWCG GMUAO_CGC_DELAY_CNTL: KGSL 0x00010111 (used), Linux 0x00110111
 *   AO HWCG GMUAO_CGC_HYST_CNTL: KGSL 0x00005555 (used), Linux 0x00055555
 *   pwrup list: Linux only UCHE_CCHE_WRITE_THRU_BASE, UCHE_CCHE_WRITE_THRU_BASE_HI, UCHE_CCHE_TRAP_BASE,
 *     UCHE_CCHE_TRAP_BASE_HI, TPL1_DBG_ECO_CNTL, TPL1_DBG_ECO_CNTL1, TPL1_NC_MODE_CNTL, TPL1_BICUBIC_WEIGHTS_TABLE[0],
 *     TPL1_BICUBIC_WEIGHTS_TABLE[1], TPL1_BICUBIC_WEIGHTS_TABLE[2], TPL1_BICUBIC_WEIGHTS_TABLE[3],
 *     TPL1_BICUBIC_WEIGHTS_TABLE[4], TPL1_BICUBIC_WEIGHTS_TABLE[5], TPL1_BICUBIC_WEIGHTS_TABLE[6],
 *     TPL1_BICUBIC_WEIGHTS_TABLE[7], TPL1_BICUBIC_WEIGHTS_TABLE[8], TPL1_BICUBIC_WEIGHTS_TABLE[9],
 *     TPL1_BICUBIC_WEIGHTS_TABLE[10], TPL1_BICUBIC_WEIGHTS_TABLE[11], TPL1_BICUBIC_WEIGHTS_TABLE[12],
 *     TPL1_BICUBIC_WEIGHTS_TABLE[13], TPL1_BICUBIC_WEIGHTS_TABLE[14], TPL1_BICUBIC_WEIGHTS_TABLE[15],
 *     TPL1_BICUBIC_WEIGHTS_TABLE[16], TPL1_BICUBIC_WEIGHTS_TABLE[17], TPL1_BICUBIC_WEIGHTS_TABLE[18],
 *     TPL1_BICUBIC_WEIGHTS_TABLE[19]; KGSL only -
 *   ifpc list: Linux only RBBM_PERFCTR_CNTL, CP_PROTECT_GLOBAL[47], CP_PROTECT_GLOBAL[48], CP_PROTECT_GLOBAL[49],
 *     CP_PROTECT_GLOBAL[50], CP_PROTECT_GLOBAL[51], CP_PROTECT_GLOBAL[52], CP_PROTECT_GLOBAL[53],
 *     CP_PROTECT_GLOBAL[54], CP_PROTECT_GLOBAL[55], CP_PROTECT_GLOBAL[56], CP_PROTECT_GLOBAL[57],
 *     CP_PROTECT_GLOBAL[58], CP_PROTECT_GLOBAL[59], CP_PROTECT_GLOBAL[60], CP_PROTECT_GLOBAL[61],
 *     CP_PROTECT_GLOBAL[62], SP_HLSQ_DBG_ECO_CNTL; KGSL only TPL1_DBG_ECO_CNTL, TPL1_DBG_ECO_CNTL1, TPL1_NC_MODE_CNTL,
 *     TPL1_BICUBIC_WEIGHTS_TABLE[1], TPL1_BICUBIC_WEIGHTS_TABLE[2], TPL1_BICUBIC_WEIGHTS_TABLE[3],
 *     TPL1_BICUBIC_WEIGHTS_TABLE[4], TPL1_BICUBIC_WEIGHTS_TABLE[5], TPL1_BICUBIC_WEIGHTS_TABLE[6],
 *     TPL1_BICUBIC_WEIGHTS_TABLE[7], TPL1_BICUBIC_WEIGHTS_TABLE[8], TPL1_BICUBIC_WEIGHTS_TABLE[9],
 *     TPL1_BICUBIC_WEIGHTS_TABLE[10], TPL1_BICUBIC_WEIGHTS_TABLE[11], TPL1_BICUBIC_WEIGHTS_TABLE[12],
 *     TPL1_BICUBIC_WEIGHTS_TABLE[13], TPL1_BICUBIC_WEIGHTS_TABLE[14], TPL1_BICUBIC_WEIGHTS_TABLE[15],
 *     TPL1_BICUBIC_WEIGHTS_TABLE[16], TPL1_BICUBIC_WEIGHTS_TABLE[17], TPL1_BICUBIC_WEIGHTS_TABLE[18],
 *     TPL1_BICUBIC_WEIGHTS_TABLE[19]
 *   dyn list: Linux only RB_CCU_DBG_ECO_CNTL; KGSL only RB_LPAC_GMEM_PROTECT; pipes differ -
 */
#ifndef A830_HWINIT_H
#define A830_HWINIT_H
#include <stdint.h>

#define A830_HWINIT_VARIANT "kgsl"
#define A830_HWINIT_KGSL_GPULIST_SHA256 "7faff3fd1afc101dd1db984a9ca632ce884e8406fa856d4f60632e281077f3f6"
#define A830_HWINIT_LINUX_CATALOG_SHA256 "a53ef7a20e0c0c9e765a78b9510efa2039671607b5dde7bbfc82f4521aa74afb"
#define A830_HWINIT_PIPE(p) (1u << (p))
#if defined(__GNUC__)
#define A830_HWINIT_TABLE static const __attribute__((unused))
#else
#define A830_HWINIT_TABLE static const
#endif

typedef struct A830HwInitReg {uint32_t offset, value;} A830HwInitReg;
typedef struct A830HwInitPipeReg {uint32_t offset, value, pipes;} A830HwInitPipeReg;
typedef struct A830HwInitProtect {uint32_t index, value;} A830HwInitProtect;   /* CP_PROTECT_GLOBAL[index] */
typedef struct A830HwInitPipeList {uint32_t offset, pipes;} A830HwInitPipeList;

/* ARCHITECTURE 4.8 step 10: KGSL gen8_0_0_nonctxt_regs, written pipe by pipe (PIPE_NONE with the aperture at 0). */
#define A830_HWINIT_NONCTXT_COUNT 40u
A830_HWINIT_TABLE A830HwInitPipeReg A830HwInitNonctxt[A830_HWINIT_NONCTXT_COUNT] = {
    {0x00814u, 0x00000101u, 0x01u},   /* CP_SMMU_STREAM_ID_LPAC NONE */
    {0x08702u, 0x00000800u, 0x06u},   /* GRAS_DBG_ECO_CNTL BR|BV */
    {0x09e0au, 0x00000001u, 0x06u},   /* PC_AUTO_VERTEX_STRIDE BR|BV */
    {0x09e0du, 0x10010000u, 0x06u},   /* PC_VIS_STREAM_CNTL BR|BV */
    {0x09e64u, 0x00000002u, 0x06u},   /* PC_CONTEXT_SWITCH_STABILIZE_CNTL_1 BR|BV */
    {0x09e50u, 0x00000003u, 0x06u},   /* PC_CHICKEN_BITS_1 BR|BV */
    {0x09f20u, 0x00000200u, 0x06u},   /* PC_CHICKEN_BITS_2 BR|BV */
    {0x09e22u, 0x00400000u, 0x06u},   /* PC_CHICKEN_BITS_3 BR|BV */
    {0x09e23u, 0x00500050u, 0x06u},   /* PC_CHICKEN_BITS_4 BR|BV */
    {0x00e12u, 0x010240e0u, 0x01u},   /* UCHE_GBIF_GX_CONFIG NONE */
    {0x00008u, 0x22122212u, 0x01u},   /* RBBM_GBIF_CLIENT_QOS_CNTL NONE */
    {0x08e07u, 0x00000068u, 0x02u},   /* RB_CCU_CNTL BR */
    {0x08e09u, 0x0c000000u, 0x02u},   /* RB_GC_GMEM_PROTECT BR */
    {0x08f01u, 0x00000007u, 0x02u},   /* RB_RESOLVE_PREFETCH_CNTL BR */
    {0x08f02u, 0x00004000u, 0x02u},   /* RB_CMP_DBG_ECO_CNTL BR */
    {0x00440u, 0x00000001u, 0x01u},   /* RBBM_NC_MODE_CNTL NONE */
    {0x005ecu, 0x00000001u, 0x01u},   /* RBBM_SLICE_NC_MODE_CNTL NONE */
    {0x00010u, 0x00000030u, 0x01u},   /* RBBM_WAIT_IDLE_CLOCKS_CNTL NONE */
    {0x00011u, 0x00000030u, 0x01u},   /* RBBM_WAIT_IDLE_CLOCKS_CNTL2 NONE */
    {0x0009du, 0x00000040u, 0x01u},   /* RBBM_CGC_P2S_CNTL NONE */
    {0x0ae0fu, 0x0000003fu, 0x01u},   /* SP_PERFCTR_SHADER_MASK NONE */
    {0x0ae08u, 0x44000000u, 0x01u},   /* SP_CHICKEN_BITS_1 NONE */
    {0x0ae09u, 0x00c00000u, 0x01u},   /* SP_CHICKEN_BITS_2 NONE */
    {0x0ae0au, 0x00300000u, 0x01u},   /* SP_CHICKEN_BITS_3 NONE */
    {0x0ae6bu, 0x00000080u, 0x01u},   /* SP_HLSQ_TIMEOUT_THRESHOLD_DP NONE */
    {0x0b600u, 0x10100000u, 0x01u},   /* TPL1_DBG_ECO_CNTL NONE */
    {0x0b602u, 0x00000724u, 0x01u},   /* TPL1_DBG_ECO_CNTL1 NONE */
    {0x00e01u, 0x00080000u, 0x01u},   /* UCHE_MODE_CNTL NONE */
    {0x00f01u, 0x00001000u, 0x01u},   /* UCHE_CCHE_MODE_CNTL NONE */
    {0x00f02u, 0x00000800u, 0x01u},   /* UCHE_CCHE_CACHE_WAYS NONE */
    {0x00e04u, 0x00080000u, 0x01u},   /* UCHE_CACHE_WAYS NONE */
    {0x00e16u, 0x00000100u, 0x01u},   /* UCHE_HW_DBG_CNTL NONE */
    {0x00e10u, 0x00000020u, 0x01u},   /* UCHE_VARB_IDLE_TIMEOUT NONE */
    {0x0a600u, 0x00008000u, 0x06u},   /* VFD_DBG_ECO_CNTL BR|BV */
    {0x0a639u, 0x00500050u, 0x06u},   /* VFD_CB_BV_THRESHOLD BR|BV */
    {0x0a63au, 0x00600060u, 0x06u},   /* VFD_CB_BR_THRESHOLD BR|BV */
    {0x0a63bu, 0x00200020u, 0x06u},   /* VFD_CB_BUSY_REQ_CNT BR|BV */
    {0x0a63cu, 0x00100020u, 0x06u},   /* VFD_CB_LP_REQ_CNT BR|BV */
    {0x09741u, 0x00000001u, 0x06u},   /* VPC_FLATSHADE_MODE_CNTL BR|BV */
    {0x00df0u, 0x00000800u, 0x01u},   /* VSC_KMD_DBG_ECO_CNTL NONE */
};
#define A830_HWINIT_GMEM_PROTECT_VALUE 0x0c000000u   /* the table's RB_GC_GMEM_PROTECT, rewritten after the secure exit */

/* ARCHITECTURE 4.8 step 13: KGSL gen8_0_0_protected_regs, value = start | (end - start) << 18 | noaccess << 31. Indices
 * 47..62 are not written; the last entry (63) is also written to CP_PROTECT_PIPE[15] of BR and BV (last span). */
#define A830_HWINIT_PROTECT_COUNT 48u
A830_HWINIT_TABLE A830HwInitProtect A830HwInitProtectRegs[A830_HWINIT_PROTECT_COUNT] = {
    { 0u, 0x0e8c0000u},   /* 0x00000-0x003a3 read only */
    { 1u, 0x022c03b4u},   /* 0x003b4-0x0043f read only */
    { 2u, 0x807c0440u},   /* 0x00440-0x0045f no access */
    { 3u, 0x017c0580u},   /* 0x00580-0x005df read only */
    { 4u, 0x847c05e0u},   /* 0x005e0-0x006ff no access */
    { 5u, 0x0014074au},   /* 0x0074a-0x0074f read only */
    { 6u, 0x00980759u},   /* 0x00759-0x0077f read only */
    { 7u, 0x00000789u},   /* 0x00789-0x00789 read only */
    { 8u, 0x004c078cu},   /* 0x0078c-0x0079f read only */
    { 9u, 0x80a40800u},   /* 0x00800-0x00829 no access */
    {10u, 0x82bc0837u},   /* 0x00837-0x008e6 no access */
    {11u, 0x032408e7u},   /* 0x008e7-0x009b0 read only */
    {12u, 0x830c08ecu},   /* 0x008ec-0x009af no access */
    {13u, 0x894009b1u},   /* 0x009b1-0x00c01 no access */
    {14u, 0x00040ce0u},   /* 0x00ce0-0x00ce1 read only */
    {15u, 0x00000df0u},   /* 0x00df0-0x00df0 read only */
    {16u, 0x80000df1u},   /* 0x00df1-0x00df1 no access */
    {17u, 0x80000e01u},   /* 0x00e01-0x00e01 no access */
    {18u, 0xfffc0e03u},   /* 0x00e03-0x02e02 no access */
    {19u, 0x83143c00u},   /* 0x03c00-0x03cc5 no access */
    {20u, 0x7ffc3cc6u},   /* 0x03cc6-0x05cc5 read only */
    {21u, 0x87fc8600u},   /* 0x08600-0x087ff no access */
    {22u, 0x83fc8e00u},   /* 0x08e00-0x08eff no access */
    {23u, 0x00008f00u},   /* 0x08f00-0x08f00 read only */
    {24u, 0x86f88f01u},   /* 0x08f01-0x090bf no access */
    {25u, 0x87fc9600u},   /* 0x09600-0x097ff no access */
    {26u, 0x0b94981au},   /* 0x0981a-0x09aff read only */
    {27u, 0x87fc9e00u},   /* 0x09e00-0x09fff no access */
    {28u, 0x87fca600u},   /* 0x0a600-0x0a7ff no access */
    {29u, 0x8000ae00u},   /* 0x0ae00-0x0ae00 no access */
    {30u, 0x8010ae02u},   /* 0x0ae02-0x0ae06 no access */
    {31u, 0x8018ae08u},   /* 0x0ae08-0x0ae0e no access */
    {32u, 0x8dbcae10u},   /* 0x0ae10-0x0b17f no access */
    {33u, 0xfffcb600u},   /* 0x0b600-0x0d5ff no access */
    {34u, 0xfffcdc00u},   /* 0x0dc00-0x0fbff no access */
    {35u, 0x7ffcfc00u},   /* 0x0fc00-0x11bff read only */
    {36u, 0x80fd8400u},   /* 0x18400-0x1843f no access */
    {37u, 0x04fd8440u},   /* 0x18440-0x1857f read only */
    {38u, 0xfffd8580u},   /* 0x18580-0x1a57f no access */
    {39u, 0xfffdb400u},   /* 0x1b400-0x1d3ff no access */
    {40u, 0x91ddf400u},   /* 0x1f400-0x1f877 no access */
    {41u, 0x1e1df878u},   /* 0x1f878-0x1ffff read only */
    {42u, 0x8ca5f930u},   /* 0x1f930-0x1fc59 no access */
    {43u, 0xfffe0000u},   /* 0x20000-0x21fff no access */
    {44u, 0x81fe7800u},   /* 0x27800-0x2787f no access */
    {45u, 0x0e067880u},   /* 0x27880-0x27c01 read only */
    {46u, 0x80067882u},   /* 0x27882-0x27883 no access */
    {63u, 0x80027c02u},   /* 0x27c02-0x27c02 no access */
};
#define A830_HWINIT_PROTECT_LAST_INDEX 63u
#define A830_HWINIT_PROTECT_LAST_VALUE 0x80027c02u

/* KGSL gen8_0_0_gbif_cx_regs: written by the GMU cold boot (ARCHITECTURE 4.7.3 B6). */
#define A830_HWINIT_GBIF_CX_COUNT 6u
A830_HWINIT_TABLE A830HwInitReg A830HwInitGbifCx[A830_HWINIT_GBIF_CX_COUNT] = {
    {0x03c03u, 0x00071e20u},   /* GBIF_QSB_SIDE0 */
    {0x03c04u, 0x00071e20u},   /* GBIF_QSB_SIDE1 */
    {0x03c05u, 0x00071e20u},   /* GBIF_QSB_SIDE2 */
    {0x03c06u, 0x00071e20u},   /* GBIF_QSB_SIDE3 */
    {0x03c00u, 0x20023000u},   /* GBIF_CX_CONFIG */
    {0x1f50bu, 0x00000033u},   /* GMUCX_MRC_GBIF_QOS_CTRL */
};

/* KGSL gen8_ao_hwcg_regs: GMU AO clock gating (ARCHITECTURE 4.7.8, 4.11 step 11); 0 turns gating off. */
#define A830_HWINIT_AO_HWCG_COUNT 3u
A830_HWINIT_TABLE A830HwInitReg A830HwInitAoHwcg[A830_HWINIT_AO_HWCG_COUNT] = {
    {0x23b09u, 0x00020000u},   /* GMUAO_CGC_MODE_CNTL */
    {0x23b0au, 0x00010111u},   /* GMUAO_CGC_DELAY_CNTL */
    {0x23b0bu, 0x00005555u},   /* GMUAO_CGC_HYST_CNTL */
};

/* ARCHITECTURE 4.8 step 8: TPL1_BICUBIC_WEIGHTS_TABLE[0..19] (KGSL gen8_0_0_bicubic_regs = Linux hw_init). */
#define A830_HWINIT_BICUBIC_COUNT 20u
A830_HWINIT_TABLE uint32_t A830HwInitBicubic[A830_HWINIT_BICUBIC_COUNT] = {
    0x00000000u, 0x3fe05ff4u, 0x3fa0ebeeu, 0x3f5193edu, 0x3f0243f0u,
    0x00000000u, 0x3fd093e8u, 0x3f4133dcu, 0x3ea1dfdbu, 0x3e0283e0u,
    0x0000ac2bu, 0x0000f01du, 0x00114412u, 0x0021980au, 0x0051ec05u,
    0x0000380eu, 0x3ff09001u, 0x3fc10bfau, 0x3f9193f7u, 0x3f7227f7u,
};

/* ARCHITECTURE 4.11 step 10, 4.17 P2: the power-up restore lists of Linux a8xx_patch_pwrup_reglist (a830). The CP restores
 * the IFPC list after IFPC, the pwrup list after IFPC and preemption, and the dynamic list as {pipe << 12, offset, value}
 * triplets for every pipe BR..DDE_BV whose bit is set (LPAC included, as Linux reads it). */
#define A830_HWINIT_PWRUP_COUNT 49u
A830_HWINIT_TABLE uint32_t A830HwInitPwrup[A830_HWINIT_PWRUP_COUNT] = {
    0x00e01u,   /* UCHE_MODE_CNTL */
    0x00e10u,   /* UCHE_VARB_IDLE_TIMEOUT */
    0x00e12u,   /* UCHE_GBIF_GX_CONFIG */
    0x00e04u,   /* UCHE_CACHE_WAYS */
    0x00f01u,   /* UCHE_CCHE_MODE_CNTL */
    0x00f02u,   /* UCHE_CCHE_CACHE_WAYS */
    0x00f08u,   /* UCHE_CCHE_GC_GMEM_RANGE_MIN */
    0x00f09u,   /* UCHE_CCHE_GC_GMEM_RANGE_MIN_HI */
    0x00f0au,   /* UCHE_CCHE_LPAC_GMEM_RANGE_MIN */
    0x00f0bu,   /* UCHE_CCHE_LPAC_GMEM_RANGE_MIN_HI */
    0x00f06u,   /* UCHE_CCHE_TRAP_BASE */
    0x00f07u,   /* UCHE_CCHE_TRAP_BASE_HI */
    0x00f04u,   /* UCHE_CCHE_WRITE_THRU_BASE */
    0x00f05u,   /* UCHE_CCHE_WRITE_THRU_BASE_HI */
    0x00e16u,   /* UCHE_HW_DBG_CNTL */
    0x00e06u,   /* UCHE_WRITE_THRU_BASE */
    0x00e07u,   /* UCHE_WRITE_THRU_BASE_HI */
    0x00e08u,   /* UCHE_TRAP_BASE */
    0x00e09u,   /* UCHE_TRAP_BASE_HI */
    0x00e11u,   /* UCHE_CLIENT_PF */
    0x00df0u,   /* VSC_KMD_DBG_ECO_CNTL */
    0x08f00u,   /* RB_CMP_NC_MODE_CNTL */
    0x0ae6bu,   /* SP_HLSQ_TIMEOUT_THRESHOLD_DP */
    0x0ae10u,   /* SP_HLSQ_GC_GMEM_RANGE_MIN */
    0x0ae11u,   /* SP_HLSQ_GC_GMEM_RANGE_MIN_HI */
    0x0ae6du,   /* SP_READ_SEL */
    0x0b604u,   /* TPL1_NC_MODE_CNTL */
    0x0b600u,   /* TPL1_DBG_ECO_CNTL */
    0x0b602u,   /* TPL1_DBG_ECO_CNTL1 */
    0x0b606u,   /* TPL1_BICUBIC_WEIGHTS_TABLE[0] */
    0x0b607u,   /* TPL1_BICUBIC_WEIGHTS_TABLE[1] */
    0x0b608u,   /* TPL1_BICUBIC_WEIGHTS_TABLE[2] */
    0x0b609u,   /* TPL1_BICUBIC_WEIGHTS_TABLE[3] */
    0x0b60au,   /* TPL1_BICUBIC_WEIGHTS_TABLE[4] */
    0x0b60bu,   /* TPL1_BICUBIC_WEIGHTS_TABLE[5] */
    0x0b60cu,   /* TPL1_BICUBIC_WEIGHTS_TABLE[6] */
    0x0b60du,   /* TPL1_BICUBIC_WEIGHTS_TABLE[7] */
    0x0b60eu,   /* TPL1_BICUBIC_WEIGHTS_TABLE[8] */
    0x0b60fu,   /* TPL1_BICUBIC_WEIGHTS_TABLE[9] */
    0x0b610u,   /* TPL1_BICUBIC_WEIGHTS_TABLE[10] */
    0x0b611u,   /* TPL1_BICUBIC_WEIGHTS_TABLE[11] */
    0x0b612u,   /* TPL1_BICUBIC_WEIGHTS_TABLE[12] */
    0x0b613u,   /* TPL1_BICUBIC_WEIGHTS_TABLE[13] */
    0x0b614u,   /* TPL1_BICUBIC_WEIGHTS_TABLE[14] */
    0x0b615u,   /* TPL1_BICUBIC_WEIGHTS_TABLE[15] */
    0x0b616u,   /* TPL1_BICUBIC_WEIGHTS_TABLE[16] */
    0x0b617u,   /* TPL1_BICUBIC_WEIGHTS_TABLE[17] */
    0x0b618u,   /* TPL1_BICUBIC_WEIGHTS_TABLE[18] */
    0x0b619u,   /* TPL1_BICUBIC_WEIGHTS_TABLE[19] */
};
#define A830_HWINIT_IFPC_COUNT 77u
A830_HWINIT_TABLE uint32_t A830HwInitIfpc[A830_HWINIT_IFPC_COUNT] = {
    0x00440u,   /* RBBM_NC_MODE_CNTL */
    0x0058fu,   /* RBBM_SLICE_INTERFACE_HANG_INT_CNTL */
    0x005ecu,   /* RBBM_SLICE_NC_MODE_CNTL */
    0x0ae02u,   /* SP_NC_MODE_CNTL */
    0x0ae12u,   /* SP_HLSQ_LPAC_GMEM_RANGE_MIN */
    0x0ae13u,   /* SP_HLSQ_LPAC_GMEM_RANGE_MIN_HI */
    0x0ae08u,   /* SP_CHICKEN_BITS_1 */
    0x0ae09u,   /* SP_CHICKEN_BITS_2 */
    0x0ae0au,   /* SP_CHICKEN_BITS_3 */
    0x0ae0fu,   /* SP_PERFCTR_SHADER_MASK */
    0x0ae6cu,   /* SP_HLSQ_DBG_ECO_CNTL */
    0x008b6u,   /* CP_INTERRUPT_STATUS_MASK_GLOBAL */
    0x00460u,   /* RBBM_PERFCTR_CNTL */
    0x00850u,   /* CP_PROTECT_GLOBAL[0] */
    0x00851u,   /* CP_PROTECT_GLOBAL[1] */
    0x00852u,   /* CP_PROTECT_GLOBAL[2] */
    0x00853u,   /* CP_PROTECT_GLOBAL[3] */
    0x00854u,   /* CP_PROTECT_GLOBAL[4] */
    0x00855u,   /* CP_PROTECT_GLOBAL[5] */
    0x00856u,   /* CP_PROTECT_GLOBAL[6] */
    0x00857u,   /* CP_PROTECT_GLOBAL[7] */
    0x00858u,   /* CP_PROTECT_GLOBAL[8] */
    0x00859u,   /* CP_PROTECT_GLOBAL[9] */
    0x0085au,   /* CP_PROTECT_GLOBAL[10] */
    0x0085bu,   /* CP_PROTECT_GLOBAL[11] */
    0x0085cu,   /* CP_PROTECT_GLOBAL[12] */
    0x0085du,   /* CP_PROTECT_GLOBAL[13] */
    0x0085eu,   /* CP_PROTECT_GLOBAL[14] */
    0x0085fu,   /* CP_PROTECT_GLOBAL[15] */
    0x00860u,   /* CP_PROTECT_GLOBAL[16] */
    0x00861u,   /* CP_PROTECT_GLOBAL[17] */
    0x00862u,   /* CP_PROTECT_GLOBAL[18] */
    0x00863u,   /* CP_PROTECT_GLOBAL[19] */
    0x00864u,   /* CP_PROTECT_GLOBAL[20] */
    0x00865u,   /* CP_PROTECT_GLOBAL[21] */
    0x00866u,   /* CP_PROTECT_GLOBAL[22] */
    0x00867u,   /* CP_PROTECT_GLOBAL[23] */
    0x00868u,   /* CP_PROTECT_GLOBAL[24] */
    0x00869u,   /* CP_PROTECT_GLOBAL[25] */
    0x0086au,   /* CP_PROTECT_GLOBAL[26] */
    0x0086bu,   /* CP_PROTECT_GLOBAL[27] */
    0x0086cu,   /* CP_PROTECT_GLOBAL[28] */
    0x0086du,   /* CP_PROTECT_GLOBAL[29] */
    0x0086eu,   /* CP_PROTECT_GLOBAL[30] */
    0x0086fu,   /* CP_PROTECT_GLOBAL[31] */
    0x00870u,   /* CP_PROTECT_GLOBAL[32] */
    0x00871u,   /* CP_PROTECT_GLOBAL[33] */
    0x00872u,   /* CP_PROTECT_GLOBAL[34] */
    0x00873u,   /* CP_PROTECT_GLOBAL[35] */
    0x00874u,   /* CP_PROTECT_GLOBAL[36] */
    0x00875u,   /* CP_PROTECT_GLOBAL[37] */
    0x00876u,   /* CP_PROTECT_GLOBAL[38] */
    0x00877u,   /* CP_PROTECT_GLOBAL[39] */
    0x00878u,   /* CP_PROTECT_GLOBAL[40] */
    0x00879u,   /* CP_PROTECT_GLOBAL[41] */
    0x0087au,   /* CP_PROTECT_GLOBAL[42] */
    0x0087bu,   /* CP_PROTECT_GLOBAL[43] */
    0x0087cu,   /* CP_PROTECT_GLOBAL[44] */
    0x0087du,   /* CP_PROTECT_GLOBAL[45] */
    0x0087eu,   /* CP_PROTECT_GLOBAL[46] */
    0x0087fu,   /* CP_PROTECT_GLOBAL[47] */
    0x00880u,   /* CP_PROTECT_GLOBAL[48] */
    0x00881u,   /* CP_PROTECT_GLOBAL[49] */
    0x00882u,   /* CP_PROTECT_GLOBAL[50] */
    0x00883u,   /* CP_PROTECT_GLOBAL[51] */
    0x00884u,   /* CP_PROTECT_GLOBAL[52] */
    0x00885u,   /* CP_PROTECT_GLOBAL[53] */
    0x00886u,   /* CP_PROTECT_GLOBAL[54] */
    0x00887u,   /* CP_PROTECT_GLOBAL[55] */
    0x00888u,   /* CP_PROTECT_GLOBAL[56] */
    0x00889u,   /* CP_PROTECT_GLOBAL[57] */
    0x0088au,   /* CP_PROTECT_GLOBAL[58] */
    0x0088bu,   /* CP_PROTECT_GLOBAL[59] */
    0x0088cu,   /* CP_PROTECT_GLOBAL[60] */
    0x0088du,   /* CP_PROTECT_GLOBAL[61] */
    0x0088eu,   /* CP_PROTECT_GLOBAL[62] */
    0x0088fu,   /* CP_PROTECT_GLOBAL[63] */
};
#define A830_HWINIT_DYN_COUNT 28u
#define A830_HWINIT_DYN_TRIPLETS 60u   /* entries times pipes */
A830_HWINIT_TABLE A830HwInitPipeList A830HwInitDynPwrup[A830_HWINIT_DYN_COUNT] = {
    {0x008b4u, 0xfeu},   /* CP_HW_FAULT_STATUS_MASK_PIPE BR|BV|LPAC|AQE0|AQE1|DDE_BR|DDE_BV */
    {0x008b8u, 0xfeu},   /* CP_INTERRUPT_STATUS_MASK_PIPE BR|BV|LPAC|AQE0|AQE1|DDE_BR|DDE_BV */
    {0x0084eu, 0x0eu},   /* CP_PROTECT_CNTL_PIPE BR|BV|LPAC */
    {0x008afu, 0x0eu},   /* CP_PROTECT_PIPE[15] BR|BV|LPAC */
    {0x08600u, 0x06u},   /* GRAS_TSEFE_DBG_ECO_CNTL BR|BV */
    {0x08700u, 0x06u},   /* GRAS_NC_MODE_CNTL BR|BV */
    {0x08702u, 0x06u},   /* GRAS_DBG_ECO_CNTL BR|BV */
    {0x08e07u, 0x02u},   /* RB_CCU_CNTL BR */
    {0x08e06u, 0x02u},   /* RB_CCU_DBG_ECO_CNTL BR */
    {0x08e08u, 0x02u},   /* RB_CCU_NC_MODE_CNTL BR */
    {0x08f00u, 0x02u},   /* RB_CMP_NC_MODE_CNTL BR */
    {0x08f01u, 0x02u},   /* RB_RESOLVE_PREFETCH_CNTL BR */
    {0x08f02u, 0x02u},   /* RB_CMP_DBG_ECO_CNTL BR */
    {0x08e09u, 0x02u},   /* RB_GC_GMEM_PROTECT BR */
    {0x08e50u, 0x02u},   /* RB_CONTEXT_SWITCH_GMEM_SAVE_RESTORE_ENABLE BR */
    {0x09741u, 0x06u},   /* VPC_FLATSHADE_MODE_CNTL BR|BV */
    {0x09e50u, 0x06u},   /* PC_CHICKEN_BITS_1 BR|BV */
    {0x09f20u, 0x06u},   /* PC_CHICKEN_BITS_2 BR|BV */
    {0x09e22u, 0x06u},   /* PC_CHICKEN_BITS_3 BR|BV */
    {0x09e23u, 0x06u},   /* PC_CHICKEN_BITS_4 BR|BV */
    {0x09e0au, 0x06u},   /* PC_AUTO_VERTEX_STRIDE BR|BV */
    {0x09e0du, 0x06u},   /* PC_VIS_STREAM_CNTL BR|BV */
    {0x09e64u, 0x06u},   /* PC_CONTEXT_SWITCH_STABILIZE_CNTL_1 BR|BV */
    {0x0a639u, 0x06u},   /* VFD_CB_BV_THRESHOLD BR|BV */
    {0x0a63au, 0x06u},   /* VFD_CB_BR_THRESHOLD BR|BV */
    {0x0a63bu, 0x06u},   /* VFD_CB_BUSY_REQ_CNT BR|BV */
    {0x0a63cu, 0x06u},   /* VFD_CB_LP_REQ_CNT BR|BV */
    {0x0a600u, 0x06u},   /* VFD_DBG_ECO_CNTL BR|BV */
};

#endif

/* Input: references/UniXNU-Adreno830/A830Profile.h */
/* SPDX-License-Identifier: MIT */
#ifndef A830_PROFILE_H
#define A830_PROFILE_H
#include <stdint.h>

/* Bring-up profile, boot-arg pagani-gpu-profile (Adreno830Start sets it before S1):
 *  - A830ProfileAnnibale (1, default): the sequences and values the REDMI K90 (annibale, same SM8750/A830) port
 *    proved on hardware under XNU, where they differ from the design (docs/ARCHITECTURE.md section 11 and
 *    the annibale table); 13T measurements still win (power-up, PLL, host rail and DDR votes, SCM init).
 *  - A830ProfileDesign (0): the design defaults derived from Linux/KGSL.
 * Every module reads it at run time through adreno830_profile(); host tests set adreno830_profile_value. */
enum {A830ProfileDesign = 0, A830ProfileAnnibale = 1, A830ProfileCount = 2};

#ifdef __cplusplus
extern "C" {
#endif
/* Weak so that every translation unit may define it; the linker keeps one. */
__attribute__((weak)) volatile uint32_t adreno830_profile_value = A830ProfileAnnibale;
#ifdef __cplusplus
}
#endif

static __attribute__((unused)) inline uint32_t adreno830_profile(void)
{
    return adreno830_profile_value;
}
static __attribute__((unused)) inline int adreno830_annibale(void)
{
    return adreno830_profile() == A830ProfileAnnibale;
}
#endif

/* Already included: A830Regs.h */
/* Input: references/UniXNU-Adreno830/Adreno830Status.h */
/* SPDX-License-Identifier: MIT */
#ifndef ADRENO830_STATUS_H
#define ADRENO830_STATUS_H
#include <IOKit/IOTypes.h>
#include <stddef.h>
#include <stdint.h>

/* The A830 status block (ARCHITECTURE 8.2): a fixed-layout global the driver only stores into. Nothing here logs or
 * formats on a hot path: the stages write fields, adreno830_status_publish() lays the overlay rows out when a stage
 * starts, ends, stops or fails (and the DCVS thread once a second), and hands them to the boot overlay (BootProgress)
 * and the registry property only when their text changed. */
enum A830Stage : uint8_t {A830SInputs,A830SPower,A830SSecureCx,A830SSmmu,A830SFirmware,A830SGmu,
                          A830SCp,A830SZap,A830SFence,A830SMetal,A830SDcvs,A830StageCount,A830SRunning=15};
enum A830State : uint8_t {A830Idle,A830Busy,A830Done,A830Failed,A830Stopped,A830Lost,A830Recovering,A830Slumber};
/* Reason codes (ARCHITECTURE 8.3), shown as r<n>. */
enum A830Reason : uint16_t {
    A830ReasonNone,A830ReasonArgument,A830ReasonFirmware,A830ReasonSocInfo,A830ReasonCmdDb,A830ReasonTimeout,
    A830ReasonUnexpectedState,A830ReasonReadback,A830ReasonSmc,A830ReasonRpmh,A830ReasonSmmuRoute,A830ReasonSmmuFault,
    A830ReasonNoMemory,A830ReasonGmuNmi,A830ReasonGmuFault,A830ReasonHfiStatus,A830ReasonF2hError,A830ReasonCpFault,
    A830ReasonHang,A830ReasonIrqWiring,A830ReasonPublish,A830ReasonStopped,
    A830ReasonGmuHostResource,   /* 22: the GMU asked for a host resource (F2H MEM_ALLOC / CNTR_REGISTER), unsupported in RB mode */
    A830ReasonIrqStorm,          /* 23: an interrupt was turned off by the storm guard (run-time event, see irq_off) */
    A830ReasonUnsupported,       /* 24: a boot argument asks for what this build does not have (pagani-gpu-hwsched=1) */
    A830ReasonCount
};
enum : uint32_t {Adreno830StatusMagic=0x41383330 /* 'A830' */,Adreno830StatusVersion=1};
enum : unsigned {Adreno830StatusRows=4,Adreno830StatusRowBytes=68,Adreno830StatusRowMax=66};   /* 1216 px / 18 px = 67 cells */
/* irq_off bits (8.2) and sticky[] indices. */
enum : uint32_t {
    A830IrqOffGpu=1u<<0,A830IrqOffHfi=1u<<1,A830IrqOffGmu=1u<<2,A830IrqOffSmmuCb0=1u<<3,A830IrqOffSmmuCb2=1u<<4,
    A830IrqOffCxHost=1u<<5,A830IrqOffScmWaitq=1u<<6,
};
enum : unsigned {A830StickySmmuGfsr,A830StickyCb0Fsr,A830StickyCb2Fsr,A830StickyGmuAo};
/* qmp (8.2). */
enum : uint8_t {A830QmpNotRun,A830QmpDone,A830QmpTimeout,A830QmpRefused};

/* ---- Diagnostic pages (rows 1-3 with pagani-gpu-status=2): the aux words of each stage (8.4). ----
 * A stage writes its own words; adreno830_status_begin() clears aux when the next stage shows another page. Values
 * that are not known yet print as "-" where a valid bit exists. */
/* S0 page. aux[0]: the valid bits below. aux[1]: ARC level counts, one byte each: gfx, mx, cx, gmxc (0xff = absent in
 * cmd-db). aux[2], aux[3]: BCM SH0 and MC0 as unit | width << 32. aux[4]: ACV vcd | CN0 vcd << 8. */
enum : uint64_t {
    A830S0SocId=1u<<0,A830S0FeatureCode=1u<<1,A830S0SpeedBin=1u<<2,
    A830S0FirmwareChecked=1u<<3,A830S0FirmwareOk=1u<<4,A830S0Arc=1u<<5,A830S0Bcm=1u<<6,
};
/* S1/S2 page ("PWR", "SCM", "TCS"):
 *   aux[0] Sm8750GpuPowerTrace step | block << 8 | offset << 32      aux[1] its value | GPU_CC_PLL0 MODE << 32
 *   aux[2] GPU_INIT_REGS x0 (64 bits)                                 aux[3] its x1 (low 32) | SMC instructions << 32
 *   aux[4] SW_FUSE_VALUE | SW_FUSE_FREQ_LIMIT_STATUS << 32
 *   aux[5] the last TCS transaction: A830StatusTcs() packing
 *   valid bits in the top byte of aux[5] say which of the three groups was recorded (A830S1Power, A830S1Scm, A830S1Tcs). */
enum : uint64_t {A830S1Power=1ull<<61,A830S1Scm=1ull<<62,A830S1Tcs=1ull<<63};
static __attribute__((unused)) inline uint64_t A830StatusTcs(uint32_t slot,uint32_t status,uint32_t cmd0,uint32_t cmd1,uint32_t cmd2)
{
    return (uint64_t)(slot&0xf)|(uint64_t)(status&0xf)<<4|(uint64_t)(cmd0&0x1ffff)<<8|(uint64_t)(cmd1&0x1ffff)<<25|
           (uint64_t)(cmd2&0x1ffff)<<42;
}
/* S3 page ("SMMU ID", "ACR", "CB0"): aux[0] IDR0 | IDR1 << 32, aux[1] IDR2 | sCR0 << 32, aux[2] sACR | sGFSR << 32,
 * aux[3] S2CR of the GPU slot | (slots gpu | lpac << 8 | gmu << 16) << 32 | the CP_SMMU_APERTURE outcome (A830StatusAperture,
 * bits 56-58) (A830Smmu::fillStatus), aux[4] CB0 SCTLR | ACTLR << 32, aux[5] CB2 SCTLR | ACTLR << 32. The FSRs shown are
 * sticky[A830StickyCb0Fsr/Cb2Fsr], the faults smmu_faults. The ACR row ends with " AP<state>" once fillStatus recorded the
 * aperture (0 not run yet, 1 granted, 2 refused: A830Smmu::apertureState, M14 P0). */
enum : unsigned {A830StatusApertureShift=56};
static __attribute__((unused)) inline uint64_t A830StatusAperture(uint32_t state)
{
    return (uint64_t(state<3?state:3)|4u)<<A830StatusApertureShift;   /* bit 58: recorded */
}
/* S4 page ("CXT", "GMU", "SQE"): aux[0] the CX always-on counter written, aux[1] the measured skew in ticks,
 * aux[2] GMU blocks | DDR bytes << 32, aux[3] SQE bytes | AQE bytes << 32, aux[4] TCM bytes. */
/* S5 page ("GMU FW", "HFI", "OOB"): aux[0] core version | HFI version << 32, aux[1] CM3_FW_INIT_RESULT | init ms (16 bits,
 * saturating) << 32 | TCM words read back (16 bits, saturating) << 48, aux[2] HFI status M1 | M2 << 16 | M6 << 32 | M8 << 48,
 * aux[3] M9 | M5 << 16 | OOB ack us << 32, aux[4] GFX_PWR_CLK_STATUS | RPMH_POWER_STATE << 32,
 * aux[5] RSC_STATUS0_DRV0 at the cold boot | GMU2HOST_INTR_INFO << 32. The AO status shown is sticky[A830StickyGmuAo]; GENERAL_11
 * is gmu_general11 and the late HFI drain hfi_late (both global, below). The annibale fields (TCM words, GENERAL_11, RSC status)
 * show only once S0 accepted the annibale profile: the design profile does not read them.
 * HFI statuses are 16 bits; A830HfiNotSent marks a message not sent (or not answered). */
enum : uint16_t {A830HfiNotSent=0xffff};
/* hfi_late: the annibale profile's late HFI drain (A830Hfi::drainLate, field-notes 9-1), counted since the boot: drains |
 * messages found << 8 | late ACKs << 16 | late F2H_MSG_ERR << 24, each byte saturating at 255. Written before the failure of
 * S5 (a failed HFI command drains itself), S6-S8 (the orchestrator drains first) and a hang verdict is published; shown as
 * "L<messages>/<acks>/<errors>" on the S5, S6/S7 and S8 pages once a drain ran. */
static __attribute__((unused)) inline uint32_t A830StatusLate(uint32_t drains,uint32_t messages,uint32_t acks,uint32_t errors)
{
    return (drains<255?drains:255)|(messages<255?messages:255)<<8|(acks<255?acks:255)<<16|(errors<255?errors:255)<<24;
}
/* S6/S7 page ("CP", "SQE", "ZAP"): aux[0] CP_RB_RPTR | CP_RB_WPTR << 32, aux[1] RBBM_STATUS | CP_HW_FAULT << 32,
 * aux[2] SQE PC BR | BV << 32, aux[3] CP_PROTECT_STATUS | GMU_RBBM_INT_UNMASKED_STATUS << 32 (A830Cp::dumpStall),
 * aux[4] ZAP x0 of the deciding SMC (64 bits), aux[5] its x1[31:0] | step << 32 | WAITQ sleeps (<= 255) << 40 |
 * SMC instructions (<= 0xffff) << 48 (A830Zap::noteStatus). The ZAP row ends with the late HFI drain (hfi_late) once one ran. */
/* S8 page ("IRQ 332", "COH", "TS"): aux[0] GIC readback | wake us << 32, aux[1] 332 count, aux[2] coherence results
 * (2 bits each: V4, V9a, V9b, V9c from bit 0; A830Coh*), aux[3] CP always-on counter, aux[4] GMU AO counter,
 * aux[5] scratch readback | self-test fence << 32. The COH row ends with the late HFI drain (hfi_late) once one ran. */
enum : uint8_t {A830CohNotRun,A830CohPass,A830CohFail};
/* S9 page: aux[0] native_adreno_publish | publishMetal << 32 (IOReturns), aux[1] publishMetal step | IOGPUFamily load
 * result << 32; generic layout. */
/* S10 and run page ("DCVS", "MEM", "IRQ"): aux[0] DCVS min MHz | max MHz << 16 | first level shown << 32 | level count
 * << 40 | the performance knobs << 48 (A830StatusKnobs: pagani-gpu-maxlevel bits 48-55, pagani-gpu-irq bit 56); aux[1..3]
 * residency per level in permille, 10 bits each, six per word (level i: aux[1 + i / 6] bits (i % 6) * 10; at most 16 levels,
 * aux[3] bits 40-50 hold the design profile's thermal loop, A830StatusThermal below); aux[4] pool
 * MiB | pool MiB in use << 16 | coherence level << 32 | GPU VM objects (15 bits) << 34 | MiB mapped in the GPU VM (15 bits,
 * adreno830_status_vm; the MEM row ends with " vm <MiB>" once it is not 0, then with the GPU clients the DCVS thread stored,
 * Adreno830StatusClients below) << 49; aux[5] the slumber row (seconds | wakes << 24 | last wake
 * ms << 48). Row 3 uses the run-time counters and, once the DCVS thread stored one, the ring's queue period
 * (Adreno830StatusQueue below, kept outside the block). The RUN row (row 0) ends with " m<maxlevel>" and " i<1|0>" after the
 * profile when those knobs are set (i1: 332 live, i0: given but polled, irq_off bit 0), each only when it fits whole, then
 * " <t>C", the hottest GPU sensor in whole degrees (aux[0] bits 57-63, A830StatusTemp; 0 = no valid reading yet). */
enum : unsigned {A830StatusKnobsShift=48,A830StatusTempShift=57};
static __attribute__((unused)) inline uint64_t A830StatusKnobs(uint32_t maxlevel,uint32_t irq)
{
    return ((uint64_t)(maxlevel<255?maxlevel:255)|(uint64_t)(irq?1:0)<<8)<<A830StatusKnobsShift;
}
static __attribute__((unused)) inline uint64_t A830StatusTemp(int32_t deci)
{
    const int32_t celsius=deci>0?(deci+5)/10:0;
    return (uint64_t)(celsius<127?celsius:127)<<A830StatusTempShift;
}
/* The design profile's thermal loop (A830Dcvs, ARCHITECTURE 4.16) in the run page's aux[3] bits 40-50 (the residency of levels
 * 12-15 uses bits 0-39, so the run page shows at most 16 levels): the target in whole degrees C (bits 40-46, 0 = none: the
 * field is left out), the trend of the filtered reading (bits 47-48, A830StatusTrend*) and A830StatusThermalEmergency (bit 49).
 * The DCVS row shows it after the ceiling: "DCVS <min>-<max> T<target><?|=|+|->[!] t<residency>" ('?' no usable reading, '='
 * steady, '+' rising, '-' falling, '!' the 105 C emergency). */
enum : unsigned {A830StatusThermalShift=40};
enum : uint32_t {A830StatusTrendNone,A830StatusTrendSteady,A830StatusTrendRising,A830StatusTrendFalling};
enum : uint32_t {A830StatusThermalEmergency=1u<<0};
static __attribute__((unused)) inline uint64_t A830StatusThermal(int32_t target_deci,uint32_t trend,uint32_t flags)
{
    const int32_t celsius=target_deci>0?(target_deci+5)/10:0;
    return ((uint64_t)(celsius<127?celsius:127)|(uint64_t)(trend&3)<<7|(uint64_t)(flags&1)<<9)<<A830StatusThermalShift;
}
/* The one ring's queue over the last status period (A830Fence's queue meter, ARCHITECTURE 4.13.5): every kernel and framed
 * submission is stamped right before the barrier and WPTR write that hand it to the CP, every completion measured when the
 * fence interrupt's top half (or, while the waits poll, a waiter or the DCVS thread) first sees its seqno in memptrs. The
 * DCVS thread stores one period a second (adreno830_status_queue); it is not part of the 576-byte block, only of rows 2 and 3
 * of the run page: row 3 ends with " | q <avg>/<max>ms d<depth> s<slow>[ sw<contexts>]" (" | q~..." polled, " | q -" idle,
 * "-/-" when nothing completed; sw only when it fits whole), the MEM row (row 2) shows " fw<fw max>ms/<fw over 4 ms>" before its
 * client figures while external work delayed a render-server job (fw max not 0). The job attribution (preemption phase 0,
 * ARCHITECTURE 4.17): a job's service time runs from the later of its stamp and the previous completion to its own; fw is,
 * for a render-server job, the service time of the external jobs still in the ring when it was stamped, without what the
 * oldest of them had run by then. The ramoops meter line (adreno830_status_meter) has every figure. */
struct Adreno830StatusQueue {
    uint32_t submitted;       /* submissions handed to the CP in the period */
    uint32_t completed;       /* completions measured in the period (their stamp was found) */
    uint32_t missed;          /* completions without their stamp (more than A830FenceQueueStamps in flight): in no field below */
    uint32_t avg_us,max_us;   /* stamp to completion seen, over the measured completions */
    uint32_t slow;            /* measured completions that took longer than 16 ms */
    uint32_t depth;           /* the deepest ring a submission saw: its seqno - the completed fence (1: nothing ahead of it) */
    uint32_t polled;          /* 1: completions were seen without the fence interrupt (waits poll): avg/max and rs are upper bounds,
                                 fw and n4 may be low (ARCHITECTURE 4.13.5) */
    uint32_t rs_jobs;         /* render-server (backboardd) completions measured */
    uint32_t rs_avg_us,rs_max_us;      /* their service time */
    uint32_t fw_jobs;         /* of them, those whose external time ahead (fw) is known */
    uint32_t fw_avg_us,fw_max_us;      /* that time */
    uint32_t fw_over4;        /* fw above 4 ms (n4) */
    uint32_t ext_jobs;        /* completions of other processes' jobs measured */
    uint32_t ext_busy_us;     /* their service time in total */
    uint32_t contexts;        /* submissions that entered a new context (a client switch, the first after a reset) */
    uint32_t ext_max_us;      /* the longest service time of those jobs of other processes */
};
/* The calls into the GPU connections since the last tick (the call meter, NativeAdrenoMeter.h, pagani-gpu-kopt bit 4; only the ramoops
 * meter line shows them, ARCHITECTURE 8.8): the longest call of each kind as its caller saw it (every wait inside it included), the
 * longest wait for each lock (0 while every lock was free; the VM's needs pagani-gpu-kopt bit 5 too), the maps of imports and those
 * that took preflight's alias pass with their time, the time of the VM's table transactions (bit 5), the zero fill of pooled BOs, the
 * contiguous attempts of BOs outside the pool and how many BOs went there at all (above 128 KiB they make no attempt: scattered pages). */
enum : unsigned {Adreno830CallAlloc,Adreno830CallMap,Adreno830CallFree,Adreno830CallImport,Adreno830CallSubmit,Adreno830CallKinds};
enum : unsigned {Adreno830WaitConnection,Adreno830WaitRing,Adreno830WaitMemory,Adreno830WaitVm,Adreno830WaitKinds};
/* The classes the per-second line counts a connection's calls by (NativeAdrenoCallClassOf, NativeAdrenoMeter.h): the five kinds above,
 * WaitFence, the CPU maps and unmaps, everything else (timestamps, status, metadata, queues). */
enum : unsigned {Adreno830ClassAlloc,Adreno830ClassMap,Adreno830ClassFree,Adreno830ClassImport,Adreno830ClassSubmit,Adreno830ClassWait,
                 Adreno830ClassCpu,Adreno830ClassOther,Adreno830CallClasses};
struct Adreno830StatusCalls {
    uint32_t max_us[Adreno830CallKinds];
    uint32_t wait_us[Adreno830WaitKinds];
    uint32_t import_maps,shared_maps,shared_us;
    uint32_t map_us,unmap_us;
    uint32_t zero_kib,zero_us;
    uint32_t contig_tries,contig_fails,outside_bos;
    uint32_t fence_us;        /* the longest WaitFence as its caller saw it (the per-second line only) */
};
/* The GPU clients as the publish shell counts them once a second (native_adreno_client_tick, ARCHITECTURE 8.4). Not part of the
 * 576-byte block: laid out at the end of the run page's MEM row as " sc<MiB>" (own BOs of every client outside the BO pool:
 * contiguous or scattered fallbacks, which wire ordinary memory, change page attributes page by page and take one GPU span per
 * page; left out while 0) and " <name>:<MiB>" (the client holding the most GPU memory, own BOs and imports, with its process name
 * cut to the room left; "~" before it: a closed connection whose objects are still held, an orphan). */
struct Adreno830StatusClients {
    char top[20];             /* process name of the client holding the most GPU memory (NUL terminated; "" none) */
    uint32_t top_mib;         /* its own BOs (pool and fallbacks) and imports, MiB rounded up */
    uint32_t top_import_mib;  /* of which imports */
    uint32_t top_orphan;      /* 1: it is an orphan (its connection closed while objects could not be released yet) */
    uint32_t fallback_mib;    /* own BOs of every client and orphan outside the BO pool, MiB rounded up */
    uint32_t clients,orphans; /* live GPU connections, orphaned cores */
    /* Slot pressure and page-fault attribution since the boot (M14 P0; only the ramoops meter line shows them): the most live
     * connections at once, opens refused for want of a free slot, BoMaps refused outside their window, BoMaps refused for the
     * render server's reserve of the shared VM (its mapping records, its table ranges: raising one does nothing for the other), and the
     * CB0 page faults by how the jobs in flight compared with the FAR window,
     * whose connection is the one charged (alike; apart: one other connection alone in flight or FAR in no window; undecided:
     * nothing or several in flight; polled: no fences at the fault). */
    uint32_t peak_clients,slot_refusals,window_overflows,reserve_objects,reserve_spans;
    uint32_t faults_alike,faults_apart,faults_undecided,faults_polled;
    Adreno830StatusCalls calls;   /* since the last tick: adreno830_status_clients folds it into the meter line's window */
    /* Calls into the driver since the last tick (the per-second line, ARCHITECTURE 8.8): all of them, a closed connection's included,
     * and the live connection with the most: its process name, its count and its calls by class. */
    uint32_t second_calls,second_top_calls;
    char second_top[20];
    uint32_t second_classes[Adreno830CallClasses];
};

/* The render server's frontend since the last per-second line (2026-11-01, tunnel method NativeAdrenoFrontendMethod, ARCHITECTURE 8.8; the
 * eight words of AdrenoMetal's FrontendSecond.h): what it did on the CPU that the GPU's figures cannot show. Pipeline states made and their
 * wall time, VkPipeline makings (at draws) and theirs, the surface cleans at commits; of each the sum and the longest single one, microseconds. */
struct Adreno830StatusFrontend {
    uint32_t states,state_us,state_max_us;
    uint32_t makings,making_us,making_max_us;
    uint32_t clean_us,clean_max_us;
};

struct Adreno830Status {
    uint32_t magic;                 /* Adreno830StatusMagic */
    uint16_t version,bytes;         /* Adreno830StatusVersion, sizeof */
    uint8_t stage,state;            /* A830Stage, A830State */
    uint16_t step;                  /* step within the stage (ARCHITECTURE 8.3) */
    uint16_t reason,attempts;       /* A830Reason; GMU cold-boot attempts */
    uint32_t ioreturn;
    uint32_t hfi_late;              /* annibale: the late HFI drain, A830StatusLate() packing (was reserved0) */
    uint64_t reg,value,expect;      /* last physical address (or SMC function, HFI header) touched, value read, value expected */
    uint64_t aux[6];                /* stage specific, see the page layouts */
    uint32_t stage_us[A830StageCount],boot_ms;   /* time per stage, total (after a recovery: of the latest restart) */
    uint32_t seq;                   /* +1 whenever the rows change; the overlay redraws on it */
    uint32_t soc_id,feature_code,speed_bin,smmu_slots;
    uint32_t irq_off;               /* interrupts not wired or turned off by the storm guard: A830IrqOff* */
    uint32_t sticky[4];             /* record only, last non-zero: sGFSR, CB0 FSR, CB2 FSR, GMU AO status */
    uint8_t qmp,coh_limit;          /* QMP: 0 not run, 1 done, 2 timeout, 3 refused; coherence ceiling 0/1/2 */
    uint8_t profile,profile_set;    /* pagani-gpu-profile in effect (A830Profile.h), valid once S0 accepted it (profile_set 1) */
    uint32_t gmu_general11;         /* annibale: GENERAL_11 (0x3D7E72C) the last cold boot read before B6, 0 in RB mode (was
                                       reserved1, the padding before the 64-bit counters) */
    /* run-time counters (relaxed atomic adds from IRQ, submit and DCVS paths) */
    uint64_t submits,retired,irqs,fence_irqs,waits,wait_timeouts,late_wakeups;
    uint32_t faults,smmu_faults,gmu_faults,hangs,recoveries,hfi_errors,wptr_retries,underruns;
    uint32_t mhz,busy_permille,gmu_level,bus_level,votes,vote_failures;
    char rows[Adreno830StatusRows][Adreno830StatusRowBytes];   /* laid out rows: row 0 always, rows 1-3 the diagnostic page */
};
static_assert(offsetof(Adreno830Status,hfi_late)==20 && offsetof(Adreno830Status,reg)==24 &&
              offsetof(Adreno830Status,stage_us)==96 && offsetof(Adreno830Status,irq_off)==164 &&
              offsetof(Adreno830Status,qmp)==184 && offsetof(Adreno830Status,gmu_general11)==188 &&
              offsetof(Adreno830Status,submits)==192 && offsetof(Adreno830Status,rows)==304 &&
              sizeof(Adreno830Status)==576,"Adreno830Status layout is read by the plugin and host tools");

#ifdef __cplusplus
extern "C" {
#endif
extern Adreno830Status adreno830_status;
/* The overlay hooks of PD/drivers/BootProgress; this repository links weak empty defaults. */
void boot_progress_gpu_rows(const char (*rows)[Adreno830StatusRowBytes],unsigned count);
void boot_progress_display_status(const char *detail,uint64_t value);
/* BootProgress's persistent log (RamoopsLog.c, pagani-ramoops=1; PeripheralStatus.h): one line into the Android ramoops
 * region, in DRAM when the call returns; interrupt safe; a no-op while the log is off. The bring-up register trace
 * (A830Trace.h) writes through it only while boot_progress_trace_enabled() says the log runs. Weak defaults here: no line,
 * log off. */
void boot_progress_trace(const char *text);
int boot_progress_trace_enabled(void);
/* Hooks of NativeAdrenoPublish.cpp (weak empty defaults here): the registry property Adreno830Status of the published
 * service, refreshed whenever the rows change (a no-op until S9 published it), and the user-space report page of
 * pagani-gpu-status=3 (the plugin's two latest report rows and the client summary; returns the rows filled, 0..3). */
void native_adreno_publish_status(const Adreno830Status *status);
unsigned native_adreno_report_rows(char rows[3][Adreno830StatusRowBytes]);
/* Once a second from the DCVS thread (the orchestrator's memory row), thread context: the publish shell retries the teardown of
 * orphaned cores while the GPU is awake and fills *clients (Adreno830StatusClients); returns 1, or 0 before S9 published the shell
 * (the weak default here: no client figures). */
unsigned native_adreno_client_tick(Adreno830StatusClients *clients);
#ifdef __cplusplus
}
#endif

/* Overlay mode = pagani-gpu-status: 0 never hand rows over, 1 row 0 only, 2 row 0 plus the diagnostic page, 3 row 0 plus
 * the user-space report page (the diagnostic page while the plugin has reported nothing). */
void adreno830_status_mode(unsigned mode);
unsigned adreno830_status_current_mode(void);
/* pagani-diag (S0, before anything logs): adreno830_status_diag_lines() is what the run-time lines of the test images ask, the per-second
 * line, the slot refusal and the first address past 4 GiB (ARCHITECTURE 8.8, 6.2): the switch, a diagnostic page and BootProgress's log
 * running. Without the switch they stay out of the 32 KiB events ring, whose one-time lines a loop image without the UFS log still needs. */
void adreno830_status_diag(bool on);
bool adreno830_status_current_diag(void);
bool adreno830_status_diag_lines(void);
/* Back to Idle with zeroed fields (kept: magic, version, bytes, the mode, seq); the start of a boot. */
void adreno830_status_reset(void);
void adreno830_status_begin(uint8_t stage);
void adreno830_status_step(uint16_t step);                        /* store only; no publish */
void adreno830_status_end(uint8_t stage,uint32_t elapsed_us);
void adreno830_status_stop(uint8_t stage,uint16_t reason);        /* A830ReasonStopped for pagani-gpu-stop */
void adreno830_status_fail(uint8_t stage,uint16_t step,uint16_t reason,IOReturn ior,uint64_t reg,uint64_t value,uint64_t expect);
/* Run time (thread context only: they publish). Running: S10 done ("GPU RUN ..."). Lost: a global device loss of
 * ARCHITECTURE 4.13.4 ("GPU LOST S<s>.<step> ..."; faults is counted by the caller). Recovering: a recovery re-runs stage
 * `stage`, elapsed_ms since it started ("GPU RECOVER <n> S<s> <ms>ms"; recoveries is counted by the caller). Slumber
 * (P1): "GPU SLP <s>s w<wakes> <ms>ms". */
void adreno830_status_running(void);
void adreno830_status_lost(uint8_t stage,uint16_t step,uint16_t reason,IOReturn ior);
void adreno830_status_recovering(uint8_t stage,uint32_t elapsed_ms);
void adreno830_status_slumber(uint32_t seconds,uint32_t wakes,uint32_t last_wake_ms);
/* Interrupt-safe stores (no publish; the next thread-context publish shows them). */
void adreno830_status_irq_off(uint32_t bits);                     /* A830IrqOff* */
void adreno830_status_sticky(unsigned index,uint32_t value);      /* keeps the last non-zero value */
static __attribute__((unused)) inline void adreno830_status_add32(uint32_t *counter,uint32_t n) {__atomic_fetch_add(counter,n,__ATOMIC_RELAXED);}
static __attribute__((unused)) inline void adreno830_status_add64(uint64_t *counter,uint64_t n) {__atomic_fetch_add(counter,n,__ATOMIC_RELAXED);}
/* The performance knobs S0 accepted (pagani-gpu-maxlevel, pagani-gpu-irq): kept until the next reset and written into the
 * run page's aux[0] (A830StatusKnobs) by every adreno830_status_dcvs. Store only. */
void adreno830_status_knobs(uint32_t maxlevel,uint32_t irq);
/* The DCVS thread's last valid GPU temperature (deci-degrees C): carried into the run page by the next adreno830_status_dcvs. */
void adreno830_status_temperature(int32_t deci);
/* The design profile's thermal loop (DCVS thread, once a second before the DCVS row): target, trend (A830StatusTrend*) and
 * A830StatusThermal* flags, carried into the run page's aux[3] (A830StatusThermal) by the next adreno830_status_dcvs. Store
 * only; a reset forgets it (the annibale profile never stores one: its DCVS row stays as it was). */
void adreno830_status_thermal(int32_t target_deci,uint32_t trend,uint32_t flags);
/* Bytes mapped in the GPU VM (every live BO: own, pooled, imported, scanout): carried into the MEM row by the next
 * adreno830_status_memory, so a leak of GPU memory shows as a "vm" that only grows. */
void adreno830_status_vm(uint64_t bytes);
/* The ring's queue period (DCVS thread, once a second, A830Fence::takeQueue): kept until the next reset and laid out by every
 * later publish at the end of the run page's row 3. Store only; null forgets it (row 3 goes back to its "wptr" layout). */
void adreno830_status_queue(const Adreno830StatusQueue *queue);
/* The GPU clients (DCVS thread, once a second, native_adreno_client_tick): carried into the MEM row by the next
 * adreno830_status_memory, kept until the next reset; their calls go into the meter line's window here, once. Store only; null
 * forgets them (the MEM row ends at its vm field). */
void adreno830_status_clients(const Adreno830StatusClients *clients);
/* The CP_SMMU_APERTURE outcome (A830Smmu::apertureState: 0 not run, 1 granted, 2 refused), stored by S3 for the meter line's
 * " ap<state>" (M14 P0). Store only; a reset forgets it (" ap-"). */
void adreno830_status_aperture(uint32_t state);
/* The ramoops meter line (M14 P0, ARCHITECTURE 8.8): the DCVS thread calls it once a second after storing the queue period and the
 * client figures. It folds the stored period into a window and, every Adreno830StatusMeterPeriods calls (a minute), while the overlay
 * shows a diagnostic page (pagani-gpu-status 2 or 3; the default 1 logs nothing new) and BootProgress's log runs
 * (boot_progress_trace_enabled), writes one line through boot_progress_trace when its text differs from the last one written:
 * "gpu meter rs <n>[ <avg>/<max>ms] fw <n>[ <avg>/<max>ms] n4 <n> ext <n> <busy>ms ctx <n> <max>/s poll <n>[ conn <live>/<peak> nos <n>
 * ovf <n> vmr <objects>/<spans> pf <alike>/<apart>/<undecided>/<polled>][ ca <alloc>/<map>/<free>/<import>/<submit>][ lk <conn>/<ring>/<memory>/<vm>]
 * [ im <maps>/<alias pass>/<their ms>][ vt <map ms>/<unmap ms>][ zf <MiB>/<ms>][ cs <tries>/<failed>/<BOs outside the pool>] ap<state|->", times in ms with one
 * decimal (averages to the nearest 0.1 ms, maxima up) up to ap's bracket, whole ms rounded up in the call figures (each of those
 * brackets left out while it is all 0, all of them with pagani-gpu-kopt bit 4 off), poll the window's periods whose completions were
 * seen without the fence interrupt (their rs and latencies are upper bounds, fw and n4 may be low: ARCHITECTURE 4.13.5), at most
 * Adreno830StatusMeterBytes - 1 characters (BootProgress continues a line past 200 characters in a '+' record). Nothing is drawn; thread
 * context only. */
enum : unsigned {Adreno830StatusMeterPeriods=60,Adreno830StatusMeterBytes=320};
/* The same call also writes the per-second line (2026-10-31, ARCHITECTURE 8.8), while adreno830_status_diag_lines() (pagani-diag, a
 * diagnostic page, the log running), for a second with a submission or at least Adreno830StatusSecondBurst calls into the driver: what the
 * minute's window cannot tell apart: "gpu sec rs <n>[ <longest>ms] ext <n>[ <longest>ms][ q <longest>ms d<depth>][ fw <longest>ms][ wf <longest>ms] cl <calls>[ ca
 * <alloc>/<map>/<free>/<import>/<submit>][ vt <map ms>/<unmap ms>][ im <import maps>][ pl <states> <ms>/<longest ms>][ vk <makings>
 * <ms>/<longest ms>][ cln <ms>/<longest ms>][ top <name> <calls> <class><n>...]": the service times of the second's longest render-server
 * and external job, its longest stamp to completion and the deepest ring, the longest external time ahead of a render-server job, the
 * longest fence wait, the calls of all connections, the second's longest call of each kind and VM table time, what the render server's
 * frontend did on the CPU since the last line (Adreno830StatusFrontend: pipeline states made, VkPipeline makings, surface cleans, each
 * bracket left out while it is all 0), and the process with the most calls with its classes (al mp fr im su wf cp ot, those not 0). Times
 * in ms with one decimal rounded up, the call and frontend figures in whole ms rounded up; ca, vt, im and wf need pagani-gpu-kopt bit 4,
 * vt bit 5 too. At most Adreno830StatusMeterBytes - 1 characters; a busy second's is about 120, so about 150 bytes a second through the
 * events ring, which the UFS log's rounds (sheng-log=1) keep from being lost: without that log the ring holds about three minutes of them. */
enum : unsigned {Adreno830StatusSecondBurst=1000};
void adreno830_status_meter(void);
/* The render server's report (the tunnel method, thread context): added up until a per-second line takes it; a second without a line
 * passes it on to the next. Sums saturate at 32 bits. Store only. */
void adreno830_status_frontend(const Adreno830StatusFrontend *frontend);
/* The run page inputs (DCVS thread, once a second): frequency, busy, levels and the residency of levels
 * first..first+count-1 in permille (count <= 16), and the memory row. They publish only when the text changed. */
void adreno830_status_dcvs(uint32_t mhz,uint32_t busy_permille,uint32_t gmu_level,uint32_t bus_level,uint32_t min_mhz,
                           uint32_t max_mhz,unsigned first,unsigned count,const uint16_t *residency_permille);
void adreno830_status_memory(uint32_t pool_mib,uint32_t used_mib,uint32_t imports,uint32_t coherent);
/* Pure: lays out the rows a status block shows in this mode and returns how many rows the overlay gets (0, 1 or 4).
 * Every row is NUL terminated and at most Adreno830StatusRowMax characters. Once S0 accepted the profile (profile_set),
 * row 0 ends with " p<profile>" (p1 annibale, p0 design) in every state, as long as the row has room for it: only the
 * longest FAIL and RUN rows (64-66 characters) leave it out. The RUN row then adds the performance knobs of the run page
 * (" m<n>", " i<1|0>"), each when it fits whole. */
unsigned adreno830_status_format(const Adreno830Status *status,char rows[Adreno830StatusRows][Adreno830StatusRowBytes],unsigned mode);
/* The same with the ring's queue period (null: exactly the layout above). Only the run page's rows 2 and 3 change. Row 3: "IRQ
 * <n> wait <n> to <n> late <n> | q <avg>/<max>ms d<depth> s<slow>" (wptr left out; it stays in the block); the four counters
 * take at most 6, 6, 5 and 4 characters (in full while they fit, then in k, M, ... rounded down) and avg <= 999, max <= 9999,
 * depth and slow <= 999, so the worst case is exactly 66 characters. avg is rounded to the nearest ms, max up (a period
 * whose max reads 16ms has no slow completion). " sw<contexts>" (<= 9999) follows when the period entered a new context and the
 * row has room for it whole. Row 2 (MEM): " fw<fw max>ms/<n4>" after " vm" while fw max is not 0 (fw max rounded up, <= 9999;
 * n4 <= 999: at most 13 characters, so the row stays within 66 and the client figures take what is left). */
unsigned adreno830_status_format(const Adreno830Status *status,char rows[Adreno830StatusRows][Adreno830StatusRowBytes],unsigned mode,
                                 const Adreno830StatusQueue *queue);
/* The same with the GPU clients as well (null: the layout above). Only the run page's MEM row changes: after " vm <MiB>" (and the
 * queue period's " fw...") it ends with " sc<MiB>" (own BOs outside the BO pool, while not 0 and while it fits whole) and the largest
 * client " <name>:<MiB>" or " <name>:<own>+<imports>" ("~" before the name for an orphan), the name cut to the room left and the field
 * left out whole below three characters of it, so the row stays within 66 characters with every field whole. */
unsigned adreno830_status_format(const Adreno830Status *status,char rows[Adreno830StatusRows][Adreno830StatusRowBytes],unsigned mode,
                                 const Adreno830StatusQueue *queue,const Adreno830StatusClients *clients);
/* Lays out adreno830_status.rows; when the text changed, seq += 1, (mode != 0) the rows go to boot_progress_gpu_rows
 * and the registry property is refreshed. Thread context only. */
void adreno830_status_publish(void);
/* Short overlay name of a stage (INPUTS, POWER, ...), and the long name used in the boot stage history. */
const char *adreno830_stage_name(uint8_t stage);
const char *adreno830_stage_title(uint8_t stage);
#endif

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

/* Input: references/UniXNU-Adreno830/NativeAdrenoPwrup.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_PWRUP_H
#define NATIVE_ADRENO_PWRUP_H
#include <IOKit/IOTypes.h>
#include <stddef.h>
#include <stdint.h>

/* The power-up register list CP_ME_INIT points the CP at (ARCHITECTURE 4.9, 4.11 step 10, 4.17 P2). The layout is Linux
 * struct cpu_gpu_lock: three u32 lock words (gpu_req, cpu_req, turn; written 0), {u8 ifpc_list_len, u8 preemption_list_len,
 * u16 dynamic_list_len}, then {offset, value} pairs of the IFPC list, pairs of the IFPC+preemption list, and the dynamic list
 * of 12-byte triplets {aperture = pipe << 12, offset, value} (Gen8 concurrent binning: the CP selects the pipe before it
 * restores the register, which CP_ME_INIT announces with BIT(31) of its last word). Values must come from register reads
 * at bring-up (A830Cp::patchPwrup, the a8xx_patch_pwrup_reglist equivalent); these functions never read MMIO and never
 * invent a value. Capacity and count limits are checked before any byte is written. */
struct NativeAdrenoPwrupCounts {
    uint32_t ifpc;
    uint32_t preemption;
    uint32_t dynamic;
};
/* The lists with their current values (A830HwInit.h holds the register lists; A830Cp::patchPwrup reads the values). */
struct A830PwrupTables {
    const uint32_t *ifpc_regs,*ifpc_values;uint32_t ifpc_count;            /* A830HwInitIfpc */
    const uint32_t *pwrup_regs,*pwrup_values;uint32_t pwrup_count;         /* A830HwInitPwrup */
    const uint32_t *dynamic;uint32_t dynamic_count;                        /* triplets {pipe << 12, offset, value} */
};
class NativeAdrenoPwrup final {
    NativeAdrenoPwrup()=delete;
public:
    enum : size_t {HeaderBytes=16,PairBytes=8,TripletBytes=12};
    static size_t requiredBytes(const NativeAdrenoPwrupCounts &);
    /* regs/values are parallel arrays; dynamic triplets are {aperture, offset, value} in that order. out receives the exact
     * byte image; *written its length on success. */
    static IOReturn pack(const NativeAdrenoPwrupCounts &,
        const uint32_t *ifpc_regs,const uint32_t *ifpc_values,
        const uint32_t *preemption_regs,const uint32_t *preemption_values,
        const uint32_t *dynamic_triplets,uint8_t *out,size_t capacity,size_t *written);
    /* The Gen8 list (Linux a8xx_patch_pwrup_reglist layout) into page[0..bytes): the image, then zeros to the end of the page
     * so stale entries from an earlier list can never follow it. Every dynamic triplet must carry a pipe in [1,7] << 12 and
     * nothing else in its aperture word. written (optional) receives the image length. */
    static IOReturn buildGen8(const A830PwrupTables &,void *page,size_t bytes,size_t *written=nullptr);
};
/* The pre-Gen8 name of the packer. */
using NativeAdrenoPwrupList=NativeAdrenoPwrup;
#endif

#include <IOKit/IOLib.h>
#include <string.h>

/* Order: Linux hw_init (a8xx_gpu.c), a8xx_cp_init, a8xx_set_hwcg, a8xx_patch_pwrup_reglist, a8xx_bus_clear_pending_transactions;
 * values: KGSL gen8_start/gen8_rb_start/gen8_cp_init_cmds/gen8_hwcg_set and the generated A830HwInit.h (ARCHITECTURE 4.8-4.11).
 * The annibale profile follows the sequences the REDMI K90 port proved (annibale kernel-sequences 9.2, 9.4, 9.7). Only
 * numeric facts are taken from those sources; the code is this driver's own. */


namespace {
enum : uint32_t {
    ApertureUnknown=0xffffffffu,
    SqeStatCount=16,
    PwrupPage=4096,
    P2sPolls=A830_T_CGC_P2S_US,       /* 10 polls, 1 us apart */
    SpinPolls=100,                    /* GBIF halt: 100 x 1 us spins before 100 us sleeps */
    PipeFirst=A8XX_PIPE_BR,PipeLast=A8XX_PIPE_DDE_BV,
    /* The annibale profile (kernel-sequences 9.2 row 34, 9.4, 9.7). */
    AnnibaleRbbmErrors=0x33C002C2u,   /* RBBM_INT_0_STATUS bits 1,6,7,9,22,23,24,25,28,29 (A8XX_INT_ERRORS without CP_SW) */
    AnnibaleCpErrors=A830_CP_INTERRUPT_STATUS_MASK_GLOBAL_VALUE,   /* CP_INTERRUPT_STATUS_GLOBAL: BR..DDE_BV faults */
    AnnibaleCxBusy=1u<<23,            /* GMUAO GPU_CX_BUSY_STATUS: clears when the GPU is idle (measured on the A830) */
    AnnibaleInitUs=200000,            /* the CP_ME_INIT wait: 2000 polls of 100 us */
    AnnibaleP2sPolls=3,               /* HWCG: P2S polled 3 times, 1 us before each */
    CpSqeIcacheCntlPipe=0x008B0u,     /* CP_SQE_ICACHE_CNTL_PIPE (Mesa a8xx), annibale's timeout dump */
    SgfsrDword=uint32_t((A830_SMMU_PHYS+A830_SMMU_GR0_SGFSR-A830_GPU_PHYS)/4),   /* sGFSR as a GPU-space dword (failure reg) */
};
static_assert(AnnibaleRbbmErrors==(A8XX_INT_ERRORS&~A8XX_RBBM_INT_0_CP_SW),"annibale's GPU error mask");
static_assert(AnnibaleInitUs/A830_POLL_STEP_US==2000,"annibale waits 2000 rounds for CP_ME_INIT");
static_assert(A830_GPU_PHYS+4ull*SgfsrDword==0x03DA0048ull,"sGFSR");
/* The pipes S6 programs per pipe (Linux hw_init and a8xx_nonctxt_config skip LPAC: no LPAC queue). */
bool hwInitPipe(uint32_t pipe) {return pipe!=A8XX_PIPE_LPAC && pipe<=A8XX_PIPE_DDE_BV;}
static_assert(A830_HWINIT_PWRUP_COUNT<=255 && A830_HWINIT_IFPC_COUNT<=255 && A830_HWINIT_DYN_TRIPLETS<=0xffff,
              "the cpu_gpu_lock length fields");
static_assert(size_t(NativeAdrenoPwrup::HeaderBytes)+(A830_HWINIT_PWRUP_COUNT+A830_HWINIT_IFPC_COUNT)*size_t(NativeAdrenoPwrup::PairBytes)+
              A830_HWINIT_DYN_TRIPLETS*size_t(NativeAdrenoPwrup::TripletBytes)<=size_t(PwrupPage),"the power-up list fits its page");
}

A830HwInitConfig A830HwInitDefaults()
{
    A830HwInitConfig config{};
    config.ubwc_mode=A830_UBWC_VERSION;config.highest_bank_bit=A830_HIGHEST_BANK_BIT;
    config.min_access_length=A830_MIN_ACCESS_LENGTH;config.gmem_base=A830_GMEM_BASE;config.uche_trap_base=A830_UCHE_TRAP_ADDR;
    config.llcc_scid=0;
    return config;
}

IOReturn A830Cp::fail(uint16_t step,uint16_t reason,uint32_t reg,uint64_t value,uint64_t expect,IOReturn result)
{
    failure_={step,reason,reg?A830_GPU_REG_PHYS(reg):0,value,expect};
    return result;
}
IOReturn A830Cp::write(uint16_t step,uint32_t reg,uint32_t value)
{
    if(!io_.write32(io_.cookie,reg,value))return kIOReturnSuccess;
    io_error_=true;
    return fail(step,A830ReasonUnexpectedState,reg,value,0,kIOReturnIOError);
}
IOReturn A830Cp::read(uint16_t step,uint32_t reg,uint32_t *value)
{
    *value=0;
    if(!io_.read32(io_.cookie,reg,value))return kIOReturnSuccess;
    io_error_=true;
    return fail(step,A830ReasonUnexpectedState,reg,0,0,kIOReturnIOError);
}
IOReturn A830Cp::write64(uint16_t step,uint32_t reg,uint64_t value)
{
    const IOReturn status=write(step,reg,uint32_t(value));
    return status?status:write(step,reg+1,uint32_t(value>>32));
}
IOReturn A830Cp::barrier(uint16_t step)
{
    if(!io_.barrier(io_.cookie))return kIOReturnSuccess;
    io_error_=true;
    return fail(step,A830ReasonUnexpectedState,0,0,0,kIOReturnIOError);
}
/* annibale's checked write: the write, a barrier, then the register must read back what was written. */
IOReturn A830Cp::writeChecked(uint16_t step,uint32_t reg,uint32_t value)
{
    IOReturn s=write(step,reg,value);
    if(!s)s=barrier(step);
    uint32_t seen=0;
    if(!s)s=read(step,reg,&seen);
    if(!s && seen!=value)s=fail(step,A830ReasonReadback,reg,seen,value,kIOReturnIOError);
    return s;
}
/* CP_APERTURE_CNTL_HOST = pipe << 12 (slice 0, no slice select), skipped when it already holds that value; a barrier
 * follows so the pipe access after it is routed by it (KGSL gen8_host_aperture_set). The annibale profile reads every
 * aperture write back and stops when it differs (annibale gpu_aperture). */
IOReturn A830Cp::aperture(uint16_t step,uint32_t pipe)
{
    const uint32_t value=A8XX_CP_APERTURE_CNTL_HOST_PIPE(pipe);
    if(value==aperture_)return kIOReturnSuccess;
    aperture_=ApertureUnknown;
    IOReturn status=kIOReturnSuccess;
    if(adreno830_annibale())status=writeChecked(step,A8XX_CP_APERTURE_CNTL_HOST,value);   /* write, barrier, read-back */
    else if(!(status=write(step,A8XX_CP_APERTURE_CNTL_HOST,value)))status=barrier(step);
    if(!status)aperture_=value;
    return status;
}
IOReturn A830Cp::pipeWrite(uint16_t step,uint32_t pipe,uint32_t reg,uint32_t value)
{
    const IOReturn status=aperture(step,pipe);
    return status?status:write(step,reg,value);
}
IOReturn A830Cp::pipeRead(uint16_t step,uint32_t pipe,uint32_t reg,uint32_t *value)
{
    *value=0;
    const IOReturn status=aperture(step,pipe);
    return status?status:read(step,reg,value);
}
/* The device MMIO lock; entering it forgets the cached aperture, so the first pipe access of every locked operation writes
 * CP_APERTURE_CNTL_HOST even after a GX power cycle reset the register behind the cache. */
void A830Cp::lock()
{
    if(io_.lock)io_.lock(io_.cookie);
    aperture_=ApertureUnknown;
}
void A830Cp::unlock()
{
    if(io_.unlock)io_.unlock(io_.cookie);
}
uint64_t A830Cp::now() const {return io_.now_us(io_.cookie);}

IOReturn A830Cp::attach(const A830CpIo *io,NativeAdrenoRing *ring,const A830CpSmmu *smmu)
{
    if(attached_)return kIOReturnBusy;
    if(!io || !io->write32 || !io->read32 || !io->barrier || !io->sleep_us || !io->now_us || !ring ||
        (io->lock==nullptr)!=(io->unlock==nullptr) || (smmu && (!smmu->lpacRoute || !smmu->recordSticky)))return kIOReturnBadArgument;
    io_=*io;
    if(!io_.delay_us)io_.delay_us=io_.sleep_us;
    smmu_=smmu?*smmu:A830CpSmmu{};
    ring_=ring;failure_={};stall_={};record_={};
    aperture_=ApertureUnknown;gmem_protect_=0;pwrup_patched_=false;io_error_=false;secure_=true;
    attached_=true;
    return kIOReturnSuccess;
}
void A830Cp::setHealth(const A830CpHealth *health)
{
    health_=health?*health:A830CpHealth{};
}
/* annibale's status check (gpu_status_ok; kernel-sequences 9.2 row 34): no fault on the GMU side (A830CpHealth), no GPU
 * error bit in RBBM_INT_0_STATUS, no pipe fault in CP_INTERRUPT_STATUS_GLOBAL; any of them is fatal at once. */
IOReturn A830Cp::checkStatus(uint16_t step)
{
    if(health_.gmu_fault) {
        const int fault=health_.gmu_fault(health_.cookie);
        if(fault)return fail(step,A830ReasonGmuFault,0,uint32_t(fault),0,kIOReturnIOError);
    }
    uint32_t irq=0,cp=0;
    IOReturn s=read(step,A8XX_RBBM_INT_0_STATUS,&irq);
    if(!s)s=read(step,A8XX_CP_INTERRUPT_STATUS_GLOBAL,&cp);
    if(s)return s;
    stall_.int0_status=irq;stall_.global_status=cp;
    if(irq&AnnibaleRbbmErrors)
        return fail(step,(irq&A8XX_RBBM_INT_0_HANG_DETECT)?A830ReasonHang:A830ReasonCpFault,A8XX_RBBM_INT_0_STATUS,irq,0,
                    kIOReturnIOError);
    if(cp&AnnibaleCpErrors)return fail(step,A830ReasonCpFault,A8XX_CP_INTERRUPT_STATUS_GLOBAL,cp,0,kIOReturnIOError);
    return kIOReturnSuccess;
}
/* annibale's sGFSR sample through A830CpHealth (0 without the hook); a read that does not complete is fatal. */
IOReturn A830Cp::globalFault(uint16_t step,uint32_t *sgfsr)
{
    *sgfsr=0;
    if(!health_.global_fault || !health_.global_fault(health_.cookie,sgfsr))return kIOReturnSuccess;
    *sgfsr=0;
    return fail(step,A830ReasonSmmuFault,SgfsrDword,0,0,kIOReturnIOError);
}

/* ARCHITECTURE 4.8, steps 1-17 (Linux hw_init order, KGSL gen8_start values). The annibale profile writes the subset annibale
 * proved, in its order (kernel-sequences 9.2 rows 1-31, the direct ring; section 14 row 29): the halt releases read back
 * strictly, RBBM_INT_0_MASK = 0 right after them, steps 3-15 without the eight extra writes of the design (UCHE CCHE trap and
 * write-through bases, RBBM and slice perfcounter enables, CP_PERFCTR_CP_SEL[0], bicubic TABLE_0, the GMEM save/restore
 * enable, RBBM_INT_CLEAR_CMD), the CP global mask, the SECVID range last. Step 9a follows config.llcc_scid in both profiles
 * (0 unless pagani-gpu-llcc=1 activated the slices). */
IOReturn A830Cp::initLocked(const A830HwInitConfig &config)
{
    IOReturn s=kIOReturnSuccess;
    uint32_t value=0;
    const bool annibale=adreno830_annibale();
#define A830_TRY(expr) do {if((s=(expr)))return s;} while(0)
    /* 1. Aperture to 0 (forced), then the GBIF halts cleared in case GX was not collapsed; each cleared halt read back once
     *    (design: recorded, Linux's posting read; annibale: after a barrier, and it must be 0). */
    A830_TRY(aperture(A830CpStepClearHalt,A8XX_PIPE_NONE));
    const uint32_t halts[2]={A8XX_GBIF_HALT,A8XX_RBBM_GBIF_HALT};
    uint32_t *const halted[2]={&record_.gbif_halt,&record_.rbbm_gbif_halt};
    for(unsigned i=0;i<2;++i) {
        A830_TRY(write(A830CpStepClearHalt,halts[i],0));
        if(annibale)A830_TRY(barrier(A830CpStepClearHalt));
        A830_TRY(read(A830CpStepClearHalt,halts[i],halted[i]));
        if(annibale && *halted[i])return fail(A830CpStepClearHalt,A830ReasonReadback,halts[i],*halted[i],0,kIOReturnIOError);
    }
    /* annibale: every GPU interrupt masked before anything else, its waits poll (9.2 row 3; section 14 rows 29, 36). */
    if(annibale)A830_TRY(write(A830CpStepIrqMasks,A8XX_RBBM_INT_0_MASK,0));
    /* 2. No secure rendering: the trusted range off (Linux; KGSL would program its secure window). annibale writes it last. */
    auto secvid=[&]()->IOReturn {
        IOReturn r=write(A830CpStepSecvid,A8XX_RBBM_SECVID_TSB_CNTL,0);
        if(!r)r=write64(A830CpStepSecvid,A8XX_RBBM_SECVID_TSB_TRUSTED_BASE,0);
        return r?r:write(A830CpStepSecvid,A8XX_RBBM_SECVID_TSB_TRUSTED_SIZE,0);
    };
    if(!annibale)A830_TRY(secvid());
    /* 3. Every block counts into the GPU busy counter. */
    A830_TRY(write(A830CpStepBusyMask,A8XX_RBBM_PERFCTR_GPU_BUSY_MASKED,A830_RBBM_PERFCTR_GPU_BUSY_MASKED_VALUE));
    /* 4. The GMEM window as UCHE and SP see it (64 MiB). */
    A830_TRY(write64(A830CpStepGmemRange,A8XX_UCHE_CCHE_GC_GMEM_RANGE_MIN,config.gmem_base));
    A830_TRY(write64(A830CpStepGmemRange,A8XX_SP_HLSQ_GC_GMEM_RANGE_MIN,config.gmem_base));
    /* 5. The UCHE trap region one page below the top of the 49-bit space; write-through base = trap base (no L2 bypass).
     *    The CCHE copies are the design's only. */
    A830_TRY(write64(A830CpStepTrapBase,A8XX_UCHE_TRAP_BASE,config.uche_trap_base));
    A830_TRY(write64(A830CpStepTrapBase,A8XX_UCHE_WRITE_THRU_BASE,config.uche_trap_base));
    if(!annibale) {
        A830_TRY(write64(A830CpStepTrapBase,A8XX_UCHE_CCHE_TRAP_BASE,config.uche_trap_base));
        A830_TRY(write64(A830CpStepTrapBase,A8XX_UCHE_CCHE_WRITE_THRU_BASE,config.uche_trap_base));
    }
    /* 6. Performance counters on, the IFPC countable on GMU XOCLK_1, CP counter 0 counts cycles (annibale: XOCLK_1 only). */
    if(!annibale) {
        A830_TRY(write(A830CpStepCounters,A8XX_RBBM_PERFCTR_CNTL,A830_RBBM_PERFCTR_CNTL_VALUE));
        A830_TRY(write(A830CpStepCounters,A8XX_RBBM_SLICE_PERFCTR_CNTL,A830_RBBM_PERFCTR_CNTL_VALUE));
    }
    A830_TRY(write(A830CpStepCounters,A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_1,A830_GMU_PWRCNT_XOCLK1_IFPC));
    if(!annibale)A830_TRY(write(A830CpStepCounters,A8XX_CP_PERFCTR_CP_SEL(0),A830_CP_PERFCTR_CP_SEL0_VALUE));
    /* 7. UBWC (ARCHITECTURE 4.14.3; KGSL gen8_start encoding): BV and BR GRAS, BR RB, then the global SP/TPL1 copies. */
    {
        uint32_t mode=0,amsbc=0,rgb565=0,fp16=0,rgba8888=0;
        switch(config.ubwc_mode) {
        case 5:amsbc=1;rgb565=1;mode=4;break;
        case 4:amsbc=1;rgb565=1;fp16=1;rgba8888=1;mode=2;break;
        case 3:amsbc=1;mode=1;break;
        default:break;
        }
        const uint32_t hbb=config.highest_bank_bit-13,hbbLo=hbb&3,hbbHi=(hbb>>2)&1,mal=config.min_access_length==64?1:0;
        const uint32_t gras=(hbb&0xf)<<5,ccu=hbbHi<<3|hbbLo<<1,
            cmp=mode<<15|rgba8888<<4|fp16<<3|rgb565<<2|amsbc<<1|mal,
            sp=hbbHi<<10|A830_UBWC_UAVFLAGPRD_INV<<4|mal<<3|hbbLo<<1,tpl1=hbbHi<<4|mal<<3|hbbLo<<1;
        A830_TRY(pipeWrite(A830CpStepUbwc,A8XX_PIPE_BV,A8XX_GRAS_NC_MODE_CNTL,gras));
        A830_TRY(pipeWrite(A830CpStepUbwc,A8XX_PIPE_BR,A8XX_GRAS_NC_MODE_CNTL,gras));
        A830_TRY(pipeWrite(A830CpStepUbwc,A8XX_PIPE_BR,A8XX_RB_CCU_NC_MODE_CNTL,ccu));
        A830_TRY(pipeWrite(A830CpStepUbwc,A8XX_PIPE_BR,A8XX_RB_CMP_NC_MODE_CNTL,cmp));
        A830_TRY(aperture(A830CpStepUbwc,A8XX_PIPE_NONE));
        A830_TRY(write(A830CpStepUbwc,A8XX_SP_NC_MODE_CNTL,sp));
        A830_TRY(write(A830CpStepUbwc,A8XX_TPL1_NC_MODE_CNTL,tpl1));
    }
    /* 8. Bicubic filter weights 0..19 (annibale: 1..19, TABLE_0 is never written). */
    for(uint32_t i=annibale?1:0;i<A830_HWINIT_BICUBIC_COUNT;++i)
        A830_TRY(write(A830CpStepBicubic,A8XX_TPL1_BICUBIC_WEIGHTS_TABLE(i),A830HwInitBicubic[i]));
    /* 9. UCHE client prefetch. */
    A830_TRY(write(A830CpStepClientPf,A8XX_UCHE_CLIENT_PF,A830_UCHE_CLIENT_PF_VALUE));
    /* 9a. (M11) the GPU blocks' LLCC sub-cache id, only when the GPU slice is active (KGSL _llc_configure_gpu_scid);
     *     rewritten at every GX power-up because these registers do not survive it. */
    if(config.llcc_scid) {
        A830_TRY(write(A830CpStepScache,A8XX_GBIF_SCACHE_CNTL1,A8XX_GBIF_SCACHE_CNTL1_SCID(config.llcc_scid)));
        A830_TRY(write(A830CpStepScache,A8XX_GBIF_SCACHE_CNTL0,A8XX_GBIF_SCACHE_CNTL0_SCID(config.llcc_scid)));
    }
    /* 10. The non-context table pipe by pipe: PIPE_NONE entries with the aperture at 0, then BR, BV, AQE0/1, DDE_BR/BV. */
    for(uint32_t pipe=A8XX_PIPE_NONE;pipe<=A8XX_PIPE_DDE_BV;++pipe) {
        if(!hwInitPipe(pipe))continue;
        for(uint32_t i=0;i<A830_HWINIT_NONCTXT_COUNT;++i) {
            const A830HwInitPipeReg &entry=A830HwInitNonctxt[i];
            if(!(entry.pipes&A830_HWINIT_PIPE(pipe)))continue;
            if(entry.offset==A8XX_RB_GC_GMEM_PROTECT)gmem_protect_=entry.value;
            A830_TRY(pipeWrite(A830CpStepNonctxt,pipe,entry.offset,entry.value));
        }
    }
    A830_TRY(aperture(A830CpStepNonctxt,A8XX_PIPE_NONE));
    /* 11. Hardware hang detection: enable bit 30 with 0xCFFFFF cycles; the slice copy enabled. */
    A830_TRY(write(A830CpStepHangDetect,A8XX_RBBM_INTERFACE_HANG_INT_CNTL,A830_RBBM_INTERFACE_HANG_INT_CNTL_VALUE));
    A830_TRY(write(A830CpStepHangDetect,A8XX_RBBM_SLICE_INTERFACE_HANG_INT_CNTL,A830_RBBM_SLICE_INTERFACE_HANG_INT_CNTL_VALUE));
    /* 12. GMU counter 0 counts GPU busy (DCVS input), the power counters on (also written in the OOB window, 4.7.8). */
    A830_TRY(write(A830CpStepGmuCounters,A8XX_GMUAO_GPU_CX_BUSY_MASK,A830_GMU_CX_BUSY_MASK_VALUE));
    A830_TRY(read(A830CpStepGmuCounters,A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_0,&value));
    A830_TRY(write(A830CpStepGmuCounters,A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_0,
                   (value&~A830_GMU_PWRCNT_SELECT_MASK)|A830_GMU_PWRCNT_XOCLK0_GPU_BUSY));
    A830_TRY(write(A830CpStepGmuCounters,A8XX_GMUCX_POWER_COUNTER_ENABLE,A830_GMU_POWER_COUNTER_ENABLE_VALUE));
    /* 13. CP register protection: BR and BV control, the global table (0..46 and 63), the last span on CP_PROTECT_PIPE[15]. */
    A830_TRY(pipeWrite(A830CpStepProtect,A8XX_PIPE_BR,A8XX_CP_PROTECT_CNTL_PIPE,A830_CP_PROTECT_CNTL_VALUE));
    A830_TRY(pipeWrite(A830CpStepProtect,A8XX_PIPE_BV,A8XX_CP_PROTECT_CNTL_PIPE,A830_CP_PROTECT_CNTL_VALUE));
    A830_TRY(aperture(A830CpStepProtect,A8XX_PIPE_NONE));
    for(uint32_t i=0;i<A830_HWINIT_PROTECT_COUNT;++i)
        A830_TRY(write(A830CpStepProtect,A8XX_CP_PROTECT_GLOBAL(A830HwInitProtectRegs[i].index),A830HwInitProtectRegs[i].value));
    A830_TRY(pipeWrite(A830CpStepProtect,A8XX_PIPE_BR,A8XX_CP_PROTECT_PIPE(15),A830_HWINIT_PROTECT_LAST_VALUE));
    A830_TRY(pipeWrite(A830CpStepProtect,A8XX_PIPE_BV,A8XX_CP_PROTECT_PIPE(15),A830_HWINIT_PROTECT_LAST_VALUE));
    A830_TRY(aperture(A830CpStepProtect,A8XX_PIPE_NONE));
    /* 14. GMEM save/restore for preemption (Linux writes it unconditionally; harmless without preemption). Not annibale's. */
    if(!annibale) {
        A830_TRY(pipeWrite(A830CpStepGmemSaveRestore,A8XX_PIPE_BR,A8XX_RB_CONTEXT_SWITCH_GMEM_SAVE_RESTORE_ENABLE,
                           A830_RB_CONTEXT_SWITCH_GMEM_SAVE_RESTORE_VALUE));
        A830_TRY(aperture(A830CpStepGmemSaveRestore,A8XX_PIPE_NONE));
    }
    /* 15. Per pipe: privileged CP accesses (BR also the crash dumper), the software and hardware fault interrupt masks. */
    for(uint32_t pipe=PipeFirst;pipe<=PipeLast;++pipe) {
        if(!hwInitPipe(pipe))continue;
        A830_TRY(pipeWrite(A830CpStepPipeMasks,pipe,A8XX_CP_APRIV_CNTL_PIPE,pipe==A8XX_PIPE_BR?A830_CP_APRIV_BR_VALUE:A830_CP_APRIV_VALUE));
        A830_TRY(pipeWrite(A830CpStepPipeMasks,pipe,A8XX_CP_INTERRUPT_STATUS_MASK_PIPE,A830_CP_INTERRUPT_STATUS_MASK_PIPE_VALUE));
        A830_TRY(pipeWrite(A830CpStepPipeMasks,pipe,A8XX_CP_HW_FAULT_STATUS_MASK_PIPE,A830_CP_HW_FAULT_STATUS_MASK_PIPE_VALUE));
    }
    A830_TRY(aperture(A830CpStepPipeMasks,A8XX_PIPE_NONE));
    /* 16. Interrupts: stale status cleared, the CP global and RBBM masks set. GIC 332 is wired only in S8, so a level here
     *     stays pending inside the GPU. annibale: the CP global mask only (RBBM_INT_0_MASK stays 0, nothing is cleared),
     *     then the SECVID range of step 2. */
    if(!annibale)A830_TRY(write(A830CpStepIrqMasks,A8XX_RBBM_INT_CLEAR_CMD,0xffffffffu));
    A830_TRY(write(A830CpStepIrqMasks,A8XX_CP_INTERRUPT_STATUS_MASK_GLOBAL,A830_CP_INTERRUPT_STATUS_MASK_GLOBAL_VALUE));
    if(!annibale)A830_TRY(write(A830CpStepIrqMasks,A8XX_RBBM_INT_0_MASK,A8XX_INT_MASK));
    else A830_TRY(secvid());
    /* 17. CP_SMMU_APERTURE is the SCM call of S3 (and of the recovery), not a register here. */
    return barrier(A830CpStepIrqMasks);
#undef A830_TRY
}
IOReturn A830Cp::hwInit(const A830HwInitConfig &config)
{
    if(!attached_)return kIOReturnNotReady;
    if(config.highest_bank_bit<13 || config.highest_bank_bit>20 ||
        (config.min_access_length!=32 && config.min_access_length!=64) || !config.gmem_base || (config.gmem_base&0xfff) ||
        (config.uche_trap_base&0xfff) || config.llcc_scid>0x3f)
        return fail(A830CpStepClearHalt,A830ReasonArgument,0,config.highest_bank_bit,A830_HIGHEST_BANK_BIT,kIOReturnBadArgument);
    io_error_=false;
    lock();
    IOReturn status=initLocked(config);
    if(status) {
        const A830CpFailure first=failure_;
        (void)aperture(A830CpStepClearHalt,A8XX_PIPE_NONE);   /* best effort: never leave a pipe selected */
        failure_=first;                                       /* the report keeps the failure that stopped hw_init */
    }
    unlock();
    /* annibale: hw_init ends with its status check (9.2 row 34); global registers and the GMU hook, so outside the lock. */
    if(!status && adreno830_annibale())status=checkStatus(A830CpStepHealth);
    if(!status) {++record_.hw_inits;secure_=true;}
    return status;
}
void A830Cp::writePipe(uint8_t pipe,uint32_t reg,uint32_t value)
{
    if(!attached_ || pipe>A8XX_PIPE_DDE_BV)return;
    lock();
    if(!pipeWrite(A830CpStepNonctxt,pipe,reg,value))(void)aperture(A830CpStepNonctxt,A8XX_PIPE_NONE);
    unlock();
}
IOReturn A830Cp::readPipe(uint8_t pipe,uint32_t reg,uint32_t *value)
{
    if(!value)return kIOReturnBadArgument;
    *value=0;
    if(!attached_)return kIOReturnNotReady;
    if(pipe>A8XX_PIPE_DDE_BV)return kIOReturnBadArgument;
    lock();
    IOReturn status=pipeRead(A830CpStepNonctxt,pipe,reg,value);
    const IOReturn back=aperture(A830CpStepNonctxt,A8XX_PIPE_NONE);
    unlock();
    return status?status:back;
}

IOReturn A830Cp::loadMicrocode(uint64_t sqe_iova,uint64_t aqe_iova)
{
    if(!attached_)return kIOReturnNotReady;
    if(!sqe_iova || (sqe_iova&4095) || sqe_iova>=(1ull<<48) || (aqe_iova&4095) || aqe_iova>=(1ull<<48))
        return fail(A830CpStepMicrocode,A830ReasonArgument,A8XX_CP_SQE_INSTR_BASE,sqe_iova,A830_GPU_VA_SQE,kIOReturnBadArgument);
    if(adreno830_annibale()) {
        /* annibale (9.2 rows 35-36, gpu_ucode_base): each base written, a barrier, both halves read back equal. */
        auto base=[this](uint32_t reg,uint64_t iova)->IOReturn {
            IOReturn r=write64(A830CpStepMicrocode,reg,iova);
            if(!r)r=barrier(A830CpStepMicrocode);
            for(uint32_t half=0;!r && half<2;++half) {
                const uint32_t want=uint32_t(iova>>(32*half));
                uint32_t seen=0;
                r=read(A830CpStepMicrocode,reg+half,&seen);
                if(!r && seen!=want)r=fail(A830CpStepMicrocode,A830ReasonReadback,reg+half,seen,want,kIOReturnIOError);
            }
            return r;
        };
        const IOReturn sqe=base(A8XX_CP_SQE_INSTR_BASE,sqe_iova);
        return sqe || !aqe_iova?sqe:base(A8XX_CP_AQE_INSTR_BASE_0,aqe_iova);
    }
    IOReturn status=write64(A830CpStepMicrocode,A8XX_CP_SQE_INSTR_BASE,sqe_iova);
    if(!status && aqe_iova)status=write64(A830CpStepMicrocode,A8XX_CP_AQE_INSTR_BASE_0,aqe_iova);
    return status?status:barrier(A830CpStepMicrocode);
}
/* KGSL gen8_rb_start order: the BR and BV read pointer shadows, the control word, the base. CP_RB_RPTR and CP_RB_WPTR are then
 * only recorded: KGSL never checks the hardware pointers here (ARCHITECTURE 4.9, 10 #1).
 * annibale (kernel-sequences 9.7 steps 3-4; section 14 row 32): the pointers are read first and must both be 0 (a cold CP),
 * then the base, the control word and the BR and BV shadow addresses, every half written, fenced and read back equal. */
IOReturn A830Cp::startRing(uint64_t ring_iova,uint64_t ring_bytes,uint64_t memptrs_iova)
{
    if(!attached_ || !ring_->attached())return kIOReturnNotReady;
    if(ring_iova!=ring_->ringIova() || ring_bytes!=ring_->ringBytes() || memptrs_iova!=ring_->memptrsIova())
        return fail(A830CpStepRing,A830ReasonArgument,A8XX_CP_RB_BASE,ring_iova,ring_->ringIova(),kIOReturnBadArgument);
    if(ring_->writeIndex() || ring_->poisoned())   /* only a fresh ring (attach, or recover after a reset) */
        return fail(A830CpStepRing,A830ReasonUnexpectedState,A8XX_CP_RB_WPTR,ring_->writeIndex(),0,kIOReturnNotReady);
    uint32_t log2=0;
    for(uint64_t q=ring_bytes/8;q>1;q>>=1)++log2;
    uint32_t block=0;
    for(uint32_t q=A830_RING_BLOCK_BYTES/8;q>1;q>>=1)++block;
    const NativeAdrenoRingRegs &regs=ring_->regs();
    const uint32_t cntl=A8XX_CP_RB_CNTL_BUFSZ(log2)|A8XX_CP_RB_CNTL_BLKSZ(block);
    const uint64_t rptr=memptrs_iova+A830_MEMPTRS_RPTR,bv=memptrs_iova+A830_MEMPTRS_BV_RPTR;
    IOReturn s=kIOReturnSuccess;
    if(adreno830_annibale()) {
        s=read(A830CpStepRing,regs.rptr,&record_.rptr_at_start);
        if(!s)s=read(A830CpStepRing,regs.wptr,&record_.wptr_at_start);
        if(s)return s;
        if(record_.rptr_at_start || record_.wptr_at_start)
            return fail(A830CpStepRing,A830ReasonUnexpectedState,record_.rptr_at_start?regs.rptr:regs.wptr,
                        record_.rptr_at_start|uint64_t(record_.wptr_at_start)<<32,0,kIOReturnNotReady);
        const uint32_t sequence[7][2]={{regs.base,uint32_t(ring_iova)},{regs.base+1,uint32_t(ring_iova>>32)},{regs.cntl,cntl},
            {regs.rptr_addr,uint32_t(rptr)},{regs.rptr_addr+1,uint32_t(rptr>>32)},
            {regs.bv_rptr_addr,uint32_t(bv)},{regs.bv_rptr_addr+1,uint32_t(bv>>32)}};
        const uint32_t count=regs.bv_rptr_addr?7:5;
        for(uint32_t i=0;!s && i<count;++i)s=writeChecked(A830CpStepRing,sequence[i][0],sequence[i][1]);
        return s;
    }
    s=write64(A830CpStepRing,regs.rptr_addr,rptr);
    if(!s && regs.bv_rptr_addr)s=write64(A830CpStepRing,regs.bv_rptr_addr,bv);
    if(!s)s=write(A830CpStepRing,regs.cntl,cntl);
    if(!s)s=write64(A830CpStepRing,regs.base,ring_iova);
    if(!s)s=barrier(A830CpStepRing);
    if(!s)s=read(A830CpStepRing,regs.rptr,&record_.rptr_at_start);
    if(!s)s=read(A830CpStepRing,regs.wptr,&record_.wptr_at_start);
    return s;
}

IOReturn A830Cp::idleState(uint32_t target,bool *idle)
{
    uint32_t rptr=0,status=0,irq=0;
    *idle=false;
    IOReturn s=read(A830CpStepMeInit,A8XX_CP_RB_RPTR,&rptr);
    if(!s)s=read(A830CpStepMeInit,A8XX_RBBM_STATUS,&status);
    if(!s)s=read(A830CpStepMeInit,A8XX_RBBM_INT_0_STATUS,&irq);
    if(s)return s;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    const uint32_t shadow=ring_->memptrs()[A830_MEMPTRS_RPTR/4];
    stall_.rptr=rptr;stall_.shadow_rptr=shadow;stall_.rbbm_status=status;stall_.int0_status=irq;
    *idle=rptr==target && shadow==target && !(status&A8XX_RBBM_STATUS_BUSY_MASK) && !(irq&A8XX_RBBM_INT_0_HANG_DETECT);
    return kIOReturnSuccess;
}
IOReturn A830Cp::waitIdle(uint32_t timeout_us)
{
    return idle(timeout_us,A830CpStepMeInit);
}
/* annibale's wait (kernel-sequences 9.7 step 9; section 14 row 33): every poll runs the status check, then reads both read
 * pointers and their memptrs shadows, which must lie inside the ring; the GPU is idle when the BR pointer and its shadow
 * equal the write index, GPU_CX_BUSY_STATUS bit 23 is clear and RBBM_STATUS has no bit but bit 0, confirmed by one more
 * status check. A 100 us sleep follows every poll that was not idle; polls of them at most. */
IOReturn A830Cp::idleAnnibale(uint32_t polls,uint16_t step)
{
    const uint32_t target=ring_->writeIndex(),words=uint32_t(ring_->ringBytes()/4);
    const uint64_t start=now();
    bool reached=false;
    for(uint32_t poll=0;poll<polls;++poll) {
        uint32_t rptr=0,bv=0;
        IOReturn s=checkStatus(step);
        if(!s)s=read(step,A8XX_CP_RB_RPTR,&rptr);
        if(!s)s=read(step,A8XX_CP_RB_RPTR_BV,&bv);
        if(s)return s;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        const volatile uint32_t *memptrs=ring_->memptrs();
        const uint32_t shadow=memptrs[A830_MEMPTRS_RPTR/4],bvShadow=memptrs[A830_MEMPTRS_BV_RPTR/4];
        stall_.rptr=rptr;stall_.bv_rptr=bv;stall_.shadow_rptr=shadow;stall_.shadow_bv_rptr=bvShadow;
        if(rptr>=words || shadow>=words)
            return fail(step,A830ReasonUnexpectedState,A8XX_CP_RB_RPTR,rptr|uint64_t(shadow)<<32,words,kIOReturnIOError);
        if(bv>=words || bvShadow>=words)
            return fail(step,A830ReasonUnexpectedState,A8XX_CP_RB_RPTR_BV,bv|uint64_t(bvShadow)<<32,words,kIOReturnIOError);
        reached=rptr==target && shadow==target;
        if(reached) {
            s=read(step,A8XX_GMUAO_GPU_CX_BUSY_STATUS,&stall_.cx_busy);
            if(!s && !(stall_.cx_busy&AnnibaleCxBusy))s=read(step,A8XX_RBBM_STATUS,&stall_.rbbm_status);
            if(s)return s;
            if(!(stall_.cx_busy&AnnibaleCxBusy) && !(stall_.rbbm_status&A8XX_RBBM_STATUS_BUSY_MASK)) {
                if((s=checkStatus(step)))return s;
                const uint64_t spent=now()-start;
                record_.idle_us=uint32_t(spent>0xffffffffull?0xffffffffull:spent);
                record_.cx_busy_idle=stall_.cx_busy;
                return kIOReturnSuccess;
            }
        }
        io_.sleep_us(io_.cookie,A830_POLL_STEP_US);
    }
    /* The criterion that failed: the read pointers, then GPU_CX_BUSY_STATUS, then RBBM_STATUS. */
    if(!reached)
        return fail(step,A830ReasonTimeout,A8XX_CP_RB_RPTR,stall_.rptr|uint64_t(stall_.shadow_rptr)<<32,target,kIOReturnTimeout);
    if(stall_.cx_busy&AnnibaleCxBusy)
        return fail(step,A830ReasonTimeout,A8XX_GMUAO_GPU_CX_BUSY_STATUS,stall_.cx_busy,0,kIOReturnTimeout);
    return fail(step,A830ReasonTimeout,A8XX_RBBM_STATUS,stall_.rbbm_status,0,kIOReturnTimeout);
}
IOReturn A830Cp::idle(uint32_t timeout_us,uint16_t step)
{
    if(!attached_ || !ring_->attached())return kIOReturnNotReady;
    if(adreno830_annibale()) {   /* polls of 100 us, at least one */
        const uint64_t polls=(uint64_t(timeout_us)+A830_POLL_STEP_US-1)/A830_POLL_STEP_US;
        return idleAnnibale(polls?uint32_t(polls):1u,step);
    }
    const uint32_t target=ring_->writeIndex();
    const uint64_t start=now();
    for(;;) {
        bool idle=false;
        const IOReturn s=idleState(target,&idle);
        if(s)return s;
        const uint64_t spent=now()-start;
        if(idle) {
            record_.idle_us=uint32_t(spent>0xffffffffull?0xffffffffull:spent);
            (void)io_.read32(io_.cookie,A8XX_GMUAO_GPU_CX_BUSY_STATUS,&record_.cx_busy_idle);   /* record only (4.9) */
            return kIOReturnSuccess;
        }
        if(spent>=timeout_us) {
            /* The criterion that failed: the read pointers, then the busy bits, then the hang bit. */
            if(stall_.rptr!=target || stall_.shadow_rptr!=target)
                return fail(step,A830ReasonTimeout,A8XX_CP_RB_RPTR,stall_.rptr|uint64_t(stall_.shadow_rptr)<<32,target,
                            kIOReturnTimeout);
            if(stall_.int0_status&A8XX_RBBM_INT_0_HANG_DETECT)
                return fail(step,A830ReasonHang,A8XX_RBBM_INT_0_STATUS,stall_.int0_status,0,kIOReturnTimeout);
            return fail(step,A830ReasonTimeout,A8XX_RBBM_STATUS,stall_.rbbm_status,0,kIOReturnTimeout);
        }
        const uint64_t left=timeout_us-spent;
        io_.sleep_us(io_.cookie,uint32_t(left<A830_POLL_STEP_US?left:A830_POLL_STEP_US));
    }
}
IOReturn A830Cp::startCp(uint64_t pwrup_iova,uint32_t *fence)
{
    if(!fence)return kIOReturnBadArgument;
    *fence=0;
    if(!attached_ || !ring_->attached() || ring_->poisoned())return kIOReturnNotReady;
    if(!pwrup_iova || (pwrup_iova&3) || pwrup_iova>=(1ull<<48))
        return fail(A830CpStepSqeStart,A830ReasonArgument,0,pwrup_iova,A830_GPU_VA_PWRUP,kIOReturnBadArgument);
    if(ring_->writeIndex())   /* CP_ME_INIT must be the first packet the SQE fetches */
        return fail(A830CpStepSqeStart,A830ReasonUnexpectedState,A8XX_CP_RB_WPTR,ring_->writeIndex(),0,kIOReturnNotReady);
    /* The only functional gate before the SQE starts in the design: the LPAC stream is routed (a missing route parks BR/BV at
     * SQE PC 0xE3/0x4A). Sticky SMMU fault status is recorded, never a precondition. */
    if(smmu_.lpacRoute) {
        uint32_t readback=0;
        const IOReturn route=smmu_.lpacRoute(smmu_.cookie,&readback);
        record_.lpac_route=readback;
        smmu_.recordSticky(smmu_.cookie);
        if(route)return fail(A830CpStepLpacRoute,A830ReasonSmmuRoute,0,readback,A830_SMMU_S2CR_TRANS_NSH(A830_SMMU_CB_GPU),route);
    }
    /* annibale (9.7 steps 5-6; section 14 row 32): sGFSR before the SQE start and again after its barrier; a bit already set
     * is only recorded (Gunyah may keep a stale one), a bit that appeared with the start is fatal. CP_SQE_CNTL must then read
     * back 1, before anything reaches the ring. The design records the read-back only. */
    const bool annibale=adreno830_annibale();
    IOReturn s=annibale?globalFault(A830CpStepSqeStart,&record_.sgfsr_before):kIOReturnSuccess;
    if(!s)s=write(A830CpStepSqeStart,A8XX_CP_SQE_CNTL,A830_CP_SQE_CNTL_START);
    if(!s)s=barrier(A830CpStepSqeStart);
    if(!s && annibale && !(s=globalFault(A830CpStepSqeStart,&record_.sgfsr_after)) &&
        (record_.sgfsr_after&~record_.sgfsr_before))
        s=fail(A830CpStepSqeStart,A830ReasonSmmuFault,SgfsrDword,record_.sgfsr_after,record_.sgfsr_before,kIOReturnIOError);
    if(!s)s=read(A830CpStepSqeStart,A8XX_CP_SQE_CNTL,&record_.sqe_cntl_readback);
    if(!s && annibale && record_.sqe_cntl_readback!=A830_CP_SQE_CNTL_START)
        s=fail(A830CpStepSqeStart,A830ReasonReadback,A8XX_CP_SQE_CNTL,record_.sqe_cntl_readback,A830_CP_SQE_CNTL_START,
               kIOReturnIOError);
    if(s)return s;
    uint32_t words[A830_CP_INIT_RING_DWORDS]={0};
    if(AdrenoPM4Type7(A8XX_PM4_CP_THREAD_CONTROL,1,&words[0])!=AdrenoPM4Success ||
        AdrenoPM4Type7(A8XX_PM4_CP_ME_INIT,A830_CP_ME_INIT_DWORDS,&words[2])!=AdrenoPM4Success)
        return fail(A830CpStepMeInit,A830ReasonArgument,0,0,0,kIOReturnIOError);
    words[1]=A830_CP_THREAD_CONTROL_INIT;
    words[3]=meInitMask();
    words[4]=A830_CP_ME_INIT_HW_CONTEXTS;
    words[5]=A830_CP_ME_INIT_ERROR_DETECT;
    words[6]=A830_CP_ME_INIT_OPERATION_MODE;
    words[7]=uint32_t(pwrup_iova);
    words[8]=uint32_t(pwrup_iova>>32);
    words[9]=A830_CP_ME_INIT_DYN_TRIPLETS;
    uint32_t wptr=0;
    s=ring_->submitRaw(words,A830_CP_INIT_RING_DWORDS,&wptr);
    if(s)return fail(A830CpStepMeInit,s==kIOReturnTimeout?A830ReasonTimeout:A830ReasonUnexpectedState,A8XX_CP_RB_WPTR,
                     ring_->writeIndex(),A830_CP_INIT_RING_DWORDS,s);
    *fence=wptr;
    s=idle(annibale?AnnibaleInitUs:A830_T_CP_IDLE_US,A830CpStepMeInit);   /* annibale 200 ms (2000 polls), design 2 s */
    if(!s)++record_.cp_starts;
    return s;
}

IOReturn A830Cp::exitSecure(uint32_t timeout_us)
{
    if(!attached_ || !ring_->attached())return kIOReturnNotReady;
    uint32_t words[2]={0,0};
    if(AdrenoPM4Type7(A8XX_PM4_CP_SET_SECURE_MODE,1,&words[0])!=AdrenoPM4Success)
        return fail(A830CpStepSecureMode,A830ReasonArgument,0,0,0,kIOReturnIOError);
    uint32_t wptr=0;
    IOReturn s=ring_->submitRaw(words,2,&wptr);
    if(s)return fail(A830CpStepSecureMode,s==kIOReturnTimeout?A830ReasonTimeout:A830ReasonUnexpectedState,A8XX_CP_RB_WPTR,
                     ring_->writeIndex(),wptr,s);
    s=idle(timeout_us,A830CpStepSecureMode);
    if(s)return s;
    secure_=false;++record_.secure_exits;
    return kIOReturnSuccess;
}

IOReturn A830Cp::programGmemProtect()
{
    if(!attached_)return kIOReturnNotReady;
    const uint32_t value=gmem_protect_?gmem_protect_:A830_HWINIT_GMEM_PROTECT_VALUE;
    lock();
    IOReturn s=pipeWrite(A830CpStepGmemProtect,A8XX_PIPE_BR,A8XX_RB_GC_GMEM_PROTECT,value);
    const IOReturn back=aperture(A830CpStepGmemProtect,A8XX_PIPE_NONE);
    unlock();
    return s?s:back;
}
/* a8xx_patch_pwrup_reglist: the IFPC list, the pwrup list (global registers, aperture 0), then per pipe BR..DDE_BV the
 * dynamic entries with that pipe's bit as {pipe << 12, offset, value read through that aperture}. */
IOReturn A830Cp::patchPwrup(void *page)
{
    if(!attached_)return kIOReturnNotReady;
    if(!page)return kIOReturnBadArgument;
    static uint32_t ifpc[A830_HWINIT_IFPC_COUNT],pwrup[A830_HWINIT_PWRUP_COUNT],dynamic[A830_HWINIT_DYN_TRIPLETS*3];
    uint32_t triplets=0;
    lock();
    IOReturn s=aperture(A830CpStepPwrup,A8XX_PIPE_NONE);
    for(uint32_t i=0;!s && i<A830_HWINIT_IFPC_COUNT;++i)s=read(A830CpStepPwrup,A830HwInitIfpc[i],&ifpc[i]);
    for(uint32_t i=0;!s && i<A830_HWINIT_PWRUP_COUNT;++i)s=read(A830CpStepPwrup,A830HwInitPwrup[i],&pwrup[i]);
    for(uint32_t pipe=PipeFirst;!s && pipe<=PipeLast;++pipe)
        for(uint32_t i=0;!s && i<A830_HWINIT_DYN_COUNT;++i) {
            if(!(A830HwInitDynPwrup[i].pipes&A830_HWINIT_PIPE(pipe)))continue;
            if(triplets>=A830_HWINIT_DYN_TRIPLETS) {s=kIOReturnIOError;break;}
            dynamic[triplets*3]=A8XX_CP_APERTURE_CNTL_HOST_PIPE(pipe);
            dynamic[triplets*3+1]=A830HwInitDynPwrup[i].offset;
            s=pipeRead(A830CpStepPwrup,pipe,A830HwInitDynPwrup[i].offset,&dynamic[triplets*3+2]);
            ++triplets;
        }
    const IOReturn back=aperture(A830CpStepPwrup,A8XX_PIPE_NONE);
    unlock();
    if(s || back)return s?s:back;
    const A830PwrupTables tables={A830HwInitIfpc,ifpc,A830_HWINIT_IFPC_COUNT,A830HwInitPwrup,pwrup,A830_HWINIT_PWRUP_COUNT,
                                  dynamic,triplets};
    size_t written=0;
    s=NativeAdrenoPwrup::buildGen8(tables,page,PwrupPage,&written);
    if(s)return fail(A830CpStepPwrup,A830ReasonArgument,0,written,PwrupPage,s);
    s=barrier(A830CpStepPwrup);
    if(!s)pwrup_patched_=true;
    return s;
}

/* SPDX-License-Identifier: MIT */
/* Already included: NativeAdrenoPwrup.h */
#include <IOKit/IOLib.h>
#include <string.h>

size_t NativeAdrenoPwrup::requiredBytes(const NativeAdrenoPwrupCounts &counts)
{
    return HeaderBytes+size_t(counts.ifpc+counts.preemption)*PairBytes+size_t(counts.dynamic)*TripletBytes;
}
IOReturn NativeAdrenoPwrup::pack(const NativeAdrenoPwrupCounts &counts,
    const uint32_t *ifpc_regs,const uint32_t *ifpc_values,
    const uint32_t *preemption_regs,const uint32_t *preemption_values,
    const uint32_t *dynamic_triplets,uint8_t *out,size_t capacity,size_t *written)
{
    if(!out || !written)return kIOReturnBadArgument;
    *written=0;
    if(counts.ifpc>0xff || counts.preemption>0xff || counts.dynamic>0xffff)return kIOReturnBadArgument;
    const size_t needed=requiredBytes(counts);
    if(capacity<needed)return kIOReturnNoResources;
    if((counts.ifpc && (!ifpc_regs || !ifpc_values)) || (counts.preemption && (!preemption_regs || !preemption_values)) ||
        (counts.dynamic && !dynamic_triplets))return kIOReturnBadArgument;
    memset(out,0,needed);
    /* gpu_req/cpu_req/turn stay zero; the length bytes follow (little endian, as the CP reads the struct). */
    out[12]=static_cast<uint8_t>(counts.ifpc);
    out[13]=static_cast<uint8_t>(counts.preemption);
    out[14]=static_cast<uint8_t>(counts.dynamic&0xff);
    out[15]=static_cast<uint8_t>((counts.dynamic>>8)&0xff);
    uint8_t *cursor=out+HeaderBytes;
    auto put=[&cursor](uint32_t value) {memcpy(cursor,&value,4);cursor+=4;};
    for(uint32_t i=0;i<counts.ifpc;++i) {put(ifpc_regs[i]);put(ifpc_values[i]);}
    for(uint32_t i=0;i<counts.preemption;++i) {put(preemption_regs[i]);put(preemption_values[i]);}
    for(uint32_t i=0;i<counts.dynamic;++i) {put(dynamic_triplets[i*3]);put(dynamic_triplets[i*3+1]);put(dynamic_triplets[i*3+2]);}
    *written=needed;
    return kIOReturnSuccess;
}
IOReturn NativeAdrenoPwrup::buildGen8(const A830PwrupTables &tables,void *page,size_t bytes,size_t *written)
{
    if(written)*written=0;
    if(!page)return kIOReturnBadArgument;
    for(uint32_t i=0;i<tables.dynamic_count;++i) {
        if(!tables.dynamic)return kIOReturnBadArgument;
        const uint32_t aperture=tables.dynamic[i*3];
        /* CP_APERTURE_CNTL_HOST PIPEID only: BR (1) .. DDE_BV (7); no slice selection, no PIPE_NONE entry. */
        if((aperture&~0xf000u) || !(aperture>>12) || (aperture>>12)>7)return kIOReturnBadArgument;
    }
    const NativeAdrenoPwrupCounts counts={tables.ifpc_count,tables.pwrup_count,tables.dynamic_count};
    size_t image=0;
    const IOReturn status=pack(counts,tables.ifpc_regs,tables.ifpc_values,tables.pwrup_regs,tables.pwrup_values,
        tables.dynamic,static_cast<uint8_t *>(page),bytes,&image);
    if(status)return status;
    memset(static_cast<uint8_t *>(page)+image,0,bytes-image);
    if(written)*written=image;
    return kIOReturnSuccess;
}

/* SPDX-License-Identifier: MIT */
/* Already included: NativeAdrenoRing.h */
/* Already included: A830Regs.h */
/* Already included: AdrenoPM4.h */
#include <IOKit/IOLib.h>

/* Gen8 register numbers are A830Regs.h's (Mesa A8XX names). Packet opcodes and events are adreno_pm4.xml's: CP_EVENT_WRITE7
 * (0x46; event 0x31 CACHE_CLEAN, WRITE_ENABLED bit 27, IRQ bit 31), CP_THREAD_CONTROL (0x17; BR 1, BV 2, BOTH 3, SYNC_THREADS
 * bit 31), CP_SET_MARKER (0x65; 0x101 IFPC disable, 0x100 enable), CP_WAIT_TIMESTAMP (0x14), CP_RESET_CONTEXT_STATE (0x1f),
 * CP_WAIT_REG_MEM (0x3c, WRITE_EQ 3), CP_WAIT_FOR_IDLE (0x26), CCU_INVALIDATE_DEPTH 0x18 / COLOR 0x19, LRZ flush 0x26,
 * CACHE_FLUSH7 0x32 and CACHE_INVALIDATE7 0x33. The framing follows Linux a7xx_submit() and the A8XX branch of
 * a6xx_set_pagetable() (ARCHITECTURE 4.10). */
const NativeAdrenoRingRegs NativeAdrenoRingGen8Regs={
    A8XX_CP_RB_BASE,A8XX_CP_RB_CNTL,A8XX_CP_RB_RPTR_ADDR,A8XX_CP_RB_RPTR_ADDR_BV,
    A8XX_CP_RB_RPTR,A8XX_CP_RB_WPTR,A8XX_CP_RB_RPTR_BV,A8XX_CP_SCRATCH_GLOBAL(2),
    A8XX_RBBM_PERFCTR_SRAM_INIT_CMD,A8XX_RBBM_SLICE_PERFCTR_SRAM_INIT_CMD,A8XX_RBBM_PERFCTR_SRAM_INIT_STATUS,
    {A8XX_RBBM_STATUS,A8XX_RBBM_STATUS1,A8XX_RBBM_GFX_STATUS,A8XX_RBBM_GFX_STATUS1,A8XX_RBBM_INT_0_STATUS,
     A8XX_CP_INTERRUPT_STATUS_GLOBAL,A8XX_CP_CP2GMU_STATUS,A8XX_CP_RL_ERROR_DETAILS_0,A8XX_CP_RB_RPTR,A8XX_CP_RB_WPTR,
     A8XX_RBBM_GFX_BR_STATUS,A8XX_RBBM_GFX_BV_STATUS,A8XX_RBBM_MISC_STATUS,
     A8XX_CP_RL_ERROR_DETAILS_1,A8XX_RBBM_INT_0_MASK,A8XX_CP_SQE_CNTL,A8XX_CP_RB_RPTR_BV,A8XX_CP_SCRATCH_GLOBAL(2),
     A8XX_CP_ALWAYS_ON_COUNTER,A8XX_CP_ALWAYS_ON_COUNTER_HI,A8XX_RBBM_LPAC_STATUS,A8XX_RBBM_SW_FUSE_INT_STATUS}};

namespace {
enum : uint32_t {
    RingFenceOpcode = A8XX_PM4_CP_EVENT_WRITE7,
    RingFenceEvent = A8XX_EVENT_CACHE_CLEAN,
    RingFenceEnable = A8XX_CP_EVENT_WRITE7_WRITE_ENABLED,
    RingFenceIrq = A8XX_CP_EVENT_WRITE7_IRQ,
    RingBlockBytes = A830_RING_BLOCK_BYTES,
    RingThreadControl = A8XX_PM4_CP_THREAD_CONTROL,
    RingThreadBr = A8XX_CP_THREAD_BR,
    RingThreadBv = A8XX_CP_THREAD_BV,
    RingThreadBoth = A8XX_CP_THREAD_BOTH,
    RingSyncThreads = A8XX_CP_THREAD_SYNC,
    RingSetMarker = A8XX_PM4_CP_SET_MARKER,
    RingWaitTimestamp = A8XX_PM4_CP_WAIT_TIMESTAMP,
    RingCcuInvalidateDepth = A8XX_EVENT_CCU_INVALIDATE_DEPTH,
    RingCcuInvalidateColor = A8XX_EVENT_CCU_INVALIDATE_COLOR,
    /* Every prologue's BR-only part ends with the GPU cache flush and invalidate the SQE's CP_SMMU_TABLE_UPDATE handler would
     * do (this ring never sends that packet): CACHE_FLUSH7, CACHE_INVALIDATE7 and a wait for idle. */
    RingCacheFlush7 = A8XX_EVENT_CACHE_FLUSH7,
    RingCacheInvalidate7 = A8XX_EVENT_CACHE_INVALIDATE7,
    RingWaitForIdle = A8XX_PM4_CP_WAIT_FOR_IDLE,
    RingResetContextState = A8XX_PM4_CP_RESET_CONTEXT_STATE,
    RingResetAll = 0xf,              /* CLEAR_ON_CHIP_TS | CLEAR_RESOURCE_TABLE | CLEAR_BV_BR_COUNTER | RESET_GLOBAL_LOCAL_TS */
    RingLrzFlushInvalidate = A8XX_EVENT_LRZ_CACHE_FLUSH,
    RingCacheInvalidate = 0x31,      /* the event a6xx_set_pagetable() emits after the SRAM init */
    RingWaitRegMem = A8XX_PM4_CP_WAIT_REG_MEM,
    RingWaitWriteEq = 3,
    RingFenceKernel = 0,
    RingFenceFramed = 1,
    RingFenceNone = 2
};
/* Packs one TYPE7 packet into words; returns the next free index or 0 when the header cannot be built. */
size_t packet(uint32_t *words,size_t at,uint32_t opcode,const uint32_t *payload,uint32_t count)
{
    if(AdrenoPM4Type7(opcode,count,&words[at])!=AdrenoPM4Success)return 0;
    for(uint32_t i=0;i<count;++i)words[at+1+i]=payload[i];
    return at+1+count;
}
size_t type4(uint32_t *words,size_t at,uint32_t reg,uint32_t value)
{
    if(!at || AdrenoPM4Type4(reg,1,&words[at])!=AdrenoPM4Success)return 0;
    words[at+1]=value;return at+2;
}
}

IOReturn NativeAdrenoRing::poison()
{
    poisoned_=true;return kIOReturnIOError;
}
void NativeAdrenoRing::enter() const {if(lock_.lock)lock_.lock(lock_.cookie);}
void NativeAdrenoRing::leave() const {if(lock_.unlock)lock_.unlock(lock_.cookie);}
void NativeAdrenoRing::setWaiter(const NativeAdrenoRingWaiter *waiter)
{
    waiter_=waiter && waiter->wait?*waiter:NativeAdrenoRingWaiter{};
}
void NativeAdrenoRing::setLock(const NativeAdrenoRingLock *lock)
{
    lock_=lock && lock->lock && lock->unlock?*lock:NativeAdrenoRingLock{};
}
/* KGSL gen8_fenced_write (ARCHITECTURE 4.13.2): CP_RB_WPTR is behind the GMU AHB fence; a write that arrives while the GX
 * domain is not ready is dropped and flagged in WRITEDROPPED0. The write is then given again after 10 us, at most 200 times;
 * more than 100 tries is recorded, the 200th failure is an error and poisons the ring (the device goes to recovery). The
 * status is not cleared between tries, as in KGSL and Linux. */
IOReturn NativeAdrenoRing::writeWptr(uint32_t value)
{
    ++wptr_.writes;
    if(io_.write32(io_.cookie,regs_.wptr,value))return poison();
    if(!io_.fence_status)return kIOReturnSuccess;
    for(uint32_t tries=0;;++tries) {
        uint32_t status=0;
        if(io_.barrier(io_.cookie) || io_.fence_status(io_.fence_cookie,0,&status))return poison();
        if(!(status&A830_AHB_FENCE_STATUS_WRITEDROPPED0)) {
            if(tries)++wptr_.dropped;
            if(tries>NativeAdrenoRingWptrSlowAfter)++wptr_.slow;
            return kIOReturnSuccess;
        }
        if(tries+1>=NativeAdrenoRingWptrRetries) {
            ++wptr_.dropped;++wptr_.failures;
            poisoned_=true;
            return kIOReturnTimeout;
        }
        if(io_.delay_us)io_.delay_us(io_.cookie,NativeAdrenoRingWptrDelayUs);
        ++wptr_.retries;
        if(io_.write32(io_.cookie,regs_.wptr,value))return poison();
    }
}
/* The BR read pointer as the CP last wrote it to memptrs+0 (CP_RB_RPTR_ADDR, RBRPWB privileged): the ring space check never
 * reads a GX register, so it costs no MMIO and works while GX is collapsed (IFPC). */
uint32_t NativeAdrenoRing::readShadow()
{
    if(cache_.acquire && cache_.acquire(cache_.cookie,fence_,16)) {poison();return rptr_shadow_;}
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    rptr_shadow_=fence_[0];
    return rptr_shadow_;
}
IOReturn NativeAdrenoRing::ibBefore(uint32_t rptr,uint64_t *iova,uint32_t *dwords) const
{
    if(!ring_ || !iova || !dwords)return kIOReturnBadArgument;
    const uint32_t mask=(uint32_t)(ring_bytes_/4-1);
    const uint32_t header=ring_[(rptr-4)&mask];
    if((header>>28)!=7u || ((header>>16)&0x7fu)!=A8XX_PM4_CP_INDIRECT_BUFFER || (header&0x3fffu)!=3)return kIOReturnUnsupported;
    *iova=(uint64_t)ring_[(rptr-2)&mask]<<32|ring_[(rptr-3)&mask];
    *dwords=ring_[(rptr-1)&mask]&0xfffffu;
    return kIOReturnSuccess;
}
IOReturn NativeAdrenoRing::stallState(uint32_t *out)
{
    if(!out)return kIOReturnBadArgument;
    if(!attached_)return kIOReturnNotReady;
    for(uint32_t i=0;i<NativeAdrenoRingStallWords;++i)
        if(io_.read32(io_.cookie,regs_.stall[i],&out[i]))return poison();
    return kIOReturnSuccess;
}
IOReturn NativeAdrenoRing::kick()
{
    enter();
    IOReturn status=kIOReturnNotReady;
    if(attached_ && !poisoned_) {
        status=io_.barrier(io_.cookie)?poison():writeWptr(next_);
    }
    leave();
    return status;
}
/* The prologue of a framed submission, as a7xx_submit(): BR with synced threads, then (on a context change) the A8XX context
 * entry of a6xx_set_pagetable(): wait for the last fence, reset the BR/BV synchronization state between thread syncs, LRZ
 * flush, both performance counter SRAM inits (RBBM and slice), the cache event and the wait until RBBM_PERFCTR_SRAM_INIT_STATUS
 * bit 0; then the cache flush/invalidate with a wait for idle, both threads and IFPC off around the user words. The thread the
 * user words run on must be BOTH, as Linux selects it (on the Gen8 A840 a BR-only thread stopped Turnip's first submission:
 * tu_init_hw needs BV to see its buffer). Independent of the bring-up profile (A830Profile.h). */
IOReturn NativeAdrenoRing::emitPrologue(uint32_t at,bool reset,uint32_t *end)
{
    const uint32_t mask=(uint32_t)(ring_bytes_/4-1);
    uint32_t words[NativeAdrenoRingPrologueWords+NativeAdrenoRingResetWords]={0};
    const uint32_t br=RingSyncThreads|RingThreadBr,syncBoth=RingSyncThreads|RingThreadBoth,both=RingThreadBoth,
        marker=A830_CP_SET_MARKER_IFPC_DISABLE;
    const uint32_t count=NativeAdrenoRingPrologueWords+(reset?NativeAdrenoRingResetWords:0);
    size_t n=packet(words,0,RingThreadControl,&br,1);
    if(reset) {
        const uint64_t at4=fence_iova_+A830_MEMPTRS_FENCE;
        const uint32_t wait[4]={0,(uint32_t)at4,(uint32_t)(at4>>32),seqno_},all=RingResetAll,lrz=RingLrzFlushInvalidate,
            invalidate=RingCacheInvalidate;
        if(n)n=packet(words,n,RingWaitTimestamp,wait,4);
        if(n)n=packet(words,n,RingThreadControl,&syncBoth,1);
        if(n)n=packet(words,n,RingResetContextState,&all,1);
        if(n)n=packet(words,n,RingThreadControl,&syncBoth,1);
        if(n)n=packet(words,n,RingFenceOpcode,&lrz,1);
        if(n)n=packet(words,n,RingThreadControl,&br,1);
        n=type4(words,n,regs_.sram_init,1);
        if(regs_.slice_sram_init)n=type4(words,n,regs_.slice_sram_init,1);
        else if(n) {const uint32_t nop=0;n=packet(words,n,A8XX_PM4_CP_NOP,&nop,1);}   /* keeps the entry 28 words */
        if(n)n=packet(words,n,RingFenceOpcode,&invalidate,1);
        const uint32_t sram[6]={RingWaitWriteEq,regs_.sram_init_status,0,1,1,0};
        if(n)n=packet(words,n,RingWaitRegMem,sram,6);
    }
    const uint32_t flush=RingCacheFlush7,invalidate7=RingCacheInvalidate7;
    if(n)n=packet(words,n,RingFenceOpcode,&flush,1);
    if(n)n=packet(words,n,RingFenceOpcode,&invalidate7,1);
    if(n)n=packet(words,n,RingWaitForIdle,nullptr,0);
    if(n)n=packet(words,n,RingThreadControl,&both,1);
    if(n)n=packet(words,n,RingSetMarker,&marker,1);
    if(n!=count)return poison();
    for(uint32_t i=0;i<count;++i)ring_[(at+i)&mask]=words[i];
    *end=(at+count)&mask;return kIOReturnSuccess;
}
/* The timestamp fence of a kernel submission: the number into CP_SCRATCH_GLOBAL[2], then CACHE_CLEAN with the timestamp
 * write to memptrs+4 and the interrupt (RBBM_INT_0 bit 20 CP_CACHE_FLUSH_TS). */
IOReturn NativeAdrenoRing::emitFence(uint32_t at,uint32_t seqno,uint32_t *end)
{
    const uint32_t mask=(uint32_t)(ring_bytes_/4-1);
    uint32_t words[NativeAdrenoRingFenceWords]={0};
    const uint64_t at4=fence_iova_+A830_MEMPTRS_FENCE;
    const uint32_t event[4]={RingFenceEvent|RingFenceEnable|RingFenceIrq,(uint32_t)at4,(uint32_t)(at4>>32),seqno};
    if(AdrenoPM4Type4(regs_.scratch,1,&words[0])!=AdrenoPM4Success)return poison();
    words[1]=seqno;
    if(packet(words,2,RingFenceOpcode,event,4)!=NativeAdrenoRingFenceWords)return poison();
    for(uint32_t i=0;i<NativeAdrenoRingFenceWords;++i)ring_[(at+i)&mask]=words[i];
    *end=(at+NativeAdrenoRingFenceWords)&mask;return kIOReturnSuccess;
}
/* The fence of a framed submission (Linux a7xx_submit): CP_SCRATCH_GLOBAL[2]; BR invalidates the CCU depth and color caches;
 * BV writes its timestamp (CACHE_CLEAN) to memptrs+12; BR waits for it, so BR cannot report the submission while BV still
 * works on it; BR writes the ring timestamp with the interrupt to memptrs+4; both threads and IFPC back on. CACHE_CLEAN
 * writes UCHE/CCU dirty data back before the timestamp, so a CPU that sees fence == seqno sees the GPU's writes. */
IOReturn NativeAdrenoRing::emitFramedFence(uint32_t at,uint32_t seqno,uint32_t *end)
{
    const uint32_t mask=(uint32_t)(ring_bytes_/4-1);
    uint32_t words[NativeAdrenoRingFramedFenceWords]={0};
    if(AdrenoPM4Type4(regs_.scratch,1,&words[0])!=AdrenoPM4Success)return poison();
    words[1]=seqno;
    const uint64_t at4=fence_iova_+A830_MEMPTRS_FENCE,bv=fence_iova_+NativeAdrenoRingFenceBvOffset;
    const uint32_t br=RingThreadBr,bvThread=RingThreadBv,both=RingThreadBoth,depth=RingCcuInvalidateDepth,
        color=RingCcuInvalidateColor,marker=A830_CP_SET_MARKER_IFPC_ENABLE;
    const uint32_t bvWrite[4]={RingFenceEvent|RingFenceEnable,(uint32_t)bv,(uint32_t)(bv>>32),seqno};
    const uint32_t bvWait[4]={0,(uint32_t)bv,(uint32_t)(bv>>32),seqno};
    const uint32_t fence[4]={RingFenceEvent|RingFenceEnable|RingFenceIrq,(uint32_t)at4,(uint32_t)(at4>>32),seqno};
    size_t n=packet(words,2,RingThreadControl,&br,1);
    if(n)n=packet(words,n,RingFenceOpcode,&depth,1);
    if(n)n=packet(words,n,RingFenceOpcode,&color,1);
    if(n)n=packet(words,n,RingThreadControl,&bvThread,1);
    if(n)n=packet(words,n,RingFenceOpcode,bvWrite,4);
    if(n)n=packet(words,n,RingThreadControl,&br,1);
    if(n)n=packet(words,n,RingWaitTimestamp,bvWait,4);
    if(n)n=packet(words,n,RingFenceOpcode,fence,4);
    if(n)n=packet(words,n,RingThreadControl,&both,1);
    if(n)n=packet(words,n,RingSetMarker,&marker,1);
    if(n!=NativeAdrenoRingFramedFenceWords)return poison();
    for(uint32_t i=0;i<NativeAdrenoRingFramedFenceWords;++i)ring_[(at+i)&mask]=words[i];
    *end=(at+NativeAdrenoRingFramedFenceWords)&mask;return kIOReturnSuccess;
}
/* Write-combined ring memory needs only the barrier before WPTR; a cache-maintaining client cleans exactly what was written. */
IOReturn NativeAdrenoRing::publish(uint32_t from,uint32_t to)
{
    if(!cache_.publish || from==to)return kIOReturnSuccess;
    const uint32_t words=(uint32_t)(ring_bytes_/4);
    if(from<to)return cache_.publish(cache_.cookie,ring_+from,size_t(to-from)*4)?poison():kIOReturnSuccess;
    if(cache_.publish(cache_.cookie,ring_+from,size_t(words-from)*4))return poison();
    if(to && cache_.publish(cache_.cookie,ring_,size_t(to)*4))return poison();
    return kIOReturnSuccess;
}
IOReturn NativeAdrenoRing::attach(const NativeAdrenoRingIo *io,const NativeAdrenoRingCache *cache,
    void *ring,size_t ring_bytes,uint64_t ring_iova,void *fence,size_t fence_bytes,uint64_t fence_iova,
    const NativeAdrenoRingRegs *regs)
{
    if(attached_ || poisoned_ || ring_ || fence_)return kIOReturnBusy;
    if(!io || !io->write32 || !io->read32 || !io->barrier || !cache || !ring || !fence ||
        ring_bytes<8192 || ring_bytes>(1u<<20) || (ring_bytes&(ring_bytes-1)) ||
        ((ring_iova|ring_bytes)&(ring_bytes-1)) || (ring_iova&4095) ||
        fence_bytes<64 || (fence_iova&7) || fence_bytes>=(1u<<24))return kIOReturnBadArgument;
    const NativeAdrenoRingRegs &chosen=regs?*regs:NativeAdrenoRingGen8Regs;
    if(!chosen.base || !chosen.cntl || !chosen.rptr_addr || !chosen.wptr || !chosen.scratch || !chosen.sram_init ||
        !chosen.sram_init_status)return kIOReturnBadArgument;
    io_=*io;cache_=*cache;regs_=chosen;wptr_={};
    ring_=static_cast<volatile uint32_t *>(ring);ring_bytes_=ring_bytes;ring_iova_=ring_iova;
    fence_=static_cast<volatile uint32_t *>(fence);fence_bytes_=fence_bytes;fence_iova_=fence_iova;
    for(size_t i=0;i<ring_bytes_/4;++i)ring_[i]=0;
    for(size_t i=0;i<fence_bytes_/4;++i)fence_[i]=0;
    next_=rptr_shadow_=seqno_=completed_=submissions_=0;
    reset_pending_=true;   /* the first user submission enters a fresh context */
    attached_=true;return kIOReturnSuccess;
}
IOReturn NativeAdrenoRing::detach()
{
    enter();
    IOReturn status=kIOReturnSuccess;
    if(poisoned_)status=kIOReturnBusy;
    else if(!attached_)status=kIOReturnNotReady;
    else if(outstanding())status=kIOReturnBusy;
    else {
        attached_=false;ring_=nullptr;fence_=nullptr;ring_bytes_=fence_bytes_=0;
        ring_iova_=fence_iova_=0;next_=rptr_shadow_=seqno_=completed_=submissions_=0;
    }
    leave();
    return status;
}
uint32_t NativeAdrenoRing::extraWords(bool framed,bool reset) const
{
    return framed?NativeAdrenoRingPrologueWords+(reset?NativeAdrenoRingResetWords:0)+NativeAdrenoRingFramedFenceWords:
        NativeAdrenoRingFenceWords;
}
IOReturn NativeAdrenoRing::submit(const uint32_t *words,size_t word_count,uint32_t *fence)
{
    return submitWords(words,word_count,fence,RingFenceKernel,NativeAdrenoRingSourceKernel);
}
IOReturn NativeAdrenoRing::submitFramed(const uint32_t *words,size_t word_count,uint32_t *fence,uint32_t source)
{
    return submitWords(words,word_count,fence,RingFenceFramed,source);
}
IOReturn NativeAdrenoRing::submitRaw(const uint32_t *words,size_t word_count,uint32_t *wptr)
{
    return submitWords(words,word_count,wptr,RingFenceNone,NativeAdrenoRingSourceKernel);
}
IOReturn NativeAdrenoRing::submitWords(const uint32_t *words,size_t word_count,uint32_t *fence,int kind,uint32_t source)
{
    if(!fence)return kIOReturnBadArgument;
    *fence=0;
    if(!words || !word_count || word_count>SIZE_MAX/sizeof(uint32_t))return kIOReturnBadArgument;
    enter();
    IOReturn status=kIOReturnSuccess;
    do {
        if(!attached_ || poisoned_) {status=kIOReturnNotReady;break;}
        const uint32_t size_words=(uint32_t)(ring_bytes_/4),mask=size_words-1;
        const bool framed=kind==RingFenceFramed,reset=framed && reset_pending_;
        const uint32_t extra=kind==RingFenceNone?0:extraWords(framed,reset);
        /* A stream that cannot fit an empty ring is refused for good; one that does not fit now waits for space. */
        if(word_count>size_words-NativeAdrenoRingGapWords-extra) {status=kIOReturnNoResources;break;}
        const uint32_t rptr=readShadow();
        if(poisoned_) {status=kIOReturnIOError;break;}
        if(rptr>=size_words) {status=poison();break;}   /* an impossible read pointer: the CP or the memory is lost */
        const uint32_t used=(next_-rptr)&mask;
        if(word_count+extra+NativeAdrenoRingGapWords>size_words-used) {status=kIOReturnBusy;break;}
        uint32_t at=next_;
        if(framed && (status=emitPrologue(at,reset,&at)))break;
        for(size_t i=0;i<word_count;++i)ring_[(at+i)&mask]=words[i];
        at=(at+(uint32_t)word_count)&mask;
        uint32_t end=at;
        if(kind==RingFenceKernel)status=emitFence(at,seqno_+1,&end);
        else if(kind==RingFenceFramed)status=emitFramedFence(at,seqno_+1,&end);
        if(status)break;
        if((status=publish(next_,end)))break;
        /* The queue meter's stamp (4.13.5) before the barrier: it is in memory before the CP can complete the work. It names whose
         * work this is and whether it enters a new context (a client switch). */
        if(kind!=RingFenceNone && waiter_.stamp)
            waiter_.stamp(waiter_.cookie,seqno_+1,(source&NativeAdrenoRingSourceMask)|(reset?NativeAdrenoRingStampContext:0u));
        if(io_.barrier(io_.cookie)) {status=poison();break;}   /* dsb: every ring word lands before the CP sees WPTR */
        if((status=writeWptr(end)))break;
        next_=end;++submissions_;
        if(kind==RingFenceNone)*fence=end;
        else {
            __atomic_store_n(&seqno_,seqno_+1,__ATOMIC_RELEASE);
            *fence=seqno_;
            if(reset)reset_pending_=false;
        }
    } while(false);
    leave();
    return status;
}
void NativeAdrenoRing::noteCompleted(uint32_t value)
{
    uint32_t seen=__atomic_load_n(&completed_,__ATOMIC_RELAXED);
    while((int32_t)(value-seen)>0 &&
        !__atomic_compare_exchange_n(&completed_,&seen,value,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED)) {}
}
/* Without a waiter: the memptrs fence polled with the caller's clock (each round may sleep in clock->idle). */
NativeAdrenoRingFence NativeAdrenoRing::poll(uint32_t fence,const NativeAdrenoRingClock *clock,uint32_t timeout_us,
    uint32_t *observed,bool retire)
{
    const uint64_t start=clock && clock->now_us?clock->now_us(clock->cookie):0;
    const uint32_t issued=lastSubmitted();
    for(;;) {
        if(cache_.acquire && cache_.acquire(cache_.cookie,fence_,16)) {poison();return NativeAdrenoRingFencePoisoned;}
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        const uint32_t value=fence_[A830_MEMPTRS_FENCE/4];
        if(observed)*observed=value;
        if((int32_t)(value-issued)>0) {poison();return NativeAdrenoRingFencePoisoned;}   /* a fence never issued */
        if((int32_t)(value-fence)>=0) {
            if(retire)noteCompleted(value);
            return NativeAdrenoRingFenceComplete;
        }
        if(!clock || !clock->now_us)return NativeAdrenoRingFenceTimeout;
        if(clock->now_us(clock->cookie)-start>=timeout_us)return NativeAdrenoRingFenceTimeout;
        if(clock->idle && clock->idle(clock->cookie))return NativeAdrenoRingFenceTimeout;
    }
}
NativeAdrenoRingFence NativeAdrenoRing::wait(uint32_t fence,const NativeAdrenoRingClock *clock,uint32_t timeout_us,
    uint32_t *observed)
{
    if(observed)*observed=0;
    if(!attached_ || poisoned_)return NativeAdrenoRingFencePoisoned;
    if(!fence || (int32_t)(fence-lastSubmitted())>0)return NativeAdrenoRingFenceArgument;
    if(!waiter_.wait)return poll(fence,clock,timeout_us,observed,true);
    uint32_t seen=0;
    const IOReturn result=waiter_.wait(waiter_.cookie,fence,timeout_us,&seen);
    if(observed)*observed=seen;
    if(result==kIOReturnSuccess) {
        if((int32_t)(seen-lastSubmitted())>0) {poison();return NativeAdrenoRingFencePoisoned;}
        if((int32_t)(seen-fence)<0)return NativeAdrenoRingFenceTimeout;
        noteCompleted(seen);
        return NativeAdrenoRingFenceComplete;
    }
    return result==kIOReturnTimeout?NativeAdrenoRingFenceTimeout:NativeAdrenoRingFenceLost;
}
NativeAdrenoRingFence NativeAdrenoRing::observeFence(uint32_t fence,const NativeAdrenoRingClock *clock,uint32_t timeout_us,
    uint32_t *observed)
{
    if(observed)*observed=0;
    if(!attached_ || poisoned_)return NativeAdrenoRingFencePoisoned;
    if(!fence || (int32_t)(fence-lastSubmitted())>0)return NativeAdrenoRingFenceArgument;
    if(!waiter_.wait || !timeout_us)return poll(fence,clock,timeout_us,observed,false);
    uint32_t seen=0;
    const IOReturn result=waiter_.wait(waiter_.cookie,fence,timeout_us,&seen);
    if(observed)*observed=seen;
    if(result==kIOReturnSuccess) {
        if((int32_t)(seen-lastSubmitted())>0) {poison();return NativeAdrenoRingFencePoisoned;}
        return (int32_t)(seen-fence)>=0?NativeAdrenoRingFenceComplete:NativeAdrenoRingFenceTimeout;
    }
    return result==kIOReturnTimeout?NativeAdrenoRingFenceTimeout:NativeAdrenoRingFenceLost;
}
IOReturn NativeAdrenoRing::waitForSpace(size_t word_count,bool framed,const NativeAdrenoRingClock *clock,uint32_t timeout_us)
{
    if(!attached_ || poisoned_)return kIOReturnNotReady;
    const uint32_t size_words=(uint32_t)(ring_bytes_/4),mask=size_words-1;
    const uint32_t extra=extraWords(framed,framed);
    if(!word_count || word_count>size_words-NativeAdrenoRingGapWords-extra)return kIOReturnNoResources;
    const uint64_t start=clock && clock->now_us?clock->now_us(clock->cookie):0;
    for(;;) {
        const uint32_t used=(next_-readShadow())&mask;
        if(poisoned_)return kIOReturnIOError;
        if(word_count+extra+NativeAdrenoRingGapWords<=size_words-used)return kIOReturnSuccess;
        const uint64_t spent=clock && clock->now_us?clock->now_us(clock->cookie)-start:timeout_us;
        if(spent>=timeout_us)return kIOReturnTimeout;
        /* The CP frees space as it retires work: sleep until the next fence completes (the oldest outstanding one). */
        const uint32_t next=completedFence()+1;
        if(waiter_.wait && (int32_t)(next-lastSubmitted())<=0) {
            uint32_t seen=0;
            const IOReturn result=waiter_.wait(waiter_.cookie,next,uint32_t(timeout_us-spent),&seen);
            if(result==kIOReturnSuccess) {
                if((int32_t)(seen-lastSubmitted())>0) {poison();return kIOReturnIOError;}
                if((int32_t)(seen-next)<0)return kIOReturnTimeout;
                noteCompleted(seen);
            }
            else if(result!=kIOReturnTimeout)return result;   /* the waiter's lost-device answer */
            /* A timeout can be an interrupted sleep, not the caller's deadline. Recheck space and the shared clock above. */
        } else if(!clock || !clock->idle || clock->idle(clock->cookie))return kIOReturnTimeout;
    }
}
IOReturn NativeAdrenoRing::recover(uint32_t *last)
{
    if(last)*last=0;
    enter();
    IOReturn status=kIOReturnSuccess;
    if(!attached_)status=kIOReturnNotReady;
    else {
        for(size_t i=0;i<ring_bytes_/4;++i)ring_[i]=0;
        const uint32_t issued=seqno_;
        fence_[A830_MEMPTRS_RPTR/4]=0;fence_[A830_MEMPTRS_BV_RPTR/4]=0;
        fence_[A830_MEMPTRS_FENCE/4]=issued;fence_[NativeAdrenoRingFenceBvOffset/4]=issued;
        __atomic_thread_fence(__ATOMIC_RELEASE);
        if(io_.barrier(io_.cookie))status=kIOReturnIOError;
        next_=rptr_shadow_=0;
        noteCompleted(issued);
        poisoned_=false;reset_pending_=true;
        if(last)*last=issued;
    }
    leave();
    return status;
}

/* SPDX-License-Identifier: MIT */
/* Already included: AdrenoPM4.h */

/* Add one bit to make the field's total population odd. */
static uint32_t odd_bit(uint32_t field)
{
    uint32_t parity = 1;
    while (field) {
        parity ^= 1;
        field &= field - 1;
    }
    return parity;
}

AdrenoPM4Status AdrenoPM4Type4(uint32_t reg, uint32_t count, uint32_t *header)
{
    if (!header || reg > 0x3ffff || !count || count > 127 ||
        count - 1 > 0x3ffff - reg)
        return AdrenoPM4InvalidArgument;
    *header = 0x40000000u | count | (odd_bit(count) << 7) |
        (reg << 8) | (odd_bit(reg) << 27);
    return AdrenoPM4Success;
}

AdrenoPM4Status AdrenoPM4Type7(uint32_t opcode, uint32_t count, uint32_t *header)
{
    if (!header || opcode > 127 || count > 0x3fff)
        return AdrenoPM4InvalidArgument;
    *header = 0x70000000u | count | (odd_bit(count) << 15) |
        (opcode << 16) | (odd_bit(opcode) << 23);
    return AdrenoPM4Success;
}


/* Input: hakios/devices/ace6/gpu/CpInitService.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_INIT_SERVICE_H
#define ACE6_CP_INIT_SERVICE_H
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

/* Input: hakios/devices/ace6/gpu/MemWriteContract.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_MEM_WRITE_CONTRACT_H
#define ACE6_MEM_WRITE_CONTRACT_H
/* Input: hakios/devices/ace6/gpu/CpExecutionMemory.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_EXECUTION_MEMORY_H
#define ACE6_CP_EXECUTION_MEMORY_H
/* Already included: A830Regs.h */
/* Already included: AdrenoPM4.h */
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

/* Input: hakios/devices/ace6/gpu/CoherenceCommands.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_COHERENCE_COMMANDS_H
#define ACE6_COHERENCE_COMMANDS_H
/* Input: hakios/devices/ace6/gpu/CoherenceReadPlan.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_COHERENCE_READ_PLAN_H
#define ACE6_COHERENCE_READ_PLAN_H
/* Already included: MemWriteContract.h */
/* Already included: ArmSmmu4K.h */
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

typedef struct {
 uint32_t rc,step,reason,reg_lo,reg_hi,value_lo,value_hi,expect_lo,expect_hi,hw_inits;
 uint32_t setup_rc,microcode_done,ring_done,ring_detached,rptr,wptr;
 uint32_t exec_rc,cp_starts,target,shadow,bv_shadow,idle_us,route,sgfsr_before,sgfsr_after,sticky_gfsr,sticky_cb0,sticky_cb2;
 uint32_t health_reads,gmu_info,gmu_init;
 uint32_t secure_rc,secure_exits,secure_target,secure_shadow,secure_bv_shadow,secure_idle_us;
 uint32_t zap_authenticated,zap_resident_seen,zap_shutdown;
 uint32_t mw_rc,mw_seq,mw_observed,mw_shadow,mw_bv,mw_scratch,mw_retired_fence,mw_idle;
 uint32_t nop_fence,nop_wptr,nop_rptr,nop_scratch,nop_mask,nop_idle;
} Ace6CpHwInitReport;
typedef struct {
 void *cookie;
 uint32_t cb_base;
 int (*smmu_read)(void *,uint32_t,uint32_t *);
 int (*authenticate)(void *);
 int (*resident)(void *);
 int (*shutdown)(void *,int);
 uint32_t post_config;
 uint32_t memwrite;
 uint32_t coherence;
} Ace6CpExecutionHooks;
typedef struct {
 void *cookie;
 int (*run)(void *,void *ring,Ace6CpInitLease *,const Ace6CpSetupView *);
 int (*stopped)(void *,Ace6CpInitLease *,const Ace6CpHwInitReport *);
} Ace6CpFixedNopHooks;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_cp_hwinit(const Ace6CpControlOps *,Ace6CpInitLease *,Ace6CpHwInitReport *);
int hakios_ace6_gpu_cp_setup(const Ace6CpControlOps *,Ace6CpInitLease *,const Ace6CpSetupView *,Ace6CpHwInitReport *);
int hakios_ace6_gpu_cp_execute(const Ace6CpControlOps *,Ace6CpInitLease *,const Ace6CpSetupView *,const Ace6CpExecutionHooks *,Ace6CpHwInitReport *);
int hakios_ace6_gpu_cp_execute_fixed_nop(const Ace6CpControlOps *,Ace6CpInitLease *,const Ace6CpSetupView *,const Ace6CpExecutionHooks *,const Ace6CpFixedNopHooks *,Ace6CpHwInitReport *);
int hakios_ace6_gpu_cp_work_fixed_nop(const Ace6CpFixedNopHooks *);
#ifdef __cplusplus
}
#endif
#endif

/* SPDX-License-Identifier: MIT */

/* Already included: CpExecutionMemory.h */
/* Input: hakios/devices/ace6/gpu/CpPostVerify.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_POST_VERIFY_H
#define ACE6_CP_POST_VERIFY_H
/* Already included: A830Cp.h */
/* Already included: A830Regs.h */
/* Already included: A830HwInit.h */
/* Caller owns the diagnostic aperture hook. Failures stop immediately; no
 * compensating access can authorize returning uncertain live ownership. */
static __attribute__((unused)) inline int Ace6CpPostVerifyGmem(const A830CpIo *io,uint32_t *seen)
{
 uint32_t aperture=0;
 if(!io||!seen||!io->write32||!io->read32||!io->barrier)return -1;
 if(io->write32(io->cookie,A8XX_CP_APERTURE_CNTL_HOST,0x1000)||io->barrier(io->cookie)||
  io->read32(io->cookie,A8XX_CP_APERTURE_CNTL_HOST,&aperture)||aperture!=0x1000||
  io->read32(io->cookie,A8XX_RB_GC_GMEM_PROTECT,seen)||*seen!=A830_HWINIT_GMEM_PROTECT_VALUE)return -1;
 if(io->write32(io->cookie,A8XX_CP_APERTURE_CNTL_HOST,0)||io->barrier(io->cookie)||
  io->read32(io->cookie,A8XX_CP_APERTURE_CNTL_HOST,&aperture)||aperture)return -1;
 return 0;
}
#endif

/* Input: hakios/devices/ace6/gpu/CpCommandDoorbell.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_COMMAND_DOORBELL_H
#define ACE6_CP_COMMAND_DOORBELL_H
/* Already included: NativeAdrenoRing.h */
/* Already included: CpInitLease.h */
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

#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
extern "C" int ace6_native_client_iokit_cp_scope_end(void);
#endif
static Ace6CpCommandDoorbell *a6ci_command_gate;
static A830Cp *a6ci_live_cp;
/* One diagnostic owner; no scheduler/publication service exists. hwInit's
 * ring remains unattached. The later owned configuration wrapper alone can
 * attach real backing and execute the explicitly selected fixed packets. */
static struct {
 const Ace6CpControlOps *ops;Ace6CpInitLease *lease;unsigned depth;
 const Ace6CpExecutionHooks *hooks;Ace6CpHwInitReport *report;const Ace6CpSetupView *view;
} a6ci_binding;
static uint32_t a6ci_post_image[1024];
static int a6ci_wr(void *,uint32_t r,uint32_t v)
{
 if(a6ci_binding.depth!=1)return -1;
 if(r==A8XX_CP_RB_WPTR&&a6ci_binding.lease->step==25)
  return a6ci_command_gate?a6ci_command_gate->write(r,v):Ace6CpInitBad(a6ci_binding.lease,31);
 if(r==A8XX_CP_RB_WPTR&&a6ci_binding.lease->step==24){
  auto *s=a6ci_binding.lease;const auto *h=a6ci_binding.hooks;
  if(!h||!h->coherence||!h->resident||!h->resident(h->cookie)||
   Ace6CoherenceCommandKick(&s->coherence,reinterpret_cast<const volatile uint32_t *>(a6ci_binding.view->ring),8192,v))
   return Ace6CpInitBad(s,30);
  const int rc=Ace6CpControlWrite(a6ci_binding.ops,s,r,v);
  if(Ace6CoherenceCommandKickResult(&s->coherence,rc))return Ace6CpInitBad(s,30);return 0;
 }
 if(r==A8XX_CP_RB_WPTR&&a6ci_binding.lease->step==23){
  auto *s=a6ci_binding.lease;const auto *h=a6ci_binding.hooks;
  if(!h||!h->resident||!h->resident(h->cookie)||Ace6MemWriteKick(&s->memwrite,
   reinterpret_cast<const volatile uint32_t *>(a6ci_binding.view->ring),8192,v))return Ace6CpInitBad(s,29);
  const int rc=Ace6CpControlWrite(a6ci_binding.ops,s,r,v);
  if(Ace6MemWriteKickResult(&s->memwrite,rc))return Ace6CpInitBad(s,29);return 0;
 }
 if(r==A8XX_CP_RB_WPTR){
  uint32_t expected[12]={};const bool secure=a6ci_binding.lease->step==21;
  const auto *h=a6ci_binding.hooks;
  if(!a6ci_binding.view||(secure?Ace6CpSecurePacket(expected):Ace6CpExecutionPacket(expected))||
   (secure&&(!h||!h->resident||!h->resident(h->cookie))))return Ace6CpInitBad(a6ci_binding.lease,19);
  const auto *p=reinterpret_cast<const volatile uint32_t *>(a6ci_binding.view->ring);
  for(unsigned n=0;n<(secure?12u:10u);++n)if(p[n]!=expected[n])return Ace6CpInitBad(a6ci_binding.lease,19);
 }
 return Ace6CpControlWrite(a6ci_binding.ops,a6ci_binding.lease,r,v);
}
static int a6ci_rd(void *,uint32_t r,uint32_t *v)
{return Ace6CpControlRead(a6ci_binding.ops,a6ci_binding.lease,r,v);}
static int a6ci_barrier(void *)
{return Ace6CpControlBarrier(a6ci_binding.ops,a6ci_binding.lease);}
static void a6ci_sleep(void *,uint32_t us)
{if(a6ci_binding.ops->delay(a6ci_binding.ops->cookie,us))(void)Ace6CpInitBad(a6ci_binding.lease,8);}
static uint64_t a6ci_now(void *){return a6ci_binding.ops->now(a6ci_binding.ops->cookie);}
static void a6ci_lock(void *){if(a6ci_binding.depth++)(void)Ace6CpInitBad(a6ci_binding.lease,9);}
static void a6ci_unlock(void *){if(a6ci_binding.depth!=1)(void)Ace6CpInitBad(a6ci_binding.lease,9);else --a6ci_binding.depth;}
extern "C" int hakios_ace6_gpu_cp_bind_commands(Ace6CpCommandDoorbell *gate,const Ace6CpCommandChecks *checks,NativeAdrenoRing *ring){
 if(!gate||!checks||!ring||a6ci_command_gate||!a6ci_binding.lease||!a6ci_binding.view||a6ci_binding.depth||
  !ring->attached()||ring->poisoned()||ring->writeIndex()!=23||ring->lastSubmitted()!=1||ring->completedFence()!=1||
  ring->ringIova()!=A830_GPU_VA_RING||ring->memptrsIova()!=A830_GPU_VA_MEMPTRS||
  ring->ringBytes()!=A830_GPU_VA_RING_BYTES||ring->memptrs()!=reinterpret_cast<const volatile uint32_t *>(a6ci_binding.view->memptrs))return -1;
 if(gate->begin(a6ci_binding.lease,a6ci_binding.ops,*checks,
  reinterpret_cast<const volatile uint32_t *>(a6ci_binding.view->ring),ring->memptrs()))return -1;
 a6ci_command_gate=gate;const NativeAdrenoRingLock lock={nullptr,a6ci_lock,a6ci_unlock};ring->setLock(&lock);return 0;
}
extern "C" int hakios_ace6_gpu_cp_release_commands(Ace6CpCommandDoorbell *gate){
 if(!gate||gate!=a6ci_command_gate||a6ci_binding.lease||!gate->retired())return -1;
 a6ci_command_gate=nullptr;return 0;
}
extern "C" int hakios_ace6_gpu_cp_hwinit(const Ace6CpControlOps *o,Ace6CpInitLease *s,Ace6CpHwInitReport *out)
{
 if(!o||!s||!out||!o->read||!o->write||!o->barrier||!o->now||!o->delay||
  s->phase!=1||s->step!=10||a6ci_binding.lease)return -1;
 a6ci_binding={o,s,0,nullptr,nullptr,nullptr};
 A830Cp cp;NativeAdrenoRing ring;
 const A830CpIo io={nullptr,a6ci_wr,a6ci_rd,a6ci_barrier,a6ci_sleep,a6ci_sleep,a6ci_now,a6ci_lock,a6ci_unlock};
 IOReturn rc=cp.attach(&io,&ring);
 auto c=A830HwInitDefaults();c.ubwc_mode=5;c.highest_bank_bit=16;c.min_access_length=32;c.llcc_scid=0;
 if(!rc)rc=cp.hwInit(c);
 const auto &f=cp.failure();*out={};out->rc=static_cast<uint32_t>(rc);out->step=f.step;out->reason=f.reason;
 out->reg_lo=(uint32_t)f.reg;out->reg_hi=(uint32_t)(f.reg>>32);out->value_lo=(uint32_t)f.value;out->value_hi=(uint32_t)(f.value>>32);
 out->expect_lo=(uint32_t)f.expect;out->expect_hi=(uint32_t)(f.expect>>32);out->hw_inits=cp.record().hw_inits;
 const unsigned depth=a6ci_binding.depth;a6ci_live_cp=nullptr;a6ci_binding={};
 return Ace6CpInitComplete(s,rc||depth);
}
static int a6ce_smmu(uint32_t off,uint32_t *v)
{
 auto *h=a6ci_binding.hooks;
 if(!h||!v||a6ci_binding.lease->phase!=1||a6ci_binding.lease->step!=20||
  !(off==0x80c||off==0xc0c||off==0x48||off==h->cb_base||off==h->cb_base+0x58||off==h->cb_base+0x2058))return -1;
 a6ci_binding.report->health_reads++;*v=UINT32_MAX;
 if(h->smmu_read(h->cookie,off,v)||*v==UINT32_MAX)return Ace6CpInitBad(a6ci_binding.lease,20);return 0;
}
static IOReturn a6ce_route(void *,uint32_t *value)
{
 uint32_t smr=0,enabled=0;
 if(a6ce_smmu(0x80c,&smr)||a6ce_smmu(0xc0c,value)||a6ce_smmu(a6ci_binding.hooks->cb_base,&enabled)||
  smr!=0x80000001||(*value&0x030303ff)!=0x300||!(enabled&1))return kIOReturnNotReady;
 a6ci_binding.report->route=*value;return kIOReturnSuccess;
}
static void a6ce_sticky(void *)
{
 auto *r=a6ci_binding.report;const uint32_t b=a6ci_binding.hooks->cb_base;
 if(a6ce_smmu(0x48,&r->sticky_gfsr)||a6ce_smmu(b+0x58,&r->sticky_cb0)||a6ce_smmu(b+0x2058,&r->sticky_cb2))
  (void)Ace6CpInitBad(a6ci_binding.lease,21);
 /* Read only. Never clear inherited fault status. */
}
static int a6ce_global(void *,uint32_t *v){return a6ce_smmu(0x48,v);}
static int a6ce_gmu(void *)
{
 auto *r=a6ci_binding.report;
 if(a6ci_rd(nullptr,A8XX_GMUCX_GMU2HOST_INTR_INFO,&r->gmu_info)||
  a6ci_rd(nullptr,A8XX_GMUCX_CM3_FW_INIT_RESULT,&r->gmu_init))return -1;
 return (r->gmu_info&A830_GMU2HOST_CM3_FAULT)||(r->gmu_init&A830_GMU_FW_INIT_NMI_MASK);
}
static int a6ce_fence(void *,int clear,uint32_t *v)
{return clear?-1:a6ci_rd(nullptr,A8XX_GMUAO_AHB_FENCE_STATUS,v);}
static int a6mw_poll_idle(void *)
{
 if(a6ci_binding.ops->delay(a6ci_binding.ops->cookie,1000)){
  (void)Ace6MemWriteBad(&a6ci_binding.lease->memwrite,7);return Ace6CpInitBad(a6ci_binding.lease,29);
 }return 0;
}
/* Input: hakios/devices/ace6/gpu/XnuCoherenceCommands.cpp.inc */
/* SPDX-License-Identifier: MIT */
static int a6coh_poll_idle(void *)
{
 if(a6ci_binding.ops->delay(a6ci_binding.ops->cookie,1000)){
  (void)Ace6CoherenceCommandsBad(&a6ci_binding.lease->coherence,9);
  return Ace6CpInitBad(a6ci_binding.lease,30);
 }return 0;
}
static int a6coh_commands(NativeAdrenoRing &ring,A830Cp &cp,Ace6CpInitLease *s,
 const Ace6CpSetupView *v,const Ace6CpExecutionHooks *h)
{
 auto *c=&s->coherence;
 if(!h->resident||!hakios_ace6_gpu_coherence_enabled()||s->phase!=1||s->step!=30||
  !s->memwrite.completed||ring.writeIndex()!=23||ring.lastSubmitted()!=1||ring.completedFence()!=1||
  Ace6CoherenceCheckRingThrough(reinterpret_cast<const volatile uint32_t *>(v->ring),8192,0)||
  Ace6CoherenceCommandsBegin(c,1,h->resident(h->cookie),1))return Ace6CpInitBad(s,30);
 if(hakios_ace6_gpu_coherence_leaf_insert())return Ace6CpInitBad(s,30);
 for(unsigned n=0;n<9;++n){
  // CPU source writes happen only between completed, idle submissions.
  // This callback performs no source clean, invalidate, or republishing.
  if(n&&hakios_ace6_gpu_coherence_dirty_v9(n-1))return Ace6CpInitBad(s,30);
  if(Ace6CoherenceCommandPrepare(c,n)||!h->resident(h->cookie))return Ace6CpInitBad(s,30);
  uint32_t words[387]={};
  const int count=Ace6CoherenceCopy(n?1:0,words,387);
  if(count<0)return Ace6CpInitBad(s,30);
  s->step=24;uint32_t sequence=0,observed=0;
  a6ci_lock(nullptr);const int submitted=ring.submit(words,(unsigned)count,&sequence);a6ci_unlock(nullptr);
  if(Ace6CoherenceCommandSubmitted(c,submitted,sequence,ring.submissions(),ring.writeIndex()))
   return Ace6CpInitBad(s,30);
  const NativeAdrenoRingClock clock={nullptr,a6ci_now,a6coh_poll_idle};
  const auto waited=ring.wait(sequence,&clock,100000,&observed);
  if(waited!=NativeAdrenoRingFenceComplete){
   (void)Ace6CoherenceCommandsBad(c,10);return Ace6CpInitBad(s,30);
  }
  a6ci_lock(nullptr);const int idle=cp.waitIdle(100000);a6ci_unlock(nullptr);
  if(idle||a6ci_rd(nullptr,A8XX_RBBM_INT_0_MASK,&c->mask)||
   a6ci_rd(nullptr,A8XX_CP_SCRATCH_GLOBAL(2),&c->scratch)){
   (void)Ace6CoherenceCommandsBad(c,11);return Ace6CpInitBad(s,30);
  }
  const auto *output=reinterpret_cast<const volatile uint32_t *>(v->scratch+(n?0x200:0x100));
  if(Ace6CoherenceCommandCompleted(c,1,sequence,observed,ring.completedFence(),ring.writeIndex(),
   ring.memptrs()[0],ring.memptrs()[2],1,output,n?64:16))return Ace6CpInitBad(s,30);
  s->step=30;
  // Native owner independently checks each result before the next dirty round.
  if(n?hakios_ace6_gpu_coherence_observe_v9(n-1,sequence,ring.writeIndex(),1):
   hakios_ace6_gpu_coherence_observe_v4(sequence,ring.writeIndex(),1))return Ace6CpInitBad(s,30);
 }
 if(hakios_ace6_gpu_coherence_sources_check())return Ace6CpInitBad(s,30);
 return 0;
}

static int a6ci_configure(const Ace6CpControlOps *o,Ace6CpInitLease *s,const Ace6CpSetupView *v,const Ace6CpExecutionHooks *h,Ace6CpHwInitReport *out,const Ace6CpFixedNopHooks *fixed=nullptr)
{
 if(!o||!s||!v||!out||!o->read||!o->write||!o->barrier||!o->now||!o->delay||a6ci_binding.lease||a6ci_command_gate)return -1;
 if(fixed&&(!h||!h->authenticate||!h->resident||!h->shutdown||h->post_config!=1||h->memwrite!=1||h->coherence||!fixed->run||!fixed->stopped))return -1;
 if(!v->ring||!v->memptrs||((v->ring|v->memptrs)&16383)||
  v->ring_bytes!=A830_GPU_VA_RING_BYTES||v->memptrs_bytes!=A830_GPU_VA_KERNEL_PAGE_BYTES||
  v->ring>UINTPTR_MAX-v->ring_bytes||v->memptrs>UINTPTR_MAX-v->memptrs_bytes||
  !(v->ring+v->ring_bytes<=v->memptrs||v->memptrs+v->memptrs_bytes<=v->ring))return Ace6CpInitBad(s,15);
 if(Ace6CpSetupBegin(s))return -1;
 if(h&&(!h->smmu_read||h->cb_base<0x2000||h->cb_base>0x30000||(h->cb_base&(h->cb_base-1))))return Ace6CpInitBad(s,22);
 if(h&&((h->authenticate!=nullptr)+(h->resident!=nullptr)+(h->shutdown!=nullptr)!=0)&&
  (!h->authenticate||!h->resident||!h->shutdown))return Ace6CpInitBad(s,24);
 if(h&&(h->post_config>1||(h->post_config&&(!h->authenticate||!v->pwrup||(v->pwrup&16383)||
  v->pwrup_bytes!=4096||v->pwrup>UINTPTR_MAX-4096||
  !(v->pwrup+4096<=v->ring||v->ring+v->ring_bytes<=v->pwrup)||
  !(v->pwrup+4096<=v->memptrs||v->memptrs+v->memptrs_bytes<=v->pwrup)))))return Ace6CpInitBad(s,28);
 if(h&&(h->memwrite>1||(h->memwrite&&(!h->post_config||!v->scratch||v->scratch_bytes!=4096||
  (v->scratch&16383)||v->scratch>UINTPTR_MAX-4096||v->scratch!=v->pwrup+16384))))return Ace6CpInitBad(s,29);
 if(h&&(h->coherence>1||(h->coherence&&(!h->memwrite||!hakios_ace6_gpu_coherence_enabled()))))
  return Ace6CpInitBad(s,30);
 a6ci_binding={o,s,0,h,out,v};
 NativeAdrenoRing ring;A830Cp cp;
 const NativeAdrenoRingIo rio={nullptr,a6ci_wr,a6ci_rd,a6ci_barrier,nullptr,h?a6ce_fence:nullptr,a6ci_sleep};
 const NativeAdrenoRingCache cache={};
 IOReturn rc=ring.attach(&rio,&cache,reinterpret_cast<void *>(v->ring),v->ring_bytes,A830_GPU_VA_RING,
  reinterpret_cast<void *>(v->memptrs),v->memptrs_bytes,A830_GPU_VA_MEMPTRS);
 const A830CpIo io={nullptr,a6ci_wr,a6ci_rd,a6ci_barrier,a6ci_sleep,a6ci_sleep,a6ci_now,a6ci_lock,a6ci_unlock};
 const A830CpSmmu smmu={nullptr,a6ce_route,a6ce_sticky};
 if(!rc)rc=cp.attach(&io,&ring,h?&smmu:nullptr);
 if(!rc)a6ci_live_cp=&cp;
 /* These pinned methods do not acquire the aperture hook themselves.
  * The single diagnostic owner holds it across the entire configuration. */
 if(!rc){
  a6ci_lock(nullptr);rc=cp.loadMicrocode(A830_GPU_VA_SQE,A830_GPU_VA_AQE);
  if(Ace6CpMicrocodeComplete(s,rc))rc=kIOReturnIOError;
  if(!rc){rc=cp.startRing(A830_GPU_VA_RING,A830_GPU_VA_RING_BYTES,A830_GPU_VA_MEMPTRS);
   if(Ace6CpRingComplete(s,rc))rc=kIOReturnIOError;}
  a6ci_unlock(nullptr);
 }
 if(!rc&&h){
  if(Ace6CpExecutionBegin(s)||hakios_ace6_gpu_cp_memory_execution_begin())rc=kIOReturnNotReady;
  if(!rc){
   const A830CpHealth health={nullptr,a6ce_global,a6ce_gmu};cp.setHealth(&health);
   a6ci_lock(nullptr);rc=cp.startCp(A830_GPU_VA_PWRUP,&out->target);a6ci_unlock(nullptr);
   out->exec_rc=static_cast<uint32_t>(rc);out->cp_starts=cp.record().cp_starts;
   out->shadow=ring.memptrs()[0];out->bv_shadow=ring.memptrs()[2];out->idle_us=cp.record().idle_us;
   out->sgfsr_before=cp.record().sgfsr_before;out->sgfsr_after=cp.record().sgfsr_after;
   if(Ace6CpExecutionComplete(s,rc,out->cp_starts,ring.submissions(),out->target,out->shadow))rc=kIOReturnIOError;
   if(!rc&&h->authenticate){
    if(h->authenticate(h->cookie))rc=Ace6CpInitBad(s,24);
    else{out->zap_authenticated=1;out->zap_resident_seen=h->resident(h->cookie)?1:0;
     if(Ace6CpSecureBegin(s,out->zap_resident_seen)||hakios_ace6_gpu_cp_memory_secure_begin())rc=Ace6CpInitBad(s,24);
     if(!rc){
      a6ci_lock(nullptr);rc=cp.exitSecure(200000);a6ci_unlock(nullptr);
      out->secure_rc=static_cast<uint32_t>(rc);out->secure_exits=cp.record().secure_exits;
      out->secure_target=ring.writeIndex();out->secure_shadow=ring.memptrs()[0];out->secure_bv_shadow=ring.memptrs()[2];out->secure_idle_us=cp.record().idle_us;
      if(Ace6CpSecureComplete(s,rc,out->secure_exits,ring.submissions(),out->secure_target,out->secure_shadow))rc=kIOReturnIOError;
     }
    }
   }
   if(!rc&&h->post_config){
    if(Ace6CpPostBegin(s,h->resident(h->cookie))||hakios_ace6_gpu_cp_memory_post_begin(s->secure_done))rc=Ace6CpInitBad(s,28);
    if(!rc)rc=cp.programGmemProtect();
    if(!rc){a6ci_lock(nullptr);rc=Ace6CpPostVerifyGmem(&io,&s->post.gmem);a6ci_unlock(nullptr);}
    if(!rc)rc=cp.patchPwrup(reinterpret_cast<void *>(v->pwrup));
    if(!rc&&Ace6CpPostExpected(&s->post,a6ci_post_image))rc=kIOReturnIOError;
    if(!rc){
     const auto *actual=reinterpret_cast<const volatile uint8_t *>(v->pwrup);
     const auto *want=reinterpret_cast<const uint8_t *>(a6ci_post_image);
     for(unsigned n=0;n<4096;++n){if(actual[n]!=want[n]){rc=kIOReturnIOError;break;}s->post.checked=n+1;}
     s->post.page_hash=Ace6CpPostHash(want,4096);
    }
    if(!rc)rc=hakios_ace6_gpu_cp_memory_post_commit(a6ci_post_image,4096);
    if(Ace6CpPostComplete(s,rc))rc=kIOReturnIOError;
   }
   if(!rc&&h->memwrite){
    if(Ace6MemWriteBegin(&s->memwrite,s->post.done,h->resident(h->cookie),1)||
     hakios_ace6_gpu_cp_memory_memwrite_begin(s->post.done,1))rc=Ace6CpInitBad(s,29);
    if(!rc){
     s->step=23;uint32_t expected[23]={};(void)Ace6MemWriteExpected(expected);
     a6ci_lock(nullptr);rc=ring.submit(expected+12,4,&out->mw_seq);a6ci_unlock(nullptr);
     if(Ace6MemWriteSubmitted(&s->memwrite,rc,out->mw_seq,ring.submissions(),ring.writeIndex()))rc=Ace6CpInitBad(s,29);
    }
    if(!rc){
     const NativeAdrenoRingClock clock={nullptr,a6ci_now,a6mw_poll_idle};
     const auto waited=ring.wait(out->mw_seq,&clock,100000,&out->mw_observed);
     out->mw_retired_fence=ring.completedFence();
     if(waited!=NativeAdrenoRingFenceComplete)rc=Ace6CpInitBad(s,29);
    }
    if(!rc){
     a6ci_lock(nullptr);rc=cp.waitIdle(100000);a6ci_unlock(nullptr);
     out->mw_idle=rc?0:1;out->mw_shadow=ring.memptrs()[0];out->mw_bv=ring.memptrs()[2];
     out->mw_scratch=*reinterpret_cast<const volatile uint32_t *>(v->scratch);
     if(!rc&&(a6ci_rd(nullptr,A8XX_RBBM_INT_0_MASK,&s->mw_irq_mask)||
      a6ci_rd(nullptr,A8XX_CP_SCRATCH_GLOBAL(2),&s->mw_scratch_reg)))rc=kIOReturnIOError;
     if(!rc&&(s->mw_irq_mask||s->mw_scratch_reg!=1||Ace6MemWriteCompleted(&s->memwrite,1,
      out->mw_retired_fence,out->mw_observed,s->mw_rptr,out->mw_shadow,out->mw_bv,out->mw_scratch)))rc=kIOReturnIOError;
     if(!rc)s->step=30;
    }
    out->mw_rc=static_cast<uint32_t>(rc);
    if(rc){(void)Ace6MemWriteBad(&s->memwrite,9);(void)Ace6CpInitBad(s,29);}
   }
   if(!rc&&h->coherence)rc=a6coh_commands(ring,cp,s,v,h);
   if(!rc&&fixed){
    if(fixed->run(fixed->cookie,&ring,s,v))rc=Ace6CpInitBad(s,32);
    const unsigned goal_fence=s->command_goal_fence?s->command_goal_fence:2;
    const unsigned goal_wptr=Ace6CpStopWptr(s);
    if(!Ace6CpValidStopTarget(s->command_dynamic_goal,goal_fence,goal_wptr))rc=Ace6CpInitBad(s,32);
    if(!rc&&(!a6ci_command_gate||s->command_phase!=1||!s->command_drained||s->step!=30||
     ring.lastSubmitted()!=goal_fence||ring.writeIndex()!=goal_wptr))rc=Ace6CpInitBad(s,32);
    if(!rc){uint32_t observed=0;const NativeAdrenoRingClock clock={nullptr,a6ci_now,nullptr};
     if(ring.wait(goal_fence,&clock,0,&observed)!=NativeAdrenoRingFenceComplete||observed!=goal_fence)rc=Ace6CpInitBad(s,32);
     out->nop_fence=observed;out->nop_wptr=ring.writeIndex();}
    if(!rc){a6ci_lock(nullptr);rc=cp.waitIdle(100000);
     if(!rc&&(a6ci_rd(nullptr,A8XX_CP_RB_RPTR,&out->nop_rptr)||a6ci_rd(nullptr,A8XX_CP_SCRATCH_GLOBAL(2),&out->nop_scratch)||a6ci_rd(nullptr,A8XX_RBBM_INT_0_MASK,&out->nop_mask)))rc=kIOReturnIOError;
     a6ci_unlock(nullptr);out->nop_idle=rc?0:1;
     if(rc||out->nop_rptr!=goal_wptr||out->nop_scratch!=goal_fence||out->nop_mask)rc=Ace6CpInitBad(s,32);}
   }
   if(!rc)rc=Ace6CpInitStop(o,s);
   if(!rc&&fixed&&(fixed->stopped(fixed->cookie,s,out)||s->command_phase!=2))rc=Ace6CpInitBad(s,33);
   if(!rc&&h->memwrite){
    if(Ace6MemWriteStopped(&s->memwrite,out->mw_idle,s->stop_done,s->gx_ack,s->client_ack,s->arb_ack,s->mw_irq_mask==0))
     rc=Ace6CpInitBad(s,29);
    if(!rc&&h->coherence){
     if(hakios_ace6_gpu_coherence_leaf_remove(s->stop_done)||
      Ace6CoherenceCommandsStopped(&s->coherence,s->stop_done,s->gx_ack,s->client_ack,s->arb_ack,1)||
      hakios_ace6_gpu_cp_memory_coherence_stopped(s->coherence.sample[8].retired,s->coherence.rptr,
       s->coherence.sample[8].idle,s->gx_ack,s->client_ack,s->arb_ack,s->coherence.mask==0))rc=Ace6CpInitBad(s,30);
    }else if(!fixed&&!rc&&hakios_ace6_gpu_cp_memory_memwrite_stopped(out->mw_retired_fence,s->mw_rptr,out->mw_idle,
      s->gx_ack,s->client_ack,s->arb_ack,s->mw_irq_mask==0))rc=Ace6CpInitBad(s,29);
   }
   if(!rc&&h->authenticate)rc=hakios_ace6_gpu_cp_memory_secure_stopped(s->secure_done,s->stop_done);
   if(!rc)rc=hakios_ace6_gpu_cp_memory_execution_stopped(s->exec_done,s->stop_done);
  }
 }
 const auto &f=cp.failure();
 out->setup_rc=static_cast<uint32_t>(rc);out->microcode_done=s->microcode_done;out->ring_done=s->ring_done;
 out->rptr=cp.record().rptr_at_start;out->wptr=cp.record().wptr_at_start;
 if(rc){out->step=f.step;out->reason=f.reason;out->reg_lo=(uint32_t)f.reg;out->reg_hi=(uint32_t)(f.reg>>32);
  out->value_lo=(uint32_t)f.value;out->value_hi=(uint32_t)(f.value>>32);out->expect_lo=(uint32_t)f.expect;out->expect_hi=(uint32_t)(f.expect>>32);}
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
 if(fixed&&ace6_native_client_iokit_cp_scope_end()&&!rc){rc=Ace6CpInitBad(s,34);out->setup_rc=(uint32_t)rc;}
#endif
 if(!rc){rc=ring.detach();if(!rc)out->ring_detached=1;else out->setup_rc=static_cast<uint32_t>(rc);}
 if(!rc&&h&&h->authenticate){
  rc=h->shutdown(h->cookie,s->stop_done&&s->secure_done);
  if(!rc)out->zap_shutdown=1;else{out->setup_rc=static_cast<uint32_t>(rc);(void)Ace6CpInitBad(s,25);}
 }
 const unsigned depth=a6ci_binding.depth;a6ci_live_cp=nullptr;a6ci_binding={};
 return rc||depth||!s->ring_done||!out->ring_detached?Ace6CpInitBad(s,16):0;
}
extern "C" int hakios_ace6_gpu_cp_setup(const Ace6CpControlOps *o,Ace6CpInitLease *s,const Ace6CpSetupView *v,Ace6CpHwInitReport *out)
{return a6ci_configure(o,s,v,nullptr,out);}
extern "C" int hakios_ace6_gpu_cp_execute(const Ace6CpControlOps *o,Ace6CpInitLease *s,const Ace6CpSetupView *v,const Ace6CpExecutionHooks *h,Ace6CpHwInitReport *out)
{return h?a6ci_configure(o,s,v,h,out):-1;}
extern "C" int hakios_ace6_gpu_cp_execute_fixed_nop(const Ace6CpControlOps *o,Ace6CpInitLease *s,const Ace6CpSetupView *v,const Ace6CpExecutionHooks *h,const Ace6CpFixedNopHooks *fixed,Ace6CpHwInitReport *out)
{return h&&fixed?a6ci_configure(o,s,v,h,out,fixed):-1;}

extern "C" int hakios_ace6_gpu_cp_commands_idle(void){if(!a6ci_live_cp||!a6ci_binding.lease||a6ci_binding.depth||a6ci_binding.lease->phase!=1||a6ci_binding.lease->step!=25)return 0;a6ci_lock(nullptr);const auto result=a6ci_live_cp->waitIdle(100000);a6ci_unlock(nullptr);return result==kIOReturnSuccess?1:0;}
