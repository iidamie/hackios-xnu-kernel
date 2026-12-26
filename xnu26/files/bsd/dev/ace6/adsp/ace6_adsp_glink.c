/*
 * LPASS GLINK/GPR transport adapted from REDMI K90 HakiOS (80ace49).
 * Owns the shared queues, channel handshakes, intents and IPCC RX doorbell.
 */
#include <kern/clock.h>
#include <kern/kalloc.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <sys/ace6_qrtr.h>
#include <sys/param.h>
#include <sys/errno.h>
#include "ace6_adsp_dma.h"
#include "ace6_adsp_glink.h"
#include "ace6_adsp_pmic.h"
#include "ace6_adsp_services.h"

extern const uint8_t *ace6_image_file(const char *, const char *, uint64_t *, int *);
extern kern_return_t thread_terminate(thread_t);
extern kern_return_t gic_v3_spi_attach(uint32_t, bool, void (*)(void *, uint32_t), void *);
extern void gic_v3_spi_detach(uint32_t);
extern void hakios_tl(const char *format, ...) __printflike(1, 2);
#define say(...) hakios_tl("ace6-adsp-glink: " __VA_ARGS__)
#define SMEM_SIZE 0x200000u
#define IPCC_CLIENT_LPASS 3u
#define IPCC_SIGNAL_GLINK 0u
#define IPCC_ADSP_GLINK ((IPCC_CLIENT_LPASS << 16) | IPCC_SIGNAL_GLINK)
#define IPCC_INTID (32u + 229u) /* PLQ110 qcom,ipcc@406000, active-high level. */
#define IPCC_CONFIG 0x08u
#define IPCC_CLEAR_ON_RECV_READ 1u
#define IPCC_RECV_ID 0x10u
#define IPCC_RECV_ENABLE 0x14u
#define IPCC_RECV_DISABLE 0x18u
#define IPCC_RECV_CLEAR 0x1cu
#define GLINK_VERSION             0u
#define GLINK_VERSION_ACK         1u
#define GLINK_OPEN                2u
#define GLINK_CLOSE               3u
#define GLINK_OPEN_ACK            4u
#define GLINK_INTENT              5u
#define GLINK_RX_DONE             6u
#define GLINK_RX_INTENT_REQ       7u
#define GLINK_RX_INTENT_REQ_ACK   8u
#define GLINK_TX_DATA             9u
#define GLINK_CLOSE_ACK           11u
#define GLINK_TX_DATA_CONT        12u
#define GLINK_READ_NOTIF          13u
#define GLINK_SIGNALS            15u
#define GLINK_DONE_REUSE          14u
#define ADSP_QRTR_CID              4u
static LCK_GRP_DECLARE(aadsp_lck_grp, "ace6-adsp-glink");
static LCK_MTX_DECLARE(glink_tx_lock, &aadsp_lck_grp);
static LCK_MTX_DECLARE(glink_rx_lock, &aadsp_lck_grp);
static LCK_MTX_DECLARE(glink_intent_lock, &aadsp_lck_grp);

static volatile uint8_t *smem_base;
static vm_offset_t ipcc_base;
static bool adsp_doorbell_attached;
static uint32_t ipcc_saved_config;
static uint32_t *glink_rx_generation;
static bool glink_qrtr_dispatching; /* protected by glink_rx_lock */
static _Atomic bool adsp_hw_up;
static _Atomic uint16_t glink_gpr_our_cid, glink_gpr_their_cid;
static _Atomic bool gpr_open_ack;
static bool gpr_closing, gpr_close_ack;
static _Atomic uint16_t qrtr_remote_cid;
static _Atomic bool qrtr_ready;
static bool qrtr_open_sent, qrtr_open_ack, qrtr_attached;
struct glink_remote_intent {
	struct glink_remote_intent *next;
	uint32_t id, size;
	bool free;
};
struct glink_intent_pool {
	struct glink_remote_intent *head;
	unsigned count;
};

static struct glink_intent_pool glink_gpr_intents;
static struct glink_intent_pool glink_qrtr_intents;
static uint32_t glink_our_read_at, glink_our_write_at, glink_their_read_at, glink_their_write_at;
static uint32_t glink_our_q, glink_their_q, glink_our_q_size, glink_their_q_size, glink_tx_write_pos;
static uint64_t now_us(void)
{
	uint64_t ns = 0;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / 1000ULL;
}

static inline void sleep_us(uint32_t us) { delay_for_interval(us, NSEC_PER_USEC); }

static void ipcc_ring(uint32_t client, uint32_t signal)
{
	__builtin_arm_dsb(0xf);
	*(volatile uint32_t *)(ipcc_base + 0xc) = (client << 16) | signal;
	__builtin_arm_dsb(0xf);
}

static void
glink_wake_rx(uint32_t *generation)
{
	__atomic_add_fetch(generation, 1, __ATOMIC_RELEASE);
	thread_wakeup((event_t)generation);
}

/* K90 annibale_ipcc.c (iola1999, 8df78e8): clear before waking the consumer. */
static void
adsp_doorbell_interrupt(void *context, __unused uint32_t intid)
{
	uint32_t *generation = context;
	bool pending = false;
	for (unsigned i = 0; i < 32; i++) {
		uint32_t id = *(volatile uint32_t *)(ipcc_base + IPCC_RECV_ID);
		if (id == UINT32_MAX) break;
		*(volatile uint32_t *)(ipcc_base + IPCC_RECV_CLEAR) = id;
		__builtin_arm_dsb(0xf);
		pending |= id == IPCC_ADSP_GLINK;
	}
	if (pending) glink_wake_rx(generation);
}

bool
ace6_adsp_glink_watch(uint32_t *generation)
{
	if (!adsp_hw_up || adsp_doorbell_attached) return false;
	/* The ADSP worker also services work left by a synchronous GPR poll. */
	lck_mtx_lock(&glink_rx_lock);
	glink_rx_generation = generation;
	lck_mtx_unlock(&glink_rx_lock);
	/* Use explicit clear, as in qcom-ipcc. Restore the firmware mode on return. */
	volatile uint32_t *config = (volatile uint32_t *)(ipcc_base + IPCC_CONFIG);
	ipcc_saved_config = *config;
	*config = ipcc_saved_config & ~IPCC_CLEAR_ON_RECV_READ;
	__builtin_arm_dsb(0xf);
	if (gic_v3_spi_attach(IPCC_INTID, false, adsp_doorbell_interrupt, generation) != KERN_SUCCESS) {
		*config = ipcc_saved_config;
		__builtin_arm_dsb(0xf);
		return false;
	}
	*(volatile uint32_t *)(ipcc_base + IPCC_RECV_ENABLE) = IPCC_ADSP_GLINK;
	__builtin_arm_dsb(0xf);
	adsp_doorbell_attached = true;
	return true;
}

static void
adsp_doorbell_unwatch(void)
{
	if (!adsp_doorbell_attached) return;
	*(volatile uint32_t *)(ipcc_base + IPCC_RECV_DISABLE) = IPCC_ADSP_GLINK;
	__builtin_arm_dsb(0xf);
	gic_v3_spi_detach(IPCC_INTID);
	*(volatile uint32_t *)(ipcc_base + IPCC_CONFIG) = ipcc_saved_config;
	__builtin_arm_dsb(0xf);
	adsp_doorbell_attached = false;
}

static bool smem_peek(uint32_t offset, void *to, uint32_t size)
{
	if (offset > SMEM_SIZE || size > SMEM_SIZE - offset) {
		return false;
	}
	if (size == 4 && (offset & 3u) == 0) {
		uint32_t word = *(volatile uint32_t *)(smem_base + offset);
		memcpy(to, &word, sizeof(word));
	} else {
		for (uint32_t i = 0; i < size; i++) {
			((uint8_t *)to)[i] = smem_base[offset + i];
		}
	}
	__builtin_arm_dsb(0xf);
	return true;
}

static void smem_poke(uint32_t offset, uint32_t val)
{
	*(volatile uint32_t *)(smem_base + offset) = val;
	__builtin_arm_dsb(0xf);
}

static uint32_t glink_q_read32(uint32_t q_off, uint32_t q_sz, uint32_t at)
{
	uint32_t v = 0;
	smem_peek(q_off + (at % q_sz), &v, 4);
	return v;
}

static bool glink_q_write(uint32_t q_off, uint32_t q_sz, uint32_t *write_at, const void *buf, uint32_t len)
{
	const uint8_t *bytes = (const uint8_t *)buf;
	uint32_t aligned = (len + 7u) & ~7u;
	if (q_sz < 8 || aligned >= q_sz - 8) return false;
	lck_mtx_lock(&glink_tx_lock);
	uint32_t pos = *write_at;
	if (pos >= q_sz) {
		lck_mtx_unlock(&glink_tx_lock);
		return false;
	}
	if (q_off == glink_our_q && glink_our_read_at != 0 && q_sz > aligned + 8u) {
		for (unsigned wait = 0; wait < 200; wait++) {
			uint32_t r = 0;
			smem_peek(glink_our_read_at, &r, 4);
			if (r >= q_sz || (r & 7u)) {
				lck_mtx_unlock(&glink_tx_lock);
				return false;
			}
			uint32_t used = (pos >= r) ? (pos - r) : (q_sz - r + pos);
			if (used + aligned + 8u < q_sz) {
				break;
			}
			if (wait == 199) {
				lck_mtx_unlock(&glink_tx_lock);
				return false;
			}
			sleep_us(100);
		}
	}
	for (uint32_t i = 0; i < aligned; i += 4) {
		uint32_t w = 0;
		for (uint32_t b = 0; b < 4 && (i + b) < len; b++) {
			w |= (uint32_t)bytes[i + b] << (8 * b);
		}
		smem_poke(q_off + (pos % q_sz), w);
		pos = (pos + 4) % q_sz;
	}
	__builtin_arm_dmb(0xf);
	*write_at = pos;
	smem_poke(glink_our_write_at, pos);
	ipcc_ring(IPCC_CLIENT_LPASS, IPCC_SIGNAL_GLINK);
	lck_mtx_unlock(&glink_tx_lock);
	return true;
}

static bool glink_send_cmd2(uint16_t cmd, uint16_t p1, uint32_t p2)
{
	uint32_t words[2] = { cmd | ((uint32_t)p1 << 16), p2 };
	return glink_q_write(glink_our_q, glink_our_q_size, &glink_tx_write_pos, words, sizeof(words));
}

static bool glink_send_open(uint16_t cid, const char *name)
{
	uint8_t pkt[32] = { 0 };
	size_t length = strlen(name) + 1;
	if (length > sizeof(pkt) - 8) return false;
	uint16_t nlen = (uint16_t)length, cmd = GLINK_OPEN;
	memcpy(pkt + 0, &cmd, 2);
	memcpy(pkt + 2, &cid, 2);
	memcpy(pkt + 4, &nlen, 2);
	memcpy(pkt + 8, name, nlen);
	return glink_q_write(glink_our_q, glink_our_q_size, &glink_tx_write_pos, pkt, 8u + nlen);
}

static void glink_queue_intents(uint16_t cid)
{
	for (uint32_t id = 1; id <= 8; id++) {
		uint32_t pkt[4] = { GLINK_INTENT | ((uint32_t)cid << 16), 1u, 2048u, id };
		glink_q_write(glink_our_q, glink_our_q_size, &glink_tx_write_pos, pkt, sizeof(pkt));
	}
}

static void glink_poll_rx(void);

/* Remote GLINK intents retain their advertised capacity until RX_DONE. */

static void glink_add_their_intent(struct glink_intent_pool *pool, uint32_t id, uint32_t size)
{
	if (size == 0) return;
	lck_mtx_lock(&glink_intent_lock);
	struct glink_remote_intent **slot = &pool->head;
	while (*slot != NULL) {
		if ((*slot)->id == id) {
			lck_mtx_unlock(&glink_intent_lock);
			return;
		}
		slot = &(*slot)->next;
	}
	/* Firmware advertises multiple size classes; all remain eligible for TX. */
	struct glink_remote_intent *intent = pool->count < 256 ?
	    kalloc_type(struct glink_remote_intent, Z_WAITOK | Z_ZERO) : NULL;
	if (intent != NULL) {
		intent->id = id;
		intent->size = size;
		intent->free = true;
		*slot = intent;
		pool->count++;
	} else {
		say("cannot record GLINK intent %u size %u\n", id, size);
	}
	lck_mtx_unlock(&glink_intent_lock);
}

static void glink_complete_their_intent(struct glink_intent_pool *pool, uint32_t id, bool reuse)
{
	lck_mtx_lock(&glink_intent_lock);
	for (struct glink_remote_intent **slot = &pool->head; *slot != NULL; slot = &(*slot)->next) {
		struct glink_remote_intent *intent = *slot;
		if (intent->id == id) {
			if (reuse) {
				intent->free = true;
			} else {
				*slot = intent->next;
				pool->count--;
				kfree_type(struct glink_remote_intent, intent);
			}
			break;
		}
	}
	lck_mtx_unlock(&glink_intent_lock);
}

static bool glink_try_take_their_intent(struct glink_intent_pool *pool, uint32_t need, uint32_t *id_out)
{
	lck_mtx_lock(&glink_intent_lock);
	for (struct glink_remote_intent *intent = pool->head; intent; intent = intent->next) {
		if (intent->free && intent->size >= need) {
			intent->free = false;
			*id_out = intent->id;
			lck_mtx_unlock(&glink_intent_lock);
			return true;
		}
	}
	lck_mtx_unlock(&glink_intent_lock);
	return false;
}

static bool glink_take_their_intent(struct glink_intent_pool *pool, uint16_t our_cid, uint32_t need, uint32_t *id_out)
{
	uint64_t deadline = 0;
	for (;;) {
		if (glink_try_take_their_intent(pool, need, id_out)) return true;
		if (our_cid == 0) return false;
		if (deadline == 0) {
			glink_send_cmd2(GLINK_RX_INTENT_REQ, our_cid, need);
			deadline = now_us() + 50000ULL;
		} else if (now_us() >= deadline) {
			return false;
		}
		/* Receive handling acquires the intent lock while registering replies. */
		glink_poll_rx();
		sleep_us(200);
	}
}


#define GLINK_REASM_MAX 2048u
#define GLINK_QRTR_REASM_MAX 0x4400u
static struct {
	uint32_t intent, total, used;
	uint8_t data[GLINK_REASM_MAX];
} gpr_rx;
static struct {
	uint32_t intent, total, used;
	uint8_t data[GLINK_QRTR_REASM_MAX];
} qrtr_rx;

/* The K90 IPCRTR channel shares the GLINK transport and keeps its own intent pool. */
static int glink_qrtr_send(const void *data, uint32_t length)
{
	if (!qrtr_ready || !data || !length) return ENOTCONN;
	if (length > glink_our_q_size - 32u) return EMSGSIZE;
	uint32_t id;
	if (!glink_try_take_their_intent(&glink_qrtr_intents, length, &id)) return EAGAIN;
	uint32_t header[4] = { GLINK_TX_DATA | (ADSP_QRTR_CID << 16), id, length, 0 };
	uint32_t bytes = sizeof(header) + length;
	uint8_t *packet = kalloc_data(bytes, Z_WAITOK);
	if (!packet) {
		glink_complete_their_intent(&glink_qrtr_intents, id, true);
		return ENOMEM;
	}
	memcpy(packet, header, sizeof(header));
	memcpy(packet + sizeof(header), data, length);
	bool sent = glink_q_write(glink_our_q, glink_our_q_size, &glink_tx_write_pos, packet, bytes);
	kfree_data(packet, bytes);
	if (!sent) glink_complete_their_intent(&glink_qrtr_intents, id, true);
	return sent ? 0 : EAGAIN;
}

static void glink_qrtr_announce_intents(void)
{
	static const uint32_t sizes[] = { 0x800, 0x800, 0x800, 0x800, 0x800, 0x2000, 0x2000, 0x2000, 0x4400, 0x4400 };
	for (unsigned i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
		uint32_t packet[4] = { GLINK_INTENT | (ADSP_QRTR_CID << 16), 1, sizes[i], i + 1 };
		glink_q_write(glink_our_q, glink_our_q_size, &glink_tx_write_pos, packet, sizeof(packet));
	}
}

#include "ace6_adsp_gpr.inc"
#include "fastrpc/ace6_adsp_fastrpc.inc"
#include "ace6_adsp_pmic.inc"

static void glink_poll_rx(void)
{
	uint32_t router_bytes = 0;
	bool attach_router = false;
	lck_mtx_lock(&glink_rx_lock);
	if (!glink_their_q || glink_qrtr_dispatching) {
		lck_mtx_unlock(&glink_rx_lock);
		return;
	}
	uint32_t r = 0, w = 0;
	smem_peek(glink_their_read_at, &r, 4);
	smem_peek(glink_their_write_at, &w, 4);
	unsigned frames = 0;
	for (; frames < 256 && r != w && r < glink_their_q_size &&
	    w < glink_their_q_size && ((r | w) & 7u) == 0; frames++) {
		uint32_t available = (w + glink_their_q_size - r) % glink_their_q_size;
		uint32_t w0 = glink_q_read32(glink_their_q, glink_their_q_size, r);
		uint32_t w1 = glink_q_read32(glink_their_q, glink_their_q_size, r + 4);
		uint16_t cmd = (uint16_t)w0, cid = (uint16_t)(w0 >> 16);
		bool gpr = cid != 0 && cid == glink_gpr_their_cid;
		bool router = cid != 0 && cid == qrtr_remote_cid;
		bool rpc = cid != 0 && cid == frpc_remote_cid;
		bool charger = cid != 0 && cid == pmic.remote;
		struct glink_intent_pool *intents = gpr ? &glink_gpr_intents : router ? &glink_qrtr_intents :
		    rpc ? &frpc_intents : charger ? &pmic.intents : NULL;
		uint32_t step = 8;
		if (cmd == GLINK_VERSION) {
			glink_send_cmd2(GLINK_VERSION_ACK, MIN(cid, 1), w1 & 1u);
		} else if (cmd == GLINK_OPEN) {
			uint32_t length = w1 & 0xffffu;
			step += roundup(length, 8);
			if (step > available) break;
			if (cid && (length == sizeof("adsp_apps") || length == sizeof("IPCRTR") ||
			    (pmic.wanted && length == sizeof(PMIC_CHANNEL)) ||
			    (frpc_enabled && length == sizeof(FRPC_CHAN)))) {
				char name[sizeof(FRPC_CHAN)] = {0};
				for (uint32_t i = 0; i < length; i++) {
					smem_peek(glink_their_q + ((r + 8 + i) % glink_their_q_size), &name[i], 1);
				}
				if (!gpr_closing && memcmp(name, "adsp_apps", sizeof("adsp_apps")) == 0 &&
				    glink_send_cmd2(GLINK_OPEN_ACK, cid, 0)) {
					glink_gpr_their_cid = cid;
					if (!glink_gpr_our_cid && glink_send_open(2, name)) glink_gpr_our_cid = 2;
				} else if (memcmp(name, "IPCRTR", sizeof("IPCRTR")) == 0 &&
				    glink_send_cmd2(GLINK_OPEN_ACK, cid, 0)) {
					qrtr_remote_cid = cid;
					if (!qrtr_open_sent) qrtr_open_sent = glink_send_open(ADSP_QRTR_CID, name);
				} else if (frpc_enabled && !frpc_stop_requested && !frpc_remote_cid &&
				    length == sizeof(FRPC_CHAN) && memcmp(name, FRPC_CHAN, length) == 0) {
					if (!glink_send_cmd2(GLINK_OPEN_ACK, cid, 0)) break;
					frpc_remote_cid = cid;
					frpc_wake_worker();
				} else if (pmic.wanted && !pmic.closing && length == sizeof(PMIC_CHANNEL) &&
				    memcmp(name, PMIC_CHANNEL, length) == 0 && (!pmic.remote || pmic.remote == cid)) {
					if (!glink_send_cmd2(GLINK_OPEN_ACK, cid, 0)) break;
					pmic.remote = cid;
				}
			}
		} else if (!gpr_closing && cmd == GLINK_OPEN_ACK && cid && cid == glink_gpr_our_cid) {
			if (!gpr_open_ack) glink_queue_intents(cid);
			gpr_open_ack = true;
		} else if (cmd == GLINK_OPEN_ACK && cid == ADSP_QRTR_CID) {
			if (!qrtr_open_ack) glink_qrtr_announce_intents();
			qrtr_open_ack = true;
		} else if (cmd == GLINK_OPEN_ACK && cid == FRPC_CID && frpc_open_sent) {
			frpc_open_ack = true;
			frpc_wake_worker();
		} else if (cmd == GLINK_OPEN_ACK && cid == PMIC_CID && pmic.open_sent && !pmic.closing) {
			pmic.opened = true;
		} else if (cmd == GLINK_CLOSE_ACK && cid == PMIC_CID && pmic.close_sent) {
			pmic.close_ack = true;
			pmic_finish_close();
		} else if (cmd == GLINK_CLOSE_ACK && cid == FRPC_CID) {
			frpc_close_ack = true;
		} else if (cmd == GLINK_CLOSE) {
			if (!glink_send_cmd2(GLINK_CLOSE_ACK, cid, 0)) break;
			if (gpr) {
				glink_gpr_their_cid = 0;
			}
			if (rpc) {
				frpc_remote_cid = 0;
				frpc_peer_closed = true;
				frpc_wake_worker();
			}
			if (router) {
				qrtr_ready = false;
				qrtr_remote_cid = 0;
			}
			if (charger) {
				pmic.remote = 0;
				pmic_begin_close();
				pmic_finish_close();
			}
		} else if (gpr_closing && cmd == GLINK_CLOSE_ACK && cid && cid == glink_gpr_our_cid) {
			gpr_close_ack = true;
		} else if (cmd == GLINK_INTENT) {
			if (w1 > (available - 8) / 8) break;
			step += w1 * 8;
			for (uint32_t i = 0; intents && i < w1; i++) {
				uint32_t size = glink_q_read32(glink_their_q, glink_their_q_size, r + 8 + 8 * i);
				uint32_t id = glink_q_read32(glink_their_q, glink_their_q_size, r + 12 + 8 * i);
				glink_add_their_intent(intents, id, size);
			}
			if (rpc) frpc_wake_worker();
		} else if (cmd == GLINK_RX_INTENT_REQ) {
			/* The graph's incoming events fit the eight resident 2 KiB intents. */
			if (rpc) frpc_intent_request(w1);
			else if (charger) {
				if (!pmic_intent_request(w1)) break;
			} else glink_send_cmd2(GLINK_RX_INTENT_REQ_ACK, cid, 0);
		} else if (cmd == GLINK_RX_DONE || cmd == GLINK_DONE_REUSE) {
			if (intents) glink_complete_their_intent(intents, w1, cmd == GLINK_DONE_REUSE);
			if (rpc && cmd == GLINK_DONE_REUSE) frpc_wake_worker();
		} else if (cmd == GLINK_TX_DATA || cmd == GLINK_TX_DATA_CONT) {
			if (available < 16) break;
			uint32_t chunk = glink_q_read32(glink_their_q, glink_their_q_size, r + 8);
			uint32_t left = glink_q_read32(glink_their_q, glink_their_q_size, r + 12);
			if (chunk > available - 16) break;
			step = 16 + roundup(chunk, 8);
			if (step > available) break;
			if (rpc) frpc_receive(cmd, w1, r, chunk, left);
			if (charger && !pmic_receive(cmd, w1, r, chunk, left)) break;
			if (gpr && w1 >= 1 && w1 <= 8) {
				if (cmd == GLINK_TX_DATA) {
					gpr_rx.used = 0;
					gpr_rx.intent = w1;
					gpr_rx.total = chunk <= GLINK_REASM_MAX && left <= GLINK_REASM_MAX - chunk ? chunk + left : 0;
				}
				if (gpr_rx.total && gpr_rx.intent == w1 && chunk <= gpr_rx.total - gpr_rx.used &&
				    left == gpr_rx.total - gpr_rx.used - chunk) {
					for (uint32_t i = 0; i < chunk; i++) {
						smem_peek(glink_their_q + ((r + 16 + i) % glink_their_q_size), &gpr_rx.data[gpr_rx.used + i], 1);
					}
					gpr_rx.used += chunk;
					if (!left) handle_incoming_gpr(gpr_rx.data, gpr_rx.used);
				}
				if (!left) {
					glink_send_cmd2(GLINK_DONE_REUSE, glink_gpr_our_cid, w1);
					gpr_rx.total = 0;
				}
			}
			if (router && w1 >= 1 && w1 <= 10) {
				if (cmd == GLINK_TX_DATA) {
					qrtr_rx.used = 0;
					qrtr_rx.intent = w1;
					qrtr_rx.total = chunk <= GLINK_QRTR_REASM_MAX && left <= GLINK_QRTR_REASM_MAX - chunk ? chunk + left : 0;
				}
				if (qrtr_rx.total && qrtr_rx.intent == w1 && chunk <= qrtr_rx.total - qrtr_rx.used &&
				    left == qrtr_rx.total - qrtr_rx.used - chunk) {
					for (uint32_t i = 0; i < chunk; i++) {
						smem_peek(glink_their_q + ((r + 16 + i) % glink_their_q_size), &qrtr_rx.data[qrtr_rx.used + i], 1);
					}
					qrtr_rx.used += chunk;
					if (!left) router_bytes = qrtr_rx.used;
				}
				if (!left) {
					glink_send_cmd2(GLINK_DONE_REUSE, ADSP_QRTR_CID, w1);
					qrtr_rx.total = 0;
				}
			}
		} else if (cmd == GLINK_READ_NOTIF) {
			/* This notice asks for a doorbell after the RX cursor advances. */
			smem_poke(glink_their_read_at, (r + step) % glink_their_q_size);
			ipcc_ring(IPCC_CLIENT_LPASS, IPCC_SIGNAL_GLINK);
		} else if (cmd != GLINK_VERSION_ACK && cmd != GLINK_CLOSE_ACK &&
		    cmd != GLINK_RX_INTENT_REQ_ACK && cmd != GLINK_SIGNALS) {
			/* Unknown command length. Stop rather than advancing into a payload. */
			adsp_hw_up = false;
			break;
		}
		r = (r + step) % glink_their_q_size;
		smem_poke(glink_their_read_at, r);
		if (qrtr_open_ack && qrtr_remote_cid && !qrtr_attached && glink_qrtr_intents.count) {
			qrtr_attached = true;
			qrtr_ready = true;
			attach_router = true;
		}
		if (attach_router || router_bytes) break;
		smem_peek(glink_their_write_at, &w, 4);
	}
	/* Keep delivery ordered across the ADSP worker and synchronous GPR polls.
	 * The RX gate also keeps the reassembly buffer owned until QRTR returns. */
	bool dispatch = attach_router || router_bytes;
	glink_qrtr_dispatching = dispatch;
	if (dispatch) {
		lck_mtx_unlock(&glink_rx_lock);
		if (attach_router) ace6_qrtr_attach_node(ACE6_ADSP_QRTR_NODE, glink_qrtr_send);
		if (router_bytes) ace6_qrtr_input(qrtr_rx.data, router_bytes);
		lck_mtx_lock(&glink_rx_lock);
		glink_qrtr_dispatching = false;
		smem_peek(glink_their_write_at, &w, 4);
	}
	/* A single IPCC indication can cover multiple frames in the shared ring. */
	if ((dispatch || frames == 256) && r != w && glink_rx_generation)
		glink_wake_rx(glink_rx_generation);
	lck_mtx_unlock(&glink_rx_lock);
}
bool
ace6_adsp_glink_open(vm_offset_t smem, vm_offset_t ipcc, uint32_t desc,
    uint32_t tx, uint32_t tx_size, uint32_t rx, uint32_t rx_size)
{
	if (!smem || !ipcc || !desc || !tx || !rx || ((desc | tx | rx | tx_size | rx_size) & 7u) ||
	    tx_size < 1024 || rx_size < 1024 || desc > SMEM_SIZE - 32 ||
	    tx > SMEM_SIZE || tx_size > SMEM_SIZE - tx || rx > SMEM_SIZE || rx_size > SMEM_SIZE - rx) {
		return false;
	}
	smem_base = (volatile uint8_t *)smem;
	ipcc_base = ipcc;
	glink_our_read_at = desc;
	glink_our_write_at = desc + 4;
	glink_their_read_at = desc + 8;
	glink_their_write_at = desc + 12;
	glink_our_q = tx;
	glink_our_q_size = tx_size;
	glink_their_q = rx;
	glink_their_q_size = rx_size;
	/* The verified PLQ110 cold boot has an initially empty local TX queue. */
	if (!smem_peek(glink_our_write_at, &glink_tx_write_pos, 4)) return false;
	bool started = glink_send_cmd2(GLINK_VERSION, 1, 1);
	adsp_hw_up = started;
	return started;
}

bool
ace6_adsp_glink_poll(void)
{
	if (adsp_hw_up) glink_poll_rx();
	return adsp_hw_up;
}

void
ace6_adsp_glink_abort(void)
{
	adsp_hw_up = false;
}

void
ace6_adsp_glink_close_gpr(void)
{
	/* The GPR clients have drained their senders. Other channels stay live. */
	gpr_closing = true;
	uint16_t cid = glink_gpr_our_cid;
	if (cid && adsp_hw_up) {
		bool sent = glink_send_cmd2(GLINK_CLOSE, cid, 0);
		uint64_t deadline = now_us() + 500000;
		while (sent && adsp_hw_up && (!gpr_close_ack || glink_gpr_their_cid) && now_us() < deadline) {
			glink_poll_rx();
			if (!gpr_close_ack || glink_gpr_their_cid) sleep_us(500);
		}
		say("adsp_apps close sent %u ack %u peer closed %u\n", sent, gpr_close_ack, glink_gpr_their_cid == 0);
	}
	glink_gpr_our_cid = 0;
	glink_gpr_their_cid = 0;
	gpr_open_ack = false;
}

bool
ace6_adsp_glink_qrtr_ready(void)
{
	return adsp_hw_up && qrtr_ready;
}

void
ace6_adsp_glink_close(void)
{
	adsp_hw_up = false;
	adsp_doorbell_unwatch();
	lck_mtx_lock(&glink_rx_lock);
	pmic.wanted = false;
	pmic_reset_channel();
	lck_mtx_unlock(&glink_rx_lock);
	qrtr_ready = false;
	if (qrtr_attached) ace6_qrtr_attach_node(ACE6_ADSP_QRTR_NODE, NULL);
	while (glink_gpr_intents.head) {
		glink_complete_their_intent(&glink_gpr_intents, glink_gpr_intents.head->id, false);
	}
	while (glink_qrtr_intents.head) {
		glink_complete_their_intent(&glink_qrtr_intents, glink_qrtr_intents.head->id, false);
	}
}
