/* SPDX-License-Identifier: MIT */
enum { UFCS_PDO_READY_TIMEOUT_US = ACE6_UFCS_POWER_READY_MS * 1000 };

static bool
ufcs_pdo_begin(struct ace6_ufcs_pdo_transaction *pdo, struct ace6_ufcs_session_id verified,
    enum ace6_ufcs_verdict verdict, const struct ace6_ufcs_caps *caps, struct ace6_ufcs_request request)
{
	if (pdo->phase != UFCS_PDO_IDLE || verdict != ACE6_UFCS_VERIFIED ||
	    !verified.attachment || !verified.transport || !request.ma ||
	    ace6_ufcs_source_ceiling_ma(caps, request.mv, request.ma) != request.ma)
		return false;
	*pdo = (struct ace6_ufcs_pdo_transaction){
		.session = verified, .request = request, .phase = UFCS_PDO_WAIT_READY,
		.send_deadline = now_us() + UFCS_PDO_READY_TIMEOUT_US,
	};
	return true;
}

bool
ace6_adsp_pmic_ufcs_start_pdo(struct ace6_ufcs_pdo_transaction *pdo, struct ace6_ufcs_session_id verified,
    const struct ace6_ufcs_caps *caps, uint32_t mv)
{
	struct ace6_ufcs_request request;
	if (mv < ACE6_UFCS_START_MIN_MV || mv > ACE6_UFCS_TARGET_MV ||
	    !ace6_ufcs_start_request(caps, mv, ACE6_UFCS_START_MA, &request))
		return false;
	lck_mtx_lock(&glink_rx_lock);
	bool verified_now = ace6_ufcs_same_session(verified, pmic_ufcs_session) &&
	    ace6_ufcs_same_session(verified, pmic.verified_session);
	bool followup = pdo->phase == UFCS_PDO_FINISHED && !pdo->result &&
	    ace6_ufcs_same_session(pdo->session, verified);
	if (verified_now && followup)
		pdo->phase = UFCS_PDO_IDLE;
	bool started = verified_now && (followup || mv == ACE6_UFCS_START_MIN_MV) &&
	    ufcs_pdo_begin(pdo, verified, ACE6_UFCS_VERIFIED, caps, request);
	lck_mtx_unlock(&glink_rx_lock);
	return started;
}

/* Caller holds glink_rx_lock. On cancellation drain an in-flight ACK on
 * its original channel, or let the PMIC timeout retire the slot. */
static int
ufcs_pdo_step_locked(struct ace6_ufcs_pdo_transaction *pdo, struct ace6_ufcs_session_id verified,
    enum ace6_ufcs_verdict verdict, uint32_t protection_ma)
{
	if (!adsp_hw_up || !pmic.wanted || !pmic.opened || !pmic.remote || pmic.closing ||
	    !ace6_ufcs_same_transport(pdo->session, pmic_ufcs_session))
		return ECANCELED;

	if (!ace6_ufcs_same_session(pdo->session, pmic_ufcs_session) ||
	    !ace6_ufcs_same_session(pdo->session, pmic.verified_session) ||
	    !ace6_ufcs_same_session(pdo->session, verified) || verdict != ACE6_UFCS_VERIFIED ||
	    pdo->request.ma > protection_ma || (pmic.ufcs_notices & (ACE6_UFCS_SESSION_ABORT | ACE6_UFCS_STOP_PUMP)))
		pdo->cancelled = true;

	if (ace6_ufcs_pdo_ack_pending(pdo)) {
		unsigned expected = pdo->phase == UFCS_PDO_WAIT_VOLTAGE_ACK ?
		    ACE6_PMIC_UFCS_PDO_MV : ACE6_PMIC_UFCS_PDO_MA;
		if (!pmic.pending || pmic.pending_id != expected) return ECANCELED;
		int error = pmic_result_locked(NULL, &pdo->session, 0);
		if (error) return error;
		if (pdo->cancelled) return ECANCELED;
		if (pdo->phase == UFCS_PDO_WAIT_CURRENT_ACK) {
			/* Stock clears readiness after the pair. Do not treat a
			 * repeated level notification during the pair as new credit. */
			pmic.ufcs_notices &= ~ACE6_UFCS_POWER_READY;
			pdo->phase = UFCS_PDO_CONFIRM_CURRENT;
		} else pdo->phase = UFCS_PDO_SEND_CURRENT;
		pdo->send_deadline = now_us() + PMIC_SET_TIMEOUT_US;
	}
	if (pdo->cancelled) return ECANCELED;
	if (now_us() >= pdo->send_deadline) return ETIMEDOUT;
	/* The owner must resolve a raw port notice before a further write. */
	int input = pmic_ufcs_input_locked(true, NULL);
	if (input) return input == EAGAIN ? EAGAIN : ECANCELED;
	if (pdo->phase == UFCS_PDO_CONFIRM_CURRENT) return 0;

	bool voltage = pdo->phase == UFCS_PDO_WAIT_READY;
	if (pmic.pending || (voltage && !(pmic.ufcs_notices & ACE6_UFCS_POWER_READY))) return EAGAIN;
	enum ace6_pmic_control control = voltage ? ACE6_PMIC_UFCS_PDO_MV : ACE6_PMIC_UFCS_PDO_MA;
	uint8_t wire[ACE6_BATT_BYTES];
	if (!ace6_pmic_encode_control(control, voltage ? pdo->request.mv : pdo->request.ma, wire)) return EINVAL;
	int error = pmic_queue_request(control, wire, sizeof(wire), true);
	if (error) return error;
	pdo->phase = voltage ? UFCS_PDO_WAIT_VOLTAGE_ACK : UFCS_PDO_WAIT_CURRENT_ACK;
	return EAGAIN;
}

/* The owner serializes this transaction with other PMIC work and leaves
 * the verified pair unchanged until success. Every terminal error requests
 * exit, including a lost ACK after a write the firmware may have applied.
 * The owner must verify shutdown before handing power back to the buck path. */
static int
ufcs_pdo_poll(struct ace6_ufcs_pdo_transaction *pdo, struct ace6_ufcs_session_id verified,
    enum ace6_ufcs_verdict verdict, uint32_t protection_ma)
{
	if (pdo->phase == UFCS_PDO_IDLE) return EINVAL;
	if (pdo->phase == UFCS_PDO_FINISHED) return pdo->result;
	lck_mtx_lock(&glink_rx_lock);
	int error = ufcs_pdo_step_locked(pdo, verified, verdict, protection_ma);
	lck_mtx_unlock(&glink_rx_lock);
	if (error != EAGAIN) {
		pdo->phase = UFCS_PDO_FINISHED;
		pdo->result = error;
	}
	return error;
}

int
ace6_adsp_pmic_ufcs_poll_pdo(struct ace6_ufcs_pdo_transaction *pdo, struct ace6_ufcs_session_id verified,
    uint32_t protection_ma)
{
	return ufcs_pdo_poll(pdo, verified, ACE6_UFCS_VERIFIED, protection_ma);
}
