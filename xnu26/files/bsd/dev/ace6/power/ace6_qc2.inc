/* SPDX-License-Identifier: MIT */
/* The ADSP worker owns the only PMIC reply slot. A QC transition may
 * resume qualification after a USB notice, but cannot reuse its old votes. */
enum {
	QC2_SETTLE_MS = 350, QC2_RETRY_MS = 3000, QC2_RETRIES = 3,
	QC2_DETECT_MS = 20000, QC2_ABNORMAL_SAMPLES = 6,
};

static void
battery_qc2_begin(enum battery_qc2_phase phase, unsigned target_mv, uint64_t now,
    const struct ace6_wired_input *input, const struct ace6_wired_limits *limits)
{
	battery.qc2.phase = phase;
	battery.qc2.target_mv = target_mv;
	battery.qc2.input = *input;
	battery.qc2.limits = *limits;
	battery.qc2.waiting = false;
	battery.qc2.deadline_ms = now + BATT_RESPONSE_MS;
	battery.aicl_valid = false;
	battery.aicl_retry_ms = 0;
}

static unsigned
battery_qc2_end(uint64_t now, int error)
{
	const unsigned target = battery.qc2.target_mv;
	if (error) {
		hakios_tl("ace6-battery: QC2 transition target_mV=%u phase=%u error=%d\n",
		    target, battery.qc2.phase, error);
		if (target == ACE6_QC2_LOW_MV) battery.qc2.low_failed = true;
		if (target == 0) battery.qc2.detect_until_ms = 0;
		if (target == ACE6_QC2_HIGH_MV) {
			battery.qc2.verify_high_after_ms = 0;
			battery.qc2.retry_ms = now + QC2_RETRY_MS;
		}
	}
	battery.qc2.phase = BATT_QC2_IDLE;
	battery.qc2.waiting = false;
	battery_restart(now);
	return 25;
}

static unsigned
battery_poll_qc2(uint64_t now)
{
	bool connected = battery_check_notice();
	const enum battery_qc2_phase phase = battery.qc2.phase;
	const unsigned target = battery.qc2.target_mv;
	if (battery.qc2.waiting) {
		struct ace6_pmic_sample sample = { 0 };
		bool set = phase == BATT_QC2_CLAMP || phase == BATT_QC2_SET;
		int error = ace6_adsp_pmic_result(set ? NULL : &sample);
		if (error == EAGAIN && now < battery.qc2.deadline_ms) return 25;
		if (error) {
			if (error != EPROTO) ace6_adsp_pmic_reconnect();
			battery_begin_sdp_stop();
			return battery_qc2_end(now, error);
		}
		battery.qc2.waiting = false;
		connected = battery_check_notice() && connected;
		if (phase == BATT_QC2_SET && target == 0)
			hakios_tl("ace6-battery: QC detection request acknowledged\n");
		if (phase == BATT_QC2_SET && target == ACE6_QC2_HIGH_MV)
			battery.qc2.verify_high_after_ms = now + QC2_SETTLE_MS;
		if (!connected || battery.usb_dirty) return battery_qc2_end(now, 0);
		switch (phase) {
		case BATT_QC2_CLAMP:
			battery.requested_icl_ua = ACE6_QC2_TRANSITION_UA;
			battery.qc2.phase = BATT_QC2_READ_CLAMP;
			break;
		case BATT_QC2_READ_CLAMP:
			if (sample.value < (target == ACE6_QC2_LOW_MV ? 0 : 1) ||
			    sample.value > ACE6_QC2_TRANSITION_UA) {
				battery_begin_sdp_stop();
				return battery_qc2_end(now, EPROTO);
			}
			battery.qc2.phase = BATT_QC2_SET;
			break;
		case BATT_QC2_SET:
			if (target == 0) return battery_qc2_end(now, 0);
			battery.qc2.phase = BATT_QC2_SETTLE;
			battery.qc2.due_ms = now + QC2_SETTLE_MS;
			break;
		case BATT_QC2_READ_VBUS:
			hakios_tl("ace6-battery: QC2 VBUS target_mV=%u measured_uV=%d type=%#x subtype=%d\n",
			    target, sample.value, (unsigned)battery.qc2.input.usb_type, battery.qc2.input.usb_subtype);
			if (ace6_wired_qc2_rail(sample.value, target)) {
				battery.qc2.high_verified = target == ACE6_QC2_HIGH_MV;
				battery.qc2.may_be_high = battery.qc2.high_verified;
				battery.qc2.verify_high_after_ms = 0;
				battery.qc2.low_failed = false;
			} else if (target == ACE6_QC2_HIGH_MV) {
				battery.qc2.verify_high_after_ms = 0;
				battery.qc2.retry_ms = now + QC2_RETRY_MS;
			} else {
				battery_begin_sdp_stop();
				return battery_qc2_end(now, EPROTO);
			}
			return battery_qc2_end(now, 0);
		default:
			return battery_qc2_end(now, EPROTO);
		}
		battery.qc2.deadline_ms = now + BATT_RESPONSE_MS;
	}
	if (!connected || battery.usb_dirty) return battery_qc2_end(now, 0);
	struct ace6_charge_gauge gauge;
	bool boost_safe = target != ACE6_QC2_HIGH_MV ||
	    (ace6_sn28_charge_snapshot(&gauge, now) && gauge.cell_max_mv < ACE6_QC2_BOOST_CELL_MV);
	if (target != ACE6_QC2_LOW_MV && (!boost_safe ||
	    !battery_charge_still_safe(battery.qc2.input, battery.qc2.limits, now))) {
		battery_begin_sdp_stop();
		return battery_qc2_end(now, EPERM);
	}
	if (battery.qc2.phase == BATT_QC2_SETTLE) {
		if (now < battery.qc2.due_ms) return 25;
		battery.qc2.phase = BATT_QC2_READ_VBUS;
		battery.qc2.deadline_ms = now + BATT_RESPONSE_MS;
	}
	int error;
	switch (battery.qc2.phase) {
	case BATT_QC2_CLAMP:
		error = ace6_adsp_pmic_set(ACE6_PMIC_SET_ICL_UA, ACE6_QC2_TRANSITION_UA);
		break;
	case BATT_QC2_READ_CLAMP:
		error = ace6_adsp_pmic_send(ACE6_USB_INPUT_LIMIT);
		break;
	case BATT_QC2_SET:
		error = ace6_adsp_pmic_set(ACE6_PMIC_SET_QC_MV, target);
		if (!error && target == ACE6_QC2_HIGH_MV) {
			battery.qc2.attempts++;
			battery.qc2.may_be_high = true;
		}
		break;
	case BATT_QC2_READ_VBUS:
		error = ace6_adsp_pmic_send(ACE6_USB_VOLTAGE);
		break;
	default:
		return battery_qc2_end(now, EPROTO);
	}
	if (error == EAGAIN && now < battery.qc2.deadline_ms) return 25;
	if (error) {
		battery_begin_sdp_stop();
		return battery_qc2_end(now, error);
	}
	battery.qc2.waiting = true;
	battery.qc2.deadline_ms = now + 3000;
	return 25;
}

static bool
battery_qc2_qualify(const struct ace6_wired_input *input, const struct ace6_wired_limits *limits,
    const struct ace6_charge_gauge *gauge, uint64_t now)
{
	if (!battery.qc2_policy) return false;
	const bool qc2 = input->fixed_qc;
	const int32_t current_limit = battery.value[ACE6_USB_INPUT_LIMIT];
	const bool output_on = battery.value[ACE6_BATT_CHG_EN] == 1;
	if (qc2 && battery.qc2.high_verified) {
		const int32_t input_ua = battery.value[ACE6_USB_CURRENT];
		if (!limits->blocked && output_on && current_limit >= ACE6_QC2_TRANSITION_UA &&
		    input_ua >= 0 && input_ua <= 100000 && gauge->current_ua <= 0) {
			if (battery.qc2.abnormal < QC2_ABNORMAL_SAMPLES) battery.qc2.abnormal++;
		} else battery.qc2.abnormal = 0;
		if (battery.qc2.abnormal == QC2_ABNORMAL_SAMPLES) battery.qc2.boost_disabled = true;
	}
	if (qc2 && (battery.qc2.may_be_high || input->vbus_uv > 5500000) &&
	    (!battery.qc2.high_verified || limits->blocked ||
	    input->cell_max_mv >= ACE6_QC2_BUCK_CELL_MV || battery.qc2.boost_disabled)) {
		/* With protections withdrawn, stop charging first. Never raise
		 * a suspended ICL for a downshift or send QC on a wet/source port. */
		if (!input->sink_confirmed || input->power_role != ACE6_USB_NOT_REVERSE ||
		    !input->connector_safe || !input->discharge_safe || battery.qc2.low_failed ||
		    (limits->blocked && !battery.policy_stopped)) return false;
		if (current_limit < 0 || (battery.policy_stopped && current_limit != 0)) return false;
		const enum battery_qc2_phase first = current_limit <= ACE6_QC2_TRANSITION_UA ?
		    BATT_QC2_READ_CLAMP : BATT_QC2_CLAMP;
		battery.qc2.high_verified = false;
		battery.qc2.verify_high_after_ms = 0;
		battery_qc2_begin(first, ACE6_QC2_LOW_MV, now, input, limits);
		return true;
	}
	if (!qc2 || limits->blocked || battery.qc2.high_verified || battery.qc2.low_failed ||
	    battery.qc2.boost_disabled || battery.qc2.attempts > QC2_RETRIES ||
	    input->cell_max_mv >= ACE6_QC2_BOOST_CELL_MV || now < battery.qc2.retry_ms ||
	    !battery.policy_enabled_once || battery.policy_stopped || !output_on || current_limit <= 0) return false;
	battery_qc2_begin(BATT_QC2_CLAMP, ACE6_QC2_HIGH_MV, now, input, limits);
	return true;
}

static bool
battery_qc2_detect(const struct ace6_wired_input *input, const struct ace6_wired_limits *limits,
    uint64_t now)
{
	if (!battery.qc2_policy || !battery_dcp_type(input->usb_type) || input->usb_subtype != 0 ||
	    limits->blocked) return false;
	if (battery.qc2.detect_attempted) return now < battery.qc2.detect_until_ms;
	if (battery.value[ACE6_BATT_CHG_EN] != 1 || battery.value[ACE6_USB_INPUT_LIMIT] <= 0 ||
	    !battery.policy_enabled_once || battery.policy_stopped) return true;
	battery.qc2.detect_attempted = true;
	battery.qc2.detect_until_ms = now + QC2_DETECT_MS;
	battery_qc2_begin(BATT_QC2_CLAMP, 0, now, input, limits);
	return true;
}
