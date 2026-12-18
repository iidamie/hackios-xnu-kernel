/* Part of the loader (included by loader.c, not compiled alone): the kernel's memory: the firmware's map and the block chosen from it. */
/* ------------------------------------------------------------------------ */
/* Running the kernel                                                       */

static efi_gop *GOP;
/* The display handed to the kernel: the firmware's, or one we set up ourselves (QEMU). base 0 = none. */
static struct {
	uint64_t base;
	uint32_t width, height, stride;
} SCREEN;
static uint64_t win_base, win_size; /* XNU's physical memory window, claimed once */
static uint64_t resident_rd_size;   /* root image kept at win_base + RESIDENT_RD_OFFSET, 0 if none */
static uint64_t download_ramdisk_patch; /* "oem ramdisk patch": where the next download goes in it */
#define RAMDISK_CRC_CHUNK (256ULL << 20)
static char last_result[64] = "idle";

/* "getvar result": what the last command that runs the kernel came to, WHAT A (decimal) B (hex), at most 63 letters */
static void
set_result(const char *what, uint64_t a, uint64_t b)
{
	format_into(last_result, sizeof(last_result), "%s %d %x", what, a, b);
}

/* Every range of the firmware's memory map of 1 MB or more, and the total of each type. */
static void
print_memory_map(void)
{
	static uint8_t map_buf[65536];
	uint64_t map_size = sizeof(map_buf), map_key, desc_size, totals[16];
	uint32_t desc_ver;

	if (EFI_ERROR(BS->get_memory_map(&map_size, map_buf, &map_key, &desc_size, &desc_ver))) {
		print("GetMemoryMap failed\n");
		return;
	}
	memset(totals, 0, sizeof(totals));
	print("memory map (type 7 = free, 1/2 = loader, 3/4 = boot services, 5/6 = runtime, 0 = reserved):\n");
	for (uint64_t off = 0; off < map_size; off += desc_size) {
		efi_memory_descriptor *d = (efi_memory_descriptor *)(map_buf + off);

		if (d->type < 16) {
			totals[d->type] += d->pages << 12;
		}
		if (d->pages >= 256) {
			print("  %x - %x  type %d  %d MB\n", d->phys_start, d->phys_start + (d->pages << 12), (uint64_t)d->type,
			    d->pages >> 8);
		}
	}
	for (int t = 0; t < 16; t++) {
		if (totals[t] != 0) {
			print("  total of type %d: %d MB\n", (uint64_t)t, totals[t] >> 20);
		}
	}
}

#define LOW_DMA_SIZE        0x8000000ULL    /* 128 MB: the sound (64 KiB), the Wi-Fi chip's firmware, its memory and rings, the driver's buffers (124 MB from 4 MB on; 60 ran out before the first receive buffers: run wifi22) */
static uint64_t low_dma;

#ifdef ACE6_RAMBOOT_EXPANDED
_Static_assert(ACE6_RAM_WINDOW_BASE % BASE_ALIGN == 0, "Ace 6 bootstrap alignment");

static int
sample_expanded_window(void)
{
	/* Sample both ends of the newly claimed ranges and an original page to detect aliasing. */
	static const uint64_t addresses[] = {
		ACE6_RAM_WINDOW_BASE, 0x8FFFFC000ULL, 0x900000000ULL,
		0xA80000000ULL, ACE6_RAM_WINDOW_BASE + ACE6_RAM_WINDOW_SIZE - PAGE_SIZE_MAX,
	};
	uint64_t saved[sizeof(addresses) / sizeof(addresses[0])];
	const uint64_t marker = 0x4143453652414D21ULL;
	const unsigned count = sizeof(saved) / sizeof(saved[0]);
	int passed = 1;

	for (unsigned i = 0; i < count; i++) {
		uint64_t pa = addresses[i], par;
		__asm__ volatile ("at s1e1w, %1\n\tisb\n\tmrs %0, par_el1" : "=r" (par) : "r" (pa) : "memory");
		if ((par & 1) != 0 || (par & 0x000FFFFFFFFFF000ULL) != pa) {
			print("Ace 6 RAM sample translation failed at %x: PAR %x\n", pa, par);
			return 0;
		}
		saved[i] = *(volatile uint64_t *)(uintptr_t)pa;
	}
	for (unsigned i = 0; i < count; i++) {
		uint64_t pa = addresses[i];
		*(volatile uint64_t *)(uintptr_t)pa = marker ^ pa;
		flush_dcache(pa, pa + sizeof(uint64_t));
	}
	for (unsigned i = 0; i < count; i++) {
		uint64_t pa = addresses[i];
		if (*(volatile uint64_t *)(uintptr_t)pa != (marker ^ pa)) {
			print("Ace 6 RAM sample mismatch at %x\n", pa);
			passed = 0;
		}
	}
	for (unsigned i = 0; i < count; i++) {
		uint64_t pa = addresses[i];
		*(volatile uint64_t *)(uintptr_t)pa = saved[i];
		flush_dcache(pa, pa + sizeof(uint64_t));
	}
	if (passed) {
		print("Ace 6 expanded RAM: %d distinct physical samples passed\n", (uint64_t)count);
	}
	return passed;
}
#endif

static int
choose_window(const struct payload_info *pi)
{
	static uint8_t map_buf[65536];
	uint64_t map_size = sizeof(map_buf), map_key, desc_size;
	uint32_t desc_ver;

	if (win_size != 0) {
		return 1;
	}
	if (EFI_ERROR(BS->get_memory_map(&map_size, map_buf, &map_key, &desc_size, &desc_ver))) {
		print("GetMemoryMap failed\n");
		return 0;
	}
#ifdef ACE6_RAMBOOT
	/* The USB firmware allocated the entire window before accepting the payload. */
	if (desc_size < sizeof(efi_memory_descriptor) || map_size > sizeof(map_buf) || map_size % desc_size != 0) {
		return 0;
	}
	for (uint64_t off = 0; off < map_size; off += desc_size) {
		const efi_memory_descriptor *d = (const void *)(map_buf + off);
		if (d->type == EfiLoaderData && d->phys_start == ACE6_RAM_WINDOW_BASE &&
		    d->pages == (ACE6_RAM_WINDOW_SIZE >> 12)) {
#ifdef ACE6_RAMBOOT_EXPANDED
			if (!sample_expanded_window()) {
				return 0;
			}
#endif
			win_base = ACE6_RAM_WINDOW_BASE;
			win_size = ACE6_RAM_WINDOW_SIZE;
			print("Ace 6 reserved window %x size %x\n", win_base, win_size);
			return 1;
		}
	}
	print("Ace 6: firmware RAM reservation missing\n");
	return 0;
#else
	uint64_t best_base = 0, best_size = 0;
	uint64_t pay_lo = PAYLOAD_BASE, pay_hi = PAYLOAD_BASE + PAYLOAD_MAX_SIZE;

	for (uint64_t off = 0; off < map_size; off += desc_size) {
		efi_memory_descriptor *d = (efi_memory_descriptor *)(map_buf + off);
		if (d->type != EfiConventionalMemory) {
			continue;
		}
		uint64_t lo = d->phys_start, hi = d->phys_start + (d->pages << 12);
		/* the payload sits in RAM that UEFI may consider free: stay clear of it */
		if (lo < pay_hi && hi > pay_lo) {
			/* (the larger of what is left below it and above it; either may be nothing, and neither sum wraps) */
			uint64_t below = pay_lo > lo ? pay_lo - lo : 0, above = hi > pay_hi ? hi - pay_hi : 0;

			if (below > above) {           /* (the same: above it, as before) */
				hi = pay_lo;
			} else {
				lo = pay_hi;
			}
		}
		lo = (lo + BASE_ALIGN - 1) & ~(BASE_ALIGN - 1);
		hi &= ~(BASE_ALIGN - 1);
		if (hi > lo && hi - lo > best_size) {
			best_base = lo;
			best_size = hi - lo;
		}
	}
	print("largest free block %x size %x\n", best_base, best_size);
	if (pi->forced_base != 0 && (pi->forced_base & (BASE_ALIGN - 1)) != 0) {
		/* (the kernel maps its memory in blocks of that size from its base: a base between two is none it can take) */
		print("physbase %x is not a multiple of %x: not taken\n", pi->forced_base, (uint64_t)BASE_ALIGN);
	} else if (pi->forced_base != 0) {
		best_base = pi->forced_base;
		best_size = MAX_MEM_SIZE;
	}
	if (best_size > MAX_MEM_SIZE) {
		best_size = MAX_MEM_SIZE;
	}
	if (best_size == 0) {
		/* (said here: what a firmware answers to a claim of no pages at address 0 is its own affair) */
		print("no free range of 32 MB in the firmware's memory map: the kernel has nowhere to run (\"oem memmap\" shows the map)\n");
		return 0;
	}
	/* UEFI stays alive while the kernel runs, so the kernel must own all of its window. */
	uint64_t claim = best_base;
	efi_status s = BS->allocate_pages(AllocateAddress, EfiLoaderData, best_size >> 12, &claim);
	print("phys window %x size %x, claim status %x\n", best_base, best_size, s);
	if (EFI_ERROR(s)) {
		return 0;
	}
	win_base = best_base;
	win_size = best_size;
	/*
	 * Memory below 4 GB for devices that take only 32-bit addresses (the audio DSP's buffers): every
	 * page of the kernel's window is above. Once, kept for the kernel (UEFI stays alive), and handed to
	 * it as boot-arg lowdma=<address> (LOW_DMA_SIZE bytes).
	 */
	if (low_dma == 0) {
		uint64_t at = 0xFFFFFFFFULL;
		if (EFI_ERROR(BS->allocate_pages(AllocateMaxAddress, EfiLoaderData, LOW_DMA_SIZE >> 12, &at))) {
			at = 0;
		}
		if (at != 0 && at < pay_hi && at + LOW_DMA_SIZE > pay_lo) {
			/* (over the payload, which UEFI may count as free: the devices would write into the next run's) */
			BS->free_pages(at, LOW_DMA_SIZE >> 12);
			at = pay_lo - 1;
			if (pay_lo <= LOW_DMA_SIZE ||
			    EFI_ERROR(BS->allocate_pages(AllocateMaxAddress, EfiLoaderData, LOW_DMA_SIZE >> 12, &at))) {
				at = 0;
			}
		}
		low_dma = at;
		print("low DMA memory %x\n", low_dma);
	}
	return 1;
#endif
}

#ifdef ACE6_RAMBOOT
/* The resident branch already owns the high window. Claim an independent
 * range from EFI conventional memory so UFS, the firmware and USB keep theirs. */
static int
ace6_wifi_reserve_dma(const char *line)
{
    for (; *line; ++line) {
        const char *flag = "ace6_wifi=1";
        unsigned n = 0;
        while (flag[n] && line[n] == flag[n]) ++n;
        if (!flag[n] && (line[n] == 0 || line[n] == ' ')) break;
        while (*line && *line != ' ') ++line;
        if (!*line) break;
    }
    if (!*line || low_dma != 0) return 1;

    static uint8_t map[65536];
    uint64_t bytes = sizeof(map), key, stride;
    uint32_t version;
    if (EFI_ERROR(BS->get_memory_map(&bytes, map, &key, &stride, &version)) ||
        stride < sizeof(efi_memory_descriptor) || bytes > sizeof(map) || bytes % stride) return 0;

    const uint64_t dma_limit = 0x100000000ULL;
    const uint64_t alignment = 0x800000ULL;
    for (uint64_t off = 0; off < bytes; off += stride) {
        const efi_memory_descriptor *d = (const void *)(map + off);
        if (d->type != EfiConventionalMemory || d->phys_start >= dma_limit ||
            d->pages > (UINT64_MAX - d->phys_start) / 4096) continue;
        uint64_t start = (d->phys_start + alignment - 1) & ~(alignment - 1);
        uint64_t end = d->phys_start + (d->pages << 12);
        if (end > dma_limit) end = dma_limit;
        if (start >= end || end - start < LOW_DMA_SIZE) continue;
        if (start < PAYLOAD_BASE + PAYLOAD_MAX_SIZE && PAYLOAD_BASE < start + LOW_DMA_SIZE) continue;
        uint64_t claim = start;
        if (!EFI_ERROR(BS->allocate_pages(AllocateAddress, EfiLoaderData, LOW_DMA_SIZE >> 12, &claim))) {
            low_dma = claim;
            print("Ace 6 Wi-Fi reserved 128 MiB low DMA at %x\n", low_dma);
            return 1;
        }
    }
    print("Ace 6 Wi-Fi: 128 MiB low DMA reservation unavailable\n");
    return 0;
}
#endif
