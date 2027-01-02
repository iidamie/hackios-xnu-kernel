/* SPDX-License-Identifier: MIT */

static void
ufcs_pdo_test_open(void)
{
	pmic_reset_channel();
	adsp_hw_up = available = true;
	pmic.wanted = pmic.open_sent = pmic.opened = true;
	pmic.subscribe_usb = pmic.subscribed = true;
	pmic.advertised = PMIC_INITIAL_INTENTS;
	pmic.remote = 17;
	pmic.intents.head = &peer;
	assert(!ufcs_test_get(ACE6_USB_IN_STATUS, 1));
	assert(!ufcs_test_get(ACE6_USB_POWER_ROLE, ACE6_USB_NOT_REVERSE));
	pmic.verified_session = pmic_ufcs_session;
	available = true;
}

static void
ufcs_pdo_notice(uint32_t id)
{
	uint8_t *frame = incoming + 16;
	ace6_battery_put(frame, ACE6_BATT_OWNER);
	ace6_battery_put(frame + 4, ACE6_PMIC_NOTIFY);
	ace6_battery_put(frame + 8, ACE6_PMIC_NOTIFY_IND);
	ace6_battery_put(frame + 12, id);
	assert(pmic_receive(GLINK_TX_DATA, 2, 0, ACE6_PMIC_NOTIFY_BYTES, 0));
}

static void
ufcs_pdo_reply(uint32_t property, uint32_t result)
{
	make_set_reply(incoming + 16, 0x33, property, result);
	assert(pmic_receive(GLINK_TX_DATA, 1, 0, ACE6_BATT_BYTES, 0));
	available = true;
}

static void
ufcs_pdo_check_write(unsigned property, unsigned value)
{
	assert(ace6_battery_word(outgoing + 8) == ACE6_BATT_BYTES);
	assert(ace6_battery_word(outgoing + 16) == ACE6_BATT_OWNER);
	assert(ace6_battery_word(outgoing + 20) == ACE6_BATT_REQ_RESP);
	assert(ace6_battery_word(outgoing + 24) == 0x33);
	assert(ace6_battery_word(outgoing + 28) == 0);
	assert(ace6_battery_word(outgoing + 32) == property);
	assert(ace6_battery_word(outgoing + 36) == value);
}

static const struct ace6_ufcs_caps ufcs_pdo_test_caps = {
	.pdo_count = 1, .vendor_limit_ma = 10950,
	.pdo = { { .min_mv = 5000, .max_mv = 11000, .min_ma = 500, .max_ma = 10950,
	    .step_mv = 20, .step_ma = 50, .index = 1 } },
	.emark = UINT64_C(2) << 40 | UINT64_C(6) << 32 | UINT64_C(1100) << 16 | UINT64_C(1200),
};

static const struct ace6_ufcs_request ufcs_pdo_test_initial = { 5000, 800 };

static int
ufcs_pdo_test_poll(struct ace6_ufcs_pdo_transaction *pdo, uint32_t protection_ma)
{
	return ace6_adsp_pmic_ufcs_poll_pdo(pdo, pdo->session, protection_ma, UINT64_MAX, NULL);
}

static void
test_ufcs_pdo_transaction(void)
{
	ufcs_pdo_test_open();
	struct ace6_ufcs_pdo_transaction pdo = { 0 };
	struct ace6_ufcs_session_id session = pmic_ufcs_session;
	assert(!ace6_adsp_pmic_ufcs_begin_pdo(&pdo, session, &ufcs_pdo_test_caps,
	    (struct ace6_ufcs_request){ 8200, 800 }));
	pmic.verified_session = (struct ace6_ufcs_session_id){ 0 };
	assert(!ace6_adsp_pmic_ufcs_begin_pdo(&pdo, session, &ufcs_pdo_test_caps, ufcs_pdo_test_initial));
	pmic.verified_session = session;
	assert(ace6_adsp_pmic_set(ACE6_PMIC_UFCS_PDO_MV, 8200) == EOPNOTSUPP);
	assert(ace6_adsp_pmic_set_in_session(ACE6_PMIC_UFCS_PDO_MA, 800, &session) == EOPNOTSUPP);
	assert(ace6_adsp_pmic_ufcs_begin_pdo(&pdo, session, &ufcs_pdo_test_caps, ufcs_pdo_test_initial));
	ufcs_pdo_notice(0x74);
	ufcs_pdo_notice(0x75);
	assert(!ace6_adsp_pmic_ufcs_power_ready(&session));
	assert(ufcs_pdo_test_poll(&pdo, 800) == EAGAIN && !pmic.pending);

	/* The shared slot is busy. Readiness stays valid while the GET drains. */
	assert(!ace6_adsp_pmic_send(ACE6_BATT_UFCS_RUNNING));
	ufcs_pdo_notice(0x70);
	assert(ace6_adsp_pmic_take_ufcs_notices(NULL) == (ACE6_UFCS_PDO_READY | ACE6_UFCS_VERIFY_READY));
	assert(!ace6_adsp_pmic_take_ufcs_notices(NULL) && ace6_adsp_pmic_ufcs_power_ready(&session));
	assert(ufcs_pdo_test_poll(&pdo, 800) == EAGAIN && pmic.pending_id == ACE6_BATT_UFCS_RUNNING);
	make_reply(ACE6_BATT_UFCS_RUNNING, 1, 0, incoming + 16);
	assert(pmic_receive(GLINK_TX_DATA, 1, 0, ACE6_BATT_BYTES, 0));
	struct ace6_pmic_sample sample;
	assert(!ace6_adsp_pmic_result_in_session(&sample, &session) && sample.value == 1);
	available = true;
	assert(ufcs_pdo_test_poll(&pdo, 800) == EAGAIN && pdo.phase == UFCS_PDO_WAIT_VOLTAGE_ACK);
	ufcs_pdo_check_write(0x37, 5000);
	ufcs_pdo_reply(0x38, 0);
	assert(ufcs_pdo_test_poll(&pdo, 800) == EAGAIN && pdo.phase == UFCS_PDO_WAIT_VOLTAGE_ACK);
	ufcs_pdo_reply(0x37, 0);
	assert(ufcs_pdo_test_poll(&pdo, 800) == EAGAIN && pdo.phase == UFCS_PDO_WAIT_CURRENT_ACK);
	ufcs_pdo_check_write(0x38, 800);
	ufcs_pdo_notice(0x70);
	ufcs_pdo_reply(0x37, 0);
	assert(ufcs_pdo_test_poll(&pdo, 800) == EAGAIN && pdo.phase == UFCS_PDO_WAIT_CURRENT_ACK);
	ufcs_pdo_reply(0x38, 0);
	assert(ufcs_pdo_test_poll(&pdo, 800) == 0 && !pmic.pending);
	assert(pdo.acknowledged.mv == 5000 && pdo.acknowledged.ma == 800);
	assert(!ace6_adsp_pmic_ufcs_power_ready(&session));

	assert(!ace6_adsp_pmic_ufcs_begin_pdo(&pdo, session, &ufcs_pdo_test_caps,
	    (struct ace6_ufcs_request){ 8210, 800 }));
	assert(pdo.phase == UFCS_PDO_FINISHED && pdo.acknowledged.mv == 5000);
	assert(ace6_adsp_pmic_ufcs_begin_pdo(&pdo, session, &ufcs_pdo_test_caps,
	    (struct ace6_ufcs_request){ 8300, 800 }));
	assert(ufcs_pdo_test_poll(&pdo, 800) == EAGAIN && !pmic.pending);
	ufcs_pdo_notice(0x70);
	assert(ufcs_pdo_test_poll(&pdo, 800) == EAGAIN && pdo.phase == UFCS_PDO_WAIT_VOLTAGE_ACK);
	ufcs_pdo_check_write(0x37, 8300);
	puts("UFCS PDO: fresh power-ready, serialized voltage/current and independent ACKs passed");
}

static void
test_ufcs_pdo_loaded(void)
{
	static const struct ace6_ufcs_request stock[] = {
		{ 5000, 800 }, { 7000, 800 }, { 8000, 800 }, { 8100, 800 }, { 8200, 800 },
		{ 11000, 800 }, { 11000, 1000 }, { 11000, 1200 }, { 11000, 1400 }, { 11000, 1600 },
		{ 11000, 600 }, { 11000, 500 },
	};
	ufcs_pdo_test_open();
	struct ace6_ufcs_pdo_transaction pdo = { 0 };
	struct ace6_ufcs_session_id session = pmic_ufcs_session;
	for (unsigned i = 0; i < sizeof(stock) / sizeof(stock[0]); i++) {
		struct ace6_ufcs_request previous = pdo.acknowledged;
		if (previous.mv != 11000) {
			assert(!ace6_adsp_pmic_ufcs_begin_pdo(&pdo, session, &ufcs_pdo_test_caps,
			    (struct ace6_ufcs_request){ 11000, 1000 }));
		}
		assert(ace6_adsp_pmic_ufcs_begin_pdo(&pdo, session, &ufcs_pdo_test_caps, stock[i]));
		if (i != 7) {
			assert(ufcs_pdo_test_poll(&pdo, stock[i].ma) == EAGAIN && !pmic.pending);
			ufcs_pdo_notice(0x70);
		} else {
			assert(ace6_adsp_pmic_ufcs_power_ready(&session));
		}
		assert(ufcs_pdo_test_poll(&pdo, stock[i].ma) == EAGAIN);
		ufcs_pdo_check_write(0x37, stock[i].mv);
		ufcs_pdo_reply(0x37, 0);
		assert(ufcs_pdo_test_poll(&pdo, stock[i].ma) == EAGAIN);
		ufcs_pdo_check_write(0x38, stock[i].ma);
		assert(pdo.acknowledged.mv == previous.mv && pdo.acknowledged.ma == previous.ma);
		if (i == 6) ufcs_pdo_notice(0x57);
		ufcs_pdo_reply(0x38, 0);
		if (i == 6) {
			/* The next ready can be queued behind the ACK before the
			 * worker consumes it or confirms the refreshed port. */
			assert(!ace6_adsp_pmic_ufcs_power_ready(&session));
			ufcs_pdo_notice(0x70);
			assert(ufcs_pdo_test_poll(&pdo, stock[i].ma) == EAGAIN && !pmic.pending);
			assert(pdo.phase == UFCS_PDO_CONFIRM_CURRENT && pdo.acknowledged.ma == previous.ma);
			assert(!ufcs_test_get(ACE6_USB_IN_STATUS, 1));
			available = true;
		}
		assert(ufcs_pdo_test_poll(&pdo, stock[i].ma) == 0);
		assert(pdo.acknowledged.mv == stock[i].mv && pdo.acknowledged.ma == stock[i].ma);
	}

	static const struct ace6_ufcs_request invalid[] = {
		{ 8300, 800 }, { 11000, 499 }, { 11000, 801 }, { 11000, 11000 }, { 11020, 800 },
	};
	for (unsigned i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		assert(!ace6_adsp_pmic_ufcs_begin_pdo(&pdo, session, &ufcs_pdo_test_caps, invalid[i]));
		assert(pdo.phase == UFCS_PDO_FINISHED && pdo.acknowledged.mv == 11000 && pdo.acknowledged.ma == 500);
	}
	struct ace6_ufcs_request next = { 11000, 700 };
	assert(ace6_adsp_pmic_ufcs_begin_pdo(&pdo, session, &ufcs_pdo_test_caps, next));
	ufcs_pdo_notice(0x70);
	assert(ufcs_pdo_test_poll(&pdo, 700) == EAGAIN);
	ufcs_pdo_check_write(0x37, 11000);
	assert(ufcs_pdo_test_poll(&pdo, 600) == EAGAIN && pdo.cancelled);
	ufcs_pdo_reply(0x37, 0);
	assert(ufcs_pdo_test_poll(&pdo, 700) == ECANCELED && !pmic.pending);
	assert(!pdo.acknowledged.mv && !pdo.acknowledged.ma);
	assert(!ace6_adsp_pmic_ufcs_begin_pdo(&pdo, session, &ufcs_pdo_test_caps, next));
	assert(!ace6_adsp_pmic_ufcs_begin_pdo(&pdo, session, &ufcs_pdo_test_caps, ufcs_pdo_test_initial));
	puts("UFCS loaded PDO: stock current sequence, readback boundary, rejected requests and protection revocation passed");
}

static void
test_ufcs_pdo_sample_deadline(void)
{
	enum { AT_BOUNDARY, EXPIRED, NO_READY, FOREIGN, TIMED_OUT };
	for (unsigned scenario = AT_BOUNDARY; scenario <= TIMED_OUT; scenario++) {
		ufcs_pdo_test_open();
		struct ace6_ufcs_session_id session = pmic_ufcs_session;
		struct ace6_ufcs_pdo_transaction pdo = {
			.session = session, .phase = UFCS_PDO_FINISHED, .acknowledged = { 5000, 800 },
		};
		const struct ace6_ufcs_request proposal = { 7000, 800 }, revised = { 7300, 800 };
		const struct ace6_ufcs_pdo_transaction last_pair = pdo;
		assert(ace6_adsp_pmic_ufcs_begin_pdo(&pdo, session, &ufcs_pdo_test_caps, proposal));
		const uint64_t ready_deadline = pdo.send_deadline;
		if (scenario != NO_READY) ufcs_pdo_notice(0x70);
		uint64_t valid_through = clock_us / 1000 + 500;
		clock_us = (valid_through + (scenario != AT_BOUNDARY)) * 1000;
		int error = ace6_adsp_pmic_ufcs_poll_pdo(&pdo, session, 800, valid_through, NULL);
		if (scenario == AT_BOUNDARY) {
			assert(error == EAGAIN && pdo.phase == UFCS_PDO_WAIT_VOLTAGE_ACK);
			ufcs_pdo_check_write(0x37, proposal.mv);
		} else {
			assert(error == ESTALE && pdo.phase == UFCS_PDO_WAIT_READY && pdo.refresh_needed && !pmic.pending);
			assert(pdo.acknowledged.mv == last_pair.acknowledged.mv && pdo.acknowledged.ma == last_pair.acknowledged.ma);
			assert(ace6_adsp_pmic_ufcs_power_ready(&session) == (scenario != NO_READY));
			if (scenario == FOREIGN || scenario == TIMED_OUT) {
				if (scenario == FOREIGN) ufcs_pdo_test_open();
				else clock_us = ready_deadline;
				assert(!ace6_adsp_pmic_ufcs_begin_pdo(&pdo, pmic_ufcs_session, &ufcs_pdo_test_caps, revised));
				assert(ufcs_pdo_test_poll(&pdo, 800) == (scenario == FOREIGN ? ECANCELED : ETIMEDOUT));
				assert(!pmic.pending);
				continue;
			}
			assert(ace6_adsp_pmic_ufcs_begin_pdo(&pdo, session, &ufcs_pdo_test_caps, revised));
			assert(!pdo.refresh_needed && pdo.send_deadline == ready_deadline);
			if (scenario == NO_READY) {
				assert(ufcs_pdo_test_poll(&pdo, 800) == EAGAIN && !pmic.pending);
				ufcs_pdo_notice(0x70);
			}
			assert(ufcs_pdo_test_poll(&pdo, 800) == EAGAIN && pmic.pending);
			ufcs_pdo_check_write(0x37, revised.mv);
		}
		/* Fresh telemetry can authorize the second SET in the same epoch. */
		clock_us += 1000;
		ufcs_pdo_reply(0x37, 0);
		uint64_t refreshed = clock_us / 1000;
		assert(ace6_adsp_pmic_ufcs_poll_pdo(&pdo, session, 800, refreshed, NULL) == EAGAIN && pmic.pending);
		ufcs_pdo_check_write(0x38, 800);
		ufcs_pdo_reply(0x38, 0);
		assert(ace6_adsp_pmic_ufcs_poll_pdo(&pdo, session, 800, refreshed, NULL) == 0 && !pmic.pending);
		assert(pdo.acknowledged.mv == (scenario == AT_BOUNDARY ? proposal.mv : revised.mv));
	}
	puts("UFCS PDO: sampled first-write deadline, replanning and ready latch lifetime passed");
}

static void
test_ufcs_pdo_input_epoch(void)
{
	const struct ace6_ufcs_request initial = { 5000, 800 }, next = { 7000, 800 };
	for (unsigned i = 0; i < 2; i++) {
		ufcs_pdo_test_open();
		struct ace6_ufcs_session_id session = pmic_ufcs_session;
		struct ace6_ufcs_input_epoch sampled, live;
		assert(!ace6_adsp_pmic_ufcs_input_epoch(&session, &sampled));
		struct ace6_ufcs_pdo_transaction pdo = {
			.session = session, .phase = UFCS_PDO_FINISHED, .acknowledged = initial,
		};
		assert(ace6_adsp_pmic_ufcs_begin_pdo(&pdo, session, &ufcs_pdo_test_caps, next));
		uint64_t ready_deadline = pdo.send_deadline;
		ufcs_pdo_notice(i ? 0x7d : 0x57);
		assert(ace6_adsp_pmic_ufcs_input_epoch(&session, &live) == EAGAIN);
		assert(!ufcs_test_get(ACE6_USB_IN_STATUS, 1));
		if (i) {
			assert(ace6_adsp_pmic_ufcs_input_epoch(&session, &live) == EAGAIN);
			available = true;
			assert(!ufcs_test_get(ACE6_USB_POWER_ROLE, ACE6_USB_NOT_REVERSE));
		}
		available = true;
		assert(!ace6_adsp_pmic_ufcs_input_epoch(&session, &live));
		assert(!ace6_ufcs_same_input_epoch(sampled, live));
		ufcs_pdo_notice(0x70);
		uint64_t valid_through = clock_us / 1000 + 500;
		assert(ace6_adsp_pmic_ufcs_poll_pdo(&pdo, session, 800, valid_through, &sampled) == ESTALE);
		assert(pdo.refresh_needed && !pmic.pending && pdo.acknowledged.mv == initial.mv);
		assert(ace6_adsp_pmic_ufcs_power_ready(&session));
		assert(ace6_adsp_pmic_ufcs_begin_pdo(&pdo, session, &ufcs_pdo_test_caps, next));
		assert(pdo.send_deadline == ready_deadline);
		assert(ace6_adsp_pmic_ufcs_poll_pdo(&pdo, session, 800, valid_through, &live) == EAGAIN);
		ufcs_pdo_check_write(0x37, next.mv);
		ufcs_pdo_reply(0x37, 0);
		assert(ace6_adsp_pmic_ufcs_poll_pdo(&pdo, session, 800, valid_through, &live) == EAGAIN);
		ufcs_pdo_check_write(0x38, next.ma);
		ufcs_pdo_reply(0x38, 0);
		assert(!ace6_adsp_pmic_ufcs_poll_pdo(&pdo, session, 800, valid_through, &live));
	}
	puts("UFCS PDO: same-session input and role epoch changes require fresh measurements");
}

static void
test_ufcs_pdo_partial_pair(void)
{
	enum { EXPIRED, INPUT_EPOCH, ROLE_EPOCH, REQUALIFIED, LOST_EPOCH };
	for (unsigned scenario = EXPIRED; scenario <= LOST_EPOCH; scenario++) {
		ufcs_pdo_test_open();
		struct ace6_ufcs_session_id session = pmic_ufcs_session;
		struct ace6_ufcs_input_epoch epoch;
		assert(!ace6_adsp_pmic_ufcs_input_epoch(&session, &epoch));
		struct ace6_ufcs_pdo_transaction pdo = {
			.session = session, .phase = UFCS_PDO_FINISHED, .acknowledged = { 8200, 800 },
		};
		struct ace6_ufcs_request request = { 11000, 800 };
		assert(ace6_adsp_pmic_ufcs_begin_pdo(&pdo, session, &ufcs_pdo_test_caps, request));
		ufcs_pdo_notice(0x70);
		uint64_t valid = clock_us / 1000 + 500;
		assert(ace6_adsp_pmic_ufcs_poll_pdo(&pdo, session, 800, valid, &epoch) == EAGAIN);
		ufcs_pdo_check_write(0x37, 11000);
		if (scenario == EXPIRED) clock_us = (valid + 1) * 1000;
		if (scenario == INPUT_EPOCH || scenario == ROLE_EPOCH)
			ufcs_pdo_notice(scenario == INPUT_EPOCH ? 0x57 : 0x7d);
		assert(ace6_adsp_pmic_ufcs_poll_pdo(&pdo, session, 800, valid, &epoch) == EAGAIN && pmic.pending);
		ufcs_pdo_reply(0x37, 0);
		if (scenario == REQUALIFIED) {
			available = false;
			assert(ace6_adsp_pmic_ufcs_poll_pdo(&pdo, session, 800, valid, &epoch) == EAGAIN);
			assert(pdo.phase == UFCS_PDO_SEND_CURRENT && !pmic.pending);
			ufcs_pdo_notice(0x7d);
			available = true;
			assert(!ufcs_test_get(ACE6_USB_IN_STATUS, 1));
			assert(!ufcs_test_get(ACE6_USB_POWER_ROLE, ACE6_USB_NOT_REVERSE));
			assert(!ace6_adsp_pmic_ufcs_input_epoch(&session, &epoch));
		}
		unsigned sent = sent_count;
		assert(ace6_adsp_pmic_ufcs_poll_pdo(&pdo, session, 800, valid,
		    scenario == LOST_EPOCH ? NULL : &epoch) == ECANCELED);
		assert(!pmic.pending && sent_count == sent && !pdo.acknowledged.mv);
		assert(!ace6_adsp_pmic_ufcs_begin_pdo(&pdo, session, &ufcs_pdo_test_caps, request));
	}
	puts("UFCS PDO: partial pairs drain voltage ACK and stop on stale data or port refresh");
}

static void
test_ufcs_loaded_plan(void)
{
	ufcs_pdo_test_open();
	struct ace6_ufcs_session_id session = pmic_ufcs_session;
	struct ace6_ufcs_input_epoch epoch;
	assert(!ace6_adsp_pmic_ufcs_input_epoch(&session, &epoch));
	clock_us = 1000 * 1000;
	struct ace6_ufcs_monitor_sample sample = {
		.session = session, .sampled_ms = 1000, .temperature_sampled_ms = 1000,
		.source = { .mv = 8200, .ma = 800 },
		.gauge = { .sampled_ms = 1000, .cell_min_mv = 3880, .cell_max_mv = 3900,
		    .current_ua = 800000, .pack_verified = true },
		.btb = { .started_ms = 980, .sampled_ms = 990, .valid = true },
		.full_temperature = { .cool_decic = 120 },
		.shell_temp_decic = 230, .temperature_valid = true, .gauge_safe = true,
		.connector_safe = true, .adsp_mos_off = true, .physical_mos_on = true,
	};
	struct ace6_ufcs_curve_start start = {
		.ui_soc = 50, .allowed_soc = 90, .shell_decic = 230,
		.highest_cell_mv = 3900, .shell_valid = true,
	};
	struct ace6_ufcs_monitor monitor = { 0 };
	struct ace6_ufcs_curve curve;
	assert(ace6_ufcs_monitor_begin(&monitor, session, session, ACE6_UFCS_VERIFIED, 1000, &sample.btb));
	assert(ace6_ufcs_curve_begin(&curve, session, &start, 1000));
	struct ace6_ufcs_loaded_plan plan;
	struct ace6_ufcs_pdo_transaction pdo = {
		.session = session, .phase = UFCS_PDO_FINISHED, .acknowledged = { 8200, 800 },
	};
	/* An active pump alone cannot authorize the 11 V transition. */
	struct ace6_ufcs_monitor rejected = monitor;
	struct ace6_ufcs_curve rejected_curve = curve;
	assert(ace6_ufcs_monitor_plan(&rejected, &rejected_curve, &ufcs_pdo_test_caps, &sample, pdo.acknowledged,
	    750, 1000, false, false, &plan) == ACE6_UFCS_MONITOR_STOP);
	assert(!plan.request.mv && !plan.protection_ma);
	for (unsigned i = 0; i < 3; i++) {
		uint64_t now = clock_us / 1000;
		assert(ace6_ufcs_monitor_plan(&monitor, &curve, &ufcs_pdo_test_caps, &sample, pdo.acknowledged,
		    10950, now, false, false, &plan) == ACE6_UFCS_MONITOR_ADJUST);
		assert(plan.request.mv == 11000 && plan.request.ma == 800 + i * 200 && plan.valid_through_ms == 1480);
		assert(ace6_adsp_pmic_ufcs_begin_pdo(&pdo, session, &ufcs_pdo_test_caps, plan.request));
		ufcs_pdo_notice(0x70);
		assert(ace6_adsp_pmic_ufcs_poll_pdo(&pdo, session, plan.protection_ma, plan.valid_through_ms, &epoch) == EAGAIN);
		ufcs_pdo_check_write(0x37, 11000);
		ufcs_pdo_reply(0x37, 0);
		if (i == 2) {
			/* Revoke the allowed current between SETs on the real executor. */
			assert(ace6_ufcs_monitor_plan(&monitor, &curve, &ufcs_pdo_test_caps, &sample, pdo.acknowledged,
			    800, now, false, false, &plan) == ACE6_UFCS_MONITOR_ADJUST);
			assert(plan.protection_ma == 800 && plan.request.ma == 800);
			unsigned sent = sent_count;
			assert(ace6_adsp_pmic_ufcs_poll_pdo(&pdo, session, plan.protection_ma,
			    plan.valid_through_ms, &epoch) == ECANCELED);
			assert(sent_count == sent && !pmic.pending && !pdo.acknowledged.mv);
			break;
		}
		assert(ace6_adsp_pmic_ufcs_poll_pdo(&pdo, session, plan.protection_ma, plan.valid_through_ms, &epoch) == EAGAIN);
		ufcs_pdo_check_write(0x38, plan.request.ma);
		ufcs_pdo_reply(0x38, 0);
		assert(!ace6_adsp_pmic_ufcs_poll_pdo(&pdo, session, plan.protection_ma, plan.valid_through_ms, &epoch));
		clock_us += ACE6_UFCS_CURRENT_STEP_MS * 1000;
	}
	assert(monitor.impedance.next == 1 && monitor.gauge_ms == 1000);
	sample.physical_mos_on = false;
	assert(ace6_ufcs_monitor_plan(&monitor, &curve, &ufcs_pdo_test_caps, &sample,
	    (struct ace6_ufcs_request){ 11000, 1000 }, 10950, 1400, false, false, &plan) == ACE6_UFCS_MONITOR_STOP);
	assert(!plan.request.mv && !plan.protection_ma);
	assert(!ace6_ufcs_monitor_finish_stop(&monitor, true, true, false));
	assert(ace6_ufcs_monitor_finish_stop(&monitor, true, true, true));
	puts("UFCS loaded plan: curve, independent protection and real SET pair cancellation passed");
}

static void
test_ufcs_full_cancels_current(void)
{
	ufcs_pdo_test_open();
	struct ace6_ufcs_session_id session = pmic_ufcs_session;
	struct ace6_ufcs_input_epoch epoch;
	assert(!ace6_adsp_pmic_ufcs_input_epoch(&session, &epoch));
	struct ace6_ufcs_monitor monitor = { 0 };
	struct ace6_ufcs_curve curve;
	struct ace6_ufcs_curve_start start = {
		.ui_soc = 50, .allowed_soc = 90, .shell_decic = 230,
		.highest_cell_mv = 4550, .shell_valid = true,
	};
	struct ace6_ufcs_pdo_transaction pdo = {
		.session = session, .phase = UFCS_PDO_FINISHED, .acknowledged = { 11000, 1000 },
	};
	struct ace6_ufcs_loaded_plan plan;
	for (unsigned i = 0; i < 7; i++) {
		uint64_t now = 1000 + i * ACE6_UFCS_MONITOR_MS;
		clock_us = now * 1000;
		struct ace6_ufcs_monitor_sample sample = {
			.session = session, .sampled_ms = now, .temperature_sampled_ms = now,
			.source = { .mv = 9200, .ma = 1000 },
			.gauge = { .sampled_ms = now, .cell_min_mv = 4540, .cell_max_mv = 4550,
			    .current_ua = 750000, .pack_verified = true },
			.btb = { .started_ms = now, .sampled_ms = now, .valid = true },
			.full_temperature = { .cool_decic = 120 }, .shell_temp_decic = 230,
			.temperature_valid = true, .gauge_safe = true, .connector_safe = true,
			.adsp_mos_off = true, .physical_mos_on = true,
		};
		if (!i) {
			assert(ace6_ufcs_monitor_begin(&monitor, session, session, ACE6_UFCS_VERIFIED, now, &sample.btb));
			assert(ace6_ufcs_curve_begin(&curve, session, &start, now));
		}
		enum ace6_ufcs_monitor_action action = ace6_ufcs_monitor_plan(&monitor, &curve, &ufcs_pdo_test_caps,
		    &sample, pdo.acknowledged, 10950, now, false, false, &plan);
		if (i < 6) {
			assert(action == ACE6_UFCS_MONITOR_ADJUST && monitor.full.low_current == i + 1);
			if (i != 5) continue;
			assert(ace6_adsp_pmic_ufcs_begin_pdo(&pdo, session, &ufcs_pdo_test_caps, plan.request));
			ufcs_pdo_notice(0x70);
			assert(ace6_adsp_pmic_ufcs_poll_pdo(&pdo, session, plan.protection_ma,
			    plan.valid_through_ms, &epoch) == EAGAIN);
			ufcs_pdo_check_write(0x37, 11000);
		} else {
			assert(action == ACE6_UFCS_MONITOR_STOP && monitor.full.votes == ACE6_UFCS_FULL_DISABLE);
			assert(monitor.full.switch_to_ffc && !plan.request.mv && !plan.protection_ma);
			assert(ufcs_pdo_test_poll(&pdo, plan.protection_ma) == EAGAIN && pmic.pending);
			ufcs_pdo_reply(0x37, 0);
			unsigned sent = sent_count;
			assert(ufcs_pdo_test_poll(&pdo, plan.protection_ma) == ECANCELED);
			assert(!pmic.pending && sent_count == sent && !pdo.acknowledged.mv);
			assert(!ace6_ufcs_monitor_finish_stop(&monitor, true, false, true));
			assert(ace6_ufcs_monitor_finish_stop(&monitor, true, true, true));
		}
	}
	puts("UFCS full: taper vote drains voltage ACK, cancels current and waits for pump off");
}

static void
test_ufcs_pdo_failures(void)
{
	enum { WAIT_READY, WAIT_VOLTAGE_ACK, WAIT_CURRENT_ACK };
	enum { TIMEOUT, REJECT, UNPLUG, STOP_PUMP, REPLACE, DERATE, REVOKE };
	for (unsigned stage = WAIT_READY; stage <= WAIT_CURRENT_ACK; ++stage) {
		for (unsigned scenario = TIMEOUT; scenario <= REVOKE; ++scenario) {
			if (stage == WAIT_READY && scenario == REJECT) continue;
			ufcs_pdo_test_open();
			struct ace6_ufcs_pdo_transaction pdo = { 0 };
			assert(ace6_adsp_pmic_ufcs_begin_pdo(&pdo, pmic_ufcs_session, &ufcs_pdo_test_caps, ufcs_pdo_test_initial));
			uint32_t property = 0x37;
			if (stage != WAIT_READY) {
				ufcs_pdo_notice(0x70);
				assert(ufcs_pdo_test_poll(&pdo, 800) == EAGAIN && pmic.pending);
			}
			if (stage == WAIT_CURRENT_ACK) {
				ufcs_pdo_reply(0x37, 0);
				assert(ufcs_pdo_test_poll(&pdo, 800) == EAGAIN && pmic.pending_id == ACE6_PMIC_UFCS_PDO_MA);
				property = 0x38;
			}
			int expected = ECANCELED;
			uint32_t ceiling_ma = 800;
			if (scenario == TIMEOUT) {
				clock_us += stage == WAIT_READY ? UFCS_PDO_READY_TIMEOUT_US : PMIC_SET_TIMEOUT_US;
				expected = ETIMEDOUT;
			} else if (scenario == REJECT) {
				ufcs_pdo_reply(property, 1);
				expected = EPROTO;
			} else if (scenario == UNPLUG || scenario == STOP_PUMP) {
				ufcs_pdo_notice(scenario == STOP_PUMP ? 0x73 : 0x57);
				if (stage != WAIT_READY) {
					assert(ufcs_pdo_test_poll(&pdo, 800) == EAGAIN && pmic.pending);
					ufcs_pdo_reply(property, 0);
				}
				if (scenario == UNPLUG) {
					assert(ufcs_pdo_test_poll(&pdo, 800) == EAGAIN && !pmic.pending);
					assert(!ufcs_test_get(ACE6_USB_IN_STATUS, 0));
				}
			} else if (scenario == REPLACE) {
				ufcs_pdo_test_open();
				assert(!ace6_adsp_pmic_set(ACE6_PMIC_SET_ICL_UA, 0));
				assert(ufcs_pdo_test_poll(&pdo, 800) == ECANCELED && pmic.pending);
				assert(pmic.pending_id == ACE6_PMIC_SET_ICL_UA);
				continue;
			} else if (scenario == REVOKE) {
				pmic.verified_session = (struct ace6_ufcs_session_id){ 0 };
				if (stage != WAIT_READY) ufcs_pdo_reply(property, 0);
			} else if (stage != WAIT_READY) {
				/* A recovered ceiling cannot reauthorize this pair. */
				assert(ufcs_pdo_test_poll(&pdo, 799) == EAGAIN && pmic.pending);
				ufcs_pdo_reply(property, 0);
			} else {
				ceiling_ma = 799;
			}
			assert(ufcs_pdo_test_poll(&pdo, ceiling_ma) == expected);
			assert(ufcs_pdo_test_poll(&pdo, 800) == expected && !pmic.pending);
			assert(pmic.closing == (scenario == TIMEOUT && stage != WAIT_READY));
		}
	}

	/* The voltage took effect, but no TX intent is available for current.
	 * The terminal failure allows the owner to issue EXIT on this session. */
	ufcs_pdo_test_open();
	struct ace6_ufcs_pdo_transaction pdo = { 0 };
	assert(ace6_adsp_pmic_ufcs_begin_pdo(&pdo, pmic_ufcs_session, &ufcs_pdo_test_caps, ufcs_pdo_test_initial));
	ufcs_pdo_notice(0x70);
	assert(ufcs_pdo_test_poll(&pdo, 800) == EAGAIN);
	ufcs_pdo_reply(0x37, 0);
	available = false;
	assert(ufcs_pdo_test_poll(&pdo, 800) == EAGAIN && pdo.phase == UFCS_PDO_SEND_CURRENT);
	clock_us += PMIC_SET_TIMEOUT_US;
	assert(ufcs_pdo_test_poll(&pdo, 800) == ETIMEDOUT && !pmic.closing && !pmic.pending);
	available = true;
	assert(!ace6_adsp_pmic_set_in_session(ACE6_PMIC_UFCS_EXIT, 1, &pdo.session));
	assert(!ace6_adsp_pmic_ufcs_power_ready(&pdo.session));
	ufcs_pdo_check_write(0x3d, 1);
	ufcs_pdo_reply(0x3d, 0);
	assert(!ace6_adsp_pmic_result_in_session(NULL, &pdo.session));
	puts("UFCS PDO: rejection, timeouts, protection revocation, pump stop, unplug and transport replacement passed");
}

static void
test_ufcs_session_results(void)
{
	ufcs_pdo_test_open();
	struct ace6_ufcs_session_id session = pmic_ufcs_session;
	assert(!ace6_adsp_pmic_send_in_session(ACE6_BATT_UFCS_RUNNING, &session));
	ufcs_pdo_notice(0x68);
	ufcs_pdo_notice(0x69);
	struct ace6_ufcs_session_id live;
	assert(!ace6_adsp_pmic_take_ufcs_notices(&live));
	assert(ace6_ufcs_same_session(session, live) && pmic.pending);
	ufcs_pdo_notice(0x73);
	assert(ace6_adsp_pmic_take_ufcs_notices(&live) == ACE6_UFCS_STOP_PUMP);
	assert(ace6_ufcs_same_session(session, live) && pmic.pending);
	make_reply(ACE6_BATT_UFCS_RUNNING, 0, 0, incoming + 16);
	assert(pmic_receive(GLINK_TX_DATA, 1, 0, ACE6_BATT_BYTES, 0));
	struct ace6_pmic_sample sample = { .value = -1 };
	assert(!ace6_adsp_pmic_result_in_session(&sample, &session) && sample.value == 0);

	{
		ufcs_pdo_test_open();
		session = pmic_ufcs_session;
		assert(!ace6_adsp_pmic_send_in_session(ACE6_BATT_UFCS_RUNNING, &session));
		make_reply(ACE6_BATT_UFCS_RUNNING, 1, 0, incoming + 16);
		assert(pmic_receive(GLINK_TX_DATA, 1, 0, ACE6_BATT_BYTES, 0));
		ufcs_pdo_notice(0x7e);
		assert(ace6_adsp_pmic_take_ufcs_notices(&live) == ACE6_UFCS_FIRMWARE_RESET);
		assert(live.attachment == session.attachment + 1 && ace6_ufcs_same_transport(session, live));
		sample.value = -1;
		assert(ace6_adsp_pmic_result_in_session(&sample, &session) == ECANCELED);
		assert(sample.value == -1 && !pmic.pending);
	}

	ufcs_pdo_test_open();
	struct ace6_ufcs_session_id replacement = pmic_ufcs_session;
	assert(!ace6_adsp_pmic_send_in_session(ACE6_BATT_UFCS_RUNNING, &replacement));
	make_reply(ACE6_BATT_UFCS_RUNNING, 0, 0, incoming + 16);
	assert(pmic_receive(GLINK_TX_DATA, 1, 0, ACE6_BATT_BYTES, 0));
	assert(ace6_adsp_pmic_result_in_session(&sample, &session) == ECANCELED && pmic.pending);
	assert(!ace6_adsp_pmic_result_in_session(&sample, &replacement) && sample.value == 0);
	puts("UFCS PMIC: test mode and pump stop preserve the session, reset drains stale replies, replacement reply preserved");
}

static void
test_ufcs_input_confirmation(void)
{
	ufcs_pdo_test_open();
	struct ace6_ufcs_session_id session = pmic_ufcs_session, live;
	struct ace6_pmic_sample sample;
	unsigned query;
	ufcs_pdo_notice(0x54); /* Classification does not invalidate the sink. */
	assert(!ace6_adsp_pmic_ufcs_input(&session, true, &query));
	ufcs_pdo_notice(0x71);
	ufcs_pdo_notice(0x57);
	assert(ace6_adsp_pmic_ufcs_input(&session, true, &query) == EAGAIN && query == ACE6_USB_IN_STATUS);
	assert(ace6_adsp_pmic_set_in_session(ACE6_PMIC_UFCS_START, 1, &session) == EAGAIN && !pmic.pending);
	assert(!ace6_adsp_pmic_send_in_session(query, &session));
	make_reply(query, 0, 0, incoming + 16);
	assert(pmic_receive(GLINK_TX_DATA, 1, 0, ACE6_BATT_BYTES, 0));
	ufcs_pdo_notice(0x57); /* The reply predates a newer indication. */
	assert(!ace6_adsp_pmic_result_in_session(&sample, &session));
	assert(ace6_adsp_pmic_ufcs_input(&session, true, &query) == EAGAIN);
	assert(ufcs_test_get(ACE6_USB_IN_STATUS, -1) == EPROTO);
	assert(ace6_adsp_pmic_ufcs_input(&session, true, &query) == EAGAIN);
	assert(!ufcs_test_get(ACE6_USB_IN_STATUS, 1));
	assert(!ace6_adsp_pmic_ufcs_input(&session, true, &query));
	assert(ace6_adsp_pmic_take_ufcs_notices(&live) == ACE6_UFCS_HANDSHAKE);
	assert(ace6_ufcs_same_session(session, live));

	ufcs_pdo_notice(0x7d);
	assert(!ufcs_test_get(ACE6_USB_IN_STATUS, 1));
	assert(ace6_adsp_pmic_ufcs_input(&session, true, &query) == EAGAIN && query == ACE6_USB_POWER_ROLE);
	assert(!ufcs_test_get(query, ACE6_USB_REVERSE));
	assert(ace6_adsp_pmic_ufcs_input(&session, true, &query) == EPERM);
	ufcs_pdo_notice(0x51);
	ufcs_pdo_notice(0x75);
	assert(!ufcs_test_get(ACE6_USB_IN_STATUS, 0));
	assert(ace6_adsp_pmic_take_ufcs_notices(&live) == ACE6_UFCS_ATTACHMENT_CHANGED);
	assert(live.attachment == session.attachment + 1 && ace6_ufcs_same_transport(session, live));
	assert(ace6_adsp_pmic_ufcs_input(&live, true, &query) == ENXIO);
	assert(!ufcs_test_get(ACE6_USB_IN_STATUS, 0));
	assert(!ufcs_test_get(ACE6_USB_IN_STATUS, 1));
	assert(ace6_adsp_pmic_take_ufcs_notices(&live) == ACE6_UFCS_ATTACHMENT_CHANGED);
	assert(live.attachment == session.attachment + 2);
	puts("UFCS input: duplicate notices, role revocation, superseded and invalid GETs, confirmed detach/reattach passed");
}
