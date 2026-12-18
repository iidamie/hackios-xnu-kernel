/* SPDX-License-Identifier: MIT
 * Included by loader.c only with HAKIOS_ACE6_EARLY. A qualified launcher must
 * claim the full payload reservation and populate LoadOptions before entry.
 */
_Static_assert(offsetof(efi_loaded_image, load_options) == 56, "UEFI LoadedImage ABI");
#ifdef HAKIOS_ACE6_HIGH_RAM
static const volatile uint64_t ace6_window_stamp[] = {
    0x314E495736454341ULL, ACE6_KERNEL_BASE, ACE6_KERNEL_END, ACE6_LAUNCH_MAGIC, ACE6_LAUNCH_VERSION
};
#endif

efi_status EFIAPI
efi_main(efi_handle image, efi_system_table *st)
{
    static const efi_guid loaded_guid = EFI_LOADED_IMAGE_GUID, gop_guid = EFI_GOP_GUID;
    static uint8_t ownership_map[65536];
    efi_loaded_image *loaded = NULL;
    struct ace6_launch_options options;
    uint64_t map_bytes = sizeof(ownership_map), key = 0, stride = 0;
    uint32_t version = 0;
    int payload_owned = 0, console_resident = 0;
    const efi_status invalid = EFI_ERROR_BIT | 2;

    if (!st || !st->bs) return invalid;
    ST = st; BS = st->bs; IMAGE = image;
    PLAT = &platform_ace6_early;
    if (EFI_ERROR(BS->handle_protocol(IMAGE, &loaded_guid, (void **)&loaded)) || !loaded ||
        loaded->load_options_size != sizeof(options) || !loaded->load_options) return invalid;
    memcpy(&options, loaded->load_options, sizeof(options));
    if (!ace6_launch_options_valid(&options)) return invalid;

    // Validate ownership and callback residency before reading fixed RAM or
    // invoking the launcher's console callback. Never probe a fixed address.
    if (EFI_ERROR(BS->get_memory_map(&map_bytes, ownership_map, &key, &stride, &version)) ||
        map_bytes > sizeof(ownership_map) || stride < sizeof(efi_memory_descriptor) ||
        map_bytes % stride) return invalid;
    for (uint64_t off = 0; off < map_bytes; off += stride) {
        const efi_memory_descriptor *d = (const void *)(ownership_map + off);
        if (d->pages > (UINT64_MAX - d->phys_start) / 4096) return invalid;
        uint64_t end = d->phys_start + d->pages * 4096;
        if (d->type == EfiLoaderData && d->phys_start <= ACE6_PAYLOAD_BASE &&
            end >= ACE6_PAYLOAD_BASE + ACE6_PAYLOAD_RESERVATION) payload_owned = 1;
        if ((d->type == 1 || d->type == 3 || d->type == 5) &&
            options.console_putc >= d->phys_start && options.console_putc < end &&
            !(options.console_putc & 3)) console_resident = 1;
    }
    if (!payload_owned || !console_resident) return invalid;
    ace6_console_putc = (void (*)(char))(uintptr_t)options.console_putc;
    print("\n=== Ace6 isolated early loader ===\n");
#ifdef HAKIOS_ACE6_HIGH_RAM
    print("HIGH PROFILE window=%x..%x ABI=%d\n",
        ace6_window_stamp[1], ace6_window_stamp[2], ace6_window_stamp[4]);
#endif
    if (!ace6_cpu_compatible(READ_SYSREG(CurrentEL) >> 2, READ_SYSREG(MIDR_EL1),
            READ_SYSREG(MPIDR_EL1), READ_SYSREG(ID_AA64MMFR0_EL1),
            READ_SYSREG(ICC_SRE_EL1), READ_SYSREG(CPACR_EL1))) {
        print("Ace6 CPU prerequisites differ: not started\n"); return invalid;
    }
    if (EFI_ERROR(BS->locate_protocol(&gop_guid, NULL, (void **)&GOP)) || !GOP ||
        !GOP->mode || !GOP->mode->info || GOP->mode->fb_base != 0xFC800000ULL ||
        GOP->mode->fb_size < 1272ULL * 2800 * 4 || GOP->mode->info->width != 1272 ||
        GOP->mode->info->height != 2800 || GOP->mode->info->pixels_per_scanline != 1272) {
        print("Ace6 GOP differs: not started\n"); return invalid;
    }
    SCREEN.base = GOP->mode->fb_base;
    SCREEN.width = 1272; SCREEN.height = 2800; SCREEN.stride = 1272 * 4;
    if (!ace6_payload_allows_checkpoint((const void *)(uintptr_t)ACE6_PAYLOAD_BASE,
            options.payload_bytes, options.checkpoint)) {
        print("Ace6 payload contract rejected\n"); return invalid;
    }
    print("Payload owned at %x; kernel claims restricted to %x..%x\n",
        ACE6_PAYLOAD_BASE, ACE6_KERNEL_BASE, ACE6_KERNEL_END);
    print("Single core; checkpoint %d; console/RAM log only\n", options.checkpoint);
    struct payload_info test_payload;
    int timer_test = 0;
    if (options.checkpoint == 0 && parse_payload(&test_payload, 0) && test_payload.ramdisk) {
        timer_test = ace6_log_contains((const char *)test_payload.ramdisk, test_payload.ramdisk_size,
            "ACE6 USER TIMER PASS; three one-second sleeps completed.");
    }
    // No platform auto-detection, QEMU MMIO, watchdog SMCs, USB, filesystem
    // payload fallback or partition-log lookup in this entry path.
    if (!run_kernel(1, options.checkpoint)) return invalid;
#ifdef HAKIOS_ACE6_RAM_ROOT
    print("ACE6 RAM ROOT RETURNED; persistent init stopped. Inspect kernel log.\n");
    return invalid;
#endif
    print("RETURN SUMMARY: window=%x bytes=%x log_bytes=%d\n",
        win_base, win_size, loader_ctx[CTX_LOG_LEN]);
    print("TEST CMDLINE: %s\n", ACE6_EARLY_CMDLINE);
    if (options.checkpoint == 75) {
        if (loader_ctx[CTX_REASON] == 2 && loader_ctx[CTX_ESR] == 75 &&
            ace6_log_contains(staged_data, staged_len,
                "ACE6 XNU FB MEMORY PASS; mapping, readback and restore verified.")) {
            print("ACE6 XNU FRAMEBUFFER MEMORY PASS; visual confirmation required.\n");
            return 0;
        }
        print("ACE6 XNU FRAMEBUFFER NOT CONFIRMED; inspect returned log.\n");
        return invalid;
    }
    if (options.checkpoint == 0) {
        if (loader_ctx[CTX_REASON] == 0 &&
            ace6_log_contains(staged_data, staged_len, "Hello from user space on Darwin!") &&
            ace6_log_contains(staged_data, staged_len, "I am process 1, uid 0")) {
            if (timer_test && !ace6_log_contains(staged_data, staged_len,
                    "ACE6 USER TIMER PASS; three one-second sleeps completed.")) {
                print("ACE6 TIMER NOT CONFIRMED; PID1 ran, timer marker absent.\n");
                return invalid;
            }
            print("ACE6 USERSPACE PASS; PID1 hello observed in returned log.\n");
            if (timer_test) print("ACE6 TIMER PASS; PID1 slept and resumed three times.\n");
            return 0;
        }
        print("ACE6 USERSPACE NOT CONFIRMED; inspect returned log.\n");
        return invalid;
    }
    if (options.checkpoint == 999) {
        print("ACE6 LOADER SELFTEST PASS; no XNU executed.\n");
        return 0;
    }
    if (loader_ctx[CTX_REASON] == 2 && loader_ctx[CTX_ESR] == options.checkpoint) {
        print("ACE6 CHECKPOINT %d PASS; XNU entry returned.\n", options.checkpoint);
        return 0;
    }
    print("Ace6 unexpected kernel return; inspect the log above.\n");
    return invalid;
}
