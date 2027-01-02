/* SPDX-License-Identifier: MIT */
enum {
	UFCS_PUMP_START_SETTLE_MS = 500, UFCS_PUMP_PROBE_MS = 12000,
	UFCS_PUMP_PROBE_MAX_CELL_MV = 4570,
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
	return gauge->pack_verified && gauge->soc >= 0 && gauge->soc <= 90 &&
	    gauge->cell_min_mv > 0 && gauge->cell_min_mv <= gauge->cell_max_mv &&
	    gauge->cell_max_mv < UFCS_PUMP_PROBE_MAX_CELL_MV;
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
	if (battery_ufcs_confirm_buck(false)) return "loaded buck input no longer suspended";
	if (ufcs->source_deadline_ms && now >= ufcs->source_deadline_ms)
		return "loaded telemetry deadline";
	if (monitor->sampled && now >= monitor->ibus_sample_ms + 2 * ACE6_UFCS_MONITOR_MS)
		return "stale loaded telemetry";
	if (now - monitor->armed_ms < UFCS_PUMP_PROBE_MS) return NULL;
	if (monitor->sampled)
		hakios_tl("ace6-battery: UFCS bounded pump qualification complete\n");
	return "pump qualification deadline";
}

static unsigned
battery_ufcs_sample_pump(void)
{
	struct battery_ufcs *ufcs = &battery.ufcs;
	struct ace6_ufcs_monitor_sample sample = {
		.session = ufcs->session, .sampled_ms = ufcs->source_started_ms, .source = ufcs->source,
		.adsp_mos_off = true,
	};
	int error = ace6_sc8517_read_bypass(&sample.physical_mos_on);
	if (error) return battery_ufcs_end(battery_now_ms(), error);
	if (!ace6_sn28_ufcs_snapshot(ufcs->gauge_request, &sample.gauge) ||
	    sample.gauge.sampled_ms < ufcs->pump_monitor.armed_ms)
		return battery_ufcs_end(battery_now_ms(), ESTALE);
	sample.temperature_valid = battery_ufcs_pump_temperature(&sample.gauge, &sample.shell_temp_decic);
	sample.temperature_sampled_ms = sample.gauge.sampled_ms;
	sample.gauge_safe = battery_ufcs_pump_gauge_safe(&sample.gauge);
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
	sample.connector_safe = battery_connector_safe(ace6_usbtemp_snapshot()) && battery_discharge_safe();
	sample.btb = ace6_usbtemp_btb_snapshot();
	if (!battery_ufcs_attachment_ok() || (ufcs->notices & ACE6_UFCS_STOP_PUMP) ||
	    !battery_ufcs_source_port_current(ufcs) || battery_ufcs_confirm_buck(false))
		return battery_ufcs_end(battery_now_ms(), ECANCELED);
	uint64_t now = battery_now_ms();
	uint32_t ceiling;
	if (now >= ufcs->source_deadline_ms ||
	    ace6_ufcs_monitor_protection(&ufcs->pump_monitor, &sample, now, &ceiling) != ACE6_UFCS_MONITOR_LIMIT ||
	    ceiling < ACE6_UFCS_START_MA) return battery_ufcs_end(now, EPERM);
	hakios_tl("ace6-battery: UFCS SC8517 working VBUS_uV=%d source_mV=%u source_mA=%u "
	    "pack_uA=%d gauge_centi=%d cell_min_mV=%d cell_max_mV=%d limit_mA=%u\n",
	    ufcs->pdo_vbus_uv, sample.source.mv, sample.source.ma, sample.gauge.current_ua,
	    sample.gauge.temperature_centi, sample.gauge.cell_min_mv, sample.gauge.cell_max_mv, ceiling);
	battery_ufcs_begin_source(ufcs->source_started_ms + ACE6_UFCS_MONITOR_MS);
	return 10;
}
