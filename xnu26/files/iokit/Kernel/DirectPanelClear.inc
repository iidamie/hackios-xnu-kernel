/* common MiniIOMobileFramebuffer::show uses aligned volatile stores for
 * Device mappings. A clipped BGRA row can start or end on an odd pixel. */
#pragma once

static inline void
direct_panel_clear(void *address, size_t bytes)
{
    auto *dst = static_cast<volatile uint8_t *>(address);
    while (bytes && (reinterpret_cast<uintptr_t>(dst) & 7u)) {
        *dst++ = 0;
        --bytes;
    }
    while (bytes >= sizeof(uint64_t)) {
        *reinterpret_cast<volatile uint64_t *>(dst) = 0;
        dst += sizeof(uint64_t);
        bytes -= sizeof(uint64_t);
    }
    while (bytes) {
        *dst++ = 0;
        --bytes;
    }
}

/* XNU arm64 memcpy stores 64-bit words at both ends of a large copy.
 * Keep both addresses aligned on the panel's Device mapping, including
 * when the video or an animation clips a BGRA row at an odd pixel. */
static inline void
direct_panel_copy(uint32_t *dst, const void *source, size_t pixels)
{
    const auto *src = static_cast<const uint8_t *>(source);
    if (pixels && (reinterpret_cast<uintptr_t>(dst) & 7u)) {
        uint32_t first;
        memcpy(&first, src, sizeof(first));
        *static_cast<volatile uint32_t *>(dst) = first;
        ++dst;
        src += sizeof(first);
        --pixels;
    }
    if (pixels & 1u) {
        --pixels;
        uint32_t last;
        memcpy(&last, src + pixels * sizeof(last), sizeof(last));
        *static_cast<volatile uint32_t *>(dst + pixels) = last;
    }
    if (pixels) {
        memcpy(dst, src, pixels * sizeof(*dst));
    }
}

/* A padded source can end immediately after the last visible pixel.
 * Copy through the padding between rows of a share, never beyond it. */
static inline void
direct_panel_copy_rows(uint8_t *dst, uint32_t pitch, const uint8_t *src, uint32_t stride,
    uint32_t width, uint32_t rows)
{
    if (!rows) return;
    if (pitch == stride && !(pitch & 3u)) {
        direct_panel_copy((uint32_t *)dst, src, (size_t)(rows - 1) * (pitch / 4u) + width);
        return;
    }
    for (uint32_t y = 0; y < rows; ++y) {
        direct_panel_copy((uint32_t *)(dst + (size_t)y * pitch), src + (size_t)y * stride, width);
    }
}
