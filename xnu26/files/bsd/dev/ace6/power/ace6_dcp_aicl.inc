/* SPDX-License-Identifier: MIT */
/* Included by ace6_battery.c. All transactions share its ADSP worker and
 * the existing single PMIC reply slot. No sleep holds the charging worker. */
static void
battery_start_aicl(struct ace6_wired_input input, struct ace6_wired_limits limits)
{
	if (!ace6_dcp_aicl_start(&battery.aicl, limits.icl_ua, input.cell_max_mv)) return;
	if (input.qc2_high_verified) battery.aicl.threshold_uv = ACE6_QC2_HIGH_MIN_UV;
	battery.aicl_input = input;
	battery.aicl_limits = limits;
	battery.aicl_valid = false;
	battery.aicl_waiting = false;
	battery.aicl_retry_ms = 0;
	battery.aicl_phase = battery.aicl.final ? BATT_AICL_FINAL : BATT_AICL_SET;
}

static unsigned
battery_fail_aicl(uint64_t now, int error)
{
	hakios_tl("ace6-battery: DCP AICL aborted phase=%u error=%d\n", battery.aicl_phase, error);
	battery.aicl_waiting = false;
	battery_begin_sdp_stop();
	battery_restart(now);
	return 25;
}

static unsigned
battery_poll_aicl(uint64_t now)
{
	bool connected = battery_check_notice();
	const enum battery_aicl_phase phase = battery.aicl_phase;
	if (battery.aicl_waiting) {
		struct ace6_pmic_sample sample = { 0 };
		bool set = phase == BATT_AICL_SET || phase == BATT_AICL_FINAL;
		int error = ace6_adsp_pmic_result(set ? NULL : &sample);
		if (error == EAGAIN && now < battery.aicl_deadline_ms) return 25;
		if (error) {
			ace6_adsp_pmic_reconnect();
			return battery_fail_aicl(now, error);
		}
		battery.aicl_waiting = false;
		connected = battery_check_notice() && connected;
		if (!connected || battery.usb_dirty) return battery_fail_aicl(now, ENXIO);
		switch (phase) {
		case BATT_AICL_SET:
			battery.aicl_due_ms = now + ACE6_DCP_SETTLE_MS;
			battery.aicl_phase = BATT_AICL_SETTLE;
			break;
		case BATT_AICL_COLLAPSE:
			if (sample.value != 0 && sample.value != 1) return battery_fail_aicl(now, EPROTO);
			if (sample.value) {
				ace6_dcp_aicl_observe(&battery.aicl, true, 0);
				battery.aicl_phase = BATT_AICL_FINAL;
			} else battery.aicl_phase = BATT_AICL_VOLTAGE;
			break;
		case BATT_AICL_VOLTAGE: {
			int32_t ceiling = battery.aicl_input.qc2_high_verified ? ACE6_QC2_HIGH_MAX_UV - 1 : 5500000;
			if (sample.value < 0 || sample.value > ceiling) return battery_fail_aicl(now, EPROTO);
			hakios_tl("ace6-battery: DCP AICL probe=%u vbus_uV=%d threshold_uV=%d\n",
			    ace6_dcp_aicl_current(&battery.aicl), sample.value, battery.aicl.threshold_uv);
			ace6_dcp_aicl_observe(&battery.aicl, false, sample.value);
			battery.aicl_phase = battery.aicl.final ? BATT_AICL_FINAL : BATT_AICL_SET;
			break;
		}
		case BATT_AICL_FINAL:
			battery.aicl_phase = BATT_AICL_READBACK;
			break;
		case BATT_AICL_READBACK:
			/* A SET acknowledgment confirms receipt. Read the effective
			 * firmware limit separately before retaining this AICL result. */
			if (sample.value <= 0 || (uint32_t)sample.value > ace6_dcp_aicl_current(&battery.aicl))
				return battery_fail_aicl(now, EPROTO);
			if (!battery_charge_still_safe(battery.aicl_input, battery.aicl_limits, now))
				return battery_fail_aicl(now, EPERM);
			battery.aicl_result_ua = ace6_dcp_aicl_current(&battery.aicl);
			battery.requested_icl_ua = battery.aicl_result_ua;
			battery.aicl_target_ua = battery.aicl.target_ua;
			battery.aicl_valid = true;
			battery.aicl_phase = BATT_AICL_IDLE;
			if (battery.aicl.first_collapse && battery.aicl_retries) {
				battery.aicl_retry_ms = now + ACE6_DCP_RERUN_MS;
				battery.aicl_retries--;
			}
			hakios_tl("ace6-battery: DCP AICL final request_uA=%u readback_uA=%d target_uA=%u collapse=%u retry_ms=%llu\n",
			    battery.aicl_result_ua, sample.value, battery.aicl_target_ua, (unsigned)battery.aicl.first_collapse,
			    (unsigned long long)battery.aicl_retry_ms);
			battery_restart(now);
			return 25;
		default:
			return battery_fail_aicl(now, EPROTO);
		}
	}
	if (!connected || battery.usb_dirty ||
	    !battery_charge_still_safe(battery.aicl_input, battery.aicl_limits, now))
		return battery_fail_aicl(now, EPERM);
	if (battery.aicl_phase == BATT_AICL_SETTLE) {
		if (now < battery.aicl_due_ms) return 25;
		battery.aicl_phase = BATT_AICL_COLLAPSE;
	}
	int error;
	switch (battery.aicl_phase) {
	case BATT_AICL_SET:
	case BATT_AICL_FINAL:
		error = ace6_adsp_pmic_set(ACE6_PMIC_SET_ICL_UA, ace6_dcp_aicl_current(&battery.aicl));
		break;
	case BATT_AICL_COLLAPSE:
		error = ace6_adsp_pmic_send(ACE6_USB_COLLAPSE);
		break;
	case BATT_AICL_VOLTAGE:
		error = ace6_adsp_pmic_send(ACE6_USB_VOLTAGE);
		break;
	case BATT_AICL_READBACK:
		error = ace6_adsp_pmic_send(ACE6_USB_INPUT_LIMIT);
		break;
	default:
		return battery_fail_aicl(now, EPROTO);
	}
	if (error == EAGAIN) return 25;
	if (error) return battery_fail_aicl(now, error);
	battery.aicl_deadline_ms = now + 3000;
	battery.aicl_waiting = true;
	return 25;
}
