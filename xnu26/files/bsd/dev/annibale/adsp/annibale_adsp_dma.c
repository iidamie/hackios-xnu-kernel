/* PLQ110 ADSP DMA domains for AudioReach and FastRPC. */
#include <kern/clock.h>
#include <libkern/libkern.h>
#include <pexpert/pexpert.h>
#include <sys/param.h>
#include <sys/systm.h>
#include <vm/memory_types.h>
#include <vm/vm_kern.h>
#include "ace6_adsp_dma.h"
#include "ArmSmmu4K.inc"
#include "ArmSmmu4KContext.inc"
#include "../annibale_apps_smmu_private.h"

extern void hakios_tl(const char *, ...) __printflike(1, 2);
extern vm_offset_t ml_io_map_unmappable(vm_offset_t, vm_size_t, unsigned);
extern void ml_io_unmap(vm_offset_t, vm_size_t);
extern uint64_t kvtophys(vm_offset_t);
#include "ArmSmmu4KContext.h"

#define PCM_BYTES 0x10000u
#define ADSP_DMA_TABLE_BYTES 0x4000u
#define PCM_ALLOCATION (PCM_BYTES + ADSP_DMA_TABLE_BYTES)
#define APPS_SMMU_BYTES 0x100000u
#define SMR(slot) (0x800u + 4u * (slot))
#define S2CR(slot) (0xc00u + 4u * (slot))
#define SMR_VALID 0x80000000u

struct adsp_dma_domain {
	vm_offset_t memory, smmu;
	uint64_t pa, iova;
	uint32_t bytes, cb, bank, asid, route_count;
	uint32_t smr[4], s2cr[4], slots[4];
	bool context_written;
	ArmSmmu4KContextImage saved;
};
extern vm_offset_t io_map(vm_map_offset_t, vm_size_t, unsigned int, vm_prot_t, bool);

void
ace6_adsp_dma_publish(const volatile void *address, uint32_t size)
{
	vm_offset_t va = (vm_offset_t)address;
	for (vm_offset_t line = va & ~(vm_offset_t)63; line < va + size; line += 64) {
		__asm__ volatile("dc cvac, %0" :: "r"(line) : "memory");
	}
	__asm__ volatile("dsb sy" ::: "memory");
}

static uint32_t
adsp_dma_rd(struct adsp_dma_domain *dma, uint32_t off)
{
	return *(volatile uint32_t *)(dma->smmu + off);
}

static void
adsp_dma_wr(struct adsp_dma_domain *dma, uint32_t off, uint32_t val)
{
	*(volatile uint32_t *)(dma->smmu + off) = val;
	__builtin_arm_dsb(0xf);
}

static uint64_t
adsp_dma_rd64(struct adsp_dma_domain *dma, uint32_t off)
{
	return adsp_dma_rd(dma, off) | (uint64_t)adsp_dma_rd(dma, off + 4) << 32;
}

static void
adsp_dma_wr64(struct adsp_dma_domain *dma, uint32_t off, uint64_t val)
{
	*(volatile uint64_t *)(dma->smmu + off) = val;
	__builtin_arm_dsb(0xf);
}

static ArmSmmu4KContextImage
adsp_dma_context_read(struct adsp_dma_domain *dma)
{
	uint32_t cb = dma->cb, bank = dma->bank;
	return (ArmSmmu4KContextImage){
		.cbar = adsp_dma_rd(dma, 0x1000 + 4 * bank), .cba2r = adsp_dma_rd(dma, 0x1800 + 4 * bank),
		.tcr = adsp_dma_rd(dma, cb + 0x30), .tcr2 = adsp_dma_rd(dma, cb + 0x10),
		.mair0 = adsp_dma_rd(dma, cb + 0x38), .mair1 = adsp_dma_rd(dma, cb + 0x3c),
		.sctlr = adsp_dma_rd(dma, cb), .ttbr0 = adsp_dma_rd64(dma, cb + 0x20), .ttbr1 = adsp_dma_rd64(dma, cb + 0x28),
	};
}

static void
adsp_dma_context_program(struct adsp_dma_domain *dma, const ArmSmmu4KContextImage *image)
{
	uint32_t cb = dma->cb, bank = dma->bank;
	adsp_dma_wr(dma, cb, 0);
	adsp_dma_wr(dma, 0x1000 + 4 * bank, image->cbar);
	adsp_dma_wr(dma, 0x1800 + 4 * bank, image->cba2r);
	adsp_dma_wr(dma, cb + 0x10, image->tcr2);
	adsp_dma_wr(dma, cb + 0x30, image->tcr);
	adsp_dma_wr64(dma, cb + 0x20, image->ttbr0);
	adsp_dma_wr64(dma, cb + 0x28, image->ttbr1);
	adsp_dma_wr(dma, cb + 0x38, image->mair0);
	adsp_dma_wr(dma, cb + 0x3c, image->mair1);
}

static bool
adsp_dma_context_sync(struct adsp_dma_domain *dma)
{
	adsp_dma_wr(dma, dma->cb + 0x610, dma->asid);
	adsp_dma_wr(dma, dma->cb + 0x7f0, 1);
	for (unsigned i = 0; i < 1000; i++) {
		if (!(adsp_dma_rd(dma, dma->cb + 0x7f4) & 1)) return true;
		delay_for_interval(10, NSEC_PER_USEC);
	}
	return false;
}

static bool
adsp_dma_routes_start(struct adsp_dma_domain *dma, const uint16_t streams[4])
{
	bool used_banks[128] = { 0 };
	bool used_asids[256] = { 0 };
	uint32_t idr0 = adsp_dma_rd(dma, 0x20), idr1 = adsp_dma_rd(dma, 0x24), idr2 = adsp_dma_rd(dma, 0x28);
	unsigned groups = idr0 & 0xff, banks = idr1 & 0xff;
	unsigned first_stage = (idr1 >> 16) & 0xff;
	unsigned pages = 1u << (((idr1 >> 28) & 7) + 1);
	if ((adsp_dma_rd(dma, 0) & 1u) || !(idr0 & (1u << 27)) || (idr0 & (1u << 8)) ||
	    (idr1 >> 31) || banks <= first_stage + 1 || banks > 128 || !groups ||
	    (pages + banks) * 0x1000u > APPS_SMMU_BYTES) return false;
	hakios_tl("ace6-adsp-dma: Apps SMMU IDR=%x/%x/%x, %u stream slots, %u banks\n",
	    idr0, idr1, idr2, groups, banks);
	unsigned free_slots = 0;
	for (unsigned i = 0; i < groups; i++) {
		uint32_t smr = adsp_dma_rd(dma, SMR(i)), s2cr = adsp_dma_rd(dma, S2CR(i));
		if (!(smr & SMR_VALID)) {
			if (free_slots < 4u) {
				dma->slots[free_slots] = i;
				dma->smr[free_slots] = smr;
				dma->s2cr[free_slots++] = s2cr;
			}
			continue;
		}
		unsigned bank = s2cr & 0xff;
		if (((s2cr >> 16) & 3) == 0 && bank < banks) used_banks[bank] = true;
		uint32_t mask = (smr >> 16) & 0x7fff;
		for (unsigned n = 0; n < 4u; n++) {
			if (((streams[n] ^ (smr & 0x7fff)) & ~mask) == 0) {
				hakios_tl("ace6-adsp-dma: SID %#x already matched by SMR%u\n", streams[n], i);
				return false;
			}
		}
	}
	if (free_slots != 4u) return false;
	/* Wi-Fi reserves the last context bank, even before its first SMR is valid. */
	unsigned bank = banks - 1;
	for (unsigned i = first_stage; i < banks; i++) {
		uint32_t cb = (pages + i) * 0x1000u;
		if (adsp_dma_rd(dma, cb) & 1u) {
			used_asids[(adsp_dma_rd64(dma, cb + 0x20) >> 48) & 0xffu] = true;
			used_asids[(adsp_dma_rd64(dma, cb + 0x28) >> 48) & 0xffu] = true;
		} else if (!used_banks[i] && i != banks - 1) {
			bank = i;
		}
	}
	if (bank == banks - 1) return false;
	unsigned asid = 255;
	while (asid && used_asids[asid]) asid--;
	if (!asid) return false;
	dma->bank = bank;
	dma->cb = (pages + bank) * 0x1000u;
	dma->asid = asid;
	/* PLQ110 Apps SMMU IDR2 reports 36-bit input and output addresses. */
	const ArmSmmu4KConfig cfg = { 36, 36, dma->pa + dma->bytes, dma->bytes / 4096 };
	/* LPASS issues unprivileged transactions. Grant access only to the PCM pages. */
	const ArmSmmu4KRange range = { dma->iova, dma->pa, dma->bytes, ArmSmmu4KRead | ArmSmmu4KWrite, 0, 2 };
	ArmSmmu4KResult tables;
	ArmSmmu4KStatus status = ArmSmmu4KBuild(&cfg, &range, 1, (void *)(dma->memory + dma->bytes),
	    ADSP_DMA_TABLE_BYTES / 4096, &tables);
	if (status) {
		hakios_tl("ace6-adsp-dma: page table build failed (%u)\n", status);
		return false;
	}
	const ArmSmmu4KContextConfig ctx = { &cfg, NULL, &tables, NULL, idr0, idr2, asid, 0, 0, 0 };
	ArmSmmu4KContextImage image;
	status = ArmSmmu4KEncodeContext(&ctx, &image);
	if (status) {
		hakios_tl("ace6-adsp-dma: context encoding failed (%u)\n", status);
		return false;
	}
	ace6_adsp_dma_publish((void *)dma->memory, (dma->bytes + ADSP_DMA_TABLE_BYTES));
	dma->saved = adsp_dma_context_read(dma);
	dma->context_written = true;
	adsp_dma_context_program(dma, &image);
	if (!adsp_dma_context_sync(dma)) return false;
	adsp_dma_wr(dma, dma->cb, image.sctlr);
	ArmSmmu4KContextImage readback = adsp_dma_context_read(dma);
	if (ArmSmmu4KValidateContextReadback(&ctx, &readback)) {
		hakios_tl("ace6-adsp-dma: CB%u readback differs CBAR=%x/%x CBA2R=%x/%x TCR=%x/%x TCR2=%x/%x SCTLR=%x/%x\n",
		    bank, readback.cbar, image.cbar, readback.cba2r, image.cba2r, readback.tcr, image.tcr,
		    readback.tcr2, image.tcr2, readback.sctlr, image.sctlr);
		return false;
	}
	for (unsigned i = 0; i < free_slots; i++) {
		uint32_t slot = dma->slots[i];
		dma->route_count++;
		adsp_dma_wr(dma, S2CR(slot), bank);
		adsp_dma_wr(dma, SMR(slot), SMR_VALID | streams[i]);
		if (adsp_dma_rd(dma, SMR(slot)) != (SMR_VALID | streams[i]) || adsp_dma_rd(dma, S2CR(slot)) != bank) return false;
	}
	hakios_tl("ace6-adsp-dma: CB%u, %u SIDs, IOVA %#llx\n",
	    bank, free_slots, (unsigned long long)dma->iova);
	return true;
}

static bool
adsp_dma_detach(struct adsp_dma_domain *dma)
{
	if (dma->context_written) {
		annibale_apps_smmu_lock();
		bool detached = true;
		for (unsigned i = 0; i < dma->route_count; i++) {
			uint32_t slot = dma->slots[i];
			adsp_dma_wr(dma, SMR(slot), dma->smr[i]);
			adsp_dma_wr(dma, S2CR(slot), dma->s2cr[i]);
			if (adsp_dma_rd(dma, SMR(slot)) != dma->smr[i] || adsp_dma_rd(dma, S2CR(slot)) != dma->s2cr[i]) detached = false;
		}
		if (detached) {
			adsp_dma_wr(dma, dma->cb, 0);
			detached = adsp_dma_context_sync(dma);
		}
		if (detached) {
			adsp_dma_context_program(dma, &dma->saved);
			adsp_dma_wr(dma, dma->cb, dma->saved.sctlr);
		}
		annibale_apps_smmu_unlock();
		if (!detached) return false;
	}
	return true;
}

/* The stock audio-ion node declares (SID 1001, mask 80) and (SID 1041, mask 20). */
static const uint16_t pcm_streams[] = { 0x1001, 0x1081, 0x1041, 0x1061 };
static struct adsp_dma_domain pcm_dma;

bool
ace6_adsp_pcm_dma_start(volatile uint8_t **memory, uint64_t *address)
{
	uint64_t low = 0, mb = 0;
	if (!PE_parse_boot_argn("lowdma", &low, sizeof(low)) ||
	    !PE_parse_boot_argn("lowdma_mb", &mb, sizeof(mb)) || mb != 128 ||
	    !low || low > UINT64_C(0x100000000) - (mb << 20) || (low & PAGE_MASK)) return false;
	pcm_dma.pa = low + (mb << 20) - ANNIBALE_AUDIO_LOW_DMA_BYTES;
	pcm_dma.memory = io_map(pcm_dma.pa, PCM_ALLOCATION, VM_WIMG_DEFAULT, VM_PROT_DEFAULT, true);
	pcm_dma.smmu = ml_io_map_unmappable(0x15000000, APPS_SMMU_BYTES, VM_WIMG_IO);
	if (!pcm_dma.memory || !pcm_dma.smmu) return false;
	bzero((void *)pcm_dma.memory, PCM_ALLOCATION);
	pcm_dma.bytes = PCM_BYTES;
	pcm_dma.iova = pcm_dma.pa;
	annibale_apps_smmu_lock();
	bool ready = adsp_dma_routes_start(&pcm_dma, pcm_streams);
	annibale_apps_smmu_unlock();
	if (ready) {
		*memory = (volatile uint8_t *)pcm_dma.memory;
		*address = (UINT64_C(1) << 32) | pcm_dma.iova;
	}
	return ready;
}

void ace6_adsp_pcm_dma_report_fault(void)
{
	uint32_t cb = pcm_dma.cb;
	hakios_tl("ace6-speaker: SMMU CB%u FSR=%x FSYNR=%x FAR=%#llx GFSR=%x GFSYNR=%x/%x/%x\n",
	    pcm_dma.bank, adsp_dma_rd(&pcm_dma, cb + 0x58), adsp_dma_rd(&pcm_dma, cb + 0x68), (unsigned long long)adsp_dma_rd64(&pcm_dma, cb + 0x60),
	    adsp_dma_rd(&pcm_dma, 0x48), adsp_dma_rd(&pcm_dma, 0x50), adsp_dma_rd(&pcm_dma, 0x54), adsp_dma_rd(&pcm_dma, 0x58));
}

bool
ace6_adsp_pcm_dma_release(void)
{
	if (!adsp_dma_detach(&pcm_dma)) return false;
	if (pcm_dma.memory) ml_io_unmap(pcm_dma.memory, PCM_ALLOCATION);
	if (pcm_dma.smmu) ml_io_unmap(pcm_dma.smmu, APPS_SMMU_BYTES);
	pcm_dma = (struct adsp_dma_domain){ 0 };
	return true;
}

/* PLQ110 SENSORS_STATICPD: SID 1004/mask 80 and SID 1044/mask 20.
 * Both sessions use private 32-bit IOVAs, backed by their own XNU pages.
 * The page tables are outside the DSP-visible range. */
static const uint16_t fastrpc_streams[] = { 0x1004, 0x1084, 0x1044, 0x1064 };
static struct adsp_dma_domain fastrpc_dma;
#define FASTRPC_DMA_BYTES (2u * ACE6_FASTRPC_SLOT_BYTES)
#define FASTRPC_DMA_ALLOCATION (FASTRPC_DMA_BYTES + ADSP_DMA_TABLE_BYTES)

bool
ace6_fastrpc_dma_start(vm_offset_t *memory, uint64_t *iova)
{
	struct adsp_dma_domain *dma = &fastrpc_dma;
	if (dma->memory) return false;
	ppnum_t max_page = (ppnum_t)(((UINT64_C(1) << 36) - 1) >> PAGE_SHIFT);
	kern_return_t kr = kmem_alloc_contig(kernel_map, &dma->memory, FASTRPC_DMA_ALLOCATION,
	    PAGE_MASK, max_page, 0, KMA_KOBJECT | KMA_ZERO | KMA_DATA, VM_KERN_MEMORY_IOKIT);
	if (kr != KERN_SUCCESS) {
		dma->memory = 0;
		return false;
	}
	dma->pa = kvtophys(dma->memory);
	dma->iova = 0x10000u;
	dma->bytes = FASTRPC_DMA_BYTES;
	if (!dma->pa || dma->pa > (UINT64_C(1) << 36) - FASTRPC_DMA_ALLOCATION) return false;
	for (unsigned i = PAGE_SIZE; i < FASTRPC_DMA_ALLOCATION; i += PAGE_SIZE) {
		if (kvtophys(dma->memory + i) != dma->pa + i) return false;
	}
	dma->smmu = ml_io_map_unmappable(0x15000000, APPS_SMMU_BYTES, VM_WIMG_IO);
	if (!dma->smmu) return false;
	annibale_apps_smmu_lock();
	bool ready = adsp_dma_routes_start(dma, fastrpc_streams);
	annibale_apps_smmu_unlock();
	if (ready) {
		*memory = dma->memory;
		*iova = dma->iova;
	}
	return ready;
}

bool
ace6_fastrpc_dma_release(void)
{
	struct adsp_dma_domain *dma = &fastrpc_dma;
	if (!adsp_dma_detach(dma)) return false;
	if (dma->memory) kmem_free(kernel_map, dma->memory, FASTRPC_DMA_ALLOCATION);
	if (dma->smmu) ml_io_unmap(dma->smmu, APPS_SMMU_BYTES);
	*dma = (struct adsp_dma_domain){ 0 };
	return true;
}
