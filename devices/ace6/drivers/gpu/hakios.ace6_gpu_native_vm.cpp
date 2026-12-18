#define NATIVE_ADRENO_XNU16K 1
#define HAKIOS_ACE6_GPU_NATIVE_VM 1
#define HAKIOS_ACE6_GPU_NATIVE_CLIENT 1
/* Input: hakios/devices/ace6/gpu/XnuNativeVmService.cpp.inc */
/* SPDX-License-Identifier: MIT */
/* Input: hakios/devices/ace6/gpu/NativeVmService.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_VM_SERVICE_H
#define ACE6_NATIVE_VM_SERVICE_H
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

/* Input: hakios/devices/ace6/gpu/NativeVmSmmuAdapter.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_VM_SMMU_ADAPTER_H
#define ACE6_NATIVE_VM_SMMU_ADAPTER_H
/* Input: hakios/devices/ace6/gpu/NativeVmBinding.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_VM_BINDING_H
#define ACE6_NATIVE_VM_BINDING_H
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
/* Already included: ArmSmmu4KContext.h */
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

#include <IOKit/IOBufferMemoryDescriptor.h>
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

#include <string.h>
/* Private owner for a native live topology. It never reinterprets a fixed
 * diagnostic table as a live arena and never programs a context or route.
 * The platform must expose these exact tables, then prove the live CB0 image.
 * Borrowed CP slices retain their parent data until full root retirement. */
struct Ace6NativeVmLayout {
 uint64_t aperture,client_start,client_bytes;
 size_t span_capacity;
};
struct Ace6NativeVmProofs {
 void *cookie;
 int (*inactive)(void *,uint64_t,size_t);
 int (*live)(void *,uint64_t,size_t);
 int (*masters_stopped)(void *);
 int (*roots_cleared)(void *,uint64_t);
};
struct Ace6NativeVmReport {
 unsigned phase,code,prepared,attached,mapped,unmapped,detached,retired;
 unsigned kernel_objects,kernel_leaves,table_pages,holds;
 unsigned fault_attempted,fault_failed;
 uint64_t table_pa,data_pa,aperture;
};
class Ace6NativeVmBinding final {
 NativeAdrenoMemory *tables_=nullptr,*data_=nullptr;
 NativeAdrenoMemory kernel_[6];uint64_t handles_[6]{};
 NativeAdrenoVm vm_;
 ArmSmmu4KLiveArena arena_{};ArmSmmu4KLiveState state_{};
 ArmSmmu4KLiveVisibility visibility_{};ArmSmmu4KContextConfig context_{};
 Ace6NativeVmProofs proofs_{};Ace6NativeVmLayout layout_{};
 Ace6NativeVmReport report_{};
 NativeAdrenoSmmuProgrammer programmer_{};bool has_programmer_=false;
 int bad(unsigned code){
  if(!report_.code)report_.code=code;report_.phase=5;
  if(has_programmer_&&!vm_.poisoned()&&!report_.fault_attempted){
   static const ArmSmmu4KStream routes[2]={{0,0},{3,1}};
   report_.fault_attempted=1;
   report_.fault_failed=programmer_.fault(programmer_.cookie,0,routes,2)!=kIOReturnSuccess;
  }
  // A failed operation never drops the parent references or retries a map.
  if(tables_&&tables_->backed())tables_->quarantine();
  if(data_&&data_->backed())data_->quarantine();
  return -1;
 }
 bool live()const{return tables_&&proofs_.live&&proofs_.live(proofs_.cookie,report_.table_pa,tables_->bytes())==1;}
public:
 Ace6NativeVmBinding()=default;
 Ace6NativeVmBinding(const Ace6NativeVmBinding&)=delete;
 Ace6NativeVmBinding&operator=(const Ace6NativeVmBinding&)=delete;
 const Ace6NativeVmReport &report()const{return report_;}
 ArmSmmu4KContextConfig *context(){return report_.phase==1&&report_.prepared?&context_:nullptr;}
 const Ace6NativeVmLayout &layout()const{return layout_;}
 const ArmSmmu4KLiveState &state()const{return state_;}
 /* Kernel-only access. Each user client must setScope() to layout's window. */
 NativeAdrenoVm *vm(){if(report_.phase!=2)return nullptr;if(!live()){bad(10);return nullptr;}return &vm_;}
 bool canReturn()const{return (report_.phase==0||report_.phase==4)&&!report_.holds&&!vm_.attached();}
 int prepare(NativeAdrenoMemory *tables,NativeAdrenoMemory *data,
  const Ace6NativeVmLayout &layout,uint32_t id0,uint32_t id2,const Ace6NativeVmProofs &proofs){
  if(report_.phase||!tables||!data||tables==data||!proofs.inactive||!proofs.live||!proofs.masters_stopped||!proofs.roots_cleared||
   !tables->backed()||!data->backed()||!tables->mapping()||!data->mapping()||
   tables->quarantined()||data->quarantined()||tables->writeCombined()||!data->writeCombined()||
   tables->spanCount()!=1||data->spanCount()!=1||!data->descriptor()||
   tables->spans()[0].offset||data->spans()[0].offset||
   tables->bytes()!=tables->backingBytes()||data->bytes()!=Ace6CpBackingBytes||data->backingBytes()!=data->bytes()||
   tables->spans()[0].bytes!=tables->bytes()||data->spans()[0].bytes!=data->bytes()||
   ((tables->spans()[0].physical|data->spans()[0].physical|tables->bytes())&16383)||
   !layout.aperture||(layout.aperture&4095)||layout.aperture>(UINT64_C(1)<<32)||
   !layout.client_bytes||layout.client_start<0x800000||
   ((layout.client_start|layout.client_bytes)&4095)||layout.client_start>layout.aperture||
   layout.client_bytes>layout.aperture-layout.client_start||layout.span_capacity<7||layout.span_capacity>262144)
   return -1;
  for(const auto &r:Ace6CpRanges)if(r.iova>=layout.client_start||r.bytes>layout.client_start-r.iova||
    r.offset>Ace6CpBackingBytes||r.bytes>Ace6CpBackingBytes-r.offset)return -1;
  if(layout.client_start<0x4c00000&&0x4000000<layout.client_start+layout.client_bytes)return -1;
  const uint64_t tp=tables->spans()[0].physical,dp=data->spans()[0].physical;
  if(tp>=(UINT64_C(1)<<36)||tables->bytes()>(UINT64_C(1)<<36)-tp||
   dp>=(UINT64_C(1)<<36)||data->bytes()>(UINT64_C(1)<<36)-dp||
   (tp<dp+data->bytes()&&dp<tp+tables->bytes())||proofs.inactive(proofs.cookie,tp,tables->bytes())!=1)return -1;
  tables_=tables;data_=data;layout_=layout;proofs_=proofs;
  report_.phase=1;report_.table_pa=tp;report_.data_pa=dp;report_.aperture=layout.aperture;
  if(tables_->holdForDevice())return bad(1);report_.holds|=1;
  if(data_->holdForDevice())return bad(1);report_.holds|=2;
  arena_={{39,36,tp,(size_t)(layout.aperture/4096)},0,layout.aperture,0,
   static_cast<volatile uint64_t *>(tables_->mapping()),tables_->bytes()/4096,nullptr,0};
  if(ArmSmmu4KLivePrepare(&arena_,&state_)||state_.tables.leaf_pages||
   tables_->publishForDevice(0,state_.tables.table_pages*4096,false)||
   NativeAdrenoBindSmmuVisibility(tables_,&visibility_))return bad(2);
  ArmSmmu4KLiveResult audit{};
  if(ArmSmmu4KLiveAudit(&arena_,&state_,nullptr,0,&audit))return bad(2);
  context_={&arena_.config,nullptr,&state_.tables,nullptr,id0,id2,1,0,0,0};
  ArmSmmu4KContextImage image{};
  if(ArmSmmu4KEncodeContext(&context_,&image))return bad(2);
  report_.table_pages=(unsigned)state_.tables.table_pages;report_.prepared=1;return 0;
 }
 int attach(const NativeAdrenoSmmuProgrammer *programmer){
  if(report_.phase!=1||!report_.prepared||!programmer||!programmer->io||!programmer->verify||
   !programmer->fault||programmer->id0!=context_.id0||programmer->id2!=context_.id2)return -1;
  programmer_=*programmer;has_programmer_=true;
  if(!live())return bad(3);
  static const ArmSmmu4KStream routes[2]={{0,0},{3,1}};
  const NativeAdrenoSmmuBinding binding={programmer,&context_,0,0x20000,routes,2};
  const NativeAdrenoVmRegion lower={tables_,&arena_,&state_};
  if(vm_.attach(binding,&lower,nullptr,layout_.span_capacity,1024))return bad(4);
  report_.attached=1;
  if(vm_.reserveWindow(0,0x100000))return bad(4);
  // A bounded diagnostic aperture may stop below GMEM. Larger profiles reserve it.
  if(layout_.aperture>0x4000000){const uint64_t tail=layout_.aperture-0x4000000;
   if(vm_.reserveWindow(0x4000000,tail<0xc00000?tail:0xc00000))return bad(4);
  }
  for(unsigned i=0;i<6;++i){const auto &r=Ace6CpRanges[i];
   if(!live()||kernel_[i].importDevice(data_->descriptor(),r.offset,r.bytes)||
    kernel_[i].spanCount()!=1||kernel_[i].spans()[0].physical!=report_.data_pa+r.offset||
    vm_.map(&kernel_[i],0,r.iova,r.permissions,0,2,&handles_[i]))return bad(5);
   report_.kernel_objects++;report_.kernel_leaves+=r.bytes/4096;
  }
  if(vm_.objectCount()!=6||vm_.mappedBytes()!=46*4096||vm_.spanCount()!=6)return bad(5);
  report_.mapped=1;report_.phase=2;return 0;
 }
 int detachAfterStop(){
  if(report_.phase!=2)return -1;
  if(!live()||vm_.poisoned())return bad(6);
  /* Refusal before mutation: clients/jobs must retire first; the caller may
   * finish them and invoke this stage once quiescence is actually proved. */
  if(proofs_.masters_stopped(proofs_.cookie)!=1||vm_.objectCount()!=6||vm_.spanCount()!=6)return -1;
  for(uint64_t handle:handles_)if(!vm_.idle(handle))return -1;
  for(unsigned i=6;i>0;--i){
   if(!live()||vm_.unmap(handles_[i-1]))return bad(7);
   handles_[i-1]=0;report_.unmapped++;
  }
  if(vm_.objectCount()||vm_.spanCount()||vm_.mappedBytes()||vm_.detach())return bad(7);
  report_.detached=1;report_.phase=3;return 0;
 }
 int retireAfterRootsCleared(){
  if(report_.phase!=3||!report_.detached||vm_.attached())return -1;
  if(proofs_.masters_stopped(proofs_.cookie)!=1||proofs_.roots_cleared(proofs_.cookie,report_.table_pa)!=1)return -1;
  ArmSmmu4KLiveResult audit{};
  if(ArmSmmu4KLiveAudit(&arena_,&state_,nullptr,0,&audit))return bad(8);
  for(unsigned i=6;i>0;--i){if(kernel_[i-1].deviceReferences()||kernel_[i-1].release())return bad(9);}
  if(data_->retireAfterQuiescence())return bad(9);report_.holds&=~2u;
  if(tables_->retireAfterQuiescence())return bad(9);report_.holds&=~1u;
  report_.retired=1;report_.phase=4;return 0;
 }
};
#endif

/* Policy for the native VM's existing, owned CB0. It does not program roots,
 * enable a bank, route streams, power hardware or clear fault status. The
 * platform supplies its real MMIO and exclusive diagnostic-thread lease.
 * Binding this policy alone neither acquires that lease nor proves hardware. */
struct Ace6NativeVmAccess {
 void *cookie;const ArmSmmu4KIo *raw;
 int (*thread)(void *);
 int (*owned)(void *,uint64_t,size_t);
 /* Fresh exclusive ownership and no live walker may refer to this new pool. */
 int (*inactive)(void *,uint64_t,size_t);
 int (*masters_stopped)(void *);
 int (*roots_retired)(void *,uint64_t);
};
struct Ace6NativeVmSmmuReport {
 unsigned bound,live_checks,denied,reads,writes32,writes64,barriers;
 unsigned fault_calls,faulted,fault_failed;
 uint32_t last_offset,last_value;
};
class Ace6NativeVmSmmuAdapter final {
 Ace6NativeVmAccess access_{};ArmSmmu4KIo io_{};NativeAdrenoSmmuProgrammer programmer_{};
 ArmSmmu4KContextImage want_{};Ace6NativeVmSmmuReport report_{};
 uint64_t table_pa_=0,aperture_=0;size_t table_bytes_=0;
 bool configured_=false;
 bool owner()const{return report_.bound&&access_.thread(access_.cookie)==1&&
  access_.owned(access_.cookie,table_pa_,table_bytes_)==1;}
 int deny(){report_.denied++;return -1;}
 int read(size_t off,uint32_t *value){
  if(!value||off>0x3fffc||(off&3))return -1;
  report_.last_offset=(uint32_t)off;report_.reads++;
  const int rc=access_.raw->read32(access_.raw->cookie,off,value);
  if(!rc)report_.last_value=*value;return rc;
 }
 static bool routes(unsigned bank,const ArmSmmu4KStream *s,size_t n){
  return bank==0&&s&&n==2&&s[0].slot==0&&s[0].sid==0&&s[1].slot==3&&s[1].sid==1;
 }
 static int tlbRead(void *p,size_t off,uint32_t *v){
  auto &s=*static_cast<Ace6NativeVmSmmuAdapter *>(p);
  if(!s.owner()||s.report_.fault_calls||!v||
   (off!=0x207f4&&off!=0x20058&&off!=0x20060&&off!=0x20064&&off!=0x20068))return s.deny();
  return s.read(off,v);
 }
 static int tlbWrite32(void *p,size_t off,uint32_t value){
  auto &s=*static_cast<Ace6NativeVmSmmuAdapter *>(p);
  if(!s.owner()||s.report_.fault_calls||!((off==0x20610&&value==1)||
   (off==0x207f0&&value==UINT32_MAX)))return s.deny();
  s.report_.writes32++;return s.access_.raw->write32(s.access_.raw->cookie,off,off==0x207f0?1:value);
 }
 static int tlbWrite64(void *p,size_t off,uint64_t value){
  auto &s=*static_cast<Ace6NativeVmSmmuAdapter *>(p);
  if(!s.owner()||s.report_.fault_calls||off!=0x20620||
   (value>>48)!=1||(value&UINT64_C(0x0000ffff00000000))||
   (value&UINT64_C(0xffffffff))>=s.aperture_/4096)return s.deny();
  s.report_.writes64++;return s.access_.raw->write64(s.access_.raw->cookie,off,value);
 }
 static int barrier(void *p){
  auto &s=*static_cast<Ace6NativeVmSmmuAdapter *>(p);
  if(!s.owner()||s.report_.fault_calls)return s.deny();
  s.report_.barriers++;return s.access_.raw->barrier(s.access_.raw->cookie);
 }
 static IOReturn verify(void *p,unsigned bank,const ArmSmmu4KStream *streams,size_t count){
  auto &s=*static_cast<Ace6NativeVmSmmuAdapter *>(p);
  return routes(bank,streams,count)&&s.live(s.table_pa_,s.table_bytes_)?kIOReturnSuccess:kIOReturnNotReady;
 }
 static IOReturn fault(void *p,unsigned bank,const ArmSmmu4KStream *streams,size_t count){
  auto &s=*static_cast<Ace6NativeVmSmmuAdapter *>(p);
  if(!routes(bank,streams,count)||!s.owner()||s.report_.fault_calls)return kIOReturnNotReady;
  s.report_.fault_calls=1;
  for(unsigned i=0;i<2;++i){const unsigned slot=i?3:0;uint32_t smr=0,value=0;
   if(s.read(0x800+4*slot,&smr)||s.read(0xc00+4*slot,&value)||
    smr!=(0x80000000u|(i?1u:0u))||
    ((value&0x030303ff)!=0x300&&(value&0x030303ff)!=0x20300)){s.report_.fault_failed=1;continue;}
   if((value&0x030303ff)!=0x20300){s.report_.writes32++;
    if(s.access_.raw->write32(s.access_.raw->cookie,0xc00+4*slot,0x20300)){s.report_.fault_failed=1;continue;}}
   if(s.access_.raw->barrier(s.access_.raw->cookie)||s.read(0xc00+4*slot,&value)||
    (value&0x030303ff)!=0x20300)s.report_.fault_failed=1;else s.report_.faulted|=1u<<i;
  }
  return !s.report_.fault_failed&&s.report_.faulted==3?kIOReturnSuccess:kIOReturnIOError;
 }
 static int proofLive(void *p,uint64_t pa,size_t bytes){return static_cast<Ace6NativeVmSmmuAdapter *>(p)->live(pa,bytes)?1:0;}
 static int proofInactive(void *p,uint64_t pa,size_t bytes){auto &s=*static_cast<Ace6NativeVmSmmuAdapter *>(p);
  return s.configured_&&!s.report_.bound&&pa==s.table_pa_&&bytes==s.table_bytes_&&
   s.access_.thread(s.access_.cookie)==1&&s.access_.owned(s.access_.cookie,pa,bytes)==1&&s.access_.inactive(s.access_.cookie,pa,bytes)==1;
 }
 static int proofStop(void *p){auto &s=*static_cast<Ace6NativeVmSmmuAdapter *>(p);
  return s.owner()&&s.access_.masters_stopped(s.access_.cookie)==1;}
 static int proofRoots(void *p,uint64_t pa){auto &s=*static_cast<Ace6NativeVmSmmuAdapter *>(p);
  if(!s.owner()||pa!=s.table_pa_||s.access_.roots_retired(s.access_.cookie,pa)!=1)return 0;
  const unsigned offsets[]={0x20000,0x20020,0x20024,0x20028,0x2002c};
  for(unsigned off:offsets){uint32_t v=1;if(s.read(off,&v)||v)return 0;}
  const unsigned slots[]={0,3};
  for(unsigned slot:slots){uint32_t v=0;if(s.read(0xc00+4*slot,&v)||(v&0x030303ff)!=0x20300)return 0;}
  return 1;
 }
public:
 Ace6NativeVmSmmuAdapter()=default;
 Ace6NativeVmSmmuAdapter(const Ace6NativeVmSmmuAdapter&)=delete;
 Ace6NativeVmSmmuAdapter&operator=(const Ace6NativeVmSmmuAdapter&)=delete;
 int prepareAccess(const Ace6NativeVmAccess &access,uint64_t pa,size_t bytes,uint64_t aperture){
  if(configured_||!pa||!bytes||((pa|bytes)&16383)||pa>=(UINT64_C(1)<<36)||
   bytes>(UINT64_C(1)<<36)-pa||!aperture||(aperture&4095)||aperture>(UINT64_C(1)<<32)||
   !access.raw||access.raw->register_bytes!=0x40000||!access.raw->read32||!access.raw->write32||
   !access.raw->write64||!access.raw->barrier||!access.thread||!access.owned||!access.inactive||
   !access.masters_stopped||!access.roots_retired)return -1;
  access_=access;table_pa_=pa;table_bytes_=bytes;aperture_=aperture;configured_=true;return 0;
 }
 int bind(const Ace6NativeVmAccess &access,const ArmSmmu4KContextConfig *c,uint64_t pa,size_t bytes,uint64_t aperture,uint32_t id1){
  if(!configured_||access.cookie!=access_.cookie||access.raw!=access_.raw||
   pa!=table_pa_||bytes!=table_bytes_||aperture!=aperture_||
   report_.bound||!c||!c->lower||!c->lower_tables||c->upper||c->upper_tables||
   c->asid!=1||c->coherent_walk||c->stall_on_fault||c->continue_after_fault||
   c->lower->input_bits!=39||c->lower->output_bits!=36||c->lower->table_physical!=pa||
   !pa||!bytes||((pa|bytes)&16383)||!aperture||(aperture&4095)||aperture>(UINT64_C(1)<<32)||
   !access.raw||access.raw->register_bytes!=0x40000||!access.raw->read32||!access.raw->write32||
   !access.raw->write64||!access.raw->barrier||!access.thread||!access.owned||
   !access.masters_stopped||!access.roots_retired||ArmSmmu4KEncodeContext(c,&want_))return -1;
  want_.tcr&=~(3u<<30);want_.ttbr1=0;want_.sctlr=0x27;want_.mair0=0xf404ff44;
  io_={this,0x40000,tlbRead,nullptr,tlbWrite32,tlbWrite64,barrier};
  programmer_={this,&io_,c->id0,id1,c->id2,nullptr,nullptr,nullptr,verify,fault,nullptr,true};
  report_.bound=1;return 0;
 }
 bool live(uint64_t pa,size_t bytes){
  report_.live_checks++;if(!owner()||report_.fault_calls||pa!=table_pa_||bytes!=table_bytes_)return false;
  const unsigned offs[]={0x1000,0x1800,0x20000,0x20010,0x20030,0x20038,0x2003c,0x20020,0x20024,0x20028,0x2002c};
  const uint32_t expected[]={want_.cbar,want_.cba2r,want_.sctlr,want_.tcr2,want_.tcr,want_.mair0,want_.mair1,
   (uint32_t)want_.ttbr0,(uint32_t)(want_.ttbr0>>32),0,0};
  for(unsigned i=0;i<sizeof offs/sizeof *offs;++i){uint32_t value=0;if(read(offs[i],&value))return false;
   if(offs[i]==0x20010){if((value^expected[i])&~(value&~expected[i]&0x60u))return false;}
   else if(value!=expected[i])return false;
  }
  for(unsigned i=0;i<2;++i){const unsigned slot=i?3:0;uint32_t smr=0,s2cr=0;
   if(read(0x800+slot*4,&smr)||read(0xc00+slot*4,&s2cr)||
    smr!=(0x80000000u|(i?1u:0u))||(s2cr&0x030303ff)!=0x300)return false;
  }return true;
 }
 Ace6NativeVmProofs proofs(){return {this,proofInactive,proofLive,proofStop,proofRoots};}
 const NativeAdrenoSmmuProgrammer *programmer()const{return report_.bound?&programmer_:nullptr;}
 const ArmSmmu4KContextImage &expected()const{return want_;}
 const Ace6NativeVmSmmuReport &report()const{return report_;}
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

#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
/* Already included: NativeClientBoot.h */
/* Input: hakios/devices/ace6/gpu/NativeClientIokit.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_CLIENT_IOKIT_H
#define ACE6_NATIVE_CLIENT_IOKIT_H
/* Already included: NativeAdrenoVm.h */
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

/* Input: hakios/devices/ace6/gpu/Ace6DeviceInfo.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_DEVICE_INFO_H
#define ACE6_DEVICE_INFO_H
/* Already included: NativeAdrenoABI.h */
/* Already included: A830Regs.h */
/* Input: hakios/devices/ace6/gpu/generated/Ace6GpuInputs.h */
// SPDX-License-Identifier: BSD-2-Clause-Patent
// Generated by devices/ace6/gpu/derive-board.py from the PLQ110 live Android FDT.
// Generator interface: Shad0w23333/UniXNU-Pagani_SM8750 @ 25b110978fec628cc29bf5bd1b5b5ce830156bfd.
// Board inputs only; this header performs no register access and allocates no GPU memory.
// ACE6_GPU_BIN_INITIAL is qcom,initial-pwrlevel, the DT index (0 = fastest), as KGSL reads it.
#define ACE6_GPU_INPUTS_DIGEST "1adad66c9eb2f5210fdcfe25ab0a23077c22e52866e4bdf279b9d6b856fa82c1"
#define ACE6_GPU_RUNTIME_DT_DIGEST "52899bfa5c320d960674a46b2437f0efbacca7e97428d33da0b8a0d1fe966cd1"
#define ACE6_GPU_WINDOW_GPU {0x3d00000ULL, 0x40000ULL}  // Ace6 live GPU reg kgsl_3d0_reg_memory
#define ACE6_GPU_WINDOW_RSCC {0x3d50000ULL, 0x10000ULL}  // Ace6 live GPU reg rscc
#define ACE6_GPU_WINDOW_CX_DBGC {0x3d61000ULL, 0x3000ULL}  // Ace6 live GPU reg cx_dbgc
#define ACE6_GPU_WINDOW_CX_MISC {0x3d9e000ULL, 0x2000ULL}  // Ace6 live GPU reg cx_misc
#define ACE6_GPU_WINDOW_GMU {0x3d37000ULL, 0x68000ULL}  // Ace6 live GMU reg gmu
#define ACE6_GPU_WINDOW_GMU_AO {0x3d40000ULL, 0x10000ULL}  // Ace6 live GMU reg gmu_ao_blk_dec0
#define ACE6_GPU_WINDOW_GPUCC {0x3d90000ULL, 0x9800ULL}  // Ace6 live /soc/clock-controller@3d90000
#define ACE6_GPU_WINDOW_GCC {0x100000ULL, 0x1f4200ULL}  // Ace6 live /soc/clock-controller@100000
#define ACE6_GPU_WINDOW_SMMU {0x3da0000ULL, 0x40000ULL}  // Ace6 live /soc/kgsl-smmu@3da0000
#define ACE6_GPU_WINDOW_CMD_DB {0x81c60000ULL, 0x20000ULL}  // Ace6 live /reserved-memory/aop_cmd_db_region@81c60000
#define ACE6_GPU_WINDOW_SMEM {0x81d00000ULL, 0x200000ULL}  // Ace6 live /reserved-memory/smem_region@81d00000
#define ACE6_GPU_WINDOW_ZAP {0x9b09a000ULL, 0x2000ULL}  // Ace6 live /reserved-memory/gpu_microcode_region@9b09a000
#define ACE6_GPU_WINDOW_QFPROM {0x221c8000ULL, 0x1000ULL}  // Ace6 live /soc/qfprom@221c8000
#define ACE6_GPU_WINDOW_LLCC_COUNT 6u
#define ACE6_GPU_WINDOW_LLCC {{0x24800000ULL, 0x200000ULL}, {0x25800000ULL, 0x200000ULL}, {0x24c00000ULL, 0x200000ULL}, {0x25c00000ULL, 0x200000ULL}, {0x26800000ULL, 0x200000ULL}, {0x26c00000ULL, 0x200000ULL}}  // Ace6 live LLCC windows
#define ACE6_GPU_CHIP_ID 0x44050001u  // Ace6 live qcom,chipid
#define ACE6_GPU_IRQ_GPU 332u  // GIC INTID from Ace6 live GPU
#define ACE6_GPU_IRQ_CX_HOST 112u  // GIC INTID from Ace6 live GPU
#define ACE6_GPU_IRQ_HFI 336u  // GIC INTID from Ace6 live GMU
#define ACE6_GPU_IRQ_GMU 337u  // GIC INTID from Ace6 live GMU
#define ACE6_GPU_IRQ_SMMU_GLOBAL 706u  // GIC INTID, not raw SPI
#define ACE6_GPU_IRQ_SMMU_CB_COUNT 4u
#define ACE6_GPU_IRQ_SMMU_CB {710u, 711u, 712u, 713u}  // GIC INTIDs for CB0..CB3
#define ACE6_GPU_SID_GPU 0u  // Ace6 live IOMMU stream
#define ACE6_GPU_SID_LPAC 1u  // Ace6 live IOMMU stream
#define ACE6_GPU_SID_GMU 5u  // Ace6 live IOMMU stream
#define ACE6_GPU_QFPROM_SPEEDBIN_OFFSET 0x138u  // Ace6 live speed-bin cell
#define ACE6_GPU_SPEEDBIN_BITS 9u  // Ace6 live speed-bin width
#define ACE6_GPU_SOC_ID 618u  // SMEM socinfo id measured on PKX110; runtime DT qcom,msm-id 618/639
#define ACE6_GPU_WINDOW_RSC_DRV2 {0x16520000ULL, 0x10000ULL}  // runtime DT apps_rsc reg drv-2
#define ACE6_GPU_WINDOW_AOSS_MSGRAM {0xc300000ULL, 0x400ULL}  // runtime DT aoss_qmp reg (message RAM)
#define ACE6_GPU_WINDOW_IPCC {0x406000ULL, 0x1000ULL}  // runtime DT ipcc_mproc reg
#define ACE6_GPU_WINDOW_TSENS_TM {0xc22a000ULL, 0x1ffULL}  // runtime DT tsens2@c22a000 TM region (sensors of gpuss-0..7)
#define ACE6_GPU_IRQ_SCM_WAITQ 994u  // runtime DT qcom_scm interrupt (INTID, edge)
#define ACE6_GPU_SMMU_ACTLR_DT 0x32bu  // runtime DT kgsl-smmu qcom,actlr value (KGSL); PKX110 keeps only 0x303
#define ACE6_GPU_UBWC_MODE 5u  // runtime DT qcom,ubwc-mode
#define ACE6_GPU_MIN_ACCESS_LENGTH 32u  // runtime DT qcom,min-access-length
#define ACE6_GPU_DDR_KBPS_COUNT 12u
#define ACE6_GPU_DDR_KBPS {0u, 781250u, 2136718u, 5285156u, 6074218u, 6671875u, 8171875u, 10687500u, 12449218u, 14398437u, 16500000u, 18597656u}  // runtime DT qcom,bus-table-ddr
#define ACE6_GPU_CNOC_LEVELS_COUNT 2u
#define ACE6_GPU_CNOC_LEVELS {0u, 100u}  // runtime DT qcom,bus-table-cnoc
#define ACE6_GPU_GMU_KHZ_COUNT 2u
#define ACE6_GPU_GMU_KHZ {500000u, 650000u}  // runtime DT qcom,gmu-freq-table (Hz / 1000)
#define ACE6_GPU_GMU_VLVL_COUNT 2u
#define ACE6_GPU_GMU_VLVL {0x40u, 0x80u}  // runtime DT qcom,gmu-freq-table levels
#define ACE6_GPU_BIN_COUNT 6u  // runtime DT qcom,gpu-pwrlevel-bins, DT order
#define ACE6_GPU_BIN0_COUNT 11u  // qcom,gpu-pwrlevels-0
#define ACE6_GPU_BIN0_LEVELS {{160000u, 0x32u, 2u, 2u, 2u, 0u, 0x00000000u}, {222000u, 0x34u, 2u, 2u, 2u, 0u, 0x00000000u}, {342000u, 0x38u, 2u, 3u, 3u, 0u, 0x00000000u}, {389000u, 0x3cu, 2u, 4u, 6u, 0u, 0xc8285ffdu}, {443000u, 0x40u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {525000u, 0x50u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {607000u, 0x80u, 4u, 6u, 8u, 0u, 0xa82e5ffdu}, {660000u, 0x90u, 4u, 6u, 8u, 0u, 0x882c5ffdu}, {734000u, 0xc0u, 6u, 8u, 10u, 0u, 0xa82a5ffdu}, {832000u, 0xe0u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {900000u, 0x100u, 11u, 11u, 11u, 0u, 0x882a5ffdu}}
#define ACE6_GPU_BIN1_COUNT 14u  // qcom,gpu-pwrlevels-1
#define ACE6_GPU_BIN1_LEVELS {{160000u, 0x32u, 2u, 2u, 2u, 0u, 0x00000000u}, {222000u, 0x34u, 2u, 2u, 2u, 0u, 0x00000000u}, {342000u, 0x38u, 2u, 3u, 3u, 0u, 0x00000000u}, {389000u, 0x3cu, 2u, 4u, 6u, 0u, 0xc8285ffdu}, {443000u, 0x40u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {525000u, 0x50u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {607000u, 0x80u, 4u, 6u, 8u, 0u, 0xa82e5ffdu}, {660000u, 0x90u, 4u, 6u, 8u, 0u, 0x882c5ffdu}, {734000u, 0xc0u, 6u, 8u, 10u, 0u, 0xa82a5ffdu}, {832000u, 0xe0u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {900000u, 0x100u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {967000u, 0x140u, 11u, 11u, 11u, 0u, 0x882a5ffdu}, {1050000u, 0x1a0u, 11u, 11u, 11u, 0u, 0xa8295ffdu}, {1050000u, 0x1a0u, 11u, 11u, 11u, 0u, 0xa8295ffdu}}
#define ACE6_GPU_BIN2_COUNT 14u  // qcom,gpu-pwrlevels-2
#define ACE6_GPU_BIN2_LEVELS {{160000u, 0x32u, 2u, 2u, 2u, 0u, 0x00000000u}, {222000u, 0x34u, 2u, 2u, 2u, 0u, 0x00000000u}, {342000u, 0x38u, 2u, 3u, 3u, 0u, 0x00000000u}, {389000u, 0x3cu, 2u, 4u, 6u, 0u, 0xc8285ffdu}, {443000u, 0x40u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {525000u, 0x50u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {607000u, 0x80u, 4u, 6u, 8u, 0u, 0xa82e5ffdu}, {660000u, 0x90u, 4u, 6u, 8u, 0u, 0x882c5ffdu}, {734000u, 0xc0u, 6u, 8u, 10u, 0u, 0xa82a5ffdu}, {832000u, 0xe0u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {900000u, 0x100u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {967000u, 0x140u, 11u, 11u, 11u, 0u, 0x882a5ffdu}, {1050000u, 0x1a0u, 11u, 11u, 11u, 0u, 0xa8295ffdu}, {1100000u, 0x1c0u, 11u, 11u, 11u, 0u, 0x88295ffdu}}
#define ACE6_GPU_BIN3_COUNT 14u  // qcom,gpu-pwrlevels-3
#define ACE6_GPU_BIN3_LEVELS {{160000u, 0x32u, 2u, 2u, 2u, 0u, 0x00000000u}, {222000u, 0x34u, 2u, 2u, 2u, 0u, 0x00000000u}, {342000u, 0x38u, 2u, 3u, 3u, 0u, 0x00000000u}, {389000u, 0x3cu, 2u, 4u, 6u, 0u, 0xc8285ffdu}, {443000u, 0x40u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {525000u, 0x50u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {607000u, 0x80u, 4u, 6u, 8u, 0u, 0xa82e5ffdu}, {660000u, 0x90u, 4u, 6u, 8u, 0u, 0x882c5ffdu}, {734000u, 0xc0u, 6u, 8u, 10u, 0u, 0xa82a5ffdu}, {832000u, 0xe0u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {900000u, 0x100u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {967000u, 0x140u, 11u, 11u, 11u, 0u, 0x882a5ffdu}, {1050000u, 0x1a0u, 11u, 11u, 11u, 0u, 0xa8295ffdu}, {1100000u, 0x1c0u, 11u, 11u, 11u, 0u, 0x88295ffdu}}
#define ACE6_GPU_BIN4_COUNT 14u  // qcom,gpu-pwrlevels-4
#define ACE6_GPU_BIN4_LEVELS {{160000u, 0x32u, 2u, 2u, 2u, 0u, 0x00000000u}, {222000u, 0x34u, 2u, 2u, 2u, 0u, 0x00000000u}, {342000u, 0x38u, 2u, 3u, 3u, 0u, 0x00000000u}, {389000u, 0x3cu, 2u, 4u, 6u, 0u, 0xc8285ffdu}, {443000u, 0x40u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {525000u, 0x50u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {607000u, 0x80u, 4u, 6u, 8u, 0u, 0xa82e5ffdu}, {660000u, 0x90u, 4u, 6u, 8u, 0u, 0x882c5ffdu}, {734000u, 0xc0u, 6u, 8u, 10u, 0u, 0xa82a5ffdu}, {832000u, 0xe0u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {900000u, 0x100u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {967000u, 0x140u, 11u, 11u, 11u, 0u, 0x882a5ffdu}, {1050000u, 0x1a0u, 11u, 11u, 11u, 0u, 0xa8295ffdu}, {1150000u, 0x1c0u, 11u, 11u, 11u, 0u, 0x88295ffdu}}
#define ACE6_GPU_BIN5_COUNT 15u  // qcom,gpu-pwrlevels-5
#define ACE6_GPU_BIN5_LEVELS {{160000u, 0x32u, 2u, 2u, 2u, 0u, 0x00000000u}, {222000u, 0x34u, 2u, 2u, 2u, 0u, 0x00000000u}, {342000u, 0x38u, 2u, 3u, 3u, 0u, 0x00000000u}, {389000u, 0x3cu, 2u, 4u, 6u, 0u, 0xc8285ffdu}, {443000u, 0x40u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {525000u, 0x50u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {607000u, 0x80u, 4u, 6u, 8u, 0u, 0xa82e5ffdu}, {660000u, 0x90u, 4u, 6u, 8u, 0u, 0x882c5ffdu}, {734000u, 0xc0u, 6u, 8u, 10u, 0u, 0xa82a5ffdu}, {832000u, 0xe0u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {900000u, 0x100u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {967000u, 0x140u, 10u, 10u, 11u, 0u, 0x882a5ffdu}, {1050000u, 0x1a0u, 11u, 11u, 11u, 0u, 0xa8295ffdu}, {1100000u, 0x1c0u, 11u, 11u, 11u, 0u, 0x88295ffdu}, {1200000u, 0x1c4u, 11u, 11u, 11u, 0u, 0x88295ffdu}}
#define ACE6_GPU_BIN_SPEED {0xbeu, 0xddu, 0xe8u, 0x0u, 0xf2u, 0x0u}  // qcom,speed-bin (0: SKU bin)
#define ACE6_GPU_BIN_SKU_COUNT {0u, 0u, 0u, 2u, 0u, 2u}  // qcom,sku-codes count
#define ACE6_GPU_BIN_SKU {{0u, 0u, 0u, 0u}, {0u, 0u, 0u, 0u}, {0u, 0u, 0u, 0u}, {1u, 2u, 0u, 0u}, {0u, 0u, 0u, 0u}, {3u, 0u, 0u, 0u}}  // qcom,sku-codes
#define ACE6_GPU_BIN_INITIAL {9u, 11u, 12u, 12u, 12u, 13u}  // qcom,initial-pwrlevel
#define ACE6_GPU_COMMON_LEVEL_COUNT 11u  // the <= 900 MHz levels every bin shares
#define ACE6_GPU_COMMON_LEVELS {{160000u, 0x32u, 2u, 2u, 2u, 0u, 0x00000000u}, {222000u, 0x34u, 2u, 2u, 2u, 0u, 0x00000000u}, {342000u, 0x38u, 2u, 3u, 3u, 0u, 0x00000000u}, {389000u, 0x3cu, 2u, 4u, 6u, 0u, 0xc8285ffdu}, {443000u, 0x40u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {525000u, 0x50u, 2u, 4u, 6u, 0u, 0xc02e5ffdu}, {607000u, 0x80u, 4u, 6u, 8u, 0u, 0xa82e5ffdu}, {660000u, 0x90u, 4u, 6u, 8u, 0u, 0x882c5ffdu}, {734000u, 0xc0u, 6u, 8u, 10u, 0u, 0xa82a5ffdu}, {832000u, 0xe0u, 7u, 10u, 10u, 0u, 0x882a5ffdu}, {900000u, 0x100u, 7u, 10u, 10u, 0u, 0x882a5ffdu}}

/* Already included: NativeVmGeometry.h */
/* Board/catalog facts, not a report that the renderer or cached coherency is
 * qualified. VA exactly matches the mounted 8 MiB diagnostic client scope. */
static constexpr NativeAdrenoAbiDeviceInfo Ace6DiagnosticDeviceInfo(){
 NativeAdrenoAbiDeviceInfo info{};
 info.chip_id=ACE6_GPU_CHIP_ID;info.gmem_bytes=A830_GMEM_BYTES;
 info.gmem_base=A830_GMEM_BASE;info.uche_trap_base=A830_UCHE_TRAP_ADDR;
 info.va_start=0x800000;info.va_size=0x800000;info.highest_bank_bit=16;
 info.ubwc_swizzle=A830_UBWC_SWIZZLE;info.macrotile_mode=A830_UBWC_MACROTILE_MODE;
 info.ubwc_version=ACE6_GPU_UBWC_MODE;info.flags=NativeAdrenoDeviceClientIova;return info;
}
static constexpr NativeAdrenoAbiDeviceInfo Ace6AutomaticDeviceInfo(){auto info=Ace6DiagnosticDeviceInfo();info.va_size=0x400000;return info;}
static constexpr NativeAdrenoAbiDeviceInfo Ace6WideDeviceInfo(){auto info=Ace6DiagnosticDeviceInfo();info.va_start=Ace6WideClientStart;info.va_size=Ace6WideClientBytes;return info;}
static constexpr NativeAdrenoAbiDeviceInfo Ace6WideAutomaticDeviceInfo(){auto info=Ace6WideDeviceInfo();info.va_size=Ace6WideAutoBytes;return info;}
#endif

/* Input: hakios/devices/ace6/gpu/TurnipSubmitCapture.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_TURNIP_SUBMIT_CAPTURE_H
#define ACE6_TURNIP_SUBMIT_CAPTURE_H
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

static Ace6TurnipSubmitCapture a6capture;
#include <kern/thread.h>
#include <kern/clock.h>
extern "C" void hakios_tl(const char *,...);
#endif
static Ace6NativeVmBinding a6nv_cpp_owner;
static Ace6NativeVmSmmuAdapter a6nv_cpp_adapter;
static NativeAdrenoMemory a6nv_cpp_bo;
static Ace6NativeVmDeviceReport a6nv_cpp_report;
static Ace6NativeVmPlatform a6nv_cpp_platform;
static uint32_t a6nv_cpp_closing;
static int a6nv_cpp_read(void *,size_t off,uint32_t *v){return off>UINT32_MAX?-1:a6nv_cpp_platform.read32(a6nv_cpp_platform.cookie,(uint32_t)off,v);}
static int a6nv_cpp_write32(void *,size_t off,uint32_t v){return off>UINT32_MAX?-1:a6nv_cpp_platform.write32(a6nv_cpp_platform.cookie,(uint32_t)off,v);}
static int a6nv_cpp_write64(void *,size_t off,uint64_t v){return off>UINT32_MAX?-1:a6nv_cpp_platform.write64(a6nv_cpp_platform.cookie,(uint32_t)off,v);}
static int a6nv_cpp_barrier(void *){return a6nv_cpp_platform.barrier(a6nv_cpp_platform.cookie);}
static ArmSmmu4KIo a6nv_cpp_raw={nullptr,0x40000,a6nv_cpp_read,nullptr,a6nv_cpp_write32,a6nv_cpp_write64,a6nv_cpp_barrier};
static int a6nv_cpp_bad(unsigned code){
 if(!a6nv_cpp_report.code)a6nv_cpp_report.code=code;
 if(a6nv_cpp_bo.backed())a6nv_cpp_bo.quarantine();return -1;
}
static void a6nv_cpp_refresh(){
 auto &r=a6nv_cpp_report;const auto &b=a6nv_cpp_owner.report();const auto &a=a6nv_cpp_adapter.report();
 r.phase=b.phase;r.prepared=b.prepared;r.attached=b.attached;r.detached=b.detached;r.retired=b.retired;
 r.kernel_objects=b.kernel_objects;r.kernel_leaves=b.kernel_leaves;r.table_pages=b.table_pages;r.holds=b.holds;
 r.table_pa=b.table_pa;r.data_pa=b.data_pa;r.live_checks=a.live_checks;r.reads=a.reads;r.writes32=a.writes32;r.writes64=a.writes64;
 r.denied=a.denied;r.fault_calls=a.fault_calls;r.faulted=a.faulted;if(!r.code)r.code=b.code;
}
extern "C" int hakios_ace6_gpu_native_vm_enabled(void){return __atomic_load_n(&a6nv_cpp_report.enabled,__ATOMIC_ACQUIRE)!=0;}
extern "C" int hakios_ace6_gpu_native_vm_enable(void){
 if(a6nv_cpp_closing||a6nv_cpp_report.enabled||a6nv_cpp_report.code)return -1;
 __atomic_store_n(&a6nv_cpp_report.enabled,1,__ATOMIC_RELEASE);return 0;
}
extern "C" int hakios_ace6_gpu_native_vm_can_return(void){
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
 if(!ace6_native_client_iokit_can_return())return 0;
#endif
 return !a6nv_cpp_report.code&&a6nv_cpp_owner.canReturn()&&!a6nv_cpp_bo.backed();
}
extern "C" int hakios_ace6_gpu_native_vm_prepare_return(void){
 __atomic_store_n(&a6nv_cpp_closing,1,__ATOMIC_RELEASE);return hakios_ace6_gpu_native_vm_can_return();
}
extern "C" const Ace6NativeVmDeviceReport *hakios_ace6_gpu_native_vm_report(void){a6nv_cpp_refresh();return &a6nv_cpp_report;}
extern "C" int hakios_ace6_gpu_native_vm_prepare(const Ace6NativeVmPlatform *p,uint32_t id0,uint32_t id1,uint32_t id2,
 const Ace6SmmuBacking *backing,ArmSmmu4KConfig *config,ArmSmmu4KResult *tables){
 if(!p||!backing||!config||!tables||!p->thread||!p->owned||!p->inactive||!p->stopped||!p->retired||
  !p->read32||!p->write32||!p->write64||!p->barrier||!hakios_ace6_gpu_native_vm_enabled()||a6nv_cpp_closing||
  a6nv_cpp_report.prepared||a6nv_cpp_report.code)return a6nv_cpp_bad(101);
 auto *t=static_cast<NativeAdrenoMemory *>(hakios_ace6_gpu_cp_native_owner(0));
 auto *d=static_cast<NativeAdrenoMemory *>(hakios_ace6_gpu_cp_native_owner(1));
 if(!t||!d||t==d||!t->spanCount()||!d->spanCount()||
  reinterpret_cast<uintptr_t>(t->mapping())!=backing->tables||reinterpret_cast<uintptr_t>(d->mapping())!=backing->data||
  t->spans()[0].physical!=backing->table_physical||d->spans()[0].physical!=backing->data_physical||
  t->bytes()!=backing->table_bytes||d->bytes()!=backing->data_bytes)return a6nv_cpp_bad(102);
 a6nv_cpp_platform=*p;
 const Ace6NativeVmAccess access={p->cookie,&a6nv_cpp_raw,p->thread,p->owned,p->inactive,p->stopped,p->retired};
 size_t spans=128;
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
 if(hakios_ace6_gpu_client_capture_limit()>524288||hakios_ace6_gpu_client_render_profile()||hakios_ace6_gpu_client_automatic_profile())spans=0x1000000/4096;
#endif
 const bool wide=hakios_ace6_gpu_client_wide_profile()!=0;
 const Ace6NativeVmLayout layout={wide?uint64_t(Ace6WideVmAperture):0x1000000u,wide?uint64_t(Ace6WideClientStart):0x800000u,wide?uint64_t(Ace6WideClientBytes):0x800000u,wide?size_t(Ace6WideSpanCapacity):spans};
 if(a6nv_cpp_adapter.prepareAccess(access,backing->table_physical,backing->table_bytes,layout.aperture)||
  a6nv_cpp_owner.prepare(t,d,layout,id0,id2,a6nv_cpp_adapter.proofs())||
  a6nv_cpp_adapter.bind(access,a6nv_cpp_owner.context(),backing->table_physical,backing->table_bytes,layout.aperture,id1))return a6nv_cpp_bad(103);
 *config=*a6nv_cpp_owner.context()->lower;*tables=a6nv_cpp_owner.state().tables;a6nv_cpp_refresh();return 0;
}
extern "C" void *hakios_ace6_gpu_native_vm_live(void){
 if(a6nv_cpp_closing||a6nv_cpp_report.code)return nullptr;
 return a6nv_cpp_owner.vm();
}
extern "C" int hakios_ace6_gpu_native_vm_detach_stopped(void){
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
 if(!ace6_native_client_iokit_can_return())return -1;
#endif
 /* A missing stop proof is a refusal, not permission to fault/free roots. */
 if(a6nv_cpp_report.code||a6nv_cpp_owner.detachAfterStop())return -1;
 a6nv_cpp_refresh();return 0;
}
extern "C" int hakios_ace6_gpu_native_vm_attach(void){
 if(!a6nv_cpp_report.prepared||a6nv_cpp_report.attached||a6nv_cpp_closing||a6nv_cpp_report.code)return a6nv_cpp_bad(104);
 if(a6nv_cpp_owner.attach(a6nv_cpp_adapter.programmer()))return a6nv_cpp_bad(105);
 a6nv_cpp_refresh();
 NativeAdrenoVm *vm=a6nv_cpp_owner.vm();if(!vm)return a6nv_cpp_bad(106);
 const size_t sizes[]={4096,20480,65536};
 for(unsigned n=0;n<3;++n){const size_t bytes=sizes[n];
  if(a6nv_cpp_bo.allocate(bytes,36,true,bytes)||a6nv_cpp_bo.makeWriteCombined())return a6nv_cpp_bad(107);
  const NativeAdrenoPhysicalSpan *spans=nullptr;size_t count=0,cpu_bytes=0;
  if(Ace6NativeAdrenoCpuView(&a6nv_cpp_bo,&spans,&count,&cpu_bytes)||
   cpu_bytes!=((bytes+16383)&~size_t(16383)))return a6nv_cpp_bad(108);
  auto *memory=static_cast<unsigned char *>(a6nv_cpp_bo.mapping());
  for(size_t at=0;at<cpu_bytes;++at)if(memory[at])return a6nv_cpp_bad(109);
  for(size_t at=0;at<bytes;++at)memory[at]=(unsigned char)(at*13+n+0x39);
  uint64_t handle=0;
  if(vm->mapClient(&a6nv_cpp_bo,0x800000,3,0,2,&handle)||!handle||
   vm->objectCount()!=7||vm->mappedBytes()!=46*4096+bytes||vm->unmap(handle))return a6nv_cpp_bad(110);
  for(size_t at=0;at<cpu_bytes;++at){const unsigned char want=at<bytes?(unsigned char)(at*13+n+0x39):0;
   if(memory[at]!=want)return a6nv_cpp_bad(111);}
  if(a6nv_cpp_bo.deviceReferences()||a6nv_cpp_bo.release())return a6nv_cpp_bad(112);
  a6nv_cpp_report.clients++;a6nv_cpp_report.client_bytes+=(uint32_t)bytes;a6nv_cpp_report.cpu_bytes+=(uint32_t)cpu_bytes;
 }
 a6nv_cpp_refresh();return 0;
}
extern "C" int hakios_ace6_gpu_native_vm_run(void){
 if(hakios_ace6_gpu_native_vm_attach())return -1;
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
 if(hakios_ace6_gpu_client_profile()){
  const int enum_profile=hakios_ace6_gpu_client_enum_profile();
  const int device_profile=hakios_ace6_gpu_client_device_profile();
  const NativeAdrenoAbiDeviceInfo info=hakios_ace6_gpu_client_wide_profile()?Ace6WideDeviceInfo():Ace6DiagnosticDeviceInfo();
  const Ace6NativeClientIokitPlatform client={nullptr,[](void *){return a6nv_cpp_owner.vm();},enum_profile?&info:nullptr,hakios_ace6_gpu_client_capture_profile()?&a6capture:nullptr};
  if(hakios_ace6_gpu_client_backing_profile()&&!a6capture.enableBacking(hakios_ace6_gpu_client_capture_limit()))return a6nv_cpp_bad(119);
  const IOReturn started=ace6_native_client_iokit_start(&client);
  hakios_tl("ace6-native-client: start=%x owner=%llx\n",(unsigned)started,(unsigned long long)(uintptr_t)current_thread());
  if(started)return a6nv_cpp_bad(115);
  uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time(),&ns);const uint64_t until=ns/1000+90000000;
  Ace6NativeClientIokitReport report{};
  for(;;){
   if(ace6_native_client_iokit_pump(100000))return a6nv_cpp_bad(116);
   if(ace6_native_client_iokit_report(&report)&&report.opens>=(device_profile?2u:enum_profile?1u:3u)&&report.closes>=(device_profile?2u:enum_profile?1u:3u)&&!report.active)break;
   absolutetime_to_nanoseconds(mach_absolute_time(),&ns);if(ns/1000>=until||hakios_ace6_gpu_client_stop_requested())break;
  }
  IOReturn stopped=kIOReturnBusy;absolutetime_to_nanoseconds(mach_absolute_time(),&ns);const uint64_t stop_until=ns/1000+3000000;
  while(stopped==kIOReturnBusy){stopped=ace6_native_client_iokit_stop();if(stopped==kIOReturnBusy){
   if(ace6_native_client_iokit_pump(1000))return a6nv_cpp_bad(117);absolutetime_to_nanoseconds(mach_absolute_time(),&ns);if(ns/1000>=stop_until)break;}}
  if(stopped||!ace6_native_client_iokit_report(&report)||!ace6_native_client_iokit_can_return())return a6nv_cpp_bad(118);
  hakios_tl("ace6-native-client: published=%u closing=%u finished=%u lost=%u active=%u channel=%u\n",report.published,report.closing,report.finished,report.lost,report.active,report.channel_state);
  hakios_tl("ace6-native-client: opens=%u closes=%u deaths=%u map-calls=%u map-denied=%u revoked=%u\n",report.opens,report.closes,report.deaths,report.map_calls,report.map_denied,report.maps_revoked);
  hakios_tl("ace6-native-client: views=%u/%u tasks=%u/%u\n",report.views_created,report.views_closed,report.task_holds,report.task_drops);
  if(enum_profile){
   hakios_tl("ace6-enum-client: queries=%u opens=%u closes=%u deaths=%u tasks=%u/%u views=%u/%u maps=%u\n",report.device_info_queries,report.opens,report.closes,report.deaths,report.task_holds,report.task_drops,report.views_created,report.views_closed,report.map_calls);
   if(hakios_ace6_gpu_client_capture_profile()){
    hakios_tl("ace6-capture: attempts=%u valid=%u code=%u ibs=%u bytes=%u bos=%u\n",a6capture.attempts,a6capture.valid,a6capture.code,a6capture.ib_count,a6capture.byte_count,a6capture.bo_count);
    hakios_tl("ace6-capture: allocs=%u maps=%u frees=%u submits=%u executed=0 fence=0\n",report.bo_allocs,report.bo_maps,report.bo_frees,report.submit_attempts);
    for(unsigned n=0;n<a6capture.bo_count;++n){const auto &b=a6capture.bos[n];hakios_tl("ace6-capture-bo: index=%u handle=%llx va=%llx bytes=%llx\n",n,b.handle,b.iova,b.bytes);}
    for(unsigned n=0;n<a6capture.ib_count;++n){const auto &b=a6capture.ibs[n];hakios_tl("ace6-capture-ib: index=%u handle=%llx va=%llx bytes=%llx offset=%x\n",n,b.handle,b.iova,b.bytes,b.offset);}
    for(unsigned at=0;at<a6capture.byte_count/4;at+=4){uint32_t v[4]{};for(unsigned j=0;j<4&&at+j<a6capture.byte_count/4;++j)v[j]=a6capture.words[at+j];
     hakios_tl("ace6-capture-data: %04x %08x %08x %08x %08x\n",at*4,v[0],v[1],v[2],v[3]);}
    if(a6capture.backing_enabled){
     const unsigned encoded=a6capture.exportLogBytes();const int ready=a6capture.valid&&a6capture.backing_valid&&encoded<=Ace6TurnipSubmitCapture::MaxExportLog;
     hakios_tl("ace6-backing: valid=%u bytes=%u bos=%u fnv=%llx encoding=rle64 estimated=%u\n",a6capture.backing_valid,a6capture.backing_bytes,a6capture.bo_count,a6capture.backing_fnv,encoded);
     for(unsigned n=0;n<a6capture.bo_count;++n)hakios_tl("ace6-backing-bo: index=%u offset=%x bytes=%llx\n",n,a6capture.backing_offsets[n],a6capture.bos[n].bytes);
     if(ready)for(unsigned at=0;at<a6capture.backing_bytes;){const unsigned zero=a6capture.zeroRunBytes(at);
      if(zero){hakios_tl("ace6-bozero: %05x %05x\n",at,zero);at+=zero;}
      else{char text[89]{};if(!a6capture.encodeChunk(at,text))return a6nv_cpp_bad(120);
       hakios_tl("ace6-bo64: %05x %s\n",at,text);at+=64;}}
     hakios_tl("ACE6 TURNIP BACKING CAPTURE %s; complete mapped BO contents saved; no GPU execution.\n",ready?"PASS":"NOT CONFIRMED");
    }
    const int pass=a6capture.attempts==1&&a6capture.valid&&!a6capture.code&&(!a6capture.backing_enabled||(a6capture.backing_valid&&a6capture.exportLogBytes()<=Ace6TurnipSubmitCapture::MaxExportLog))&&report.submit_attempts==1&&report.opens==2&&report.closes==2&&!report.deaths&&report.task_holds==report.task_drops&&report.views_created==report.views_closed&&!report.map_denied;
    hakios_tl("ACE6 TURNIP CAPTURE CLIENT %s; queue request observed; no GPU execution.\n",pass?"PASS":"NOT CONFIRMED");
   }else if(device_profile){
    hakios_tl("ace6-device-client: allocs=%u bo-maps=%u frees=%u submits=%u\n",report.bo_allocs,report.bo_maps,report.bo_frees,report.submit_attempts);
    const int pass=report.device_info_queries==2&&report.opens==2&&report.closes==2&&!report.deaths&&report.task_holds==report.task_drops&&report.task_holds>2&&report.views_created==report.views_closed&&report.views_created>0&&report.map_calls>0&&!report.map_denied&&report.bo_allocs>0&&report.bo_maps==report.bo_allocs&&!report.submit_attempts;
    hakios_tl("ACE6 TURNIP DEVICE CLIENT %s; device BOs and service drained; no GPU commands.\n",pass?"PASS":"NOT CONFIRMED");
   }else{const int pass=report.device_info_queries==1&&report.opens==1&&report.closes==1&&!report.deaths&&report.task_holds==1&&report.task_drops==1&&!report.views_created&&!report.views_closed&&!report.map_calls&&!report.map_denied;
    hakios_tl("ACE6 TURNIP ENUM CLIENT %s; metadata queried and service drained; no GPU commands.\n",pass?"PASS":"NOT CONFIRMED");}
  }else {const int qualified=report.opens==3&&report.closes==3&&report.deaths==1&&report.map_calls==13&&!report.map_denied&&
   report.maps_revoked==7&&report.views_created==7&&report.views_closed==7&&report.task_holds==10&&report.task_drops==10;
  hakios_tl("ACE6 NATIVE CLIENT LIFECYCLE %s; service drained; no GPU execution.\n",qualified?"PASS":"NOT CONFIRMED");
  }
 }
#endif
 if(hakios_ace6_gpu_native_vm_detach_stopped())return a6nv_cpp_bad(113);return 0;
}
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
extern "C" IOReturn ace6_native_vm_start_commands(NativeAdrenoRing *ring,const Ace6NativeClientCommandProofs *proofs){
 if(a6nv_cpp_closing||a6nv_cpp_report.code||a6nv_cpp_report.phase!=2||
  !a6nv_cpp_report.attached||a6nv_cpp_report.detached||a6nv_cpp_bo.backed())return kIOReturnNotReady;
 const Ace6NativeClientIokitPlatform platform={nullptr,[](void *){
  return static_cast<NativeAdrenoVm *>(hakios_ace6_gpu_native_vm_live());}};
 return ace6_native_client_iokit_start_commands(&platform,ring,proofs);
}
#endif
extern "C" int hakios_ace6_gpu_native_vm_retire(void){
 if(a6nv_cpp_report.code||a6nv_cpp_owner.retireAfterRootsCleared())return a6nv_cpp_bad(114);
 a6nv_cpp_refresh();return hakios_ace6_gpu_native_vm_can_return()?0:-1;
}
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
/* Input: hakios/devices/ace6/gpu/XnuFixedNopRuntime.cpp.inc */
/* SPDX-License-Identifier: MIT */
/* Input: hakios/devices/ace6/gpu/FixedNopRuntime.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_FIXED_NOP_RUNTIME_H
#define ACE6_FIXED_NOP_RUNTIME_H
#include <stdint.h>
typedef struct {
 void *cookie;int (*owner)(void *);int (*masters_stopped)(void *);
 int (*roots_cleared)(void *);int (*resident)(void *);int (*cp_stopped)(void *);
} Ace6FixedNopRuntimeOps;
#ifdef __cplusplus
extern "C" {
#endif
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
int hakios_ace6_gpu_client_fixed_profile(void);
int hakios_ace6_gpu_client_fill_profile(void);
int hakios_ace6_gpu_client_copy_profile(void);
int hakios_ace6_gpu_client_render_profile(void);
int hakios_ace6_gpu_client_automatic_profile(void);
int hakios_ace6_gpu_client_wide_profile(void);
int hakios_ace6_gpu_client_exit_profile(void);
int hakios_ace6_gpu_client_write_profile(void);
int hakios_ace6_gpu_client_cross_profile(void);
int hakios_ace6_gpu_client_repeat_profile(void);
static __attribute__((unused)) inline int Ace6WideAutomaticProfile(void){return hakios_ace6_gpu_client_automatic_profile()&&hakios_ace6_gpu_client_wide_profile();}
static __attribute__((unused)) inline int Ace6AutomaticProfile(void){return hakios_ace6_gpu_client_automatic_profile();}
static __attribute__((unused)) inline int Ace6TurnipRenderProfile(void){return hakios_ace6_gpu_client_render_profile();}
static __attribute__((unused)) inline int Ace6TurnipCopyProfile(void){return hakios_ace6_gpu_client_copy_profile();}
static __attribute__((unused)) inline int Ace6TurnipFillProfile(void){return hakios_ace6_gpu_client_fill_profile();}
static __attribute__((unused)) inline int Ace6FixedNopProfile(void){return hakios_ace6_gpu_client_fixed_profile();}
static __attribute__((unused)) inline int Ace6FixedWriteProfile(void){return hakios_ace6_gpu_client_write_profile();}
static __attribute__((unused)) inline int Ace6FixedCrossProfile(void){return hakios_ace6_gpu_client_cross_profile();}
static __attribute__((unused)) inline int Ace6FixedRepeatProfile(void){return hakios_ace6_gpu_client_repeat_profile();}
#else
static __attribute__((unused)) inline int Ace6WideAutomaticProfile(void){return 0;}
static __attribute__((unused)) inline int Ace6AutomaticProfile(void){return 0;}
static __attribute__((unused)) inline int Ace6TurnipRenderProfile(void){return 0;}
static __attribute__((unused)) inline int Ace6TurnipCopyProfile(void){return 0;}
static __attribute__((unused)) inline int Ace6TurnipFillProfile(void){return 0;}
static __attribute__((unused)) inline int Ace6FixedNopProfile(void){return 0;}
static __attribute__((unused)) inline int Ace6FixedWriteProfile(void){return 0;}
static __attribute__((unused)) inline int Ace6FixedCrossProfile(void){return 0;}
static __attribute__((unused)) inline int Ace6FixedRepeatProfile(void){return 0;}
#endif
int hakios_ace6_gpu_fixed_prepare(const Ace6FixedNopRuntimeOps *);
int hakios_ace6_gpu_fixed_work(void);
int hakios_ace6_gpu_cp_commands_idle(void);
int hakios_ace6_gpu_fixed_retire(void);
void hakios_ace6_gpu_fixed_report(void);
int hakios_ace6_gpu_fill_diagnostic(unsigned,uint32_t [4]);
#ifdef __cplusplus
}
#endif
#endif

/* Input: hakios/devices/ace6/gpu/FrozenNopIb.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_FROZEN_NOP_IB_H
#define ACE6_FROZEN_NOP_IB_H
/* Already included: NativeAdrenoVm.h */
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
/* Already included: TurnipSubmitCapture.h */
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

/* Already included: NativeVmService.h */
/* Already included: NativeClientIokit.h */
/* Already included: NativeClientBoot.h */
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

/* Input: hakios/devices/ace6/gpu/CpInitService.h */
/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_INIT_SERVICE_H
#define ACE6_CP_INIT_SERVICE_H
/* Already included: CpInitLease.h */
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

/* Already included: Ace6DeviceInfo.h */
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

/* Input: hakios/devices/ace6/gpu/LeasedWorkloadContract.h */
// SPDX-License-Identifier: MIT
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

enum : unsigned {
 Ace6LeasedBurstRounds=16,
 Ace6LeasedProcessJobs=2+2*Ace6LeasedBurstRounds+1,
 Ace6LeasedProcessBoCount=3,
 Ace6LeasedTurnoverJobs=2,
 Ace6LeasedExitRounds=4,
 Ace6LeasedExitJobs=2*Ace6LeasedExitRounds,
 Ace6LeasedFifoWaiterJobs=1,
 Ace6LeasedMixedCancelledSessions=3,
 Ace6LeasedMixedJobs=4+Ace6LeasedFifoWaiterJobs,
 Ace6LeasedProcessWordChecks=8192*Ace6LeasedProcessJobs,
 Ace6LeasedProcessLastFence=1+Ace6LeasedProcessJobs,
 Ace6LeasedDiagnosticJobs=Ace6StandardSession::AdmissionJobs,
 Ace6LeasedCompletionGoal=Ace6LeasedProcessJobs+Ace6LeasedTurnoverJobs+Ace6LeasedExitJobs+Ace6LeasedDiagnosticJobs+Ace6LeasedMixedJobs,
 Ace6LeasedExpectedReferences=Ace6LeasedProcessJobs*Ace6LeasedProcessBoCount+
  2*(Ace6LeasedTurnoverJobs+Ace6LeasedExitJobs+Ace6LeasedMixedJobs)
};

/* Input: hakios/devices/ace6/gpu/ComputeChainContract.h */
// SPDX-License-Identifier: MIT
/* Already included: LeasedWorkloadContract.h */
#ifndef ACE6_COMPUTE_CHAIN_JOBS
#define ACE6_COMPUTE_CHAIN_JOBS 2
#endif
// One enumeration connection and one logical-device connection per program.
// The compute probe runs first, then execs the system Metal display probe.
namespace Ace6ComputeChain {
enum : unsigned {
 StandardSessionGoal=Ace6StandardSession::SessionGoal,
 MixedRounds=4,
 InitialFence=1,
 LeasedPrefixJobs=Ace6LeasedProcessJobs+Ace6LeasedTurnoverJobs+Ace6LeasedExitJobs,
 ComputeJobs=ACE6_COMPUTE_CHAIN_JOBS,
 ComputeFence=InitialFence+LeasedPrefixJobs+
  Ace6StandardSession::SessionsPerProgram*Ace6StandardSession::AdmissionJobsPerSession+ComputeJobs,
 MetalInitFence=ComputeFence+
  (StandardSessionGoal-Ace6StandardSession::SessionsPerProgram)*
   Ace6StandardSession::AdmissionJobsPerSession+1,
 FirstOwnerFence=MetalInitFence+1,
 FinalFence=FirstOwnerFence+3*MixedRounds
};
constexpr bool sessionsClosed(unsigned opens,unsigned closes,unsigned active){
 return opens>=StandardSessionGoal&&closes>=StandardSessionGoal&&!active;
}
// Both Metal connections run admission jobs after the compute dispatch.
constexpr unsigned ownerFence(unsigned round){return FirstOwnerFence+3*round+(round?1:0);}
constexpr unsigned waiterFence(unsigned round){return round?0:FirstOwnerFence+1;}
constexpr unsigned drawFence(unsigned round){return FirstOwnerFence+2+3*round;}
}

/* Input: hakios/devices/ace6/gpu/FifoProbeDiagnosticWire.h */
// SPDX-License-Identifier: MIT
// Untrusted userspace debug notes. Never used to admit work or allow return.
struct Ace6FifoProbeDiagnostic {
 unsigned stage,role,status,detail,pid;
};

#ifndef ACE6_FIXED_NOP_HOST
#include <kern/clock.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
extern "C" {
#include <sys/sysctl.h>
SYSCTL_DECL(_kern_hakios);
}
#endif
extern "C" void hakios_tl(const char *,...);
static Ace6FifoProbeDiagnostic fixed_fifo_note{};
#ifndef ACE6_FIXED_NOP_HOST
extern "C" {
SYSCTL_OPAQUE(_kern_hakios,OID_AUTO,ace6_fifo_probe,CTLFLAG_RW|CTLFLAG_LOCKED,
 &fixed_fifo_note,sizeof(fixed_fifo_note),"S,Ace6FifoProbeDiagnostic",
 "Untrusted FIFO probe debug note; never a GPU completion or return proof");
}
#endif
namespace {
Ace6FixedNopRuntimeOps fixed_ops{};
static unsigned leased_info_checked;
static bool leased_info_check(){
 Ace6ClientCommandWindowPool pool;Ace6ClientCommandWindowPool::Slot slots[2]{};
 Ace6ClientCommandWindowPool::Lease leases[2]{};int identities[2]{},clients[2]{};
 if(!pool.configure(slots,2,Ace6WideClientStart,Ace6WideClientStart+0x2000000))return false;
 NativeAdrenoAbiDeviceInfo info[2]{};
 for(unsigned n=0;n<2;++n)
  if(!pool.acquire(identities+n,0x400000,leases+n)||!pool.claimClient(leases[n],identities+n,clients+n)||
   !Ace6ClientDeviceInfo(Ace6WideDeviceInfo(),pool,leases[n],identities+n,clients+n,info+n)||
   info[n].va_size!=0x400000)return false;
 if(info[0].va_start==info[1].va_start)return false;
 NativeAdrenoAbiDeviceInfo denied=info[0];
 if(Ace6ClientDeviceInfo(Ace6WideDeviceInfo(),pool,leases[0],identities+1,clients,&denied)||denied.va_size)return false;
 for(unsigned n=0;n<2;++n){
  if(!pool.closeAdmission(leases[n],identities+n)||
   Ace6ClientDeviceInfo(Ace6WideDeviceInfo(),pool,leases[n],identities+n,clients+n,&denied)||
   pool.releaseAfterUnmap(leases[n],identities+n,true,true)||
   !pool.unclaimAfterUnmap(leases[n],identities+n,clients+n,true,true)||
   !pool.releaseAfterUnmap(leases[n],identities+n,true,true))return false;
 }
 if(!pool.acquire(identities,0x400000,leases+1)||leases[0].token==leases[1].token||
  pool.claimClient(leases[0],identities,clients)||!pool.closeAdmission(leases[1],identities)||
  !pool.releaseAfterUnmap(leases[1],identities,true,true)||!pool.canReturn())return false;
 leased_info_checked=1;return true;
}
Ace6FrozenNopIb fixed_ib;Ace6CpCommandDoorbell fixed_gate;
Ace6LeasedCommandRoute fixed_leased;
unsigned fixed_prepared,fixed_ran,fixed_stopped,fixed_retired,fixed_code;
unsigned fixed_completions,fixed_goal_fence,fixed_goal_wptr;
uint32_t fill_diagnostic[128],fill_diagnostic_enabled;
uint32_t fixed_exit_note[4],fixed_exit_counts[4];
static_assert(sizeof(fill_diagnostic)/sizeof(fill_diagnostic[0])>=16+Ace6AutomaticSubmission::DiagnosticWords,"Automatic diagnostic buffer extent");
void fill_step(unsigned step){if(!__atomic_load_n(&fill_diagnostic_enabled,__ATOMIC_ACQUIRE))return;__atomic_store_n(fill_diagnostic,step,__ATOMIC_RELEASE);__atomic_store_n(fill_diagnostic+1,fixed_code,__ATOMIC_RELEASE);}
void fill_client(){if(!__atomic_load_n(&fill_diagnostic_enabled,__ATOMIC_ACQUIRE))return;Ace6NativeClientIokitReport r{};if(!ace6_native_client_iokit_report(&r))return;const uint32_t v[]={r.opens,r.closes,r.deaths,r.bo_allocs,r.bo_maps,r.bo_frees,r.submit_attempts,r.device_info_queries,r.views_created,r.views_closed,r.active,r.lost};for(unsigned n=0;n<12;++n)__atomic_store_n(fill_diagnostic+4+n,v[n],__ATOMIC_RELEASE);const uint32_t extra[]={r.bo_imports,r.map_denied,r.task_holds,r.task_drops,r.finished,r.channel_state};for(unsigned n=0;n<6;++n)__atomic_store_n(fill_diagnostic+32+n,extra[n],__ATOMIC_RELEASE);}
Ace6NativeClientIokitReport fixed_client{};
int fixed_bad(unsigned code){if(!fixed_code)fixed_code=code;fill_step(0xffff);return -1;}
int fixed_owner(void *){return fixed_ops.owner&&fixed_ops.owner(fixed_ops.cookie)==1;}
int fixed_masters(void *){return fixed_ops.masters_stopped(fixed_ops.cookie);}
int fixed_roots(void *){return fixed_ops.roots_cleared(fixed_ops.cookie);}
int fixed_resident(void *){return fixed_ops.resident(fixed_ops.cookie);}
int fixed_idle(void *){return hakios_ace6_gpu_cp_commands_idle();}
int fixed_available(void *){return fixed_leased.admitsUnrouted(fixed_idle(nullptr)==1,fixed_gate.available());}
int fixed_cp_stopped(void *){return fixed_ops.cp_stopped(fixed_ops.cookie);}
int fixed_completed(void *){if(!fixed_owner(nullptr)||fixed_leased.active()||fixed_completions>=fixed_ib.rounds()||fixed_gate.completed())return fixed_bad(12);++fixed_completions;return 0;}
int fixed_validate(void *,uint64_t va,uint32_t bytes){
 if(fixed_leased.active())return fixed_leased.matches(va,bytes);
 return fixed_ib.matches(static_cast<NativeAdrenoVm *>(hakios_ace6_gpu_native_vm_live()),va,bytes);
}
int fixed_validate_batch(void *,const uint32_t *payload,unsigned count){
 if(!payload||!count||count>128)return 0;
 if(fixed_leased.active())return fixed_leased.matchesBatch(payload,count);
 if(fixed_ib.automaticMode()){
  auto *vm=static_cast<NativeAdrenoVm *>(hakios_ace6_gpu_native_vm_live());
  return fixed_ib.fill()->automatic().matchesBatch(vm,payload,count);
 }
 // Frozen profiles still validate each root against the frozen command image.
 for(unsigned n=0;n<count;++n){const auto *p=payload+4*n;
  if(fixed_validate(nullptr,(uint64_t(p[2])<<32)|p[1],p[3]*4)!=1)return 0;
 }return 1;
}
uint64_t fixed_now(){uint64_t ns=0;absolutetime_to_nanoseconds(mach_absolute_time(),&ns);return ns/1000;}
bool desktop_runtime(){
#ifdef ACE6_FIXED_NOP_HOST
 return false;
#else
 uint32_t enabled=0;
 return hakios_ace6_gpu_client_exit_profile()&&
  PE_parse_boot_argn("ace6_desktop_metal",&enabled,sizeof(enabled))&&enabled==1;
#endif
}
int fixed_run(void *,void *raw,Ace6CpInitLease *lease,const Ace6CpSetupView *){
 if(!fixed_prepared||fixed_ran||fixed_code||!fixed_owner(nullptr)||fixed_resident(nullptr)!=1)return fixed_bad(3);
 fill_step(3);auto *ring=static_cast<NativeAdrenoRing *>(raw);
 auto *vm=static_cast<NativeAdrenoVm *>(hakios_ace6_gpu_native_vm_live());if(!vm)return fixed_bad(4);
 vm->setFenceSource(&ring->memptrs()[1]);
 const bool automatic=fixed_ib.automaticMode(),desktop=automatic&&desktop_runtime();
 lease->command_dynamic_goal=desktop?Ace6CpDesktopTarget:automatic?Ace6CpDynamicTarget:Ace6CpProbeTarget;
 lease->command_goal_fence=automatic?2u:Ace6FixedFinalFence(fixed_ib.rounds());lease->command_goal_wptr=automatic?97u:Ace6FixedFinalWptr(fixed_ib.rounds());
 const Ace6CpCommandChecks checks={nullptr,fixed_owner,fixed_resident,fixed_validate,fixed_roots,fixed_validate_batch};
 const Ace6CpNopProofs proofs={nullptr,fixed_owner,fixed_masters,nullptr};
 if(hakios_ace6_gpu_cp_bind_commands(&fixed_gate,&checks,ring)||
  hakios_ace6_gpu_cp_memory_nop_begin(lease,&fixed_gate,&proofs,1))return fixed_bad(5);
 fill_step(4);static const NativeAdrenoAbiDeviceInfo facts=Ace6DiagnosticDeviceInfo();const NativeAdrenoAbiDeviceInfo auto_facts=Ace6WideAutomaticProfile()?Ace6WideAutomaticDeviceInfo():Ace6AutomaticDeviceInfo();
 const bool fill=fixed_ib.fillMode();
 const bool leased=automatic&&Ace6WideAutomaticProfile();
 if(leased&&!fixed_leased.configure(vm,nullptr,fixed_owner,fixed_idle,+[](void *){return fixed_gate.completed();},+[](void *){return int(fixed_gate.available());},true))return fixed_bad(20);
 const Ace6NativeClientIokitPlatform platform={nullptr,[](void *){return static_cast<NativeAdrenoVm *>(hakios_ace6_gpu_native_vm_live());},automatic?&auto_facts:fill?&facts:nullptr,nullptr,leased,leased?&fixed_leased:nullptr,leased,leased};
 const Ace6NativeClientCommandProofs state={nullptr,fixed_resident,fixed_cp_stopped,(fill||fixed_ib.repeatMode())?fixed_completed:nullptr,automatic?fixed_idle:nullptr,automatic?fixed_available:nullptr};
 if(ace6_native_client_iokit_start_fixed_nop(&platform,ring,&state,&fixed_ib))return fixed_bad(6);
 // The bulk profile runs 35 x 256 KiB streams through a serialized CP.
 // This is the bounded whole-test budget, separate from RPC/DMA deadlines.
 const uint64_t budget=desktop?105000000:leased?300000000:90000000;
 fill_step(5);const uint64_t started=fixed_now(),deadline=started+budget;
 if(desktop)hakios_tl("ACE6 DESKTOP GPU WINDOW seconds=%u\n",unsigned(budget/1000000));
 for(;;){
  if(ace6_native_client_iokit_pump(100000))return fixed_bad(7);
  fill_client();if(!desktop&&ace6_native_client_iokit_report(&fixed_client)&&
   (automatic?Ace6ComputeChain::sessionsClosed(fixed_client.opens,fixed_client.closes,fixed_client.active):
    fixed_client.opens>=(fill?2u:1u)&&fixed_client.closes>=(fill?2u:1u)&&!fixed_client.active)){fixed_exit_note[0]=1;break;}
  if(fixed_now()>=deadline){fixed_exit_note[0]=2;break;}
  if(hakios_ace6_gpu_client_stop_requested()){fixed_exit_note[0]=3;break;}
 }
 fixed_exit_note[1]=uint32_t((fixed_now()-started)/1000);fixed_exit_note[2]=uint32_t(budget/1000);
 fixed_exit_counts[0]=fixed_client.leased_submits;fixed_exit_counts[1]=fixed_client.leased_completed;
 fixed_exit_counts[2]=fixed_client.leased_active;fixed_exit_counts[3]=fixed_client.active;
 hakios_tl("ACE6 RUNTIME EXIT reason=%u elapsed-ms=%u budget-ms=%u leased=%u/%u active=%u standard-active=%u\n",fixed_exit_note[0],fixed_exit_note[1],fixed_exit_note[2],fixed_exit_counts[0],fixed_exit_counts[1],fixed_exit_counts[2],fixed_exit_counts[3]);
 fill_step(6);IOReturn result=kIOReturnBusy;const uint64_t stop_deadline=fixed_now()+3000000;
 while(result==kIOReturnBusy){result=ace6_native_client_iokit_stop();if(result==kIOReturnBusy){
  if(ace6_native_client_iokit_pump(1000)||fixed_now()>=stop_deadline)return fixed_bad(8);}}
 fill_client();if(desktop){const auto &a=fixed_ib.fill()->automatic();
  if(result||!ace6_native_client_iokit_report(&fixed_client)||fixed_client.lost||fixed_client.active||
   !fixed_client.finished||fixed_client.opens!=fixed_client.closes||fixed_client.leased_active||
   fixed_client.leased_opens!=fixed_client.leased_closes||fixed_client.views_created!=fixed_client.views_closed||
   fixed_client.task_holds!=fixed_client.task_drops||a.code()||a.outstanding()||a.submits!=a.completed||
   fixed_completions!=a.completed||!fixed_leased.canReturn()||fixed_gate.drain())return fixed_bad(9);
  fixed_goal_fence=lease->command_goal_fence=ring->lastSubmitted();
  fixed_goal_wptr=lease->command_goal_wptr=ring->writeIndex();
  hakios_tl("ACE6 DESKTOP GPU DRAIN reason=%u opens=%u closes=%u submits=%u completed=%u fence=%u wptr=%u\n",
   fixed_exit_note[0],fixed_client.opens,fixed_client.closes,a.submits,a.completed,fixed_goal_fence,fixed_goal_wptr);
 }else if(automatic){auto *f=fixed_ib.fill();const auto &a=f->automatic();
  if(result||!ace6_native_client_iokit_report(&fixed_client)||fixed_client.lost||fixed_client.active||!fixed_client.finished||fixed_client.opens!=Ace6ComputeChain::StandardSessionGoal||fixed_client.closes!=Ace6ComputeChain::StandardSessionGoal||fixed_client.deaths!=(hakios_ace6_gpu_client_exit_profile()?1u:0u)||fixed_client.device_info_queries!=Ace6ComputeChain::StandardSessionGoal||fixed_client.map_denied||fixed_client.views_created!=fixed_client.views_closed||fixed_client.task_holds!=fixed_client.task_drops||fixed_client.bo_maps!=fixed_client.bo_allocs+fixed_client.bo_imports||!a.verified()||a.completed!=a.submits||fixed_completions!=a.completed||!fixed_leased.canReturn()||(leased&&fixed_leased.completions()!=Ace6LeasedCompletionGoal)||fixed_gate.drain())return fixed_bad(9);
  lease->command_goal_fence=ring->lastSubmitted();lease->command_goal_wptr=ring->writeIndex();fixed_goal_fence=lease->command_goal_fence;fixed_goal_wptr=lease->command_goal_wptr;
  if(leased&&(fixed_client.leased_opens!=6+Ace6LeasedExitRounds+Ace6LeasedMixedJobs+Ace6LeasedMixedCancelledSessions||fixed_client.leased_closes!=6+Ace6LeasedExitRounds+Ace6LeasedMixedJobs+Ace6LeasedMixedCancelledSessions||fixed_client.leased_peak!=2||
   fixed_client.leased_active||fixed_client.leased_queries<3||fixed_client.leased_deaths!=Ace6LeasedExitRounds||
   (Ace6LeasedFifoWaiterJobs&&!fixed_leased.unroutedIdleDeferrals())||
   fixed_leased.unroutedIdleCancellations()!=Ace6LeasedMixedCancelledSessions||
   fixed_client.leased_submits!=Ace6LeasedProcessJobs+Ace6LeasedTurnoverJobs+Ace6LeasedExitJobs+Ace6LeasedMixedJobs||fixed_client.leased_completed!=Ace6LeasedProcessJobs+Ace6LeasedTurnoverJobs+Ace6LeasedExitJobs+Ace6LeasedMixedJobs||!fixed_client.leased_busy||
   fixed_client.leased_queues_retired!=6+Ace6LeasedExitRounds+Ace6LeasedMixedJobs+Ace6LeasedMixedCancelledSessions||fixed_client.leased_held!=Ace6LeasedExpectedReferences||fixed_client.leased_retired!=Ace6LeasedExpectedReferences))return fixed_bad(21);
 }else if(fill){auto *f=fixed_ib.fill();
  if(result||!ace6_native_client_iokit_report(&fixed_client)||fixed_client.lost||fixed_client.active||!fixed_client.finished||
   fixed_client.opens!=2||fixed_client.closes!=2||fixed_client.deaths!=(hakios_ace6_gpu_client_exit_profile()?1u:0u)||fixed_client.device_info_queries!=2||fixed_client.map_denied||
   fixed_client.views_created!=fixed_client.views_closed||fixed_client.task_holds!=fixed_client.task_drops||
   fixed_client.bo_allocs!=f->boCount()||fixed_client.bo_maps!=f->boCount()||fixed_client.bo_frees!=f->boCount()||fixed_client.submit_attempts!=1||
   !f->verified()||f->code()||f->submits!=1||f->fence!=2||f->held!=f->boCount()||f->retired!=f->boCount()||fixed_completions!=1||fixed_gate.drain())return fixed_bad(9);
 }else{
 if(result||!ace6_native_client_iokit_report(&fixed_client)||fixed_client.lost||fixed_client.active||
  !fixed_client.finished||fixed_client.opens!=1||fixed_client.closes!=1||fixed_client.deaths||
  fixed_client.map_calls!=(fixed_ib.writeMode()?4u*fixed_ib.rounds():2u)||fixed_client.map_denied||fixed_client.maps_revoked!=(fixed_ib.writeMode()?2u*fixed_ib.rounds():1u)||
  fixed_client.views_created!=(fixed_ib.writeMode()?2u*fixed_ib.rounds():1u)||fixed_client.views_closed!=(fixed_ib.writeMode()?2u*fixed_ib.rounds():1u)||fixed_client.task_holds!=(fixed_ib.writeMode()?1u+2u*fixed_ib.rounds():2u)||fixed_client.task_drops!=(fixed_ib.writeMode()?1u+2u*fixed_ib.rounds():2u)||
  fixed_client.write_verified!=(fixed_ib.writeMode()?fixed_ib.rounds():0u)||
  (fixed_ib.repeatMode()?fixed_completions!=fixed_ib.rounds():fixed_gate.completed())||fixed_gate.drain())return fixed_bad(9);
 }
 fixed_ran=1;fill_step(8);return 0;
}
int fixed_stop(void *,Ace6CpInitLease *,const Ace6CpHwInitReport *r){
 if(!fixed_ran||fixed_stopped||fixed_code||!fixed_owner(nullptr)||fixed_cp_stopped(nullptr)!=1||
  fixed_gate.stopped()||hakios_ace6_gpu_cp_memory_nop_stopped(r->nop_rptr,r->nop_scratch,r->nop_mask,(int)r->nop_idle)||
  ace6_native_client_iokit_commands_stopped())return fixed_bad(10);
 fixed_stopped=1;fill_step(9);return 0;
}
}
extern "C" int hakios_ace6_gpu_fixed_prepare(const Ace6FixedNopRuntimeOps *ops){
 if(!leased_info_check())return fixed_bad(19);
 if(!ops||!ops->owner||!ops->masters_stopped||!ops->roots_cleared||!ops->resident||!ops->cp_stopped||
  fixed_prepared||fixed_code||ops->owner(ops->cookie)!=1||ops->masters_stopped(ops->cookie)!=1)return -1;
 if(Ace6TurnipFillProfile()){__atomic_store_n(&fill_diagnostic_enabled,1,__ATOMIC_RELEASE);fill_step(1);}
 fixed_ops=*ops;auto *vm=static_cast<NativeAdrenoVm *>(hakios_ace6_gpu_native_vm_live());
 if(!vm||fixed_ib.prepare(vm,{nullptr,fixed_owner,fixed_masters},Ace6FixedWriteProfile()!=0,Ace6FixedCrossProfile()!=0,Ace6FixedRepeatProfile()!=0,Ace6TurnipFillProfile()!=0,Ace6TurnipCopyProfile()!=0,Ace6TurnipRenderProfile()!=0,Ace6AutomaticProfile()!=0,Ace6WideAutomaticProfile()!=0))return fixed_bad(1);
 if(fixed_ib.fillMode()){fixed_ib.fill()->watch(fill_diagnostic+16);__atomic_store_n(fill_diagnostic+2,fixed_ib.fill()->boCount(),__ATOMIC_RELEASE);__atomic_store_n(fill_diagnostic+3,fixed_ib.automaticMode()?3u:fixed_ib.renderMode()?2u:fixed_ib.copyMode()?1u:0u,__ATOMIC_RELEASE);}fixed_prepared=1;fill_step(2);return 0;
}
extern "C" int hakios_ace6_gpu_fixed_work(void){
 if(!fixed_prepared||fixed_code||!fixed_owner(nullptr))return -1;
 const Ace6CpFixedNopHooks hooks={nullptr,fixed_run,fixed_stop};
 return hakios_ace6_gpu_cp_work_fixed_nop(&hooks)?fixed_bad(2):0;
}
extern "C" int hakios_ace6_gpu_fixed_retire(void){
 if(!fixed_stopped||fixed_retired||fixed_code||!fixed_owner(nullptr)||fixed_masters(nullptr)!=1)return -1;
 if(fixed_ib.retire()||ace6_native_client_iokit_fixed_nop_retired())return fixed_bad(11);
 fixed_retired=1;fill_step(10);return 0;
}
extern "C" void hakios_ace6_gpu_fixed_report(void){
 const auto *m=hakios_ace6_gpu_cp_memory_report();
 const int pass=fixed_prepared&&fixed_ran&&fixed_stopped&&fixed_retired&&!fixed_code&&fixed_gate.retired()&&
  fixed_ib.canReturn()&&ace6_native_client_iokit_can_return()&&m->nop_checked==0x38000&&m->released&&!m->active;
 if(fixed_ib.automaticMode()){const auto &a=fixed_ib.fill()->automatic();
  if(desktop_runtime()){
   hakios_tl("ACE6 DESKTOP GPU RETIRE safe=%u submits=%u completed=%u fence=%u\n",
    pass,a.submits,a.completed,fixed_goal_fence);return;
  }
  hakios_tl("ace6-command-ring: wraps=%u completed=%u words=8192 mirror=1\n",fixed_gate.wraps(),fixed_gate.completedFrames());
  hakios_tl("ACE6 LEASED DEVICE INFO %s; two windows, owner checks, closed admission and stale token.\n",leased_info_checked?"PASS":"BLOCKED");
  hakios_tl("ace6-leased-runtime: completed=%u active=%u safe=%u\n",fixed_leased.completions(),fixed_leased.active(),fixed_leased.canReturn());
  hakios_tl("ace6-leased-fair: queued=%u handoffs=%u deferrals=%u cancelled=%u waiting=%u fifo=1\n",fixed_leased.queued(),fixed_leased.handoffs(),fixed_leased.deferrals(),fixed_leased.cancelled(),fixed_leased.waiting());
  hakios_tl("ace6-metal-admission: queued-idle-deferrals=%u fifo=1\n",fixed_leased.unroutedIdleDeferrals());
  hakios_tl("ace6-metal-cancel: idle-waiters-cancelled=%u fifo=1\n",fixed_leased.unroutedIdleCancellations());
  hakios_tl("ace6-leased-clients: opens=%u closes=%u active=%u peak=%u queries=%u deaths=%u memory-only=0\n",fixed_client.leased_opens,fixed_client.leased_closes,fixed_client.leased_active,fixed_client.leased_peak,fixed_client.leased_queries,fixed_client.leased_deaths);
  hakios_tl("ace6-leased-gpu: accepted=%u completed=%u busy=%u queues-retired=%u held=%u retired=%u\n",fixed_client.leased_submits,fixed_client.leased_completed,fixed_client.leased_busy,fixed_client.leased_queues_retired,fixed_client.leased_held,fixed_client.leased_retired);
  hakios_tl("ace6-auto-runtime: prepared=%u ran=%u stopped=%u retired=%u code=%u gate=%u memory=%u\n",fixed_prepared,fixed_ran,fixed_stopped,fixed_retired,fixed_code,fixed_gate.retired(),m->nop_checked);
  hakios_tl("ace6-auto-runtime: accepted=%u completed=%u rejected=%u held=%u retired=%u fence=%u\n",a.submits,a.completed,a.rejections,a.held,a.retired,a.fence);
  hakios_tl("ace6-auto-runtime: final-fence=%u final-wptr=%u private-bytes=%u no-oracle=1\n",fixed_goal_fence,fixed_goal_wptr,fixed_ib.fill()->privateBytes());
  hakios_tl("ace6-auto-runtime: nodes=%u relocations=%u snapshot-bytes=%llu waits=%u timed=%u\n",a.total_nodes,a.total_relocations,a.copied_bytes,a.waits,a.timed_waits);
  hakios_tl("ace6-auto-runtime: descriptor-tables=%u textures=%u samplers=%u\n",a.descriptor_tables,a.texture_descriptors,a.sampler_descriptors);
  hakios_tl("ace6-auto-runtime: memory-writes=%u\n",a.memory_writes);
  hakios_tl("ace6-auto-runtime: exit-profile=%u deaths=%u\n",hakios_ace6_gpu_client_exit_profile(),fixed_client.deaths);
  hakios_tl("ace6-auto-runtime: imports=%u created=%u mapped=%u freed=%u\n",fixed_client.bo_imports,fixed_client.bo_allocs+fixed_client.bo_imports,fixed_client.bo_maps,fixed_client.bo_frees);
  hakios_tl("ace6-auto-runtime: timestamp-reads=%u memory-copies=%u\n",a.timestamp_reads,a.memory_copies);
  hakios_tl("ace6-auto-runtime: query-barriers=%u\n",a.query_barriers);
  hakios_tl("ace6-auto-runtime: indirect-tables=%u\n",a.indirect_tables);
  hakios_tl("ace6-auto-runtime: gmem-textures=%u\n",a.gmem_textures);
  hakios_tl("ace6-auto-runtime: tiled-textures=%u\n",a.tiled_textures);
  hakios_tl("ace6-auto-runtime: typed-descriptors=%u\n",a.typed_descriptors);
  hakios_tl("ace6-auto-runtime: import-jobs=%u import-read=%u import-write=%u import-acquired=%u\n",a.imported_jobs,a.imported_reads,a.imported_writes,a.imported_acquired);
  hakios_tl("ace6-auto-runtime: opens=%u closes=%u allocs=%u maps=%u frees=%u attempts=%u\n",fixed_client.opens,fixed_client.closes,fixed_client.bo_allocs,fixed_client.bo_maps,fixed_client.bo_frees,fixed_client.submit_attempts);
  hakios_tl("ace6-auto-runtime: cpu-maps=%u views=%u/%u tasks=%u/%u completions=%u\n",fixed_client.map_calls,fixed_client.views_created,fixed_client.views_closed,fixed_client.task_holds,fixed_client.task_drops,fixed_completions);
  hakios_tl("ACE6 AUTOMATIC SUBMISSION %s; runtime graph and private snapshots retired; no captured-frame oracle.\n",pass&&a.verified()?"PASS":"BLOCKED");return;
 }
 if(fixed_ib.fillMode()){auto *f=fixed_ib.fill();const bool copy=fixed_ib.copyMode(),render=fixed_ib.renderMode();const char *label=render?"ace6-render-runtime":copy?"ace6-copy-runtime":"ace6-fill-runtime";
  hakios_tl("%s: prepared=%u ran=%u stopped=%u retired=%u code=%u gate=%u memory=%u\n",label,fixed_prepared,fixed_ran,fixed_stopped,fixed_retired,fixed_code,fixed_gate.retired(),m->nop_checked);
  hakios_tl("%s: submits=%u waits=%u timed=%u fence=%u verified=%u code=%u holds=%u/%u\n",label,f->submits,f->waits,f->timed_waits,f->fence,f->verified(),f->code(),f->held,f->retired);
  hakios_tl("%s: opens=%u closes=%u queries=%u allocs=%u maps=%u frees=%u attempts=%u\n",label,fixed_client.opens,fixed_client.closes,fixed_client.device_info_queries,fixed_client.bo_allocs,fixed_client.bo_maps,fixed_client.bo_frees,fixed_client.submit_attempts);
  hakios_tl("%s: cpu-maps=%u views=%u/%u tasks=%u/%u fnv=%llx completions=%u\n",label,fixed_client.map_calls,fixed_client.views_created,fixed_client.views_closed,fixed_client.task_holds,fixed_client.task_drops,f->output_fnv,fixed_completions);
  if(copy)hakios_tl("ace6-copy-runtime: source-fnv=%llx destination-fnv=%llx bytes=65536 copied=16384\n",f->source_fnv,f->output_fnv);
  if(render)hakios_tl("ace6-render-runtime: pixels=4096 red=2048 green=2048 guards=49152 private-bytes=%u\n",f->privateBytes());
  hakios_tl(render?"ACE6 TURNIP RENDER RUNTIME %s; checkerboard target and all backing retired.\n":copy?"ACE6 TURNIP COPY RUNTIME %s; both buffers and all backing retired.\n":"ACE6 TURNIP FILL RUNTIME %s; GPU target and all backing retired.\n",pass&&f->verified()&&fixed_completions==1?"PASS":"BLOCKED");return;
 }
 hakios_tl("ace6-fixed-runtime: prepared=%u ran=%u stopped=%u retired=%u code=%u gate=%u memory=%u\n",fixed_prepared,fixed_ran,fixed_stopped,fixed_retired,fixed_code,fixed_gate.retired(),m->nop_checked);
 hakios_tl("ace6-fixed-runtime: opens=%u closes=%u deaths=%u maps=%u denied=%u revoked=%u views=%u/%u tasks=%u/%u\n",fixed_client.opens,fixed_client.closes,fixed_client.deaths,fixed_client.map_calls,fixed_client.map_denied,fixed_client.maps_revoked,fixed_client.views_created,fixed_client.views_closed,fixed_client.task_holds,fixed_client.task_drops);
 hakios_tl("ace6-fixed-runtime: write-mode=%u verified=%u bytes=%u guards=%u\n",fixed_ib.writeMode(),fixed_client.write_verified,fixed_ib.writeMode()?64u:0u,fixed_ib.writeMode()?fixed_ib.guardBytes():0u);
 hakios_tl("ace6-fixed-runtime: cross-page=%u bo-bytes=%u offset=%u\n",fixed_ib.crossPage(),fixed_ib.writeMode()?fixed_ib.boBytes():0u,fixed_ib.writeMode()?fixed_ib.targetOffset():0u);
 hakios_tl("ace6-fixed-runtime: rounds=%u completions=%u fence=%u wptr=%u\n",fixed_ib.rounds(),fixed_completions,Ace6FixedFinalFence(fixed_ib.rounds()),Ace6FixedFinalWptr(fixed_ib.rounds()));
 if(fixed_ib.repeatMode())hakios_tl("ACE6 REPEAT WRITE RUNTIME %s; eight task BO writes verified and all backing retired.\n",pass&&fixed_client.write_verified==fixed_ib.rounds()?"PASS":"BLOCKED");
 else if(fixed_ib.writeMode())hakios_tl("ACE6 FIXED WRITE RUNTIME %s; task BO verified and all backing retired.\n",pass&&fixed_client.write_verified==1?"PASS":"BLOCKED");
 else hakios_tl("ACE6 FIXED NOP RUNTIME %s; private IB and full backing retired.\n",pass?"PASS":"BLOCKED");
}

extern "C" void ace6_native_client_executor_diagnostic(uint32_t out[4]);
extern "C" void ace6_native_client_wait_diagnostic(uint32_t out[4]);
extern "C" int hakios_ace6_gpu_fill_diagnostic(unsigned page,uint32_t out[4]){
 if(page>=32||!out||!__atomic_load_n(&fill_diagnostic_enabled,__ATOMIC_ACQUIRE))return 0;
 if(page==28){ace6_native_client_executor_diagnostic(out);return 1;}
 if(page==29){for(unsigned n=0;n<4;++n)out[n]=fixed_exit_note[n];return 1;}
 if(page==30){for(unsigned n=0;n<4;++n)out[n]=fixed_exit_counts[n];return 1;}
 if(page==31){ace6_native_client_wait_diagnostic(out);return 1;}
 if(page==24){out[0]=fixed_fifo_note.stage;out[1]=fixed_fifo_note.role;out[2]=fixed_fifo_note.status;out[3]=fixed_fifo_note.detail;return 1;}
 if(page==25){out[0]=fixed_fifo_note.pid;out[1]=fixed_client.leased_opens;out[2]=fixed_client.leased_closes;out[3]=fixed_client.leased_deaths;return 1;}
 if(page==26){out[0]=fixed_client.leased_submits;out[1]=fixed_client.leased_completed;out[2]=fixed_client.leased_active;out[3]=fixed_leased.completions();return 1;}
 if(page==27){out[0]=fixed_leased.queued();out[1]=fixed_leased.handoffs();out[2]=fixed_leased.waiting();out[3]=fixed_leased.unroutedIdleDeferrals();return 1;}
 for(unsigned n=0;n<4;++n)out[n]=__atomic_load_n(fill_diagnostic+page*4+n,__ATOMIC_ACQUIRE);return 1;
}

#endif
