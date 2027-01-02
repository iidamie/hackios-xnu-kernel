/* SPDX-License-Identifier: MIT */
/* UFCS qualification keeps the buck suspended through verified 5 V handoff. */
enum {
	UFCS_EVENT_MS = 120, UFCS_REPLY_MS = 2500,
	UFCS_EMARK_EVENT_MS = 600, UFCS_POWER_EVENT_MS = 200,
	UFCS_PROVIDER_MS = 20000, UFCS_PROVIDER_POLL_MS = 50,
	UFCS_EXIT_POLLS = 30, UFCS_EXIT_POLL_MS = 20, UFCS_EXIT_SETTLE_MS = 300,
	UFCS_ADSP_PDO_SETTLE_MS = 100, UFCS_BYPASS_PROBE_MS = 10000, UFCS_BYPASS_GAUGE_WAIT_MS = 1000,
};

static void
battery_ufcs_wait_notice(enum battery_ufcs_phase phase, uint64_t now, unsigned timeout_ms)
{
	battery.ufcs.phase = phase;
	battery.ufcs.deadline_ms = now + timeout_ms;
}

static void
battery_ufcs_advance(enum battery_ufcs_phase phase, uint64_t due)
{
	battery.ufcs.phase = phase;
	battery.ufcs.due_ms = due;
	battery.ufcs.deadline_ms = due + UFCS_REPLY_MS;
}

static bool
battery_ufcs_reading_source(enum battery_ufcs_phase phase)
{
	return phase == BATT_UFCS_PDO_SOURCE_LOW || phase == BATT_UFCS_PDO_SOURCE_HIGH;
}

static void
battery_ufcs_restart_source(void)
{
	struct battery_ufcs *ufcs = &battery.ufcs;
	ufcs->source_low = 0;
	ufcs->source = (struct ace6_ufcs_source_info){ 0 };
	ufcs->source_epoch = (struct ace6_ufcs_input_epoch){ 0 };
	ufcs->source_started_ms = 0;
	ufcs->response_ready = false;
	ufcs->phase = BATT_UFCS_PDO_SOURCE_LOW;
	ufcs->deadline_ms = ufcs->source_deadline_ms;
}

static void
battery_ufcs_begin_source(uint64_t due)
{
	struct battery_ufcs *ufcs = &battery.ufcs;
	ufcs->source_deadline_ms = due + ACE6_UFCS_MONITOR_MS;
	if (ufcs->pdo.refresh_needed && ufcs->source_deadline_ms > ufcs->pdo.send_deadline / 1000)
		ufcs->source_deadline_ms = ufcs->pdo.send_deadline / 1000;
	battery_ufcs_restart_source();
	ufcs->due_ms = due;
}

static bool
battery_ufcs_source_fresh(const struct battery_ufcs *ufcs, uint64_t now)
{
	return ufcs->source.mv && ufcs->source_started_ms <= now &&
	    now - ufcs->source_started_ms <= ACE6_UFCS_MONITOR_MS;
}

static bool
battery_ufcs_source_port_current(const struct battery_ufcs *ufcs)
{
	struct ace6_ufcs_input_epoch epoch;
	return !ace6_adsp_pmic_ufcs_input_epoch(&ufcs->session, &epoch) &&
	    ace6_ufcs_same_input_epoch(ufcs->source_epoch, epoch);
}

static bool
battery_ufcs_qualify(const struct ace6_wired_input *input, const struct ace6_wired_limits *limits,
    uint64_t now)
{
	if (!battery.ufcs_probe || battery.ufcs.attempted || limits->blocked ||
	    !battery_dcp_type(input->usb_type) || input->usb_subtype != 0) return false;
	int32_t icl = battery.value[ACE6_USB_INPUT_LIMIT];
	if (!battery.policy_enabled_once || battery.policy_stopped ||
	    battery.value[ACE6_BATT_CHG_EN] != 1 || icl <= 0 || icl > 500000) return true;
	battery.ufcs = (struct battery_ufcs){ .attempted = true };
	ace6_adsp_pmic_take_ufcs_notices(&battery.ufcs.session);
	battery_ufcs_advance(BATT_UFCS_CHECK_IDLE, now);
	return true;
}

static void
battery_ufcs_release_gauge(void)
{
	if (!battery.ufcs.gauge_request) return;
	ace6_sn28_ufcs_end_sampling(battery.ufcs.gauge_request);
	battery.ufcs.gauge_request = 0;
	battery.ufcs.gauge_deadline_ms = 0;
}

static void battery_ufcs_stop_owned(uint64_t now, bool final_attempt);

static unsigned
battery_ufcs_end(uint64_t now, int error)
{
	struct battery_ufcs *ufcs = &battery.ufcs;
	battery_ufcs_release_gauge();
	ufcs->source_low = 0;
	ufcs->source = (struct ace6_ufcs_source_info){ 0 };
	ufcs->source_epoch = (struct ace6_ufcs_input_epoch){ 0 };
	ufcs->source_started_ms = 0;
	ufcs->source_deadline_ms = 0;
	ufcs->pdo_valid_through_ms = 0;
	ufcs->response_ready = false;
	ufcs->input_waiting = false;
	ufcs->input_deadline_ms = 0;
	if (ufcs->notices & ACE6_UFCS_ATTACHMENT_CHANGED) battery_forget_wired_attachment();
	if (battery.ufcs_auth) {
		battery_ufcs_provider_clear(false);
		ace6_ufcs_clear(&ufcs->provider, sizeof(ufcs->provider));
	}
	if (error) hakios_tl("ace6-battery: UFCS phase=%u error=%d\n", ufcs->phase, error);
	/* Do not leave the physical output energized while handing off to GLINK. */
	if (ufcs->owns_pump) battery_ufcs_stop_owned(battery_now_ms(), false);
	if (ufcs->owns_session || ufcs->owns_pump) {
		bool retry = ufcs->phase >= BATT_UFCS_EXIT_STOP_PUMP;
		enum battery_ufcs_phase phase = ufcs->owns_pump ? BATT_UFCS_EXIT_STOP_PUMP : BATT_UFCS_EXIT_CHECK;
		ufcs->exit_polls = 0;
		ufcs->exit_sent = false;
		ufcs->idle_session = (struct ace6_ufcs_session_id){ 0 };
		battery_ufcs_advance(phase, retry ? now + BATT_PERIOD_MS : now);
		return UFCS_EXIT_POLL_MS;
	}
	if (ufcs->foreign_session) {
		ufcs->idle_session = (struct ace6_ufcs_session_id){ 0 };
		battery_ufcs_advance(BATT_UFCS_CHECK_IDLE, now + BATT_PERIOD_MS);
		return UFCS_EXIT_POLL_MS;
	}
	if (ufcs->buck_suspend_queued) {
		/* Leave the suspend in force until the ordinary policy can
		 * requalify the attachment and run its complete start plan. */
		battery.policy_stopped = true;
		battery.aicl_valid = false;
		ufcs->buck_suspend_queued = false;
	}
	ufcs->phase = BATT_UFCS_IDLE;
	battery_restart(now);
	return 0;
}

static bool
battery_ufcs_safe(void)
{
	struct ace6_charge_gauge gauge;
	return battery_connector_safe(ace6_usbtemp_snapshot()) && battery_discharge_safe() &&
	    ace6_sn28_charge_snapshot(&gauge) && gauge.pack_verified;
}

static int
battery_ufcs_verify_inputs(void)
{
	struct ace6_charge_gauge gauge;
	const struct ace6_ufcs_btb_sample btb = ace6_usbtemp_btb_snapshot();
	/* Evaluate the BTB timestamp after copying the ADC worker's sample. */
	uint64_t now = battery_now_ms();
	/* This stage only covers original Oplus adapters. Use the stock SOC
	 * admission ceiling and a fresh, cool three-channel BTB sample. */
	if (!ace6_sn28_charge_snapshot(&gauge) || !gauge.pack_verified ||
	    gauge.soc < 0 || gauge.soc > 90) return EPERM;
	if (!ace6_ufcs_btb_fresh(&btb, now)) return EAGAIN;
	return ace6_ufcs_btb_hot(&btb) ? EPERM : 0;
}

static int
battery_ufcs_pump_idle(bool *idle)
{
	if (battery.ufcs_auth) return ace6_sc8517_read_idle(idle);
	bool enabled;
	int error = ace6_sc8517_read_enabled(&enabled);
	if (!error) *idle = !enabled;
	return error;
}

static bool
battery_ufcs_attachment_ok(void)
{
	struct ace6_ufcs_session_id live;
	battery.ufcs.notices |= ace6_adsp_pmic_take_ufcs_notices(&live);
	return battery_check_notice() && ace6_ufcs_same_session(battery.ufcs.session, live) &&
	    !(battery.ufcs.notices & ACE6_UFCS_SESSION_ABORT) && battery_ufcs_safe();
}

static void
battery_ufcs_read_exit_input(uint64_t now)
{
	battery.ufcs.notices &= ~ACE6_UFCS_ATTACHMENT_CHANGED;
	battery_ufcs_advance(BATT_UFCS_EXIT_INPUT, now);
}

static void
battery_ufcs_stop_owned(uint64_t now, bool final_attempt)
{
	struct battery_ufcs *ufcs = &battery.ufcs;
	battery_ufcs_release_gauge();
	if (!ufcs->owns_pump || (!final_attempt && now < ufcs->pump_retry_ms)) return;
	/* SC8517 is AP-owned hardware on SE8. Stop it even if GLINK is
	 * unavailable or still holds an unrelated in-flight reply. */
	ufcs->pump_stop_requested = true;
	if (ufcs->pump_monitor.active) ace6_ufcs_monitor_stop(&ufcs->pump_monitor);
	int error = ace6_sc8517_shutdown_owned(&ufcs->owns_pump);
	if (error) {
		ufcs->pump_retry_ms = battery_now_ms() + ACE6_UFCS_MONITOR_MS;
		hakios_tl("ace6-battery: UFCS pump shutdown error=%d still_owned=%u\n",
		    error, (unsigned)ufcs->owns_pump);
	} else hakios_tl("ace6-battery: UFCS SC8517 MOS off and watchdog disabled\n");
}

#include "ace6_ufcs_pump.inc"

/* Revalidate through the same PMIC slot between normal phase requests. A
 * completed phase response remains held until the current sink is known. */
static int
battery_ufcs_check_input(uint64_t now, const struct ace6_ufcs_session_id *live, bool sink)
{
	struct battery_ufcs *ufcs = &battery.ufcs;
	unsigned query;
	int error = ace6_adsp_pmic_ufcs_input(live, sink, &query);
	if (error != EAGAIN) {
		ufcs->input_deadline_ms = 0;
		return error;
	}
	if (!ufcs->input_deadline_ms) ufcs->input_deadline_ms = now + UFCS_REPLY_MS;
	if (now >= ufcs->input_deadline_ms) return ETIMEDOUT;
	error = ace6_adsp_pmic_send_in_session(query, live);
	if (error) return error;
	ufcs->request_session = *live;
	ufcs->input_waiting = true;
	return EAGAIN;
}

static unsigned
battery_ufcs_bypass_step(void)
{
	struct battery_ufcs *ufcs = &battery.ufcs;
	struct ace6_charge_gauge gauge;
	bool fresh = ace6_sn28_ufcs_snapshot(ufcs->gauge_request, &gauge);
	uint64_t now = battery_now_ms();
	if (now >= ufcs->ramp_deadline_ms || (ufcs->gauge_deadline_ms && now >= ufcs->gauge_deadline_ms))
		return battery_ufcs_end(now, ETIMEDOUT);
	if (!battery_ufcs_attachment_ok() || (ufcs->notices & ACE6_UFCS_STOP_PUMP) || !ufcs->gauge_request)
		return battery_ufcs_end(now, ECANCELED);
	if (!fresh) {
		if (!ufcs->gauge_deadline_ms) ufcs->gauge_deadline_ms = now + UFCS_BYPASS_GAUGE_WAIT_MS;
		ufcs->phase = BATT_UFCS_BYPASS_WAIT_GAUGE;
		return 10;
	}
	if (!gauge.pack_verified) return battery_ufcs_end(now, EPERM);
	if (ufcs->phase == BATT_UFCS_BYPASS_WAIT_GAUGE || !battery_ufcs_source_fresh(ufcs, now) ||
	    !battery_ufcs_source_port_current(ufcs)) {
		/* Reacquire source and rail measurements after waiting for the gauge
		 * or if a delayed independent readback aged out the source sample. */
		battery_ufcs_begin_source(now);
		return 10;
	}
	uint32_t target_mv = ace6_ufcs_bypass_start_mv(gauge.cell_max_mv);
	uint32_t applied_mv = ufcs->pdo.acknowledged.mv;
	struct ace6_ufcs_request next;
	enum ace6_ufcs_start_action action = ace6_ufcs_bypass_track(&ufcs->caps,
	    gauge.cell_max_mv, ufcs->pdo_vbus_uv / 1000, applied_mv, ACE6_UFCS_START_MA, &next);
	hakios_tl("ace6-battery: UFCS BYPASS PDO_mV=%u VBUS_uV=%d target_mV=%u next_mV=%u "
	    "source_mV=%u source_mA=%u source_age_ms=%llu gauge_age_ms=%llu\n",
	    applied_mv, ufcs->pdo_vbus_uv, target_mv, next.mv, ufcs->source.mv, ufcs->source.ma,
	    (unsigned long long)(now - ufcs->source_started_ms), (unsigned long long)(now - gauge.sampled_ms));
	if (action == ACE6_UFCS_START_ENABLE_PUMP) {
		if (battery.ufcs_pump_probe) return battery_ufcs_start_pump();
		/* This is a read-only check of the inputs needed at pump entry.
		 * The board ADC channels cannot stand in for fitted shell_back. */
		hakios_tl("ace6-battery: UFCS BYPASS voltage verified with MOS off gauge_centi=%d "
		    "cell_min_mV=%d cell_max_mV=%d temperature_input=%s\n",
		    gauge.temperature_centi, gauge.cell_min_mv, gauge.cell_max_mv,
		    gauge.temperature_centi / 10 <= ACE6_UFCS_SHELL_ENTRY_DECIC ? "sn28" : "shell-policy-unverified");
		return battery_ufcs_end(now, 0);
	}
	if (action != ACE6_UFCS_START_ADJUST) return battery_ufcs_end(now, ERANGE);
	if (!ace6_adsp_pmic_ufcs_begin_pdo(&ufcs->pdo, ufcs->session, &ufcs->caps, next))
		return battery_ufcs_end(now, EACCES);
	const uint64_t source_expiry = ufcs->source_started_ms + ACE6_UFCS_MONITOR_MS;
	const uint64_t gauge_expiry = gauge.sampled_ms + ACE6_SN28_UFCS_MAX_AGE_MS;
	ufcs->pdo_valid_through_ms = source_expiry < gauge_expiry ? source_expiry : gauge_expiry;
	ufcs->gauge_deadline_ms = 0;
	battery_ufcs_advance(BATT_UFCS_PDO_REQUEST, now);
	return 10;
}

static int
battery_ufcs_confirm_buck(bool trace)
{
	uint8_t control;
	int error = ace6_buck_input_control(&control);
	if (error) {
		hakios_tl("ace6-battery: UFCS buck input PMIH010X read error=%d\n", error);
		return error;
	}
	bool suspended = (control & ACE6_BUCK_USB_SUSPEND) != 0;
	if (trace || !suspended)
		hakios_tl("ace6-battery: UFCS buck input PMIH010X 0x2564=%#x\n", (unsigned)control);
	return suspended ? 0 : EBUSY;
}

static unsigned
battery_ufcs_poll_pdo(uint64_t now, bool abort_probe)
{
	struct battery_ufcs *ufcs = &battery.ufcs;
	bool waiting_to_send = ufcs->pdo.phase == UFCS_PDO_WAIT_READY;
	bool ramp = battery.ufcs_bypass_probe && ufcs->pdo.acknowledged.mv;
	bool loaded = battery.ufcs_current_probe && (ufcs->owns_pump || ufcs->pump_stop_requested);
	const struct ace6_ufcs_request previous = ufcs->pdo.acknowledged;
	uint32_t ceiling_ma = ACE6_UFCS_START_MA;
	int buck_error = 0;
	/* A latched cancellation only needs to drain the outstanding ACK. */
	if (!abort_probe && !ufcs->pdo.cancelled)
		buck_error = battery_ufcs_confirm_buck(waiting_to_send &&
		    ace6_adsp_pmic_ufcs_power_ready(&ufcs->session));
	if (loaded && !abort_probe && !buck_error && !ufcs->pdo.cancelled) {
		int error = battery_ufcs_revalidate_loaded_pdo(&ceiling_ma);
		if (error == ESTALE && waiting_to_send) {
			ufcs->pdo.refresh_needed = true;
			battery_ufcs_begin_source(battery_now_ms());
			return 10;
		}
		abort_probe = error != 0;
	} else if (ramp && !abort_probe && !buck_error && !ufcs->pdo.cancelled) {
		/* A newer SN28 publication can withdraw the previous plan before
		 * its timestamp expires. Recompute against the same settled rail.
		 * After a write, changing the plan requires exit and readback. */
		struct ace6_charge_gauge gauge;
		struct ace6_ufcs_request next;
		bool current = ace6_sn28_ufcs_snapshot(ufcs->gauge_request, &gauge) && gauge.pack_verified &&
		    gauge.soc >= 0 && gauge.soc <= 90 &&
		    ace6_ufcs_bypass_track(&ufcs->caps, gauge.cell_max_mv, ufcs->pdo_vbus_uv / 1000,
		    ufcs->pdo.acknowledged.mv, ACE6_UFCS_START_MA, &next) == ACE6_UFCS_START_ADJUST &&
		    next.mv == ufcs->pdo.request.mv && next.ma == ufcs->pdo.request.ma;
		if (!current) {
			if (waiting_to_send) ufcs->pdo.refresh_needed = true;
			else abort_probe = true;
		}
	}
	if (loaded && (abort_probe || buck_error)) battery_ufcs_stop_owned(battery_now_ms(), false);
	int error = ace6_adsp_pmic_ufcs_poll_pdo(&ufcs->pdo, ufcs->session,
	    abort_probe || buck_error ? 0 : ceiling_ma, ramp ? ufcs->pdo_valid_through_ms : UINT64_MAX,
	    ramp ? &ufcs->source_epoch : NULL);
	if (error == ESTALE) {
		battery_ufcs_begin_source(battery_now_ms());
		return 10;
	}
	if (ramp && !loaded && waiting_to_send && ufcs->pdo.phase == UFCS_PDO_WAIT_VOLTAGE_ACK) {
		ufcs->last_pdo_mv = ufcs->pdo.acknowledged.mv;
		ufcs->last_pdo_vbus_uv = ufcs->pdo_vbus_uv;
	}
	if (error == EAGAIN) return 10;
	if (error == ECANCELED && buck_error) error = buck_error;
	if (error) return battery_ufcs_end(now, error);
	/* Changes to the 4 A hold belong to the fully acknowledged pair.
	 * An expired READY or a failed half-write must leave ownership of
	 * the fast ADSP period with the ordinary shutdown path. */
	if (loaded && ufcs->sm_period_owned && previous.ma == ACE6_UFCS_IMPEDANCE_CHECK_MA &&
	    ufcs->pdo.acknowledged.ma < ACE6_UFCS_IMPEDANCE_CHECK_MA)
		ufcs->impedance_interrupted = true;
	hakios_tl("ace6-battery: UFCS PDO voltage and current acknowledged mV=%u mA=%u\n",
	    ufcs->pdo.acknowledged.mv, ufcs->pdo.acknowledged.ma);
	unsigned settle_ms = battery.ufcs_bypass_probe ? UFCS_ADSP_PDO_SETTLE_MS : 0;
	if (loaded) settle_ms = previous.mv != ufcs->pdo.acknowledged.mv ?
	    UFCS_PUMP_START_SETTLE_MS : ACE6_UFCS_CURRENT_STEP_MS;
	battery_ufcs_begin_source(battery_now_ms() + settle_ms);
	return 10;
}

static unsigned
battery_poll_ufcs(uint64_t now, bool stopping)
{
	struct battery_ufcs *ufcs = &battery.ufcs;
	bool connected = battery_check_notice();
	struct ace6_ufcs_session_id live;
	ufcs->notices |= ace6_adsp_pmic_take_ufcs_notices(&live);
	bool exiting = ufcs->phase >= BATT_UFCS_EXIT_STOP_PUMP;
	bool reading_source = battery_ufcs_reading_source(ufcs->phase);
	bool source_expired = reading_source && now >= ufcs->deadline_ms;
	bool abort_probe = false;
	if (!exiting && !ufcs->foreign_session) {
		const struct ace6_ufcs_btb_sample btb = ace6_usbtemp_btb_snapshot();
		bool was_tripped = ufcs->btb.tripped;
		bool fresh_btb = ace6_ufcs_btb_observe(&ufcs->btb, &btb, battery_now_ms());
		if (!was_tripped && ufcs->btb.tripped) hakios_tl("ace6-battery: UFCS BTB protection tripped\n");
		const char *abort_reason = NULL;
		if (ufcs->pump_stop_requested || stopping) abort_reason = "shutdown";
		else if ((ufcs->owns_pump || (battery.ufcs_initial_pdo && ufcs->owns_session)) &&
		    (ufcs->notices & ACE6_UFCS_STOP_PUMP)) abort_reason = "firmware pump stop";
		else if (!connected) abort_reason = "PMIC channel offline";
		else if (!ace6_ufcs_same_session(ufcs->session, live)) abort_reason = "session changed";
		else if (!battery_ufcs_safe()) abort_reason = "charging protection";
		else if (ufcs->notices & ACE6_UFCS_SESSION_ABORT) abort_reason = "firmware notice";
		else if (ufcs->btb.tripped || (ufcs->owns_pump && !fresh_btb)) abort_reason = "BTB protection";
		else if (battery.ufcs_initial_pdo && ufcs->phase >= BATT_UFCS_PDO_CHECK_MOISTURE &&
		    battery_ufcs_verify_inputs())
			abort_reason = "initial PDO protection";
		else if (battery.ufcs_pump_probe && ufcs->owns_pump)
			abort_reason = battery_ufcs_pump_stop_reason(now);
		else if (ufcs->ramp_deadline_ms && now >= ufcs->ramp_deadline_ms)
			abort_reason = "BYPASS probe deadline";
		else if (ufcs->pdo.refresh_needed && now >= ufcs->pdo.send_deadline / 1000)
			abort_reason = "PDO readiness deadline during measurement refresh";
		else if (ufcs->gauge_deadline_ms && now >= ufcs->gauge_deadline_ms)
			abort_reason = "BYPASS gauge deadline";
		else if (ufcs->ramp_deadline_ms && !ufcs->gauge_request)
			abort_reason = "BYPASS gauge sampling withdrawn";
		else if (battery.ufcs_initial_pdo && ufcs->phase > BATT_UFCS_PDO_REQUEST &&
		    battery_ufcs_confirm_buck(false))
			abort_reason = "buck input no longer suspended";
		abort_probe = abort_reason != NULL;
		if (abort_probe && (ufcs->phase == BATT_UFCS_PROVIDER || ufcs->ramp_deadline_ms ||
		    (ufcs->owns_pump && !ufcs->pump_stop_requested)))
			hakios_tl("ace6-battery: UFCS phase=%u cancelled by %s, notices=%#x\n",
			    ufcs->phase, abort_reason, ufcs->notices);
	}
	if (exiting || abort_probe) battery_ufcs_stop_owned(now, false);
	if (ufcs->input_waiting) {
		struct ace6_pmic_sample input;
		int error = ace6_adsp_pmic_result_in_session(&input, &ufcs->request_session);
		if (error == EAGAIN && !source_expired && now < ufcs->input_deadline_ms) return 10;
		ufcs->input_waiting = false;
		if (error && error != EPROTO && error != ECANCELED) ace6_adsp_pmic_reconnect();
		ufcs->notices |= ace6_adsp_pmic_take_ufcs_notices(&live);
		if (ufcs->owns_pump && (ufcs->notices & ACE6_UFCS_STOP_PUMP)) {
			battery_ufcs_stop_owned(now, false);
			abort_probe = true;
		}
		if (!error && !ace6_ufcs_same_session(ufcs->request_session, live)) error = ECANCELED;
		if (error) {
			if (ufcs->phase <= BATT_UFCS_CHECK_MOS) ufcs->foreign_session = true;
			return battery_ufcs_end(now, error == EAGAIN ? ETIMEDOUT : error);
		}
	}
	/* A queued PDO SET owns the PMIC slot until its ACK drains or the
	 * transport is retired. Protection and input queries use it afterward. */
	if (ufcs->phase == BATT_UFCS_PDO_REQUEST &&
	    (abort_probe || ace6_ufcs_pdo_ack_pending(&ufcs->pdo)))
		return battery_ufcs_poll_pdo(now, abort_probe);
	bool set = ufcs->phase == BATT_UFCS_START || ufcs->phase == BATT_UFCS_EXIT ||
	    ufcs->phase == BATT_UFCS_PDO_SUSPEND_BUCK || ufcs->phase == BATT_UFCS_PUMP_SM_PERIOD ||
	    ufcs->phase == BATT_UFCS_EXIT_SM_PERIOD;
	if (ufcs->waiting) {
		int error;
		ufcs->response = (struct ace6_pmic_sample){ 0 };
		ufcs->verdict = ACE6_UFCS_NO_VERDICT;
		if (ufcs->phase == BATT_UFCS_PROVISION || ufcs->phase == BATT_UFCS_VERIFY)
			error = ace6_adsp_pmic_ufcs_auth_result(ufcs->phase == BATT_UFCS_VERIFY ? &ufcs->verdict : NULL,
			    &ufcs->request_session);
		else
			error = ace6_adsp_pmic_result_in_session(set ? NULL : &ufcs->response, &ufcs->request_session);
		if (error == EAGAIN && now < ufcs->deadline_ms) return 10;
		ufcs->waiting = false;
		if (error) {
			if (error != EPROTO && error != ECANCELED) ace6_adsp_pmic_reconnect();
			if (ufcs->phase == BATT_UFCS_CHECK_IDLE || ufcs->phase == BATT_UFCS_CHECK_MOS) {
				/* Missing readback cannot establish that the buck path
				 * is free to resume on this attachment. */
				ufcs->foreign_session = true;
			}
			ufcs->notices |= ace6_adsp_pmic_take_ufcs_notices(&live);
			if (error == ECANCELED && ufcs->phase == BATT_UFCS_START) now += UFCS_EVENT_MS;
			return battery_ufcs_end(now, error == EAGAIN ? ETIMEDOUT : error);
		}
		ufcs->response_ready = true;
		if (ufcs->phase == BATT_UFCS_START) ufcs->deadline_ms = now + UFCS_EVENT_MS;
	}
	if (reading_source && battery_now_ms() >= ufcs->deadline_ms)
		return battery_ufcs_end(now, ETIMEDOUT);
	if (ufcs->response_ready) {
		ufcs->notices |= ace6_adsp_pmic_take_ufcs_notices(&live);
		if (!exiting && ufcs->owns_pump && (ufcs->notices & ACE6_UFCS_STOP_PUMP)) {
			battery_ufcs_stop_owned(now, false);
			abort_probe = true;
		}
		if (ufcs->phase >= BATT_UFCS_PDO_CHECK_MOISTURE && !exiting &&
		    (ufcs->notices & ACE6_UFCS_STOP_PUMP)) abort_probe = true;
		if (!ace6_ufcs_same_session(ufcs->request_session, live)) {
			if (ufcs->phase == BATT_UFCS_CHECK_IDLE || ufcs->phase == BATT_UFCS_CHECK_MOS)
				ufcs->foreign_session = true;
			return battery_ufcs_end(ufcs->phase == BATT_UFCS_START ? now + UFCS_EVENT_MS : now, ECANCELED);
		}
		if (!exiting && !ufcs->foreign_session && !ace6_ufcs_same_session(ufcs->session, live))
			abort_probe = true;
		if (ufcs->phase >= BATT_UFCS_EXIT_INPUT && (ufcs->notices & ACE6_UFCS_ATTACHMENT_CHANGED))
			return battery_ufcs_end(now, ECANCELED);
		if (abort_probe && ufcs->phase != BATT_UFCS_CHECK_IDLE && ufcs->phase != BATT_UFCS_CHECK_MOS) {
			/* Acknowledged START can still be establishing the session. */
			return battery_ufcs_end(ufcs->phase == BATT_UFCS_START ? now + UFCS_EVENT_MS : now, ECANCELED);
		}
	}
	if (!stopping && !ufcs->owns_pump && !ufcs->waiting && !ufcs->input_waiting &&
	    !ace6_ufcs_pdo_ack_pending(&ufcs->pdo) && !battery.protection.applied &&
	    battery_start_usb_protection(false)) return 10;
	bool check_sink = !exiting && !ufcs->foreign_session && !abort_probe &&
	    (ufcs->phase > BATT_UFCS_CHECK_MOS ||
	    (ufcs->phase == BATT_UFCS_CHECK_MOS && ufcs->response_ready && ufcs->response.value == 0));
	if (check_sink) {
		int error = battery_ufcs_check_input(now, &live, true);
		if (error == EAGAIN) {
			/* A port recheck makes both words of the source sample stale.
			 * Keep the original deadline when restarting on the same sink. */
			if (reading_source) battery_ufcs_restart_source();
			/* A notice can supersede voltage confirmation.
			 * Take a new sample after input requalification. */
			if (ufcs->phase == BATT_UFCS_PROBE_VBUS || ufcs->phase == BATT_UFCS_PDO_VERIFY_VBUS)
				ufcs->response_ready = false;
			if (ufcs->phase == BATT_UFCS_PDO_VERIFY_VBUS || ufcs->phase == BATT_UFCS_PDO_VERIFY_MOS) {
				if (battery.ufcs_bypass_probe) battery_ufcs_begin_source(now);
				else battery_ufcs_restart_source();
			}
			if (battery.ufcs_bypass_probe && ufcs->phase == BATT_UFCS_PDO_REQUEST &&
			    ufcs->pdo.phase == UFCS_PDO_WAIT_READY && ufcs->pdo.acknowledged.mv) {
				ufcs->pdo.refresh_needed = true;
				battery_ufcs_begin_source(now);
			}
			return 10;
		}
		if (error) {
			if (ufcs->phase == BATT_UFCS_CHECK_MOS) ufcs->foreign_session = true;
			return battery_ufcs_end(now, error);
		}
	}
	if (ufcs->phase == BATT_UFCS_EXIT_VBUS) {
		/* Re-read the pair if a notice invalidated the input snapshot
		 * between the input and voltage reads. */
		int error = ace6_adsp_pmic_ufcs_input(&live, false, NULL);
		if (error == EAGAIN) {
			ufcs->response_ready = false;
			battery_ufcs_read_exit_input(now);
			return 10;
		}
		if (error) return battery_ufcs_end(now, error);
	}
	if (!abort_probe && ufcs->phase >= BATT_UFCS_PDO_SOURCE_HIGH && ufcs->phase <= BATT_UFCS_PDO_VERIFY_MOS &&
	    !battery_ufcs_source_port_current(ufcs)) {
		/* A refresh can arrive and be requalified on the same attachment.
		 * The previous input epoch still cannot contribute to this group. */
		if (reading_source || !battery.ufcs_bypass_probe) battery_ufcs_restart_source();
		else battery_ufcs_begin_source(now);
		return 10;
	}
	if (ufcs->response_ready) {
		ufcs->response_ready = false;
		const struct ace6_pmic_sample sample = ufcs->response;
		const enum ace6_ufcs_verdict verdict = ufcs->verdict;
		switch (ufcs->phase) {
		case BATT_UFCS_CHECK_IDLE:
			if (sample.value != 0) {
				/* Keep the buck path at its initial limit while an
				 * existing firmware session still owns DP/DM. */
				if (!ufcs->foreign_session) hakios_tl("ace6-battery: UFCS already active in firmware\n");
				ufcs->foreign_session = true;
				battery_ufcs_advance(BATT_UFCS_CHECK_IDLE, now + BATT_PERIOD_MS);
			} else {
				ufcs->idle_session = live;
				battery_ufcs_advance(BATT_UFCS_CHECK_MOS, now);
			}
			break;
		case BATT_UFCS_CHECK_MOS: {
			if (sample.value != 0) {
				ufcs->foreign_session = true;
				return battery_ufcs_end(now, EBUSY);
			}
			bool idle;
			int pump_error = battery_ufcs_pump_idle(&idle);
			if (pump_error || !idle) {
				if (!ufcs->foreign_session) hakios_tl("ace6-battery: SC8517 idle unconfirmed error=%d\n", pump_error);
				ufcs->foreign_session = true;
				battery_ufcs_advance(BATT_UFCS_CHECK_IDLE, battery_now_ms() + BATT_PERIOD_MS);
				break;
			}
			now = battery_now_ms();
			if (ufcs->foreign_session) {
				battery_ufcs_read_exit_input(now);
				break;
			}
			if (abort_probe || !battery_ufcs_attachment_ok())
				return battery_ufcs_end(now, ECANCELED);
			if (battery.ufcs_auth) {
				ufcs->phase = BATT_UFCS_WAIT_BTB;
				ufcs->deadline_ms = now + ACE6_UFCS_MONITOR_MS;
			} else battery_ufcs_advance(BATT_UFCS_START, now);
			break;
		}
		case BATT_UFCS_PROVISION:
			/* Original HAL supplies the provider material before negotiation.
			 * Its provisioning response cannot authorize an adapter. */
			hakios_tl("ace6-battery: UFCS ADSP provider provisioning acknowledged\n");
			battery_ufcs_advance(BATT_UFCS_START, now);
			break;
		case BATT_UFCS_START:
			ufcs->phase = BATT_UFCS_WAIT_HANDSHAKE;
			break;
		case BATT_UFCS_DEVICE_LOW:
			ufcs->info_low = (uint32_t)sample.value;
			battery_ufcs_advance(BATT_UFCS_DEVICE_HIGH, now);
			break;
		case BATT_UFCS_DEVICE_HIGH: {
			const uint32_t vendor = (uint32_t)sample.value;
			hakios_tl("ace6-battery: UFCS device info=%#llx\n",
			    (unsigned long long)((uint64_t)vendor << 32 | ufcs->info_low));
			if (battery.ufcs_auth && vendor == 0x22d90000u) {
				battery_ufcs_wait_notice(BATT_UFCS_WAIT_VERIFY, now, UFCS_EVENT_MS);
				break;
			}
			ace6_ufcs_clear(&ufcs->provider, sizeof(ufcs->provider));
			battery_ufcs_wait_notice(BATT_UFCS_WAIT_PDO, now, UFCS_EVENT_MS);
			break;
		}
		case BATT_UFCS_VERIFY:
			if (battery_ufcs_verify_inputs()) return battery_ufcs_end(now, EPERM);
			hakios_tl("ace6-battery: UFCS ADSP authentication verdict=%u\n", (unsigned)verdict);
			if (verdict != ACE6_UFCS_VERIFIED) return battery_ufcs_end(now, EACCES);
			/* Match the stock Oplus flow: finish the cable and vendor
			 * queries before starting the PDO-ready timeout. */
			ufcs->verified_adapter = true;
			ufcs->verified_session = live;
			battery_ufcs_wait_notice(BATT_UFCS_WAIT_EMARK, now, UFCS_EMARK_EVENT_MS);
			break;
		case BATT_UFCS_READ_PDO:
			if (sample.value < 1 || sample.value > ACE6_UFCS_PDO_MAX)
				return battery_ufcs_end(now, EPROTO);
			ufcs->caps.pdo_count = sample.value;
			for (int32_t i = 0; i < sample.value; i++) {
				const struct ace6_ufcs_pdo *pdo = &sample.pdo[i];
				ufcs->caps.pdo[i] = *pdo;
				hakios_tl("ace6-battery: UFCS PDO %u mV=%u-%u step=%u mA=%u-%u step=%u\n",
				    (unsigned)pdo->index, pdo->min_mv, pdo->max_mv, (unsigned)pdo->step_mv,
				    pdo->min_ma, pdo->max_ma, (unsigned)pdo->step_ma);
			}
			if (ufcs->verified_adapter)
				battery_ufcs_advance(BATT_UFCS_PROBE_VBUS, now);
			else
				battery_ufcs_wait_notice(BATT_UFCS_WAIT_EMARK, now, UFCS_EMARK_EVENT_MS);
			break;
		case BATT_UFCS_READ_EMARK: {
			uint64_t mark = sample.ufcs_words[0];
			ufcs->caps.emark = mark;
			hakios_tl("ace6-battery: UFCS e-marker type=%u version=%u max_mV=%u max_mA=%u\n",
			    (unsigned)((mark >> 40) & 3), (unsigned)((mark >> 32) & 0xff),
			    (unsigned)((mark >> 16) & 0xffff) * 10, (unsigned)(mark & 0xffff) * 10);
			battery_ufcs_wait_notice(BATT_UFCS_WAIT_POWER, now, UFCS_POWER_EVENT_MS);
			break;
		}
		case BATT_UFCS_READ_POWER:
			if (sample.value < 1 || sample.value > ACE6_UFCS_PDO_MAX)
				return battery_ufcs_end(now, EPROTO);
			ufcs->caps.vendor_limit_ma = ace6_ufcs_vendor_limit(sample.ufcs_words, sample.value);
			for (int32_t i = 0; i < sample.value; i++) {
				uint64_t info = sample.ufcs_words[i];
				hakios_tl("ace6-battery: UFCS vendor power index=%u type=%u max_mV=%u max_mA=%u\n",
				    (unsigned)((info >> 35) & 0x1f), (unsigned)((info >> 32) & 7),
				    (unsigned)((info >> 16) & 0xffff) * 10, (unsigned)(info & 0xffff) * 10);
			}
			if (ufcs->verified_adapter)
				battery_ufcs_wait_notice(BATT_UFCS_WAIT_PDO, now, UFCS_EVENT_MS);
			else
				battery_ufcs_advance(BATT_UFCS_PROBE_VBUS, now);
			break;
		case BATT_UFCS_PROBE_VBUS:
			/* Stock startup uses wired VBUS for VIN. Adapter SOURCE_INFO
			 * is read by the charging monitor after the initial PDO SET. */
			hakios_tl("ace6-battery: UFCS probe VBUS_uV=%d\n", sample.value);
			if (!ace6_wired_5v_rail(sample.value)) return battery_ufcs_end(now, ERANGE);
			battery_ufcs_advance(BATT_UFCS_READ_ADSP_MOS, now);
			break;
		case BATT_UFCS_READ_ADSP_MOS: {
			hakios_tl("ace6-battery: UFCS ADSP MOS=%d verify_ready=%u\n",
			    sample.value, (unsigned)((ufcs->notices & ACE6_UFCS_VERIFY_READY) != 0));
			if (battery.ufcs_auth && sample.value != 0) return battery_ufcs_end(now, EBUSY);
			const struct ace6_ufcs_btb_sample btb = ace6_usbtemp_btb_snapshot();
			if (btb.valid)
				hakios_tl("ace6-battery: UFCS BTB battery_mC=%d usb_mC=%d mos_mC=%d hot=%d\n",
				    btb.battery_mc, btb.usb_mc, btb.mos_mc, ace6_ufcs_btb_hot(&btb));
			else hakios_tl("ace6-battery: UFCS BTB sample unavailable\n");
			const struct ace6_board_thermals board = ace6_usbtemp_board_snapshot();
			if (board.valid)
				hakios_tl("ace6-battery: UFCS PM8550 IIO skin=%d cam_flash=%d wlan=%d pa1=%d rear_tof=%d gpio04=%d\n",
				    board.skin, board.cam_flash, board.wlan, board.pa1, board.rear_tof, board.gpio04);
			else hakios_tl("ace6-battery: UFCS PM8550 IIO sample unavailable\n");
			struct ace6_charge_gauge gauge;
			if (ace6_sn28_charge_snapshot(&gauge)) {
				uint32_t start_mv = ace6_ufcs_bypass_start_mv(gauge.cell_max_mv);
				uint32_t ceiling_ma = ace6_ufcs_source_ceiling_ma(&ufcs->caps,
				    ACE6_UFCS_TARGET_MV, ACE6_UFCS_BOARD_MAX_MA);
				hakios_tl("ace6-battery: UFCS bypass threshold_mV=%u source ceiling_mV=%u ceiling_mA=%u\n",
				    start_mv, ACE6_UFCS_TARGET_MV, ceiling_ma);
			}
			if (!ufcs->verified_adapter) return battery_ufcs_end(now, 0);
			if (battery.ufcs_initial_pdo) {
				struct ace6_ufcs_request initial;
				if (battery_ufcs_verify_inputs() ||
				    !ace6_ufcs_start_request(&ufcs->caps, ACE6_UFCS_START_MIN_MV, ACE6_UFCS_START_MA, &initial))
					return battery_ufcs_end(now, EPERM);
				bool idle;
				int error = battery_ufcs_pump_idle(&idle);
				if (error || !idle) return battery_ufcs_end(now, error ? error : EBUSY);
				battery_ufcs_advance(BATT_UFCS_PDO_CHECK_MOISTURE, now);
			} else battery_ufcs_wait_notice(BATT_UFCS_WAIT_PDO_POWER, now, ACE6_UFCS_POWER_READY_MS);
			break;
		}
		case BATT_UFCS_PDO_CHECK_MOISTURE: {
			if (sample.value != 0) return battery_ufcs_end(now, EPERM);
			uint8_t control;
			int error = ace6_buck_input_control(&control);
			if (error) return battery_ufcs_end(now, error);
			battery_ufcs_advance(BATT_UFCS_PDO_SUSPEND_BUCK, now);
			break;
		}
		case BATT_UFCS_PDO_SUSPEND_BUCK:
			/* Stock votes to suspend the buck before waiting for 0x70. */
			hakios_tl("ace6-battery: UFCS buck input ICL SET 0 acknowledged\n");
			battery_ufcs_wait_notice(BATT_UFCS_WAIT_PDO_POWER, now, ACE6_UFCS_POWER_READY_MS);
			break;
		case BATT_UFCS_PDO_SOURCE_LOW:
			ufcs->source_low = (uint32_t)sample.value;
			ufcs->phase = BATT_UFCS_PDO_SOURCE_HIGH;
			break;
		case BATT_UFCS_PDO_SOURCE_HIGH: {
			struct ace6_ufcs_source_info source = ace6_ufcs_source_info(ufcs->source_low, (uint32_t)sample.value);
			ufcs->source_low = 0;
			hakios_tl("ace6-battery: UFCS SOURCE_INFO mV=%u mA=%u connector_C=%d adapter_C=%d\n",
			    source.mv, source.ma, source.connector_c, source.adapter_c);
			bool rail_ok = ufcs->pdo.acknowledged.mv == ACE6_UFCS_START_MIN_MV ?
			    ace6_wired_5v_rail(source.mv * 1000) : source.mv >= 4300 && source.mv <= ACE6_UFCS_TARGET_MV;
			uint32_t applied_ma = ufcs->owns_pump && battery.ufcs_current_probe ?
			    ufcs->pdo.acknowledged.ma : ACE6_UFCS_START_MA;
			if (!rail_ok || source.ma > applied_ma)
				return battery_ufcs_end(now, ERANGE);
			ufcs->source = source;
			battery_ufcs_advance(BATT_UFCS_PDO_VERIFY_VBUS, now);
			if (ufcs->owns_pump) ufcs->deadline_ms = ufcs->source_deadline_ms;
			break;
		}
		case BATT_UFCS_PDO_VERIFY_VBUS: {
			uint32_t applied_mv = ufcs->pdo.acknowledged.mv;
			hakios_tl("ace6-battery: UFCS independent VBUS_uV=%d PDO_mV=%u\n",
			    sample.value, applied_mv);
			if (applied_mv == ACE6_UFCS_START_MIN_MV ? !ace6_wired_5v_rail(sample.value) :
			    sample.value < 4300000 || sample.value > ACE6_UFCS_TARGET_MV * 1000)
				return battery_ufcs_end(now, ERANGE);
			if (ufcs->owns_pump) {
				ufcs->pdo_vbus_uv = sample.value;
				battery_ufcs_advance(BATT_UFCS_PDO_VERIFY_MOS, now);
				ufcs->deadline_ms = ufcs->source_deadline_ms;
				break;
			}
			/* A successful ACK alone cannot establish that the rail
			 * moved. Abort the unloaded probe on a stale rail. */
			if ((ufcs->last_pdo_mv && applied_mv > ufcs->last_pdo_mv &&
			    sample.value <= ufcs->last_pdo_vbus_uv) ||
			    (applied_mv < ufcs->last_pdo_mv && sample.value >= ufcs->last_pdo_vbus_uv))
				return battery_ufcs_end(now, EIO);
			ufcs->pdo_vbus_uv = sample.value;
			battery_ufcs_advance(BATT_UFCS_PDO_VERIFY_MOS, now);
			break;
		}
		case BATT_UFCS_PDO_VERIFY_MOS: {
			if (ufcs->owns_pump) {
				if (sample.value != 0) return battery_ufcs_end(now, EBUSY);
				return battery_ufcs_sample_pump();
			}
			bool idle;
			int error = battery_ufcs_pump_idle(&idle);
			if (error || !idle || sample.value != 0) return battery_ufcs_end(now, error ? error : EBUSY);
			if (battery.ufcs_bypass_probe) return battery_ufcs_bypass_step();
			if (!battery_ufcs_attachment_ok() || (ufcs->notices & ACE6_UFCS_STOP_PUMP))
				return battery_ufcs_end(now, ECANCELED);
			if (!battery_ufcs_source_fresh(ufcs, battery_now_ms()))
				return battery_ufcs_end(now, ETIMEDOUT);
			if (!battery_ufcs_source_port_current(ufcs)) {
				battery_ufcs_restart_source();
				return 10;
			}
			hakios_tl("ace6-battery: UFCS initial PDO readback verified with MOS off\n");
			return battery_ufcs_end(now, 0);
		}
		case BATT_UFCS_PUMP_SM_PERIOD:
			if (ufcs->impedance_interrupted || ufcs->impedance_samples == ACE6_UFCS_IMPEDANCE_CHECK_SAMPLES) {
				ufcs->sm_period_owned = false;
				ufcs->impedance_complete = !ufcs->impedance_interrupted;
				ufcs->pump_monitor.fast_impedance = false;
				hakios_tl("ace6-battery: UFCS 4 A impedance %s samples=%u limit_mA=%u; ADSP period restored\n",
				    ufcs->impedance_complete ? "qualification" : "interrupted by FCL",
				    ufcs->impedance_samples, ufcs->pump_monitor.impedance_ma);
				if (ufcs->impedance_interrupted) {
					ufcs->impedance_samples = 0;
					ufcs->impedance_interrupted = false;
				}
				battery_ufcs_begin_source(now + ACE6_UFCS_MONITOR_MS);
			} else {
				hakios_tl("ace6-battery: UFCS ADSP state machine period 100 ms acknowledged\n");
				battery_ufcs_advance(BATT_UFCS_PUMP_SETTLE, now + ACE6_UFCS_IMPEDANCE_CHECK_MS);
			}
			break;
		case BATT_UFCS_EXIT_CHECK:
			ufcs->idle_session = live;
			if (sample.value == 0) {
				battery_ufcs_advance(BATT_UFCS_EXIT_MOS, now + UFCS_EXIT_SETTLE_MS);
			} else if (!ufcs->owns_session || !ace6_ufcs_same_session(ufcs->session, live)) {
				return battery_ufcs_end(now, EBUSY);
			} else if (!ufcs->exit_sent) {
				battery_ufcs_advance(BATT_UFCS_EXIT, now);
			} else if (++ufcs->exit_polls == UFCS_EXIT_POLLS) {
				return battery_ufcs_end(now, ETIMEDOUT);
			} else {
				battery_ufcs_advance(BATT_UFCS_EXIT_CHECK, now + UFCS_EXIT_POLL_MS);
			}
			break;
		case BATT_UFCS_EXIT:
			ufcs->exit_sent = true;
			battery_ufcs_advance(BATT_UFCS_EXIT_CHECK, now);
			break;
		case BATT_UFCS_EXIT_MOS:
			/* An early abort may have missed MOS becoming active. Require
			 * an independent off sample on every exit that we own. */
			if (sample.value != 0) return battery_ufcs_end(now, EBUSY);
			battery_ufcs_advance(BATT_UFCS_EXIT_PUMP, now);
			break;
		case BATT_UFCS_EXIT_INPUT:
			ufcs->exit_input_present = sample.value != 0;
			battery_ufcs_advance(BATT_UFCS_EXIT_VBUS, now);
			break;
		case BATT_UFCS_EXIT_VBUS:
			/* The buck policy accepts 4.3-5.5 V. A missing or low
			 * measurement is unsafe while physical input is present. */
			if (sample.value < 0 || sample.value > 5500000 ||
			    (ufcs->exit_input_present && sample.value < 4300000)) {
				hakios_tl("ace6-battery: UFCS exit input=%u VBUS_uV=%d\n",
				    (unsigned)ufcs->exit_input_present, sample.value);
				return battery_ufcs_end(now, EBUSY);
			}
			if (ufcs->sm_period_owned) {
				battery_ufcs_advance(BATT_UFCS_EXIT_SM_PERIOD, now);
				break;
			}
			if (ufcs->owns_session) hakios_tl("ace6-battery: UFCS exit confirmed by ADSP\n");
			if (ufcs->pump_monitor.active && !ace6_ufcs_monitor_finish_stop(&ufcs->pump_monitor,
			    true, !ufcs->owns_pump, true)) return battery_ufcs_end(now, EBUSY);
			ufcs->owns_session = false;
			ufcs->foreign_session = false;
			return battery_ufcs_end(now, 0);
		case BATT_UFCS_EXIT_SM_PERIOD:
			ufcs->sm_period_owned = false;
			hakios_tl("ace6-battery: UFCS ADSP state machine period restored after shutdown\n");
			battery_ufcs_read_exit_input(now);
			break;
		default:
			return battery_ufcs_end(now, EPROTO);
		}
	}
	if (abort_probe && ufcs->phase != BATT_UFCS_CHECK_MOS) {
		uint64_t due = ufcs->phase == BATT_UFCS_WAIT_HANDSHAKE ? ufcs->deadline_ms : now;
		return battery_ufcs_end(due, ECANCELED);
	}
	if (ufcs->phase == BATT_UFCS_BYPASS_WAIT_GAUGE) return battery_ufcs_bypass_step();
	if (ufcs->phase == BATT_UFCS_PUMP_SETTLE) {
		if (now < ufcs->due_ms) return 10;
		battery_ufcs_begin_source(now);
	}
	if (ufcs->phase == BATT_UFCS_WAIT_BTB) {
		/* Connector validity is published before the separate BTB
		 * conversions. Missing data at admission is pending, not hot. */
		if (now >= ufcs->deadline_ms) return battery_ufcs_end(now, ETIMEDOUT);
		int error = battery_ufcs_verify_inputs();
		if (error == EAGAIN) return 10;
		if (error) return battery_ufcs_end(now, error);
		if (!battery_ufcs_provider_request(live)) return battery_ufcs_end(now, ENOTCONN);
		ufcs->phase = BATT_UFCS_PROVIDER;
		ufcs->deadline_ms = now + UFCS_PROVIDER_MS;
		hakios_tl("ace6-battery: UFCS provider requested for current attachment\n");
		return UFCS_PROVIDER_POLL_MS;
	}
	if (ufcs->phase == BATT_UFCS_PROVIDER) {
		if (now >= ufcs->deadline_ms || battery_ufcs_verify_inputs())
			return battery_ufcs_end(now, now >= ufcs->deadline_ms ? ETIMEDOUT : EPERM);
		int error = battery_ufcs_provider_result(ufcs->session, &ufcs->provider);
		if (error == EAGAIN) return UFCS_PROVIDER_POLL_MS;
		if (error) {
			hakios_tl("ace6-battery: UFCS provider ended before delivering a reply, error=%d\n", error);
			return battery_ufcs_end(now, error);
		}
		battery_ufcs_advance(BATT_UFCS_PROVISION, now);
	}
	if (ufcs->phase == BATT_UFCS_EXIT_STOP_PUMP) {
		if (ufcs->owns_pump) return UFCS_EXIT_POLL_MS;
		if (!ufcs->owns_session) return battery_ufcs_end(now, 0);
		battery_ufcs_advance(BATT_UFCS_EXIT_CHECK, now);
	}
	if (ufcs->phase == BATT_UFCS_WAIT_HANDSHAKE) {
		if (!(ufcs->notices & ACE6_UFCS_HANDSHAKE))
			return now < ufcs->deadline_ms ? 10 : battery_ufcs_end(now, ETIMEDOUT);
		hakios_tl("ace6-battery: UFCS handshake confirmed by ADSP\n");
		battery_ufcs_advance(BATT_UFCS_DEVICE_LOW, now);
	}
	if (ufcs->phase == BATT_UFCS_WAIT_VERIFY) {
		if (!(ufcs->notices & ACE6_UFCS_VERIFY_READY))
			return now < ufcs->deadline_ms ? 10 : battery_ufcs_end(now, ETIMEDOUT);
		battery_ufcs_advance(BATT_UFCS_VERIFY, now);
	}
	if (ufcs->phase == BATT_UFCS_WAIT_PDO) {
		if (!(ufcs->notices & ACE6_UFCS_PDO_READY))
			return now < ufcs->deadline_ms ? 10 : battery_ufcs_end(now, ETIMEDOUT);
		battery_ufcs_advance(BATT_UFCS_READ_PDO, now);
	}
	if (ufcs->phase == BATT_UFCS_WAIT_EMARK) {
		if (ufcs->notices & ACE6_UFCS_EMARK_READY)
			battery_ufcs_advance(BATT_UFCS_READ_EMARK, now);
		else if (now < ufcs->deadline_ms)
			return 10;
		else if (ufcs->verified_adapter)
			return battery_ufcs_end(now, ETIMEDOUT);
		else
			battery_ufcs_wait_notice(BATT_UFCS_WAIT_POWER, now, UFCS_POWER_EVENT_MS);
	}
	if (ufcs->phase == BATT_UFCS_WAIT_POWER) {
		if (ufcs->notices & ACE6_UFCS_VENDOR_POWER_READY)
			battery_ufcs_advance(BATT_UFCS_READ_POWER, now);
		else if (now < ufcs->deadline_ms)
			return 10;
		else if (ufcs->verified_adapter)
			return battery_ufcs_end(now, ETIMEDOUT);
		else
			battery_ufcs_advance(BATT_UFCS_PROBE_VBUS, now);
	}
	if (ufcs->phase == BATT_UFCS_WAIT_PDO_POWER) {
		/* Observe the stock first-PDO readiness window at 5 V. Mode 12
		 * has no PDO SET owner and still exits through verified handoff. */
		bool ready = ace6_adsp_pmic_ufcs_power_ready(&ufcs->session);
		if (!ready && now < ufcs->deadline_ms) {
			uint64_t remaining = ufcs->deadline_ms - now;
			return remaining < ACE6_UFCS_POWER_READY_POLL_MS ?
			    (unsigned)remaining : ACE6_UFCS_POWER_READY_POLL_MS;
		}
		hakios_tl("ace6-battery: UFCS PDO power_ready=%u observed_after_ms=%llu\n",
		    (unsigned)ready, (unsigned long long)(now - (ufcs->deadline_ms - ACE6_UFCS_POWER_READY_MS)));
		if (!battery.ufcs_initial_pdo) return battery_ufcs_end(now, 0);
		if (!ready) return battery_ufcs_end(now, ETIMEDOUT);
		bool idle;
		int error = battery_ufcs_pump_idle(&idle);
		if (error || !idle) return battery_ufcs_end(now, error ? error : EBUSY);
		const struct ace6_ufcs_request initial = { ACE6_UFCS_START_MIN_MV, ACE6_UFCS_START_MA };
		if (!ace6_adsp_pmic_ufcs_begin_pdo(&ufcs->pdo, live, &ufcs->caps, initial))
			return battery_ufcs_end(now, EACCES);
		if (battery.ufcs_bypass_probe) {
			ufcs->gauge_request = ace6_sn28_ufcs_begin_sampling();
			if (!ufcs->gauge_request) return battery_ufcs_end(now, ENXIO);
			ufcs->ramp_deadline_ms = now + UFCS_BYPASS_PROBE_MS;
		}
		battery_ufcs_advance(BATT_UFCS_PDO_REQUEST, now);
	}
	if (ufcs->phase == BATT_UFCS_PDO_REQUEST) return battery_ufcs_poll_pdo(now, false);
	if (now < ufcs->due_ms) return 10;
	/* Each handoff step uses the same channel and attachment as the idle
	 * readback. Only a new idle query may begin on a replacement channel. */
	if ((ufcs->phase == BATT_UFCS_CHECK_MOS || ufcs->phase > BATT_UFCS_EXIT_CHECK) &&
	    !ace6_ufcs_same_session(ufcs->idle_session, live)) {
		if (ufcs->phase == BATT_UFCS_CHECK_MOS) ufcs->foreign_session = true;
		return battery_ufcs_end(now, ECANCELED);
	}
	if (ufcs->phase == BATT_UFCS_EXIT_PUMP) {
		bool idle;
		int pump_error = battery_ufcs_pump_idle(&idle);
		if (pump_error || !idle) return battery_ufcs_end(now, pump_error ? pump_error : EBUSY);
		hakios_tl("ace6-battery: SC8517 output disabled\n");
		battery_ufcs_read_exit_input(now);
	}
	if (ufcs->phase >= BATT_UFCS_EXIT_INPUT && (ufcs->notices & ACE6_UFCS_ATTACHMENT_CHANGED))
		return battery_ufcs_end(now, ECANCELED);
	int error;
	switch (ufcs->phase) {
	case BATT_UFCS_CHECK_IDLE:
	case BATT_UFCS_EXIT_CHECK:
		/* A new idle query may bring up a closed channel. All other
		 * operations require a qualified live session. */
		error = ace6_adsp_pmic_send_in_session(ACE6_BATT_UFCS_RUNNING, &live);
		break;
	case BATT_UFCS_START:
		/* Pure charging attachments release the AP gadget before ADSP
		 * negotiates on DP/DM. Wait for the USB worker's hardware readback. */
		if (!hakios_ace6_usb_dpdm_idle())
			return now < ufcs->deadline_ms ? 10 : battery_ufcs_end(now, EBUSY);
		/* PLQ110 uses a discrete VOOC PHY (DT type 2). The stock switch
		 * sends USB_VOOCPHY_ENABLE only for an ADSP PHY (type 1). */
		error = ace6_adsp_pmic_set_in_session(ACE6_PMIC_UFCS_START, 1, &live);
		if (!error) {
			/* Clean up even if the queued START has no valid reply. */
			ufcs->owns_session = true;
			ufcs->notices &= ~ACE6_UFCS_SESSION_READY;
			/* Any stop observed while both pumps were idle belongs to
			 * preflight. A stop received after START cancels the PDO. */
			if (battery.ufcs_initial_pdo) ufcs->notices &= ~ACE6_UFCS_STOP_PUMP;
		}
		break;
	case BATT_UFCS_READ_PDO:
		error = ace6_adsp_pmic_send_in_session(ACE6_UFCS_PDOS, &live);
		break;
	case BATT_UFCS_PROVISION:
	case BATT_UFCS_VERIFY:
		if (battery_ufcs_verify_inputs()) return battery_ufcs_end(now, EPERM);
		error = ace6_adsp_pmic_ufcs_auth_send(&ufcs->provider, ufcs->phase == BATT_UFCS_PROVISION, &live);
		if (!error && ufcs->phase == BATT_UFCS_VERIFY) ace6_ufcs_clear(&ufcs->provider, sizeof(ufcs->provider));
		break;
	case BATT_UFCS_READ_EMARK:
		error = ace6_adsp_pmic_send_in_session(ACE6_UFCS_EMARK, &live);
		break;
	case BATT_UFCS_READ_POWER:
		error = ace6_adsp_pmic_send_in_session(ACE6_UFCS_POWER_INFO, &live);
		break;
	case BATT_UFCS_READ_ADSP_MOS:
	case BATT_UFCS_PDO_VERIFY_MOS:
	case BATT_UFCS_CHECK_MOS:
	case BATT_UFCS_EXIT_MOS:
		error = ace6_adsp_pmic_send_in_session(ACE6_UFCS_ADSP_MOS, &live);
		break;
	case BATT_UFCS_EXIT_INPUT:
		error = ace6_adsp_pmic_send_in_session(ACE6_USB_IN_STATUS, &live);
		break;
	case BATT_UFCS_PROBE_VBUS:
	case BATT_UFCS_PDO_VERIFY_VBUS:
	case BATT_UFCS_EXIT_VBUS:
		if (ufcs->phase != BATT_UFCS_EXIT_VBUS && now >= ufcs->deadline_ms)
			return battery_ufcs_end(now, ETIMEDOUT);
		error = ace6_adsp_pmic_send_in_session(ACE6_USB_VOLTAGE, &live);
		break;
	case BATT_UFCS_DEVICE_LOW:
	case BATT_UFCS_DEVICE_HIGH:
		error = ace6_adsp_pmic_send_in_session(ufcs->phase == BATT_UFCS_DEVICE_LOW ?
		    ACE6_UFCS_DEVICE_LOW : ACE6_UFCS_DEVICE_HIGH, &live);
		break;
	case BATT_UFCS_EXIT:
		/* The running reply can select EXIT in this iteration. Confirm
		 * the port here so the first EXIT also uses a current input. */
		error = battery_ufcs_check_input(now, &live, false);
		if (error == EAGAIN) return 10;
		if (error) return battery_ufcs_end(now, error);
		/* The GET above may confirm a detach. EXIT belongs only to the
		 * attachment that owned the interrupted transaction. */
		if (!ace6_ufcs_same_session(ufcs->session, live))
			return battery_ufcs_end(now, ECANCELED);
		error = ace6_adsp_pmic_set_in_session(ACE6_PMIC_UFCS_EXIT, 1, &live);
		break;
	case BATT_UFCS_PDO_CHECK_MOISTURE:
		error = ace6_adsp_pmic_send_in_session(ACE6_USB_MOISTURE, &live);
		break;
	case BATT_UFCS_PDO_SUSPEND_BUCK:
		error = ace6_adsp_pmic_set_in_session(ACE6_PMIC_SET_ICL_UA, 0, &live);
		if (!error) ufcs->buck_suspend_queued = true;
		break;
	case BATT_UFCS_PUMP_SM_PERIOD: {
		if (battery_ufcs_confirm_buck(false) || !battery_ufcs_source_port_current(ufcs))
			return battery_ufcs_end(now, ECANCELED);
		uint32_t period = ufcs->sm_period_owned ? ACE6_UFCS_SM_DEFAULT_MS : ACE6_UFCS_SM_FAST_MS;
		error = ace6_adsp_pmic_set_in_session(ACE6_PMIC_UFCS_SM_PERIOD, period, &live);
		/* The firmware may apply a request whose response is lost. */
		if (!error && period == ACE6_UFCS_SM_FAST_MS) ufcs->sm_period_owned = true;
		break;
	}
	case BATT_UFCS_EXIT_SM_PERIOD:
		error = battery_ufcs_check_input(now, &live, false);
		if (error == EAGAIN) {
			battery_ufcs_read_exit_input(now);
			return 10;
		}
		if (!error) error = ace6_adsp_pmic_set_in_session(ACE6_PMIC_UFCS_SM_PERIOD, ACE6_UFCS_SM_DEFAULT_MS, &live);
		break;
	case BATT_UFCS_PDO_SOURCE_LOW:
		error = ace6_adsp_pmic_ufcs_input_epoch(&live, &ufcs->source_epoch);
		if (error) break;
		error = ace6_adsp_pmic_send_in_session(ACE6_UFCS_SOURCE_LOW, &live);
		if (!error) ufcs->source_started_ms = now;
		break;
	case BATT_UFCS_PDO_SOURCE_HIGH:
		error = ace6_adsp_pmic_send_in_session(ACE6_UFCS_SOURCE_HIGH, &live);
		break;
	default:
		return battery_ufcs_end(now, EPROTO);
	}
	if (error == EAGAIN && now < ufcs->deadline_ms) return 10;
	if (error && (ufcs->phase == BATT_UFCS_CHECK_IDLE || ufcs->phase == BATT_UFCS_CHECK_MOS)) {
		ufcs->foreign_session = true;
	}
	if (error) return battery_ufcs_end(now, error == EAGAIN ? ETIMEDOUT : error);
	ufcs->request_session = live;
	ufcs->waiting = true;
	if (ufcs->phase != BATT_UFCS_PROBE_VBUS && ufcs->phase != BATT_UFCS_PDO_VERIFY_VBUS &&
	    !(ufcs->owns_pump && ufcs->phase == BATT_UFCS_PDO_VERIFY_MOS) &&
	    !battery_ufcs_reading_source(ufcs->phase))
		ufcs->deadline_ms = now + UFCS_REPLY_MS;
	return 10;
}

static unsigned
battery_quiesce(void)
{
	if (battery.ufcs.phase != BATT_UFCS_IDLE && battery.protection.active) {
		uint64_t now = battery_now_ms();
		battery_ufcs_stop_owned(now, false);
		return battery_poll_usb_protection(now);
	}
	if (battery.ufcs.phase != BATT_UFCS_IDLE) return battery_poll_ufcs(battery_now_ms(), true);
	return battery_qc2_quiesce();
}
