/* The PLQ110 RAM board owns input, power and USB. Only the A830 is handed to K90. */
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <machine/atomic.h>
#include <pexpert/pexpert.h>
#include <sys/param.h>
#include <sys/sysctl.h>
#include <sys/kauth.h>
#include <sys/systm.h>
#include <sys/ace6_log.h>
#include <sys/ace6_input.h>
#include <dev/adreno8/adreno8_private.h>
#include "board.h"
#include "log.h"

extern uint64_t hakios_touch_last;
extern void hakios_tl(const char *format, ...) __printflike(1, 2);
extern void adreno8_init(void);
extern void adreno8_return_quiesce(void);
extern bool adreno8_reset_required, adreno8_init_done;
extern bool adreno8_memory_retained(void);
extern kern_return_t thread_terminate(thread_t);
extern bool ace6_gpu_accepting(void);
extern void hakios_memory_line(char *, size_t);
extern void loader_screen_shown(uint64_t);
extern void loader_screen_shown_frame(uint64_t, uint32_t, uint32_t, uint32_t);
void hakios_ace6_gpu_inputs_init(void);
void direct_gpu_stop(void);
void hakios_adreno_stop(void);
uint32_t hakios_adreno_core_mhz(void);
extern void direct_cpu_init(void);
extern bool direct_cpu_quiet(void);
extern void direct_ramlog_init(void);
extern void ace6_ufs_sample(void);
#ifdef ACE6_FULL_PERFORMANCE
extern void ace6_battery_display_power(bool on);
extern void ace6_psci_idle_sample(void);
extern void ace6_s3910_display_power(bool on);
#endif
bool direct_gpu_quiesce(void);
bool hakios_ace6_gpu_probe_prepare_return(void);
void ace6_touch_display_power(bool on);
void loader_set_scanout_pa(uint64_t pa);
void loader_set_scanout_mode(uint64_t pa, uint32_t w, uint32_t h, uint32_t stride, uint32_t format);

uint32_t ace6_frames_shown;
/* The five-second records exceed hakios_tl's 192-byte line. Use common's
 * larger board logger, with no console writes while the GPU lock is held. */
void direct_stats(const char *format, ...) __printflike(1, 2);
void direct_stats(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    hakios_vsay(false, format, args);
    va_end(args);
}

SYSCTL_NODE(_kern, OID_AUTO, annibale, CTLFLAG_RW | CTLFLAG_LOCKED, 0, "Direct Metal");
SYSCTL_UINT(_kern_annibale, OID_AUTO, frames, CTLFLAG_RD | CTLFLAG_LOCKED,
    &ace6_frames_shown, 0, "Displayed swaps, including software");

extern int loader_log_read(struct ace6_log_chunk *chunk, uint64_t cursor);

/* A cursor in the MIB allows independent root readers without writable state. */
static int
ace6_log_sysctl(__unused struct sysctl_oid *oidp, void *arg1, int arg2, struct sysctl_req *req)
{
    if (suser(kauth_cred_get(), NULL) != 0) return EPERM;
    if (req->newptr != USER_ADDR_NULL) return EPERM;
    if (arg2 != 3) return EINVAL;
    const uint32_t *name = arg1;
    if (name[0] != ACE6_LOG_VERSION) return EINVAL;
    uint64_t cursor = ((uint64_t)name[1] << 32) | name[2];
    if (req->oldptr == USER_ADDR_NULL) {
        req->oldidx = sizeof(struct ace6_log_chunk);
        return 0;
    }
    if (req->oldlen < sizeof(struct ace6_log_chunk)) return ENOMEM;
    struct ace6_log_chunk chunk = {0};
    int error = loader_log_read(&chunk, cursor);
    return error != 0 ? error : SYSCTL_OUT(req, &chunk, sizeof(chunk));
}

SYSCTL_PROC(_kern, OID_AUTO, ace6_log, CTLTYPE_NODE | CTLFLAG_RD | CTLFLAG_LOCKED | CTLFLAG_MASKED,
    NULL, 0, ace6_log_sysctl, "S,ace6_log_chunk", "Root-only loader log byte stream");

bool ace6_platform_is_annibale(void)
{
    return hakios_board_has(HAKIOS_HAS_GPU_A830) && hakios_board_has(HAKIOS_HAS_TOUCH_S3910);
}

/* Keep the S3910 running for wake. Ignore old touch timestamps across a power transition. */
static uint64_t display_on_since;
void ace6_touch_display_power(bool on)
{
    os_atomic_store(&display_on_since, on ? mach_absolute_time() : UINT64_MAX, release);
#ifdef ACE6_FULL_PERFORMANCE
    ace6_s3910_display_power(on);
    ace6_battery_display_power(on);
#endif
}
uint64_t ace6_touch_last(void)
{
    uint64_t t = os_atomic_load(&hakios_touch_last, relaxed);
    return t >= os_atomic_load(&display_on_since, acquire) ? t : 0;
}

/* K90 boosts from the shared input queue. Apply the PLQ110 panel power filter
 * to this timestamp as well as to the physical-only watchdog timestamp. */
extern uint64_t ace6_cpufreq_touched(void);
uint64_t ace6_gpu_touch_last(void);
uint64_t ace6_gpu_touch_last(void)
{
    uint64_t t = ace6_cpufreq_touched();
    return t >= os_atomic_load(&display_on_since, acquire) ? t : 0;
}
void ace6_freeze_check(uint64_t touched)
{
    static uint32_t frames;
    static uint64_t last, reported;
    uint64_t now = mach_absolute_time(), ns;
    if (!last || frames != ace6_frames_shown) {
        frames = ace6_frames_shown;
        last = now;
    } else if (touched > last && touched > reported) {
        absolutetime_to_nanoseconds(now - last, &ns);
        if (ns >= 2 * NSEC_PER_SEC) {
            hakios_say("direct: no new swap after touch, frames=%u\n", frames);
            reported = now;
        }
    }
}
void loader_set_scanout_pa(uint64_t pa) { loader_screen_shown(pa); }
void loader_set_scanout_mode(uint64_t pa, uint32_t w, uint32_t h, uint32_t stride, uint32_t format)
{
    /* Common has no format field. Never describe a 10-bit buffer as BGRA. */
    if (format == 0x42475241u) loader_screen_shown_frame(pa, w, h, stride);
    else loader_screen_shown(0);
}

enum { DIRECT_IDLE, STARTING, READY, CLOSED };
static uint32_t state;
static bool stop_tick;
static bool gpu_evaluation_pending;

/* Input and display power callbacks only signal the worker. */
static void direct_gpu_request_evaluation(void)
{
    if (os_atomic_load(&state, acquire) == READY && !os_atomic_load(&stop_tick, acquire)) {
        os_atomic_store(&gpu_evaluation_pending, true, release);
        thread_wakeup((event_t)&gpu_evaluation_pending);
    }
}

void direct_gpu_touch(void)
{
    direct_gpu_request_evaluation();
}

void direct_gpu_display_wake(uint64_t at)
{
    adreno8_speed_display_wake(at);
    if (at != 0) direct_gpu_request_evaluation();
}

/* Keep GPU idle ticks independent of CPU boosts and SCMI round trips. */
static void direct_gpu_tick(__unused void *arg, __unused wait_result_t result)
{
    uint32_t profile = 0, ticks = 0;
    uint64_t deadline;
    PE_parse_boot_argn("touch_lat", &profile, sizeof(profile));
    clock_interval_to_deadline(50, NSEC_PER_MSEC, &deadline);
    while (!os_atomic_load(&stop_tick, acquire) && ace6_gpu_accepting()) {
        assert_wait_deadline((event_t)&gpu_evaluation_pending, THREAD_UNINT, deadline);
        if (os_atomic_load(&gpu_evaluation_pending, acquire) || os_atomic_load(&stop_tick, acquire)) {
            thread_wakeup((event_t)&gpu_evaluation_pending);
        }
        thread_block(THREAD_CONTINUE_NULL);
        if (os_atomic_load(&stop_tick, acquire)) break;
        bool requested = os_atomic_xchg(&gpu_evaluation_pending, false, acquire);
        if (!requested && mach_absolute_time() < deadline) continue;
        Ace6GPUIdleSpeed();
        /* Early evaluations do not change the watchdog or periodic sample schedule. */
        if (mach_absolute_time() < deadline) continue;
        clock_interval_to_deadline(50, NSEC_PER_MSEC, &deadline);
        ace6_freeze_check(ace6_touch_last());
        if (profile && ++ticks == 20) {
            char line[256];
            int32_t tenths = 0;
            uint64_t ns;
            uint32_t mhz, changes;
            ticks = 0;
            hakios_memory_line(line, sizeof(line));
            loader_log_line(line);
            bool valid = ace6_gpu_temperature(&tenths);
            adreno8_speed_state(&mhz, &changes);
            absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
            hakios_tl("direct: sample at %llu MHz %u changes %u temp_valid %u tenths %d swaps %u\n",
                ns / 1000, mhz, changes, (unsigned)valid, tenths, ace6_frames_shown);
            ace6_ufs_sample();
#ifdef ACE6_FULL_PERFORMANCE
            ace6_psci_idle_sample();
#endif
        }
    }
    thread_terminate(current_thread());
}

void hakios_ace6_gpu_inputs_init(void)
{
    uint32_t steps = 0;
    if (!ace6_platform_is_annibale() || !PE_parse_boot_argn("adreno8", &steps, sizeof(steps)) ||
        steps != 23 || !os_atomic_cmpxchg(&state, DIRECT_IDLE, STARTING, acq_rel)) return;
    /* Like NativeClientPlatform26, let DWC3 enumerate before GPU MMIO. */
    uint32_t profile = 0;
    PE_parse_boot_argn("ace6_gpu_trace", &profile, sizeof(profile));
    hakios_say("direct: waiting for runtime USB before GPU setup\n");
    assert_wait_timeout((event_t)&state, THREAD_UNINT, profile ? 6 : 3, NSEC_PER_SEC);
    thread_block(THREAD_CONTINUE_NULL);
    direct_ramlog_init();
    direct_cpu_init();
    adreno8_init();
    os_atomic_store(&state, READY, release);
    if (ace6_gpu_accepting()) {
        thread_t thread;
        if (kernel_thread_start(direct_gpu_tick, NULL, &thread) == KERN_SUCCESS) {
            thread_deallocate(thread);
        } else {
            hakios_tl("direct: GPU tick unavailable\n");
        }
    }
}
/* Stop sampling here. GPU teardown runs after loader_return parks other CPUs. */
void direct_gpu_stop(void)
{
    os_atomic_store(&stop_tick, true, release);
    thread_wakeup((event_t)&gpu_evaluation_pending);
}
void hakios_adreno_stop(void) { direct_gpu_stop(); }
uint32_t hakios_adreno_core_mhz(void)
{
    uint32_t mhz, changes;
    adreno8_speed_state(&mhz, &changes);
    return mhz;
}
bool hakios_ace6_gpu_probe_prepare_return(void)
{
    if (os_atomic_cmpxchg(&state, DIRECT_IDLE, CLOSED, acq_rel)) return true;
    return os_atomic_load(&state, acquire) != STARTING;
}
/* Only after other CPUs stop. No return to reusable firmware memory with outstanding DMA. */
bool direct_gpu_quiesce(void)
{
    if (os_atomic_load(&state, acquire) == CLOSED) return true;
    adreno8_return_quiesce();
    return direct_cpu_quiet() && adreno8_init_done && !adreno8_reset_required && !adreno8_gmu_runs &&
        !adreno8_gmu_space.is_on && !adreno8_secure_space.is_on && !adreno8_memory_retained();
}

#include <sys/proc.h>
#define ACE6_SAY_PER_SECOND  200

static int
ace6_say_sysctl(__unused struct sysctl_oid *oidp, __unused void *arg1, __unused int arg2,
    struct sysctl_req *req)
{
	static uint64_t window;
	static uint32_t said, dropped;
	char text[256], name[32];
	size_t length = req->newlen < sizeof(text) - 1 ? req->newlen : sizeof(text) - 1;
	uint64_t now = mach_absolute_time(), second;
	int error;

	if (req->newptr == USER_ADDR_NULL) {
		return 0;
	}
	error = SYSCTL_IN(req, text, length);
	if (error != 0) {
		return error;
	}
	text[length] = '\0';
	while (length > 0 && (text[length - 1] == '\n' || text[length - 1] == '\0')) {
		text[--length] = '\0';
	}
	nanoseconds_to_absolutetime(NSEC_PER_SEC, &second);
	if (now - window >= second) {
		if (dropped != 0) {
			ace6_tl("say: %u lines over %u a second not printed\n", dropped, ACE6_SAY_PER_SECOND);
		}
		window = now;
		said = dropped = 0;
	}
	if (++said > ACE6_SAY_PER_SECOND) {
		dropped++;
		return 0;
	}
	proc_selfname(name, sizeof(name));
	/* A 255-byte sysctl payload plus its process prefix exceeds the 192-byte
	 * touch timeline. Keep the terminating newline and Metal timing tail. */
	direct_stats("say %d %s: %s\n", proc_selfpid(), name, text);
	return 0;
}

SYSCTL_PROC(_kern_annibale, OID_AUTO, say, CTLTYPE_STRING | CTLFLAG_WR | CTLFLAG_ANYBODY | CTLFLAG_LOCKED,
    NULL, 0, ace6_say_sysctl, "A", "a line for the kernel log, from any process");

