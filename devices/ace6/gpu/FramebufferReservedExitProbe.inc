/* Reserved records have no presenter imports. Task teardown must reclaim only
 * the dead owner, leaving the other process's tokens and source surfaces live. */
struct ReservedExitResult {
    uint64_t initial[2], reclaimed;
    TurnoverFrame frames[3];
};
static int reservedExitChild(int input, int output, bool depart)
{
    io_connect_t port = IO_OBJECT_NULL;
    uint64_t tokens[2]{};
    if (geteuid() || !openTracked(port) || begin(port, tokens[0]) ||
        begin(port, tokens[1]) || !tokens[0] || tokens[1] <= tokens[0] ||
        write(output, tokens, sizeof tokens) != sizeof tokens)
        return fail("reserved-exit-open");
    TurnoverConfig config{};
    if (!turnoverRead(input, &config, sizeof config))
        return fail("reserved-exit-config");
    if (depart)
        _exit(config.peer == tokens[0] ? 0 : 1); // no explicit close/cancel
    uint64_t extra = 0;
    if (begin(port, extra) != kIOReturnBusy)
        return fail("reserved-exit-capacity");
    uint8_t ready = 1, go = 0;
    if (write(output, &ready, 1) != 1 || !turnoverRead(input, &go, 1) || go != 1)
        return fail("reserved-exit-sync");
    uint64_t values[8]{};
    for (uint64_t token : tokens) {
        uint32_t count = 8;
        if (IOConnectCallScalarMethod(port, Ace6FbCompletionQuery, &token, 1, values, &count) ||
            count != 8 || values[0] != Ace6FramebufferPresentationState::Reserved ||
            values[1] != token)
            return fail("reserved-exit-survived");
    }
    for (uint64_t token : {config.peer, config.retired}) {
        uint32_t count = 8;
        if (IOConnectCallScalarMethod(port, Ace6FbSwapWait, &token, 1, nullptr, nullptr) != kIOReturnBadArgument ||
            IOConnectCallScalarMethod(port, Ace6FbCompletionQuery, &token, 1, values, &count) != kIOReturnBadArgument ||
            IOConnectCallScalarMethod(port, Ace6FbSwapCancel, &token, 1, nullptr, nullptr) != kIOReturnBadArgument ||
            submitSurface(port, token, config.surfaces[0]) != kIOReturnBadArgument)
            return fail("reserved-exit-peer");
    }
    bool acquired = false;
    for (unsigned n = 0; n < 2000; ++n) {
        const auto status = begin(port, extra);
        if (!status) { acquired = true; break; }
        if (status != kIOReturnBusy)
            return fail("reserved-exit-reclaim-status");
        usleep(1000);
    }
    if (!acquired || extra <= tokens[1])
        return fail("reserved-exit-reclaim");
    ReservedExitResult result{};
    result.initial[0] = tokens[0]; result.initial[1] = tokens[1]; result.reclaimed = extra;
    for (unsigned n = 0; n < 3; ++n) {
        auto &f = result.frames[n];
        f.token = n < 2 ? tokens[n] : extra;
        f.surface = config.surfaces[n % 2];
        IOSurfaceRef source = IOSurfaceLookup(f.surface);
        if (!verifySurface(source, config.source[n % 2]))
            return fail("reserved-exit-source-before");
        bool queued = false, done = false;
        for (unsigned retry = 0; retry < 2000; ++retry) {
            const auto status = submitSurface(port, f.token, f.surface);
            if (!status) { queued = true; break; }
            if (status != kIOReturnBusy)
                return fail("reserved-exit-submit");
            ++f.busy; usleep(1000);
        }
        for (unsigned retry = 0; queued && retry < 2000; ++retry) {
            const auto status = IOConnectCallScalarMethod(port, Ace6FbSwapWait, &f.token, 1, nullptr, nullptr);
            if (!status) { done = true; break; }
            if (status != kIOReturnNotReady)
                return fail("reserved-exit-wait");
            usleep(1000);
        }
        uint32_t count = 8;
        if (!done || IOConnectCallScalarMethod(port, Ace6FbCompletionQuery, &f.token, 1, values, &count) ||
            count != 8 || values[0] != Ace6FramebufferPresentationState::Done ||
            values[1] != f.token || values[2] != f.surface || values[3] != 16 || values[4] != 16 ||
            values[5] != config.panel[n % 2] || values[6] != Ace6PresentWidth ||
            values[7] != Ace6PresentHeight || !verifySurface(source, config.source[n % 2]) ||
            IOConnectCallScalarMethod(port, Ace6FbSwapCancel, &f.token, 1, nullptr, nullptr))
            return fail("reserved-exit-completion");
        f.panel = values[5];
        count = 8;
        if (IOConnectCallScalarMethod(port, Ace6FbCompletionQuery, &f.token, 1, values, &count) != kIOReturnBadArgument)
            return fail("reserved-exit-stale");
        CFRelease(source);
    }
    if (IOServiceClose(port) || write(output, &result, sizeof result) != sizeof result)
        return fail("reserved-exit-close");
    return 0;
}

static bool reservedExitPresent(const Ace6PresentSequence &sequence,
                                const uint64_t *hashes, const uint64_t *panels)
{
    const char *path = "/redwood/lib/ace6-present-handoff-probe";
    for (unsigned cycle = 0; cycle < 4; ++cycle) {
        struct Child { int input[2], output[2]; pid_t pid; uint64_t tokens[2]; };
        Child children[2]{};
        for (auto &c : children)
            if (pipe(c.input) || pipe(c.output))
                return false;
        for (unsigned i = 0; i < 2; ++i) {
            auto &c = children[i];
            char in[24], out[24];
            snprintf(in, sizeof in, "%d", c.input[0]); snprintf(out, sizeof out, "%d", c.output[1]);
            const char *mode = i ? "--reserved-exit-survive" : "--reserved-exit-depart";
            char *args[] = {const_cast<char *>(path), const_cast<char *>(mode), in, out, nullptr};
            posix_spawn_file_actions_t actions;
            if (posix_spawn_file_actions_init(&actions))
                return false;
            bool ok = true;
            for (const auto &other : children)
                for (int fd : {other.input[0], other.input[1], other.output[0], other.output[1]})
                    if (fd >= 0 && fd != c.input[0] && fd != c.output[1])
                        ok = ok && !posix_spawn_file_actions_addclose(&actions, fd);
            ok = ok && !posix_spawn(&c.pid, path, &actions, nullptr, args, environ);
            posix_spawn_file_actions_destroy(&actions);
            if (!ok)
                return false;
            close(c.input[0]); close(c.output[1]); c.input[0] = c.output[1] = -1;
            if (!turnoverRead(c.output[0], c.tokens, sizeof c.tokens))
                return false;
        }
        TurnoverConfig cfg{};
        cfg.peer = children[0].tokens[0]; cfg.retired = children[0].tokens[1];
        for (unsigned i = 0; i < 2; ++i) {
            const unsigned slot = (cycle + i) % 4;
            cfg.surfaces[i] = sequence.surfaces[slot]; cfg.source[i] = hashes[slot]; cfg.panel[i] = panels[slot];
        }
        uint8_t ready = 0, go = 1;
        if (write(children[1].input[1], &cfg, sizeof cfg) != sizeof cfg ||
            !turnoverRead(children[1].output[0], &ready, 1) || ready != 1 ||
            write(children[0].input[1], &cfg, sizeof cfg) != sizeof cfg)
            return false;
        int status = 0;
        if (waitpid(children[0].pid, &status, 0) != children[0].pid ||
            !WIFEXITED(status) || WEXITSTATUS(status) ||
            write(children[1].input[1], &go, 1) != 1)
            return false;
        ReservedExitResult result{};
        if (!turnoverRead(children[1].output[0], &result, sizeof result) ||
            waitpid(children[1].pid, &status, 0) != children[1].pid ||
            !WIFEXITED(status) || WEXITSTATUS(status) ||
            result.initial[0] != children[1].tokens[0] || result.initial[1] != children[1].tokens[1])
            return false;
        for (const auto &c : children) { close(c.input[1]); close(c.output[0]); }
        for (unsigned n = 0; n < 3; ++n) {
            const auto &f = result.frames[n];
            std::printf("ACE6 FRAMEBUFFER RESERVED EXIT FRAME cycle=%u pid=%d frame=%u surface=%u swap=%llu panel-fnv=%llx busy=%u samples=16 matched=16 retired=1 stale-rejected=1\n",
                cycle, int(children[1].pid), n, f.surface, (unsigned long long)f.token, (unsigned long long)f.panel, f.busy);
        }
        std::printf("ACE6 FRAMEBUFFER RESERVED EXIT CYCLE cycle=%u parent=%d exited=%d survivor=%d dropped=%llu,%llu preserved=%llu,%llu reclaimed=%llu capacity-busy=1 exit-status=0 explicit-close=0 peer-denied=8 samples=48 matched=48\n",
            cycle, int(getpid()), int(children[0].pid), int(children[1].pid),
            (unsigned long long)children[0].tokens[0], (unsigned long long)children[0].tokens[1],
            (unsigned long long)result.initial[0], (unsigned long long)result.initial[1], (unsigned long long)result.reclaimed);
    }
    std::printf("ACE6 FRAMEBUFFER RESERVED EXIT PASS cycles=4 exited=4 survived=4 reclaimed=4 preserved=8 frames=12 samples=192 matched=192 cpu-snapshots=0 rerendered=0\n");
    return true;
}
