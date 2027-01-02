/* SPDX-License-Identifier: MIT */
/* The ADSP battery worker owns cadence requests. The SN28 worker is the
 * only writer of gauge snapshots and remains the only gauge bus user. */
enum { SN28_SAMPLE_PERIOD_MS = 5000, SN28_UFCS_SAMPLE_PERIOD_MS = 500 };

static LCK_GRP_DECLARE(sn28_sample_group, "ace6-sn28-sample");
static LCK_MTX_DECLARE(sn28_sample_lock, &sn28_sample_group);
static struct ace6_charge_gauge sn28_charge_sample;
static uint64_t sn28_charge_epoch;
static bool sn28_charge_valid;
/* Odd generations identify active requests. Even generations use normal cadence. */
static _Atomic uint64_t sn28_sample_epoch;

uint64_t
ace6_sn28_ufcs_begin_sampling(void)
{
	uint64_t epoch = sn28_sample_epoch;
	if (!sn28_live || sn28_stop_requested || (epoch & 1)) return 0;
	sn28_sample_epoch = ++epoch;
	thread_wakeup((event_t)&sn28_sample_epoch);
	return epoch;
}

void
ace6_sn28_ufcs_end_sampling(uint64_t request)
{
	if (!(request & 1) || request != sn28_sample_epoch) return;
	sn28_sample_epoch = request + 1;
	thread_wakeup((event_t)&sn28_sample_epoch);
}

static bool
sn28_copy_charge_sample(uint64_t request, struct ace6_charge_gauge *sample)
{
	lck_mtx_lock(&sn28_sample_lock);
	/* A caller's earlier clock reading can precede a newly published sample. */
	uint64_t now_ns;
	absolutetime_to_nanoseconds(mach_absolute_time(), &now_ns);
	uint64_t now_ms = now_ns / NSEC_PER_MSEC;
	uint64_t sampled_ms = sn28_charge_sample.sampled_ms;
	uint64_t max_age = request ? ACE6_SN28_UFCS_MAX_AGE_MS : 5999;
	bool fresh = sn28_charge_valid && now_ms >= sampled_ms && now_ms - sampled_ms <= max_age;
	if (request) {
		fresh = fresh && !sn28_stop_requested && request == sn28_sample_epoch && request == sn28_charge_epoch;
	}
	if (fresh) *sample = sn28_charge_sample;
	lck_mtx_unlock(&sn28_sample_lock);
	return fresh;
}

bool
ace6_sn28_charge_snapshot(struct ace6_charge_gauge *sample)
{
	return sn28_copy_charge_sample(0, sample);
}

bool
ace6_sn28_ufcs_snapshot(uint64_t request, struct ace6_charge_gauge *sample)
{
	return (request & 1) && sn28_copy_charge_sample(request, sample);
}

static void
sn28_record_charge_sample(const struct xg_pack *sample, uint64_t sampled_at, bool verified, uint64_t epoch)
{
	lck_mtx_lock(&sn28_sample_lock);
	sn28_charge_valid = sample != NULL;
	if (sample) {
		uint64_t ns;
		absolutetime_to_nanoseconds(sampled_at, &ns);
		sn28_charge_epoch = epoch;
		sn28_charge_sample = (struct ace6_charge_gauge){
			.sampled_ms = ns / NSEC_PER_MSEC,
			.temperature_centi = sample->temperature_centi,
			.cell_min_mv = sample->cell_mv[0] < sample->cell_mv[1] ?
			    sample->cell_mv[0] : sample->cell_mv[1],
			.cell_max_mv = sample->cell_mv[0] > sample->cell_mv[1] ?
			    sample->cell_mv[0] : sample->cell_mv[1],
			.soc = sample->soc,
			.cycles = sample->cycles,
			.current_ua = sample->current_ua,
			.pack_verified = verified,
		};
	}
	lck_mtx_unlock(&sn28_sample_lock);
}

static void
sn28_wait_next(uint64_t sampled_epoch, uint32_t usb_generation, uint64_t normal_period, uint64_t ufcs_period)
{
	uint64_t completed_at = mach_absolute_time();
	while (!sn28_stop_requested && usb_generation == ace6_battery_usb_generation()) {
		uint64_t epoch = sn28_sample_epoch;
		bool fast = (epoch & 1) != 0;
		if (fast && epoch != sampled_epoch) return;
		uint64_t deadline = completed_at + (fast ? ufcs_period : normal_period);
		if (mach_absolute_time() >= deadline) return;
		assert_wait_deadline((event_t)&sn28_sample_epoch, THREAD_UNINT, deadline);
		/* Recheck both publishers after arming the event. A cadence release
		 * extends this wait instead of issuing another gauge transaction. */
		if (!sn28_stop_requested && epoch == sn28_sample_epoch && usb_generation == ace6_battery_usb_generation())
			thread_block(THREAD_CONTINUE_NULL);
		else clear_wait(current_thread(), THREAD_AWAKENED);
	}
}
