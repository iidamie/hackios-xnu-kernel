#include "FramebufferPresentSequence.h"
#include "FramebufferClientWire.h"
#include "FramebufferPresentationState.h"
#include <IOKit/IOKitLib.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

static int fail(const char *stage)
{
    std::printf("ACE6 FRAMEBUFFER SEQUENCE FAILED stage=%s errno=%d\n", stage, errno);
    return 1;
}

static bool verifySurface(IOSurfaceRef surface, uint64_t expected)
{
    if (!surface || IOSurfaceGetWidth(surface) != Ace6PresentWidth ||
        IOSurfaceGetHeight(surface) != Ace6PresentHeight ||
        IOSurfaceGetBytesPerRow(surface) != Ace6PresentWidth * sizeof(uint32_t) ||
        IOSurfaceGetAllocSize(surface) != Ace6PresentAllocation ||
        IOSurfaceLock(surface, kIOSurfaceLockReadOnly, nullptr))
        return false;
    const auto *pixels = static_cast<const volatile uint32_t *>(IOSurfaceGetBaseAddress(surface));
    uint64_t hash = 0xcbf29ce484222325ULL;
    if (pixels) {
        for (size_t word = 0; word < Ace6PresentWords; ++word) {
            const uint32_t value = pixels[word];
            for (unsigned channel = 0; channel < 4; ++channel)
                hash = (hash ^ ((value >> (channel * 8)) & 255)) * 0x100000001b3ULL;
        }
    }
    bool valid = pixels && hash == expected;
    for (size_t word = Ace6PresentWords; valid && word < Ace6PresentAllocation / 4; ++word)
        valid = pixels[word] == 0x5a5a5a5a;
    return !IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, nullptr) && valid;
}

static bool readSequence(int fd, Ace6PresentSequence *sequence, size_t *received)
{
    auto *bytes = reinterpret_cast<uint8_t *>(sequence);
    *received = 0;
    while (*received < sizeof *sequence) {
        const ssize_t count = read(fd, bytes + *received, sizeof *sequence - *received);
        if (count > 0) {
            *received += size_t(count);
            continue;
        }
        if (count < 0 && errno == EINTR)
            continue;
        return false;
    }
    return true;
}

int main()
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (geteuid())
        return fail("root");
    int data[2], ack[2];
    if (pipe(data) || pipe(ack))
        return fail("pipe");
    char dataFD[32], ackFD[32];
    snprintf(dataFD, sizeof dataFD, "%d", data[1]);
    snprintf(ackFD, sizeof ackFD, "%d", ack[0]);
    if (setenv("ACE6_PRESENT_DATA_FD", dataFD, 1) || setenv("ACE6_PRESENT_ACK_FD", ackFD, 1))
        return fail("env");
    char path[] = "/redwood/lib/ace6-leased-process-probe";
    char *args[] = {path, nullptr};
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions))
        return fail("actions");
    pid_t child = 0;
    const bool spawned = !posix_spawn_file_actions_addclose(&actions, data[0]) &&
        !posix_spawn_file_actions_addclose(&actions, ack[1]) &&
        !posix_spawn(&child, path, &actions, nullptr, args, environ);
    posix_spawn_file_actions_destroy(&actions);
    close(data[1]);
    close(ack[0]);
    unsetenv("ACE6_PRESENT_DATA_FD");
    unsetenv("ACE6_PRESENT_ACK_FD");
    if (!spawned)
        return fail("spawn");
    pollfd ready{data[0], POLLIN, 0};
    if (poll(&ready, 1, 90000) <= 0)
        return fail("surface-timeout");
    Ace6PresentSequence sequence;
    size_t received = 0;
    if (!readSequence(data[0], &sequence, &received)) {
        int status = 0;
        const pid_t waited = waitpid(child, &status, 0);
        if (waited == child && WIFEXITED(status))
            std::printf("ACE6 FRAMEBUFFER SEQUENCE CHILD FAILED bytes=%zu expected=%zu exit=%d\n",
                received, sizeof sequence, WEXITSTATUS(status));
        else if (waited == child && WIFSIGNALED(status))
            std::printf("ACE6 FRAMEBUFFER SEQUENCE CHILD FAILED bytes=%zu expected=%zu signal=%d\n",
                received, sizeof sequence, WTERMSIG(status));
        else
            std::printf("ACE6 FRAMEBUFFER SEQUENCE CHILD FAILED bytes=%zu expected=%zu wait-status=%d errno=%d\n",
                received, sizeof sequence, int(waited), errno);
        return fail("surface-ids");
    }
    close(data[0]);

    constexpr uint64_t hashes[] = {0x7b6d05bdd618dde5ULL, 0x83d3a96c7abfe665ULL,
        0x9699d4925c736b25ULL, 0x799acb9141657ba5ULL};
    IOSurfaceRef surfaces[Ace6PresentFrames]{};
    for (unsigned frame = 0; frame < Ace6PresentFrames; ++frame) {
        const uint32_t sid = sequence.surfaces[frame];
        if (!sid)
            return fail("zero-surface");
        for (unsigned previous = 0; previous < frame; ++previous)
            if (sequence.surfaces[previous] == sid)
                return fail("reused-surface");
        surfaces[frame] = IOSurfaceLookup(sid);
        if (!verifySurface(surfaces[frame], hashes[frame]))
            return fail("retained-content");
    }

    io_service_t service = IOServiceGetMatchingService(MACH_PORT_NULL, IOServiceMatching("IOMobileFramebuffer"));
    if (!service)
        return fail("service");
    io_connect_t port = IO_OBJECT_NULL;
    const auto opened = IOServiceOpen(service, mach_task_self(), Ace6FbTrackedOpenType, &port);
    IOObjectRelease(service);
    if (opened || !port)
        return fail("open");

    uint64_t previousSwap = 0;
    for (unsigned frame = 0; frame < Ace6PresentFrames; ++frame) {
        const uint32_t sid = sequence.surfaces[frame];
        uint64_t swap = 0;
        uint32_t count = 1;
        if (IOConnectCallScalarMethod(port, Ace6FbSwapBegin, nullptr, 0, &swap, &count) ||
            count != 1 || swap <= previousSwap)
            return fail("begin");
        if (IOConnectCallScalarMethod(port, Ace6FbSwapWait, &swap, 1, nullptr, nullptr) != kIOReturnNotReady)
            return fail("premature-wait");
        if (frame && IOConnectCallScalarMethod(port, Ace6FbSwapWait, &previousSwap, 1, nullptr, nullptr) != kIOReturnBadArgument)
            return fail("stale-wait");
        Ace6FramebufferSwap wire{};
        if (!Ace6FramebufferBuildSwap(&wire, swap, sid, Ace6PresentWidth, Ace6PresentHeight, 1125, 2436))
            return fail("wire");
        const auto submit = [&] {
            return IOConnectCallStructMethod(port, Ace6FbSwapEnd, wire.bytes, sizeof wire, nullptr, nullptr);
        };
        unsigned busy = 0;
        if (!frame) {
            if (submit() != kIOReturnBusy)
                return fail("lease-exclusion");
            ++busy;
            const uint8_t accepted = 1;
            if (write(ack[1], &accepted, 1) != 1)
                return fail("ack");
            close(ack[1]);
            int status = 0;
            if (waitpid(child, &status, 0) != child || !WIFEXITED(status) || WEXITSTATUS(status))
                return fail("child-exit");
        }
        bool submitted = false;
        for (unsigned attempt = 0; attempt < 1000; ++attempt) {
            const auto result = submit();
            if (!result) {
                submitted = true;
                break;
            }
            if (result != kIOReturnBusy)
                return fail("submit");
            ++busy;
            usleep(10000);
        }
        if (!submitted)
            return fail("submit-timeout");
        if (submit() != kIOReturnBadArgument)
            return fail("duplicate");
        bool completed = false;
        for (unsigned attempt = 0; attempt < 1000; ++attempt) {
            const auto result = IOConnectCallScalarMethod(port, Ace6FbSwapWait, &swap, 1, nullptr, nullptr);
            if (!result) {
                completed = true;
                break;
            }
            if (result != kIOReturnNotReady)
                return fail("wait");
            usleep(10000);
        }
        if (!completed)
            return fail("completion-timeout");
        uint64_t result[8]{};
        count = 8;
        if (IOConnectCallScalarMethod(port, Ace6FbCompletionQuery, &swap, 1, result, &count) ||
            count != 8 || result[0] != Ace6FramebufferPresentationState::Done || result[1] != swap ||
            result[2] != sid || result[3] != 16 || result[4] != 16 || !result[5] ||
            result[6] != Ace6PresentWidth || result[7] != Ace6PresentHeight)
            return fail("completion-proof");
        const uint64_t wrong = swap + 1;
        count = 8;
        if (IOConnectCallScalarMethod(port, Ace6FbCompletionQuery, &wrong, 1, result, &count) != kIOReturnBadArgument)
            return fail("foreign-token");
        std::printf("ACE6 FRAMEBUFFER SEQUENCE FRAME frame=%u surface=%u swap=%llu source-fnv=%llx panel-fnv=%llx busy=%u samples=16 matched=16 stale-rejected=%u\n",
            frame, sid, (unsigned long long)swap, (unsigned long long)hashes[frame],
            (unsigned long long)result[5], busy, frame ? 1u : 0u);
        previousSwap = swap;
        usleep(750000);
    }
    if (IOServiceClose(port))
        return fail("close");
    for (IOSurfaceRef surface : surfaces)
        CFRelease(surface);
    std::printf("ACE6 FRAMEBUFFER SEQUENCE PASS child=%d submitted=4 completed=4 source-pixels=%zu samples=64 matched=64 retained-gpu-surface=1 cpu-snapshots=3 cpu-presenter=1\n",
        int(child), Ace6PresentWords * Ace6PresentFrames);
    return 0;
}
