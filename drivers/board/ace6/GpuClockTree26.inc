/* SPDX-License-Identifier: MIT */
/* Keep the upstream power helpers distinct from Sm8750RpmhActive.inc. */
#define Ctx Sm8750GpuPowerContext
#define rd sm8750_gpu_power_read
#define wr sm8750_gpu_power_write
#include "Sm8750GpuPower.inc"
#undef wr
#undef rd
#undef Ctx
#include "ClockTreeLease.h"

enum { Ace6GpuSmmuBranch = 0x7000 };
static Ace6TreeLease ace6_tree_lease;

struct gpu_tree_access {
	struct gpu_cx_access *cx;
	vm_offset_t gcc_pll, gcc_vote, smmu_branch;
	unsigned reads, writes, denied;
};

static vm_offset_t
gpu_tree_address(struct gpu_tree_access *access, unsigned block, uint32_t offset)
{
	if (block == Sm8750GpuGcc) {
		if (offset == ACE6_GCC_CLOCK_VOTE) {
			return access->gcc_vote;
		}
		if (offset < Ace6CxAhb) {
			return access->gcc_pll + offset;
		}
		return access->cx->ahb + offset - Ace6CxAhb;
	}
	if (offset == Ace6GpuSmmuBranch) {
		return access->smmu_branch;
	}
	if (offset < Ace6GpuCcFirst) {
		return access->cx->pll + offset;
	}
	return access->cx->gds + offset - Ace6GpuCcFirst;
}

static int
gpu_tree_read(void *cookie, unsigned block, uint32_t offset, uint32_t *value)
{
	struct gpu_tree_access *access = cookie;
	if (!Ace6TreeReadAllowed(block, offset) ||
	    (block == Sm8750GpuGcc && offset == ACE6_GCC_CLOCK_VOTE &&
	    __atomic_load_n(&sm8750_gcc_vote_owner, __ATOMIC_ACQUIRE) != Ace6GccLeaseOwner)) {
		access->denied++;
		return -1;
	}
	*value = ace6_probe_load(gpu_tree_address(access, block, offset));
	access->reads++;
	return 0;
}

static int
gpu_tree_write(void *cookie, unsigned block, uint32_t offset, uint32_t value)
{
	struct gpu_tree_access *access = cookie;
	int index = Ace6TreeIndex(block, offset);
	uint32_t mask = index >= 0 ? Ace6TreeFields[index].mask : 0;
	if (block == Sm8750GpuGcc && offset == ACE6_GCC_CLOCK_VOTE) {
		mask = Ace6GccMask;
	}
	uint32_t current;
	if (!mask || __atomic_load_n(&ace6_tree_lease.phase, __ATOMIC_ACQUIRE) != 3 ||
	    gpu_tree_read(cookie, block, offset, &current) || current == UINT32_MAX) {
		access->denied++;
		return -1;
	}
	*(volatile uint32_t *)gpu_tree_address(access, block, offset) =
	    (current & ~mask) | (value & mask);
	__asm__ volatile("dsb sy" ::: "memory");
	access->writes++;
	return 0;
}

struct gpu_tree_vote {
	const Sm8750GpuPowerIo *io;
	Sm8750GpuPowerTrace *trace;
};

static int
gpu_tree_vote_read(void *cookie, uint32_t *value)
{
	struct gpu_tree_vote *vote = cookie;
	vote->trace->block = Sm8750GpuGcc;
	vote->trace->offset = ACE6_GCC_CLOCK_VOTE;
	vote->trace->reads++;
	int status = vote->io->read32(vote->io->cookie, Sm8750GpuGcc, ACE6_GCC_CLOCK_VOTE, value);
	vote->trace->value = status ? UINT32_MAX : *value;
	return status;
}

static int
gpu_tree_vote_write(void *cookie, uint32_t value)
{
	struct gpu_tree_vote *vote = cookie;
	vote->trace->value = value;
	vote->trace->writes++;
	return vote->io->write32(vote->io->cookie, Sm8750GpuGcc, ACE6_GCC_CLOCK_VOTE, value);
}

Sm8750GpuPowerStatus
Sm8750GpuGpll0VoteOwned(const Sm8750GpuPowerIo *io, Sm8750GpuPowerTrace *trace, uint32_t requested)
{
	struct gpu_tree_vote vote = { io, trace };
	const Ace6GccVoteOps ops = {
		.cookie = &vote,
		.domain = (uintptr_t)io,
		.thread_ok = gpu_probe_thread,
		.try_lock = gpu_clock_lock,
		.unlock = gpu_clock_unlock,
		.read = gpu_tree_vote_read,
		.write = gpu_tree_vote_write,
		.wait = gpu_clock_wait,
	};
	switch (Ace6GccVote(&ace6_gcc_lease, &ops, requested)) {
	case Ace6GccOk:
		return Sm8750GpuPowerOk;
	case Ace6GccBusy:
		return Sm8750GpuPowerTimeout;
	case Ace6GccIo:
		return Sm8750GpuPowerIoError;
	default:
		return Sm8750GpuPowerUnexpectedState;
	}
}

static int
gpu_tree_gpll_idle(__unused void *cookie)
{
	return Ace6GccCanReturn(&ace6_gcc_lease);
}

static bool
gpu_tree_cycle(struct gpu_cx_access *cx)
{
	const vm_size_t pll_bytes = ACE6_GCC_GPLL0_ALPHA + sizeof(uint32_t);
	struct gpu_tree_access access = {
		.cx = cx,
		.gcc_pll = ace6_probe_map(ACE6_GCC_BASE, pll_bytes),
		.gcc_vote = io_map(ACE6_GCC_BASE + ACE6_GCC_CLOCK_VOTE, sizeof(uint32_t),
		    VM_WIMG_IO, VM_PROT_READ | VM_PROT_WRITE, true),
		.smmu_branch = io_map(ACE6_GPUCC_BASE + Ace6GpuSmmuBranch, sizeof(uint32_t),
		    VM_WIMG_IO, VM_PROT_READ | VM_PROT_WRITE, true),
	};
	int on = Ace6TreePrerequisite, off = Ace6TreePrerequisite;
	bool smmu_safe = true;
	if (access.gcc_pll && access.gcc_vote && access.smmu_branch) {
		const Sm8750GpuPowerIo io = { &access, gpu_tree_read, gpu_tree_write, gpu_clock_wait };
		const Ace6TreeOps ops = {
			.domain = (uintptr_t)&access,
			.base = &io,
			.thread_ok = gpu_probe_thread,
			.gpll_idle = gpu_tree_gpll_idle,
			.power_on = Sm8750GpuPowerOn,
			.power_off = Sm8750GpuPowerOff,
		};
		on = Ace6TreeAcquire(&ace6_tree_lease, &ops, ace6_cx_lease.power_on_seen);
		if (!on) {
			smmu_safe = gpu_smmu_cycle();
		}
		if (smmu_safe) {
			off = Ace6TreeRelease(&ace6_tree_lease, &ops);
		}
	}

	const Ace6TreeLease *tree = &ace6_tree_lease;
	bool safe = smmu_safe && Ace6TreeCanReturn(tree) && gpu_tree_gpll_idle(NULL);
	unsigned maps = !!access.gcc_pll + !!access.gcc_vote + !!access.smmu_branch;
	unsigned unmaps = 0;
	if (safe) {
		if (access.smmu_branch) {
			ace6_probe_unmap(access.smmu_branch, sizeof(uint32_t));
			unmaps++;
		}
		if (access.gcc_vote) {
			ace6_probe_unmap(access.gcc_vote, sizeof(uint32_t));
			unmaps++;
		}
		if (access.gcc_pll) {
			ace6_probe_unmap(access.gcc_pll, pll_bytes);
			unmaps++;
		}
	}
	bool passed = !on && !off && safe && tree->on_trace.step == Sm8750GpuStepDone &&
	    tree->off_trace.step == Sm8750GpuStepOffDone && tree->parked == 3 &&
	    tree->restored == Ace6TreeCount - 6 && !tree->denied && !tree->quarantines &&
	    !access.denied && maps == 3 && unmaps == maps;
	hakios_say("ace6-gpu-tree: on=%d step=%u reg=%u/%x/%x off=%d step=%u reg=%u/%x/%x\n",
	    on, tree->on_trace.step, tree->on_trace.block, tree->on_trace.offset, tree->on_trace.value,
	    off, tree->off_trace.step, tree->off_trace.block, tree->off_trace.offset, tree->off_trace.value);
	hakios_say("ace6-gpu-tree: PLL_MODE=%x OPMODE=%x GMU_CFG=%x HUB_CFG=%x parked=%x warnings=%x restored=%u\n",
	    tree->on_pll_mode, tree->on_pll_opmode, tree->on_gmu_cfg, tree->on_hub_cfg,
	    tree->parked, tree->off_trace.warnings, tree->restored);
	hakios_say("ACE6 GPU CLOCK TREE %s; retained-critical=%x borrowed=%x reads=%u writes=%u denied=%u quarantines=%u maps=%u unmaps=%u can-return=%u\n",
	    passed ? "PASS" : "BLOCKED", tree->retained_critical, tree->borrowed_branches,
	    access.reads, access.writes, access.denied + tree->denied, tree->quarantines, maps, unmaps, safe);
	return safe;
}
