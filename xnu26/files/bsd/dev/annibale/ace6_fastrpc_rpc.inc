/*
 * FastRPC wire layout and reverse-buffer codec adapted from iola1999's K90
 * HakiOS kernel (832b78b, 8df78e8), Apple Public Source License 2.0.
 */
#define ADSP_FASTRPC_SID_HI (UINT64_C(4) << 32)

#define ADSP_FASTRPC_ALIGN          128u
#define ADSP_FASTRPC_PAGE_SIZE      4096u
#define ADSP_FASTRPC_PAGE_MASK      4095ULL
#define ADSP_FASTRPC_FDLIST_MAX     16u
#define ADSP_FASTRPC_CRCLIST_MAX    64u

#define ADSP_FASTRPC_REMOTECTL_HANDLE 0u
#define ADSP_FASTRPC_INIT_HANDLE    1u
#define ADSP_FASTRPC_LISTENER_HANDLE 3u
#define ADSP_FASTRPC_REV_REMOTECTL  0u
#define ADSP_FASTRPC_REV_APPS_STD   0x10u

#define ADSP_FASTRPC_RMID_INIT_ATTACH        0u
#define ADSP_FASTRPC_REMOTECTL_OPEN          0u
#define ADSP_FASTRPC_LISTENER_REGISTER       2u
#define ADSP_FASTRPC_LISTENER_INIT2          3u
#define ADSP_FASTRPC_LISTENER_NEXT2          4u
#define ADSP_FASTRPC_LISTENER_GET_IN_BUFS2   5u

/* Qualcomm listener_android.c / adsp_listener_stub.c HLOS results. */
#define FRPC_AEE_EBADPARM     14
#define FRPC_AEE_EBADSIZE     77
#define FRPC_AEE_ENORPCMEMORY 104

/*
 * The root PD registers the adsp_default_listener1 skel (handle_invoke, 0xf0274540) in its static
 * module table under this exact URI only (adsp.b09 0xf02728b0 -> mod_table_register_static1
 * 0xf027e488). remotectl_open -> mod_table_open (0xf027e664) tries the static overrides, then
 * dlopen (URI file part, or "lib<name>_skel.so" for a bare name), then the static table; the
 * static lookup matches the string verbatim or, failing that, the canonical form of a parsed URI,
 * and parse_uri (0xf0282310) rejects names without "file://". A bare module name therefore never
 * resolves while no HLOS listener can serve dlopen: the DSP returns retval 0 with handle 0 and the
 * dlopen error code in out[0][1]. Upstream adsprpcd opens the same adsp_default_listener1_URI
 * (quic/fastrpc src/adsp_default_listener.c).
 * Method 2 of the opened handle runs adsp_default_listener_register() (fastrpc_kprocess.c:881,
 * 0xf0271524), which spawns the DSP listener thread; only that thread registers static handle 3
 * ("adsp_listener", 0xf027c040) and marks the listener live.
 */
#define ADSP_FASTRPC_LISTENER_MOD \
	"file:///libadsp_default_listener1_skel.so?adsp_default_listener1_skel_handle_invoke&_modver=1.0"
#define ADSP_FASTRPC_DLERR_MAX      128u

/*
 * fastrpc_msg.ctx carries the target PD in its low nibble (Linux fastrpc_invoke_send()).  INIT_ATTACH
 * of the sensors PD goes out as a kernel message with pid 0 (Linux fastrpc_init_attach() invokes
 * with kernel = true); pidA in its argument names the HLOS process the sessions belong to.
 */
#define ADSP_FASTRPC_CLIENT_ID      1
#define ADSP_FASTRPC_SNS_CLIENT_ID  2
#define ADSP_FASTRPC_ROOT_PD        0u
#define ADSP_FASTRPC_SENSORS_PD     2u

#define ADSP_FASTRPC_INVOKE_BUF_SZ  ACE6_FASTRPC_SLOT_BYTES
#define ADSP_FASTRPC_IO_MAX_BYTES   32768u
/* The first 32 KiB comes from next2, the remainder from one DMA invoke. */
#define ADSP_FASTRPC_REV_IN_MAX     (96u * 1024u)

#define ADSP_FASTRPC_SCALARS(method, in, out) \
	((((uint32_t)(method) & 0x1fu) << 24) | (((uint32_t)(in) & 0xffu) << 16) | (((uint32_t)(out) & 0xffu) << 8))
#define ADSP_SC_METHOD(sc)          (((sc) >> 24) & 0x1fu)
#define ADSP_SC_INBUFS(sc)          (((sc) >> 16) & 0xffu)
#define ADSP_SC_OUTBUFS(sc)         (((sc) >> 8) & 0xffu)
#define ADSP_SC_INHANDLES(sc)       (((sc) >> 4) & 0x0fu)
#define ADSP_SC_OUTHANDLES(sc)      ((sc) & 0x0fu)
#define ADSP_FASTRPC_MAX_ARGS       16u


struct fastrpc_wire_msg {
	int32_t  client_id;
	int32_t  tid;
	uint64_t ctx;
	uint32_t handle;
	uint32_t sc;
	uint64_t addr;
	uint64_t size;
};

/*
 * Leading 16 bytes of the reply. The root PD sends the 24-byte msm smq_invoke_rspv2
 * (ctx, retval, flags, early_wake_time, version); output arguments stay in the shared invoke
 * buffer and never travel inline (Linux fastrpc_put_args() takes them from the mapped invoke buffer).
 */
struct fastrpc_wire_rsp {
	uint64_t ctx;
	int32_t  retval;
	uint32_t flags;
};

struct fastrpc_remote_buf {
	uint64_t pv;
	uint64_t len;
};

struct fastrpc_invoke_buf {
	uint32_t num;
	uint32_t pgidx;
};

struct fastrpc_phy_page {
	uint64_t addr;
	uint64_t size;
};

struct apps_std_stat_wire {
	uint64_t tsz;
	uint64_t dev;
	uint64_t ino;
	uint32_t mode;
	uint32_t nlink;
	uint64_t rdev;
	uint64_t size;
	int64_t  atime;
	int64_t  atimensec;
	int64_t  mtime;
	int64_t  mtimensec;
	int64_t  ctime;
	int64_t  ctimensec;
};

_Static_assert(sizeof(struct fastrpc_wire_msg) == 40, "fastrpc_wire_msg size");
_Static_assert(sizeof(struct fastrpc_wire_rsp) == 16, "fastrpc_wire_rsp size");
_Static_assert(sizeof(struct apps_std_stat_wire) == 96, "apps_std_stat_wire size");

struct adsp_fastrpc_host_arg {
	const void *in_data;
	uint32_t    len;
};

struct adsp_fastrpc_rev_arg {
	uint8_t *pv;
	uint32_t len;
};

enum adsp_fastrpc_stage {
	FASTRPC_STAGE_IDLE = 0,
	FASTRPC_STAGE_WAIT_INIT_ROOT,
	FASTRPC_STAGE_WAIT_REMOTECTL_OPEN,
	FASTRPC_STAGE_WAIT_LISTENER_REGISTER,
	FASTRPC_STAGE_WAIT_LISTENER_INIT2,
	FASTRPC_STAGE_WAIT_LISTENER_NEXT2,
	FASTRPC_STAGE_WAIT_LISTENER_GET_IN_BUFS2,
	FASTRPC_STAGE_FAILED,
};

enum adsp_fastrpc_tx_pending {
	FASTRPC_TX_NONE = 0,
	FASTRPC_TX_ATTACH_ROOT,
	FASTRPC_TX_REMOTECTL_OPEN,
	FASTRPC_TX_LISTENER_REGISTER,
	FASTRPC_TX_LISTENER_INIT2,
	FASTRPC_TX_LISTENER_NEXT2,
	FASTRPC_TX_LISTENER_GET_IN_BUFS2,
};

/* One HLOS process attached to one PD: its invoke buffer, bring-up stage and listener state. */
struct adsp_fastrpc_sess {
	const char *name;
	uint32_t pd;
	int32_t  client_id;
	enum adsp_fastrpc_stage stage;
	enum adsp_fastrpc_tx_pending pending_tx;
	uint64_t pending_tx_since_us;
	uint64_t inflight_ctx;
	uint64_t inflight_sent_us;
	uint32_t init_attempts;
	uint64_t next_attempt_us;
	uint64_t buf_va;
	uint64_t buf_iova;
	uint32_t inflight_bytes;
	bool     buf_ready;
	uint32_t next2_out0_off;
	uint32_t next2_out1_off;
	uint32_t next2_out1_cap;
	uint32_t open_out_off;
	uint32_t open_err_off;
	uint32_t mod_handle;
	uint32_t prev_rev_ctx;
	int32_t  prev_rev_rc;
	uint32_t prev_outbufs_len;
	uint8_t *reverse_input;
	uint32_t reverse_size;
	uint32_t reverse_prefix;
	uint32_t reverse_handle;
	uint32_t reverse_sc;
	uint8_t  prev_outbufs[ADSP_FASTRPC_IO_MAX_BYTES];
};

static struct adsp_fastrpc_sess adsp_fastrpc_root = {
	.name = "root", .pd = ADSP_FASTRPC_ROOT_PD, .client_id = ADSP_FASTRPC_CLIENT_ID,
};
static struct adsp_fastrpc_sess adsp_fastrpc_sns = {
	.name = "sensors", .pd = ADSP_FASTRPC_SENSORS_PD, .client_id = ADSP_FASTRPC_SNS_CLIENT_ID,
};


static bool
frpc_reply_decode(const void *data, uint32_t size, struct fastrpc_wire_rsp *rsp)
{
	if (size != sizeof(*rsp) && size != 24) return false;
	memcpy(rsp, data, sizeof(*rsp));
	if (size == sizeof(*rsp)) rsp->flags = 0;
	/* EARLY_RESPONSE and USER_EARLY_SIGNAL do not transfer DMA ownership. */
	return rsp->ctx && (rsp->flags == 0 || rsp->flags == 3);
}

static uint32_t
adsp_fastrpc_align_up(uint32_t v, uint32_t align)
{
	return (v + align - 1u) & ~(align - 1u);
}

static bool
adsp_fastrpc_build_invoke(struct adsp_fastrpc_sess *s, uint32_t sc, const struct adsp_fastrpc_host_arg *args,
    uint32_t *out_offsets, uint32_t *pkt_size_out)
{
	uint32_t nscalars = ADSP_SC_INBUFS(sc) + ADSP_SC_OUTBUFS(sc) +
	    ADSP_SC_INHANDLES(sc) + ADSP_SC_OUTHANDLES(sc);
	uint32_t nbufs = ADSP_SC_INBUFS(sc) + ADSP_SC_OUTBUFS(sc);
	if (!s->buf_ready || s->inflight_ctx || nscalars > ADSP_FASTRPC_MAX_ARGS ||
	    nbufs != nscalars || (nbufs && !args)) {
		return false;
	}

	uint32_t metalen = nscalars * (uint32_t)(sizeof(struct fastrpc_remote_buf) +
	    sizeof(struct fastrpc_invoke_buf) + sizeof(struct fastrpc_phy_page)) +
	    ADSP_FASTRPC_FDLIST_MAX * 8u + ADSP_FASTRPC_CRCLIST_MAX * 4u + 4u;
	uint32_t cursor = adsp_fastrpc_align_up(metalen, ADSP_FASTRPC_ALIGN);
	uint32_t total_sz = cursor;
	for (uint32_t i = 0; i < nbufs; i++) {
		if (args[i].len > ADSP_FASTRPC_INVOKE_BUF_SZ) {
			return false;
		}
		if (args[i].len > 0) {
			total_sz = adsp_fastrpc_align_up(total_sz, ADSP_FASTRPC_ALIGN);
			if (total_sz + args[i].len > ADSP_FASTRPC_INVOKE_BUF_SZ) {
				return false;
			}
			total_sz += args[i].len;
		}
	}
	uint32_t aligned_pkt = adsp_fastrpc_align_up(total_sz, ADSP_FASTRPC_PAGE_SIZE);
	if (aligned_pkt > ADSP_FASTRPC_INVOKE_BUF_SZ) {
		return false;
	}

	uint8_t *base = (uint8_t *)(uintptr_t)s->buf_va;
	memset(base, 0, aligned_pkt);

	struct fastrpc_remote_buf *rpra = (struct fastrpc_remote_buf *)(uintptr_t)s->buf_va;
	struct fastrpc_invoke_buf *list = (struct fastrpc_invoke_buf *)(void *)(rpra + nscalars);
	struct fastrpc_phy_page *pages = (struct fastrpc_phy_page *)(void *)(list + nscalars);
	uint64_t sid_hi = ADSP_FASTRPC_SID_HI;

	for (uint32_t i = 0; i < nbufs; i++) {
		uint32_t len = args[i].len;
		rpra[i].len = len;
		list[i].num = len > 0 ? 1u : 0u;
		list[i].pgidx = i;
		if (out_offsets != NULL) {
			out_offsets[i] = 0;
		}
		if (len == 0) {
			continue;
		}
		cursor = adsp_fastrpc_align_up(cursor, ADSP_FASTRPC_ALIGN);
		uint64_t dma = sid_hi | (s->buf_iova + cursor);
		rpra[i].pv = dma;
		pages[i].addr = dma & ~ADSP_FASTRPC_PAGE_MASK;
		pages[i].size = (((dma & ADSP_FASTRPC_PAGE_MASK) + len + ADSP_FASTRPC_PAGE_MASK) &
		    ~ADSP_FASTRPC_PAGE_MASK);
		if (i < ADSP_SC_INBUFS(sc) && args[i].in_data != NULL) {
			memcpy(base + cursor, args[i].in_data, len);
		}
		if (out_offsets != NULL) {
			out_offsets[i] = cursor;
		}
		cursor += len;
	}

	frpc_cache(s->buf_va, aligned_pkt, true);
	*pkt_size_out = total_sz;
	return true;
}

/* The continuation shares the invoke slot with next2. Its prefix is held in AP memory. */
static bool
adsp_fastrpc_build_get_in_bufs2(struct adsp_fastrpc_sess *s, uint32_t *size)
{
	if (s->reverse_size <= s->reverse_prefix || s->reverse_size > ADSP_FASTRPC_REV_IN_MAX) return false;
	uint32_t remaining = s->reverse_size - s->reverse_prefix;
	uint32_t fields[] = { s->prev_rev_ctx, s->reverse_prefix, remaining };
	struct adsp_fastrpc_host_arg args[] = {
		{ fields, sizeof(fields) }, { NULL, 4u }, { NULL, remaining },
	};
	uint32_t offsets[3];
	uint32_t sc = ADSP_FASTRPC_SCALARS(ADSP_FASTRPC_LISTENER_GET_IN_BUFS2, 1, 2);
	if (!adsp_fastrpc_build_invoke(s, sc, args, offsets, size)) return false;
	s->next2_out0_off = offsets[1];
	s->next2_out1_off = offsets[2];
	return true;
}

#include "ace6_fastrpc_registry.inc"
#include "ace6_fastrpc_apps_std.inc"

static bool
adsp_sbuf_unpack(const uint8_t *inbufs, uint32_t in_len, uint32_t sc, struct adsp_fastrpc_rev_arg *pra,
    uint32_t *out_req_sz)
{
	uint32_t nin = ADSP_SC_INBUFS(sc);
	uint32_t nout = ADSP_SC_OUTBUFS(sc);
	if (nin + nout > ADSP_FASTRPC_MAX_ARGS || ADSP_SC_INHANDLES(sc) != 0 || ADSP_SC_OUTHANDLES(sc) != 0) {
		return false;
	}
	uint32_t pos = 0;
	for (uint32_t i = 0; i < nin; i++) {
		if (pos + 4u > in_len) {
			return false;
		}
		uint32_t len = 0;
		memcpy(&len, inbufs + pos, 4u);
		pos += 4u;
		pra[i].len = len;
		pra[i].pv = NULL;
		if (len > 0) {
			pos = (pos + 7u) & ~7u;
			if (pos > in_len || len > in_len - pos) {
				return false;
			}
			pra[i].pv = (uint8_t *)(uintptr_t)(inbufs + pos);
			pos += len;
		}
	}
	uint32_t out_total = 0;
	for (uint32_t i = 0; i < nout; i++) {
		if (pos + 4u > in_len) {
			return false;
		}
		uint32_t len = 0;
		memcpy(&len, inbufs + pos, 4u);
		pos += 4u;
		if (len > ADSP_FASTRPC_IO_MAX_BYTES) {
			return false;
		}
		pra[nin + i].len = len;
		pra[nin + i].pv = NULL;
		out_total += 4u;
		if (len > 0) {
			out_total = ((out_total + 7u) & ~7u) + len;
			if (out_total > ADSP_FASTRPC_IO_MAX_BYTES) {
				return false;
			}
		}
	}
	if (out_total > ADSP_FASTRPC_IO_MAX_BYTES) return false;
	*out_req_sz = out_total;
	return true;
}

static bool
adsp_sbuf_bind_outputs(uint8_t *outbufs, uint32_t out_cap, uint32_t nin, uint32_t nout,
    struct adsp_fastrpc_rev_arg *pra, uint32_t *out_len_used)
{
	uint32_t pos = 0;
	for (uint32_t i = 0; i < nout; i++) {
		uint32_t len = pra[nin + i].len;
		if (pos + 4u > out_cap) {
			return false;
		}
		memcpy(outbufs + pos, &len, 4u);
		pos += 4u;
		pra[nin + i].pv = NULL;
		if (len > 0) {
			pos = (pos + 7u) & ~7u;
			if (pos > out_cap || len > out_cap - pos) {
				return false;
			}
			pra[nin + i].pv = outbufs + pos;
			pos += len;
		}
	}
	*out_len_used = pos;
	return true;
}

static int32_t
adsp_fastrpc_handle_remotectl(uint32_t sc, struct adsp_fastrpc_rev_arg *pra)
{
	uint32_t op = ADSP_SC_METHOD(sc);
	uint32_t nin = ADSP_SC_INBUFS(sc);
	uint32_t nout = ADSP_SC_OUTBUFS(sc);

	if (op == 0u && nin == 2u && nout == 2u && pra[0].len >= 8u && pra[nin].len >= 8u) {
		uint32_t slen = 0;
		memcpy(&slen, pra[0].pv, 4u);
		if (!adsp_sbuf_str_ok(&pra[1], slen)) {
			return EINVAL;
		}
		const char *uri = (const char *)pra[1].pv;
		size_t uri_len = strlen(uri);
		int32_t h = 0, err = 0;
		if (strnstr(uri, "apps_std", uri_len) != NULL) {
			h = (int32_t)ADSP_FASTRPC_REV_APPS_STD;
		} else {
			err = ENOENT;
			adsp_fastrpc_log_missing("remotectl_open", uri, ENOENT);
		}
		memcpy(pra[nin].pv, &h, 4u);
		memcpy(pra[nin].pv + 4u, &err, 4u);
		return 0;
	}
	if (op == 1u && nin == 1u && nout == 2u && pra[nin].len >= 4u) {
		int32_t err = 0;
		memcpy(pra[nin].pv, &err, 4u);
		return 0;
	}
	return ENOSYS;
}

static int32_t
adsp_fastrpc_dispatch_rev(uint32_t handle, uint32_t sc, const uint8_t *inbufs, uint32_t in_len,
    uint8_t *outbufs, uint32_t out_cap, uint32_t *out_len_used)
{
	struct adsp_fastrpc_rev_arg pra[ADSP_FASTRPC_MAX_ARGS];
	uint32_t out_req = 0;
	*out_len_used = 0;
	memset(pra, 0, sizeof(pra));

	if (!adsp_sbuf_unpack(inbufs, in_len, sc, pra, &out_req)) {
		return EINVAL;
	}
	if (out_req > out_cap) return ENOMEM;
	memset(outbufs, 0, out_req);
	if (!adsp_sbuf_bind_outputs(outbufs, out_req, ADSP_SC_INBUFS(sc),
	    ADSP_SC_OUTBUFS(sc), pra, out_len_used)) return EINVAL;
	if (handle == ADSP_FASTRPC_REV_REMOTECTL) {
		return adsp_fastrpc_handle_remotectl(sc, pra);
	}
	if (handle == ADSP_FASTRPC_REV_APPS_STD) {
		return adsp_fastrpc_handle_apps_std(handle, sc, pra);
	}
	say("fastrpc: reverse handle %#x method %u not served -> ENOENT\n", handle, ADSP_SC_METHOD(sc));
	return ENOENT;
}
