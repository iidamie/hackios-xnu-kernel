/*
 * The 23G90 statistics ABI on the Ace 6 writer. Keep the totals and generation
 * together in an owned xattr so nested roots need no native APFS chain records.
 * A zero-generation record on the volume root indicates there may be enabled
 * directories. All mutations run in the same transaction as their file changes.
 */

#include "apfs_dir_stats.h"

#define STATS_EMBEDDED (APFS_XATTR_DATA_EMBEDDED | APFS_XATTR_FILE_SYSTEM_OWNED)
#define STATS_MAX_DEPTH 1024

static uint64_t
stats_key(uint64_t id, uint8_t type)
{
	return id | ((uint64_t)type << APFS_OBJ_TYPE_SHIFT);
}

static uint32_t
stats_xattr_key(uint64_t id, uint8_t *key)
{
	const uint16_t name_len = sizeof(APFS_DIR_STATS_XATTR);
	uint64_t hdr = stats_key(id, APFS_TYPE_XATTR);

	memcpy(key, &hdr, 8);
	memcpy(key + 8, &name_len, 2);
	memcpy(key + 10, APFS_DIR_STATS_XATTR, name_len);
	return 10 + name_len;
}

static int
stats_load_record(struct apfs_wvol *v, uint64_t dir, struct apfs_fs_dir_stats *out)
{
	uint8_t key[10 + sizeof(APFS_DIR_STATS_XATTR)], val[4 + sizeof(*out)];
	uint16_t flags, size;
	uint32_t len;
	int err;

	err = apfs_bt_get(&v->fs, key, stats_xattr_key(dir, key), val, sizeof(val), &len);
	if (err != 0) {
		return err;
	}
	if (len != sizeof(val)) {
		return EIO;
	}
	memcpy(&flags, val, 2);
	memcpy(&size, val + 2, 2);
	if (flags != STATS_EMBEDDED || size != sizeof(*out)) {
		return EIO;
	}
	memcpy(out, val + 4, sizeof(*out));
	if (out->generation == 0 && (dir != APFS_ROOT_DIR_INO_NUM || out->entries || out->bytes)) {
		return EIO;
	}
	return 0;
}

static int
stats_load(struct apfs_wvol *v, uint64_t dir, struct apfs_fs_dir_stats *out)
{
	int err = v->dir_stats_active ? stats_load_record(v, dir, out) : ENOENT;

	if (err == ENOENT) {
		memset(out, 0, sizeof(*out));
		return 0;
	}
	return err;
}

static int
stats_store(struct apfs_wvol *v, uint64_t dir, const struct apfs_fs_dir_stats *stats)
{
	uint8_t key[10 + sizeof(APFS_DIR_STATS_XATTR)], val[4 + sizeof(*stats)];
	uint16_t flags = STATS_EMBEDDED, size = sizeof(*stats);

	memcpy(val, &flags, 2);
	memcpy(val + 2, &size, 2);
	memcpy(val + 4, stats, sizeof(*stats));
	return apfs_bt_put(&v->fs, key, stats_xattr_key(dir, key), val, sizeof(val));
}

int
apfs_dir_stats_open(struct apfs_wvol *v)
{
	struct apfs_fs_dir_stats stats;
	int err = stats_load_record(v, APFS_ROOT_DIR_INO_NUM, &stats);

	v->dir_stats_active = err == 0;
	return err == ENOENT ? 0 : err;
}

static int
stats_add(uint64_t *value, uint64_t more)
{
	if (UINT64_MAX - *value < more) {
		return EOVERFLOW;
	}
	*value += more;
	return 0;
}

struct stats_dir {
	struct stats_dir *next;
	uint64_t id;
	unsigned depth;
};

struct stats_scan {
	struct apfs_wvol *v;
	struct apfs_fs_dir_stats *out;
	struct stats_dir *pending;
	uint64_t root, dir;
	unsigned depth;
};

static int
stats_scan_entry(void *ctx, const char *name, size_t len, uint64_t id, uint8_t type, uint64_t cookie)
{
	struct stats_scan *scan = ctx;
	struct apfs_fs_inode st;
	int err;

	(void)cookie;
	if (id == APFS_PRIV_DIR_INO_NUM || (type != APFS_DT_DIR && type != APFS_DT_REG)) {
		return 0;
	}
	err = apfs_fs_stat(scan->v, id, &st);
	if (err != 0) {
		return err == ENOENT ? EIO : err;
	}
	if (st.internal_flags & APFS_INODE_IS_APFS_PRIVATE) {
		return 0;
	}
	if (type != (st.mode >> 12)) {
		return EIO;
	}
	if (type == APFS_DT_REG) {
		if (st.nlink <= 0 || st.parent != scan->dir ||
		    (st.nlink > 1 && (strlen(st.name) != len || memcmp(st.name, name, len) != 0))) {
			return 0;
		}
		if (st.alloced < st.sparse) {
			return EIO;
		}
		if ((err = stats_add(&scan->out->bytes, st.alloced - st.sparse)) != 0) {
			return err;
		}
	} else {
		struct apfs_fs_dir_stats child;

		if (st.parent != scan->dir || id == scan->root || scan->depth == STATS_MAX_DEPTH) {
			return EIO;
		}
		if ((err = stats_load(scan->v, id, &child)) != 0) {
			return err;
		}
		if (child.generation) {
			if ((err = stats_add(&scan->out->entries, child.entries)) != 0 ||
			    (err = stats_add(&scan->out->bytes, child.bytes)) != 0) {
				return err;
			}
		} else {
			struct stats_dir *next = apfs_alloc(sizeof(*next));

			if (next == NULL) {
				return ENOMEM;
			}
			*next = (struct stats_dir){ scan->pending, id, scan->depth + 1 };
			scan->pending = next;
		}
	}
	return stats_add(&scan->out->entries, 1);
}

static int
stats_scan_subtree(struct apfs_wvol *v, uint64_t dir, struct apfs_fs_dir_stats *out)
{
	struct stats_scan scan = { .v = v, .out = out, .root = dir, .dir = dir };
	int err = apfs_fs_readdir(v, dir, APFS_COOKIE_FIRST, stats_scan_entry, &scan);

	while (scan.pending != NULL) {
		struct stats_dir *next = scan.pending;

		scan.pending = next->next;
		scan.dir = next->id;
		scan.depth = next->depth;
		apfs_free(next, sizeof(*next));
		if (err == 0) {
			err = apfs_fs_readdir(v, scan.dir, APFS_COOKIE_FIRST, stats_scan_entry, &scan);
		}
	}
	return err;
}

static int
stats_check_dir(struct apfs_wvol *v, uint64_t dir)
{
	struct apfs_fs_inode st;
	int err = apfs_fs_stat(v, dir, &st);

	if (err != 0) {
		return err;
	}
	if (dir == APFS_PRIV_DIR_INO_NUM || (st.internal_flags & APFS_INODE_IS_APFS_PRIVATE) ||
	    st.mode >> 12 != APFS_DT_DIR) {
		return EINVAL;
	}
	return 0;
}

int
apfs_fs_get_dir_stats(struct apfs_wvol *v, uint64_t dir, bool maintained_only, struct apfs_fs_dir_stats *out)
{
	int err = stats_check_dir(v, dir);

	if (err == 0 && (err = stats_load(v, dir, out)) == 0 && !out->generation) {
		err = maintained_only ? ENOTSUP : stats_scan_subtree(v, dir, out);
	}
	return err;
}

int
apfs_fs_recursive_gencount(struct apfs_wvol *v, uint64_t dir, uint64_t *out)
{
	struct apfs_fs_dir_stats stats;
	int err = stats_load(v, dir, &stats);

	if (err == 0) {
		*out = stats.generation;
	}
	return err;
}

int
apfs_dir_stats_enable(struct apfs_wvol *v, uint64_t dir, bool *changed)
{
	const struct apfs_fs_dir_stats marker = { 0 };
	struct apfs_fs_dir_stats stats;
	int err = apfs_fs_get_dir_stats(v, dir, false, &stats);

	*changed = false;
	if (err || stats.generation) {
		return err;
	}
	if (!v->dir_stats_active && dir != APFS_ROOT_DIR_INO_NUM &&
	    (err = stats_store(v, APFS_ROOT_DIR_INO_NUM, &marker)) != 0) {
		return err;
	}
	stats.generation = 1;
	if ((err = stats_store(v, dir, &stats)) == 0) {
		v->dir_stats_active = true;
		*changed = true;
	}
	return err;
}

enum { STATS_REMOVE = 1, STATS_ADD = 2, STATS_TOUCH = 4 };

struct stats_change {
	struct stats_change *next;
	struct apfs_fs_dir_stats stats;
	uint64_t id;
	unsigned paths;
};

static int
stats_collect(struct apfs_wvol *v, struct stats_change **head, uint64_t dir, unsigned path)
{
	for (unsigned depth = 0; dir && dir != APFS_PRIV_DIR_INO_NUM; depth++) {
		struct apfs_fs_dir_stats stats;
		struct apfs_fs_inode st;
		struct stats_change *change;
		int err;

		if (depth == STATS_MAX_DEPTH || dir < APFS_ROOT_DIR_INO_NUM || dir > APFS_OBJ_ID_MASK) {
			return EIO;
		}
		for (change = *head; change != NULL && change->id != dir; change = change->next) {
		}
		if (change != NULL) {
			if ((change->paths & path) == path) {
				break;
			}
			change->paths |= path;
		} else {
			if ((err = stats_load(v, dir, &stats)) != 0) {
				return err;
			}
			if (stats.generation) {
				change = apfs_alloc(sizeof(*change));
				if (change == NULL) {
					return ENOMEM;
				}
				*change = (struct stats_change){ *head, stats, dir, path };
				*head = change;
			}
		}
		if (dir == APFS_ROOT_DIR_INO_NUM) {
			break;
		}
		err = apfs_fs_stat(v, dir, &st);
		if (err != 0 || st.mode >> 12 != APFS_DT_DIR || st.parent == dir) {
			return err == 0 || err == ENOENT ? EIO : err;
		}
		dir = st.parent;
		if (dir == 0) {
			return EIO;
		}
	}
	return 0;
}

static int
stats_finish(struct apfs_wvol *v, struct stats_change *head, struct apfs_fs_dir_stats remove,
    struct apfs_fs_dir_stats add, int err)
{
	while (head != NULL) {
		struct stats_change *next = head->next;
		struct apfs_fs_dir_stats *s = &head->stats;

		if (err == 0 && (head->paths & STATS_REMOVE)) {
			if (s->entries < remove.entries || s->bytes < remove.bytes) {
				err = EIO;
			} else {
				s->entries -= remove.entries;
				s->bytes -= remove.bytes;
			}
		}
		if (err == 0 && (head->paths & STATS_ADD)) {
			err = stats_add(&s->entries, add.entries);
			if (err == 0) {
				err = stats_add(&s->bytes, add.bytes);
			}
		}
		if (err == 0 && (err = stats_add(&s->generation, 1)) == 0) {
			err = stats_store(v, head->id, s);
		}
		apfs_free(head, sizeof(*head));
		head = next;
	}
	/* The namespace/data mutation may already have occurred. */
	return err == ENOENT || err == EINVAL || err == ENOTDIR || err == ERANGE ? EIO : err;
}

static int
stats_move(struct apfs_wvol *v, uint64_t from, uint64_t to, uint64_t dir, struct apfs_fs_dir_stats totals)
{
	struct stats_change *head = NULL;
	int err;

	if (!v->dir_stats_active) {
		return 0;
	}
	err = stats_collect(v, &head, from, STATS_REMOVE);
	if (err == 0) {
		err = stats_collect(v, &head, to, STATS_ADD);
	}
	if (err == 0 && dir && from != to) {
		for (struct stats_change *p = head; p != NULL; p = p->next) {
			if (p->paths != (STATS_REMOVE | STATS_ADD)) {
				err = apfs_fs_get_dir_stats(v, dir, false, &totals);
				if (err == 0) {
					err = stats_add(&totals.entries, 1);
				}
				break;
			}
		}
	}
	return stats_finish(v, head, totals, totals, err);
}

int
apfs_dir_stats_move(struct apfs_wvol *v, uint64_t from, uint64_t to, uint64_t entries, uint64_t bytes)
{
	return stats_move(v, from, to, 0, (struct apfs_fs_dir_stats){ .entries = entries, .bytes = bytes });
}

int
apfs_dir_stats_move_directory(struct apfs_wvol *v, uint64_t from, uint64_t to, uint64_t dir)
{
	return stats_move(v, from, to, dir, (struct apfs_fs_dir_stats){ 0 });
}

struct stats_siblings {
	struct apfs_wvol *v;
	struct stats_change **head;
	uint64_t primary;
};

static int
stats_collect_sibling(void *ctx, const uint8_t *key, uint32_t klen, const uint8_t *val, uint32_t vlen)
{
	struct stats_siblings *links = ctx;
	uint64_t parent;

	(void)key;
	if (klen != 16 || vlen < 11) {
		return EIO;
	}
	memcpy(&parent, val, 8);
	/* Sibling paths change the generation, but bytes belong to the primary path. */
	return parent == links->primary ? 0 : stats_collect(links->v, links->head, parent, STATS_TOUCH);
}

int
apfs_dir_stats_write(struct apfs_wvol *v, uint64_t id, uint64_t parent, uint32_t nlink,
    uint64_t old_bytes, uint64_t new_bytes, bool *changed)
{
	struct stats_change *head = NULL;
	int err;

	*changed = false;
	if (!v->dir_stats_active || nlink == 0) {
		return 0;
	}
	err = stats_collect(v, &head, parent, STATS_REMOVE | STATS_ADD);
	if (err == 0 && nlink > 1) {
		struct stats_siblings links = { v, &head, parent };
		uint64_t lo = stats_key(id, APFS_TYPE_SIBLING_LINK), hi = stats_key(id, APFS_TYPE_SIBLING_LINK + 1);

		err = apfs_bt_walk(&v->fs, &lo, 8, &hi, 8, stats_collect_sibling, &links);
	}
	*changed = head != NULL;
	return stats_finish(v, head, (struct apfs_fs_dir_stats){ .bytes = old_bytes },
	    (struct apfs_fs_dir_stats){ .bytes = new_bytes }, err);
}
