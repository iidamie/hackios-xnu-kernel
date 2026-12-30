/*
 * Writing APFS: a volume's files. See apfs_fsw.h.
 */

#include "apfs_dir_stats.h"

#define VSB(v)  ((struct apfs_superblock *)(void *)(v)->vsb)

#ifdef ENOATTR
#define ENOATTR_APFS ENOATTR
#else
#define ENOATTR_APFS ENODATA
#endif
#define NXSB(w) ((struct apfs_nx_superblock *)(void *)(w)->nxsb)
#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif
#ifndef MAX
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif

static inline uint64_t
jkey(uint64_t id, uint8_t type)
{
	return (id & APFS_OBJ_ID_MASK) | (uint64_t)type << APFS_OBJ_TYPE_SHIFT;
}

static int
fail(struct apfs_wvol *v, int err, const char *why)
{
	v->w->why = why;
	apfs_log("write: %s\n", why);
	return err;
}

/* ---- the volume ---- */

int
apfs_wvol_open(struct apfs_w *w, uint32_t index, struct apfs_wvol *v)
{
	struct apfs_nx_superblock *nx = NXSB(w);
	struct apfs_superblock *vsb;
	struct apfs_omap_phys *om;
	uint8_t *blk;
	int err;

	memset(v, 0, sizeof(*v));
	v->w = w;
	v->index = index;
	if (index >= APFS_NX_MAX_FILE_SYSTEMS || nx->nx_fs_oid[index] == 0) {
		return fail(v, ENOENT, "no such volume");
	}
	v->vsb_oid = nx->nx_fs_oid[index];
	v->vsb = apfs_alloc(w->bs);
	v->omap_phys = apfs_alloc(w->bs);
	v->nx_omap_phys = apfs_alloc(w->bs);
	if (v->vsb == NULL || v->omap_phys == NULL || v->nx_omap_phys == NULL) {
		apfs_wvol_close(v);
		return ENOMEM;
	}
	/* the container's object map, which says where the volume superblock is */
	v->nx_omap_addr = (uint64_t)nx->nx_omap_oid;
	if ((err = apfs_w_read(w, v->nx_omap_addr, &blk)) != 0) {
		goto out;
	}
	memcpy(v->nx_omap_phys, blk, w->bs);
	om = (struct apfs_omap_phys *)(void *)v->nx_omap_phys;
	v->nx_omap = (struct apfs_wtree){ .w = w, .subtype = APFS_OBJECT_TYPE_OMAP, .physical = true, .root = om->om_tree_oid,
		.key_size = 16, .val_size = 16, .cmp = apfs_cmp_omap };
	if ((err = apfs_omap_lookup(&v->nx_omap, v->vsb_oid, &v->vsb_addr)) != 0 || (err = apfs_w_read(w, v->vsb_addr, &blk)) != 0) {
		goto out;
	}
	memcpy(v->vsb, blk, w->bs);
	vsb = VSB(v);
	if (vsb->apfs_magic != APFS_MAGIC_VOL || (vsb->apfs_incompatible_features & ~(APFS_INCOMPAT_CASE_INSENSITIVE |
	    APFS_INCOMPAT_NORMALIZATION_INSENSITIVE)) != 0 || vsb->apfs_num_snapshots != 0 ||
	    (vsb->apfs_fs_flags & 1) == 0 /* APFS_FS_UNENCRYPTED */) {
		err = fail(v, ENOTSUP, "a volume this writer does not change: sealed, encrypted, with snapshots, or of features unknown");
		goto out;
	}
	v->case_fold = (vsb->apfs_incompatible_features & APFS_INCOMPAT_CASE_INSENSITIVE) != 0;
	/* its object map and trees */
	v->omap_addr = (uint64_t)vsb->apfs_omap_oid;
	if ((err = apfs_w_read(w, v->omap_addr, &blk)) != 0) {
		goto out;
	}
	memcpy(v->omap_phys, blk, w->bs);
	om = (struct apfs_omap_phys *)(void *)v->omap_phys;
	if (om->om_snap_count != 0) {
		err = fail(v, ENOTSUP, "a volume with snapshots in its object map");
		goto out;
	}
	v->omap = (struct apfs_wtree){ .w = w, .subtype = APFS_OBJECT_TYPE_OMAP, .physical = true, .root = om->om_tree_oid,
		.key_size = 16, .val_size = 16, .cmp = apfs_cmp_omap };
	v->fs = (struct apfs_wtree){ .w = w, .subtype = APFS_OBJECT_TYPE_FSTREE, .physical = false, .omap = &v->omap,
		.root = vsb->apfs_root_tree_oid, .cmp = apfs_cmp_fs };
	v->extref = (struct apfs_wtree){ .w = w, .subtype = APFS_OBJECT_TYPE_BLOCKREFTREE, .physical = true,
		.root = vsb->apfs_extentref_tree_oid, .cmp = apfs_cmp_fs };
	if ((err = apfs_dir_stats_open(v)) == 0) {
		return 0;
	}
out:
	apfs_wvol_close(v);
	return err;
}

void
apfs_wvol_close(struct apfs_wvol *v)
{
	uint32_t bs = v->w != NULL ? v->w->bs : 4096;

	if (v->vsb != NULL) {
		apfs_free(v->vsb, bs);
	}
	if (v->omap_phys != NULL) {
		apfs_free(v->omap_phys, bs);
	}
	if (v->nx_omap_phys != NULL) {
		apfs_free(v->nx_omap_phys, bs);
	}
	memset(v, 0, sizeof(*v));
}

/* A physical object's new copy, CONTENT as its contents: in a new block (the old one freed), or where it is if fresh */
static int
put_physical(struct apfs_w *w, uint64_t *addr, const uint8_t *content, uint32_t type, uint32_t subtype)
{
	uint8_t *blk;
	uint64_t to;
	int err;

	if ((err = apfs_w_cow(w, *addr, &to, &blk)) != 0) {
		return err;
	}
	memcpy(blk, content, w->bs);
	apfs_w_obj_init(blk, to, w->xid, type, subtype);
	apfs_w_dirty(w, to);
	*addr = to;
	return 0;
}

int
apfs_wvol_flush(struct apfs_wvol *v)
{
	struct apfs_w *w = v->w;
	struct apfs_superblock *vsb = VSB(v);
	struct apfs_omap_phys *om = (struct apfs_omap_phys *)(void *)v->omap_phys;
	uint8_t *blk;
	uint64_t to;
	int err;

	/* the volume's object map object: where its tree's root is now (counted to the volume, as its own blocks are) */
	{
		int64_t delta = 0;

		w->account = &delta;
		om->om_tree_oid = v->omap.root;
		err = put_physical(w, &v->omap_addr, v->omap_phys, APFS_OBJ_PHYSICAL | APFS_OBJECT_TYPE_OMAP, 0);
		w->account = NULL;
		vsb->apfs_fs_alloc_count += (uint64_t)delta;
		if (err != 0) {
			return err;
		}
	}
	/* the volume superblock: a virtual object, written anew and placed through the container's object map */
	vsb->apfs_omap_oid = v->omap_addr;
	vsb->apfs_extentref_tree_oid = v->extref.root;
	vsb->apfs_last_mod_time = v->now;
	if ((err = apfs_w_alloc(w, &to, &blk)) != 0) {
		return err;
	}
	memcpy(blk, v->vsb, w->bs);
	apfs_w_obj_init(blk, v->vsb_oid, w->xid, APFS_OBJ_VIRTUAL | APFS_OBJECT_TYPE_FS, 0);
	apfs_w_dirty(w, to);
	if ((err = apfs_omap_set(&v->nx_omap, v->vsb_oid, to, true)) != 0) {
		return err;
	}
	v->vsb_addr = to;
	/* the container's object map object, and the container superblock naming it */
	((struct apfs_omap_phys *)(void *)v->nx_omap_phys)->om_tree_oid = v->nx_omap.root;
	if ((err = put_physical(w, &v->nx_omap_addr, v->nx_omap_phys, APFS_OBJ_PHYSICAL | APFS_OBJECT_TYPE_OMAP, 0)) != 0) {
		return err;
	}
	NXSB(w)->nx_omap_oid = v->nx_omap_addr;
	return 0;
}

const char *
apfs_wvol_name(struct apfs_wvol *v)
{
	return (const char *)VSB(v)->apfs_volname;
}

/* ---- an operation: the blocks it allocates and frees counted to the volume ---- */

static void
op_begin(struct apfs_wvol *v)
{
	if (v->depth++ == 0) {
		v->delta = 0;
		v->w->account = &v->delta;
	}
}

static int
op_end(struct apfs_wvol *v, int err)
{
	if (--v->depth == 0) {
		v->w->account = NULL;
		VSB(v)->apfs_fs_alloc_count += (uint64_t)v->delta;
		v->delta = 0;
	}
	return err;
}

#define S_TYPE(m)       ((m) & 0170000)
#define S_DIR           0040000
#define S_REG           0100000
#define S_LNK           0120000
#define APFS_BSD_IMMUTABLE_APPEND 0x00060006u

static uint8_t
dtype_of(uint16_t mode)
{
	return (uint8_t)(S_TYPE(mode) >> 12);   /* (DT_* are S_IF* shifted down: DT_DIR 4, DT_REG 8, DT_LNK 10 ...) */
}

/* ---- an inode, in memory ---- */

#define XF_MAX 16

struct xfield {
	uint8_t        type, flags;
	uint16_t       size;
	const uint8_t *data;
};

struct ino {
	uint64_t             id;
	uint8_t             *val;               /* bs bytes: the record's value as read, then as last stored */
	uint32_t             len;
	struct xfield        other[XF_MAX];     /* the fields not taken apart below, kept as they are */
	int                  nother;
	bool                 has_ds;
	struct apfs_j_dstream ds;
	uint64_t             sparse;            /* SPARSE_BYTES; 0: no such field */
	uint32_t             docid;             /* DOCUMENT_ID; 0: none */
	bool                 has_rdev;
	uint32_t             rdev;
	bool                 has_name;
	char                 name[256];
};

#define IV(i)   ((struct apfs_j_inode_val *)(void *)(i)->val)

static int
ino_parse(struct ino *i)
{
	const uint32_t fixed = (uint32_t)sizeof(struct apfs_j_inode_val);
	uint16_t num, used;
	uint32_t data;

	i->nother = 0;
	i->has_ds = i->has_rdev = i->has_name = false;
	i->sparse = 0;
	i->docid = 0;
	memset(&i->ds, 0, sizeof(i->ds));
	if (i->len < fixed) {
		return EIO;
	}
	if (i->len == fixed) {
		return 0;
	}
	if (i->len < fixed + 4) {
		return EIO;
	}
	memcpy(&num, i->val + fixed, 2);
	memcpy(&used, i->val + fixed + 2, 2);
	data = fixed + 4 + 4u * num;
	if (num > XF_MAX || data + used > i->len) {
		return EIO;
	}
	for (uint16_t k = 0; k < num; k++) {
		const uint8_t *h = i->val + fixed + 4 + 4u * k;
		struct xfield x = { h[0], h[1], 0, i->val + data };

		memcpy(&x.size, h + 2, 2);
		if (data + x.size > i->len) {
			return EIO;
		}
		data += (x.size + 7u) & ~7u;
		switch (x.type) {
		case APFS_INO_EXT_TYPE_DSTREAM:
			if (x.size < sizeof(i->ds)) {
				return EIO;
			}
			memcpy(&i->ds, x.data, sizeof(i->ds));
			i->has_ds = true;
			break;
		case APFS_INO_EXT_TYPE_SPARSE_BYTES:
			if (x.size >= 8) {
				memcpy(&i->sparse, x.data, 8);
			}
			break;
		case APFS_INO_EXT_TYPE_DOCUMENT_ID:
			if (x.size >= 4) {
				memcpy(&i->docid, x.data, 4);
			}
			break;
		case APFS_INO_EXT_TYPE_RDEV:
			if (x.size >= 4) {
				memcpy(&i->rdev, x.data, 4);
				i->has_rdev = true;
			}
			break;
		case APFS_INO_EXT_TYPE_NAME:
			if (x.size == 0 || x.size > sizeof(i->name) || x.data[x.size - 1] != 0) {
				return EIO;
			}
			memcpy(i->name, x.data, x.size);
			i->has_name = true;
			break;
		default:
			i->other[i->nother++] = x;
			break;
		}
	}
	return 0;
}

static void
ino_free(struct apfs_wvol *v, struct ino *i)
{
	if (i->val != NULL) {
		apfs_free(i->val, v->w->bs);
		i->val = NULL;
	}
}

static int
ino_load(struct apfs_wvol *v, uint64_t id, struct ino *i)
{
	uint64_t key = jkey(id, APFS_TYPE_INODE);
	int err;

	memset(i, 0, sizeof(*i));
	i->id = id;
	if ((i->val = apfs_alloc(v->w->bs)) == NULL) {
		return ENOMEM;
	}
	if ((err = apfs_bt_get(&v->fs, &key, 8, i->val, v->w->bs, &i->len)) != 0 ||
	    (err = (i->len > v->w->bs ? EIO : ino_parse(i))) != 0) {
		ino_free(v, i);
		return err == EIO ? fail(v, EIO, "an inode record that does not hold together") : err;
	}
	return 0;
}

/* A new inode in memory, its fixed part zero */
static int
ino_new(struct apfs_wvol *v, uint64_t id, struct ino *i)
{
	memset(i, 0, sizeof(*i));
	i->id = id;
	if ((i->val = apfs_alloc(v->w->bs)) == NULL) {
		return ENOMEM;
	}
	i->len = (uint32_t)sizeof(struct apfs_j_inode_val);
	return 0;
}

static void
xf_add(struct xfield *xs, int *n, uint8_t type, uint8_t flags, const void *data, uint16_t size)
{
	xs[*n] = (struct xfield){ type, flags, size, (const uint8_t *)data };
	(*n)++;
}

/* The inode written back: its fields put together (in type order), its flags made to agree with them */
static int
ino_store(struct apfs_wvol *v, struct ino *i)
{
	const uint32_t fixed = (uint32_t)sizeof(struct apfs_j_inode_val), bs = v->w->bs;
	struct xfield xs[XF_MAX + 8];
	uint8_t *out;
	uint64_t key = jkey(i->id, APFS_TYPE_INODE);
	uint32_t at, used = 0;
	uint16_t u16;
	int n = 0, err;

	for (int k = 0; k < i->nother; k++) {
		xs[n++] = i->other[k];
	}
	if (i->docid != 0) {
		xf_add(xs, &n, APFS_INO_EXT_TYPE_DOCUMENT_ID, APFS_XF_DO_NOT_COPY, &i->docid, 4);
	}
	if (i->has_name) {
		xf_add(xs, &n, APFS_INO_EXT_TYPE_NAME, APFS_XF_DO_NOT_COPY, i->name, (uint16_t)(strlen(i->name) + 1));
	}
	if (i->has_ds) {
		xf_add(xs, &n, APFS_INO_EXT_TYPE_DSTREAM, APFS_XF_SYSTEM_FIELD, &i->ds, (uint16_t)sizeof(i->ds));
	}
	if (i->sparse != 0) {
		xf_add(xs, &n, APFS_INO_EXT_TYPE_SPARSE_BYTES, APFS_XF_SYSTEM_FIELD | APFS_XF_CHILDREN_INHERIT, &i->sparse, 8);
		IV(i)->internal_flags |= APFS_INODE_IS_SPARSE;
	} else {
		IV(i)->internal_flags &= ~(uint64_t)APFS_INODE_IS_SPARSE;
	}
	if (i->has_rdev) {
		xf_add(xs, &n, APFS_INO_EXT_TYPE_RDEV, 0, &i->rdev, 4);
	}
	for (int a = 1; a < n; a++) {
		for (int b = a; b > 0 && xs[b - 1].type > xs[b].type; b--) {
			struct xfield t = xs[b];

			xs[b] = xs[b - 1];
			xs[b - 1] = t;
		}
	}
	for (int k = 0; k < n; k++) {
		used += (xs[k].size + 7u) & ~7u;
	}
	if (fixed + (n ? 4u + 4u * n + used : 0) > bs) {
		return fail(v, EIO, "an inode's fields do not fit");
	}
	if ((out = apfs_alloc(bs)) == NULL) {
		return ENOMEM;
	}
	memcpy(out, i->val, fixed);
	at = fixed;
	if (n != 0) {
		u16 = (uint16_t)n;
		memcpy(out + fixed, &u16, 2);
		u16 = (uint16_t)used;
		memcpy(out + fixed + 2, &u16, 2);
		at = fixed + 4 + 4u * n;
		for (int k = 0; k < n; k++) {
			uint8_t *h = out + fixed + 4 + 4u * k;

			h[0] = xs[k].type;
			h[1] = xs[k].flags;
			memcpy(h + 2, &xs[k].size, 2);
			memcpy(out + at, xs[k].data, xs[k].size);
			at += (xs[k].size + 7u) & ~7u;
		}
	}
	err = apfs_bt_put(&v->fs, &key, 8, out, at);
	if (err == 0) {
		memcpy(i->val, out, at);
		memset(i->val + at, 0, bs - at);
		i->len = at;
		err = ino_parse(i);
	}
	apfs_free(out, bs);
	return err;
}

static void
touch(struct apfs_wvol *v, struct ino *i, bool modified)
{
	IV(i)->change_time = v->now;
	if (modified) {
		IV(i)->mod_time = v->now;
		if (++IV(i)->write_generation_counter == 0) {
			IV(i)->write_generation_counter = 1;
		}
	}
}

int
apfs_fs_stat(struct apfs_wvol *v, uint64_t id, struct apfs_fs_inode *o)
{
	struct ino i;
	int err;

	if ((err = ino_load(v, id, &i)) != 0) {
		return err;
	}
	memset(o, 0, sizeof(*o));
	o->id = id;
	o->parent = IV(&i)->parent_id;
	o->stream = IV(&i)->private_id;
	o->mode = IV(&i)->mode;
	o->owner = IV(&i)->owner;
	o->group = IV(&i)->group;
	o->bsd_flags = IV(&i)->bsd_flags;
	o->pclass = IV(&i)->default_protection_class;
	o->gencount = IV(&i)->write_generation_counter;
	o->docid = i.docid;
	o->rdev = i.has_rdev ? i.rdev : 0;
	o->nlink = IV(&i)->nlink;
	o->btime = IV(&i)->create_time;
	o->mtime = IV(&i)->mod_time;
	o->ctime = IV(&i)->change_time;
	o->atime = IV(&i)->access_time;
	o->internal_flags = IV(&i)->internal_flags;
	o->size = i.has_ds ? i.ds.size : 0;
	o->dataless_size = (o->bsd_flags & APFS_BSD_DATALESS) ? IV(&i)->uncompressed_size : 0;
	o->alloced = i.has_ds ? i.ds.alloced_size : 0;
	o->sparse = i.sparse;
	if (i.has_name) {
		memcpy(o->name, i.name, sizeof(o->name));
	}
	ino_free(v, &i);
	return 0;
}

int
apfs_fs_setattr(struct apfs_wvol *v, uint64_t id, uint32_t mask, const struct apfs_fs_attr *a)
{
	struct ino i;
	int err;

	op_begin(v);
	if ((err = ino_load(v, id, &i)) != 0) {
		return op_end(v, err);
	}
	if (mask & APFS_SET_MODE) {
		IV(&i)->mode = (uint16_t)(S_TYPE(IV(&i)->mode) | (a->mode & 07777));
	}
	if (mask & APFS_SET_OWNER) {
		IV(&i)->owner = a->owner;
	}
	if (mask & APFS_SET_GROUP) {
		IV(&i)->group = a->group;
	}
	if (mask & APFS_SET_FLAGS) {
		uint32_t preserved = (IV(&i)->bsd_flags & APFS_BSD_DATALESS) ? APFS_DATALESS_FLAGS : APFS_BSD_DATALESS;

		IV(&i)->bsd_flags = (IV(&i)->bsd_flags & preserved) | (a->bsd_flags & ~preserved);
	}
	if (mask & APFS_SET_PCLASS) {
		IV(&i)->default_protection_class = a->pclass;
		IV(&i)->internal_flags |= APFS_INODE_PROT_CLASS_EXPLICIT;
	}
	if (mask & APFS_SET_GENCOUNT) {
		IV(&i)->write_generation_counter = a->gencount;
	}
	if (mask & APFS_SET_DOCID) {
		i.docid = a->docid;
		if (a->docid >= VSB(v)->apfs_next_doc_id) {
			VSB(v)->apfs_next_doc_id = a->docid + 1;
		}
	}
	if (mask & APFS_SET_MTIME) {
		IV(&i)->mod_time = a->mtime;
	}
	if (mask & APFS_SET_ATIME) {
		IV(&i)->access_time = a->atime;
	}
	if (mask & APFS_SET_BTIME) {
		IV(&i)->create_time = a->btime;
	}
	IV(&i)->change_time = (mask & APFS_SET_CTIME) ? a->ctime : v->now;
	err = ino_store(v, &i);
	ino_free(v, &i);
	return op_end(v, err);
}

int
apfs_fs_set_sync_root(struct apfs_wvol *v, uint64_t id, bool enabled, bool *changed)
{
	struct ino i;
	int err;

	*changed = false;
	op_begin(v);
	if ((err = ino_load(v, id, &i)) != 0) {
		return op_end(v, err);
	}
	if (S_TYPE(IV(&i)->mode) != S_DIR) {
		err = ENOTDIR;
	} else if (!!(IV(&i)->internal_flags & APFS_INODE_IS_SYNC_ROOT) != enabled) {
		if (enabled) {
			IV(&i)->internal_flags |= APFS_INODE_IS_SYNC_ROOT;
		} else {
			IV(&i)->internal_flags &= ~(uint64_t)APFS_INODE_IS_SYNC_ROOT;
		}
		IV(&i)->change_time = v->now;
		err = ino_store(v, &i);
		*changed = err == 0;
	}
	ino_free(v, &i);
	return op_end(v, err);
}

int
apfs_fs_enable_dir_stats(struct apfs_wvol *v, uint64_t dir, bool *changed)
{
	int err;

	op_begin(v);
	err = apfs_dir_stats_enable(v, dir, changed);
	return op_end(v, err);
}

int
apfs_fs_find_sync_root(struct apfs_wvol *v, uint64_t id, bool include_self, uint64_t *root)
{
	*root = 0;
	for (unsigned depth = 0; depth < 1024; depth++) {
		struct apfs_fs_inode st;
		int err;

		if (id < APFS_ROOT_DIR_INO_NUM || id > APFS_OBJ_ID_MASK) {
			return EIO;
		}
		if ((err = apfs_fs_stat(v, id, &st)) != 0) {
			return depth == 0 ? err : EIO;
		}
		if (depth != 0 && S_TYPE(st.mode) != S_DIR) {
			return EIO;
		}
		if ((include_self || depth != 0) && S_TYPE(st.mode) == S_DIR &&
		    (st.internal_flags & APFS_INODE_IS_SYNC_ROOT)) {
			*root = id;
			return 0;
		}
		if (id == APFS_ROOT_DIR_INO_NUM || st.parent == APFS_PRIV_DIR_INO_NUM) {
			return 0;
		}
		if (st.parent == id) {
			return EIO;
		}
		id = st.parent;
	}
	return ELOOP;
}

/* ---- directory records ---- */

struct drec {
	uint64_t id;
	uint64_t date_added;
	uint16_t flags;         /* the d_type in the low four bits */
	uint64_t sibling;       /* 0: none */
};

#define DREC_KEY_MAX (12 + 256)

/* A directory record's key for NAME (LEN bytes) in PARENT into KEY, its length; 0 for a name of no or too many bytes */
static uint32_t
drec_key(struct apfs_wvol *v, uint64_t parent, const char *name, size_t len, uint8_t *key)
{
	uint32_t hash = 0, nlh;
	uint64_t hdr = jkey(parent, APFS_TYPE_DIR_REC);

	if (len == 0 || len > 255) {
		return 0;
	}
	for (size_t k = 0; k < len; k++) {
		if (name[k] == 0) {
			return 0;
		}
	}
	(void)apfs_name_hash(name, len, v->case_fold, &hash);
	memcpy(key, &hdr, 8);
	nlh = (hash << APFS_J_DREC_HASH_SHIFT) | (uint32_t)((len + 1) & APFS_J_DREC_LEN_MASK);
	memcpy(key + 8, &nlh, 4);
	memcpy(key + 12, name, len);
	key[12 + len] = 0;
	return (uint32_t)(12 + len + 1);
}

static int
drec_decode(const uint8_t *val, uint32_t vlen, struct drec *d)
{
	if (vlen < 18) {
		return EIO;
	}
	memset(d, 0, sizeof(*d));
	memcpy(&d->id, val, 8);
	memcpy(&d->date_added, val + 8, 8);
	memcpy(&d->flags, val + 16, 2);
	if (vlen >= 18 + 4 + 4 + 8 && val[18 + 4] == APFS_DREC_EXT_TYPE_SIBLING_ID) {
		memcpy(&d->sibling, val + 18 + 8, 8);
	}
	return 0;
}

static int
drec_get(struct apfs_wvol *v, const uint8_t *key, uint32_t klen, struct drec *d)
{
	uint8_t val[64];
	uint32_t vlen;
	int err;

	if ((err = apfs_bt_get(&v->fs, key, klen, val, sizeof(val), &vlen)) != 0) {
		return err;
	}
	return drec_decode(val, vlen > sizeof(val) ? sizeof(val) : vlen, d) != 0 ? fail(v, EIO, "a short directory record") : 0;
}

static int
drec_put(struct apfs_wvol *v, const uint8_t *key, uint32_t klen, const struct drec *d)
{
	uint8_t val[18 + 4 + 4 + 8];
	uint32_t vlen = 18;

	memset(val, 0, sizeof(val));
	memcpy(val, &d->id, 8);
	memcpy(val + 8, &d->date_added, 8);
	memcpy(val + 16, &d->flags, 2);
	if (d->sibling != 0) {
		uint16_t num = 1, used = 8, size = 8;

		memcpy(val + 18, &num, 2);
		memcpy(val + 20, &used, 2);
		val[22] = APFS_DREC_EXT_TYPE_SIBLING_ID;
		val[23] = 0;
		memcpy(val + 24, &size, 2);
		memcpy(val + 26, &d->sibling, 8);
		vlen = sizeof(val);
	}
	return apfs_bt_put(&v->fs, key, klen, val, vlen);
}

int
apfs_fs_lookup(struct apfs_wvol *v, uint64_t parent, const char *name, size_t len, uint64_t *id, uint8_t *dtype)
{
	uint8_t key[DREC_KEY_MAX];
	uint32_t klen = drec_key(v, parent, name, len, key);
	struct drec d;
	int err;

	if (klen == 0) {
		return len > 255 ? ENAMETOOLONG : ENOENT;
	}
	if ((err = drec_get(v, key, klen, &d)) != 0) {
		return err;
	}
	*id = d.id;
	*dtype = (uint8_t)(d.flags & APFS_DREC_TYPE_MASK);
	return 0;
}

struct rd_ctx {
	uint64_t          dir;
	uint32_t          hash;             /* the hash the walk starts at, and how many of it to pass over */
	uint32_t          skip;
	uint32_t          last_hash, run;   /* the hash of the entry before, and how many of it there were */
	bool              started;
	apfs_fs_dirent_cb cb;
	void             *ctx;
	int               stopped;
};

static int
rd_cb(void *c, const uint8_t *key, uint32_t klen, const uint8_t *val, uint32_t vlen)
{
	struct rd_ctx *rc = c;
	struct drec d;
	uint64_t hdr;
	uint32_t nlh, h;
	int r;

	memcpy(&hdr, key, 8);
	if ((hdr & APFS_OBJ_ID_MASK) != rc->dir || (uint8_t)(hdr >> APFS_OBJ_TYPE_SHIFT) != APFS_TYPE_DIR_REC) {
		return -1;
	}
	if (klen < 13 || drec_decode(val, vlen, &d) != 0) {
		return EIO;
	}
	memcpy(&nlh, key + 8, 4);
	h = nlh & ~(uint32_t)APFS_J_DREC_LEN_MASK;
	if (rc->started && h == rc->last_hash) {
		rc->run++;
	} else {
		rc->last_hash = h;
		rc->run = 0;
		rc->started = true;
	}
	if (h == rc->hash && rc->run < rc->skip) {
		return 0;               /* (given out before) */
	}
	r = rc->cb(rc->ctx, (const char *)key + 12, strnlen((const char *)key + 12, klen - 12), d.id,
	    (uint8_t)(d.flags & APFS_DREC_TYPE_MASK), APFS_COOKIE_FIRST + (((uint64_t)h << 16) | (rc->run + 1)));
	if (r != 0) {
		rc->stopped = r;
		return r;
	}
	return 0;
}

int
apfs_fs_readdir(struct apfs_wvol *v, uint64_t dir, uint64_t cookie, apfs_fs_dirent_cb cb, void *ctx)
{
	struct rd_ctx rc;
	uint8_t lo[12];
	uint64_t hdr = jkey(dir, APFS_TYPE_DIR_REC), hi = jkey(dir, APFS_TYPE_DIR_REC + 1);
	int err;

	if (cookie >= APFS_COOKIE_END) {
		return 0;
	}
	memset(&rc, 0, sizeof(rc));
	rc.dir = dir;
	rc.cb = cb;
	rc.ctx = ctx;
	if (cookie > APFS_COOKIE_FIRST) {
		cookie -= APFS_COOKIE_FIRST;
		rc.hash = (uint32_t)(cookie >> 16) & ~(uint32_t)APFS_J_DREC_LEN_MASK;
		rc.skip = (uint32_t)(cookie & 0xffff);
	}
	memcpy(lo, &hdr, 8);
	memcpy(lo + 8, &rc.hash, 4);
	/* (a key of the hash alone, no name: not after any entry of that hash) */
	err = apfs_bt_walk(&v->fs, lo, 12, &hi, 8, rd_cb, &rc);
	if (rc.stopped != 0) {
		return rc.stopped;
	}
	return err == -1 ? 0 : err;
}

int
apfs_fs_readdir_dataless(struct apfs_wvol *v, uint64_t dir, uint64_t cookie, apfs_fs_dirent_cb cb, void *ctx)
{
	struct apfs_fs_dataless_dir info;
	struct apfs_fs_inode st;
	int err = apfs_fs_stat(v, dir, &st);

	if (err) {
		return err;
	}
	if (S_TYPE(st.mode) != S_DIR || !(st.bsd_flags & APFS_BSD_DATALESS)) {
		return EINVAL;
	}
	err = apfs_fs_dataless_dir_info(v, dir, &info);
	return err ? err : apfs_fs_readdir(v, dir, cookie, cb, ctx);
}

/* ---- siblings: the names of an inode with several ---- */

static int
sib_put(struct apfs_wvol *v, uint64_t id, uint64_t sid, uint64_t parent, const char *name)
{
	uint8_t key[16], val[8 + 2 + 256];
	uint64_t h = jkey(id, APFS_TYPE_SIBLING_LINK), mk = jkey(sid, APFS_TYPE_SIBLING_MAP);
	uint16_t nl = (uint16_t)(strlen(name) + 1);
	int err;

	memcpy(key, &h, 8);
	memcpy(key + 8, &sid, 8);
	memcpy(val, &parent, 8);
	memcpy(val + 8, &nl, 2);
	memcpy(val + 10, name, nl);
	if ((err = apfs_bt_put(&v->fs, key, 16, val, 10u + nl)) != 0) {
		return err;
	}
	return apfs_bt_put(&v->fs, &mk, 8, &id, 8);
}

static int
sib_del(struct apfs_wvol *v, uint64_t id, uint64_t sid)
{
	uint8_t key[16];
	uint64_t h = jkey(id, APFS_TYPE_SIBLING_LINK), mk = jkey(sid, APFS_TYPE_SIBLING_MAP);
	int err;

	memcpy(key, &h, 8);
	memcpy(key + 8, &sid, 8);
	if ((err = apfs_bt_del(&v->fs, key, 16)) != 0) {
		return err;
	}
	return apfs_bt_del(&v->fs, &mk, 8);
}

struct sib_first {
	uint64_t id;
	uint64_t sid, parent;
	uint32_t count;
	char     name[256];
};

static int
sib_cb(void *c, const uint8_t *key, uint32_t klen, const uint8_t *val, uint32_t vlen)
{
	struct sib_first *sf = c;
	uint64_t h, sid, parent;
	uint16_t nl;

	memcpy(&h, key, 8);
	if ((h & APFS_OBJ_ID_MASK) != sf->id || (uint8_t)(h >> APFS_OBJ_TYPE_SHIFT) != APFS_TYPE_SIBLING_LINK) {
		return -1;
	}
	if (klen < 16 || vlen < 11) {
		return EIO;
	}
	memcpy(&sid, key + 8, 8);
	memcpy(&parent, val, 8);
	memcpy(&nl, val + 8, 2);
	if (sf->count++ == 0) {
		sf->sid = sid;
		sf->parent = parent;
		if (nl == 0 || nl > sizeof(sf->name) || 10u + nl > vlen) {
			return EIO;
		}
		memcpy(sf->name, val + 10, nl);
		sf->name[nl - 1] = 0;
	}
	return 0;
}

/* The inode's sibling of the lowest id (the primary link), and how many there are */
static int
sib_first(struct apfs_wvol *v, uint64_t id, struct sib_first *sf)
{
	uint8_t lo[16];
	uint64_t h = jkey(id, APFS_TYPE_SIBLING_LINK), z = 0, hi = jkey(id, APFS_TYPE_SIBLING_LINK + 1);
	int err;

	memset(sf, 0, sizeof(*sf));
	sf->id = id;
	memcpy(lo, &h, 8);
	memcpy(lo + 8, &z, 8);
	err = apfs_bt_walk(&v->fs, lo, 16, &hi, 8, sib_cb, sf);
	return err == -1 ? 0 : err;
}

/* The inode's parent and name made its primary link's (the lowest sibling's), when it has siblings */
static void
sib_primary(struct ino *i, const struct sib_first *sf)
{
	if (sf->count != 0) {
		IV(i)->parent_id = sf->parent;
		strlcpy(i->name, sf->name, sizeof(i->name));
		i->has_name = true;
	}
}

/* ---- a data stream's extents ---- */

struct extent {
	uint64_t logical;       /* bytes */
	uint64_t length;        /* bytes */
	uint64_t phys;          /* block; 0: a hole */
};

struct extents {
	struct extent *e;
	uint32_t       n, room;
	uint64_t       stream;
};

static int
extents_cb(void *ctx, const uint8_t *key, uint32_t klen, const uint8_t *val, uint32_t vlen)
{
	struct extents *xs = ctx;
	uint64_t hdr, logical, lf, phys;

	if (klen < 16 || vlen < 24) {
		return EIO;
	}
	memcpy(&hdr, key, 8);
	if ((hdr & APFS_OBJ_ID_MASK) != xs->stream || (uint8_t)(hdr >> APFS_OBJ_TYPE_SHIFT) != APFS_TYPE_FILE_EXTENT) {
		return -1;
	}
	memcpy(&logical, key + 8, 8);
	memcpy(&lf, val, 8);
	memcpy(&phys, val + 8, 8);
	if (xs->n == xs->room) {
		uint32_t room = xs->room ? xs->room * 2 : 16;
		struct extent *e = apfs_alloc(room * sizeof(*e));

		if (e == NULL) {
			return ENOMEM;
		}
		if (xs->e != NULL) {
			memcpy(e, xs->e, xs->n * sizeof(*e));
			apfs_free(xs->e, xs->room * sizeof(*e));
		}
		xs->e = e;
		xs->room = room;
	}
	xs->e[xs->n++] = (struct extent){ logical, lf & APFS_J_FILE_EXTENT_LEN_MASK, phys };
	return 0;
}

static void
extents_free(struct extents *xs)
{
	if (xs->e != NULL) {
		apfs_free(xs->e, xs->room * sizeof(*xs->e));
	}
	memset(xs, 0, sizeof(*xs));
}

/* Every extent of STREAM, in order */
static int
extents_read(struct apfs_wvol *v, uint64_t stream, struct extents *xs)
{
	uint8_t lo[16];
	uint64_t h = jkey(stream, APFS_TYPE_FILE_EXTENT), z = 0, hi = jkey(stream, APFS_TYPE_FILE_EXTENT + 1);
	int err;

	memset(xs, 0, sizeof(*xs));
	xs->stream = stream;
	memcpy(lo, &h, 8);
	memcpy(lo + 8, &z, 8);
	err = apfs_bt_walk(&v->fs, lo, 16, &hi, 8, extents_cb, xs);
	if (err != 0 && err != -1) {
		extents_free(xs);
		return err;
	}
	return 0;
}

/* The extent of STREAM that holds byte AT: ENOENT if none (past the end) */
static int
extent_at(struct apfs_wvol *v, uint64_t stream, uint64_t at, struct extent *e)
{
	uint8_t key[16], kout[16], val[24];
	uint64_t h = jkey(stream, APFS_TYPE_FILE_EXTENT), hdr, lf;
	uint32_t kl, vl;
	int err;

	memcpy(key, &h, 8);
	memcpy(key + 8, &at, 8);
	if ((err = apfs_bt_floor(&v->fs, key, 16, kout, sizeof(kout), &kl, val, sizeof(val), &vl)) != 0) {
		return err;
	}
	memcpy(&hdr, kout, 8);
	if (hdr != h || kl < 16 || vl < 24) {
		return ENOENT;
	}
	memcpy(&e->logical, kout + 8, 8);
	memcpy(&lf, val, 8);
	memcpy(&e->phys, val + 8, 8);
	e->length = lf & APFS_J_FILE_EXTENT_LEN_MASK;
	return at < e->logical + e->length ? 0 : ENOENT;
}

static int
ext_put(struct apfs_wvol *v, uint64_t stream, uint64_t logical, uint64_t length, uint64_t phys)
{
	uint8_t key[16];
	uint64_t h = jkey(stream, APFS_TYPE_FILE_EXTENT);
	struct apfs_j_file_extent_val fe = { length, phys, 0 };

	memcpy(key, &h, 8);
	memcpy(key + 8, &logical, 8);
	return apfs_bt_put(&v->fs, key, 16, &fe, (uint32_t)sizeof(fe));
}

static int
ext_del(struct apfs_wvol *v, uint64_t stream, uint64_t logical)
{
	uint8_t key[16];
	uint64_t h = jkey(stream, APFS_TYPE_FILE_EXTENT);

	memcpy(key, &h, 8);
	memcpy(key + 8, &logical, 8);
	return apfs_bt_del(&v->fs, key, 16);
}

static int
ref_put(struct apfs_wvol *v, uint64_t phys, uint64_t blocks, uint64_t owner)
{
	uint64_t key = jkey(phys, APFS_TYPE_EXTENT);
	struct apfs_j_phys_ext_val pe;

	memset(&pe, 0, sizeof(pe));
	pe.len_and_kind = blocks | ((uint64_t)1 << APFS_PEXT_KIND_SHIFT);   /* (APFS_KIND_NEW) */
	pe.owning_obj_id = owner;
	pe.refcnt = 1;
	return apfs_bt_put(&v->extref, &key, 8, &pe, (uint32_t)sizeof(pe));
}

static int
ref_del(struct apfs_wvol *v, uint64_t phys)
{
	uint64_t key = jkey(phys, APFS_TYPE_EXTENT);

	return apfs_bt_del(&v->extref, &key, 8);
}

/* A stream's state as its owner keeps it: an inode's data stream and sparse count, or an xattr's (no holes) */
struct stream {
	uint64_t              id;
	struct apfs_j_dstream *ds;
	uint64_t             *sparse;       /* NULL: holes are not allowed (an xattr's) */
	bool                  dsid;         /* it has a DSTREAM_ID record (an inode's) */
};

static int
dsid_put(struct apfs_wvol *v, uint64_t stream, bool on)
{
	uint64_t k = jkey(stream, APFS_TYPE_DSTREAM_ID);
	struct apfs_j_dstream_id_val dv = { 1 };

	return on ? apfs_bt_put(&v->fs, &k, 8, &dv, (uint32_t)sizeof(dv)) : apfs_bt_del(&v->fs, &k, 8);
}

/* The stream's allocated end made END blocks (more), with a hole: the extent before it lengthened if it is one */
static int
stream_extend(struct apfs_wvol *v, struct stream *s, uint64_t end)
{
	uint32_t bs = v->w->bs;
	uint64_t have = s->ds->alloced_size / bs;
	struct extent last;
	int err;

	if (end <= have) {
		return 0;
	}
	if (s->sparse == NULL) {
		return fail(v, EINVAL, "a hole in a stream that cannot have one");
	}
	if (have != 0 && extent_at(v, s->id, have * bs - 1, &last) == 0 && last.phys == 0) {
		err = ext_put(v, s->id, last.logical, last.length + (end - have) * bs, 0);
	} else {
		if (have == 0 && s->dsid && (err = dsid_put(v, s->id, true)) != 0) {
			return err;
		}
		err = ext_put(v, s->id, have * bs, (end - have) * bs, 0);
	}
	if (err == 0) {
		*s->sparse += (end - have) * bs;
		s->ds->alloced_size = end * bs;
	}
	return err;
}

/* Blocks for the hole at LBLK: at most WANT of them, as many as lie together; *PHYS the first, *GOT how many */
static int
stream_fill(struct apfs_wvol *v, struct stream *s, uint64_t lblk, uint64_t want, uint64_t *phys, uint64_t *got)
{
	uint32_t bs = v->w->bs;
	struct extent h, prev;
	uint64_t hs, he, n, p;
	bool merge = false;
	int err;

	if ((err = extent_at(v, s->id, lblk * bs, &h)) != 0) {
		return err == ENOENT ? fail(v, EIO, "no extent where one should be") : err;
	}
	if (h.phys != 0) {
		*phys = h.phys + (lblk * bs - h.logical) / bs;
		*got = MIN(want, (h.logical + h.length) / bs - lblk);
		return 0;
	}
	hs = h.logical / bs;
	he = (h.logical + h.length) / bs;
	n = MIN(want, he - lblk);
	while ((err = apfs_w_alloc_run(v->w, n, &p)) == ENOSPC && n > 1) {
		n = (n + 1) / 2;
	}
	if (err != 0) {
		return err;
	}
	/* the hole's record goes; what is left of it before and after, and the blocks, take its place */
	if ((err = ext_del(v, s->id, h.logical)) != 0) {
		return err;
	}
	if (lblk > hs && (err = ext_put(v, s->id, hs * bs, (lblk - hs) * bs, 0)) != 0) {
		return err;
	}
	if (lblk == hs && lblk != 0 && extent_at(v, s->id, lblk * bs - 1, &prev) == 0 && prev.phys != 0 &&
	    prev.phys + prev.length / bs == p) {
		merge = true;   /* (the blocks come right after the extent before: one extent) */
	}
	if (merge) {
		if ((err = ext_put(v, s->id, prev.logical, prev.length + n * bs, prev.phys)) != 0 ||
		    (err = ref_put(v, prev.phys, prev.length / bs + n, s->id)) != 0) {
			return err;
		}
	} else if ((err = ext_put(v, s->id, lblk * bs, n * bs, p)) != 0 || (err = ref_put(v, p, n, s->id)) != 0) {
		return err;
	}
	if (lblk + n < he && (err = ext_put(v, s->id, (lblk + n) * bs, (he - lblk - n) * bs, 0)) != 0) {
		return err;
	}
	*s->sparse -= n * bs;
	*phys = p;
	*got = n;
	return 0;
}

/* Blocks appended (a stream with no holes, an xattr's): COUNT of them, in runs as long as there are */
static int
stream_append(struct apfs_wvol *v, struct stream *s, uint64_t count)
{
	uint32_t bs = v->w->bs;

	while (count > 0) {
		uint64_t n = count, p, at = s->ds->alloced_size / bs;
		int err;

		while ((err = apfs_w_alloc_run(v->w, n, &p)) == ENOSPC && n > 1) {
			n = (n + 1) / 2;
		}
		if (err != 0 || (err = ext_put(v, s->id, at * bs, n * bs, p)) != 0 || (err = ref_put(v, p, n, s->id)) != 0) {
			return err;
		}
		s->ds->alloced_size += n * bs;
		count -= n;
	}
	return 0;
}

/* The stream cut to KEEP blocks: extents past it given back, the one across shortened */
static int
stream_shrink(struct apfs_wvol *v, struct stream *s, uint64_t keep)
{
	uint32_t bs = v->w->bs;
	struct extents ex;
	int err;

	if (keep * bs >= s->ds->alloced_size) {
		return 0;
	}
	if ((err = extents_read(v, s->id, &ex)) != 0) {
		return err;
	}
	for (uint32_t k = 0; k < ex.n && err == 0; k++) {
		struct extent *e = &ex.e[k];
		uint64_t first = e->logical / bs, blocks = e->length / bs;

		if (first + blocks <= keep) {
			continue;
		}
		if (first >= keep) {
			if ((err = ext_del(v, s->id, e->logical)) == 0 && e->phys != 0 && (err = ref_del(v, e->phys)) == 0) {
				err = apfs_w_free(v->w, e->phys, blocks);
			}
			if (err == 0 && e->phys == 0 && s->sparse != NULL) {
				*s->sparse -= e->length;
			}
		} else {
			uint64_t kb = keep - first;

			if ((err = ext_put(v, s->id, e->logical, kb * bs, e->phys)) == 0 && e->phys != 0 &&
			    (err = ref_put(v, e->phys, kb, s->id)) == 0) {
				err = apfs_w_free(v->w, e->phys + kb, blocks - kb);
			}
			if (err == 0 && e->phys == 0 && s->sparse != NULL) {
				*s->sparse -= (blocks - kb) * bs;
			}
		}
	}
	extents_free(&ex);
	if (err == 0) {
		s->ds->alloced_size = keep * bs;
		if (keep == 0 && s->dsid) {
			err = dsid_put(v, s->id, false);
		}
	}
	return err;
}

/* Bytes of the stream at OFF read from the device (holes and past the end read as zeroes) */
static int
stream_read(struct apfs_wvol *v, uint64_t stream, uint64_t off, uint8_t *buf, uint64_t len)
{
	struct apfs_w *w = v->w;
	uint32_t bs = w->bs;
	uint8_t *blk = apfs_alloc(bs);
	int err = 0;

	if (blk == NULL) {
		return ENOMEM;
	}
	while (len > 0 && err == 0) {
		struct extent e;
		uint64_t in = off % bs, take = MIN(len, (uint64_t)bs - in);

		if ((err = extent_at(v, stream, off, &e)) == ENOENT || (err == 0 && e.phys == 0)) {
			memset(buf, 0, take);
			err = 0;
		} else if (err == 0) {
			uint64_t pb = e.phys + (off - e.logical) / bs;

			if ((err = w->dev.read(w->dev.ctx, pb * bs, blk, bs)) == 0) {
				memcpy(buf, blk + in, take);
			}
		}
		off += take;
		buf += take;
		len -= take;
	}
	apfs_free(blk, bs);
	return err;
}

/* Bytes of the stream at OFF written to its blocks, which are there: whole blocks as they are, the others read first */
static int
stream_put_bytes(struct apfs_wvol *v, uint64_t stream, uint64_t off, const uint8_t *buf, uint64_t len)
{
	struct apfs_w *w = v->w;
	uint32_t bs = w->bs;
	uint8_t *blk = apfs_alloc(bs);
	int err = 0;

	if (blk == NULL) {
		return ENOMEM;
	}
	while (len > 0 && err == 0) {
		struct extent e;
		uint64_t in = off % bs, take = MIN(len, (uint64_t)bs - in), pb;

		if ((err = extent_at(v, stream, off, &e)) != 0 || e.phys == 0) {
			err = fail(v, EIO, "a block written that has not been allocated");
			break;
		}
		pb = e.phys + (off - e.logical) / bs;
		if (take == bs) {
			err = w->dev.write(w->dev.ctx, pb * bs, buf, bs);
		} else if ((err = w->dev.read(w->dev.ctx, pb * bs, blk, bs)) == 0) {
			memcpy(blk + in, buf, take);
			err = w->dev.write(w->dev.ctx, pb * bs, blk, bs);
		}
		off += take;
		buf += take;
		len -= take;
	}
	apfs_free(blk, bs);
	return err;
}

/* ---- a regular file's contents ---- */

static int xattr_remove(struct apfs_wvol *v, uint64_t id, const char *name);
static int xattr_set(struct apfs_wvol *v, uint64_t id, const char *name, const void *data, uint32_t len, uint16_t flags);

static int
extent_owned(struct apfs_wvol *v, uint64_t stream, const struct extent *e)
{
	struct apfs_j_phys_ext_val ref;
	uint64_t key = jkey(e->phys, APFS_TYPE_EXTENT);
	uint32_t len;

	if (e->phys != 0 && (apfs_bt_get(&v->extref, &key, sizeof(key), &ref, sizeof(ref), &len) != 0 ||
	    len != sizeof(ref) || ref.refcnt != 1 || ref.owning_obj_id != stream ||
	    (ref.len_and_kind & APFS_PEXT_LEN_MASK) != e->length / v->w->bs)) {
		return ENOTSUP;
	}
	return 0;
}

/* A run of either local blocks or holes starts at OFF. The tail beyond the local EOF is a hole. */
static int
stream_region(struct apfs_wvol *v, uint64_t stream, uint64_t local_eof, uint64_t end,
    uint64_t off, bool *data, uint64_t *next)
{
	struct extent e;
	int err;

	if (off >= local_eof) {
		*data = false;
		*next = end;
		return 0;
	}
	err = extent_at(v, stream, off, &e);
	if (err != 0) {
		return err == ENOENT ? EIO : err;
	}
	*data = e.phys != 0;
	*next = MIN(MIN(end, local_eof), e.logical + e.length);
	return 0;
}

static int
stream_seek(struct apfs_wvol *v, uint64_t stream, uint64_t local_eof, uint64_t end,
    bool data, uint64_t *off)
{
	while (*off < end) {
		bool found_data;
		uint64_t next;
		int err = stream_region(v, stream, local_eof, end, *off, &found_data, &next);

		if (err || found_data == data) {
			return err;
		}
		*off = next;
	}
	return 0;
}

static int
seek_eofs(struct apfs_wvol *v, const struct apfs_fs_inode *st, uint64_t *local_eof, uint64_t *eof)
{
	bool partial;
	int err;

	if (S_TYPE(st->mode) != S_REG) {
		return EINVAL;
	}
	if (!(st->bsd_flags & APFS_BSD_DATALESS)) {
		*local_eof = *eof = st->size;
		return 0;
	}
	if ((err = apfs_fs_dataless_partial(v, st->id, &partial)) != 0) {
		return err;
	}
	*eof = st->dataless_size;
	*local_eof = partial ? st->size : 0;
	return 0;
}

int
apfs_fs_seek(struct apfs_wvol *v, uint64_t id, bool data, uint64_t *off)
{
	struct apfs_fs_inode st;
	uint64_t local_eof, eof;
	int err;

	if ((err = apfs_fs_stat(v, id, &st)) != 0 || (err = seek_eofs(v, &st, &local_eof, &eof)) != 0) {
		return err;
	}
	if (*off >= eof) {
		return ENXIO;
	}
	err = stream_seek(v, st.stream, local_eof, eof, data, off);
	return err ? err : (data && *off == eof) ? ENXIO : 0;
}

int
apfs_fs_dataless_gap(struct apfs_wvol *v, uint64_t id, uint64_t off, uint64_t len,
    uint32_t alignment, uint64_t *gap, uint64_t *gap_len)
{
	struct apfs_fs_inode st;
	uint64_t local_eof, eof, end, next, offset;
	int err;

	*gap = *gap_len = 0;
	if (alignment == 0 || (alignment & (alignment - 1)) != 0) {
		return EINVAL;
	}
	if ((err = apfs_fs_stat(v, id, &st)) != 0 || (err = seek_eofs(v, &st, &local_eof, &eof)) != 0) {
		return err;
	}
	if (!(st.bsd_flags & APFS_BSD_DATALESS) || off >= eof || len == 0) {
		return 0;
	}
	end = off + MIN(len, eof - off);
	if ((err = stream_seek(v, st.stream, local_eof, end, false, &off)) != 0 || off == end) {
		return err;
	}

	next = off;
	if ((err = stream_seek(v, st.stream, local_eof, end, true, &next)) != 0) {
		return err;
	}
	/* Cover the missing span in whole VM pages, except for a short last page. */
	offset = next % alignment;
	if (offset != 0) {
		next += MIN((uint64_t)alignment - offset, eof - next);
	}
	*gap = off - off % alignment;
	*gap_len = next - *gap;
	return 0;
}


static int
file_stream(struct apfs_wvol *v, struct ino *i, struct stream *s)
{
	if (S_TYPE(IV(i)->mode) != S_REG) {
		return S_TYPE(IV(i)->mode) == S_DIR ? EISDIR : EINVAL;
	}
	if (!i->has_ds) {
		memset(&i->ds, 0, sizeof(i->ds));
	}
	s->id = IV(i)->private_id;
	s->ds = &i->ds;
	s->sparse = &i->sparse;
	s->dsid = true;
	return 0;
}

static uint64_t
ino_data_bytes(const struct ino *i)
{
	return i->has_ds && i->ds.alloced_size >= i->sparse ? i->ds.alloced_size - i->sparse : 0;
}

static int
stats_file_write(struct apfs_wvol *v, struct ino *i, uint64_t old_bytes, bool *changed)
{
	*changed = false;
	if (S_TYPE(IV(i)->mode) != S_REG || (IV(i)->internal_flags & APFS_INODE_IS_APFS_PRIVATE)) {
		return 0;
	}
	return apfs_dir_stats_write(v, i->id, IV(i)->parent_id, IV(i)->nlink, old_bytes, ino_data_bytes(i), changed);
}

int
apfs_fs_move_dataless(struct apfs_wvol *v, uint64_t src, uint64_t dst, uint64_t *size)
{
	struct ino from, to;
	struct extents ex;
	uint64_t old_bytes;
	int err;

	if (src == dst) {
		return EINVAL;
	}
	if ((err = ino_load(v, src, &from)) != 0) {
		return err;
	}
	if ((err = ino_load(v, dst, &to)) != 0) {
		ino_free(v, &from);
		return err;
	}
	if (S_TYPE(IV(&from)->mode) != S_REG || S_TYPE(IV(&to)->mode) != S_REG ||
	    (IV(&from)->bsd_flags & APFS_DATALESS_FLAGS) || !(IV(&to)->bsd_flags & APFS_BSD_DATALESS)) {
		err = EINVAL;
		goto out;
	}
	if (IV(&from)->nlink > 1 || IV(&to)->nlink != 1 || to.ds.size != 0 || to.ds.alloced_size != 0 ||
	    IV(&from)->private_id != src || IV(&to)->private_id != dst) {
		err = EBUSY;
		goto out;
	}
	err = extents_read(v, src, &ex);
	if (err != 0) {
		goto out;
	}
	/* The writer owns these extents outright. Validate that before changing their keys. */
	for (uint32_t k = 0; k < ex.n; k++) {
		if ((err = extent_owned(v, src, &ex.e[k])) != 0) {
			goto free_extents;
		}
	}

	op_begin(v);
	bool invalidated;
	err = apfs_fs_invalidate_purgeable(v, src, &invalidated);
	for (uint32_t k = 0; k < ex.n && err == 0; k++) {
		const struct extent *e = &ex.e[k];

		if ((err = ext_del(v, src, e->logical)) == 0 &&
		    (err = ext_put(v, dst, e->logical, e->length, e->phys)) == 0 && e->phys != 0) {
			err = ref_put(v, e->phys, e->length / v->w->bs, dst);
		}
	}
	if (err == 0 && from.ds.alloced_size != 0 && (err = dsid_put(v, src, false)) == 0) {
		err = dsid_put(v, dst, true);
	}
	if (err == 0) {
		bool changed;

		old_bytes = ino_data_bytes(&from);
		to.ds = from.ds;
		to.sparse = from.sparse;
		to.has_ds = from.has_ds;
		memset(&from.ds, 0, sizeof(from.ds));
		from.sparse = 0;
		from.has_ds = false;
		touch(v, &from, true);
		touch(v, &to, true);
		if ((err = ino_store(v, &from)) == 0 && (err = ino_store(v, &to)) == 0 &&
		    (err = stats_file_write(v, &from, old_bytes, &changed)) == 0) {
			err = stats_file_write(v, &to, 0, &changed);
		}
		if (err == 0) {
			*size = to.ds.size;
		}
	}
	err = op_end(v, err ? EIO : 0);
free_extents:
	extents_free(&ex);
out:
	ino_free(v, &to);
	ino_free(v, &from);
	return err;
}

/* Replace the allocated part of an extent by a hole, splitting its physical reference. */
static int
punch_extent(struct apfs_wvol *v, struct stream *s, const struct extent *e, uint64_t start, uint64_t end)
{
	uint32_t bs = v->w->bs;
	uint64_t before = start - e->logical, after = e->logical + e->length - end;
	uint64_t phys = e->phys + before / bs, tail = phys + (end - start) / bs;
	int err;

	if ((err = extent_owned(v, s->id, e)) != 0 ||
	    (err = ext_del(v, s->id, e->logical)) != 0 ||
	    (err = ref_del(v, e->phys)) != 0) {
		return err;
	}
	if (before != 0 && ((err = ext_put(v, s->id, e->logical, before, e->phys)) != 0 ||
	    (err = ref_put(v, e->phys, before / bs, s->id)) != 0)) {
		return err;
	}
	if (after != 0 && ((err = ext_put(v, s->id, end, after, tail)) != 0 ||
	    (err = ref_put(v, tail, after / bs, s->id)) != 0)) {
		return err;
	}
	if ((err = ext_put(v, s->id, start, end - start, 0)) == 0) {
		err = apfs_w_free(v->w, phys, (end - start) / bs);
	}
	if (err == 0) {
		*s->sparse += end - start;
	}
	return err;
}

/* Both operations use aligned starts. Only the final block of the logical file can be short. */
static int
partial_target(struct apfs_wvol *v, struct ino *i, struct stream *s, uint64_t off, uint64_t len, bool *partial)
{
	uint64_t size = IV(i)->uncompressed_size;
	uint32_t bs = v->w->bs;
	int err;

	if (!(IV(i)->bsd_flags & APFS_BSD_DATALESS) || S_TYPE(IV(i)->mode) != S_REG) {
		return ENOTSUP;
	}
	if (len == 0 || off % bs || off >= size || len > size - off ||
	    (off + len + bs - 1) / bs > APFS_J_FILE_EXTENT_LEN_MASK / bs || (len % bs && len != size - off)) {
		return EINVAL;
	}
	if ((err = file_stream(v, i, s)) != 0 ||
	    (err = apfs_fs_dataless_partial(v, i->id, partial)) != 0) {
		return err;
	}
	if (s->id != i->id || (!*partial && (i->ds.size != 0 || i->ds.alloced_size != 0))) {
		return EBUSY;
	}
	return 0;
}

static int
partial_store(struct apfs_wvol *v, struct ino *i, bool partial, uint64_t old_bytes)
{
	const uint8_t version = 1;
	bool changed;
	int err;

	if (!partial && (err = xattr_set(v, i->id, APFS_FPFS_PARTIAL_XATTR, &version, sizeof(version),
	    APFS_XATTR_FILE_SYSTEM_OWNED)) != 0) {
		return err;
	}
	touch(v, i, true);
	return (err = ino_store(v, i)) != 0 ? err : stats_file_write(v, i, old_bytes, &changed);
}

int
apfs_fs_punch_dataless(struct apfs_wvol *v, uint64_t id, uint64_t off, uint64_t len)
{
	struct ino i;
	struct stream s;
	bool partial;
	int err = ino_load(v, id, &i);

	if (err != 0) {
		return err;
	}
	if ((err = partial_target(v, &i, &s, off, len, &partial)) == 0) {
		uint64_t bs = v->w->bs, end = MIN(i.ds.alloced_size, (off + len + bs - 1) / bs * bs);
		uint64_t old_bytes = ino_data_bytes(&i);

		op_begin(v);
		while (off < end && err == 0) {
			struct extent e;
			uint64_t next;

			if ((err = extent_at(v, s.id, off, &e)) != 0) {
				break;
			}
			next = MIN(end, e.logical + e.length);
			if (e.phys != 0) {
				err = punch_extent(v, &s, &e, off, next);
			}
			off = next;
		}
		if (err == 0 && (!partial || old_bytes != ino_data_bytes(&i))) {
			err = partial_store(v, &i, partial, old_bytes);
		}
		err = op_end(v, err ? EIO : 0);
	}
	ino_free(v, &i);
	return err;
}

/*
 * Copy each source block into a freshly allocated destination block. A sparse
 * source block is resident zero data after the copy. No physical refs are shared.
 */
static int
copy_range(struct apfs_wvol *v, const struct apfs_fs_inode *from, struct stream *to,
    uint64_t src_off, uint64_t dst_off, uint64_t len, uint8_t *buf)
{
	struct apfs_w *w = v->w;
	uint64_t bs = w->bs, blocks = (len + bs - 1) / bs;
	struct extent source = {0};
	int err = stream_extend(v, to, dst_off / bs + blocks);

	while (blocks != 0 && err == 0) {
		uint64_t phys, run;

		if ((err = stream_fill(v, to, dst_off / bs, blocks, &phys, &run)) != 0) {
			break;
		}
		for (uint64_t i = 0; i < run && err == 0; i++) {
			if (src_off >= source.logical + source.length &&
			    (err = extent_at(v, from->stream, src_off, &source)) != 0) {
				break;
			}
			if (source.phys == 0) {
				memset(buf, 0, bs);
			} else {
				uint64_t block = source.phys + (src_off - source.logical) / bs;

				if ((err = w->dev.read(w->dev.ctx, block * bs, buf, bs)) != 0) {
					break;
				}
				if (len < bs) {
					memset(buf + len, 0, bs - len);
				}
			}
			err = w->dev.write(w->dev.ctx, (phys + i) * bs, buf, bs);
			src_off += bs;
			len -= MIN(len, bs);
		}
		dst_off += run * bs;
		blocks -= run;
	}
	return err;
}

int
apfs_fs_share_dataless(struct apfs_wvol *v, uint64_t src, uint64_t dst,
    uint64_t src_off, uint64_t dst_off, uint64_t len)
{
	struct apfs_fs_inode from;
	struct ino to;
	struct stream s;
	uint8_t *buf;
	uint64_t bs = v->w->bs, first_data, end, old_bytes;
	bool partial;
	int err;

	if (src == dst || src_off % bs) {
		return EINVAL;
	}
	if ((err = apfs_fs_stat(v, src, &from)) != 0) {
		return err;
	}
	if (S_TYPE(from.mode) != S_REG || (from.bsd_flags & APFS_DATALESS_FLAGS) ||
	    src_off > from.size || len > from.size - src_off || (len % bs && len != from.size - src_off)) {
		return EINVAL;
	}
	if ((err = ino_load(v, dst, &to)) != 0) {
		return err;
	}
	if ((err = partial_target(v, &to, &s, dst_off, len, &partial)) != 0) {
		goto out;
	}
	end = dst_off + len;
	first_data = dst_off;
	if ((err = stream_seek(v, s.id, to.ds.size, end, true, &first_data)) != 0) {
		goto out;
	}
	if (first_data != end) {
		err = EINVAL;
		goto out;
	}
	if ((buf = apfs_alloc(bs)) == NULL) {
		err = ENOMEM;
		goto out;
	}
	if (apfs_w_space(v->w) < (len + bs - 1) / bs) {
		apfs_free(buf, bs);
		err = ENOSPC;
		goto out;
	}

	old_bytes = ino_data_bytes(&to);
	op_begin(v);
	err = copy_range(v, &from, &s, src_off, dst_off, len, buf);
	apfs_free(buf, bs);
	if (err == 0) {
		to.ds.size = MAX(to.ds.size, end);
		to.ds.total_bytes_written += len;
		to.has_ds = true;
		err = partial_store(v, &to, partial, old_bytes);
	}
	err = op_end(v, err ? EIO : 0);
out:
	ino_free(v, &to);
	return err;
}

int
apfs_fs_note_file_write(struct apfs_wvol *v, uint64_t id, bool *changed)
{
	struct ino i;
	int err;

	*changed = false;
	if (!v->dir_stats_active) {
		return 0;
	}
	op_begin(v);
	if ((err = ino_load(v, id, &i)) == 0) {
		err = stats_file_write(v, &i, ino_data_bytes(&i), changed);
		ino_free(v, &i);
	}
	return op_end(v, err);
}

int
apfs_fs_map(struct apfs_wvol *v, uint64_t id, uint64_t lblk, uint64_t want, bool alloc, uint64_t *pblk, uint64_t *run)
{
	uint32_t bs = v->w->bs;
	uint64_t old_bytes;
	struct stream s;
	struct extent e;
	struct ino i;
	int err;

	if (want == 0) {
		want = 1;
	}
	if (!alloc) {
		struct apfs_fs_inode st;

		/* (no inode loaded beyond what the stream's id needs: the hot path of reads) */
		if ((err = apfs_fs_stat(v, id, &st)) != 0) {
			return err;
		}
		if ((err = extent_at(v, st.stream, lblk * bs, &e)) == ENOENT) {
			*pblk = 0;
			*run = want;
			return 0;
		}
		if (err != 0) {
			return err;
		}
		*pblk = e.phys == 0 ? 0 : e.phys + (lblk * bs - e.logical) / bs;
		*run = MIN(want, (e.logical + e.length) / bs - lblk);
		return 0;
	}
	op_begin(v);
	if ((err = ino_load(v, id, &i)) != 0) {
		return op_end(v, err);
	}
	if (IV(&i)->bsd_flags & APFS_BSD_DATALESS) {
		bool partial;

		err = apfs_fs_dataless_partial(v, id, &partial);
		if (err || partial) {
			ino_free(v, &i);
			return op_end(v, err ? err : EINVAL);
		}
	}
	old_bytes = ino_data_bytes(&i);
	if ((err = file_stream(v, &i, &s)) == 0 && (err = stream_extend(v, &s, lblk + want)) == 0 &&
	    (err = stream_fill(v, &s, lblk, want, pblk, run)) == 0) {
		i.has_ds = true;
		if ((err = ino_store(v, &i)) == 0 && old_bytes != ino_data_bytes(&i)) {
			bool changed;

			err = stats_file_write(v, &i, old_bytes, &changed);
		}
	}
	ino_free(v, &i);
	return op_end(v, err);
}

static int
resize(struct apfs_wvol *v, uint64_t id, uint64_t size, bool shrink, bool touch_always)
{
	uint32_t bs = v->w->bs;
	uint64_t old_bytes;
	struct stream s;
	struct ino i;
	bool partial = false;
	int err;

	op_begin(v);
	if ((err = ino_load(v, id, &i)) != 0) {
		return op_end(v, err);
	}
	old_bytes = ino_data_bytes(&i);
	if ((err = file_stream(v, &i, &s)) != 0) {
		goto out;
	}
	if (IV(&i)->bsd_flags & APFS_BSD_DATALESS) {
		if ((err = apfs_fs_dataless_partial(v, id, &partial)) != 0) {
			goto out;
		}
		if (partial && (!shrink || size != 0)) {
			err = EINVAL;
			goto out;
		}
	} else if (touch_always || (shrink && size != i.ds.size) || size > i.ds.size) {
		bool invalidated;

		if ((err = apfs_fs_invalidate_purgeable(v, id, &invalidated)) != 0) {
			goto out;
		}
	}
	if (partial) {
		/* A resolver may intentionally restart using the full-file path. */
		if ((err = stream_shrink(v, &s, 0)) != 0 ||
		    (err = xattr_remove(v, id, APFS_FPFS_PARTIAL_XATTR)) != 0) {
			err = EIO;
		}
	} else if (size > i.ds.size) {
		/* longer: a hole to the new end (past what is allocated already) */
		err = stream_extend(v, &s, (size + bs - 1) / bs);
	} else if (size < i.ds.size && shrink) {
		uint64_t keep = (size + bs - 1) / bs;

		err = stream_shrink(v, &s, keep);
		/* the last block's bytes past the end: zeroes, for a later growth to find */
		if (err == 0 && size % bs != 0) {
			struct extent e;

			if (extent_at(v, s.id, size, &e) == 0 && e.phys != 0) {
				uint8_t *z = apfs_alloc(bs - size % bs);

				if (z == NULL) {
					err = ENOMEM;
				} else {
					err = stream_put_bytes(v, s.id, size, z, bs - size % bs);
					apfs_free(z, bs - size % bs);
				}
			}
		}
	} else if (!touch_always && (size == i.ds.size || !shrink)) {
		goto out;
	} else if (size < i.ds.size && !shrink) {
		size = i.ds.size;               /* (written within: the length stays) */
	}
	if (err == 0) {
		bool changed;

		i.ds.size = size;
		i.has_ds = i.ds.size != 0 || i.ds.alloced_size != 0;
		touch(v, &i, true);
		if ((err = ino_store(v, &i)) == 0) {
			err = stats_file_write(v, &i, old_bytes, &changed);
		}
	}
out:
	ino_free(v, &i);
	return op_end(v, err);
}

int
apfs_fs_truncate(struct apfs_wvol *v, uint64_t id, uint64_t size)
{
	return resize(v, id, size, true, false);
}

int
apfs_fs_grow(struct apfs_wvol *v, uint64_t id, uint64_t size)
{
	return resize(v, id, size, false, false);
}

int
apfs_fs_written(struct apfs_wvol *v, uint64_t id, uint64_t size)
{
	return resize(v, id, size, false, true);
}

int
apfs_fs_write(struct apfs_wvol *v, uint64_t id, uint64_t off, const void *buf, uint64_t len)
{
	uint32_t bs = v->w->bs;
	uint64_t first = off / bs, last;
	int err = 0;

	if (len == 0) {
		return 0;
	}
	struct apfs_fs_inode st;

	if ((err = apfs_fs_stat(v, id, &st)) != 0) {
		return err;
	}
	if (st.bsd_flags & APFS_BSD_DATALESS) {
		bool partial;

		err = apfs_fs_dataless_partial(v, id, &partial);
		if (err || partial) {
			return err ? err : EINVAL;
		}
	}
	last = (off + len - 1) / bs;
	op_begin(v);
	bool invalidated;
	err = apfs_fs_invalidate_purgeable(v, id, &invalidated);
	/* blocks where there are none; a new one the write covers only in part is zeroed first (it reads as zeroes) */
	for (uint64_t b = first; b <= last && err == 0;) {
		uint64_t p, run;

		if ((err = apfs_fs_map(v, id, b, last + 1 - b, false, &p, &run)) != 0) {
			break;
		}
		if (p == 0 && (err = apfs_fs_map(v, id, b, last + 1 - b, true, &p, &run)) == 0) {
			for (uint64_t x = b; x < b + run && err == 0; x = (x == first && last > x && b + run - 1 > x) ? MAX(x + 1, last) : x + 1) {
				if (off > x * bs || off + len < (x + 1) * bs) {
					uint8_t *z = apfs_alloc(bs);

					if (z == NULL) {
						err = ENOMEM;
					} else {
						err = v->w->dev.write(v->w->dev.ctx, (p + (x - b)) * bs, z, bs);
						apfs_free(z, bs);
					}
				}
			}
		}
		b += run;
	}
	if (err == 0) {
		struct apfs_fs_inode st;

		if ((err = apfs_fs_stat(v, id, &st)) == 0 && (err = stream_put_bytes(v, st.stream, off, buf, len)) == 0) {
			struct ino i;

			if ((err = ino_load(v, id, &i)) == 0) {
				bool changed;

				if (off + len > i.ds.size) {
					i.ds.size = off + len;
				}
				i.ds.total_bytes_written += len;
				i.has_ds = true;
				touch(v, &i, true);
				if ((err = ino_store(v, &i)) == 0) {
					err = stats_file_write(v, &i, ino_data_bytes(&i), &changed);
				}
				ino_free(v, &i);
			}
		}
	}
	return op_end(v, err);
}

int
apfs_fs_read(struct apfs_wvol *v, uint64_t id, uint64_t off, void *buf, uint64_t len, uint64_t *got)
{
	struct apfs_fs_inode st;
	uint64_t eof;
	int err;

	*got = 0;
	if ((err = apfs_fs_stat(v, id, &st)) != 0) {
		return err;
	}
	eof = st.size;
	if (st.bsd_flags & APFS_BSD_DATALESS) {
		uint64_t local_eof, first_hole;

		if ((err = seek_eofs(v, &st, &local_eof, &eof)) != 0) {
			return err;
		}
		if (off < eof && len != 0) {
			first_hole = off;
			err = stream_seek(v, st.stream, local_eof, off + MIN(len, eof - off), false, &first_hole);
			if (err || first_hole == off) {
				return err ? err : ENODATA;
			}
			len = first_hole - off;
		}
	}
	if (off >= eof || len == 0) {
		return 0;
	}
	len = MIN(len, eof - off);
	if ((err = stream_read(v, st.stream, off, buf, len)) == 0) {
		*got = len;
	}
	return err;
}

int
apfs_fs_copy_data(struct apfs_wvol *v, uint64_t src, uint64_t dst)
{
	struct apfs_w *w = v->w;
	uint32_t bs = w->bs;
	struct apfs_fs_inode st;
	struct extents ex;
	uint8_t *buf = NULL;
	const uint64_t chunk = 64;      /* blocks a read and a write */
	int err;

	op_begin(v);
	if ((err = apfs_fs_stat(v, src, &st)) != 0) {
		return op_end(v, err);
	}
	if (st.bsd_flags & APFS_BSD_DATALESS) {
		return op_end(v, ENODATA);
	}
	if ((err = extents_read(v, st.stream, &ex)) != 0) {
		return op_end(v, err);
	}
	if ((buf = apfs_alloc(chunk * bs)) == NULL) {
		err = ENOMEM;
	}
	/* the length first (a hole all through), then blocks where SRC has them */
	if (err == 0) {
		err = apfs_fs_grow(v, dst, st.size);
	}
	for (uint32_t k = 0; k < ex.n && err == 0; k++) {
		struct extent *e = &ex.e[k];

		if (e->phys == 0) {
			continue;
		}
		for (uint64_t at = 0; at < e->length / bs && err == 0;) {
			uint64_t lb = e->logical / bs + at, n = MIN(chunk, e->length / bs - at), p, run;

			if ((err = w->dev.read(w->dev.ctx, (e->phys + at) * bs, buf, n * bs)) != 0) {
				break;
			}
			for (uint64_t done = 0; done < n && err == 0; done += run) {
				if ((err = apfs_fs_map(v, dst, lb + done, n - done, true, &p, &run)) == 0) {
					err = w->dev.write(w->dev.ctx, p * bs, buf + done * bs, run * bs);
				}
			}
			at += n;
		}
	}
	if (buf != NULL) {
		apfs_free(buf, chunk * bs);
	}
	extents_free(&ex);
	return op_end(v, err);
}

/* ---- extended attributes ---- */

#define XATTR_KEY_MAX (10 + 256)
#define XATTR_VAL_MAX (4 + APFS_XATTR_MAX_EMBEDDED_SIZE)

static uint32_t
xattr_key(uint64_t id, const char *name, uint8_t *key)
{
	size_t len = strlen(name) + 1;
	uint64_t h = jkey(id, APFS_TYPE_XATTR);
	uint16_t nl = (uint16_t)len;

	if (len < 2 || len > 256) {
		return 0;
	}
	memcpy(key, &h, 8);
	memcpy(key + 8, &nl, 2);
	memcpy(key + 10, name, len);
	return (uint32_t)(10 + len);
}

/* The record of an attribute: its flags, and its value or its stream */
struct xrec {
	uint16_t                    flags;
	uint16_t                    len;
	uint8_t                     data[APFS_XATTR_MAX_EMBEDDED_SIZE];
	struct apfs_j_xattr_dstream xs;         /* a stream's */
};

static int
xrec_get(struct apfs_wvol *v, const uint8_t *key, uint32_t klen, struct xrec *x)
{
	uint8_t *val = apfs_alloc(XATTR_VAL_MAX);
	uint32_t vlen;
	int err;

	if (val == NULL) {
		return ENOMEM;
	}
	if ((err = apfs_bt_get(&v->fs, key, klen, val, XATTR_VAL_MAX, &vlen)) == 0) {
		memcpy(&x->flags, val, 2);
		memcpy(&x->len, val + 2, 2);
		if (vlen < 4 || vlen > XATTR_VAL_MAX || 4u + x->len > vlen) {
			err = fail(v, EIO, "an xattr record that does not hold together");
		} else if (x->flags & APFS_XATTR_DATA_STREAM) {
			if (x->len < sizeof(x->xs)) {
				err = fail(v, EIO, "an xattr's stream that does not hold together");
			} else {
				memcpy(&x->xs, val + 4, sizeof(x->xs));
			}
		} else {
			memcpy(x->data, val + 4, x->len);
		}
	}
	apfs_free(val, XATTR_VAL_MAX);
	return err;
}

/* An attribute's stream given back: its extents and their blocks */
static int
xstream_free(struct apfs_wvol *v, struct apfs_j_xattr_dstream *xd)
{
	struct stream s = { xd->xattr_obj_id, &xd->dstream, NULL, false };

	return stream_shrink(v, &s, 0);
}

static int
xattr_set(struct apfs_wvol *v, uint64_t id, const char *name, const void *data, uint32_t len, uint16_t flags)
{
	uint8_t key[XATTR_KEY_MAX], *val;
	uint32_t klen = xattr_key(id, name, key), vlen;
	struct xrec *old = apfs_alloc(sizeof(*old));
	int err = 0;

	if (old == NULL) {
		return ENOMEM;
	}
	if (klen == 0) {
		apfs_free(old, sizeof(*old));
		return ENAMETOOLONG;
	}
	if ((val = apfs_alloc(XATTR_VAL_MAX)) == NULL) {
		apfs_free(old, sizeof(*old));
		return ENOMEM;
	}
	/* a stream the attribute had goes */
	if (xrec_get(v, key, klen, old) == 0 && (old->flags & APFS_XATTR_DATA_STREAM)) {
		err = xstream_free(v, &old->xs);
	}
	if (err == 0 && len <= APFS_XATTR_MAX_EMBEDDED_SIZE) {
		uint16_t f = (uint16_t)(flags | APFS_XATTR_DATA_EMBEDDED), l = (uint16_t)len;

		memcpy(val, &f, 2);
		memcpy(val + 2, &l, 2);
		memcpy(val + 4, data, len);
		vlen = 4 + len;
		err = apfs_bt_put(&v->fs, key, klen, val, vlen);
	} else if (err == 0) {
		/* a stream of its own: blocks enough, the bytes, the record saying where */
		struct apfs_j_xattr_dstream xd;
		struct stream s = { 0, &xd.dstream, NULL, false };
		uint32_t bs = v->w->bs;
		uint16_t f = (uint16_t)(flags | APFS_XATTR_DATA_STREAM), l = (uint16_t)sizeof(xd);

		memset(&xd, 0, sizeof(xd));
		xd.xattr_obj_id = VSB(v)->apfs_next_obj_id++;
		s.id = xd.xattr_obj_id;
		if ((err = stream_append(v, &s, ((uint64_t)len + bs - 1) / bs)) == 0 &&
		    (err = stream_put_bytes(v, s.id, 0, data, len)) == 0) {
			xd.dstream.size = len;
			xd.dstream.total_bytes_written = len;
			memcpy(val, &f, 2);
			memcpy(val + 2, &l, 2);
			memcpy(val + 4, &xd, sizeof(xd));
			err = apfs_bt_put(&v->fs, key, klen, val, 4 + (uint32_t)sizeof(xd));
		}
	}
	apfs_free(val, XATTR_VAL_MAX);
	apfs_free(old, sizeof(*old));
	return err;
}

/*
 * Three attributes have a flag of the inode's that says they are there (apfsck holds the two to each other): the
 * resource fork, the ACL (VFS's extended security keeps it in com.apple.system.Security), the Finder's information.
 */
struct xflag_ctx {
	uint64_t flags;
};

static int
xflag_cb(void *ctx, const char *name, size_t len)
{
	struct xflag_ctx *xf = ctx;

	(void)len;
	if (strcmp(name, "com.apple.ResourceFork") == 0) {
		xf->flags |= APFS_INODE_HAS_RSRC_FORK;
	} else if (strcmp(name, "com.apple.system.Security") == 0) {
		xf->flags |= APFS_INODE_HAS_SECURITY_EA;
	} else if (strcmp(name, "com.apple.FinderInfo") == 0) {
		xf->flags |= APFS_INODE_HAS_FINDER_INFO;
	}
	return 0;
}

static int xattr_walk_names(struct apfs_wvol *v, uint64_t id, int (*cb)(void *, const char *, size_t), void *ctx);

/* Inode I's flags made to say which of the three it has (its other flags kept) */
static int
xattr_flags_sync(struct apfs_wvol *v, struct ino *i)
{
	struct xflag_ctx xf = { 0 };
	const uint64_t mask = APFS_INODE_HAS_RSRC_FORK | APFS_INODE_HAS_SECURITY_EA | APFS_INODE_HAS_FINDER_INFO;
	int err;

	if ((err = xattr_walk_names(v, i->id, xflag_cb, &xf)) != 0) {
		return err;
	}
	IV(i)->internal_flags = (IV(i)->internal_flags & ~(mask | APFS_INODE_NO_RSRC_FORK)) | xf.flags;
	if (!(xf.flags & APFS_INODE_HAS_RSRC_FORK)) {
		IV(i)->internal_flags |= APFS_INODE_NO_RSRC_FORK;      /* (one of the two, always: apfsck) */
	}
	return 0;
}

int
apfs_fs_dataless_partial(struct apfs_wvol *v, uint64_t id, bool *partial)
{
	uint8_t key[XATTR_KEY_MAX], val[5];
	uint32_t klen = xattr_key(id, APFS_FPFS_PARTIAL_XATTR, key), len;
	uint16_t flags, size;
	int err = apfs_bt_get(&v->fs, key, klen, val, sizeof(val), &len);

	*partial = false;
	if (err != 0) {
		return err == ENOENT ? 0 : err;
	}
	if (len != sizeof(val)) {
		return EIO;
	}
	memcpy(&flags, val, sizeof(flags));
	memcpy(&size, val + sizeof(flags), sizeof(size));
	if (flags != (APFS_XATTR_FILE_SYSTEM_OWNED | APFS_XATTR_DATA_EMBEDDED) || size != 1 || val[4] != 1) {
		return EIO;
	}
	*partial = true;
	return 0;
}

static int
xattr_check_mutable(struct apfs_wvol *v, uint64_t id, const char *name)
{
	struct apfs_fs_inode st;
	int err;

	if (strcmp(name, APFS_DIR_STATS_XATTR) == 0 || strcmp(name, APFS_FPFS_PARTIAL_XATTR) == 0 ||
	    strcmp(name, APFS_FPFS_PURGEABLE_XATTR) == 0) {
		return EPERM;
	}
	if (strcmp(name, APFS_DECMPFS_XATTR_NAME) != 0) {
		return 0;
	}
	err = apfs_fs_stat(v, id, &st);
	return err ? err : (st.bsd_flags & APFS_BSD_DATALESS) ? EPERM : 0;
}

int
apfs_fs_setxattr(struct apfs_wvol *v, uint64_t id, const char *name, const void *val, uint32_t len, int xflags)
{
	uint8_t key[XATTR_KEY_MAX], tmp[8];
	uint32_t klen = xattr_key(id, name, key), tl;
	struct ino i;
	bool exists;
	int err;

	if ((err = xattr_check_mutable(v, id, name)) != 0) {
		return err;
	}
	if (klen == 0) {
		return ENAMETOOLONG;
	}
	exists = apfs_bt_get(&v->fs, key, klen, tmp, sizeof(tmp), &tl) == 0;
	if ((xflags & APFS_XATTR_CREATE) && exists) {
		return EEXIST;
	}
	if ((xflags & APFS_XATTR_REPLACE) && !exists) {
		return ENOATTR_APFS;
	}
	op_begin(v);
	if ((err = xattr_set(v, id, name, val, len, 0)) == 0 && (err = ino_load(v, id, &i)) == 0) {
		touch(v, &i, false);
		if ((err = xattr_flags_sync(v, &i)) == 0) {
			err = ino_store(v, &i);
			if (err == 0 && strcmp(name, APFS_RSRC_FORK_XATTR_NAME) == 0) {
				bool changed;

				err = stats_file_write(v, &i, ino_data_bytes(&i), &changed);
			}
		}
		ino_free(v, &i);
	}
	return op_end(v, err);
}

static int
xattr_remove(struct apfs_wvol *v, uint64_t id, const char *name)
{
	uint8_t key[XATTR_KEY_MAX];
	uint32_t klen = xattr_key(id, name, key);
	struct xrec *x = apfs_alloc(sizeof(*x));
	int err;

	if (x == NULL) {
		return ENOMEM;
	}
	if (klen == 0) {
		err = ENAMETOOLONG;
	} else if ((err = xrec_get(v, key, klen, x)) == 0) {
		if ((x->flags & APFS_XATTR_DATA_STREAM) == 0 || (err = xstream_free(v, &x->xs)) == 0) {
			err = apfs_bt_del(&v->fs, key, klen);
		}
	}
	apfs_free(x, sizeof(*x));
	return err == ENOENT ? ENOATTR_APFS : err;
}

int
apfs_fs_removexattr(struct apfs_wvol *v, uint64_t id, const char *name)
{
	struct ino i;
	int err;

	if ((err = xattr_check_mutable(v, id, name)) != 0) {
		return err;
	}
	op_begin(v);
	if ((err = xattr_remove(v, id, name)) == 0 && (err = ino_load(v, id, &i)) == 0) {
		touch(v, &i, false);
		if ((err = xattr_flags_sync(v, &i)) == 0) {
			err = ino_store(v, &i);
			if (err == 0 && strcmp(name, APFS_RSRC_FORK_XATTR_NAME) == 0) {
				bool changed;

				err = stats_file_write(v, &i, ino_data_bytes(&i), &changed);
			}
		}
		ino_free(v, &i);
	}
	return op_end(v, err);
}

#define DATALESS_PKG_COUNT_SHIFT 40
#define DATALESS_PKG_SIZE_MASK ((1ULL << DATALESS_PKG_COUNT_SHIFT) - 1)

int
apfs_fs_dataless_dir_info(struct apfs_wvol *v, uint64_t id, struct apfs_fs_dataless_dir *info)
{
	struct apfs_decmpfs_disk_header header;
	uint8_t key[XATTR_KEY_MAX];
	uint8_t prefix[4 + sizeof(header)];
	uint32_t klen = xattr_key(id, APFS_DECMPFS_XATTR_NAME, key);
	uint32_t vlen;
	uint16_t flags, len;
	int err;

	if ((err = apfs_bt_get(&v->fs, key, klen, prefix, sizeof(prefix), &vlen)) != 0) {
		return err == ENOENT ? EIO : err;
	}
	if (vlen < sizeof(prefix)) {
		return EIO;
	}
	memcpy(&flags, prefix, sizeof(flags));
	memcpy(&len, prefix + 2, sizeof(len));
	memcpy(&header, prefix + 4, sizeof(header));
	if ((flags & (APFS_XATTR_DATA_STREAM | APFS_XATTR_DATA_EMBEDDED)) != APFS_XATTR_DATA_EMBEDDED ||
	    len < sizeof(header) || 4u + len != vlen || header.compression_magic != APFS_DECMPFS_MAGIC) {
		return EIO;
	}
	if (header.compression_type == APFS_DATALESS_PKG_TYPE) {
		*info = (struct apfs_fs_dataless_dir){
			.package_bytes = header.uncompressed_size & DATALESS_PKG_SIZE_MASK,
			.entries = (uint32_t)(header.uncompressed_size >> DATALESS_PKG_COUNT_SHIFT),
			.package = true,
		};
	} else if (header.compression_type == APFS_DATALESS_FILE_TYPE && header.uncompressed_size <= UINT32_MAX) {
		*info = (struct apfs_fs_dataless_dir){ .entries = (uint32_t)header.uncompressed_size };
	} else {
		return EIO;
	}
	return 0;
}


/*
 * The 23G90 purgeable index includes other policies (including unlink).
 * Store this writer's per-file records separately from that native index.
 */
struct fpfs_purge_record {
	uint64_t flags;
	uint64_t sync_root;
	uint64_t start_ns;
};

#define FPFS_PURGE_LEGACY_SIZE offsetof(struct fpfs_purge_record, start_ns)

static int
purge_record_decode(const uint8_t *val, uint32_t len, struct fpfs_purge_record *record)
{
	uint16_t flags, size;

	if (len != 4 + FPFS_PURGE_LEGACY_SIZE && len != 4 + sizeof(*record)) {
		return EIO;
	}
	memcpy(&flags, val, sizeof(flags));
	memcpy(&size, val + 2, sizeof(size));
	if (flags != (APFS_XATTR_FILE_SYSTEM_OWNED | APFS_XATTR_DATA_EMBEDDED) || size != len - 4) {
		return EIO;
	}
	memset(record, 0, sizeof(*record));
	memcpy(record, val + 4, size);
	return (record->flags & APFS_FPFS_PURGE_MARK) ? 0 : EIO;
}

static int
purge_record_get(struct apfs_wvol *v, uint64_t id, struct fpfs_purge_record *record)
{
	uint8_t key[XATTR_KEY_MAX], val[4 + sizeof(*record)];
	uint32_t klen = xattr_key(id, APFS_FPFS_PURGEABLE_XATTR, key), len;
	int err = apfs_bt_get(&v->fs, key, klen, val, sizeof(val), &len);

	memset(record, 0, sizeof(*record));
	return err == ENOENT ? 0 : err ? err : purge_record_decode(val, len, record);
}

static bool
fpfs_file_header(const struct apfs_decmpfs_disk_header *header)
{
	return header->compression_magic == APFS_DECMPFS_MAGIC && header->compression_type == APFS_DATALESS_FILE_TYPE;
}

/* Only the embedded, ordinary-file header can take part in this transition. */
static int
purge_header_get(struct apfs_wvol *v, uint64_t id, struct apfs_decmpfs_disk_header *header, bool *present)
{
	uint8_t key[XATTR_KEY_MAX], val[4 + sizeof(*header)];
	uint32_t klen = xattr_key(id, APFS_DECMPFS_XATTR_NAME, key), len;
	uint16_t flags, size;
	int err = apfs_bt_get(&v->fs, key, klen, val, sizeof(val), &len);

	*present = false;
	if (err) {
		return err == ENOENT ? 0 : err;
	}
	if (len >= sizeof(val) && len <= 4 + APFS_DATALESS_MAX_ATTR) {
		memcpy(&flags, val, sizeof(flags));
		memcpy(&size, val + 2, sizeof(size));
		memcpy(header, val + 4, sizeof(*header));
		*present = flags == APFS_XATTR_DATA_EMBEDDED && size == len - 4 && fpfs_file_header(header);
	}
	return 0;
}

/* Used before content changes, including writes through an already open fd. */
int
apfs_fs_invalidate_purgeable(struct apfs_wvol *v, uint64_t id, bool *changed)
{
	struct apfs_decmpfs_disk_header header;
	struct fpfs_purge_record record;
	struct apfs_fs_inode st;
	bool prepared;
	int err;

	*changed = false;
	if ((err = purge_record_get(v, id, &record)) != 0 ||
	    (err = purge_header_get(v, id, &header, &prepared)) != 0) {
		return err;
	}
	if (prepared) {
		if ((err = apfs_fs_stat(v, id, &st)) != 0) {
			return err;
		}
		/* Leave the authoritative decmpfs metadata of an actual placeholder alone. */
		prepared = S_TYPE(st.mode) == S_REG && !(st.bsd_flags & APFS_DATALESS_FLAGS);
	}
	if (record.flags == 0 && !prepared) {
		return 0;
	}
	op_begin(v);
	if (record.flags != 0) {
		err = xattr_remove(v, id, APFS_FPFS_PURGEABLE_XATTR);
	}
	if (err == 0 && prepared) {
		err = xattr_remove(v, id, APFS_DECMPFS_XATTR_NAME);
	}
	*changed = err == 0;
	return op_end(v, err ? EIO : 0);
}

static int
purge_target(struct apfs_wvol *v, struct ino *i, uint64_t *root)
{
	const struct apfs_j_inode_val *iv = IV(i);

	if (S_TYPE(iv->mode) != S_REG || i->id < APFS_MIN_USER_INO_NUM ||
	    (iv->internal_flags & (APFS_INODE_IS_APFS_PRIVATE | APFS_INODE_HAS_RSRC_FORK |
	    APFS_INODE_IS_PURGEABLE | APFS_INODE_WANTS_TO_BE_PURGEABLE))) {
		return ENOTSUP;
	}
	if (iv->bsd_flags & APFS_BSD_IMMUTABLE_APPEND) {
		return EPERM;
	}
	if (iv->nlink != 1 || iv->private_id != i->id || iv->parent_id == APFS_PRIV_DIR_INO_NUM) {
		return EBUSY;
	}
	if (iv->bsd_flags & APFS_DATALESS_FLAGS) {
		return ENOTSUP;
	}
	return apfs_fs_find_sync_root(v, i->id, false, root);
}

static int
purge_info(struct apfs_wvol *v, uint64_t id, const struct fpfs_purge_record *record, struct apfs_fs_purgeable *info)
{
	struct apfs_decmpfs_disk_header header;
	struct ino i;
	bool prepared = true;
	uint64_t root;
	int err = ino_load(v, id, &i);

	if (err) {
		return err;
	}
	err = purge_target(v, &i, &root);
	if (err == 0 && (record->flags & APFS_FPFS_PURGE_CONVERT)) {
		err = purge_header_get(v, id, &header, &prepared);
		prepared = prepared && header.uncompressed_size == i.ds.size;
	}
	if (err == 0 && prepared && root == record->sync_root) {
		*info = (struct apfs_fs_purgeable){
			.flags = record->flags, .sync_root = root, .bytes = ino_data_bytes(&i),
			.start_ns = record->start_ns,
			.uid = (record->flags & APFS_FPFS_PURGE_UID) ? (uint32_t)(record->flags >> 32) : IV(&i)->owner,
		};
	}
	ino_free(v, &i);
	return err == ENOTSUP || err == EPERM || err == EBUSY ? 0 : err;
}

int
apfs_fs_get_purgeable(struct apfs_wvol *v, uint64_t id, struct apfs_fs_purgeable *info)
{
	struct fpfs_purge_record record;
	int err = purge_record_get(v, id, &record);

	memset(info, 0, sizeof(*info));
	return err || record.flags == 0 ? err : purge_info(v, id, &record, info);
}

int
apfs_fs_mark_purgeable(struct apfs_wvol *v, uint64_t id, uint64_t flags, uint64_t sync_root, bool *changed)
{
	return apfs_fs_mark_purgeable_at(v, id, flags, sync_root, 0, changed);
}

int
apfs_fs_mark_purgeable_at(struct apfs_wvol *v, uint64_t id, uint64_t flags, uint64_t sync_root,
    uint64_t start_ns, bool *changed)
{
	const uint64_t supported = (APFS_FPFS_PURGE_CLASSES | UINT64_C(0xff)) | APFS_FPFS_PURGE_CONVERT | APFS_FPFS_PURGE_MARK |
	    APFS_FPFS_PURGE_UID | APFS_FPFS_PURGE_UPDATE | APFS_FPFS_PURGE_URGENCY | (UINT64_C(0xffffffff) << 32);
	struct fpfs_purge_record old, record = { .flags = flags & ~APFS_FPFS_PURGE_UPDATE, .start_ns = start_ns };
	struct apfs_decmpfs_disk_header header;
	struct ino i;
	bool prepared;
	int err;

	*changed = false;
	if (flags & ~supported || (flags != 0 && (!(flags & APFS_FPFS_PURGE_MARK) || (flags & 0xff) > 13)) ||
	    ((flags >> 32) != 0 && !(flags & APFS_FPFS_PURGE_UID)) ||
	    ((flags & APFS_FPFS_PURGE_URGENCY) >> APFS_FPFS_PURGE_URGENCY_SHIFT) > 6) {
		return ENOTSUP;
	}
	if (start_ns != 0 && (start_ns < v->now || flags == 0 ||
	    (flags & (APFS_FPFS_PURGE_CONVERT | APFS_FPFS_PURGE_UPDATE)))) {
		return EINVAL;
	}
	if ((err = ino_load(v, id, &i)) != 0) {
		return err;
	}
	if ((err = purge_record_get(v, id, &old)) != 0) {
		goto out;
	}
	if (flags == 0) {
		if (old.flags == 0) {
			goto out;
		}
	} else {
		if ((err = purge_target(v, &i, &record.sync_root)) != 0) {
			goto out;
		}
		if (sync_root != 0 && sync_root != record.sync_root) {
			err = EXDEV;
			goto out;
		}
		if (flags & APFS_FPFS_PURGE_CONVERT) {
			if ((err = purge_header_get(v, id, &header, &prepared)) != 0) {
				goto out;
			}
			if (!prepared || header.uncompressed_size != i.ds.size || i.ds.size > INT64_MAX) {
				err = EINVAL;
				goto out;
			}
		}
		if (flags & APFS_FPFS_PURGE_UPDATE) {
			if (!(old.flags & APFS_FPFS_PURGE_CONVERT) || old.sync_root != record.sync_root ||
			    !(flags & APFS_FPFS_PURGE_CONVERT)) {
				err = EINVAL;
				goto out;
			}
			const uint64_t urgency = APFS_FPFS_PURGE_URGENCY | APFS_FPFS_PURGE_CLASSES;

			record.flags = (old.flags & ~urgency) | (flags & urgency);
		}
		if (old.flags == record.flags && old.sync_root == record.sync_root && old.start_ns == record.start_ns) {
			goto out;
		}
	}

	op_begin(v);
	err = flags == 0 ? xattr_remove(v, id, APFS_FPFS_PURGEABLE_XATTR) :
	    xattr_set(v, id, APFS_FPFS_PURGEABLE_XATTR, &record,
	        record.start_ns == 0 ? FPFS_PURGE_LEGACY_SIZE : sizeof(record), APFS_XATTR_FILE_SYSTEM_OWNED);
	*changed = err == 0;
	err = op_end(v, err ? EIO : 0);
out:
	ino_free(v, &i);
	return err;
}

struct purge_scan {
	struct apfs_wvol *v;
	struct apfs_fs_purge_totals *totals;
	uint64_t classes, now;
	uint32_t uid;
};

static int
purge_accumulate(struct purge_scan *scan, uint64_t id, const struct fpfs_purge_record *record)
{
	struct apfs_fs_purgeable info = {0};
	struct apfs_fs_purge_totals *totals = scan->totals;
	uint64_t classes = record->flags & APFS_FPFS_PURGE_CLASSES;
	unsigned reason = (unsigned)(record->flags & 0xff);
	int err;

	if (classes == 0) {
		classes = APFS_FPFS_PURGE_DEFAULT;
	}
	if (record->flags == 0 || record->start_ns > scan->now || (scan->classes != 0 && !(classes & scan->classes))) {
		return 0;
	}
	if ((err = purge_info(scan->v, id, record, &info)) != 0 || info.flags == 0 ||
	    (scan->uid != 0 && scan->uid != info.uid && info.uid != 99)) {
		return err;
	}
	if (totals->count[0] == UINT64_MAX || totals->bytes[0] > UINT64_MAX - info.bytes) {
		return EOVERFLOW;
	}
	totals->count[0]++;
	totals->bytes[0] += info.bytes;
	if (reason > 0 && reason < APFS_FPFS_PURGE_REASONS) {
		totals->count[reason]++;
		totals->bytes[reason] += info.bytes;
	}
	return 0;
}

static int
purge_scan_record(void *ctx, const uint8_t *key, uint32_t klen, const uint8_t *val, uint32_t vlen)
{
	struct purge_scan *scan = ctx;
	struct fpfs_purge_record record;
	uint64_t hdr;
	int err;

	if (klen != 10 + sizeof(APFS_FPFS_PURGEABLE_XATTR)) {
		return 0;
	}
	memcpy(&hdr, key, sizeof(hdr));
	if ((hdr >> APFS_OBJ_TYPE_SHIFT) != APFS_TYPE_XATTR ||
	    memcmp(key + 10, APFS_FPFS_PURGEABLE_XATTR, sizeof(APFS_FPFS_PURGEABLE_XATTR)) != 0) {
		return 0;
	}
	err = purge_record_decode(val, vlen, &record);
	return err ? err : purge_accumulate(scan, hdr & APFS_OBJ_ID_MASK, &record);
}

struct purge_dir_scan {
	struct purge_scan *scan;
	uint64_t dir, child, next;
};

static int
purge_scan_entry(void *ctx, const char *name, size_t len, uint64_t id, uint8_t type, uint64_t next)
{
	struct purge_dir_scan *dir = ctx;
	struct apfs_wvol *v = dir->scan->v;
	struct fpfs_purge_record record;
	struct apfs_fs_inode st;
	int err;

	(void)name;
	(void)len;
	if (type == APFS_DT_REG) {
		err = purge_record_get(v, id, &record);
		return err ? err : purge_accumulate(dir->scan, id, &record);
	}
	if (type != APFS_DT_DIR || id == APFS_PRIV_DIR_INO_NUM) {
		return 0;
	}
	if ((err = apfs_fs_stat(v, id, &st)) != 0) {
		return err;
	}
	if (st.internal_flags & APFS_INODE_IS_APFS_PRIVATE) {
		return 0;
	}
	if (S_TYPE(st.mode) != S_DIR || st.parent != dir->dir || id == dir->dir) {
		return EIO;
	}
	dir->child = id;
	dir->next = next;
	return -1;
}

static int
purge_scan_subtree(struct purge_scan *scan, uint64_t id)
{
	/* Park one directory cursor per depth, without recursing on the kernel stack. */
	const unsigned limit = 1024;
	struct purge_frame {
		uint64_t dir, cookie;
	} *frames = apfs_alloc(limit * sizeof(*frames));
	unsigned depth = 1;
	int err = 0;

	if (frames == NULL) {
		return ENOMEM;
	}
	frames[0] = (struct purge_frame){ id, APFS_COOKIE_FIRST };
	while (depth != 0) {
		struct purge_frame *frame = &frames[depth - 1];
		struct purge_dir_scan dir = { .scan = scan, .dir = frame->dir };

		err = apfs_fs_readdir(scan->v, frame->dir, frame->cookie, purge_scan_entry, &dir);
		if (err == 0) {
			depth--;
			continue;
		}
		if (err != -1) {
			break;
		}
		if (dir.child == 0 || depth == limit || dir.next <= frame->cookie) {
			err = EIO;
			break;
		}
		frame->cookie = dir.next;
		frames[depth++] = (struct purge_frame){ dir.child, APFS_COOKIE_FIRST };
	}
	apfs_free(frames, limit * sizeof(*frames));
	return err;
}

int
apfs_fs_purge_totals(struct apfs_wvol *v, uint64_t id, uint64_t classes, uint32_t uid, uint64_t now,
    struct apfs_fs_purge_totals *totals)
{
	struct purge_scan scan = { .v = v, .totals = totals, .classes = classes, .uid = uid, .now = now };
	struct fpfs_purge_record record;
	struct apfs_fs_inode st;
	int err;

	memset(totals, 0, sizeof(*totals));
	if (classes & ~APFS_FPFS_PURGE_CLASSES) {
		return EINVAL;
	}
	if (id != 0) {
		if ((err = apfs_fs_stat(v, id, &st)) != 0) {
			return err;
		}
		if (S_TYPE(st.mode) == S_REG) {
			err = purge_record_get(v, id, &record);
			return err ? err : purge_accumulate(&scan, id, &record);
		}
		if (S_TYPE(st.mode) != S_DIR || id == APFS_PRIV_DIR_INO_NUM ||
		    (st.internal_flags & APFS_INODE_IS_APFS_PRIVATE)) {
			return ENOTSUP;
		}
		return purge_scan_subtree(&scan, id);
	}
	return apfs_bt_walk(&v->fs, NULL, 0, NULL, 0, purge_scan_record, &scan);
}

static int
purge_check_evict(struct apfs_wvol *v, struct ino *i, uint64_t now, struct fpfs_purge_record *record,
    struct apfs_decmpfs_disk_header *header)
{
	uint64_t root;
	bool prepared;
	int err;

	if ((err = purge_target(v, i, &root)) != 0 || (err = purge_record_get(v, i->id, record)) != 0 ||
	    (err = purge_header_get(v, i->id, header, &prepared)) != 0) {
		return err;
	}
	/* Explicit eviction can follow header preparation without a persistent mark. */
	if ((record->flags != 0 && record->sync_root != root) ||
	    !prepared || header->uncompressed_size != i->ds.size || i->ds.size > INT64_MAX) {
		return EINVAL;
	}
	return record->start_ns > now ? EAGAIN : 0;
}

int
apfs_fs_check_evict(struct apfs_wvol *v, uint64_t id, uint64_t now)
{
	struct apfs_decmpfs_disk_header header;
	struct fpfs_purge_record record;
	struct ino i;
	int err = ino_load(v, id, &i);

	if (err == 0) {
		err = purge_check_evict(v, &i, now, &record, &header);
		ino_free(v, &i);
	}
	return err;
}

int
apfs_fs_evict(struct apfs_wvol *v, uint64_t id, uint64_t *bytes, bool *changed)
{
	struct apfs_decmpfs_disk_header header;
	struct fpfs_purge_record record;
	struct extents ex;
	struct stream stream;
	struct ino i;
	uint64_t old_bytes;
	bool stats_changed;
	int err;

	*bytes = 0;
	*changed = false;
	if ((err = ino_load(v, id, &i)) != 0) {
		return err;
	}
	if (S_TYPE(IV(&i)->mode) == S_REG && (IV(&i)->bsd_flags & APFS_BSD_DATALESS)) {
		/* A retry after an already completed conversion must leave backfill alone. */
		goto out;
	}
	if ((err = purge_check_evict(v, &i, v->now, &record, &header)) != 0) {
		goto out;
	}
	if ((err = file_stream(v, &i, &stream)) != 0 || (err = extents_read(v, stream.id, &ex)) != 0) {
		goto out;
	}
	for (uint32_t idx = 0; idx < ex.n && err == 0; idx++) {
		err = extent_owned(v, stream.id, &ex.e[idx]);
	}
	extents_free(&ex);
	if (err) {
		goto out;
	}

	old_bytes = ino_data_bytes(&i);
	op_begin(v);
	if ((err = stream_shrink(v, &stream, 0)) == 0 &&
	    (record.flags == 0 || (err = xattr_remove(v, id, APFS_FPFS_PURGEABLE_XATTR)) == 0)) {
		memset(&i.ds, 0, sizeof(i.ds));
		i.has_ds = false;
		IV(&i)->bsd_flags |= APFS_DATALESS_FLAGS;
		IV(&i)->internal_flags |= APFS_INODE_HAS_UNCOMPRESSED_SIZE;
		IV(&i)->uncompressed_size = header.uncompressed_size;
		touch(v, &i, false);
		if ((err = ino_store(v, &i)) == 0) {
			err = stats_file_write(v, &i, old_bytes, &stats_changed);
		}
	}
	err = op_end(v, err ? EIO : 0);
	if (err == 0) {
		*bytes = old_bytes;
		*changed = true;
	}
out:
	ino_free(v, &i);
	return err;
}

/* Publish the FPFS payload and inode flags in the same transaction as any statistics updates. */
static int
set_dataless(struct apfs_wvol *v, uint64_t id, const void *payload, uint32_t len, bool *changed)
{
	struct apfs_decmpfs_disk_header header = { 0 };
	struct ino i;
	bool regular, partial = false, setting = payload != NULL;
	int err;

	*changed = false;
	if (setting) {
		if (len < sizeof(header) || len > APFS_DATALESS_MAX_ATTR) {
			return EINVAL;
		}
		memcpy(&header, payload, sizeof(header));
		if (header.compression_magic != APFS_DECMPFS_MAGIC ||
		    (header.compression_type != APFS_DATALESS_FILE_TYPE && header.compression_type != APFS_DATALESS_PKG_TYPE)) {
			return EINVAL;
		}
	}
	if ((err = ino_load(v, id, &i)) != 0) {
		return err;
	}
	regular = S_TYPE(IV(&i)->mode) == S_REG;
	if (!regular && S_TYPE(IV(&i)->mode) != S_DIR) {
		err = EINVAL;
		goto out;
	}
	if (!regular && (id < APFS_MIN_USER_INO_NUM || (IV(&i)->internal_flags & APFS_INODE_IS_APFS_PRIVATE))) {
		err = ENOTSUP;
		goto out;
	}
	if (setting) {
		uint8_t key[XATTR_KEY_MAX];
		uint32_t klen = xattr_key(id, APFS_DECMPFS_XATTR_NAME, key);
		struct xrec *old;
		bool dataless = (IV(&i)->bsd_flags & APFS_BSD_DATALESS) != 0;

		if ((regular && (header.compression_type != APFS_DATALESS_FILE_TYPE || header.uncompressed_size > INT64_MAX)) ||
		    (!regular && header.compression_type == APFS_DATALESS_FILE_TYPE && header.uncompressed_size > UINT32_MAX)) {
			err = EINVAL;
			goto out;
		}
		old = apfs_alloc(sizeof(*old));
		if (old == NULL) {
			err = ENOMEM;
			goto out;
		}
		err = xrec_get(v, key, klen, old);
		if (err == 0) {
			bool identical = dataless && (old->flags & APFS_XATTR_DATA_EMBEDDED) &&
			    old->len == len && memcmp(old->data, payload, len) == 0;
			struct apfs_fs_dataless_dir info;

			apfs_free(old, sizeof(*old));
			if (identical || regular || !dataless) {
				err = identical ? 0 : EEXIST;
				goto out;
			}
			/* Refresh existing directory metadata while retaining local members. */
			if ((err = apfs_fs_dataless_dir_info(v, id, &info)) != 0) {
				goto out;
			}
		} else {
			apfs_free(old, sizeof(*old));
			if (err != ENOENT) {
				goto out;
			}
			if ((regular && (IV(&i)->nlink != 1 || i.ds.size != 0 || i.ds.alloced_size != 0)) ||
			    (IV(&i)->bsd_flags & APFS_DATALESS_FLAGS)) {
				err = EBUSY;
				goto out;
			}
		}
	} else if (!(IV(&i)->bsd_flags & APFS_BSD_DATALESS)) {
		err = 0;
		goto out;
	} else if (regular) {
		if ((err = apfs_fs_dataless_partial(v, id, &partial)) != 0) {
			goto out;
		}
		if (partial && (i.ds.size != IV(&i)->uncompressed_size || i.sparse != 0)) {
			err = ENODATA;
			goto out;
		}
	}

	op_begin(v);
	if (setting) {
		err = xattr_set(v, id, APFS_DECMPFS_XATTR_NAME, payload, len, 0);
		IV(&i)->bsd_flags |= APFS_DATALESS_FLAGS;
		/* The directory count and package size belong to the xattr. */
		if (regular) {
			IV(&i)->internal_flags |= APFS_INODE_HAS_UNCOMPRESSED_SIZE;
			IV(&i)->uncompressed_size = header.uncompressed_size;
		}
	} else {
		err = xattr_remove(v, id, APFS_DECMPFS_XATTR_NAME);
		if (err == 0 && partial) {
			err = xattr_remove(v, id, APFS_FPFS_PARTIAL_XATTR);
		}
		IV(&i)->bsd_flags &= ~APFS_DATALESS_FLAGS;
		IV(&i)->internal_flags &= ~APFS_INODE_HAS_UNCOMPRESSED_SIZE;
		IV(&i)->uncompressed_size = 0;
	}
	if (err == 0) {
		bool stats_changed;

		touch(v, &i, false);
		if ((err = ino_store(v, &i)) == 0) {
			err = stats_file_write(v, &i, ino_data_bytes(&i), &stats_changed);
		}
	}
	/* Once a mutation starts, the writer must discard a failed transaction. */
	err = op_end(v, err ? EIO : 0);
	*changed = err == 0;
out:
	ino_free(v, &i);
	return err;
}

int
apfs_fs_set_dataless(struct apfs_wvol *v, uint64_t id, const void *payload, uint32_t len, bool *changed)
{
	if (payload == NULL) {
		*changed = false;
		return EINVAL;
	}
	return set_dataless(v, id, payload, len, changed);
}

int
apfs_fs_unset_dataless(struct apfs_wvol *v, uint64_t id, bool *changed)
{
	return set_dataless(v, id, NULL, 0, changed);
}

int
apfs_fs_getxattr(struct apfs_wvol *v, uint64_t id, const char *name, void *buf, uint32_t room, uint32_t *len)
{
	uint8_t key[XATTR_KEY_MAX];
	uint32_t klen = xattr_key(id, name, key);
	struct xrec *x;
	int err;

	if (strcmp(name, APFS_DIR_STATS_XATTR) == 0 || strcmp(name, APFS_FPFS_PARTIAL_XATTR) == 0 ||
	    strcmp(name, APFS_FPFS_PURGEABLE_XATTR) == 0) {
		return ENOATTR_APFS;
	}
	if (klen == 0) {
		return ENAMETOOLONG;
	}
	if ((x = apfs_alloc(sizeof(*x))) == NULL) {
		return ENOMEM;
	}
	if ((err = xrec_get(v, key, klen, x)) == 0) {
		bool stream = (x->flags & APFS_XATTR_DATA_STREAM) != 0;
		uint64_t size = stream ? x->xs.dstream.size : x->len;

		*len = (uint32_t)size;
		if (buf != NULL && size > room) {
			err = ERANGE;
		} else if (buf != NULL) {
			if (stream) {
				err = stream_read(v, x->xs.xattr_obj_id, 0, buf, size);
			} else {
				memcpy(buf, x->data, size);
			}
		}
	}
	apfs_free(x, sizeof(*x));
	return err == ENOENT ? ENOATTR_APFS : err;
}

struct xl_ctx {
	uint64_t id;
	int    (*cb)(void *, const char *, size_t);
	void    *ctx;
	bool     all;           /* the file system's own too */
	int      stopped;
	/* (or: names collected, for a removal or copy after the walk) */
	char    *names;
	size_t   used, room;
	bool     more;
};

static int
xl_cb(void *c, const uint8_t *key, uint32_t klen, const uint8_t *val, uint32_t vlen)
{
	struct xl_ctx *xl = c;
	uint64_t h;
	uint16_t nl, flags = 0;

	memcpy(&h, key, 8);
	if ((h & APFS_OBJ_ID_MASK) != xl->id || (uint8_t)(h >> APFS_OBJ_TYPE_SHIFT) != APFS_TYPE_XATTR) {
		return -1;
	}
	if (klen < 11) {
		return EIO;
	}
	memcpy(&nl, key + 8, 2);
	if (vlen >= 2) {
		memcpy(&flags, val, 2);
	}
	if (nl == 0 || 10u + nl > klen) {
		return EIO;
	}
	if ((flags & APFS_XATTR_FILE_SYSTEM_OWNED) && !xl->all) {
		return 0;
	}
	if (xl->cb != NULL) {
		int r = xl->cb(xl->ctx, (const char *)key + 10, nl - 1u);

		if (r != 0) {
			xl->stopped = r;
		}
		return r;
	}
	if (xl->used + nl > xl->room) {
		xl->more = true;
		return -1;
	}
	memcpy(xl->names + xl->used, key + 10, nl);
	xl->names[xl->used + nl - 1] = 0;
	xl->used += nl;
	return 0;
}

static int
xattr_walk(struct apfs_wvol *v, struct xl_ctx *xl)
{
	uint64_t lo = jkey(xl->id, APFS_TYPE_XATTR), hi = jkey(xl->id, APFS_TYPE_XATTR + 1);
	int err = apfs_bt_walk(&v->fs, &lo, 8, &hi, 8, xl_cb, xl);

	if (xl->stopped != 0) {
		return xl->stopped;
	}
	return err == -1 ? 0 : err;
}

int
apfs_fs_listxattr(struct apfs_wvol *v, uint64_t id, int (*cb)(void *ctx, const char *name, size_t len), void *ctx)
{
	struct xl_ctx xl = { .id = id, .cb = cb, .ctx = ctx };

	return xattr_walk(v, &xl);
}

/* (the names given NUL-terminated: copied out of the key first) */
struct xwn_ctx {
	int  (*cb)(void *, const char *, size_t);
	void *ctx;
};

static int
xwn_cb(void *c, const char *name, size_t len)
{
	struct xwn_ctx *x = c;
	char nm[256];

	if (len >= sizeof(nm)) {
		return 0;
	}
	memcpy(nm, name, len);
	nm[len] = 0;
	return x->cb(x->ctx, nm, len);
}

static int
xattr_walk_names(struct apfs_wvol *v, uint64_t id, int (*cb)(void *, const char *, size_t), void *ctx)
{
	struct xwn_ctx x = { cb, ctx };

	return apfs_fs_listxattr(v, id, xwn_cb, &x);
}

/* Every attribute of ID removed (the file going), the file system's own too */
static int
xattrs_free(struct apfs_wvol *v, uint64_t id)
{
	struct xl_ctx xl = { .id = id, .all = true, .room = 4096 };
	int err = 0;

	if ((xl.names = apfs_alloc(xl.room)) == NULL) {
		return ENOMEM;
	}
	do {
		xl.used = 0;
		xl.more = false;
		if ((err = xattr_walk(v, &xl)) != 0) {
			break;
		}
		for (size_t at = 0; at < xl.used && err == 0; at += strlen(xl.names + at) + 1) {
			err = xattr_remove(v, id, xl.names + at);
		}
	} while (err == 0 && xl.more);
	apfs_free(xl.names, xl.room);
	return err;
}

int
apfs_fs_copy_xattrs(struct apfs_wvol *v, uint64_t src, uint64_t dst, bool with_acl)
{
	struct xl_ctx xl = { .id = src, .all = false, .room = 16384 };
	uint8_t *buf = NULL;
	const uint32_t room = 16u << 20;
	struct apfs_fs_inode src_st, dst_st;
	int err;

	if ((err = apfs_fs_stat(v, src, &src_st)) != 0 || (err = apfs_fs_stat(v, dst, &dst_st)) != 0) {
		return err;
	}
	if ((src_st.bsd_flags | dst_st.bsd_flags) & APFS_BSD_DATALESS) {
		return ENODATA;
	}
	if ((xl.names = apfs_alloc(xl.room)) == NULL) {
		return ENOMEM;
	}
	op_begin(v);
	if ((err = xattr_walk(v, &xl)) == 0 && xl.more) {
		err = fail(v, E2BIG, "more attributes than a copy takes");
	}
	for (size_t at = 0; at < xl.used && err == 0; at += strlen(xl.names + at) + 1) {
		const char *name = xl.names + at;
		uint32_t len;

		if (!with_acl && strcmp(name, "com.apple.system.Security") == 0) {
			continue;
		}
		if ((err = apfs_fs_getxattr(v, src, name, NULL, 0, &len)) != 0) {
			break;
		}
		if (len > room) {
			err = E2BIG;
			break;
		}
		if ((buf = apfs_alloc(len ? len : 1)) == NULL) {
			err = ENOMEM;
			break;
		}
		if ((err = apfs_fs_getxattr(v, src, name, buf, len, &len)) == 0) {
			struct apfs_decmpfs_disk_header header;

			if (strcmp(name, APFS_DECMPFS_XATTR_NAME) == 0 && len >= sizeof(header)) {
				memcpy(&header, buf, sizeof(header));
				if (fpfs_file_header(&header)) {
					apfs_free(buf, len);
					buf = NULL;
					continue;
				}
			}
			err = xattr_set(v, dst, name, buf, len, 0);
		}
		apfs_free(buf, len ? len : 1);
		buf = NULL;
	}
	apfs_free(xl.names, xl.room);
	if (err == 0) {
		struct ino i;

		if ((err = ino_load(v, dst, &i)) == 0) {
			if ((err = xattr_flags_sync(v, &i)) == 0) {
				err = ino_store(v, &i);
			}
			ino_free(v, &i);
		}
	}
	return op_end(v, err);
}

int
apfs_fs_readlink(struct apfs_wvol *v, uint64_t id, char *buf, uint32_t room, uint32_t *len)
{
	uint32_t l;
	int err = apfs_fs_getxattr(v, id, APFS_SYMLINK_EA_NAME, buf, room, &l);

	if (err == 0) {
		*len = l != 0 && buf[l - 1] == 0 ? l - 1 : l;
	}
	return err;
}

/* ---- making and removing ---- */

static int
dir_count(struct apfs_wvol *v, uint64_t dir, int delta)
{
	struct ino i;
	int err;

	if ((err = ino_load(v, dir, &i)) != 0) {
		return err;
	}
	IV(&i)->nchildren += delta;
	touch(v, &i, true);
	err = ino_store(v, &i);
	ino_free(v, &i);
	return err;
}

static void
count_kind(struct apfs_wvol *v, uint16_t mode, int delta)
{
	struct apfs_superblock *vsb = VSB(v);

	switch (S_TYPE(mode)) {
	case S_DIR:
		vsb->apfs_num_directories += (uint64_t)(int64_t)delta;
		break;
	case S_REG:
		vsb->apfs_num_files += (uint64_t)(int64_t)delta;
		break;
	case S_LNK:
		vsb->apfs_num_symlinks += (uint64_t)(int64_t)delta;
		break;
	default:
		vsb->apfs_num_other_fsobjects += (uint64_t)(int64_t)delta;
		break;
	}
}

int
apfs_fs_make(struct apfs_wvol *v, uint64_t parent, const char *name, size_t len, uint32_t mask,
    const struct apfs_fs_attr *a, const char *target, uint32_t rdev, uint64_t *out)
{
	struct apfs_superblock *vsb = VSB(v);
	uint8_t key[DREC_KEY_MAX];
	uint32_t klen = drec_key(v, parent, name, len, key);
	uint16_t mode = a->mode;
	struct drec d;
	struct ino p, i;
	uint64_t id;
	int err;

	if (klen == 0) {
		return len > 255 ? ENAMETOOLONG : EINVAL;
	}
	if (S_TYPE(mode) == 0 || (S_TYPE(mode) == S_LNK && (target == NULL || strlen(target) + 1 > 1024))) {
		return EINVAL;
	}
	op_begin(v);
	memset(&p, 0, sizeof(p));
	memset(&i, 0, sizeof(i));
	if ((err = ino_load(v, parent, &p)) != 0) {
		goto out;
	}
	if (S_TYPE(IV(&p)->mode) != S_DIR) {
		err = ENOTDIR;
		goto out;
	}
	if (drec_get(v, key, klen, &d) == 0) {
		err = EEXIST;
		goto out;
	}
	id = vsb->apfs_next_obj_id++;
	if ((err = ino_new(v, id, &i)) != 0) {
		goto out;
	}
	IV(&i)->parent_id = parent;
	IV(&i)->private_id = id;
	IV(&i)->create_time = (mask & APFS_SET_BTIME) ? a->btime : v->now;
	IV(&i)->mod_time = (mask & APFS_SET_MTIME) ? a->mtime : v->now;
	IV(&i)->change_time = (mask & APFS_SET_CTIME) ? a->ctime : v->now;
	IV(&i)->access_time = (mask & APFS_SET_ATIME) ? a->atime : v->now;
	IV(&i)->internal_flags = APFS_INODE_NO_RSRC_FORK;
	if (S_TYPE(mode) == S_DIR) {
		IV(&i)->nchildren = 0;
	} else {
		IV(&i)->nlink = 1;
	}
	IV(&i)->default_protection_class = (mask & APFS_SET_PCLASS) ? a->pclass : 0;
	if (mask & APFS_SET_PCLASS) {
		IV(&i)->internal_flags |= APFS_INODE_PROT_CLASS_EXPLICIT;
	}
	IV(&i)->write_generation_counter = (mask & APFS_SET_GENCOUNT) ? a->gencount : 1;
	IV(&i)->bsd_flags = (mask & APFS_SET_FLAGS) ? a->bsd_flags & ~APFS_BSD_DATALESS : 0;
	IV(&i)->owner = (mask & APFS_SET_OWNER) ? a->owner : 0;
	IV(&i)->group = (mask & APFS_SET_GROUP) ? a->group : 0;
	IV(&i)->mode = mode;
	memcpy(i.name, name, len);
	i.name[len] = 0;
	i.has_name = true;
	if (mask & APFS_SET_DOCID) {
		i.docid = a->docid;
		if (a->docid >= vsb->apfs_next_doc_id) {
			vsb->apfs_next_doc_id = a->docid + 1;
		}
	}
	if (S_TYPE(mode) == 0020000 || S_TYPE(mode) == 0060000) {
		i.has_rdev = true;
		i.rdev = rdev;
	}
	if ((err = ino_store(v, &i)) != 0) {
		goto out;
	}
	if (S_TYPE(mode) == S_LNK &&
	    (err = xattr_set(v, id, APFS_SYMLINK_EA_NAME, target, (uint32_t)strlen(target) + 1, APFS_XATTR_FILE_SYSTEM_OWNED)) != 0) {
		goto out;
	}
	memset(&d, 0, sizeof(d));
	d.id = id;
	d.date_added = v->now;
	d.flags = dtype_of(mode);
	if ((err = drec_put(v, key, klen, &d)) != 0) {
		goto out;
	}
	IV(&p)->nchildren++;
	touch(v, &p, true);
	if ((err = ino_store(v, &p)) != 0) {
		goto out;
	}
	if ((err = apfs_dir_stats_move(v, 0, parent, S_TYPE(mode) == S_DIR || S_TYPE(mode) == S_REG, 0)) != 0) {
		goto out;
	}
	count_kind(v, mode, 1);
	*out = id;
out:
	ino_free(v, &p);
	ino_free(v, &i);
	return op_end(v, err);
}

int
apfs_fs_mkdir(struct apfs_wvol *v, uint64_t parent, const char *name, uint16_t mode, uint64_t *id)
{
	struct apfs_fs_attr a = { .mode = (uint16_t)(S_DIR | (mode & 07777)) };

	return apfs_fs_make(v, parent, name, strlen(name), 0, &a, NULL, 0, id);
}

int
apfs_fs_create(struct apfs_wvol *v, uint64_t parent, const char *name, uint16_t mode, uint64_t *id)
{
	struct apfs_fs_attr a = { .mode = (uint16_t)(S_REG | (mode & 07777)) };

	return apfs_fs_make(v, parent, name, strlen(name), 0, &a, NULL, 0, id);
}

int
apfs_fs_symlink(struct apfs_wvol *v, uint64_t parent, const char *name, const char *target, uint64_t *id)
{
	struct apfs_fs_attr a = { .mode = (uint16_t)(S_LNK | 0755) };

	return apfs_fs_make(v, parent, name, strlen(name), 0, &a, target, 0, id);
}

int
apfs_fs_link(struct apfs_wvol *v, uint64_t id, uint64_t parent, const char *name, size_t len)
{
	struct apfs_superblock *vsb = VSB(v);
	uint8_t key[DREC_KEY_MAX], okey[DREC_KEY_MAX];
	uint32_t klen = drec_key(v, parent, name, len, key), oklen;
	struct sib_first sf;
	struct drec d, od;
	struct ino i;
	int err;

	if (klen == 0) {
		return len > 255 ? ENAMETOOLONG : EINVAL;
	}
	op_begin(v);
	if ((err = ino_load(v, id, &i)) != 0) {
		return op_end(v, err);
	}
	if (S_TYPE(IV(&i)->mode) == S_DIR) {
		err = EPERM;
		goto out;
	}
	if (drec_get(v, key, klen, &d) == 0) {
		err = EEXIST;
		goto out;
	}
	if ((err = sib_first(v, id, &sf)) != 0) {
		goto out;
	}
	if (sf.count == 0) {
		/* the name it has becomes a sibling first: its record says so, and the records of siblings name it */
		uint64_t sid = vsb->apfs_next_obj_id++;

		if (!i.has_name || (oklen = drec_key(v, IV(&i)->parent_id, i.name, strlen(i.name), okey)) == 0) {
			err = fail(v, EIO, "a file with no name of its own to link from");
			goto out;
		}
		if ((err = drec_get(v, okey, oklen, &od)) != 0) {
			goto out;
		}
		od.sibling = sid;
		if ((err = drec_put(v, okey, oklen, &od)) != 0 || (err = sib_put(v, id, sid, IV(&i)->parent_id, i.name)) != 0) {
			goto out;
		}
	}
	memset(&d, 0, sizeof(d));
	d.id = id;
	d.date_added = v->now;
	d.flags = dtype_of(IV(&i)->mode);
	d.sibling = vsb->apfs_next_obj_id++;
	{
		char nm[256];

		memcpy(nm, name, len);
		nm[len] = 0;
		if ((err = drec_put(v, key, klen, &d)) != 0 || (err = sib_put(v, id, d.sibling, parent, nm)) != 0) {
			goto out;
		}
	}
	IV(&i)->nlink++;
	touch(v, &i, false);
	if ((err = ino_store(v, &i)) == 0 && (err = dir_count(v, parent, 1)) == 0) {
		err = apfs_dir_stats_move(v, 0, parent, 0, 0);
	}
out:
	ino_free(v, &i);
	return op_end(v, err);
}

static char *
orphan_name(uint64_t id, char *buf, size_t room)
{
	snprintf(buf, room, "0x%llx-dead", (unsigned long long)id);
	return buf;
}

/* The private directory, made if the volume has none yet */
static int
priv_dir(struct apfs_wvol *v)
{
	struct ino i;
	int err;

	if ((err = ino_load(v, APFS_PRIV_DIR_INO_NUM, &i)) == 0) {
		ino_free(v, &i);
		return 0;
	}
	if (err != ENOENT || (err = ino_new(v, APFS_PRIV_DIR_INO_NUM, &i)) != 0) {
		return err;
	}
	IV(&i)->parent_id = 1;          /* (APFS_ROOT_DIR_PARENT) */
	IV(&i)->private_id = APFS_PRIV_DIR_INO_NUM;
	IV(&i)->create_time = IV(&i)->mod_time = IV(&i)->change_time = IV(&i)->access_time = v->now;
	IV(&i)->internal_flags = APFS_INODE_NO_RSRC_FORK;
	IV(&i)->mode = S_DIR | 0755;
	IV(&i)->write_generation_counter = 1;
	strlcpy(i.name, "private-dir", sizeof(i.name));
	i.has_name = true;
	err = ino_store(v, &i);
	ino_free(v, &i);
	if (err == 0) {
		VSB(v)->apfs_num_directories++;
	}
	return err;
}

/* What a file is when its last name has gone: its data, its attributes, its inode */
static int
destroy(struct apfs_wvol *v, struct ino *i, bool counted)
{
	uint64_t ik = jkey(i->id, APFS_TYPE_INODE);
	int err = 0;

	if (S_TYPE(IV(i)->mode) == S_REG && i->has_ds) {
		struct stream s;

		if ((err = file_stream(v, i, &s)) == 0) {
			err = stream_shrink(v, &s, 0);
		}
	}
	if (err == 0) {
		err = xattrs_free(v, i->id);
	}
	if (err == 0) {
		err = apfs_bt_del(&v->fs, &ik, 8);
	}
	if (err == 0 && counted) {
		count_kind(v, IV(i)->mode, -1);
	}
	return err;
}

/* The name KEY (of NAME in PARENT, its record D) taken from inode I; what follows from that */
static int
unname(struct apfs_wvol *v, uint64_t parent, const char *name, const uint8_t *key, uint32_t klen, const struct drec *d,
    struct ino *i, bool keep, bool *orphaned)
{
	uint64_t old_primary = IV(i)->parent_id;
	bool regular = S_TYPE(IV(i)->mode) == S_REG && !(IV(i)->internal_flags & APFS_INODE_IS_APFS_PRIVATE);
	int err;

	*orphaned = false;
	if ((err = apfs_bt_del(&v->fs, key, klen)) != 0 || (err = dir_count(v, parent, -1)) != 0) {
		return err;
	}
	if (S_TYPE(IV(i)->mode) == S_DIR) {
		err = apfs_dir_stats_move(v, parent, 0, 1, 0);
		return err == 0 ? destroy(v, i, true) : err;
	}
	if (d->sibling != 0) {
		struct sib_first sf;

		if ((err = sib_del(v, i->id, d->sibling)) != 0 || (err = sib_first(v, i->id, &sf)) != 0) {
			return err;
		}
		sib_primary(i, &sf);
	}
	if (regular && IV(i)->nlink == 1) {
		err = apfs_dir_stats_move(v, old_primary, 0, 1, ino_data_bytes(i));
	} else if (regular && old_primary != IV(i)->parent_id) {
		err = apfs_dir_stats_move(v, old_primary, IV(i)->parent_id, 1, ino_data_bytes(i));
	} else {
		err = apfs_dir_stats_move(v, parent, 0, 0, 0);
	}
	if (err != 0) {
		return err;
	}
	if (IV(i)->nlink > 1) {
		IV(i)->nlink--;
		touch(v, i, false);
		return ino_store(v, i);
	}
	if (!keep) {
		return destroy(v, i, true);
	}
	/* open: an orphan, named in the private directory, its own parent and name kept */
	{
		char oname[32];
		uint8_t okey[DREC_KEY_MAX];
		uint32_t oklen;
		struct drec od = *d;

		(void)name;
		orphan_name(i->id, oname, sizeof(oname));
		if ((err = priv_dir(v)) != 0) {
			return err;
		}
		oklen = drec_key(v, APFS_PRIV_DIR_INO_NUM, oname, strlen(oname), okey);
		od.sibling = 0;
		if ((err = drec_put(v, okey, oklen, &od)) != 0 || (err = dir_count(v, APFS_PRIV_DIR_INO_NUM, 1)) != 0) {
			return err;
		}
		IV(i)->nlink = 0;       /* (an orphan has no link count, and is in no count of the volume's: apfsck) */
		count_kind(v, IV(i)->mode, -1);
		touch(v, i, false);
		*orphaned = true;
		return ino_store(v, i);
	}
}

int
apfs_fs_remove(struct apfs_wvol *v, uint64_t parent, const char *name, size_t len, bool keep, bool *orphaned)
{
	uint8_t key[DREC_KEY_MAX];
	uint32_t klen = drec_key(v, parent, name, len, key);
	struct drec d;
	struct ino i;
	char nm[256];
	int err;

	*orphaned = false;
	if (klen == 0) {
		return len > 255 ? ENAMETOOLONG : ENOENT;
	}
	op_begin(v);
	if ((err = drec_get(v, key, klen, &d)) != 0 || (err = ino_load(v, d.id, &i)) != 0) {
		return op_end(v, err);
	}
	if (S_TYPE(IV(&i)->mode) == S_DIR && IV(&i)->nchildren != 0) {
		err = ENOTEMPTY;
	} else {
		memcpy(nm, name, len);
		nm[len] = 0;
		err = unname(v, parent, nm, key, klen, &d, &i, keep, orphaned);
	}
	ino_free(v, &i);
	return op_end(v, err);
}

int
apfs_fs_unlink(struct apfs_wvol *v, uint64_t parent, const char *name)
{
	bool orphaned;

	return apfs_fs_remove(v, parent, name, strlen(name), false, &orphaned);
}

int
apfs_fs_purge(struct apfs_wvol *v, uint64_t id)
{
	char oname[32];
	uint8_t key[DREC_KEY_MAX];
	uint32_t klen;
	struct ino i;
	int err;

	orphan_name(id, oname, sizeof(oname));
	klen = drec_key(v, APFS_PRIV_DIR_INO_NUM, oname, strlen(oname), key);
	op_begin(v);
	if ((err = apfs_bt_del(&v->fs, key, klen)) == 0 && (err = dir_count(v, APFS_PRIV_DIR_INO_NUM, -1)) == 0 &&
	    (err = ino_load(v, id, &i)) == 0) {
		err = destroy(v, &i, false);   /* (an orphan is in no count of the volume's) */
		ino_free(v, &i);
	}
	return op_end(v, err);
}

struct orph_ctx {
	uint64_t ids[64];
	uint32_t n;
	bool     more;
};

static int
orph_cb(void *c, const char *name, size_t len, uint64_t id, uint8_t dtype, uint64_t next)
{
	struct orph_ctx *oc = c;

	(void)dtype;
	(void)next;
	if (len > 7 && memcmp(name, "0x", 2) == 0 && memcmp(name + len - 5, "-dead", 5) == 0) {
		if (oc->n == 64) {
			oc->more = true;
			return 1;
		}
		oc->ids[oc->n++] = id;
	}
	return 0;
}

int
apfs_fs_orphans(struct apfs_wvol *v, int (*cb)(void *ctx, uint64_t id), void *ctx)
{
	struct orph_ctx *oc = apfs_alloc(sizeof(*oc));
	int err = 0;

	if (oc == NULL) {
		return ENOMEM;
	}
	do {
		oc->n = 0;
		oc->more = false;
		err = apfs_fs_readdir(v, APFS_PRIV_DIR_INO_NUM, APFS_COOKIE_FIRST, orph_cb, oc);
		if (err == 1) {
			err = 0;
		}
		for (uint32_t k = 0; k < oc->n && err == 0; k++) {
			err = cb(ctx, oc->ids[k]);
		}
	} while (err == 0 && oc->more);
	apfs_free(oc, sizeof(*oc));
	return err == ENOENT ? 0 : err;
}

/* ---- renaming ---- */

/* Inode I's name NAME in PARENT moved to DNAME in DPARENT (its record D): the inode's or its sibling's record told */
static int
renamed(struct apfs_wvol *v, struct ino *i, const struct drec *d, uint64_t sparent, uint64_t dparent, const char *dname)
{
	uint64_t old_primary = IV(i)->parent_id;
	int err;

	if (d->sibling != 0) {
		struct sib_first sf;

		if ((err = sib_put(v, i->id, d->sibling, dparent, dname)) != 0 || (err = sib_first(v, i->id, &sf)) != 0) {
			return err;
		}
		sib_primary(i, &sf);
	} else {
		IV(i)->parent_id = dparent;
		strlcpy(i->name, dname, sizeof(i->name));
		i->has_name = true;
	}
	touch(v, i, false);
	if ((err = ino_store(v, i)) != 0) {
		return err;
	}
	if (S_TYPE(IV(i)->mode) == S_DIR) {
		return apfs_dir_stats_move_directory(v, sparent, dparent, i->id);
	}
	if (S_TYPE(IV(i)->mode) == S_REG && old_primary != IV(i)->parent_id &&
	    !(IV(i)->internal_flags & APFS_INODE_IS_APFS_PRIVATE)) {
		return apfs_dir_stats_move(v, old_primary, IV(i)->parent_id, 1, ino_data_bytes(i));
	}
	return apfs_dir_stats_move(v, sparent, dparent, 0, 0);
}

int
apfs_fs_rename(struct apfs_wvol *v, uint64_t sparent, const char *sname, size_t slen, uint64_t dparent,
    const char *dname, size_t dlen, uint32_t flags, bool keep_target, uint64_t *orphaned)
{
	uint8_t skey[DREC_KEY_MAX], dkey[DREC_KEY_MAX];
	uint32_t sl = drec_key(v, sparent, sname, slen, skey), dl = drec_key(v, dparent, dname, dlen, dkey);
	char sn[256], dn[256];
	struct drec sd, dd;
	struct ino si, di;
	bool have_target;
	int err;

	*orphaned = 0;
	if (sl == 0 || dl == 0) {
		return slen > 255 || dlen > 255 ? ENAMETOOLONG : EINVAL;
	}
	memcpy(sn, sname, slen);
	sn[slen] = 0;
	memcpy(dn, dname, dlen);
	dn[dlen] = 0;
	op_begin(v);
	memset(&si, 0, sizeof(si));
	memset(&di, 0, sizeof(di));
	if ((err = drec_get(v, skey, sl, &sd)) != 0) {
		return op_end(v, err);
	}
	have_target = drec_get(v, dkey, dl, &dd) == 0;
	if (sparent == dparent && sl == dl && memcmp(skey, dkey, sl) == 0) {
		return op_end(v, 0);
	}
	if ((err = ino_load(v, sd.id, &si)) != 0) {
		goto out;
	}
	if (flags & APFS_RENAME_SWAP) {
		if (!have_target) {
			err = ENOENT;
			goto out;
		}
		if (sd.id == dd.id) {
			goto out;               /* (two names of one file: exchanged, they name what they named) */
		}
		if ((err = ino_load(v, dd.id, &di)) != 0) {
			goto out;
		}
		/* each record names the other's file; each file is told where it is now */
		{
			struct drec a = sd, b = dd;

			a.date_added = b.date_added = v->now;
			if ((err = drec_put(v, dkey, dl, &a)) != 0 || (err = drec_put(v, skey, sl, &b)) != 0) {
				goto out;
			}
			if ((err = renamed(v, &si, &sd, sparent, dparent, dn)) != 0 || (err = renamed(v, &di, &dd, dparent, sparent, sn)) != 0) {
				goto out;
			}
		}
		if (sparent != dparent && S_TYPE(IV(&si)->mode) != S_TYPE(IV(&di)->mode)) {
			/* (a directory's count of children is of names, which do not change in number) */
		}
		if ((err = dir_count(v, sparent, 0)) == 0) {
			err = dir_count(v, dparent, 0);
		}
		goto out;
	}
	if (have_target) {
		bool orph = false;

		if (dd.id == sd.id) {
			goto out;               /* (two names of one file: nothing to do) */
		}
		if ((err = ino_load(v, dd.id, &di)) != 0) {
			goto out;
		}
		if ((S_TYPE(IV(&si)->mode) == S_DIR) != (S_TYPE(IV(&di)->mode) == S_DIR)) {
			err = S_TYPE(IV(&si)->mode) == S_DIR ? ENOTDIR : EISDIR;
			goto out;
		}
		if (S_TYPE(IV(&di)->mode) == S_DIR && IV(&di)->nchildren != 0) {
			err = ENOTEMPTY;
			goto out;
		}
		/* a safe save: the new copy takes the document ID of the tracked file it replaces (HFS's and APFS's way) */
		if (di.docid != 0 && si.docid == 0 && (IV(&di)->bsd_flags & 0x40 /* UF_TRACKED */)) {
			si.docid = di.docid;
			IV(&si)->bsd_flags |= 0x40;
		}
		if ((err = unname(v, dparent, dn, dkey, dl, &dd, &di, keep_target, &orph)) != 0) {
			goto out;
		}
		if (orph) {
			*orphaned = dd.id;
		}
		if (sparent == dparent || S_TYPE(IV(&si)->mode) != S_DIR) {
			/* (the parent was counted down with the target; it is counted up again below) */
		}
	}
	if ((err = apfs_bt_del(&v->fs, skey, sl)) != 0) {
		goto out;
	}
	sd.date_added = v->now;
	if ((err = drec_put(v, dkey, dl, &sd)) != 0 || (err = renamed(v, &si, &sd, sparent, dparent, dn)) != 0) {
		goto out;
	}
	if (sparent != dparent) {
		if ((err = dir_count(v, sparent, -1)) == 0) {
			err = dir_count(v, dparent, 1);
		}
	} else {
		err = dir_count(v, sparent, 0);
	}
out:
	ino_free(v, &si);
	ino_free(v, &di);
	return op_end(v, err);
}
