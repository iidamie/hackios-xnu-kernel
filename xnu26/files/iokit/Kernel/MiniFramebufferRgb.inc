/* PLQ110 RGB composition. The two VIGs read a native background and
 * DMA0/1 read a premultiplied foreground. The same inactive 7 MiB extent
 * holds either that foreground or the NV12 pair for a video frame.
 * Included by MiniFramebufferYuv.inc after the shared pixel operations. */
struct RgbLayer {
	const uint8_t *pixels;
	uint32_t stride, width, height;
	int32_t x, y, dw, dh;
	uint32_t left, top, right, bottom;
	bool l10r;

	const uint8_t *row(uint32_t line) const {
		uint64_t sy = ((int64_t)line - y) * height / dh;
		return pixels + sy * stride;
	}
};

struct RgbJob {
	RgbLayer layers[SWAP_LAYERS];   /* back to front */
	unsigned count, firstOverlay;
	unsigned overlayOrder[SWAP_LAYERS];  /* promoted layers sorted left to right */
	uint8_t *primary, *overlay;
	uint32_t stride;
	mix_geometry plane;
};

static uint32_t
fbRgbPixels(const RgbLayer &layer)
{
	return (layer.right - layer.left) * (layer.bottom - layer.top);
}

/* Normalise the merged SwapEnd rectangles, including retained layers. A
 * partial base has no guaranteed pixels outside its rectangle. Keep that
 * case with the existing compositor, as well as filtered base scaling. */
static bool
fbRgbLayer(RgbLayer &out, const MiniIOSurface *surface, const uint8_t *swap, unsigned index, bool base)
{
	if (!surface || !surface->kpixels) return false;
	const auto &info = surface->info;
	if (info.planeCount || info.bytesPerElement != 4 || !info.width || !info.height ||
	    info.width > info.bytesPerRow / 4u || info.height > INT32_MAX ||
	    (info.pixelFormat != FLIP_FOURCC_BGRA && info.pixelFormat != FLIP_FOURCC_L10R)) return false;
	int32_t src[4], dst[4];
	memcpy(src, swap + SWAP_SOURCE(index), sizeof(src));
	memcpy(dst, swap + SWAP_DEST(index), sizeof(dst));
	if (src[2] <= 0 || src[3] <= 0) {
		src[0] = src[1] = 0;
		src[2] = info.width;
		src[3] = info.height;
	}
	if (dst[2] <= 0 || dst[3] <= 0) {
		dst[0] = dst[1] = 0;
		dst[2] = MIX_WIDTH;
		dst[3] = flip.rows;
	}
	if (src[0] < 0 || src[1] < 0 || (uint64_t)src[0] + src[2] > info.width ||
	    (uint64_t)src[1] + src[3] > info.height) return false;
	uint64_t offset = (uint64_t)info.offset + (uint64_t)src[1] * info.bytesPerRow + (uint64_t)src[0] * 4;
	uint64_t length = (uint64_t)(src[3] - 1) * info.bytesPerRow + (uint64_t)src[2] * 4;
	if (offset > info.allocSize || length > info.allocSize - offset) return false;
	int64_t right = (int64_t)dst[0] + dst[2], bottom = (int64_t)dst[1] + dst[3];
	if (right <= 0 || bottom <= 0 || dst[0] >= (int32_t)MIX_WIDTH || dst[1] >= (int32_t)flip.rows) return false;
	if (base && (dst[0] || dst[1] || right != MIX_WIDTH || bottom != flip.rows ||
	    src[2] != dst[2] || src[3] != dst[3])) return false;
	out.pixels = surface->kpixels + offset;
	out.stride = info.bytesPerRow;
	out.width = src[2];
	out.height = src[3];
	out.x = dst[0];
	out.y = dst[1];
	out.dw = dst[2];
	out.dh = dst[3];
	out.left = dst[0] > 0 ? dst[0] : 0;
	out.top = dst[1] > 0 ? dst[1] : 0;
	out.right = right < MIX_WIDTH ? right : MIX_WIDTH;
	out.bottom = bottom < flip.rows ? bottom : flip.rows;
	out.l10r = info.pixelFormat == FLIP_FOURCC_L10R;
	return true;
}

/* Keep narrow fetches at least 16 pixels wide. A rectangle entirely on
 * one mixer needs padding only on that mixer, regardless of its position. */
static mix_geometry
fbRgbPlane(uint32_t left, uint32_t top, uint32_t right, uint32_t bottom)
{
	left &= ~3u;
	right = (right + 3u) & ~3u;
	if (right <= MIX_HALF || left >= MIX_HALF) {
		uint32_t edge = left < MIX_HALF ? MIX_HALF : MIX_WIDTH;
		if (right - left < 16) {
			right = left + 16 < edge ? left + 16 : edge;
			left = right - 16;
		}
	} else {
		if (left > MIX_HALF - 16) left = MIX_HALF - 16;
		if (right < MIX_HALF + 16) right = MIX_HALF + 16;
	}
	uint32_t pitch = (right - left) * 4;
	uint32_t height = bottom - top;
	uint32_t rows = height > MIX_VIDEO_BYTES / pitch ? MIX_VIDEO_BYTES / pitch : height;
	return {right - left, height, pitch, top, rows, 0, false, true, left, right - left, 0, true, false};
}

static bool
fbPlanRgb(RgbJob &job, const uint8_t *swap, MiniIOSurface **surfaces, uint32_t layers)
{
	if (!flip.ready || !dpuMix.capable || flip.pending || flip.rgb_triple ||
	    job.primary != flip.va[flip_next_slot()] ||
	    job.stride != flip_native_stride(flip_next_slot(), FLIP_ACE6_ROW_BYTES)) return false;
	for (int i = SWAP_LAYERS - 1; i >= 0; --i) {
		if (!(layers & (1u << i))) continue;
		if (!fbRgbLayer(job.layers[job.count], surfaces[i], swap, i, job.count == 0)) return false;
		job.count++;
	}
	if (job.count < 2) return false;
	const auto &fg = job.layers[job.count - 1];
	job.firstOverlay = job.count - 1;
	uint32_t left = fg.left, top = fg.top, right = fg.right, bottom = fg.bottom;
	job.plane = fbRgbPlane(left, top, right, bottom);
	/* A disjoint suffix needs only copies into the foreground plane. Keep
	 * overlapping layers in z order, and accept a larger plane only when
	 * all new rows fit without increasing transparent padding. */
	while (job.firstOverlay > 1 && job.plane.rows == job.plane.height) {
		const auto &layer = job.layers[job.firstOverlay - 1];
		bool intersects = false;
		for (unsigned i = job.firstOverlay; i < job.count; ++i) {
			const auto &other = job.layers[i];
			intersects |= layer.left < other.right && other.left < layer.right &&
			    layer.top < other.bottom && other.top < layer.bottom;
		}
		if (intersects) break;
		uint32_t l = layer.left < left ? layer.left : left;
		uint32_t t = layer.top < top ? layer.top : top;
		uint32_t r = layer.right > right ? layer.right : right;
		uint32_t b = layer.bottom > bottom ? layer.bottom : bottom;
		mix_geometry plane = fbRgbPlane(l, t, r, b);
		uint32_t addedPixels = fbRgbPixels(layer);
		if (plane.rows != plane.height ||
		    plane.pitch * plane.rows > job.plane.pitch * job.plane.rows + addedPixels * 4) break;
		left = l;
		top = t;
		right = r;
		bottom = b;
		job.plane = plane;
		job.firstOverlay--;
	}
	/* One SSPP format covers the staged plane. Keep packed 10-bit only
	 * when all promoted inputs agree and none spills into the CPU band. */
	job.plane.rgb10 = gDpuRgb10 && job.plane.rows == job.plane.height;
	for (unsigned i = job.firstOverlay; i < job.count; ++i) {
		job.plane.rgb10 &= job.layers[i].l10r;
		unsigned pos = i;
		while (pos > job.firstOverlay && job.layers[job.overlayOrder[pos - 1]].left > job.layers[i].left) {
			job.overlayOrder[pos] = job.overlayOrder[pos - 1];
			pos--;
		}
		job.overlayOrder[pos] = i;
	}
	job.overlay = dpuMix.video + flip_next_slot() * MIX_VIDEO_BYTES;
	return true;
}

/* An intermediate layer or an overflow band is merged from cacheable
 * IOSurfaces in short tiles. Never read back a write-combined destination. */
static void
fbRgbSpan(uint32_t *dst, const RgbLayer &layer, const uint8_t *row, uint32_t x, uint32_t count, bool blend,
    bool native = false)
{
	uint64_t start = (int64_t)x - layer.x;
	uint32_t i = 0;
	if ((!layer.l10r || native) && (uint32_t)layer.dw == layer.width) {
		const uint8_t *src = row + start * 4;
		if (!blend) {
			direct_panel_copy(dst, src, count);
			return;
		}
		for (; i + 4 <= count; i += 4) {
			fb_i32x4 below, above;
			memcpy(&below, dst + i, sizeof(below));
			memcpy(&above, src + i * 4, sizeof(above));
			fb_i32x4 result = fbOverlay4<true>(below, above);
			memcpy(dst + i, &result, sizeof(result));
		}
	}
	for (; i < count; i++) {
		uint32_t pixel;
		uint64_t sx = (start + i) * layer.width / layer.dw;
		memcpy(&pixel, row + sx * 4, sizeof(pixel));
		if (layer.l10r && !native) pixel = dpu_scale_l10r_to_bgra(pixel);
		dst[i] = blend ? fbBlendPremulSrcOver(dst[i], pixel) : pixel;
	}
}

static void
fbDrawRgbRows(const RgbJob *job, int32_t begin, int32_t end)
{
	const auto &plane = job->plane;
	if (begin >= end) return;
	const auto &foreground = job->layers[job->count - 1];
	const auto &base = job->layers[0];
	uint32_t planeEnd = plane.top + plane.rows;
	bool overflow = planeEnd < foreground.bottom && (uint32_t)begin < foreground.bottom && (uint32_t)end > planeEnd;
	bool copyBase = job->firstOverlay == 1 && !base.l10r && !overflow;
	if (copyBase) {
		direct_panel_copy_rows(job->primary + begin * job->stride, job->stride, base.row(begin),
		    base.stride, MIX_WIDTH, end - begin);
		if ((uint32_t)begin < plane.top) begin = plane.top;
		if ((uint32_t)end > planeEnd) end = planeEnd;
	}
	/* Full-width, unscaled single foreground spans can be staged in one
	 * row copy per worker. Preserve padding and crop boundaries otherwise. */
	bool batchOverlay = job->firstOverlay + 1 == job->count &&
	    plane.left == foreground.left && plane.left + plane.width == foreground.right &&
	    (uint32_t)foreground.dw == foreground.width && (uint32_t)foreground.dh == foreground.height &&
	    (!foreground.l10r || plane.rgb10);
	if (batchOverlay) {
		uint32_t top = (uint32_t)begin > plane.top ? begin : plane.top;
		uint32_t bottom = (uint32_t)end < planeEnd ? end : planeEnd;
		if (top < bottom) {
			const uint8_t *src = foreground.row(top) + ((int64_t)foreground.left - foreground.x) * 4;
			direct_panel_copy_rows(job->overlay + (top - plane.top) * plane.pitch, plane.pitch, src,
			    foreground.stride, plane.width, bottom - top);
		}
		if (copyBase) return;
	}
	for (uint32_t y = begin; y < (uint32_t)end; y++) {
		unsigned count = job->count;
		if (y >= plane.top && y < planeEnd) {
			if (!batchOverlay) {
				uint32_t *dst = (uint32_t *)(job->overlay + (y - plane.top) * plane.pitch);
				uint32_t end = 0;
				for (unsigned i = job->firstOverlay; i < job->count; ++i) {
					const auto &layer = job->layers[job->overlayOrder[i]];
					if (y < layer.top || y >= layer.bottom) continue;
					uint32_t left = layer.left - plane.left, right = layer.right - plane.left;
					direct_panel_clear(dst + end, (left - end) * 4);
					fbRgbSpan(dst + left, layer, layer.row(y), layer.left, right - left, false, plane.rgb10);
					end = right;
				}
				direct_panel_clear(dst + end, (plane.width - end) * 4);
			}
			if (copyBase) continue;
			count = job->firstOverlay;
		}
		uint32_t *dst = (uint32_t *)(job->primary + y * job->stride);
		const uint8_t *source[SWAP_LAYERS] = {};
		unsigned visible = 0;
		for (unsigned i = 0; i < count; i++) {
			const auto &layer = job->layers[i];
			if (y < layer.top || y >= layer.bottom) continue;
			source[i] = layer.row(y);
			visible++;
		}
		if (visible == 1) {
			fbRgbSpan(dst, job->layers[0], source[0], 0, MIX_WIDTH, false);
			continue;
		}
		constexpr uint32_t tile = 64;
		for (uint32_t x = 0; x < MIX_WIDTH; x += tile) {
			uint32_t pixels[tile];
			uint32_t limit = x + tile < MIX_WIDTH ? x + tile : MIX_WIDTH;
			for (unsigned i = 0; i < count; i++) {
				if (!source[i]) continue;
				const auto &layer = job->layers[i];
				uint32_t left = layer.left > x ? layer.left : x;
				uint32_t right = layer.right < limit ? layer.right : limit;
				if (left < right) fbRgbSpan(pixels + (left - x), layer, source[i], left, right - left, i != 0);
			}
			direct_panel_copy(dst + x, pixels, limit - x);
		}
	}
}

bool
IOMobileFramebuffer::drawRgbLayers(const uint8_t *swap, MiniIOSurface **surfaces, uint32_t layers, RowTiming *timing)
{
	if (fPanelWidth != MIX_WIDTH || fPanelHeight != flip.rows || fWidth != fPanelWidth ||
	    fHeight != fPanelHeight || fIsland.h) return false;
	RgbJob rgb = {};
	rgb.primary = fBase;
	rgb.stride = fRowBytes;
	if (!fbPlanRgb(rgb, swap, surfaces, layers)) return false;
	if (!fGraphics) {
		fGraphics = true;
		PE_initialize_console(NULL, kPEGraphicsMode);
	}
	RowJob rows = {};
	rows.rgb = &rgb;
	rows.by1 = fPanelHeight;
	rows.allDirty = true;
	bool parallel = fThreads > 1 && fHelpersStarted + 1 == fThreads && shouldParallelDraw(&rows);
	uint64_t began = timing ? mach_absolute_time() : 0;
	if (parallel) runHelperRows(&rows, nullptr);
	else fbDrawRgbRows(&rgb, 0, fPanelHeight);
	if (timing) {
		timing->draw = mach_absolute_time() - began;
		const auto &fg = rgb.layers[rgb.count - 1];
		bool hybrid = rgb.firstOverlay > 1 || rgb.plane.rows < rgb.plane.height;
		timing->mode = hybrid ? "rgb_hybrid" : "rgb_dpu";
		timing->path = hybrid ? RowTiming::Hybrid : RowTiming::Rgb;
		timing->stagedBytes = fPanelWidth * fPanelHeight * 4 + rgb.plane.pitch * rgb.plane.rows;
		timing->matchedPitch = rgb.layers[0].stride == fRowBytes;
		timing->dpuPixels = (fg.right - fg.left) * rgb.plane.rows;
		if (rgb.plane.rows == rgb.plane.height) {
			timing->dpuPixels = 0;
			for (unsigned i = rgb.firstOverlay; i < rgb.count; ++i)
				timing->dpuPixels += fbRgbPixels(rgb.layers[i]);
		}
		for (unsigned i = 1; i < rgb.count; ++i) {
			timing->cpuPixels += fbRgbPixels(rgb.layers[i]);
		}
		timing->cpuPixels -= timing->dpuPixels;
		timing->band = rgb.plane.rows;
		timing->presenter = parallel ? rows.shareTime[0] : timing->draw;
		timing->presenterCpu = parallel ? rows.shareCpu[0] : (uint32_t)cpu_number();
		timing->helper = rows.shareTime[1];
		timing->helperCpu = rows.shareCpu[1];
		timing->presenterPieces = rows.shareDrawn[0];
		timing->helperPieces = rows.shareDrawn[1];
		timing->totalPieces = parallel ? (rows.drawShares ? rows.drawShares : fThreads) : 0;
	}
	dpuMix.next = rgb.plane;
	dpuMix.prepared = true;
	flip_whole();
	fRowHashRows = 0;
	fBufferSeq[2] = 0;
	fAllChangedSeq = ++fRowSeq;
	fBufferSeq[flip_next_slot()] = fRowSeq;
	fLastBy0 = 0;
	fLastBy1 = fPanelHeight;
	fLastBufSeqAfter = fRowSeq;
	fLastAllDirty = true;
	return true;
}
