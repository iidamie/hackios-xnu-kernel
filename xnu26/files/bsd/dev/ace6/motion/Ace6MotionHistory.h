/* Bounded SSC history and AP clock projection. Called under the motion lock. */
#ifndef ACE6_MOTION_HISTORY_H
#define ACE6_MOTION_HISTORY_H

#include <sys/ace6_sensors.h>

#define ACE6_MOTION_HISTORY_SIZE 128u
#define ACE6_SSC_QTIMER_HZ 19200000u

struct ace6_motion_history {
	struct ace6_motion_frame frames[ACE6_MOTION_HISTORY_SIZE];
	uint64_t head, floor;
};

static void
motion_history_clear(struct ace6_motion_history *history)
{
	/* Leave a cursor gap so existing readers can detect an invalidation. */
	history->floor = ++history->head;
}

static void
motion_history_push(struct ace6_motion_history *history, const struct ace6_motion_frame *frame)
{
	history->frames[history->head % ACE6_MOTION_HISTORY_SIZE] = *frame;
	history->head++;
	if (history->head - history->floor > ACE6_MOTION_HISTORY_SIZE) {
		history->floor = history->head - ACE6_MOTION_HISTORY_SIZE;
	}
}

static void
motion_history_read(const struct ace6_motion_history *history, struct ace6_motion_batch_stream *batch)
{
	uint64_t cursor = batch->cursor;
	if (cursor == ACE6_MOTION_CURSOR_LATEST) {
		cursor = history->head == history->floor ? history->head : history->head - 1;
	}
	batch->count = 0;
	batch->discontinuity = cursor < history->floor || cursor > history->head;
	if (batch->discontinuity) cursor = history->floor;
	while (cursor < history->head && batch->count < ACE6_MOTION_BATCH_SIZE) {
		batch->frames[batch->count++] = history->frames[cursor++ % ACE6_MOTION_HISTORY_SIZE];
	}
	batch->cursor = cursor;
}

struct ace6_motion_clock {
	uint64_t anchor_ssc, anchor_cont;
};

/* Timestamped entries in the current lifetime are ordered by SSC tick. */
static bool
motion_history_nearest(const struct ace6_motion_history *history, uint64_t ticks, uint64_t max_delta,
    struct ace6_motion_snapshot_v2 *sample)
{
	const struct ace6_motion_snapshot_v2 *best = NULL;
	uint64_t closest = max_delta;
	for (uint64_t cursor = history->head; cursor > history->floor;) {
		const struct ace6_motion_snapshot_v2 *current = &history->frames[--cursor % ACE6_MOTION_HISTORY_SIZE].snapshot;
		if (!(current->flags & ACE6_MOTION_HAS_SSC_TICKS) || !current->ssc_ticks) continue;
		const uint64_t at = current->ssc_ticks;
		const uint64_t delta = at > ticks ? at - ticks : ticks - at;
		if (delta <= closest) {
			best = current;
			closest = delta;
		}
		if (at <= ticks) break;
	}
	if (!best) return false;
	*sample = *best;
	return true;
}

static uint64_t
motion_ssc_to_ap(uint64_t ticks, uint32_t ap_hz)
{
	if (ap_hz == ACE6_SSC_QTIMER_HZ) return ticks;
	uint64_t seconds = ticks / ACE6_SSC_QTIMER_HZ;
	uint64_t remainder = (ticks % ACE6_SSC_QTIMER_HZ) * ap_hz / ACE6_SSC_QTIMER_HZ;
	if (ap_hz && seconds > (UINT64_MAX - remainder) / ap_hz) return UINT64_MAX;
	return seconds * ap_hz + remainder;
}

/* Anchor the newest SSC sample of a report against AP continuous time to
 * preserve the spacing of earlier samples. Keep the lowest observed latency. */
static void
motion_clock_observe(struct ace6_motion_clock *clock, uint64_t ssc, uint64_t continuous, uint32_t ap_hz)
{
	if (!ssc) return;
	if (clock->anchor_ssc && ssc >= clock->anchor_ssc && continuous >= clock->anchor_cont) {
		uint64_t sample_delta = motion_ssc_to_ap(ssc - clock->anchor_ssc, ap_hz);
		uint64_t arrival_delta = continuous - clock->anchor_cont;
		if (sample_delta <= arrival_delta && arrival_delta - sample_delta <= ap_hz) return;
	}
	*clock = (struct ace6_motion_clock){ .anchor_ssc = ssc, .anchor_cont = continuous };
}

static uint64_t
motion_clock_project(const struct ace6_motion_clock *clock, uint64_t ssc, uint64_t continuous, uint64_t absolute,
    uint32_t ap_hz)
{
	if (!ssc || !clock->anchor_ssc || continuous < clock->anchor_cont) return 0;
	uint64_t elapsed = continuous - clock->anchor_cont;
	uint64_t lag;
	if (ssc >= clock->anchor_ssc) {
		uint64_t sample_delta = motion_ssc_to_ap(ssc - clock->anchor_ssc, ap_hz);
		if (sample_delta > elapsed) return 0;
		lag = elapsed - sample_delta;
	} else {
		uint64_t sample_delta = motion_ssc_to_ap(clock->anchor_ssc - ssc, ap_hz);
		if (elapsed >= absolute || sample_delta >= absolute - elapsed) return 0;
		lag = elapsed + sample_delta;
	}
	return lag < absolute ? absolute - lag : 0;
}

#endif
