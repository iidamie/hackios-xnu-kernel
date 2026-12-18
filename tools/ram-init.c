/* Static arm64e PID 1 probe. All code pointers are formed at runtime. */
#include "qemu-init/init.h"

static __attribute__((noinline)) long
process_id(void)
{
	return syscall6(SYS_getpid, 0, 0, 0, 0, 0, 0);
}

__attribute__((noreturn)) void
start(void)
{
	static const char started[] = "ram-init: entered /sbin/launchd\n";
	static const char passed[] = "ram-init: PID 1 returned from an authenticated call\n";
	static const char unexpected[] = "ram-init: expected PID 1\n";
	long console = syscall6(SYS_open, (long)"/dev/console", O_WRONLY, 0, 0, 0, 0);
	long (*volatile read_pid)(void) = process_id;

	if (console < 0) {
		console = 2;
	}
	syscall6(SYS_write, console, (long)started, sizeof(started) - 1, 0, 0, 0);
	if (read_pid() == 1) {
		syscall6(SYS_write, console, (long)passed, sizeof(passed) - 1, 0, 0, 0);
	} else {
		syscall6(SYS_write, console, (long)unexpected, sizeof(unexpected) - 1, 0, 0, 0);
	}
	for (;;) {
		syscall6(SYS_sigsuspend, 0, 0, 0, 0, 0, 0);
	}
}
