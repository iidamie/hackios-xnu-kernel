/* Runtime GX governor. Included by adreno8_hfi.c under the submission lock contract. */

/*
 * adreno8_speed=N above 1: the GPU's speed follows its load between the floor and speed N of
 * adreno8_boot_speeds (1 the slowest). Called with each submission under AnnibaleGPU's lock and
 * sampling every 100 ms, on the GPU time of the submissions retired since (TS_RETIRE):
 *  - up to the lowest speed from speed 3 up to N that keeps the load under 35% of that speed when
 *    that time, scaled to speed 1, is 20% of the interval or more, or up to N within adreno8_touch_ms
 *    (default 300) of a touch, waking from the configured floor on the first submission;
 *  - back to the floor, adreno8_floor (default 1, 160 MHz), once it would have stayed below 10% at
 *    speed 1 for 500 ms, or down to speed 3 after 500 ms when a higher speed is no longer needed;
 *  - a thermal limit moved a step at a time, as annibale_cpufreq.c does for the processors: one
 *    speed down each tick that a GPU sensor reads 90 C or more, one up every 2 ticks while all read
 *    under 85 C; at 95 C, or without a reading, speed 1 at once. Battery >= 42 C caps at step_floor
 *    (release < 40 C) and >= 45 C caps at speed 1 (release < 43 C). The limit goes under the floor.
 * A vote the GMU does not acknowledge ends the changes for the run.
 */
#define SPEED_TICK_NS           100000000ull
#define SPEED_WAKE_SAMPLE_NS     16666667ull    /* two refreshes at 120 Hz */
#define SPEED_WAKE_MAX_NS       300000000ull    /* bound a wake that never presents */
#define SPEED_UP_PERMILLE       200
#define SPEED_TARGET_PERMILLE   350
#define SPEED_DOWN_PERMILLE     100
#define SPEED_DOWN_NS           500000000ull
#define SPEED_HOT_TENTHS        900
#define SPEED_COOL_TENTHS       850
#define SPEED_CUT_TENTHS        950
#define SPEED_BATT_WARM_C       42
#define SPEED_BATT_WARM_REL_C   40
#define SPEED_BATT_HOT_C        45
#define SPEED_BATT_HOT_REL_C    43
#define SPEED_RISE_TICKS        2
#define SPEED_DRAIN_US          20000

uint32_t adreno8_speed_floor = 1, adreno8_touch_ms = 300;
static uint32_t adreno8_speed_now = 1, adreno8_speed_changes, adreno8_speed_limit, adreno8_speed_cool_ticks;
static uint8_t adreno8_speed_batt_state;
static uint64_t adreno8_speed_ticked, adreno8_speed_busy_seen, adreno8_speed_light_since;
/* Protected by the submission lock. Zero means no outstanding load decision. */
static uint32_t speed_pending;
static bool speed_pending_touch;
static uint64_t speed_wake_requested;       /* written by the framebuffer path */
static uint64_t speed_wake_seen, speed_wake_sampled, speed_wake_retired;

void
adreno8_speed_display_wake(uint64_t at)
{
	__atomic_store_n(&speed_wake_requested, at, __ATOMIC_RELAXED);
}

static uint64_t
adreno8_speed_wake_active(uint64_t now)
{
	uint64_t at = __atomic_load_n(&speed_wake_requested, __ATOMIC_RELAXED);
	if (at == 0 || now < at || adreno8_direct_ring) return 0;
	uint64_t elapsed;
	absolutetime_to_nanoseconds(now - at, &elapsed);
	return elapsed < SPEED_WAKE_MAX_NS ? at : 0;
}

static uint32_t
adreno8_speed_for_load(uint64_t permille, uint32_t level)
{
	while (level < adreno8_speed_asked &&
	    (uint64_t)adreno8_gx_hz[level] * SPEED_TARGET_PERMILLE < permille * adreno8_gx_hz[1]) {
		level++;
	}
	return level;
}

static void
adreno8_speed_wake_baseline(uint64_t now)
{
	speed_wake_sampled = now;
	speed_wake_retired = adreno8_retired_total;
}

/* Sample completed GPU work during the transition at a shorter interval. The
 * ordinary load and thermal clocks keep their own cadence across a wake. */
static uint32_t
adreno8_speed_wake_target(uint64_t now, uint32_t floor)
{
	uint64_t request = adreno8_speed_wake_active(now);
	if (request == 0) return 0;
	if (request != speed_wake_seen) {
		speed_wake_seen = request;
		adreno8_speed_wake_baseline(now);
		return 0;
	}
	uint64_t elapsed, busy;
	absolutetime_to_nanoseconds(now - speed_wake_sampled, &elapsed);
	if (elapsed < SPEED_WAKE_SAMPLE_NS) return 0;
	busy = (adreno8_retired_total - speed_wake_retired) * 10000 / 192;
	adreno8_speed_wake_baseline(now);
	/* A batch of retire notifications can straddle adjacent samples. */
	uint64_t permille = MIN(busy, elapsed) * 1000 / elapsed *
	    adreno8_gx_hz[adreno8_speed_now] / adreno8_gx_hz[1];
	return permille >= SPEED_UP_PERMILLE ? adreno8_speed_for_load(permille, floor) : 0;
}

/* For AnnibaleGPU's statistics: the speed voted last (the step 15 vote until a change) and the changes since. */
void
adreno8_speed_state(uint32_t *mhz, uint32_t *changes)
{
	*mhz = adreno8_gx_count > 1 ? adreno8_gx_hz[adreno8_speed_now] / 1000000 : 0;
	*changes = adreno8_speed_changes;
}

static bool
adreno8_speed_ack(uint32_t status)
{
	uint32_t request = speed_vote.request;
	speed_vote.request = 0;
	if (status != 0) {
		printf("adreno8: runtime GX vote %u rejected: %#x\n", request >> 20, status);
		adreno8_speed_asked = 1;
		return false;
	}
	if (gx_profile) {
		uint64_t began, ended;
		absolutetime_to_nanoseconds(speed_vote.queued_at, &began);
		absolutetime_to_nanoseconds(mach_absolute_time(), &ended);
		annibale_tl("tl: gx %u to %u start %llu ack %llu hwsched=1 seq=%u\n",
		    adreno8_speed_now, speed_vote.target, began / 1000, ended / 1000, request >> 20);
	}
	adreno8_speed_light_since = 0;
	adreno8_speed_now = speed_vote.target;
	uint64_t now = mach_absolute_time();
	if (adreno8_speed_wake_active(now)) adreno8_speed_wake_baseline(now);
	adreno8_speed_changes++;
	return true;
}

static bool
adreno8_speed_vote_pending(void)
{
	if (!speed_vote.request) return false;
	if (!adreno8_hfi_poll()) {
		speed_vote.request = 0;
		adreno8_speed_asked = 1;
		return true;
	}
	if (!speed_vote.request) return false;
	uint64_t elapsed;
	absolutetime_to_nanoseconds(mach_absolute_time() - speed_vote.queued_at, &elapsed);
	if (elapsed >= HFI_ACK_TIMEOUT_NS) {
		printf("adreno8: runtime GX vote %u timed out\n", speed_vote.request >> 20);
		speed_vote.request = 0;
		adreno8_speed_asked = 1;
		adreno8_hfi_failed();
	}
	return true;
}

void
adreno8_speed_tick(void)
{
	extern bool annibale_perfctl_gpu_interactive_active(uint64_t now);
	extern bool annibale_gpu_focal_active(uint64_t now);
	uint64_t now, since, light, touched, touch_age, permille, busy_ns;
	uint32_t want, msg[3], floor, step_floor, load_want;
	int32_t tenths = 0;
	bool touch_boost, interactive_boost, early;

	if (adreno8_speed_asked <= 1 || adreno8_speed_asked >= adreno8_gx_count || !adreno8_hfi_tables_sent) {
		return;
	}
	if (adreno8_speed_vote_pending()) return;
	want = adreno8_speed_now;
	touched = annibale_cpufreq_touched();
	now = mach_absolute_time();
	absolutetime_to_nanoseconds(now - touched, &touch_age);
	touch_boost = touched != 0 && touch_age < (uint64_t)adreno8_touch_ms * 1000000;
	interactive_boost = touch_boost || annibale_perfctl_gpu_interactive_active(now) || annibale_gpu_focal_active(now);
	floor = MIN(MAX(adreno8_speed_floor, 1u), adreno8_speed_asked);
	step_floor = MIN(MAX(floor, 3u), adreno8_speed_asked);
	uint32_t wake_want = adreno8_speed_wake_target(now, step_floor);
	absolutetime_to_nanoseconds(now - adreno8_speed_ticked, &since);
	early = adreno8_speed_ticked != 0 && since < SPEED_TICK_NS;
	if (early) {
		/* Retry a busy vote before the next submission. Touch can supersede
		 * a queued downvote even when GX is already above the floor. */
		/* A panel transition can invalidate a touch before the next load sample. */
		if (speed_pending && speed_pending_touch && !touch_boost) speed_pending = 0;
		want = speed_pending ? speed_pending : adreno8_speed_now;
		if (interactive_boost) {
			uint32_t target = touch_boost ? adreno8_speed_asked : step_floor;
			want = MAX(want, target);
			/* Light foreground work at the floor must not pin a higher
			 * touch vote by restarting the down timer on every submit. */
			if (target >= adreno8_speed_now) adreno8_speed_light_since = 0;
		}
		want = MIN(MAX(want, wake_want), adreno8_speed_limit);
		if (want == adreno8_speed_now) {
			speed_pending = 0;
			return;
		}
	} else {
		speed_pending = 0;
		busy_ns = (adreno8_retired_total - adreno8_speed_busy_seen) * 10000 / 192;
		permille = adreno8_speed_ticked != 0 && since != 0 ?
		    busy_ns * 1000 / since * adreno8_gx_hz[adreno8_speed_now] / adreno8_gx_hz[1] : 0;
		adreno8_speed_ticked = now;
		adreno8_speed_busy_seen = adreno8_retired_total;
		if (permille >= SPEED_UP_PERMILLE || interactive_boost) {
			load_want = touch_boost ? adreno8_speed_asked : adreno8_speed_for_load(permille, step_floor);
		} else if (permille < SPEED_DOWN_PERMILLE) {
			load_want = floor;
		} else {
			load_want = MIN(adreno8_speed_now, step_floor);
		}
		if (load_want > adreno8_speed_now) {
			want = load_want;
			adreno8_speed_light_since = 0;
		} else if (load_want < adreno8_speed_now) {
			if (adreno8_speed_light_since == 0) {
				adreno8_speed_light_since = now;
			}
			absolutetime_to_nanoseconds(now - adreno8_speed_light_since, &light);
			if (light >= SPEED_DOWN_NS) {
				want = load_want;
			}
		} else {
			adreno8_speed_light_since = 0;
		}
		want = MAX(want, wake_want);
	}
	if (adreno8_speed_limit == 0) {
		adreno8_speed_limit = adreno8_speed_asked;
	}
	if (!annibale_gpu_temperature(&tenths) || tenths >= SPEED_CUT_TENTHS) {
		adreno8_speed_limit = 1;
		adreno8_speed_cool_ticks = 0;
	} else if (tenths >= SPEED_HOT_TENTHS) {
		/* Retries within a load window must not step the cap per batch. */
		if (!early) {
			adreno8_speed_limit -= adreno8_speed_limit > 1;
		} else {
			want = MIN(want, adreno8_speed_now);
			floor = MIN(floor, adreno8_speed_now);
		}
		adreno8_speed_cool_ticks = 0;
	} else if (!early && tenths < SPEED_COOL_TENTHS && adreno8_speed_limit < adreno8_speed_asked &&
	    ++adreno8_speed_cool_ticks >= SPEED_RISE_TICKS) {
		adreno8_speed_limit++;
		adreno8_speed_cool_ticks = 0;
	}
	{
		int batt_c = annibale_battery_temperature();
		uint8_t next = adreno8_speed_batt_state;
		if (batt_c > -100) {
			if (batt_c >= SPEED_BATT_HOT_C) {
				next = 2;
			} else if (batt_c >= SPEED_BATT_WARM_C) {
				next = next == 2 && batt_c >= SPEED_BATT_HOT_REL_C ? 2 : 1;
			} else if (batt_c < SPEED_BATT_WARM_REL_C) {
				next = 0;
			} else if (next == 2 && batt_c < SPEED_BATT_HOT_REL_C) {
				next = 1;
			}
			adreno8_speed_batt_state = next;
		}
	}
	uint32_t batt_limit = adreno8_speed_batt_state == 2 ? 1u :
	    adreno8_speed_batt_state == 1 ? step_floor : adreno8_speed_asked;
	uint32_t cap = MIN(adreno8_speed_limit, batt_limit);
	want = MIN(MAX(want, floor), cap);
	speed_pending = 0;
	if (want == adreno8_speed_now) {
		return;
	}
	msg[0] = 1;
	msg[1] = want;
	msg[2] = adreno8_speeds[want - 1].bus;
	/* gen8_gmu_dcvs_set submits GX/BW votes alongside an active GPU. Keep the
	 * firmware's blocking vote semantics and let the normal HFI pump collect
	 * its ACK, so a busy display cannot starve the vote or block a submitter.
	 */
	if (!adreno8_direct_ring && want > adreno8_speed_now) {
		if (gx_profile && wake_want > adreno8_speed_now) {
			uint64_t at;
			absolutetime_to_nanoseconds(now, &at);
			annibale_tl("tl: gx-wake load_level %u vote_level %u at %llu\n", wake_want, want, at / 1000);
		}
		if (!adreno8_hfi_enqueue(HFI_GX_BW_PERF_VOTE, msg, 3, &speed_vote.request)) {
			printf("adreno8: could not queue runtime GX vote for %u MHz\n", adreno8_gx_hz[want] / 1000000);
			adreno8_speed_asked = 1;
			adreno8_hfi_failed();
			return;
		}
		speed_vote.target = want;
		speed_vote.queued_at = mach_absolute_time();
		return;
	}
	/* Never sleep holding the shared submit lock for an optional vote.
	 * Keep the existing bounded drain for a mandatory thermal reduction. */
	bool thermal = adreno8_speed_now > cap;
	if (!adreno8_context_drained("GPU speed", thermal ? SPEED_DRAIN_US : 0)) {
		if (!thermal) {
			speed_pending = want;
			speed_pending_touch = touch_boost && want > adreno8_speed_now;
		}
		return;
	}
	if (!adreno8_hfi_send(HFI_GX_BW_PERF_VOTE, msg, 3, "GPU speed")) {
		printf("adreno8: the GPU speed vote for %u MHz was not acknowledged; staying at %u MHz\n",
		    adreno8_gx_hz[want] / 1000000, adreno8_gx_hz[adreno8_speed_now] / 1000000);
		adreno8_speed_asked = 1;
		return;
	}
	if (gx_profile) {
		uint64_t end_ns, start_ns;
		absolutetime_to_nanoseconds(mach_absolute_time(), &end_ns);
		absolutetime_to_nanoseconds(now, &start_ns);
		annibale_tl("tl: gx %u to %u start %llu ack %llu early %u touch %u age %llu\n",
		    adreno8_speed_now, want, start_ns / 1000, end_ns / 1000, (unsigned)early,
		    (unsigned)touch_boost, touch_boost ? touch_age / 1000 : 0ull);
	}
	adreno8_speed_light_since = 0;
	adreno8_speed_now = want;
	now = mach_absolute_time();
	if (adreno8_speed_wake_active(now)) adreno8_speed_wake_baseline(now);
	adreno8_speed_changes++;
}

/* The existing idle worker also sees quiet gaps between submissions. */
void
adreno8_speed_idle_tick(void)
{
	uint64_t touched = annibale_cpufreq_touched(), now = mach_absolute_time(), idle, touch_age;

	if (adreno8_speed_wake_active(now) && !speed_vote.request) {
		/* Collect retirements even while the panel thread waits for DCS. */
		if (adreno8_hfi_tables_sent && adreno8_speed_asked > 1 && adreno8_speed_asked < adreno8_gx_count) {
			if (adreno8_hfi_poll()) adreno8_speed_tick();
			else adreno8_speed_asked = 1;
		}
		return;
	}
	if (adreno8_speed_ticked == 0 || adreno8_speed_ticked > now) {
		return;
	}
	absolutetime_to_nanoseconds(now - touched, &touch_age);
	/* Use the gap between touch delivery and the first submit for the HFI
	 * exchange. The normal governor rechecks touch, EOP, CX and temperature. */
	bool boost = touched && touch_age < (uint64_t)adreno8_touch_ms * 1000000;
	if (speed_vote.request || speed_pending || (boost && adreno8_speed_now < adreno8_speed_asked)) {
		adreno8_speed_tick();
		return;
	}
	if (boost || adreno8_speed_now <= 1) return;
	absolutetime_to_nanoseconds(now - adreno8_speed_ticked, &idle);
	if (idle >= SPEED_DOWN_NS) {
		uint32_t before = adreno8_speed_now;

		adreno8_speed_tick();
		if (adreno8_speed_now < before) {
			printf("adreno8: idle GPU speed %u -> %u MHz\n", adreno8_gx_hz[before] / 1000000,
			    adreno8_gx_hz[adreno8_speed_now] / 1000000);
		}
	}
}
