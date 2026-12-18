#define NATIVE_ADRENO_XNU16K 1
#define HAKIOS_ACE6_GPU_NATIVE_VM 1
#define HAKIOS_ACE6_GPU_NATIVE_CLIENT 1
/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoMemory.cpp */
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

/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoMeter.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_METER_H
#define NATIVE_ADRENO_METER_H
/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/Adreno830Status.h */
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

/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoKopt.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_KOPT_H
#define NATIVE_ADRENO_KOPT_H
#include <stdint.h>

/* pagani-gpu-kopt=<bits> (ARCHITECTURE 3.6): one bit per kernel-side latency change of 2026-10-31, all on unless the boot argument says
 * otherwise, so that a change can be turned back off to compare it on the device; 0 is the behaviour before them, meter line included.
 * S0 refuses other bits and stores the value (NativeAdrenoMemory::setKopt) before anything reads it; it never changes afterwards. */
enum : uint32_t {
    NativeAdrenoKoptPoolZero=1u<<0,     /* a pooled BO is zeroed after the Memory lock is dropped, not under it */
    NativeAdrenoKoptContiguous=1u<<1,   /* a BO outside the pool asks for a contiguous run only up to 128 KiB, and backs off after a failure */
    NativeAdrenoKoptAliasOnce=1u<<2,    /* a map that is not exclusive takes preflight's alias pass: the table transaction does not repeat it */
    NativeAdrenoKoptRuns=1u<<3,         /* cache maintenance through a kernel mapping pins the CPU for 64 pages at a time, not the whole range */
    NativeAdrenoKoptMeter=1u<<4,        /* the longest call and lock wait, for the meter line (ARCHITECTURE 8.8) */
    NativeAdrenoKoptVmClock=1u<<5,      /* the VM's phase counters run: native_adreno_vm_now_us is set at publication */
    NativeAdrenoKoptAll=(1u<<6)-1u,
};
extern "C" volatile uint32_t native_adreno_kopt;
static __attribute__((unused)) inline bool NativeAdrenoKoptOn(uint32_t bit) {return (native_adreno_kopt&bit)!=0;}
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


/* The call meter (ARCHITECTURE 8.8, pagani-gpu-kopt bit 4; the idea of upstream Adreno740 59171b2, which records every call into a ring
 * for an export this kernel does not have): what the jitter analysis lacks is how long the calls took and who waited for which lock.
 * So only that is kept: the longest call of each kind and the longest wait for each lock since the last tick, in microseconds, plus
 * a few counts. Relaxed atomics, a clock read per call of the five kinds below and none at all for a lock taken at once; nothing is
 * formatted here. The publish shell's tick takes the figures once a second (NativeAdrenoMeterTake) and the status block folds them
 * into the meter line's window. Defined in NativeAdrenoMemory.cpp, which everything that writes them links. */
enum : unsigned {NativeAdrenoVmKinds=5};
extern "C" {
extern volatile uint32_t native_adreno_meter_calls[Adreno830CallKinds];   /* the longest call of each kind, us */
extern volatile uint32_t native_adreno_meter_waits[Adreno830WaitKinds];   /* the longest wait for each lock, us */
extern volatile uint32_t native_adreno_meter_zero[2];                     /* pooled BOs zeroed: [0] KiB, [1] us */
extern volatile uint32_t native_adreno_meter_contig[3];                   /* outside the pool: contiguous attempts [0] made, [1] failed, [2] BOs asked for */
extern volatile uint32_t native_adreno_meter_fence;                       /* the longest WaitFence as its caller saw it, us */
extern volatile uint64_t native_adreno_vm_kind_us[NativeAdrenoVmKinds][3];   /* NativeAdrenoVm.cpp: {count, us, spans} per kind of table transaction */
extern uint64_t (*native_adreno_vm_now_us)(void);                         /* NativeAdrenoVm.cpp: the VM's clock, null while pagani-gpu-kopt bit 5 is off */
}
/* Raises a longest-so-far figure. */
static __attribute__((unused)) inline void NativeAdrenoMeterRaise(volatile uint32_t *slot,uint64_t us)
{
    const uint32_t value=us<UINT32_MAX?uint32_t(us):UINT32_MAX;
    uint32_t seen=__atomic_load_n(slot,__ATOMIC_RELAXED);
    while(value>seen && !__atomic_compare_exchange_n(slot,&seen,value,true,__ATOMIC_RELAXED,__ATOMIC_RELAXED)) {}
}
/* The meter line's kind of an ABI method; Adreno830CallKinds for one it does not time (a fence wait's length is the GPU's). */
static __attribute__((unused)) inline unsigned NativeAdrenoMeterKindOf(uint32_t method)
{
    switch(method) {
    case NativeAdrenoMethodBoAlloc:return Adreno830CallAlloc;
    case NativeAdrenoMethodBoMap:return Adreno830CallMap;
    case NativeAdrenoMethodBoFree:return Adreno830CallFree;
    case NativeAdrenoMethodBoImport:return Adreno830CallImport;
    case NativeAdrenoMethodSubmit:return Adreno830CallSubmit;
    default:return Adreno830CallKinds;
    }
}
/* The per-second line's class of an ABI method (Adreno830Class*): every method has one. */
static __attribute__((unused)) inline unsigned NativeAdrenoCallClassOf(uint32_t method)
{
    switch(method) {
    case NativeAdrenoMethodBoAlloc:return Adreno830ClassAlloc;
    case NativeAdrenoMethodBoMap:return Adreno830ClassMap;
    case NativeAdrenoMethodBoFree:return Adreno830ClassFree;
    case NativeAdrenoMethodBoImport:return Adreno830ClassImport;
    case NativeAdrenoMethodSubmit:return Adreno830ClassSubmit;
    case NativeAdrenoMethodWaitFence:return Adreno830ClassWait;
    case NativeAdrenoMethodBoCpuMap:
    case NativeAdrenoMethodBoCpuUnmap:return Adreno830ClassCpu;
    default:return Adreno830ClassOther;
    }
}
/* Times one call of a metered kind from here to the end of the scope; nothing without a clock, for another kind or with the meter off. */
class NativeAdrenoCallTimer final {
    const NativeAdrenoRingClock *clock_;
    unsigned kind_;
    uint64_t began_=0;
public:
    NativeAdrenoCallTimer(const NativeAdrenoRingClock *clock,unsigned kind):
        clock_(kind<Adreno830CallKinds && clock && clock->now_us && NativeAdrenoKoptOn(NativeAdrenoKoptMeter)?clock:nullptr),kind_(kind)
    {if(clock_)began_=clock_->now_us(clock_->cookie);}
    ~NativeAdrenoCallTimer() {if(clock_)NativeAdrenoMeterRaise(&native_adreno_meter_calls[kind_],clock_->now_us(clock_->cookie)-began_);}
    NativeAdrenoCallTimer(const NativeAdrenoCallTimer &)=delete;
    NativeAdrenoCallTimer &operator=(const NativeAdrenoCallTimer &)=delete;
};
/* Takes a lock through its try (attempt) and, only when that fails, through take with a clock read on each side (now null or the
 * meter off: take alone), the wait going to the longest of its kind: an uncontended lock costs no clock read. */
template<class Attempt,class Take>
static __attribute__((unused)) inline void NativeAdrenoMeterLock(unsigned which,uint64_t (*now)(void),Attempt attempt,Take take)
{
    if(!now || !NativeAdrenoKoptOn(NativeAdrenoKoptMeter)) {take();return;}
    if(attempt())return;
    const uint64_t began=now();
    take();
    NativeAdrenoMeterRaise(&native_adreno_meter_waits[which],now()-began);
}
/* Everything since the last call (one caller: the tick), the VM's kinds as differences from seen, its copy of the running counters
 * (written under the VM lock, read here without it: a figure may land in the next period, none is lost). */
static __attribute__((unused)) inline void NativeAdrenoMeterTake(Adreno830StatusCalls *out,uint64_t seen[NativeAdrenoVmKinds][2])
{
    for(unsigned i=0;i<Adreno830CallKinds;++i)out->max_us[i]=__atomic_exchange_n(&native_adreno_meter_calls[i],0u,__ATOMIC_RELAXED);
    for(unsigned i=0;i<Adreno830WaitKinds;++i)out->wait_us[i]=__atomic_exchange_n(&native_adreno_meter_waits[i],0u,__ATOMIC_RELAXED);
    out->zero_kib=__atomic_exchange_n(&native_adreno_meter_zero[0],0u,__ATOMIC_RELAXED);
    out->zero_us=__atomic_exchange_n(&native_adreno_meter_zero[1],0u,__ATOMIC_RELAXED);
    out->contig_tries=__atomic_exchange_n(&native_adreno_meter_contig[0],0u,__ATOMIC_RELAXED);
    out->contig_fails=__atomic_exchange_n(&native_adreno_meter_contig[1],0u,__ATOMIC_RELAXED);
    out->outside_bos=__atomic_exchange_n(&native_adreno_meter_contig[2],0u,__ATOMIC_RELAXED);
    out->fence_us=__atomic_exchange_n(&native_adreno_meter_fence,0u,__ATOMIC_RELAXED);
    uint64_t kinds[NativeAdrenoVmKinds][2];
    for(unsigned kind=0;kind<NativeAdrenoVmKinds;++kind)for(unsigned word=0;word<2;++word) {
        const uint64_t now=native_adreno_vm_kind_us[kind][word];
        kinds[kind][word]=now-seen[kind][word];seen[kind][word]=now;
    }
    /* Kinds: 0 map of driver memory, 1 import map without preflight's alias pass, 2 with it, 3 and 4 unmaps. */
    out->import_maps=uint32_t(kinds[1][0]+kinds[2][0]);out->shared_maps=uint32_t(kinds[2][0]);out->shared_us=uint32_t(kinds[2][1]);
    out->map_us=uint32_t(kinds[0][1]+kinds[1][1]+kinds[2][1]);out->unmap_us=uint32_t(kinds[3][1]+kinds[4][1]);
}
#endif

/* Where a call that never returns is stuck: the free/unmap/release path stores a stage number here, the board page shows it. */
extern "C" {volatile uint32_t native_adreno_trace_stage;}
/* pagani-gpu-kopt and the call meter's figures (NativeAdrenoKopt.h, NativeAdrenoMeter.h): here because every file that reads or writes
 * them links this one. */
extern "C" {
volatile uint32_t native_adreno_kopt=NativeAdrenoKoptAll;
volatile uint32_t native_adreno_meter_calls[Adreno830CallKinds],native_adreno_meter_waits[Adreno830WaitKinds];
volatile uint32_t native_adreno_meter_zero[2],native_adreno_meter_contig[3],native_adreno_meter_fence;
}
void NativeAdrenoMemory::setKopt(uint32_t bits) {native_adreno_kopt=bits;}
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <kern/task.h>
#include <string.h>
/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoPagePolicy.h */
/* SPDX-License-Identifier: MIT */
#include <stddef.h>
#include <stdint.h>
/* CPU allocation/cache pages and GPU translation leaves are separate units.
 * These helpers perform no mapping, register access or cache operation. */
static __attribute__((unused)) inline bool NativeAdrenoCpuPageLayout(uint64_t compiled,uint64_t kernel,uint64_t map,
                                              uint64_t tcr,uint64_t sctlr,uint64_t ttbr1)
{
    if ((compiled!=4096 && compiled!=16384) || kernel!=compiled || map!=compiled || !(sctlr&1)) return false;
    const unsigned tg0=(unsigned)((tcr>>14)&3),tg1=(unsigned)((tcr>>30)&3);
    const uint64_t lower=tg0==0?4096:tg0==2?16384:0,upper=tg1==2?4096:tg1==1?16384:0;
    /* XNU's PAGE_RATIO permits a VM page to cover several hardware leaves.
     * CPU conversion granules must divide the native VM allocation unit. */
    return lower && upper && compiled%lower==0 && compiled%upper==0 &&
           (ttbr1 & (UINT64_C(0x0000ffffffffffff) & ~(upper-1)))!=0;
}
static __attribute__((unused)) inline bool NativeAdrenoBackingBytes(size_t logical,size_t page,size_t *backing)
{
    if (!backing || !logical || (logical&4095) || (page!=4096 && page!=16384) ||
        logical>SIZE_MAX-(page-1)) return false;
    *backing=(logical+page-1)&~(page-1);
    return *backing>=logical;
}
static __attribute__((unused)) inline bool NativeAdrenoWholeCpuSpan(uint64_t physical,uint64_t bytes,uint64_t page,
                                           uint64_t base,uint64_t size)
{
    return (page==4096 || page==16384) && bytes && !((physical|bytes)&(page-1)) &&
           physical>=base && physical<=UINT64_MAX-bytes && physical-base<=size && bytes<=size-(physical-base);
}


static bool outputWidth(unsigned bits)
{return bits==32 || bits==36 || bits==40 || bits==42 || bits==44 || bits==48;}
/* Where the last import stopped (10..19, 19 = done), and for a refused page the physical address and offset: the board log shows them. */
enum : IOReturn {kNativeAdrenoProtectionFailure=2};   /* KERN_PROTECTION_FAILURE, as prepare() reports a range that cannot be wired for writing */
extern "C" {volatile uint32_t native_adreno_pool_mib=0,native_adreno_pool_status=0;volatile uint32_t native_adreno_import_stage;volatile uint64_t native_adreno_import_fail_pa,native_adreno_import_fail_offset;}
/* The pool (see reservePool): a free list of page extents over one contiguous block; best fit, neighbours merged on release. */
extern "C" {volatile uint32_t native_adreno_pool_stats[8];}
/* The pool's write-combine (writeCombinePool): bit 31 once tried, the low bits its status. */
extern "C" {volatile uint32_t native_adreno_pool_wc;}   /* [0] pool MiB, [1] BOs from the pool, [2] fell back, [3] MiB in use, [4] peak MiB, [5] scattered BOs, [6] their spans, [7] import spans */
/* The pool's shape: [0] free extents now, [1] their peak, [2] pooled BOs alive, [3] allocations sent past the pool because
 * PoolExtentCapacity - 1 pooled BOs were alive, [4] releases whose extent found no room (never: see Pool), [5] the MiB they lost. */
extern "C" {volatile uint32_t native_adreno_pool_shape[6];}
namespace {
/* The free extents are kept sorted by address and fully merged, so every one of them is a gap between two pooled BOs (or an end of
 * the pool): with L pooled BOs alive there are at most L + 1. The table holds PoolExtentCapacity of them and a BO is taken from the
 * pool only while fewer than PoolExtentCapacity - 1 pooled BOs are alive, so a release always finds its slot or merges. The table of
 * 512 before this held too few: about 1000 live BOs of mixed sizes fragment the pool into some 500 gaps, and from then on every
 * release that needed a slot, a merge with a neighbour included, was dropped, so the pool drained for the rest of the boot while
 * its "used" figure went down, and every later BO fell back to contiguous or scattered pages (a contiguous search of the VM, page
 * attributes changed one page at a time under the Memory lock, wired memory of the system, one GPU span per page). Extents are in
 * pages: a pool is at most 2 GiB (pagani-gpu-pool <= 2048). */
enum : unsigned {PoolExtentCapacity=16384};
struct PoolExtent {uint32_t page,pages;};
struct Pool {
    IOBufferMemoryDescriptor *descriptor=nullptr;
    unsigned char *virt=nullptr;uint64_t physical=0;size_t bytes=0,used=0,peak=0,native_page=4096;
    PoolExtent free[PoolExtentCapacity];unsigned count=0,live=0;
    bool write_combined=false;
} pool;
void poolShape()
{
    native_adreno_pool_shape[0]=pool.count;
    if(pool.count>native_adreno_pool_shape[1])native_adreno_pool_shape[1]=pool.count;
    native_adreno_pool_shape[2]=pool.live;
}
void poolRemove(unsigned at)
{
    memmove(&pool.free[at],&pool.free[at+1],(pool.count-at-1)*sizeof(PoolExtent));
    --pool.count;
}
bool poolTake(size_t bytes,size_t *offset) {
    if(pool.live>=PoolExtentCapacity-1) {native_adreno_pool_shape[3]=native_adreno_pool_shape[3]+1;return false;}
    const uint32_t pages=uint32_t(bytes>>12);
    int best=-1;
    for(unsigned i=0;i<pool.count;++i) {
        if(pool.free[i].pages<pages || (best>=0 && pool.free[i].pages>=pool.free[best].pages))continue;
        best=(int)i;
        if(pool.free[i].pages==pages)break;   /* an exact fit is the best fit */
    }
    if(best<0)return false;
    *offset=size_t(pool.free[best].page)<<12;
    pool.free[best].page+=pages;pool.free[best].pages-=pages;
    if(!pool.free[best].pages)poolRemove(unsigned(best));
    ++pool.live;
    pool.used+=bytes;if(pool.used>pool.peak)pool.peak=pool.used;
    native_adreno_pool_stats[3]=(uint32_t)(pool.used>>20);native_adreno_pool_stats[4]=(uint32_t)(pool.peak>>20);
    poolShape();
    return true;
}
void poolGive(size_t offset,size_t bytes) {
    const uint32_t page=uint32_t(offset>>12),pages=uint32_t(bytes>>12);
    /* The first extent at or after page (the extents are sorted by address and never overlap a live BO). */
    unsigned low=0,high=pool.count;
    while(low<high) {const unsigned mid=low+(high-low)/2;if(pool.free[mid].page<page)low=mid+1;else high=mid;}
    const unsigned at=low;
    const bool left=at && pool.free[at-1].page+pool.free[at-1].pages==page;
    const bool right=at<pool.count && page+pages==pool.free[at].page;
    if(left && right) {pool.free[at-1].pages+=pages+pool.free[at].pages;poolRemove(at);}
    else if(left)pool.free[at-1].pages+=pages;
    else if(right) {pool.free[at].page=page;pool.free[at].pages+=pages;}
    else if(pool.count<PoolExtentCapacity) {
        memmove(&pool.free[at+1],&pool.free[at],(pool.count-at)*sizeof(PoolExtent));
        pool.free[at]={page,pages};++pool.count;
    } else {
        /* Cannot happen (at most live + 1 gaps, and live stays below the capacity); counted, the extent stays out of use. */
        native_adreno_pool_shape[4]=native_adreno_pool_shape[4]+1;
        native_adreno_pool_shape[5]=native_adreno_pool_shape[5]+uint32_t((bytes+(1u<<20)-1)>>20);
    }
    if(pool.live)--pool.live;
    pool.used-=bytes;native_adreno_pool_stats[3]=(uint32_t)(pool.used>>20);
    poolShape();
}
}
size_t NativeAdrenoMemory::poolBytes() {return pool.bytes;}
size_t NativeAdrenoMemory::poolAllocationBytes(size_t logical) {
    size_t bytes=0;
    return NativeAdrenoBackingBytes(logical,pool.native_page,&bytes)?bytes:0;
}

size_t NativeAdrenoMemory::poolFreeBytes() {return pool.descriptor && pool.bytes>pool.used?pool.bytes-pool.used:0;}
uint64_t NativeAdrenoMemory::poolPhysical() {return pool.descriptor?pool.physical:0;}
/* Imports alive (importTask and importDevice objects not yet released), for the MEM row. */
static uint32_t liveImports;
void NativeAdrenoMemory::usage(uint32_t *pool_mib,uint32_t *used_mib,uint32_t *imports)
{
    if(pool_mib)*pool_mib=pool.descriptor?uint32_t(pool.bytes>>20):0;
    if(used_mib)*used_mib=pool.descriptor?uint32_t(pool.used>>20):0;
    if(imports)*imports=__atomic_load_n(&liveImports,__ATOMIC_RELAXED);
}
/* int-152: a user BO's pages changed attribute one pmap_set_cache_attributes call at a time (each walks the page's mappings, flushes the
 * TLB and cleans the page), on allocation and again on release, under the connection lock: 3 ms a BO on average and 90-130 ms for a
 * surface-sized one, while every other GPU call of every client waited. The pool is the BOs' own block and nothing else maps it, so
 * its pages take the attribute once here and keep it while the pool lives. */
IOReturn NativeAdrenoMemory::writeCombinePool()
{
    if(!pool.descriptor || !pool.virt || !pool.bytes)return kIOReturnNotReady;
    if(pool.write_combined)return kIOReturnSuccess;
    IOReturn status=NativeAdrenoMaintainOwnedPages(pool.virt,pool.bytes,NativeAdrenoCleanInvalidate);
    if(status)return status;
    const NativeAdrenoPhysicalSpan span={0,pool.physical,pool.bytes};
    status=NativeAdrenoSetPagesCacheMode(&span,1,true);
    if(status)return status;
    pool.write_combined=true;return kIOReturnSuccess;
}
IOReturn NativeAdrenoMemory::reservePool(unsigned bits,size_t bytes)
{
    if(pool.descriptor)return kIOReturnBusy;
    if(!bytes || (bytes&4095) || (bytes>>12)>UINT32_MAX || !outputWidth(bits))return kIOReturnBadArgument;
    NativeAdrenoCpuState cpu{};
    IOReturn status=NativeAdrenoQueryCpu4K(&cpu);if(status!=kIOReturnSuccess)return status;
#ifdef NATIVE_ADRENO_XNU16K
    const size_t native_page=(size_t)cpu.kernel_page_bytes;
    if((native_page!=4096 && native_page!=16384) || (bytes&(native_page-1)))return kIOReturnBadArgument;
#else
    const size_t native_page=4096;
#endif
    const uint64_t limit=UINT64_C(1)<<bits;
    IOBufferMemoryDescriptor *descriptor=IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
        static_cast<IOOptionBits>(kIODirectionInOut)|static_cast<IOOptionBits>(kIOMemoryMapperNone)|kIOMemoryPhysicallyContiguous,
        bytes,(limit-1)&~uint64_t(native_page-1));
    if(!descriptor)return kIOReturnNoMemory;
    status=descriptor->prepare();
    if(status!=kIOReturnSuccess) {descriptor->release();return status;}
    IOByteCount length=0,tail=0;
    const addr64_t first=descriptor->getPhysicalSegment(0,&length,kIOMemoryMapperNone);
    const addr64_t last=descriptor->getPhysicalSegment(bytes-4096,&tail,kIOMemoryMapperNone);
    unsigned char *virt=static_cast<unsigned char *>(descriptor->getBytesNoCopy());
    if(!first || (first&(native_page-1)) || !virt || ((uintptr_t)virt&(native_page-1)) || last!=first+bytes-4096 || first>=limit || bytes>limit-first ||
        descriptor->getLength()!=bytes) {
        (void)descriptor->complete();descriptor->release();return kIOReturnUnsupported;
    }
    pool.descriptor=descriptor;pool.virt=virt;pool.physical=first;pool.bytes=bytes;pool.used=pool.peak=0;
    pool.native_page=native_page;pool.free[0]={0,uint32_t(bytes>>12)};pool.count=1;pool.live=0;
    poolShape();
    native_adreno_pool_stats[0]=(uint32_t)(bytes>>20);
    return kIOReturnSuccess;
}
IOReturn NativeAdrenoMemory::reservePoolBestEffort(unsigned bits,uint32_t mib,uint32_t min_mib,bool write_combined,
    uint32_t *reserved_mib)
{
    if(!reserved_mib)return kIOReturnBadArgument;
    *reserved_mib=0;
    if(!outputWidth(bits))return kIOReturnBadArgument;
    if(!pool.descriptor) {
        if(!min_mib)min_mib=16;
        /* Halved until a reservation succeeds (a fragmented boot may not have 512 MiB contiguous); none is not an error: every
         * BO is then scattered and changes its own pages' attribute. */
        for(uint32_t size=mib;size && size>=min_mib;size>>=1) {
            const IOReturn status=reservePool(bits,(size_t)size<<20);
            native_adreno_pool_status=(uint32_t)status;
            if(status==kIOReturnSuccess)break;
        }
    }
    if(!pool.descriptor)return kIOReturnSuccess;
    *reserved_mib=uint32_t(pool.bytes>>20);
    native_adreno_pool_stats[0]=*reserved_mib;
    if(write_combined && !pool.write_combined)native_adreno_pool_wc=(uint32_t)writeCombinePool()|1u<<31;
    return kIOReturnSuccess;
}
/* A BO from the pool: kIOReturnNoResources when the pool cannot take it (none, too small, no room: counted as fell back when the pool
 * could have held it), else what the pooled allocation returned. The pool's free list and figures: under the Memory lock. */
/* A CPU view maps whole native pages. Never lend two BOs parts of the same
 * native page, even though the wire ABI and GPU leaves remain 4 KiB. */
IOReturn NativeAdrenoMemory::takePooled(size_t bytes,uint64_t limit)
{
    size_t backing=0;
    if(!pool.descriptor || !NativeAdrenoBackingBytes(bytes,pool.native_page,&backing) ||
        backing>pool.bytes)return kIOReturnNoResources;
    size_t offset=0;
    if(poolTake(backing,&offset)) {
        const uint64_t physical=pool.physical+offset;
        if((offset&(pool.native_page-1)) || physical>=limit || backing>limit-physical) {
            poolGive(offset,backing);return kIOReturnNoResources;
        }
        spans_=IONewData(NativeAdrenoPhysicalSpan,1);
        if(!spans_) {poolGive(offset,backing);return kIOReturnNoMemory;}
        if(pool.native_page>4096) {
            cpu_spans_=IONewData(NativeAdrenoPhysicalSpan,1);
            if(!cpu_spans_) {
                IODeleteData(spans_,NativeAdrenoPhysicalSpan,1);
                poolGive(offset,backing);return kIOReturnNoMemory;
            }
            cpu_span_count_=cpu_span_capacity_=1;cpu_spans_[0]={0,physical,backing};
        }
        span_capacity_=1;span_count_=1;spans_[0]={0,physical,bytes};
        mapping_=pool.virt+offset;bytes_=bytes;backing_bytes_=backing;
        pooled_=true;pool_offset_=offset;prepared_=true;unzeroed_=true;
        native_adreno_pool_stats[1]=native_adreno_pool_stats[1]+1;
        return kIOReturnSuccess;
    }
    native_adreno_pool_stats[2]=native_adreno_pool_stats[2]+1;
    return kIOReturnNoResources;
}
IOReturn NativeAdrenoMemory::finishPooled()
{
    if(!unzeroed_)return kIOReturnSuccess;
    bzero(mapping_,backingBytes());
    /* Through a write-combined pool's own mapping the zeros go to DRAM; the barrier completes them. */
    if(pool.write_combined)__asm__ volatile("dsb sy":::"memory");
    else {
        const IOReturn status=NativeAdrenoMaintainOwnedPages(mapping_,backingBytes(),NativeAdrenoClean);
        if(status)return status;
    }
    unzeroed_=false;
    return kIOReturnSuccess;
}
IOReturn NativeAdrenoMemory::allocatePooled(size_t bytes,unsigned bits)
{
    if(descriptor_ || spans_ || quarantined_)return kIOReturnBusy;
    if(!bytes || (bytes&4095) || !outputWidth(bits) || bytes>256u*1024u*1024u)return kIOReturnBadArgument;
    NativeAdrenoCpuState cpu{};
    const IOReturn status=NativeAdrenoQueryCpu4K(&cpu);if(status!=kIOReturnSuccess)return status;
    return takePooled(bytes,UINT64_C(1)<<bits);
}
IOReturn NativeAdrenoMemory::allocate(size_t bytes,unsigned bits,bool contiguous,size_t budget,bool pooled)
{
    if(descriptor_ || spans_ || quarantined_)return kIOReturnBusy;
    if(!bytes || (bytes&4095) || !outputWidth(bits) || !budget || budget>256u*1024u*1024u)
        return kIOReturnBadArgument;
    if(bytes>budget)return kIOReturnNoResources;
    NativeAdrenoCpuState cpu{};
    IOReturn status=NativeAdrenoQueryCpu4K(&cpu);if(status!=kIOReturnSuccess)return status;
    uint64_t limit=UINT64_C(1)<<bits;
    if(pooled) {
        status=takePooled(bytes,limit);
        if(status==kIOReturnSuccess) {
            status=finishPooled();
            if(status)(void)release();   /* its pages go back to the pool; the failure is the answer, as for every failed allocation */
            return status;
        }
        if(status!=kIOReturnNoResources)return status;
    }
#ifdef NATIVE_ADRENO_XNU16K
    const size_t native_page=(size_t)cpu.kernel_page_bytes;
#else
    const size_t native_page=4096;
#endif
    size_t backing_bytes=0;
    if(!NativeAdrenoBackingBytes(bytes,native_page,&backing_bytes) || backing_bytes>256u*1024u*1024u)return kIOReturnNoResources;
    /* From here on nothing the pool or another BO shares: the caller needs no Memory lock (allocatePooled); the figures are atomic. */
    IOOptionBits options=static_cast<IOOptionBits>(kIODirectionInOut)|static_cast<IOOptionBits>(kIOMemoryMapperNone);
    if(contiguous)options|=kIOMemoryPhysicallyContiguous;
    descriptor_=IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,options,backing_bytes,(limit-1)&~uint64_t(native_page-1));
    if(!descriptor_)return kIOReturnNoMemory;
    status=descriptor_->prepare();
    if(status!=kIOReturnSuccess) {descriptor_->release();descriptor_=nullptr;return status;}
    prepared_=true;bytes_=bytes;backing_bytes_=backing_bytes;mapping_=descriptor_->getBytesNoCopy();
    status=kIOReturnUnsupported;
    if(!mapping_ || ((uintptr_t)mapping_&(native_page-1)) || backing_bytes>UINTPTR_MAX-(uintptr_t)mapping_ ||
        descriptor_->getLength()!=backing_bytes)goto failed;
    if(native_page>4096) {
        cpu_span_capacity_=backing_bytes/native_page;
        cpu_spans_=IONewData(NativeAdrenoPhysicalSpan,cpu_span_capacity_);
        if(!cpu_spans_) {status=kIOReturnNoMemory;goto failed;}
        for(size_t offset=0;offset<backing_bytes;offset+=native_page) {
            IOByteCount length=0;
            const addr64_t physical=descriptor_->getPhysicalSegment(offset,&length,kIOMemoryMapperNone);
            if(!physical || (physical&(native_page-1)) || length<native_page || physical>=limit || native_page>limit-physical)
                {status=kIOReturnUnsupported;goto failed;}
            cpu_spans_[cpu_span_count_++]={offset,physical,native_page};
        }
    }
    span_capacity_=bytes/4096;
    spans_=IONewData(NativeAdrenoPhysicalSpan,span_capacity_);
    if(!spans_) {status=kIOReturnNoMemory;goto failed;}
    for(size_t offset=0;offset<bytes;offset+=4096) {
        IOByteCount length=0;
        addr64_t physical=descriptor_->getPhysicalSegment(offset,&length,kIOMemoryMapperNone);
        if(!physical || (physical&4095) || length<4096 || physical>=limit || 4096>limit-physical)
            {status=kIOReturnUnsupported;goto failed;}
        if(contiguous && offset && physical!=spans_[0].physical+offset)
            {status=kIOReturnUnsupported;goto failed;}
        if(span_count_ && physical==spans_[span_count_-1].physical+spans_[span_count_-1].bytes)
            spans_[span_count_-1].bytes+=4096;
        else spans_[span_count_++]={offset,physical,4096};
    }
    bzero(mapping_,backing_bytes);
    status=NativeAdrenoMaintainOwnedPages(mapping_,backing_bytes,NativeAdrenoClean);
    if(status!=kIOReturnSuccess)goto failed;
    __atomic_fetch_add(&native_adreno_pool_stats[5],1u,__ATOMIC_RELAXED);
    __atomic_fetch_add(&native_adreno_pool_stats[6],(uint32_t)span_count_,__ATOMIC_RELAXED);
    return kIOReturnSuccess;
failed:
    /* release() deliberately retains descriptor/metadata if complete fails.
     * Preserve the allocation's original failure instead of reporting cleanup
     * as success. No object has been exposed to a GPU or userspace yet. */
    (void)release();return status;
}
/* An import holds the pages through a memory entry of its own (kIOMemoryPersistent), which references the VM object: the owner may unmap
 * its range while the GPU still uses it (Core Animation frees an image's Shmem once its no-copy buffer is released, before the runtime frees
 * the import), and the object then lives on until the import completes instead of being torn down under a wired UPL (int-233..235: the render
 * thread stuck in vm_deallocate). A range no memory entry can be made of is imported as before; [0] counts the persistent imports, [1] those. */
extern "C" {volatile uint32_t native_adreno_import_persistent[2];}
static IOMemoryDescriptor *importRange(uint64_t address,size_t bytes,IODirection direction,void *task)
{
    const IOOptionBits options=static_cast<IOOptionBits>(direction)|static_cast<IOOptionBits>(kIOMemoryMapperNone);
    IOMemoryDescriptor *range=IOMemoryDescriptor::withAddressRange(address,bytes,options|kIOMemoryPersistent,static_cast<task_t>(task));
    if(range) {native_adreno_import_persistent[0]=native_adreno_import_persistent[0]+1;return range;}
    range=IOMemoryDescriptor::withAddressRange(address,bytes,options,static_cast<task_t>(task));
    if(range)native_adreno_import_persistent[1]=native_adreno_import_persistent[1]+1;
    return range;
}
IOReturn NativeAdrenoMemory::importTask(void *task,uint64_t address,size_t bytes,unsigned bits,size_t budget)
{
    native_adreno_import_stage=10;
    if(descriptor_ || imported_ || spans_ || quarantined_)return kIOReturnBusy;
    native_adreno_import_stage=11;
    if(!task || !address || (address&4095) || !bytes || (bytes&4095) || address>UINT64_MAX-bytes || !outputWidth(bits) ||
        !budget || budget>256u*1024u*1024u)return kIOReturnBadArgument;
    native_adreno_import_stage=12;
    if(bytes>budget)return kIOReturnNoResources;
    NativeAdrenoCpuState cpu{};
    native_adreno_import_stage=13;
    IOReturn status=NativeAdrenoQueryCpu4K(&cpu);if(status!=kIOReturnSuccess)return status;
    const uint64_t limit=UINT64_C(1)<<bits;
    imported_=importRange(address,bytes,kIODirectionInOut,task);
    native_adreno_import_stage=14;
    if(!imported_)return kIOReturnNoMemory;
    native_adreno_import_stage=15;
    status=imported_->prepare();
    if(status==kNativeAdrenoProtectionFailure) {
        /* Read-only memory of the owner (a mapped file, constant data): cannot be pinned for writing. Pin it for reading only; the GPU then maps it
         * read-only. Metal's no-copy buffers over such memory are only ever read by shaders. */
        imported_->release();imported_=nullptr;
        imported_=importRange(address,bytes,kIODirectionOut,task);
        if(!imported_)return kIOReturnNoMemory;
        status=imported_->prepare();
        if(status==kIOReturnSuccess)read_only_=true;
    }
    if(status!=kIOReturnSuccess) {imported_->release();imported_=nullptr;return status;}
    prepared_=true;bytes_=bytes;
    status=kIOReturnUnsupported;
    native_adreno_import_stage=16;
    if(imported_->getLength()!=bytes)goto failed;
    native_adreno_import_stage=17;
    span_capacity_=bytes/4096;
    spans_=IONewData(NativeAdrenoPhysicalSpan,span_capacity_);
    if(!spans_) {status=kIOReturnNoMemory;goto failed;}
    for(size_t offset=0;offset<bytes;offset+=4096) {
        IOByteCount length=0;
        addr64_t physical=imported_->getPhysicalSegment(offset,&length,kIOMemoryMapperNone);
        if(!physical || (physical&4095) || length<4096 || physical>=limit || 4096>limit-physical)
            {native_adreno_import_stage=18;native_adreno_import_fail_pa=physical;native_adreno_import_fail_offset=offset;
             status=kIOReturnUnsupported;goto failed;}
        if(span_count_ && physical==spans_[span_count_-1].physical+spans_[span_count_-1].bytes)
            spans_[span_count_-1].bytes+=4096;
        else spans_[span_count_++]={offset,physical,4096};
    }
    native_adreno_import_stage=19;
    native_adreno_pool_stats[7]=native_adreno_pool_stats[7]+(uint32_t)span_count_;
    __atomic_fetch_add(&liveImports,1u,__ATOMIC_RELAXED);live_import_=true;
    return kIOReturnSuccess;
failed:
    (void)release();return status;
}
IOReturn NativeAdrenoMemory::importDevice(IOMemoryDescriptor *scanout,uint64_t offset,size_t bytes)
{
    if(descriptor_ || imported_ || spans_ || device_ || pooled_ || quarantined_)return kIOReturnBusy;
    if(!scanout || (offset&4095) || !bytes || (bytes&4095) || offset>UINT64_MAX-bytes || bytes>256u*1024u*1024u ||
        offset+bytes>(uint64_t)scanout->getLength())return kIOReturnBadArgument;
    span_capacity_=bytes/4096;
    spans_=IONewData(NativeAdrenoPhysicalSpan,span_capacity_);
    if(!spans_) {span_capacity_=0;return kIOReturnNoMemory;}
    for(size_t at=0;at<bytes;at+=4096) {
        IOByteCount length=0;
        const addr64_t physical=scanout->getPhysicalSegment(offset+at,&length,kIOMemoryMapperNone);
        if(!physical || (physical&4095) || length<4096 || physical>UINT64_MAX-4096) {
            IODeleteData(spans_,NativeAdrenoPhysicalSpan,span_capacity_);
            spans_=nullptr;span_count_=span_capacity_=0;
            return kIOReturnUnsupported;
        }
        if(span_count_ && physical==spans_[span_count_-1].physical+spans_[span_count_-1].bytes)spans_[span_count_-1].bytes+=4096;
        else spans_[span_count_++]={at,physical,4096};
    }
    /* Device memory: no wiring, no kernel mapping, no cache maintenance; the GPU writes it non-cacheable. */
    device_=true;prepared_=true;bytes_=bytes;mapping_=nullptr;read_only_=false;
    __atomic_fetch_add(&liveImports,1u,__ATOMIC_RELAXED);live_import_=true;
    return kIOReturnSuccess;
}
IOReturn NativeAdrenoMemory::makeWriteCombined()
{
    if(!(descriptor_ || pooled_) || imported_ || !prepared_ || quarantined_ || device_references_ || write_combined_ || !mapping_ || !span_count_)
        return kIOReturnNotReady;
    if(pooled_ && pool.write_combined) {write_combined_=true;return kIOReturnSuccess;}
    IOReturn status=NativeAdrenoMaintainOwnedPages(mapping_,backingBytes(),NativeAdrenoCleanInvalidate);
    if(status)return status;
    status=NativeAdrenoSetPagesCacheMode(cpu_spans_?cpu_spans_:spans_,cpu_spans_?cpu_span_count_:span_count_,true);
    if(status)return status;
    write_combined_=true;return kIOReturnSuccess;
}
IOReturn NativeAdrenoMemory::release()
{
    native_adreno_trace_stage=30;
    if(device_references_ || quarantined_)return kIOReturnBusy;
    if(write_combined_ && pooled_ && pool.write_combined)write_combined_=false;   /* the pool's pages keep the attribute */
    if(write_combined_) {
        /* The pages go back to the VM cacheable, as they came. */
        const IOReturn status=NativeAdrenoSetPagesCacheMode(cpu_spans_?cpu_spans_:spans_,cpu_spans_?cpu_span_count_:span_count_,false);
        if(status) {quarantined_=true;return status;}
        write_combined_=false;
    }
    if(imported_) {
        if(prepared_) {
            IOReturn status=imported_->complete();
            if(status!=kIOReturnSuccess) {quarantined_=true;return status;}
            prepared_=false;
        }
        imported_->release();imported_=nullptr;
    }
    /* The presenter's descriptor of a device import was never retained or wired: only the spans go. */
    if(device_) {device_=false;prepared_=false;}
    if(live_import_) {live_import_=false;__atomic_fetch_sub(&liveImports,1u,__ATOMIC_RELAXED);}
    if(descriptor_) {
        if(prepared_) {
            native_adreno_trace_stage=31;
            IOReturn status=descriptor_->complete();
            native_adreno_trace_stage=32;
            if(status!=kIOReturnSuccess) {quarantined_=true;return status;}
            prepared_=false;
        }
        native_adreno_trace_stage=33;
        descriptor_->release();descriptor_=nullptr;
        native_adreno_trace_stage=34;
    }
    if(pooled_) {poolGive(pool_offset_,backingBytes());pooled_=false;prepared_=false;pool_offset_=0;unzeroed_=false;}
    if(cpu_spans_)IODeleteData(cpu_spans_,NativeAdrenoPhysicalSpan,cpu_span_capacity_);
    cpu_spans_=nullptr;cpu_span_count_=cpu_span_capacity_=backing_bytes_=0;
    if(spans_)IODeleteData(spans_,NativeAdrenoPhysicalSpan,span_capacity_);
    mapping_=nullptr;spans_=nullptr;bytes_=span_count_=span_capacity_=0;read_only_=false;
    return kIOReturnSuccess;
}
IOReturn NativeAdrenoMemory::holdForDevice()
{
    if(!backed() || !prepared_ || !span_count_ || quarantined_ || unzeroed_)return kIOReturnNotReady;
    if(device_references_==UINT32_MAX)return kIOReturnNoResources;
    ++device_references_;return kIOReturnSuccess;
}
IOReturn NativeAdrenoMemory::retireAfterQuiescence()
{
    if(!device_references_)return kIOReturnBadArgument;
    if(quarantined_)return kIOReturnNotReady;
    --device_references_;return kIOReturnSuccess;
}
IOReturn NativeAdrenoMemory::publishForDevice(size_t offset,size_t bytes,bool writes,bool include_write_combined)
{
    if(!backed() || !prepared_ || quarantined_)return kIOReturnNotReady;
    if(!bytes || ((offset|bytes)&4095) || offset>bytes_ || bytes>bytes_-offset)return kIOReturnBadArgument;
    if(device_)return kIOReturnSuccess;   /* device memory (the scanout): no CPU cache holds it */
    if(imported_)return maintainImported(offset,bytes,writes?NativeAdrenoCleanInvalidate:NativeAdrenoClean);
    if(write_combined_)   /* no CPU mapping should cache these pages; if one does, reach its lines through the physical pages */
        return include_write_combined?maintainImported(offset,bytes,writes?NativeAdrenoCleanInvalidate:NativeAdrenoClean):kIOReturnSuccess;
    return NativeAdrenoMaintainOwnedPages(static_cast<unsigned char *>(mapping_)+offset,bytes,
        writes?NativeAdrenoCleanInvalidate:NativeAdrenoClean);
}
IOReturn NativeAdrenoMemory::acquireDeviceWrites(size_t offset,size_t bytes)
{
    if(!backed() || !prepared_ || quarantined_)return kIOReturnNotReady;
    if(!bytes || ((offset|bytes)&4095) || offset>bytes_ || bytes>bytes_-offset)return kIOReturnBadArgument;
    if(device_)return kIOReturnSuccess;
    /* Imported pages may hold the owner's unrelated dirty lines next to the GPU's writes: clean as well as invalidate. */
    if(imported_)return maintainImported(offset,bytes,NativeAdrenoCleanInvalidate);
    if(write_combined_)return kIOReturnSuccess;
    return NativeAdrenoMaintainOwnedPages(static_cast<unsigned char *>(mapping_)+offset,bytes,NativeAdrenoInvalidate);
}
/* Imported pages have no kernel mapping here (and write-combined ones only a non-cacheable one); maintain each span's part of
 * [offset, offset+bytes) by physical address. */
IOReturn NativeAdrenoMemory::maintainImported(size_t offset,size_t bytes,NativeAdrenoCacheOperation op)
{
    for(size_t i=0;i<span_count_;++i) {
        const NativeAdrenoPhysicalSpan &span=spans_[i];
        const size_t begin=offset>span.offset?offset:span.offset;
        const size_t end=offset+bytes<span.offset+span.bytes?offset+bytes:span.offset+span.bytes;
        if(begin>=end)continue;
        const IOReturn status=NativeAdrenoMaintainPhysicalPages(span.physical+(begin-span.offset),end-begin,op);
        if(status)return status;
    }
    return kIOReturnSuccess;
}
