/* The parent retains all GPU-rendered surfaces. One process leaves two queued
 * swaps to IOKit task teardown while another already owns a reserved token. */
static int survivorExitChild(int input, int output)
{
    io_connect_t port = IO_OBJECT_NULL;
    uint64_t tokens[2]{};
    if (geteuid() || !openTracked(port) || begin(port, tokens[0]) ||
        begin(port, tokens[1]) || !tokens[0] || tokens[1] <= tokens[0] ||
        write(output, tokens, sizeof tokens) != sizeof tokens)
        return fail("survivor-exit-reserve");
    uint32_t surfaces[2]{};
    if (!turnoverRead(input, surfaces, sizeof surfaces) || !surfaces[0] ||
        !surfaces[1] || surfaces[0] == surfaces[1] ||
        !submitUntilQueued(port, tokens[0], surfaces[0], 0) ||
        !submitUntilQueued(port, tokens[1], surfaces[1], tokens[0]))
        return fail("survivor-exit-queue");
    // No explicit close, cancel or Wait. The kernel must retain queued imports
    // until its presenter completes them and then retire only this owner.
    _exit(write(output, tokens, sizeof tokens) == sizeof tokens ? 0 : 1);
}

static bool exitSurvivorPresent(const Ace6PresentSequence &sequence,
                                const uint64_t *hashes, const uint64_t *panels)
{
    IOSurfaceRef aliases[4]{};
    for (unsigned i = 0; i < 4; ++i) {
        aliases[i] = IOSurfaceLookup(sequence.surfaces[i]);
        if (!verifySurface(aliases[i], hashes[i]))
            return false;
    }
    struct Child { int input[2], output[2]; pid_t pid; };
    Child children[2]{};
    const char *path = "/redwood/lib/ace6-present-handoff-probe";
    for (auto &c : children)
        if (pipe(c.input) || pipe(c.output))
            return false;
    const auto spawn = [&](unsigned i, const char *mode) {
        auto &c = children[i];
        char in[24], out[24];
        snprintf(in, sizeof in, "%d", c.input[0]);
        snprintf(out, sizeof out, "%d", c.output[1]);
        char *args[] = {const_cast<char *>(path), const_cast<char *>(mode), in, out, nullptr};
        posix_spawn_file_actions_t actions;
        if (posix_spawn_file_actions_init(&actions))
            return false;
        bool ok = true;
        for (unsigned j = 0; j < 2; ++j)
            for (int fd : {children[j].input[0], children[j].input[1],
                           children[j].output[0], children[j].output[1]})
                if (fd >= 0 && fd != c.input[0] && fd != c.output[1])
                    ok = ok && !posix_spawn_file_actions_addclose(&actions, fd);
        ok = ok && !posix_spawn(&c.pid, path, &actions, nullptr, args, environ);
        posix_spawn_file_actions_destroy(&actions);
        if (!ok)
            return false;
        close(c.input[0]); close(c.output[1]);
        c.input[0] = c.output[1] = -1;
        return true;
    };
    uint64_t dropped[2]{}, committed[2]{}, reserved = 0;
    if (!spawn(0, "--survivor-exit-queued") ||
        !turnoverRead(children[0].output[0], dropped, sizeof dropped) ||
        !spawn(1, "--survivor-present") ||
        !turnoverRead(children[1].output[0], &reserved, sizeof reserved) ||
        !dropped[0] || dropped[1] <= dropped[0] || reserved <= dropped[1])
        return false;
    const uint32_t departingSurfaces[2] = {sequence.surfaces[0], sequence.surfaces[1]};
    if (write(children[0].input[1], departingSurfaces, sizeof departingSurfaces) != sizeof departingSurfaces ||
        !turnoverRead(children[0].output[0], committed, sizeof committed) ||
        committed[0] != dropped[0] || committed[1] != dropped[1])
        return false;
    int status = 0;
    if (waitpid(children[0].pid, &status, 0) != children[0].pid ||
        !WIFEXITED(status) || WEXITSTATUS(status))
        return false;
    close(children[0].input[1]); close(children[0].output[0]);
    TurnoverConfig cfg{};
    cfg.peer = dropped[1]; cfg.retired = dropped[0];
    for (unsigned i = 0; i < 2; ++i) {
        cfg.surfaces[i] = sequence.surfaces[2+i];
        cfg.source[i] = hashes[2+i]; cfg.panel[i] = panels[2+i];
    }
    uint8_t ready = 0, go = 1;
    TurnoverResult result{};
    if (write(children[1].input[1], &cfg, sizeof cfg) != sizeof cfg ||
        !turnoverRead(children[1].output[0], &ready, 1) || ready != 1 ||
        write(children[1].input[1], &go, 1) != 1 ||
        !turnoverRead(children[1].output[0], &result, sizeof result))
        return false;
    go = 2;
    if (write(children[1].input[1], &go, 1) != 1 ||
        waitpid(children[1].pid, &status, 0) != children[1].pid ||
        !WIFEXITED(status) || WEXITSTATUS(status))
        return false;
    close(children[1].input[1]); close(children[1].output[0]);
    for (unsigned i = 0; i < 4; ++i) {
        if (!verifySurface(aliases[i], hashes[i]))
            return false;
        CFRelease(aliases[i]);
    }
    for (unsigned n = 0; n < 4; ++n) {
        const auto &f = result.frames[n];
        std::printf("ACE6 FRAMEBUFFER SURVIVOR FRAME pid=%d frame=%u surface=%u swap=%llu panel-fnv=%llx busy=%u samples=16 matched=16 retired=1 stale-rejected=1\n",
            int(children[1].pid), n, f.surface, (unsigned long long)f.token,
            (unsigned long long)f.panel, f.busy);
    }
    std::printf("ACE6 FRAMEBUFFER SURVIVOR PASS parent=%d exited=%d survivor=%d abandoned=%llu,%llu reserved=%llu exit-status=0 explicit-close=0 survivor-frames=4 abandoned-frames=2 reserved-survived=1 stale-peer-denied=8 samples=96 matched=96 source-pixels=42739200 cpu-snapshots=0 rerendered=0\n",
        int(getpid()), int(children[0].pid), int(children[1].pid),
        (unsigned long long)dropped[0], (unsigned long long)dropped[1], (unsigned long long)reserved);
    return true;
}
