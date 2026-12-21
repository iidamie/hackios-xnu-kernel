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
	unsigned count;
	uint8_t *primary, *overlay;
	uint32_t stride;
	mix_geometry plane;
};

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

/* Both DMA rectangles meet at the physical split. Include transparent
 * margins for asymmetric overlays so neither pipe has a zero-sized ROI.
 * Keep separate front/back storage even when both layers change at once. */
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
	/* Bound each side separately. A left-aligned overlay must not pay
	 * for a matching strip of transparent pixels on the right. */
	uint32_t left = fg.left < MIX_HALF - 16 ? fg.left & ~3u : MIX_HALF - 16;
	uint32_t right = fg.right > MIX_HALF + 16 ? (fg.right + 3u) & ~3u : MIX_HALF + 16;
	uint32_t pitch = (right - left) * 4;
	uint32_t rows = fg.bottom - fg.top;
	if (rows > MIX_VIDEO_BYTES / pitch) rows = MIX_VIDEO_BYTES / pitch;
	job.plane = {right - left, rows, pitch, fg.top, rows, 0, false, true, left, right - left, 0, true};
	job.overlay = dpuMix.video + flip_next_slot() * MIX_VIDEO_BYTES;
	return true;
}

/* An intermediate layer or an overflow band is merged from cacheable
 * IOSurfaces in short tiles. Never read back a write-combined destination. */
static void
fbRgbSpan(uint32_t *dst, const RgbLayer &layer, const uint8_t *row, uint32_t x, uint32_t count, bool blend)
{
	uint64_t start = (int64_t)x - layer.x;
	uint32_t i = 0;
	if (!layer.l10r && (uint32_t)layer.dw == layer.width) {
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
		if (layer.l10r) pixel = dpu_scale_l10r_to_bgra(pixel);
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
	bool copyBase = job->count == 2 && !base.l10r && !overflow;
	if (copyBase) {
		direct_panel_copy_rows(job->primary + begin * job->stride, job->stride, base.row(begin),
		    base.stride, MIX_WIDTH, end - begin);
		if ((uint32_t)begin < plane.top) begin = plane.top;
		if ((uint32_t)end > planeEnd) end = planeEnd;
	}
	for (uint32_t y = begin; y < (uint32_t)end; y++) {
		unsigned count = job->count;
		if (y >= plane.top && y < planeEnd) {
			uint32_t *dst = (uint32_t *)(job->overlay + (y - plane.top) * plane.pitch);
			uint32_t left = foreground.left - plane.left, right = foreground.right - plane.left;
			direct_panel_clear(dst, left * 4);
			fbRgbSpan(dst + left, foreground, foreground.row(y), foreground.left, right - left, false);
			direct_panel_clear(dst + right, (plane.width - right) * 4);
			if (copyBase) continue;
			count--;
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
		bool hybrid = rgb.count > 2 || rgb.plane.rows < fg.bottom - fg.top;
		timing->mode = hybrid ? "rgb_hybrid" : "rgb_dpu";
		timing->path = hybrid ? RowTiming::Hybrid : RowTiming::Rgb;
		timing->stagedBytes = fPanelWidth * fPanelHeight * 4 + rgb.plane.pitch * rgb.plane.rows;
		timing->matchedPitch = rgb.layers[0].stride == fRowBytes;
		timing->dpuPixels = (fg.right - fg.left) * rgb.plane.rows;
		for (unsigned i = 1; i < rgb.count; ++i) {
			const auto &layer = rgb.layers[i];
			timing->cpuPixels += (layer.right - layer.left) * (layer.bottom - layer.top);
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
