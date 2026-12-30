/*
 * Tests of the APFS write path's pieces on the build machine, against images that apfsck (apfsprogs) then judges.
 *
 *   apfs-wtest commit IMAGE [N] N transactions (1) that change nothing: the checkpoint machinery alone
 *   apfs-wtest queues IMAGE     deferred frees across all chunks of a sparse 16 GiB test image
 *   apfs-wtest mkdirs IMAGE N   N directories (and as many empty files) made under the root, one transaction
 *   apfs-wtest files IMAGE N SEED  N files of random sizes written (some appended to, some overwritten in the middle),
 *                               every third one removed after, over several transactions; each kept file's contents
 *                               into DIR (IMAGE.expect/NAME) for the comparison with what the reader reads
 *   apfs-wtest ops IMAGE N SEED [PER]  N random operations against a model in memory (mkdir, create, write anywhere,
 *                               truncate either way, rename -- over an existing name too --, unlink, rmdir, symlink,
 *                               setxattr, removexattr, chmod), a commit every PER (10); then what the model says the
 *                               volume holds into IMAGE.census (as apfs-tool census prints it) and IMAGE.xattrs
 *   apfs-wtest ops2 IMAGE N SEED [PER]  the same against a model of inodes and names apart: hard links, renames over
 *                               and swaps, xattrs long enough for a stream of their own, copies (clonefile's),
 *                               files removed while "open" (orphans) and purged later; the contents and attributes
 *                               read back through the writer's own reading at the end, then IMAGE.census and
 *                               IMAGE.xattrs as for ops
 *   apfs-wtest repack IMAGE     every B-tree node of the image taken apart and put together again
 *                               (apfs_enode_load / apfs_enode_store), its checksum made anew, written back in place:
 *                               apfsck must find the image as sound as before
 *   apfs-wtest purge-stats IMAGE                   timed marks, scope and direct eviction
 *   apfs-wtest evict IMAGE [--keep-evicted]          mark, reclaim, recover and backfill a local file
 *   apfs-wtest dataless-ranges IMAGE [--keep-partial]  check range backfill, sparse source, failure and reopen
 *   apfs-wtest dataless IMAGE   check staging, partial backfill, publication and reopen
 *   apfs-wtest dataless-dir IMAGE [--keep-placeholders]  check in-place directory backfill and reopen
 *   apfs-wtest dir-stats IMAGE  check maintained FPFS totals and generation across mutations and reopen
 *   apfs-wtest sync-root IMAGE  register nested sync roots, rename and clear them, then reopen the volume
 *
 * Built by tools/apfs/build-wtest.sh from the kernel's own files.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif

#include "apfs_format.h"
#include "apfs_lib.h"
#include "apfs_node.h"
#include "apfs_w.h"
#include "apfs_fsw.h"

#define BS 4096

static uint32_t
rd32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void
seal(uint8_t *blk)
{
	uint64_t sum = apfs_fletcher64(blk + 8, BS - 8);

	memcpy(blk, &sum, 8);
}

/* The key and value sizes of a fixed-size tree, by its subtype; 0 for a tree of variable sizes */
static void
fixed_sizes(uint32_t subtype, uint32_t *ks, uint32_t *vs)
{
	*ks = *vs = 0;
	switch (subtype) {
	case APFS_OBJECT_TYPE_OMAP:
		*ks = 16;
		*vs = 16;
		break;
	case APFS_OBJECT_TYPE_SPACEMAN_FREE_QUEUE:
		*ks = 16;
		*vs = 8;
		break;
	}
}

static int
cmd_repack(const char *path)
{
	int fd = open(path, O_RDWR);
	uint8_t blk[BS], again[BS], data[BS], data2[BS];
	uint64_t nodes = 0, changed = 0, failed = 0;
	off_t size;

	if (fd < 0) {
		perror(path);
		return 1;
	}
	size = lseek(fd, 0, SEEK_END);
	for (off_t at = 0; at + BS <= size; at += BS) {
		struct apfs_enode n, m;
		uint32_t type, subtype, ks, vs;

		if (pread(fd, blk, BS, at) != BS) {
			perror("read");
			return 1;
		}
		if (!apfs_checksum_ok(blk, BS)) {
			continue;
		}
		type = rd32(blk + 24) & APFS_OBJECT_TYPE_MASK;
		subtype = rd32(blk + 28);
		if (type != APFS_OBJECT_TYPE_BTREE && type != APFS_OBJECT_TYPE_BTREE_NODE) {
			continue;
		}
		fixed_sizes(subtype, &ks, &vs);
		if (apfs_enode_load(&n, data, blk, BS, ks, vs) != 0) {
			printf("block %lld: does not load\n", (long long)(at / BS));
			failed++;
			continue;
		}
		nodes++;
		memcpy(again, blk, BS);
		if (apfs_enode_store(&n, again) != 0) {
			printf("block %lld: does not store\n", (long long)(at / BS));
			failed++;
			continue;
		}
		seal(again);
		/* what was stored loads back as the same records */
		if (apfs_enode_load(&m, data2, again, BS, ks, vs) != 0 || m.nrec != n.nrec) {
			printf("block %lld: stored, does not load back the same\n", (long long)(at / BS));
			failed++;
			continue;
		}
		for (uint32_t i = 0; i < n.nrec; i++) {
			if (m.rec[i].klen != n.rec[i].klen || m.rec[i].vlen != n.rec[i].vlen || m.rec[i].ghost != n.rec[i].ghost ||
			    memcmp(apfs_enode_key(&m, i), apfs_enode_key(&n, i), n.rec[i].klen) != 0 ||
			    memcmp(apfs_enode_val(&m, i), apfs_enode_val(&n, i), n.rec[i].vlen) != 0) {
				printf("block %lld: record %u differs after a round trip\n", (long long)(at / BS), i);
				failed++;
				break;
			}
		}
		if (memcmp(again, blk, BS) != 0) {
			changed++;
			if (pwrite(fd, again, BS, at) != BS) {
				perror("write");
				return 1;
			}
		}
	}
	close(fd);
	printf("repack: %llu nodes, %llu written back changed, %llu failed\n", (unsigned long long)nodes,
	    (unsigned long long)changed, (unsigned long long)failed);
	return failed != 0;
}

static int fd_dev;

static int
dev_read(void *ctx, uint64_t off, void *buf, size_t len)
{
	(void)ctx;
	return pread(fd_dev, buf, len, (off_t)off) == (ssize_t)len ? 0 : EIO;
}

static int
dev_write(void *ctx, uint64_t off, const void *buf, size_t len)
{
	(void)ctx;
	return pwrite(fd_dev, buf, len, (off_t)off) == (ssize_t)len ? 0 : EIO;
}

static int
open_w(const char *path, struct apfs_w *w)
{
	struct apfs_dev dev = { .ctx = NULL, .read = dev_read, .write = dev_write };
	int err;

	if ((fd_dev = open(path, O_RDWR)) < 0) {
		perror(path);
		return 1;
	}
	dev.size = (uint64_t)lseek(fd_dev, 0, SEEK_END);
	if ((err = apfs_w_open(w, &dev)) != 0) {
		fprintf(stderr, "apfs_w_open: %d (%s)\n", err, w->why ? w->why : "");
		return 1;
	}
	return 0;
}

static int
cmd_queues(const char *path)
{
	static struct apfs_w w;
	if (open_w(path, &w) != 0) return 1;
	uint64_t space = apfs_w_space(&w);
	apfs_w_set_deferred(&w, true);
	for (int i = 0; i < 8; i++) {
		/* Force bitmap COW in every chunk, including both chunk-info blocks. */
		for (uint64_t chunk = 0; chunk < w.chunk_count; chunk++) {
			uint64_t addr;
			w.hint = chunk * w.bs * 8;
			if (apfs_w_alloc_run(&w, 1, &addr) || addr / (w.bs * 8) != chunk || apfs_w_free(&w, addr, 1)) {
				fprintf(stderr, "allocation failed in chunk %llu\n", (unsigned long long)chunk);
				return 1;
			}
		}
		int err = apfs_w_commit(&w);
		if (err) {
			fprintf(stderr, "commit %d: %d (%s), IP entries %u\n", i + 1, err, w.why ? w.why : "", w.fq[APFS_SFQ_IP].count);
			return 1;
		}
		struct apfs_wiolist *io = apfs_w_take_io(&w);
		if (!io || w.durable >= io->xid || w.fq[APFS_SFQ_MAIN].count < w.chunk_count) return 1;
		err = apfs_w_io_write(&w.dev, w.bs, io);
		if (apfs_w_io_done(&w, io, err) || w.fq[APFS_SFQ_IP].count ||
		    w.fq[APFS_SFQ_MAIN].count || apfs_w_space(&w) != space) return 1;
	}
	uint64_t durable = w.durable;
	/* Failed deferred I/O must leave both the queue and the checkpoint intact. */
	if (apfs_w_commit(&w) || !w.fq[APFS_SFQ_IP].count) return 1;
	uint32_t queued = w.fq[APFS_SFQ_IP].count;
	if (apfs_w_io_done(&w, apfs_w_take_io(&w), EIO) != EIO || w.durable != durable ||
	    w.fq[APFS_SFQ_IP].count != queued) return 1;
	apfs_w_close(&w);
	close(fd_dev);
	if (open_w(path, &w) != 0 || w.durable != durable || apfs_w_space(&w) != space) return 1;
	printf("queues: %llu chunks, 8 commits, free space matched on reopen\n", (unsigned long long)w.chunk_count);
	apfs_w_close(&w);
	close(fd_dev);
	return 0;
}

static int
cmd_commit(const char *path, int n)
{
	static struct apfs_w w;
	int err;

	if (open_w(path, &w) != 0) {
		return 1;
	}
	for (int i = 0; i < n; i++) {
		if ((err = apfs_w_commit(&w)) != 0) {
			fprintf(stderr, "commit %d: %d (%s)\n", i, err, w.why ? w.why : "");
			return 1;
		}
	}
	printf("commit: %d transactions, the next xid %llu\n", n, (unsigned long long)w.xid);
	apfs_w_close(&w);
	close(fd_dev);
	return 0;
}

static int
cmd_mkdirs(const char *path, int n, int per_txn)
{
	static struct apfs_w w;
	static struct apfs_wvol v;
	int err;

	if (open_w(path, &w) != 0) {
		return 1;
	}
	for (int i = 0; i < n;) {
		if ((err = apfs_wvol_open(&w, 0, &v)) != 0) {
			fprintf(stderr, "apfs_wvol_open: %d (%s)\n", err, w.why ? w.why : "");
			return 1;
		}
		v.now = 1764400000ull * 1000000000ull + (uint64_t)i;
		for (int k = 0; k < per_txn && i < n; k++, i++) {
			char name[64];
			uint64_t id;

			snprintf(name, sizeof(name), "dir-%05d", i);
			if ((err = apfs_fs_mkdir(&v, APFS_ROOT_DIR_INO_NUM, name, 0755, &id)) != 0) {
				fprintf(stderr, "mkdir %s: %d (%s)\n", name, err, w.why ? w.why : "");
				return 1;
			}
			snprintf(name, sizeof(name), "file-%05d", i);
			if ((err = apfs_fs_create(&v, APFS_ROOT_DIR_INO_NUM, name, 0644, &id)) != 0) {
				fprintf(stderr, "create %s: %d (%s)\n", name, err, w.why ? w.why : "");
				return 1;
			}
		}
		if ((err = apfs_wvol_flush(&v)) != 0 || (err = apfs_w_commit(&w)) != 0) {
			fprintf(stderr, "flush/commit: %d (%s)\n", err, w.why ? w.why : "");
			return 1;
		}
		apfs_wvol_close(&v);
	}
	printf("mkdirs: %d directories and files, the next xid %llu\n", n, (unsigned long long)w.xid);
	apfs_w_close(&w);
	close(fd_dev);
	return 0;
}

static uint32_t rng;

static uint32_t
rnd(void)
{
	rng ^= rng << 13;
	rng ^= rng >> 17;
	rng ^= rng << 5;
	return rng;
}

static int
cmd_files(const char *path, int n, uint32_t seed)
{
	static struct apfs_w w;
	static struct apfs_wvol v;
	char dir[1024];
	int err;

	rng = seed ? seed : 1;
	snprintf(dir, sizeof(dir), "%s.expect", path);
	mkdir(dir, 0755);
	if (open_w(path, &w) != 0) {
		return 1;
	}
	for (int i = 0; i < n;) {
		if ((err = apfs_wvol_open(&w, 0, &v)) != 0) {
			fprintf(stderr, "apfs_wvol_open: %d (%s)\n", err, w.why ? w.why : "");
			return 1;
		}
		v.now = 1764400000ull * 1000000000ull + (uint64_t)i;
		for (int k = 0; k < 10 && i < n; k++, i++) {
			char name[64], ep[1200];
			uint64_t id, size = rnd() % 200000, at = 0;
			uint8_t *data = calloc(1, size + 1);
			FILE *f;

			for (uint64_t b = 0; b < size; b++) {
				data[b] = (uint8_t)(rnd() >> 7);
			}
			snprintf(name, sizeof(name), "f%05d", i);
			if ((err = apfs_fs_create(&v, APFS_ROOT_DIR_INO_NUM, name, 0644, &id)) != 0) {
				fprintf(stderr, "create %s: %d (%s)\n", name, err, w.why ? w.why : "");
				return 1;
			}
			/* in pieces of random lengths */
			while (at < size) {
				uint64_t piece = 1 + rnd() % 70000;

				piece = piece > size - at ? size - at : piece;
				if ((err = apfs_fs_write(&v, id, at, data + at, piece)) != 0) {
					fprintf(stderr, "write %s: %d (%s)\n", name, err, w.why ? w.why : "");
					return 1;
				}
				at += piece;
			}
			/* and a stretch in the middle written again */
			if (size > 100) {
				uint64_t o = rnd() % (size - 50), l = 1 + rnd() % 50;

				for (uint64_t b = o; b < o + l; b++) {
					data[b] ^= 0x5a;
				}
				if ((err = apfs_fs_write(&v, id, o, data + o, l)) != 0) {
					fprintf(stderr, "rewrite %s: %d\n", name, err);
					return 1;
				}
			}
			snprintf(ep, sizeof(ep), "%s/%s", dir, name);
			if ((f = fopen(ep, "wb")) != NULL) {
				fwrite(data, 1, size, f);
				fclose(f);
			}
			free(data);
			if (i % 3 == 2) {
				/* one made before in this transaction or an earlier one: removed */
				snprintf(name, sizeof(name), "f%05d", i - 1);
				if ((err = apfs_fs_unlink(&v, APFS_ROOT_DIR_INO_NUM, name)) != 0) {
					fprintf(stderr, "unlink %s: %d (%s)\n", name, err, w.why ? w.why : "");
					return 1;
				}
				snprintf(ep, sizeof(ep), "%s/%s", dir, name);
				unlink(ep);
			}
		}
		if ((err = apfs_wvol_flush(&v)) != 0 || (err = apfs_w_commit(&w)) != 0) {
			fprintf(stderr, "flush/commit: %d (%s)\n", err, w.why ? w.why : "");
			return 1;
		}
		apfs_wvol_close(&v);
	}
	printf("files: %d written, the next xid %llu\n", n, (unsigned long long)w.xid);
	apfs_w_close(&w);
	close(fd_dev);
	return 0;
}

/* ---- the model ---- */

#define M_MAX 400
#define M_XA  4

struct mnode {
	bool     used;
	int      parent;
	char     name[48];
	int      type;                  /* APFS_DT_DIR, _REG, _LNK */
	uint64_t id;
	uint8_t *data;
	uint64_t size;
	uint16_t mode;
	char     target[96];
	int      nxa;
	char     xname[M_XA][24];
	uint32_t xlen[M_XA];
	uint8_t  xdata[M_XA][300];
	int      children;
};

static struct mnode M[M_MAX];
static int name_counter;

static int
m_new(void)
{
	for (int i = 1; i < M_MAX; i++) {
		if (!M[i].used) {
			memset(&M[i], 0, sizeof(M[i]));
			return i;
		}
	}
	return -1;
}

static int
m_pick(int type)
{
	int tries = 0;

	while (tries++ < 2000) {
		int i = (int)(rnd() % M_MAX);

		if (i == 0 ? type == APFS_DT_DIR : (M[i].used && (type == 0 || M[i].type == type))) {
			return i;
		}
	}
	return type == APFS_DT_DIR ? 0 : -1;
}

static bool
m_under(int node, int dir)
{
	for (int d = dir; d > 0; d = M[d].parent) {
		if (d == node) {
			return true;
		}
	}
	return false;
}

static void
m_path(int i, char *out, size_t room)
{
	if (i == 0) {
		out[0] = 0;
		return;
	}
	m_path(M[i].parent, out, room);
	strncat(out, "/", room - strlen(out) - 1);
	strncat(out, M[i].name, room - strlen(out) - 1);
}

static uint64_t
m_id(int i)
{
	return i == 0 ? APFS_ROOT_DIR_INO_NUM : M[i].id;
}

static void
m_drop(int i)
{
	free(M[i].data);
	M[i].used = false;
	M[i].data = NULL;
}

#define CHECK(call) do { int e_ = (call); if (e_ != 0) { fprintf(stderr, "op %d: %s: %d (%s)\n", op, #call, e_, w.why ? w.why : ""); return 1; } } while (0)

static int
cmd_ops(const char *path, int n, uint32_t seed, int per)
{
	static struct apfs_w w;
	static struct apfs_wvol v;
	int err, op = 0;
	char p1[1024];

	rng = seed ? seed : 1;
	memset(M, 0, sizeof(M));
	M[0].used = true;
	M[0].type = APFS_DT_DIR;
	if (open_w(path, &w) != 0) {
		return 1;
	}
	while (op < n) {
		if ((err = apfs_wvol_open(&w, 0, &v)) != 0) {
			fprintf(stderr, "apfs_wvol_open: %d (%s)\n", err, w.why ? w.why : "");
			return 1;
		}
		for (int k = 0; k < per && op < n && !apfs_w_queues_full(&w); k++, op++) {
			uint32_t what = rnd() % 100;

			v.now = 1764400000ull * 1000000000ull + (uint64_t)op * 1000;
			if (what < 12) {                                        /* mkdir */
				int d = m_pick(APFS_DT_DIR), i = m_new();

				if (i < 0) {
					continue;
				}
				snprintf(M[i].name, sizeof(M[i].name), "d%04d", name_counter++);
				CHECK(apfs_fs_mkdir(&v, m_id(d), M[i].name, 0755, &M[i].id));
				M[i].used = true;
				M[i].parent = d;
				M[i].type = APFS_DT_DIR;
				M[i].mode = 040755;
				M[d].children++;
			} else if (what < 30) {                                 /* create (and write) */
				int d = m_pick(APFS_DT_DIR), i = m_new();
				uint64_t size = rnd() % 3 == 0 ? 0 : rnd() % 90000;

				if (i < 0) {
					continue;
				}
				snprintf(M[i].name, sizeof(M[i].name), "f%04d", name_counter++);
				CHECK(apfs_fs_create(&v, m_id(d), M[i].name, 0644, &M[i].id));
				M[i].used = true;
				M[i].parent = d;
				M[i].type = APFS_DT_REG;
				M[i].mode = 0100644;
				M[d].children++;
				M[i].data = calloc(1, size + 1);
				M[i].size = size;
				for (uint64_t b = 0; b < size; b++) {
					M[i].data[b] = (uint8_t)(rnd() >> 9);
				}
				if (size != 0) {
					CHECK(apfs_fs_write(&v, M[i].id, 0, M[i].data, size));
				}
			} else if (what < 45) {                                 /* write somewhere */
				int i = m_pick(APFS_DT_REG);
				uint64_t at, len, end;

				if (i < 0) {
					continue;
				}
				at = rnd() % (M[i].size + 20000);
				len = 1 + rnd() % 30000;
				end = at + len;
				if (end > M[i].size) {
					M[i].data = realloc(M[i].data, end + 1);
					memset(M[i].data + M[i].size, 0, end - M[i].size);
					M[i].size = end;
				}
				for (uint64_t b = at; b < end; b++) {
					M[i].data[b] = (uint8_t)(rnd() >> 11);
				}
				CHECK(apfs_fs_write(&v, M[i].id, at, M[i].data + at, len));
			} else if (what < 53) {                                 /* truncate */
				int i = m_pick(APFS_DT_REG);
				uint64_t size;

				if (i < 0) {
					continue;
				}
				size = rnd() % 2 ? rnd() % (M[i].size + 1) : M[i].size + rnd() % 20000;
				M[i].data = realloc(M[i].data, size + 1);
				if (size > M[i].size) {
					memset(M[i].data + M[i].size, 0, size - M[i].size);
				}
				M[i].size = size;
				CHECK(apfs_fs_truncate(&v, M[i].id, size));
			} else if (what < 63) {                                 /* rename */
				int i = m_pick(0), d = m_pick(APFS_DT_DIR), t;
				char name[48];

				if (i < 0 || (M[i].type == APFS_DT_DIR && m_under(i, d))) {
					continue;
				}
				t = -1;
				if (rnd() % 3 == 0) {
					/* over an existing name in D: a file over a file, an empty directory over an empty one */
					for (int j = 1; j < M_MAX; j++) {
						if (M[j].used && M[j].parent == d && j != i && (M[j].type == APFS_DT_DIR) == (M[i].type == APFS_DT_DIR) &&
						    (M[j].type != APFS_DT_DIR || M[j].children == 0) && !m_under(j, d)) {
							t = j;
							break;
						}
					}
				}
				if (t >= 0) {
					strcpy(name, M[t].name);
				} else {
					snprintf(name, sizeof(name), "r%04d", name_counter++);
				}
				{
					uint64_t orph;

					CHECK(apfs_fs_rename(&v, m_id(M[i].parent), M[i].name, strlen(M[i].name), m_id(d), name, strlen(name), 0,
					    false, &orph));
				}
				if (t >= 0) {
					M[M[t].parent].children--;
					m_drop(t);
				}
				M[M[i].parent].children--;
				M[d].children++;
				M[i].parent = d;
				strcpy(M[i].name, name);
			} else if (what < 73) {                                 /* unlink a file or link, or an empty directory */
				int i = m_pick(0);

				if (i < 0 || (M[i].type == APFS_DT_DIR && M[i].children != 0)) {
					continue;
				}
				CHECK(apfs_fs_unlink(&v, m_id(M[i].parent), M[i].name));
				M[M[i].parent].children--;
				m_drop(i);
			} else if (what < 80) {                                 /* symlink */
				int d = m_pick(APFS_DT_DIR), i = m_new();

				if (i < 0) {
					continue;
				}
				snprintf(M[i].name, sizeof(M[i].name), "l%04d", name_counter++);
				snprintf(M[i].target, sizeof(M[i].target), "../target/%u", rnd() % 100000);
				CHECK(apfs_fs_symlink(&v, m_id(d), M[i].name, M[i].target, &M[i].id));
				M[i].used = true;
				M[i].parent = d;
				M[i].type = APFS_DT_LNK;
				M[i].mode = 0120755;
				M[d].children++;
			} else if (what < 92) {                                 /* setxattr */
				int i = m_pick(0), x;
				char name[24];

				if (i <= 0 || M[i].type == APFS_DT_LNK) {
					continue;
				}
				snprintf(name, sizeof(name), "user.x%u", rnd() % 6);
				for (x = 0; x < M[i].nxa && strcmp(M[i].xname[x], name) != 0; x++) {
				}
				if (x == M[i].nxa) {
					if (M[i].nxa == M_XA) {
						continue;
					}
					M[i].nxa++;
				}
				strcpy(M[i].xname[x], name);
				M[i].xlen[x] = rnd() % 300;
				for (uint32_t b = 0; b < M[i].xlen[x]; b++) {
					M[i].xdata[x][b] = (uint8_t)rnd();
				}
				CHECK(apfs_fs_setxattr(&v, M[i].id, name, M[i].xdata[x], M[i].xlen[x], 0));
			} else if (what < 96) {                                 /* removexattr */
				int i = m_pick(0);

				if (i <= 0 || M[i].nxa == 0) {
					continue;
				}
				CHECK(apfs_fs_removexattr(&v, M[i].id, M[i].xname[M[i].nxa - 1]));
				M[i].nxa--;
			} else {                                                /* chmod */
				int i = m_pick(0);
				struct apfs_fs_attr a;

				if (i <= 0 || M[i].type == APFS_DT_LNK) {
					continue;
				}
				memset(&a, 0, sizeof(a));
				a.mode = (uint16_t)(rnd() % 0777);
				CHECK(apfs_fs_setattr(&v, M[i].id, APFS_SET_MODE, &a));
				M[i].mode = (uint16_t)((M[i].mode & 0170000) | a.mode);
			}
		}
		if ((err = apfs_wvol_flush(&v)) != 0 || (err = apfs_w_commit(&w)) != 0) {
			fprintf(stderr, "flush/commit: %d (%s)\n", err, w.why ? w.why : "");
			return 1;
		}
		apfs_wvol_close(&v);
	}
	apfs_w_close(&w);
	close(fd_dev);
	/* what the model says is there */
	{
		char cp[1100], xp[1100];
		FILE *c, *x;

		snprintf(cp, sizeof(cp), "%s.census", path);
		snprintf(xp, sizeof(xp), "%s.xattrs", path);
		c = fopen(cp, "w");
		x = fopen(xp, "w");
		for (int i = 1; i < M_MAX; i++) {
			uint64_t h = 0xcbf29ce484222325ULL;

			if (!M[i].used) {
				continue;
			}
			p1[0] = 0;
			m_path(i, p1, sizeof(p1));
			if (M[i].type == APFS_DT_REG) {
				for (uint64_t b = 0; b < M[i].size; b++) {
					h ^= M[i].data[b];
					h *= 0x100000001b3ULL;
				}
				fprintf(c, "%s\t8\t%06o\t%llu\t%016llx\n", p1, M[i].mode, (unsigned long long)M[i].size, (unsigned long long)h);
			} else if (M[i].type == APFS_DT_DIR) {
				fprintf(c, "%s\t4\t%06o\n", p1, M[i].mode);
			} else {
				fprintf(c, "%s\t10\t%s\n", p1, M[i].target);
			}
			for (int k = 0; k < M[i].nxa; k++) {
				fprintf(x, "%s\t%s\t%u\n", p1, M[i].xname[k], M[i].xlen[k]);
			}
		}
		fclose(c);
		fclose(x);
	}
	printf("ops: %d done\n", n);
	return 0;
}

/* ---- ops2: inodes and names ---- */

#define I_MAX 300
#define N_MAX 500
#define X_MAX 4

struct minode {
	bool     used;
	uint64_t id;
	int      type;          /* APFS_DT_* */
	uint16_t mode;
	uint8_t *data;
	uint64_t size;
	char     target[96];
	int      nx;
	char     xname[X_MAX][32];
	uint32_t xlen[X_MAX];
	uint8_t *xdata[X_MAX];
	int      nlink;         /* names */
	int      children;      /* a directory's */
	bool     orphan;        /* no name, kept: to be purged */
};

struct mname {
	bool used;
	int  parent;            /* an inode (a directory) */
	int  ino;
	char name[40];
};

static struct minode I2[I_MAX];
static struct mname N2[N_MAX];

static int
i2_new(void)
{
	for (int i = 1; i < I_MAX; i++) {
		if (!I2[i].used) {
			memset(&I2[i], 0, sizeof(I2[i]));
			I2[i].used = true;
			return i;
		}
	}
	return -1;
}

static int
n2_new(void)
{
	for (int i = 0; i < N_MAX; i++) {
		if (!N2[i].used) {
			memset(&N2[i], 0, sizeof(N2[i]));
			N2[i].used = true;
			return i;
		}
	}
	return -1;
}

static int
n2_pick(int type)
{
	for (int t = 0; t < 3000; t++) {
		int n = (int)(rnd() % N_MAX);

		if (N2[n].used && (type == 0 || I2[N2[n].ino].type == type)) {
			return n;
		}
	}
	return -1;
}

static int
dir_pick(void)
{
	int n = rnd() % 4 == 0 ? -1 : n2_pick(APFS_DT_DIR);

	return n < 0 ? 0 : N2[n].ino;
}

static int
name_of_dir(int dino)
{
	for (int n = 0; n < N_MAX; n++) {
		if (N2[n].used && N2[n].ino == dino) {
			return n;
		}
	}
	return -1;
}

/* is directory inode A at or above directory inode B? */
static bool
dir_above(int a, int b)
{
	for (int d = b, guard = 0; guard < 100; guard++) {
		int n;

		if (d == a) {
			return true;
		}
		if (d == 0) {
			return false;
		}
		n = name_of_dir(d);
		if (n < 0) {
			return false;
		}
		d = N2[n].parent;
	}
	return true;
}

static void
dir_path(int dino, char *out, size_t room)
{
	int n;

	if (dino == 0) {
		out[0] = 0;
		return;
	}
	n = name_of_dir(dino);
	dir_path(N2[n].parent, out, room);
	strncat(out, "/", room - strlen(out) - 1);
	strncat(out, N2[n].name, room - strlen(out) - 1);
}

static uint64_t
i2_id(int i)
{
	return i == 0 ? APFS_ROOT_DIR_INO_NUM : I2[i].id;
}

static void
i2_drop(int i)
{
	free(I2[i].data);
	for (int x = 0; x < I2[i].nx; x++) {
		free(I2[i].xdata[x]);
	}
	memset(&I2[i], 0, sizeof(I2[i]));
}

static int
n2_find(int parent, const char *name)
{
	for (int n = 0; n < N_MAX; n++) {
		if (N2[n].used && N2[n].parent == parent && strcmp(N2[n].name, name) == 0) {
			return n;
		}
	}
	return -1;
}

/* a name gone from the model: its inode's count, and the inode with it if that was the last (unless kept) */
static void
n2_remove(int n, bool keep)
{
	int i = N2[n].ino;

	I2[N2[n].parent].children--;
	N2[n].used = false;
	if (I2[i].type == APFS_DT_DIR) {
		i2_drop(i);
		return;
	}
	if (--I2[i].nlink == 0) {
		if (keep) {
			I2[i].orphan = true;
		} else {
			i2_drop(i);
		}
	}
}

/* Compare every maintained directory to the namespace model and its files' allocations. */
static int
ops2_dir_stats(struct apfs_wvol *v)
{
	struct apfs_fs_dir_stats expected[I_MAX] = { 0 };

	for (int i = 1; i < I_MAX; i++) {
		struct apfs_fs_inode st;
		int parent;

		if (!I2[i].used || I2[i].orphan || (I2[i].type != APFS_DT_REG && I2[i].type != APFS_DT_DIR)) {
			continue;
		}
		if (apfs_fs_stat(v, I2[i].id, &st) || st.alloced < st.sparse) {
			return EIO;
		}
		for (parent = 0; parent < I_MAX && i2_id(parent) != st.parent; parent++) {
		}
		int entry = parent == I_MAX ? -1 : n2_find(parent, st.name);

		if (entry < 0 || N2[entry].ino != i) {
			return EIO;
		}
		for (int dir = parent;; dir = N2[name_of_dir(dir)].parent) {
			expected[dir].entries++;
			expected[dir].bytes += st.alloced - st.sparse;
			if (dir == 0) {
				break;
			}
		}
	}
	for (int dir = 0; dir < I_MAX; dir++) {
		struct apfs_fs_dir_stats got = { 0 };
		int err;

		if (!I2[dir].used || I2[dir].type != APFS_DT_DIR) {
			continue;
		}
		err = apfs_fs_get_dir_stats(v, i2_id(dir), true, &got);
		if (err != 0 || !got.generation || got.entries != expected[dir].entries || got.bytes != expected[dir].bytes) {
			fprintf(stderr, "ops2: stats for inode %llu: error %d, entries %llu/%llu, bytes %llu/%llu\n",
			    (unsigned long long)i2_id(dir), err, (unsigned long long)got.entries,
			    (unsigned long long)expected[dir].entries, (unsigned long long)got.bytes,
			    (unsigned long long)expected[dir].bytes);
			return EIO;
		}
	}
	return 0;
}

#define TR(...) do { if (getenv("APFS_WTEST_TRACE")) { printf("op %d: ", op); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int
cmd_ops2(const char *path, int n, uint32_t seed, int per)
{
	static struct apfs_w w;
	static struct apfs_wvol v;
	int err, op = 0, counter = 0;
	bool dir_stats = getenv("APFS_WTEST_DIR_STATS") != NULL;

	rng = seed ? seed : 1;
	memset(I2, 0, sizeof(I2));
	memset(N2, 0, sizeof(N2));
	I2[0].used = true;
	I2[0].type = APFS_DT_DIR;
	if (open_w(path, &w) != 0) {
		return 1;
	}
	apfs_w_set_deferred(&w, getenv("APFS_WTEST_DEFER") != NULL);
	while (op < n) {
		if ((err = apfs_wvol_open(&w, 0, &v)) != 0) {
			fprintf(stderr, "apfs_wvol_open: %d (%s)\n", err, w.why ? w.why : "");
			return 1;
		}
		if (dir_stats && op == 0) {
			bool changed;

			CHECK(apfs_fs_enable_dir_stats(&v, APFS_ROOT_DIR_INO_NUM, &changed));
		}
		for (int k = 0; k < per && op < n && !apfs_w_queues_full(&w); k++, op++) {
			uint32_t what = rnd() % 100;
			char name[40];

			v.now = 1764400000ull * 1000000000ull + (uint64_t)op * 1000;
			snprintf(name, sizeof(name), "n%05d", counter++);
			if (what < 10) {                                        /* mkdir */
				int d = dir_pick(), i = i2_new(), nm = n2_new();

				if (i < 0 || nm < 0) {
					if (i >= 0) {
						I2[i].used = false;
					}
					if (nm >= 0) {
						N2[nm].used = false;
					}
					continue;
				}
				CHECK(apfs_fs_mkdir(&v, i2_id(d), name, 0755, &I2[i].id));
				if (dir_stats) {
					bool changed;

					CHECK(apfs_fs_enable_dir_stats(&v, I2[i].id, &changed));
				}
				TR("mkdir %s in %d -> inode %d", name, d, i);
				I2[i].type = APFS_DT_DIR;
				I2[i].mode = 040755;
				N2[nm] = (struct mname){ true, d, i, "" };
				strcpy(N2[nm].name, name);
				I2[d].children++;
			} else if (what < 25) {                                 /* create, write */
				int d = dir_pick(), i = i2_new(), nm = n2_new();
				uint64_t size = rnd() % 3 == 0 ? 0 : rnd() % 70000;

				if (i < 0 || nm < 0) {
					if (i >= 0) {
						I2[i].used = false;
					}
					if (nm >= 0) {
						N2[nm].used = false;
					}
					continue;
				}
				CHECK(apfs_fs_create(&v, i2_id(d), name, 0644, &I2[i].id));
				TR("create %s in %d -> inode %d", name, d, i);
				I2[i].type = APFS_DT_REG;
				I2[i].mode = 0100644;
				I2[i].nlink = 1;
				I2[i].data = calloc(1, size + 1);
				I2[i].size = size;
				for (uint64_t b = 0; b < size; b++) {
					I2[i].data[b] = (uint8_t)(rnd() >> 9);
				}
				if (size != 0) {
					/* in pieces, in no order, some past a hole */
					uint64_t at = size;

					while (at > 0) {
						uint64_t piece = 1 + rnd() % 20000, from;

						piece = MIN(piece, at);
						from = at - piece;
						CHECK(apfs_fs_write(&v, I2[i].id, from, I2[i].data + from, piece));
						at = from;
					}
				}
				N2[nm] = (struct mname){ true, d, i, "" };
				strcpy(N2[nm].name, name);
				I2[d].children++;
			} else if (what < 35) {                                 /* write somewhere, or truncate */
				int nm = n2_pick(APFS_DT_REG), i;
				uint64_t at, len, end;

				if (nm < 0) {
					continue;
				}
				i = N2[nm].ino;
				if (rnd() % 3 == 0) {
					uint64_t size = rnd() % 2 ? rnd() % (I2[i].size + 1) : I2[i].size + rnd() % 60000;

					I2[i].data = realloc(I2[i].data, size + 1);
					if (size > I2[i].size) {
						memset(I2[i].data + I2[i].size, 0, size - I2[i].size);
					}
					I2[i].size = size;
					CHECK(apfs_fs_truncate(&v, I2[i].id, size));
					continue;
				}
				at = rnd() % (I2[i].size + 30000);
				len = 1 + rnd() % 20000;
				end = at + len;
				if (end > I2[i].size) {
					I2[i].data = realloc(I2[i].data, end + 1);
					memset(I2[i].data + I2[i].size, 0, end - I2[i].size);
					I2[i].size = end;
				}
				for (uint64_t b = at; b < end; b++) {
					I2[i].data[b] = (uint8_t)(rnd() >> 11);
				}
				CHECK(apfs_fs_write(&v, I2[i].id, at, I2[i].data + at, len));
			} else if (what < 43) {                                 /* link */
				int nm = n2_pick(0), d = dir_pick(), nn = n2_new(), i;

				if (nm < 0 || nn < 0 || I2[N2[nm].ino].type == APFS_DT_DIR) {
					if (nn >= 0) {
						N2[nn].used = false;
					}
					continue;
				}
				i = N2[nm].ino;
				TR("link inode %d (%s) as %s in %d", i, N2[nm].name, name, d);
				CHECK(apfs_fs_link(&v, I2[i].id, i2_id(d), name, strlen(name)));
				N2[nn] = (struct mname){ true, d, i, "" };
				strcpy(N2[nn].name, name);
				I2[i].nlink++;
				I2[d].children++;
			} else if (what < 53) {                                 /* rename, over a name, or a swap */
				int nm = n2_pick(0), d = dir_pick(), t = -1, i;
				bool swap = rnd() % 4 == 0;
				uint64_t orph = 0;

				if (nm < 0) {
					continue;
				}
				i = N2[nm].ino;
				if (I2[i].type == APFS_DT_DIR && dir_above(i, d)) {
					continue;
				}
				if (swap || rnd() % 3 == 0) {
					for (int c = 0; c < N_MAX; c++) {
						if (N2[c].used && N2[c].parent == d && c != nm &&
						    (swap || ((I2[N2[c].ino].type == APFS_DT_DIR) == (I2[i].type == APFS_DT_DIR) &&
						    (I2[N2[c].ino].type != APFS_DT_DIR || I2[N2[c].ino].children == 0))) &&
						    !(I2[N2[c].ino].type == APFS_DT_DIR && dir_above(N2[c].ino, N2[nm].parent)) &&
						    !(swap && I2[i].type == APFS_DT_DIR && dir_above(i, d))) {
							t = c;
							break;
						}
					}
					if (swap && t < 0) {
						continue;
					}
				}
				if (swap) {
					TR("swap %s in %d with %s in %d", N2[nm].name, N2[nm].parent, N2[t].name, d);
					CHECK(apfs_fs_rename(&v, i2_id(N2[nm].parent), N2[nm].name, strlen(N2[nm].name), i2_id(d), N2[t].name,
					    strlen(N2[t].name), APFS_RENAME_SWAP, false, &orph));
					{
						int a = N2[nm].ino;

						N2[nm].ino = N2[t].ino;
						N2[t].ino = a;
					}
					continue;
				}
				{
					bool keep = rnd() % 2 == 0;
					const char *to = t >= 0 ? N2[t].name : name;

					TR("rename %s in %d (inode %d) to %s in %d%s", N2[nm].name, N2[nm].parent, i, to, d, t >= 0 ? " over" : "");

					CHECK(apfs_fs_rename(&v, i2_id(N2[nm].parent), N2[nm].name, strlen(N2[nm].name), i2_id(d), to,
					    strlen(to), 0, keep, &orph));
					if (t >= 0) {
						if (N2[t].ino == i) {
							continue;       /* (two names of one file) */
						}
						strcpy(name, N2[t].name);
						n2_remove(t, keep);
					}
					I2[N2[nm].parent].children--;
					I2[d].children++;
					N2[nm].parent = d;
					strcpy(N2[nm].name, name);
				}
			} else if (what < 63) {                                 /* remove a name (sometimes kept: an orphan) */
				int nm = n2_pick(0), i;
				bool keep = rnd() % 3 == 0, orphaned;

				if (nm < 0) {
					continue;
				}
				i = N2[nm].ino;
				if (I2[i].type == APFS_DT_DIR && I2[i].children != 0) {
					continue;
				}
				TR("remove %s in %d (inode %d, %d links)%s", N2[nm].name, N2[nm].parent, i, I2[i].nlink, keep ? " keep" : "");
				CHECK(apfs_fs_remove(&v, i2_id(N2[nm].parent), N2[nm].name, strlen(N2[nm].name), keep, &orphaned));
				if (orphaned != (keep && I2[i].type != APFS_DT_DIR && I2[i].nlink == 1)) {
					fprintf(stderr, "op %d: remove says orphaned %d\n", op, orphaned);
					return 1;
				}
				n2_remove(nm, keep);
			} else if (what < 67) {                                 /* purge an orphan */
				for (int i = 1; i < I_MAX && getenv("APFS_WTEST_NO_PURGE") == NULL; i++) {
					if (I2[i].used && I2[i].orphan) {
						CHECK(apfs_fs_purge(&v, I2[i].id));
						i2_drop(i);
						break;
					}
				}
			} else if (what < 72) {                                 /* symlink */
				int d = dir_pick(), i = i2_new(), nm = n2_new();

				if (i < 0 || nm < 0) {
					if (i >= 0) {
						I2[i].used = false;
					}
					if (nm >= 0) {
						N2[nm].used = false;
					}
					continue;
				}
				snprintf(I2[i].target, sizeof(I2[i].target), "../t/%u", rnd() % 100000);
				CHECK(apfs_fs_symlink(&v, i2_id(d), name, I2[i].target, &I2[i].id));
				I2[i].type = APFS_DT_LNK;
				I2[i].mode = 0120755;
				I2[i].nlink = 1;
				N2[nm] = (struct mname){ true, d, i, "" };
				strcpy(N2[nm].name, name);
				I2[d].children++;
			} else if (what < 84) {                                 /* setxattr: short, or long (a stream) */
				int nm = n2_pick(0), i, x;
				char xn[32];

				if (nm < 0 || I2[N2[nm].ino].type == APFS_DT_LNK) {
					continue;
				}
				i = N2[nm].ino;
				{
					static const char *const special[] = { "com.apple.ResourceFork", "com.apple.system.Security",
						                               "com.apple.FinderInfo" };
					uint32_t r = rnd() % 9;

					if (r < 3) {
						snprintf(xn, sizeof(xn), "%s", special[r]);
					} else {
						snprintf(xn, sizeof(xn), "user.x%u", r);
					}
				}
				for (x = 0; x < I2[i].nx && strcmp(I2[i].xname[x], xn) != 0; x++) {
				}
				if (x == I2[i].nx) {
					if (x == X_MAX) {
						continue;
					}
					I2[i].nx++;
					I2[i].xdata[x] = NULL;
				}
				strcpy(I2[i].xname[x], xn);
				free(I2[i].xdata[x]);
				I2[i].xlen[x] = strcmp(xn, "com.apple.FinderInfo") == 0 ? 32 : rnd() % 3 == 0 ? 3800 + rnd() % 20000 : rnd() % 300;
				I2[i].xdata[x] = malloc(I2[i].xlen[x] + 1);
				for (uint32_t b = 0; b < I2[i].xlen[x]; b++) {
					I2[i].xdata[x][b] = (uint8_t)rnd();
				}
				CHECK(apfs_fs_setxattr(&v, I2[i].id, xn, I2[i].xdata[x], I2[i].xlen[x], 0));
			} else if (what < 88) {                                 /* removexattr */
				int nm = n2_pick(0), i;

				if (nm < 0 || I2[N2[nm].ino].nx == 0) {
					continue;
				}
				i = N2[nm].ino;
				CHECK(apfs_fs_removexattr(&v, I2[i].id, I2[i].xname[I2[i].nx - 1]));
				free(I2[i].xdata[--I2[i].nx]);
			} else if (what < 94) {                                 /* clone a file: a copy of its data and attributes */
				int nm = n2_pick(APFS_DT_REG), d = dir_pick(), i = i2_new(), nn = n2_new(), s;
				struct apfs_fs_attr a = { .mode = 0100600 };

				if (nm < 0 || i < 0 || nn < 0) {
					if (i >= 0) {
						I2[i].used = false;
					}
					if (nn >= 0) {
						N2[nn].used = false;
					}
					continue;
				}
				s = N2[nm].ino;
				CHECK(apfs_fs_make(&v, i2_id(d), name, strlen(name), 0, &a, NULL, 0, &I2[i].id));
				CHECK(apfs_fs_copy_data(&v, I2[s].id, I2[i].id));
				CHECK(apfs_fs_copy_xattrs(&v, I2[s].id, I2[i].id, false));
				I2[i].type = APFS_DT_REG;
				I2[i].mode = 0100600;
				I2[i].nlink = 1;
				I2[i].size = I2[s].size;
				I2[i].data = malloc(I2[s].size + 1);
				memcpy(I2[i].data, I2[s].data, I2[s].size);
				/* (a clone's ACL is VFS's to give: the copy leaves it behind) */
				I2[i].nx = 0;
				for (int x = 0; x < I2[s].nx; x++) {
					int y;

					if (strcmp(I2[s].xname[x], "com.apple.system.Security") == 0) {
						continue;
					}
					y = I2[i].nx++;
					strcpy(I2[i].xname[y], I2[s].xname[x]);
					I2[i].xlen[y] = I2[s].xlen[x];
					I2[i].xdata[y] = malloc(I2[s].xlen[x] + 1);
					memcpy(I2[i].xdata[y], I2[s].xdata[x], I2[s].xlen[x]);
				}
				N2[nn] = (struct mname){ true, d, i, "" };
				strcpy(N2[nn].name, name);
				I2[d].children++;
			} else {                                                /* chmod */
				int nm = n2_pick(0), i;
				struct apfs_fs_attr a;

				if (nm < 0 || I2[N2[nm].ino].type == APFS_DT_LNK) {
					continue;
				}
				i = N2[nm].ino;
				memset(&a, 0, sizeof(a));
				a.mode = (uint16_t)(rnd() % 0777);
				CHECK(apfs_fs_setattr(&v, I2[i].id, APFS_SET_MODE, &a));
				I2[i].mode = (uint16_t)((I2[i].mode & 0170000) | a.mode);
			}
		}
		/* the last transaction: everything read back through the writer itself, against the model */
		if (op >= n) {
			int bad = 0;

			for (int i = 1; i < I_MAX; i++) {
				struct apfs_fs_inode st;

				if (!I2[i].used) {
					continue;
				}
				if ((err = apfs_fs_stat(&v, I2[i].id, &st)) != 0) {
					fprintf(stderr, "stat of inode %d: %d\n", i, err);
					return 1;
				}
				if (I2[i].type != APFS_DT_DIR && st.nlink != I2[i].nlink && !I2[i].orphan) {
					fprintf(stderr, "inode %llu: %d links, the model %d\n", (unsigned long long)I2[i].id, st.nlink, I2[i].nlink);
					bad++;
				}
				if (I2[i].type == APFS_DT_REG) {
					uint8_t *got = malloc(I2[i].size + 1);
					uint64_t g;

					if (st.size != I2[i].size || apfs_fs_read(&v, I2[i].id, 0, got, I2[i].size, &g) != 0 || g != I2[i].size ||
					    memcmp(got, I2[i].data, I2[i].size) != 0) {
						fprintf(stderr, "inode %llu: contents differ (size %llu, the model %llu)\n", (unsigned long long)I2[i].id,
						    (unsigned long long)st.size, (unsigned long long)I2[i].size);
						bad++;
					}
					free(got);
				}
				for (int x = 0; x < I2[i].nx; x++) {
					uint8_t *got = malloc(I2[i].xlen[x] + 1);
					uint32_t l = 0;

					if (apfs_fs_getxattr(&v, I2[i].id, I2[i].xname[x], got, I2[i].xlen[x], &l) != 0 || l != I2[i].xlen[x] ||
					    memcmp(got, I2[i].xdata[x], l) != 0) {
						fprintf(stderr, "inode %llu: xattr %s differs\n", (unsigned long long)I2[i].id, I2[i].xname[x]);
						bad++;
					}
					free(got);
				}
				if (I2[i].type == APFS_DT_LNK) {
					char t[128];
					uint32_t l;

					if (apfs_fs_readlink(&v, I2[i].id, t, sizeof(t), &l) != 0 || l != strlen(I2[i].target) ||
					    memcmp(t, I2[i].target, l) != 0) {
						fprintf(stderr, "inode %llu: link differs\n", (unsigned long long)I2[i].id);
						bad++;
					}
				}
			}
			printf("ops2: read back through the writer: %d differences\n", bad);
			if (bad) {
				return 1;
			}
		}
		if (dir_stats && ops2_dir_stats(&v) != 0) {
			fprintf(stderr, "ops2: directory statistics differ after %d operations\n", op);
			return 1;
		}
		if ((err = apfs_wvol_flush(&v)) != 0 || (err = apfs_w_commit(&w)) != 0) {
			fprintf(stderr, "flush/commit: %d (%s)\n", err, w.why ? w.why : "");
			return 1;
		}
		apfs_wvol_close(&v);
		if (w.defer) {
			/*
			 * deferred: the writes made now -- or, with APFS_WTEST_CRASH=N, at the Nth commit not at all, as if the
			 * phone stopped before they went out: what is on the image must still be a whole volume (apfsck), the
			 * one the commit before left. (The data written straight to the device meanwhile is in it too.)
			 */
			struct apfs_wiolist *l = apfs_w_take_io(&w);
			static int commits;

			if (getenv("APFS_WTEST_CRASH") && ++commits == atoi(getenv("APFS_WTEST_CRASH"))) {
				apfs_w_io_done(&w, l, EIO);
				apfs_w_close(&w);
				close(fd_dev);
				printf("ops2: stopped before commit %d went out, after %d operations\n", commits, op);
				return 0;
			}
			err = apfs_w_io_write(&w.dev, w.bs, l);
			err = apfs_w_io_done(&w, l, err);
			if (err != 0) {
				fprintf(stderr, "io write: %d\n", err);
				return 1;
			}
		}
		apfs_w_trim(&w, getenv("APFS_WTEST_KEEP") ? (uint64_t)atoi(getenv("APFS_WTEST_KEEP")) : 1u << 30);
	}
	if (dir_stats) {
		CHECK(apfs_wvol_open(&w, 0, &v));
		CHECK(ops2_dir_stats(&v));
		apfs_wvol_close(&v);
		puts("ops2: maintained directory statistics match the model after each batch and reopen");
	}
	apfs_w_close(&w);
	close(fd_dev);
	{
		char cp[1100], xp[1100], dp[1024];
		FILE *c, *x;

		snprintf(cp, sizeof(cp), "%s.census", path);
		snprintf(xp, sizeof(xp), "%s.xattrs", path);
		c = fopen(cp, "w");
		x = fopen(xp, "w");
		for (int nm = 0; nm < N_MAX; nm++) {
			struct minode *m;
			char p1[1200];

			if (!N2[nm].used) {
				continue;
			}
			m = &I2[N2[nm].ino];
			dir_path(N2[nm].parent, dp, sizeof(dp));
			snprintf(p1, sizeof(p1), "%s/%s", dp, N2[nm].name);
			if (m->type == APFS_DT_REG) {
				uint64_t h = 0xcbf29ce484222325ULL;

				for (uint64_t b = 0; b < m->size; b++) {
					h ^= m->data[b];
					h *= 0x100000001b3ULL;
				}
				fprintf(c, "%s\t8\t%06o\t%llu\t%016llx\n", p1, m->mode, (unsigned long long)m->size, (unsigned long long)h);
			} else if (m->type == APFS_DT_DIR) {
				fprintf(c, "%s\t4\t%06o\n", p1, m->mode);
			} else {
				fprintf(c, "%s\t10\t%s\n", p1, m->target);
			}
			for (int k = 0; k < m->nx; k++) {
				fprintf(x, "%s\t%s\t%u\n", p1, m->xname[k], m->xlen[k]);
			}
		}
		fclose(c);
		fclose(x);
	}
	{
		int orphans = 0, links = 0;

		for (int i = 1; i < I_MAX; i++) {
			orphans += I2[i].used && I2[i].orphan;
			links += I2[i].used && I2[i].nlink > 1;
		}
		printf("ops2: %d done; %d orphans left, %d files with several names\n", n, orphans, links);
	}
	return 0;
}

static struct apfs_wvol purge_v;

static int
purge_cb(void *ctx, uint64_t id)
{
	int *count = ctx;

	(*count)++;
	return apfs_fs_purge(&purge_v, id);
}

/* What a mount after a crash does: the orphans purged */
static int
cmd_purge(const char *path)
{
	static struct apfs_w w;
	int err, count = 0;

	if (open_w(path, &w) != 0 || (err = apfs_wvol_open(&w, 0, &purge_v)) != 0) {
		return 1;
	}
	if ((err = apfs_fs_orphans(&purge_v, purge_cb, &count)) != 0 || (err = apfs_wvol_flush(&purge_v)) != 0 ||
	    (err = apfs_w_commit(&w)) != 0) {
		fprintf(stderr, "purge: %d (%s)\n", err, w.why ? w.why : "");
		return 1;
	}
	apfs_wvol_close(&purge_v);
	apfs_w_close(&w);
	close(fd_dev);
	printf("purge: %d orphans\n", count);
	return 0;
}

static bool
sync_root_is(struct apfs_wvol *v, uint64_t id, bool include_self, uint64_t expected)
{
	uint64_t found;
	int err = apfs_fs_find_sync_root(v, id, include_self, &found);

	if (err || found != expected) {
		fprintf(stderr, "sync root lookup: inode %llu, errno %d, got %llu, expected %llu\n",
		    (unsigned long long)id, err, (unsigned long long)found, (unsigned long long)expected);
		return false;
	}
	return true;
}

static int
cmd_sync_root(const char *path)
{
	static struct apfs_w w;
	static struct apfs_wvol v;
	const uint64_t root = APFS_ROOT_DIR_INO_NUM;
	const char attr[] = "sync root test";
	char readback[sizeof(attr)];
	uint64_t outer, inner, leaf, found;
	uint32_t size;
	struct apfs_fs_inode st;
	bool changed, orphan;
	int result = 1;

	if (open_w(path, &w) != 0) {
		return 1;
	}
	if (apfs_wvol_open(&w, 0, &v) != 0) {
		goto out;
	}
	v.now = 1764400000000000000ULL;
	if (apfs_fs_mkdir(&v, root, "outer", 0755, &outer) ||
	    apfs_fs_mkdir(&v, outer, "inner", 0755, &inner) ||
	    apfs_fs_create(&v, inner, "leaf", 0644, &leaf) ||
	    apfs_fs_setxattr(&v, inner, "test.syncroot", attr, sizeof(attr), 0) ||
	    !sync_root_is(&v, leaf, true, 0) ||
	    apfs_fs_set_sync_root(&v, leaf, true, &changed) != ENOTDIR || changed ||
	    apfs_fs_set_sync_root(&v, outer, true, &changed) || !changed ||
	    apfs_fs_set_sync_root(&v, inner, true, &changed) || !changed ||
	    apfs_fs_set_sync_root(&v, inner, true, &changed) || changed ||
	    !sync_root_is(&v, inner, true, inner) || !sync_root_is(&v, inner, false, outer) ||
	    !sync_root_is(&v, leaf, false, inner)) {
		goto out;
	}
	if (apfs_fs_rename(&v, outer, "inner", 5, root, "moved", 5, 0, false, &found) ||
	    !sync_root_is(&v, inner, false, 0) || !sync_root_is(&v, leaf, false, inner) ||
	    apfs_wvol_flush(&v) || apfs_w_commit(&w)) {
		goto out;
	}
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);
	if (open_w(path, &w) != 0) {
		return 1;
	}
	if (apfs_wvol_open(&w, 0, &v) || apfs_fs_stat(&v, inner, &st) ||
	    !(st.internal_flags & APFS_INODE_IS_SYNC_ROOT) || !sync_root_is(&v, leaf, true, inner) ||
	    apfs_fs_getxattr(&v, inner, "test.syncroot", readback, sizeof(readback), &size) ||
	    size != sizeof(attr) || memcmp(attr, readback, sizeof(attr)) ||
	    apfs_fs_set_sync_root(&v, inner, false, &changed) || !changed ||
	    apfs_fs_set_sync_root(&v, inner, false, &changed) || changed ||
	    !sync_root_is(&v, inner, true, 0) || !sync_root_is(&v, outer, true, outer) ||
	    apfs_fs_remove(&v, root, "outer", 5, false, &orphan) || orphan ||
	    apfs_fs_find_sync_root(&v, outer, true, &found) != ENOENT ||
	    apfs_wvol_flush(&v) || apfs_w_commit(&w)) {
		goto out;
	}
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);
	if (open_w(path, &w) != 0) {
		return 1;
	}
	if (apfs_wvol_open(&w, 0, &v) || !sync_root_is(&v, leaf, true, 0) ||
	    apfs_fs_stat(&v, outer, &st) != ENOENT) {
		goto out;
	}
	result = 0;
	puts("sync-root: persistence, ancestor selection, rename, deletion and idempotence passed");
out:
	if (result != 0) {
		fprintf(stderr, "sync-root test failed (%s)\n", w.why ? w.why : "unexpected filesystem result");
	}
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);
	return result;
}

static bool
stats_match(struct apfs_wvol *v, uint64_t dir, bool maintained, uint64_t entries, uint64_t bytes, uint64_t *generation)
{
	struct apfs_fs_dir_stats got = { 0 };
	uint64_t attr = 0;
	int err = apfs_fs_get_dir_stats(v, dir, maintained, &got);

	if (err != 0 || apfs_fs_recursive_gencount(v, dir, &attr) != 0 ||
	    (attr != 0) != maintained || got.generation != attr || got.entries != entries || got.bytes != bytes) {
		fprintf(stderr, "dir-stats: inode %llu, error %d, entries %llu/%llu, bytes %llu/%llu, generation %llu\n",
		    (unsigned long long)dir, err, (unsigned long long)got.entries, (unsigned long long)entries,
		    (unsigned long long)got.bytes, (unsigned long long)bytes, (unsigned long long)got.generation);
		return false;
	}
	*generation = attr;
	return true;
}

static int
cmd_dir_stats(const char *path)
{
	static struct apfs_w w;
	static struct apfs_wvol v;
	const uint64_t root = APFS_ROOT_DIR_INO_NUM;
	const char byte = 'f';
	uint64_t left, right, inner, file, symlink, clone, spare, loose, data, target;
	uint64_t gl, gr, gi, gt, tmp, physical, run, replaced;
	uint32_t len;
	bool changed, orphan;
	int result = 1;

	if (open_w(path, &w) != 0) {
		return 1;
	}
#define STATS_CHECK(expr) do { \
	if (!(expr)) { \
		fprintf(stderr, "dir-stats:%d: %s (%s)\n", __LINE__, #expr, w.why ? w.why : "unexpected result"); \
		goto out; \
	} \
} while (0)
	STATS_CHECK(apfs_wvol_open(&w, 0, &v) == 0);
	v.now = 1764400000000000000ULL;
	STATS_CHECK(apfs_fs_mkdir(&v, root, "left", 0755, &left) == 0);
	STATS_CHECK(apfs_fs_mkdir(&v, root, "right", 0755, &right) == 0);
	STATS_CHECK(apfs_fs_mkdir(&v, left, "inner", 0755, &inner) == 0);
	STATS_CHECK(apfs_fs_create(&v, inner, "file", 0644, &file) == 0);
	STATS_CHECK(apfs_fs_write(&v, file, 3 * BS + 7, &byte, 1) == 0);
	STATS_CHECK(apfs_fs_symlink(&v, inner, "link", "file", &symlink) == 0);
	STATS_CHECK(apfs_fs_link(&v, file, right, "alias", 5) == 0);
	STATS_CHECK(apfs_fs_link(&v, file, inner, "secondary", 9) == 0);
	struct apfs_fs_dir_stats stats;
	STATS_CHECK(apfs_fs_get_dir_stats(&v, inner, true, &stats) == ENOTSUP);
	STATS_CHECK(apfs_fs_enable_dir_stats(&v, file, &changed) == EINVAL && !changed);
	STATS_CHECK(stats_match(&v, left, false, 2, BS, &tmp));
	STATS_CHECK(stats_match(&v, right, false, 0, 0, &tmp));
	STATS_CHECK(apfs_fs_enable_dir_stats(&v, left, &changed) == 0 && changed);
	STATS_CHECK(apfs_fs_enable_dir_stats(&v, right, &changed) == 0 && changed);
	STATS_CHECK(apfs_fs_enable_dir_stats(&v, inner, &changed) == 0 && changed);
	STATS_CHECK(apfs_fs_get_dir_stats(&v, root, true, &stats) == ENOTSUP);
	STATS_CHECK(stats_match(&v, root, false, 4, BS, &tmp));
	STATS_CHECK(apfs_fs_enable_dir_stats(&v, root, &changed) == 0 && changed);
	STATS_CHECK(stats_match(&v, left, true, 2, BS, &gl));
	STATS_CHECK(stats_match(&v, right, true, 0, 0, &gr));
	STATS_CHECK(stats_match(&v, inner, true, 1, BS, &gi));
	STATS_CHECK(apfs_fs_enable_dir_stats(&v, inner, &changed) == 0 && !changed);
	STATS_CHECK(stats_match(&v, inner, true, 1, BS, &tmp) && tmp == gi);
	STATS_CHECK(apfs_fs_getxattr(&v, inner, "com.hakios.ace6.dir-stats", NULL, 0, &len) != 0);
	STATS_CHECK(apfs_fs_setxattr(&v, inner, "com.hakios.ace6.dir-stats", &byte, 1, 0) == EPERM);
	STATS_CHECK(apfs_fs_removexattr(&v, inner, "com.hakios.ace6.dir-stats") == EPERM);

	STATS_CHECK(apfs_fs_written(&v, file, 3 * BS + 8) == 0);
	STATS_CHECK(stats_match(&v, left, true, 2, BS, &tmp) && tmp > gl);
	STATS_CHECK(stats_match(&v, right, true, 0, 0, &tmp) && tmp > gr);
	STATS_CHECK(stats_match(&v, inner, true, 1, BS, &tmp) && tmp > gi);
	gi = tmp;
	STATS_CHECK(apfs_fs_setxattr(&v, file, "test.user", &byte, 1, 0) == 0);
	STATS_CHECK(stats_match(&v, inner, true, 1, BS, &tmp) && tmp == gi);
	STATS_CHECK(apfs_fs_setxattr(&v, file, APFS_RSRC_FORK_XATTR_NAME, &byte, 1, 0) == 0);
	STATS_CHECK(stats_match(&v, inner, true, 1, BS, &tmp) && tmp > gi);
	gi = tmp;
	STATS_CHECK(apfs_fs_note_file_write(&v, file, &changed) == 0 && changed);
	STATS_CHECK(stats_match(&v, inner, true, 1, BS, &tmp) && tmp > gi);
	STATS_CHECK(apfs_fs_map(&v, file, 0, 1, true, &physical, &run) == 0 && physical != 0 && run == 1);
	STATS_CHECK(stats_match(&v, inner, true, 1, 2 * BS, &tmp));
	STATS_CHECK(apfs_fs_truncate(&v, file, BS) == 0);
	STATS_CHECK(stats_match(&v, inner, true, 1, BS, &tmp));
	STATS_CHECK(apfs_fs_create(&v, right, "clone", 0644, &clone) == 0);
	STATS_CHECK(apfs_fs_copy_data(&v, file, clone) == 0);
	STATS_CHECK(stats_match(&v, right, true, 1, BS, &tmp));
	STATS_CHECK(apfs_fs_unlink(&v, right, "clone") == 0);

	STATS_CHECK(apfs_fs_mkdir(&v, left, "spare", 0755, &spare) == 0);
	STATS_CHECK(apfs_fs_mkdir(&v, left, "loose", 0755, &loose) == 0);
	STATS_CHECK(apfs_fs_create(&v, loose, "data", 0644, &data) == 0);
	STATS_CHECK(apfs_fs_write(&v, data, 0, &byte, 1) == 0);
	STATS_CHECK(apfs_fs_rename(&v, left, "loose", 5, right, "loose", 5, 0, false, &replaced) == 0);
	STATS_CHECK(stats_match(&v, right, true, 2, BS, &tmp));
	STATS_CHECK(apfs_fs_rename(&v, left, "inner", 5, right, "inner", 5, 0, false, &replaced) == 0);
	STATS_CHECK(stats_match(&v, left, true, 1, 0, &tmp));
	STATS_CHECK(stats_match(&v, right, true, 4, 2 * BS, &tmp));
	STATS_CHECK(apfs_fs_unlink(&v, inner, "file") == 0);
	STATS_CHECK(stats_match(&v, inner, true, 0, 0, &tmp));
	STATS_CHECK(stats_match(&v, right, true, 4, 2 * BS, &tmp));
	STATS_CHECK(apfs_fs_rename(&v, inner, "secondary", 9, left, "secondary", 9, 0, false, &replaced) == 0);
	STATS_CHECK(apfs_fs_unlink(&v, right, "alias") == 0);
	STATS_CHECK(stats_match(&v, left, true, 2, BS, &tmp));
	STATS_CHECK(stats_match(&v, right, true, 3, BS, &tmp));
	STATS_CHECK(apfs_fs_rename(&v, left, "spare", 5, right, "loose", 5, APFS_RENAME_SWAP, false, &replaced) == 0);
	STATS_CHECK(stats_match(&v, left, true, 3, 2 * BS, &tmp));
	STATS_CHECK(stats_match(&v, right, true, 2, 0, &tmp));

	STATS_CHECK(apfs_fs_create(&v, right, "target", 0644, &target) == 0);
	STATS_CHECK(apfs_fs_write(&v, target, 0, &byte, 1) == 0);
	STATS_CHECK(apfs_fs_rename(&v, left, "secondary", 9, right, "target", 6, 0, true, &replaced) == 0 && replaced == target);
	STATS_CHECK(stats_match(&v, right, true, 3, BS, &gr));
	STATS_CHECK(apfs_fs_write(&v, target, 2 * BS, &byte, 1) == 0);
	STATS_CHECK(stats_match(&v, right, true, 3, BS, &tmp) && tmp == gr);
	STATS_CHECK(apfs_fs_purge(&v, target) == 0);
	STATS_CHECK(apfs_fs_unlink(&v, inner, "link") == 0);
	STATS_CHECK(apfs_fs_remove(&v, right, "inner", 5, false, &orphan) == 0 && !orphan);
	STATS_CHECK(apfs_fs_get_dir_stats(&v, inner, true, &stats) == ENOENT);
	STATS_CHECK(stats_match(&v, left, true, 2, BS, &gl));
	STATS_CHECK(stats_match(&v, right, true, 2, BS, &gr));
	STATS_CHECK(stats_match(&v, root, true, 6, 2 * BS, &gt));
	STATS_CHECK(apfs_wvol_flush(&v) == 0 && apfs_w_commit(&w) == 0);
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);

	if (open_w(path, &w) != 0) {
		return 1;
	}
	STATS_CHECK(apfs_wvol_open(&w, 0, &v) == 0);
	STATS_CHECK(stats_match(&v, root, true, 6, 2 * BS, &tmp) && tmp == gt);
	STATS_CHECK(stats_match(&v, left, true, 2, BS, &tmp) && tmp == gl);
	STATS_CHECK(stats_match(&v, right, true, 2, BS, &tmp) && tmp == gr);
	result = 0;
	puts("dir-stats: totals, generations, nested roots, hard links, sparse allocation, rename and reopen passed");
out:
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);
#undef STATS_CHECK
	return result;
}

static int
cmd_dataless(const char *path)
{
	static struct apfs_w w;
	static struct apfs_wvol v;
	const uint64_t root = APFS_ROOT_DIR_INO_NUM;
	const char contents[] = "downloaded content";
	struct apfs_decmpfs_disk_header header = {
		.compression_magic = APFS_DECMPFS_MAGIC,
		.compression_type = APFS_DATALESS_FILE_TYPE,
		.uncompressed_size = sizeof(contents)
	};
	uint8_t payload[sizeof(header) + 4], xattr[sizeof(payload)];
	char data[sizeof(contents)];
	struct apfs_fs_inode st;
	struct apfs_fs_attr flags = {.bsd_flags = APFS_DATALESS_FLAGS};
	uint64_t file, sparse, empty, staged, offline, downloads, temp;
	uint64_t got, generation, before, moved, block, from_block, run;
	uint32_t len;
	bool changed;
	int result = 1;

#define DATALESS_CHECK(expr) do { \
	if (!(expr)) { \
		fprintf(stderr, "dataless:%d: %s (%s)\n", __LINE__, #expr, w.why ? w.why : "unexpected result"); \
		goto out; \
	} \
} while (0)

	if (open_w(path, &w) != 0) {
		return 1;
	}
	DATALESS_CHECK(apfs_wvol_open(&w, 0, &v) == 0);
	v.now = 1764400000000000000ULL;
	DATALESS_CHECK(apfs_fs_create(&v, root, "cloud", 0644, &file) == 0);
	DATALESS_CHECK(apfs_fs_create(&v, root, "sparse", 0644, &sparse) == 0);
	DATALESS_CHECK(apfs_fs_create(&v, root, "empty", 0644, &empty) == 0);
	DATALESS_CHECK(apfs_fs_grow(&v, sparse, sizeof(contents)) == 0);
	DATALESS_CHECK(apfs_fs_enable_dir_stats(&v, root, &changed) == 0 && changed);
	DATALESS_CHECK(stats_match(&v, root, true, 3, 0, &before));

	DATALESS_CHECK(apfs_fs_set_dataless(&v, file, NULL, sizeof(header), &changed) == EINVAL && !changed);
	DATALESS_CHECK(apfs_fs_set_dataless(&v, file, &header, 15, &changed) == EINVAL && !changed);
	DATALESS_CHECK(apfs_fs_set_dataless(&v, file, &header, APFS_DATALESS_MAX_ATTR + 1, &changed) == EINVAL && !changed);
	header.compression_magic = 0;
	DATALESS_CHECK(apfs_fs_set_dataless(&v, file, &header, sizeof(header), &changed) == EINVAL && !changed);
	header.compression_magic = APFS_DECMPFS_MAGIC;
	header.compression_type = 0x80000002;
	DATALESS_CHECK(apfs_fs_set_dataless(&v, file, &header, sizeof(header), &changed) == EINVAL && !changed);
	header.compression_type = APFS_DATALESS_FILE_TYPE;
	header.uncompressed_size = UINT64_MAX;
	DATALESS_CHECK(apfs_fs_set_dataless(&v, file, &header, sizeof(header), &changed) == EINVAL && !changed);
	header.uncompressed_size = sizeof(contents);
	DATALESS_CHECK(apfs_fs_set_dataless(&v, root, &header, sizeof(header), &changed) == ENOTSUP && !changed);
	DATALESS_CHECK(apfs_fs_set_dataless(&v, sparse, &header, sizeof(header), &changed) == EBUSY && !changed);
	DATALESS_CHECK(stats_match(&v, root, true, 3, 0, &generation) && generation == before);

	DATALESS_CHECK(apfs_fs_setattr(&v, file, APFS_SET_FLAGS, &flags) == 0);
	DATALESS_CHECK(apfs_fs_stat(&v, file, &st) == 0 && !(st.bsd_flags & APFS_BSD_DATALESS));
	flags.bsd_flags = 0;
	DATALESS_CHECK(apfs_fs_setattr(&v, file, APFS_SET_FLAGS, &flags) == 0);
	memcpy(payload, &header, sizeof(header));
	memcpy(payload + sizeof(header), "FPFS", 4);
	DATALESS_CHECK(apfs_fs_set_dataless(&v, file, payload, sizeof(payload), &changed) == 0 && changed);
	DATALESS_CHECK(stats_match(&v, root, true, 3, 0, &generation) && generation != before);
	before = generation;
	DATALESS_CHECK(apfs_fs_set_dataless(&v, file, payload, sizeof(payload), &changed) == 0 && !changed);
	DATALESS_CHECK(apfs_fs_set_dataless(&v, file, &header, sizeof(header), &changed) == EEXIST && !changed);
	DATALESS_CHECK(stats_match(&v, root, true, 3, 0, &generation) && generation == before);
	DATALESS_CHECK(apfs_fs_setattr(&v, file, APFS_SET_FLAGS, &flags) == 0);
	DATALESS_CHECK(apfs_fs_setxattr(&v, file, APFS_DECMPFS_XATTR_NAME, &header, sizeof(header), 0) == EPERM);
	DATALESS_CHECK(apfs_fs_removexattr(&v, file, APFS_DECMPFS_XATTR_NAME) == EPERM);
	DATALESS_CHECK(apfs_fs_copy_data(&v, file, empty) == ENODATA);
	DATALESS_CHECK(apfs_fs_copy_xattrs(&v, file, empty, true) == ENODATA);
	DATALESS_CHECK(apfs_fs_copy_xattrs(&v, empty, file, true) == ENODATA);
	DATALESS_CHECK(apfs_fs_read(&v, file, 0, data, sizeof(data), &got) == ENODATA && got == 0);
	DATALESS_CHECK(apfs_fs_read(&v, sparse, 0, data, sizeof(data), &got) == 0 && got == sizeof(data));
	for (size_t i = 0; i < sizeof(data); i++) {
		DATALESS_CHECK(data[i] == 0);
	}
	DATALESS_CHECK(apfs_wvol_flush(&v) == 0 && apfs_w_commit(&w) == 0);
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);

	if (open_w(path, &w) != 0) {
		return 1;
	}
	DATALESS_CHECK(apfs_wvol_open(&w, 0, &v) == 0);
	DATALESS_CHECK(apfs_fs_stat(&v, file, &st) == 0 && st.dataless_size == sizeof(contents) &&
	    st.size == 0 && st.alloced == 0 && (st.bsd_flags & APFS_DATALESS_FLAGS) == APFS_DATALESS_FLAGS);
	DATALESS_CHECK(apfs_fs_getxattr(&v, file, APFS_DECMPFS_XATTR_NAME, xattr, sizeof(xattr), &len) == 0 &&
	    len == sizeof(payload) && memcmp(xattr, payload, len) == 0);
	DATALESS_CHECK(apfs_fs_write(&v, file, 0, contents, 3) == 0);
	DATALESS_CHECK(apfs_fs_read(&v, file, 0, data, sizeof(data), &got) == ENODATA && got == 0);
	DATALESS_CHECK(apfs_fs_stat(&v, file, &st) == 0 && st.dataless_size == sizeof(contents) && st.size == 3);
	DATALESS_CHECK(stats_match(&v, root, true, 3, BS, &generation) && generation != before);
	DATALESS_CHECK(apfs_wvol_flush(&v) == 0 && apfs_w_commit(&w) == 0);
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);

	if (open_w(path, &w) != 0) {
		return 1;
	}
	DATALESS_CHECK(apfs_wvol_open(&w, 0, &v) == 0);
	DATALESS_CHECK(apfs_fs_read(&v, file, 0, data, sizeof(data), &got) == ENODATA && got == 0);
	DATALESS_CHECK(apfs_fs_set_dataless(&v, file, payload, sizeof(payload), &changed) == 0 && !changed);
	DATALESS_CHECK(apfs_fs_write(&v, file, 3, contents + 3, sizeof(contents) - 3) == 0);
	DATALESS_CHECK(apfs_fs_unset_dataless(&v, file, &changed) == 0 && changed);
	DATALESS_CHECK(apfs_fs_unset_dataless(&v, file, &changed) == 0 && !changed);
	DATALESS_CHECK(apfs_fs_read(&v, file, 0, data, sizeof(data), &got) == 0 &&
	    got == sizeof(contents) && memcmp(data, contents, sizeof(contents)) == 0);
	DATALESS_CHECK(apfs_fs_set_dataless(&v, empty, payload, sizeof(payload), &changed) == 0 && changed);
	DATALESS_CHECK(apfs_fs_unset_dataless(&v, empty, &changed) == 0 && changed);
	DATALESS_CHECK(apfs_fs_read(&v, empty, 0, data, sizeof(data), &got) == 0 && got == 0);
	DATALESS_CHECK(apfs_fs_create(&v, root, "staged", 0644, &staged) == 0);
	header.uncompressed_size = BS + 5;
	DATALESS_CHECK(apfs_fs_set_dataless(&v, staged, &header, sizeof(header), &changed) == 0 && changed);
	DATALESS_CHECK(apfs_fs_mkdir(&v, root, "downloads", 0755, &downloads) == 0);
	DATALESS_CHECK(apfs_fs_create(&v, downloads, "temp", 0644, &temp) == 0);
	DATALESS_CHECK(apfs_fs_enable_dir_stats(&v, downloads, &changed) == 0 && changed);
	DATALESS_CHECK(apfs_fs_write(&v, temp, BS + 2, contents, 3) == 0);
	DATALESS_CHECK(stats_match(&v, downloads, true, 1, BS, &before));
	DATALESS_CHECK(apfs_fs_map(&v, temp, 1, 1, false, &from_block, &run) == 0 && from_block != 0);
	DATALESS_CHECK(apfs_fs_move_dataless(&v, temp, file, &moved) == EINVAL);
	DATALESS_CHECK(apfs_fs_move_dataless(&v, staged, staged, &moved) == EINVAL);
	DATALESS_CHECK(apfs_fs_move_dataless(&v, temp, staged, &moved) == 0 && moved == BS + 5);
	DATALESS_CHECK(apfs_fs_stat(&v, temp, &st) == 0 && st.size == 0 && st.alloced == 0);
	DATALESS_CHECK(apfs_fs_map(&v, staged, 1, 1, false, &block, &run) == 0 && block == from_block);
	DATALESS_CHECK(apfs_fs_map(&v, temp, 1, 1, false, &block, &run) == 0 && block == 0);
	DATALESS_CHECK(apfs_fs_move_dataless(&v, temp, staged, &moved) == EBUSY);
	DATALESS_CHECK(apfs_fs_read(&v, staged, BS, data, sizeof(data), &got) == ENODATA && got == 0);
	DATALESS_CHECK(stats_match(&v, downloads, true, 1, 0, &generation) && generation != before);
	DATALESS_CHECK(apfs_fs_unset_dataless(&v, staged, &changed) == 0 && changed);
	DATALESS_CHECK(apfs_fs_create(&v, root, "offline", 0644, &offline) == 0);
	DATALESS_CHECK(apfs_fs_set_dataless(&v, offline, payload, sizeof(payload), &changed) == 0 && changed);
	DATALESS_CHECK(apfs_wvol_flush(&v) == 0 && apfs_w_commit(&w) == 0);
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);

	if (open_w(path, &w) != 0) {
		return 1;
	}
	DATALESS_CHECK(apfs_wvol_open(&w, 0, &v) == 0);
	DATALESS_CHECK(apfs_fs_stat(&v, file, &st) == 0 && !(st.bsd_flags & APFS_DATALESS_FLAGS) &&
	    st.dataless_size == 0 && st.size == sizeof(contents) && st.alloced - st.sparse == BS);
	DATALESS_CHECK(apfs_fs_getxattr(&v, file, APFS_DECMPFS_XATTR_NAME, NULL, 0, &len) != 0);
	DATALESS_CHECK(apfs_fs_read(&v, file, 0, data, sizeof(data), &got) == 0 &&
	    got == sizeof(contents) && memcmp(data, contents, sizeof(contents)) == 0);
	DATALESS_CHECK(apfs_fs_read(&v, offline, 0, data, sizeof(data), &got) == ENODATA && got == 0);
	DATALESS_CHECK(apfs_fs_read(&v, staged, BS, data, sizeof(data), &got) == 0 &&
	    got == 5 && data[0] == 0 && data[1] == 0 && memcmp(data + 2, contents, 3) == 0);
	DATALESS_CHECK(stats_match(&v, root, true, 7, 2 * BS, &generation));
	puts("dataless: staging, payload, sparse distinction, in-place backfill, extent move and reopen passed");
	result = 0;
out:
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);
#undef DATALESS_CHECK
	return result;
}

static int
count_local_entry(void *ctx, const char *name, size_t len, uint64_t id, uint8_t dtype, uint64_t next)
{
	uint32_t *count = ctx;

	(void)name;
	(void)len;
	(void)id;
	(void)dtype;
	(void)next;
	(*count)++;
	return 0;
}

struct local_child_cursor {
	uint64_t id, cookie;
};

static int
first_local_child(void *ctx, const char *name, size_t len, uint64_t id, uint8_t dtype, uint64_t next)
{
	struct local_child_cursor *cursor = ctx;

	(void)name;
	(void)len;
	(void)dtype;
	cursor->id = id;
	cursor->cookie = next;
	return -1;
}

static unsigned range_writes_before_failure;
static bool range_write_failed;

static int
range_fault_write(void *ctx, uint64_t off, const void *buf, size_t len)
{
	if (range_writes_before_failure == 0) {
		range_write_failed = true;
		return EIO;
	}
	range_writes_before_failure--;
	return dev_write(ctx, off, buf, len);
}

static int
cmd_dataless_ranges(const char *path, bool keep_partial)
{
	static struct apfs_w w;
	static struct apfs_wvol v;
	static uint8_t content[4 * BS + 19], output[sizeof(content)];
	const uint64_t root = APFS_ROOT_DIR_INO_NUM;
	const uint64_t eof = sizeof(content);
	const struct apfs_decmpfs_disk_header header = {
		.compression_magic = APFS_DECMPFS_MAGIC,
		.compression_type = APFS_DATALESS_FILE_TYPE,
		.uncompressed_size = sizeof(content)
	};
	struct apfs_fs_inode st;
	uint64_t source, file, reset, pos, len, got, generation;
	bool changed, partial;
	int result = 1;

#define RANGE_CHECK(expr) do { \
	if (!(expr)) { \
		fprintf(stderr, "dataless-ranges:%d: %s (%s)\n", __LINE__, #expr, w.why ? w.why : "unexpected result"); \
		goto out; \
	} \
} while (0)

	memset(content, 0x18, BS);
	memset(content + BS, 0x29, BS);
	memset(content + 2 * BS, 0x3a, BS);
	memset(content + 4 * BS, 0x4b, sizeof(content) - 4 * BS);
	if (open_w(path, &w) != 0) {
		return 1;
	}
	RANGE_CHECK(apfs_wvol_open(&w, 0, &v) == 0);
	v.now = 1764400000000000000ULL;
	RANGE_CHECK(apfs_fs_create(&v, root, "source", 0644, &source) == 0);
	RANGE_CHECK(apfs_fs_create(&v, root, "segmented", 0644, &file) == 0);
	RANGE_CHECK(apfs_fs_create(&v, root, "reset", 0644, &reset) == 0);
	RANGE_CHECK(apfs_fs_enable_dir_stats(&v, root, &changed) == 0 && changed);
	RANGE_CHECK(apfs_fs_write(&v, source, 0, content, 3 * BS) == 0);
	RANGE_CHECK(apfs_fs_write(&v, source, 4 * BS, content + 4 * BS, eof - 4 * BS) == 0);
	RANGE_CHECK(apfs_fs_set_dataless(&v, file, &header, sizeof(header), &changed) == 0 && changed);
	RANGE_CHECK(apfs_fs_set_dataless(&v, reset, &header, sizeof(header), &changed) == 0 && changed);
	RANGE_CHECK(apfs_fs_dataless_gap(&v, file, BS + 1, 1, 4 * BS, &pos, &len) == 0 &&
	    pos == 0 && len == 4 * BS);
	RANGE_CHECK(apfs_fs_dataless_gap(&v, file, 4 * BS + 1, UINT64_MAX, 4 * BS, &pos, &len) == 0 &&
	    pos == 4 * BS && len == eof - 4 * BS);
	RANGE_CHECK(apfs_fs_dataless_gap(&v, file, eof, UINT64_MAX, 4 * BS, &pos, &len) == 0 && len == 0);
	RANGE_CHECK(apfs_fs_dataless_gap(&v, file, 0, 1, 3 * BS, &pos, &len) == EINVAL);
	RANGE_CHECK(apfs_fs_setxattr(&v, file, APFS_FPFS_PARTIAL_XATTR, "1", 1, 0) == EPERM);
	RANGE_CHECK(apfs_fs_share_dataless(&v, source, source, 0, 0, BS) == EINVAL);
	RANGE_CHECK(apfs_fs_share_dataless(&v, file, reset, 0, 0, BS) == EINVAL);
	RANGE_CHECK(apfs_fs_share_dataless(&v, source, file, UINT64_MAX, 0, BS) == EINVAL);
	RANGE_CHECK(apfs_fs_share_dataless(&v, source, file, 0, 0, UINT64_MAX) == EINVAL);
	RANGE_CHECK(apfs_fs_share_dataless(&v, source, file, 0, 0, 19) == EINVAL);
	RANGE_CHECK(apfs_fs_punch_dataless(&v, file, UINT64_MAX, BS) == EINVAL);
	RANGE_CHECK(apfs_fs_punch_dataless(&v, file, 1, BS) == EINVAL);
	RANGE_CHECK(apfs_fs_punch_dataless(&v, file, 4 * BS, eof - 4 * BS) == 0);
	RANGE_CHECK(apfs_fs_unset_dataless(&v, file, &changed) == ENODATA && !changed);
	RANGE_CHECK(apfs_fs_share_dataless(&v, source, file, 4 * BS, 4 * BS, eof - 4 * BS) == 0);
	RANGE_CHECK(apfs_fs_share_dataless(&v, source, file, 0, 0, 3 * BS) == 0);
	RANGE_CHECK(apfs_fs_share_dataless(&v, source, file, 0, 0, BS) == EINVAL);
	pos = 1;
	RANGE_CHECK(apfs_fs_seek(&v, file, false, &pos) == 0 && pos == 3 * BS);
	RANGE_CHECK(apfs_fs_seek(&v, file, true, &pos) == 0 && pos == 4 * BS);
	RANGE_CHECK(apfs_fs_read(&v, file, 2 * BS, output, 2 * BS, &got) == 0 && got == BS &&
	    memcmp(output, content + 2 * BS, BS) == 0);
	RANGE_CHECK(apfs_fs_punch_dataless(&v, file, BS, BS) == 0);
	RANGE_CHECK(apfs_fs_punch_dataless(&v, file, BS, BS) == 0);
	RANGE_CHECK(apfs_fs_dataless_gap(&v, file, 1, eof, 1, &pos, &len) == 0 && pos == BS && len == BS);
	RANGE_CHECK(apfs_fs_dataless_gap(&v, file, BS + 1, 1, 4 * BS, &pos, &len) == 0 &&
	    pos == 0 && len == 4 * BS);
	RANGE_CHECK(apfs_fs_dataless_gap(&v, file, 4 * BS, eof, 4 * BS, &pos, &len) == 0 && len == 0);
	RANGE_CHECK(apfs_fs_share_dataless(&v, source, file, 4 * BS, BS, BS) == EINVAL);
	RANGE_CHECK(apfs_fs_write(&v, file, BS, content, BS) == EINVAL);
	RANGE_CHECK(apfs_fs_truncate(&v, file, BS) == EINVAL);
	RANGE_CHECK(apfs_fs_removexattr(&v, file, APFS_FPFS_PARTIAL_XATTR) == EPERM);
	RANGE_CHECK(apfs_fs_getxattr(&v, file, APFS_FPFS_PARTIAL_XATTR, NULL, 0, &(uint32_t){0}) != 0);
	RANGE_CHECK(apfs_fs_unset_dataless(&v, file, &changed) == ENODATA && !changed);
	RANGE_CHECK(stats_match(&v, root, true, 3, 7 * BS, &generation));
	RANGE_CHECK(apfs_wvol_flush(&v) == 0 && apfs_w_commit(&w) == 0);

	/* Discard a failed transaction after its first physical block was written. */
	range_writes_before_failure = 1;
	w.dev.write = range_fault_write;
	RANGE_CHECK(apfs_fs_share_dataless(&v, source, reset, 0, 0, 2 * BS) == EIO && range_write_failed);
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);

	if (open_w(path, &w) != 0) {
		return 1;
	}
	RANGE_CHECK(apfs_wvol_open(&w, 0, &v) == 0);
	RANGE_CHECK(apfs_fs_dataless_partial(&v, reset, &partial) == 0 && !partial);
	RANGE_CHECK(apfs_fs_dataless_partial(&v, file, &partial) == 0 && partial);
	RANGE_CHECK(apfs_fs_read(&v, file, BS, output, BS, &got) == ENODATA && got == 0);
	RANGE_CHECK(apfs_fs_read(&v, file, 0, output, BS, &got) == 0 && got == BS && memcmp(output, content, BS) == 0);
	RANGE_CHECK(apfs_fs_read(&v, file, 4 * BS, output, BS, &got) == 0 && got == eof - 4 * BS &&
	    memcmp(output, content + 4 * BS, got) == 0);
	RANGE_CHECK(stats_match(&v, root, true, 3, 7 * BS, &got) && got == generation);
	if (keep_partial) {
		puts("dataless-ranges: durable incomplete ranges and checkpoint recovery passed");
		result = 0;
		goto out;
	}

	RANGE_CHECK(apfs_fs_share_dataless(&v, source, file, BS, BS, BS) == 0);
	RANGE_CHECK(apfs_fs_share_dataless(&v, source, file, 3 * BS, 3 * BS, BS) == 0);
	RANGE_CHECK(apfs_fs_dataless_gap(&v, file, 0, eof, 4 * BS, &pos, &len) == 0 && len == 0);
	pos = 0;
	RANGE_CHECK(apfs_fs_seek(&v, file, false, &pos) == 0 && pos == eof);
	RANGE_CHECK(apfs_fs_seek(&v, file, true, &pos) == ENXIO);
	RANGE_CHECK(apfs_fs_stat(&v, file, &st) == 0 && st.dataless_size == eof && st.size == eof &&
	    st.alloced == 5 * BS && st.sparse == 0 && (st.bsd_flags & APFS_BSD_DATALESS));
	RANGE_CHECK(apfs_fs_write(&v, source, 0, "x", 1) == 0);
	RANGE_CHECK(apfs_fs_read(&v, file, 0, output, eof, &got) == 0 && got == eof && memcmp(output, content, eof) == 0);
	RANGE_CHECK(apfs_fs_unset_dataless(&v, file, &changed) == 0 && changed);
	RANGE_CHECK(apfs_fs_dataless_partial(&v, file, &partial) == 0 && !partial);
	RANGE_CHECK(apfs_fs_share_dataless(&v, source, reset, 0, 0, 2 * BS) == 0);
	RANGE_CHECK(apfs_fs_truncate(&v, reset, 0) == 0);
	RANGE_CHECK(apfs_fs_dataless_partial(&v, reset, &partial) == 0 && !partial);
	RANGE_CHECK(apfs_fs_move_dataless(&v, source, reset, &got) == 0 && got == eof);
	RANGE_CHECK(apfs_fs_unset_dataless(&v, reset, &changed) == 0 && changed);
	pos = 0;
	RANGE_CHECK(apfs_fs_seek(&v, reset, false, &pos) == 0 && pos == 3 * BS);
	RANGE_CHECK(apfs_fs_seek(&v, reset, true, &pos) == 0 && pos == 4 * BS);
	RANGE_CHECK(stats_match(&v, root, true, 3, 9 * BS, &got) && got != generation);
	RANGE_CHECK(apfs_wvol_flush(&v) == 0 && apfs_w_commit(&w) == 0);
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);

	if (open_w(path, &w) != 0) {
		return 1;
	}
	RANGE_CHECK(apfs_wvol_open(&w, 0, &v) == 0);
	RANGE_CHECK(apfs_fs_read(&v, file, 0, output, eof, &got) == 0 && got == eof && memcmp(output, content, eof) == 0);
	RANGE_CHECK(apfs_fs_read(&v, file, eof + 1, output, BS, &got) == 0 && got == 0);
	RANGE_CHECK(apfs_fs_stat(&v, file, &st) == 0 && !(st.bsd_flags & APFS_DATALESS_FLAGS));
	RANGE_CHECK(stats_match(&v, root, true, 3, 9 * BS, &got));
	puts("dataless-ranges: out-of-order backfill, punch and retry, sparse source, checkpoint recovery and publication passed");
	result = 0;
out:
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);
	return result;
#undef RANGE_CHECK
}

static int
cmd_dataless_dir(const char *path, bool keep_placeholders)
{
	static struct apfs_w w;
	static struct apfs_wvol v;
	const uint64_t root = APFS_ROOT_DIR_INO_NUM;
	const uint64_t package_bytes = (1ULL << 40) - 7;
	const uint32_t package_entries = 0xfffffe;
	const char contents[] = "local package member";
	struct apfs_decmpfs_disk_header header = {
		.compression_magic = APFS_DECMPFS_MAGIC,
		.compression_type = APFS_DATALESS_PKG_TYPE,
		.uncompressed_size = ((uint64_t)package_entries << 40) | package_bytes,
	};
	uint8_t payload[sizeof(header) + 4], xattr[sizeof(payload)];
	struct apfs_fs_dataless_dir info;
	struct apfs_fs_inode st;
	struct local_child_cursor cursor = {0};
	struct apfs_fs_attr flags = { .bsd_flags = 0 };
	uint64_t pkg, plain, temp, member, replaced, local, found, got, gen;
	uint32_t len, count = 0;
	uint8_t dtype;
	char data[sizeof(contents)];
	bool changed, orphaned;
	int result = 1;

#define DIR_CHECK(expr) do { \
	if (!(expr)) { \
		fprintf(stderr, "dataless-dir:%d: %s (%s)\n", __LINE__, #expr, w.why ? w.why : "unexpected result"); \
		goto out; \
	} \
} while (0)

	if (open_w(path, &w) != 0) {
		return 1;
	}
	DIR_CHECK(apfs_wvol_open(&w, 0, &v) == 0);
	v.now = 1764400000000000000ULL;
	DIR_CHECK(apfs_fs_mkdir(&v, root, "project.pkg", 0755, &pkg) == 0);
	DIR_CHECK(apfs_fs_mkdir(&v, root, "cloud-dir", 0755, &plain) == 0);
	DIR_CHECK(apfs_fs_mkdir(&v, root, "temp", 0755, &temp) == 0);
	DIR_CHECK(apfs_fs_create(&v, temp, "data", 0644, &member) == 0);
	DIR_CHECK(apfs_fs_create(&v, pkg, "data", 0644, &replaced) == 0);
	DIR_CHECK(apfs_fs_enable_dir_stats(&v, root, &changed) == 0 && changed);
	DIR_CHECK(apfs_fs_enable_dir_stats(&v, pkg, &changed) == 0 && changed);
	DIR_CHECK(stats_match(&v, pkg, true, 1, 0, &gen));

	DIR_CHECK(apfs_fs_readdir_dataless(&v, pkg, APFS_COOKIE_FIRST, count_local_entry, &count) == EINVAL);
	DIR_CHECK(apfs_fs_readdir_dataless(&v, member, APFS_COOKIE_FIRST, count_local_entry, &count) == EINVAL);
	DIR_CHECK(apfs_fs_set_dataless(&v, root, &header, sizeof(header), &changed) == ENOTSUP && !changed);
	DIR_CHECK(apfs_fs_set_dataless(&v, member, &header, sizeof(header), &changed) == EINVAL && !changed);
	memcpy(payload, &header, sizeof(header));
	memset(payload + sizeof(header), 0xa5, sizeof(payload) - sizeof(header));
	DIR_CHECK(apfs_fs_set_dataless(&v, pkg, payload, sizeof(payload), &changed) == 0 && changed);
	DIR_CHECK(apfs_fs_set_dataless(&v, pkg, payload, sizeof(payload), &changed) == 0 && !changed);
	header.uncompressed_size = (1ULL << 40) | 23;
	DIR_CHECK(apfs_fs_set_dataless(&v, pkg, &header, sizeof(header), &changed) == 0 && changed);
	DIR_CHECK(apfs_fs_dataless_dir_info(&v, pkg, &info) == 0 && info.package &&
	    info.package_bytes == 23 && info.entries == 1);
	DIR_CHECK(apfs_fs_set_dataless(&v, pkg, payload, sizeof(payload), &changed) == 0 && changed);
	DIR_CHECK(stats_match(&v, pkg, true, 1, 0, &gen));

	header.compression_type = APFS_DATALESS_FILE_TYPE;
	header.uncompressed_size = (uint64_t)UINT32_MAX + 1;
	DIR_CHECK(apfs_fs_set_dataless(&v, plain, &header, sizeof(header), &changed) == EINVAL && !changed);
	header.uncompressed_size = 17;
	DIR_CHECK(apfs_fs_set_dataless(&v, plain, &header, sizeof(header), &changed) == 0 && changed);
	DIR_CHECK(apfs_fs_dataless_dir_info(&v, plain, &info) == 0 &&
	    !info.package && info.package_bytes == 0 && info.entries == 17);
	DIR_CHECK(apfs_fs_getxattr(&v, pkg, APFS_DECMPFS_XATTR_NAME, xattr, sizeof(xattr), &len) == 0 &&
	    len == sizeof(payload) && memcmp(payload, xattr, len) == 0);
	DIR_CHECK(apfs_fs_setxattr(&v, pkg, APFS_DECMPFS_XATTR_NAME, &header, sizeof(header), 0) == EPERM);
	DIR_CHECK(apfs_fs_removexattr(&v, pkg, APFS_DECMPFS_XATTR_NAME) == EPERM);
	DIR_CHECK(apfs_fs_setattr(&v, pkg, APFS_SET_FLAGS, &flags) == 0);
	DIR_CHECK(apfs_fs_copy_xattrs(&v, pkg, temp, true) == ENODATA);

	DIR_CHECK(apfs_fs_write(&v, member, 0, contents, sizeof(contents)) == 0);
	DIR_CHECK(apfs_fs_rename(&v, temp, "data", 4, pkg, "data", 4, 0, false, &found) == 0);
	DIR_CHECK(apfs_fs_stat(&v, replaced, &st) == ENOENT);
	DIR_CHECK(apfs_fs_mkdir(&v, pkg, "local", 0755, &local) == 0);
	DIR_CHECK(apfs_fs_remove(&v, root, "project.pkg", 11, false, &orphaned) == ENOTEMPTY);
	DIR_CHECK(stats_match(&v, pkg, true, 2, BS, &gen));
	DIR_CHECK(apfs_wvol_flush(&v) == 0 && apfs_w_commit(&w) == 0);
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);

	if (open_w(path, &w) != 0) {
		return 1;
	}
	DIR_CHECK(apfs_wvol_open(&w, 0, &v) == 0);
	DIR_CHECK(apfs_fs_stat(&v, pkg, &st) == 0 && st.nlink == 2 && st.size == 0 &&
	    st.dataless_size == 0 && !(st.internal_flags & APFS_INODE_HAS_UNCOMPRESSED_SIZE) &&
	    (st.bsd_flags & APFS_DATALESS_FLAGS) == APFS_DATALESS_FLAGS);
	DIR_CHECK(apfs_fs_dataless_dir_info(&v, pkg, &info) == 0 && info.package &&
	    info.package_bytes == package_bytes && info.entries == package_entries);
	DIR_CHECK(apfs_fs_readdir_dataless(&v, plain, APFS_COOKIE_FIRST, count_local_entry, &count) == 0 && count == 0);
	DIR_CHECK(apfs_fs_readdir_dataless(&v, pkg, APFS_COOKIE_FIRST, count_local_entry, &count) == 0 && count == 2);
	DIR_CHECK(apfs_fs_readdir_dataless(&v, pkg, APFS_COOKIE_FIRST, first_local_child, &cursor) == -1);
	DIR_CHECK(cursor.id == member || cursor.id == local);
	uint64_t first = cursor.id;

	DIR_CHECK(apfs_fs_readdir_dataless(&v, pkg, cursor.cookie, first_local_child, &cursor) == -1);
	DIR_CHECK(cursor.id == (first == member ? local : member));
	count = 0;
	DIR_CHECK(apfs_fs_readdir_dataless(&v, pkg, cursor.cookie, count_local_entry, &count) == 0 && count == 0);
	DIR_CHECK(apfs_fs_lookup(&v, pkg, "data", 4, &found, &dtype) == 0 && found == member);
	DIR_CHECK(apfs_fs_read(&v, member, 0, data, sizeof(data), &got) == 0 &&
	    got == sizeof(contents) && memcmp(data, contents, sizeof(data)) == 0);

	DIR_CHECK(apfs_fs_unset_dataless(&v, pkg, &changed) == 0 && changed);
	DIR_CHECK(apfs_fs_unset_dataless(&v, pkg, &changed) == 0 && !changed);
	DIR_CHECK(apfs_fs_readdir_dataless(&v, pkg, APFS_COOKIE_FIRST, count_local_entry, &count) == EINVAL);
	DIR_CHECK(apfs_fs_stat(&v, pkg, &st) == 0 && st.nlink == 2 && !(st.bsd_flags & APFS_DATALESS_FLAGS));
	DIR_CHECK(apfs_fs_getxattr(&v, pkg, APFS_DECMPFS_XATTR_NAME, NULL, 0, &len) != 0);
	DIR_CHECK(stats_match(&v, pkg, true, 2, BS, &gen));

	/* Reopen a checkpoint containing placeholders of both encodings. */
	DIR_CHECK(apfs_fs_set_dataless(&v, temp, payload, sizeof(payload), &changed) == 0 && changed);
	DIR_CHECK(apfs_wvol_flush(&v) == 0 && apfs_w_commit(&w) == 0);
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);
	if (open_w(path, &w) != 0) {
		return 1;
	}
	DIR_CHECK(apfs_wvol_open(&w, 0, &v) == 0);
	DIR_CHECK(apfs_fs_lookup(&v, pkg, "local", 5, &found, &dtype) == 0 && found == local);
	DIR_CHECK(apfs_fs_stat(&v, pkg, &st) == 0 && st.nlink == 2 && !(st.bsd_flags & APFS_DATALESS_FLAGS));
	DIR_CHECK(apfs_fs_dataless_dir_info(&v, temp, &info) == 0 && info.package &&
	    info.package_bytes == package_bytes && info.entries == package_entries);
	DIR_CHECK(apfs_fs_dataless_dir_info(&v, plain, &info) == 0 &&
	    !info.package && info.package_bytes == 0 && info.entries == 17);
	DIR_CHECK(stats_match(&v, pkg, true, 2, BS, &gen));
	if (!keep_placeholders) {
		DIR_CHECK(apfs_fs_unset_dataless(&v, temp, &changed) == 0 && changed);
		DIR_CHECK(apfs_fs_unset_dataless(&v, plain, &changed) == 0 && changed);
		DIR_CHECK(apfs_wvol_flush(&v) == 0 && apfs_w_commit(&w) == 0);
	}
	puts("dataless-dir: metadata, local members, rename backfill, publication and reopen passed");
	result = 0;
out:
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);
#undef DIR_CHECK
	return result;
}

static int
cmd_evict(const char *path, bool keep_evicted)
{
	static struct apfs_w w;
	static struct apfs_wvol v;
	static uint8_t content[128 * BS], output[sizeof(content)];
	const uint64_t root = APFS_ROOT_DIR_INO_NUM;
	const uint64_t size = sizeof(content);
	const uint64_t offset = BS;
	const uint64_t local_bytes = size - BS;
	const uint64_t mark = APFS_FPFS_PURGE_MARK | APFS_FPFS_PURGE_CONVERT | 4;
	const uint64_t urgency = UINT64_C(3) << APFS_FPFS_PURGE_URGENCY_SHIFT;
	const struct apfs_decmpfs_disk_header header = {
		.compression_magic = APFS_DECMPFS_MAGIC,
		.compression_type = APFS_DATALESS_FILE_TYPE,
		.uncompressed_size = size,
	};
	struct apfs_decmpfs_disk_header invalid = header;
	struct apfs_fs_purgeable info;
	struct apfs_fs_inode st;
	struct apfs_fs_attr attr = { .bsd_flags = 2 }; /* UF_IMMUTABLE */
	uint64_t dir, file, found, bytes, got, generation, freed, free_blocks;
	uint32_t len;
	uint8_t dtype;
	bool changed;
	int result = 1;

#define EVICT_CHECK(expr) do { \
	if (!(expr)) { \
		fprintf(stderr, "evict:%d: %s (%s)\n", __LINE__, #expr, w.why ? w.why : "unexpected result"); \
		goto out; \
	} \
} while (0)

	memset(content + offset, 0x29, local_bytes);
	if (open_w(path, &w) != 0) {
		return 1;
	}
	EVICT_CHECK(apfs_wvol_open(&w, 0, &v) == 0);
	v.now = 1764400000000000000ULL;
	EVICT_CHECK(apfs_fs_mkdir(&v, root, "provider", 0755, &dir) == 0);
	EVICT_CHECK(apfs_fs_set_sync_root(&v, dir, true, &changed) == 0 && changed);
	EVICT_CHECK(apfs_fs_create(&v, dir, "download", 0644, &file) == 0);
	EVICT_CHECK(apfs_fs_enable_dir_stats(&v, dir, &changed) == 0 && changed);
	EVICT_CHECK(apfs_fs_write(&v, file, offset, content + offset, local_bytes) == 0);
	EVICT_CHECK(stats_match(&v, dir, true, 1, local_bytes, &generation));
	EVICT_CHECK(apfs_fs_evict(&v, dir, &bytes, &changed) == ENOTSUP && !changed);
	EVICT_CHECK(apfs_fs_evict(&v, file, &bytes, &changed) == EINVAL && !changed && bytes == 0);
	EVICT_CHECK(apfs_fs_mark_purgeable(&v, file, mark, 0, &changed) == EINVAL && !changed);
	EVICT_CHECK(apfs_fs_mark_purgeable(&v, file, APFS_FPFS_PURGE_MARK | 5, 0, &changed) == 0 && changed);
	EVICT_CHECK(apfs_fs_evict(&v, file, &bytes, &changed) == EINVAL && !changed);
	EVICT_CHECK(apfs_fs_mark_purgeable(&v, file, 0, 0, &changed) == 0 && changed);
	EVICT_CHECK(apfs_fs_mark_purgeable(&v, file, 0, 0, &changed) == 0 && !changed);

	invalid.uncompressed_size--;
	EVICT_CHECK(apfs_fs_setxattr(&v, file, APFS_DECMPFS_XATTR_NAME, &invalid, sizeof(invalid), 0) == 0);
	EVICT_CHECK(apfs_fs_mark_purgeable(&v, file, mark, 0, &changed) == EINVAL && !changed);
	EVICT_CHECK(apfs_fs_setxattr(&v, file, APFS_DECMPFS_XATTR_NAME, &header, sizeof(header), 0) == 0);
	EVICT_CHECK(apfs_fs_mark_purgeable(&v, file, mark, root, &changed) == EXDEV && !changed);
	EVICT_CHECK(apfs_fs_mark_purgeable(&v, file, mark | (UINT64_C(1) << 26), dir, &changed) == ENOTSUP && !changed);
	EVICT_CHECK(apfs_fs_mark_purgeable(&v, file, mark, dir, &changed) == 0 && changed);
	EVICT_CHECK(apfs_fs_mark_purgeable(&v, file, mark, dir, &changed) == 0 && !changed);
	EVICT_CHECK(apfs_fs_setxattr(&v, file, APFS_FPFS_PURGEABLE_XATTR, "x", 1, 0) == EPERM);
	EVICT_CHECK(apfs_fs_removexattr(&v, file, APFS_FPFS_PURGEABLE_XATTR) == EPERM);
	EVICT_CHECK(apfs_fs_getxattr(&v, file, APFS_FPFS_PURGEABLE_XATTR, NULL, 0, &len) != 0);
	EVICT_CHECK(apfs_fs_link(&v, file, root, "alias", 5) == 0);
	EVICT_CHECK(apfs_fs_evict(&v, file, &bytes, &changed) == EBUSY && !changed);
	EVICT_CHECK(apfs_fs_unlink(&v, root, "alias") == 0);
	EVICT_CHECK(apfs_fs_setattr(&v, file, APFS_SET_FLAGS, &attr) == 0);
	EVICT_CHECK(apfs_fs_evict(&v, file, &bytes, &changed) == EPERM && !changed);
	attr.bsd_flags = 0;
	EVICT_CHECK(apfs_fs_setattr(&v, file, APFS_SET_FLAGS, &attr) == 0);
	EVICT_CHECK(apfs_fs_setxattr(&v, file, APFS_RSRC_FORK_XATTR_NAME, "x", 1, 0) == 0);
	EVICT_CHECK(apfs_fs_evict(&v, file, &bytes, &changed) == ENOTSUP && !changed);
	EVICT_CHECK(apfs_fs_removexattr(&v, file, APFS_RSRC_FORK_XATTR_NAME) == 0);

	/* A same-size write revokes the mark and discards the stale preparation. */
	EVICT_CHECK(apfs_fs_write(&v, file, offset, content + offset, 1) == 0);
	EVICT_CHECK(apfs_fs_get_purgeable(&v, file, &info) == 0 && info.flags == 0);
	EVICT_CHECK(apfs_fs_mark_purgeable(&v, file, mark, dir, &changed) == EINVAL && !changed);
	EVICT_CHECK(apfs_fs_setxattr(&v, file, APFS_DECMPFS_XATTR_NAME, &header, sizeof(header), 0) == 0);
	EVICT_CHECK(apfs_fs_mark_purgeable(&v, file, mark, dir, &changed) == 0 && changed);
	EVICT_CHECK(apfs_fs_mark_purgeable(&v, file, mark | APFS_FPFS_PURGE_UPDATE | urgency, dir, &changed) == 0 && changed);
	EVICT_CHECK(apfs_fs_get_purgeable(&v, file, &info) == 0 &&
	    info.flags == (mark | urgency) && info.sync_root == dir && info.bytes == local_bytes);
	EVICT_CHECK(apfs_wvol_flush(&v) == 0 && apfs_w_commit(&w) == 0);
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);

	if (open_w(path, &w) != 0) {
		return 1;
	}
	EVICT_CHECK(apfs_wvol_open(&w, 0, &v) == 0);
	EVICT_CHECK(apfs_fs_get_purgeable(&v, file, &info) == 0 &&
	    info.flags == (mark | urgency) && info.sync_root == dir && info.bytes == local_bytes);
	EVICT_CHECK(apfs_fs_read(&v, file, 0, output, size, &got) == 0 && got == size && memcmp(output, content, size) == 0);

	/* Fail a checkpoint write after the in-memory eviction has freed the extents. */
	EVICT_CHECK(apfs_fs_evict(&v, file, &bytes, &changed) == 0 && changed && bytes == local_bytes);
	EVICT_CHECK(apfs_wvol_flush(&v) == 0);
	range_writes_before_failure = 1;
	w.dev.write = range_fault_write;
	EVICT_CHECK(apfs_w_commit(&w) != 0 && range_write_failed);
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);

	if (open_w(path, &w) != 0) {
		return 1;
	}
	EVICT_CHECK(apfs_wvol_open(&w, 0, &v) == 0);
	EVICT_CHECK(apfs_fs_get_purgeable(&v, file, &info) == 0 && info.flags == (mark | urgency) && info.bytes == local_bytes);
	EVICT_CHECK(apfs_fs_read(&v, file, 0, output, size, &got) == 0 && got == size && memcmp(output, content, size) == 0);
	EVICT_CHECK(stats_match(&v, dir, true, 1, local_bytes, &generation));
	freed = w.freed;
	free_blocks = apfs_w_space(&w);
	EVICT_CHECK(apfs_fs_evict(&v, file, &bytes, &changed) == 0 && changed && bytes == local_bytes);
	EVICT_CHECK(w.freed - freed >= local_bytes / BS);
	EVICT_CHECK(apfs_fs_evict(&v, file, &bytes, &changed) == 0 && !changed && bytes == 0);
	EVICT_CHECK(apfs_fs_stat(&v, file, &st) == 0 && st.size == 0 && st.alloced == 0 &&
	    st.dataless_size == size && (st.bsd_flags & APFS_DATALESS_FLAGS) == APFS_DATALESS_FLAGS);
	EVICT_CHECK(apfs_fs_read(&v, file, 0, output, size, &got) == ENODATA && got == 0);
	EVICT_CHECK(stats_match(&v, dir, true, 1, 0, &got) && got != generation);
	EVICT_CHECK(apfs_wvol_flush(&v) == 0 && apfs_w_commit(&w) == 0);
	for (unsigned n = 0; n < 18; n++) {
		EVICT_CHECK(apfs_w_commit(&w) == 0);
	}
	EVICT_CHECK(apfs_w_space(&w) > free_blocks);
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);

	if (open_w(path, &w) != 0) {
		return 1;
	}
	EVICT_CHECK(apfs_wvol_open(&w, 0, &v) == 0);
	EVICT_CHECK(apfs_fs_lookup(&v, dir, "download", 8, &found, &dtype) == 0 && found == file && dtype == APFS_DT_REG);
	EVICT_CHECK(apfs_fs_stat(&v, file, &st) == 0 && st.alloced == 0 && st.dataless_size == size);
	EVICT_CHECK(apfs_fs_get_purgeable(&v, file, &info) == 0 && info.flags == 0);
	EVICT_CHECK(stats_match(&v, dir, true, 1, 0, &got));
	if (!keep_evicted) {
		EVICT_CHECK(apfs_fs_truncate(&v, file, size) == 0);
		EVICT_CHECK(apfs_fs_write(&v, file, offset, content + offset, local_bytes) == 0);
		EVICT_CHECK(apfs_fs_evict(&v, file, &bytes, &changed) == 0 && !changed && bytes == 0);
		EVICT_CHECK(apfs_fs_unset_dataless(&v, file, &changed) == 0 && changed);
		EVICT_CHECK(apfs_fs_get_purgeable(&v, file, &info) == 0 && info.flags == 0);
		EVICT_CHECK(apfs_fs_read(&v, file, 0, output, size, &got) == 0 && got == size && memcmp(output, content, size) == 0);
		EVICT_CHECK(stats_match(&v, dir, true, 1, local_bytes, &got));
		EVICT_CHECK(apfs_wvol_flush(&v) == 0 && apfs_w_commit(&w) == 0);
		apfs_wvol_close(&v);
		apfs_w_close(&w);
		close(fd_dev);

		if (open_w(path, &w) != 0) {
			return 1;
		}
		EVICT_CHECK(apfs_wvol_open(&w, 0, &v) == 0);
		EVICT_CHECK(apfs_fs_read(&v, file, 0, output, size, &got) == 0 && got == size && memcmp(output, content, size) == 0);
		EVICT_CHECK(apfs_fs_stat(&v, file, &st) == 0 && !(st.bsd_flags & APFS_DATALESS_FLAGS));
	}
	puts("evict: durable marking and cancellation, refusal and checkpoint recovery, block reclamation and directory accounting passed");
	if (!keep_evicted) {
		puts("evict: same-inode backfill and publication passed");
	}
	result = 0;
out:
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);
#undef EVICT_CHECK
	return result;
}

static int
cmd_purge_stats(const char *path)
{
	static struct apfs_w w;
	static struct apfs_wvol v;
	static uint8_t data[BS];
	const uint64_t root = APFS_ROOT_DIR_INO_NUM;
	const uint64_t start_ns = UINT64_C(1764400000000000000);
	const uint64_t mark = APFS_FPFS_PURGE_MARK | APFS_FPFS_PURGE_UID;
	const struct apfs_decmpfs_disk_header file_header = {
		.compression_magic = APFS_DECMPFS_MAGIC,
		.compression_type = APFS_DATALESS_FILE_TYPE,
		.uncompressed_size = 2 * BS,
	};
	const struct apfs_decmpfs_disk_header pkg_header = {
		.compression_magic = APFS_DECMPFS_MAGIC,
		.compression_type = APFS_DATALESS_PKG_TYPE,
		.uncompressed_size = BS,
	};
	struct apfs_fs_purge_totals totals;
	struct apfs_fs_purgeable info;
	struct apfs_fs_inode st;
	uint64_t scope, pack, timed, immediate, other, empty, bytes, generation;
	bool changed, orphaned;
	int result = 1;

#define PURGE_CHECK(expr) do { \
	if (!(expr)) { \
		fprintf(stderr, "purge-stats:%d: %s (%s)\n", __LINE__, #expr, w.why ? w.why : "unexpected result"); \
		goto out; \
	} \
} while (0)

	if (open_w(path, &w) != 0) {
		return 1;
	}
	PURGE_CHECK(apfs_wvol_open(&w, 0, &v) == 0);
	v.now = start_ns - 20;
	memset(data, 0x71, sizeof(data));
	PURGE_CHECK(apfs_fs_mkdir(&v, root, "provider", 0755, &scope) == 0);
	PURGE_CHECK(apfs_fs_set_sync_root(&v, scope, true, &changed) == 0 && changed);
	PURGE_CHECK(apfs_fs_mkdir(&v, scope, "bundle.pkg", 0755, &pack) == 0);
	PURGE_CHECK(apfs_fs_mkdir(&v, root, "empty", 0755, &empty) == 0);
	PURGE_CHECK(apfs_fs_create(&v, scope, "timed", 0644, &timed) == 0);
	PURGE_CHECK(apfs_fs_create(&v, pack, "immediate", 0644, &immediate) == 0);
	PURGE_CHECK(apfs_fs_create(&v, root, "other", 0644, &other) == 0);
	PURGE_CHECK(apfs_fs_write(&v, timed, BS, data, BS) == 0);
	PURGE_CHECK(apfs_fs_write(&v, immediate, 0, data, BS) == 0);
	PURGE_CHECK(apfs_fs_write(&v, other, 0, data, BS) == 0);
	PURGE_CHECK(apfs_fs_mark_purgeable_at(&v, timed, mark | 5, scope, v.now - 1, &changed) == EINVAL && !changed);
	PURGE_CHECK(apfs_fs_mark_purgeable_at(&v, timed, mark | (UINT64_C(501) << 32) | 5,
	    scope, start_ns, &changed) == 0 && changed);
	PURGE_CHECK(apfs_fs_mark_purgeable_at(&v, timed, mark | (UINT64_C(501) << 32) | 5,
	    scope, start_ns, &changed) == 0 && !changed);
	PURGE_CHECK(apfs_fs_mark_purgeable(&v, immediate, mark | (UINT64_C(502) << 32) | 4 | 0x400,
	    scope, &changed) == 0 && changed);
	PURGE_CHECK(apfs_fs_mark_purgeable(&v, other, mark | (UINT64_C(99) << 32) | 6 | 0x8000, 0, &changed) == 0);
	PURGE_CHECK(apfs_fs_setxattr(&v, timed, APFS_DECMPFS_XATTR_NAME, &file_header, sizeof(file_header), 0) == 0);
	PURGE_CHECK(apfs_fs_check_evict(&v, timed, start_ns - 1) == EAGAIN);
	PURGE_CHECK(apfs_fs_evict(&v, timed, &bytes, &changed) == EAGAIN && bytes == 0 && !changed);
	PURGE_CHECK(apfs_fs_purge_totals(&v, 0, 0, 0, start_ns - 1, &totals) == 0 &&
	    totals.count[0] == 2 && totals.bytes[0] == 2 * BS && totals.count[5] == 0);
	PURGE_CHECK(apfs_wvol_flush(&v) == 0 && apfs_w_commit(&w) == 0);
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);

	if (open_w(path, &w) != 0) {
		return 1;
	}
	PURGE_CHECK(apfs_wvol_open(&w, 0, &v) == 0);
	PURGE_CHECK(apfs_fs_get_purgeable(&v, timed, &info) == 0 && info.uid == 501 &&
	    info.start_ns == start_ns && info.sync_root == scope && info.bytes == BS);
	PURGE_CHECK(apfs_fs_get_purgeable(&v, immediate, &info) == 0 && info.uid == 502 && info.start_ns == 0);
	PURGE_CHECK(apfs_fs_purge_totals(&v, 0, 0, 501, start_ns, &totals) == 0 &&
	    totals.count[0] == 2 && totals.bytes[0] == 2 * BS && totals.count[4] == 0 && totals.count[6] == 1);
	PURGE_CHECK(apfs_fs_purge_totals(&v, 0, 0x200, 0, start_ns, &totals) == 0 &&
	    totals.count[0] == 1 && totals.count[5] == 1 && totals.bytes[5] == BS);
	PURGE_CHECK(apfs_fs_purge_totals(&v, scope, 0, 0, start_ns, &totals) == 0 &&
	    totals.bytes[0] == 2 * BS && totals.bytes[4] == BS && totals.bytes[5] == BS && totals.count[6] == 0);
	PURGE_CHECK(apfs_fs_purge_totals(&v, pack, 0x400, 0, start_ns, &totals) == 0 && totals.bytes[0] == BS);
	PURGE_CHECK(apfs_fs_purge_totals(&v, immediate, 0, 0, start_ns, &totals) == 0 && totals.bytes[4] == BS);
	PURGE_CHECK(apfs_fs_purge_totals(&v, empty, 0, 0, start_ns, &totals) == 0 && totals.count[0] == 0);
	PURGE_CHECK(apfs_fs_purge_totals(&v, root, 0, 0, start_ns, &totals) == 0 && totals.bytes[0] == 3 * BS);
	PURGE_CHECK(apfs_fs_purge_totals(&v, 0, 1, 0, start_ns, &totals) == EINVAL);

	v.now = start_ns;
	PURGE_CHECK(apfs_fs_enable_dir_stats(&v, scope, &changed) == 0 && changed);
	PURGE_CHECK(apfs_fs_set_dataless(&v, pack, &pkg_header, sizeof(pkg_header), &changed) == 0 && changed);
	PURGE_CHECK(apfs_fs_remove(&v, pack, "immediate", 9, true, &orphaned) == 0 && orphaned);
	PURGE_CHECK(apfs_fs_purge_totals(&v, pack, 0, 0, start_ns, &totals) == 0 && totals.bytes[0] == 0);
	PURGE_CHECK(apfs_fs_purge_totals(&v, 0, 0x400, 0, start_ns, &totals) == 0 && totals.count[0] == 0);
	PURGE_CHECK(apfs_fs_purge(&v, immediate) == 0);
	PURGE_CHECK(apfs_fs_unset_dataless(&v, pack, &changed) == 0 && changed);
	PURGE_CHECK(apfs_fs_check_evict(&v, timed, start_ns) == 0);
	PURGE_CHECK(apfs_fs_mark_purgeable(&v, timed, 0, 0, &changed) == 0 && changed);
	PURGE_CHECK(apfs_fs_check_evict(&v, timed, start_ns) == 0);
	PURGE_CHECK(apfs_fs_evict(&v, timed, &bytes, &changed) == 0 && changed && bytes == BS);
	PURGE_CHECK(apfs_fs_stat(&v, timed, &st) == 0 && st.dataless_size == 2 * BS && st.alloced == 0);
	PURGE_CHECK(apfs_fs_purge_totals(&v, scope, 0, 0, start_ns, &totals) == 0 && totals.bytes[0] == 0);
	PURGE_CHECK(stats_match(&v, scope, true, 2, 0, &generation));
	PURGE_CHECK(apfs_fs_truncate(&v, timed, 2 * BS) == 0);
	PURGE_CHECK(apfs_fs_write(&v, timed, BS, data, BS) == 0);
	PURGE_CHECK(apfs_fs_unset_dataless(&v, timed, &changed) == 0 && changed);
	PURGE_CHECK(stats_match(&v, scope, true, 2, BS, &generation));
	PURGE_CHECK(apfs_wvol_flush(&v) == 0 && apfs_w_commit(&w) == 0);
	puts("purge-stats: timed reopen, classification, subtree scope, package cleanup and explicit eviction passed");
	result = 0;
out:
	apfs_wvol_close(&v);
	apfs_w_close(&w);
	close(fd_dev);
	return result;
#undef PURGE_CHECK
}

int
main(int argc, char **argv)
{
	if (argc == 3 && strcmp(argv[1], "purge-stats") == 0) {
		return cmd_purge_stats(argv[2]);
	}
	if ((argc == 3 || (argc == 4 && strcmp(argv[3], "--keep-evicted") == 0)) &&
	    strcmp(argv[1], "evict") == 0) {
		return cmd_evict(argv[2], argc == 4);
	}
	if (argc == 3 && strcmp(argv[1], "dataless") == 0) {
		return cmd_dataless(argv[2]);
	}
	if ((argc == 3 || (argc == 4 && strcmp(argv[3], "--keep-partial") == 0)) &&
	    strcmp(argv[1], "dataless-ranges") == 0) {
		return cmd_dataless_ranges(argv[2], argc == 4);
	}
	if (argc >= 3 && strcmp(argv[1], "dataless-dir") == 0) {
		bool keep_placeholders = argc == 4 && strcmp(argv[3], "--keep-placeholders") == 0;

		if (argc == 3 || keep_placeholders) {
			return cmd_dataless_dir(argv[2], keep_placeholders);
		}
	}
	if (argc == 3 && strcmp(argv[1], "dir-stats") == 0) {
		return cmd_dir_stats(argv[2]);
	}
	if (argc == 3 && strcmp(argv[1], "sync-root") == 0) {
		return cmd_sync_root(argv[2]);
	}
	if (argc >= 3 && strcmp(argv[1], "purge") == 0) {
		return cmd_purge(argv[2]);
	}
	if (argc >= 5 && strcmp(argv[1], "ops2") == 0) {
		return cmd_ops2(argv[2], atoi(argv[3]), (uint32_t)atoi(argv[4]), argc > 5 ? atoi(argv[5]) : 10);
	}
	if (argc >= 5 && strcmp(argv[1], "ops") == 0) {
		return cmd_ops(argv[2], atoi(argv[3]), (uint32_t)atoi(argv[4]), argc > 5 ? atoi(argv[5]) : 10);
	}
	if (argc >= 4 && strcmp(argv[1], "files") == 0) {
		return cmd_files(argv[2], atoi(argv[3]), argc > 4 ? (uint32_t)atoi(argv[4]) : 1);
	}
	if (argc >= 4 && strcmp(argv[1], "mkdirs") == 0) {
		return cmd_mkdirs(argv[2], atoi(argv[3]), argc > 4 ? atoi(argv[4]) : 1000000);
	}
	if (argc == 3 && strcmp(argv[1], "queues") == 0) {
		return cmd_queues(argv[2]);
	}
	if (argc >= 3 && strcmp(argv[1], "commit") == 0) {
		return cmd_commit(argv[2], argc > 3 ? atoi(argv[3]) : 1);
	}
	if (argc == 3 && strcmp(argv[1], "repack") == 0) {
		return cmd_repack(argv[2]);
	}
	fprintf(stderr, "usage: apfs-wtest commit IMAGE [N] | repack IMAGE\n");
	return 2;
}
