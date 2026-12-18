#define NATIVE_ADRENO_XNU16K 1
#define HAKIOS_ACE6_GPU_NATIVE_VM 1
#define HAKIOS_ACE6_GPU_NATIVE_CLIENT 1
/* Input: references/UniXNU-A830-kitset/kits/ArmSmmu4K/ArmSmmu4KProgram.c */
/* SPDX-License-Identifier: MIT */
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

#define FSR_FAULT UINT32_C(0xc00001fe)
static int read_image(const ArmSmmu4KIo *io,size_t gr1,size_t cb,unsigned bank,
    ArmSmmu4KContextImage *v)
{
    v->reserved_zero=0;
    return io->read32(io->cookie,gr1+bank*4,&v->cbar) ||
        io->read32(io->cookie,gr1+0x800+bank*4,&v->cba2r) ||
        io->read32(io->cookie,cb+0x30,&v->tcr) ||
        io->read32(io->cookie,cb+0x10,&v->tcr2) ||
        io->read64(io->cookie,cb+0x20,&v->ttbr0) ||
        io->read64(io->cookie,cb+0x28,&v->ttbr1) ||
        io->read32(io->cookie,cb+0x38,&v->mair0) ||
        io->read32(io->cookie,cb+0x3c,&v->mair1) ||
        io->read32(io->cookie,cb,&v->sctlr);
}
static int write32(const ArmSmmu4KIo *io,size_t at,uint32_t value,ArmSmmu4KProgramResult *r)
{
    ++r->writes;return io->write32(io->cookie,at,value);
}
static int write64(const ArmSmmu4KIo *io,size_t at,uint64_t value,ArmSmmu4KProgramResult *r)
{
    ++r->writes;return io->write64(io->cookie,at,value);
}
/* TLBIASID (+0x610, value = ASID) or, with all set, TLBIALL (+0x618, value ignored), then TLBSYNC/TLBSTATUS. */
static ArmSmmu4KStatus sync_tlb(const ArmSmmu4KIo *io,size_t cb,unsigned asid,unsigned all,
    unsigned budget,ArmSmmu4KProgramResult *r)
{
    r->tlb_synchronized=0;
    if(io->barrier(io->cookie) || write32(io,cb+(all?0x618:0x610),all?0:asid,r) ||
        write32(io,cb+0x7f0,UINT32_MAX,r) || io->barrier(io->cookie))return ArmSmmu4KIoError;
    for(unsigned i=0;i<budget;++i) {
        uint32_t status;++r->poll_reads;
        if(io->read32(io->cookie,cb+0x7f4,&status))return ArmSmmu4KIoError;
        if(!(status&1)) {
            /* Order the completed device observation before callers recycle
             * normal-memory tables or publish subsequent context work. */
            if(io->barrier(io->cookie))return ArmSmmu4KIoError;
            r->tlb_synchronized=1;return ArmSmmu4KSuccess;
        }
    }
    return ArmSmmu4KTimeout;
}
static ArmSmmu4KStatus sync_asid(const ArmSmmu4KIo *io,size_t cb,unsigned asid,
    unsigned budget,ArmSmmu4KProgramResult *r)
{
    return sync_tlb(io,cb,asid,0,budget,r);
}
static ArmSmmu4KStatus disable_sync(const ArmSmmu4KIo *io,size_t cb,unsigned asid,
    unsigned budget,ArmSmmu4KProgramResult *r)
{
    r->must_retain_tables=1;r->disabled_verified=0;
    uint32_t value;
    if(write32(io,cb,0,r) || io->barrier(io->cookie) || io->read32(io->cookie,cb,&value))return ArmSmmu4KIoError;
    if(value)return ArmSmmu4KStateMismatch;
    r->disabled_verified=1;r->enabled=0;
    ArmSmmu4KStatus status=sync_asid(io,cb,asid,budget,r);
    if(status==ArmSmmu4KSuccess)r->must_retain_tables=0;
    return status;
}
static ArmSmmu4KStatus prepare(const ArmSmmu4KIo *io,unsigned bank,
    const ArmSmmu4KContextConfig *config,unsigned budget,ArmSmmu4KProgramResult *r,
    ArmSmmu4KContextConfig *actual,ArmSmmu4KContextImage *image,size_t *gr1)
{
    if(!r)return ArmSmmu4KArgument;
    *r=(ArmSmmu4KProgramResult){0};
    r->must_retain_tables=1;
    if(!io || !config || !io->read32 || !io->read64 || !io->write32 || !io->write64 ||
        !io->barrier || io->register_bytes<0x2c || !budget || budget>1048576 || bank>255)return ArmSmmu4KArgument;
    r->phase=1;
    if(io->read32(io->cookie,0x20,&r->id0) || io->read32(io->cookie,0x24,&r->id1) ||
        io->read32(io->cookie,0x28,&r->id2))return ArmSmmu4KIoError;
    unsigned shift=(r->id1>>31)?16:12;
    size_t pages=(size_t)1<<(((r->id1>>28)&7)+1);
    size_t stride=(size_t)1<<shift;
    unsigned banks=r->id1&255,s2=(r->id1>>16)&255;
    if(!banks || banks>pages || s2>banks || bank<s2 || bank>=banks ||
        io->register_bytes<2*pages*stride)return ArmSmmu4KUnsupported;
    *gr1=stride;r->context_offset=(pages+bank)*stride;
    if(r->context_offset>io->register_bytes || io->register_bytes-r->context_offset<0x7f8 ||
        *gr1+0x804+bank*4>io->register_bytes)return ArmSmmu4KBadRange;
    *actual=*config;actual->id0=r->id0;actual->id2=r->id2;
    return ArmSmmu4KEncodeContext(actual,image);
}
ArmSmmu4KStatus ArmSmmu4KProgramDisabledContext(const ArmSmmu4KIo *io,unsigned bank,
    const ArmSmmu4KContextConfig *config,unsigned budget,ArmSmmu4KProgramResult *r)
{
    ArmSmmu4KContextConfig actual;ArmSmmu4KContextImage image;size_t gr1;
    ArmSmmu4KStatus status=prepare(io,bank,config,budget,r,&actual,&image,&gr1);
    if(status!=ArmSmmu4KSuccess)return status;
    size_t cb=(size_t)r->context_offset;uint32_t sctlr;
    if(io->read32(io->cookie,cb,&sctlr))return ArmSmmu4KIoError;
    if(sctlr&1){r->enabled=1;return ArmSmmu4KBusy;}
    r->must_retain_tables=1;r->phase=2;
    /* A disabled owned bank only. TCR2/TCR precede all TTBR accesses. */
    if(write32(io,cb,0,r) || io->barrier(io->cookie) ||
        write32(io,gr1+0x800+bank*4,image.cba2r,r) || write32(io,gr1+bank*4,image.cbar,r) ||
        write32(io,cb+0x10,image.tcr2,r) || write32(io,cb+0x30,image.tcr,r) ||
        write64(io,cb+0x20,image.ttbr0,r) || write64(io,cb+0x28,image.ttbr1,r) ||
        write32(io,cb+0x38,image.mair0,r) || write32(io,cb+0x3c,image.mair1,r) ||
        write32(io,cb+0x58,UINT32_MAX,r)) {status=ArmSmmu4KIoError;goto failed;}
    status=sync_asid(io,cb,actual.asid,budget,r);if(status!=ArmSmmu4KSuccess)goto failed;
    r->phase=3;
    if(read_image(io,gr1,cb,bank,&r->readback)) {status=ArmSmmu4KIoError;goto failed;}
    r->readback_valid=1;
    /* Verify configuration while M is still zero; never enable a bad granule. */
    sctlr=r->readback.sctlr;r->readback.sctlr=image.sctlr;
    status=ArmSmmu4KValidateContextReadback(&actual,&r->readback);r->readback.sctlr=sctlr;
    if(status!=ArmSmmu4KSuccess || sctlr) {status=ArmSmmu4KStateMismatch;goto failed;}
    r->readback_valid=0;
    if(io->barrier(io->cookie) || write32(io,cb,image.sctlr,r) || io->barrier(io->cookie)) {status=ArmSmmu4KIoError;goto failed;}
    r->phase=4;
    if(read_image(io,gr1,cb,bank,&r->readback)) {status=ArmSmmu4KIoError;goto failed;}
    r->readback_valid=1;r->enabled=r->readback.sctlr&1;
    if(io->read32(io->cookie,cb+0x58,&r->fault_status)) {status=ArmSmmu4KIoError;goto failed;}
    status=ArmSmmu4KValidateContextReadback(&actual,&r->readback);if(status!=ArmSmmu4KSuccess)goto failed;
    if(r->fault_status&FSR_FAULT) {status=ArmSmmu4KFault;goto failed;}
    r->phase=5;r->enabled=1;return ArmSmmu4KSuccess;
failed:
    /* Even a reported failed write may have reached hardware. On uncertainty
     * retain all tables/leases; never claim safe recycling after timeout. */
    r->readback_valid=0;(void)disable_sync(io,cb,actual.asid,budget,r);
    r->phase=6;return status;
}
ArmSmmu4KStatus ArmSmmu4KDisableOwnedContext(const ArmSmmu4KIo *io,unsigned bank,
    const ArmSmmu4KContextConfig *config,unsigned budget,ArmSmmu4KProgramResult *r)
{
    ArmSmmu4KContextConfig actual;ArmSmmu4KContextImage image;size_t gr1;
    ArmSmmu4KStatus status=prepare(io,bank,config,budget,r,&actual,&image,&gr1);
    if(status!=ArmSmmu4KSuccess)return status;
    size_t cb=(size_t)r->context_offset;r->must_retain_tables=1;
    if(read_image(io,gr1,cb,bank,&r->readback))return ArmSmmu4KIoError;
    r->readback_valid=1;uint32_t sctlr=r->readback.sctlr;
    /* An enabled bank must match the owned image (ValidateContextReadback, with its documented read-only bits); a
     * disabled one is compared with SCTLR substituted. */
    if(sctlr)status=ArmSmmu4KValidateContextReadback(&actual,&r->readback);
    else {r->readback.sctlr=image.sctlr;status=ArmSmmu4KValidateContextReadback(&actual,&r->readback);r->readback.sctlr=sctlr;}
    if(status!=ArmSmmu4KSuccess)return status; /* Another context: do not touch. */
    r->readback_valid=0;status=disable_sync(io,cb,actual.asid,budget,r);r->phase=status==ArmSmmu4KSuccess?7:6;
    return status;
}

ArmSmmu4KStatus ArmSmmu4KObserveOwnedContext(const ArmSmmu4KIo *io,unsigned bank,
    const ArmSmmu4KContextConfig *config,ArmSmmu4KProgramResult *r)
{
    ArmSmmu4KContextConfig actual;ArmSmmu4KContextImage image;size_t gr1;
    ArmSmmu4KStatus status=prepare(io,bank,config,1,r,&actual,&image,&gr1);
    if(status!=ArmSmmu4KSuccess)return status;
    if(read_image(io,gr1,(size_t)r->context_offset,bank,&r->readback))return ArmSmmu4KIoError;
    r->readback_valid=1;r->enabled=r->readback.sctlr&1;
    status=ArmSmmu4KValidateContextReadback(&actual,&r->readback);
    if(status!=ArmSmmu4KSuccess)return status;
    if(io->read32(io->cookie,(size_t)r->context_offset+0x58,&r->fault_status) || io->barrier(io->cookie))return ArmSmmu4KIoError;
    if(r->fault_status&FSR_FAULT)return ArmSmmu4KFault;
    r->phase=8;return ArmSmmu4KSuccess;
}

static ArmSmmu4KStatus synchronize(const ArmSmmu4KIo *io,unsigned bank,
    const ArmSmmu4KContextConfig *config,unsigned all,unsigned budget,ArmSmmu4KProgramResult *r)
{
    if(!r)return ArmSmmu4KArgument;
    *r=(ArmSmmu4KProgramResult){0};r->must_retain_tables=1;
    if(!budget || budget>1048576)return ArmSmmu4KArgument;
    ArmSmmu4KStatus status=ArmSmmu4KObserveOwnedContext(io,bank,config,r);
    if(status!=ArmSmmu4KSuccess)return status;
    status=sync_tlb(io,(size_t)r->context_offset,config->asid,all,budget,r);
    if(status!=ArmSmmu4KSuccess)return status;
    ArmSmmu4KProgramResult after;
    status=ArmSmmu4KObserveOwnedContext(io,bank,config,&after);
    r->readback=after.readback;r->readback_valid=after.readback_valid;
    r->fault_status=after.fault_status;r->enabled=after.enabled;
    if(status!=ArmSmmu4KSuccess)return status;
    if(r->id0!=after.id0 || r->id1!=after.id1 || r->id2!=after.id2 ||
        r->context_offset!=after.context_offset)return ArmSmmu4KStateMismatch;
    r->phase=9;return ArmSmmu4KSuccess;
}
ArmSmmu4KStatus ArmSmmu4KSyncContextTlb(const ArmSmmu4KIo *io,uint64_t context_offset,unsigned asid,unsigned all,
    unsigned budget,ArmSmmu4KProgramResult *r)
{
    if(!r)return ArmSmmu4KArgument;
    *r=(ArmSmmu4KProgramResult){0};r->must_retain_tables=1;
    if(!io || !io->write32 || !io->read32 || !io->barrier || !budget || budget>1048576 || !context_offset ||
        context_offset>io->register_bytes || io->register_bytes-context_offset<0x7f8)return ArmSmmu4KArgument;
    r->context_offset=context_offset;
    ArmSmmu4KStatus status=sync_tlb(io,(size_t)context_offset,asid,all,budget,r);
    if(status==ArmSmmu4KSuccess)r->phase=9;
    return status;
}
ArmSmmu4KStatus ArmSmmu4KSyncContextTlbPages(const ArmSmmu4KIo *io,uint64_t context_offset,unsigned asid,
    const ArmSmmu4KRange *ranges,size_t count,unsigned budget,ArmSmmu4KProgramResult *r)
{
    if(!r)return ArmSmmu4KArgument;
    *r=(ArmSmmu4KProgramResult){0};r->must_retain_tables=1;
    if(!io || !io->write32 || !io->write64 || !io->read32 || !io->barrier || !budget || budget>1048576 || !context_offset ||
        context_offset>io->register_bytes || io->register_bytes-context_offset<0x7f8 || !count || !ranges || asid>0xffff)
        return ArmSmmu4KArgument;
    size_t pages=0;
    for(size_t i=0;i<count;++i) {
        if(((ranges[i].iova|ranges[i].bytes)&4095) || !ranges[i].bytes || ranges[i].bytes/4096>ArmSmmu4KTlbPageLimit-pages)
            return ArmSmmu4KArgument;
        pages+=(size_t)(ranges[i].bytes/4096);
    }
    r->context_offset=context_offset;r->tlb_synchronized=0;
    const size_t cb=(size_t)context_offset;
    if(io->barrier(io->cookie))return ArmSmmu4KIoError;
    /* TLBIVAL (+0x620), AArch64 format: VA[55:12] in bits 43:0, the ASID in bits 63:48. Leaf entries only: the tables above the leaves
     * are fixed for the context's life. */
    for(size_t i=0;i<count;++i)for(uint64_t offset=0;offset<ranges[i].bytes;offset+=4096)
        if(write64(io,cb+0x620,(((ranges[i].iova+offset)>>12)&((UINT64_C(1)<<44)-1))|((uint64_t)asid<<48),r))return ArmSmmu4KIoError;
    if(write32(io,cb+0x7f0,UINT32_MAX,r) || io->barrier(io->cookie))return ArmSmmu4KIoError;
    for(unsigned i=0;i<budget;++i) {
        uint32_t status;++r->poll_reads;
        if(io->read32(io->cookie,cb+0x7f4,&status))return ArmSmmu4KIoError;
        if(!(status&1)) {
            if(io->barrier(io->cookie))return ArmSmmu4KIoError;
            r->tlb_synchronized=1;r->phase=9;return ArmSmmu4KSuccess;
        }
    }
    return ArmSmmu4KTimeout;
}
ArmSmmu4KStatus ArmSmmu4KSynchronizeOwnedContext(const ArmSmmu4KIo *io,unsigned bank,
    const ArmSmmu4KContextConfig *config,unsigned budget,ArmSmmu4KProgramResult *r)
{return synchronize(io,bank,config,0,budget,r);}
ArmSmmu4KStatus ArmSmmu4KInvalidateAllOwnedContext(const ArmSmmu4KIo *io,unsigned bank,
    const ArmSmmu4KContextConfig *config,unsigned budget,ArmSmmu4KProgramResult *r)
{return synchronize(io,bank,config,1,budget,r);}
