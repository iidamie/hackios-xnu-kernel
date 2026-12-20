static void
gpuProgressSample(uint32_t fence, uint64_t began, uint64_t now, uint32_t *stalledAt, uint64_t *stalledSince,
    uint64_t *cpSig, bool *stalledArmed, bool *cpValid)
{
	uint64_t sig = 0;
	uint32_t retired = annibale_gpu_retired_for(fence);
	bool ok = annibale_gpu_progress(&sig);

	if (!*stalledArmed || retired != *stalledAt) {
		*stalledAt = retired;
		*stalledSince = began;
		*stalledArmed = true;
		*cpSig = sig;
		*cpValid = ok;
	} else if (ok && (!*cpValid || sig != *cpSig)) {
		if (*cpValid) {
			*stalledSince = now;
		}
		*cpSig = sig;
		*cpValid = true;
	}
}

/* Only a profiled presenter needs the individual observation times. They
 * bound the completion as seen by the CPU, not the GPU execution time. */
struct gpu_wait_trace {
	uint64_t firstPending, lastPending, firstDone, paused, relocked;
	uint32_t checks, pauses;
};

/* Wait for the 3D core with the lock held, dropping it during pauses. */
static bool
gpuWait(uint32_t fence, uint64_t milliseconds, gpu_wait_trace *trace = nullptr)
{
	static struct {
		uint32_t stalledAt;
		uint64_t stalledSince, cpSig;
		bool stalledArmed, cpValid;
	} gGPUStall[16];
	uint32_t stallSlot = (fence >> 27) & 0xfu;
	auto *st = &gGPUStall[stallSlot];
	uint64_t began = mach_absolute_time(), now, patience, step, nextSample, stalled;
	bool wasReady = !gGPUReported && annibale_gpu_ready();
	bool wasSlotHealthy = wasReady && annibale_gpu_context_healthy((int32_t)stallSlot);

	nanoseconds_to_absolutetime(milliseconds * NSEC_PER_MSEC, &patience);
	nanoseconds_to_absolutetime(5000ULL * NSEC_PER_MSEC, &step);
	nextSample = began + step;
	for (bool waited = false;; waited = true) {
        if (gGPUStopping) {
            return false;
        }
        uint32_t seen = annibale_gpu_irqs();

		now = mach_absolute_time();
		/* The dispatcher's completion query already checks BO readiness. */
		bool done = !gGPUReported && annibale_gpu_done(fence);
		if (trace) {
			uint64_t observed = mach_absolute_time();
			trace->checks++;
			if (done) {
				trace->firstDone = observed;
			} else {
				if (trace->checks == 1) trace->firstPending = observed;
				trace->lastPending = observed;
			}
		}
		if (done) {
			if (waited) {
				gGPUStat.waits++;
				gGPUStat.waiting += now - began;
			}
			st->stalledArmed = false;
			st->stalledSince = 0;
			st->cpValid = false;
			return true;
		}
		if (now - began >= patience || gGPUReported || !annibale_gpu_ready() ||
		    (stallSlot >= 1 && !annibale_gpu_context_healthy((int32_t)stallSlot))) {
			break;                  /* (a GPU or isolated slot that has stopped answering is not waited for again) */
		}
		if (milliseconds >= 1000 && now >= nextSample) {
			gpuProgressSample(fence, began, now, &st->stalledAt, &st->stalledSince, &st->cpSig,
			    &st->stalledArmed, &st->cpValid);
			nextSample = now + step;
		}
		IOLockUnlock(gGPULock);
		uint64_t pauseStart = trace ? mach_absolute_time() : 0;
		annibale_gpu_pause(seen, GPU_ASK_AGAIN_US, GPU_ASK_LONGEST_US);
		uint64_t lockStart = trace ? mach_absolute_time() : 0;
		IOLockLock(gGPULock);
		if (trace) {
			trace->relocked += mach_absolute_time() - lockStart;
			trace->paused += lockStart - pauseStart;
			trace->pauses++;
		}
	}
	/*
	 * A faulted wait or a multi-second wait whose retired timestamp and CP IB1/IB2 progress
	 * stood still for GPU_STALL_MS triggers diagnostics and, with gpu_recover=1, resets the core.
	 */
	if (stallSlot >= 1 && wasSlotHealthy && !gGPUReported && annibale_gpu_ready() &&
	    !annibale_gpu_context_healthy((int32_t)stallSlot)) {
		*st = {};
	} else if (wasReady && !gGPUReported && !annibale_gpu_ready()) {
		annibale_gpu_report("faulted");
		gGPUReported = !annibale_gpu_recover();
		*st = {};
	} else if (milliseconds >= 1000 && !gGPUReported && annibale_gpu_ready() &&
	    (stallSlot == 0 || annibale_gpu_context_healthy((int32_t)stallSlot))) {
		now = mach_absolute_time();
		gpuProgressSample(fence, began, now, &st->stalledAt, &st->stalledSince, &st->cpSig,
		    &st->stalledArmed, &st->cpValid);
		absolutetime_to_nanoseconds(now - st->stalledSince, &stalled);
		if (stalled >= (uint64_t) GPU_STALL_MS * NSEC_PER_MSEC) {
			annibale_gpu_report("no answer");
			gGPUReported = !annibale_gpu_recover();
			*st = {};
		}
	}
	return false;
}
