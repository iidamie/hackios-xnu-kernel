/*
 * PMIC_RTR_ADSP_APPS, using the LPASS GLINK edge shared with audio and SSC.
 * Channel state and reply publication are serialized by glink_rx_lock.
 */
#define PMIC_CHANNEL "PMIC_RTR_ADSP_APPS"
#define PMIC_CID 3u
#define PMIC_INTENT_BYTES ACE6_OEM_REPLY_BYTES
#define PMIC_INITIAL_INTENTS 4u
#define PMIC_MAX_INTENTS 8u
#define PMIC_SET_TIMEOUT_US 2500000u /* OnePlus BC_WAIT_TIME_MS */
enum { PMIC_UFCS_PROVISION_SLOT = ACE6_BATT_QUERY_COUNT, PMIC_UFCS_VERIFY_SLOT };

struct pmic_fragment {
	uint32_t used, total;
	uint8_t data[PMIC_INTENT_BYTES];
};

static struct {
	struct glink_intent_pool intents;
	struct pmic_fragment fragment[PMIC_MAX_INTENTS];
	uint64_t intent_retry_at, set_deadline;
	uint64_t input_epoch, role_epoch, pending_epoch;
	unsigned advertised, pending_id, ufcs_notices;
	uint16_t remote;
	bool wanted, open_sent, opened, closing, close_sent, close_ack, pending;
	bool subscribe_usb, subscribed, usb_notice;
	bool input_known, input_valid, input_present, role_valid, role_reverse;
	enum ace6_battery_reply reply;
	struct ace6_pmic_sample sample;
	struct ace6_ufcs_session_id auth_session, verified_session;
} pmic;
/* Kept outside pmic so a channel reset cannot reuse an old session ID. */
static struct ace6_ufcs_session_id pmic_ufcs_session = { .attachment = 1, .transport = 1 };

static void
pmic_ufcs_invalidate(unsigned event)
{
	pmic_ufcs_session.attachment++;
	pmic.ufcs_notices &= ~ACE6_UFCS_SESSION_READY;
	pmic.ufcs_notices |= event;
}

static void
pmic_ufcs_refresh(unsigned notice)
{
	if (notice & (ACE6_UFCS_REFRESH_INPUT | ACE6_UFCS_FIRMWARE_RESET)) {
		pmic.input_epoch++;
		pmic.input_valid = false;
	}
	if (notice & (ACE6_UFCS_REFRESH_ROLE | ACE6_UFCS_FIRMWARE_RESET)) {
		pmic.role_epoch++;
		pmic.role_valid = false;
	}
}

/* Called when the GET is drained. An indication received even after the
 * wire reply supersedes that sample. Keep the last known presence across
 * unknown reads so a subsequent confirmed transition can retire the session. */
static void
pmic_ufcs_observe_input(void)
{
	if (pmic.pending_id == ACE6_USB_IN_STATUS && pmic.pending_epoch == pmic.input_epoch) {
		pmic.input_valid = pmic.reply == ACE6_BATT_VALUE;
		if (!pmic.input_valid) return;
		bool present = pmic.sample.value != 0;
		if (pmic.input_known && present != pmic.input_present) {
			pmic_ufcs_invalidate(ACE6_UFCS_ATTACHMENT_CHANGED);
			pmic_ufcs_refresh(ACE6_UFCS_REFRESH_ROLE);
		}
		pmic.input_known = true;
		pmic.input_present = present;
	} else if (pmic.pending_id == ACE6_USB_POWER_ROLE && pmic.pending_epoch == pmic.role_epoch) {
		pmic.role_valid = pmic.reply == ACE6_BATT_VALUE;
		pmic.role_reverse = pmic.sample.value == ACE6_USB_REVERSE;
	}
}

static int
pmic_ufcs_input_locked(bool sink, unsigned *query)
{
	if (!pmic.input_valid) {
		if (query) *query = ACE6_USB_IN_STATUS;
		return EAGAIN;
	}
	if (!sink) return 0;
	if (!pmic.input_present) return ENXIO;
	if (!pmic.role_valid) {
		if (query) *query = ACE6_USB_POWER_ROLE;
		return EAGAIN;
	}
	return pmic.role_reverse ? EPERM : 0;
}

static int
pmic_ufcs_session_input_locked(const struct ace6_ufcs_session_id *session, bool sink, unsigned *query)
{
	if (!adsp_hw_up || !pmic.wanted || !pmic.opened || !pmic.remote || pmic.closing) return ENOTCONN;
	return ace6_ufcs_same_session(*session, pmic_ufcs_session) ? pmic_ufcs_input_locked(sink, query) : ECANCELED;
}

int
ace6_adsp_pmic_ufcs_input(const struct ace6_ufcs_session_id *session, bool sink, unsigned *query)
{
	lck_mtx_lock(&glink_rx_lock);
	int error = pmic_ufcs_session_input_locked(session, sink, query);
	lck_mtx_unlock(&glink_rx_lock);
	return error;
}

int
ace6_adsp_pmic_ufcs_input_epoch(const struct ace6_ufcs_session_id *session, struct ace6_ufcs_input_epoch *epoch)
{
	lck_mtx_lock(&glink_rx_lock);
	int error = pmic_ufcs_session_input_locked(session, true, NULL);
	if (!error) *epoch = (struct ace6_ufcs_input_epoch){ pmic.input_epoch, pmic.role_epoch };
	lck_mtx_unlock(&glink_rx_lock);
	return error;
}

static bool
pmic_ufcs_auth_slot(unsigned id)
{
	return id == PMIC_UFCS_PROVISION_SLOT || id == PMIC_UFCS_VERIFY_SLOT;
}

static bool
pmic_advertise_intent(void)
{
	uint32_t frame[] = { GLINK_INTENT | (PMIC_CID << 16), 1u, PMIC_INTENT_BYTES, pmic.advertised + 1 };
	if (!glink_q_write(glink_our_q, glink_our_q_size, &glink_tx_write_pos, frame, sizeof(frame))) return false;
	pmic.advertised++;
	return true;
}

static bool
pmic_intent_request(uint32_t size)
{
	bool grant = pmic.wanted && !pmic.closing && size && size <= PMIC_INTENT_BYTES &&
	    pmic.advertised < PMIC_MAX_INTENTS && pmic_advertise_intent();
	return glink_send_cmd2(GLINK_RX_INTENT_REQ_ACK, PMIC_CID, grant);
}

static void
pmic_reset_channel(void)
{
	pmic_ufcs_session.transport++;
	while (pmic.intents.head)
		glink_complete_their_intent(&pmic.intents, pmic.intents.head->id, false);
	bool wanted = pmic.wanted;
	bool subscribe_usb = pmic.subscribe_usb;
	memset(&pmic, 0, sizeof(pmic));
	pmic.wanted = wanted;
	pmic.subscribe_usb = subscribe_usb;
}

static void
pmic_begin_close(void)
{
	pmic.closing = true;
	pmic.pending = false;
	if (adsp_hw_up && pmic.open_sent && !pmic.close_sent)
		pmic.close_sent = glink_send_cmd2(GLINK_CLOSE, PMIC_CID, 0);
}

static void
pmic_finish_close(void)
{
	if (pmic.closing && !pmic.remote && (!pmic.open_sent || pmic.close_ack)) pmic_reset_channel();
}

static bool
pmic_receive(uint16_t command, uint32_t id, uint32_t position, uint32_t chunk, uint32_t left)
{
	if (!id || id > pmic.advertised) return true;
	struct pmic_fragment *frame = &pmic.fragment[id - 1];
	uint32_t used = frame->used, total = frame->total;
	if (command == GLINK_TX_DATA) {
		used = 0;
		total = chunk <= sizeof(frame->data) && left <= sizeof(frame->data) - chunk ? chunk + left : 0;
	}
	if (total && used <= total && chunk <= total - used && left == total - used - chunk) {
		uint32_t offset = (position + 16) % glink_their_q_size;
		uint32_t contiguous = glink_their_q_size - offset;
		if (contiguous > chunk) contiguous = chunk;
		if (!smem_peek(glink_their_q + offset, frame->data + used, contiguous) ||
		    (contiguous < chunk && !smem_peek(glink_their_q, frame->data + used + contiguous,
		    chunk - contiguous))) {
			total = 0;
		}
		used += chunk;
	} else {
		total = 0;
	}
	if (!left) {
		/* On retry the same bytes are written again at the uncommitted offset. */
		if (!glink_send_cmd2(GLINK_DONE_REUSE, PMIC_CID, id)) return false;
		if (pmic.subscribe_usb && !pmic.closing) {
			unsigned notice = ace6_ufcs_notice(frame->data, total);
			pmic_ufcs_refresh(notice);
			if (notice & (ACE6_UFCS_REFRESH_ROLE | ACE6_UFCS_FIRMWARE_RESET)) pmic.usb_notice = true;
			if (notice & ACE6_UFCS_STOP_PUMP) say("UFCS firmware requested pump stop 0x73\n");
			if (notice & ACE6_UFCS_FIRMWARE_RESET) {
				pmic_ufcs_invalidate(ACE6_UFCS_FIRMWARE_RESET);
				say("UFCS session invalidated by firmware reset 0x7e\n");
			}
			pmic.ufcs_notices |= notice & (ACE6_UFCS_SESSION_READY | ACE6_UFCS_STOP_PUMP);
		}
		if (pmic.subscribe_usb && !pmic.closing && ace6_pmic_usb_notice(frame->data, total)) {
			pmic.usb_notice = true;
		} else if (pmic.pending && pmic.reply == ACE6_BATT_UNMATCHED) {
			if (pmic.pending_id == PMIC_UFCS_PROVISION_SLOT && !pmic.set_deadline) {
				pmic.reply = ace6_ufcs_decode_provision(frame->data, total);
				if (pmic.reply != ACE6_BATT_UNMATCHED)
					say("UFCS provisioning reply declared bytes=%u %s\n",
					    ace6_battery_word(frame->data + ACE6_UFCS_BUFFER_REPLY_BYTES - 8),
					    pmic.reply == ACE6_BATT_VALUE ? "accepted" : "rejected");
			} else if (pmic.pending_id == PMIC_UFCS_VERIFY_SLOT && !pmic.set_deadline) {
				/* Identify and drain this reply even if the attachment has
				 * changed. Only the owner may consume a live verdict. */
				enum ace6_ufcs_verdict verdict = ace6_ufcs_decode_verdict(pmic.auth_session,
				    pmic.auth_session, frame->data, total);
				if (verdict != ACE6_UFCS_NO_VERDICT) {
					pmic.sample = (struct ace6_pmic_sample){ .value = verdict };
					pmic.reply = verdict == ACE6_UFCS_INVALID_VERDICT ? ACE6_BATT_REJECTED : ACE6_BATT_VALUE;
					if (pmic.reply == ACE6_BATT_REJECTED)
						say("UFCS invalid verdict declared bytes=%u\n",
						    ace6_battery_word(frame->data + ACE6_UFCS_BUFFER_REPLY_BYTES - 8));
				}
			} else if (!pmic.set_deadline) {
				pmic.reply = ace6_battery_ufcs_buffer(pmic.pending_id) ?
				    ace6_ufcs_decode_buffer(pmic.pending_id, frame->data, total, &pmic.sample) :
				    ace6_battery_decode(pmic.pending_id, frame->data, total, &pmic.sample);
			} else if (now_us() < pmic.set_deadline) {
				pmic.reply = ace6_pmic_decode_control(pmic.pending_id, frame->data, total);
				/* End the pair's ready window at the wire ACK. Later
				 * notices in the RX queue belong to the next pair. */
				if (pmic.reply == ACE6_BATT_VALUE && pmic.pending_id == ACE6_PMIC_UFCS_PDO_MA)
					pmic.ufcs_notices &= ~ACE6_UFCS_POWER_READY;
			}
		}
		total = 0;
	}
	frame->used = used;
	frame->total = total;
	return true;
}

bool
ace6_adsp_pmic_start(bool subscribe_usb)
{
	lck_mtx_lock(&glink_rx_lock);
	pmic.wanted = adsp_hw_up;
	pmic.subscribe_usb = subscribe_usb;
	bool started = pmic.wanted;
	lck_mtx_unlock(&glink_rx_lock);
	return started;
}

void
ace6_adsp_pmic_stop(void)
{
	lck_mtx_lock(&glink_rx_lock);
	pmic.wanted = false;
	pmic_begin_close();
	lck_mtx_unlock(&glink_rx_lock);
}

void
ace6_adsp_pmic_reconnect(void)
{
	lck_mtx_lock(&glink_rx_lock);
	pmic_begin_close();
	pmic_finish_close();
	lck_mtx_unlock(&glink_rx_lock);
}

bool
ace6_adsp_pmic_take_usb_notice(bool *connected)
{
	lck_mtx_lock(&glink_rx_lock);
	bool notice = pmic.usb_notice;
	pmic.usb_notice = false;
	if (connected != NULL) {
		*connected = adsp_hw_up && pmic.wanted && pmic.opened && pmic.remote && !pmic.closing;
	}
	lck_mtx_unlock(&glink_rx_lock);
	return notice;
}

static bool
pmic_send_payload(const uint8_t *data, unsigned bytes)
{
	struct {
		uint32_t header[4];
		uint8_t data[ACE6_UFCS_VERIFY_REQ_BYTES];
	} frame = { .header = { GLINK_TX_DATA | (PMIC_CID << 16), 0, bytes, 0 } };
	if (bytes > sizeof(frame.data)) return false;
	if (!glink_try_take_their_intent(&pmic.intents, bytes, &frame.header[1])) return false;
	memcpy(frame.data, data, bytes);
	bool queued = glink_q_write(glink_our_q, glink_our_q_size, &glink_tx_write_pos, &frame,
	    sizeof(frame.header) + bytes);
	if (bytes == ACE6_UFCS_VERIFY_REQ_BYTES) ace6_ufcs_clear(frame.data, sizeof(frame.data));
	if (queued) return true;
	glink_complete_their_intent(&pmic.intents, frame.header[1], true);
	return false;
}

unsigned
ace6_adsp_pmic_take_ufcs_notices(struct ace6_ufcs_session_id *session)
{
	lck_mtx_lock(&glink_rx_lock);
	/* Power readiness is cleared by a PDO transaction or session
	 * invalidation, independently of delivery of the other notices. */
	unsigned notices = pmic.ufcs_notices & ~ACE6_UFCS_POWER_READY;
	pmic.ufcs_notices &= ACE6_UFCS_POWER_READY;
	if (session != NULL) {
		bool live = adsp_hw_up && pmic.wanted && pmic.opened && pmic.remote && !pmic.closing;
		*session = live ? pmic_ufcs_session : (struct ace6_ufcs_session_id){ 0 };
	}
	lck_mtx_unlock(&glink_rx_lock);
	return notices;
}

bool
ace6_adsp_pmic_ufcs_power_ready(const struct ace6_ufcs_session_id *session)
{
	lck_mtx_lock(&glink_rx_lock);
	bool ready = adsp_hw_up && pmic.wanted && pmic.opened && pmic.remote && !pmic.closing &&
	    ace6_ufcs_same_session(*session, pmic_ufcs_session) &&
	    (pmic.ufcs_notices & ACE6_UFCS_POWER_READY);
	lck_mtx_unlock(&glink_rx_lock);
	return ready;
}

/* Caller holds glink_rx_lock and has qualified the live channel and slot. */
static int
pmic_queue_request(unsigned id, const uint8_t *data, unsigned bytes, bool set)
{
	while (pmic.advertised < PMIC_INITIAL_INTENTS && pmic_advertise_intent()) {}
	if (pmic.advertised && pmic.subscribe_usb && !pmic.subscribed) {
		uint8_t subscription[ACE6_PMIC_SUBSCRIBE_BYTES];
		ace6_pmic_encode_subscribe(subscription);
		pmic.subscribed = pmic_send_payload(subscription, sizeof(subscription));
	}
	if (pmic.advertised && pmic_send_payload(data, bytes)) {
		pmic.pending = true;
		pmic.pending_id = id;
		pmic.pending_epoch = id == ACE6_USB_POWER_ROLE ? pmic.role_epoch : pmic.input_epoch;
		if (!set && pmic_ufcs_auth_slot(id)) pmic.auth_session = pmic_ufcs_session;
		if ((!set && pmic_ufcs_auth_slot(id)) ||
		    (set && (id == ACE6_PMIC_UFCS_START || id == ACE6_PMIC_UFCS_EXIT)))
			pmic.verified_session = (struct ace6_ufcs_session_id){ 0 };
		pmic.set_deadline = set ? now_us() + PMIC_SET_TIMEOUT_US : 0;
		pmic.reply = ACE6_BATT_UNMATCHED;
		if (set && id == ACE6_PMIC_UFCS_START) pmic.ufcs_notices &= ~ACE6_UFCS_SESSION_READY;
		if (set && id == ACE6_PMIC_UFCS_EXIT) pmic.ufcs_notices &= ~ACE6_UFCS_POWER_READY;
		return 0;
	}
	uint64_t now = now_us();
	if (pmic.advertised && now >= pmic.intent_retry_at &&
	    glink_send_cmd2(GLINK_RX_INTENT_REQ, PMIC_CID,
	    pmic.subscribe_usb && !pmic.subscribed ? ACE6_PMIC_SUBSCRIBE_BYTES : bytes))
		pmic.intent_retry_at = now + 1000000;
	return EAGAIN;
}

static int
pmic_send_request(unsigned id, const uint8_t *data, unsigned bytes, bool set,
    const struct ace6_ufcs_session_id *session)
{
	int error = EAGAIN;
	lck_mtx_lock(&glink_rx_lock);
	if (!adsp_hw_up || !pmic.wanted) {
		error = ENXIO;
	} else if (pmic.closing) {
		pmic_begin_close();
	} else if (!pmic.open_sent) {
		pmic.open_sent = glink_send_open(PMIC_CID, PMIC_CHANNEL);
	} else if (pmic.opened && pmic.remote && !pmic.pending) {
		/* An attachment event can arrive after the worker checked the notices. */
		unsigned cancelled_by = 0;
		if ((set && id == ACE6_PMIC_UFCS_START) || (!set && pmic_ufcs_auth_slot(id)))
			cancelled_by = ACE6_UFCS_SESSION_ABORT;
		bool ufcs_suspend = session && set && id == ACE6_PMIC_SET_ICL_UA;
		bool ufcs_source = session && !set && (id == ACE6_UFCS_SOURCE_LOW || id == ACE6_UFCS_SOURCE_HIGH);
		bool ufcs_period = set && id == ACE6_PMIC_UFCS_SM_PERIOD;
		bool ufcs_fast = ufcs_period && ace6_battery_word(data + 20) == ACE6_UFCS_SM_FAST_MS;
		if (ufcs_suspend || ufcs_source || ufcs_fast)
			cancelled_by = ACE6_UFCS_SESSION_ABORT | ACE6_UFCS_STOP_PUMP;
		/* A read with no live snapshot can open the channel. Once
		 * ready, wait for the caller to supply its new session ID. */
		if (!set && session && !session->transport) {
			lck_mtx_unlock(&glink_rx_lock);
			return EAGAIN;
		}
		if ((session && !ace6_ufcs_same_session(*session, pmic_ufcs_session)) ||
		    ((ufcs_suspend || ufcs_fast) && !ace6_ufcs_same_session(*session, pmic.verified_session)) ||
		    (pmic.ufcs_notices & cancelled_by)) {
			lck_mtx_unlock(&glink_rx_lock);
			return ECANCELED;
		}
		/* A refresh can race the worker after it checked the current sink. */
		error = session && cancelled_by ? pmic_ufcs_input_locked(true, NULL) : 0;
		if (!error && ((session && set && id == ACE6_PMIC_UFCS_EXIT) || (ufcs_period && !ufcs_fast)))
			error = pmic_ufcs_input_locked(false, NULL);
		if (!error && session && !set && id == ACE6_USB_VOLTAGE)
			error = pmic_ufcs_input_locked(false, NULL);
		if (!error) error = pmic_queue_request(id, data, bytes, set);
	}
	lck_mtx_unlock(&glink_rx_lock);
	return error;
}

int
ace6_adsp_pmic_send_in_session(unsigned query, const struct ace6_ufcs_session_id *session)
{
	uint8_t data[ACE6_BATT_BYTES];
	if (ace6_battery_ufcs_buffer(query)) {
		ace6_ufcs_encode_buffer(query, data);
		return pmic_send_request(query, data, ACE6_UFCS_BUFFER_REQ_BYTES, false, session);
	}
	if (!ace6_battery_encode(query, data, sizeof(data))) return EINVAL;
	return pmic_send_request(query, data, ace6_battery_request_bytes(query), false, session);
}

int
ace6_adsp_pmic_send(unsigned query)
{
	return ace6_adsp_pmic_send_in_session(query, NULL);
}

int
ace6_adsp_pmic_ufcs_auth_send(const struct ace6_ufcs_provider_reply *provider, bool provision,
    const struct ace6_ufcs_session_id *session)
{
	if (!session || !session->transport) return ENOTCONN;
	uint8_t data[ACE6_UFCS_VERIFY_REQ_BYTES];
	ace6_ufcs_encode_verify(provider, data);
	unsigned slot = provision ? PMIC_UFCS_PROVISION_SLOT : PMIC_UFCS_VERIFY_SLOT;
	int error = pmic_send_request(slot, data, sizeof(data), false, session);
	ace6_ufcs_clear(data, sizeof(data));
	return error;
}

int
ace6_adsp_pmic_set_in_session(enum ace6_pmic_control control, uint32_t value,
    const struct ace6_ufcs_session_id *session)
{
	/* Only the serialized UFCS transaction may submit the PDO pair. */
	if (control == ACE6_PMIC_UFCS_PDO_MV || control == ACE6_PMIC_UFCS_PDO_MA) return EOPNOTSUPP;
	if (session && control == ACE6_PMIC_SET_ICL_UA && value != 0) return EINVAL;
	if (!session && control == ACE6_PMIC_UFCS_SM_PERIOD) return EINVAL;
	uint8_t data[ACE6_BATT_BYTES];
	if (!ace6_pmic_encode_control(control, value, data)) return EINVAL;
	return pmic_send_request(control, data, sizeof(data), true, session);
}

int
ace6_adsp_pmic_set(enum ace6_pmic_control control, uint32_t value)
{
	return ace6_adsp_pmic_set_in_session(control, value, NULL);
}

/* Drain a reply from this transport after an attachment change, without
 * returning the old result. A replacement transport owns its own slot. */
static int
pmic_result_locked(struct ace6_pmic_sample *sample, const struct ace6_ufcs_session_id *session, unsigned auth_slot)
{
	if (session && !ace6_ufcs_same_transport(*session, pmic_ufcs_session)) return ECANCELED;
	if (!adsp_hw_up || !pmic.pending) return ENOTCONN;
	if ((!sample) != (pmic.set_deadline != 0 || auth_slot == PMIC_UFCS_PROVISION_SLOT)) return EINVAL;
	if (auth_slot) {
		if (pmic.set_deadline || pmic.pending_id != auth_slot) return EINVAL;
		if (!session || !ace6_ufcs_same_session(*session, pmic.auth_session)) return ECANCELED;
	} else if (!pmic.set_deadline && pmic_ufcs_auth_slot(pmic.pending_id)) {
		return EINVAL;
	}
	if (pmic.reply != ACE6_BATT_UNMATCHED) {
		int error = pmic.reply == ACE6_BATT_VALUE ? 0 : EPROTO;
		if (session && !ace6_ufcs_same_session(*session, pmic_ufcs_session)) error = ECANCELED;
		if (!pmic.set_deadline && error != ECANCELED) pmic_ufcs_observe_input();
		if (!error && sample) *sample = pmic.sample;
		pmic.pending = false;
		return error;
	} else if (pmic.set_deadline && now_us() >= pmic.set_deadline) {
		/* The protocol has no transaction ID. Close before reusing the
		 * channel so a late response cannot complete the next write. */
		pmic_begin_close();
		return ETIMEDOUT;
	}
	return EAGAIN;
}

#include "ace6_ufcs_pdo.inc"

int
ace6_adsp_pmic_result_in_session(struct ace6_pmic_sample *sample, const struct ace6_ufcs_session_id *session)
{
	lck_mtx_lock(&glink_rx_lock);
	int error = pmic_result_locked(sample, session, 0);
	lck_mtx_unlock(&glink_rx_lock);
	return error;
}

int
ace6_adsp_pmic_ufcs_auth_result(enum ace6_ufcs_verdict *verdict, const struct ace6_ufcs_session_id *session)
{
	struct ace6_pmic_sample sample;
	unsigned slot = verdict ? PMIC_UFCS_VERIFY_SLOT : PMIC_UFCS_PROVISION_SLOT;
	lck_mtx_lock(&glink_rx_lock);
	int error = pmic_result_locked(verdict ? &sample : NULL, session, slot);
	if (verdict) {
		*verdict = error ? ACE6_UFCS_NO_VERDICT : sample.value;
		if (*verdict == ACE6_UFCS_VERIFIED) pmic.verified_session = *session;
	}
	lck_mtx_unlock(&glink_rx_lock);
	return error;
}

int
ace6_adsp_pmic_result(struct ace6_pmic_sample *sample)
{
	return ace6_adsp_pmic_result_in_session(sample, NULL);
}
