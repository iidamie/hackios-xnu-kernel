/* Read a bounded copy while the boot console is still live. */
size_t loader_log_snapshot(void *dest, size_t capacity, bool head);

size_t
loader_log_snapshot(void *dest, size_t capacity, bool head)
{
	uint64_t daif = __builtin_arm_rsr64("DAIF");
	uint32_t cpu = (uint32_t)(__builtin_arm_rsr64("MPIDR_EL1") & 0xffffff) + 1;
	size_t count = 0;

	__builtin_arm_wsr("DAIFSet", DAIFSC_IRQF | DAIFSC_FIQF);
	if (!os_atomic_cmpxchg(&loader_log_lock, 0, cpu, acquire)) {
		__builtin_arm_wsr64("DAIF", daif);
		return 0;
	}
	/* Return handling may already be rearranging the buffer. */
	if (!loader_log_lock_broken && !loader_log_linear) {
		count = MIN(capacity, loader_log_len);
		if (head || !loader_log_wrapped) {
			size_t offset = head ? 0 : loader_log_len - count;
			__builtin_memcpy(dest, loader_log + offset, count);
		} else {
			count = MIN(count, LOADER_LOG_RING);
			size_t start = (loader_log_ring_at + LOADER_LOG_RING - count) % LOADER_LOG_RING;
			size_t first = MIN(count, LOADER_LOG_RING - start);
			__builtin_memcpy(dest, loader_log + LOADER_LOG_HEAD + start, first);
			__builtin_memcpy((char *)dest + first, loader_log + LOADER_LOG_HEAD, count - first);
		}
	}
	os_atomic_store(&loader_log_lock, 0, release);
	__builtin_arm_wsr64("DAIF", daif);
	return count;
}
