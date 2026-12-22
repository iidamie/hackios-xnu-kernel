/*
 * Biplanar 8-bit YUV ('420v'/'420f') overlay scanout and multi-layer premultiplied srcOver
 * compositing for MiniIOMobileFramebuffer. Included by MiniIOMobileFramebuffer.cpp and by the
 * host unit test (MINI_FB_YUV_HOST_TEST).
 */

#ifndef _MINI_FRAMEBUFFER_YUV_H
#define _MINI_FRAMEBUFFER_YUV_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "DirectPanelClear.inc"

#ifndef FOURCC
#define FOURCC(a, b, c, d) ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 | (uint32_t)(c) << 8 | (uint32_t)(d))
#endif

static inline int32_t
fbClampU8(int32_t v)
{
	return v < 0 ? 0 : (v > 255 ? 255 : v);
}

typedef int32_t fb_i32x4 __attribute__((vector_size(16)));

static inline fb_i32x4
fbClampU8(fb_i32x4 v)
{
	const fb_i32x4 zero = {};
	return v < 0 ? zero : (v > 255 ? zero + 255 : v);
}

static inline bool
fbIsBiplanarYuv8(uint32_t pixelFormat, uint32_t planeCount)
{
	return planeCount == 2 &&
	    (pixelFormat == FOURCC('4', '2', '0', 'v') || pixelFormat == FOURCC('4', '2', '0', 'f'));
}

static inline bool
fbDpuYuvMatrixSupported(uint32_t matrix)
{
	return matrix == 0 || matrix == 1 || matrix == 5 || matrix == 6 || matrix == 9 || matrix == 10;
}

/*
 * Convert one or four 8-bit YCbCr samples to RGB. The caller sets opaque alpha.
 * matrix uses Apple/CICP IOSurfaceYCbCrMatrix values: 1 = BT.709, 9/10 = BT.2020, 0/5/6 = BT.601.
 */
template<typename T>
static inline T
fbYuvRgb(T y8, T cb8, T cr8, bool fullRange, uint32_t matrix)
{
	T cb = cb8 - 128;
	T cr = cr8 - 128;
	T r, g, b;

	if (fullRange) {
		T y = y8;
		if (matrix == 1u) {
			r = fbClampU8(y + ((403 * cr + 128) >> 8));
			g = fbClampU8(y - ((48 * cb + 120 * cr + 128) >> 8));
			b = fbClampU8(y + ((475 * cb + 128) >> 8));
		} else if (matrix == 9u || matrix == 10u) {
			r = fbClampU8(y + ((378 * cr + 128) >> 8));
			g = fbClampU8(y - ((42 * cb + 146 * cr + 128) >> 8));
			b = fbClampU8(y + ((482 * cb + 128) >> 8));
		} else {
			r = fbClampU8(y + ((359 * cr + 128) >> 8));
			g = fbClampU8(y - ((88 * cb + 183 * cr + 128) >> 8));
			b = fbClampU8(y + ((454 * cb + 128) >> 8));
		}
	} else {
		T yy = 298 * (y8 - 16);
		if (matrix == 1u) {
			r = fbClampU8((yy + 459 * cr + 128) >> 8);
			g = fbClampU8((yy - 55 * cb - 136 * cr + 128) >> 8);
			b = fbClampU8((yy + 541 * cb + 128) >> 8);
		} else if (matrix == 9u || matrix == 10u) {
			r = fbClampU8((yy + 430 * cr + 128) >> 8);
			g = fbClampU8((yy - 48 * cb - 166 * cr + 128) >> 8);
			b = fbClampU8((yy + 548 * cb + 128) >> 8);
		} else {
			r = fbClampU8((yy + 409 * cr + 128) >> 8);
			g = fbClampU8((yy - 100 * cb - 208 * cr + 128) >> 8);
			b = fbClampU8((yy + 516 * cb + 128) >> 8);
		}
	}
	return b | (g << 8) | (r << 16);
}

/* Premultiplied srcOver: out = clamp255(src + dst * (255 - srcA) / 255), BGRA8888 little-endian. */
static inline uint32_t
fbBlendPremulSrcOver(uint32_t dst, uint32_t src)
{
	uint32_t sa = src >> 24;
	if (src == 0u) {
		return dst;
	}
	if (sa == 255u) {
		return src;
	}
	uint32_t inv = 255u - sa;
	uint32_t sb = src & 0xffu, sg = (src >> 8) & 0xffu, sr = (src >> 16) & 0xffu;
	uint32_t db = dst & 0xffu, dg = (dst >> 8) & 0xffu, dr = (dst >> 16) & 0xffu, da = dst >> 24;
	uint32_t ob = sb + ((db * inv + 127u) / 255u);
	uint32_t og = sg + ((dg * inv + 127u) / 255u);
	uint32_t or_ = sr + ((dr * inv + 127u) / 255u);
	uint32_t oa = sa + ((da * inv + 127u) / 255u);
	if (ob > 255u) ob = 255u;
	if (og > 255u) og = 255u;
	if (or_ > 255u) or_ = 255u;
	if (oa > 255u) oa = 255u;
	return ob | (og << 8) | (or_ << 16) | (oa << 24);
}

struct fb_yuv420_plane_view {
	const uint8_t * yBase;
	const uint8_t * uvBase;
	uint32_t        yW, yH, yBPR;
	uint32_t        uvW, uvH, uvBPR;
	bool            fullRange;
	uint32_t        matrix;
};

struct YuvJob {
	uint8_t *dstBase;
	uint32_t dstW, dstH, dstRowBytes;
	const fb_yuv420_plane_view *view;
	int32_t sx, sy, sw, sh, px0, py0, cx0, cy0, cx1, cy1;
	int64_t dw, dh;
	bool clearBackground;
	const uint8_t *overlay;
	uint32_t overlayStride;
	const uint32_t *columns;
	uint8_t *nv12;
	uint32_t nv12Pitch;
};

/* Validate once before handing any rows to the panel workers. */
static bool
fbPrepareYuv420(YuvJob &job, uint8_t * dstBase, uint32_t dstW, uint32_t dstH, uint32_t dstRowBytes,
    const struct fb_yuv420_plane_view * v,
    int32_t sx, int32_t sy, int32_t sw, int32_t sh,
    int32_t px0, int32_t py0, int32_t px1, int32_t py1,
    const uint8_t *overlay = nullptr, uint32_t overlayStride = 0, bool clearBackground = false)
{
	if (dstBase == NULL || v == NULL || v->yBase == NULL || v->uvBase == NULL ||
	    dstW == 0 || dstH == 0 || dstRowBytes / 4 < dstW ||
	    (overlay && overlayStride / 4 < dstW) ||
	    v->yW == 0 || v->yH == 0 || v->uvW == 0 || v->uvH == 0 ||
	    v->yBPR < v->yW || v->uvBPR / 2 < v->uvW) {
		return false;
	}
	if (sw <= 0 || sh <= 0) {
		sx = sy = 0;
		sw = (int32_t) v->yW;
		sh = (int32_t) v->yH;
	}
	if (sx < 0 || sy < 0 || (uint32_t) sx >= v->yW || (uint32_t) sy >= v->yH) {
		return false;
	}
	if ((uint64_t) (uint32_t) sx + (uint64_t) (uint32_t) sw > v->yW) {
		sw = (int32_t) (v->yW - (uint32_t) sx);
	}
	if ((uint64_t) (uint32_t) sy + (uint64_t) (uint32_t) sh > v->yH) {
		sh = (int32_t) (v->yH - (uint32_t) sy);
	}
	if (sw <= 0 || sh <= 0 || px1 <= px0 || py1 <= py0 || px1 <= 0 || py1 <= 0) {
		return false;
	}

	int32_t cx0 = px0 < 0 ? 0 : px0;
	int32_t cy0 = py0 < 0 ? 0 : py0;
	int32_t cx1 = (uint32_t) px1 > dstW ? (int32_t) dstW : px1;
	int32_t cy1 = (uint32_t) py1 > dstH ? (int32_t) dstH : py1;
	if (cx1 <= cx0 || cy1 <= cy0) {
		return false;
	}

	job = {dstBase, dstW, dstH, dstRowBytes, v, sx, sy, sw, sh, px0, py0, cx0, cy0, cx1, cy1,
	    (int64_t)px1 - px0, (int64_t)py1 - py0, clearBackground, overlay, overlayStride, nullptr, nullptr, 0};
	return true;
}

/* Nearest-neighbour scaling has the same sample positions on every row.
 * Share drawLayer's unfiltered map, prepared before publishing the job. */
static void
fbYuvColumns(YuvJob &job, uint32_t *columns, int32_t (&geometry)[5], bool &valid)
{
	if (!columns || job.sw == job.dw) return;
	int32_t key[5] = {job.sx, job.sw, job.px0, (int32_t)(job.px0 + job.dw), 0};
	if (!valid || memcmp(geometry, key, sizeof(key)) != 0) {
		for (int32_t x = job.cx0; x < job.cx1; x++) {
			columns[x] = (uint32_t)(job.sx + ((int64_t)x - job.px0) * job.sw / job.dw);
		}
		memcpy(geometry, key, sizeof(key));
		valid = true;
	}
	job.columns = columns;
}

/* The video is opaque. The reciprocal below is exact for the full 0..65025
 * product range of the scalar srcOver operation, including halfway rounding. */
template<bool KeepAlpha = false>
static inline fb_i32x4
fbOverlay4(fb_i32x4 rgb, fb_i32x4 ui)
{
	fb_i32x4 inverse = 255 - ((ui >> 24) & 255);
	auto channel = [&](unsigned shift) {
		fb_i32x4 product = ((rgb >> shift) & 255) * inverse + 128;
		fb_i32x4 scaled = (product + (product >> 8)) >> 8;
		typedef uint32_t rgba4 __attribute__((vector_size(16)));
		return (fb_i32x4)((rgba4)fbClampU8(((ui >> shift) & 255) + scaled) << shift);
	};
	fb_i32x4 result = channel(0) | channel(8) | channel(16);
	if (KeepAlpha) result |= channel(24);
	return result;
}

/* Split each plane independently. Only the last share extends odd-height
 * crops, always from the original IOSurface, never from another worker. */
static void
fbStageNv12(const YuvJob &job, unsigned share, unsigned shares)
{
	auto copy = [share, shares](uint8_t *dst, uint32_t stride, const uint8_t *src,
	    uint32_t sourceStride, uint32_t bytes, uint32_t rows, uint32_t paddedRows, bool fullWidth) {
		uint32_t first = rows * share / shares, end = rows * (share + 1) / shares;
		if (fullWidth && first < end) {
			/* Only bridge padding inside a share. Cropped pixels and the
			 * last row's possibly unmapped padding are never part of it. */
			direct_panel_copy_rows(dst + first * stride, stride, src + (size_t)first * sourceStride,
			    sourceStride, bytes / 4, end - first);
		} else {
			for (uint32_t y = first; y < end; y++) {
				direct_panel_copy((uint32_t *)(dst + y * stride), src + (size_t)y * sourceStride, bytes / 4);
			}
		}
		if (share + 1 == shares && paddedRows > rows) {
			direct_panel_copy((uint32_t *)(dst + rows * stride), src + (size_t)(rows - 1) * sourceStride, bytes / 4);
		}
	};
	const auto &v = *job.view;
	const uint32_t fetch = (job.sh + 1u) & ~1u;
	const uint32_t uvRows = job.sy / 2 + fetch / 2 > v.uvH ? fetch / 2 - 1 : fetch / 2;
	copy(job.nv12, job.nv12Pitch, v.yBase + (size_t)job.sy * v.yBPR + job.sx,
	    v.yBPR, job.sw, job.sh, fetch, job.sx == 0 && (uint32_t)job.sw == v.yW);
	copy(job.nv12 + fetch * job.nv12Pitch, job.nv12Pitch, v.uvBase + (size_t)(job.sy / 2) * v.uvBPR + job.sx,
	    v.uvBPR, job.sw, uvRows, fetch / 2, job.sx == 0 && (uint32_t)job.sw / 2 == v.uvW);
}

static void
fbStageYuvShare(const YuvJob &job, unsigned share, unsigned shares)
{
	/* A null view on an NV12 job means that the reader is already released. */
	if (job.view) fbStageNv12(job, share, shares);
	if (!job.overlay) return;
	uint32_t first = job.dstH * share / shares, end = job.dstH * (share + 1) / shares;
	direct_panel_copy_rows(job.dstBase + first * job.dstRowBytes, job.dstRowBytes,
	    job.overlay + (size_t)first * job.overlayStride, job.overlayStride, job.dstW, end - first);
}

/* Split each of the three bands independently. Splitting the panel at its
 * midpoint would put a landscape video near the top on just one core. */
static void
fbDrawYuvShare(const YuvJob *job, unsigned share, unsigned shares)
{
	if (job->nv12) {
		fbStageYuvShare(*job, share, shares);
		return;
	}
	auto boundary = [shares](uint32_t first, uint32_t end, unsigned part) {
		return first + (end - first) * (uint64_t)part / shares;
	};
	uint8_t *dstBase = job->dstBase;
	const uint8_t *overlay = job->overlay;
	const uint32_t dstW = job->dstW, dstRowBytes = job->dstRowBytes, overlayStride = job->overlayStride;
	const auto *v = job->view;
	const int32_t sx = job->sx, sy = job->sy, sw = job->sw, sh = job->sh;
	const int32_t px0 = job->px0, py0 = job->py0, cx0 = job->cx0, cx1 = job->cx1;
	const int64_t dw = job->dw, dh = job->dh;

	/* With a full BGRA overlay, the background outside the video is zero.
	 * Premultiplied srcOver there is a copy. Inside, blend before the only
	 * store to scanout: reading a write-combined panel mapping is expensive. */
	if (overlay || job->clearBackground) {
		auto backgroundBand = [&](uint32_t first, uint32_t end) {
			uint32_t stop = boundary(first, end, share + 1);
			uint32_t start = boundary(first, end, share);
			if (start == stop) return;
			if (overlay) {
				direct_panel_copy_rows(dstBase + (size_t)start * dstRowBytes, dstRowBytes,
				    overlay + (size_t)start * overlayStride, overlayStride, dstW, stop - start);
			} else {
				for (uint32_t y = start; y < stop; y++) {
					direct_panel_clear(dstBase + (size_t)y * dstRowBytes, (size_t)dstW * 4u);
				}
			}
		};
		backgroundBand(0, job->cy0);
		backgroundBand(job->cy1, job->dstH);
	}
	int32_t cy0 = boundary(job->cy0, job->cy1, share);
	int32_t cy1 = boundary(job->cy0, job->cy1, share + 1);
	for (int32_t y = cy0; y < cy1; y++) {
		uint32_t syRow = (uint32_t)(sy + ((int64_t)y - py0) * sh / dh);
		if (syRow >= v->yH) {
			syRow = v->yH - 1u;
		}
		uint32_t uvRow = syRow >> 1;
		if (uvRow >= v->uvH) {
			uvRow = v->uvH - 1u;
		}
		const uint8_t * yPtr = v->yBase + (size_t) syRow * v->yBPR;
		const uint8_t * uvPtr = v->uvBase + (size_t) uvRow * v->uvBPR;
		uint32_t * to = (uint32_t *) (dstBase + (size_t) y * dstRowBytes);
		const uint32_t *ui = nullptr;
		if (overlay) {
			ui = (const uint32_t *)(overlay + (size_t)y * overlayStride);
			if (cx0 > 0) direct_panel_copy(to, ui, cx0);
			if ((uint32_t)cx1 < dstW) direct_panel_copy(to + cx1, ui + cx1, dstW - cx1);
		} else if (job->clearBackground) {
			if (cx0 > 0) direct_panel_clear(to, (size_t)cx0 * 4u);
			if ((uint32_t)cx1 < dstW) direct_panel_clear(to + cx1, (size_t)(dstW - cx1) * 4u);
		}

		auto drawPixel = [&](int32_t x) {
			uint32_t foreground = ui ? ui[x] : 0;
			if ((foreground >> 24) == 255u) {
				to[x] = foreground;
				return;
			}
			int64_t column = (int64_t)x - px0;
			uint32_t sxCol = job->columns ? job->columns[x] : (uint32_t)(sx + (sw == dw ? column : column * sw / dw));
			if (sxCol >= v->yW) {
				sxCol = v->yW - 1u;
			}
			uint32_t uvCol = sxCol >> 1;
			if (uvCol >= v->uvW) {
				uvCol = v->uvW - 1u;
			}
			uint8_t y8 = yPtr[sxCol];
			uint8_t cb8 = uvPtr[uvCol * 2u];
			uint8_t cr8 = uvPtr[uvCol * 2u + 1u];
			uint32_t video = fbYuvRgb<int32_t>(y8, cb8, cr8, v->fullRange, v->matrix) | 0xff000000u;
			to[x] = fbBlendPremulSrcOver(video, foreground);
		};
		int32_t x = cx0;
		/* Peel at most three clipped pixels so the rest of every eligible row
		 * uses naturally aligned vector stores, including padded row strides. */
		if ((job->columns || sw == dw) && v->uvW >= v->yW / 2 + (v->yW & 1)) {
			for (; x < cx1 && ((uintptr_t)(to + x) & 15); x++) drawPixel(x);
			for (; cx1 - x >= 4; x += 4) {
				fb_i32x4 foreground = {};
				if (ui) {
					__builtin_memcpy(&foreground, ui + x, sizeof(foreground));
					/* Opaque source-over has no dependency on the video beneath it. */
					uint32_t alpha = (uint32_t)(foreground[0] & foreground[1] & foreground[2] & foreground[3]) >> 24;
					if (alpha == 255u) {
						__builtin_memcpy(to + x, &foreground, sizeof(foreground));
						continue;
					}
				}
				fb_i32x4 luma, cb, cr;
				for (int lane = 0; lane < 4; lane++) {
					uint32_t col = job->columns ? job->columns[x + lane] :
					    (uint32_t)((int64_t)x + lane - px0 + sx);
					luma[lane] = yPtr[col];
					cb[lane] = uvPtr[col & ~1u];
					cr[lane] = uvPtr[col | 1u];
				}
				fb_i32x4 rgb = fbYuvRgb(luma, cb, cr, v->fullRange, v->matrix);
				if (ui) rgb = fbOverlay4(rgb, foreground);
				rgb |= (int32_t)0xff000000u;
				__builtin_memcpy(to + x, &rgb, sizeof(rgb));
			}
		}
		for (; x < cx1; x++) drawPixel(x);
	}
}

/*
 * Composite a single-plane 32-bit BGRA8888 (or 'l10r') rectangle over an existing BGRA8888
 * framebuffer using premultiplied srcOver.
 */
static bool
fbCompositeOverRect(uint8_t * dstBase, uint32_t dstW, uint32_t dstH, uint32_t dstRowBytes,
    const uint8_t * srcBase, uint32_t srcW, uint32_t srcH, uint32_t srcRowBytes, uint32_t pixelFormat,
    int32_t sx, int32_t sy, int32_t sw, int32_t sh,
    int32_t px0, int32_t py0, int32_t px1, int32_t py1)
{
	if (dstBase == NULL || srcBase == NULL || dstW == 0 || dstH == 0 ||
	    dstRowBytes < dstW * 4u || srcW == 0 || srcH == 0 || srcRowBytes < srcW * 4u) {
		return false;
	}
	if (sw <= 0 || sh <= 0) {
		sx = sy = 0;
		sw = (int32_t) srcW;
		sh = (int32_t) srcH;
	}
	if (sx < 0 || sy < 0 || (uint32_t) sx >= srcW || (uint32_t) sy >= srcH) {
		return false;
	}
	if ((uint64_t) (uint32_t) sx + (uint64_t) (uint32_t) sw > srcW) {
		sw = (int32_t) (srcW - (uint32_t) sx);
	}
	if ((uint64_t) (uint32_t) sy + (uint64_t) (uint32_t) sh > srcH) {
		sh = (int32_t) (srcH - (uint32_t) sy);
	}
	/* Reject fully clipped rectangles before comparing signed endpoints
	 * with the unsigned panel dimensions. */
	if (sw <= 0 || sh <= 0 || px1 <= px0 || py1 <= py0 || px1 <= 0 || py1 <= 0) {
		return false;
	}

	int32_t cx0 = px0 < 0 ? 0 : px0;
	int32_t cy0 = py0 < 0 ? 0 : py0;
	int32_t cx1 = (uint32_t) px1 > dstW ? (int32_t) dstW : px1;
	int32_t cy1 = (uint32_t) py1 > dstH ? (int32_t) dstH : py1;
	if (cx1 <= cx0 || cy1 <= cy0) {
		return false;
	}

	bool isL10r = pixelFormat == FOURCC('l', '1', '0', 'r');
	int64_t dw = (int64_t) px1 - px0;
	int64_t dh = (int64_t) py1 - py0;

	for (int32_t y = cy0; y < cy1; y++) {
		uint32_t syRow = (uint32_t) (sy + ((int64_t)y - py0) * sh / dh);
		if (syRow >= srcH) {
			syRow = srcH - 1u;
		}
		const uint32_t * from = (const uint32_t *) (srcBase + (size_t) syRow * srcRowBytes);
		uint32_t * to = (uint32_t *) (dstBase + (size_t) y * dstRowBytes);

		for (int32_t x = cx0; x < cx1; x++) {
			uint32_t sxCol = (uint32_t) (sx + ((int64_t)x - px0) * sw / dw);
			if (sxCol >= srcW) {
				sxCol = srcW - 1u;
			}
			uint32_t sp = from[sxCol];
			if (isL10r) {
				uint32_t b = ((sp & 0x3ffu) * 255u + 511u) / 1023u;
				uint32_t g = (((sp >> 10) & 0x3ffu) * 255u + 511u) / 1023u;
				uint32_t r = (((sp >> 20) & 0x3ffu) * 255u + 511u) / 1023u;
				uint32_t a = ((sp >> 30) & 0x3u) * 85u;
				sp = b | (g << 8) | (r << 16) | (a << 24);
			}
			if (sp == 0u) {
				continue;
			}
			uint32_t sa = sp >> 24;
			to[x] = (sa == 255u) ? sp : fbBlendPremulSrcOver(to[x], sp);
		}
	}
	return true;
}

#ifndef MINI_FB_YUV_HOST_TEST

/* Crop into a tightly bounded pair of linear planes. Staging preserves
 * IOSurface reuse at SwapEnd and keeps all fetches inside splash memory. */
static bool
dpu_mix_plan(YuvJob &job, bool early = false)
{
	if (!dpuMix.capable || !flip.ready || flip.pending != early || flip.rgb_triple ||
	    (early && !job.overlay) ||
	    (!job.overlay && (job.clearBackground || job.px0 != 0 || job.py0 != 0 ||
	     job.dw != MIX_WIDTH || job.dh != flip.rows)) ||
	    job.dstBase != flip.va[flip_next_slot()] || job.dstRowBytes != flip_native_stride(flip_next_slot(), FLIP_ACE6_ROW_BYTES) ||
	    job.dstW != MIX_WIDTH || job.dstH != flip.rows || job.px0 < 0 || job.px0 + job.dw > MIX_WIDTH ||
	    job.py0 < 0 || job.py0 + job.dh > flip.rows || job.sw < 16 || job.sh < 16 ||
	    (job.sw & 3) || ((job.sx | job.sy) & 1) || job.sw > 4096 || job.sh > 4096 ||
	    job.sw > 4 * job.dw || job.sh > 4 * job.dh || job.dw > 4 * job.sw || job.dh > 4 * job.sh) return false;
	const auto &v = *job.view;
	uint32_t w = job.sw, h = job.sh, pitch = (w + 63u) & ~63u;
	/* Both mixers need a real video rectangle. Only split where the exact
	 * source coordinate lands on a chroma pair, so both initial phases are
	 * zero. Fractional seams use the existing software sampler. */
	uint32_t left = job.px0, output = job.dw;
	if (left + 16 > MIX_HALF || left + output < MIX_HALF + 16) return false;
	uint32_t seam = (MIX_HALF - left) * w;
	if (seam % (2 * output) || seam / output < 8 || w - seam / output < 8) return false;
	mix_geometry plan = {w, h, pitch, (uint32_t)job.py0, (uint32_t)job.dh, v.matrix, v.fullRange,
	    false, left, output, 0, false, false};
	plan.overlay = job.overlay != nullptr;
	uint32_t fetch = plan.fetch_rows();
	if (pitch * (fetch + fetch / 2) > MIX_VIDEO_BYTES || (job.sx + w) / 2 > v.uvW ||
	    job.sx + w > v.yW || job.sy + h > v.yH || (job.sy + h) / 2 > v.uvH ||
	    !fbDpuYuvMatrixSupported(v.matrix)) return false;
	if (early) {
		/* The submitted pair owns the other half. The pair still on the
		 * panel owns one bank in ours. Leave full-size and RGB frames
		 * on the normal retirement path, including mode transitions. */
		const auto &live = dpuMix.previous;
		constexpr uint32_t bank = MIX_VIDEO_BYTES / 2;
		if (!flip.was_mixed || !dpuMix.active || live.rgb || dpuMix.current.rgb ||
		    (unsigned)flip.previous != flip_next_slot() || flip.previous > 1 ||
		    live.pitch * (live.fetch_rows() * 3 / 2) > bank || pitch * (fetch * 3 / 2) > bank) return false;
		plan.offset = live.offset == 0 ? bank : 0;
	}
	job.nv12 = dpuMix.video + flip_next_slot() * MIX_VIDEO_BYTES + plan.offset;
	job.nv12Pitch = pitch;
	dpuMix.next = plan;
	return true;
}

/* Sample the two retained planes only for capture or handback. Like
 * software scanout this uses nearest samples, before QSEED filtering. */
static uint32_t
dpu_mix_sample(uint32_t x, uint32_t y, uint32_t ui)
{
	const auto &g = dpuMix.current;
	if (y < g.top || y >= g.top + g.rows || x < g.left || x >= g.left + g.output_width) return ui;
	const uint8_t *base = dpuMix.video + flip.shown * MIX_VIDEO_BYTES + g.offset;
	if (g.rgb) {
		const uint32_t *overlay = (const uint32_t *)(base + (y - g.top) * g.pitch);
		uint32_t foreground = overlay[x - g.left];
		if (g.rgb10) foreground = dpu_scale_l10r_to_bgra(foreground);
		return fbBlendPremulSrcOver(ui, foreground);
	}
	uint32_t sx = (x - g.left) * g.width / g.output_width, sy = (y - g.top) * g.height / g.rows;
	const uint8_t *uv = base + (g.fetch_rows() + sy / 2) * g.pitch + (sx & ~1u);
	uint32_t rgb = fbYuvRgb<int32_t>(base[sy * g.pitch + sx], uv[0], uv[1], g.full, g.matrix);
	if (!g.overlay) return rgb | 0xff000000u;
	if ((ui >> 24) == 255) return ui;
	return fbBlendPremulSrcOver(rgb | 0xff000000u, ui);
}

static inline uint32_t
fbSurfaceYCbCrMatrix(const MiniIOSurface * s)
{
	if (s == NULL || s->kbase == NULL) {
		return 0;
	}
	if (s->sharedABI == MINISURF_ABI26) {
		return ((const uint8_t *) s->shared())[0x6e];
	}
	uint32_t v = 0;
	memcpy(&v, (const uint8_t *) s->shared() + 0x24, sizeof(v));
	return v;
}

static bool
fbValidateYuv420Surface(const MiniIOSurface * s, struct fb_yuv420_plane_view * out)
{
	if (s == NULL || s->kpixels == NULL || !fbIsBiplanarYuv8(s->info.pixelFormat, s->info.planeCount)) {
		return false;
	}
	const struct minisurf_plane * p0 = &s->planes[0];
	const struct minisurf_plane * p1 = &s->planes[1];
	uint32_t yW = p0->width ? p0->width : s->info.width;
	uint32_t yH = p0->height ? p0->height : s->info.height;
	uint32_t yBPR = p0->bytesPerRow ? p0->bytesPerRow : s->info.bytesPerRow;
	uint32_t yBPE = p0->bytesPerElement ? p0->bytesPerElement : 1u;
	uint32_t uvW = p1->width;
	uint32_t uvH = p1->height;
	uint32_t uvBPR = p1->bytesPerRow;
	uint32_t uvBPE = p1->bytesPerElement ? p1->bytesPerElement : 2u;

	if (yW == 0 || yH == 0 || uvW == 0 || uvH == 0 || yBPE != 1u || uvBPE != 2u ||
	    yBPR < yW || uvBPR / 2 < uvW) {
		return false;
	}
	uint64_t yEnd = (uint64_t) p0->offset + (uint64_t) (yH - 1u) * yBPR + yW;
	uint64_t uvEnd = (uint64_t) p1->offset + (uint64_t) (uvH - 1u) * uvBPR + (uint64_t) uvW * 2u;
	if (yEnd > s->info.allocSize || uvEnd > s->info.allocSize) {
		return false;
	}
	out->yBase = s->kpixels + p0->offset;
	out->uvBase = s->kpixels + p1->offset;
	out->yW = yW;
	out->yH = yH;
	out->yBPR = yBPR;
	out->uvW = uvW;
	out->uvH = uvH;
	out->uvBPR = uvBPR;
	out->fullRange = s->info.pixelFormat == FOURCC('4', '2', '0', 'f');
	out->matrix = fbSurfaceYCbCrMatrix(s);
	return true;
}

/* A full-panel, unscaled UI can be consumed directly by the YUV pass. */
static bool
fbPanelOverlay(const uint8_t *swap, unsigned layer, MiniIOSurface *s, uint32_t width, uint32_t height)
{
	if (!s || !s->kpixels || s->info.planeCount || s->info.bytesPerElement != 4 ||
	    s->info.pixelFormat != FOURCC('B', 'G', 'R', 'A') || s->info.width < width ||
	    s->info.height < height || s->info.bytesPerRow / 4 < width || !width || !height) {
		return false;
	}
	uint64_t end = s->info.offset + (uint64_t)(height - 1) * s->info.bytesPerRow + (uint64_t)width * 4;
	uint32_t rect[] = {0, 0, width, height};
	return end <= s->info.allocSize && !memcmp(swap + SWAP_SOURCE(layer), rect, sizeof(rect)) &&
	    !memcmp(swap + SWAP_DEST(layer), rect, sizeof(rect));
}

/* Only explicit, native-panel video pairs can overlap the CTL wait. Keep the
 * job local to this swap. After release, even a timeout must never reread it. */
struct EarlyVideo {
	YuvJob job;
	uint64_t begin, end, released;
};

static unsigned
fbStagePendingVideo(EarlyVideo &early, const uint8_t *swap, MiniIOSurface **surfaces, bool measure)
{
	if (!flip.ready || !flip.pending || !flip.was_mixed || !dpuMix.active || dpuMix.current.rgb ||
	    flip.rgb_triple || dpuMix.prepared || flip.shown > 1 ||
	    __atomic_load_n(&flip.probe_auto, __ATOMIC_ACQUIRE)) return SWAP_LAYERS;
	unsigned ui = SWAP_LAYERS, video = SWAP_LAYERS;
	for (unsigned i = 0; i < SWAP_LAYERS; ++i) {
		if (!swapWord(swap, SWAP_SURFACE(i))) continue;
		if (ui == SWAP_LAYERS) ui = i;
		else if (video == SWAP_LAYERS) video = i;
		else return SWAP_LAYERS;
	}
	fb_yuv420_plane_view view;
	if (video == SWAP_LAYERS || !fbPanelOverlay(swap, ui, surfaces[ui], MIX_WIDTH, flip.rows) ||
	    !fbValidateYuv420Surface(surfaces[video], &view)) return SWAP_LAYERS;
	int32_t src[4], dst[4];
	memcpy(src, swap + SWAP_SOURCE(video), sizeof(src));
	memcpy(dst, swap + SWAP_DEST(video), sizeof(dst));
	if (dst[0] < 0 || dst[2] <= 0 || (int64_t)dst[0] + dst[2] > MIX_WIDTH || dst[1] < 0 || dst[3] <= 0 ||
	    (int64_t)dst[1] + dst[3] > flip.rows) return SWAP_LAYERS;
	unsigned slot = flip_next_slot();
	auto &job = early.job;
	if (!fbPrepareYuv420(job, flip.va[slot], MIX_WIDTH, flip.rows, flip_native_stride(slot, FLIP_ACE6_ROW_BYTES),
	    &view, src[0], src[1], src[2], src[3], dst[0], dst[1], dst[0] + dst[2], dst[1] + dst[3],
	    surfaces[ui]->pixels(), surfaces[ui]->info.bytesPerRow) || job.sw != src[2] || job.sh != src[3] ||
	    flip_retire(0) || !dpu_mix_plan(job, true)) return SWAP_LAYERS;
	if (measure) early.begin = mach_absolute_time();
	fbStageNv12(job, 0, 1);
	job.view = nullptr;
	if (measure) early.end = mach_absolute_time();
	MiniIOSurfaceDisplayDone(surfaces[video]->pixelOwner());
	if (measure) early.released = mach_absolute_time();
	return video;
}

bool
IOMobileFramebuffer::drawYuvLayer(MiniIOSurface * s, const int32_t * src, const int32_t * dst,
    bool clearBg, MiniIOSurface *overlay, RowTiming *timing, bool canMix)
{
	struct fb_yuv420_plane_view view;
	if (!fbValidateYuv420Surface(s, &view)) {
		return false;
	}
	int32_t sx = src[0], sy = src[1], sw = src[2], sh = src[3];
	int32_t dx = dst[0], dy = dst[1], dw = dst[2], dh = dst[3];
	if (sw <= 0 || sh <= 0) {
		sx = sy = 0;
		sw = (int32_t) view.yW;
		sh = (int32_t) view.yH;
	}
	if (dw <= 0 || dh <= 0) {
		dx = dy = 0;
		dw = (int32_t) fWidth;
		dh = (int32_t) fHeight;
	}
	int32_t px0 = (int32_t) ((int64_t) dx * fPanelWidth / fWidth);
	int32_t py0 = (int32_t) ((int64_t) dy * fPanelHeight / fHeight);
	int32_t px1 = (int32_t) (((int64_t)dx + dw) * fPanelWidth / fWidth);
	int32_t py1 = (int32_t) (((int64_t)dy + dh) * fPanelHeight / fHeight);

	flip_dpu_scale_fallback();
	fRowHashRows = 0;
	bool clearBackground = clearBg && !overlay &&
	    (px0 > 0 || py0 > 0 || px1 < (int32_t)fPanelWidth || py1 < (int32_t)fPanelHeight);
	YuvJob video;
	if (fbPrepareYuv420(video, fBase, fPanelWidth, fPanelHeight, fRowBytes, &view, sx, sy, sw, sh,
	    px0, py0, px1, py1, overlay ? overlay->pixels() : nullptr, overlay ? overlay->info.bytesPerRow : 0,
	    clearBackground)) {
		bool mixed = canMix && sw == video.sw && sh == video.sh && dpu_mix_plan(video);
		drawYuvJob(video, mixed, timing);
		fIslandFresh = fIslandFresh || overlay || clearBackground || (clearBg && islandCovers(px0, py0, px1, py1));
		return true;
	}
	return false;
}

void
IOMobileFramebuffer::drawYuvJob(YuvJob &video, bool mixed, RowTiming *timing)
{
	if (!mixed) fbYuvColumns(video, fColumn, fColumnGeometry, fColumnValid);
	RowJob rows = {};
	rows.video = &video;
	/* A BGRA overlay is composited/copied over all panel rows, including
	 * the UI-only bands surrounding a short video. Budget that full scan
	 * out when choosing inline versus parallel drawing. */
	rows.by0 = mixed || video.overlay || video.clearBackground ? 0 : video.cy0;
	rows.by1 = mixed || video.overlay || video.clearBackground ? (int32_t)fPanelHeight : video.cy1;
	rows.allDirty = true;
	bool parallel = fThreads > 1 && fHelpersStarted + 1 == fThreads && shouldParallelDraw(&rows);
	uint64_t began = timing ? mach_absolute_time() : 0;
	if (parallel) {
		runHelperRows(&rows, nullptr);
	} else {
		fbDrawYuvShare(&video, 0, 1);
	}
	/* Only the presenter publishes a completed pair, after all three planes are ready. */
	if (mixed) {
		dpuMix.prepared = true;
		fBufferSeq[2] = 0;  /* NV12 replaced any RGB history in the shared slot. */
	}
	if (timing) {
		timing->draw = mach_absolute_time() - began;
		if (mixed) {
			timing->mode = video.overlay ? "blend_dpu" : "yuv_dpu";
			timing->path = RowTiming::Video;
			uint32_t height = dpuMix.next.fetch_rows();
			timing->stagedBytes = (video.overlay ? video.dstW * video.dstH * 4 : 0) +
			    video.nv12Pitch * (height + height / 2);
			timing->matchedPitch = video.dstRowBytes == video.overlayStride;
			timing->dpuPixels = video.dw * video.dh;
			timing->insetVideo = video.dw != MIX_WIDTH;
		} else if (video.overlay) timing->mode = parallel ? "blend_helper" : "blend_inline";
		else timing->mode = parallel ? "yuv_helper" : "yuv_inline";
		timing->band = video.cy1 - video.cy0;
		timing->presenter = parallel ? rows.shareTime[0] : timing->draw;
		timing->presenterCpu = parallel ? rows.shareCpu[0] : (uint32_t)cpu_number();
		timing->helper = rows.shareTime[1];
		timing->helperCpu = rows.shareCpu[1];
		timing->presenterPieces = parallel ? rows.shareDrawn[0] : 0;
		timing->helperPieces = rows.shareDrawn[1];
		timing->totalPieces = parallel ? (rows.drawShares ? rows.drawShares : fThreads) : 0;
	}
	flip_whole();
	fAllChangedSeq = ++fRowSeq;
	fBufferSeq[flip_next_slot()] = fRowSeq;
	fLastBy0 = 0; fLastBy1 = (int32_t) fPanelHeight; fLastBufSeqAfter = fRowSeq; fLastAllDirty = true;
}

void
IOMobileFramebuffer::compositeLayerOver(MiniIOSurface * s, const int32_t * src, const int32_t * dst)
{
	if (s == NULL || s->kpixels == NULL || s->info.bytesPerElement != 4 || s->info.planeCount != 0) {
		return;
	}
	uint64_t srcEnd = (uint64_t) s->info.offset + (uint64_t) (s->info.height > 0 ? s->info.height - 1u : 0u) *
	    s->info.bytesPerRow + (uint64_t) s->info.width * 4u;
	if (s->info.width == 0 || s->info.height == 0 || srcEnd > s->info.allocSize) {
		return;
	}
	int32_t sx = src[0], sy = src[1], sw = src[2], sh = src[3];
	int32_t dx = dst[0], dy = dst[1], dw = dst[2], dh = dst[3];
	if (sw <= 0 || sh <= 0) { sx = sy = 0; sw = (int32_t) s->info.width; sh = (int32_t) s->info.height; }
	if (dw <= 0 || dh <= 0) { dx = dy = 0; dw = (int32_t) fWidth; dh = (int32_t) fHeight; }
	int32_t px0 = (int32_t) ((int64_t) dx * fPanelWidth / fWidth);
	int32_t py0 = (int32_t) ((int64_t) dy * fPanelHeight / fHeight);
	int32_t px1 = (int32_t) (((int64_t)dx + dw) * fPanelWidth / fWidth);
	int32_t py1 = (int32_t) (((int64_t)dy + dh) * fPanelHeight / fHeight);

	flip_dpu_scale_fallback();
	fRowHashRows = 0;
	if (fbCompositeOverRect(fBase, fPanelWidth, fPanelHeight, fRowBytes,
	    s->pixels(), s->info.width, s->info.height, s->info.bytesPerRow, s->info.pixelFormat,
	    sx, sy, sw, sh, px0, py0, px1, py1)) {
		flip_whole();
		fAllChangedSeq = ++fRowSeq;
		fBufferSeq[flip_next_slot()] = fRowSeq;
		fLastBy0 = 0; fLastBy1 = (int32_t) fPanelHeight; fLastBufSeqAfter = fRowSeq; fLastAllDirty = true;
	}
}

#include "MiniFramebufferRgb.inc"

/* Plan the complete merged layer set before touching either staging plane. */
void
IOMobileFramebuffer::showLayers(const uint8_t * swap, MiniIOSurface ** surfaces, uint32_t set,
    bool report, uint32_t * layersOut, MiniIOSurface ** recordedOut, bool * clearedBlackOut, RowTiming * timing,
    bool canMix, YuvJob *staged)
{
	uint32_t layers = 0;
	bool hasUnderlay = false;
	static bool loggedPlanar = false;

	fIslandFresh = false;

	for (unsigned layer = 0; layer < SWAP_LAYERS; layer++) {
		uint32_t sid = swapWord(swap, SWAP_SURFACE(layer));
		if (sid != 0) layers |= 1u << layer;
		for (unsigned i = 0; layer == 0 && sid != 0 && i < 8; i++) {
			if (fStatSurfaces[i] == 0 || fStatSurfaces[i] == sid) { fStatSurfaces[i] = sid; break; }
		}
	}
	*layersOut = layers;
	if (staged) {
		/* Only the UI remains to be read, after retirement freed its destination. */
		fIslandFresh = true;
		drawYuvJob(*staged, true, timing);
		*recordedOut = surfaces[0];
		return;
	}

	if (layers == 0) {
		uint32_t changed = set | swapWord(swap, SWAP_LAYERS_CLEARED);
		if ((changed & ((1u << SWAP_LAYERS) - 1u)) && fGraphics) {
			flip_dpu_scale_fallback();
			for (uint32_t y = 0; y < fPanelHeight; y++) {
				direct_panel_clear(fBase + (size_t) y * fRowBytes, (size_t) fPanelWidth * 4u);
			}
			flip_whole();
			fAllChangedSeq = ++fRowSeq;
			fBufferSeq[flip_next_slot()] = fRowSeq;
			*clearedBlackOut = true;
			fLastBy0 = 0; fLastBy1 = (int32_t) fPanelHeight; fLastBufSeqAfter = fRowSeq; fLastAllDirty = true;
		}
		return;
	}

	if (canMix && (layers & (layers - 1)) && drawRgbLayers(swap, surfaces, layers, timing)) {
		*recordedOut = surfaces[0];
		return;
	}

	/* Iterate back-to-front (3 -> 0): IOMFB places YUV video in higher indices under UI. */
	for (int layer = SWAP_LAYERS - 1; layer >= 0; layer--) {
		uint32_t sid = swapWord(swap, SWAP_SURFACE((unsigned) layer));
		if (sid == 0) {
			continue;
		}
		int32_t src[4], dst[4];
		memcpy(src, swap + SWAP_SOURCE((unsigned) layer), sizeof(src));
		memcpy(dst, swap + SWAP_DEST((unsigned) layer), sizeof(dst));
		MiniIOSurface * s = surfaces[layer];
		if (report) {
			IOLog("MiniIOMobileFramebuffer: swap %u layer %d: surface %u%s (%ux%u '%c%c%c%c') "
			    "from %d,%d %dx%d to %d,%d %dx%d, layers set 0x%x\n", swapWord(swap, SWAP_ID), layer, sid,
			    s ? "" : " MISSING", s ? s->info.width : 0, s ? s->info.height : 0,
			    s ? (int) (s->info.pixelFormat >> 24 & 0xff) : '?', s ? (int) (s->info.pixelFormat >> 16 & 0xff) : '?',
			    s ? (int) (s->info.pixelFormat >> 8 & 0xff) : '?', s ? (int) (s->info.pixelFormat & 0xff) : '?',
			    src[0], src[1], src[2], src[3], dst[0], dst[1], dst[2], dst[3], set);
		}
		if (s == NULL) {
			continue;
		}
		if (fbIsBiplanarYuv8(s->info.pixelFormat, s->info.planeCount)) {
			if (!fGraphics) {
				fGraphics = true;
				PE_initialize_console(NULL, kPEGraphicsMode);
			}
			if (!loggedPlanar || layers != fLayersShown) {
				loggedPlanar = true;
				IOLog("MiniIOMobileFramebuffer: planar layer %d surface %u '%c%c%c%c' %ux%u "
				    "src=%d,%d+%dx%d dst=%d,%d+%dx%d yBPR=%u uvBPR=%u ycbcr=%u layers=0x%x\n",
				    layer, sid, (int) (s->info.pixelFormat >> 24 & 0xff),
				    (int) (s->info.pixelFormat >> 16 & 0xff), (int) (s->info.pixelFormat >> 8 & 0xff),
				    (int) (s->info.pixelFormat & 0xff), s->info.width, s->info.height,
				    src[0], src[1], src[2], src[3], dst[0], dst[1], dst[2], dst[3],
				    s->planes[0].bytesPerRow, s->planes[1].bytesPerRow, fbSurfaceYCbCrMatrix(s), layers);
			}
			int next = layer - 1;
			while (next >= 0 && !surfaces[next]) next--;
			MiniIOSurface *overlay = nullptr;
			if (!hasUnderlay && next >= 0 && fPanelWidth == fWidth && fPanelHeight == fHeight &&
			    fbPanelOverlay(swap, next, surfaces[next], fPanelWidth, fPanelHeight)) {
				overlay = surfaces[next];
			}
			/* Use the merged layer set, including video retained across a UI-only update. */
			bool pair = canMix && (overlay
			    ? layers == ((1u << layer) | (1u << next))
			    : layers == (1u << layer));
			if (drawYuvLayer(s, src, dst, !hasUnderlay, overlay, timing, pair)) {
				hasUnderlay = true;
				if (overlay) {
					layer = next;
					if (next == 0) *recordedOut = overlay;
				} else if (layer == 0) {
					*recordedOut = s;
				}
			}
		} else if (s->info.bytesPerElement == 4 && s->info.planeCount == 0) {
			if (!fGraphics) {
				fGraphics = true;
				PE_initialize_console(NULL, kPEGraphicsMode);
			}
			if (hasUnderlay) {
				compositeLayerOver(s, src, dst);
			} else {
				drawLayer(s, src, dst, fSingleLayer ? timing : NULL);
			}
			hasUnderlay = true;
			if (layer == 0) {
				*recordedOut = s;
			}
		}
	}
	if (fIslandFresh) {
		islandPanel();
	}
}

#endif /* !MINI_FB_YUV_HOST_TEST */
#endif /* _MINI_FRAMEBUFFER_YUV_H */
