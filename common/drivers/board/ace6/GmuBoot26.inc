/* SPDX-License-Identifier: MIT */
#if ACE6_GMU_PROBE_HAS_FIRMWARE
struct GmuBootContext {
	Ace6GmuBootPlatform platform;
	const Ace6GmuImage *image;
	uint8_t *data;
	uint32_t bytes;
};

static Ace6GmuBootLease boot_lease;
static Ace6GmuBootOps boot_ops;
static uint64_t boot_now(void *);
static int boot_delay(void *, uint32_t);
#endif
#include "GpuCp26.inc"
#include "GpuStage26.h"

#if ACE6_GMU_PROBE_HAS_FIRMWARE
static Ace6GmuLiveMemory boot_memory;
static A830VoteTables boot_votes;
static bool boot_votes_ready;
static GmuBootContext boot_context;

extern "C" const void *
hakios_ace6_gpu_hfi_tables(void)
{
	return boot_votes_ready ? &boot_votes : nullptr;
}

int
ace6_gmu_votes_prepare(const Sm8750CmdDb *db, uint32_t soc_code)
{
	if (!db || prepare_image()) {
		return -1;
	}
	Adreno830Board board = {};
	Ace6GpuFillVoteInputs(board);
	const A830VoteInputs inputs = { A830VotesNoFuse, soc_code, 0, A830VotesFullTable };
	const auto rc = A830Votes::build(*db, board, inputs, &boot_votes);
	boot_votes_ready = rc == kIOReturnSuccess;
#if ACE6_GPU_CP_FIRMWARE
	Sm8750RpmhResources resources = {};
	gx_rails_valid = boot_votes_ready && !Sm8750RpmhResourcesParse(db, &resources) &&
	    !Ace6GxRailPlan(&resources, &gx_rails) && gx_rails.count == 2 && gx_rails.wait_mask == 3 &&
	    gx_rails.cmd[0].addr == 0x300d0 && gx_rails.cmd[0].data == 15 &&
	    gx_rails.cmd[1].addr == 0x30050 && gx_rails.cmd[1].data == 15;
#endif
	hakios_say("ace6-gmu-votes: rc=%x step=%u gx=%u cx=%u ddr=%u initial=%u\n",
	    static_cast<unsigned>(rc), boot_votes.error_step, boot_votes.gx_count,
	    boot_votes.cx_count, boot_votes.ddr_levels, boot_votes.initial);
	return boot_votes_ready ? 0 : -1;
}

static int
boot_memory_op(void *cookie, unsigned op)
{
#if ACE6_GPU_CP_FIRMWARE
	if (op == 4) {
		return gx_cp_run(static_cast<GmuBootContext *>(cookie));
	}
	if (op == 5) {
		return gx_cp_stop(static_cast<GmuBootContext *>(cookie));
	}
#endif
	const auto &ctx = *static_cast<const GmuBootContext *>(cookie);
	const auto *g = ctx.image;
	if (op == 3) {
		Ace6GpuBatchStage(Ace6GpuStageGmuHfi);
		return hakios_ace6_gpu_hfi_run();
	}
	if (op == 1) {
		uint32_t offset = 0;
		if (boot_memory.armed || !Ace6GmuOffset(g, A830_GMU_VA_HFI, 16384, &offset) ||
		    hakios_ace6_gpu_hfi_initialize(ctx.data + offset, g->hfi)) {
			return -1;
		}
		for (unsigned i = 0; i < g->regions; i++) {
			const auto &region = g->region[i];
			boot_memory.before[i] = Ace6GmuMemoryCrc(ctx.data + region.offset, region.bytes);
		}
		__asm__ volatile("dsb sy" ::: "memory");
		boot_memory.armed = 1;
		return 0;
	}
	if (op != 2 || !boot_memory.armed || boot_memory.quiesced) {
		return -1;
	}
	/* V92 proves reset, RSCC sleep, GBIF halt and idle TCSs before this read. */
	__asm__ volatile("dsb sy" ::: "memory");
	if (Ace6GmuPaddingCheck(g, ctx.data, ctx.bytes, &boot_memory.padding_checked)) {
		return -1;
	}
	for (unsigned i = 0; i < g->regions; i++) {
		const auto &region = g->region[i];
		boot_memory.after[i] = Ace6GmuMemoryCrc(ctx.data + region.offset, region.bytes);
		if (boot_memory.after[i] != boot_memory.before[i]) {
			boot_memory.changed |= 1u << i;
		}
	}
	boot_memory.quiesced = 1;
	return 0;
}

static int
boot_idle(void *cookie)
{
	const auto &p = static_cast<GmuBootContext *>(cookie)->platform;
	return p.idle(p.cookie);
}

static int
boot_read(void *cookie, uint32_t offset, uint32_t *value)
{
	const auto &p = static_cast<GmuBootContext *>(cookie)->platform;
	return Ace6GmuBootReadAllowed(offset) ? p.read(p.cookie, offset, value) : -1;
}

static int
boot_write(void *cookie, uint32_t offset, uint32_t value)
{
	const auto &p = static_cast<GmuBootContext *>(cookie)->platform;
	return Ace6GmuBootWriteAllowed(&boot_lease, offset, value) ?
	       p.write(p.cookie, offset, value) : -1;
}

static uint64_t
boot_now(void *cookie)
{
	const auto &p = static_cast<GmuBootContext *>(cookie)->platform;
	return p.now(p.cookie);
}

static int
boot_delay(void *cookie, uint32_t usec)
{
	const auto &p = static_cast<GmuBootContext *>(cookie)->platform;
	return p.delay(p.cookie, usec);
}

static int
hfi_read(void *, uint32_t offset, uint32_t *value)
{
	return boot_lease.phase == 1 && boot_lease.step == 26 ?
	       Ace6GmuBootRead(&boot_ops, &boot_lease, offset, value) : -1;
}

static int
hfi_write(void *, uint32_t offset, uint32_t value)
{
	return boot_lease.phase == 1 && boot_lease.step == 26 ?
	       Ace6GmuBootPut(&boot_ops, &boot_lease, offset, value) : -1;
}

int
ace6_gmu_boot_run(const Ace6GmuBootPlatform *platform, const Ace6GmuImage *g,
    uint8_t *data, uint32_t bytes, unsigned *device_wrote)
{
	Ace6GpuBatchStage(Ace6GpuStageGmu);
	if (!boot_votes_ready || !Ace6GmuImageValid(g) || g->data_bytes != bytes ||
	    g->hfi != 0x20070001 || hakios_ace6_gpu_hfi_initial_vote_enable()) {
		return 0;
	}
	boot_context = { *platform, g, data, bytes };
	boot_ops = { &boot_context, boot_idle, boot_read, boot_write, boot_now, boot_delay, boot_memory_op };
	const Ace6HfiOps hfi = { &boot_context, hfi_read, hfi_write, boot_now, boot_delay };
	if (hakios_ace6_gpu_hfi_bind(&hfi)) {
		return 0;
	}
	boot_lease.protocol_enabled = 1;
	boot_lease.cycle_enabled = 1;
#if ACE6_GPU_CP_FIRMWARE
	boot_lease.gx_enabled = platform->cp_data && gx_rails_valid;
#endif
	(void)Ace6GmuBootRun(&boot_ops, &boot_lease);
	if (!Ace6GmuBootStopped(&boot_lease) && !Ace6GmuBootCanReturn(&boot_lease)) {
		return -1;
	}
	*device_wrote = boot_memory.quiesced;
	Ace6GpuBatchStage(Ace6GpuStageGmuCleanup);
	hakios_ace6_gpu_hfi_stop();
	return 0;
}

int
ace6_gmu_boot_finish(void)
{
	if (Ace6GmuBootStopped(&boot_lease)) {
		if (Ace6GmuBootFinish(&boot_ops, &boot_lease)) {
			return -1;
		}
		__atomic_store_n(&boot_lease.phase, 0, __ATOMIC_RELEASE);
	}
	boot_context = {};
	return Ace6GmuBootCanReturn(&boot_lease) && hakios_ace6_gpu_hfi_can_return() ? 0 : -1;
}

int
ace6_gpu_gx_finish(void)
{
#if ACE6_GPU_CP_FIRMWARE
	if (gx_lease.stopped && Ace6GxFinish(&gx_lease)) {
		return -1;
	}
	if (cp_lease.memwrite.stopped &&
	    Ace6MemWriteRetired(&cp_lease.memwrite, 1, cp_memory_checked, 1)) {
		return -1;
	}
	if (cp_lease.command_phase == 2 && cp_memory_checked) {
		cp_lease.command_phase = 3;
	}
	return Ace6GxCanReturn(&gx_lease) && Ace6CpInitCanReturn(&cp_lease) &&
	    Ace6MemWriteCanReturn(&cp_lease.memwrite) && zap_can_return() ? 0 : -1;
#else
	return 0;
#endif
}

void
ace6_gmu_boot_report(unsigned maps, unsigned unmaps)
{
	const auto &s = boot_lease;
	const auto &h = *hakios_ace6_gpu_hfi_report();
	hakios_say("ace6-gmu-boot: rc=%u stop=%u step=%u phase=%u configs=%u init=%x hfi=%x reset=%u gx=%x halt=%x tcs=%x\n",
	    s.code, s.stop_code, s.step, s.phase, s.configs, s.init_result, s.hfi_status,
	    s.reset, s.gx, s.halt_ack, s.tcs_idle);
	hakios_say("ace6-gmu-boot: last=%x got=%x expected=%x init-us=%u hfi-us=%u denied=%u quarantine=%u maps=%u unmaps=%u\n",
	    s.last_offset, s.last_value, s.expected, s.init_us, s.hfi_us, s.denied,
	    s.quarantines, maps, unmaps);
	hakios_say("ace6-gmu-hfi: rc=%x step=%u reason=%u sent=%u acks=%u stale=%u vote=%u/%u/%u\n",
	    h.rc, h.step, h.reason, h.sent, h.acks, h.stale_acks, h.votes, h.vote_level, h.vote_bus);
	hakios_say("ace6-gmu-rscc: done=%u wake-ack=%x awake-seq=%x sleep-status=%x changed=%x padding=%u\n",
	    s.cycle_completed, s.cycle_wake_ack, s.cycle_awake_seq, s.cycle_final_status,
	    boot_memory.changed, boot_memory.padding_checked);
	const bool passed = !s.code && !s.stop_code && !s.denied && s.init_done && s.hfi_done &&
	    s.protocol_done && s.cycle_completed && s.completed && h.acks == 6 && h.votes == 1 &&
	    boot_memory.quiesced && maps == 5 && unmaps == maps && Ace6GmuBootCanReturn(&s);
	hakios_say("ACE6 GMU BOOT %s; HFI and RSCC cycle with bounded stop\n", passed ? "PASS" : "BLOCKED");
#if ACE6_GPU_CP_FIRMWARE
	if (s.gx_enabled) {
		hakios_say("ACE6 GX POWER %s; code=%u step=%u ack=%x status=%x cfg=%x rails=%u cleared=%u\n",
		    gx_lease.finished ? "PASS" : "BLOCKED", gx_lease.code, gx_lease.step, gx_lease.ack_received,
		    gx_lease.gx_status, gx_lease.cfg_after, gx_lease.rails_retained, gx_lease.request_cleared);
		const bool cp_passed = cp_lease.phase == 2 && cp_lease.stop_done && cp_lease.ring_done &&
		    cp_memory_checked && !cp_lease.denied && !cp_rptr && !cp_wptr;
		hakios_say("ACE6 CP COLD SETUP %s; code=%u step=%u init=%u setup=%u rptr=%u wptr=%u gx-ack=%x client=%x arb=%x memory=%u\n",
		    cp_passed ? "PASS" : "BLOCKED", cp_lease.code, cp_lease.step, cp_lease.init_index,
		    cp_lease.setup_index, cp_rptr, cp_wptr, cp_lease.gx_ack, cp_lease.client_ack,
		    cp_lease.arb_ack, cp_memory_checked);
		if (cp_lease.exec_required) {
			hakios_say("ACE6 CP ME_INIT %s; starts=%u submissions=%u target=%u rptr=%u br=%u bv=%u kick=%u idle-us=%u lpac=%x sgfsr=%x/%x cb0=%x/%x cb2=%x/%x\n",
			    cp_passed && cp_lease.exec_done ? "PASS" : "BLOCKED", cp_starts,
			    cp_submissions, cp_target, cp_lease.exec_rptr, cp_shadow, cp_bv_shadow,
			    cp_lease.exec_wptr_writes, cp_idle_us, cp_route,
			    cp_fault_before.global, cp_fault_after.global, cp_fault_before.cb0,
			    cp_fault_after.cb0, cp_fault_before.cb2, cp_fault_after.cb2);
		}
		if (zap_session.report()->phase) {
			zap_report();
			hakios_say("ACE6 CP SECURE EXIT %s; target=12 rptr=%u bv=%u kicks=%u\n",
			    cp_passed && cp_lease.secure_done ? "PASS" : "BLOCKED",
			    cp_lease.secure_rptr, cp_lease.secure_bv, cp_lease.secure_wptr_writes);
			hakios_say("ACE6 CP POST CONFIG %s; gmem=%x samples=%u checked=%u hash=%x\n",
			    cp_passed && cp_lease.post.done ? "PASS" : "BLOCKED",
			    cp_lease.post.gmem, cp_lease.post.samples, cp_lease.post.checked, cp_lease.post.page_hash);
			hakios_say("ACE6 CP MEM_WRITE %s; rptr=%u br=%u fence=%u scratch=%x kicks=%u retired=%u\n",
			    cp_passed && cp_lease.memwrite.retired ? "PASS" : "BLOCKED", cp_lease.mw_rptr,
			    cp_memwrite_shadow, cp_memwrite_fence, cp_memwrite_scratch, cp_lease.memwrite.kicks,
			    cp_lease.memwrite.retired);
			if (cp_lease.command_phase) {
				hakios_say("ACE6 CP TRANSFERS %s; fence=%u rptr=%u words=%u retired=%u\n",
				    cp_passed && cp_lease.command_phase == 3 ? "PASS" : "BLOCKED",
				    cp_lease.command_goal_fence, cp_lease.command_target, CpTransferCount,
				    cp_lease.command_phase == 3);
			}
		}
	}
#endif
}
#else
int ace6_gmu_votes_prepare(const Sm8750CmdDb *, uint32_t) { return -1; }
int ace6_gmu_boot_run(const Ace6GmuBootPlatform *, const Ace6GmuImage *, uint8_t *, uint32_t, unsigned *) { return 0; }
int ace6_gmu_boot_finish(void) { return 0; }
int ace6_gpu_gx_finish(void) { return 0; }
void ace6_gmu_boot_report(unsigned, unsigned) {}
#endif
