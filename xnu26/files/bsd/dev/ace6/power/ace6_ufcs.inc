/* SPDX-License-Identifier: MIT */
/* This profile identifies an adapter through the charger ADSP. The
 * ordinary buck policy retains its initial 5 V limit during the probe. */
enum {
	UFCS_EVENT_MS = 120, UFCS_REPLY_MS = 2500,
	UFCS_EXIT_POLLS = 30, UFCS_EXIT_POLL_MS = 20, UFCS_EXIT_SETTLE_MS = 300,
};

static void
battery_ufcs_advance(enum battery_ufcs_phase phase, uint64_t due)
{
	battery.ufcs.phase = phase;
	battery.ufcs.due_ms = due;
	battery.ufcs.deadline_ms = due + UFCS_REPLY_MS;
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
	ace6_adsp_pmic_take_ufcs_notices();
	battery_ufcs_advance(BATT_UFCS_CHECK_IDLE, now);
	return true;
}

static unsigned
battery_ufcs_end(uint64_t now, int error)
{
	struct battery_ufcs *ufcs = &battery.ufcs;
	if (error) hakios_tl("ace6-battery: UFCS phase=%u error=%d\n", ufcs->phase, error);
	if (ufcs->owns_session) {
		bool retry = ufcs->phase >= BATT_UFCS_EXIT_CHECK;
		ufcs->exit_polls = 0;
		ufcs->exit_sent = false;
		battery_ufcs_advance(BATT_UFCS_EXIT_CHECK, retry ? now + BATT_PERIOD_MS : now);
		return UFCS_EXIT_POLL_MS;
	}
	ufcs->phase = BATT_UFCS_IDLE;
	battery_restart(now);
	return 0;
}

static bool
battery_ufcs_safe(uint64_t now)
{
	struct ace6_charge_gauge gauge;
	return battery_connector_safe(ace6_usbtemp_snapshot()) && battery_discharge_safe() &&
	    ace6_sn28_charge_snapshot(&gauge, now) && gauge.pack_verified;
}

static unsigned
battery_poll_ufcs(uint64_t now, bool stopping)
{
	struct battery_ufcs *ufcs = &battery.ufcs;
	bool connected = battery_check_notice();
	ufcs->notices |= ace6_adsp_pmic_take_ufcs_notices();
	bool exiting = ufcs->phase >= BATT_UFCS_EXIT_CHECK;
	bool abort_probe = !exiting && (stopping || (!ufcs->foreign_session && (!connected || !battery_ufcs_safe(now) ||
	    (ufcs->notices & (ACE6_UFCS_ATTACHMENT_CHANGED | ACE6_UFCS_FIRMWARE_EXIT)))));
	bool set = ufcs->phase == BATT_UFCS_DPDM || ufcs->phase == BATT_UFCS_START ||
	    ufcs->phase == BATT_UFCS_EXIT || ufcs->phase == BATT_UFCS_RELEASE_DPDM;
	if (ufcs->waiting) {
		struct ace6_pmic_sample sample = { 0 };
		int error = ace6_adsp_pmic_result(set ? NULL : &sample);
		if (error == EAGAIN && now < ufcs->deadline_ms) return 10;
		ufcs->waiting = false;
		if (error) {
			if (error != EPROTO) ace6_adsp_pmic_reconnect();
			if (ufcs->foreign_session && !stopping) {
				battery_ufcs_advance(BATT_UFCS_CHECK_IDLE, now + BATT_PERIOD_MS);
				return UFCS_EXIT_POLL_MS;
			}
			return battery_ufcs_end(now, error == EAGAIN ? ETIMEDOUT : error);
		}
		if (abort_probe) {
			/* Acknowledged START can still be establishing the session. */
			return battery_ufcs_end(ufcs->phase == BATT_UFCS_START ? now + UFCS_EVENT_MS : now, ECANCELED);
		}
		switch (ufcs->phase) {
		case BATT_UFCS_CHECK_IDLE:
			if (sample.value != 0) {
				/* Keep the buck path at its initial limit while an
				 * existing firmware session still owns DP/DM. */
				if (!ufcs->foreign_session) hakios_tl("ace6-battery: UFCS already active in firmware\n");
				ufcs->foreign_session = true;
				battery_ufcs_advance(BATT_UFCS_CHECK_IDLE, now + BATT_PERIOD_MS);
				break;
			}
			if (ufcs->foreign_session) return battery_ufcs_end(now, 0);
			battery_ufcs_advance(BATT_UFCS_DPDM, now);
			break;
		case BATT_UFCS_DPDM:
			battery_ufcs_advance(BATT_UFCS_START, now);
			break;
		case BATT_UFCS_START:
			ufcs->phase = BATT_UFCS_WAIT_HANDSHAKE;
			ufcs->deadline_ms = now + UFCS_EVENT_MS;
			break;
		case BATT_UFCS_DEVICE_LOW:
			ufcs->info_low = (uint32_t)sample.value;
			battery_ufcs_advance(BATT_UFCS_DEVICE_HIGH, now);
			break;
		case BATT_UFCS_DEVICE_HIGH:
			hakios_tl("ace6-battery: UFCS device info=%#llx\n",
			    (unsigned long long)((uint64_t)(uint32_t)sample.value << 32 | ufcs->info_low));
			ufcs->phase = BATT_UFCS_WAIT_PDO;
			ufcs->deadline_ms = now + UFCS_EVENT_MS;
			break;
		case BATT_UFCS_READ_PDO:
			for (int32_t i = 0; i < sample.value; i++) {
				const struct ace6_ufcs_pdo *pdo = &sample.pdo[i];
				hakios_tl("ace6-battery: UFCS PDO %u mV=%u-%u step=%u mA=%u-%u step=%u\n",
				    (unsigned)pdo->index, pdo->min_mv, pdo->max_mv, (unsigned)pdo->step_mv,
				    pdo->min_ma, pdo->max_ma, (unsigned)pdo->step_ma);
			}
			battery_ufcs_advance(BATT_UFCS_SOURCE_LOW, now);
			break;
		case BATT_UFCS_SOURCE_LOW:
			ufcs->info_low = (uint32_t)sample.value;
			battery_ufcs_advance(BATT_UFCS_SOURCE_HIGH, now);
			break;
		case BATT_UFCS_SOURCE_HIGH: {
			/* UFCS SOURCE_INFO uses 10 mV and 10 mA units, with
			 * temperatures offset by 50 C. A zero temperature field
			 * denotes an unavailable reading. */
			const uint32_t high = (uint32_t)sample.value;
			hakios_tl("ace6-battery: UFCS source mV=%u mA=%u usb_C=%d adapter_C=%d (-50 unavailable)\n",
			    (ufcs->info_low >> 16) * 10, (ufcs->info_low & 0xffff) * 10,
			    (int)(high & 0xff) - 50, (int)((high >> 8) & 0xff) - 50);
			return battery_ufcs_end(now, 0);
		}
		case BATT_UFCS_EXIT_CHECK:
			if (sample.value == 0) {
				battery_ufcs_advance(BATT_UFCS_RELEASE_DPDM, now + UFCS_EXIT_SETTLE_MS);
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
		case BATT_UFCS_RELEASE_DPDM:
			ufcs->owns_session = false;
			hakios_tl("ace6-battery: UFCS exit confirmed by ADSP\n");
			return battery_ufcs_end(now, 0);
		default:
			return battery_ufcs_end(now, EPROTO);
		}
	}
	if (!stopping && !battery.protection.applied && ace6_usbtemp_snapshot().trip &&
	    battery_start_usb_protection(false)) return 10;
	if (abort_probe) {
		uint64_t due = ufcs->phase == BATT_UFCS_WAIT_HANDSHAKE ? ufcs->deadline_ms : now;
		return battery_ufcs_end(due, ECANCELED);
	}
	if (ufcs->phase == BATT_UFCS_WAIT_HANDSHAKE) {
		if (!(ufcs->notices & ACE6_UFCS_HANDSHAKE))
			return now < ufcs->deadline_ms ? 10 : battery_ufcs_end(now, ETIMEDOUT);
		hakios_tl("ace6-battery: UFCS handshake confirmed by ADSP\n");
		battery_ufcs_advance(BATT_UFCS_DEVICE_LOW, now);
	}
	if (ufcs->phase == BATT_UFCS_WAIT_PDO) {
		if (!(ufcs->notices & ACE6_UFCS_PDO_READY))
			return now < ufcs->deadline_ms ? 10 : battery_ufcs_end(now, ETIMEDOUT);
		battery_ufcs_advance(BATT_UFCS_READ_PDO, now);
	}
	if (now < ufcs->due_ms) return 10;
	int error;
	switch (ufcs->phase) {
	case BATT_UFCS_CHECK_IDLE:
	case BATT_UFCS_EXIT_CHECK:
		error = ace6_adsp_pmic_send(ACE6_BATT_UFCS_RUNNING);
		break;
	case BATT_UFCS_DPDM:
	case BATT_UFCS_RELEASE_DPDM:
		error = ace6_adsp_pmic_set(ACE6_PMIC_UFCS_PREPARE_DPDM, 0);
		break;
	case BATT_UFCS_START:
		error = ace6_adsp_pmic_set(ACE6_PMIC_UFCS_START, 1);
		if (!error) {
			ufcs->owns_session = true;
			ufcs->notices &= ~(ACE6_UFCS_HANDSHAKE | ACE6_UFCS_PDO_READY);
		}
		break;
	case BATT_UFCS_READ_PDO:
		error = ace6_adsp_pmic_send(ACE6_UFCS_PDOS);
		break;
	case BATT_UFCS_DEVICE_LOW:
	case BATT_UFCS_DEVICE_HIGH:
		error = ace6_adsp_pmic_send(ufcs->phase == BATT_UFCS_DEVICE_LOW ?
		    ACE6_UFCS_DEVICE_LOW : ACE6_UFCS_DEVICE_HIGH);
		break;
	case BATT_UFCS_SOURCE_LOW:
	case BATT_UFCS_SOURCE_HIGH:
		error = ace6_adsp_pmic_send(ufcs->phase == BATT_UFCS_SOURCE_LOW ?
		    ACE6_UFCS_SOURCE_LOW : ACE6_UFCS_SOURCE_HIGH);
		break;
	case BATT_UFCS_EXIT:
		error = ace6_adsp_pmic_set(ACE6_PMIC_UFCS_EXIT, 1);
		break;
	default:
		return battery_ufcs_end(now, EPROTO);
	}
	if (error == EAGAIN && now < ufcs->deadline_ms) return 10;
	if (error && ufcs->foreign_session && !stopping) {
		battery_ufcs_advance(BATT_UFCS_CHECK_IDLE, now + BATT_PERIOD_MS);
		return UFCS_EXIT_POLL_MS;
	}
	if (error) return battery_ufcs_end(now, error == EAGAIN ? ETIMEDOUT : error);
	ufcs->waiting = true;
	ufcs->deadline_ms = now + UFCS_REPLY_MS;
	return 10;
}

static unsigned
battery_quiesce(void)
{
	if (battery.ufcs.phase != BATT_UFCS_IDLE && battery.protection.active)
		return battery_poll_usb_protection(battery_now_ms());
	if (battery.ufcs.phase != BATT_UFCS_IDLE) return battery_poll_ufcs(battery_now_ms(), true);
	return battery_qc2_quiesce();
}
