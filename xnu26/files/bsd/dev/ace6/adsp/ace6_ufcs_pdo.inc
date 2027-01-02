/* SPDX-License-Identifier: MIT */
enum { UFCS_PDO_READY_TIMEOUT_US = ACE6_UFCS_POWER_READY_MS * 1000 };

static bool
ufcs_pdo_request_ok(const struct ace6_ufcs_pdo_transaction *pdo, struct ace6_ufcs_session_id session,
    const struct ace6_ufcs_caps *caps, struct ace6_ufcs_request request, bool refreshing)
{
	if (request.mv < ACE6_UFCS_START_MIN_MV || request.mv > ACE6_UFCS_TARGET_MV ||
	    request.ma < ACE6_UFCS_CURRENT_MIN_MA ||
	    ace6_ufcs_source_ceiling_ma(caps, request.mv, request.ma) != request.ma)
		return false;
	if (pdo->phase == UFCS_PDO_IDLE)
		return request.mv == ACE6_UFCS_START_MIN_MV && request.ma == ACE6_UFCS_START_MA;
	if ((!refreshing && pdo->phase != UFCS_PDO_FINISHED) || pdo->cancelled || pdo->result ||
	    !ace6_ufcs_same_session(pdo->session, session))
		return false;
	/* PLQ110 reaches its loaded target at 800 mA first. Current work
	 * then keeps VBUS at the target while it changes the current limit. */
	return (pdo->acknowledged.ma == ACE6_UFCS_START_MA && request.ma == ACE6_UFCS_START_MA) ||
	    (pdo->acknowledged.mv == ACE6_UFCS_TARGET_MV && request.mv == ACE6_UFCS_TARGET_MV);
}

bool
ace6_adsp_pmic_ufcs_begin_pdo(struct ace6_ufcs_pdo_transaction *pdo, struct ace6_ufcs_session_id verified,
    const struct ace6_ufcs_caps *caps, struct ace6_ufcs_request request)
{
	lck_mtx_lock(&glink_rx_lock);
	const uint64_t now = now_us();
	bool refreshing = pdo->phase == UFCS_PDO_WAIT_READY && pdo->refresh_needed;
	bool started = adsp_hw_up && pmic.wanted && pmic.opened && pmic.remote && !pmic.closing &&
	    ace6_ufcs_same_session(verified, pmic_ufcs_session) &&
	    ace6_ufcs_same_session(verified, pmic.verified_session) &&
	    !(pmic.ufcs_notices & (ACE6_UFCS_SESSION_ABORT | ACE6_UFCS_STOP_PUMP)) &&
	    (!refreshing || now < pdo->send_deadline) && ufcs_pdo_request_ok(pdo, verified, caps, request, refreshing);
	if (started) {
		*pdo = (struct ace6_ufcs_pdo_transaction){
			.session = verified, .request = request, .acknowledged = pdo->acknowledged,
			.phase = UFCS_PDO_WAIT_READY,
			.send_deadline = refreshing ? pdo->send_deadline : now + UFCS_PDO_READY_TIMEOUT_US,
		};
	}
	lck_mtx_unlock(&glink_rx_lock);
	return started;
}

/* Caller holds glink_rx_lock. On cancellation drain an in-flight ACK on
 * its original channel, or let the PMIC timeout retire the slot. */
static int
ufcs_pdo_step_locked(struct ace6_ufcs_pdo_transaction *pdo, struct ace6_ufcs_session_id verified,
    uint32_t protection_ma, uint64_t valid_through_ms, const struct ace6_ufcs_input_epoch *epoch)
{
	if (!adsp_hw_up || !pmic.wanted || !pmic.opened || !pmic.remote || pmic.closing ||
	    !ace6_ufcs_same_transport(pdo->session, pmic_ufcs_session))
		return ECANCELED;

	if (!ace6_ufcs_same_session(pdo->session, pmic_ufcs_session) ||
	    !ace6_ufcs_same_session(pdo->session, pmic.verified_session) ||
	    !ace6_ufcs_same_session(pdo->session, verified) ||
	    pdo->request.ma > protection_ma || (pmic.ufcs_notices & (ACE6_UFCS_SESSION_ABORT | ACE6_UFCS_STOP_PUMP)))
		pdo->cancelled = true;

	if (ace6_ufcs_pdo_ack_pending(pdo)) {
		unsigned expected = pdo->phase == UFCS_PDO_WAIT_VOLTAGE_ACK ?
		    ACE6_PMIC_UFCS_PDO_MV : ACE6_PMIC_UFCS_PDO_MA;
		if (!pmic.pending || pmic.pending_id != expected) return ECANCELED;
		int error = pmic_result_locked(NULL, &pdo->session, 0);
		if (error) return error;
		if (pdo->cancelled) return ECANCELED;
		pdo->phase = pdo->phase == UFCS_PDO_WAIT_CURRENT_ACK ?
		    UFCS_PDO_CONFIRM_CURRENT : UFCS_PDO_SEND_CURRENT;
		pdo->send_deadline = now_us() + PMIC_SET_TIMEOUT_US;
	}
	if (pdo->cancelled) return ECANCELED;
	const uint64_t now = now_us();
	if (now >= pdo->send_deadline) return ETIMEDOUT;
	bool voltage = pdo->phase == UFCS_PDO_WAIT_READY;
	struct ace6_ufcs_input_epoch live_epoch = { pmic.input_epoch, pmic.role_epoch };
	bool stale = now / 1000 > valid_through_ms ||
	    (epoch && !ace6_ufcs_same_input_epoch(*epoch, live_epoch));
	if (pdo->phase == UFCS_PDO_SEND_CURRENT && (stale || (pdo->voltage_qualified &&
	    (!epoch || !ace6_ufcs_same_input_epoch(pdo->voltage_epoch, live_epoch))))) return ECANCELED;

	/* The owner must resolve a raw port notice before a further write. */
	int input = pmic_ufcs_input_locked(true, NULL);
	if (input) return input == EAGAIN ? EAGAIN : ECANCELED;
	if (pdo->phase == UFCS_PDO_CONFIRM_CURRENT) return 0;

	if (voltage && (pdo->refresh_needed || stale)) {
		pdo->refresh_needed = true;
		return ESTALE;
	}
	if (pmic.pending || (voltage && !(pmic.ufcs_notices & ACE6_UFCS_POWER_READY))) return EAGAIN;
	enum ace6_pmic_control control = voltage ? ACE6_PMIC_UFCS_PDO_MV : ACE6_PMIC_UFCS_PDO_MA;
	uint8_t wire[ACE6_BATT_BYTES];
	if (!ace6_pmic_encode_control(control, voltage ? pdo->request.mv : pdo->request.ma, wire)) return EINVAL;
	int error = pmic_queue_request(control, wire, sizeof(wire), true);
	if (error) return error;
	if (voltage && epoch) {
		pdo->voltage_epoch = *epoch;
		pdo->voltage_qualified = true;
	}
	pdo->phase = voltage ? UFCS_PDO_WAIT_VOLTAGE_ACK : UFCS_PDO_WAIT_CURRENT_ACK;
	return EAGAIN;
}

/* The owner serializes this transaction with other PMIC work and leaves
 * the verified pair unchanged until success. Every terminal error requests
 * exit, including a lost ACK after a write the firmware may have applied.
 * The owner must verify shutdown before handing power back to the buck path. */
int
ace6_adsp_pmic_ufcs_poll_pdo(struct ace6_ufcs_pdo_transaction *pdo, struct ace6_ufcs_session_id verified,
    uint32_t protection_ma, uint64_t valid_through_ms, const struct ace6_ufcs_input_epoch *epoch)
{
	if (pdo->phase == UFCS_PDO_IDLE) return EINVAL;
	if (pdo->phase == UFCS_PDO_FINISHED) return pdo->result;
	lck_mtx_lock(&glink_rx_lock);
	int error = ufcs_pdo_step_locked(pdo, verified, protection_ma, valid_through_ms, epoch);
	lck_mtx_unlock(&glink_rx_lock);
	if (error != EAGAIN && error != ESTALE) {
		pdo->acknowledged = error ? (struct ace6_ufcs_request){ 0 } : pdo->request;
		pdo->phase = UFCS_PDO_FINISHED;
		pdo->result = error;
	}
	return error;
}
