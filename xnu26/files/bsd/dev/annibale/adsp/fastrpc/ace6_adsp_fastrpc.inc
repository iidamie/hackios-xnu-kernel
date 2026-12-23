/*
 * K90 FastRPC attach and listener state machine (iola1999, 832b78b, 8df78e8),
 * Apple Public Source License 2.0. The GLINK receiver queues replies under
 * the RX lock. Only the service thread touches invoke buffers and apps_std.
 */
#define FRPC_CHAN "fastrpcglink-apps-dsp"
#define FRPC_CID 5u
#define FRPC_INITIAL_INTENTS 8u
#define FRPC_MAX_INTENTS 16u
#define FRPC_INTENT_BYTES 0x400u
#define FRPC_RSP_BYTES 24u
#define FRPC_RING_SLOTS 16u
#define ADSP_FASTRPC_SNS_ATTACH_TRIES 10u
#define ADSP_FASTRPC_SNS_RETRY_US 2000000ULL
#define FRPC_TIMEOUT_US 2000000ULL

static void
frpc_cache(uint64_t va, uint32_t bytes, bool publish)
{
	for (uint64_t p = va; p < va + bytes; p += 64) {
		if (publish) __asm__ volatile("dc civac, %0" :: "r"(p) : "memory");
		else __asm__ volatile("dc ivac, %0" :: "r"(p) : "memory");
	}
	__builtin_arm_dsb(0xf);
}

#include "ace6_fastrpc_rpc.inc"

static struct glink_intent_pool frpc_intents;
static struct {
	uint32_t total, used;
	uint8_t data[FRPC_RSP_BYTES];
} frpc_rx[FRPC_MAX_INTENTS];
static struct fastrpc_wire_rsp frpc_responses[FRPC_RING_SLOTS];
static unsigned frpc_read, frpc_write, frpc_advertised;
static unsigned frpc_intent_retries;
static uint64_t frpc_next_intent_us, frpc_ctx_seq;
static bool frpc_enabled, frpc_open_sent, frpc_open_ack, frpc_peer_closed, frpc_close_ack;
static uint16_t frpc_remote_cid;
static _Atomic bool frpc_live, frpc_stop_requested;
static uint32_t frpc_worker_event;
static bool (*frpc_sensors_online)(void);

static void
frpc_wake_worker(void)
{
	__atomic_add_fetch(&frpc_worker_event, 1, __ATOMIC_RELEASE);
	thread_wakeup((event_t)&frpc_worker_event);
}

#include "../rfs/ace6_ssc_rfs.inc"

static void
frpc_receive(uint16_t cmd, uint32_t intent, uint32_t r, uint32_t chunk, uint32_t left)
{
	if (!intent || intent > frpc_advertised) return;
	unsigned i = intent - 1;
	if (cmd == GLINK_TX_DATA) {
		frpc_rx[i].used = 0;
		frpc_rx[i].total = chunk <= FRPC_RSP_BYTES && left <= FRPC_RSP_BYTES - chunk ? chunk + left : 0;
	}
	if (frpc_rx[i].total && chunk <= frpc_rx[i].total - frpc_rx[i].used &&
	    left == frpc_rx[i].total - frpc_rx[i].used - chunk) {
		for (uint32_t j = 0; j < chunk; j++) {
			smem_peek(glink_their_q + ((r + 16 + j) % glink_their_q_size), &frpc_rx[i].data[frpc_rx[i].used + j], 1);
		}
		frpc_rx[i].used += chunk;
	} else {
		frpc_rx[i].total = 0;
	}
	if (left) return;
	struct fastrpc_wire_rsp rsp;
	if (!frpc_stop_requested && frpc_reply_decode(frpc_rx[i].data, frpc_rx[i].total, &rsp)) {
		unsigned next = (frpc_write + 1) % FRPC_RING_SLOTS;
		if (next != frpc_read) {
			frpc_responses[frpc_write] = rsp;
			frpc_write = next;
			frpc_wake_worker();
		} else {
			frpc_peer_closed = true;
			say("fastrpc: GLINK receive queue overflow\n");
		}
	}
	frpc_rx[i].total = 0;
	if (!glink_send_cmd2(GLINK_DONE_REUSE, FRPC_CID, intent)) frpc_peer_closed = true;
}

/* glink_rx_lock protects advertised IDs and the channel handshake. */
static bool
frpc_advertise_intent(void)
{
	uint32_t packet[] = { GLINK_INTENT | (FRPC_CID << 16), 1u, FRPC_INTENT_BYTES, frpc_advertised + 1 };
	if (!glink_q_write(glink_our_q, glink_our_q_size, &glink_tx_write_pos, packet, sizeof(packet))) return false;
	frpc_advertised++;
	return true;
}

static void
frpc_intent_request(uint32_t size)
{
	bool grant = !frpc_stop_requested && size && size <= FRPC_INTENT_BYTES && frpc_advertised < FRPC_MAX_INTENTS;
	grant = grant && frpc_advertise_intent();
	if (!glink_send_cmd2(GLINK_RX_INTENT_REQ_ACK, FRPC_CID, grant)) frpc_peer_closed = true;
}

static bool
frpc_send(const void *data, uint32_t bytes)
{
	uint32_t packet[4 + sizeof(struct fastrpc_wire_msg) / 4] = {
		GLINK_TX_DATA | (FRPC_CID << 16), 0, bytes, 0,
	};
	if (bytes != sizeof(struct fastrpc_wire_msg)) return false;
	memcpy(packet + 4, data, bytes);
	lck_mtx_lock(&glink_rx_lock);
	bool sent = false;
	if (adsp_hw_up && frpc_open_ack && frpc_remote_cid && !frpc_peer_closed && !frpc_stop_requested &&
	    glink_try_take_their_intent(&frpc_intents, bytes, &packet[1])) {
		sent = glink_q_write(glink_our_q, glink_our_q_size, &glink_tx_write_pos, packet, sizeof(packet));
		if (!sent) glink_complete_their_intent(&frpc_intents, packet[1], true);
	}
	lck_mtx_unlock(&glink_rx_lock);
	return sent;
}

static void
adsp_fastrpc_stop(struct adsp_fastrpc_sess *s, const char *why)
{
	say("fastrpc: %s stopped at stage %u: %s\n", s->name, (unsigned)s->stage, why);
	s->stage = FASTRPC_STAGE_FAILED;
	s->pending_tx = FASTRPC_TX_NONE;
}

static bool
adsp_fastrpc_send_invoke(struct adsp_fastrpc_sess *s, uint32_t handle, uint32_t sc, uint32_t pkt_size,
    bool kernel_msg)
{
	struct fastrpc_wire_msg msg;
	uint64_t seq = ++frpc_ctx_seq;
	uint64_t ctx = (seq << 16) | 0x0100ULL | (uint64_t)(s->pd & 0xffu);
	uint64_t sid_hi = ADSP_FASTRPC_SID_HI;

	memset(&msg, 0, sizeof(msg));
	msg.client_id = kernel_msg ? 0 : s->client_id;
	msg.tid = 1;
	msg.ctx = ctx;
	msg.handle = handle;
	msg.sc = sc;
	msg.addr = sid_hi | s->buf_iova;
	msg.size = adsp_fastrpc_align_up(pkt_size, ADSP_FASTRPC_PAGE_SIZE);

	if (!frpc_send(&msg, sizeof(msg))) {
		return false;
	}
	s->inflight_ctx = ctx;
	s->inflight_bytes = (uint32_t)msg.size;
	s->inflight_sent_us = now_us();
	return true;
}

static bool
adsp_fastrpc_send_attach(struct adsp_fastrpc_sess *s)
{
	int32_t pid_a = s->client_id;
	struct adsp_fastrpc_host_arg arg = { &pid_a, sizeof(pid_a) };
	uint32_t sc = ADSP_FASTRPC_SCALARS(ADSP_FASTRPC_RMID_INIT_ATTACH, 1, 0);
	uint32_t pkt_sz = 0;

	if (!adsp_fastrpc_build_invoke(s, sc, &arg, NULL, &pkt_sz)) {
		return false;
	}
	if (!adsp_fastrpc_send_invoke(s, ADSP_FASTRPC_INIT_HANDLE, sc, pkt_sz, s->pd != ADSP_FASTRPC_ROOT_PD)) {
		return false;
	}
	s->init_attempts++;
	s->stage = FASTRPC_STAGE_WAIT_INIT_ROOT;
	return true;
}

/*
 * remotectl_open(name, &handle, dlerr, dlerrlen, &dlerr_code): in[0] = {namelen, dlerrlen},
 * in[1] = name, out[0] = {handle, dlerr_code}, out[1] = dlerror text (quic/fastrpc
 * remotectl_stub.c; adsp.b09 remotectl skel 0xf0288484 checks exactly 2 in / 2 out and those
 * lengths, and writes out[0] only when mod_table_open returns 0).  The sensors PD registers the
 * same listener1 URI (adsp.b25 0xb24d35d8).
 */
static bool
adsp_fastrpc_send_remotectl_open(struct adsp_fastrpc_sess *s)
{
	static const char mod_name[] = ADSP_FASTRPC_LISTENER_MOD;
	uint32_t prim_in[2] = { (uint32_t)sizeof(mod_name), ADSP_FASTRPC_DLERR_MAX };
	struct adsp_fastrpc_host_arg args[4] = {
		{ prim_in, sizeof(prim_in) },
		{ mod_name, sizeof(mod_name) },
		{ NULL, 8u },
		{ NULL, ADSP_FASTRPC_DLERR_MAX },
	};
	uint32_t offs[4] = { 0, 0, 0, 0 };
	uint32_t sc = ADSP_FASTRPC_SCALARS(ADSP_FASTRPC_REMOTECTL_OPEN, 2, 2);
	uint32_t pkt_sz = 0;

	if (!adsp_fastrpc_build_invoke(s, sc, args, offs, &pkt_sz)) {
		return false;
	}
	s->open_out_off = offs[2];
	s->open_err_off = offs[3];
	if (!adsp_fastrpc_send_invoke(s, ADSP_FASTRPC_REMOTECTL_HANDLE, sc, pkt_sz, false)) {
		return false;
	}
	s->stage = FASTRPC_STAGE_WAIT_REMOTECTL_OPEN;
	return true;
}

static bool
adsp_fastrpc_send_listener_register(struct adsp_fastrpc_sess *s)
{
	uint32_t sc = ADSP_FASTRPC_SCALARS(ADSP_FASTRPC_LISTENER_REGISTER, 0, 0);
	uint32_t pkt_sz = 0;

	if (s->mod_handle == 0 || !adsp_fastrpc_build_invoke(s, sc, NULL, NULL, &pkt_sz)) {
		return false;
	}
	if (!adsp_fastrpc_send_invoke(s, s->mod_handle, sc, pkt_sz, false)) {
		return false;
	}
	s->stage = FASTRPC_STAGE_WAIT_LISTENER_REGISTER;
	return true;
}

static bool
adsp_fastrpc_send_listener_init2(struct adsp_fastrpc_sess *s)
{
	uint32_t sc = ADSP_FASTRPC_SCALARS(ADSP_FASTRPC_LISTENER_INIT2, 0, 0);
	uint32_t pkt_sz = 0;

	if (!adsp_fastrpc_build_invoke(s, sc, NULL, NULL, &pkt_sz) ||
	    !adsp_fastrpc_send_invoke(s, ADSP_FASTRPC_LISTENER_HANDLE, sc, pkt_sz, false)) {
		return false;
	}
	s->stage = FASTRPC_STAGE_WAIT_LISTENER_INIT2;
	return true;
}

static bool
adsp_fastrpc_send_get_in_bufs2(struct adsp_fastrpc_sess *s)
{
	uint32_t size;
	uint32_t sc = ADSP_FASTRPC_SCALARS(ADSP_FASTRPC_LISTENER_GET_IN_BUFS2, 1, 2);
	if (!adsp_fastrpc_build_get_in_bufs2(s, &size) ||
	    !adsp_fastrpc_send_invoke(s, ADSP_FASTRPC_LISTENER_HANDLE, sc, size, false)) return false;
	s->stage = FASTRPC_STAGE_WAIT_LISTENER_GET_IN_BUFS2;
	return true;
}

static bool
adsp_fastrpc_send_listener_next2(struct adsp_fastrpc_sess *s)
{
	uint32_t cap = ADSP_FASTRPC_IO_MAX_BYTES;
	uint32_t prim_in[4] = {
		s->prev_rev_ctx,
		(uint32_t)s->prev_rev_rc,
		s->prev_outbufs_len,
		cap,
	};
	struct adsp_fastrpc_host_arg args[4] = {
		{ prim_in, sizeof(prim_in) },
		{ s->prev_outbufs, s->prev_outbufs_len },
		{ NULL, 16u },
		{ NULL, cap },
	};
	uint32_t offs[4] = { 0, 0, 0, 0 };
	uint32_t sc = ADSP_FASTRPC_SCALARS(ADSP_FASTRPC_LISTENER_NEXT2, 2, 2);
	uint32_t pkt_sz = 0;

	if (!adsp_fastrpc_build_invoke(s, sc, args, offs, &pkt_sz)) {
		return false;
	}
	s->next2_out0_off = offs[2];
	s->next2_out1_off = offs[3];
	s->next2_out1_cap = cap;
	if (!adsp_fastrpc_send_invoke(s, ADSP_FASTRPC_LISTENER_HANDLE, sc, pkt_sz, false)) {
		return false;
	}
	s->stage = FASTRPC_STAGE_WAIT_LISTENER_NEXT2;
	return true;
}

static void
adsp_fastrpc_flush_pending_tx(struct adsp_fastrpc_sess *s)
{
	bool ok = false;

	switch (s->pending_tx) {
	case FASTRPC_TX_ATTACH_ROOT:
		ok = adsp_fastrpc_send_attach(s);
		break;
	case FASTRPC_TX_REMOTECTL_OPEN:
		ok = adsp_fastrpc_send_remotectl_open(s);
		break;
	case FASTRPC_TX_LISTENER_REGISTER:
		ok = adsp_fastrpc_send_listener_register(s);
		break;
	case FASTRPC_TX_LISTENER_INIT2:
		ok = adsp_fastrpc_send_listener_init2(s);
		break;
	case FASTRPC_TX_LISTENER_NEXT2:
		ok = adsp_fastrpc_send_listener_next2(s);
		break;
	case FASTRPC_TX_LISTENER_GET_IN_BUFS2:
		ok = adsp_fastrpc_send_get_in_bufs2(s);
		break;
	default:
		return;
	}
	if (ok) {
		s->pending_tx = FASTRPC_TX_NONE;
		s->pending_tx_since_us = 0;
	}
}

static void
adsp_fastrpc_queue_tx(struct adsp_fastrpc_sess *s, enum adsp_fastrpc_tx_pending op)
{
	s->pending_tx = op;
	s->pending_tx_since_us = now_us();
	adsp_fastrpc_flush_pending_tx(s);
}

/* The sensors PD may still be starting: try the attach again a few times before giving up. */
static void
adsp_fastrpc_sns_attach_failed(struct adsp_fastrpc_sess *s, const char *why)
{
	if (s->init_attempts < ADSP_FASTRPC_SNS_ATTACH_TRIES) {
		say("fastrpc: sensors INIT_ATTACH attempt %u/%u: %s, retrying\n", s->init_attempts,
		    ADSP_FASTRPC_SNS_ATTACH_TRIES, why);
		s->stage = FASTRPC_STAGE_IDLE;
		s->next_attempt_us = now_us() + ADSP_FASTRPC_SNS_RETRY_US;
	} else {
		adsp_fastrpc_stop(s, why);
	}
}

static void
adsp_fastrpc_finish_reverse(struct adsp_fastrpc_sess *s, int32_t rc, uint32_t out_used)
{
	if (s->reverse_input) {
		kfree_data(s->reverse_input, s->reverse_size);
		s->reverse_input = NULL;
	}
	s->prev_rev_rc = rc;
	s->prev_outbufs_len = rc == 0 ? out_used : 0;
	adsp_fastrpc_queue_tx(s, FASTRPC_TX_LISTENER_NEXT2);
}

static void
adsp_fastrpc_serve_reverse(struct adsp_fastrpc_sess *s, const uint8_t *input)
{
	uint32_t out_used = 0;
	apps_std_session = s->pd == ADSP_FASTRPC_SENSORS_PD;
	int32_t rc = adsp_fastrpc_dispatch_rev(s->reverse_handle, s->reverse_sc,
	    input, s->reverse_size, s->prev_outbufs, sizeof(s->prev_outbufs), &out_used);
	adsp_fastrpc_finish_reverse(s, rc, out_used);
}

static void
adsp_fastrpc_handle_rsp(const struct fastrpc_wire_rsp *rsp)
{
	struct adsp_fastrpc_sess *s = NULL;

	if (!rsp->ctx || (rsp->flags != 0 && rsp->flags != 3)) {
		return;
	}
	if (rsp->ctx == adsp_fastrpc_root.inflight_ctx) {
		s = &adsp_fastrpc_root;
	} else if (rsp->ctx == adsp_fastrpc_sns.inflight_ctx) {
		s = &adsp_fastrpc_sns;
	} else {
		return;
	}
	s->inflight_ctx = 0;
	if (s->stage == FASTRPC_STAGE_FAILED) return;
	frpc_cache(s->buf_va, s->inflight_bytes, false);
	if (s->stage == FASTRPC_STAGE_WAIT_INIT_ROOT) {
		say("fastrpc: INIT_ATTACH(%s) -> retval=%d (%#x)\n", s->name, rsp->retval, (uint32_t)rsp->retval);
		if (rsp->retval == 0) {
			adsp_fastrpc_queue_tx(s, FASTRPC_TX_REMOTECTL_OPEN);
		} else if (s->pd == ADSP_FASTRPC_SENSORS_PD) {
			adsp_fastrpc_sns_attach_failed(s, "attach refused");
		} else {
			s->stage = FASTRPC_STAGE_FAILED;
		}
	} else if (s->stage == FASTRPC_STAGE_WAIT_REMOTECTL_OPEN) {
		uint8_t *base = (uint8_t *)(uintptr_t)s->buf_va;
		uint32_t out0[2] = { 0, 0 };

		memcpy(out0, base + s->open_out_off, sizeof(out0));
		say("fastrpc: %s remotectl_open(%s) -> retval=%d (%#x) handle=%#x dlerr=%d (%#x) '%.96s'\n",
		    s->name, ADSP_FASTRPC_LISTENER_MOD, rsp->retval, (uint32_t)rsp->retval, out0[0],
		    (int32_t)out0[1], out0[1], (const char *)(base + s->open_err_off));
		if (rsp->retval == 0 && out0[1] == 0 && out0[0] != 0) {
			s->mod_handle = out0[0];
			adsp_fastrpc_queue_tx(s, FASTRPC_TX_LISTENER_REGISTER);
		} else {
			/* Handle 0 is remotectl itself; register (mid 2) there would hit remotectl_grow_heap. */
			adsp_fastrpc_stop(s, "no module handle, listener register not sent");
		}
	} else if (s->stage == FASTRPC_STAGE_WAIT_LISTENER_REGISTER) {
		say("fastrpc: %s adsp_default_listener_register (handle %#x) -> retval=%d (%#x)\n",
		    s->name, s->mod_handle, rsp->retval, (uint32_t)rsp->retval);
		if (rsp->retval == 0) {
			adsp_fastrpc_queue_tx(s, FASTRPC_TX_LISTENER_INIT2);
		} else {
			s->stage = FASTRPC_STAGE_FAILED;
		}
	} else if (s->stage == FASTRPC_STAGE_WAIT_LISTENER_INIT2) {
		say("fastrpc: %s adsp_listener_init2 -> retval=%d (%#x)\n", s->name, rsp->retval,
		    (uint32_t)rsp->retval);
		if (rsp->retval == 0) {
			s->prev_rev_ctx = 0;
			s->prev_rev_rc = -1; /* Qualcomm listener's first next2 has no previous response. */
			s->prev_outbufs_len = 0;
			adsp_fastrpc_queue_tx(s, FASTRPC_TX_LISTENER_NEXT2);
		} else {
			s->stage = FASTRPC_STAGE_FAILED;
		}
	} else if (s->stage == FASTRPC_STAGE_WAIT_LISTENER_NEXT2) {
		if (rsp->retval != 0) {
			say("fastrpc: %s adsp_listener_next2 -> retval=%d (%#x)\n", s->name,
			    rsp->retval, (uint32_t)rsp->retval);
			s->stage = FASTRPC_STAGE_FAILED;
			return;
		}
		const uint8_t *base = (const uint8_t *)(uintptr_t)s->buf_va;
		uint32_t out0[4] = { 0, 0, 0, 0 };
		memcpy(out0, base + s->next2_out0_off, 16u);
		s->prev_rev_ctx = out0[0];
		s->reverse_handle = out0[1];
		s->reverse_sc = out0[2];
		s->reverse_size = out0[3];
		const uint8_t *input = base + s->next2_out1_off;
		if (s->reverse_size <= s->next2_out1_cap) {
			adsp_fastrpc_serve_reverse(s, input);
		} else if (s->reverse_size > ADSP_FASTRPC_REV_IN_MAX) {
			say("fastrpc: %s next2 request exceeds input limit (%u bytes)\n", s->name, s->reverse_size);
			adsp_fastrpc_finish_reverse(s, FRPC_AEE_EBADSIZE, 0);
		} else {
			s->reverse_input = kalloc_data(s->reverse_size, Z_WAITOK);
			if (!s->reverse_input) {
				adsp_fastrpc_finish_reverse(s, FRPC_AEE_ENORPCMEMORY, 0);
				return;
			}
			s->reverse_prefix = s->next2_out1_cap;
			memcpy(s->reverse_input, input, s->reverse_prefix);
			adsp_fastrpc_queue_tx(s, FASTRPC_TX_LISTENER_GET_IN_BUFS2);
		}
	} else if (s->stage == FASTRPC_STAGE_WAIT_LISTENER_GET_IN_BUFS2) {
		const uint8_t *base = (const uint8_t *)(uintptr_t)s->buf_va;
		uint32_t required;
		memcpy(&required, base + s->next2_out0_off, sizeof(required));
		if (rsp->retval != 0 || required > s->reverse_size) {
			say("fastrpc: %s get_in_bufs2 failed: retval=%#x, requested=%u, allocated=%u\n",
			    s->name, (uint32_t)rsp->retval, required, s->reverse_size);
			adsp_fastrpc_finish_reverse(s, rsp->retval ? rsp->retval : FRPC_AEE_EBADPARM, 0);
			return;
		}
		memcpy(s->reverse_input + s->reverse_prefix, base + s->next2_out1_off,
		    s->reverse_size - s->reverse_prefix);
		adsp_fastrpc_serve_reverse(s, s->reverse_input);
	}
}

/* A transmitted invoke may keep doing DMA after a timeout. A rejected attach
 * may be retried after its final reply, while a timed-out slot stays retired. */
static void
frpc_tick(struct adsp_fastrpc_sess *s, uint64_t now)
{
	if (s->pending_tx != FASTRPC_TX_NONE) {
		adsp_fastrpc_flush_pending_tx(s);
		if (s->pending_tx != FASTRPC_TX_NONE && now - s->pending_tx_since_us >= FRPC_TIMEOUT_US)
			adsp_fastrpc_stop(s, "no GLINK TX intent");
	}
	if (s->inflight_ctx && s->stage != FASTRPC_STAGE_WAIT_LISTENER_NEXT2 && s->stage != FASTRPC_STAGE_FAILED &&
	    now >= s->inflight_sent_us + FRPC_TIMEOUT_US)
		adsp_fastrpc_stop(s, "invoke timed out; DMA slot retained");
}

static bool
frpc_channel_ready(uint64_t now)
{
	lck_mtx_lock(&glink_rx_lock);
	if (adsp_hw_up && !frpc_peer_closed && !frpc_open_sent) frpc_open_sent = glink_send_open(FRPC_CID, FRPC_CHAN);
	bool ready = adsp_hw_up && frpc_open_ack && frpc_remote_cid && !frpc_peer_closed;
	if (ready) {
		while (frpc_advertised < FRPC_INITIAL_INTENTS) {
			if (!frpc_advertise_intent()) break;
		}
		lck_mtx_lock(&glink_intent_lock);
		bool have_intent = false;
		for (struct glink_remote_intent *it = frpc_intents.head; it; it = it->next) {
			if (it->free && it->size >= sizeof(struct fastrpc_wire_msg)) {
				have_intent = true;
				break;
			}
		}
		lck_mtx_unlock(&glink_intent_lock);
		if (have_intent) frpc_intent_retries = 0;
		else if (now >= frpc_next_intent_us && frpc_intent_retries < 10 &&
		    glink_send_cmd2(GLINK_RX_INTENT_REQ, FRPC_CID, 512)) {
			frpc_intent_retries++;
			frpc_next_intent_us = now + 250000;
		}
		ready = frpc_advertised >= FRPC_INITIAL_INTENTS;
	}
	lck_mtx_unlock(&glink_rx_lock);
	return ready;
}

static void
frpc_service(__unused void *arg, __unused wait_result_t result)
{
	uint64_t size = 0;
	const uint8_t *data = annibale_image_file("fw", "ace6-ssc.bin", &size, NULL);
	if (!frpc_registry_init(data, size)) {
		say("fastrpc: PLQ110 SSC registry missing or malformed (%llu bytes)\n", size);
		goto out;
	}
	if (!rfs_start()) say("ssc-rfs: QRTR service could not start\n");
	uint64_t base;
	vm_offset_t va;
	if (!ace6_fastrpc_dma_start(&va, &base)) {
		say("fastrpc: could not map PLQ110 ADSP invoke buffers\n");
		goto out;
	}
	adsp_fastrpc_root.buf_va = va;
	adsp_fastrpc_root.buf_iova = base;
	adsp_fastrpc_root.buf_ready = true;
	adsp_fastrpc_sns.buf_va = va + ACE6_FASTRPC_SLOT_BYTES;
	adsp_fastrpc_sns.buf_iova = base + ACE6_FASTRPC_SLOT_BYTES;
	adsp_fastrpc_sns.buf_ready = true;
	say("fastrpc: %u PLQ110 registry entries available\n", registry_count);
	while (!frpc_stop_requested) {
		uint32_t seen = __atomic_load_n(&frpc_worker_event, __ATOMIC_ACQUIRE);
		uint64_t now = now_us();
		rfs_tick(now);
		if (frpc_channel_ready(now)) {
			frpc_tick(&adsp_fastrpc_root, now);
			frpc_tick(&adsp_fastrpc_sns, now);
			if (adsp_fastrpc_root.stage == FASTRPC_STAGE_IDLE && !adsp_fastrpc_root.pending_tx)
				adsp_fastrpc_queue_tx(&adsp_fastrpc_root, FASTRPC_TX_ATTACH_ROOT);
			if (adsp_fastrpc_sns.stage == FASTRPC_STAGE_IDLE && !adsp_fastrpc_sns.pending_tx &&
			    adsp_fastrpc_root.stage == FASTRPC_STAGE_WAIT_LISTENER_NEXT2 &&
			    now >= adsp_fastrpc_sns.next_attempt_us && frpc_sensors_online())
				adsp_fastrpc_queue_tx(&adsp_fastrpc_sns, FASTRPC_TX_ATTACH_ROOT);
		}
		lck_mtx_lock(&glink_rx_lock);
		if (frpc_peer_closed || frpc_stop_requested) {
			lck_mtx_unlock(&glink_rx_lock);
			break;
		}
		if (frpc_read != frpc_write) {
			struct fastrpc_wire_rsp reply = frpc_responses[frpc_read];
			frpc_read = (frpc_read + 1) % FRPC_RING_SLOTS;
			lck_mtx_unlock(&glink_rx_lock);
			adsp_fastrpc_handle_rsp(&reply);
		} else {
			assert_wait_timeout((event_t)&frpc_worker_event, THREAD_UNINT, 25, NSEC_PER_MSEC);
			lck_mtx_unlock(&glink_rx_lock);
			if (__atomic_load_n(&frpc_worker_event, __ATOMIC_ACQUIRE) != seen) {
				clear_wait(current_thread(), THREAD_AWAKENED);
			} else {
				thread_block(THREAD_CONTINUE_NULL);
			}
		}
	}
out:
	rfs_stop();
	if (adsp_fastrpc_root.reverse_input)
		kfree_data(adsp_fastrpc_root.reverse_input, adsp_fastrpc_root.reverse_size);
	if (adsp_fastrpc_sns.reverse_input)
		kfree_data(adsp_fastrpc_sns.reverse_input, adsp_fastrpc_sns.reverse_size);
	for (apps_std_session = 0; apps_std_session < 2; apps_std_session++) adsp_fastrpc_close_all_fds();
	frpc_registry_reset();
	lck_mtx_lock(&glink_rx_lock);
	frpc_live = false;
	thread_wakeup((event_t)&frpc_live);
	lck_mtx_unlock(&glink_rx_lock);
	thread_terminate(current_thread());
}

bool
ace6_adsp_fastrpc_start(bool (*sensors_online)(void))
{
	frpc_sensors_online = sensors_online;
	lck_mtx_lock(&glink_rx_lock);
	frpc_live = frpc_enabled = true;
	lck_mtx_unlock(&glink_rx_lock);
	thread_t thread;
	if (kernel_thread_start(frpc_service, NULL, &thread) != KERN_SUCCESS) {
		lck_mtx_lock(&glink_rx_lock);
		frpc_live = frpc_enabled = false;
		lck_mtx_unlock(&glink_rx_lock);
		say("fastrpc: could not start service thread\n");
		return false;
	}
	thread_set_thread_name(thread, "ace6-adsp-fastrpc");
	thread_deallocate(thread);
	return true;
}

void
ace6_adsp_fastrpc_stop(void)
{
	if (!frpc_enabled) return;
	lck_mtx_lock(&glink_rx_lock);
	frpc_stop_requested = true;
	frpc_wake_worker();
	while (frpc_live) {
		assert_wait((event_t)&frpc_live, THREAD_UNINT);
		lck_mtx_unlock(&glink_rx_lock);
		thread_block(THREAD_CONTINUE_NULL);
		lck_mtx_lock(&glink_rx_lock);
	}
	bool sent = frpc_open_sent && glink_send_cmd2(GLINK_CLOSE, FRPC_CID, 0);
	lck_mtx_unlock(&glink_rx_lock);
	uint64_t deadline = now_us() + 500000;
	while (sent && now_us() < deadline) {
		glink_poll_rx();
		lck_mtx_lock(&glink_rx_lock);
		bool done = frpc_close_ack && !frpc_remote_cid;
		lck_mtx_unlock(&glink_rx_lock);
		if (done) break;
		sleep_us(500);
	}
	lck_mtx_lock(&glink_rx_lock);
	frpc_enabled = false;
	frpc_remote_cid = 0;
	while (frpc_intents.head) glink_complete_their_intent(&frpc_intents, frpc_intents.head->id, false);
	lck_mtx_unlock(&glink_rx_lock);
}
