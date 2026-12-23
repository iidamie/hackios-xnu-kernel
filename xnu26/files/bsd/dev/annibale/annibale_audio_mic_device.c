/* HakiosAudio Codec input. Graph commands stay on the ADSP service thread. */
#include <kern/locks.h>
#include <libkern/libkern.h>
#include <miscfs/devfs/devfs.h>
#include <pexpert/pexpert.h>
#include <sys/conf.h>
#include <sys/errno.h>
#include <sys/param.h>
#include <sys/uio.h>
#include "ace6_audio.h"
#include "Ace6AudioCapture.h"
#include "PLQ110MicRoute.h"

extern void hakios_tl(const char *, ...) __printflike(1, 2);

_Static_assert(PLQ110_MIC_MAIN_SLOT < ACE6_CAPTURE_CHANNELS, "main mic outside the DSP frame");
static LCK_GRP_DECLARE(mic_group, "ace6-mic");
static LCK_SPIN_DECLARE(mic_lock, &mic_group);
static LCK_MTX_DECLARE(mic_read_lock, &mic_group);
static int16_t mic_ring[ACE6_CAPTURE_RING_FRAMES];
/* Serialize this copy buffer with mic_read_lock. uiomove can sleep after
 * the producer's spin lock is dropped, and one read may span the ring. */
static int16_t mic_read_buffer[ACE6_CAPTURE_READ_FRAMES];
static uint64_t mic_head, mic_tail, mic_epoch;
static bool mic_online, mic_open, mic_failed, mic_primed;
static bool mic_trace;
static struct mic_capture_stats {
	uint64_t received, dropped, priming_reads, short_reads, max_request;
} mic_stats;
static unsigned mic_major;
static void *mic_node;
static uint64_t mic_attempt_epoch;
static bool mic_capture_owned, mic_teardown_failed;
static struct ace6_audio_capture_client mic_client;

static void
mic_receive(const int16_t *frames, uint32_t count)
{
	lck_spin_lock(&mic_lock);
	if (mic_online && mic_open && mic_epoch == mic_attempt_epoch) {
		if (mic_trace) mic_stats.received += count;
		unsigned offset = mic_head % ACE6_CAPTURE_RING_FRAMES;
		for (uint32_t frame = 0; frame < count; frame++) {
			mic_ring[offset++] = frames[frame * ACE6_CAPTURE_CHANNELS + PLQ110_MIC_MAIN_SLOT];
			if (offset == ACE6_CAPTURE_RING_FRAMES) offset = 0;
		}
		mic_head += count;
		if (mic_head - mic_tail > ACE6_CAPTURE_RING_FRAMES) {
			uint64_t next = mic_head - ACE6_CAPTURE_RING_FRAMES;
			if (mic_trace) mic_stats.dropped += next - mic_tail;
			mic_tail = next;
		}
	}
	lck_spin_unlock(&mic_lock);
}

static int
mic_dev_open(__unused dev_t dev, __unused int flags, __unused int kind, __unused struct proc *p)
{
	lck_spin_lock(&mic_lock);
	int error = !mic_online ? ENXIO : mic_open ? EBUSY : 0;
	if (!error) {
		mic_epoch++;
		mic_tail = mic_head;
		mic_failed = false;
		mic_primed = false;
		mic_stats = (struct mic_capture_stats){ 0 };
		mic_open = true;
	}
	lck_spin_unlock(&mic_lock);
	return error;
}

static int
mic_dev_close(__unused dev_t dev, __unused int flags, __unused int kind, __unused struct proc *p)
{
	struct mic_capture_stats stats;
	lck_spin_lock(&mic_lock);
	stats = mic_stats;
	uint64_t unread = mic_head - mic_tail;
	mic_open = false;
	mic_tail = mic_head;
	lck_spin_unlock(&mic_lock);
	if (mic_trace) {
		hakios_tl("ace6-mic: input ring received %llu, overrun dropped %llu, unread at close %llu, "
		    "priming reads %llu, input underruns %llu, max request %llu frames\n", (unsigned long long)stats.received,
		    (unsigned long long)stats.dropped, (unsigned long long)unread,
		    (unsigned long long)stats.priming_reads, (unsigned long long)stats.short_reads,
		    (unsigned long long)stats.max_request);
	}
	return 0;
}

static int
mic_dev_read(__unused dev_t dev, struct uio *uio, __unused int flags)
{
	if (uio_resid(uio) < (int)sizeof(int16_t)) return 0;
	uint64_t requested = (uint64_t)uio_resid(uio) / sizeof(mic_read_buffer[0]);
	lck_mtx_lock(&mic_read_lock);
	lck_spin_lock(&mic_lock);
	int error = !mic_online || !mic_open ? ENXIO : mic_failed ? EIO : 0;
	uint64_t epoch = mic_epoch, tail = mic_tail;
	unsigned count = 0;
	uint64_t available = mic_head - tail;
	if (mic_trace && !error) mic_stats.max_request = MAX(mic_stats.max_request, requested);
	unsigned target = MIN(requested, ACE6_CAPTURE_READ_FRAMES);
	if (!error && (mic_primed || available >= ace6_capture_prime_frames(target))) {
		if (mic_trace && available < target) mic_stats.short_reads++;
		mic_primed = available >= target;
		count = MIN(target, available);
		unsigned offset = tail % ACE6_CAPTURE_RING_FRAMES;
		unsigned first = MIN(count, ACE6_CAPTURE_RING_FRAMES - offset);
		memcpy(mic_read_buffer, &mic_ring[offset], first * sizeof(mic_read_buffer[0]));
		memcpy(mic_read_buffer + first, mic_ring, (count - first) * sizeof(mic_read_buffer[0]));
	} else if (mic_trace && !error) {
		mic_stats.priming_reads++;
	}
	lck_spin_unlock(&mic_lock);
	if (count) {
		user_ssize_t before = uio_resid(uio);
		error = uiomove((caddr_t)mic_read_buffer, count * sizeof(mic_read_buffer[0]), uio);
		unsigned consumed = (before - uio_resid(uio)) / sizeof(mic_read_buffer[0]);
		lck_spin_lock(&mic_lock);
		/* The writer may already have dropped these frames after an overrun. */
		if (mic_open && mic_epoch == epoch && mic_tail < tail + consumed) mic_tail = tail + consumed;
		lck_spin_unlock(&mic_lock);
	}
	lck_mtx_unlock(&mic_read_lock);
	return error;
}

static const struct cdevsw mic_cdevsw = {
	.d_open = mic_dev_open, .d_close = mic_dev_close, .d_read = mic_dev_read, .d_write = eno_rdwrt,
	.d_ioctl = eno_ioctl, .d_stop = eno_stop, .d_reset = eno_reset, .d_select = eno_select,
	.d_mmap = eno_mmap, .d_strategy = eno_strat,
};

bool
ace6_audio_mic_publish(const struct ace6_mic_input *input)
{
	if (mic_node || !input || !input->prepare || !input->start || !input->disable) return false;
	int major = cdevsw_add(-1, &mic_cdevsw);
	if (major < 0) return false;
	mic_client = (struct ace6_audio_capture_client){
		.prepare_input = input->prepare, .start_input = input->start,
		.poll_input = input->poll, .disable_input = input->disable, .receive = mic_receive,
	};
	mic_major = major;
	uint32_t mic_mode = 0;
	mic_trace = PE_parse_boot_argn("ace6_mic", &mic_mode, sizeof(mic_mode)) && mic_mode == 2;
	lck_spin_lock(&mic_lock);
	mic_online = true;
	lck_spin_unlock(&mic_lock);
	mic_node = devfs_make_node(makedev(major, 0), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0444, "hakios-mic");
	if (mic_node) return true;
	lck_spin_lock(&mic_lock);
	mic_online = false;
	lck_spin_unlock(&mic_lock);
	(void)cdevsw_remove(major, &mic_cdevsw);
	return false;
}

void
ace6_audio_mic_service(void)
{
	if (!mic_node) return;
	lck_spin_lock(&mic_lock);
	uint64_t desired = mic_open ? mic_epoch : 0;
	lck_spin_unlock(&mic_lock);
	if (mic_teardown_failed) goto failed;
	if (mic_capture_owned && mic_attempt_epoch != desired) {
		/* A failed teardown keeps the capture session alive for final shutdown. */
		if (!ace6_audio_capture_stop()) {
			mic_teardown_failed = true;
			goto failed;
		}
		mic_capture_owned = false;
	}
	if (!desired) return;
	if (desired != mic_attempt_epoch) {
		mic_attempt_epoch = desired;
		mic_capture_owned = true;
		if (!ace6_audio_capture_start(&mic_client)) goto failed;
	}
	if (ace6_audio_capture_active()) return;
failed:
	lck_spin_lock(&mic_lock);
	if (mic_open && mic_epoch == desired) mic_failed = true;
	lck_spin_unlock(&mic_lock);
}

void
ace6_audio_mic_remove(void)
{
	if (!mic_node) return;
	lck_spin_lock(&mic_lock);
	mic_online = false;
	mic_open = false;
	mic_tail = mic_head;
	lck_spin_unlock(&mic_lock);
	devfs_remove(mic_node);
	(void)cdevsw_remove(mic_major, &mic_cdevsw);
	mic_node = NULL;
	/* The common AudioReach shutdown stops the graph before unmapping DMA. */
}
