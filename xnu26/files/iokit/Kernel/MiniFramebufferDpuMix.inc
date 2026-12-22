/* SM8750 DPU 12, PLQ110 fb_flip=4. VIG0/1 fetch BGRA or NV12 and
 * DMA0/1 fetch the premultiplied foreground. Both LMs see the same split pair.
 * Register layouts: Linux drivers/gpu/drm/msm/disp/dpu1/{dpu_hw_sspp,
 * dpu_hw_lm,dpu_hw_ctl,dpu_hw_util}.c and catalog/dpu_12_0_sm8750.h.
 * Only the two inactive splash planes are written during preparation.
 * All register changes join the presenter's one CTL flush. */
#define MIX_PIPE_ACTIVE       0x12cu
#define MIX_VIG_PAIR          (3u << 16)
#define MIX_DMA_PAIR          3u
#define MIX_VIDEO_BYTES       (7u << 20)
#define MIX_CSC               0x1a00u
#define MIX_CSC_ENABLE        (1u << 0)
#define MIX_CSC_SRC_YUV       (1u << 1)
#define MIX_SSPP_ADDR1        0x18u
#define MIX_BGRA              0x237ffu
#define MIX_BGRA_UNPACK       0x03020001u
#define MIX_NV12              ((3u << 23) | (2u << 19) | (1u << 17) | (1u << 15) | (1u << 12) | (1u << 9) | 0x3fu)
#define MIX_WIDTH             (FLIP_ACE6_ROW_BYTES / 4u)
#define MIX_HALF              (MIX_WIDTH / 2u)

#ifndef FB_DPU_SCALE_HOST_TEST
static TUNABLE(uint32_t, gDpuRgb10, "fb_dpu_rgb10", 0);
#endif

struct mix_geometry {
	uint32_t width, height, pitch, top, rows, matrix;
	bool full, rgb;
	uint32_t left, output_width;
	uint32_t offset;  /* byte offset inside this primary slot's auxiliary half */
	bool overlay;
	bool rgb10;       /* linear ARGB2101010 on the DMA foreground */
	/* VIG needs an even NV12 fetch height. QSEED uses the visible height. */
	uint32_t fetch_rows() const { return (height + 1u) & ~1u; }
};

static uint32_t
mix_dma_mask(const mix_geometry &g)
{
	if (!g.overlay) return 0;
	if (!g.rgb) return MIX_DMA_PAIR;
	return (g.left < MIX_HALF ? 1u : 0u) | (g.left + g.width > MIX_HALF ? 2u : 0u);
}

/* Save exactly the linear DMA registers we program. DMA has no QSEED. */
static const uint32_t mix_dma_regs[] = {
	FLIP_SSPP_SRC_SIZE, FLIP_SSPP_SRC_XY, FLIP_SSPP_OUT_SIZE, FLIP_SSPP_OUT_XY,
	FLIP_SSPP_SRC0_ADDR, FLIP_SSPP_YSTRIDE0, FLIP_SSPP_SRC_FORMAT,
	FLIP_SSPP_SRC_UNPACK_PATTERN, FLIP_SSPP_OP_MODE,
	FLIP_SSPP_SW_PIX_EXT_C0_LR, FLIP_SSPP_SW_PIX_EXT_C0_TB, FLIP_SSPP_SW_PIX_EXT_C0_REQ,
	FLIP_SSPP_SW_PIX_EXT_C1C2_LR, FLIP_SSPP_SW_PIX_EXT_C1C2_TB, FLIP_SSPP_SW_PIX_EXT_C1C2_REQ,
	FLIP_SSPP_SW_PIX_EXT_C3_LR, FLIP_SSPP_SW_PIX_EXT_C3_TB, FLIP_SSPP_SW_PIX_EXT_C3_REQ,
};

static struct {
	bool capable, active, prepared;
	uint8_t *video;
	uint32_t video_pa, normal_flush;
	mix_geometry previous, current, next;
	struct {
		dpu_pipe_saved vig;
		uint32_t uv, csc[18], dma[sizeof(mix_dma_regs) / sizeof(uint32_t)];
		uint32_t stage, op, alpha, ui_op, ui_alpha;
	} boot[2];
} dpuMix;

static uint32_t
mix_dma(unsigned p)
{
	return FLIP_MDP + flipPipe[4 + p].base;
}

static bool
mix_reject(const char *reason, unsigned index = 0)
{
	annibale_tl("fb dpu: mix rejected reason=%s index=%u\n", reason, index);
	return false;
}

/* flip_start already checked the visible part of B. Check its padding
 * and exclude other SSPPs before extending the mapping. */
static bool
mix_second_available(uint64_t b, uint32_t bytes)
{
	uint64_t end = b + 2 * MIX_VIDEO_BYTES;
	if (b != FLIP_SPLASH_PHYS + (14u << 20) || bytes > 2 * MIX_VIDEO_BYTES) return false;
	for (uint64_t pa = b + (bytes & ~(uint64_t)(PAGE_SIZE - 1)); pa < end; pa += PAGE_SIZE) {
		if (pmap_valid_address(pa)) return false;
	}
	for (unsigned p = 2; p < FLIP_PIPES; p++) {
		uint32_t addr = flip_rd(FLIP_MDP + flipPipe[p].base + FLIP_SSPP_SRC0_ADDR);
		if (addr >= b && addr < end) return false;
	}
	return true;
}

/* After C has latched as RGB, call it B and use the free physical B for
 * video. A stays at the boot address. No pixels or registers move here. */
static void
mix_exchange_offscreen(uint32_t *buffer_seq)
{
	if (buffer_seq) {
		uint32_t saved = buffer_seq[1];
		buffer_seq[1] = buffer_seq[2];
		buffer_seq[2] = saved;
	}
	dpuMix.video = flip.va[1];
	dpuMix.video_pa = (uint32_t)flip.pa[1];
	flip.va[1] = flip.va[2];
	flip.pa[1] = flip.pa[2];
	flip.va[2] = dpuMix.video;
	flip.pa[2] = dpuMix.video_pa;
	flip.shown = 1;
}

/* Require the actual boot routing, including both active masks and an
 * unused stage above the VIGs. Reject a DMA owned by any other CTL. */
static bool
dpu_mix_init(void)
{
	const uint32_t ctl = FLIP_CTL(flip.ctl);
	if (flip.pipes != 3 || flip.va[2] || flip.padded || gDpuScale ||
	    flip.rows != FLIP_ACE6_ROWS || flip.bytes != FLIP_ACE6_ROW_BYTES * flip.rows ||
	    flip.pa[0] != FLIP_SPLASH_PHYS || flip.pa[1] != flip.pa[0] + (14u << 20)) return mix_reject("layout");
	if (flip_rd(ctl + FLIP_CTL_FETCH_ACTIVE) != MIX_VIG_PAIR ||
	    flip_rd(ctl + MIX_PIPE_ACTIVE) != MIX_VIG_PAIR || flip_rd(ctl + DIM_CTL_LAYER_ACTIVE) != 3 ||
	    flip_rd(ctl + FLIP_CTL_FLUSH)) return mix_reject("routing", flip.ctl);
	for (unsigned c = 0; c < 6; c++) {
		if (c == flip.ctl) continue;
		if (((flip_rd(FLIP_CTL(c) + FLIP_CTL_FETCH_ACTIVE) | flip_rd(FLIP_CTL(c) + MIX_PIPE_ACTIVE)) &
		    (MIX_VIG_PAIR | MIX_DMA_PAIR)) || (flip_rd(FLIP_CTL(c) + DIM_CTL_LAYER_ACTIVE) & 3))
			return mix_reject("ctl-owner", c);
	}
	const uint32_t size = (flip.rows << 16) | MIX_HALF;
	for (unsigned p = 0; p < 2; p++) {
		auto &saved = dpuMix.boot[p];
		uint32_t lm = FLIP_LM(p), vig = FLIP_MDP + flipPipe[p].base;
		if ((flip_rd(lm) >> 31) != p || flip_rd(lm + DIM_LM_BG_SRC_SEL) != 0xc0c0 || flip_rd(lm + 4) != size ||
		    flip_rd(lm + 0x1c) || (flip_rd(lm + 0x20) & 0xfffu)) return mix_reject("mixer", p);
		saved.stage = 0;
		for (unsigned i = 0; i < DIM_LM_STAGES; i++) {
			uint32_t stage = lm + DIM_LM_STAGE(i);
			uint32_t sel = flip_rd(stage + DIM_STAGE_SRC_SEL);
			if (sel == 0xc0c0) continue;
			if (saved.stage || sel != 0x4140 || i + 1 == DIM_LM_STAGES) return mix_reject("stage", p);
			saved.stage = stage;
		}
		/* Neither source may be in multirect or exclusion mode. */
		if (!saved.stage || flip_rd(vig + 0x170) || flip_rd(vig + 0x40) ||
		    flip_rd(mix_dma(p) + 0x170) || flip_rd(mix_dma(p) + 0x40)) return mix_reject("rect", p);
		uint32_t ui = saved.stage + 0x30;
		saved.op = flip_rd(saved.stage + DIM_STAGE_OP);
		saved.alpha = flip_rd(saved.stage + DIM_STAGE_CONST_ALPHA);
		saved.ui_op = flip_rd(ui + DIM_STAGE_OP);
		saved.ui_alpha = flip_rd(ui + DIM_STAGE_CONST_ALPHA);
		if ((saved.op | saved.ui_op) & ~(DIM_OP_BLEND | (1u << 30))) return mix_reject("blend", p);
		dpu_pipe_save(p, &saved.vig);
		const auto &v = saved.vig;
		/* VIG_CSC_10_SRC_DATAFMT can stay set while VIG_CSC_10_EN is
		 * clear on PLQ110. Reject active CSC and unknown mode bits. */
		saved.csc[0] = flip_rd(vig + MIX_CSC);
		if (saved.csc[0] & ~MIX_CSC_SRC_YUV) return mix_reject("csc10", p);
		if (v.out_size != size || v.src_size != size || v.out_xy != p * MIX_HALF ||
		    (flip.offset[p] & 3) || v.src_xy + flip.offset[p] / 4 != v.out_xy ||
		    v.ystride0 != FLIP_ACE6_ROW_BYTES || (v.src_format | 0x100u) != MIX_BGRA ||
		    v.unpack_pattern != MIX_BGRA_UNPACK || (v.op_mode & ~(1u << 31)) ||
		    (v.q_op_mode & FLIP_QSEED3_OP_ENABLE)) return mix_reject("vig", p);
		saved.uv = flip_rd(vig + MIX_SSPP_ADDR1);
		for (unsigned i = 1; i < 18; i++) saved.csc[i] = flip_rd(vig + MIX_CSC + i * 4);
		unsigned i = 0;
		for (uint32_t reg : mix_dma_regs) saved.dma[i++] = flip_rd(mix_dma(p) + reg);
	}
	const uint64_t start = flip.pa[1] + (14u << 20), end = start + 2 * MIX_VIDEO_BYTES;
	if (end > FLIP_SPLASH_PHYS + FLIP_SPLASH_SIZE) return mix_reject("bounds");
	for (unsigned p = 2; p < FLIP_PIPES; p++) {
		uint32_t addr = flip_rd(FLIP_MDP + flipPipe[p].base + FLIP_SSPP_SRC0_ADDR);
		if (addr >= start && addr < end) return mix_reject("pipe-owner", p);
	}
	for (uint64_t pa = start; pa < end; pa += PAGE_SIZE) {
		if (pmap_valid_address(pa)) return mix_reject("page-owner");
	}
	dpuMix.video = (uint8_t *)ml_io_map_wcomb(start, end - start);
	if (!dpuMix.video) return mix_reject("mapping");
	dpuMix.video_pa = (uint32_t)start;
	if (flip.slot_bytes == 2 * MIX_VIDEO_BYTES) {
		flip.va[2] = dpuMix.video;
		flip.pa[2] = start;
		/* The boot geometry above guarantees a horizontal split. B and C
		 * both have room for the native backboardd pitch, A stays packed. */
		flip.padded = FLIP_ACE6_PITCH * flip.rows <= flip.slot_bytes;
	}
	dpuMix.normal_flush = flip.flush;
	dpuMix.capable = true;
	return true;
}

/* The software matrix uses 8 fractional bits. CSC10 takes S4.9 and
 * 10-bit biases. Matrix order is R,G,B by Y,Cb,Cr. */
static void
mix_csc(uint32_t base, const mix_geometry &g)
{
	static const int16_t coefficients[2][3][4] = {
		{{409, -100, -208, 516}, {459, -55, -136, 541}, {430, -48, -166, 548}},
		{{359, -88, -183, 454}, {403, -48, -120, 475}, {378, -42, -146, 482}},
	};
	unsigned index = g.matrix == 1 ? 1 : (g.matrix == 9 || g.matrix == 10 ? 2 : 0);
	const auto &c = coefficients[g.full][index];
	int16_t y = g.full ? 256 : 298;
	const int16_t matrix[] = {y, 0, c[0], y, c[1], c[2], y, c[3], 0, 0};
	for (unsigned i = 0; i < 10; i += 2) {
		uint32_t lo = (matrix[i] * 2) & 0x1fffu;
		uint32_t hi = (matrix[i + 1] * 2) & 0x1fffu;
		flip_wr(base + 4 + 2 * i, lo | (hi << 16));
	}
	for (unsigned i = 0; i < 3; i++) {
		flip_wr(base + 0x18 + i * 4, g.full ? 0x3ffu : (64u << 16) | (i ? 960u : 940u));
		flip_wr(base + 0x24 + i * 4, 0x3ff);
		flip_wr(base + 0x30 + i * 4, i ? 0xfe00 : (g.full ? 0 : 0xffc0));
		flip_wr(base + 0x3c + i * 4, 0);
	}
	flip_wr(base, MIX_CSC_ENABLE | MIX_CSC_SRC_YUV);
}

static void
mix_pipe(uint32_t b, uint32_t size, uint32_t xy, uint32_t out, uint32_t at,
    uint32_t pitch, bool video, bool rgb10 = false)
{
	flip_wr(b + FLIP_SSPP_SRC_SIZE, size);
	flip_wr(b + FLIP_SSPP_SRC_XY, xy);
	flip_wr(b + FLIP_SSPP_OUT_SIZE, out);
	flip_wr(b + FLIP_SSPP_OUT_XY, at);
	flip_wr(b + FLIP_SSPP_YSTRIDE0, pitch);
	uint32_t format = video ? MIX_NV12 : MIX_BGRA;
	if (rgb10) format |= FLIP_SRC_FORMAT_DX_BIT;
	flip_wr(b + FLIP_SSPP_SRC_FORMAT, format);
	flip_wr(b + FLIP_SSPP_SRC_UNPACK_PATTERN, video ? 0x0201u : MIX_BGRA_UNPACK);
	flip_wr(b + FLIP_SSPP_OP_MODE, 1u << 31); /* linear, pixel extension override */
	for (unsigned i = 0; i < 3; i++) {
		uint32_t ext = b + FLIP_SSPP_SW_PIX_EXT_C0_LR + 16 * i;
		flip_wr(ext, 0);
		flip_wr(ext + 4, 0);
		flip_wr(ext + 8, video && i == 1 ? size >> 1 : size);
	}
}

static void
mix_configure_nv12(unsigned p, const mix_geometry &g)
{
	const uint32_t vig = FLIP_MDP + flipPipe[p].base, q = vig + FLIP_QSEED3_OFFSET;
	const uint32_t left_out = MIX_HALF - g.left;
	const uint32_t left_src = left_out * g.width / g.output_width;
	const uint32_t src = (g.fetch_rows() << 16) | (p ? g.width - left_src : left_src);
	const uint32_t out = (g.rows << 16) | (p ? g.output_width - left_out : left_out);
	const uint32_t panel = (flip.rows << 16) | MIX_HALF;
	mix_pipe(vig, src, p * left_src, out, (g.top << 16) | (p ? MIX_HALF : g.left), g.pitch * 0x10001u, true);
	mix_pipe(mix_dma(p), panel, p * MIX_HALF, panel, p * MIX_HALF, FLIP_ACE6_ROW_BYTES, false);
	/* Each half starts at an even source column. The Y and UV grids
	 * both start on a sample at the split, including odd output heights. */
	uint32_t h = ((uint64_t)g.width << FLIP_QSEED3_PHASE_SHIFT) / g.output_width;
	uint32_t v = ((uint64_t)g.height << FLIP_QSEED3_PHASE_SHIFT) / g.rows;
	flip_wr(q + FLIP_QSEED3_PHASE_INIT_Y_H, 0);
	flip_wr(q + FLIP_QSEED3_PHASE_INIT_Y_V, 0);
	flip_wr(q + FLIP_QSEED3_PHASE_INIT_UV_H, 0);
	flip_wr(q + FLIP_QSEED3_PHASE_INIT_UV_V, 0);
	flip_wr(q + FLIP_QSEED3_PHASE_STEP_Y_H, h);
	flip_wr(q + FLIP_QSEED3_PHASE_STEP_Y_V, v);
	flip_wr(q + FLIP_QSEED3_PHASE_STEP_UV_H, h / 2);
	flip_wr(q + FLIP_QSEED3_PHASE_STEP_UV_V, v / 2);
	flip_wr(q + FLIP_QSEED3_PRELOAD, FLIP_QSEED3_PRELOAD_QSEED4);
	flip_wr(q + FLIP_QSEED3_SRC_SIZE_Y_RGB_A, src);
	flip_wr(q + FLIP_QSEED3_SRC_SIZE_UV, src >> 1);
	flip_wr(q + FLIP_QSEED3_DST_SIZE, out);
	flip_wr(q + FLIP_QSEED3_OP_MODE, FLIP_QSEED3_OP_ENABLE | (1u << 12) | FLIP_QSEED3_OP_8BIT |
	    FLIP_QSEED3_OP_FILTER_BIL | (3u << 24) | FLIP_QSEED3_OP_BLEND_CFG);
	mix_csc(vig + MIX_CSC, g);
}

static void
mix_restore_vig(unsigned p)
{
	const auto &saved = dpuMix.boot[p];
	uint32_t vig = FLIP_MDP + flipPipe[p].base;
	dpu_pipe_restore(p, &saved.vig);
	flip_wr(vig + MIX_SSPP_ADDR1, saved.uv);
	for (unsigned i = 0; i < 18; i++) flip_wr(vig + MIX_CSC + i * 4, saved.csc[i]);
}

static void
mix_configure(unsigned p, const mix_geometry &g)
{
	const uint32_t dma = mix_dma_mask(g);
	if (g.rgb) {
		/* Restore the loader's native BGRA routing, including an optional
		 * right VIG base offset, when leaving the NV12 scaler and CSC. */
		if (dpuMix.active && !dpuMix.current.rgb) mix_restore_vig(p);
		if (dma & (1u << p)) {
			uint32_t left = p && g.left < MIX_HALF ? MIX_HALF : g.left;
			uint32_t right = g.left + g.width;
			if (!p && right > MIX_HALF) right = MIX_HALF;
			uint32_t rect = (g.rows << 16) | (right - left);
			mix_pipe(mix_dma(p), rect, left - g.left, rect, (g.top << 16) | left, g.pitch, false, g.rgb10);
		}
	} else {
		mix_configure_nv12(p, g);
	}
	uint32_t video = dpuMix.boot[p].stage, ui = video + 0x30;
	flip_wr(video + DIM_STAGE_CONST_ALPHA, DIM_ALPHA_FULL << 16);
	flip_wr(video + DIM_STAGE_OP, DIM_OP_CONSTANT);
	if (dma) {
		/* DMA0 in the low byte, DMA1 in the high byte, 0xc0 for no pipe. */
		flip_wr(ui + DIM_STAGE_SRC_SEL, (dma & 2u ? 0x0100 : 0xc000) | (dma & 1u ? 0 : 0xc0));
		flip_wr(ui + DIM_STAGE_CONST_ALPHA, DIM_ALPHA_FULL << 16);
		/* Premultiplied foreground plus background times (1 - foreground alpha). */
		flip_wr(ui + DIM_STAGE_OP, (1u << 30) | (2u << 8) | (1u << 10));
	} else {
		flip_wr(ui + DIM_STAGE_SRC_SEL, 0xc0c0);
		flip_wr(ui + DIM_STAGE_OP, dpuMix.boot[p].ui_op);
		flip_wr(ui + DIM_STAGE_CONST_ALPHA, dpuMix.boot[p].ui_alpha);
	}
}

static void
mix_restore(unsigned p)
{
	const auto &saved = dpuMix.boot[p];
	uint32_t ui = saved.stage + 0x30;
	mix_restore_vig(p);
	unsigned i = 0;
	for (uint32_t reg : mix_dma_regs) flip_wr(mix_dma(p) + reg, saved.dma[i++]);
	flip_wr(saved.stage + DIM_STAGE_OP, saved.op);
	flip_wr(saved.stage + DIM_STAGE_CONST_ALPHA, saved.alpha);
	flip_wr(ui + DIM_STAGE_SRC_SEL, 0xc0c0);
	flip_wr(ui + DIM_STAGE_OP, saved.ui_op);
	flip_wr(ui + DIM_STAGE_CONST_ALPHA, saved.ui_alpha);
}

/* Called only after retirement. The first regular frame also flushes
 * the disabled pipes and both mixers. A watchdog retry reuses this mask. */
static void
dpu_mix_commit(void)
{
	if (!dpuMix.capable) return;
	flip.flush = dpuMix.normal_flush;
	if (!dpuMix.active && !dpuMix.prepared) return;
	flip.flush |= flipPipe[4].flush | flipPipe[5].flush | dimFlush[0] | dimFlush[1];
	const auto &a = dpuMix.current, &b = dpuMix.next;
	bool changed = a.rgb != b.rgb || a.rgb10 != b.rgb10 || a.left != b.left || a.output_width != b.output_width ||
	    a.pitch != b.pitch || a.width != b.width || a.height != b.height || a.top != b.top ||
	    a.rows != b.rows || a.matrix != b.matrix || a.full != b.full || a.overlay != b.overlay;
	if (dpuMix.active != dpuMix.prepared || changed) {
		for (unsigned p = 0; p < 2; p++) {
			if (dpuMix.prepared) mix_configure(p, b);
			else mix_restore(p);
		}
		uint32_t pipes = MIX_VIG_PAIR | (dpuMix.prepared ? mix_dma_mask(b) : 0u);
		flip_wr(FLIP_CTL(flip.ctl) + FLIP_CTL_FETCH_ACTIVE, pipes);
		flip_wr(FLIP_CTL(flip.ctl) + MIX_PIPE_ACTIVE, pipes);
	}
	dpuMix.previous = a;
	dpuMix.current = b;
	dpuMix.active = dpuMix.prepared;
	dpuMix.prepared = false;
}

static bool
dpu_mix_addresses(unsigned which)
{
	if (!dpuMix.active) return false;
	uint32_t auxiliary = dpuMix.video_pa + which * MIX_VIDEO_BYTES + dpuMix.current.offset;
	uint32_t primary = (uint32_t)flip.pa[which];
	uint32_t stride = flip_native_stride(which, FLIP_ACE6_ROW_BYTES);
	uint32_t dma = mix_dma_mask(dpuMix.current);
	for (unsigned p = 0; p < 2; p++) {
		uint32_t vig = FLIP_MDP + flipPipe[p].base;
		if (dpuMix.current.rgb) {
			if (flip.padded) flip_wr(vig + FLIP_SSPP_YSTRIDE0, stride);
			flip_wr(vig + FLIP_SSPP_SRC0_ADDR, primary + flip.offset[p]);
			if (dma & (1u << p)) flip_wr(mix_dma(p) + FLIP_SSPP_SRC0_ADDR, auxiliary);
		} else {
			flip_wr(vig + FLIP_SSPP_SRC0_ADDR, auxiliary);
			flip_wr(vig + MIX_SSPP_ADDR1, auxiliary + dpuMix.current.pitch * dpuMix.current.fetch_rows());
			if (flip.padded) flip_wr(mix_dma(p) + FLIP_SSPP_YSTRIDE0, stride);
			flip_wr(mix_dma(p) + FLIP_SSPP_SRC0_ADDR, primary);
		}
	}
	return true;
}

static uint32_t dpu_mix_sample(uint32_t x, uint32_t y, uint32_t ui);

/* Hand the loader one complete BGRA frame. Flatten into the free slot,
 * switch to it, then let normal handback copy to A if necessary. */
static bool
dpu_mix_handback(void)
{
	if (dpuMix.active) {
		unsigned target = flip.shown ^ 1;
		uint32_t srcPitch = flip_native_stride(flip.shown, FLIP_ACE6_ROW_BYTES);
		uint32_t dstPitch = flip_native_stride(target, FLIP_ACE6_ROW_BYTES);
		for (uint32_t y = 0; y < flip.rows; y++) {
			const uint32_t *ui = (const uint32_t *)(flip.va[flip.shown] + y * srcPitch);
			volatile uint32_t *dst = (volatile uint32_t *)(flip.va[target] + y * dstPitch);
			for (uint32_t x = 0; x < MIX_WIDTH; x++) *dst++ = dpu_mix_sample(x, y, *ui++);
		}
		dpuMix.prepared = false;
		dpu_mix_commit();
		flip_point(target);
		if (!flip_taken(40000, false)) return false;
	}
	if (!dpuMix.capable) return true;
	uint32_t ctl = FLIP_CTL(flip.ctl);
	if (flip_rd(ctl + FLIP_CTL_FETCH_ACTIVE) != MIX_VIG_PAIR || flip_rd(ctl + MIX_PIPE_ACTIVE) != MIX_VIG_PAIR)
		return false;
	for (unsigned p = 0; p < 2; p++) {
		const auto &saved = dpuMix.boot[p];
		uint32_t vig = FLIP_MDP + flipPipe[p].base;
		if (flip_rd(saved.stage + 0x30 + DIM_STAGE_SRC_SEL) != 0xc0c0 ||
		    flip_rd(vig + MIX_CSC) != saved.csc[0] || flip_rd(vig + FLIP_SSPP_SRC_FORMAT) != saved.vig.src_format ||
		    flip_rd(vig + FLIP_SSPP_YSTRIDE0) != flip_native_stride(flip.shown, saved.vig.ystride0) ||
		    flip_rd(vig + FLIP_QSEED3_OFFSET + FLIP_QSEED3_OP_MODE) != saved.vig.q_op_mode) return false;
	}
	return true;
}
