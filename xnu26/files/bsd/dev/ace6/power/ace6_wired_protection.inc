/* SPDX-License-Identifier: MIT */
/* Same-device normal-protocol USB-temperature shutdown and recovery.
 * USB_TYPEC_MODE GET reports the current role, not the configured SET enum.
 * Match the stock SET acknowledgment contract, verify input suspend and
 * GPIO electrical state, and retain the trip through every failed step. */
enum {
	USB_PROTECT_CC_DISABLE, USB_PROTECT_INPUT_SUSPEND, USB_PROTECT_INPUT_READ,
	USB_PROTECT_DISCHARGE, USB_PROTECT_DISCHARGE_RELEASE, USB_PROTECT_CC_RESTORE,
	USB_PROTECT_RECOVERED,
};
static bool
battery_start_usb_protection(bool recovery)
{
	if (!battery.dcp_policy || battery.protection.active) return false;
	const struct ace6_usbtemp_status sensor = ace6_usbtemp_snapshot();
	if (!sensor.trip) return false;
	if (battery.protection.applied) {
		if (!recovery || !sensor.fresh || sensor.recovery != ACE6_USBTEMP_RECOVERY_COOL) return false;
		battery.protection.step = USB_PROTECT_DISCHARGE_RELEASE;
		battery.protection.recovering = true;
	} else {
		if (recovery || !battery_supported_type() || battery.typec != ACE6_TYPEC_SINK) return false;
		battery.protection.step = USB_PROTECT_CC_DISABLE;
		battery.protection.recovering = false;
	}
	battery.aicl_valid = false;
	battery.protection.waiting = false;
	battery.protection.due_ms = 0;
	battery.protection.active = true;
	return true;
}

static unsigned
battery_usb_protection_retry(uint64_t now, int error)
{
	hakios_tl("ace6-battery: USB protection step=%u failed=%d; trip retained\n",
	    battery.protection.step, error);
	battery.protection.waiting = false;
	if (battery.protection.step == USB_PROTECT_INPUT_READ)
		battery.protection.step = USB_PROTECT_INPUT_SUSPEND;
	battery.protection.due_ms = now + BATT_PERIOD_MS;
	return 25;
}

static unsigned
battery_poll_usb_protection(uint64_t now)
{
	const unsigned step = battery.protection.step;
	if (battery.protection.waiting) {
		struct ace6_pmic_sample sample = { 0 };
		int error = ace6_adsp_pmic_result(step == USB_PROTECT_INPUT_READ ? &sample : NULL);
		if (error == EAGAIN && now < battery.protection.deadline_ms) return 25;
		if (error) {
			ace6_adsp_pmic_reconnect();
			return battery_usb_protection_retry(now, error);
		}
		battery.protection.waiting = false;
		if (step == USB_PROTECT_INPUT_READ && sample.value != 0)
			return battery_usb_protection_retry(now, EPROTO);
		battery.protection.step++;
		/* Normal-protocol stock action waits 5+10 ms after CC disable,
		 * then 20 ms after input suspend, before asserting discharge. */
		if (step == USB_PROTECT_CC_DISABLE) battery.protection.due_ms = now + 15;
		if (step == USB_PROTECT_INPUT_SUSPEND) battery.protection.due_ms = now + 20;
	}
	if (now < battery.protection.due_ms) return 25;
	if (battery.protection.recovering) {
		const struct ace6_usbtemp_status sensor = ace6_usbtemp_snapshot();
		if (!sensor.fresh || sensor.recovery != ACE6_USBTEMP_RECOVERY_COOL) {
			/* Thermal recovery was withdrawn. Reassert the normal shutdown
			 * order even if GPIO was already lowered by a partial restore. */
			battery.protection.step = USB_PROTECT_CC_DISABLE;
			battery.protection.recovering = false;
		}
	}
	int error;
	switch (battery.protection.step) {
	case USB_PROTECT_CC_DISABLE:
		error = ace6_adsp_pmic_set(ACE6_PMIC_SET_TYPEC_MODE, 3);
		break;
	case USB_PROTECT_INPUT_SUSPEND:
		error = ace6_adsp_pmic_set(ACE6_PMIC_SET_ICL_UA, 0);
		break;
	case USB_PROTECT_INPUT_READ:
		error = ace6_adsp_pmic_send(ACE6_USB_INPUT_LIMIT);
		break;
	case USB_PROTECT_DISCHARGE:
		if (!ace6_usbdischg_set(true)) return battery_usb_protection_retry(now, EIO);
		battery.protection.applied = true;
		battery.protection.active = false;
		battery.policy_stopped = true;
		hakios_tl("ace6-battery: USB protection CC disabled, input suspended, discharge verified\n");
		battery_restart(now);
		return 25;
	case USB_PROTECT_DISCHARGE_RELEASE:
		if (!ace6_usbdischg_set(false)) return battery_usb_protection_retry(now, EIO);
		battery.protection.step++;
		return 25;
	case USB_PROTECT_CC_RESTORE:
		/* Installed qcom_typec_port_role[6] is wire value 4. */
		error = ace6_adsp_pmic_set(ACE6_PMIC_SET_TYPEC_MODE, 4);
		break;
	case USB_PROTECT_RECOVERED:
		if (!ace6_usbtemp_finish_recovery()) return battery_usb_protection_retry(now, EAGAIN);
		battery.protection.applied = false;
		battery.protection.active = false;
		battery.policy_stopped = true;
		hakios_tl("ace6-battery: USB protection hardware restored; requalifying attachment\n");
		battery_restart(now);
		return 25;
	default:
		return battery_usb_protection_retry(now, EPROTO);
	}
	if (error == EAGAIN) return 25;
	if (error) return battery_usb_protection_retry(now, error);
	battery.protection.waiting = true;
	battery.protection.deadline_ms = now + 3000;
	return 25;
}
