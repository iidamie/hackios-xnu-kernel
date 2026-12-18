static inline uint32_t
plq_rd32(vm_offset_t base, uint32_t off)
{
	return *(volatile const uint32_t *)(uintptr_t)(base + (vm_offset_t)off);
}

static vm_offset_t plq_probe(void)
{
	vm_offset_t gcc = ml_io_map((vm_offset_t)0x174000ULL, (vm_size_t)0x4000);
	if (gcc == 0) {
		hakios_tl("PLQ110 UFS GCC MAP FAILED\n");
		return 0;
	}

	vm_offset_t mem_gcc = ml_io_map((vm_offset_t)0x19e000ULL, (vm_size_t)0x1000);
	uint32_t gdscr     = plq_rd32(gcc, 0x3004);
	uint32_t mem_gdscr = mem_gcc != 0 ? plq_rd32(mem_gcc, 0x0000) : 0xffffffffu;
	uint32_t axi_cb    = plq_rd32(gcc, 0x3018);
	uint32_t ahb_cb    = plq_rd32(gcc, 0x3028);
	uint32_t tx0_cb    = plq_rd32(gcc, 0x302c);
	uint32_t rx0_cb    = plq_rd32(gcc, 0x3030);
	uint32_t uni_cb    = plq_rd32(gcc, 0x306c);
	uint32_t rx1_cb    = plq_rd32(gcc, 0x30d8);
	uint32_t aggr_cb   = plq_rd32(gcc, 0x30f0);

	hakios_tl("PLQ110 UFS GCC GDSC=%08x/%08x AHB=%08x AXI=%08x AGGR=%08x UNI=%08x SYM=%08x/%08x/%08x\n",
	    gdscr, mem_gdscr, ahb_cb, axi_cb, aggr_cb, uni_cb, tx0_cb, rx0_cb, rx1_cb);

	bool gdsc_on = (gdscr & (1u << 31)) != 0;
	bool ahb_ready = ((ahb_cb & (1u << 31)) == 0) || ((ahb_cb & 3u) == 3u);
	if (!gdsc_on || !ahb_ready) {
		hakios_tl("PLQ110 UFS HC SKIPPED GDSC_OFF_OR_AHB_OFF\n");
		return 0;
	}

	vm_offset_t hc = ml_io_map((vm_offset_t)0x1d84000ULL, (vm_size_t)0x3000);
	if (hc == 0) {
		hakios_tl("PLQ110 UFS HC MAP FAILED\n");
		return 0;
	}

	return hc;
}
__attribute__((noinline)) static uint32_t
plq_hc_rd(uint32_t off)
{
	return *(volatile const uint32_t *)(uintptr_t)(plq->hc + (vm_offset_t)off);
}

__attribute__((noinline)) static void
plq_hc_wr(uint32_t off, uint32_t val)
{
	__asm__ volatile ("dsb sy" ::: "memory");
	*(volatile uint32_t *)(uintptr_t)(plq->hc + (vm_offset_t)off) = val;
	__asm__ volatile ("dsb sy" ::: "memory");
}

__attribute__((noinline)) static bool
plq_ufs_wait_mask(uint32_t reg, uint32_t mask, uint32_t want, uint64_t timeout_us)
{
	uint64_t start = mach_absolute_time(), ns = 0, limit_ns = timeout_us * 1000ULL;

	while ((plq_hc_rd(reg) & mask) != want) {
		absolutetime_to_nanoseconds(mach_absolute_time() - start, &ns);
		if (ns >= limit_ns) {
			return false;
		}
		__builtin_arm_yield();
	}
	return true;
}

__attribute__((noinline)) static bool
plq_uic_cmd(uint32_t cmd, uint32_t arg1)
{
	if (!plq_ufs_wait_mask(PLQ_HC_HCS, 1u << 3, 1u << 3, 50000ULL)) {
		return false;
	}
	plq_hc_wr(PLQ_HC_IS, 1u << 10);
	plq_hc_wr(0x94u, arg1);
	plq_hc_wr(0x98u, 0);
	plq_hc_wr(0x9cu, 0);
	plq_hc_wr(0x90u, cmd);
	bool ok = plq_ufs_wait_mask(PLQ_HC_IS, 1u << 10, 1u << 10, 100000ULL);
	uint32_t a2 = plq_hc_rd(0x98u);
	plq->uic_a3 = plq_hc_rd(0x9cu);
	return ok && (a2 & 0xffu) == 0u;
}

