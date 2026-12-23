/* GPR over adsp_apps. The GLINK translation unit owns channel and intent state. */

static LCK_MTX_DECLARE(aadsp_gpr_lock, &aadsp_lck_grp);
static LCK_MTX_DECLARE(aadsp_tx_lock, &aadsp_lck_grp);

/* Protected by glink_rx_lock, which also covers dispatch. */
static struct gpr_event_route {
	uint32_t port;
	ace6_gpr_event_fn handler;
} gpr_events[2];
static ace6_gpr_reply_fn waited_completes;
static uint32_t waited_token, waited_request, waited_opcode, waited_words[32], waited_word_count;
static uint32_t waited_response_src, waited_response_dst;
static bool waited_done;

static void handle_incoming_gpr(const uint8_t *data, uint32_t len)
{
	if (len < 24) {
		return;
	}
	uint32_t hdr = 0, domains = 0;
	memcpy(&hdr, data, 4);
	memcpy(&domains, data + 4, 4);
	if ((hdr & 0xffu) != 0x60u || (hdr >> 8) != len || (domains & 0xffffu) != 0x0203u) {
		return;
	}
	uint32_t src_port, dst_port, token, opcode;
	memcpy(&src_port, data + 8, 4);
	memcpy(&dst_port, data + 12, 4);
	memcpy(&token, data + 16, 4);
	memcpy(&opcode, data + 20, 4);
	const uint8_t *payload = data + 24;
	uint32_t plen = len - 24;

	lck_mtx_lock(&aadsp_gpr_lock);
	if (waited_token != 0 && !waited_done && token == waited_token && src_port == waited_response_src &&
	    dst_port == waited_response_dst) {
		uint32_t count = MIN(plen / 4u, (uint32_t)(sizeof(waited_words) / sizeof(waited_words[0])));
		memcpy(waited_words, payload, count * sizeof(waited_words[0]));
		if (waited_completes && !waited_completes(waited_request, opcode, waited_words, count)) {
			lck_mtx_unlock(&aadsp_gpr_lock);
			return;
		}
		waited_opcode = opcode;
		waited_word_count = count;
		waited_done = true;
		lck_mtx_unlock(&aadsp_gpr_lock);
		return;
	}
	ace6_gpr_event_fn fn = NULL;
	for (unsigned i = 0; i < sizeof(gpr_events) / sizeof(gpr_events[0]); i++) {
		if (gpr_events[i].handler && gpr_events[i].port == dst_port) {
			fn = gpr_events[i].handler;
			break;
		}
	}
	if (waited_token != 0 && fn == NULL) {
		say("unmatched GPR src %#x dst %#x token %u opcode %#x bytes %u; waiting src %#x dst %#x token %u\n",
		    src_port, dst_port, token, opcode, len, waited_response_src, waited_response_dst, waited_token);
	}
	lck_mtx_unlock(&aadsp_gpr_lock);
	if (fn != NULL) {
		(void)fn(src_port, dst_port, opcode, token, payload, plen);
	}
}

bool
ace6_adsp_gpr_send(const void *pkt, uint32_t len, uint32_t wait_ms,
    uint32_t *rsp_opcode, uint32_t *rsp_words, uint32_t max_words,
    ace6_gpr_reply_fn completes, ace6_gpr_reply_fn succeeded)
{
	if ((wait_ms && !succeeded) || pkt == NULL || len < 24 || len > 544 || !adsp_hw_up ||
	    glink_our_q == 0 || glink_gpr_our_cid == 0 || glink_gpr_their_cid == 0) {
		return false;
	}
	lck_mtx_lock(&aadsp_tx_lock);
	const uint8_t *bytes = (const uint8_t *)pkt;
	uint32_t token = 0, request_opcode = 0, request_src = 0, request_dst = 0;
	memcpy(&request_src, bytes + 8, 4);
	memcpy(&request_dst, bytes + 12, 4);
	memcpy(&token, bytes + 16, 4);
	memcpy(&request_opcode, bytes + 20, 4);
	bool sent = false;

	lck_mtx_lock(&aadsp_gpr_lock);
	if (wait_ms > 0) {
		waited_token = token;
		waited_request = request_opcode;
		waited_completes = completes;
		waited_done = false;
		waited_opcode = 0;
		waited_word_count = 0;
		waited_response_src = request_dst;
		waited_response_dst = request_src;
	}
	lck_mtx_unlock(&aadsp_gpr_lock);

	ipcc_ring(IPCC_CLIENT_LPASS, IPCC_SIGNAL_GLINK);

	if (adsp_hw_up && glink_our_q != 0 && glink_gpr_our_cid != 0) {
		uint8_t tx[560];
		uint32_t iid = 0;
		if (16u + len <= sizeof(tx) &&
		    glink_take_their_intent(&glink_gpr_intents, glink_gpr_our_cid, len, &iid)) {
			uint32_t w0 = GLINK_TX_DATA | ((uint32_t)glink_gpr_our_cid << 16);
			uint32_t left = 0;
			memcpy(tx + 0, &w0, 4);
			memcpy(tx + 4, &iid, 4);
			memcpy(tx + 8, &len, 4);
			memcpy(tx + 12, &left, 4);
			memcpy(tx + 16, bytes, len);
			sent = glink_q_write(glink_our_q, glink_our_q_size, &glink_tx_write_pos, tx, 16u + len);
			if (!sent) {
				glink_complete_their_intent(&glink_gpr_intents, iid, true);
				say("GPR queue full request %#x token %u intent %u bytes %u\n", request_opcode, token, iid, len);
			}
		} else {
			say("GPR intent unavailable request %#x token %u bytes %u\n", request_opcode, token, len);
		}
	}
	if (!sent) {
		lck_mtx_lock(&aadsp_gpr_lock);
		waited_token = 0;
		lck_mtx_unlock(&aadsp_gpr_lock);
		lck_mtx_unlock(&aadsp_tx_lock);
		return false;
	}
	if (wait_ms == 0) {
		lck_mtx_unlock(&aadsp_tx_lock);
		return true;
	}

	uint64_t t0 = now_us();
	bool ok = false;
	while (adsp_hw_up && glink_gpr_their_cid && now_us() - t0 < (uint64_t)wait_ms * 1000ULL) {
		if (adsp_hw_up) {
			glink_poll_rx();
		}
		lck_mtx_lock(&aadsp_gpr_lock);
		if (waited_done) {
			if (rsp_opcode != NULL) {
				*rsp_opcode = waited_opcode;
			}
			if (rsp_words != NULL && max_words > 0) {
				memcpy(rsp_words, waited_words, MIN(waited_word_count, max_words) * 4u);
			}
			waited_token = 0;
			ok = succeeded(request_opcode, waited_opcode, waited_words, waited_word_count);
			lck_mtx_unlock(&aadsp_gpr_lock);
			break;
		}
		lck_mtx_unlock(&aadsp_gpr_lock);
		sleep_us(200);
	}
	lck_mtx_lock(&aadsp_gpr_lock);
	if (!ok) {
		say("GPR wait failed request %#x token %u matched %u rsp %#x words %u first %#x second %#x elapsed %llu us\n",
		    request_opcode, token, waited_done, waited_opcode, waited_word_count,
		    waited_word_count > 0 ? waited_words[0] : 0, waited_word_count > 1 ? waited_words[1] : 0,
		    now_us() - t0);
	}
	waited_token = 0;
	lck_mtx_unlock(&aadsp_gpr_lock);
	lck_mtx_unlock(&aadsp_tx_lock);
	return ok;
}

void
ace6_adsp_gpr_set_event(uint32_t port, ace6_gpr_event_fn handler)
{
	lck_mtx_lock(&glink_rx_lock);
	struct gpr_event_route *available = NULL;
	for (unsigned i = 0; i < sizeof(gpr_events) / sizeof(gpr_events[0]); i++) {
		struct gpr_event_route *route = &gpr_events[i];
		if (route->handler && route->port == port) {
			available = route;
			break;
		}
		if (!route->handler && !available) available = route;
	}
	if (available) *available = (struct gpr_event_route){ port, handler };
	else if (handler) say("GPR event slots exhausted for port %#x\n", port);
	lck_mtx_unlock(&glink_rx_lock);
}

bool
ace6_adsp_gpr_connected(void)
{
	return adsp_hw_up && glink_gpr_our_cid != 0 && glink_gpr_their_cid != 0 && gpr_open_ack;
}

bool
ace6_adsp_gpr_ready(void)
{
	bool ready = false;
	lck_mtx_lock(&glink_intent_lock);
	ready = glink_gpr_intents.head != NULL;
	lck_mtx_unlock(&glink_intent_lock);
	return ready && ace6_adsp_gpr_connected();
}
