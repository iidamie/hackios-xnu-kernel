/* Compiled by test-dpu.py with the production presenter and a fake register bank. */
static void check_rgb_mix() {
    start_shared_scanout();
    IOMobileFramebuffer fb = {};
    fb.fSingleLayer = false;
    fb.fThreads = 2;
    fb.fHelpersStarted = 1;
    MiniIOSurface input[4] = {}, *surfaces[4] = {};
    uint8_t swap[SWAP_SIZE] = {};
    std::vector<uint32_t> pixels[4], expected(width * height);
    unsigned sequence = 200;
    auto target = [&] {
        fb.fBase = flip_target(nullptr);
        assert(fb.fBase);
        fb.fRowBytes = flip_native_stride(flip_next_slot(), width * 4);
    };
    auto video = [&] {
        target();
        std::vector<uint8_t> y(640 * 360, 235), uv(640 * 180, 128), ui(bytes, 0);
        fb_yuv420_plane_view view = {y.data(), uv.data(), 640, 360, 640, 320, 180, 640, false, 1};
        YuvJob job;
        assert(fbPrepareYuv420(job, fb.fBase, width, height, fb.fRowBytes, &view,
            0, 0, 640, 360, 0, 32, width, 748, ui.data(), width * 4));
        assert(dpu_mix_prepare(job));
        flip_present(++sequence);
        assert(dpuMix.active && !dpuMix.current.rgb);
        for (unsigned p = 0; p < 2; p++) {
            assert(flip_rd(FLIP_MDP + flipPipe[p].base + MIX_CSC) == 3);
            assert(flip_rd(mix_dma(p) + FLIP_SSPP_YSTRIDE0) == fb.fRowBytes);
        }
        latch();
        assert(flip_retire(0));
    };
    auto layer = [&](unsigned i, int x, int y, int w, int h, int sw, int sh, bool ten = false) {
        unsigned pitch = (sw + 8) & ~7u;
        // Nonzero offset and crop, with no allocation past the last visible pixel.
        pixels[i].resize(1 + sh * pitch + sw + 1);
        for (unsigned n = 0; n < pixels[i].size(); n++) {
            pixels[i][n] = ten ? 0x80210080u + (n & 255) :
                (i == 3 ? 0xff203000u + (n & 255) : (n % 5 ? 0x80304000u + (n & 127) : 0));
        }
        auto &s = input[i];
        s.sid = i + 1;
        s.kpixels = (uint8_t *)pixels[i].data();
        s.info = {unsigned(sw + 1), unsigned(sh + 1), pitch * 4, 4, 0,
                  ten ? FLIP_FOURCC_L10R : FLIP_FOURCC_BGRA, 4, pixels[i].size() * 4};
        surfaces[i] = &s;
        int32_t src[] = {1, 1, sw, sh}, dst[] = {x, y, w, h};
        memcpy(swap + SWAP_SURFACE(i), &s.sid, 4);
        memcpy(swap + SWAP_SOURCE(i), src, sizeof(src));
        memcpy(swap + SWAP_DEST(i), dst, sizeof(dst));
    };
    auto show = [&](unsigned mask, const char *mode, unsigned promotedPixels = 0, unsigned dmaMask = MIX_DMA_PAIR,
                    bool nativeRgb10 = false) {
        target();
        std::fill(expected.begin(), expected.end(), 0);
        for (int i = 3; i >= 0; --i) {
            if (!(mask & (1u << i))) continue;
            auto &s = input[i];
            int32_t src[4], dst[4];
            memcpy(src, swap + SWAP_SOURCE(i), sizeof(src));
            memcpy(dst, swap + SWAP_DEST(i), sizeof(dst));
            assert(fbCompositeOverRect((uint8_t *)expected.data(), width, height, width * 4,
                s.pixels(), s.info.width, s.info.height, s.info.bytesPerRow, s.info.pixelFormat,
                src[0], src[1], src[2], src[3], dst[0], dst[1], dst[0] + dst[2], dst[1] + dst[3]));
        }
        MiniIOSurface *recorded = nullptr;
        RowTiming timing = {};
        unsigned layers = 0, before = writes;
        bool cleared = false;
        auto *live = dpuMix.video + flip.shown * MIX_VIDEO_BYTES;
        std::vector<uint8_t> prior(live, live + MIX_VIDEO_BYTES);
        fb.showLayers(swap, surfaces, 1, false, &layers, &recorded, &cleared, &timing, true);
        assert(writes == before && !memcmp(prior.data(), live, MIX_VIDEO_BYTES));
        assert(dpuMix.prepared && layers == mask && recorded == surfaces[0] && !cleared);
        assert(timing.mode && !strcmp(timing.mode, mode));
        flip_present(++sequence);
        const auto &g = dpuMix.current;
        assert(dpuMix.active && g.rgb && g.rgb10 == nativeRgb10 && g.rows * g.pitch <= MIX_VIDEO_BYTES);
        assert(timing.stagedBytes == bytes + g.rows * g.pitch && timing.dpuPixels);
        if (promotedPixels) assert(timing.dpuPixels == promotedPixels);
        assert((timing.cpuPixels > 0) == (timing.path == RowTiming::Hybrid));
        assert(timing.matchedPitch == (fb.fRowBytes == 5120));
        assert(flip_rd(FLIP_CTL(flip.ctl) + FLIP_CTL_FETCH_ACTIVE) == (MIX_VIG_PAIR | dmaMask));
        assert(flip_rd(FLIP_CTL(flip.ctl) + MIX_PIPE_ACTIVE) == (MIX_VIG_PAIR | dmaMask));
        assert(!flip_target(nullptr) && flip.pending_swap == sequence);
        flip_point(flip.shown); // Watchdog retries the same pair.
        for (unsigned p = 0; p < 2; p++) {
            auto vig = FLIP_MDP + flipPipe[p].base, dma = mix_dma(p);
            assert(flip_rd(vig + MIX_CSC) == 2 && flip_rd(vig + MIX_CSC + 4) == 33 + p);
            assert(!flip_rd(vig + FLIP_QSEED3_OFFSET + FLIP_QSEED3_OP_MODE));
            assert(flip_rd(vig + FLIP_SSPP_SRC0_ADDR) == flip.pa[flip.shown] + flip.offset[p]);
            assert(flip_rd(vig + FLIP_SSPP_YSTRIDE0) == fb.fRowBytes);
            uint32_t route[] = {0xc0c0, 0xc000, 0x01c0, 0x0100};
            assert(flip_rd(dpuMix.boot[p].stage + 0x30 + DIM_STAGE_SRC_SEL) == route[dmaMask]);
            if (!(dmaMask & (1u << p))) continue;
            assert(flip_rd(dma + FLIP_SSPP_SRC_FORMAT) == (MIX_BGRA | (nativeRgb10 ? FLIP_SRC_FORMAT_DX_BIT : 0)));
            assert(flip_rd(dma + FLIP_SSPP_SRC0_ADDR) == dpuMix.video_pa + flip.shown * MIX_VIDEO_BYTES);
            assert(flip_rd(dma + FLIP_SSPP_YSTRIDE0) == g.pitch);
            unsigned left = p && dmaMask == MIX_DMA_PAIR ? MIX_HALF : g.left;
            unsigned right = !p && dmaMask == MIX_DMA_PAIR ? MIX_HALF : g.left + g.width;
            assert(flip_rd(dma + FLIP_SSPP_SRC_XY) == left - g.left);
            assert(flip_rd(dma + FLIP_SSPP_OUT_XY) == ((g.top << 16) | left));
            assert(flip_rd(dma + FLIP_SSPP_OUT_SIZE) == ((g.rows << 16) | (right - left)));
        }
        latch();
        assert(flip_retire(0));
        for (unsigned y = 0; y < height; ++y) {
            auto *row = (uint32_t *)(fb.fBase + y * fb.fRowBytes);
            for (unsigned x = 0; x < width; ++x)
                assert(dpu_mix_sample(x, y, row[x]) == expected[y * width + x]);
        }
    };
    layer(3, 0, 0, width, height, width, height);
    layer(0, -19, -13, 257, 93, 257, 93);
    target();
    input[0].info.allocSize--;
    assert(!fb.drawRgbLayers(swap, surfaces, 9, nullptr) && !dpuMix.prepared);
    input[0].info.allocSize++;
    show(9, "rgb_dpu", 238 * 80, 1);
    assert(dpuMix.current.width == 240);
    layer(0, width - 5, 81, 7, 119, 7, 119);
    show(9, "rgb_dpu", 5 * 119, 2);
    assert(dpuMix.current.left == width - 16 && dpuMix.current.width == 16);
    layer(0, MIX_HALF - 1, 20, 1, 176, 1, 176);
    show(9, "rgb_dpu", 176, 1);
    assert(dpuMix.current.left == MIX_HALF - 16 && dpuMix.current.width == 16);
    layer(1, 1000, 90, 88, 119, 88, 119);
    layer(0, 1000, 209, 88, 119, 88, 119);
    show(11, "rgb_dpu", 88 * 238, 2);
    surfaces[1] = nullptr;
    memset(swap + SWAP_SURFACE(1), 0, sizeof(input[1].sid));
    layer(0, MIX_HALF, 10, 3, 19, 3, 19);
    show(9, "rgb_dpu", 3 * 19, 2);
    assert(dpuMix.current.left == MIX_HALF && dpuMix.current.width == 16);
    video();
    layer(0, 613, 51, 73, 211, 35, 137, true);
    show(9, "rgb_dpu");
    gDpuRgb10 = 1;
    show(9, "rgb_dpu", 73 * 211, MIX_DMA_PAIR, true);
    layer(0, 612, 60, 80, 58, 80, 58, true);
    show(9, "rgb_dpu", 80 * 58, MIX_DMA_PAIR, true);
    const auto *staged10 = (const uint32_t *)(dpuMix.video + flip.shown * MIX_VIDEO_BYTES);
    assert(staged10[0] == pixels[0][2 + input[0].info.bytesPerRow / 4]);
    // Changing only the format must invalidate the programmed DMA state.
    layer(0, 612, 60, 80, 58, 80, 58);
    show(9, "rgb_dpu", 80 * 58);
    // The one promoted plane cannot reinterpret a disjoint BGRA neighbor as packed RGB10.
    layer(1, 612, 118, 80, 58, 80, 58);
    layer(0, 612, 60, 80, 58, 80, 58, true);
    show(11, "rgb_dpu", 80 * 116);
    layer(1, 612, 118, 80, 58, 80, 58, true);
    show(11, "rgb_dpu", 80 * 116, MIX_DMA_PAIR, true);
    surfaces[1] = nullptr;
    memset(swap + SWAP_SURFACE(1), 0, sizeof(input[1].sid));
    layer(0, 0, 0, width, height, width, height, true);
    show(9, "rgb_hybrid");
    gDpuRgb10 = 0;
    video();
    layer(0, 0, 0, width, height, width, height);
    show(9, "rgb_hybrid");
    assert(dpuMix.current.rows == MIX_VIDEO_BYTES / (4 * width));
    layer(1, 403, 400, 677, 233, 677, 233);
    layer(0, 988, 733, 340, 712, 340, 712);
    show(11, "rgb_hybrid", 0, 2);
    // Three disjoint overlays can share the plane without extra transparent
    // pixels. Exercise crop, conversion, the mixer seam and vertical edges.
    layer(1, 512, 120, 248, 90, 248, 90);
    layer(0, 512, 30, 248, 90, 248, 90);
    show(11, "rgb_dpu", 248 * 180);
    layer(2, 512, 120, 248, 90, 248, 90);
    layer(1, 512, 30, 115, 90, 83, 71, true);
    layer(0, 627, 30, 133, 90, 133, 90);
    show(15, "rgb_dpu", 248 * 180);
    // A one-column overlap keeps the lower input with the CPU compositor.
    layer(1, 512, 30, 116, 90, 83, 71, true);
    show(15, "rgb_hybrid", 133 * 90);
    // A large transparent gap costs more bandwidth than the extra layer saves.
    layer(1, 12, 30, 35, 90, 35, 90);
    show(15, "rgb_hybrid", 133 * 90);
    layer(2, 8, 90, 830, 715, 419, 366, true);
    fb.fThreads = 1;
    layer(0, 0, 0, width, 581, width, 581);
    show(15, "rgb_hybrid");
    IOLock lock = 0;
    desktopCaptureLock = &lock;
    DesktopSurfaceStamp stamps[4] = {};
    captureDesktopFrame(fb.fBase, width, height, fb.fRowBytes, sequence, 15, 1, 6, false, 0, 0, surfaces, stamps);
    const auto &sample = desktopCaptureFrames[(desktopCaptureSequence - 1) % DesktopCaptureSlots];
    for (unsigned y = 0; y < DesktopCaptureHeight; y++) {
        for (unsigned x = 0; x < DesktopCaptureWidth; x++) {
            uint32_t pixel = expected[(y * height / DesktopCaptureHeight) * width + x * width / DesktopCaptureWidth];
            uint16_t rgb565 = ((pixel >> 8) & 0xf800) | ((pixel >> 5) & 0x7e0) | ((pixel >> 3) & 31);
            assert(sample.pixels[y * DesktopCaptureWidth + x] == rgb565);
        }
    }
    desktopCaptureLock = nullptr;
    std::vector<uint8_t> rec((width / REC_STEP) * (height / REC_STEP) * 3);
    fb.recordScanout(rec.data(), width / REC_STEP, height / REC_STEP);
    assert(rec[2] == (uint8_t)expected[width + 1]);
    assert(flip.shown == 1);
    release_after = waits + 1;
    assert(MiniIOMobileFramebufferQuiesce() && !dpuMix.active && !flip.ready);
    assert(!memcmp(slots[0].data(), expected.data(), bytes));
    puts("RGB 2-4 layers, partial updates, two pitches, NV12 transitions and hybrid handback passed");
}
