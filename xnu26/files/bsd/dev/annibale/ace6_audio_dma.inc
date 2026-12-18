/* PLQ110 audio-ion streams and a single owned AudioReach IOVA window. */
#include "ArmSmmu4KContext.h"
#include "annibale_apps_smmu_private.h"

#define PCM_BYTES 0x10000u
#define PCM_TABLE_BYTES 0x4000u
#define PCM_ALLOCATION (PCM_BYTES + PCM_TABLE_BYTES)
#define APPS_SMMU_BYTES 0x100000u
#define SMR(slot) (0x800u + 4u * (slot))
#define S2CR(slot) (0xc00u + 4u * (slot))
#define SMR_VALID 0x80000000u

/* The stock audio-ion node declares (SID 1001, mask 80) and (SID 1041, mask 20). */
static const uint16_t pcm_streams[] = { 0x1001, 0x1081, 0x1041, 0x1061 };
static struct {
	vm_offset_t memory, smmu;
	uint64_t pa;
	uint32_t cb, bank, asid, route_count;
	uint32_t smr[4], s2cr[4], slots[4];
	bool context_written;
	ArmSmmu4KContextImage saved;
} pcm_dma;
extern vm_offset_t io_map(vm_map_offset_t, vm_size_t, unsigned int, vm_prot_t, bool);

void
ace6_audio_dma_publish(const volatile void *address, uint32_t size)
{
	vm_offset_t va = (vm_offset_t)address;
	for (vm_offset_t line = va & ~(vm_offset_t)63; line < va + size; line += 64) {
		__asm__ volatile("dc cvac, %0" :: "r"(line) : "memory");
	}
	__asm__ volatile("dsb sy" ::: "memory");
}

static uint32_t
pcm_rd(uint32_t off)
{
	return *(volatile uint32_t *)(pcm_dma.smmu + off);
}

static void
pcm_wr(uint32_t off, uint32_t val)
{
	*(volatile uint32_t *)(pcm_dma.smmu + off) = val;
	__builtin_arm_dsb(0xf);
}

static uint64_t
pcm_rd64(uint32_t off)
{
	return pcm_rd(off) | (uint64_t)pcm_rd(off + 4) << 32;
}

static void
pcm_wr64(uint32_t off, uint64_t val)
{
	*(volatile uint64_t *)(pcm_dma.smmu + off) = val;
	__builtin_arm_dsb(0xf);
}

static ArmSmmu4KContextImage
pcm_context_read(void)
{
	uint32_t cb = pcm_dma.cb, bank = pcm_dma.bank;
	return (ArmSmmu4KContextImage){
		.cbar = pcm_rd(0x1000 + 4 * bank), .cba2r = pcm_rd(0x1800 + 4 * bank),
		.tcr = pcm_rd(cb + 0x30), .tcr2 = pcm_rd(cb + 0x10),
		.mair0 = pcm_rd(cb + 0x38), .mair1 = pcm_rd(cb + 0x3c),
		.sctlr = pcm_rd(cb), .ttbr0 = pcm_rd64(cb + 0x20), .ttbr1 = pcm_rd64(cb + 0x28),
	};
}

static void
pcm_context_program(const ArmSmmu4KContextImage *image)
{
	uint32_t cb = pcm_dma.cb, bank = pcm_dma.bank;
	pcm_wr(cb, 0);
	pcm_wr(0x1000 + 4 * bank, image->cbar);
	pcm_wr(0x1800 + 4 * bank, image->cba2r);
	pcm_wr(cb + 0x10, image->tcr2);
	pcm_wr(cb + 0x30, image->tcr);
	pcm_wr64(cb + 0x20, image->ttbr0);
	pcm_wr64(cb + 0x28, image->ttbr1);
	pcm_wr(cb + 0x38, image->mair0);
	pcm_wr(cb + 0x3c, image->mair1);
}

static bool
pcm_context_sync(void)
{
	pcm_wr(pcm_dma.cb + 0x610, pcm_dma.asid);
	pcm_wr(pcm_dma.cb + 0x7f0, 1);
	for (unsigned i = 0; i < 1000; i++) {
		if (!(pcm_rd(pcm_dma.cb + 0x7f4) & 1)) return true;
		delay_for_interval(10, NSEC_PER_USEC);
	}
	return false;
}

static bool
pcm_routes_start(uint64_t pa)
{
	bool used_banks[128] = { 0 };
	bool used_asids[256] = { 0 };
	uint32_t idr0 = pcm_rd(0x20), idr1 = pcm_rd(0x24), idr2 = pcm_rd(0x28);
	unsigned groups = idr0 & 0xff, banks = idr1 & 0xff;
	unsigned first_stage = (idr1 >> 16) & 0xff;
	unsigned pages = 1u << (((idr1 >> 28) & 7) + 1);
	if ((pcm_rd(0) & 1u) || !(idr0 & (1u << 27)) || (idr0 & (1u << 8)) ||
	    (idr1 >> 31) || banks <= first_stage + 1 || banks > 128 || !groups ||
	    (pages + banks) * 0x1000u > APPS_SMMU_BYTES) return false;
	hakios_tl("ace6-speaker: Apps SMMU IDR=%x/%x/%x, %u stream slots, %u banks\n",
	    idr0, idr1, idr2, groups, banks);
	unsigned free_slots = 0;
	for (unsigned i = 0; i < groups; i++) {
		uint32_t smr = pcm_rd(SMR(i)), s2cr = pcm_rd(S2CR(i));
		if (!(smr & SMR_VALID)) {
			if (free_slots < sizeof(pcm_streams) / sizeof(pcm_streams[0])) {
				pcm_dma.slots[free_slots] = i;
				pcm_dma.smr[free_slots] = smr;
				pcm_dma.s2cr[free_slots++] = s2cr;
			}
			continue;
		}
		unsigned bank = s2cr & 0xff;
		if (((s2cr >> 16) & 3) == 0 && bank < banks) used_banks[bank] = true;
		uint32_t mask = (smr >> 16) & 0x7fff;
		for (unsigned n = 0; n < sizeof(pcm_streams) / sizeof(pcm_streams[0]); n++) {
			if (((pcm_streams[n] ^ (smr & 0x7fff)) & ~mask) == 0) {
				hakios_tl("ace6-speaker: audio SID %#x already matched by SMR%u\n", pcm_streams[n], i);
				return false;
			}
		}
	}
	if (free_slots != sizeof(pcm_streams) / sizeof(pcm_streams[0])) return false;
	/* Wi-Fi reserves the last context bank, even before its first SMR is valid. */
	unsigned bank = banks - 1;
	for (unsigned i = first_stage; i < banks; i++) {
		uint32_t cb = (pages + i) * 0x1000u;
		if (pcm_rd(cb) & 1u) {
			used_asids[(pcm_rd64(cb + 0x20) >> 48) & 0xffu] = true;
			used_asids[(pcm_rd64(cb + 0x28) >> 48) & 0xffu] = true;
		} else if (!used_banks[i] && i != banks - 1) {
			bank = i;
		}
	}
	if (bank == banks - 1) return false;
	unsigned asid = 255;
	while (asid && used_asids[asid]) asid--;
	if (!asid) return false;
	pcm_dma.bank = bank;
	pcm_dma.cb = (pages + bank) * 0x1000u;
	pcm_dma.asid = asid;
	/* PLQ110 Apps SMMU IDR2 reports 36-bit input and output addresses. */
	const ArmSmmu4KConfig cfg = { 36, 36, pa + PCM_BYTES, PCM_BYTES / 4096 };
	/* LPASS issues unprivileged transactions. Grant access only to the PCM pages. */
	const ArmSmmu4KRange range = { pa, pa, PCM_BYTES, ArmSmmu4KRead | ArmSmmu4KWrite, 0, 2 };
	ArmSmmu4KResult tables;
	ArmSmmu4KStatus status = ArmSmmu4KBuild(&cfg, &range, 1, (void *)(pcm_dma.memory + PCM_BYTES),
	    PCM_TABLE_BYTES / 4096, &tables);
	if (status) {
		hakios_tl("ace6-speaker: audio page table build failed (%u)\n", status);
		return false;
	}
	const ArmSmmu4KContextConfig ctx = { &cfg, NULL, &tables, NULL, idr0, idr2, asid, 0, 0, 0 };
	ArmSmmu4KContextImage image;
	status = ArmSmmu4KEncodeContext(&ctx, &image);
	if (status) {
		hakios_tl("ace6-speaker: audio context encoding failed (%u)\n", status);
		return false;
	}
	ace6_audio_dma_publish((void *)pcm_dma.memory, PCM_ALLOCATION);
	pcm_dma.saved = pcm_context_read();
	pcm_dma.context_written = true;
	pcm_context_program(&image);
	if (!pcm_context_sync()) return false;
	pcm_wr(pcm_dma.cb, image.sctlr);
	ArmSmmu4KContextImage readback = pcm_context_read();
	if (ArmSmmu4KValidateContextReadback(&ctx, &readback)) {
		hakios_tl("ace6-speaker: CB%u readback differs CBAR=%x/%x CBA2R=%x/%x TCR=%x/%x TCR2=%x/%x SCTLR=%x/%x\n",
		    bank, readback.cbar, image.cbar, readback.cba2r, image.cba2r, readback.tcr, image.tcr,
		    readback.tcr2, image.tcr2, readback.sctlr, image.sctlr);
		return false;
	}
	for (unsigned i = 0; i < free_slots; i++) {
		uint32_t slot = pcm_dma.slots[i];
		pcm_dma.route_count++;
		pcm_wr(S2CR(slot), bank);
		pcm_wr(SMR(slot), SMR_VALID | pcm_streams[i]);
		if (pcm_rd(SMR(slot)) != (SMR_VALID | pcm_streams[i]) || pcm_rd(S2CR(slot)) != bank) return false;
	}
	hakios_tl("ace6-speaker: audio-ion CB%u, %u SIDs, low DMA %#llx\n",
	    bank, free_slots, (unsigned long long)pa);
	return true;
}

static bool
pcm_dma_start(void)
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
	annibale_apps_smmu_lock();
	bool ready = pcm_routes_start(pcm_dma.pa);
	annibale_apps_smmu_unlock();
	return ready;
}

static void pcm_dma_report_fault(void)
{
	uint32_t cb = pcm_dma.cb;
	hakios_tl("ace6-speaker: SMMU CB%u FSR=%x FSYNR=%x FAR=%#llx GFSR=%x GFSYNR=%x/%x/%x\n",
	    pcm_dma.bank, pcm_rd(cb + 0x58), pcm_rd(cb + 0x68), (unsigned long long)pcm_rd64(cb + 0x60),
	    pcm_rd(0x48), pcm_rd(0x50), pcm_rd(0x54), pcm_rd(0x58));
}

static bool
pcm_dma_release(void)
{
	if (pcm_dma.context_written) {
		annibale_apps_smmu_lock();
		bool detached = true;
		for (unsigned i = 0; i < pcm_dma.route_count; i++) {
			uint32_t slot = pcm_dma.slots[i];
			pcm_wr(SMR(slot), pcm_dma.smr[i]);
			pcm_wr(S2CR(slot), pcm_dma.s2cr[i]);
			if (pcm_rd(SMR(slot)) != pcm_dma.smr[i] || pcm_rd(S2CR(slot)) != pcm_dma.s2cr[i]) detached = false;
		}
		if (detached) {
			pcm_wr(pcm_dma.cb, 0);
			detached = pcm_context_sync();
		}
		if (detached) {
			pcm_context_program(&pcm_dma.saved);
			pcm_wr(pcm_dma.cb, pcm_dma.saved.sctlr);
		}
		annibale_apps_smmu_unlock();
		if (!detached) return false;
	}
	if (pcm_dma.memory) ml_io_unmap(pcm_dma.memory, PCM_ALLOCATION);
	if (pcm_dma.smmu) ml_io_unmap(pcm_dma.smmu, APPS_SMMU_BYTES);
	return true;
}
