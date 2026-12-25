#ifndef ACE6_ENVIRONMENT_HISTORY_H
#define ACE6_ENVIRONMENT_HISTORY_H

#include <sys/ace6_sensors.h>

struct ace6_proximity_history {
	uint64_t head, floor, generation;
	struct ace6_environment_reading edges[ACE6_ENV_PROXIMITY_QUEUE];
};

static inline void
proximity_history_clear(struct ace6_proximity_history *history)
{
	history->floor = history->head;
	++history->generation;
}

static inline void
proximity_history_push(struct ace6_proximity_history *history, const struct ace6_environment_reading *reading)
{
	history->edges[history->head % ACE6_ENV_PROXIMITY_QUEUE] = *reading;
	++history->head;
	if (history->head - history->floor > ACE6_ENV_PROXIMITY_QUEUE) {
		history->floor = history->head - ACE6_ENV_PROXIMITY_QUEUE;
	}
}

static inline void
proximity_history_read(const struct ace6_proximity_history *history, uint64_t cursor,
    struct ace6_environment_update *update)
{
	if (cursor < history->floor || cursor > history->head) cursor = history->floor;
	for (; cursor < history->head; cursor++) {
		update->proximity_edges[update->proximity_count++] = history->edges[cursor % ACE6_ENV_PROXIMITY_QUEUE];
	}
}
#endif
