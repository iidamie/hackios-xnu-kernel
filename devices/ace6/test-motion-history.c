#include <assert.h>
#include <stdio.h>
#include "../../xnu26/files/bsd/dev/ace6/motion/Ace6MotionHistory.h"

static void
test_history(void)
{
	struct ace6_motion_history history = {0};
	struct ace6_motion_batch_stream first = {0}, second = {0};
	for (uint32_t i = 1; i <= ACE6_MOTION_HISTORY_SIZE + 3; i++) {
		const struct ace6_motion_frame frame = { .snapshot.sample.sequence = i, .sampled_at = i * 4 };
		motion_history_push(&history, &frame);
	}
	motion_history_read(&history, &first);
	assert(first.discontinuity && first.count == 16 && first.frames[0].snapshot.sample.sequence == 4);
	assert(first.frames[15].sampled_at == 19 * 4);
	motion_history_read(&history, &second);
	assert(second.cursor == first.cursor && second.frames[0].sampled_at == 16);
	motion_history_read(&history, &first);
	assert(!first.discontinuity && first.count == 16 && first.frames[0].snapshot.sample.sequence == 20);
	struct ace6_motion_batch_stream live = { .cursor = ACE6_MOTION_CURSOR_LATEST };
	motion_history_read(&history, &live);
	assert(!live.discontinuity && live.count == 1 && live.frames[0].snapshot.sample.sequence == 131);
	motion_history_clear(&history);
	live.cursor = ACE6_MOTION_CURSOR_LATEST;
	motion_history_read(&history, &live);
	assert(!live.discontinuity && live.count == 0 && live.cursor == history.head);
	motion_history_read(&history, &first);
	assert(first.discontinuity && first.count == 0 && first.cursor == history.head);
	const struct ace6_motion_frame after = { .snapshot.sample.sequence = 132, .sampled_at = 1234 };
	motion_history_push(&history, &after);
	motion_history_read(&history, &first);
	assert(!first.discontinuity && first.count == 1 && first.frames[0].sampled_at == 1234);
	first.cursor = UINT64_MAX - 1;
	motion_history_read(&history, &first);
	assert(first.discontinuity && first.count == 1 && first.cursor == history.head);
}

static void
test_clock(void)
{
	struct ace6_motion_clock clock = {0};
	const uint32_t hz = 19200000;
	assert(motion_clock_project(&clock, 1200, 2000, 1000, hz) == 0);
	motion_clock_observe(&clock, 1200, 2000, hz);
	assert(motion_clock_project(&clock, 1200, 2000, 1000, hz) == 1000);
	assert(motion_clock_project(&clock, 1100, 2000, 1000, hz) == 900);
	motion_clock_observe(&clock, 1300, 2200, hz);
	assert(motion_clock_project(&clock, 1300, 2200, 1200, hz) == 1100);
	assert(motion_clock_project(&clock, 1300, 2200, 1000, hz) == 900);
	motion_clock_observe(&clock, 1400, 2180, hz);
	assert(motion_clock_project(&clock, 1400, 2180, 1180, hz) == 1180);
	assert(motion_clock_project(&clock, 1401, 2180, 1180, hz) == 0);
	assert(motion_clock_project(&clock, 100, 2180, 1180, hz) == 0);
	motion_clock_observe(&clock, 1500, 30000000, hz);
	assert(motion_clock_project(&clock, 1500, 30000000, 1200, hz) == 1200);

	const uint32_t double_hz = 38400000;
	clock = (struct ace6_motion_clock){0};
	motion_clock_observe(&clock, 1200, 4000, double_hz);
	assert(motion_clock_project(&clock, 1100, 4000, 2000, double_hz) == 1800);
	motion_clock_observe(&clock, 1300, 4400, double_hz);
	assert(motion_clock_project(&clock, 1300, 4400, 2400, double_hz) == 2200);
	assert(motion_ssc_to_ap(ACE6_SSC_QTIMER_HZ + 20, 24000000) == 24000025);
	assert(motion_ssc_to_ap(UINT64_MAX, double_hz) == UINT64_MAX);
}

int
main(void)
{
	_Static_assert(sizeof(struct ace6_motion_update) == 104, "legacy ABI");
	_Static_assert(sizeof(struct ace6_motion_update_v2) == 152, "motion-07 ABI");
	_Static_assert(sizeof(struct ace6_motion_batch) <= 4096, "bounded Darwin ioctl payload");
	test_history();
	test_clock();
	puts("SSC history, independent cursors, discontinuities, and clock projection passed");
}
