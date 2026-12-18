#!/usr/bin/env python3
"""Enable the common loader's low DMA handoff for PLQ110 RAM boot."""
import argparse
from pathlib import Path


RESERVE = r'''
#ifdef ACE6_RAMBOOT
/* The resident branch already owns the high window. Claim an independent
 * range from EFI conventional memory so UFS, the firmware and USB keep theirs. */
static int
ace6_wifi_reserve_dma(const char *line)
{
    for (; *line; ++line) {
        const char *flag = "ace6_wifi=1";
        unsigned n = 0;
        while (flag[n] && line[n] == flag[n]) ++n;
        if (!flag[n] && (line[n] == 0 || line[n] == ' ')) break;
        while (*line && *line != ' ') ++line;
        if (!*line) break;
    }
    if (!*line || low_dma != 0) return 1;

    static uint8_t map[65536];
    uint64_t bytes = sizeof(map), key, stride;
    uint32_t version;
    if (EFI_ERROR(BS->get_memory_map(&bytes, map, &key, &stride, &version)) ||
        stride < sizeof(efi_memory_descriptor) || bytes > sizeof(map) || bytes % stride) return 0;

    const uint64_t dma_limit = 0x100000000ULL;
    const uint64_t alignment = 0x800000ULL;
    for (uint64_t off = 0; off < bytes; off += stride) {
        const efi_memory_descriptor *d = (const void *)(map + off);
        if (d->type != EfiConventionalMemory || d->phys_start >= dma_limit ||
            d->pages > (UINT64_MAX - d->phys_start) / 4096) continue;
        uint64_t start = (d->phys_start + alignment - 1) & ~(alignment - 1);
        uint64_t end = d->phys_start + (d->pages << 12);
        if (end > dma_limit) end = dma_limit;
        if (start >= end || end - start < LOW_DMA_SIZE) continue;
        if (start < PAYLOAD_BASE + PAYLOAD_MAX_SIZE && PAYLOAD_BASE < start + LOW_DMA_SIZE) continue;
        uint64_t claim = start;
        if (!EFI_ERROR(BS->allocate_pages(AllocateAddress, EfiLoaderData, LOW_DMA_SIZE >> 12, &claim))) {
            low_dma = claim;
            print("Ace 6 Wi-Fi reserved 128 MiB low DMA at %x\n", low_dma);
            return 1;
        }
    }
    print("Ace 6 Wi-Fi: 128 MiB low DMA reservation unavailable\n");
    return 0;
}
#endif
'''

CALL = '''#ifdef ACE6_RAMBOOT
\tif (!ace6_wifi_reserve_dma(pi.cmdline)) return 0;
#endif
'''


def prepare(common):
    sources = common / 'arch/arm64/boot/src'
    window = sources / 'window.c'
    run = sources / 'run.c'
    original = {path: path.read_text() for path in (window, run)}
    if RESERVE in original[window] and CALL in original[run]:
        return
    anchor = '\tuint64_t phys_base = win_base;'
    if 'ace6_wifi_reserve_dma' in original[window] + original[run] or original[run].count(anchor) != 1:
        raise ValueError('Unexpected common loader source')
    window.write_text(original[window] + RESERVE)
    run.write_text(original[run].replace(anchor, CALL + anchor))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('common', type=Path)
    prepare(parser.parse_args().common)
