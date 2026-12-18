/* SPDX-License-Identifier: MIT
 * First-stage UEFI diagnostics. No kernel handoff, block I/O, NVRAM writes,
 * physical-address dereferences or MMIO probing. Run only in an Ace 6 UEFI
 * whose own memory map and boot path have been qualified separately.
 */
#include "../../../xnuloader/efi.h"

static efi_text_output *console;
static uint64_t memory_map[16384];

static void text(const char *s)
{
    char16 buf[128];
    unsigned at = 0;
    if (!console || !console->output_string) return;
    while (*s) {
        if (*s == '\n') buf[at++] = '\r';
        buf[at++] = (unsigned char)*s++;
        if (at > 124) { buf[at] = 0; console->output_string(console, buf); at = 0; }
    }
    buf[at] = 0;
    console->output_string(console, buf);
}

static void hex(uint64_t value)
{
    static const char digits[] = "0123456789abcdef";
    char buf[19];
    buf[0] = '0'; buf[1] = 'x'; buf[18] = 0;
    for (unsigned i = 0; i < 16; ++i) buf[17-i] = digits[(value >> (4*i)) & 15];
    text(buf);
}

static void field(const char *name, uint64_t value)
{
    text(name); text("="); hex(value); text("\n");
}

efi_status EFIAPI efi_main(efi_handle image, efi_system_table *st)
{
    (void)image;
    if (!st || !st->bs) return EFI_ERROR_BIT | 2;
    console = st->con_out;
    text("\nHakiOS Ace 6 UEFI probe -- no XNU, no storage writes\n");
    uint64_t el, midr, freq;
    __asm__ volatile("mrs %0, CurrentEL" : "=r"(el));
    __asm__ volatile("mrs %0, MIDR_EL1" : "=r"(midr));
    __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(freq));
    field("CurrentEL", el >> 2); field("MIDR", midr); field("CNTFRQ", freq);

    static const efi_guid gop_guid = EFI_GOP_GUID;
    efi_gop *gop = NULL;
    efi_status status = st->bs->locate_protocol(&gop_guid, NULL, (void **)&gop);
    field("GOP.status", status);
    if (!EFI_ERROR(status) && gop && gop->mode && gop->mode->info) {
        field("GOP.base", gop->mode->fb_base);
        field("GOP.bytes", gop->mode->fb_size);
        field("GOP.width", gop->mode->info->width);
        field("GOP.height", gop->mode->info->height);
        field("GOP.stride_pixels", gop->mode->info->pixels_per_scanline);
    }
    uint64_t size = sizeof(memory_map), key = 0, stride = 0;
    uint32_t version = 0;
    status = st->bs->get_memory_map(&size, memory_map, &key, &stride, &version);
    field("MemoryMap.status", status);
    if (EFI_ERROR(status)) return status;
    if (size > sizeof(memory_map) || stride < sizeof(efi_memory_descriptor) || size % stride)
        return EFI_ERROR_BIT | 2;
    field("MemoryMap.stride", stride);
    text("MemoryMap snapshot: type, physical start, page count\n");
    for (uint64_t off = 0; off < size; off += stride) {
        efi_memory_descriptor *d = (void *)((uint8_t *)memory_map + off);
        hex(d->type); text(" "); hex(d->phys_start); text(" "); hex(d->pages); text("\n");
    }
    text("Probe complete. Returning to the firmware.\n");
    return 0;
}
