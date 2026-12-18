/* SPDX-License-Identifier: MIT */

extern "C" void hakios_tl(const char *, ...) __attribute__((format(printf, 1, 2)));

/* These operations run on the GPU worker before publication and after GPU,
 * VM and IOKit retirement. Runtime allocations use the existing pool lock. */
extern "C" void hakios_ace6_gpu_desktop_pool_reserve(void)
{
    constexpr unsigned output_bits = 36; // SM8750 CB0 output address width.
    // The render server used 623 MiB of owned BOs before a 16.1 MiB
    // shared-VA allocation failed. Try one larger early reservation, then
    // keep the proven 512/256/128/64 MiB ladder on fragmented boots.
    constexpr uint32_t target_mib = 768, fallback_mib = 512, minimum_mib = 64;
    uint32_t reserved_mib = 0;
    IOReturn status = NativeAdrenoMemory::reservePoolBestEffort(
        output_bits, target_mib, target_mib, true, &reserved_mib);
    if (status == kIOReturnSuccess && !reserved_mib) {
        status = NativeAdrenoMemory::reservePoolBestEffort(
            output_bits, fallback_mib, minimum_mib, true, &reserved_mib);
    }
    hakios_tl("ACE6 DESKTOP POOL reserve-mib=%u target-mib=%u status=%x allocation=%x wc=%u wc-status=%x\n",
              reserved_mib, target_mib, status, native_adreno_pool_status,
              unsigned(pool.write_combined), native_adreno_pool_wc & 0x7fffffffu);
}

extern "C" IOReturn hakios_ace6_gpu_desktop_pool_retire(void)
{
    if (!pool.descriptor) {
        return kIOReturnSuccess;
    }

    IOReturn status = kIOReturnBusy;
    if (!pool.live && !pool.used && pool.count == 1 && !pool.free[0].page &&
        (size_t(pool.free[0].pages) << 12) == pool.bytes) {
        status = kIOReturnSuccess;
        if (pool.write_combined) {
            const NativeAdrenoPhysicalSpan span{0, pool.physical, pool.bytes};
            status = NativeAdrenoSetPagesCacheMode(&span, 1, false);
            if (status == kIOReturnSuccess) {
                pool.write_combined = false;
            }
        }
        if (status == kIOReturnSuccess) {
            status = pool.descriptor->complete();
        }
    }
    hakios_tl("ACE6 DESKTOP POOL retire=%x bytes=%llu peak=%llu live=%u hits=%u fallback=%u extents=%u\n",
              status, (unsigned long long)pool.bytes, (unsigned long long)pool.peak,
              pool.live, native_adreno_pool_stats[1], native_adreno_pool_stats[2], pool.count);
    if (status == kIOReturnSuccess) {
        pool.descriptor->release();
        pool.descriptor = nullptr;
        pool.virt = nullptr;
        pool.physical = 0;
        pool.bytes = pool.peak = 0;
        pool.count = 0;
        native_adreno_pool_stats[0] = 0;
        poolShape();
    }
    return status;
}
