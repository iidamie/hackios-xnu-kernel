/* SPDX-License-Identifier: MIT */
#if ACE6_GPU_CP_FIRMWARE
#include "GpuStage26.h"
static Ace6GxLease gx_lease;
static Ace6CpInitLease cp_lease;
static Sm8750RpmhRequest gx_rails;
static bool gx_rails_valid;
static bool cp_memory_checked;
static uint32_t cp_rptr, cp_wptr;
static uint32_t cp_target, cp_shadow, cp_bv_shadow, cp_starts, cp_submissions;
static uint32_t cp_idle_us, cp_route;
static Ace6CpSmmuFaults cp_fault_before, cp_fault_after;
static uint32_t cp_post_image[1024];
static uint32_t cp_memwrite_fence, cp_memwrite_shadow, cp_memwrite_scratch;

enum : unsigned {
	CpTransferCount = 8,
	CpTransferSource = 0x100,
	CpTransferDest = 0x200,
	CpFillWords = CpTransferCount * 4 + 1,
	CpCopyWords = CpTransferCount * 6 + 1,
	CpFillEnd = Ace6MemWriteWords + CpFillWords + 7,
	CpCopyEnd = CpFillEnd + CpCopyWords + 7,
	CpRingWords = A830_GPU_VA_RING_BYTES / sizeof(uint32_t),
};

static uint32_t
cp_transfer_pattern(unsigned index)
{
	return 0x83060000u | (index * 0x111u + 1);
}

// Match A830SelfTest's fixed-address fill and single-dword copy packets.
static int
cp_transfer_packet(bool copy, uint32_t *packet)
{
	unsigned at = 0;
	for (unsigned i = 0; i < CpTransferCount; ++i) {
		const uint64_t source = A830_GPU_VA_SCRATCH + CpTransferSource + i * sizeof(uint32_t);
		const uint64_t dest = A830_GPU_VA_SCRATCH + CpTransferDest + i * sizeof(uint32_t);
		if (AdrenoPM4Type7(copy ? A8XX_PM4_CP_MEM_TO_MEM : A8XX_PM4_CP_MEM_WRITE,
		    copy ? 5 : 3, &packet[at++]) != AdrenoPM4Success) {
			return -1;
		}
		if (copy) {
			packet[at++] = 0;
			packet[at++] = static_cast<uint32_t>(dest);
			packet[at++] = static_cast<uint32_t>(dest >> 32);
		}
		packet[at++] = static_cast<uint32_t>(source);
		packet[at++] = static_cast<uint32_t>(source >> 32);
		if (!copy) {
			packet[at++] = cp_transfer_pattern(i);
		}
	}
	return AdrenoPM4Type7(A8XX_PM4_CP_WAIT_MEM_WRITES, 0, &packet[at]) == AdrenoPM4Success ? 0 : -1;
}

static bool
cp_transfer_ring_matches(const volatile uint32_t *ring, bool copy)
{
	uint32_t expected[CpCopyEnd];
	unsigned end = Ace6MemWriteWords + CpFillWords;
	if (Ace6MemWriteExpected(expected) || cp_transfer_packet(false, expected + Ace6MemWriteWords) ||
	    Ace6CoherenceAppendFence(expected, &end, 2) || end != CpFillEnd) {
		return false;
	}
	if (copy) {
		if (cp_transfer_packet(true, expected + end)) {
			return false;
		}
		end += CpCopyWords;
		if (Ace6CoherenceAppendFence(expected, &end, 3) || end != CpCopyEnd) {
			return false;
		}
	}
	for (unsigned i = 0; i < CpRingWords; ++i) {
		if (ring[i] != (i < end ? expected[i] : 0u)) {
			return false;
		}
	}
	return true;
}

static bool
cp_transfer_scratch_matches(const uint8_t *data, bool copy)
{
	const auto *scratch = reinterpret_cast<const volatile uint32_t *>(data + Ace6CpRanges[5].offset);
	for (unsigned i = 0; i < Ace6CpRanges[5].bytes / sizeof(uint32_t); ++i) {
		const unsigned source_word = i - CpTransferSource / sizeof(uint32_t);
		const unsigned dest_word = i - CpTransferDest / sizeof(uint32_t);
		uint32_t expected = i == 0 ? Ace6MemWriteValue : 0;
		if (source_word < CpTransferCount) {
			expected = cp_transfer_pattern(source_word);
		} else if (copy && dest_word < CpTransferCount) {
			expected = cp_transfer_pattern(dest_word);
		}
		if (scratch[i] != expected) {
			return false;
		}
	}
	return true;
}

static bool
cp_firmware_digest(const uint8_t *image, size_t bytes, const uint8_t (&expected)[32])
{
	uint8_t digest[32];
	NativeAdrenoSha256::hash(image, bytes, digest);
	return memcmp(digest, expected, sizeof(digest)) == 0;
}

#include "GpuZap26.inc"

int
ace6_gpu_cp_geometry(uint32_t *tables, uint32_t *data)
{
	static const uint8_t sqe[] = ACE6_GPU_FW_SQE_SHA256;
	static const uint8_t aqe[] = ACE6_GPU_FW_AQE_SHA256;
	static const uint8_t zap[] = ACE6_GPU_FW_ZAP_SHA256;
	A830ZapImage parsed = {};
	const bool firmware_ok =
	    cp_firmware_digest(ace6_sqe_firmware, sizeof(ace6_sqe_firmware), sqe) &&
	    cp_firmware_digest(ace6_aqe_firmware, sizeof(ace6_aqe_firmware), aqe);
	const bool zap_ok = cp_firmware_digest(ace6_zap_firmware, sizeof(ace6_zap_firmware), zap) &&
	    A830Zap::parseMdt(ace6_zap_firmware, sizeof(ace6_zap_firmware), &parsed) == kIOReturnSuccess;
	hakios_say("ACE6 ZAP PARSE %s; segments=%u span=%x metadata=%u\n",
	    zap_ok ? "PASS" : "BLOCKED", parsed.loads, parsed.span, parsed.metadata_bytes);
	if (!firmware_ok || !gx_rails_valid) {
		hakios_say("ACE6 CP INPUT BLOCKED; microcode=%u rails=%u\n", firmware_ok, gx_rails_valid);
		return -1;
	}
	*tables = Ace6CpTableBytes;
	*data = Ace6CpBackingBytes;
	return 0;
}

int
ace6_gpu_cp_fill(uint8_t *data, uint32_t bytes)
{
	if (bytes != Ace6CpBackingBytes) {
		return -1;
	}
	memset(data, 0, bytes);
	return A830Cp::stageMicrocode(ace6_sqe_firmware, sizeof(ace6_sqe_firmware),
	           data + Ace6CpRanges[0].offset, Ace6CpRanges[0].bytes, nullptr) ||
	       A830Cp::stageMicrocode(ace6_aqe_firmware, sizeof(ace6_aqe_firmware),
	           data + Ace6CpRanges[1].offset, Ace6CpRanges[1].bytes, nullptr);
}

int
ace6_gpu_cp_check(const uint8_t *data, uint32_t bytes)
{
	if (bytes != Ace6CpBackingBytes) {
		return -1;
	}
	uint32_t packet[Ace6MemWriteWords] = {};
	unsigned packet_words = 0;
	const uint32_t ring_offset = Ace6CpRanges[2].offset;
	const bool transfers = cp_lease.command_phase == 2;
	if (cp_lease.exec_required) {
		uint32_t br, bv;
		const auto *memptrs = data + Ace6CpRanges[3].offset;
		memcpy(&br, memptrs + A830_MEMPTRS_RPTR, sizeof(br));
		memcpy(&bv, memptrs + A830_MEMPTRS_BV_RPTR, sizeof(bv));
		packet_words = cp_lease.memwrite.stopped ? Ace6MemWriteWords :
		    cp_lease.secure_done ? 12 : A830_CP_INIT_RING_DWORDS;
		const int packet_rc = cp_lease.memwrite.stopped ? Ace6MemWriteExpected(packet) :
		    cp_lease.secure_done ? Ace6CpSecurePacket(packet) : Ace6CpExecutionPacket(packet);
		if (!cp_lease.exec_done || !cp_lease.stop_done || br != (transfers ? CpCopyEnd : packet_words) ||
		    bv >= A830_GPU_VA_RING_BYTES / 4 || packet_rc) {
			return -1;
		}
		if (cp_lease.memwrite.stopped) {
			uint32_t fence, scratch;
			memcpy(&fence, memptrs + A830_MEMPTRS_FENCE, sizeof(fence));
			memcpy(&scratch, data + Ace6CpRanges[5].offset, sizeof(scratch));
			if (fence != (transfers ? 3u : Ace6MemWriteFence) || scratch != Ace6MemWriteValue) {
				return -1;
			}
		}
		if (transfers && (!cp_transfer_ring_matches(
		    reinterpret_cast<const volatile uint32_t *>(data + ring_offset), true) ||
		    !cp_transfer_scratch_matches(data, true))) {
			return -1;
		}
	}
	const auto aqe_offset = Ace6CpRanges[1].offset;
	for (uint32_t i = 0; i < bytes; ++i) {
		uint8_t expected = 0;
		if (i < sizeof(ace6_sqe_firmware) - A830_FW_HEADER_BYTES) {
			expected = ace6_sqe_firmware[i + A830_FW_HEADER_BYTES];
		} else if (i >= aqe_offset && i - aqe_offset < sizeof(ace6_aqe_firmware) - A830_FW_HEADER_BYTES) {
			expected = ace6_aqe_firmware[i - aqe_offset + A830_FW_HEADER_BYTES];
		} else if (cp_lease.exec_required) {
			const uint32_t pwrup_offset = i - Ace6CpRanges[4].offset;
			if (cp_lease.post.done && pwrup_offset < sizeof(cp_post_image)) {
				expected = reinterpret_cast<const uint8_t *>(cp_post_image)[pwrup_offset];
			} else if ((transfers && (i - ring_offset < Ace6CpRanges[2].bytes ||
			    i - Ace6CpRanges[5].offset < Ace6CpRanges[5].bytes)) || Ace6CpExecutionMutable(i) ||
			    (cp_lease.memwrite.stopped && Ace6MemWriteMutableByte(i))) {
				continue;
			} else if (i - ring_offset < packet_words * sizeof(uint32_t)) {
				expected = reinterpret_cast<const uint8_t *>(packet)[i - ring_offset];
			}
		}
		if (data[i] != expected) {
			hakios_say("ACE6 CP MEMORY BLOCKED; offset=%x got=%x expected=%x\n", i, data[i], expected);
			return -1;
		}
	}
	cp_memory_checked = true;
	return 0;
}

int
ace6_gpu_cp_describe(uint64_t physical, ArmSmmu4KRange *ranges, unsigned capacity, unsigned *count)
{
	if (capacity < sizeof(Ace6CpRanges) / sizeof(Ace6CpRanges[0])) {
		return -1;
	}
	*count = 0;
	for (const auto &range : Ace6CpRanges) {
		ranges[(*count)++] = { range.iova, physical + range.offset, range.bytes, range.permissions, 0, 2 };
	}
	return 0;
}

static int
gx_ready(void *cookie)
{
	const auto &p = static_cast<GmuBootContext *>(cookie)->platform;
	const auto &h = *hakios_ace6_gpu_hfi_report();
	return boot_lease.phase == 1 && boot_lease.step == 27 && boot_lease.protocol_done &&
	       h.phase == 3 && h.vote_enabled && h.sent == 6 && h.acks == 6 && h.votes == 1 &&
	       !h.rc && !h.io_failed && !h.locks && p.cp_ready(p.cookie);
}

static int
gx_quiet(void *)
{
	uint32_t reset = 0;
	auto &s = boot_lease;
	if (s.phase != 1 || s.step != 51 ||
	    Ace6GmuBootRead(&boot_ops, &s, A6GB_REG(A8XX_GMUCX_CM3_SYSRESET), &reset) ||
	    reset != 1 || Ace6GmuBootTcsIdle(&boot_ops, &s)) {
		return 0;
	}
	s.step = 44;
	if (Ace6GmuBootPut(&boot_ops, &s, A6GB_REG(A8XX_GBIF_HALT), 2) ||
	    Ace6GmuBootPoll(&boot_ops, &s, A6GB_REG(A8XX_GBIF_HALT_ACK), 2, 2, 100000, &s.halt_ack)) {
		return 0;
	}
	s.step = 51;
	return 1;
}

static int
gx_retain_rails(void *cookie)
{
	const auto &p = static_cast<GmuBootContext *>(cookie)->platform;
	const uint32_t addresses[] = { gx_rails.cmd[0].addr, gx_rails.cmd[1].addr };
	const uint32_t levels[] = { gx_rails.cmd[0].data, gx_rails.cmd[1].data };
	return gx_rails_valid && p.retain_gx_rails(p.cookie, addresses, levels);
}

static int
gx_read(void *cookie, uint32_t at, uint32_t *value)
{
	const auto &p = static_cast<GmuBootContext *>(cookie)->platform;
	return Ace6GxReadAllowed(at) ? p.read(p.cookie, at, value) : -1;
}

static int
gx_write(void *cookie, uint32_t at, uint32_t value)
{
	const auto &p = static_cast<GmuBootContext *>(cookie)->platform;
	return Ace6GxWriteAllowed(&gx_lease, at, value) ? p.write(p.cookie, at, value) : -1;
}

static int
cp_read(void *cookie, uint32_t reg, uint32_t *value)
{
	const auto &p = static_cast<GmuBootContext *>(cookie)->platform;
	return gx_lease.held_oob && Ace6CpInitReadAllowed(&cp_lease, reg) ?
	       p.read(p.cookie, A6GX_AT(reg), value) : -1;
}

static int
cp_write(void *cookie, uint32_t reg, uint32_t value)
{
	const auto &p = static_cast<GmuBootContext *>(cookie)->platform;
	if (!gx_lease.held_oob || !Ace6CpInitWriteAllowed(&cp_lease, reg, value)) {
		return -1;
	}
	if (reg == A8XX_CP_RB_WPTR && cp_lease.step == 25) {
		const auto *words = reinterpret_cast<const volatile uint32_t *>(p.cp_data + Ace6CpRanges[2].offset);
		if (!zap_session.resident() || !cp_transfer_ring_matches(words, value == CpCopyEnd)) {
			return -1;
		}
	} else if (reg == A8XX_CP_RB_WPTR && cp_lease.step != 23) {
		const auto *words = reinterpret_cast<const volatile uint32_t *>(p.cp_data + Ace6CpRanges[2].offset);
		uint32_t expected[12];
		const bool secure = cp_lease.step == 21;
		if (secure ? (!zap_session.resident() || Ace6CpSecurePacket(expected)) :
		    Ace6CpExecutionPacket(expected)) {
			return -1;
		}
		for (unsigned i = 0; i < value; ++i) {
			if (words[i] != expected[i]) {
				return -1;
			}
		}
	}
	return p.write(p.cookie, A6GX_AT(reg), value);
}

static IOReturn
cp_lpac_route(void *cookie, uint32_t *route)
{
	const auto &p = static_cast<GmuBootContext *>(cookie)->platform;
	return p.cp_smmu_route(p.cookie, route) ? kIOReturnNotReady : kIOReturnSuccess;
}

static int
cp_global_fault(void *cookie, uint32_t *value)
{
	const auto *control = static_cast<const Ace6CpControlOps *>(cookie);
	const auto &p = static_cast<GmuBootContext *>(control->cookie)->platform;
	Ace6CpSmmuFaults fault = {};
	const int rc = p.cp_smmu_faults(p.cookie, &fault);
	*value = fault.global;
	return rc;
}

static int
cp_gmu_fault(void *cookie)
{
	const auto *control = static_cast<const Ace6CpControlOps *>(cookie);
	uint32_t info, init;
	return Ace6CpControlRead(control, &cp_lease, A8XX_GMUCX_GMU2HOST_INTR_INFO, &info) ||
	       Ace6CpControlRead(control, &cp_lease, A8XX_GMUCX_CM3_FW_INIT_RESULT, &init) ||
	       (info & A830_GMU2HOST_CM3_FAULT) || (init & A830_GMU_FW_INIT_NMI_MASK);
}

static int
cp_barrier(void *)
{
	__asm__ volatile("dsb sy" ::: "memory");
	return 0;
}

static NativeAdrenoRingClock
cp_ring_clock(const A830CpIo &io)
{
	return {
		io.cookie, io.now_us,
		[](void *cookie) {
			const auto &ops = *static_cast<const Ace6CpControlOps *>(cookie);
			return ops.delay(ops.cookie, 10);
		},
	};
}

static IOReturn
cp_memwrite(A830Cp &cp, NativeAdrenoRing &ring, const A830CpIo &io,
    const Ace6CpControlOps &control, const uint8_t *data)
{
	uint32_t packet[Ace6MemWriteWords], fence = 0;
	if (Ace6MemWriteExpected(packet) ||
	    Ace6MemWriteBegin(&cp_lease.memwrite, cp_lease.post.done, zap_session.resident(), 1)) {
		return kIOReturnNotReady;
	}
	cp_lease.step = 23;
	const auto submitted = ring.submit(packet + 12, 4, &fence);
	if (Ace6MemWriteSubmitted(&cp_lease.memwrite, submitted, fence, ring.submissions(), ring.writeIndex())) {
		return kIOReturnIOError;
	}
	const auto clock = cp_ring_clock(io);
	if (ring.wait(fence, &clock, 100000, &cp_memwrite_fence) != NativeAdrenoRingFenceComplete ||
	    cp.waitIdle(100000) || Ace6CpControlRead(&control, &cp_lease, A8XX_CP_RB_RPTR, &cp_lease.mw_rptr) ||
	    Ace6CpControlRead(&control, &cp_lease, A8XX_RBBM_INT_0_MASK, &cp_lease.mw_irq_mask) ||
	    Ace6CpControlRead(&control, &cp_lease, A8XX_CP_SCRATCH_GLOBAL(2), &cp_lease.mw_scratch_reg)) {
		return kIOReturnIOError;
	}
	cp_memwrite_shadow = ring.memptrs()[A830_MEMPTRS_RPTR / 4];
	cp_memwrite_scratch = *reinterpret_cast<const volatile uint32_t *>(data + Ace6CpRanges[5].offset);
	if (cp_lease.mw_irq_mask || cp_lease.mw_scratch_reg != fence ||
	    Ace6MemWriteCompleted(&cp_lease.memwrite, 1, ring.completedFence(), cp_memwrite_fence,
	    cp_lease.mw_rptr, cp_memwrite_shadow, ring.memptrs()[A830_MEMPTRS_BV_RPTR / 4], cp_memwrite_scratch)) {
		return kIOReturnIOError;
	}
	cp_lease.step = 30;
	return kIOReturnSuccess;
}

static IOReturn
cp_run_transfers(A830Cp &cp, NativeAdrenoRing &ring, const A830CpIo &io,
    const Ace6CpControlOps &control, const uint8_t *data)
{
	if (!cp_lease.memwrite.completed || !zap_session.resident()) {
		return kIOReturnNotReady;
	}
	const auto clock = cp_ring_clock(io);
	cp_lease.command_phase = 1;
	cp_lease.step = 25;
	for (unsigned submission = 0; submission < 2; ++submission) {
		const bool copy = submission == 1;
		const unsigned target = copy ? CpCopyEnd : CpFillEnd;
		const unsigned sequence = submission + 2;
		uint32_t packet[CpCopyWords], fence = 0, observed = 0, rptr, irq_mask, scratch_reg;
		Ace6GpuBatchStage(copy ? Ace6GpuStageCpCopy : Ace6GpuStageCpFill);
		if (cp_transfer_packet(copy, packet)) {
			return kIOReturnIOError;
		}
		cp_lease.command_target = target;
		cp_lease.command_armed = 1;
		const auto rc = ring.submit(packet, copy ? CpCopyWords : CpFillWords, &fence);
		cp_lease.command_armed = 0;
		if (rc || fence != sequence || ring.submissions() != sequence + 2 ||
		    ring.writeIndex() != target ||
		    ring.wait(fence, &clock, 100000, &observed) != NativeAdrenoRingFenceComplete ||
		    observed != sequence || ring.completedFence() != sequence || cp.waitIdle(100000) ||
		    Ace6CpControlRead(&control, &cp_lease, A8XX_CP_RB_RPTR, &rptr) || rptr != target ||
		    Ace6CpControlRead(&control, &cp_lease, A8XX_RBBM_INT_0_MASK, &irq_mask) || irq_mask ||
		    Ace6CpControlRead(&control, &cp_lease, A8XX_CP_SCRATCH_GLOBAL(2), &scratch_reg) ||
		    scratch_reg != sequence || ring.memptrs()[A830_MEMPTRS_RPTR / 4] != target ||
		    ring.memptrs()[A830_MEMPTRS_BV_RPTR / 4] >= CpRingWords ||
		    cp_barrier(nullptr) || !cp_transfer_scratch_matches(data, copy)) {
			return kIOReturnIOError;
		}
		cp_lease.command_goal_fence = fence;
		hakios_say("ace6-cp: %s fence=%u rptr=%u words=%u\n",
		    copy ? "copy" : "fill", fence, rptr, CpTransferCount);
	}
	cp_lease.command_drained = 1;
	cp_lease.step = 30;
	return kIOReturnSuccess;
}

static IOReturn
cp_post_run(A830Cp &cp, NativeAdrenoRing &ring, const A830CpIo &io,
    const Ace6CpControlOps &control, const Ace6GmuBootPlatform &p)
{
	Ace6GpuBatchStage(Ace6GpuStageZapAuth);
	if (!gx_lease.held_oob || !p.cp_ready(p.cookie) ||
	    zap_session.authenticate(ace6_zap_firmware, sizeof(ace6_zap_firmware), p.zap_ops, &zap_region, 1) ||
	    Ace6CpSecureBegin(&cp_lease, zap_session.resident())) {
		return Ace6CpInitBad(&cp_lease, 24);
	}
	Ace6GpuBatchStage(Ace6GpuStageSecureExit);
	auto rc = cp.exitSecure(200000);
	if (Ace6CpSecureComplete(&cp_lease, rc, cp.record().secure_exits, ring.submissions(),
	    ring.writeIndex(), ring.memptrs()[A830_MEMPTRS_RPTR / 4]) ||
	    cp_lease.secure_rptr != 12 || cp_lease.secure_bv >= A830_GPU_VA_RING_BYTES / 4 ||
	    Ace6CpPostBegin(&cp_lease, zap_session.resident())) {
		return Ace6CpInitBad(&cp_lease, 24);
	}
	Ace6GpuBatchStage(Ace6GpuStagePostConfig);
	auto *pwrup = p.cp_data + Ace6CpRanges[4].offset;
	rc = cp.programGmemProtect();
	if (!rc) {
		rc = Ace6CpPostVerifyGmem(&io, &cp_lease.post.gmem);
	}
	if (!rc) {
		rc = cp.patchPwrup(pwrup);
	}
	if (!rc && !Ace6CpPostExpected(&cp_lease.post, cp_post_image)) {
		const auto *expected = reinterpret_cast<const uint8_t *>(cp_post_image);
		const auto *actual = static_cast<const volatile uint8_t *>(pwrup);
		while (cp_lease.post.checked < sizeof(cp_post_image) &&
		    actual[cp_lease.post.checked] == expected[cp_lease.post.checked]) {
			++cp_lease.post.checked;
		}
		cp_lease.post.page_hash = Ace6CpPostHash(expected, sizeof(cp_post_image));
	}
	if (Ace6CpPostComplete(&cp_lease, rc)) {
		return kIOReturnIOError;
	}
	Ace6GpuBatchStage(Ace6GpuStageMemWrite);
	rc = cp_memwrite(cp, ring, io, control, p.cp_data);
	if (!rc && p.cp_transfers) {
		rc = cp_run_transfers(cp, ring, io, control, p.cp_data);
	}
	return rc ? Ace6CpInitBad(&cp_lease, 29) : kIOReturnSuccess;
}

static int
gx_cp_run(GmuBootContext *ctx)
{
	Ace6GpuBatchStage(Ace6GpuStageCpSetup);
	const Ace6GxOps gx = { ctx, gx_ready, gx_quiet, gx_retain_rails, gx_read, gx_write, boot_now, boot_delay };
	gx_lease.hold_oob = 1;
	if (Ace6GxStart(&gx, &gx_lease) || Ace6CpInitBegin(&cp_lease, gx_lease.held_oob)) {
		return -1;
	}
	Ace6CpControlOps control = { ctx, cp_read, cp_write, cp_barrier, boot_now, boot_delay };
	const A830CpIo io = {
		&control,
		[](void *p, uint32_t r, uint32_t v) {
			const auto *ops = static_cast<const Ace6CpControlOps *>(p);
			if (r == A8XX_CP_RB_WPTR && cp_lease.step == 23) {
				const auto &platform = static_cast<GmuBootContext *>(ops->cookie)->platform;
				const auto *words = reinterpret_cast<const volatile uint32_t *>(
				    platform.cp_data + Ace6CpRanges[2].offset);
				if (!zap_session.resident() ||
				    Ace6MemWriteKick(&cp_lease.memwrite, words, A830_GPU_VA_RING_BYTES / 4, v)) {
					return Ace6CpInitBad(&cp_lease, 29);
				}
				const int status = Ace6CpControlWrite(ops, &cp_lease, r, v);
				return Ace6MemWriteKickResult(&cp_lease.memwrite, status);
			}
			return Ace6CpControlWrite(ops, &cp_lease, r, v);
		},
		[](void *p, uint32_t r, uint32_t *v) {
			return Ace6CpControlRead(static_cast<const Ace6CpControlOps *>(p), &cp_lease, r, v);
		},
		[](void *p) { return Ace6CpControlBarrier(static_cast<const Ace6CpControlOps *>(p), &cp_lease); },
		[](void *p, uint32_t us) {
			const auto &ops = *static_cast<const Ace6CpControlOps *>(p);
			if (ops.delay(ops.cookie, us)) {
				Ace6CpInitBad(&cp_lease, 8);
			}
		},
		nullptr,
		[](void *p) {
			const auto &ops = *static_cast<const Ace6CpControlOps *>(p);
			return ops.now(ops.cookie);
		},
		nullptr, nullptr,
	};
	// The outer GPU probe owns the aperture throughout this synchronous call.
	NativeAdrenoRing ring;
	A830Cp cp;
	const NativeAdrenoRingIo ring_io = {
		io.cookie, io.write32, io.read32, io.barrier, &control,
		[](void *cookie, int clear, uint32_t *value) {
			return clear ? -1 : Ace6CpControlRead(static_cast<const Ace6CpControlOps *>(cookie),
			    &cp_lease, A8XX_GMUAO_AHB_FENCE_STATUS, value);
		},
		io.sleep_us,
	};
	const NativeAdrenoRingCache cache = {};
	const auto &p = ctx->platform;
	const A830CpSmmu smmu = { ctx, cp_lpac_route, [](void *) {} };
	const A830CpHealth health = { &control, cp_global_fault, cp_gmu_fault };
	IOReturn rc = ring.attach(&ring_io, &cache, p.cp_data + Ace6CpRanges[2].offset,
	    Ace6CpRanges[2].bytes, Ace6CpRanges[2].iova, p.cp_data + Ace6CpRanges[3].offset,
	    Ace6CpRanges[3].bytes, Ace6CpRanges[3].iova);
	if (!rc) {
		rc = cp.attach(&io, &ring, p.cp_execute ? &smmu : nullptr);
	}
	if (!rc) {
		auto config = A830HwInitDefaults();
		config.ubwc_mode = 5;
		config.highest_bank_bit = 16;
		config.min_access_length = 32;
		rc = cp.hwInit(config);
	}
	if (!Ace6CpInitComplete(&cp_lease, rc) && !Ace6CpSetupBegin(&cp_lease)) {
		rc = cp.loadMicrocode(A830_GPU_VA_SQE, A830_GPU_VA_AQE);
		if (!Ace6CpMicrocodeComplete(&cp_lease, rc)) {
			rc = cp.startRing(A830_GPU_VA_RING, A830_GPU_VA_RING_BYTES, A830_GPU_VA_MEMPTRS);
			Ace6CpRingComplete(&cp_lease, rc);
		}
	}
	cp_rptr = cp.record().rptr_at_start;
	cp_wptr = cp.record().wptr_at_start;
	if (p.cp_execute) {
		Ace6GpuBatchStage(Ace6GpuStageMeInit);
		if (Ace6CpExecutionBegin(&cp_lease)) {
			return -1;
		}
		cp.setHealth(&health);
		rc = p.cp_smmu_faults(p.cookie, &cp_fault_before) ? kIOReturnIOError :
		    cp.startCp(A830_GPU_VA_PWRUP, &cp_target);
		cp_shadow = ring.memptrs()[A830_MEMPTRS_RPTR / 4];
		cp_bv_shadow = ring.memptrs()[A830_MEMPTRS_BV_RPTR / 4];
		cp_starts = cp.record().cp_starts;
		cp_submissions = ring.submissions();
		cp_idle_us = cp.record().idle_us;
		cp_route = cp.record().lpac_route;
		if (!rc && (p.cp_smmu_faults(p.cookie, &cp_fault_after) ||
		    (cp_fault_after.global & ~cp_fault_before.global) ||
		    (cp_fault_after.cb0 & ~cp_fault_before.cb0) ||
		    (cp_fault_after.cb2 & ~cp_fault_before.cb2))) {
			rc = kIOReturnIOError;
		}
		if (Ace6CpExecutionComplete(&cp_lease, rc, cp_starts, cp_submissions, cp_target, cp_shadow)) {
			rc = kIOReturnIOError;
		}
	}
	if (!rc && p.zap_ops) {
		rc = cp_post_run(cp, ring, io, control, p);
		if (!rc && (p.cp_smmu_faults(p.cookie, &cp_fault_after) ||
		    (cp_fault_after.global & ~cp_fault_before.global) ||
		    (cp_fault_after.cb0 & ~cp_fault_before.cb0) ||
		    (cp_fault_after.cb2 & ~cp_fault_before.cb2))) {
			rc = Ace6CpInitBad(&cp_lease, 29);
		}
	}
	const auto &f = cp.failure();
	hakios_say("ace6-cp: rc=%x step=%x reason=%u reg=%llx value=%llx expected=%llx\n",
	    static_cast<unsigned>(rc), f.step, f.reason, f.reg, f.value, f.expect);
	if (rc) {
		return -1;
	}
	Ace6GpuBatchStage(Ace6GpuStageCpStop);
	if (Ace6CpInitStop(&control, &cp_lease)) {
		return -1;
	}
	Ace6GpuBatchStage(Ace6GpuStagePasShutdown);
	if (p.zap_ops &&
	    (Ace6MemWriteStopped(&cp_lease.memwrite, 1, cp_lease.stop_done, cp_lease.gx_ack,
	    cp_lease.client_ack, cp_lease.arb_ack, !cp_lease.mw_irq_mask) ||
	    zap_session.shutdown(p.zap_ops, cp_lease.stop_done) || !zap_can_return())) {
		return -1;
	}
	if (ring.detach() || p.close_cp_mmio(p.cookie) ||
	    Ace6GxReleaseHeldOob(&gx, &gx_lease, cp_lease.stop_done)) {
		return -1;
	}
	if (cp_lease.command_phase == 1) {
		cp_lease.command_phase = 2;
	}
	return Ace6CpInitFinish(&cp_lease, 1, gx_lease.request_cleared);
}

static int
gx_cp_stop(GmuBootContext *ctx)
{
	const Ace6GxOps gx = { ctx, gx_ready, gx_quiet, gx_retain_rails, gx_read, gx_write, boot_now, boot_delay };
	if (!Ace6CpInitCanPowerDown(&cp_lease) || Ace6GxStop(&gx, &gx_lease)) {
		return -1;
	}
	boot_lease.step = 52;
	if (Ace6GmuBootPut(&boot_ops, &boot_lease, A6GB_REG(A8XX_GBIF_HALT), 0)) {
		return -1;
	}
	boot_lease.step = 51;
	return 0;
}
#else
int ace6_gpu_zap_authorize(const uint64_t [8]) { return 0; }
void ace6_gpu_zap_observe(const uint64_t [8]) {}
int ace6_gpu_cp_geometry(uint32_t *, uint32_t *) { return -1; }
int ace6_gpu_cp_fill(uint8_t *, uint32_t) { return -1; }
int ace6_gpu_cp_check(const uint8_t *, uint32_t) { return -1; }
int ace6_gpu_cp_describe(uint64_t, ArmSmmu4KRange *, unsigned, unsigned *) { return -1; }
#endif
