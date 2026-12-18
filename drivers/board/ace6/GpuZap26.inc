/* SPDX-License-Identifier: MIT */
/* The board allocates one native page. PAS retains exclusive ownership
 * between seal and a completed shutdown, including ambiguous failures. */
class Ace6ZapMetadata26 final {
	A830ZapImage image_{};
	uint8_t *page_ = nullptr;
	uint64_t physical_ = 0;
	uint32_t phase_ = 0;

	IOReturn release()
	{
		ace6_gpu_zap_free(page_, physical_);
		page_ = nullptr;
		physical_ = 0;
		phase_ = 3;
		return kIOReturnSuccess;
	}

public:
	IOReturn prepare(const uint8_t *fw, size_t bytes)
	{
		if (phase_ || page_) {
			return kIOReturnBusy;
		}
		static const uint8_t digest[] = ACE6_GPU_FW_ZAP_SHA256;
		if (bytes != ACE6_GPU_FW_ZAP_BYTES || !cp_firmware_digest(fw, bytes, digest) ||
		    A830Zap::parseMdt(fw, bytes, &image_) || image_.metadata_bytes != 4044 ||
		    image_.span != 4096 || image_.loads != 1 || !image_.relocatable) {
			return kIOReturnUnsupported;
		}
		page_ = ace6_gpu_zap_alloc(&physical_);
		if (!page_) {
			return kIOReturnNoMemory;
		}
		size_t built = 0;
		if (A830Zap::buildMetadata(image_, page_, 16384, &built) || built != image_.metadata_bytes) {
			release();
			return kIOReturnIOError;
		}
		__asm__ volatile("dsb sy" ::: "memory");
		phase_ = 1;
		return kIOReturnSuccess;
	}

	uint32_t phase() const { return phase_; }
	uint64_t physical() const { return physical_; }
	const A830ZapImage *image() const { return phase_ == 1 ? &image_ : nullptr; }
	bool canReturn() const { return (phase_ == 0 || phase_ == 3) && !page_; }

	IOReturn cancel()
	{
		return phase_ == 1 ? release() : kIOReturnNotReady;
	}

	IOReturn sealForPas()
	{
		if (phase_ != 1 || !page_ || !physical_) {
			return kIOReturnNotReady;
		}
		phase_ = 2;
		return kIOReturnSuccess;
	}

	IOReturn failedPas()
	{
		phase_ = 4;
		return kIOReturnIOError;
	}

	IOReturn releaseAfterPasShutdown(const Sm8750SmcResult &auth, const Sm8750SmcResult &stop)
	{
		if (phase_ != 2 || auth.fid != SM8750_SCM_PAS_AUTH_AND_RESET ||
		    stop.fid != ACE6_ZAP_PAS_SHUTDOWN || auth.status || stop.status ||
		    auth.x0 || stop.x0 || static_cast<uint32_t>(auth.x1) || static_cast<uint32_t>(stop.x1)) {
			return failedPas();
		}
		return release();
	}
};

static Ace6ZapSessionWithMetadata<Ace6ZapMetadata26> zap_session;

static const Ace6ZapRegionOps zap_region = {
	nullptr,
	[](void *, uint64_t phys, uint64_t bytes, volatile uint8_t **out) -> IOReturn {
		Ace6GpuBatchStage(Ace6GpuStageZapMap);
		uint64_t va = 0;
		if (phys != UINT64_C(0x9b09a000) || bytes != 4096 ||
		    hakios_ace6_zap_window_open(&va) || !va || (va & 16383)) {
			return kIOReturnNoMemory;
		}
		*out = reinterpret_cast<volatile uint8_t *>(va);
		Ace6GpuBatchStage(Ace6GpuStageZapLoad);
		return kIOReturnSuccess;
	},
	[](void *) {
		Ace6GpuBatchStage(Ace6GpuStageZapUnmap);
		return hakios_ace6_zap_window_close();
	},
	[](void *) { __asm__ volatile("dsb sy" ::: "memory"); },
};

static bool
zap_can_return()
{
	return zap_session.canReturn() && hakios_ace6_zap_window_can_return();
}

static void
zap_report()
{
	const auto &s = *zap_session.report();
	const auto &m = *hakios_ace6_zap_window_report();
	hakios_say("ACE6 ZAP EXACT MAP %s; phase=%u code=%u stores=%u flushes=%u leaves=%x/%x/%x/%x freed=%u\n",
	    m.phase == 2 && m.freed ? "PASS" : "BLOCKED", m.phase, m.code, m.stores, m.flushes,
	    m.live_lo[0], m.live_lo[1], m.live_lo[2], m.live_lo[3], m.freed);
	hakios_say("ACE6 ZAP PAS13 %s; phase=%u step=%u code=%u metadata=%u span=%u calls=%u completed=%x denied=%u authenticated=%u stopped=%u shutdown=%u return=%u\n",
	    s.shutdown_completed && zap_can_return() ? "PASS" : "BLOCKED", s.phase, s.step,
	    s.code, s.metadata_bytes, s.span, s.calls, s.completed, s.denied,
	    s.authenticated, s.cp_stop_proven, s.shutdown_completed, zap_can_return());
	for (unsigned i = 0; i < 4; ++i) {
		const auto &r = s.result[i];
		hakios_say("ace6-zap: fid=%x status=%d x0=%lld x1=%llx\n", r.fid, r.status,
		    static_cast<long long>(r.x0), static_cast<unsigned long long>(r.x1));
	}
}

int
ace6_gpu_zap_authorize(const uint64_t regs[8])
{
	return zap_session.authorize(regs);
}

void
ace6_gpu_zap_observe(const uint64_t regs[8])
{
	zap_session.observe(regs);
}
