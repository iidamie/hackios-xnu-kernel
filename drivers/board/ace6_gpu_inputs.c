/* SPDX-License-Identifier: MIT */
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/startup.h>
#include <machine/atomic.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>

#include "ace6/CxDomainLease.h"
#include "ace6/GccVoteLease.h"
#include "ace6/GmuBoot26.h"
#include "ace6/GpuStage26.h"
#include "ace6/GpuInputRead.h"
#include "ace6/Sm8750RpmhActive.inc"
#include "ace6/RpmhBridge.h"
#include "ace6/probe_mmio.h"
#include "board.h"
#include "log.h"

/* PLQ110 DT windows, as used by the V76 power survey. */
#define ACE6_GPU_WINDOW_RSC_DRV2 {0x16520000ULL, 0x10000ULL}
#define ACE6_GPU_WINDOW_GCC {0x100000ULL, 0x1f4200ULL}
#define ACE6_GPU_WINDOW_GPUCC {0x3d90000ULL, 0x9800ULL}
#include "ace6/PowerSurvey.h"

extern lck_mtx_t hakios_rsc_lock;
extern void hakios_ace6_gmu_probe(void);
bool hakios_ace6_gpu_probe_prepare_return(void);
static Sm8750CmdDb ace6_gpu_cmd_snapshot;
static bool gpu_gmu_requested;
static bool gpu_gmu_votes_ready;
static bool gpu_cp_requested;
static bool gpu_cp_execute;
static bool gpu_cp_post;
static bool gpu_cp_transfers;

/* SM8750 GCC_APCS_CLOCK_BRANCH_ENA_VOTE is shared with other peripherals. */
#define ACE6_GCC_BASE 0x100000ULL
#define ACE6_GCC_GPLL0_MODE 0x0
#define ACE6_GCC_GPLL0_L 0x10
#define ACE6_GCC_GPLL0_ALPHA 0x14
#define ACE6_GCC_CLOCK_VOTE 0x52000
#define ACE6_GPUCC_BASE 0x3d90000ULL
enum { Ace6GpuProbeIdle, Ace6GpuProbeRunning, Ace6GpuProbeClosed, Ace6GpuProbeUnsafe };
enum { Ace6GccLeaseOwner = 0x41364347 };

__attribute__((weak)) volatile uint32_t sm8750_gcc_vote_owner;
static unsigned ace6_gpu_probe_state;
static Ace6GccVoteLease ace6_gcc_lease;
static Ace6CxLease ace6_cx_lease;
static Ace6RpmhBridge ace6_rpmh_bridge;

uint32_t hakios_ace6_gpu_batch_stage;
static bool gpu_batch_trace;

void
Ace6GpuBatchStage(uint32_t stage)
{
	uint32_t previous = __atomic_exchange_n(&hakios_ace6_gpu_batch_stage, stage, __ATOMIC_ACQ_REL);
	/* Keep the authenticated ZAP unmap immediate. Inputs already waits for USB. */
	if (gpu_batch_trace && stage != previous && stage != Ace6GpuStageInputs &&
	    stage != Ace6GpuStageZapUnmap && stage != Ace6GpuStageComplete) {
		assert_wait_timeout((event_t)&hakios_ace6_gpu_batch_stage, THREAD_UNINT, 250, NSEC_PER_MSEC);
		thread_block(THREAD_CONTINUE_NULL);
	}
}

/* Cover the whole write probe, including mapping and releasing its resources. */
bool
hakios_ace6_gpu_probe_prepare_return(void)
{
	return os_atomic_cmpxchg(&ace6_gpu_probe_state, Ace6GpuProbeIdle,
	           Ace6GpuProbeClosed, acq_rel) ||
	       os_atomic_load(&ace6_gpu_probe_state, acquire) == Ace6GpuProbeClosed;
}

static int
gpu_probe_thread(__unused void *cookie)
{
	return !ml_at_interrupt_context() && ml_get_interrupts_enabled();
}

static bool
gpu_probe_begin(void)
{
	return startup_phase >= STARTUP_SUB_KMEM && gpu_probe_thread(NULL) &&
	    os_atomic_cmpxchg(&ace6_gpu_probe_state, Ace6GpuProbeIdle, Ace6GpuProbeRunning, acq_rel);
}

static int
gpu_clock_lock(__unused void *cookie)
{
	uint32_t expected = 0;
	return __atomic_compare_exchange_n(&sm8750_gcc_vote_owner, &expected,
	    Ace6GccLeaseOwner, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}

static int
gpu_clock_unlock(__unused void *cookie)
{
	uint32_t expected = Ace6GccLeaseOwner;
	return __atomic_compare_exchange_n(&sm8750_gcc_vote_owner, &expected,
	    0, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED);
}

static int
gpu_clock_read(void *cookie, uint32_t *value)
{
	if (__atomic_load_n(&sm8750_gcc_vote_owner, __ATOMIC_ACQUIRE) != Ace6GccLeaseOwner) {
		return -1;
	}
	*value = ace6_probe_load((vm_offset_t)cookie);
	return 0;
}

static int
gpu_clock_write(void *cookie, uint32_t value)
{
	uint32_t current;

	if (gpu_clock_read(cookie, &current) || current == UINT32_MAX ||
	    ((current ^ value) & ~Ace6GccMask)) {
		return -1;
	}
	*(volatile uint32_t *)cookie = value;
	__asm__ volatile("dsb sy" ::: "memory");
	return 0;
}

static int
gpu_clock_wait(__unused void *cookie, unsigned usec)
{
	delay_for_interval(usec, NSEC_PER_USEC);
	return 0;
}

static void
gpu_clock_probe(void)
{
	if (!gpu_probe_begin()) {
		hakios_say("ACE6 GCC VOTE BLOCKED; probe unavailable in this context\n");
		return;
	}

	const vm_size_t pll_bytes = ACE6_GCC_GPLL0_ALPHA + sizeof(uint32_t);
	const vm_size_t vote_bytes = sizeof(uint32_t);
	vm_offset_t pll = ace6_probe_map(ACE6_GCC_BASE, pll_bytes);
	uint32_t mode = 0, l = 0, alpha = 0;
	unsigned maps = 0, unmaps = 0;
	if (pll != 0) {
		maps++;
		mode = ace6_probe_load(pll + ACE6_GCC_GPLL0_MODE);
		l = ace6_probe_load(pll + ACE6_GCC_GPLL0_L);
		alpha = ace6_probe_load(pll + ACE6_GCC_GPLL0_ALPHA);
		ace6_probe_unmap(pll, pll_bytes);
		unmaps++;
	}

	bool ready = mode != UINT32_MAX && (mode & 0x80000000u) &&
	    (l & 0xffff) == 0x1f && (alpha & 0xffff) == 0x4000;
	int on = Ace6GccArgument, off = Ace6GccArgument;
	if (ready) {
		vm_offset_t vote = io_map(ACE6_GCC_BASE + ACE6_GCC_CLOCK_VOTE, vote_bytes,
		    VM_WIMG_IO, VM_PROT_READ | VM_PROT_WRITE, true);
		if (vote != 0) {
			maps++;
			const Ace6GccVoteOps ops = {
				.cookie = (void *)vote,
				.domain = vote,
				.thread_ok = gpu_probe_thread,
				.try_lock = gpu_clock_lock,
				.unlock = gpu_clock_unlock,
				.read = gpu_clock_read,
				.write = gpu_clock_write,
				.wait = gpu_clock_wait,
			};
			on = Ace6GccVote(&ace6_gcc_lease, &ops, Ace6GccMask);
			if (on == Ace6GccOk) {
				gpu_clock_wait(NULL, 10);
				off = Ace6GccVote(&ace6_gcc_lease, &ops, 0);
			}
			ace6_probe_unmap(vote, vote_bytes);
			unmaps++;
		}
	}

	uint32_t vote[7] = {0}, stats[7] = {0};
	bool snapshot = Ace6GccSnapshot(&ace6_gcc_lease, 1, vote) &&
	    Ace6GccSnapshot(&ace6_gcc_lease, 2, stats);
	bool safe = Ace6GccCanReturn(&ace6_gcc_lease) && maps == unmaps;
	bool passed = ready && on == Ace6GccOk && off == Ace6GccOk && safe &&
	    snapshot && vote[3] == 7 && (vote[1] & Ace6GccMask) == Ace6GccMask &&
	    ((vote[0] ^ vote[2]) & Ace6GccMask) == 0;
	os_atomic_store(&ace6_gpu_probe_state, safe ? Ace6GpuProbeIdle : Ace6GpuProbeUnsafe, release);

	hakios_say("ace6-gpu-gcc: MODE=%x L=%x ALPHA=%x ready=%u on=%d off=%d\n",
	    mode, l, alpha, ready, on, off);
	hakios_say("ace6-gpu-gcc: before=%x on=%x after=%x valid=%x added=%x borrowed=%x writes=%u\n",
	    vote[0], vote[1], vote[2], vote[3], stats[0], stats[1], vote[4]);
	hakios_say("ACE6 GCC VOTE %s; locks=%u busy=%u quarantines=%u maps=%u unmaps=%u page=%lu can-return=%u\n",
	    passed ? "PASS" : "BLOCKED", stats[2], stats[3], stats[4], maps, unmaps,
	    (unsigned long)PAGE_SIZE, safe);
}

static uintptr_t
gpu_map(__unused void *cookie, uint64_t physical, uint64_t bytes)
{
	return ace6_probe_map(physical, bytes);
}

static void
gpu_unmap(__unused void *cookie, uintptr_t address, uint64_t bytes)
{
	ace6_probe_unmap(address, bytes);
}

static int
gpu_read(__unused void *cookie, uintptr_t address, uint32_t *value)
{
	*value = ace6_probe_load(address);
	return 0;
}

static void
gpu_phase(__unused void *cookie, unsigned phase)
{
	hakios_say("ace6-gpu-input: phase=%u (1=cmd-db, 2=guarded-smem, 3=released)\n", phase);
}

static void
gpu_inputs_snapshot(Ace6GpuInputReport *report)
{
	const Ace6GpuInputOps ops = {NULL, gpu_map, gpu_unmap, gpu_read, gpu_phase};
	Ace6GpuInputRun(&ops, &ace6_gpu_cmd_snapshot, report);
	if (gpu_gmu_requested && report->passed) {
		gpu_gmu_votes_ready = !ace6_gmu_votes_prepare(&ace6_gpu_cmd_snapshot, report->soc.soc_code);
	}
	bzero(&ace6_gpu_cmd_snapshot, sizeof(ace6_gpu_cmd_snapshot));

	hakios_say("ace6-gpu-input: cmd-copy=%d resources=%d failed=%u version=%x\n",
	    report->copy_status, report->resources_status, report->resources.failed, report->resources.version);
	hakios_say("ace6-gpu-input: ARC gfx=%x/%u mx=%x/%u cx=%x/%u gmxc=%x/%u gbx=%x/%u BCM sh0=%x mc0=%x acv=%x cn0=%x\n",
	    report->resources.gfx.addr, report->resources.gfx.count, report->resources.mx.addr,
	    report->resources.mx.count, report->resources.cx.addr, report->resources.cx.count,
	    report->resources.gmxc.addr, report->resources.gmxc.count, report->resources.gbx.addr,
	    report->resources.gbx.count, report->resources.sh0.addr, report->resources.mc0.addr,
	    report->resources.acv.addr, report->resources.cn0.addr);
	hakios_say("ace6-gpu-input: soc-status=%u id=%u fmt=%x rev=%x code=%x item=%x/%x\n",
	    report->soc_status, report->soc.id, report->soc.fmt, report->soc.revision,
	    report->soc.soc_code, report->soc.item_offset, report->soc.item_bytes);
	hakios_say("ACE6 GPU INPUT READ %s; maps=%u unmaps=%u reads=%u refused=%u failed=%u\n",
	    report->passed ? "PASS" : "BLOCKED", report->maps, report->unmaps, report->reads,
	    report->refused, report->io_failed);
}

static int
gpu_rsc_lock(__unused void *cookie)
{
	return lck_mtx_try_lock(&hakios_rsc_lock);
}

static void
gpu_rsc_unlock(__unused void *cookie)
{
	lck_mtx_unlock(&hakios_rsc_lock);
}

/* Only DRV2's configuration and the three ACTIVE TCSes lie within this window. */
enum { Ace6GpuRscBytes = 0x1800 };

struct gpu_rsc_access {
	vm_offset_t address;
	unsigned reads, writes, denied;
};

static uint32_t
gpu_rsc_read(void *cookie, uint32_t offset)
{
	struct gpu_rsc_access *access = cookie;
	lck_mtx_assert(&hakios_rsc_lock, LCK_MTX_ASSERT_OWNED);
	if ((offset & 3) || offset >= Ace6GpuRscBytes) {
		access->denied++;
		return UINT32_MAX;
	}
	access->reads++;
	return ace6_probe_load(access->address + offset);
}

static void
gpu_rsc_write(void *cookie, uint32_t offset, uint32_t value)
{
	struct gpu_rsc_access *access = cookie;
	lck_mtx_assert(&hakios_rsc_lock, LCK_MTX_ASSERT_OWNED);
	unsigned kind = Ace6RpmhRegister(&ace6_rpmh_bridge.journal, offset);
	if ((offset & 3) || offset >= Ace6GpuRscBytes || (kind != 1 && kind != 2)) {
		access->denied++;
		return;
	}
	*(volatile uint32_t *)(access->address + offset) = value;
	__asm__ volatile("dsb sy" ::: "memory");
	access->writes++;
}

static void
gpu_rsc_lock_wait(__unused void *cookie, unsigned usec)
{
	assert_wait_timeout((event_t)&ace6_rpmh_bridge, THREAD_UNINT, usec, NSEC_PER_USEC);
	thread_block(THREAD_CONTINUE_NULL);
}

static void
gpu_rsc_delay(__unused void *cookie, unsigned usec)
{
	delay_for_interval(usec, NSEC_PER_USEC);
}

static int
gpu_gx_retain_rails(__unused void *cookie, const uint32_t *addresses, const uint32_t *levels)
{
	if (!gpu_probe_thread(NULL) ||
	    os_atomic_load(&ace6_gpu_probe_state, acquire) != Ace6GpuProbeRunning) {
		return 0;
	}
	struct gpu_rsc_access access = {
		.address = io_map(0x16520000, Ace6GpuRscBytes, VM_WIMG_IO,
		    VM_PROT_READ | VM_PROT_WRITE, true),
	};
	if (!access.address) {
		return 0;
	}
	const Ace6RpmhLockOps lock = {
		.thread_ok = gpu_probe_thread,
		.try_lock = gpu_rsc_lock,
		.unlock = gpu_rsc_unlock,
		.wait = gpu_rsc_lock_wait,
	};
	const Sm8750RpmhIo io = { &access, gpu_rsc_read, gpu_rsc_write, gpu_rsc_delay };
	const Sm8750RpmhCmd commands[] = { { addresses[0], levels[0] }, { addresses[1], levels[1] } };
	Sm8750RpmhResult result;
	int status = Ace6RpmhRun(&ace6_rpmh_bridge, &lock, ace6_rpmh_raw_write, &io,
	    commands, 2, 3, &result);
	bool safe = Ace6RpmhCanReturn(&ace6_rpmh_bridge) && !access.denied &&
	    !ace6_rpmh_bridge.journal.denied;
	if (safe) {
		ace6_probe_unmap(access.address, Ace6GpuRscBytes);
	}
	hakios_say("ace6-gx-rails: rc=%d gmxc=%x/%u gfx=%x/%u restored=%u can-return=%u\n",
	    status, addresses[0], levels[0], addresses[1], levels[1],
	    ace6_rpmh_bridge.journal.restored, safe);
	return !status && safe && ace6_rpmh_bridge.journal.restored;
}

static bool
gpu_rails_probe(const Ace6GpuInputReport *inputs)
{
	const Sm8750RpmhResources *res = &inputs->resources;
	uint32_t mx = 0, cx = 0;
	/* Select from live tables and require the MX/CX pair qualified on PLQ110 in V78. */
	if (!inputs->passed || res->mx.addr != 0x30010 || res->cx.addr != 0x30000 ||
	    Sm8750RpmhArcTop(&res->mx, &mx) || Sm8750RpmhArcTop(&res->cx, &cx) ||
	    mx != 9 || cx != 10 || res->mx.vlvl[mx] != 0x1c0 || res->cx.vlvl[cx] != 0x1e0 ||
	    !gpu_probe_begin()) {
		hakios_say("ACE6 GPU HOST RAILS BLOCKED; input, rail profile or probe unavailable\n");
		return false;
	}

	struct gpu_rsc_access access = {
		.address = io_map(0x16520000, Ace6GpuRscBytes, VM_WIMG_IO,
		    VM_PROT_READ | VM_PROT_WRITE, true),
	};
	Sm8750RpmhResult result = { .tcs = UINT32_MAX };
	int status = Sm8750RpmhIoError;
	bool unmapped = false;
	if (access.address) {
		const Ace6RpmhLockOps lock = {
			.thread_ok = gpu_probe_thread,
			.try_lock = gpu_rsc_lock,
			.unlock = gpu_rsc_unlock,
			.wait = gpu_rsc_lock_wait,
		};
		const Sm8750RpmhIo io = { &access, gpu_rsc_read, gpu_rsc_write, gpu_rsc_delay };
		const Sm8750RpmhCmd commands[] = { { res->mx.addr, mx }, { res->cx.addr, cx } };
		status = Ace6RpmhRun(&ace6_rpmh_bridge, &lock, ace6_rpmh_raw_write, &io,
		    commands, 2, 3, &result);
		if (Ace6RpmhCanReturn(&ace6_rpmh_bridge)) {
			ace6_probe_unmap(access.address, Ace6GpuRscBytes);
			unmapped = true;
		}
	}

	const Ace6RpmhBridge *bridge = &ace6_rpmh_bridge;
	bool safe = Ace6RpmhCanReturn(bridge) && (!access.address || unmapped) &&
	    !access.denied && !bridge->journal.denied;
	bool passed = status == Sm8750RpmhOk && safe && bridge->transactions == 1 &&
	    bridge->restores == 1 && bridge->journal.count == 10 && bridge->journal.triggered;
	os_atomic_store(&ace6_gpu_probe_state, safe ? Ace6GpuProbeIdle : Ace6GpuProbeUnsafe, release);

	hakios_say("ace6-gpu-rails: MX addr=%x hlvl=%u vlvl=%x CX addr=%x hlvl=%u vlvl=%x rc=%d\n",
	    res->mx.addr, mx, res->mx.vlvl[mx], res->cx.addr, cx, res->cx.vlvl[cx], status);
	hakios_say("ace6-gpu-rails: HW=%x CONFIG=%x tcs=%u step=%u status=%x commands=%x/%x polls=%u irq=%x\n",
	    result.hardware, result.config, result.tcs, result.step, result.status,
	    result.command[0], result.command[1], result.polls, result.irq_status);
	hakios_say("ACE6 GPU HOST RAILS %s; transactions=%u restores=%u journal=%u quarantines=%u reads=%u writes=%u denied=%u maps=%u unmaps=%u trigger=%u can-return=%u\n",
	    passed ? "PASS" : "BLOCKED", bridge->transactions, bridge->restores, bridge->journal.count,
	    bridge->quarantines, access.reads, access.writes, access.denied + bridge->journal.denied,
	    access.address != 0, unmapped, bridge->journal.triggered, safe);
	if (!safe) {
		loader_return(); /* The return guard routes an unconfirmed TCS to PSCI reset. */
	}
	return passed;
}

enum {
	Ace6CxAhb = 0x71004,
	Ace6GpuGccLast = 0x71150,
	Ace6CxPllMode = 0x0,
	Ace6CxPllOpmode = 0x4,
	Ace6GpuPllLast = 0x28,
	Ace6GpuCcFirst = 0x9004,
	Ace6CxReset = 0x907c,
	Ace6CxGdscr = 0x9080,
	Ace6CxCfg = 0x9084,
	Ace6CxHwCtrl = 0x9094,
	Ace6CxGmuReset = 0x9314,
	Ace6GpuCcLast = 0x93f0,
	Ace6CxPowerDownComplete = 1u << 15,
};

struct gpu_cx_access {
	vm_offset_t ahb, pll, gds;
	unsigned reads, writes, denied;
};

static int
gpu_cx_read(void *cookie, unsigned block, uint32_t offset, uint32_t *value)
{
	struct gpu_cx_access *access = cookie;
	vm_offset_t address = 0;
	if (block == Ace6CxGcc && offset == Ace6CxAhb) {
		address = access->ahb;
	} else if (block == Ace6CxGpuCc) {
		switch (offset) {
		case Ace6CxPllMode:
		case Ace6CxPllOpmode:
			if (access->pll) {
				address = access->pll + offset;
			}
			break;
		case Ace6CxReset:
		case Ace6CxGdscr:
		case Ace6CxCfg:
		case Ace6CxHwCtrl:
		case Ace6CxGmuReset:
			if (access->gds) {
				address = access->gds + offset - Ace6GpuCcFirst;
			}
			break;
		}
	}
	if (!address) {
		access->denied++;
		return -1;
	}
	*value = ace6_probe_load(address);
	access->reads++;
	return 0;
}

static int
gpu_cx_write(void *cookie, unsigned block, uint32_t offset, uint32_t mask, uint32_t value)
{
	struct gpu_cx_access *access = cookie;
	uint32_t current;
	if (block != Ace6CxGpuCc || offset != Ace6CxGdscr || !mask ||
	    (mask & ~Ace6CxMask) || (mask & ~ace6_cx_lease.owned) ||
	    __atomic_load_n(&ace6_cx_lease.phase, __ATOMIC_ACQUIRE) != 3 ||
	    gpu_cx_read(cookie, block, offset, &current) || current == UINT32_MAX) {
		access->denied++;
		return -1;
	}

	*(volatile uint32_t *)(access->gds + offset - Ace6GpuCcFirst) =
	    (current & ~mask) | (value & mask);
	__asm__ volatile("dsb sy" ::: "memory");
	access->writes++;
	return 0;
}

#include "ace6/GpuSmmu26.inc"
#include "ace6/GpuClockTree26.inc"

static void
gpu_cx_probe(bool rails_ready, bool tree_requested)
{
	if (!rails_ready || !gpu_probe_begin()) {
		hakios_say("ACE6 GPU CX DOMAIN BLOCKED; host rails or probe unavailable\n");
		return;
	}

	const vm_size_t ahb_bytes = (tree_requested ? Ace6GpuGccLast - Ace6CxAhb : 0) + sizeof(uint32_t);
	const vm_size_t pll_bytes = (tree_requested ? Ace6GpuPllLast : Ace6CxPllOpmode) + sizeof(uint32_t);
	const vm_size_t gds_bytes = (tree_requested ? Ace6GpuCcLast : Ace6CxGmuReset) -
	    Ace6GpuCcFirst + sizeof(uint32_t);
	const vm_prot_t clock_prot = VM_PROT_READ | (tree_requested ? VM_PROT_WRITE : 0);
	struct gpu_cx_access access = {
		.ahb = io_map(ACE6_GCC_BASE + Ace6CxAhb, ahb_bytes, VM_WIMG_IO, clock_prot, true),
	};
	int on = Ace6CxPrerequisite, off = Ace6CxPrerequisite;
	bool tree_safe = true;
	uint32_t ahb = 0;
	if (access.ahb && !gpu_cx_read(&access, Ace6CxGcc, Ace6CxAhb, &ahb) &&
	    ahb != UINT32_MAX && (ahb & 1u)) {
		access.pll = io_map(ACE6_GPUCC_BASE, pll_bytes, VM_WIMG_IO, clock_prot, true);
		if (access.pll) {
			/* The CX registers and reset observations share one native page. */
			access.gds = io_map(ACE6_GPUCC_BASE + Ace6GpuCcFirst, gds_bytes, VM_WIMG_IO,
			    VM_PROT_READ | VM_PROT_WRITE, true);
		}
	}
	if (access.gds) {
		const Ace6CxOps ops = {
			.cookie = &access,
			.domain = access.gds,
			.thread_ok = gpu_probe_thread,
			.read = gpu_cx_read,
			.write = gpu_cx_write,
			.delay = gpu_clock_wait,
		};
		on = Ace6CxAcquire(&ace6_cx_lease, &ops, rails_ready);
		if (!on && tree_requested) {
			tree_safe = gpu_tree_cycle(&access);
		}
		/* A failed acquisition can still have request bits to restore. */
		if (tree_safe) {
			off = Ace6CxRelease(&ace6_cx_lease, &ops);
		}
	}

	unsigned maps = !!access.ahb + !!access.pll + !!access.gds;
	unsigned unmaps = 0;
	const Ace6CxLease *lease = &ace6_cx_lease;
	bool safe = tree_safe && Ace6CxCanReturn(lease);
	if (safe) {
		if (access.gds) {
			ace6_probe_unmap(access.gds, gds_bytes);
			unmaps++;
		}
		if (access.pll) {
			ace6_probe_unmap(access.pll, pll_bytes);
			unmaps++;
		}
		if (access.ahb) {
			ace6_probe_unmap(access.ahb, ahb_bytes);
			unmaps++;
		}
	}
	bool passed = on == Ace6CxOk && off == Ace6CxOk && safe &&
	    lease->valid == 7 && lease->restored && lease->power_on_seen &&
	    !access.denied && !lease->quarantines && maps == 3 && unmaps == maps;
	os_atomic_store(&ace6_gpu_probe_state, safe ? Ace6GpuProbeIdle : Ace6GpuProbeUnsafe, release);

	hakios_say("ace6-gpu-cx: AHB=%x CX_RESET=%x GMU_RESET=%x PLL_MODE=%x PLL_OPMODE=%x on=%d release=%d\n",
	    ahb, lease->cx_reset, lease->gmu_reset, lease->pll_mode, lease->pll_opmode, on, off);
	hakios_say("ace6-gpu-cx: GDSCR before=%x on=%x after=%x owned=%x borrowed=%u restored=%u valid=%x\n",
	    lease->before, lease->on, lease->after, lease->last_owned, lease->borrowed,
	    lease->restored, lease->valid);
	hakios_say("ace6-gpu-cx: HW before=%x on=%x CFG after=%x PWR_ON=%u POWER_DOWN_COMPLETE=%u polls=%u\n",
	    lease->hw_before, lease->hw_on, lease->cfg_after, lease->power_on_seen,
	    !!(lease->cfg_after & Ace6CxPowerDownComplete), lease->polls);
	hakios_say("ACE6 GPU CX DOMAIN %s; reads=%u writes=%u denied=%u quarantines=%u maps=%u unmaps=%u can-return=%u\n",
	    passed ? "PASS" : "BLOCKED", access.reads, access.writes, access.denied,
	    lease->quarantines, maps, unmaps, safe);
	if (!safe) {
		if (gpu_cp_post) {
			/* Give the running USB worker time to return the last stage before reset. */
			assert_wait_timeout((event_t)&ace6_gpu_probe_state, THREAD_UNINT, 2, NSEC_PER_SEC);
			thread_block(THREAD_CONTINUE_NULL);
		}
		loader_return();
	}
	if (gpu_cp_post && passed &&
	    __atomic_load_n(&hakios_ace6_gpu_batch_stage, __ATOMIC_ACQUIRE) == Ace6GpuStageGmuCleanup) {
		Ace6GpuBatchStage(Ace6GpuStageComplete);
	}
}

static uintptr_t
gpu_survey_map(void *cookie, __unused unsigned block, uint64_t physical, uint64_t bytes)
{
	return gpu_map(cookie, physical, bytes);
}

static void
gpu_survey_unmap(void *cookie, __unused unsigned block, uintptr_t address, uint64_t bytes)
{
	gpu_unmap(cookie, address, bytes);
}

static int
gpu_survey_read(void *cookie, unsigned block, uintptr_t address, uint32_t offset, uint32_t *value)
{
	if (block == Ace6SurveyRsc) {
		lck_mtx_assert(&hakios_rsc_lock, LCK_MTX_ASSERT_OWNED);
	}
	return gpu_read(cookie, address + offset, value);
}

static void
gpu_power_snapshot(void)
{
	Ace6PowerSurveyReport report;
	const Ace6PowerSurveyOps ops = {
		.lock = gpu_rsc_lock,
		.unlock = gpu_rsc_unlock,
		.map = gpu_survey_map,
		.unmap = gpu_survey_unmap,
		.read32 = gpu_survey_read,
	};
	Ace6PowerSurveyRun(&ops, &report);

	hakios_say("ace6-gpu-survey: RSC id=%x config=%x major=%u ntcs=%u ncmd=%u layout=%u irq-enable=%x irq-status=%x\n",
	    report.rsc_id, report.rsc_config, report.major, report.ntcs, report.ncmd,
	    report.layout_supported, report.irq_enable, report.irq_status);
	if (report.rsc_complete && report.layout_supported) {
		for (unsigned slot = 0; slot < sizeof(report.tcs) / sizeof(report.tcs[0]); slot++) {
			const Ace6SurveyTcs *tcs = &report.tcs[slot];
			hakios_say("ace6-gpu-survey: TCS=%u wait=%x control=%x status=%x enable=%x idle-candidate=%u\n",
			    slot, tcs->wait, tcs->control, tcs->status, tcs->enable, tcs->idle_candidate);
		}
	}
	for (unsigned i = 0; i < report.gcc_count; i++) {
		hakios_say("ace6-gpu-survey: GCC offset=%x value=%x\n", Ace6SurveyGccRegs[i], report.gcc[i]);
	}
	for (unsigned i = 0; i < report.gpucc_count; i++) {
		hakios_say("ace6-gpu-survey: GPUCC offset=%x value=%x\n", Ace6SurveyGpuCcRegs[i], report.gpucc[i]);
	}
	bool passed = report.code == Ace6SurveyComplete &&
	    report.rsc_complete && report.layout_supported &&
	    report.maps == report.unmaps && !report.denied;
	hakios_say("ACE6 GPU POWER SURVEY %s; code=%u phase=%u maps=%u unmaps=%u reads=%u denied=%u lock=%u/%u gcc=%u gpucc=%u skipped-ahb=%u fault=%u/%x\n",
	    passed ? "PASS" : "BLOCKED", report.code, report.phase, report.maps, report.unmaps,
	    report.reads, report.denied, report.lock_acquired, report.lock_released,
	    report.gcc_count, report.gpucc_count, report.gpucc_skipped_ahb_enable_not_observed,
	    report.fault_block, report.fault_offset);
}

void
hakios_ace6_gpu_inputs_init(void)
{
	uint32_t inputs = 0, survey = 0, gmu = 0, clock = 0, rails = 0, cx = 0, tree = 0, boot = 0;
	Ace6GpuInputReport report;

	if (!hakios_board_has(HAKIOS_HAS_GPU_A830)) {
		return;
	}
	PE_parse_boot_argn("ace6_gpu_rails", &rails, sizeof(rails));
	PE_parse_boot_argn("ace6_gmu_boot", &boot, sizeof(boot));
	gpu_gmu_requested = boot == 1;
	uint32_t cp = 0;
	PE_parse_boot_argn("ace6_gpu_cp", &cp, sizeof(cp));
	gpu_cp_requested = gpu_gmu_requested && cp >= 1 && cp <= 4;
	gpu_cp_execute = gpu_cp_requested && cp >= 2;
	gpu_cp_post = gpu_cp_requested && cp >= 3;
	gpu_cp_transfers = gpu_cp_post && cp == 4;
	if (gpu_cp_post) {
		uint32_t usb = 0, trace = 0;
		Ace6GpuBatchStage(Ace6GpuStageInputs);
		if (PE_parse_boot_argn("ace6_usb", &usb, sizeof(usb)) && usb == 1) {
			gpu_batch_trace = PE_parse_boot_argn("ace6_gpu_trace", &trace, sizeof(trace)) && trace == 1;
			assert_wait_timeout((event_t)&ace6_gpu_probe_state, THREAD_UNINT, 3, NSEC_PER_SEC);
			thread_block(THREAD_CONTINUE_NULL);
		}
	}
	if (rails == 1 || (PE_parse_boot_argn("ace6_gpu_inputs", &inputs, sizeof(inputs)) && inputs == 1)) {
		gpu_inputs_snapshot(&report);
	}
	if (PE_parse_boot_argn("ace6_gpu_survey", &survey, sizeof(survey)) && survey == 1) {
		gpu_power_snapshot();
	}
	if (PE_parse_boot_argn("ace6_gpu_clock", &clock, sizeof(clock)) && clock == 1) {
		gpu_clock_probe();
	}
	bool rails_ready = rails == 1 && gpu_rails_probe(&report);
	PE_parse_boot_argn("ace6_gpu_cx", &cx, sizeof(cx));
	PE_parse_boot_argn("ace6_gpu_tree", &tree, sizeof(tree));
	if (cx == 1 || tree == 1) {
		gpu_cx_probe(rails_ready, tree == 1);
	}
	if (PE_parse_boot_argn("ace6_gpu_gmu_probe", &gmu, sizeof(gmu)) && gmu == 1) {
		hakios_ace6_gmu_probe();
	}
}
