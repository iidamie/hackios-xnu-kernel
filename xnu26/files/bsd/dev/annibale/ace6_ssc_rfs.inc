/*
 * Qualcomm ADSP remote filesystem transfer over internal QRTR. The option
 * and transfer layout follows iola1999's K90 TFTP service (af7b884, APSL 2.0).
 * Receive callbacks only copy datagrams. The FastRPC worker owns transfer
 * state and the private SSC file tree, shared with apps_std.
 */
#define RFS_NODE 5u
#define RFS_SERVICE 0x1000u
#define RFS_VERSION 1u
#define RFS_INSTANCE 2u
#define RFS_MAX_BLOCK 7168u
#define RFS_MAX_WINDOW 16u
#define RFS_SLOTS 8u
#define RFS_QUEUE_SLOTS 16u
#define RFS_IDLE_US 10000000ULL
#define RFS_HLOS "/mnt/vendor/persist/hlos_rfs/shared/sensors"
#define RFS_RW "/mnt/vendor/persist/rfs/msm/adsp/sensors"

enum rfs_opcode { RFS_RRQ = 1, RFS_WRQ, RFS_DATA, RFS_ACK, RFS_ERROR, RFS_OACK };
enum rfs_option { RFS_BLKSIZE, RFS_TIMEOUTMS, RFS_TSIZE, RFS_WSIZE, RFS_RSIZE, RFS_SEEK, RFS_OPTIONS };
static const char *const rfs_options[] = { "blksize", "timeoutms", "tsize", "wsize", "rsize", "seek" };

struct rfs_request {
	char path[FRPC_REG_PATH_MAX];
	uint32_t value[RFS_OPTIONS], mask;
};

struct rfs_transfer {
	uint32_t peer, bytes, allocation, cursor, end;
	uint32_t block, window, next, sent, window_end, final, ack;
	uint64_t expires;
	bool write, ack_pending, oack_pending, finished;
	uint8_t *data;
	struct rfs_request request;
};

static bool
rfs_parse(const uint8_t *packet, size_t bytes, struct rfs_request *request)
{
	const uint8_t *end = packet + bytes;
	const char *fields[2];
	for (unsigned i = 0; i < 2; i++) {
		const uint8_t *nul = memchr(packet, 0, (size_t)(end - packet));
		if (!nul || nul == packet) return false;
		fields[i] = (const char *)packet;
		packet = nul + 1;
	}
	if (strcmp(fields[1], "octet")) return false;
	bool writable;
	if (frpc_registry_path(fields[0], request->path, sizeof(request->path), &writable)) return false;
	while (packet < end) {
		const uint8_t *nul = memchr(packet, 0, (size_t)(end - packet));
		if (!nul || nul == packet || nul + 1 == end) return false;
		unsigned op = 0;
		while (op < RFS_OPTIONS && strcmp((const char *)packet, rfs_options[op])) op++;
		packet = nul + 1;
		nul = memchr(packet, 0, (size_t)(end - packet));
		if (!nul || nul == packet) return false;
		uint32_t n = 0;
		while (packet < nul) {
			uint32_t digit = (uint32_t)*packet++ - '0';
			if (digit > 9 || n > (UINT32_MAX - digit) / 10) return false;
			n = n * 10 + digit;
		}
		packet++;
		if (op < RFS_OPTIONS) {
			if (request->mask & (1u << op)) return false;
			request->value[op] = n;
			request->mask |= 1u << op;
		}
	}
	return (!(request->mask & (1u << RFS_BLKSIZE)) || request->value[RFS_BLKSIZE] >= 8) &&
	    (!(request->mask & (1u << RFS_WSIZE)) || request->value[RFS_WSIZE] != 0);
}

static int
rfs_path(const char *remote, bool write, char out[FRPC_REG_PATH_MAX])
{
	const char *rest = remote;
	const char *root = NULL;
	if (!strncmp(rest, "/readwrite/sensors/", 19)) {
		root = RFS_RW;
		rest += 18;
	} else if (write) {
		return EROFS;
	} else {
		if (!strncmp(rest, "/readonly/", 10)) rest += 9;
		if (!strncmp(rest, "/hlos_rfs/shared/sensors/", 25)) {
			root = RFS_HLOS;
			rest += 24;
		} else if (!strncmp(rest, "/hlos/sensors/", 14)) {
			root = RFS_HLOS;
			rest += 13;
		} else if (!strncmp(rest, "/vendor/etc/sensors/", 20) || !strncmp(rest, "/odm/etc/sensor/config/", 23)) {
			root = "";
		} else if (!strncmp(rest, "/sensors/", 9)) {
			root = RFS_HLOS;
			rest += 8;
		}
	}
	if (!root) return ENOENT;
	int n = snprintf(out, FRPC_REG_PATH_MAX, "%s%s", root, rest);
	return n < 0 || (uint32_t)n >= FRPC_REG_PATH_MAX ? ENAMETOOLONG : 0;
}

static uint32_t
rfs_oack(const struct rfs_transfer *s, uint8_t pkt[160])
{
	pkt[0] = 0;
	pkt[1] = RFS_OACK;
	uint32_t at = 2;
	for (unsigned i = 0; i < RFS_OPTIONS; i++) {
		if (!(s->request.mask & (1u << i))) continue;
		uint32_t value = s->request.value[i];
		if (i == RFS_BLKSIZE) value = s->block;
		if (i == RFS_WSIZE) value = s->window;
		if (i == RFS_TSIZE && !s->write) value = s->bytes;
		uint32_t key = (uint32_t)strlen(rfs_options[i]) + 1;
		memcpy(pkt + at, rfs_options[i], key);
		at += key;
		at += (uint32_t)snprintf((char *)pkt + at, 160u - at, "%u", value) + 1;
	}
	return at;
}

static void
rfs_release(struct rfs_transfer *s)
{
	if (s->allocation) kfree_data(s->data, s->allocation);
	memset(s, 0, sizeof(*s));
}

static int
rfs_begin(struct rfs_transfer *s, uint32_t peer, bool write, const struct rfs_request *request, uint64_t now)
{
	char local[FRPC_REG_PATH_MAX];
	int error = rfs_path(request->path, write, local);
	if (error) return error;
	uint64_t length = 0;
	if (write) {
		if (request->value[RFS_TSIZE] > FRPC_REG_FILE_MAX) return EFBIG;
		if (request->mask & ((1u << RFS_SEEK) | (1u << RFS_RSIZE))) return ENOTSUP;
		error = frpc_registry_parent(local);
		if (error) return error;
	} else {
		error = frpc_registry_load(local, &s->data, &length);
		if (error) return error;
		s->allocation = (uint32_t)length;
	}
	s->request = *request;
	strlcpy(s->request.path, local, sizeof(s->request.path));
	s->peer = peer;
	s->expires = now + RFS_IDLE_US;
	s->write = write;
	s->bytes = (uint32_t)length;
	s->block = request->value[RFS_BLKSIZE] ? MIN(request->value[RFS_BLKSIZE], RFS_MAX_BLOCK) : 512;
	s->window = request->value[RFS_WSIZE] ? MIN(request->value[RFS_WSIZE], RFS_MAX_WINDOW) : 1;
	s->cursor = MIN(request->value[RFS_SEEK], s->bytes);
	s->end = s->bytes;
	if (request->mask & (1u << RFS_RSIZE)) s->end = s->cursor + MIN(s->bytes - s->cursor, request->value[RFS_RSIZE]);
	s->next = 1;
	s->oack_pending = request->mask != 0;
	s->ack_pending = write && !s->oack_pending;
	if (!write && !s->oack_pending) s->window_end = 1;
	/* Block zero is reserved for negotiation on this transport. */
	if (!write && (s->end - s->cursor) / s->block >= UINT16_MAX) {
		rfs_release(s);
		return EFBIG;
	}
	return 0;
}

static int
rfs_write_block(struct rfs_transfer *s, uint32_t block, const uint8_t *data, uint32_t bytes)
{
	if (bytes > s->block || !block) return EINVAL;
	if (block != s->next || s->finished) {
		s->ack_pending = true;
		return 0;
	}
	if (s->bytes > FRPC_REG_FILE_MAX - bytes || (block == UINT16_MAX && bytes == s->block)) return EFBIG;
	uint32_t required = s->bytes + bytes;
	if (required > s->allocation) {
		uint32_t capacity = s->allocation ? s->allocation : 4096;
		while (capacity < required) capacity *= 2;
		uint8_t *resized = kalloc_data(capacity, Z_WAITOK);
		if (!resized) return ENOMEM;
		if (s->allocation) {
			memcpy(resized, s->data, s->bytes);
			kfree_data(s->data, s->allocation);
		}
		s->data = resized;
		s->allocation = capacity;
	}
	if (bytes) memcpy(s->data + s->bytes, data, bytes);
	s->bytes += bytes;
	s->next++;
	s->ack = block;
	s->ack_pending |= block % s->window == 0;
	if (bytes == s->block) return 0;
	if ((s->request.mask & (1u << RFS_TSIZE)) && s->request.value[RFS_TSIZE] &&
	    s->request.value[RFS_TSIZE] != s->bytes) return EINVAL;
	int error = frpc_registry_write(s->request.path, s->data, s->bytes, 0, false, true, true);
	if (!error) s->ack_pending = s->finished = true;
	return error;
}

static void
rfs_read_ack(struct rfs_transfer *s, uint32_t ack)
{
	if (s->finished || ack > s->sent || ack < s->ack) return;
	if (s->final && ack == s->final) {
		s->finished = true;
		return;
	}
	s->ack = ack;
	s->next = ack + 1;
	s->window_end = ack ? ack + s->window : s->window;
}


#ifndef ACE6_SSC_RFS_HOST_TEST
static LCK_MTX_DECLARE(rfs_queue_lock, &aadsp_lck_grp);
static struct rfs_message {
	uint32_t peer;
	uint32_t length;
	uint8_t data[4 + RFS_MAX_BLOCK];
} rfs_queue[RFS_QUEUE_SLOTS], rfs_work;
static unsigned rfs_read, rfs_tail, rfs_logged, rfs_announce_tries;
static uint64_t rfs_next_publish;
static struct rfs_transfer rfs_transfers[RFS_SLOTS];
static struct annibale_qrtr_port *rfs_port;
static uint8_t rfs_packet[4 + RFS_MAX_BLOCK];

static void
rfs_receive(void *ctx __unused, uint32_t node, uint32_t peer, const void *data, size_t len)
{
	if (node != RFS_NODE || !peer || len < 4 || len > sizeof(rfs_queue[0].data)) return;
	lck_mtx_lock(&rfs_queue_lock);
	unsigned next = (rfs_tail + 1) % RFS_QUEUE_SLOTS;
	if (next != rfs_read) {
		struct rfs_message *item = &rfs_queue[rfs_tail];
		item->peer = peer;
		item->length = (uint32_t)len;
		memcpy(item->data, data, len);
		rfs_tail = next;
		thread_wakeup((event_t)&frpc_worker_event);
	}
	lck_mtx_unlock(&rfs_queue_lock);
}

static void
rfs_error(uint32_t peer, int error)
{
	uint8_t code = error == ENOENT ? 1 : error == EROFS || error == EACCES ? 2 :
	    error == ENOSPC || error == EFBIG ? 3 : 4;
	const char *text = code == 1 ? "file not found" : code == 2 ? "access denied" :
	    code == 3 ? "no space" : "request failed";
	uint8_t packet[24] = { 0, RFS_ERROR, 0, code };
	size_t len = strlen(text) + 1;
	memcpy(packet + 4, text, len);
	(void)annibale_qrtr.send(rfs_port, RFS_NODE, peer, packet, len + 4);
}

static void
rfs_dispatch(const struct rfs_message *message, uint64_t now)
{
	const uint8_t *data = message->data;
	uint32_t code = (data[0] << 8) | data[1], block = (data[2] << 8) | data[3];
	struct rfs_transfer *slot = NULL, *available = NULL;
	for (unsigned i = 0; i < RFS_SLOTS; i++) {
		struct rfs_transfer *s = &rfs_transfers[i];
		if (s->peer == message->peer) slot = s;
		if (!s->peer && !available) available = s;
	}
	if (code == RFS_RRQ || code == RFS_WRQ) {
		struct rfs_request req = { 0 };
		if (!rfs_parse(data + 2, message->length - 2, &req)) {
			rfs_error(message->peer, EINVAL);
			return;
		}
		if (!slot) slot = available;
		if (!slot) {
			rfs_error(message->peer, ENOSPC);
			return;
		}
		rfs_release(slot);
		int error = rfs_begin(slot, message->peer, code == RFS_WRQ, &req, now);
		if (rfs_logged++ < 20)
			say("ssc-rfs: %s %s -> %d (%u bytes)\\n", code == RFS_WRQ ? "WRQ" : "RRQ", req.path, error, slot->bytes);
		if (error) rfs_error(message->peer, error);
		return;
	}
	if (!slot) return;
	slot->expires = now + RFS_IDLE_US;
	if (code == RFS_ACK && message->length == 4 && !slot->write && !slot->oack_pending) {
		rfs_read_ack(slot, block);
	} else if (code == RFS_DATA && slot->write && !slot->oack_pending) {
		int error = rfs_write_block(slot, block, data + 4, message->length - 4);
		if (error) {
			rfs_error(message->peer, error);
			rfs_release(slot);
		}
	} else if (code == RFS_ERROR) {
		rfs_release(slot);
	}
}

static void
rfs_pump(struct rfs_transfer *s, uint64_t now)
{
	if (!s->peer) return;
	if (now >= s->expires) {
		rfs_release(s);
		return;
	}
	if (s->oack_pending || s->ack_pending) {
		uint8_t packet[160] = { 0, RFS_ACK, (uint8_t)(s->ack >> 8), (uint8_t)s->ack };
		uint32_t bytes = s->oack_pending ? rfs_oack(s, packet) : 4;
		if (!annibale_qrtr.send(rfs_port, RFS_NODE, s->peer, packet, bytes)) {
			s->oack_pending = false;
			s->ack_pending = false;
		}
		return;
	}
	if (s->write || s->finished) return;
	while (s->next <= s->window_end && (!s->final || s->next <= s->final)) {
		uint32_t at = s->cursor + (s->next - 1) * s->block;
		uint32_t bytes = at < s->end ? MIN(s->block, s->end - at) : 0;
		rfs_packet[0] = 0;
		rfs_packet[1] = RFS_DATA;
		rfs_packet[2] = (uint8_t)(s->next >> 8);
		rfs_packet[3] = (uint8_t)s->next;
		if (bytes) memcpy(rfs_packet + 4, s->data + at, bytes);
		if (annibale_qrtr.send(rfs_port, RFS_NODE, s->peer, rfs_packet, bytes + 4)) break;
		if (bytes < s->block) s->final = s->next;
		if (s->next > s->sent) s->sent = s->next;
		s->next++;
	}
}

static void
rfs_tick(uint64_t now)
{
	if (!rfs_port) return;
	/* A HELLO or server announcement may have met an empty GLINK intent
	 * pool. Reannounce during ADSP start until its first request arrives. */
	if (rfs_next_publish && now >= rfs_next_publish && rfs_announce_tries < 8) {
		(void)annibale_qrtr_publish(rfs_port, RFS_SERVICE, RFS_VERSION, RFS_INSTANCE);
		rfs_next_publish = now + 2000000;
		rfs_announce_tries++;
	}
	for (unsigned i = 0; i < RFS_QUEUE_SLOTS; i++) {
		lck_mtx_lock(&rfs_queue_lock);
		if (rfs_read == rfs_tail) {
			lck_mtx_unlock(&rfs_queue_lock);
			break;
		}
		const struct rfs_message *item = &rfs_queue[rfs_read];
		rfs_work.peer = item->peer;
		rfs_work.length = item->length;
		memcpy(rfs_work.data, item->data, item->length);
		rfs_read = (rfs_read + 1) % RFS_QUEUE_SLOTS;
		lck_mtx_unlock(&rfs_queue_lock);
		rfs_next_publish = 0;
		rfs_dispatch(&rfs_work, now);
	}
	for (unsigned i = 0; i < RFS_SLOTS; i++) rfs_pump(&rfs_transfers[i], now);
}

static bool
rfs_start(void)
{
	rfs_port = annibale_qrtr.open(rfs_receive, NULL, NULL);
	if (!rfs_port) return false;
	rfs_next_publish = now_us() + 2000000;
	return annibale_qrtr_publish(rfs_port, RFS_SERVICE, RFS_VERSION, RFS_INSTANCE) == 0;
}

static void
rfs_stop(void)
{
	if (rfs_port) annibale_qrtr.close(rfs_port);
	rfs_port = NULL;
	for (unsigned i = 0; i < RFS_SLOTS; i++) rfs_release(&rfs_transfers[i]);
}
#endif
