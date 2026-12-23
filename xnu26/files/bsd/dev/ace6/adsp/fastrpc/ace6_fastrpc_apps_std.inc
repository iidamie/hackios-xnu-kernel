/*
 * apps_std dispatcher adapted from iola1999's K90 HakiOS kernel
 * (832b78b, 8df78e8), Apple Public Source License 2.0.
 * Each FastRPC listener owns an independent handle table.
 */
#define APPS_STD_OP_FOPEN           0u
#define APPS_STD_OP_FFLUSH          2u
#define APPS_STD_OP_FCLOSE          3u
#define APPS_STD_OP_FREAD           4u
#define APPS_STD_OP_FWRITE          5u
#define APPS_STD_OP_FTELL           8u
#define APPS_STD_OP_FSEEK           9u
#define APPS_STD_OP_FLEN            10u
#define APPS_STD_OP_REWIND          11u
#define APPS_STD_OP_FEOF            12u
#define APPS_STD_OP_FERROR          13u
#define APPS_STD_OP_CLEARERR        14u
#define APPS_STD_OP_PRINT_STRING    15u
#define APPS_STD_OP_GETENV          16u
#define APPS_STD_OP_FOPEN_WITH_ENV  19u
#define APPS_STD_OP_FILE_EXISTS     22u
#define APPS_STD_OP_FSYNC           23u
#define APPS_STD_OP_FREMOVE         24u
#define APPS_STD_OP_OPENDIR         26u
#define APPS_STD_OP_CLOSEDIR        27u
#define APPS_STD_OP_READDIR         28u
#define APPS_STD_OP_MKDIR           29u
#define APPS_STD_OP_EXT             31u
#define APPS_STD_EXT_STAT           31u
#define APPS_STD_EXT_FRENAME        33u
#define APPS_STD_EXT_FOPEN_ENV_FD   36u

#define APPS_STD_SEARCH_PATH        ";/vendor/lib/rfsa/adsp;/vendor/dsp;"
#define APPS_STD_SUBSYSTEM          "adsp"
#define APPS_STD_AEE_EBADPARM       ((int32_t)0x8000040e)
#define APPS_STD_PATH_MAX           256u
#define APPS_STD_READ_MAX           FRPC_REG_FILE_MAX
#define APPS_STD_WRITE_MAX          0x00100000u    /* 1 MiB buffered per open file */
#define APPS_STD_DIRENT_SIZE        264u           /* skel_method_8: ino + name[255] + bEOF */
#define APPS_STD_DIR_BASE           0x5d000000ULL
#define ADSP_FASTRPC_MAX_FDS        16u
#define ADSP_FASTRPC_FD_BASE        100
#define ADSP_FASTRPC_MAX_DIRS       4u
#define ADSP_FASTRPC_MISSING_LOGS   128u /* sns_registry drops groups of absent parts with stat+fremove each boot */

struct adsp_fastrpc_fd {
	bool           used;
	bool           writable;
	bool           append;
	bool           eof;
	uint8_t       *data;      /* read: snapshot; write: bytes not yet flushed */
	uint64_t       size;      /* read: file size; write: buffered bytes */
	uint64_t       pos;       /* read: position; write: bytes written so far */
	uint64_t       cap;
	char           local[APPS_STD_PATH_MAX];
};

/* A directory snapshot: records of { uint32 ino, uint8 namlen, name, NUL }. */
struct adsp_fastrpc_dir {
	bool      used;
	uint8_t  *blob;
	uint32_t  len;
	uint32_t  at;
};

static struct {
	struct adsp_fastrpc_fd fds[ADSP_FASTRPC_MAX_FDS];
	struct adsp_fastrpc_dir dirs[ADSP_FASTRPC_MAX_DIRS];
} apps_std_sessions[2];
static unsigned apps_std_session;
#define adsp_fastrpc_fds (apps_std_sessions[apps_std_session].fds)
#define adsp_fastrpc_dirs (apps_std_sessions[apps_std_session].dirs)
static uint32_t adsp_fastrpc_missing_logs;



/*
 * Path and attribute buffers of the request being served.  Only the FastRPC service thread runs
 * apps_std, one request at a time under its service lock, so they stay off its stack ahead of the
 * VFS calls.
 */
static struct {
	char abs[APPS_STD_PATH_MAX];      /* adsp_apps_std_map(): the absolute Android name */
	char local[APPS_STD_PATH_MAX];    /* data-volume path being opened or checked */
	char cand[APPS_STD_PATH_MAX];     /* a name built from the search list */
	char list[sizeof(APPS_STD_SEARCH_PATH)];
	struct apps_std_stat_wire st;
} adsp_apps_std_buf;

/* Resolve only paths in the private registry filesystem, including its writable persist tree. */
static int
adsp_apps_std_map(const char *name, char *local, size_t local_sz, bool *writable)
{
	return frpc_registry_path(name, local, local_sz, writable);
}

static void
adsp_fastrpc_log_missing(const char *op, const char *path, int32_t err)
{
	if (adsp_fastrpc_missing_logs < 12u) {
		adsp_fastrpc_missing_logs++;
		say("fastrpc: apps_std %s '%s' -> %d\n", op, path ? path : "(null)", err);
	}
}

static void
adsp_fastrpc_fd_release(struct adsp_fastrpc_fd *slot)
{
	if (slot->data != NULL && slot->cap > 0) {
		kfree_data(slot->data, (size_t)slot->cap);
	}
	memset(slot, 0, sizeof(*slot));
}

static void
adsp_fastrpc_close_all_fds(void)
{
	for (uint32_t i = 0; i < ADSP_FASTRPC_MAX_FDS; i++) {
		if (adsp_fastrpc_fds[i].used) {
			adsp_fastrpc_fd_release(&adsp_fastrpc_fds[i]);
		}
	}
	for (uint32_t i = 0; i < ADSP_FASTRPC_MAX_DIRS; i++) {
		if (adsp_fastrpc_dirs[i].used && adsp_fastrpc_dirs[i].blob != NULL) {
			kfree_data(adsp_fastrpc_dirs[i].blob, adsp_fastrpc_dirs[i].len);
		}
		memset(&adsp_fastrpc_dirs[i], 0, sizeof(adsp_fastrpc_dirs[i]));
	}
}

static struct adsp_fastrpc_fd *
adsp_fastrpc_fd_get(int32_t fd)
{
	if (fd < ADSP_FASTRPC_FD_BASE || fd >= (int32_t)(ADSP_FASTRPC_FD_BASE + ADSP_FASTRPC_MAX_FDS)) {
		return NULL;
	}
	struct adsp_fastrpc_fd *slot = &adsp_fastrpc_fds[fd - ADSP_FASTRPC_FD_BASE];
	return slot->used ? slot : NULL;
}

/* apps_std_fopen() for one candidate name. */
static int32_t
adsp_apps_std_fopen1(const char *name, const char *mode, int32_t *fd_out)
{
	char *local = adsp_apps_std_buf.local;
	bool writable = false, wr = (mode[0] == 'w' || mode[0] == 'a');
	int32_t err = adsp_apps_std_map(name, local, APPS_STD_PATH_MAX, &writable);
	uint32_t i;

	if (err != 0) {
		return err;
	}
	if (!mode[0] || (mode[0] != 'r' && !wr)) {
		return EINVAL;
	}
	if (strchr(mode, '+') != NULL) {
		/* Read/update of an existing file: no DSP image here asks for it. */
		return ENOTSUP;
	}
	for (i = 0; i < ADSP_FASTRPC_MAX_FDS && adsp_fastrpc_fds[i].used; i++) {
	}
	if (i == ADSP_FASTRPC_MAX_FDS) {
		return EMFILE;
	}
	struct adsp_fastrpc_fd *slot = &adsp_fastrpc_fds[i];
	if (wr) {
		if (!writable) {
			return EROFS;
		}
		err = frpc_registry_write(local, NULL, 0, 0, false, true, mode[0] == 'w');
		if (err == 0 && mode[0] == 'a') {
			struct apps_std_stat_wire stat = { 0 };
			err = frpc_registry_stat(local, &stat);
			if (err == 0) slot->pos = stat.size;
		}
	} else {
		err = frpc_registry_load(local, &slot->data, &slot->size);
		slot->cap = slot->data != NULL ? slot->size : 0;
	}
	if (err != 0) {
		return err;
	}
	slot->used = true;
	slot->writable = wr;
	slot->append = mode[0] == 'a';
	(void)strlcpy(slot->local, local, sizeof(slot->local));
	*fd_out = (int32_t)(ADSP_FASTRPC_FD_BASE + i);
	return 0;
}

/* fopen_from_dirlist() over the Android default list (the daemon has no ADSP_LIBRARY_PATH). */
static int32_t
adsp_apps_std_fopen_env(const char *env, const char *delim, const char *name, const char *mode,
    int32_t *fd_out)
{
	char *list = adsp_apps_std_buf.list, *cand = adsp_apps_std_buf.cand;
	size_t dlen = strlen(delim);
	int32_t err = ENOENT;

	if (strcmp(env, "ADSP_LIBRARY_PATH") != 0 && strcmp(env, "DSP_LIBRARY_PATH") != 0) {
		return APPS_STD_AEE_EBADPARM;
	}
	if (dlen == 0) {
		return APPS_STD_AEE_EBADPARM;
	}
	memcpy(list, APPS_STD_SEARCH_PATH, sizeof(APPS_STD_SEARCH_PATH));
	for (char *dir = list; dir != NULL;) {
		char *pos = strnstr(dir, delim, strlen(dir) + 1);
		if (pos != NULL) {
			*pos = '\0';
		}
		for (uint32_t pass = 0; pass < 2u; pass++) {
			int n = dir[0] == '\0' ? snprintf(cand, APPS_STD_PATH_MAX, "%s", name) :
			    (pass == 0 ? snprintf(cand, APPS_STD_PATH_MAX, "%s/%s/%s", dir, APPS_STD_SUBSYSTEM, name) :
			    snprintf(cand, APPS_STD_PATH_MAX, "%s/%s", dir, name));
			err = (n <= 0 || (size_t)n >= APPS_STD_PATH_MAX) ? ENAMETOOLONG : adsp_apps_std_fopen1(cand, mode, fd_out);
			if (err == 0) {
				return 0;
			}
		}
		dir = pos != NULL ? pos + dlen : NULL;
	}
	return err;
}

static int32_t
adsp_apps_std_flush(struct adsp_fastrpc_fd *slot)
{
	int32_t err = 0;

	if (slot->writable && slot->size > 0) {
		uint64_t offset = slot->append ? 0 : slot->pos - slot->size;
		err = frpc_registry_write(slot->local, slot->data, slot->size, offset, slot->append, false, false);
		/* A positional retry overwrites any prefix accepted before an error. */
		if (err == 0 || slot->append) {
			slot->size = 0;
		}
	}
	return err;
}

static int32_t
adsp_apps_std_fwrite(struct adsp_fastrpc_fd *slot, const uint8_t *buf, uint32_t len)
{
	if (!slot->writable) {
		return EBADF;
	}
	if (!len) return 0;
	if (!slot->append && slot->pos > (uint64_t)INT64_MAX - len) {
		return EFBIG;
	}
	if (slot->size + len > slot->cap) {
		uint64_t ncap = slot->cap == 0 ? 4096u : slot->cap;
		while (ncap < slot->size + len) {
			ncap *= 2u;
		}
		if (ncap > APPS_STD_WRITE_MAX) {
			int32_t err = adsp_apps_std_flush(slot);
			if (err != 0 || len > APPS_STD_WRITE_MAX) {
				return err != 0 ? err : EFBIG;
			}
			ncap = slot->cap >= len ? slot->cap : APPS_STD_WRITE_MAX;
		}
		if (ncap != slot->cap) {
			uint8_t *nb = (uint8_t *)kalloc_data((size_t)ncap, Z_WAITOK);
			if (nb == NULL) {
				return ENOMEM;
			}
			if (slot->data != NULL) {
				memcpy(nb, slot->data, (size_t)slot->size);
				kfree_data(slot->data, (size_t)slot->cap);
			}
			slot->data = nb;
			slot->cap = ncap;
		}
	}
	memcpy(slot->data + slot->size, buf, len);
	slot->size += len;
	slot->pos += len;
	return 0;
}

static bool
adsp_sbuf_str_ok(const struct adsp_fastrpc_rev_arg *arg, uint32_t expected_len)
{
	return expected_len > 0 && expected_len <= arg->len && arg->pv != NULL &&
	       memchr(arg->pv, '\0', expected_len) == arg->pv + expected_len - 1u;
}

/* A string argument i (>= 1) whose length is word w of the primary input. */
static const char *
adsp_sbuf_str(const struct adsp_fastrpc_rev_arg *pra, uint32_t i, uint32_t w)
{
	uint32_t len = 0;

	if (pra[0].len < (w + 1u) * 4u) {
		return NULL;
	}
	memcpy(&len, pra[0].pv + w * 4u, 4u);
	return adsp_sbuf_str_ok(&pra[i], len) ? (const char *)pra[i].pv : NULL;
}

/* stat through the search list (Android: fopen_with_env("ADSP_LIBRARY_PATH", ";") and fstat). */
static int32_t
adsp_apps_std_stat(const char *name, struct apps_std_stat_wire *st)
{
	char *cand = adsp_apps_std_buf.cand, *local = adsp_apps_std_buf.local, *list = adsp_apps_std_buf.list;
	bool writable = false;
	int32_t err = ENOENT;

	memset(st, 0, sizeof(*st));
	memcpy(list, APPS_STD_SEARCH_PATH, sizeof(APPS_STD_SEARCH_PATH));
	for (char *dir = list; dir != NULL && err != 0;) {
		char *pos = strchr(dir, ';');
		if (pos != NULL) {
			*pos = '\0';
		}
		for (uint32_t pass = 0; pass < 2u && err != 0; pass++) {
			int n = dir[0] == '\0' ? snprintf(cand, APPS_STD_PATH_MAX, "%s", name) :
			    (pass == 0 ? snprintf(cand, APPS_STD_PATH_MAX, "%s/%s/%s", dir, APPS_STD_SUBSYSTEM, name) :
			    snprintf(cand, APPS_STD_PATH_MAX, "%s/%s", dir, name));
			err = (n <= 0 || (size_t)n >= APPS_STD_PATH_MAX) ? ENAMETOOLONG :
			    adsp_apps_std_map(cand, local, APPS_STD_PATH_MAX, &writable);
			if (err == 0) {
				err = frpc_registry_stat(local, st);
			}
		}
		dir = pos != NULL ? pos + 1 : NULL;
	}
	return err;
}

static int32_t
adsp_apps_std_dir_op(uint32_t op, struct adsp_fastrpc_rev_arg *pra, uint32_t nin, uint32_t nout)
{
	if (op == APPS_STD_OP_OPENDIR ? (nin != 2 || nout != 1) :
	    (nin != 1 || nout != (op == APPS_STD_OP_READDIR))) return EINVAL;
	if (op == APPS_STD_OP_OPENDIR) {
		const char *name = adsp_sbuf_str(pra, 1u, 0u);
		char *local = adsp_apps_std_buf.local;
		bool writable = false;
		uint32_t i;
		if (name == NULL || pra[nin].len < 8u) {
			return EINVAL;
		}
		for (i = 0; i < ADSP_FASTRPC_MAX_DIRS && adsp_fastrpc_dirs[i].used; i++) {
		}
		int32_t err = i == ADSP_FASTRPC_MAX_DIRS ? EMFILE : adsp_apps_std_map(name, local, APPS_STD_PATH_MAX, &writable);
		if (err == 0) {
			err = frpc_registry_listdir(local, &adsp_fastrpc_dirs[i].blob, &adsp_fastrpc_dirs[i].len);
		}
		if (err != 0) {
			adsp_fastrpc_log_missing("opendir", name, err);
			return err;
		}
		adsp_fastrpc_dirs[i].used = true;
		adsp_fastrpc_dirs[i].at = 0;
		uint64_t h = APPS_STD_DIR_BASE + i;
		memcpy(pra[nin].pv, &h, 8u);
		say("fastrpc: apps_std opendir '%s' (%u B of entries)\n", name, adsp_fastrpc_dirs[i].len);
		return 0;
	}
	uint64_t h = 0;
	if (pra[0].len < 8u) {
		return EINVAL;
	}
	memcpy(&h, pra[0].pv, 8u);
	if (h < APPS_STD_DIR_BASE || h >= APPS_STD_DIR_BASE + ADSP_FASTRPC_MAX_DIRS ||
	    !adsp_fastrpc_dirs[h - APPS_STD_DIR_BASE].used) {
		return EINVAL;
	}
	struct adsp_fastrpc_dir *d = &adsp_fastrpc_dirs[h - APPS_STD_DIR_BASE];
	if (op == APPS_STD_OP_CLOSEDIR) {
		if (d->blob != NULL) {
			kfree_data(d->blob, d->len);
		}
		memset(d, 0, sizeof(*d));
		return 0;
	}
	if (pra[nin].len < APPS_STD_DIRENT_SIZE) {
		return EINVAL;
	}
	int32_t b_eof = 1;
	if (d->at + 6u <= d->len) {
		uint8_t namlen = d->blob[d->at + 4u];
		memcpy(pra[nin].pv, d->blob + d->at, 4u);
		memcpy(pra[nin].pv + 4u, d->blob + d->at + 5u, namlen < 254u ? namlen : 254u);
		d->at += 6u + namlen;
		b_eof = 0;
	}
	memcpy(pra[nin].pv + 260u, &b_eof, 4u);
	return 0;
}

/*
 * fopen_with_env_fd: a name found nowhere on the search list gets the native ENOENT.  Handing out
 * an existing file needs a FASTRPC_MAP_FD mapping into the DSP, which this side has not got yet.
 */
static int32_t
adsp_apps_std_fopen_env_fd(uint32_t handle, struct adsp_fastrpc_rev_arg *pra, uint32_t nin, uint32_t nout)
{
	const char *var = adsp_sbuf_str(pra, 1u, 1u), *name = adsp_sbuf_str(pra, 3u, 3u);
	int32_t err;

	if (nin != 5u || nout != 1u || pra[nin].len < 8u || var == NULL || name == NULL ||
	    adsp_sbuf_str(pra, 2u, 2u) == NULL || adsp_sbuf_str(pra, 4u, 4u) == NULL) {
		return EINVAL;
	}
	err = (strcmp(var, "ADSP_LIBRARY_PATH") != 0 && strcmp(var, "DSP_LIBRARY_PATH") != 0) ?
	    APPS_STD_AEE_EBADPARM : adsp_apps_std_stat(name, &adsp_apps_std_buf.st);
	if (err == 0) {
		say("fastrpc: apps_std handle %#x fopen_with_env_fd '%s' exists, fd mapping not served -> ENOSYS\n",
		    handle, name);
		return ENOSYS;
	}
	adsp_fastrpc_log_missing("fopen_with_env_fd", name, err);
	return err;
}

/* Name-based methods: fopen, fopen_with_env, fileExists, fremove, mkdir, stat. */
static int32_t
adsp_apps_std_name_op(uint32_t op, struct adsp_fastrpc_rev_arg *pra, uint32_t nin, uint32_t nout)
{
	if (op == APPS_STD_OP_FOPEN || op == APPS_STD_OP_FOPEN_WITH_ENV) {
		bool env = (op == APPS_STD_OP_FOPEN_WITH_ENV);
		const char *name = adsp_sbuf_str(pra, env ? 3u : 1u, env ? 2u : 0u);
		const char *mode = adsp_sbuf_str(pra, env ? 4u : 2u, env ? 3u : 1u);
		const char *var = env ? adsp_sbuf_str(pra, 1u, 0u) : "";
		const char *delim = env ? adsp_sbuf_str(pra, 2u, 1u) : "";
		int32_t fd = -1, err;
		if (nin != (env ? 5u : 3u) || nout != 1u || pra[nin].len < 4u || name == NULL || mode == NULL ||
		    var == NULL || delim == NULL) {
			return EINVAL;
		}
		err = env ? adsp_apps_std_fopen_env(var, delim, name, mode, &fd) : adsp_apps_std_fopen1(name, mode, &fd);
		if (err != 0) {
			adsp_fastrpc_log_missing(env ? var : "fopen", name, err);
			return err;
		}
		memcpy(pra[nin].pv, &fd, 4u);
		return 0;
	}
	const char *name = adsp_sbuf_str(pra, 1u, op == APPS_STD_OP_EXT ? 1u : 0u);
	char *local = adsp_apps_std_buf.local;
	bool writable = false;
	int32_t err;
	if (name == NULL || nin != 2u) {
		return EINVAL;
	}
	if (op == APPS_STD_OP_EXT) {
		if (nout != 1u || pra[nin].len < sizeof(struct apps_std_stat_wire)) {
			return EINVAL;
		}
		err = adsp_apps_std_stat(name, &adsp_apps_std_buf.st);
		if (err == 0) {
			memcpy(pra[nin].pv, &adsp_apps_std_buf.st, sizeof(adsp_apps_std_buf.st));
		} else {
			adsp_fastrpc_log_missing("stat", name, err);
		}
		return err;
	}
	err = adsp_apps_std_map(name, local, APPS_STD_PATH_MAX, &writable);
	if (op == APPS_STD_OP_FILE_EXISTS) {
		if (nout != 1u || pra[nin].len < 1u) {
			return EINVAL;
		}
		pra[nin].pv[0] = (err == 0 && frpc_registry_stat(local, &adsp_apps_std_buf.st) == 0) ? 1u : 0u;
		return 0;
	}
	if (err == 0 && !writable) {
		err = EROFS;
	}
	if (err == 0 && op == APPS_STD_OP_FREMOVE) {
		err = frpc_registry_unlink(local);
	} else if (err == 0) {
		err = frpc_registry_mkdir(local);
	}
	if (err != 0) {
		adsp_fastrpc_log_missing(op == APPS_STD_OP_FREMOVE ? "fremove" : "mkdir", name, err);
	}
	return err;
}

static int32_t
adsp_apps_std_rename(struct adsp_fastrpc_rev_arg *pra, uint32_t nin, uint32_t nout)
{
	if (nin != 3u || nout != 0) return EINVAL;
	const char *old = adsp_sbuf_str(pra, 1u, 1u), *new = adsp_sbuf_str(pra, 2u, 2u);
	if (!old || !new) return EINVAL;
	char old_path[APPS_STD_PATH_MAX], new_path[APPS_STD_PATH_MAX];
	bool old_writable, new_writable;
	int error = adsp_apps_std_map(old, old_path, sizeof(old_path), &old_writable);
	if (!error) error = adsp_apps_std_map(new, new_path, sizeof(new_path), &new_writable);
	if (error) return error;
	if (!old_writable || !new_writable) return EROFS;
	for (unsigned session = 0; session < 2; session++) {
		for (unsigned i = 0; i < ADSP_FASTRPC_MAX_FDS; i++) {
			const struct adsp_fastrpc_fd *slot = &apps_std_sessions[session].fds[i];
			if (slot->used && slot->writable && (!strcmp(slot->local, old_path) || !strcmp(slot->local, new_path)))
				return EBUSY;
		}
	}
	return frpc_registry_rename(old_path, new_path);
}

static int32_t
adsp_fastrpc_handle_apps_std(uint32_t handle, uint32_t sc, struct adsp_fastrpc_rev_arg *pra)
{
	uint32_t nin = ADSP_SC_INBUFS(sc);
	uint32_t nout = ADSP_SC_OUTBUFS(sc);
	uint32_t op = ADSP_SC_METHOD(sc);
	uint32_t mid = op;

	if (op == APPS_STD_OP_EXT && nin >= 1u && pra[0].len >= 4u) {
		memcpy(&mid, pra[0].pv, 4u);
	}
	switch (op) {
	case APPS_STD_OP_FOPEN:
	case APPS_STD_OP_FOPEN_WITH_ENV:
	case APPS_STD_OP_FILE_EXISTS:
	case APPS_STD_OP_FREMOVE:
	case APPS_STD_OP_MKDIR:
		return adsp_apps_std_name_op(op, pra, nin, nout);
	case APPS_STD_OP_OPENDIR:
	case APPS_STD_OP_CLOSEDIR:
	case APPS_STD_OP_READDIR:
		return adsp_apps_std_dir_op(op, pra, nin, nout);
	case APPS_STD_OP_EXT:
		if (mid == APPS_STD_EXT_STAT) {
			return adsp_apps_std_name_op(op, pra, nin, nout);
		}
		if (mid == APPS_STD_EXT_FRENAME) return adsp_apps_std_rename(pra, nin, nout);
		if (mid == APPS_STD_EXT_FOPEN_ENV_FD) {
			return adsp_apps_std_fopen_env_fd(handle, pra, nin, nout);
		}
		break;
	case APPS_STD_OP_PRINT_STRING: {
		const char *s = nin == 2u ? adsp_sbuf_str(pra, 1u, 0u) : NULL;
		if (s == NULL) {
			return EINVAL;
		}
		say("fastrpc: dsp print: %.160s\n", s);
		return 0;
	}
	case APPS_STD_OP_GETENV: {
		const char *var = nin == 2u ? adsp_sbuf_str(pra, 1u, 0u) : NULL;
		if (var == NULL || nout != 2u) {
			return EINVAL;
		}
		/* The daemons run without ADSP_LIBRARY_PATH / DSP_LIBRARY_PATH or any other DSP variable. */
		adsp_fastrpc_log_missing("getenv", var, -1);
		return -1;
	}
	default:
		break;
	}
	if (op > APPS_STD_OP_CLEARERR && op != APPS_STD_OP_FSYNC) {
		say("fastrpc: apps_std handle %#x method %u (ext %u) in=%u out=%u not served -> ENOSYS\n",
		    handle, op, mid, nin, nout);
		return ENOSYS;
	}

	/* FILE methods: the handle is the first primary word. */
	int32_t fd = 0;
	if (nin < 1u || pra[0].len < 4u) {
		return EINVAL;
	}
	memcpy(&fd, pra[0].pv, 4u);
	struct adsp_fastrpc_fd *slot = adsp_fastrpc_fd_get(fd);
	if (slot == NULL) {
		return EBADF;
	}
	int32_t outv = 0, err = 0;
	switch (op) {
	case APPS_STD_OP_FCLOSE:
		err = adsp_apps_std_flush(slot);
		adsp_fastrpc_fd_release(slot);
		return err;
	case APPS_STD_OP_FFLUSH:
	case APPS_STD_OP_FSYNC:
		return adsp_apps_std_flush(slot);
	case APPS_STD_OP_REWIND:
	case APPS_STD_OP_CLEARERR:
		if (op == APPS_STD_OP_REWIND && !slot->writable) {
			slot->pos = 0;
		}
		slot->eof = false;
		return 0;
	case APPS_STD_OP_FREAD: {
		uint32_t want = 0;
		if (nout != 2u || pra[0].len < 8u || pra[nin].len < 8u) {
			return EINVAL;
		}
		memcpy(&want, pra[0].pv + 4u, 4u);
		if (want > pra[nin + 1u].len || slot->writable) {
			return slot->writable ? EBADF : EINVAL;
		}
		uint64_t avail = slot->pos < slot->size ? slot->size - slot->pos : 0ULL;
		uint32_t take = (uint32_t)(avail < want ? avail : want);
		if (take > 0) {
			memcpy(pra[nin + 1u].pv, slot->data + slot->pos, take);
			slot->pos += take;
		}
		slot->eof = take < want;
		outv = slot->eof ? 1 : 0;
		memcpy(pra[nin].pv, &take, 4u);
		memcpy(pra[nin].pv + 4u, &outv, 4u);
		return 0;
	}
	case APPS_STD_OP_FWRITE: {
		uint32_t len = 0;
		if (nin != 2u || nout != 1u || pra[0].len < 8u || pra[nin].len < 8u) {
			return EINVAL;
		}
		memcpy(&len, pra[0].pv + 4u, 4u);
		if (len > pra[1].len || (len > 0 && pra[1].pv == NULL)) {
			return EINVAL;
		}
		if ((err = adsp_apps_std_fwrite(slot, pra[1].pv, len)) != 0) {
			return err;
		}
		memcpy(pra[nin].pv, &len, 4u);
		memcpy(pra[nin].pv + 4u, &outv, 4u);
		return 0;
	}
	case APPS_STD_OP_FLEN: {
		uint64_t len = slot->writable ? slot->pos : slot->size;
		if (nout != 1u || pra[nin].len < 8u) {
			return EINVAL;
		}
		memcpy(pra[nin].pv, &len, 8u);
		return 0;
	}
	case APPS_STD_OP_FTELL:
	case APPS_STD_OP_FEOF:
	case APPS_STD_OP_FERROR:
		if (nout != 1u || pra[nin].len < 4u) {
			return EINVAL;
		}
		outv = op == APPS_STD_OP_FTELL ? (int32_t)slot->pos : (op == APPS_STD_OP_FEOF ? (slot->eof ? 1 : 0) : 0);
		memcpy(pra[nin].pv, &outv, 4u);
		return 0;
	case APPS_STD_OP_FSEEK: {
		int32_t off = 0, whence = 0;
		if (pra[0].len < 12u) {
			return EINVAL;
		}
		memcpy(&off, pra[0].pv + 4u, 4u);
		memcpy(&whence, pra[0].pv + 8u, 4u);
		int64_t base = whence == 0 ? 0 : (whence == 1 ? (int64_t)slot->pos :
		    (whence == 2 ? (int64_t)(slot->writable ? slot->pos : slot->size) : -1));
		if (base < 0 || (off > 0 && base > INT64_MAX - off) || base + off < 0 ||
		    (slot->writable && base + off != (int64_t)slot->pos)) {
			return EINVAL;
		}
		slot->pos = (uint64_t)(base + off);
		slot->eof = false;
		return 0;
	}
	default:
		say("fastrpc: apps_std handle %#x method %u in=%u out=%u not served -> ENOSYS\n", handle, op, nin, nout);
		return ENOSYS;
	}
}
