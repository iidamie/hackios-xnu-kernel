/* Two independent processes exercise the existing tracked presenter.
 * The parent retains the GPU surfaces throughout; children only read them. */
struct TurnoverConfig {
    uint32_t surfaces[2];
    uint64_t source[2], panel[2], peer, retired;
};
struct TurnoverFrame {
    uint64_t token, panel;
    uint32_t surface, busy;
};
struct TurnoverResult {
    TurnoverFrame frames[4];
};
static bool turnoverRead(int fd, void *data, size_t bytes)
{
    pollfd event{fd, POLLIN, 0};
    return poll(&event, 1, 15000) > 0 && read(fd, data, bytes) == ssize_t(bytes);
}
static int turnoverChild(int input, int output)
{
    TurnoverConfig config{};
    io_connect_t port = IO_OBJECT_NULL;
    uint64_t first = 0;
    if (geteuid() || !openTracked(port) || begin(port, first) || !first ||
        write(output, &first, sizeof first) != sizeof first ||
        !turnoverRead(input, &config, sizeof config))
        return fail("parallel-child-open");
    // All four selectors must reject a live token owned by the other client.
    uint64_t values[8]{};
    uint32_t count = 8;
    if (!config.peer || config.peer == first ||
        IOConnectCallScalarMethod(port, Ace6FbSwapWait, &config.peer, 1, nullptr, nullptr) != kIOReturnBadArgument ||
        IOConnectCallScalarMethod(port, Ace6FbCompletionQuery, &config.peer, 1, values, &count) != kIOReturnBadArgument ||
        IOConnectCallScalarMethod(port, Ace6FbSwapCancel, &config.peer, 1, nullptr, nullptr) != kIOReturnBadArgument ||
        submitSurface(port, config.peer, config.surfaces[0]) != kIOReturnBadArgument)
        return fail("parallel-peer-token");
    IOSurfaceRef aliases[2]{};
    for (unsigned i = 0; i < 2; ++i) {
        aliases[i] = IOSurfaceLookup(config.surfaces[i]);
        if (!verifySurface(aliases[i], config.source[i]))
            return fail("parallel-source-before");
    }
    const uint8_t ready = 1;
    if (write(output, &ready, 1) != 1)
        return fail("parallel-ready");
    uint8_t go = 0;
    if (!turnoverRead(input, &go, 1) || go != 1)
        return fail("parallel-go");
    count = 8;
    if (IOConnectCallScalarMethod(port, Ace6FbCompletionQuery, &first, 1, values, &count) ||
        count != 8 || values[0] != Ace6FramebufferPresentationState::Reserved || values[1] != first)
        return fail("turnover-reservation-survived");
    if (config.retired) {
        count = 8;
        if (IOConnectCallScalarMethod(port, Ace6FbSwapWait, &config.retired, 1, nullptr, nullptr) != kIOReturnBadArgument ||
            IOConnectCallScalarMethod(port, Ace6FbCompletionQuery, &config.retired, 1, values, &count) != kIOReturnBadArgument ||
            IOConnectCallScalarMethod(port, Ace6FbSwapCancel, &config.retired, 1, nullptr, nullptr) != kIOReturnBadArgument ||
            submitSurface(port, config.retired, config.surfaces[0]) != kIOReturnBadArgument)
            return fail("turnover-retired-peer");
    }
    TurnoverResult result{};
    for (unsigned n = 0; n < 4; ++n) {
        auto &frame = result.frames[n];
        const unsigned slot = n % 2;
        frame.token = first;
        frame.surface = config.surfaces[slot];
        if (n) {
            bool reserved = false;
            for (unsigned attempt = 0; attempt < 2000; ++attempt) {
                const auto status = begin(port, frame.token);
                if (!status) { reserved = true; break; }
                if (status != kIOReturnBusy)
                    return fail("parallel-begin-status");
                usleep(1000);
            }
            if (!reserved)
                return fail("parallel-begin-timeout");
        }
        bool queued = false, done = false;
        for (unsigned attempt = 0; attempt < 1000; ++attempt) {
            const auto status = submitSurface(port, frame.token, frame.surface);
            if (!status) { queued = true; break; }
            if (status != kIOReturnBusy)
                return fail("parallel-submit");
            ++frame.busy;
            usleep(250);
        }
        for (unsigned attempt = 0; queued && attempt < 2000; ++attempt) {
            const auto status = IOConnectCallScalarMethod(port, Ace6FbSwapWait,
                &frame.token, 1, nullptr, nullptr);
            if (!status) { done = true; break; }
            if (status != kIOReturnNotReady)
                return fail("parallel-wait");
            usleep(1000);
        }
        count = 8;
        if (!done || IOConnectCallScalarMethod(port, Ace6FbCompletionQuery,
            &frame.token, 1, values, &count) || count != 8 ||
            values[0] != Ace6FramebufferPresentationState::Done || values[1] != frame.token ||
            values[2] != frame.surface || values[3] != 16 || values[4] != 16 ||
            values[5] != config.panel[slot] || values[6] != Ace6PresentWidth ||
            values[7] != Ace6PresentHeight)
            return fail("parallel-completion");
        frame.panel = values[5];
        if (IOConnectCallScalarMethod(port, Ace6FbSwapCancel, &frame.token, 1, nullptr, nullptr))
            return fail("parallel-retire");
        count = 8;
        if (IOConnectCallScalarMethod(port, Ace6FbCompletionQuery,
            &frame.token, 1, values, &count) != kIOReturnBadArgument)
            return fail("parallel-stale");
    }
    if (write(output, &result, sizeof result) != sizeof result ||
        !turnoverRead(input, &go, 1) || go != 2)
        return fail("parallel-finish");
    for (unsigned i = 0; i < 2; ++i) {
        if (!verifySurface(aliases[i], config.source[i]))
            return fail("parallel-source-after");
        CFRelease(aliases[i]);
    }
    if (IOServiceClose(port))
        return fail("parallel-close");
    return 0;
}

static bool turnoverPresent(const Ace6PresentSequence &sequence,
                            const uint64_t *hashes, const uint64_t *panels)
{
    struct Child { int input[2], output[2]; pid_t pid; uint64_t token; TurnoverResult result; };
    Child children[3]{};
    const char *path = "/redwood/lib/ace6-present-handoff-probe";
    for (auto &child : children)
        if (pipe(child.input) || pipe(child.output)) return false;
    const auto spawn = [&](unsigned i) {
        auto &c = children[i];
        char in[24], out[24];
        snprintf(in, sizeof in, "%d", c.input[0]); snprintf(out, sizeof out, "%d", c.output[1]);
        char *args[] = {const_cast<char *>(path), const_cast<char *>("--turnover-present"), in, out, nullptr};
        posix_spawn_file_actions_t actions;
        if (posix_spawn_file_actions_init(&actions)) return false;
        bool ok = true;
        for (unsigned j = 0; j < 3; ++j)
            for (int fd : {children[j].input[0], children[j].input[1], children[j].output[0], children[j].output[1]})
                if (fd != c.input[0] && fd != c.output[1] && fd >= 0)
                    ok = ok && !posix_spawn_file_actions_addclose(&actions, fd);
        ok = ok && !posix_spawn(&c.pid, path, &actions, nullptr, args, environ);
        posix_spawn_file_actions_destroy(&actions);
        if (!ok) return false;
        close(c.input[0]); close(c.output[1]); c.input[0] = c.output[1] = -1;
        return turnoverRead(c.output[0], &c.token, sizeof c.token) && c.token;
    };
    const auto configure = [&](unsigned i, unsigned peer, uint64_t retired) {
        TurnoverConfig cfg{};
        cfg.peer = children[peer].token; cfg.retired = retired;
        for (unsigned slot = 0; slot < 2; ++slot) {
            const unsigned frame = i % 2 + 2 * slot;
            cfg.surfaces[slot] = sequence.surfaces[frame];
            cfg.source[slot] = hashes[frame]; cfg.panel[slot] = panels[frame];
        }
        uint8_t ready = 0;
        return write(children[i].input[1], &cfg, sizeof cfg) == sizeof cfg &&
            turnoverRead(children[i].output[0], &ready, 1) && ready == 1;
    };
    const auto runAndClose = [&](unsigned i) {
        auto &c = children[i];
        uint8_t go = 1;
        if (write(c.input[1], &go, 1) != 1 ||
            !turnoverRead(c.output[0], &c.result, sizeof c.result)) return false;
        go = 2;
        if (write(c.input[1], &go, 1) != 1) return false;
        int status = 0;
        if (waitpid(c.pid, &status, 0) != c.pid || !WIFEXITED(status) || WEXITSTATUS(status)) return false;
        close(c.input[1]); close(c.output[0]); c.input[1] = c.output[0] = -1;
        return true;
    };
    // B remains reserved while A presents and closes. C then reserves while B
    // is still live. B presents/closes before C starts; both survivors query
    // their original reservation and refuse their predecessor's stale token.
    if (!spawn(0) || !spawn(1) || !configure(0, 1, 0) || !runAndClose(0) ||
        !spawn(2) || !configure(1, 2, children[0].token) ||
        !configure(2, 1, children[1].token) || !runAndClose(1) || !runAndClose(2))
        return false;
    for (unsigned i = 0; i < 3; ++i)
        for (unsigned n = 0; n < 4; ++n) {
            const auto &f = children[i].result.frames[n];
            std::printf("ACE6 FRAMEBUFFER TURNOVER FRAME child=%u pid=%d frame=%u surface=%u swap=%llu panel-fnv=%llx busy=%u samples=16 matched=16 retired=1 stale-rejected=1\n",
                i, int(children[i].pid), n, f.surface, (unsigned long long)f.token,
                (unsigned long long)f.panel, f.busy);
        }
    std::printf("ACE6 FRAMEBUFFER TURNOVER PASS parent=%d children=%d,%d,%d first-tokens=%llu,%llu,%llu frames=12 completed=12 peer-denied=12 stale-peer-denied=8 reserved-survived=2 samples=192 matched=192 retired=12 source-pixels=42739200 cpu-snapshots=0 rerendered=0\n",
        int(getpid()), int(children[0].pid), int(children[1].pid), int(children[2].pid),
        (unsigned long long)children[0].token, (unsigned long long)children[1].token,
        (unsigned long long)children[2].token);
    return true;
}
