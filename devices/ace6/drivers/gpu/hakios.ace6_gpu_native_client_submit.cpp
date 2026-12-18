#define NATIVE_ADRENO_XNU16K 1
#define HAKIOS_ACE6_GPU_NATIVE_VM 1
#define HAKIOS_ACE6_GPU_NATIVE_CLIENT 1
/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoSubmit.cpp */
/* SPDX-License-Identifier: MIT */
/* Input: build-env/artifacts/native-client-command-preparation-v1/source/external-wsl/home/hakios/build/ace6-a830-native16-v8/driver/NativeAdrenoSubmit.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_SUBMIT_H
#define NATIVE_ADRENO_SUBMIT_H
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

#include <IOKit/IOLib.h>

/* CP_INDIRECT_BUFFER is opcode 0x3f with a 3-word payload: 64-bit GPU address and IB_SIZE in dwords (bits 0..19), exactly as the
 * pinned adreno_pm4.xml domain states and Linux msm_gem_submit.c converts the userspace byte size. */
enum : uint32_t {SubmitIndirectBuffer=0x3f,SubmitIbWords=3,SubmitMaxBuffers=(uint32_t)NativeAdrenoSubmitMaxBuffers,
    SubmitMaxIbBytes=0xfffffu*4u};
static_assert(NativeAdrenoSubmitJobs==NativeAdrenoSubmitRanges+NativeAdrenoSubmitSharedJobs && NativeAdrenoSubmitRanges<=32,
              "one reserved job slot per client range, the rest shared");

namespace {
/* Ring fences are 32-bit sequence numbers: a is at or after b. */
bool atOrAfter(uint32_t a,uint32_t b) {return a-b<0x80000000u;}
}

IOReturn NativeAdrenoSubmit::poison()
{
    poisoned_=true;return kIOReturnIOError;
}
uint32_t NativeAdrenoSubmit::completedValue() const
{
    /* memptrs + 4, the BR fence the CACHE_CLEAN timestamp writes (ARCHITECTURE 4.13.1): Normal-NC on both sides, so an acquire load
     * is the whole read; it orders this CPU's later accesses after the fence it saw. */
    const volatile uint32_t *memptrs=ring_?ring_->memptrs():nullptr;
    return memptrs?__atomic_load_n(const_cast<const uint32_t *>(&memptrs[1]),__ATOMIC_ACQUIRE):0;
}
NativeAdrenoRingFence NativeAdrenoSubmit::state(uint32_t fence,uint32_t *observed) const
{
    const uint32_t value=completedValue();
    if(observed)*observed=value;
    if(!ring_ || !fence || !atOrAfter(ring_->lastSubmitted(),fence))return NativeAdrenoRingFenceArgument;
    return atOrAfter(value,fence)?NativeAdrenoRingFenceComplete:NativeAdrenoRingFenceTimeout;
}
NativeAdrenoSubmit::Job *NativeAdrenoSubmit::findLocked(uint32_t fence)
{
    if(fence)for(auto &job:jobs_)if(job.active && job.fence==fence)return &job;
    return nullptr;
}
NativeAdrenoSubmit::Job *NativeAdrenoSubmit::slotLocked(uint32_t range)
{
    if(!jobs_[range].active)return &jobs_[range];
    /* Admission control (ARCHITECTURE 4.17, 5.4): only the render server's range takes the shared slots. */
    if(range)return nullptr;
    for(uint32_t i=NativeAdrenoSubmitRanges;i<NativeAdrenoSubmitJobs;++i)if(!jobs_[i].active)return &jobs_[i];
    return nullptr;
}
bool NativeAdrenoSubmit::rangeOutstandingLocked(uint32_t first,uint32_t count) const
{
    for(const auto &job:jobs_)if(job.active && job.queue-first<count)return true;
    return false;
}
size_t NativeAdrenoSubmit::outstandingLocked() const
{
    size_t count=0;for(const auto &job:jobs_)if(job.active)++count;return count;
}
void NativeAdrenoSubmit::dropReferences(const uint64_t *handles,size_t count)
{
    while(count) {vm_->retireJobAfterCompletion(handles[--count]);++stats_.references_retired;}
}
IOReturn NativeAdrenoSubmit::releaseLocked(Job &job)
{
    IOReturn status=kIOReturnSuccess;
    for(uint32_t i=0;i<job.count;++i) {
        const IOReturn retired=vm_->retireJobAfterCompletion(job.handles[i]);
        if(retired)status=retired;else ++stats_.references_retired;
    }
    if(status)return poison();
    job.active=false;job.count=0;job.fence=0;job.queue=0;
    return kIOReturnSuccess;
}
IOReturn NativeAdrenoSubmit::retireCompletedLocked()
{
    /* One read of the fence decides every job: the ring completes in order. */
    const uint32_t observed=completedValue();
    for(auto &job:jobs_) {
        if(!job.active || !job.fence || !atOrAfter(observed,job.fence))continue;
        const IOReturn status=releaseLocked(job);
        if(status)return status;
        ++stats_.completed;
    }
    return kIOReturnSuccess;
}
IOReturn NativeAdrenoSubmit::attach(NativeAdrenoVm *vm,NativeAdrenoRing *ring)
{
    NativeAdrenoSubmitGuard guard(this,NativeAdrenoSubmitLockRing);
    if(attached_ || poisoned_ || vm_ || ring_)return kIOReturnBusy;
    if(!vm || !ring || vm->poisoned() || ring->poisoned())return kIOReturnBadArgument;
    vm_=vm;ring_=ring;attached_=true;stats_={};
    for(auto &job:jobs_) {job.active=false;job.count=0;job.fence=0;job.queue=0;}
    for(auto &entry:history_)entry=0;
    return kIOReturnSuccess;
}
IOReturn NativeAdrenoSubmit::detach()
{
    NativeAdrenoSubmitGuard guard(this,NativeAdrenoSubmitLockRing);
    if(poisoned_ || outstandingLocked())return kIOReturnBusy;
    if(!attached_)return kIOReturnNotReady;
    attached_=false;vm_=nullptr;ring_=nullptr;return kIOReturnSuccess;
}
IOReturn NativeAdrenoSubmit::attachLocks(const NativeAdrenoSubmitLocks *locks)
{
    /* No lock is held here: the hooks change only while nothing can be using them (no job outstanding, before publication). */
    if(outstandingLocked())return kIOReturnBusy;
    if(locks && (!locks->lock || !locks->unlock))return kIOReturnBadArgument;
    locks_=locks?*locks:NativeAdrenoSubmitLocks{};
    return kIOReturnSuccess;
}
bool NativeAdrenoSubmit::queueOutstanding(uint32_t queue) const
{
    return rangeOutstanding(queue,1);
}
bool NativeAdrenoSubmit::rangeOutstanding(uint32_t first,uint32_t count) const
{
    NativeAdrenoSubmitGuard guard(this,NativeAdrenoSubmitLockRing);
    return rangeOutstandingLocked(first,count);
}
size_t NativeAdrenoSubmit::outstanding() const
{
    NativeAdrenoSubmitGuard guard(this,NativeAdrenoSubmitLockRing);
    return outstandingLocked();
}
IOReturn NativeAdrenoSubmit::submit(const NativeAdrenoSubmitBuffer *buffers,size_t count,uint32_t queue,uint32_t *fence,
    uint32_t *retry_fence,uint32_t context,uint32_t source)
{
    if(!fence)return kIOReturnBadArgument;
    *fence=0;
    if(retry_fence)*retry_fence=0;
    if(!buffers || !count || count>SubmitMaxBuffers)return kIOReturnBadArgument;
    const uint32_t range=queue/NativeAdrenoSubmitRangeQueues;
    if(range>=NativeAdrenoSubmitRanges)return kIOReturnBadArgument;
    NativeAdrenoSubmitGuard ring_lock(this,NativeAdrenoSubmitLockRing);
    if(!attached_ || poisoned_)return kIOReturnNotReady;
    if(halted_) {
        /* A recovery holds the ring: a caller with work in flight waits for its fence (the recovery completes it), any other sleeps. */
        if(rangeOutstandingLocked(range*NativeAdrenoSubmitRangeQueues,NativeAdrenoSubmitRangeQueues)) {++stats_.busy;return kIOReturnBusy;}
        ++stats_.retries;
        return NativeAdrenoSubmitRetry;
    }
    /* Every buffer is validated against the live VM before any reference: the IB check is the one thing the submit path keeps. */
    uint64_t *handles=scratch_handles_;size_t handle_count=0;
    uint32_t *words=scratch_words_;size_t word_count=0;
    static_assert(sizeof(scratch_words_)/sizeof(scratch_words_[0])>=SubmitMaxBuffers*(1+SubmitIbWords),"ring words");
    for(size_t i=0;i<count;++i) {
        const NativeAdrenoSubmitBuffer &buffer=buffers[i];
        if(!buffer.handle || !buffer.bytes || (buffer.bytes&3) || buffer.bytes>SubmitMaxIbBytes)return kIOReturnBadArgument;
        uint64_t iova=0;size_t bytes=0;unsigned permissions=0;
        const IOReturn status=vm_->describe(buffer.handle,&iova,&bytes,&permissions);
        if(status)return status;
        if(!(permissions&ArmSmmu4KRead) || buffer.iova<iova || buffer.iova-iova>bytes || buffer.bytes>bytes-(buffer.iova-iova))
            return kIOReturnBadArgument;
        uint32_t header=0;
        if(AdrenoPM4Type7(SubmitIndirectBuffer,SubmitIbWords,&header)!=AdrenoPM4Success)return poison();
        words[word_count++]=header;
        words[word_count++]=(uint32_t)buffer.iova;
        words[word_count++]=(uint32_t)(buffer.iova>>32);
        words[word_count++]=(uint32_t)(buffer.bytes/4);
        bool known=false;
        for(size_t j=0;j<handle_count;++j)if(handles[j]==buffer.handle) {known=true;break;}
        if(!known)handles[handle_count++]=buffer.handle;
    }
    /* A job slot: the range's own one, or (range 0) a shared one. Completed jobs are retired here only when that finds none: the
     * fence interrupt's retire_call keeps the slots clean, the submit path does not walk the jobs (ARCHITECTURE 5.4). */
    Job *job=slotLocked(range);
    if(!job) {
        ++stats_.sweeps;
        const IOReturn swept=retireCompletedLocked();
        if(swept)return swept;
        job=slotLocked(range);
    }
    if(!job) {
        /* The range's reserved slot holds the range's own job: the caller has work in flight and waits for its oldest fence. */
        ++stats_.busy;
        return kIOReturnBusy;
    }
    for(size_t i=0;i<handle_count;++i) {
        const IOReturn status=vm_->holdJob(handles[i]);
        if(status) {
            dropReferences(handles,i);
            return status;
        }
        ++stats_.references_held;
    }
    /* GPU-read-only imports that are not mapped coherent (the maintained list; empty from coherence level 1, ARCHITECTURE 4.14.1). */
    IOReturn status=vm_->cleanForSubmission();
    if(status) {
        dropReferences(handles,handle_count);
        return status;
    }
    if(context)ring_->useContext(context);
    uint32_t value=0;
    status=ring_->submitFramed(words,word_count,&value,source);
    if(status==kIOReturnBusy) {
        /* No room in the ring now. Room comes back as the CP consumes: the oldest outstanding submission's fence is the event. */
        dropReferences(handles,handle_count);
        if(rangeOutstandingLocked(range*NativeAdrenoSubmitRangeQueues,NativeAdrenoSubmitRangeQueues)) {++stats_.busy;return kIOReturnBusy;}
        /* The ring completes in order: the next fence to complete is the one after the CP's completed fence. */
        const uint32_t done=completedValue(),newest=ring_->lastSubmitted();
        if(retry_fence)*retry_fence=atOrAfter(done,newest)?newest:done+1;
        ++stats_.retries;
        return NativeAdrenoSubmitRetry;
    }
    if(status) {
        /* A poisoned ring may already have consumed the WPTR write, so the referenced buffers cannot be retired here: the job is
         * kept (with no fence) until recover() after a GPU reset. */
        if(ring_->poisoned()) {
            job->fence=0;job->queue=queue;job->count=(uint32_t)handle_count;job->active=true;
            for(size_t i=0;i<handle_count;++i)job->handles[i]=handles[i];
            ++stats_.poisoned_jobs;
            return poison();
        }
        /* kIOReturnNoResources: not even the drained ring takes it (only a larger submission than this object builds). */
        dropReferences(handles,handle_count);
        return status;
    }
    job->fence=value;job->queue=queue;job->count=(uint32_t)handle_count;job->active=true;
    /* Whose job this fence is, for a page fault's attribution (rangesInFlight): kept after the job retires. */
    history_[value%NativeAdrenoSubmitHistory]=uint64_t(value)|uint64_t(range)<<32|uint64_t(1)<<63;
    for(size_t i=0;i<handle_count;++i) {
        job->handles[i]=handles[i];
        /* The fence of the buffer's last use, for the VM's idle check before an unmap (the job's reference covers it until then). */
        (void)vm_->noteUse(handles[i],value);
    }
    ++stats_.submissions;
    const size_t now_outstanding=outstandingLocked();
    if(now_outstanding>stats_.peak_jobs)stats_.peak_jobs=now_outstanding;
    *fence=value;
    return kIOReturnSuccess;
}
IOReturn NativeAdrenoSubmit::wait(uint32_t fence,const NativeAdrenoRingClock *clock,uint32_t timeout_us)
{
    const uint64_t began=clock && clock->now_us?clock->now_us(clock->cookie):0;
    for(;;) {
        {
            NativeAdrenoSubmitGuard guard(this,NativeAdrenoSubmitLockRing);
            if(!attached_ || poisoned_)return kIOReturnNotReady;
            const NativeAdrenoRingFence result=state(fence,nullptr);
            if(result==NativeAdrenoRingFenceArgument)return kIOReturnBadArgument;
            if(result==NativeAdrenoRingFenceComplete) {
                if(Job *job=findLocked(fence)) {
                    const IOReturn status=releaseLocked(*job);
                    if(status)return status;
                    ++stats_.completed;
                }
                return kIOReturnSuccess;
            }
            if(!timeout_us || !clock || !clock->now_us || clock->now_us(clock->cookie)-began>=timeout_us) {
                ++stats_.timeouts;
                return kIOReturnTimeout;
            }
        }
        /* The pause is the clock's (until the next GPU interrupt or a short sleep), with no lock held. */
        if(!clock->idle || clock->idle(clock->cookie)) {
            NativeAdrenoSubmitGuard guard(this,NativeAdrenoSubmitLockRing);
            ++stats_.timeouts;
            return kIOReturnTimeout;
        }
    }
}
IOReturn NativeAdrenoSubmit::waitRange(uint32_t first,uint32_t count,const NativeAdrenoRingClock *clock,uint32_t timeout_us)
{
    const uint64_t began=clock && clock->now_us?clock->now_us(clock->cookie):0;
    for(;;) {
        {
            NativeAdrenoSubmitGuard guard(this,NativeAdrenoSubmitLockRing);
            if(!attached_ || poisoned_)return kIOReturnNotReady;
            const IOReturn swept=retireCompletedLocked();
            if(swept)return swept;
            if(!rangeOutstandingLocked(first,count))return kIOReturnSuccess;
            if(!clock || !clock->now_us || clock->now_us(clock->cookie)-began>=timeout_us) {
                ++stats_.timeouts;
                return kIOReturnTimeout;
            }
        }
        if(!clock->idle || clock->idle(clock->cookie)) {
            NativeAdrenoSubmitGuard guard(this,NativeAdrenoSubmitLockRing);
            ++stats_.timeouts;
            return kIOReturnTimeout;
        }
    }
}
IOReturn NativeAdrenoSubmit::waitAll(const NativeAdrenoRingClock *clock,uint32_t timeout_us)
{
    return waitRange(0,UINT32_MAX,clock,timeout_us);
}
IOReturn NativeAdrenoSubmit::retireCompleted()
{
    NativeAdrenoSubmitGuard guard(this,NativeAdrenoSubmitLockRing);
    if(!attached_ || poisoned_)return kIOReturnNotReady;
    return retireCompletedLocked();
}
bool NativeAdrenoSubmit::issued(uint64_t fence) const
{
    return attached_ && ring_ && fence && fence<=UINT32_MAX && atOrAfter(ring_->lastSubmitted(),(uint32_t)fence);
}
bool NativeAdrenoSubmit::completed(uint32_t fence) const
{
    return attached_ && state(fence,nullptr)==NativeAdrenoRingFenceComplete;
}
uint32_t NativeAdrenoSubmit::lastSubmitted() const
{
    return attached_ && ring_?ring_->lastSubmitted():0;
}
IOReturn NativeAdrenoSubmit::rangesInFlight(uint32_t completed,uint32_t issued,uint32_t *ranges) const
{
    if(!ranges)return kIOReturnBadArgument;
    *ranges=0;
    NativeAdrenoSubmitGuard guard(this,NativeAdrenoSubmitLockRing);
    if(!attached_)return kIOReturnNotReady;
    const uint32_t count=issued-completed;
    if(count>NativeAdrenoSubmitHistory)return kIOReturnUnsupported;   /* also a completed fence past the issued one */
    uint32_t mask=0;
    for(uint32_t i=1;i<=count;++i) {
        const uint32_t fence=completed+i;
        const uint64_t entry=history_[fence%NativeAdrenoSubmitHistory];
        if(!(entry>>63) || uint32_t(entry)!=fence)return kIOReturnUnsupported;
        mask|=1u<<((entry>>32)&(NativeAdrenoSubmitRanges-1));
    }
    *ranges=mask;
    return kIOReturnSuccess;
}
IOReturn NativeAdrenoSubmit::halt(uint32_t *ranges_in_flight,uint32_t *oldest_range)
{
    if(ranges_in_flight)*ranges_in_flight=0;
    if(oldest_range)*oldest_range=UINT32_MAX;
    NativeAdrenoSubmitGuard guard(this,NativeAdrenoSubmitLockRing);
    if(!attached_)return kIOReturnNotReady;
    __atomic_store_n(&halted_,true,__ATOMIC_RELEASE);
    /* Jobs the CP already passed are not lost: retire them first (a poisoned object has nothing to retire safely). */
    if(!poisoned_)(void)retireCompletedLocked();
    uint32_t ranges=0,oldest=UINT32_MAX,distance=UINT32_MAX;
    const uint32_t done=completedValue();
    for(const auto &job:jobs_) {
        if(!job.active)continue;
        ranges|=1u<<(job.queue/NativeAdrenoSubmitRangeQueues);
        /* Fences are sequence numbers: the job the CP stands in is the one nearest after the completed fence. A job the CP already
         * passed (a poisoned object retires nothing) and a poisoned commit's job (fence 0, never issued) are not in flight on the CP:
         * never chosen, and with no other job there is no culprit. */
        if(!job.fence || atOrAfter(done,job.fence))continue;
        const uint32_t ahead=job.fence-done;
        if(ahead<distance) {distance=ahead;oldest=job.queue/NativeAdrenoSubmitRangeQueues;}
    }
    if(ranges_in_flight)*ranges_in_flight=ranges;
    if(oldest_range)*oldest_range=oldest;
    return kIOReturnSuccess;
}
void NativeAdrenoSubmit::resume()
{
    NativeAdrenoSubmitGuard guard(this,NativeAdrenoSubmitLockRing);
    __atomic_store_n(&halted_,false,__ATOMIC_RELEASE);
}
IOReturn NativeAdrenoSubmit::recover(uint32_t *abandoned_ranges)
{
    if(abandoned_ranges)*abandoned_ranges=0;
    NativeAdrenoSubmitGuard guard(this,NativeAdrenoSubmitLockRing);
    if(!attached_)return kIOReturnNotReady;
    uint32_t ranges=0;
    IOReturn result=kIOReturnSuccess;
    for(auto &job:jobs_) {
        if(!job.active)continue;
        ranges|=1u<<(job.queue/NativeAdrenoSubmitRangeQueues);
        const IOReturn status=releaseLocked(job);
        if(status && !result)result=status;
        if(!status)++stats_.abandoned;
    }
    if(abandoned_ranges)*abandoned_ranges=ranges;
    if(result)return poison();
    poisoned_=false;
    return kIOReturnSuccess;
}
