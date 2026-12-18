/* PLQ110 PLQ1LOG5 (plq110-ufs-launchd.inc), console RAM only. The normal
 * PSCI reset can lose this data. Publish once before stopping CPUs or DMA. */
#define DIRECT_CONSOLE_BYTES 0x40000u
#define DIRECT_LOG_COPIES 24u
static struct {
    char magic[8];
    uint32_t length;
    uint32_t checksum;
    char text[8192 - 16];
} direct_packet;
_Static_assert(sizeof(direct_packet) == 8192, "PLQ1LOG5 frame size");
_Static_assert(12 + DIRECT_LOG_COPIES * sizeof(direct_packet) <= DIRECT_CONSOLE_BYTES,
    "PLQ110 console capacity");
static vm_offset_t direct_console;
static uint32_t direct_tag_length;
static uint32_t direct_exit_bytes;
extern void direct_usb_exit(const char *text, uint32_t length);
size_t loader_log_snapshot(void *, size_t, bool);
void direct_ramlog_init(void);

void
direct_ramlog_init(void)
{
    uint32_t enabled = 0, ufs = 1;
    if (!PE_parse_boot_argn("ace6_ramlog", &enabled, sizeof(enabled)) || enabled != 1 ||
        !PE_parse_boot_argn("ufs", &ufs, sizeof(ufs)) || ufs != 0) {
        return;
    }
    vm_offset_t console = ml_io_map(0x880000000ULL, DIRECT_CONSOLE_BYTES);
    if (!console) {
        return;
    }
    direct_tag_length = snprintf(direct_packet.text, 64, "ACE6-RAMLOG %llu\n", mach_absolute_time());
    loader_log_line(direct_packet.text);
    os_atomic_store(&direct_console, console, release);
}

static void
direct_ramlog_capture(void)
{
    vm_offset_t console = os_atomic_xchg(&direct_console, 0, acquire);
    if (!console) {
        return;
    }
    /* A panic may interrupt a log writer. Copy the panic prefix first, then
     * try the live ring once without allocating or waiting on a busy lock. */
    char *text = direct_packet.text;
    size_t used = direct_tag_length;
    static const char marker[] = "ACE6-XNU-EXIT\n";
    __builtin_memcpy(text + used, marker, sizeof(marker) - 1);
    used += sizeof(marker) - 1;
    const char *base = debug_buf_base, *end = debug_buf_ptr;
    if (base && end > base && (size_t)(end - base) < 256 * 1024) {
        size_t length = MIN((size_t)(end - base), (size_t)6144);
        __builtin_memcpy(text + used, base, length);
        used += length;
    }
    static const char tail[] = "\n--- live tail ---\n";
    __builtin_memcpy(text + used, tail, sizeof(tail) - 1);
    used += sizeof(tail) - 1;
    used += loader_log_snapshot(text + used, sizeof(direct_packet.text) - used, false);
    __builtin_memcpy(direct_packet.magic, "PLQ1LOG5", 8);
    direct_packet.length = (uint32_t)used;
    os_atomic_store(&direct_exit_bytes, direct_packet.length, release);
    uint32_t hash = 0x811c9dc5u;
    for (size_t i = 0; i < used; ++i) {
        hash = (hash ^ (uint8_t)text[i]) * 0x01000193u;
    }
    direct_packet.checksum = hash;

    volatile uint32_t *zone = (volatile uint32_t *)console;
    zone[0] = 0;
    for (unsigned copy = 0; copy < DIRECT_LOG_COPIES; ++copy) {
        const char *frame = (const char *)&direct_packet;
        for (size_t off = 0; off < sizeof(direct_packet); off += 4) {
            uint32_t word;
            __builtin_memcpy(&word, frame + off, sizeof(word));
            zone[3 + (copy * sizeof(direct_packet) + off) / 4] = word;
        }
    }
    zone[1] = 0;
    zone[2] = DIRECT_LOG_COPIES * sizeof(direct_packet);
    __asm__ volatile ("dsb sy" ::: "memory");
    zone[0] = 0x43474244u; /* DBGC */
    __asm__ volatile ("dsb sy" ::: "memory");
}
