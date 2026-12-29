/* SPDX-License-Identifier: MIT */
/* Stock shutdown returns an active QC rail to 5 V before PMIC transport
 * teardown. Revalidate the attached sink and keep its existing protections. */
enum battery_qc2_exit {
	QC2_EXIT_PRESENT, QC2_EXIT_TYPE, QC2_EXIT_SUBTYPE, QC2_EXIT_ROLE, QC2_EXIT_MOISTURE,
	QC2_EXIT_OUTPUT_OFF, QC2_EXIT_READ_ICL, QC2_EXIT_CLAMP, QC2_EXIT_VERIFY_ICL,
	QC2_EXIT_SET_LOW, QC2_EXIT_READ_VBUS,
};

static unsigned
battery_qc2_exit_failed(int error)
{
	hakios_tl("ace6-battery: QC2 exit step=%u error=%d\n", battery.qc2_exit.step, error);
	return 0;
}

static unsigned
battery_qc2_quiesce(void)
{
	if (!battery.qc2_policy || !battery.qc2.may_be_high) return 0;
	uint64_t now = battery_now_ms();
	bool connected;
	bool notice = ace6_adsp_pmic_take_usb_notice(&connected);
	if (!connected) return battery_qc2_exit_failed(ENOTCONN);
	if (!battery.qc2_exit.started) {
		/* Drain the interrupted worker before reading the current port. */
		const bool aicl_set = battery.aicl_waiting &&
		    (battery.aicl_phase == BATT_AICL_SET || battery.aicl_phase == BATT_AICL_FINAL);
		const bool qc2_set = battery.qc2.waiting &&
		    (battery.qc2.phase == BATT_QC2_CLAMP || battery.qc2.phase == BATT_QC2_SET);
		if (battery.waiting || battery.set_waiting || battery.aicl_waiting ||
		    battery.qc2.waiting || battery.protection.waiting) {
			const bool protection_set = battery.protection.waiting &&
			    battery.protection.step != USB_PROTECT_INPUT_READ;
			struct ace6_pmic_sample sample = { 0 };
			int error = ace6_adsp_pmic_result(battery.set_waiting || aicl_set ||
			    qc2_set || protection_set ? NULL : &sample);
			if (error == EAGAIN) return 25;
			if (error && error != EPROTO) return battery_qc2_exit_failed(error);
		}
		battery.qc2_exit.started = true;
	}
	const unsigned step = battery.qc2_exit.step;
	if (battery.qc2_exit.waiting) {
		bool set = step == QC2_EXIT_OUTPUT_OFF || step == QC2_EXIT_CLAMP || step == QC2_EXIT_SET_LOW;
		struct ace6_pmic_sample sample = { 0 };
		int error = ace6_adsp_pmic_result(set ? NULL : &sample);
		if (error == EAGAIN && now < battery.qc2_exit.deadline_ms) {
			battery.qc2_exit.dirty |= notice;
			return 25;
		}
		if (error) return battery_qc2_exit_failed(error);
		battery.qc2_exit.waiting = false;
		/* Do not address changed hardware with the latched QC identity.
		 * A notification after requesting 5 V allows a read-only check. */
		if ((notice || battery.qc2_exit.dirty) && step > QC2_EXIT_PRESENT && step < QC2_EXIT_SET_LOW) {
			battery.qc2_exit.step = QC2_EXIT_PRESENT;
			battery.qc2_exit.dirty = false;
			return 25;
		}
		switch (step) {
		case QC2_EXIT_PRESENT:
			if (sample.value == 0) return 0;
			if (sample.value != 1) return battery_qc2_exit_failed(EPROTO);
			battery.qc2_exit.dirty = false;
			break;
		case QC2_EXIT_TYPE:
			battery.qc2_exit.type = sample.value;
			break;
		case QC2_EXIT_SUBTYPE:
			if (!battery_fixed_qc_type(battery.qc2_exit.type, sample.value))
				return battery_qc2_exit_failed(ENXIO);
			break;
		case QC2_EXIT_ROLE:
			if (sample.value != ACE6_USB_NOT_REVERSE) return battery_qc2_exit_failed(EPERM);
			break;
		case QC2_EXIT_MOISTURE:
			if (sample.value != 0) return battery_qc2_exit_failed(EPERM);
			break;
		case QC2_EXIT_READ_ICL:
			if (sample.value < 0) return battery_qc2_exit_failed(EPROTO);
			if (sample.value <= ACE6_QC2_TRANSITION_UA) battery.qc2_exit.step = QC2_EXIT_VERIFY_ICL;
			break;
		case QC2_EXIT_VERIFY_ICL:
			if (sample.value < 0 || sample.value > ACE6_QC2_TRANSITION_UA)
				return battery_qc2_exit_failed(EPROTO);
			break;
		case QC2_EXIT_SET_LOW:
			battery.qc2_exit.due_ms = now + QC2_SETTLE_MS;
			break;
		case QC2_EXIT_READ_VBUS:
			hakios_tl("ace6-battery: QC2 exit VBUS measured_uV=%d\n", sample.value);
			if (!ace6_wired_qc2_rail(sample.value, ACE6_QC2_LOW_MV))
				return battery_qc2_exit_failed(EPROTO);
			battery.qc2.may_be_high = false;
			return 0;
		}
		battery.qc2_exit.step++;
	} else if (notice && step > QC2_EXIT_PRESENT && step <= QC2_EXIT_SET_LOW) {
		battery.qc2_exit.step = QC2_EXIT_PRESENT;
		return 25;
	}
	if (now < battery.qc2_exit.due_ms) return 25;

	static const unsigned queries[] = {
		[QC2_EXIT_PRESENT] = ACE6_USB_IN_STATUS, [QC2_EXIT_TYPE] = ACE6_USB_TYPE,
		[QC2_EXIT_SUBTYPE] = ACE6_USB_SUBTYPE, [QC2_EXIT_ROLE] = ACE6_USB_POWER_ROLE,
		[QC2_EXIT_MOISTURE] = ACE6_USB_MOISTURE, [QC2_EXIT_READ_ICL] = ACE6_USB_INPUT_LIMIT,
		[QC2_EXIT_VERIFY_ICL] = ACE6_USB_INPUT_LIMIT, [QC2_EXIT_READ_VBUS] = ACE6_USB_VOLTAGE,
	};
	int error;
	switch (battery.qc2_exit.step) {
	case QC2_EXIT_OUTPUT_OFF:
		error = ace6_adsp_pmic_set(ACE6_PMIC_SET_CHARGE_ENABLED, 0);
		break;
	case QC2_EXIT_CLAMP:
		error = ace6_adsp_pmic_set(ACE6_PMIC_SET_ICL_UA, ACE6_QC2_TRANSITION_UA);
		break;
	case QC2_EXIT_SET_LOW:
		error = ace6_adsp_pmic_set(ACE6_PMIC_SET_QC_MV, ACE6_QC2_LOW_MV);
		break;
	default:
		error = ace6_adsp_pmic_send(queries[battery.qc2_exit.step]);
		break;
	}
	if (error == EAGAIN) return 25;
	if (error) return battery_qc2_exit_failed(error);
	battery.qc2_exit.waiting = true;
	battery.qc2_exit.deadline_ms = now + 3000;
	return 25;
}
