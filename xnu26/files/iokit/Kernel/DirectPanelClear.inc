/* common MiniIOMobileFramebuffer::show uses aligned volatile stores for
 * Device mappings. A clipped BGRA row can start or end on an odd pixel. */
static void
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
