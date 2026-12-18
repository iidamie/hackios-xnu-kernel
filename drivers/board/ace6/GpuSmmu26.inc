/* SPDX-License-Identifier: MIT */
#include <vm/vm_kern.h>
#include <vm/vm_kern_xnu.h>
#include <vm/pmap.h>
#include "Sm8750Scm.inc"
#include "ScmGate.h"
#include "ArmSmmu4K.inc"
#include "ArmSmmu4KContext.inc"
#include "SmmuStreamLease.h"
#include "GmuStage.h"

/* vm/pmap.h exposes this XNU routine only to MACH_KERNEL_PRIVATE callers. */
extern void pmap_set_cache_attributes(ppnum_t, unsigned int);

enum {
	Ace6GpuSmmuBytes = 0x40000,
	Ace6GpuCm3Reset = 0x3d7e000,
	Ace6GpuGxStatus = 0x3d68024,
	Ace6GpuTcmBase = 0x3d6d000,
	Ace6GpuTcmBytes = 0x8000,
	Ace6GpuCpBase = 0x3d00000,
	Ace6GpuCpBytes = 0x40000,
};

static LCK_GRP_DECLARE(gpu_scm_group, "ace6-gpu-scm");
static LCK_MTX_DECLARE(gpu_scm_lock, &gpu_scm_group);
static Sm8750Scm gpu_scm;
static Ace6ScmGate gpu_scm_gate;
static bool gpu_scm_pas_ready;
static Ace6SmmuReadReport gpu_smmu_survey;
static Ace6SmmuContextLease gpu_context;
static Ace6SmmuStreamLease gpu_stream;
static Ace6GmuStageLease gpu_gmu_stage;

/* V92 MMIO windows. The C++ lease checks the exact register and value. */
static const struct {
	uint32_t base, bytes;
} gpu_gmu_windows[] = {
	{ 0x3d7d000, 0x12000 }, { 0x3d0f000, 0x200 }, { 0x3d50000, 0x10000 },
	{ 0x3d68024, 8 }, { 0x3d90000, 0x10000 },
};

struct gpu_smmu_access {
	vm_offset_t regs, reset, gx, tcm, cp_mmio;
	vm_offset_t gmu_map[sizeof(gpu_gmu_windows) / sizeof(gpu_gmu_windows[0])];
	Ace6SmmuBacking backing[2];
	const Ace6GmuImage *image;
	uint32_t cm3_reset, gx_gdscr;
	unsigned denied;
	int gmu_status;
	unsigned gmu_dma_quiesced;
	uint32_t cp_table_bytes, cp_data_bytes;
	bool gmu_wc, cp_wc;
};

static uint64_t
gpu_smmu_now(__unused void *cookie)
{
	uint64_t ns;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / NSEC_PER_USEC;
}

static void
gpu_scm_sleep(__unused void *cookie, uint32_t us)
{
	assert_wait_timeout((event_t)&gpu_scm, THREAD_UNINT, us, NSEC_PER_USEC);
	thread_block(THREAD_CONTINUE_NULL);
}

static void
gpu_scm_take(__unused void *cookie)
{
	lck_mtx_lock(&gpu_scm_lock);
}

static void
gpu_scm_drop(__unused void *cookie)
{
	lck_mtx_unlock(&gpu_scm_lock);
}

static int
gpu_scm_call(__unused void *cookie, uint64_t regs[8])
{
	lck_mtx_assert(&gpu_scm_lock, LCK_MTX_ASSERT_OWNED);
	if (!gpu_probe_thread(NULL) || !Ace6ScmAuthorize(&gpu_scm_gate, regs)) {
		return -1;
	}
	__asm__ volatile("dsb sy" ::: "memory");
	int status = Sm8750ScmSmcInstruction(NULL, regs);
	__asm__ volatile("dsb sy" ::: "memory");
	if (!status) {
		Ace6ScmObserve(&gpu_scm_gate, regs);
	}
	return status;
}

static int
gpu_zap_scm_call(__unused void *cookie, uint64_t regs[8])
{
	lck_mtx_assert(&gpu_scm_lock, LCK_MTX_ASSERT_OWNED);
	if (!gpu_probe_thread(NULL) || !gpu_scm_pas_ready ||
	    !Ace6ScmCanReturn(&gpu_scm_gate) || !ace6_gpu_zap_authorize(regs)) {
		return -1;
	}
	switch (regs[0]) {
	case SM8750_SCM_PAS_INIT_IMAGE:
		Ace6GpuBatchStage(Ace6GpuStageZapInitImage);
		break;
	case SM8750_SCM_PAS_MEM_SETUP:
		Ace6GpuBatchStage(Ace6GpuStageZapMemSetup);
		break;
	case SM8750_SCM_PAS_AUTH_AND_RESET:
		Ace6GpuBatchStage(Ace6GpuStageZapAuthReset);
		break;
	}
	__asm__ volatile("dsb sy" ::: "memory");
	int status = Sm8750ScmSmcInstruction(NULL, regs);
	__asm__ volatile("dsb sy" ::: "memory");
	if (!status) {
		ace6_gpu_zap_observe(regs);
	}
	return status;
}

static const Sm8750ScmOps gpu_zap_ops = {
	NULL, gpu_zap_scm_call, gpu_smmu_now, gpu_scm_sleep, gpu_scm_take, gpu_scm_drop, NULL, NULL,
};

static bool
gpu_scm_init_regs(void)
{
	uint32_t adsp = 0;
	PE_parse_boot_argn("adsp", &adsp, sizeof(adsp));
	if (adsp == 1 || !Ace6ScmBegin(&gpu_scm_gate, 1, gpu_probe_thread(NULL))) {
		hakios_say("ACE6 GPU SCM BLOCKED; isolated transport unavailable\n");
		return false;
	}
	static const Sm8750ScmOps ops = {
		NULL, gpu_scm_call, gpu_smmu_now, gpu_scm_sleep, gpu_scm_take, gpu_scm_drop, NULL, NULL,
	};
	Sm8750ScmInit(&gpu_scm, &ops);
	uint32_t queues = 0, intid = 0, available = 0;
	int pas_supported = 0;
	Sm8750SmcResult info_result = {0}, pas_result = {0}, init_result = {0};
	gpu_scm_take(NULL);
	Sm8750ScmStatus info = Sm8750ScmWaitqInfo(&gpu_scm, &queues, &intid, &info_result);
	gpu_scm_drop(NULL);
	Sm8750ScmStatus probe = Sm8750ScmProbeGpu(&gpu_scm, &available);
	Sm8750ScmStatus pas = Sm8750ScmPasIsSupported(&gpu_scm, 13, &pas_supported, &pas_result);
	Sm8750ScmStatus init = Sm8750ScmArgument;
	if (!gpu_scm_gate.pending_wait && !gpu_scm_gate.interrupted) {
		init = Sm8750ScmGpuInitRegs(&gpu_scm, 9, &init_result);
	}
	bool ambiguous = gpu_scm_gate.init_issued &&
	    (init == Sm8750ScmTimeout || init == Sm8750ScmWaitqError || init == Sm8750ScmIoError);
	bool finished = Ace6ScmFinish(&gpu_scm_gate, ambiguous);
	bool passed = finished && !init && (int32_t)init_result.x0 == 0 && !gpu_scm_gate.denied;
	gpu_scm_pas_ready = passed && pas == Sm8750ScmOk && pas_supported;
	hakios_say("ACE6 GPU SCM %s; info=%u queues=%u intid=%u query=%u available=%x pas=%u supported=%u init=%u x0=%lld calls=%u denied=%u can-return=%u\n",
	    passed ? "PASS" : "BLOCKED", info, queues, intid, probe, available, pas, pas_supported,
	    init, (long long)init_result.x0, gpu_scm_gate.calls, gpu_scm_gate.denied, finished);
	return passed;
}

static int
gpu_smmu_read(void *cookie, uint32_t off, uint32_t *value)
{
	struct gpu_smmu_access *access = cookie;
	uint32_t base = gpu_smmu_survey.global_pages << 12;
	bool tlb_status = gpu_smmu_survey.layout && (off == base + 0x7f4 || off == base + 0x27f4);
	if (!access->regs || off >= Ace6GpuSmmuBytes ||
	    !(tlb_status || Ace6SmmuReadAllowed(&gpu_smmu_survey, off))) {
		access->denied++;
		return -1;
	}
	*value = ace6_probe_load(access->regs + off);
	return 0;
}

/* Apple arm64 assembly treats a semicolon as the start of a comment. */
static inline void
gpu_mmio_store32(vm_offset_t address, uint32_t value)
{
	__asm__ volatile("dsb sy\n\tstr %w0, [%1]\n\tdsb sy"
	    :: "r"(value), "r"(address) : "memory");
}

static int
gpu_smmu_write32(void *cookie, uint32_t off, uint32_t value)
{
	struct gpu_smmu_access *access = cookie;
	if (!access->regs || off > Ace6GpuSmmuBytes - sizeof(value) ||
	    (!Ace6ContextWriteAllowed(&gpu_context, off, 4, value) &&
	    !Ace6StreamWriteAllowed(&gpu_stream, off, value))) {
		access->denied++;
		return -1;
	}
	gpu_mmio_store32(access->regs + off, value);
	return 0;
}

static int
gpu_smmu_write64(void *cookie, uint32_t off, uint64_t value)
{
	struct gpu_smmu_access *access = cookie;
	if (!access->regs || off > Ace6GpuSmmuBytes - sizeof(value) ||
	    !Ace6ContextWriteAllowed(&gpu_context, off, 8, value)) {
		access->denied++;
		return -1;
	}
	__asm__ volatile("dsb sy\n\tstr %x0, [%1]\n\tdsb sy"
	    :: "r"(value), "r"(access->regs + off) : "memory");
	return 0;
}

static vm_offset_t
gpu_smmu_alloc(uint32_t bytes, unsigned bits, uint64_t *physical)
{
	vm_offset_t address = 0;
	if (bits < 36 || bits > 48 ||
	    kmem_alloc_contig(kernel_map, &address, bytes, PAGE_MASK,
	    ((1ULL << bits) - 1) >> PAGE_SHIFT, 0, KMA_KOBJECT | KMA_ZERO | KMA_DATA,
	    VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
		return 0;
	}
	*physical = kvtophys(address);
	if (!*physical || (*physical & PAGE_MASK) || *physical > (1ULL << bits) - bytes) {
		kmem_free(kernel_map, address, bytes);
		return 0;
	}
	return address;
}

uint8_t *
ace6_gpu_zap_alloc(uint64_t *physical)
{
	if (PAGE_SIZE != 16384 || !gpu_probe_thread(NULL) || !gpu_scm_pas_ready) {
		return NULL;
	}
	vm_offset_t va = gpu_smmu_alloc(PAGE_SIZE, 36, physical);
	if (va) {
		FlushPoC_DcacheRegion(va, PAGE_SIZE);
		pmap_set_cache_attributes(atop(*physical), VM_WIMG_WCOMB);
	}
	return (uint8_t *)va;
}

void
ace6_gpu_zap_free(uint8_t *page, uint64_t physical)
{
	pmap_set_cache_attributes(atop(physical), VM_WIMG_USE_DEFAULT);
	kmem_free(kernel_map, (vm_offset_t)page, PAGE_SIZE);
}

static uint8_t
gpu_smmu_pattern(unsigned bank, unsigned offset)
{
	return (uint8_t)(0x82u + 17 * bank + offset * 13u + (offset >> 8));
}

static int
gpu_smmu_prepare(void *cookie, unsigned bank, unsigned bits, Ace6SmmuBacking *out)
{
	struct gpu_smmu_access *access = cookie;
	const Ace6GmuImage *image = bank ? access->image : NULL;
	bool cp = bank == 0 && access->cp_data_bytes;
	Ace6SmmuBacking backing = {
		.table_bytes = image ? image->table_bytes : cp ? access->cp_table_bytes : PAGE_SIZE,
		.data_bytes = image ? image->data_bytes : cp ? access->cp_data_bytes : PAGE_SIZE,
	};
	backing.tables = gpu_smmu_alloc(backing.table_bytes, bits, &backing.table_physical);
	if (!backing.tables) {
		return -1;
	}
	backing.data = gpu_smmu_alloc(backing.data_bytes, bits, &backing.data_physical);
	if (!backing.data) {
		kmem_free(kernel_map, backing.tables, backing.table_bytes);
		return -1;
	}
	uint8_t *data = (uint8_t *)backing.data;
	if (image) {
		uint32_t copied;
		if (Ace6GmuFillDdr(image, data, backing.data_bytes, &copied)) {
			kmem_free(kernel_map, backing.data, backing.data_bytes);
			kmem_free(kernel_map, backing.tables, backing.table_bytes);
			return -1;
		}
	} else if (cp) {
		if (ace6_gpu_cp_fill(data, backing.data_bytes)) {
			kmem_free(kernel_map, backing.data, backing.data_bytes);
			kmem_free(kernel_map, backing.tables, backing.table_bytes);
			return -1;
		}
	} else {
		for (unsigned i = 0; i < backing.data_bytes; i++) {
			data[i] = gpu_smmu_pattern(bank, i);
		}
	}
	access->backing[bank] = backing;
	*out = backing;
	return 0;
}

static int
gpu_smmu_publish(void *cookie, unsigned bank)
{
	struct gpu_smmu_access *access = cookie;
	const Ace6SmmuBacking *backing = &access->backing[bank];
	FlushPoC_DcacheRegion(backing->tables, backing->table_bytes);
	FlushPoC_DcacheRegion(backing->data, backing->data_bytes);
	__asm__ volatile("dsb sy" ::: "memory");
	return 0;
}

static int
gpu_smmu_release(void *cookie, unsigned bank)
{
	struct gpu_smmu_access *access = cookie;
	Ace6SmmuBacking *backing = &access->backing[bank];
	const uint8_t *data = (const uint8_t *)backing->data;
	bool wc = bank ? access->gmu_wc : access->cp_wc;
	if (!wc) {
		FlushPoC_DcacheRegion(backing->data, backing->data_bytes);
	}
	__asm__ volatile("dsb sy" ::: "memory");
	if (bank && access->image) {
		uint32_t checked;
		if (!access->gmu_dma_quiesced &&
		    Ace6GmuCheckDdr(access->image, data, backing->data_bytes, &checked)) {
			return -1;
		}
	} else if (!bank && access->cp_data_bytes) {
		if (ace6_gpu_cp_check(data, backing->data_bytes)) {
			return -1;
		}
	} else {
		for (unsigned i = 0; i < backing->data_bytes; i++) {
			if (data[i] != gpu_smmu_pattern(bank, i)) {
				return -1;
			}
		}
	}
	if (wc) {
		for (uint32_t offset = 0; offset < backing->data_bytes; offset += PAGE_SIZE) {
			pmap_set_cache_attributes(atop(backing->data_physical + offset), VM_WIMG_USE_DEFAULT);
		}
		if (bank) {
			access->gmu_wc = false;
		} else {
			access->cp_wc = false;
		}
	}
	kmem_free(kernel_map, backing->data, backing->data_bytes);
	kmem_free(kernel_map, backing->tables, backing->table_bytes);
	*backing = (Ace6SmmuBacking){0};
	return 0;
}

static int
gpu_smmu_describe(void *cookie, unsigned bank, const Ace6SmmuBacking *backing,
    ArmSmmu4KRange *ranges, unsigned capacity, unsigned *count)
{
	struct gpu_smmu_access *access = cookie;
	const Ace6GmuImage *image = bank ? access->image : NULL;
	if (!bank && access->cp_data_bytes) {
		return ace6_gpu_cp_describe(backing->data_physical, ranges, capacity, count);
	}
	if (!image) {
		*count = 1;
		ranges[0] = (ArmSmmu4KRange){ bank ? 0x4000 : 0x1000000,
		    backing->data_physical, backing->data_bytes, 11, 0, 2 };
		return 0;
	}
	if (image->regions > capacity) {
		return -1;
	}
	*count = image->regions;
	for (unsigned i = 0; i < image->regions; i++) {
		const Ace6GmuRegion *region = &image->region[i];
		ranges[i] = (ArmSmmu4KRange){ region->iova,
		    backing->data_physical + region->offset, region->bytes, region->permissions, 0, 2 };
	}
	return 0;
}

static int
gpu_master_idle(void *cookie)
{
	struct gpu_smmu_access *access = cookie;
	if (!access->reset || !access->gx) {
		return 0;
	}
	uint32_t reset = ace6_probe_load(access->reset);
	uint32_t gx = ace6_probe_load(access->gx);
	access->cm3_reset = reset;
	access->gx_gdscr = gx;
	return reset != UINT32_MAX && (reset & 1) && gx != UINT32_MAX && !(gx & 0x80000000u);
}

static int
gpu_tcm_read(void *cookie, uint32_t address, uint32_t *value)
{
	struct gpu_smmu_access *access = cookie;
	if (!access->tcm || address != gpu_gmu_stage.last_offset ||
	    address < Ace6GpuTcmBase || address >= Ace6GpuTcmBase + Ace6GpuTcmBytes) {
		access->denied++;
		return -1;
	}
	*value = ace6_probe_load(access->tcm + address - Ace6GpuTcmBase);
	return 0;
}

static int
gpu_tcm_write(void *cookie, uint32_t address, uint32_t value)
{
	struct gpu_smmu_access *access = cookie;
	if (!access->tcm || address < Ace6GpuTcmBase ||
	    address >= Ace6GpuTcmBase + Ace6GpuTcmBytes ||
	    !Ace6GmuStageWriteAllowed(&gpu_gmu_stage, address, value)) {
		access->denied++;
		return -1;
	}
	gpu_mmio_store32(access->tcm + address - Ace6GpuTcmBase, value);
	return 0;
}

static void
gpu_gmu_stage_firmware(struct gpu_smmu_access *access)
{
	access->tcm = io_map(Ace6GpuTcmBase, Ace6GpuTcmBytes, VM_WIMG_IO,
	    VM_PROT_READ | VM_PROT_WRITE, true);
	if (access->tcm) {
		const Ace6GmuStageOps tcm = { access, gpu_master_idle, gpu_tcm_read, gpu_tcm_write };
		const Ace6SmmuBacking *backing = &access->backing[1];
		access->gmu_status = Ace6GmuStageRun(&tcm, &gpu_gmu_stage, access->image,
		    (const uint8_t *)backing->data, backing->data_bytes);
	}
}

static vm_offset_t
gpu_gmu_register(const struct gpu_smmu_access *access, uint32_t address)
{
	for (unsigned i = 0; i < sizeof(access->gmu_map) / sizeof(access->gmu_map[0]); i++) {
		uint32_t offset = address - gpu_gmu_windows[i].base;
		if (access->gmu_map[i] && !(offset & 3) && offset <= gpu_gmu_windows[i].bytes - 4) {
			return access->gmu_map[i] + offset;
		}
	}
	uint32_t cp_offset = address - Ace6GpuCpBase;
	if (access->cp_mmio && !(cp_offset & 3) && cp_offset <= Ace6GpuCpBytes - 4) {
		return access->cp_mmio + cp_offset;
	}
	return 0;
}

static int
gpu_gmu_read(void *cookie, uint32_t address, uint32_t *value)
{
	const vm_offset_t reg = gpu_gmu_register(cookie, address);
	if (!reg || !gpu_probe_thread(NULL)) {
		return -1;
	}
	*value = ace6_probe_load(reg);
	return 0;
}

static int
gpu_gmu_write(void *cookie, uint32_t address, uint32_t value)
{
	const vm_offset_t reg = gpu_gmu_register(cookie, address);
	if (!reg || !gpu_probe_thread(NULL)) {
		return -1;
	}
	gpu_mmio_store32(reg, value);
	return 0;
}

static int
gpu_cp_close_mmio(void *cookie)
{
	struct gpu_smmu_access *access = cookie;
	if (!access->cp_mmio) {
		return -1;
	}
	ace6_probe_unmap(access->cp_mmio, Ace6GpuCpBytes);
	access->cp_mmio = 0;
	return 0;
}

static unsigned
gpu_cp_ready(void *cookie)
{
	const struct gpu_smmu_access *access = cookie;
	return gpu_probe_thread(NULL) && gpu_stream.routed == 7 && gpu_context.enabled == 3 &&
	       access->cp_mmio && access->cp_wc && access->backing[0].data &&
	       access->backing[0].data_bytes == access->cp_data_bytes;
}

static int
gpu_cp_smmu_route(void *cookie, uint32_t *route)
{
	const Ace6SmmuStream *lpac = &gpu_stream.stream[1];
	uint32_t smr, enabled;
	const uint32_t cb_base = gpu_smmu_survey.global_pages << 12;
	return !gpu_cp_ready(cookie) || lpac->sid != 1 || lpac->bank != 0 ||
	       gpu_smmu_read(cookie, 0x800 + 4 * lpac->slot, &smr) ||
	       gpu_smmu_read(cookie, 0xc00 + 4 * lpac->slot, route) ||
	       gpu_smmu_read(cookie, cb_base, &enabled) ||
	       smr != 0x80000001 || (*route & 0x030303ff) != 0x300 || !(enabled & 1);
}

static int
gpu_cp_smmu_faults(void *cookie, Ace6CpSmmuFaults *fault)
{
	const uint32_t cb_base = gpu_smmu_survey.global_pages << 12;
	return !gpu_cp_ready(cookie) || gpu_smmu_read(cookie, 0x48, &fault->global) ||
	       gpu_smmu_read(cookie, cb_base + 0x58, &fault->cb0) ||
	       gpu_smmu_read(cookie, cb_base + 0x2058, &fault->cb2) ||
	       fault->global == UINT32_MAX || fault->cb0 == UINT32_MAX || fault->cb2 == UINT32_MAX;
}

static int
gpu_gmu_live(void *cookie)
{
	struct gpu_smmu_access *access = cookie;
	gpu_gmu_stage_firmware(access);
	if (access->gmu_status) {
		return Ace6GmuStageCanReturn(&gpu_gmu_stage) ? 0 : -1;
	}
	for (unsigned i = 0; i < sizeof(access->gmu_map) / sizeof(access->gmu_map[0]); i++) {
		access->gmu_map[i] = io_map(gpu_gmu_windows[i].base, gpu_gmu_windows[i].bytes,
		    VM_WIMG_IO, VM_PROT_READ | VM_PROT_WRITE, true);
		if (!access->gmu_map[i]) {
			return 0;
		}
	}
	/* Only this private contiguous bank is visible to the GMU. Use native pages
	 * here, while the SMMU continues using 4 KiB translation leaves. */
	const Ace6SmmuBacking *backing = &access->backing[1];
	FlushPoC_DcacheRegion(backing->data, backing->data_bytes);
	for (uint32_t offset = 0; offset < backing->data_bytes; offset += PAGE_SIZE) {
		pmap_set_cache_attributes(atop(backing->data_physical + offset), VM_WIMG_WCOMB);
	}
	access->gmu_wc = true;
	Ace6GmuBootPlatform platform = {
		.cookie = access, .idle = gpu_master_idle, .read = gpu_gmu_read, .write = gpu_gmu_write,
		.now = gpu_smmu_now, .delay = gpu_clock_wait, .retain_gx_rails = gpu_gx_retain_rails,
		.close_cp_mmio = gpu_cp_close_mmio, .cp_ready = gpu_cp_ready,
		.cp_smmu_route = gpu_cp_smmu_route, .cp_smmu_faults = gpu_cp_smmu_faults,
		.cp_execute = gpu_cp_execute,
		.cp_transfers = gpu_cp_transfers,
		.zap_ops = gpu_cp_post && gpu_scm_pas_ready ? &gpu_zap_ops : NULL,
	};
	if (access->cp_data_bytes) {
		const Ace6SmmuBacking *cp = &access->backing[0];
		access->cp_mmio = io_map(Ace6GpuCpBase, Ace6GpuCpBytes, VM_WIMG_IO,
		    VM_PROT_READ | VM_PROT_WRITE, true);
		if (access->cp_mmio) {
			FlushPoC_DcacheRegion(cp->data, cp->data_bytes);
			for (uint32_t offset = 0; offset < cp->data_bytes; offset += PAGE_SIZE) {
				pmap_set_cache_attributes(atop(cp->data_physical + offset), VM_WIMG_WCOMB);
			}
			access->cp_wc = true;
			platform.cp_data = (uint8_t *)cp->data;
		} else {
			hakios_say("ACE6 CP COLD SETUP BLOCKED; CP MMIO map unavailable\n");
		}
	}
	return ace6_gmu_boot_run(&platform, access->image, (uint8_t *)backing->data,
	    backing->data_bytes, &access->gmu_dma_quiesced);
}

static int
gpu_smmu_inner(void *cookie, const Ace6SmmuContextOps *ops,
    Ace6SmmuContextLease *context, const Ace6SmmuReadReport *survey)
{
	struct gpu_smmu_access *access = cookie;
	const Ace6StreamMasterOps master = { access, gpu_master_idle };
	bool live = gpu_gmu_requested && gpu_gmu_votes_ready && access->image;
	int status = Ace6StreamRunWithBody(ops, &master, &gpu_stream, context, survey,
	    live ? gpu_gmu_live : NULL, access);
	if (!live && !status && access->image) {
		gpu_gmu_stage_firmware(access);
	}
	return Ace6StreamCanReturn(&gpu_stream) && Ace6GmuStageCanReturn(&gpu_gmu_stage) ?
	       Ace6ContextOk : Ace6ContextIo;
}

static bool
gpu_smmu_cycle(void)
{
	if (!gpu_scm_init_regs()) {
		return Ace6ScmCanReturn(&gpu_scm_gate);
	}
	struct gpu_smmu_access access = {
		.regs = io_map(0x3da0000, Ace6GpuSmmuBytes, VM_WIMG_IO,
		    VM_PROT_READ | VM_PROT_WRITE, true),
		.reset = ace6_probe_map(Ace6GpuCm3Reset, sizeof(uint32_t)),
		.gx = ace6_probe_map(Ace6GpuGxStatus, sizeof(uint32_t)),
		.cm3_reset = UINT32_MAX,
		.gx_gdscr = UINT32_MAX,
		.gmu_status = -1,
	};
	(void)hakios_ace6_gpu_gmu_image(&access.image);
	if (gpu_cp_post && !gpu_scm_pas_ready) {
		hakios_say("ACE6 ZAP PAS13 BLOCKED; secure monitor reports unavailable\n");
	}
	if (gpu_cp_requested && (!gpu_cp_post || gpu_scm_pas_ready) && gpu_gmu_votes_ready && access.image) {
		(void)ace6_gpu_cp_geometry(&access.cp_table_bytes, &access.cp_data_bytes);
	}
	int idle = gpu_master_idle(&access);
	hakios_say("ace6-gpu-smmu: prerequisites page-bytes=%u regs-mapped=%u reset-mapped=%u gx-mapped=%u cm3-reset=%08x gx-gdscr=%08x idle=%u firmware=%u\n",
	    (unsigned)PAGE_SIZE, !!access.regs, !!access.reset, !!access.gx,
	    access.cm3_reset, access.gx_gdscr, idle, !!access.image);
	int status = Ace6ContextPrerequisite;
	if (PAGE_SIZE == 16384 && access.regs && idle) {
		const Ace6SmmuContextOps ops = {
			.cookie = &access, .bytes = Ace6GpuSmmuBytes,
			.thread = gpu_probe_thread, .read32 = gpu_smmu_read,
			.write32 = gpu_smmu_write32, .write64 = gpu_smmu_write64,
			.now_us = gpu_smmu_now, .delay_us = gpu_clock_wait,
			.prepare = gpu_smmu_prepare, .publish = gpu_smmu_publish,
			.release = gpu_smmu_release, .describe = gpu_smmu_describe,
		};
		const Ace6ContextStage stage = { &access, gpu_smmu_inner };
		status = Ace6ContextRunStages(&ops, &gpu_context, &gpu_smmu_survey, 1, &stage);
	} else if (access.regs) {
		/* Preserve the V81 read-only survey when the V82–V84 write gate is closed. */
		const Ace6SmmuReadOps ops = { &access, Ace6GpuSmmuBytes, gpu_smmu_read };
		(void)Ace6SmmuReadRun(&ops, &gpu_smmu_survey);
	}
	bool safe = Ace6ContextCanReturn(&gpu_context) && Ace6StreamCanReturn(&gpu_stream) &&
	    Ace6GmuStageCanReturn(&gpu_gmu_stage) && !access.backing[0].tables && !access.backing[1].tables;
	unsigned maps = 0, unmaps = 0;
	if (gpu_gmu_requested) {
		safe = safe && !ace6_gmu_boot_finish();
		for (unsigned i = 0; i < sizeof(access.gmu_map) / sizeof(access.gmu_map[0]); i++) {
			if (access.gmu_map[i]) {
				maps++;
				if (safe) {
					ace6_probe_unmap(access.gmu_map[i], gpu_gmu_windows[i].bytes);
					unmaps++;
				}
			}
		}
		if (safe && access.cp_mmio) {
			safe = !gpu_cp_close_mmio(&access);
		}
		safe = safe && !ace6_gpu_gx_finish();
		ace6_gmu_boot_report(maps, unmaps);
	}
	if (safe) {
		if (access.tcm) {
			ace6_probe_unmap(access.tcm, Ace6GpuTcmBytes);
		}
		if (access.gx) {
			ace6_probe_unmap(access.gx, sizeof(uint32_t));
		}
		if (access.reset) {
			ace6_probe_unmap(access.reset, sizeof(uint32_t));
		}
		if (access.regs) {
			ace6_probe_unmap(access.regs, Ace6GpuSmmuBytes);
		}
	}
	const Ace6SmmuReadReport *survey = &gpu_smmu_survey;
	hakios_say("ace6-gpu-smmu: survey=%u reads=%u last=%x IDR0=%x IDR1=%x IDR2=%x SCR0=%x groups=%u banks=%u OAS=%u GFSR=%x\n",
	    survey->code, survey->reads, survey->last_offset, survey->idr0, survey->idr1,
	    survey->idr2, survey->scr0, survey->groups, survey->banks, survey->output_bits, survey->gfsr);
	hakios_say("ACE6 GPU SMMU CONTEXT %s; rc=%d step=%u enabled=%x completed=%x released=%u syncs=%u denied=%u last=%x got=%x expected=%x can-return=%u\n",
	    !status && safe && gpu_context.completed == 3 && gpu_context.released == 2 ? "PASS" : "BLOCKED",
	    status, gpu_context.step, gpu_context.enabled, gpu_context.completed, gpu_context.released,
	    gpu_context.syncs, access.denied, gpu_context.last_offset, gpu_context.last_value,
	    gpu_context.expected, safe);
	hakios_say("ACE6 GPU SMMU STREAM %s; rc=%u step=%u routed=%x faulted=%x detached=%x writes=%u last=%x got=%x expected=%x\n",
	    gpu_stream.step == 60 && gpu_stream.detached == 7 ? "PASS" : "BLOCKED",
	    gpu_stream.code, gpu_stream.step, gpu_stream.routed, gpu_stream.faulted,
	    gpu_stream.detached, gpu_stream.writes, gpu_stream.last_offset, gpu_stream.last_value, gpu_stream.expected);
	hakios_say("ACE6 GMU STAGING %s; rc=%d step=%u blocks=%u writes=%u reads=%u verified=%u ddr=%u\n",
	    !access.gmu_status && gpu_gmu_stage.step == 4 ? "PASS" : "BLOCKED",
	    access.gmu_status, gpu_gmu_stage.step, gpu_gmu_stage.blocks, gpu_gmu_stage.writes,
	    gpu_gmu_stage.reads, gpu_gmu_stage.verified, gpu_gmu_stage.ddr_checked);
	return safe;
}
