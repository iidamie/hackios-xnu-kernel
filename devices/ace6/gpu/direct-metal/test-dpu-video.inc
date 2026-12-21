/* Exercise real pending-video staging with both fetches still live, including
 * an immediate producer overwrite after the video reader is released. */
static void check_yuv_matrix10_dpu_support() {
    for (uint32_t matrix : {0u, 1u, 5u, 6u, 9u, 10u})
        assert(fbDpuYuvMatrixSupported(matrix));
    assert(!fbDpuYuvMatrixSupported(2));
    assert(!fbDpuYuvMatrixSupported(11));

    mix_geometry matrix9 = {};
    matrix9.matrix = 9;
    mix_geometry matrix10 = matrix9;
    matrix10.matrix = 10;
    for (bool fullRange : {false, true}) {
        matrix9.full = fullRange;
        matrix10.full = fullRange;
        memset(regs, 0, sizeof(regs));
        mix_csc(0x100, matrix9);
        uint32_t matrix9Regs[18];
        for (unsigned i = 0; i < 18; ++i) matrix9Regs[i] = regs[(0x100 / 4) + i];
        memset(regs, 0, sizeof(regs));
        mix_csc(0x100, matrix10);
        for (unsigned i = 0; i < 18; ++i) assert(regs[(0x100 / 4) + i] == matrix9Regs[i]);
    }
    puts("BT.2020 matrix 9/10 DPU admission and CSC parity passed");
}

static void check_pending_video() {
    start_shared_scanout();
    constexpr unsigned rows = 715, top = 354, pitch = 1280, bank = MIX_VIDEO_BYTES / 2;
    constexpr unsigned yBytes = pitch * (rows - 1) + width;
    constexpr unsigned uvRows = rows / 2, uvBytes = pitch * (uvRows - 1) + width;
    std::vector<uint8_t> pixels(yBytes + uvBytes, 128);
    std::vector<uint32_t> ui(width * height);
    MiniIOSurface foreground = {}, video = {};
    foreground.sid = 1;
    foreground.kpixels = (uint8_t *)ui.data();
    foreground.info = {width, height, width * 4, 4, 0, FLIP_FOURCC_BGRA, 0, bytes};
    video.sid = 2;
    video.kpixels = pixels.data();
    video.info = {width, rows, pitch, 1, 2, FOURCC('4','2','0','v'), 0, pixels.size()};
    video.planes[0] = {width, rows, pitch, 1, 0};
    video.planes[1] = {width / 2, uvRows, pitch, 2, yBytes};
    MiniIOSurface *surfaces[SWAP_LAYERS] = {nullptr, &foreground, &video, nullptr};
    uint8_t swap[SWAP_SIZE] = {};
    for (unsigned i : {1u, 2u}) {
        unsigned rect[] = {0, 0, width, i == 1 ? height : rows};
        memcpy(swap + SWAP_SURFACE(i), &i, sizeof(i));
        memcpy(swap + SWAP_SOURCE(i), rect, sizeof(rect));
        if (i == 2) rect[1] = top;
        memcpy(swap + SWAP_DEST(i), rect, sizeof(rect));
    }
    IOMobileFramebuffer fb = {};
    fb.fGraphics = true;
    fb.fSingleLayer = false;
    fb.fThreads = 2;
    fb.fHelpersStarted = 1;
    for (unsigned i = 1; i <= 8; i++) {
        // The primary slot, auxiliary bank and destination can change independently.
        // For x=318 and width=954 the source split is 424 + 848. Change only the
        // output width on the next frame to exercise the CTL geometry key.
        unsigned left = i == 4 || i == 5 ? 318 : i >= 6 ? 106 : 0;
        unsigned output = i == 4 ? 954 : i == 5 ? 636 : width - 2 * left;
        unsigned dest[] = {left, top, output, rows};
        memcpy(swap + SWAP_DEST(2), dest, sizeof(dest));
        memset(pixels.data(), i == 8 ? 235 : 16 + i, yBytes);
        if (i == 8) memset(pixels.data() + width / 2, 16, width / 2);
        ui[0] = i;
        reserveDisplayReads(surfaces);
        EarlyVideo early = {};
        auto stage = [&] { return fbStagePendingVideo(early, swap, surfaces, true); };
        const unsigned before = writes;
        if (i == 3) {
            auto live = dpuMix.previous;
            dpuMix.previous.rgb = true;
            assert(stage() == SWAP_LAYERS);
            dpuMix.previous.rgb = false;
            dpuMix.previous.height = 2400;
            assert(stage() == SWAP_LAYERS);
            dpuMix.previous = live;
            swap[SWAP_SURFACE(0)] = 1;
            assert(stage() == SWAP_LAYERS);
            swap[SWAP_SURFACE(0)] = 0;
            flip.probe_auto = 1;
            assert(stage() == SWAP_LAYERS);
            flip.probe_auto = 0;
            // The 425+424 rectangle splits at luma column 633, halfway through a UV pair.
            const int invalid[][2] = {{0, 600}, {636, 636}, {1, 1269}, {318, 953},
                                      {425, 424}, {-1, 1272}, {0, 1273}};
            for (const auto &rejected : invalid) {
                int rect[] = {rejected[0], (int)top, rejected[1], (int)rows};
                memcpy(swap + SWAP_DEST(2), rect, sizeof(rect));
                assert(stage() == SWAP_LAYERS);
            }
            memcpy(swap + SWAP_DEST(2), dest, sizeof(dest));
            assert(video.shownReading == 1 && foreground.shownReading == 1);
        }
        unsigned released = stage();
        bool staged = i >= 3;
        assert(released == (staged ? 2 : SWAP_LAYERS));
        assert(writes == before && !dpuMix.prepared && foreground.shownReading == 1);
        if (staged) {
            assert(!video.shownReading && !early.job.view && flip.pending);
            assert(early.begin < early.end && early.end < early.released);
            assert(dpuMix.next.offset == ((i - 1) % 4 >= 2 ? bank : 0));
            const uint8_t *live = dpuMix.video + flip.previous * MIX_VIDEO_BYTES + dpuMix.previous.offset;
            const uint8_t *pending = dpuMix.video + flip.shown * MIX_VIDEO_BYTES + dpuMix.current.offset;
            assert(*live == 16 + i - 2 && *pending == 16 + i - 1);
            assert(flip.va[flip.previous][0] == i - 2 && flip.va[flip.shown][0] == i - 1);
            if (i == 3) {
                assert(!flip_target(nullptr, false, fb.fBufferSeq, &fb.fRowBytes));
                assert(flip.pending_swap == 2 && !dpuMix.prepared && writes == before);
                releaseDisplayReads(surfaces, released);
                assert(!foreground.shownReading && !video.shownReading);
                reserveDisplayReads(surfaces);
                assert(stage() == released && *live == 17 && *pending == 18);
            }
            memset(pixels.data(), 0, yBytes);
        }
        if (flip.pending) latch();
        fb.fBase = flip_target(nullptr, false, fb.fBufferSeq, &fb.fRowBytes);
        assert(fb.fBase && fb.fRowBytes == (i % 2 ? 5120 : 5088));
        RowTiming timing = {};
        uint32_t drawn = 0;
        MiniIOSurface *recorded = nullptr;
        bool black = false;
        fb.showLayers(swap, surfaces, 2, false, &drawn, &recorded, &black, &timing, true,
                      staged ? &early.job : nullptr);
        assert(drawn == 6 && !black && !recorded && timing.path == RowTiming::Video);
        assert(timing.dpuPixels == output * rows);
        assert(timing.insetVideo == (output != width));
        releaseDisplayReads(surfaces, released);
        assert(!video.shownReading && !foreground.shownReading);
        flip_present(i);
        const unsigned offset = flip.shown * MIX_VIDEO_BYTES + dpuMix.current.offset;
        const uint8_t *dst = dpuMix.video + offset;
        assert(*dst == (i == 8 ? 235 : 16 + i) && dst[rows * pitch + width - 1] == *dst);
        assert(dst[(716 + uvRows) * pitch + width - 1] == 128 && fb.fBase[0] == i);
        flip_program(flip.shown); // watchdog replay uses the same bank
        for (unsigned p = 0; p < 2; ++p) {
            auto vig = FLIP_MDP + flipPipe[p].base;
            unsigned split = (MIX_HALF - left) * width / output;
            unsigned src = p ? width - split : split;
            unsigned out = p ? left + output - MIX_HALF : MIX_HALF - left;
            auto q = vig + FLIP_QSEED3_OFFSET;
            assert(flip_rd(vig + FLIP_SSPP_SRC_XY) == p * split);
            assert(flip_rd(vig + FLIP_SSPP_SRC_SIZE) == (716u << 16 | src));
            assert(flip_rd(vig + FLIP_SSPP_OUT_XY) == (top << 16 | (p ? MIX_HALF : left)));
            assert(flip_rd(q + FLIP_QSEED3_DST_SIZE) == (rows << 16 | out));
            assert(flip_rd(q + FLIP_QSEED3_SRC_SIZE_UV) == (358u << 16 | src / 2));
            assert(flip_rd(q + FLIP_QSEED3_PHASE_STEP_Y_H) == ((uint64_t)width << FLIP_QSEED3_PHASE_SHIFT) / output);
            assert(flip_rd(mix_dma(p) + FLIP_SSPP_OUT_SIZE) == (height << 16 | MIX_HALF));
            assert(flip_rd(vig + FLIP_SSPP_SRC0_ADDR) == dpuMix.video_pa + offset);
            assert(flip_rd(vig + MIX_SSPP_ADDR1) == dpuMix.video_pa + offset + 716 * pitch);
        }
    }
    latch();
    assert(flip_retire(0) && dpuMix.current.offset == bank);
    for (unsigned x = 0; x < width; ++x) {
        bool inside = x >= 106 && x < width - 106;
        uint32_t expected = x < MIX_HALF ? 0xffffffffu : 0xff000000u;
        assert(dpu_mix_sample(x, top, 0) == (inside ? expected : 0u));
    }
    release_after = waits + 1;
    assert(dpu_mix_handback() && !dpuMix.active);
    assert(flip.va[flip.shown][top * FLIP_ACE6_PITCH] == 0);
    assert(flip.va[flip.shown][top * FLIP_ACE6_PITCH + 106 * 4] == 255);
    puts("NV12 live/pending banks, early release, timeout, replay, capture and handback passed");
}
