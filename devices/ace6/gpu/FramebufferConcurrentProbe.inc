/* Two independent processes exercise the existing tracked presenter.
 * The parent retains the GPU surfaces throughout; children only read them. */
struct ConcurrentConfig {
    uint32_t surfaces[2];
    uint64_t source[2], panel[2], peer;
};
struct ConcurrentFrame {
    uint64_t token, panel;
    uint32_t surface, busy;
};
struct ConcurrentResult {
    ConcurrentFrame frames[16];
};
static bool pipeRead(int fd, void *data, size_t bytes)
{
    pollfd event{fd, POLLIN, 0};
    return poll(&event, 1, 15000) > 0 && read(fd, data, bytes) == ssize_t(bytes);
}
static int concurrentChild(int input, int output)
{
    ConcurrentConfig config{};
    io_connect_t port = IO_OBJECT_NULL;
    uint64_t first = 0;
    if (geteuid() || !openTracked(port) || begin(port, first) || !first ||
        write(output, &first, sizeof first) != sizeof first ||
        !pipeRead(input, &config, sizeof config))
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
    if (!pipeRead(input, &go, 1) || go != 1)
        return fail("parallel-go");
    ConcurrentResult result{};
    for (unsigned n = 0; n < 16; ++n) {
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
        !pipeRead(input, &go, 1) || go != 2)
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
static bool concurrentPresent(const Ace6PresentSequence &sequence,
                              const uint64_t *hashes, const uint64_t *panels)
{
    struct Child { int input[2], output[2]; pid_t pid; uint64_t token; ConcurrentResult result; };
    Child children[2]{};
    const char *path = "/redwood/lib/ace6-present-handoff-probe";
    // Create every pipe before spawning, then explicitly close unrelated ends.
    for (auto &child : children)
        if (pipe(child.input) || pipe(child.output))
            return false;
    for (unsigned i = 0; i < 2; ++i) {
        auto &child = children[i];
        char input[24], output[24];
        snprintf(input, sizeof input, "%d", child.input[0]);
        snprintf(output, sizeof output, "%d", child.output[1]);
        char *arguments[] = {const_cast<char *>(path), const_cast<char *>("--concurrent-present"), input, output, nullptr};
        posix_spawn_file_actions_t actions;
        if (posix_spawn_file_actions_init(&actions))
            return false;
        bool ok = true;
        for (unsigned j = 0; j < 2; ++j)
            for (int fd : {children[j].input[0], children[j].input[1], children[j].output[0], children[j].output[1]})
                if (fd != child.input[0] && fd != child.output[1])
                    ok = ok && !posix_spawn_file_actions_addclose(&actions, fd);
        ok = ok && !posix_spawn(&child.pid, path, &actions, nullptr, arguments, environ);
        posix_spawn_file_actions_destroy(&actions);
        if (!ok)
            return false;
    }
    for (auto &child : children) {
        close(child.input[0]); close(child.output[1]);
        if (!pipeRead(child.output[0], &child.token, sizeof child.token))
            return false;
    }
    if (!children[0].token || !children[1].token || children[0].token == children[1].token)
        return false;
    for (unsigned i = 0; i < 2; ++i) {
        ConcurrentConfig config{};
        config.peer = children[1-i].token;
        for (unsigned slot = 0; slot < 2; ++slot) {
            const unsigned frame = i + 2 * slot;
            config.surfaces[slot] = sequence.surfaces[frame];
            config.source[slot] = hashes[frame];
            config.panel[slot] = panels[frame];
        }
        if (write(children[i].input[1], &config, sizeof config) != sizeof config)
            return false;
    }
    for (auto &child : children) {
        uint8_t ready = 0;
        if (!pipeRead(child.output[0], &ready, 1) || ready != 1)
            return false;
    }
    for (auto &child : children) {
        const uint8_t go = 1;
        if (write(child.input[1], &go, 1) != 1)
            return false;
    }
    for (auto &child : children)
        if (!pipeRead(child.output[0], &child.result, sizeof child.result))
            return false;
    for (auto &child : children) {
        const uint8_t stop = 2;
        if (write(child.input[1], &stop, 1) != 1)
            return false;
    }
    for (unsigned i = 0; i < 2; ++i) {
        auto &child = children[i];
        int status = 0;
        if (waitpid(child.pid, &status, 0) != child.pid || !WIFEXITED(status) || WEXITSTATUS(status))
            return false;
        close(child.input[1]); close(child.output[0]);
        for (unsigned n = 0; n < 16; ++n) {
            const auto &f = child.result.frames[n];
            std::printf("ACE6 FRAMEBUFFER CONCURRENT FRAME child=%u pid=%d frame=%u surface=%u swap=%llu panel-fnv=%llx busy=%u samples=16 matched=16 retired=1 stale-rejected=1\n",
                i, int(child.pid), n, f.surface, (unsigned long long)f.token,
                (unsigned long long)f.panel, f.busy);
        }
    }
    std::printf("ACE6 FRAMEBUFFER CONCURRENT PASS parent=%d children=%d,%d first-tokens=%llu,%llu connections=2 frames=32 completed=32 peer-denied=8 samples=512 matched=512 retired=32 stale-rejected=32 source-pixels=28492800 cpu-snapshots=0 rerendered=0\n",
        int(getpid()), int(children[0].pid), int(children[1].pid),
        (unsigned long long)children[0].token, (unsigned long long)children[1].token);
    return true;
}
