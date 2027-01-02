/* SPDX-License-Identifier: MIT */
#ifndef ACE6_UFCS_CURVE_H
#define ACE6_UFCS_CURVE_H

#include "../adsp/Ace6UfcsWire.h"
#include "Ace6UfcsLimits.h"

/* The PLQ110 curve uses the highest individual cell voltage. Impedance
 * protection independently uses the lowest individual cell voltage. */
struct ace6_ufcs_curve_row {
	uint16_t vbus_mv, cell_mv, ibus_ma, dwell_seconds;
	bool last_gear;
};

struct ace6_ufcs_curve_profile {
	const struct ace6_ufcs_curve_row *rows;
	unsigned count;
};

#include "Ace6UfcsCurveData.inc"

enum ace6_ufcs_curve_tail {
	ACE6_UFCS_TAIL_NORMAL,
	ACE6_UFCS_TAIL_CLIENT_HOLD,
	ACE6_UFCS_TAIL_CLIENT_PAUSE,
};

enum ace6_ufcs_curve_result {
	ACE6_UFCS_CURVE_INVALID, ACE6_UFCS_CURVE_ACTIVE, ACE6_UFCS_CURVE_EXIT,
};

struct ace6_ufcs_curve_start {
	int32_t ui_soc, allowed_soc, shell_decic, highest_cell_mv;
	/* Zero means no override. Otherwise use the stock one-based region. */
	unsigned temp_region;
	bool shell_valid;
};

struct ace6_ufcs_curve {
	struct ace6_ufcs_session_id session;
	const struct ace6_ufcs_curve_profile *profile;
	unsigned gear;
	uint64_t sample_ms, deadline, over_deadline, remaining;
	bool paused;
};

enum { ACE6_UFCS_CURVE_TICK_MS = 4, ACE6_UFCS_CURVE_OVER_TICKS = 625 };

static inline void
ace6_ufcs_curve_arm(struct ace6_ufcs_curve *curve, uint64_t tick)
{
	uint64_t seconds = curve->profile->rows[curve->gear].dwell_seconds;
	curve->deadline = seconds ? tick + seconds * (1000 / ACE6_UFCS_CURVE_TICK_MS) : 0;
	curve->over_deadline = 0;
}

static inline bool
ace6_ufcs_curve_begin(struct ace6_ufcs_curve *curve, struct ace6_ufcs_session_id session,
    const struct ace6_ufcs_curve_start *start, uint64_t now_ms)
{
	*curve = (struct ace6_ufcs_curve){ 0 };
	if (!ace6_ufcs_same_session(session, session) || start->ui_soc < 0 || start->ui_soc > 100 ||
	    !start->shell_valid || start->highest_cell_mv <= 0 ||
	    start->highest_cell_mv > ACE6_UFCS_TARGET_MV / 2 ||
	    start->temp_region > ACE6_UFCS_CURVE_TEMP_RANGES)
		return false;

	int32_t soc = start->ui_soc;
	int32_t max_soc = ace6_ufcs_curve_soc_upper[ACE6_UFCS_CURVE_SOC_RANGES - 1];
	if (soc > max_soc && start->allowed_soc == max_soc && soc == max_soc + 1)
		soc = start->allowed_soc;
	if (soc > max_soc) return false;
	unsigned soc_range = 0;
	while (soc > ace6_ufcs_curve_soc_upper[soc_range]) soc_range++;

	unsigned temp = start->temp_region;
	if (!temp) {
		if (start->shell_decic < ace6_ufcs_curve_temp_edges[0]) return false;
		for (temp = 1; temp <= ACE6_UFCS_CURVE_TEMP_RANGES; temp++) {
			if (start->shell_decic < ace6_ufcs_curve_temp_edges[temp]) break;
		}
		if (temp > ACE6_UFCS_CURVE_TEMP_RANGES) return false;
	}

	curve->session = session;
	curve->profile = &ace6_ufcs_oplus_curve[soc_range][temp - 1];
	curve->sample_ms = now_ms;
	while (curve->gear + 1 < curve->profile->count &&
	    start->highest_cell_mv >= curve->profile->rows[curve->gear].cell_mv)
		curve->gear++;
	ace6_ufcs_curve_arm(curve, now_ms / ACE6_UFCS_CURVE_TICK_MS);
	return true;
}

/* Tail state is one coherent observation of the stock charging client. The
 * pause predicate includes ownership of the current vote. Keep the curve
 * vote separate from hardware protection and source limits. */
static inline enum ace6_ufcs_curve_result
ace6_ufcs_curve_step(struct ace6_ufcs_curve *curve, struct ace6_ufcs_session_id session,
    int32_t highest_cell_mv, enum ace6_ufcs_curve_tail tail, uint64_t now_ms,
    const struct ace6_ufcs_curve_row **vote)
{
	*vote = 0;
	if (!curve->profile || !ace6_ufcs_same_session(curve->session, session) ||
	    now_ms < curve->sample_ms || highest_cell_mv <= 0 ||
	    highest_cell_mv > ACE6_UFCS_TARGET_MV / 2 ||
	    (unsigned)tail > ACE6_UFCS_TAIL_CLIENT_PAUSE) {
		*curve = (struct ace6_ufcs_curve){ 0 };
		return ACE6_UFCS_CURVE_INVALID;
	}
	curve->sample_ms = now_ms;
	if (curve->gear == curve->profile->count) return ACE6_UFCS_CURVE_EXIT;
	const struct ace6_ufcs_curve_row *row = &curve->profile->rows[curve->gear];
	uint64_t tick = now_ms / ACE6_UFCS_CURVE_TICK_MS;
	bool pause = row->last_gear && tail == ACE6_UFCS_TAIL_CLIENT_PAUSE;
	if (pause && !curve->paused) {
		curve->remaining = curve->deadline > tick ? curve->deadline - tick : 0;
		curve->deadline = 0;
	}
	if (!pause && curve->paused)
		curve->deadline = curve->remaining ? tick + curve->remaining : 0;
	curve->paused = pause;

	if ((row->last_gear && tail != ACE6_UFCS_TAIL_NORMAL) || highest_cell_mv <= row->cell_mv) {
		curve->over_deadline = 0;
	} else if (!curve->over_deadline) {
		curve->over_deadline = tick + ACE6_UFCS_CURVE_OVER_TICKS;
	}
	if ((!row->last_gear || tail == ACE6_UFCS_TAIL_NORMAL) &&
	    ((curve->deadline && tick > curve->deadline) ||
	    (curve->over_deadline && tick > curve->over_deadline))) {
		curve->gear++;
		if (curve->gear == curve->profile->count) return ACE6_UFCS_CURVE_EXIT;
		ace6_ufcs_curve_arm(curve, tick);
		row = &curve->profile->rows[curve->gear];
	}
	*vote = row;
	return ACE6_UFCS_CURVE_ACTIVE;
}

#endif
