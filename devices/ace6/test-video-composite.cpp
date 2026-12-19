/* Compare one-pass video composition against the original two-pass result. */
#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>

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
#define MINI_FB_YUV_HOST_TEST 1
#include "../../xnu26/files/iokit/Kernel/MiniFramebufferYuv.inc"
#undef memcpy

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
	assert(fbDrawYuv420Rect(background, width, height, stride * 4, &view,
	    0, 0, videoWidth, videoHeight, left, top, right, bottom));
	assert(fbCompositeOverRect(background, width, height, stride * 4, overlay, width, height,
	    uiStride * 4, FOURCC('B','G','R','A'), 0, 0, width, height, 0, 0, width, height));
	assert(!fbDrawYuv420Rect(output, width, height, stride * 4, &view,
	    0, 0, videoWidth, videoHeight, left, top, right, bottom, overlay, width * 4 - 1));
	assert(fbDrawYuv420Rect(output, width, height, stride * 4, &view,
	    0, 0, videoWidth, videoHeight, left, top, right, bottom, overlay, uiStride * 4));
	assert(actual == expected);
}

int main()
{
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
	// Safari transitions on PLQ110: 68-byte margins and an odd right edge.
	check(1272, 2800, 17, 380, 1255, 1076, 1238, 696, false, 1);
	check(1272, 2800, 3, 358, 1263, 1067, 1260, 709, false, 1);
	for (unsigned matrix : {1u, 6u, 9u}) {
		for (bool full : {false, true}) {
			check(65, 45, -3, -7, 45, 34, 25, 21, full, matrix);
			check(65, 45, 9, 5, 70, 50, 101, 75, full, matrix);
			check(65, 45, 0, 0, 65, 45, 65, 45, full, matrix);
		}
	}
}
