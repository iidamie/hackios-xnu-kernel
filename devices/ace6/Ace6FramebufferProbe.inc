/* SPDX-License-Identifier: MIT
 * Device-only bounded probe, included after IOMobileFramebuffer's definition.
 * Active only for checkpoint 75. It never programs DPU/DSI/IOMMU registers.
 */
#include <os/atomic_private.h>
extern "C" bool Ace6FramebufferProbeRequested(void);
extern "C" void loader_log_line(const char *);
static IOMobileFramebuffer *Ace6ProbeOwner;

static void
Ace6FramebufferProbePublish(IOMobileFramebuffer *fb)
{
    if (!Ace6FramebufferProbeRequested()) return;
    fb->retain();
    if (!os_atomic_cmpxchg(&Ace6ProbeOwner, (IOMobileFramebuffer *)NULL, fb, release)) fb->release();
}

static void
Ace6FramebufferLog(const char *format, ...)
{
    char text[256];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    loader_log_line(text);
}

static bool
Ace6FramebufferTranslations(uint64_t base, uint64_t bytes)
{
    uint64_t saved, par;
    bool valid = true;
    __asm__ volatile ("mrs %0, par_el1" : "=r" (saved));
    for (uint64_t offset = 0; offset < bytes; offset += 4096) {
        uint64_t va = base + offset;
        __asm__ volatile ("at s1e1r, %1\n isb\n mrs %0, par_el1" : "=r" (par) : "r" (va) : "memory");
        if ((par & 1) || ((par & 0x0000fffffffff000ULL) | (va & 4095)) != 0xfc800000ULL + offset) {
            valid = false; break;
        }
        __asm__ volatile ("at s1e1w, %1\n isb\n mrs %0, par_el1" : "=r" (par) : "r" (va) : "memory");
        if ((par & 1) || ((par & 0x0000fffffffff000ULL) | (va & 4095)) != 0xfc800000ULL + offset) {
            valid = false; break;
        }
    }
    __asm__ volatile ("msr par_el1, %0\n isb" :: "r" (saved) : "memory");
    if (!valid) Ace6FramebufferLog("ACE6 FB TRANSLATION FAILED PAR=%llx\n", par);
    return valid;
}

extern "C" int
Ace6FramebufferProbe(void)
{
    const uint32_t x0 = 64, y0 = 2100, columns = 1144, rows = 256;
    const size_t words = (size_t)columns * rows, backupBytes = words * sizeof(uint32_t);
    static const uint32_t colors[] = {0xffff0000, 0xff00ff00, 0xff0000ff, 0xffffffff, 0xff000000, 0xffffff00};
    IOMobileFramebuffer *fb = NULL;
    Ace6FramebufferLog("=== ACE6 XNU FRAMEBUFFER PROBE V1 ===\n");
    for (unsigned tries = 0; tries < 40; tries++) {
        fb = os_atomic_load(&Ace6ProbeOwner, acquire);
        if (fb) break;
        IOSleep(25);
    }
    Ace6FramebufferLog("ACE6 FB service=%u VA=%llx PA_hint=%llx native=%ux%u stride=%u depth=%u rotate=%u\n",
        fb != NULL, (uint64_t)vinfo.v_baseaddr, vinfo.v_physaddr, vinfo.v_width, vinfo.v_height,
        vinfo.v_rowbytes, vinfo.v_depth, vinfo.v_rotate);
    if (!fb || !fb->fBase || (uint64_t)fb->fBase != vinfo.v_baseaddr ||
        fb->fPanelWidth != 1272 || fb->fPanelHeight != 2800 || fb->fRowBytes != 5088 ||
        vinfo.v_width != 1272 || vinfo.v_height != 2800 || vinfo.v_rowbytes != 5088 ||
        vinfo.v_depth != 32 || vinfo.v_rotate != 0 || (vinfo.v_baseaddr >> 48) != 0xffffULL) {
        loader_log_line("ACE6 FB BLOCKED: service/geometry/virtual-address gate.\n"); return -1;
    }
    if (!Ace6FramebufferTranslations(vinfo.v_baseaddr, 5088ULL * 2800)) return -1;
    Ace6FramebufferLog("ACE6 FB MAPPING PASS PA=fc800000 logical=%ux%u bytes=d96200\n", fb->fWidth, fb->fHeight);
    uint32_t *backup = (uint32_t *)IOMalloc(backupBytes);
    if (!backup) { loader_log_line("ACE6 FB BLOCKED: backup allocation.\n"); return -1; }
    for (uint32_t y = 0; y < rows; y++) {
        volatile uint32_t *line = (volatile uint32_t *)(fb->fBase + (size_t)(y0 + y) * fb->fRowBytes + x0 * 4);
        for (uint32_t x = 0; x < columns; x++) backup[(size_t)y * columns + x] = line[x];
    }
    for (uint32_t y = 0; y < rows; y++) {
        volatile uint32_t *line = (volatile uint32_t *)(fb->fBase + (size_t)(y0 + y) * fb->fRowBytes + x0 * 4);
        for (uint32_t x = 0; x < columns; x++) line[x] = colors[(size_t)x * 6 / columns];
    }
    __asm__ volatile ("dsb sy" ::: "memory");
    size_t bad = 0;
    for (uint32_t y = 0; y < rows; y++) {
        volatile uint32_t *line = (volatile uint32_t *)(fb->fBase + (size_t)(y0 + y) * fb->fRowBytes + x0 * 4);
        for (uint32_t x = 0; x < columns; x++) if (line[x] != colors[(size_t)x * 6 / columns]) bad++;
    }
    Ace6FramebufferLog("ACE6 FB READBACK mismatches=%llu; bands left-to-right RED GREEN BLUE WHITE BLACK YELLOW; hold=15s\n", (uint64_t)bad);
    if (bad == 0) IOSleep(15000);
    for (uint32_t y = 0; y < rows; y++) {
        volatile uint32_t *line = (volatile uint32_t *)(fb->fBase + (size_t)(y0 + y) * fb->fRowBytes + x0 * 4);
        for (uint32_t x = 0; x < columns; x++) line[x] = backup[(size_t)y * columns + x];
    }
    __asm__ volatile ("dsb sy" ::: "memory");
    size_t restoreBad = 0;
    for (uint32_t y = 0; y < rows; y++) {
        volatile uint32_t *line = (volatile uint32_t *)(fb->fBase + (size_t)(y0 + y) * fb->fRowBytes + x0 * 4);
        for (uint32_t x = 0; x < columns; x++) if (line[x] != backup[(size_t)y * columns + x]) restoreBad++;
    }
    IOFree(backup, backupBytes);
    Ace6FramebufferLog("ACE6 FB RESTORE mismatches=%llu\n", (uint64_t)restoreBad);
    if (bad || restoreBad) return -1;
    loader_log_line("ACE6 XNU FB MEMORY PASS; mapping, readback and restore verified.\n");
    return 0;
}
