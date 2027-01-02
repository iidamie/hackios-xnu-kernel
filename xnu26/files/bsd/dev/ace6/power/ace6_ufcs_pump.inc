/* SPDX-License-Identifier: MIT */
enum {
	UFCS_PUMP_START_SETTLE_MS = 500, UFCS_PUMP_PROBE_MS = 12000,
	UFCS_PUMP_CURRENT_PROBE_MAX_MA = 1600, UFCS_PUMP_FULL_COOL_DECIC = 120,
};

static int battery_ufcs_confirm_buck(bool trace);

/* The first physical qualification is restricted to the stock gauge-only
 * temperature range. PLQ110's BMS compensation knob is zero in stock. */
static bool
battery_ufcs_pump_temperature(const struct ace6_charge_gauge *gauge, int32_t *decic)
{
	const int32_t raw = gauge->temperature_centi / 10;
	if (gauge->temperature_centi < 500 ||
	    gauge->temperature_centi > ACE6_UFCS_SHELL_ENTRY_DECIC * 10) return false;
	const struct ace6_ufcs_temperature_inputs temperature = {
		.gauge_decic = raw, .gauge_valid = gauge->pack_verified, .wired_online = true,
	};
	return ace6_ufcs_charge_temperature(&temperature, decic);
}

static bool
battery_ufcs_pump_gauge_safe(const struct ace6_charge_gauge *gauge)
{
	/* Full-range operation still requires the wired FFC handoff. */
	return gauge->pack_verified && gauge->soc >= 0 && gauge->soc <= 90 &&
	    gauge->cell_min_mv > 0 && gauge->cell_min_mv <= gauge->cell_max_mv &&
	    gauge->cell_max_mv < ACE6_UFCS_COOL_NORMAL_SW_FULL_MV;
}

static bool
battery_ufcs_pump_entry_allowed(void)
{
	struct battery_ufcs *ufcs = &battery.ufcs;
	struct ace6_charge_gauge gauge;
	int32_t decic;
	struct ace6_ufcs_request unused;
	if (!battery.ufcs_pump_probe || !ace6_ufcs_same_session(ufcs->verified_session, ufcs->session) || !ufcs->owns_session ||
	    !ufcs->buck_suspend_queued || ufcs->pump_stop_requested ||
	    ufcs->pdo.acknowledged.ma != ACE6_UFCS_START_MA ||
	    (battery.ufcs_current_probe && ufcs->pdo.acknowledged.mv >= ACE6_UFCS_TARGET_MV) ||
	    !ace6_sn28_ufcs_snapshot(ufcs->gauge_request, &gauge) ||
	    !battery_ufcs_pump_temperature(&gauge, &decic) ||
	    !battery_ufcs_pump_gauge_safe(&gauge) ||
	    ace6_ufcs_bypass_track(&ufcs->caps, gauge.cell_max_mv, ufcs->pdo_vbus_uv / 1000,
	    ufcs->pdo.acknowledged.mv, ACE6_UFCS_START_MA, &unused) != ACE6_UFCS_START_ENABLE_PUMP ||
	    battery_ufcs_confirm_buck(false) || !battery_ufcs_attachment_ok() ||
	    (ufcs->notices & ACE6_UFCS_STOP_PUMP)) return false;
	const struct ace6_ufcs_btb_sample btb = ace6_usbtemp_btb_snapshot();
	uint64_t now = battery_now_ms();
	return now < ufcs->ramp_deadline_ms && battery_ufcs_source_fresh(ufcs, now) &&
	    now >= gauge.sampled_ms && now - gauge.sampled_ms <= ACE6_SN28_UFCS_MAX_AGE_MS &&
	    ace6_ufcs_btb_fresh(&btb, now) && !ace6_ufcs_btb_hot(&btb) && battery_ufcs_source_port_current(ufcs);
}

static bool
battery_ufcs_pump_inputs(struct ace6_ufcs_monitor_sample *sample)
{
	struct battery_ufcs *ufcs = &battery.ufcs;
	if (!ace6_sn28_ufcs_snapshot(ufcs->gauge_request, &sample->gauge) ||
	    sample->gauge.sampled_ms < ufcs->pump_monitor.armed_ms) return false;
	sample->session = ufcs->session;
	sample->source = ufcs->source;
	sample->sampled_ms = ufcs->source_started_ms;
	sample->temperature_valid = battery_ufcs_pump_temperature(&sample->gauge, &sample->shell_temp_decic);
	sample->temperature_sampled_ms = sample->gauge.sampled_ms;
	sample->full_temperature.cool_decic = UFCS_PUMP_FULL_COOL_DECIC;
	sample->gauge_safe = battery_ufcs_pump_gauge_safe(&sample->gauge);
	sample->connector_safe = battery_connector_safe(ace6_usbtemp_snapshot()) && battery_discharge_safe();
	sample->btb = ace6_usbtemp_btb_snapshot();
	return true;
}

static enum ace6_ufcs_monitor_action
battery_ufcs_loaded_plan(struct ace6_ufcs_monitor *monitor, struct ace6_ufcs_curve *curve,
    const struct ace6_ufcs_monitor_sample *sample, uint64_t now, struct ace6_ufcs_loaded_plan *plan)
{
	struct battery_ufcs *ufcs = &battery.ufcs;
	/* A temperature band change requires a new stock admission. */
	if (curve->temp_region != ace6_ufcs_curve_temperature_region(sample->shell_temp_decic))
		return ace6_ufcs_monitor_stop(monitor);
	const bool impedance = battery.ufcs_impedance_probe && !ufcs->impedance_complete && !ufcs->impedance_interrupted;
	const uint32_t qualification_ma = battery.ufcs_impedance_probe ?
	    ACE6_UFCS_IMPEDANCE_CHECK_MA : UFCS_PUMP_CURRENT_PROBE_MAX_MA;
	enum ace6_ufcs_monitor_action action = ace6_ufcs_monitor_plan(monitor, curve, &ufcs->caps, sample,
	    ufcs->pdo.acknowledged, qualification_ma, now, impedance, battery.ufcs_impedance_probe, plan);
	/* Only an FCL vote may interrupt an active 4 A hold with a new PDO.
	 * An independent protection limit terminates the physical probe. */
	if (impedance && ufcs->pdo.acknowledged.ma == ACE6_UFCS_IMPEDANCE_CHECK_MA &&
	    (plan->non_fcl_ma < ACE6_UFCS_IMPEDANCE_CHECK_MA ||
	    (action == ACE6_UFCS_MONITOR_ADJUST &&
	    (!monitor->fcl.limit_ma || plan->request.ma >= ACE6_UFCS_IMPEDANCE_CHECK_MA))))
		return ace6_ufcs_monitor_stop(monitor);
	uint64_t last = monitor->armed_ms + UFCS_PUMP_PROBE_MS - 1;
	if (plan->valid_through_ms > last) plan->valid_through_ms = last;
	return action;
}

/* The recorded MOS and rail sample authorized the plan. Recheck the gauge
 * and protection votes before each SET without advancing the live counters
 * while waiting for READY or an ACK. The executor owns the port-epoch check. */
static int
battery_ufcs_revalidate_loaded_pdo(uint32_t *ceiling_ma)
{
	struct battery_ufcs *ufcs = &battery.ufcs;
	struct ace6_ufcs_monitor monitor = ufcs->pump_monitor;
	struct ace6_ufcs_curve curve = ufcs->pump_curve;
	if (!monitor.sampled) return EPERM;
	/* sampled was set after both MOS observations passed. */
	struct ace6_ufcs_monitor_sample sample = { .adsp_mos_off = true, .physical_mos_on = true };
	struct ace6_ufcs_loaded_plan plan = { 0 };
	if (!battery_ufcs_pump_inputs(&sample)) return EPERM;
	uint64_t now = battery_now_ms();
	if (now > ufcs->pdo_valid_through_ms) return ESTALE;
	enum ace6_ufcs_monitor_action action = battery_ufcs_loaded_plan(&monitor, &curve, &sample, now, &plan);
	if (action == ACE6_UFCS_MONITOR_STOP || action == ACE6_UFCS_MONITOR_IDLE) return EPERM;
	if (action != ACE6_UFCS_MONITOR_ADJUST ||
	    plan.request.mv != ufcs->pdo.request.mv || plan.request.ma != ufcs->pdo.request.ma ||
	    now > plan.valid_through_ms) return ESTALE;
	ufcs->pdo_valid_through_ms = plan.valid_through_ms;
	*ceiling_ma = plan.protection_ma;
	return 0;
}

static unsigned
battery_ufcs_start_pump(void)
{
	struct battery_ufcs *ufcs = &battery.ufcs;
	if (!battery_ufcs_pump_entry_allowed()) return battery_ufcs_end(battery_now_ms(), EPERM);
	/* The SC8517 callback copies already-published samples and reads
	 * the PMIC. It never initiates a second GENI transaction. SN28
	 * publishes its snapshot only after releasing the hub. */
	int error = ace6_sc8517_start_owned(&ufcs->owns_pump, battery_ufcs_pump_entry_allowed);
	uint64_t now = battery_now_ms();
	if (error) return battery_ufcs_end(now, error);
	const struct ace6_ufcs_btb_sample btb = ace6_usbtemp_btb_snapshot();
	now = battery_now_ms();
	/* verified_session is published only by the successful ADSP reply. */
	if (!ace6_ufcs_monitor_begin(&ufcs->pump_monitor, ufcs->verified_session, ufcs->session,
	    ACE6_UFCS_VERIFIED, now, &btb))
		return battery_ufcs_end(now, EPERM);
	ufcs->ramp_deadline_ms = 0;
	ufcs->source_deadline_ms = 0;
	ufcs->gauge_deadline_ms = 0;
	battery_ufcs_advance(BATT_UFCS_PUMP_SETTLE, now + UFCS_PUMP_START_SETTLE_MS);
	hakios_tl("ace6-battery: UFCS SC8517 started at %u mV/%u mA\n",
	    ufcs->pdo.acknowledged.mv, ufcs->pdo.acknowledged.ma);
	return 10;
}

static const char *
battery_ufcs_pump_stop_reason(uint64_t now)
{
	struct battery_ufcs *ufcs = &battery.ufcs;
	const struct ace6_ufcs_monitor *monitor = &ufcs->pump_monitor;
	struct ace6_charge_gauge gauge;
	int32_t decic;
	if (!monitor->active || !ace6_sn28_ufcs_snapshot(ufcs->gauge_request, &gauge) ||
	    !battery_ufcs_pump_gauge_safe(&gauge) || !battery_ufcs_pump_temperature(&gauge, &decic))
		return "loaded gauge protection";
	if (ufcs->pump_curve.profile && ufcs->pump_curve.temp_region != ace6_ufcs_curve_temperature_region(decic))
		return "loaded temperature region changed";
	if (battery_ufcs_confirm_buck(false)) return "loaded buck input no longer suspended";
	if (ufcs->source_deadline_ms && now >= ufcs->source_deadline_ms)
		return "loaded telemetry deadline";
	if (monitor->sampled && now >= monitor->ibus_sample_ms + 2 * ACE6_UFCS_MONITOR_MS)
		return "stale loaded telemetry";
	if (ufcs->pdo.refresh_needed && now >= ufcs->pdo.send_deadline / 1000)
		return "loaded PDO readiness deadline";
	if (now - monitor->armed_ms < UFCS_PUMP_PROBE_MS) return NULL;
	if (monitor->sampled && (!battery.ufcs_current_probe || ufcs->pump_adjustment_sampled) &&
	    (!battery.ufcs_impedance_probe || ufcs->impedance_complete))
		hakios_tl("ace6-battery: UFCS bounded pump qualification complete\n");
	return "pump qualification deadline";
}

static unsigned
battery_ufcs_sample_pump(void)
{
	struct battery_ufcs *ufcs = &battery.ufcs;
	struct ace6_ufcs_monitor_sample sample = { .adsp_mos_off = true };
	int error = ace6_sc8517_read_bypass(&sample.physical_mos_on);
	if (error) return battery_ufcs_end(battery_now_ms(), error);
	if (!battery_ufcs_pump_inputs(&sample))
		return battery_ufcs_end(battery_now_ms(), ESTALE);
	/* CP VIN is the PMIC wired VBUS reading. Once loaded, stock's MOS
	 * impedance uses adapter voltage/current and the minimum cell, not
	 * a comparison of independently sampled PMIC VIN and summed cells.
	 * Keep the PMIC check for loss of the elevated rail and overshoot. */
	if (ufcs->pdo_vbus_uv <= ACE6_UFCS_START_MAX_MV * 1000 ||
	    ufcs->pdo_vbus_uv > (int32_t)(ufcs->pdo.acknowledged.mv + ACE6_UFCS_START_WINDOW_MV) * 1000) {
		hakios_tl("ace6-battery: UFCS loaded rail outside bounds VBUS_uV=%d PDO_mV=%u "
		    "cell_min_mV=%d cell_max_mV=%d\n", ufcs->pdo_vbus_uv, ufcs->pdo.acknowledged.mv,
		    sample.gauge.cell_min_mv, sample.gauge.cell_max_mv);
		return battery_ufcs_end(battery_now_ms(), ERANGE);
	}
	if (!battery_ufcs_attachment_ok() || (ufcs->notices & ACE6_UFCS_STOP_PUMP) ||
	    !battery_ufcs_source_port_current(ufcs) || battery_ufcs_confirm_buck(false))
		return battery_ufcs_end(battery_now_ms(), ECANCELED);
	uint64_t now = battery_now_ms();
	if (now >= ufcs->source_deadline_ms) return battery_ufcs_end(now, ETIMEDOUT);
	uint32_t ceiling;
	struct ace6_ufcs_loaded_plan plan = { 0 };
	enum ace6_ufcs_monitor_action action;
	bool impedance_hold = battery.ufcs_impedance_probe && !ufcs->impedance_complete && !ufcs->impedance_interrupted &&
	    ufcs->pdo.acknowledged.ma == ACE6_UFCS_IMPEDANCE_CHECK_MA;
	uint64_t impedance_previous = ufcs->pump_monitor.source_ms;
	uint32_t previous_fcl_ma = ufcs->pump_monitor.fcl.limit_ma;
	ufcs->pump_monitor.fast_impedance = impedance_hold;
	if (battery.ufcs_current_probe) {
		if (!ufcs->pump_curve.profile) {
			/* SN28 SOC is the value published as CurrentCapacity on Ace 6. */
			const struct ace6_ufcs_curve_start start = { .ui_soc = sample.gauge.soc, .allowed_soc = -1,
				.shell_decic = sample.shell_temp_decic, .highest_cell_mv = sample.gauge.cell_max_mv,
				.shell_valid = sample.temperature_valid };
			if (!ace6_ufcs_curve_begin(&ufcs->pump_curve, ufcs->session, &start, sample.gauge.sampled_ms))
				return battery_ufcs_end(now, EPERM);
		}
		action = battery_ufcs_loaded_plan(&ufcs->pump_monitor, &ufcs->pump_curve, &sample, now, &plan);
		ceiling = plan.protection_ma;
		if (action != ACE6_UFCS_MONITOR_LIMIT && action != ACE6_UFCS_MONITOR_ADJUST)
			return battery_ufcs_end(now, EPERM);
		if (ufcs->pdo.acknowledged.mv == ACE6_UFCS_TARGET_MV && ufcs->pdo.acknowledged.ma != ACE6_UFCS_START_MA)
			ufcs->pump_adjustment_sampled = true;
	} else {
		action = ace6_ufcs_monitor_protection(&ufcs->pump_monitor, &sample, now, &ceiling);
		if (action != ACE6_UFCS_MONITOR_LIMIT || ceiling < ACE6_UFCS_START_MA)
			return battery_ufcs_end(now, EPERM);
	}
	hakios_tl("ace6-battery: UFCS SC8517 working VBUS_uV=%d source_mV=%u source_mA=%u "
	    "pack_uA=%d gauge_centi=%d cell_min_mV=%d cell_max_mV=%d limit_mA=%u PDO_mV=%u PDO_mA=%u\n",
	    ufcs->pdo_vbus_uv, sample.source.mv, sample.source.ma, sample.gauge.current_ua,
	    sample.gauge.temperature_centi, sample.gauge.cell_min_mv, sample.gauge.cell_max_mv, ceiling,
	    ufcs->pdo.acknowledged.mv, ufcs->pdo.acknowledged.ma);
	if (ufcs->pump_monitor.fcl.limit_ma != previous_fcl_ma)
		hakios_tl("ace6-battery: UFCS FCL vote limit_mA=%u cell_max_mV=%d pack_uA=%d\n",
		    ufcs->pump_monitor.fcl.limit_ma, sample.gauge.cell_max_mv, sample.gauge.current_ua);
	if (ufcs->impedance_interrupted) {
		battery_ufcs_advance(BATT_UFCS_PUMP_SM_PERIOD, now);
		return 10;
	}
	if (impedance_hold && action == ACE6_UFCS_MONITOR_LIMIT &&
	    ufcs->pump_monitor.source_ms != impedance_previous) {
		ufcs->impedance_samples++;
		if (ufcs->impedance_samples == 1 ||
		    ufcs->impedance_samples == ACE6_UFCS_IMPEDANCE_CHECK_SAMPLES) {
			battery_ufcs_advance(BATT_UFCS_PUMP_SM_PERIOD, now);
			return 10;
		}
	}
	if (action == ACE6_UFCS_MONITOR_ADJUST) {
		if (now > plan.valid_through_ms ||
		    !ace6_adsp_pmic_ufcs_begin_pdo(&ufcs->pdo, ufcs->session, &ufcs->caps, plan.request))
			return battery_ufcs_end(now, EACCES);
		ufcs->pdo_valid_through_ms = plan.valid_through_ms;
		ufcs->source_deadline_ms = 0;
		battery_ufcs_advance(BATT_UFCS_PDO_REQUEST, now);
		return 10;
	}
	/* A refresh may withdraw a plan before the first SET. Preserve the
	 * last acknowledged pair and resume monitoring without a new request. */
	if (ufcs->pdo.refresh_needed) {
		ufcs->pdo.refresh_needed = false;
		ufcs->pdo.phase = UFCS_PDO_FINISHED;
	}
	unsigned next_sample_ms = impedance_hold ? ACE6_UFCS_IMPEDANCE_CHECK_MS : ACE6_UFCS_MONITOR_MS;
	battery_ufcs_begin_source(ufcs->source_started_ms + next_sample_ms);
	return 10;
}
