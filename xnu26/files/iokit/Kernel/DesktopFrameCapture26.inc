/* Included by MiniIOMobileFramebuffer.cpp. The host reads little-endian
 * records from the running kernel through the existing USB staging buffer. */
namespace {
constexpr unsigned DesktopCaptureWidth = 64;
constexpr unsigned DesktopCaptureHeight = 140;
constexpr unsigned DesktopCaptureSlots = 3;

struct DesktopCaptureLayer {
	uint32_t surface;
	uint32_t pid;
	uint64_t generation;
	uint64_t token;
};

struct DesktopCaptureFrame {
	uint64_t sequence;
	uint64_t nanoseconds;
	uint32_t swap;
	uint32_t drawnLayers;
	uint32_t freshLayers;
	uint32_t flags; // bit 0: bottom cleared; bit 1: flip requested
	uint32_t underruns;
	uint32_t lateFlushes;
	DesktopCaptureLayer layers[4];
	uint16_t pixels[DesktopCaptureWidth * DesktopCaptureHeight];
};
static_assert(SWAP_LAYERS == 4 && sizeof(DesktopCaptureFrame) == 18056);
static_assert(16 + DesktopCaptureSlots * sizeof(DesktopCaptureFrame) <= 65536);

IOLock *desktopCaptureLock;
DesktopCaptureFrame desktopCaptureFrames[DesktopCaptureSlots];
uint64_t desktopCaptureSequence;

void
captureDesktopFrame(const uint8_t *base, uint32_t width, uint32_t height,
    uint32_t stride, uint32_t swap, uint32_t drawn, uint32_t fresh, uint32_t flags,
    bool l10r, uint32_t underruns, uint32_t lateFlushes, MiniIOSurface **surfaces,
    const DesktopSurfaceStamp *stamps)
{
	auto *lock = __atomic_load_n(&desktopCaptureLock, __ATOMIC_ACQUIRE);
	if (lock == nullptr || base == nullptr || width == 0 || height == 0 || stride / 4 < width) {
		return;
	}
	IOLockLock(lock);
	auto &frame = desktopCaptureFrames[desktopCaptureSequence % DesktopCaptureSlots];
	frame.sequence = ++desktopCaptureSequence;
	absolutetime_to_nanoseconds(mach_absolute_time(), &frame.nanoseconds);
	frame.swap = swap;
	frame.drawnLayers = drawn;
	frame.freshLayers = fresh;
	frame.flags = flags;
	frame.underruns = underruns;
	frame.lateFlushes = lateFlushes;
	for (unsigned layer = 0; layer < SWAP_LAYERS; layer++) {
		const auto &stamp = stamps[layer];
		frame.layers[layer] = { surfaces[layer] ? surfaces[layer]->sid : 0,
			stamp.pid, stamp.generation, stamp.token };
	}
	// Sample the actual scanout layout, including the pre-QSEED source.
	for (unsigned y = 0; y < DesktopCaptureHeight; y++) {
		const auto *row = reinterpret_cast<const volatile uint32_t *>(
		    base + (size_t)(y * (uint64_t)height / DesktopCaptureHeight) * stride);
		for (unsigned x = 0; x < DesktopCaptureWidth; x++) {
			uint32_t sx = x * (uint64_t)width / DesktopCaptureWidth;
			uint32_t pixel = row[sx];
			if (dpuMix.active) pixel = dpu_mix_sample(sx, y * (uint64_t)height / DesktopCaptureHeight, pixel);
			if (l10r) pixel = dpu_scale_l10r_to_bgra(pixel);
			frame.pixels[y * DesktopCaptureWidth + x] =
			    ((pixel >> 8) & 0xf800) | ((pixel >> 5) & 0x07e0) | ((pixel >> 3) & 0x001f);
		}
	}
	IOLockUnlock(lock);
}
}

extern "C" size_t
ace6_desktop_frame_snapshot(void *dest, size_t capacity)
{
	auto *lock = __atomic_load_n(&desktopCaptureLock, __ATOMIC_ACQUIRE);
	if (lock == nullptr) {
		return 0;
	}
	IOLockLock(lock);
	const unsigned count = desktopCaptureSequence < DesktopCaptureSlots ?
	    (unsigned)desktopCaptureSequence : DesktopCaptureSlots;
	const uint32_t header[] = { 0x46364341, DesktopCaptureWidth, DesktopCaptureHeight, count };
	const size_t bytes = sizeof(header) + count * sizeof(DesktopCaptureFrame);
	if (count == 0 || bytes > capacity) {
		IOLockUnlock(lock);
		return 0;
	}
	auto *out = static_cast<uint8_t *>(dest);
	memcpy(out, header, sizeof(header));
	out += sizeof(header);
	for (unsigned i = 0; i < count; i++) {
		const auto &frame = desktopCaptureFrames[(desktopCaptureSequence - count + i) % DesktopCaptureSlots];
		memcpy(out, &frame, sizeof(frame));
		out += sizeof(frame);
	}
	IOLockUnlock(lock);
	return bytes;
}
