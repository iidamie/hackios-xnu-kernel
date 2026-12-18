/* SPDX-License-Identifier: MIT
 * Minimal persistent PID1 for an APFS RAM root. Project libmini only.
 * This is not Apple's launchd and does not start a graphical userland.
 */
#include <mini.h>

static int root_file(void)
{
    static const char expected[] = "ACE6 minimal APFS RAM root v1\n";
    char value[sizeof(expected)] = {0};
    int fd = open("/etc/ace6-boot-id", O_RDONLY, 0);
    if (fd < 0) return 0;
    ssize_t n = read(fd, value, sizeof(value));
    close(fd);
    return n == (ssize_t)(sizeof(expected) - 1) && memcmp(value, expected, sizeof(expected) - 1) == 0;
}

static int child_exec(void)
{
    pid_t pid = fork();
    if (pid < 0) return 0;
    if (!pid) {
        char *args[] = {"/bin/child", "one", "two", NULL};
        char *env[] = {"PATH=/bin:/sbin", "ACE6_RAM_ROOT=1", NULL};
        execve(args[0], args, env);
        _exit(127);
    }
    int status = 0;
    pid_t reaped;
    do { reaped = wait4(pid, &status, 0, NULL); } while (reaped < 0 && errno == 4);
    printf("ACE6 INIT child_pid=%d reaped=%d status=%x\n", pid, reaped, status);
    return reaped == pid && WIFEXITED(status) && WEXITSTATUS(status) == 42;
}

int main(int argc, char **argv, char **envp)
{
    (void)argc; (void)argv; (void)envp;
    if (getpid() != 1) return 2;
    int console = open("/dev/console", O_RDWR, 0);
    int console_ok = console >= 0;
    if (console_ok) {
        for (int fd = 0; fd < 3; fd++) if (dup2(console, fd) < 0) console_ok = 0;
        if (console > 2) close(console);
    }
    printf("\n=== ACE6 MINIMAL RAM ROOT INIT V1 ===\n");
    int root_ok = root_file();
    int identity_ok = getuid() == 0;
    int child_ok = console_ok && root_ok && identity_ok && child_exec();
    printf("ACE6 INIT console=%d root_file=%d uid0=%d child_exec=%d\n",
        console_ok, root_ok, identity_ok, child_ok);
    int ready = console_ok && root_ok && identity_ok && child_ok;
    printf(ready ? "ACE6 MINIMAL INIT ACTIVE; root file and child exec verified.\n" :
        "ACE6 MINIMAL INIT BLOCKED; inspect root, console or process errors.\n");
    unsigned heartbeat = 0;
    for (;;) {
        if (usleep(5000000) != 0) {
            if (errno == 4) continue;
            printf("ACE6 INIT sleep error=%d; runtime is UNQUALIFIED.\n", errno);
            ready = 0;
        }
        struct timeval now = {0};
        int clock_ok = gettimeofday(&now, NULL) == 0;
        printf("ACE6 INIT heartbeat=%u active=%d clock_ok=%d seconds=%ld us=%d\n",
            ++heartbeat, ready, clock_ok, now.tv_sec, now.tv_usec);
        /* Reap adopted orphans without blocking the heartbeat (WNOHANG=1). */
        while (wait4(-1, NULL, 1, NULL) > 0) {}
    }
}
