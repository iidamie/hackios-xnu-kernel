/* Compare one-pass video composition against the original two-pass result. */
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>
#include <cstdio>
#include <sys/mman.h>
#include <unistd.h>

// x86 accepts the unaligned wide stores that fault on panel Device memory.
// Check all bulk copies made by the compositor, including both clipped edges.
static void *checkedCopy(void *dst, const void *src, size_t bytes)
{
	if (bytes >= 8) {
		assert((reinterpret_cast<uintptr_t>(dst) & 7) == 0);
		assert((bytes & 7) == 0);
	}
	return std::memcpy(dst, src, bytes);
}

#define memcpy checkedCopy
#include "../../xnu26/files/iokit/Kernel/DirectPanelClear.inc"
#undef memcpy
static uintptr_t watchedBegin, watchedEnd;
static unsigned vectorStores;
static void *checkedVectorCopy(void *dst, const void *src, size_t bytes)
{
	auto at = reinterpret_cast<uintptr_t>(dst);
	if (at >= watchedBegin && at < watchedEnd) {
		assert(bytes == 16 && (at & 15) == 0 && bytes <= watchedEnd - at);
		vectorStores++;
	}
	return std::memcpy(dst, src, bytes);
}

#define __builtin_memcpy checkedVectorCopy
#define MINI_FB_YUV_HOST_TEST 1
#include "../../xnu26/files/iokit/Kernel/MiniFramebufferYuv.inc"
#undef __builtin_memcpy

static void check(int width, int height, int left, int top, int right, int bottom,
    int videoWidth, int videoHeight, bool fullRange, unsigned matrix)
{
	const int stride = width + 6;
	const int uiStride = width + 8;
	std::vector<uint32_t> ui(uiStride * height);
	std::vector<uint32_t> expected(stride * height, 0xdeadbeef);
	std::vector<uint32_t> actual = expected;
	for (int y = 0; y < height; y++) {
		for (int x = 0; x < width; x++) {
			unsigned alpha = (x + 17 * y) & 255;
			ui[y * uiStride + x] = (alpha << 24) | (alpha << 16) | ((alpha / 2) << 8) | (alpha / 3);
			expected[y * stride + x] = 0;
		}
	}
	const unsigned yStride = videoWidth + 3;
	const unsigned uvStride = (videoWidth + 1) / 2 * 2 + 4;
	std::vector<uint8_t> luma(yStride * videoHeight), chroma(uvStride * ((videoHeight + 1) / 2));
	for (size_t i = 0; i < luma.size(); i++) luma[i] = (uint8_t)(i * 37);
	for (size_t i = 0; i < chroma.size(); i++) chroma[i] = (uint8_t)(i * 19);
	fb_yuv420_plane_view view = {luma.data(), chroma.data(), (unsigned)videoWidth, (unsigned)videoHeight,
	    yStride, (unsigned)(videoWidth + 1) / 2, (unsigned)(videoHeight + 1) / 2, uvStride, fullRange, matrix};
	auto background = reinterpret_cast<uint8_t *>(expected.data());
	auto output = reinterpret_cast<uint8_t *>(actual.data());
	auto overlay = reinterpret_cast<uint8_t *>(ui.data());
	YuvJob job;
	assert(fbPrepareYuv420(job, background, width, height, stride * 4, &view,
	    0, 0, videoWidth, videoHeight, left, top, right, bottom));
	// Independent scalar sampling, including odd offsets and scale ratios.
	for (int y = job.cy0; y < job.cy1; y++) {
		int row = job.sy + (y - top) * job.sh / (bottom - top);
		for (int x = job.cx0; x < job.cx1; x++) {
			int col = job.sx + (x - left) * job.sw / (right - left);
			auto uv = (row / 2) * uvStride + (col & ~1);
			expected[y * stride + x] = fbYuvRgb<int32_t>(luma[row * yStride + col],
			    chroma[uv], chroma[uv + 1], fullRange, matrix) | 0xff000000u;
		}
	}
	std::fill(actual.begin(), actual.end(), 0xdeadbeef);
	for (int y = 0; y < height; ++y) std::fill_n(&actual[y * stride], width, 0);
	job.dstBase = output;
	fbDrawYuvShare(&job, 0, 1);
	assert(actual == expected);
	assert(fbCompositeOverRect(background, width, height, stride * 4, overlay, width, height,
	    uiStride * 4, FOURCC('B','G','R','A'), 0, 0, width, height, 0, 0, width, height));
	assert(!fbPrepareYuv420(job, output, width, height, stride * 4, &view,
	    0, 0, videoWidth, videoHeight, left, top, right, bottom, overlay, width * 4 - 1));
	assert(fbPrepareYuv420(job, output, width, height, stride * 4, &view,
	    0, 0, videoWidth, videoHeight, left, top, right, bottom, overlay, uiStride * 4));
	std::vector<uint32_t> columns(width, UINT32_MAX);
	int32_t geometry[5] = {0, videoWidth, left, right, 1};
	bool valid = true;
	fbYuvColumns(job, columns.data(), geometry, valid);
	assert((job.columns != nullptr) == (job.sw != job.dw));
	for (unsigned shares = 1; shares <= 8; shares++) {
		fbYuvColumns(job, columns.data(), geometry, valid);
		std::fill(actual.begin(), actual.end(), 0xdeadbeef);
		for (unsigned i = shares; i > 0; i--) fbDrawYuvShare(&job, i - 1, shares);
		assert(actual == expected);
	}
}

static void check_edges()
{
	constexpr unsigned width = 29, height = 7, vw = 37, vh = 11;
	unsigned cases = 0;
	for (unsigned padding = 0; padding < 4; padding++) {
		for (unsigned offset = 0; offset < 4; offset++) {
			for (int left = 0; left < 8; left++) {
				for (unsigned mode = 0; mode < 7; mode++) {
					unsigned stride = width + padding, uvWidth = mode == 5 ? 1 : (vw + 1) / 2;
					std::vector<uint32_t> actual(offset + stride * height + 4, 0xdeadbeef);
					auto expected = actual;
					std::vector<uint32_t> ui(width * height);
					for (unsigned i = 0; i < ui.size(); i++) {
						unsigned alpha = mode == 2 ? 255 : mode == 3 ? 0 :
						    mode == 4 && i % 8 < 4 ? 255 : (i * 17) & 255;
						ui[i] = alpha << 24 | alpha << 16 | (alpha / 2) << 8 | alpha / 3;
					}
					std::vector<uint8_t> luma(vw * vh), uv(uvWidth * 2 * ((vh + 1) / 2));
					for (size_t i = 0; i < luma.size(); i++) luma[i] = i * 37;
					for (size_t i = 0; i < uv.size(); i++) uv[i] = i * 19;
					unsigned matrix = mode % 3 == 0 ? 1 : mode % 3 == 1 ? 6 : 9;
					fb_yuv420_plane_view view = {luma.data(), uv.data(), vw, vh, vw,
					    uvWidth, (vh + 1) / 2, uvWidth * 2, bool(mode & 1), matrix};
					YuvJob job;
					assert(fbPrepareYuv420(job, (uint8_t *)(actual.data() + offset), width, height,
					    stride * 4, &view, 1, 1, 32, 9, left, -2, width - 2, height + 1,
					    mode ? (uint8_t *)ui.data() : nullptr, width * 4));
					std::vector<uint32_t> columns(width);
					int32_t geometry[5] = {};
					bool valid = false;
					if (mode != 6) fbYuvColumns(job, columns.data(), geometry, valid);
					for (unsigned y = 0; y < height; y++) {
						for (unsigned x = 0; x < width; x++) {
							uint32_t value = mode ? ui[y * width + x] : 0xdeadbeef;
							if ((int)x >= job.cx0 && (int)x < job.cx1) {
								unsigned row = job.sy + ((int)y - job.py0) * job.sh / job.dh;
								unsigned col = job.sx + ((int)x - job.px0) * job.sw / job.dw;
								unsigned uvcol = std::min(col / 2, uvWidth - 1);
								auto pixel = fbYuvRgb<int32_t>(luma[row * vw + col],
								    uv[(row / 2) * uvWidth * 2 + uvcol * 2],
								    uv[(row / 2) * uvWidth * 2 + uvcol * 2 + 1], view.fullRange, matrix);
								value = fbBlendPremulSrcOver(pixel | 0xff000000u, mode ? value : 0);
							}
							expected[offset + y * stride + x] = value;
						}
					}
					watchedBegin = (uintptr_t)(actual.data() + offset);
					watchedEnd = watchedBegin + stride * height * 4;
					for (unsigned shares : {1u, 3u, 44u}) {
						std::fill(actual.begin(), actual.end(), 0xdeadbeef);
						vectorStores = 0;
						for (unsigned i = shares; i > 0; i--) fbDrawYuvShare(&job, i - 1, shares);
						assert(actual == expected);
						unsigned vectors = 0;
						if (mode != 5 && mode != 6) {
							for (unsigned y = 0; y < height; y++) {
								auto address = watchedBegin + (y * stride + job.cx0) * 4;
								int first = job.cx0 + ((-address) & 15) / 4;
								vectors += std::max(0, job.cx1 - first) / 4;
							}
						}
						assert(vectorStores == vectors);
						cases++;
					}
				}
			}
		}
	}
	watchedBegin = watchedEnd = 0;
	printf("YUV alignment, clipping, opacity, incomplete chroma and scalar fallback: %u cases passed\n", cases);
}

static void check_opaque_video_not_read()
{
	size_t size = sysconf(_SC_PAGESIZE);
	void *unreadable = mmap(nullptr, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	assert(unreadable != MAP_FAILED);
	constexpr unsigned width = 29, height = 7;
	fb_yuv420_plane_view view = {(uint8_t *)unreadable, (uint8_t *)unreadable,
	    width, height, width, (width + 1) / 2, (height + 1) / 2, width + 1, false, 1};
	std::vector<uint32_t> ui(width * height, 0xff876543);
	for (unsigned offset = 0; offset < 4; offset++) {
		std::vector<uint32_t> actual(offset + ui.size(), 0);
		YuvJob job;
		assert(fbPrepareYuv420(job, (uint8_t *)(actual.data() + offset), width, height, width * 4,
		    &view, 0, 0, width, height, 0, 0, width, height, (uint8_t *)ui.data(), width * 4));
		for (unsigned share = 0; share < 3; share++) fbDrawYuvShare(&job, share, 3);
		assert(std::equal(ui.begin(), ui.end(), actual.begin() + offset));
	}
	assert(munmap(unreadable, size) == 0);
	puts("Opaque overlays require zero underlying video reads");
}

int main()
{
	// A disappearing layer may be entirely above or left of the panel.
	uint32_t dst = 0xff000000, src = 0xffffffff;
	for (int x : {-2, 0}) {
		int y = -2 - x;
		assert(!fbCompositeOverRect((uint8_t *)&dst, 1, 1, 4, (uint8_t *)&src, 1, 1, 4,
		    FOURCC('B','G','R','A'), 0, 0, 1, 1, x, y, x + 1, y + 1));
		assert(dst == 0xff000000);
	}
	check_edges();
	check_opaque_video_not_read();
	// Every opacity and destination value, including saturated components.
	for (int alpha = 0; alpha < 256; alpha++) {
		for (int pixel = 0; pixel < 256; pixel += 4) {
			fb_i32x4 rgb, ui;
			for (int lane = 0; lane < 4; lane++) {
				rgb[lane] = (pixel + lane) * 0x10101;
				ui[lane] = (int32_t)((uint32_t)alpha << 24 | (alpha << 16) | (255 << 8));
			}
			fb_i32x4 result = fbOverlay4(rgb, ui);
			for (int lane = 0; lane < 4; lane++) {
				assert((result[lane] | 0xff000000u) == fbBlendPremulSrcOver(rgb[lane] | 0xff000000u, ui[lane]));
			}
		}
	}
	// Exercise both sides of the 64-byte threshold in XNU's arm64 bcopy.s.
	for (unsigned first : {0u, 1u}) {
		for (unsigned count = 0; count <= 65; count++) {
			alignas(8) uint32_t src[68], dst[68] = {};
			for (unsigned i = 0; i < 68; i++) src[i] = i + 1;
			direct_panel_copy(dst + first, src, count);
			for (unsigned i = 0; i < 68; i++) {
				assert(dst[i] == (i >= first && i < first + count ? src[i - first] : 0));
			}
		}
	}
	check(1272, 2800, 0, 354, 1272, 1069, 1272, 715, false, 1);
	check(1272, 2800, 0, 354, 1272, 1069, 1920, 1080, false, 1);
	// Safari transitions on PLQ110: 68-byte margins and an odd right edge.
	check(1272, 2800, 17, 380, 1255, 1076, 1238, 696, false, 1);
	check(1272, 2800, 3, 358, 1263, 1067, 1260, 709, false, 1);
	check(65, 45, 12, 7, 37, 8, 17, 1, true, 1);
	for (unsigned matrix : {1u, 6u, 9u}) {
		for (bool full : {false, true}) {
			check(65, 45, -3, -7, 45, 34, 25, 21, full, matrix);
			check(65, 45, 9, 5, 70, 50, 101, 75, full, matrix);
			check(65, 45, 0, 0, 65, 45, 65, 45, full, matrix);
		}
	}
}
