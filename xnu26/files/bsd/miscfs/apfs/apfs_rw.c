/*
 * apfs, read-write: a volume written in place of the memory filesystem that held the data volume of iOS.
 *
 * The format is apfs_fsw.c's (a volume's files) over apfs_bt.c (its trees) over apfs_w.c (the container's
 * transaction); this file is the vnode layer over them, its shape the memory filesystem's (bsd/miscfs/ramfs), whose
 * operations iOS has been living on: names, links, renames and swaps, clones, extended attributes, document IDs and
 * write generations, protection classes, sockets, mappings.
 *
 * Metadata. One transaction at a time, in memory (apfs_w): every operation changes the trees there, under the
 * mount's one lock (rm_lock), and reads go through the same trees, so what has been done is what is seen. A commit
 * writes the transaction and makes it live with one block (the container superblock); a crash, a panic or the
 * power going takes the volume back to the last commit, whole. Commits come from a thread of the mount's once
 * the transaction has had changes for APFS_RW_COMMIT_AGE_MS, from fsync(2), F_FULLFSYNC and F_BARRIERFSYNC
 * (sqlite's and cfprefsd's way of saying "keep this", after every change they make), from sync(2), from the end of
 * a run (loader_return, apfs_rw_sync_all) and at unmount; and sooner when the transaction grows past what the free
 * queues or memory should hold. The flash's write cache is flushed before the superblock is written and after.
 *
 * The age is apfs.kext's (iOS 27.2, apfs_transaction_flusher): for a container on media that can go at any moment
 * (its IOMedia Removable or Ejectable) it wakes every second and flushes a transaction open longer than one; on an
 * iPhone's own flash it waits up to ten seconds for a reason. A run here can end as suddenly as a card pulled out
 * (a panic, the watchdog): the first rule, so that what was done a second ago is on the flash.
 *
 * File contents. Through the page cache: read(2) and write(2) are cluster_read and cluster_write, page-ins and
 * page-outs cluster_pagein and cluster_pageout, and all of them ask VNOP_BLOCKMAP where a file's bytes are. Blocks
 * are allocated there, for a write, as they are first written (a file grown by ftruncate is a hole until then);
 * VNOP_STRATEGY sends the I/O to the device. Data is written where it lies (it is not copied on write); the extents
 * that say where it lies are metadata, and committed as such.
 *
 * Names gone while open. A file whose last name goes while it has a vnode is an orphan (apfs_fsw.h): its data stays
 * until the vnode goes (vnop_inactive with nothing open, or vnop_reclaim), and then it is purged. A crash leaves the
 * orphans in the private directory; the next mount purges them.
 *
 * What goes wrong in the middle of an operation -- the device failing, memory or space running out where the
 * operation could not have known -- may leave the transaction half changed. Nothing of such a transaction is ever
 * committed: the mount says so in the log and refuses every change from then on (rm_broken); the volume stays as
 * the last commit had it. Errors an operation finds before it changes anything (no such name, not empty, exists)
 * are only returned.
 *
 * Locking: rm_lock is never held while user memory is touched (a fault there can come back to this filesystem as a
 * page-in) -- data moves through bounce buffers -- nor across a call into the page cache or the vnode layer that can
 * call back into it. The page-out path (VNOP_PAGEOUT, VNOP_BLOCKMAP under it) takes it; the pageout daemon only
 * tries, and leaves the pages dirty for another round when it is held, as ramfs does.
 */

#include <IOKit/IOBSD.h>
#include <kern/assert.h>
#include <kern/kalloc.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <libkern/OSAtomic.h>
#include <os/atomic_private.h>
#include <mach/vm_param.h>
#include <sys/attr.h>
#include <sys/attr_private.h>
#include <sys/buf.h>
#include <sys/content_protection.h>
#include <sys/dirent.h>
#include <sys/disk.h>
#include <sys/errno.h>
#include <sys/fcntl.h>
#include <sys/file.h>
#include <sys/fsctl.h>
#include <sys/kauth.h>
#include <sys/mount_internal.h>
#include <sys/namei.h>
#include <sys/proc.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/systm.h>
#include <sys/time.h>
#include <sys/ubc.h>
#include <sys/uio.h>
#include <sys/unistd.h>
#include <sys/vnode_internal.h>
#include <sys/xattr.h>
#if CONFIG_MACF
#include <security/mac_framework.h>
#endif
#include <vfs/vfs_support.h>
#include <miscfs/apfs/apfs_fsw.h>
#include <miscfs/apfs/apfs_rw.h>

#define APFS_RW_HASH            4096u           /* chains of the node table, a power of two */
#define APFS_RW_COMMIT_AGE_MS   1000            /* a transaction with changes is committed once this old */
#define APFS_RW_IDLE_SECS       10              /* the committer's sleep with nothing to commit */
#define APFS_RW_KEEP_BLOCKS     16384           /* metadata blocks kept in memory between transactions (64 MB) */
#define APFS_RW_DIRTY_MAX       4096            /* blocks a transaction may have changed before it is committed */
#define APFS_RW_RESERVE         512             /* blocks an operation must find free (its metadata's worst case) */
#define APFS_RW_MAX_XATTR       (16u << 20)
#define APFS_RW_IO_MAX          (1u << 20)      /* one device request */

static LCK_GRP_DECLARE(apfs_rw_grp, "apfs-rw");

extern void hakios_tl(const char *, ...) __printflike(1, 2);

struct apfs_rwnode;

struct apfs_rwmount {
	mount_t              rm_mp;
	vnode_t              rm_devvp;
	uint32_t             rm_devblock;       /* the device's block size: what buffers are counted in */
	/*
	 * The lock: shared by what only reads the trees (a name looked up, an inode's attributes, a directory listed,
	 * where a file's blocks are), exclusive for what changes them. A commit takes it exclusive to close the
	 * transaction and again to say its writes are out, not while they go out.
	 */
	lck_rw_t             rm_lock;
	lck_mtx_t            rm_nlock;          /* the node table (rm_hash), and a node's n_vp, n_vid, n_state */
	lck_mtx_t            rm_cmtx;           /* one commit at a time, its writes included */
	lck_mtx_t            rm_clock;          /* the writer's table of blocks (apfs_w's cache_lock) */
	lck_mtx_t            rm_wake;           /* the committer's sleep */
	lck_spin_t           rm_map_spin;       /* the nodes' n_map */
	struct apfs_dev      rm_dev;
	struct apfs_w        rm_w;
	struct apfs_wvol     rm_v;
	int                  rm_volume;
	bool                 rm_dirty;          /* the transaction has changes */
	uint64_t             rm_dirty_at;       /* since (mach_absolute_time): the first of them */
	bool                 rm_commit_now;     /* it has grown too big to wait for its age */
	bool                 rm_broken;         /* half of an operation is in it: never committed */
	const char          *rm_broken_why;
	bool                 rm_stopping;
	bool                 rm_committer_on;
	struct apfs_rwnode **rm_hash;
	uint32_t             rm_mount_time, rm_last_mtime;
	uint64_t             rm_commits, rm_commit_us, rm_commit_us_max, rm_ops, rm_fsyncs, rm_purged;
	/* where the time goes (microseconds, counts): kern.apfs_rw */
	uint64_t             rm_dev_written, rm_file_bytes;
	uint64_t             rm_t_dread, rm_n_dread, rm_t_dwrite, rm_n_dwrite, rm_t_flush, rm_n_flush;
	uint64_t             rm_t_make, rm_n_make, rm_t_vcreate, rm_n_vcreate, rm_t_remove, rm_n_remove;
	uint64_t             rm_t_map, rm_n_map, rm_t_wmeta, rm_n_wmeta, rm_t_cwrite, rm_t_push, rm_n_push, rm_t_purge;
	uint64_t             rm_t_lock, rm_n_lock, rm_t_strategy, rm_n_strategy, rm_t_slock, rm_n_slock;
	/* how long the lock is held, by where it was taken (under the lock) */
#define HOLD_SITES 24
	struct {
		const char *name;
		uint64_t    n, us, max;
	}                    rm_hold[HOLD_SITES];
	const char          *rm_hold_site;
	uint64_t             rm_hold_t0;
	struct apfs_rwmount *rm_next;
};

struct apfs_rwnode {
	struct apfs_rwnode  *n_next;            /* the hash chain */
	struct apfs_rwmount *n_mount;
	uint64_t             n_id;
	enum vtype           n_type;
	vnode_t              n_vp;
	uint32_t             n_vid;
	uint64_t             n_write_bytes, n_file_bytes;
	uint32_t             n_writer_state;
	uint32_t             n_data_state; /* atomic local I/O count and FPFS state */
	uint64_t             n_dir_dataless_epoch; /* SET/UNSET sequence under the mount lock */
	bool                 n_resolving;  /* regular-file resolver state under rm_nlock */
	uint32_t             n_resolver_waiters;
	int                  n_resolver_error;
	uint64_t             n_resolver_op;
	off_t                n_resolver_offset, n_resolver_length;
	char                 n_first_writer[32];
	uint32_t             n_state;
	bool                 n_orphan;          /* its last name gone while it had this vnode: purged when that goes */
	bool                 n_gone;            /* no inode any more */
	/*
	 * Where its blocks are, the last few runs VNOP_BLOCKMAP found (pblk 0: a hole), under rm_map_spin: the page
	 * cache's I/O finds them without the mount's lock. Dropped whenever the extents change other than by a
	 * blockmap's own allocation (truncation, purging).
	 */
#define N_MAPS 8
	struct {
		uint64_t lblk, pblk, len;
	}                    n_map[N_MAPS];
	uint32_t             n_nmap, n_map_next;
};
#define N_CREATING      0x1
#define N_WANTED        0x2
#define RW_DATA_TRANSITION (1u << 31)
#define RW_DATALESS        (1u << 30)
#define RW_DATA_MAP_SEEN    (1u << 29)
#define RW_DATA_IO_MASK    (RW_DATA_MAP_SEEN - 1)

_Static_assert(APFS_BSD_DATALESS == SF_DATALESS && APFS_BSD_COMPRESSED == UF_COMPRESSED, "BSD inode flags");

#define RM(mp)  ((struct apfs_rwmount *)vfs_fsprivate(mp))
#define NODE(vp) ((struct apfs_rwnode *)vnode_fsnode(vp))
#define VSBW(rm) ((struct apfs_superblock *)(void *)(rm)->rm_v.vsb)

int(**apfs_rw_vnodeop_p)(void *);

static LCK_MTX_DECLARE(apfs_rw_list_lock, &apfs_rw_grp);
static struct apfs_rwmount *apfs_rw_mounts;

extern bool hakios_vm_privileged(void);

static uint64_t
rw_us(uint64_t t0)
{
	uint64_t ns;

	absolutetime_to_nanoseconds(mach_absolute_time() - t0, &ns);
	return ns / 1000;
}

/* ---- the device ---- */

static int
rw_dev_io(struct apfs_rwmount *rm, bool write, uint64_t off, void *buf, size_t len)
{
	uint8_t *p = buf;

	if (off % rm->rm_devblock != 0 || len % rm->rm_devblock != 0) {
		return EINVAL;
	}
#if defined(ACE6_FULL_PERFORMANCE)
	int error = vnode_get(rm->rm_devvp);
	if (error != 0) return error;
#endif /* Ace 6 build profile */
	while (len > 0) {
		size_t n = len < APFS_RW_IO_MAX ? len : APFS_RW_IO_MAX;
		buf_t bp = buf_alloc(rm->rm_devvp);
#if defined(ACE6_FULL_PERFORMANCE)
#else /* Ace 6 build profile */
		int error;
#endif /* Ace 6 build profile */

		if (bp == NULL) {
#if defined(ACE6_FULL_PERFORMANCE)
			error = ENOMEM;
			break;
#else /* Ace 6 build profile */
			return ENOMEM;
#endif /* Ace 6 build profile */
		}
		buf_reset(bp, write ? B_WRITE : B_READ);
		buf_setblkno(bp, (daddr64_t)(off / rm->rm_devblock));
		buf_setlblkno(bp, (daddr64_t)(off / rm->rm_devblock));
		buf_setcount(bp, (uint32_t)n);
		buf_setdataptr(bp, (uintptr_t)p);
		if (write) {
			vnode_startwrite(rm->rm_devvp);     /* (what buf_biodone's vnode_writedone takes off) */
		}
		error = VNOP_STRATEGY(bp);
		if (error == 0) {
			error = (int)buf_biowait(bp);
		}
		if (error == 0 && (buf_resid(bp) != 0 || buf_count(bp) != n)) {
			error = EIO;
		}
		buf_free(bp);
		if (error) {
			printf("apfs-rw: the device %s %llu bytes at %llu: %d\n", write ? "wrote" : "read", (unsigned long long)n,
			    (unsigned long long)off, error);
#if defined(ACE6_FULL_PERFORMANCE)
			break;
#else /* Ace 6 build profile */
			return error;
#endif /* Ace 6 build profile */
		}
		p += n;
		off += n;
		len -= n;
	}
#if defined(ACE6_FULL_PERFORMANCE)
	vnode_put(rm->rm_devvp);
	return error;
#else /* Ace 6 build profile */
	return 0;
#endif /* Ace 6 build profile */
}

static int
rw_dev_read(void *ctx, uint64_t off, void *buf, size_t len)
{
	struct apfs_rwmount *rm = ctx;
	uint64_t t0 = mach_absolute_time();
	int error = rw_dev_io(ctx, false, off, buf, len);

	rm->rm_t_dread += rw_us(t0);
	rm->rm_n_dread++;
	return error;
}

static int
rw_dev_write(void *ctx, uint64_t off, const void *buf, size_t len)
{
	struct apfs_rwmount *rm = ctx;
	uint64_t t0 = mach_absolute_time();
	int error = rw_dev_io(ctx, true, off, __DECONST(void *, buf), len);

	if (!error) {
		os_atomic_add(&rm->rm_dev_written, len, relaxed);
	}
	rm->rm_t_dwrite += rw_us(t0);
	rm->rm_n_dwrite++;
	return error;
}

static int
rw_dev_flush(void *ctx)
{
	struct apfs_rwmount *rm = ctx;
	uint64_t t0 = mach_absolute_time();
#if defined(ACE6_FULL_PERFORMANCE)
	int error = vnode_get(rm->rm_devvp);
	if (error != 0) return error;
	error = VNOP_IOCTL(rm->rm_devvp, DKIOCSYNCHRONIZE, NULL, FWRITE, vfs_context_kernel());
	vnode_put(rm->rm_devvp);
#else /* Ace 6 build profile */
	int error = VNOP_IOCTL(rm->rm_devvp, DKIOCSYNCHRONIZE, NULL, FWRITE, vfs_context_kernel());
#endif /* Ace 6 build profile */

	rm->rm_t_flush += rw_us(t0);
	rm->rm_n_flush++;
	if (!(rm->rm_n_flush % 512)) {
		hakios_tl("ace6-ufs: APFS flushes=%llu direct_bytes=%llu fsyncs=%llu\n",
		    (unsigned long long)rm->rm_n_flush, (unsigned long long)os_atomic_load(&rm->rm_dev_written, relaxed),
		    (unsigned long long)rm->rm_fsyncs);
	}
	return error;
}

/* ---- the lock, and the transaction ---- */

/* The lock taken: where, and since when (for kern.apfs_rw's table of holders) */
static void
rw_hold_begin(struct apfs_rwmount *rm, const char *site)
{
	rm->rm_hold_site = site;
	rm->rm_hold_t0 = mach_absolute_time();
}

/* ...and about to be let go of: the time it was held, to its taker's line */
static void
rw_hold_end(struct apfs_rwmount *rm)
{
	uint64_t us = rw_us(rm->rm_hold_t0);
	int i;

	for (i = 0; i < HOLD_SITES && rm->rm_hold[i].name != NULL && rm->rm_hold[i].name != rm->rm_hold_site; i++) {
	}
	if (i < HOLD_SITES) {
		rm->rm_hold[i].name = rm->rm_hold_site;
		rm->rm_hold[i].n++;
		rm->rm_hold[i].us += us;
		if (us > rm->rm_hold[i].max) {
			rm->rm_hold[i].max = us;
		}
	}
}

static void
rw_lock_at(struct apfs_rwmount *rm, const char *site)
{
	uint64_t t0 = mach_absolute_time();

	lck_rw_lock_exclusive(&rm->rm_lock);
	rm->rm_t_lock += rw_us(t0);
	rm->rm_n_lock++;
	rw_hold_begin(rm, site);
}
#define rw_lock(rm) rw_lock_at((rm), __func__)

static void
rw_unlock(struct apfs_rwmount *rm)
{
	rw_hold_end(rm);
	lck_rw_unlock_exclusive(&rm->rm_lock);
}

/* (what only reads; several at once; none while the trees change) */
static void
rw_lock_shared(struct apfs_rwmount *rm)
{
	uint64_t t0 = mach_absolute_time();

	lck_rw_lock_shared(&rm->rm_lock);
	os_atomic_add(&rm->rm_t_slock, rw_us(t0), relaxed);
	os_atomic_inc(&rm->rm_n_slock, relaxed);
}

static void
rw_unlock_shared(struct apfs_rwmount *rm)
{
	lck_rw_unlock_shared(&rm->rm_lock);
}

static void
rw_cache_lock(void *ctx)
{
	lck_mtx_lock((lck_mtx_t *)ctx);
}

static void
rw_cache_unlock(void *ctx)
{
	lck_mtx_unlock((lck_mtx_t *)ctx);
}

static uint64_t
rw_now_ns(void)
{
	struct timespec now;

	nanotime(&now);
	return (uint64_t)now.tv_sec * NSEC_PER_SEC + (uint64_t)now.tv_nsec;
}

/* An operation begins: the clock for the times it writes (the lock is held) */
static void
rw_begin(struct apfs_rwmount *rm)
{
	struct timespec now;

	nanotime(&now);
	rm->rm_v.now = (uint64_t)now.tv_sec * 1000000000ull + (uint64_t)now.tv_nsec;
	rm->rm_last_mtime = (uint32_t)now.tv_sec;
}

/* Whether an error says the operation stopped before it changed anything */
static bool
rw_clean_error(int error)
{
	switch (error) {
	case 0:
	case ENOENT:
	case EEXIST:
	case ENOTEMPTY:
	case ENOTDIR:
	case EISDIR:
	case ENAMETOOLONG:
	case EINVAL:
	case ENOATTR:
	case EPERM:
	case ERANGE:
	case EROFS:
		return true;
	default:
		return false;
	}
}

/* A changing operation's end (the lock held): the transaction has changes, or is broken */
/* The transaction has changes (the lock held): the committer told when it is the first, to count the age from it */
static void
rw_mark_dirty(struct apfs_rwmount *rm)
{
	if (!rm->rm_dirty) {
		lck_mtx_lock(&rm->rm_wake);
		rm->rm_dirty_at = mach_absolute_time();
		rm->rm_dirty = true;
		wakeup(&rm->rm_dirty);
		lck_mtx_unlock(&rm->rm_wake);
	}
}

static int
rw_changed(struct apfs_rwmount *rm, int error, const char *what)
{
	if (error == 0) {
		rw_mark_dirty(rm);
		rm->rm_ops++;
	} else if (!rw_clean_error(error) && !rm->rm_broken) {
		rm->rm_broken = true;
		rm->rm_broken_why = what;
		printf("apfs-rw: %s failed half-way (%d, %s): nothing more is written to this volume; it stays as the last "
		    "commit left it\n", what, error, rm->rm_w.why != NULL ? rm->rm_w.why : "");
	}
	if (error == 0 && (rm->rm_w.ndirty > APFS_RW_DIRTY_MAX || apfs_w_queues_full(&rm->rm_w))) {
		rm->rm_commit_now = true;
		wakeup(&rm->rm_dirty);          /* (the committer: now, whatever the age) */
	}
	return error;
}

/*
 * Hold a data operation across UBC without taking the mount lock. The SET
 * and UNSET paths can start a transition only when the count is zero.
 */
static int
rw_data_hold(struct apfs_rwnode *node, uint32_t *state)
{
	uint32_t old = os_atomic_load(&node->n_data_state, acquire);

	for (;;) {
		if ((old & RW_DATA_TRANSITION) || (old & RW_DATA_IO_MASK) == RW_DATA_IO_MASK) {
			return EBUSY;
		}
		if (os_atomic_cmpxchgv(&node->n_data_state, old, old + 1, &old, acquire)) {
			*state = old;
			return 0;
		}
	}
}

static int
rw_data_transition_start(struct apfs_rwnode *node, uint32_t *state)
{
	uint32_t old = os_atomic_load(&node->n_data_state, acquire);

	if ((old & (RW_DATA_TRANSITION | RW_DATA_IO_MASK)) != 0 ||
	    !os_atomic_cmpxchg(&node->n_data_state, old, old | RW_DATA_TRANSITION, acq_rel)) {
		return EBUSY;
	}
	*state = old;
	return 0;
}

static void
rw_data_drop(struct apfs_rwnode *node)
{
	os_atomic_dec(&node->n_data_state, release);
}

/*
 * Share the result only with callers requesting the same operation and range.
 * Other waiters recheck their own range before sending another upcall.
 */
static int
rw_resolve_data(vnode_t vp, uint64_t op, off_t offset, off_t length, bool *recheck)
{
	struct apfs_rwnode *node = NODE(vp);
	struct apfs_rwmount *rm = node->n_mount;
	int error = 0;

	*recheck = false;
	lck_mtx_lock(&rm->rm_nlock);
	while (!node->n_resolving && node->n_resolver_waiters != 0 && error == 0) {
		error = msleep(&node->n_resolver_waiters, &rm->rm_nlock, PINOD | PCATCH, "apfs-rw-resolved", NULL);
	}
	if (error) {
		lck_mtx_unlock(&rm->rm_nlock);
		return error;
	}
	if (node->n_resolving) {
		bool same = node->n_resolver_op == op &&
		    node->n_resolver_offset == offset && node->n_resolver_length == length;

		node->n_resolver_waiters++;
		while (node->n_resolving && error == 0) {
			error = msleep(&node->n_resolving, &rm->rm_nlock, PINOD | PCATCH, "apfs-rw-dataless", NULL);
		}
		if (--node->n_resolver_waiters == 0) {
			wakeup(&node->n_resolver_waiters);
		}
		if (error == 0) {
			*recheck = !same;
			error = same ? node->n_resolver_error : 0;
		}
	} else if (os_atomic_load(&node->n_data_state, acquire) & RW_DATALESS) {
		node->n_resolver_op = op;
		node->n_resolver_offset = offset;
		node->n_resolver_length = length;
		node->n_resolving = true;
		lck_mtx_unlock(&rm->rm_nlock);
		error = vfs_materialize_file(vp, op, offset, length);
		lck_mtx_lock(&rm->rm_nlock);
		node->n_resolver_error = error;
		node->n_resolving = false;
		wakeup(&node->n_resolving);
	}
	lck_mtx_unlock(&rm->rm_nlock);
	return error;
}

static int
rw_data_enter(vnode_t vp, uint64_t op, vfs_context_t ctx)
{
	struct apfs_rwnode *node = NODE(vp);
	struct apfs_rwmount *rm = node->n_mount;
	uint32_t state;
	bool recheck;
	int error;

again:
	error = rw_data_hold(node, &state);
	if (error || !(state & RW_DATALESS)) {
		return error;
	}
	/* XNU allows the resolver to fill/truncate its local data stream without recursion. */
	error = vfs_context_dataless_materialization_is_prevented(ctx);
	if (error == EJUSTRETURN && op == NAMESPACE_HANDLER_TRUNCATE_OP) {
		return 0;
	}
	if (error == EJUSTRETURN && op == NAMESPACE_HANDLER_WRITE_OP) {
		bool partial;

		rw_lock_shared(rm);
		error = apfs_fs_dataless_partial(&rm->rm_v, node->n_id, &partial);
		rw_unlock_shared(rm);
		if (error == 0 && !partial) {
			return 0;
		}
		rw_data_drop(node);
		return error ? error : EBUSY;
	}
	rw_data_drop(node);
	if (error != 0) {
		return error == EJUSTRETURN ? EBADF : error;
	}

	error = rw_resolve_data(vp, op, -1, -1, &recheck);
	if (error != 0) {
		return error;
	}
	if (recheck) {
		goto again;
	}
	if ((error = rw_data_hold(node, &state)) != 0) {
		return error;
	}
	rw_lock_shared(rm);
	error = (node->n_gone || node->n_orphan) ? ESTALE : (state & RW_DATALESS) ? ENODATA : 0;
	rw_unlock_shared(rm);
	if (error != 0) {
		rw_data_drop(node);
	}
	return error;
}

static int rw_commit(struct apfs_rwmount *rm, bool push);
static int rw_push_cb(vnode_t vp, void *arg);

/*
 * May an operation change the volume now, with BLOCKS of data besides? Called with the lock held exclusive, returns
 * with it so; when the transaction must be committed first (to give back what it freed, or because it has grown),
 * the lock is let go of meanwhile.
 */
static int
rw_may_change(struct apfs_rwmount *rm, uint64_t blocks)
{
	if (rm->rm_broken) {
		return EROFS;
	}
	if (apfs_w_space(&rm->rm_w) < APFS_RW_RESERVE + blocks || apfs_w_queues_full(&rm->rm_w) ||
	    rm->rm_w.ndirty > 2 * APFS_RW_DIRTY_MAX) {
		const char *site = rm->rm_hold_site;
		int error;

		rw_unlock(rm);
		error = rw_commit(rm, false);
		rw_lock_at(rm, site);
		if (error != 0) {
			return error;
		}
		if (rm->rm_broken) {
			return EROFS;
		}
		if (apfs_w_space(&rm->rm_w) < APFS_RW_RESERVE + blocks) {
			return ENOSPC;
		}
	}
	return 0;
}

/*
 * The transaction committed and made live, no lock held. In two steps: under the lock (exclusive) the transaction is
 * closed and its writes gathered (apfs_w deferred), and the next one begins; then, the lock let go of, the writes go
 * out -- the flash's cache flushed, the superblock, flushed again -- so that what iOS does meanwhile waits for none of
 * it; and the lock taken again to say they are out. One commit at a time, its writes included (rm_cmtx); the blocks a
 * transaction freed are used again only after its writes are out (apfs_w's DURABLE). PUSH: every file's dirty pages
 * to the device first, for the extents committed to say what is there.
 */
static int
rw_commit(struct apfs_rwmount *rm, bool push)
{
	struct apfs_wiolist *l;
	uint64_t t0, ns;
	int error;

	if (push) {
		(void)vnode_iterate(rm->rm_mp, 0, rw_push_cb, NULL);
	}
	lck_mtx_lock(&rm->rm_cmtx);
	rw_lock(rm);
	if (rm->rm_broken || !rm->rm_dirty) {
		error = rm->rm_broken ? EIO : 0;
		rw_unlock(rm);
		lck_mtx_unlock(&rm->rm_cmtx);
		return error;
	}
	t0 = mach_absolute_time();
	rw_begin(rm);
	error = apfs_wvol_flush(&rm->rm_v);
	if (error == 0) {
		error = apfs_w_commit(&rm->rm_w);
	}
	if (error == 0) {
		rm->rm_dirty = false;
		apfs_wvol_close(&rm->rm_v);
		if ((error = apfs_wvol_open(&rm->rm_w, (uint32_t)rm->rm_volume, &rm->rm_v)) != 0) {
			printf("apfs-rw: the volume does not open after a commit (%d)\n", error);
		}
	} else {
		printf("apfs-rw: the commit failed (%d, %s): nothing more is written to this volume\n", error,
		    rm->rm_w.why != NULL ? rm->rm_w.why : "");
	}
	if (error != 0) {
		rm->rm_broken = true;
		rm->rm_broken_why = "a commit";
		rw_unlock(rm);
		lck_mtx_unlock(&rm->rm_cmtx);
		return error;
	}
	l = apfs_w_take_io(&rm->rm_w);
	rw_unlock(rm);
	/* the writes, without the lock */
	error = l != NULL ? apfs_w_io_write(&rm->rm_dev, rm->rm_w.bs, l) : 0;
	rw_lock_at(rm, "rw_commit (after the writes)");
	int completion_error = apfs_w_io_done(&rm->rm_w, l, error);
	if (error != 0) {
		rm->rm_broken = true;
		rm->rm_broken_why = "a commit's writes";
		printf("apfs-rw: a commit's writes failed (%d): nothing more is written to this volume; it stays as the last "
		    "commit whose writes went out\n", error);
	} else if (completion_error != 0) {
		error = completion_error;
		rm->rm_broken = true;
		rm->rm_broken_why = "reclaiming committed blocks";
		printf("apfs-rw: reclaim after commit failed (%d), further writes stopped\n", error);
	} else {
		apfs_w_trim(&rm->rm_w, APFS_RW_KEEP_BLOCKS);
		absolutetime_to_nanoseconds(mach_absolute_time() - t0, &ns);
		rm->rm_commits++;
		rm->rm_commit_us += ns / 1000;
		if (ns / 1000 > rm->rm_commit_us_max) {
			rm->rm_commit_us_max = ns / 1000;
		}
	}
	rw_unlock(rm);
	lck_mtx_unlock(&rm->rm_cmtx);
	return error;
}

/* Every file's dirty pages to the device: what the extents committed next say is there, is (no lock held) */
static int
rw_push_cb(vnode_t vp, void *arg)
{
	if (vnode_isreg(vp) && ubc_getsize(vp) != 0) {
		int error = ubc_msync(vp, 0, ubc_getsize(vp), NULL, UBC_PUSHDIRTY | UBC_SYNC);
		int *first_error = arg;
		if (error && first_error && !*first_error) {
			*first_error = error;
		}
	}
	return VNODE_RETURNED;
}

static void
rw_committer(void *arg, __unused wait_result_t wr)
{
	struct apfs_rwmount *rm = arg;

	lck_mtx_lock(&rm->rm_wake);
	while (!rm->rm_stopping) {
		struct timespec ts = { APFS_RW_IDLE_SECS, 0 };

		if (rm->rm_dirty && !rm->rm_broken) {
			uint64_t age_ns, left_ns;

			absolutetime_to_nanoseconds(mach_absolute_time() - rm->rm_dirty_at, &age_ns);
			if (rm->rm_commit_now || age_ns >= APFS_RW_COMMIT_AGE_MS * NSEC_PER_MSEC) {
				rm->rm_commit_now = false;
				lck_mtx_unlock(&rm->rm_wake);
				(void)rw_commit(rm, true);
				lck_mtx_lock(&rm->rm_wake);
				continue;
			}
			left_ns = APFS_RW_COMMIT_AGE_MS * NSEC_PER_MSEC - age_ns;
			ts.tv_sec = (long)(left_ns / NSEC_PER_SEC);
			ts.tv_nsec = (long)(left_ns % NSEC_PER_SEC);     /* (never 0 and 0: that would be no time limit) */
		}
		(void)msleep(&rm->rm_dirty, &rm->rm_wake, PRIBIO, "apfs-rw-commit", &ts);
	}
	rm->rm_committer_on = false;
	wakeup(&rm->rm_committer_on);
	lck_mtx_unlock(&rm->rm_wake);
}

/* ---- nodes ---- */

static struct apfs_rwnode *
node_find(struct apfs_rwmount *rm, uint64_t id)
{
	struct apfs_rwnode *n = rm->rm_hash[id & (APFS_RW_HASH - 1)];

	while (n != NULL && n->n_id != id) {
		n = n->n_next;
	}
	return n;
}

static void
node_unhash(struct apfs_rwmount *rm, struct apfs_rwnode *node)
{
	struct apfs_rwnode **link = &rm->rm_hash[node->n_id & (APFS_RW_HASH - 1)];

	while (*link != NULL && *link != node) {
		link = &(*link)->n_next;
	}
	if (*link == node) {
		*link = node->n_next;
	}
}

/* NODE's run holding LBLK, from its cache: 1 and *PBLK (0: a hole), *LEFT blocks from LBLK on; 0 if not known */
static int
map_find(struct apfs_rwmount *rm, struct apfs_rwnode *node, uint64_t lblk, uint64_t *pblk, uint64_t *left)
{
	int found = 0;

	lck_spin_lock(&rm->rm_map_spin);
	for (uint32_t i = 0; i < node->n_nmap; i++) {
		if (lblk >= node->n_map[i].lblk && lblk < node->n_map[i].lblk + node->n_map[i].len) {
			*pblk = node->n_map[i].pblk == 0 ? 0 : node->n_map[i].pblk + (lblk - node->n_map[i].lblk);
			*left = node->n_map[i].lblk + node->n_map[i].len - lblk;
			found = 1;
			break;
		}
	}
	lck_spin_unlock(&rm->rm_map_spin);
	return found;
}

static void
map_put(struct apfs_rwmount *rm, struct apfs_rwnode *node, uint64_t lblk, uint64_t pblk, uint64_t len)
{
	lck_spin_lock(&rm->rm_map_spin);
	/* (a run that overlaps one known goes: a hole filled is a hole no longer) */
	for (uint32_t i = 0; i < node->n_nmap;) {
		if (lblk < node->n_map[i].lblk + node->n_map[i].len && node->n_map[i].lblk < lblk + len) {
			node->n_map[i] = node->n_map[--node->n_nmap];
		} else {
			i++;
		}
	}
	if (node->n_nmap < N_MAPS) {
		node->n_map[node->n_nmap++] = (typeof(node->n_map[0])){ lblk, pblk, len };
	} else {
		node->n_map[node->n_map_next++ % N_MAPS] = (typeof(node->n_map[0])){ lblk, pblk, len };
	}
	lck_spin_unlock(&rm->rm_map_spin);
}

static void
map_drop(struct apfs_rwmount *rm, struct apfs_rwnode *node)
{
	lck_spin_lock(&rm->rm_map_spin);
	node->n_nmap = 0;
	lck_spin_unlock(&rm->rm_map_spin);
}

static enum vtype
vtype_of(uint16_t mode)
{
	return IFTOVT((mode_t)mode);
}

/*
 * The vnode of inode ID: the one it has, or a new one (ENOENT: no such inode). No lock held: the node table has its
 * own (rm_nlock), and the inode is looked at under the lock, shared.
 */
static int
rw_vget(struct apfs_rwmount *rm, uint64_t id, vnode_t dvp, struct componentname *cnp, vnode_t *vpp)
{
	struct vnode_fsparam param;
	struct apfs_fs_inode st;
	struct apfs_rwnode *node, *fresh = NULL;
	vnode_t vp;
	int error;

	for (;;) {
		lck_mtx_lock(&rm->rm_nlock);
		node = node_find(rm, id);
		if (node != NULL && (node->n_state & N_CREATING)) {
			node->n_state |= N_WANTED;
			msleep(node, &rm->rm_nlock, PINOD | PDROP, "apfs-rw-vget", NULL);
			continue;
		}
		if (node != NULL && node->n_vp != NULLVP) {
			uint32_t vid = node->n_vid;

			vp = node->n_vp;
			lck_mtx_unlock(&rm->rm_nlock);
			if (vnode_getwithvid(vp, vid) == 0) {
				if (fresh != NULL) {
					kfree_type(struct apfs_rwnode, fresh);
				}
				*vpp = vp;
				return 0;
			}
			tsleep(rm, PINOD, "apfs-rw-reclaim", 1);        /* (on its way out: a moment) */
			continue;
		}
		lck_mtx_unlock(&rm->rm_nlock);
		/* A partial stream uses direct reads until UNSET makes it visible to UBC. */
		bool partial = false;

		rw_lock_shared(rm);
		error = apfs_fs_stat(&rm->rm_v, id, &st);
		if (error == 0 && vtype_of(st.mode) == VREG && (st.bsd_flags & SF_DATALESS)) {
			error = apfs_fs_dataless_partial(&rm->rm_v, id, &partial);
			if (error == 0 && partial) {
				st.size = 0;
			}
		}
		rw_unlock_shared(rm);
		if (error != 0) {
			if (fresh != NULL) {
				kfree_type(struct apfs_rwnode, fresh);
			}
			return error;
		}
		if (fresh == NULL) {
			fresh = kalloc_type(struct apfs_rwnode, Z_WAITOK | Z_ZERO | Z_NOFAIL);
		}
		lck_mtx_lock(&rm->rm_nlock);
		if (node_find(rm, id) != NULL) {
			lck_mtx_unlock(&rm->rm_nlock);  /* (another thread got there first) */
			continue;
		}
		node = fresh;
		fresh = NULL;
		node->n_mount = rm;
		node->n_id = id;
		node->n_type = vtype_of(st.mode);
		node->n_data_state = (st.bsd_flags & APFS_BSD_DATALESS) ? RW_DATALESS : 0;
		node->n_state = N_CREATING;
		node->n_next = rm->rm_hash[id & (APFS_RW_HASH - 1)];
		rm->rm_hash[id & (APFS_RW_HASH - 1)] = node;
		lck_mtx_unlock(&rm->rm_nlock);
		break;
	}

	bzero(&param, sizeof(param));
	param.vnfs_mp = rm->rm_mp;
	param.vnfs_vtype = node->n_type;
	param.vnfs_str = "apfs";
	param.vnfs_dvp = dvp;
	param.vnfs_fsnode = node;
	param.vnfs_vops = apfs_rw_vnodeop_p;
	param.vnfs_markroot = (id == APFS_ROOT_DIR_INO_NUM);
	param.vnfs_filesize = node->n_type == VREG ? (off_t)st.size : 0;
	param.vnfs_cnp = cnp;
	param.vnfs_flags = VNFS_NOCACHE | VNFS_CANTCACHE;
	{
		uint64_t t0 = mach_absolute_time();

		error = vnode_create(VNCREATE_FLAVOR, VCREATESIZE, &param, &vp);
		if (error == 0 && node->n_type == VREG) {
			/* XNU dispatches F_MOVEDATAEXTENTS only for APFS and HFS vnodes. */
			vnode_settag(vp, VT_APFS);
		}
		rm->rm_t_vcreate += rw_us(t0);
		rm->rm_n_vcreate++;
	}

	lck_mtx_lock(&rm->rm_nlock);
	if (!error) {
		node->n_vp = vp;
		node->n_vid = vnode_vid(vp);
	}
	if (node->n_state & N_WANTED) {
		wakeup(node);
	}
	node->n_state &= ~(uint32_t)(N_CREATING | N_WANTED);
	if (error) {
		node_unhash(rm, node);
	}
	lck_mtx_unlock(&rm->rm_nlock);
	if (error) {
		kfree_type(struct apfs_rwnode, node);
	} else {
		*vpp = vp;
	}
	return error;
}

/* ---- name lookup ---- */

/* On success the mount is locked shared for the catalog read. */
static int
rw_dir_read_lock(vnode_t vp, vfs_context_t ctx, uint64_t op, struct componentname *cnp)
{
	struct apfs_rwnode *dir = NODE(vp);
	struct apfs_rwmount *rm = dir->n_mount;
	uint64_t epoch;
	int error;

	rw_lock_shared(rm);
	if (dir->n_gone) {
		rw_unlock_shared(rm);
		return ENOENT;
	}
	if (!(os_atomic_load(&dir->n_data_state, acquire) & RW_DATALESS)) {
		return 0;
	}
	epoch = dir->n_dir_dataless_epoch;
	if (cnp != NULL) {
		/* A miss seen by the resolver must not hide a later backfill. */
		cnp->cn_flags &= ~MAKEENTRY;
	}
	rw_unlock_shared(rm);

	error = vfs_context_dataless_materialization_is_prevented(ctx);
	if (error == 0) {
		/* LOOKUP requests for different names have different resolver results. */
		error = vfs_materialize_dir(vp, op, cnp != NULL ? cnp->cn_nameptr : NULL,
		    cnp != NULL ? (size_t)cnp->cn_namelen : 0);
	} else if (error == EJUSTRETURN) {
		/* The authorized resolver can enumerate and modify local entries. */
		error = 0;
	}
	if (error != 0) {
		return error;
	}

	rw_lock_shared(rm);
	if (dir->n_gone) {
		error = ESTALE;
	} else if (dir->n_dir_dataless_epoch != epoch &&
	    (os_atomic_load(&dir->n_data_state, acquire) & RW_DATALESS)) {
		error = EAGAIN;
	}
	if (error != 0) {
		rw_unlock_shared(rm);
	}
	return error;
}

static int
apfs_rw_lookup(struct vnop_lookup_args *ap)
{
	vnode_t dvp = ap->a_dvp;
	struct componentname *cnp = ap->a_cnp;
	struct apfs_rwnode *dir = NODE(dvp);
	struct apfs_rwmount *rm = dir->n_mount;
	uint64_t id;
	uint8_t dtype;
	int error;

	*ap->a_vpp = NULLVP;
	if (dir->n_type != VDIR) {
		return ENOTDIR;
	}
	if (cnp->cn_namelen == 1 && cnp->cn_nameptr[0] == '.') {
		error = vnode_get(dvp);
		if (!error) {
			*ap->a_vpp = dvp;
		}
		return error;
	}
	if (cnp->cn_flags & ISDOTDOT) {
		struct apfs_fs_inode st;

		rw_lock_shared(rm);
		error = dir->n_gone ? ENOENT : apfs_fs_stat(&rm->rm_v, dir->n_id, &st);
		rw_unlock_shared(rm);
		if (error) {
			return error;
		}
		id = dir->n_id == APFS_ROOT_DIR_INO_NUM ? APFS_ROOT_DIR_INO_NUM : st.parent;
		return rw_vget(rm, id, NULLVP, NULL, ap->a_vpp);
	}
	error = rw_dir_read_lock(dvp, ap->a_context, NAMESPACE_HANDLER_LOOKUP_OP, cnp);
	if (error != 0) {
		return error;
	}
	error = apfs_fs_lookup(&rm->rm_v, dir->n_id, cnp->cn_nameptr, (size_t)cnp->cn_namelen, &id, &dtype);
	rw_unlock_shared(rm);
	if (error == ENOENT) {
		if ((cnp->cn_flags & ISLASTCN) && (cnp->cn_nameiop == CREATE || cnp->cn_nameiop == RENAME)) {
			return EJUSTRETURN;
		}
		return ENOENT;
	}
	if (error) {
		return error;
	}
	return rw_vget(rm, id, dvp, cnp, ap->a_vpp);
}

/* ---- making ---- */

/* What VAP asks of a new inode, into A and the mask (the parent's class when it asks for none) */
static uint32_t
rw_attr_from(struct vnode_attr *vap, enum vtype type, uint32_t dir_pclass, struct apfs_fs_attr *a)
{
	uint32_t mask = APFS_SET_PCLASS;

	bzero(a, sizeof(*a));
	a->mode = (uint16_t)(VTTOIF(type) | (type == VDIR || type == VLNK ? 0755 : 0644));
	a->pclass = dir_pclass != 0 ? dir_pclass : PROTECTION_CLASS_C;
	if (vap == NULL) {
		return mask;
	}
	if (VATTR_IS_ACTIVE(vap, va_mode)) {
		a->mode = (uint16_t)(VTTOIF(type) | (vap->va_mode & ALLPERMS));
		VATTR_SET_SUPPORTED(vap, va_mode);
	}
	if (VATTR_IS_ACTIVE(vap, va_uid)) {
		a->owner = vap->va_uid;
		mask |= APFS_SET_OWNER;
		VATTR_SET_SUPPORTED(vap, va_uid);
	}
	if (VATTR_IS_ACTIVE(vap, va_gid)) {
		a->group = vap->va_gid;
		mask |= APFS_SET_GROUP;
		VATTR_SET_SUPPORTED(vap, va_gid);
	}
	if (VATTR_IS_ACTIVE(vap, va_flags)) {
		a->bsd_flags = vap->va_flags & ~(uint32_t)(UF_COMPRESSED | SF_DATALESS);
		mask |= APFS_SET_FLAGS;
		VATTR_SET_SUPPORTED(vap, va_flags);
	}
	if (VATTR_IS_ACTIVE(vap, va_create_time)) {
		a->btime = (uint64_t)vap->va_create_time.tv_sec * 1000000000ull + (uint64_t)vap->va_create_time.tv_nsec;
		mask |= APFS_SET_BTIME;
		VATTR_SET_SUPPORTED(vap, va_create_time);
	}
	if (VATTR_IS_ACTIVE(vap, va_modify_time)) {
		a->mtime = (uint64_t)vap->va_modify_time.tv_sec * 1000000000ull + (uint64_t)vap->va_modify_time.tv_nsec;
		mask |= APFS_SET_MTIME;
		VATTR_SET_SUPPORTED(vap, va_modify_time);
	}
	if (VATTR_IS_ACTIVE(vap, va_access_time)) {
		a->atime = (uint64_t)vap->va_access_time.tv_sec * 1000000000ull + (uint64_t)vap->va_access_time.tv_nsec;
		mask |= APFS_SET_ATIME;
		VATTR_SET_SUPPORTED(vap, va_access_time);
	}
	if (VATTR_IS_ACTIVE(vap, va_change_time)) {
		a->ctime = (uint64_t)vap->va_change_time.tv_sec * 1000000000ull + (uint64_t)vap->va_change_time.tv_nsec;
		mask |= APFS_SET_CTIME;
		VATTR_SET_SUPPORTED(vap, va_change_time);
	}
	if (VATTR_IS_ACTIVE(vap, va_dataprotect_class)) {
		if (vap->va_dataprotect_class != 0) {
			a->pclass = vap->va_dataprotect_class;
		}
		VATTR_SET_SUPPORTED(vap, va_dataprotect_class);
	}
	VATTR_SET_SUPPORTED(vap, va_type);
	return mask;
}

static uint32_t
rw_new_docid(struct apfs_rwmount *rm)
{
	struct apfs_superblock *vsb = VSBW(rm);

	if (vsb->apfs_next_doc_id < 3) {
		vsb->apfs_next_doc_id = 3;
	}
	return vsb->apfs_next_doc_id++;
}

static int
rw_make(vnode_t dvp, vnode_t *vpp, struct componentname *cnp, struct vnode_attr *vap, enum vtype type, const char *target)
{
	struct apfs_rwnode *dir = NODE(dvp);
	struct apfs_rwmount *rm = dir->n_mount;
	struct apfs_fs_inode pst;
	struct apfs_fs_attr a;
	uint32_t mask;
	uint64_t id = 0;
	int error;

	if (cnp->cn_namelen > 255) {
		return ENAMETOOLONG;
	}
	rw_lock(rm);
	if ((error = rw_may_change(rm, 0)) != 0 || (error = (dir->n_gone ? ENOENT : 0)) != 0 ||
	    (error = apfs_fs_stat(&rm->rm_v, dir->n_id, &pst)) != 0) {
		rw_unlock(rm);
		return error;
	}
	rw_begin(rm);
	mask = rw_attr_from(vap, type, pst.pclass, &a);
	if ((mask & APFS_SET_FLAGS) && (a.bsd_flags & UF_TRACKED)) {
		a.docid = rw_new_docid(rm);
		mask |= APFS_SET_DOCID;
	}
	{
		uint64_t t0 = mach_absolute_time();

		error = apfs_fs_make(&rm->rm_v, dir->n_id, cnp->cn_nameptr, (size_t)cnp->cn_namelen, mask, &a, target, 0, &id);
		rm->rm_t_make += rw_us(t0);
		rm->rm_n_make++;
	}
	error = rw_changed(rm, error, "making a file");
	rw_unlock(rm);
	if (error) {
		return error;
	}
	return rw_vget(rm, id, dvp, cnp, vpp);
}

static int
apfs_rw_create(struct vnop_create_args *ap)
{
	return rw_make(ap->a_dvp, ap->a_vpp, ap->a_cnp, ap->a_vap, VREG, NULL);
}

static int
apfs_rw_mkdir(struct vnop_mkdir_args *ap)
{
	return rw_make(ap->a_dvp, ap->a_vpp, ap->a_cnp, ap->a_vap, VDIR, NULL);
}

static int
apfs_rw_symlink(struct vnop_symlink_args *ap)
{
	if (strlen(ap->a_target) >= MAXPATHLEN) {
		return ENAMETOOLONG;
	}
	return rw_make(ap->a_dvp, ap->a_vpp, ap->a_cnp, ap->a_vap, VLNK, ap->a_target);
}

/* Only a socket's name (bind): devices live in devfs, and a FIFO would want fifofs's operations */
static int
apfs_rw_mknod(struct vnop_mknod_args *ap)
{
	if (ap->a_vap->va_type != VSOCK) {
		return ENOTSUP;
	}
	return rw_make(ap->a_dvp, ap->a_vpp, ap->a_cnp, ap->a_vap, ap->a_vap->va_type, NULL);
}

/* ---- removing, linking, renaming ---- */

static int
apfs_rw_remove(struct vnop_remove_args *ap)
{
	struct apfs_rwnode *dir = NODE(ap->a_dvp), *node = NODE(ap->a_vp);
	struct apfs_rwmount *rm = dir->n_mount;
	bool orphaned = false;
	int error;

	if (node->n_type == VDIR) {
		return EPERM;
	}
	if ((ap->a_flags & VNODE_REMOVE_NODELETEBUSY) && vnode_isinuse(ap->a_vp, 0)) {
		return EBUSY;
	}
	rw_lock(rm);
	if ((error = rw_may_change(rm, 0)) == 0) {
		rw_begin(rm);
		/* (the last name of a file: an orphan while its vnode lives -- see apfs_rw_inactive) */
		uint64_t t0 = mach_absolute_time();

		error = apfs_fs_remove(&rm->rm_v, dir->n_id, ap->a_cnp->cn_nameptr, (size_t)ap->a_cnp->cn_namelen, true,
		    &orphaned);
		rm->rm_t_remove += rw_us(t0);
		rm->rm_n_remove++;
		error = rw_changed(rm, error, "removing a name");
		if (error == 0 && orphaned) {
			node->n_orphan = true;
		}
	}
	rw_unlock(rm);
	return error;
}

static int
apfs_rw_rmdir(struct vnop_rmdir_args *ap)
{
	struct apfs_rwnode *dir = NODE(ap->a_dvp), *node = NODE(ap->a_vp);
	struct apfs_rwmount *rm = dir->n_mount;
	bool orphaned = false;
	int error;

	if (node->n_type != VDIR) {
		return ENOTDIR;
	}
	rw_lock(rm);
	if ((error = rw_may_change(rm, 0)) == 0) {
		rw_begin(rm);
		error = apfs_fs_remove(&rm->rm_v, dir->n_id, ap->a_cnp->cn_nameptr, (size_t)ap->a_cnp->cn_namelen, false,
		    &orphaned);
		error = rw_changed(rm, error, "removing a directory");
		if (error == 0) {
			node->n_gone = true;
		}
	}
	rw_unlock(rm);
	return error;
}

static int
apfs_rw_link(struct vnop_link_args *ap)
{
	struct apfs_rwnode *node = NODE(ap->a_vp), *dir = NODE(ap->a_tdvp);
	struct apfs_rwmount *rm = dir->n_mount;
	int error;

	if (node->n_type == VDIR) {
		return EPERM;
	}
	if (ap->a_cnp->cn_namelen > 255) {
		return ENAMETOOLONG;
	}
	rw_lock(rm);
	if ((error = rw_may_change(rm, 0)) == 0) {
		rw_begin(rm);
		error = (node->n_orphan || node->n_gone || dir->n_gone) ? ENOENT :
		    apfs_fs_link(&rm->rm_v, node->n_id, dir->n_id, ap->a_cnp->cn_nameptr, (size_t)ap->a_cnp->cn_namelen);
		error = rw_changed(rm, error, "linking");
	}
	rw_unlock(rm);
	return error;
}

static int
rw_rename(vnode_t fdvp, vnode_t fvp, struct componentname *fcnp, vnode_t tdvp, vnode_t tvp, struct componentname *tcnp,
    uint32_t flags)
{
	struct apfs_rwnode *fdir = NODE(fdvp), *tdir = NODE(tdvp), *node = NODE(fvp);
	struct apfs_rwmount *rm = node->n_mount;
	uint64_t orphan = 0;
	int error;

	if (tcnp->cn_namelen > 255) {
		return ENAMETOOLONG;
	}
	rw_lock(rm);
	if ((error = rw_may_change(rm, 0)) == 0) {
		rw_begin(rm);
		error = (fdir->n_gone || tdir->n_gone) ? ENOENT :
		    apfs_fs_rename(&rm->rm_v, fdir->n_id, fcnp->cn_nameptr, (size_t)fcnp->cn_namelen, tdir->n_id, tcnp->cn_nameptr,
		    (size_t)tcnp->cn_namelen, flags, tvp != NULLVP, &orphan);
		error = rw_changed(rm, error, "renaming");
		if (error == 0 && tvp != NULLVP && !(flags & APFS_RENAME_SWAP) && NODE(tvp) != node) {
			struct apfs_rwnode *t = NODE(tvp);

			if (orphan != 0 && orphan == t->n_id) {
				t->n_orphan = true;
			} else if (t->n_type == VDIR) {
				t->n_gone = true;
			}
		}
	}
	rw_unlock(rm);
	if (!error) {
		vnode_update_identity(fvp, tdvp, tcnp->cn_nameptr, tcnp->cn_namelen, tcnp->cn_hash,
		    VNODE_UPDATE_PARENT | VNODE_UPDATE_NAME);
		if ((flags & APFS_RENAME_SWAP) && tvp != NULLVP) {
			vnode_update_identity(tvp, fdvp, fcnp->cn_nameptr, fcnp->cn_namelen, fcnp->cn_hash,
			    VNODE_UPDATE_PARENT | VNODE_UPDATE_NAME);
		}
	}
	return error;
}

static int
apfs_rw_rename(struct vnop_rename_args *ap)
{
	return rw_rename(ap->a_fdvp, ap->a_fvp, ap->a_fcnp, ap->a_tdvp, ap->a_tvp, ap->a_tcnp, 0);
}

/*
 * renamex_np(2): RENAME_SWAP exchanges two names (iOS saves files "atomically" so -- usermanagerd's sessions among
 * them), RENAME_EXCL refuses an existing target.
 */
static int
apfs_rw_renamex(struct vnop_renamex_args *ap)
{
	if (ap->a_flags & ~(VFS_RENAME_SWAP | VFS_RENAME_EXCL)) {
		return ENOTSUP;
	}
	if (ap->a_flags == VFS_RENAME_EXCL) {
		if (ap->a_tvp != NULLVP) {
			return EEXIST;
		}
		return rw_rename(ap->a_fdvp, ap->a_fvp, ap->a_fcnp, ap->a_tdvp, NULLVP, ap->a_tcnp, 0);
	}
	if (ap->a_flags != VFS_RENAME_SWAP) {
		return EINVAL;
	}
	if (ap->a_tvp == NULLVP) {
		return ENOENT;
	}
	if (NODE(ap->a_fvp) == NODE(ap->a_tvp)) {
		return 0;
	}
	return rw_rename(ap->a_fdvp, ap->a_fvp, ap->a_fcnp, ap->a_tdvp, ap->a_tvp, ap->a_tcnp, APFS_RENAME_SWAP);
}

/* ---- clonefile(2): a copy of a file, a link or a tree, at once (blocks of its own here, not shared) ---- */

static int rw_clone_tree(struct apfs_rwmount *rm, vnode_t svp, vnode_t dvp, uint32_t flags, uid_t uid, gid_t gid);

static int
rw_clone_node(vnode_t svp, vnode_t dvp, struct componentname *cnp, struct vnode_attr *vap, uint32_t flags, bool with_acl,
    vnode_t *vpp)
{
	struct apfs_rwnode *src = NODE(svp), *dir = NODE(dvp);
	struct apfs_rwmount *rm = src->n_mount;
	struct apfs_fs_inode st;
	struct apfs_fs_attr a;
	char *target = NULL;
	uint32_t mask, tlen = 0;
	uint64_t id = 0;
	int error;

	if (cnp->cn_namelen > 255) {
		return ENAMETOOLONG;
	}
	if (src->n_type == VREG && ubc_getsize(svp) != 0) {
		/* what is in the page cache, onto the device first: the copy is made from there */
		(void)ubc_msync(svp, 0, ubc_getsize(svp), NULL, UBC_PUSHDIRTY | UBC_SYNC);
	}
	if (src->n_type == VLNK) {
		target = kalloc_data(MAXPATHLEN, Z_WAITOK | Z_NOFAIL);
	}
	rw_lock(rm);
	if ((error = rw_may_change(rm, 0)) != 0 || (error = apfs_fs_stat(&rm->rm_v, src->n_id, &st)) != 0) {
		goto out;
	}
	if (src->n_type == VREG) {
		if ((error = rw_may_change(rm, (st.alloced - st.sparse) / 4096)) != 0 ||
		    (error = apfs_fs_stat(&rm->rm_v, src->n_id, &st)) != 0) {
			goto out;
		}
	}
	if (st.bsd_flags & APFS_BSD_DATALESS) {
		error = ENODATA;
		goto out;
	}
	if (target != NULL && (error = apfs_fs_readlink(&rm->rm_v, src->n_id, target, MAXPATHLEN - 1, &tlen)) != 0) {
		goto out;
	}
	if (target != NULL) {
		target[tlen] = 0;
	}
	rw_begin(rm);
	mask = rw_attr_from(vap, src->n_type, st.pclass, &a);
	/* the source's class and times; a clone is a new document: no document ID, not tracked */
	a.pclass = st.pclass;
	a.btime = st.btime;
	a.mtime = st.mtime;
	a.atime = st.atime;
	mask |= APFS_SET_PCLASS | APFS_SET_BTIME | APFS_SET_MTIME | APFS_SET_ATIME;
	a.bsd_flags &= ~(uint32_t)UF_TRACKED;
	if ((flags & VNODE_CLONEFILE_NOOWNERCOPY) && src->n_type == VREG) {
		a.mode &= (uint16_t)~(S_ISUID | S_ISGID);
	}
	error = apfs_fs_make(&rm->rm_v, dir->n_id, cnp->cn_nameptr, (size_t)cnp->cn_namelen, mask, &a, target, 0, &id);
	if (error == 0 && src->n_type == VREG) {
		error = apfs_fs_copy_data(&rm->rm_v, src->n_id, id);
	}
	if (error == 0) {
		error = apfs_fs_copy_xattrs(&rm->rm_v, src->n_id, id, with_acl);
	}
	error = rw_changed(rm, error, "cloning");
	if (error == 0) {
		rw_unlock(rm);
		if (target != NULL) {
			kfree_data(target, MAXPATHLEN);
		}
		return rw_vget(rm, id, dvp, cnp, vpp);
	}
out:
	rw_unlock(rm);
	if (target != NULL) {
		kfree_data(target, MAXPATHLEN);
	}
	return error;
}

struct clone_names {
	char   *buf;
	size_t  used, room;
	bool    more;
};

static int
clone_names_cb(void *ctx, const char *name, size_t len, __unused uint64_t id, __unused uint8_t dtype, __unused uint64_t next)
{
	struct clone_names *cn = ctx;

	if (cn->used + len + 1 > cn->room) {
		cn->more = true;
		return 1;
	}
	memcpy(cn->buf + cn->used, name, len);
	cn->buf[cn->used + len] = 0;
	cn->used += len + 1;
	return 0;
}

struct clone_dir {
	struct clone_dir *next;
	vnode_t           src, dst;     /* a directory and its clone, an iocount on each */
};

/* What is in SVP cloned into its new clone DVP, and so on down, a directory at a time (no recursion) */
static int
rw_clone_tree(struct apfs_rwmount *rm, vnode_t svp, vnode_t dvp, uint32_t flags, uid_t uid, gid_t gid)
{
	struct clone_dir *list, *work;
	int error = 0;

	list = kalloc_type(struct clone_dir, Z_WAITOK | Z_ZERO | Z_NOFAIL);
	list->src = svp;
	list->dst = dvp;
	vnode_get(svp);
	vnode_get(dvp);
	while ((work = list) != NULL) {
		struct clone_names cn = { .room = 1u << 20 };

		list = work->next;
		cn.buf = kalloc_data(cn.room, Z_WAITOK | Z_NOFAIL);
		if (error == 0) {
			struct apfs_rwnode *src = NODE(work->src);

			rw_lock_shared(rm);
			if (src->n_gone) {
				error = ESTALE;
			} else if (os_atomic_load(&src->n_data_state, acquire) & RW_DATALESS) {
				error = ENODATA;
			} else {
				error = apfs_fs_readdir(&rm->rm_v, src->n_id, APFS_COOKIE_FIRST, clone_names_cb, &cn);
			}
			rw_unlock_shared(rm);
			if (error == 1) {
				error = cn.more ? E2BIG : 0;
			}
		}
		for (size_t at = 0; error == 0 && at < cn.used; at += strlen(cn.buf + at) + 1) {
			char *name = cn.buf + at;
			struct componentname c;
			struct vnode_attr va;
			struct apfs_fs_inode st;
			vnode_t cvp = NULLVP, nvp = NULLVP;
			uint64_t cid;
			uint8_t dtype;

			bzero(&c, sizeof(c));
			c.cn_nameiop = CREATE;
			c.cn_flags = ISLASTCN;
			c.cn_pnbuf = name;
			c.cn_pnlen = (int)strlen(name) + 1;
			c.cn_nameptr = name;
			c.cn_namelen = (int)strlen(name);
			rw_lock_shared(rm);
			error = apfs_fs_lookup(&rm->rm_v, NODE(work->src)->n_id, name, strlen(name), &cid, &dtype);
			if (error == 0) {
				error = apfs_fs_stat(&rm->rm_v, cid, &st);
			}
			rw_unlock_shared(rm);
			if (error) {
				if (error == ENOENT) {
					error = 0;      /* gone meanwhile */
					continue;
				}
				break;
			}
			error = rw_vget(rm, cid, work->src, &c, &cvp);
			if (error) {
				break;
			}
			VATTR_INIT(&va);
			VATTR_SET(&va, va_mode, st.mode & ALLPERMS);
			VATTR_SET(&va, va_flags, st.bsd_flags & ~(uint32_t)(UF_DATAVAULT | SF_RESTRICTED));
			VATTR_SET(&va, va_uid, (flags & VNODE_CLONEFILE_NOOWNERCOPY) ? uid : st.owner);
			VATTR_SET(&va, va_gid, (flags & VNODE_CLONEFILE_NOOWNERCOPY) ? gid : st.group);
			if (vnode_vtype(cvp) == VREG || vnode_vtype(cvp) == VLNK || vnode_vtype(cvp) == VDIR) {
				error = rw_clone_node(cvp, work->dst, &c, &va, flags, true, &nvp);
			} else {
				error = rw_make(work->dst, &nvp, &c, &va, vnode_vtype(cvp), NULL);
			}
			if (error == 0 && vnode_vtype(cvp) == VDIR) {
				struct clone_dir *sub = kalloc_type(struct clone_dir, Z_WAITOK | Z_ZERO | Z_NOFAIL);

				sub->src = cvp;
				sub->dst = nvp;
				sub->next = list;
				list = sub;
			} else {
				vnode_put(cvp);
				if (nvp != NULLVP) {
					vnode_put(nvp);
				}
			}
		}
		kfree_data(cn.buf, cn.room);
		vnode_put(work->src);
		vnode_put(work->dst);
		kfree_type(struct clone_dir, work);
	}
	return error;
}

static int
apfs_rw_clonefile(struct vnop_clonefile_args *ap)
{
	vnode_t fvp = ap->a_fvp, dvp = ap->a_dvp;
	struct apfs_rwnode *src = NODE(fvp);
	struct apfs_rwmount *rm = src->n_mount;
	int error;

	if (ap->a_flags & ~VNODE_CLONEFILE_NOOWNERCOPY) {
		return ENOTSUP;
	}
	if (src->n_type != VREG && src->n_type != VLNK && src->n_type != VDIR) {
		return ENOTSUP;
	}
	if (src->n_type == VDIR) {
		/* not into itself or below itself */
		uint64_t up = NODE(dvp)->n_id;

		rw_lock_shared(rm);
		for (int guard = 0; guard < 1024 && up != APFS_ROOT_DIR_INO_NUM; guard++) {
			struct apfs_fs_inode st;

			if (up == src->n_id) {
				rw_unlock_shared(rm);
				return EINVAL;
			}
			if (apfs_fs_stat(&rm->rm_v, up, &st) != 0) {
				break;
			}
			up = st.parent;
		}
		rw_unlock_shared(rm);
	}
	error = rw_clone_node(fvp, dvp, ap->a_cnp, ap->a_vap, ap->a_flags, false, ap->a_vpp);
	if (error || src->n_type != VDIR) {
		return error;
	}
	{
		struct apfs_fs_inode st;

		rw_lock_shared(rm);
		error = apfs_fs_stat(&rm->rm_v, NODE(*ap->a_vpp)->n_id, &st);
		rw_unlock_shared(rm);
		if (error == 0) {
			error = rw_clone_tree(rm, fvp, *ap->a_vpp, ap->a_flags, st.owner, st.group);
		}
	}
	if (error) {
		vnode_put(*ap->a_vpp);
		*ap->a_vpp = NULLVP;
	}
	return error;
}

/* ---- attributes ---- */

static int
apfs_rw_open(struct vnop_open_args *ap)
{
	/* An asynchronous push can run in a kernel thread. Record the first
	 * writable opener of this vnode as a hint, without logging paths. */
	if ((ap->a_mode & FWRITE) && vnode_isreg(ap->a_vp)) {
		struct apfs_rwnode *node = NODE(ap->a_vp);
		if (os_atomic_cmpxchg(&node->n_writer_state, 0, 1, relaxed)) {
			proc_selfname(node->n_first_writer, sizeof(node->n_first_writer));
			os_atomic_store(&node->n_writer_state, 2, release);
		}
	}
	return 0;
}

static int
apfs_rw_close(struct vnop_close_args *ap)
{
	/* (a writer closing: its pages on their way, as other file systems start them at close) */
	if (vnode_isreg(ap->a_vp) && (ap->a_fflag & FWRITE)) {
		struct apfs_rwmount *rm = NODE(ap->a_vp)->n_mount;
		uint64_t t0 = mach_absolute_time();

		(void)cluster_push(ap->a_vp, 0);
		rm->rm_t_push += rw_us(t0);
		rm->rm_n_push++;
	}
	return 0;
}

static struct timespec
ts_of(uint64_t ns)
{
	struct timespec ts = { (time_t)(ns / 1000000000ull), (long)(ns % 1000000000ull) };

	return ts;
}

static int
apfs_rw_getattr(struct vnop_getattr_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct vnode_attr *vap = ap->a_vap;
	struct apfs_rwnode *node = NODE(vp);
	struct apfs_rwmount *rm = node->n_mount;
	struct apfs_fs_inode st;
	struct apfs_fs_dataless_dir dataless;
	struct apfs_fs_purgeable purgeable;
	uint64_t extflags = 0;
	uint64_t size, alloc, recursive_gencount = 0;
	bool dataless_dir;
	int error;

	rw_lock_shared(rm);
	error = node->n_gone ? ENOENT : apfs_fs_stat(&rm->rm_v, node->n_id, &st);
	dataless_dir = error == 0 && node->n_type == VDIR && (st.bsd_flags & SF_DATALESS);
	if (dataless_dir && VATTR_IS_ACTIVE(vap, va_nchildren)) {
		error = apfs_fs_dataless_dir_info(&rm->rm_v, node->n_id, &dataless);
	}
	if (error == 0 && node->n_type == VDIR && VATTR_IS_ACTIVE(vap, va_recursive_gencount)) {
		error = apfs_fs_recursive_gencount(&rm->rm_v, node->n_id, &recursive_gencount);
	}
	if (error == 0 && node->n_type == VREG && VATTR_IS_ACTIVE(vap, va_extflags)) {
		error = apfs_fs_get_purgeable(&rm->rm_v, node->n_id, &purgeable);
		extflags = purgeable.flags != 0 && purgeable.start_ns <= rw_now_ns() ? EF_IS_PURGEABLE : 0;
	}
	rw_unlock_shared(rm);
	if (error) {
		return error;
	}
	if (node->n_type == VDIR) {
		size = dataless_dir ? 64 : ((uint64_t)st.nlink + 2) * 32;
		alloc = 4096;
		if (VATTR_IS_ACTIVE(vap, va_nchildren)) {
			VATTR_RETURN(vap, va_nchildren, dataless_dir ? dataless.entries : (uint64_t)st.nlink);
		}
	} else if (node->n_type == VREG) {
		/* (the page cache's size: ahead of the inode's for the length of a write) */
		size = (st.bsd_flags & SF_DATALESS) ? st.dataless_size : MAX(st.size, (uint64_t)ubc_getsize(vp));
		alloc = st.alloced - st.sparse;
	} else {
		size = st.size;
		alloc = st.alloced;
	}
	if (node->n_type == VLNK) {
		char *t = kalloc_data(MAXPATHLEN, Z_WAITOK | Z_NOFAIL);
		uint32_t len = 0;

		rw_lock_shared(rm);
		if (apfs_fs_readlink(&rm->rm_v, node->n_id, t, MAXPATHLEN, &len) == 0) {
			size = len;
		}
		rw_unlock_shared(rm);
		kfree_data(t, MAXPATHLEN);
	}
	VATTR_RETURN(vap, va_rdev, st.rdev);
	VATTR_RETURN(vap, va_nlink, node->n_type == VDIR ? (uint64_t)st.nlink + 2 : (uint64_t)st.nlink);
	VATTR_RETURN(vap, va_total_size, size);
	VATTR_RETURN(vap, va_total_alloc, alloc);
	VATTR_RETURN(vap, va_data_size, size);
	VATTR_RETURN(vap, va_data_alloc, alloc);
	VATTR_RETURN(vap, va_iosize, 131072);
	VATTR_RETURN(vap, va_uid, st.owner);
	VATTR_RETURN(vap, va_gid, st.group);
	VATTR_RETURN(vap, va_mode, st.mode & ALLPERMS);
	VATTR_RETURN(vap, va_flags, st.bsd_flags);
	if (node->n_type == VDIR) {
		VATTR_RETURN(vap, va_extflags, (st.internal_flags & APFS_INODE_IS_SYNC_ROOT) ? EF_IS_SYNC_ROOT : 0);
		VATTR_RETURN(vap, va_recursive_gencount, recursive_gencount);
	} else if (node->n_type == VREG) {
		VATTR_RETURN(vap, va_extflags, extflags);
	}
	VATTR_RETURN(vap, va_create_time, ts_of(st.btime));
	VATTR_RETURN(vap, va_access_time, ts_of(st.atime));
	VATTR_RETURN(vap, va_modify_time, ts_of(st.mtime));
	VATTR_RETURN(vap, va_change_time, ts_of(st.ctime));
	VATTR_RETURN(vap, va_fileid, node->n_id);
	VATTR_RETURN(vap, va_linkid, node->n_id);
	VATTR_RETURN(vap, va_fsid, vfs_statfs(vnode_mount(vp))->f_fsid.val[0]);
	VATTR_RETURN(vap, va_filerev, 0);
	VATTR_RETURN(vap, va_gen, 0);
	VATTR_RETURN(vap, va_dataprotect_class, st.pclass);
	VATTR_RETURN(vap, va_document_id, st.docid);
	VATTR_RETURN(vap, va_write_gencount, st.gencount != 0 ? st.gencount : 1);
	VATTR_RETURN(vap, va_parentid, node->n_id == APFS_ROOT_DIR_INO_NUM ? APFS_ROOT_DIR_INO_NUM : st.parent);
	if (VATTR_IS_ACTIVE(vap, va_name) && vap->va_name != NULL && node->n_id != APFS_ROOT_DIR_INO_NUM && st.name[0] != 0) {
		/* (the primary link's: what fsgetpath() of a vnode vfs_vget made needs) */
		strlcpy(vap->va_name, st.name, MAXPATHLEN);
		VATTR_SET_SUPPORTED(vap, va_name);
	}
	return 0;
}

static uint64_t
ns_of(struct timespec ts)
{
	return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static int
apfs_rw_setattr(struct vnop_setattr_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct vnode_attr *vap = ap->a_vap;
	struct apfs_rwnode *node = NODE(vp);
	struct apfs_rwmount *rm = node->n_mount;
	struct apfs_fs_attr a;
	uint32_t mask = 0;
	int error = 0;

	bzero(&a, sizeof(a));
	if (VATTR_IS_ACTIVE(vap, va_data_size)) {
		uint64_t size = (uint64_t)vap->va_data_size, old;

		if (node->n_type == VDIR) {
			return EISDIR;
		}
		if (node->n_type != VREG) {
			return EINVAL;
		}
		error = rw_data_enter(vp, NAMESPACE_HANDLER_TRUNCATE_OP, ap->a_context);
		if (error) {
			return error;
		}
		old = (uint64_t)ubc_getsize(vp);
		if (size < old) {
			/* the pages past the new end go first (their blocks are given back below) */
			(void)ubc_setsize(vp, (off_t)size);
		}
		rw_lock(rm);
		if ((error = rw_may_change(rm, 0)) == 0) {
			rw_begin(rm);
			error = rw_changed(rm, apfs_fs_truncate(&rm->rm_v, node->n_id, size), "truncating");
			map_drop(rm, node);
		}
		rw_unlock(rm);
		if (error == 0 && size > old) {
			(void)ubc_setsize(vp, (off_t)size);
		}
		rw_data_drop(node);
		if (error) {
			return error;
		}
		VATTR_SET_SUPPORTED(vap, va_data_size);
	}
	if (VATTR_IS_ACTIVE(vap, va_mode)) {
		a.mode = (uint16_t)(vap->va_mode & ALLPERMS);
		mask |= APFS_SET_MODE;
		VATTR_SET_SUPPORTED(vap, va_mode);
	}
	if (VATTR_IS_ACTIVE(vap, va_uid)) {
		a.owner = vap->va_uid;
		mask |= APFS_SET_OWNER;
		VATTR_SET_SUPPORTED(vap, va_uid);
	}
	if (VATTR_IS_ACTIVE(vap, va_gid)) {
		a.group = vap->va_gid;
		mask |= APFS_SET_GROUP;
		VATTR_SET_SUPPORTED(vap, va_gid);
	}
	if (VATTR_IS_ACTIVE(vap, va_flags)) {
		/* The FPFS ioctls own the dataless and compression bits. */
		a.bsd_flags = vap->va_flags & ~(uint32_t)(UF_COMPRESSED | SF_DATALESS);
		mask |= APFS_SET_FLAGS;
		VATTR_SET_SUPPORTED(vap, va_flags);
	}
	if (VATTR_IS_ACTIVE(vap, va_dataprotect_class)) {
		a.pclass = vap->va_dataprotect_class;
		mask |= APFS_SET_PCLASS;
		VATTR_SET_SUPPORTED(vap, va_dataprotect_class);
	}
	if (VATTR_IS_ACTIVE(vap, va_create_time)) {
		a.btime = ns_of(vap->va_create_time);
		mask |= APFS_SET_BTIME;
		VATTR_SET_SUPPORTED(vap, va_create_time);
	}
	if (VATTR_IS_ACTIVE(vap, va_access_time)) {
		a.atime = ns_of(vap->va_access_time);
		mask |= APFS_SET_ATIME;
		VATTR_SET_SUPPORTED(vap, va_access_time);
	}
	if (VATTR_IS_ACTIVE(vap, va_modify_time)) {
		a.mtime = ns_of(vap->va_modify_time);
		mask |= APFS_SET_MTIME;
		VATTR_SET_SUPPORTED(vap, va_modify_time);
	}
	if (VATTR_IS_ACTIVE(vap, va_change_time)) {
		a.ctime = ns_of(vap->va_change_time);
		mask |= APFS_SET_CTIME;
		VATTR_SET_SUPPORTED(vap, va_change_time);
	}
	if (mask == 0) {
		return 0;
	}
	rw_lock(rm);
	if ((error = rw_may_change(rm, 0)) == 0 && (error = (node->n_gone ? ENOENT : 0)) == 0) {
		rw_begin(rm);
		if ((mask & APFS_SET_FLAGS) && (a.bsd_flags & UF_TRACKED)) {
			struct apfs_fs_inode st;

			/* tracked: a document ID for good, if it has none yet */
			if (apfs_fs_stat(&rm->rm_v, node->n_id, &st) == 0 && st.docid == 0) {
				a.docid = rw_new_docid(rm);
				mask |= APFS_SET_DOCID;
			}
		}
		error = rw_changed(rm, apfs_fs_setattr(&rm->rm_v, node->n_id, mask, &a), "changing attributes");
	}
	rw_unlock(rm);
	return error;
}

/* ---- contents ---- */

/*
 * A page may straddle local and missing blocks. Keep dataless reads out of
 * UBC so neither a speculative read nor a VM page can cache a missing block.
 */
static int
rw_read_data(vnode_t vp, struct uio *uio, int ioflag, vfs_context_t ctx)
{
	struct apfs_rwnode *node = NODE(vp);
	struct apfs_rwmount *rm = node->n_mount;
	const user_ssize_t initial = uio_resid(uio);
	const size_t capacity = MIN((uint64_t)initial, 64 * 1024);
	const uint32_t alignment = MAX((uint32_t)PAGE_SIZE, rm->rm_w.bs);
	uint8_t *buf = NULL;
	uint64_t resolved = UINT64_MAX, resolved_len = 0;
	int error = 0;

	while (uio_resid(uio) != 0) {
		uint64_t off = (uint64_t)uio_offset(uio), got = 0, gap = 0, len = 0;
		uint32_t state;
		bool recheck;

		if ((error = rw_data_hold(node, &state)) != 0) {
			break;
		}
		if (!(state & RW_DATALESS)) {
			error = cluster_read(vp, uio, ubc_getsize(vp), ioflag);
			rw_data_drop(node);
			break;
		}
		if (buf == NULL) {
			buf = kalloc_data(capacity, Z_WAITOK);
			if (buf == NULL) {
				rw_data_drop(node);
				return ENOMEM;
			}
		}
		rw_lock_shared(rm);
		error = rm->rm_broken ? EIO : (node->n_gone || node->n_orphan) ? ESTALE :
		    apfs_fs_read(&rm->rm_v, node->n_id, off, buf, MIN(capacity, (uint64_t)uio_resid(uio)), &got);
		if (error == ENODATA) {
			error = apfs_fs_dataless_gap(&rm->rm_v, node->n_id, off, (uint64_t)uio_resid(uio),
			    alignment, &gap, &len);
		}
		rw_unlock_shared(rm);
		rw_data_drop(node);
		if (error != 0) {
			break;
		}
		if (got != 0) {
			if ((error = uiomove((caddr_t)buf, (int)got, uio)) != 0) {
				break;
			}
			continue;
		}
		if (len == 0) {
			break; /* EOF */
		}
		if (gap == resolved && len == resolved_len) {
			error = ENODATA;
			break;
		}
		error = vfs_context_dataless_materialization_is_prevented(ctx);
		if (error != 0) {
			error = error == EJUSTRETURN ? EBADF : error;
			break;
		}
		error = rw_resolve_data(vp, NAMESPACE_HANDLER_READ_OP, (off_t)gap, (off_t)len, &recheck);
		if (error) {
			break;
		}
		if (!recheck) {
			resolved = gap;
			resolved_len = len;
		}
	}
	if (buf != NULL) {
		kfree_data(buf, capacity);
	}
	return uio_resid(uio) == initial ? error : 0;
}

static int
apfs_rw_read(struct vnop_read_args *ap)
{
	vnode_t vp = ap->a_vp;

	if (vnode_isdir(vp)) {
		return EISDIR;
	}
	if (!vnode_isreg(vp) || uio_offset(ap->a_uio) < 0) {
		return EINVAL;
	}
	if (uio_resid(ap->a_uio) == 0) {
		return 0;
	}
	return rw_read_data(vp, ap->a_uio, ap->a_ioflag, ap->a_context);
}

/* The mount lock is held; a writer must revoke reclaim eligibility before exposing new contents. */
static int
rw_invalidate_purgeable(struct apfs_rwnode *node)
{
	struct apfs_rwmount *rm = node->n_mount;
	bool changed;
	int error;

	if (node->n_gone || node->n_orphan) {
		return 0;
	}
	rw_begin(rm);
	error = apfs_fs_invalidate_purgeable(&rm->rm_v, node->n_id, &changed);
	return error || changed ? rw_changed(rm, error, "invalidating purgeable contents") : 0;
}

static int
apfs_rw_write(struct vnop_write_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct uio *uio = ap->a_uio;
	struct apfs_rwnode *node = NODE(vp);
	struct apfs_rwmount *rm = node->n_mount;
	off_t size, off, end;
	int lflag, error;

	if (vnode_isdir(vp)) {
		return EISDIR;
	}
	if (!vnode_isreg(vp) || uio_offset(uio) < 0) {
		return EINVAL;
	}
	if (uio_resid(uio) == 0) {
		return 0;
	}
	error = rw_data_enter(vp, NAMESPACE_HANDLER_WRITE_OP, ap->a_context);
	if (error != 0) {
		return error;
	}
	rw_lock(rm);
	error = rm->rm_broken ? EROFS : (node->n_gone ? ENOENT : 0);
	if (error == 0 && apfs_w_space(&rm->rm_w) < APFS_RW_RESERVE + (uint64_t)uio_resid(uio) / 4096 + 1) {
		error = rw_may_change(rm, (uint64_t)uio_resid(uio) / 4096 + 1);
	}
	if (error == 0 && !(os_atomic_load(&node->n_data_state, relaxed) & RW_DATALESS)) {
		error = rw_invalidate_purgeable(node);
	}
	rw_unlock(rm);
	if (error) {
		rw_data_drop(node);
		return error;
	}
	size = ubc_getsize(vp);
	if (ap->a_ioflag & IO_APPEND) {
		uio_setoffset(uio, size);
	}
	off = uio_offset(uio);
	end = off + uio_resid(uio);
	lflag = ap->a_ioflag & ~(IO_TAILZEROFILL | IO_HEADZEROFILL | IO_NOZEROVALID | IO_NOZERODIRTY);
	if (off > size) {
		lflag |= IO_HEADZEROFILL;       /* (from the old end to where the write begins: zeroes) */
	}
	{
		uint64_t t0 = mach_absolute_time();

		error = cluster_write(vp, uio, size, MAX(size, end), size, (off_t)0, lflag);
		rm->rm_t_cwrite += rw_us(t0);
	}
	end = uio_offset(uio);
	if (end > size) {
		(void)ubc_setsize(vp, end);
	}
	if (uio_offset(uio) > off) {
		os_atomic_add(&node->n_write_bytes, (uint64_t)(end - off), relaxed);
		int e;

		uint64_t t0;

		rw_lock(rm);
		t0 = mach_absolute_time();
		rw_begin(rm);
		e = rw_changed(rm, apfs_fs_written(&rm->rm_v, node->n_id, (uint64_t)MAX(size, end)), "a write's length and time");
		rm->rm_t_wmeta += rw_us(t0);
		rm->rm_n_wmeta++;
		rw_unlock(rm);
		if (error == 0) {
			error = e;
		}
	}
	if (error == 0 && (ap->a_ioflag & IO_SYNC)) {
		error = cluster_push(vp, IO_SYNC);
	}
	rw_data_drop(node);
	return error;
}

/*
 * Where the bytes at A_FOFFSET are: from the node's cache when it knows (no lock), else from the tree, under the
 * mount's lock -- a write's blocks allocated there, as they are first written.
 */
static int
rw_map(struct apfs_rwmount *rm, struct apfs_rwnode *node, uint64_t lblk, uint64_t want, bool write, uint64_t *p,
    uint64_t *run)
{
	uint64_t t0;
	int error;

	if (map_find(rm, node, lblk, p, run) && (*p != 0 || !write)) {
		*run = MIN(*run, want);
		return 0;
	}
	if (write) {
		rw_lock(rm);
		t0 = mach_absolute_time();
		error = rm->rm_broken ? EROFS : 0;
		if (error == 0) {
			rw_begin(rm);
			error = rw_changed(rm, apfs_fs_map(&rm->rm_v, node->n_id, lblk, want, true, p, run), "allocating blocks");
		}
	} else {
		rw_lock_shared(rm);
		t0 = mach_absolute_time();
		error = apfs_fs_map(&rm->rm_v, node->n_id, lblk, want, false, p, run);
	}
	if (error == 0) {
		map_put(rm, node, lblk, *p, *run);
	}
	os_atomic_add(&rm->rm_t_map, rw_us(t0), relaxed);
	os_atomic_inc(&rm->rm_n_map, relaxed);
	if (write) {
		rw_unlock(rm);
	} else {
		rw_unlock_shared(rm);
	}
	return error;
}

static int
apfs_rw_blockmap(struct vnop_blockmap_args *ap)
{
	struct apfs_rwnode *node = NODE(ap->a_vp);
	struct apfs_rwmount *rm = node->n_mount;
	const uint32_t bs = 4096;
	uint64_t lblk = (uint64_t)ap->a_foffset / bs, in = (uint64_t)ap->a_foffset % bs, want, p = 0, run = 0;
	int error;

	if (ap->a_poff != NULL) {
		*(int *)ap->a_poff = 0;
	}
	if (ap->a_foffset < 0) {
		return EINVAL;
	}
	want = (in + ap->a_size + bs - 1) / bs;
	if (want == 0) {
		want = 1;
	}
	if ((error = rw_map(rm, node, lblk, want, (ap->a_flags & VNODE_WRITE) != 0, &p, &run)) != 0) {
		return error;
	}
	*ap->a_bpn = p == 0 ? (daddr64_t)-1 : (daddr64_t)(p * (bs / rm->rm_devblock) + in / rm->rm_devblock);
	if (ap->a_run != NULL) {
		*ap->a_run = (size_t)MIN((uint64_t)ap->a_size, run * bs - in);
	}
	return 0;
}

static int
apfs_rw_strategy(struct vnop_strategy_args *ap)
{
	struct apfs_rwnode *node = NODE(buf_vnode(ap->a_bp));

	/* Sample every 8 MiB of submitted file writes. Direct checkpoint I/O
	 * goes to the device vnode and is counted separately in rw_dev_write. */
	if (!(buf_flags(ap->a_bp) & B_READ)) {
		uint64_t size = buf_count(ap->a_bp);
		uint64_t bytes = os_atomic_add(&node->n_file_bytes, size, relaxed);
		uint64_t total = os_atomic_add(&node->n_mount->rm_file_bytes, size, relaxed);
		if ((total >> 23) != ((total - size) >> 23)) {
			const char *writer = os_atomic_load(&node->n_writer_state, acquire) == 2 ? node->n_first_writer : "unknown";
			hakios_tl("ace6-ufs: file sample=%llu ino=%llu vid=%u logical=%llu submitted=%llu opener=%s\n",
			    (unsigned long long)(total >> 23), (unsigned long long)node->n_id, node->n_vid,
			    (unsigned long long)os_atomic_load(&node->n_write_bytes, relaxed), (unsigned long long)bytes, writer);
		}
	}

	/* (buf_strategy takes the arguments, not the buffer: it maps the logical block with VNOP_BLOCKMAP if need be) */
	uint64_t t0 = mach_absolute_time();
#if defined(ACE6_FULL_PERFORMANCE)
	vnode_t devvp = node->n_mount->rm_devvp;
	int error = vnode_get(devvp);
	if (error != 0) {
		buf_seterror(ap->a_bp, error);
		buf_biodone(ap->a_bp);
		return error;
	}
	error = buf_strategy(devvp, ap);
	vnode_put(devvp);
#else /* Ace 6 build profile */
	int error = buf_strategy(node->n_mount->rm_devvp, ap);
#endif /* Ace 6 build profile */

	node->n_mount->rm_t_strategy += rw_us(t0);
	node->n_mount->rm_n_strategy++;
	return error;
}

static int
apfs_rw_pagein(struct vnop_pagein_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct apfs_rwnode *node = NODE(vp);
	uint32_t state;
	int error = vnode_isreg(vp) ? rw_data_hold(node, &state) : EINVAL;

	if (error == 0) {
		/* Pager callbacks cannot wait on userspace. mmap checks before entering VM. */
		if (!(state & RW_DATALESS)) {
			error = cluster_pagein(vp, ap->a_pl, ap->a_pl_offset, ap->a_f_offset, (int)ap->a_size,
			    ubc_getsize(vp), ap->a_flags);
			rw_data_drop(node);
			return error;
		}
		rw_data_drop(node);
		error = ENODATA;
	}
	if (!(ap->a_flags & UPL_NOCOMMIT) && ap->a_pl != NULL) {
		ubc_upl_abort_range(ap->a_pl, ap->a_pl_offset, (upl_size_t)ap->a_size, UPL_ABORT_ERROR | UPL_ABORT_FREE_ON_EMPTY);
	}
	return error;
}

/* Updates through a writable mapping do not go through VNOP_WRITE. */
static int
rw_note_pageout(struct apfs_rwmount *rm, struct apfs_rwnode *node)
{
	bool changed;
	int error;

	if (!rm->rm_v.dir_stats_active || node->n_gone || node->n_orphan) {
		return 0;
	}
	if (rm->rm_broken) {
		return EROFS;
	}
	rw_begin(rm);
	error = apfs_fs_note_file_write(&rm->rm_v, node->n_id, &changed);
	return error || changed ? rw_changed(rm, error, "noting a mapped write") : 0;
}

static int
apfs_rw_pageout(struct vnop_pageout_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct apfs_rwnode *node = NODE(vp);
	struct apfs_rwmount *rm = node->n_mount;
	off_t filesize = ubc_getsize(vp);
	int error;

	if (!vnode_isreg(vp) || ap->a_pl == NULL) {
		if (!(ap->a_flags & UPL_NOCOMMIT) && ap->a_pl != NULL) {
			ubc_upl_abort_range(ap->a_pl, ap->a_pl_offset, (upl_size_t)ap->a_size, UPL_ABORT_FREE_ON_EMPTY);
		}
		return EINVAL;
	}
	/*
	 * The pageout daemon does not wait for the mount's lock: its holder may be waiting for memory. It takes it if it
	 * is free, gives the pages their blocks (into the node's cache, where VNOP_BLOCKMAP under cluster_pageout finds
	 * them), and lets it go before the I/O; if the lock is held the pages stay dirty for another round. Anybody
	 * else just goes on: VNOP_BLOCKMAP takes the lock as it needs it -- never across the I/O.
	 */
	if (hakios_vm_privileged()) {
		const uint64_t bs = 4096;
		uint64_t first = (uint64_t)ap->a_f_offset / bs, end;

		error = 0;

		end = (uint64_t)MIN((off_t)(ap->a_f_offset + ap->a_size), filesize);
		end = (end + bs - 1) / bs;
		if (!lck_rw_try_lock(&rm->rm_lock, LCK_RW_TYPE_EXCLUSIVE)) {
			if (!(ap->a_flags & UPL_NOCOMMIT)) {
				ubc_upl_abort_range(ap->a_pl, ap->a_pl_offset, (upl_size_t)ap->a_size, UPL_ABORT_FREE_ON_EMPTY);
			}
			return EAGAIN;
		}
		rw_hold_begin(rm, "apfs_rw_pageout");
		for (uint64_t b = first; b < end && error == 0;) {
			uint64_t p, run;

			rw_begin(rm);
			error = rm->rm_broken ? EROFS :
			    rw_changed(rm, apfs_fs_map(&rm->rm_v, node->n_id, b, end - b, true, &p, &run), "allocating blocks");
			if (error == 0) {
				map_put(rm, node, b, p, run);
				b += run;
			}
		}
		if (error == 0 && first < end) {
			error = rw_note_pageout(rm, node);
		}
		rw_unlock(rm);
	} else {
		rw_lock(rm);
		error = ap->a_f_offset < filesize ? rw_note_pageout(rm, node) : 0;
		rw_unlock(rm);
	}
	if (error != 0) {
		if (!(ap->a_flags & UPL_NOCOMMIT)) {
			ubc_upl_abort_range(ap->a_pl, ap->a_pl_offset, (upl_size_t)ap->a_size,
			    UPL_ABORT_ERROR | UPL_ABORT_FREE_ON_EMPTY);
		}
		return error;
	}
	return cluster_pageout(vp, ap->a_pl, ap->a_pl_offset, ap->a_f_offset, (int)ap->a_size, filesize, ap->a_flags);
}

static int
apfs_rw_fsync(struct vnop_fsync_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct apfs_rwmount *rm = NODE(vp)->n_mount;

	if (vnode_isreg(vp)) {
		(void)cluster_push(vp, IO_SYNC);
	}
	/*
	 * fsync(2): the transaction committed. Not when the vnode is on its way out -- vclean asks every vnode it
	 * recycles, and a commit for each was a commit for every file removed: its pages are on the device now, its
	 * metadata goes with the next commit.
	 */
	if (ap->a_waitfor == MNT_WAIT && !vnode_isrecycled(vp) && !NODE(vp)->n_gone) {
		rm->rm_fsyncs++;
		return rw_commit(rm, false);
	}
	return 0;
}

static int
apfs_rw_mmap_check(struct vnop_mmap_check_args *ap)
{
	int error = rw_data_enter(ap->a_vp, NAMESPACE_HANDLER_READ_OP, ap->a_context);

	if (error == 0) {
		struct apfs_rwnode *node = NODE(ap->a_vp);

		struct apfs_rwmount *rm = node->n_mount;

		/* A mapping may become writable. VM installs it after this callback. */
		if (!(os_atomic_load(&node->n_data_state, relaxed) & RW_DATALESS) && !vfs_isrdonly(rm->rm_mp)) {
			rw_lock(rm);
			if (!rm->rm_broken) {
				error = rw_invalidate_purgeable(node);
			}
			rw_unlock(rm);
		}
		if (error == 0) {
			os_atomic_or(&node->n_data_state, RW_DATA_MAP_SEEN, relaxed);
		}
		rw_data_drop(node);
	}
	return error;
}

static int
apfs_rw_mmap(__unused struct vnop_mmap_args *ap)
{
	return 0;
}

static int
apfs_rw_mnomap(__unused struct vnop_mnomap_args *ap)
{
	return 0;
}

/* ---- directories, links ---- */

struct rd_out {
	char    *buf;
	size_t   used, room;
	uint64_t next;          /* the cookie after the last entry given */
	int      count;
	bool     full;
};

#define RW_DIRSIZ(namlen)    ((sizeof(struct dirent) - (MAXNAMLEN + 1)) + (((namlen) + 1 + 3) & ~3))

static int
rd_put(struct rd_out *ro, uint64_t ino, uint8_t type, const char *name, size_t len)
{
	struct dirent d;

	bzero(&d, sizeof(d));
	d.d_fileno = (ino_t)ino;
	d.d_type = type;
	d.d_namlen = (uint8_t)len;
	d.d_reclen = (uint16_t)RW_DIRSIZ(len);
	if (ro->used + d.d_reclen > ro->room) {
		ro->full = true;
		return 1;
	}
	memcpy(d.d_name, name, len);
	memcpy(ro->buf + ro->used, &d, d.d_reclen);
	ro->used += d.d_reclen;
	ro->count++;
	return 0;
}

static int
rd_entry(void *ctx, const char *name, size_t len, uint64_t id, uint8_t dtype, uint64_t next)
{
	struct rd_out *ro = ctx;

	if (len > MAXNAMLEN || rd_put(ro, id, dtype, name, len) != 0) {
		return 1;
	}
	ro->next = next;
	return 0;
}

/* Classic directory entries; the offset is a cookie: 0 ".", 1 "..", then where in the tree the next entry is */
static int
apfs_rw_readdir(struct vnop_readdir_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct uio *uio = ap->a_uio;
	struct apfs_rwnode *dir = NODE(vp);
	struct apfs_rwmount *rm = dir->n_mount;
	struct rd_out ro = { .room = (size_t)MIN((user_ssize_t)PAGE_SIZE, uio_resid(uio)) };
	uint64_t cookie = (uint64_t)uio_offset(uio);
	struct apfs_fs_inode st;
	bool eof = false;
	int error = 0;

	if (ap->a_flags & (VNODE_READDIR_EXTENDED | VNODE_READDIR_REQSEEKOFF)) {
		return EINVAL;
	}
	if (dir->n_type != VDIR) {
		return ENOTDIR;
	}
	if (uio_offset(uio) < 0) {
		return EINVAL;
	}
	ro.buf = kalloc_data(PAGE_SIZE, Z_WAITOK | Z_NOFAIL);
	error = rw_dir_read_lock(vp, ap->a_context, NAMESPACE_HANDLER_READ_OP, NULL);
	if (error != 0) {
		kfree_data(ro.buf, PAGE_SIZE);
		return error;
	}
	error = apfs_fs_stat(&rm->rm_v, dir->n_id, &st);
	if (error == 0 && cookie == 0) {
		if (rd_put(&ro, dir->n_id, DT_DIR, ".", 1) == 0) {
			cookie = 1;
		}
	}
	if (error == 0 && cookie == 1 && !ro.full) {
		if (rd_put(&ro, dir->n_id == APFS_ROOT_DIR_INO_NUM ? dir->n_id : st.parent, DT_DIR, "..", 2) == 0) {
			cookie = APFS_COOKIE_FIRST;
		}
	}
	ro.next = cookie;
	if (error == 0 && !ro.full) {
		error = apfs_fs_readdir(&rm->rm_v, dir->n_id, cookie, rd_entry, &ro);
		if (error == 1) {
			error = 0;
		} else if (error == 0) {
			eof = true;
			ro.next = APFS_COOKIE_END;
		}
	}
	rw_unlock_shared(rm);
	if (error == 0 && ro.used) {
		error = uiomove(ro.buf, (int)ro.used, uio);
	}
	kfree_data(ro.buf, PAGE_SIZE);
	if (!error) {
		uio_setoffset(uio, (off_t)ro.next);
		if (ap->a_eofflag) {
			*ap->a_eofflag = eof;
		}
		if (ap->a_numdirent) {
			*ap->a_numdirent = ro.count;
		}
	}
	return error;
}

static int
apfs_rw_readlink(struct vnop_readlink_args *ap)
{
	struct apfs_rwnode *node = NODE(ap->a_vp);
	struct apfs_rwmount *rm = node->n_mount;
	char *t;
	uint32_t len = 0;
	int error;

	if (node->n_type != VLNK) {
		return EINVAL;
	}
	t = kalloc_data(MAXPATHLEN, Z_WAITOK | Z_NOFAIL);
	rw_lock_shared(rm);
	error = apfs_fs_readlink(&rm->rm_v, node->n_id, t, MAXPATHLEN, &len);
	rw_unlock_shared(rm);
	if (error == 0) {
		error = uiomove(t, (int)len, ap->a_uio);
	}
	kfree_data(t, MAXPATHLEN);
	return error;
}

/* ---- ioctls ---- */

/*
 * SPOTLIGHT_IOC_GET_MOUNT_TIME / _GET_LAST_MTIME: fseventsd's. RAMFSIOC_GET/SET_DOCID and _GENCOUNT: a file's
 * document ID and write generation, read and put back by var_store (the memory filesystem's numbers, kept: what
 * moves the data volume from its archive into this volume uses them). F_FULLFSYNC and F_BARRIERFSYNC: a commit.
 */
struct rw_apfs_dir_stats {
	uint64_t flags;
	uint64_t reserved;
	struct apfs_fs_dir_stats stats;
};
_Static_assert(sizeof(struct rw_apfs_dir_stats) == 40, "23G90 GET_DIR_STATS ABI");
_Static_assert(__builtin_offsetof(struct rw_apfs_dir_stats, stats.entries) == 0x10, "23G90 count offset");
_Static_assert(__builtin_offsetof(struct rw_apfs_dir_stats, stats.bytes) == 0x18, "23G90 size offset");
_Static_assert(__builtin_offsetof(struct rw_apfs_dir_stats, stats.generation) == 0x20, "23G90 generation offset");

struct rw_apfs_dataless_req {
	uint64_t address;
	uint64_t length;
};
struct rw_apfs_share_range {
	int32_t source_fd;
	uint32_t reserved;
	uint64_t source_offset, target_offset, length;
};

_Static_assert(sizeof(struct rw_apfs_share_range) == 32, "23G90 share-range ioctl ABI");
#define RW_APFSIOC_SHARE_RANGE _IOW('J', 76, struct rw_apfs_share_range)

_Static_assert(sizeof(struct rw_apfs_dataless_req) == 16, "23G90 dataless ioctl ABI");

#define RW_APFSIOC_SET_DATALESS         _IOW('J', 57, struct rw_apfs_dataless_req)
#define RW_APFSIOC_UNSET_DATALESS       _IOW('J', 122, uint32_t)
#define RW_APFSIOC_MAINTAIN_DIR_STATS   _IOW('J', 2, uint64_t)
#define RW_APFSIOC_GET_DIR_STATS        _IOWR('J', 32, struct rw_apfs_dir_stats)
struct rw_apfs_purge_mark {
	uint64_t flags, sync_root, reserved;
};

struct rw_apfs_purge_file {
	uint32_t flags, reason;
	uint64_t reserved[2], bytes;
};

struct rw_apfs_purge_info {
	uint64_t flags, directory_flags, reserved, uid, sync_root, reserved2;
};

struct rw_apfs_purge_flags_ext {
	uint64_t flags, reserved;
};

struct rw_apfs_purge_timed {
	uint64_t flags, sync_root, options, reserved, start_ns, reserved2;
};

struct rw_apfs_purge_stats {
	uint64_t options, classes, reserved;
	struct apfs_fs_purge_totals totals;
};

struct rw_apfs_purge_bytes {
	uint32_t level, operation;
	uint64_t options, valid, inode;
	uint64_t reserved[6], bytes, trailing[23];
};

_Static_assert(sizeof(struct rw_apfs_purge_timed) == 48, "23G90 timed purgeable ABI");
_Static_assert(__builtin_offsetof(struct rw_apfs_purge_timed, start_ns) == 0x20, "23G90 purge start");
_Static_assert(sizeof(struct rw_apfs_purge_stats) == 232, "23G90 volume purgeable stats ABI");
_Static_assert(__builtin_offsetof(struct rw_apfs_purge_stats, totals.count) == 0x18, "23G90 purgeable count");
_Static_assert(__builtin_offsetof(struct rw_apfs_purge_stats, totals.bytes) == 0x80, "23G90 purgeable bytes");
_Static_assert(sizeof(struct rw_apfs_purge_bytes) == 272, "23G90 path purgeable bytes ABI");
_Static_assert(__builtin_offsetof(struct rw_apfs_purge_bytes, bytes) == 0x50, "23G90 path purgeable total");

_Static_assert(sizeof(struct rw_apfs_purge_mark) == 24, "23G90 mark purgeable ABI");
_Static_assert(sizeof(struct rw_apfs_purge_file) == 32, "23G90 purge file ABI");
_Static_assert(__builtin_offsetof(struct rw_apfs_purge_file, bytes) == 0x18, "23G90 purge bytes");
_Static_assert(sizeof(struct rw_apfs_purge_info) == 48, "23G90 purgeable info ABI");
_Static_assert(__builtin_offsetof(struct rw_apfs_purge_info, sync_root) == 0x20, "23G90 purgeable sync root");

#define RW_APFSIOC_MARK_PURGEABLE       _IOWR('J', 68, uint64_t)
#define RW_APFSIOC_GET_PURGE_FLAGS      _IOR('J', 71, uint64_t)
#define RW_APFSIOC_MARK_PURGEABLE_SHORT _IOWR('J', 79, struct rw_apfs_purge_mark)
#define RW_APFSIOC_REVOKE_CHILDREN      _IOWR('J', 94, uint64_t)
#define RW_APFSIOC_PURGE_SINGLE_FILE    _IOWR('J', 95, struct rw_apfs_purge_file)
#define RW_APFSIOC_GET_PURGE_INFO       _IOR('J', 109, struct rw_apfs_purge_info)
#define RW_APFSIOC_MARK_PURGEABLE_TIMED  _IOWR('J', 111, struct rw_apfs_purge_timed)
#define RW_APFSIOC_GET_PURGE_STATS       _IOWR('J', 112, struct rw_apfs_purge_stats)
#define RW_APFSIOC_QUERY_PURGE_BYTES     _IOWR('J', 113, struct rw_apfs_purge_bytes)
#define RW_APFSIOC_GET_PURGE_FLAGS_EXT  _IOR('J', 123, struct rw_apfs_purge_flags_ext)
#define RW_APFSIOC_SYNC_ROOT_GET_FLAG   _IOR('J', 72, uint32_t)
#define RW_APFSIOC_SYNC_ROOT_SET_FLAG   _IOW('J', 72, uint32_t)
#define RW_APFSIOC_GET_SYNC_ROOT_ID     _IOR('J', 74, uint64_t)
#define RW_APFSIOC_GET_SYNC_ROOT        _IOR('J', 115, uint64_t)
#define RAMFSIOC_GET_DOCID              _IOR('r', 1, uint32_t)
#define RAMFSIOC_SET_DOCID              _IOW('r', 2, uint32_t)
#define RAMFSIOC_GET_GENCOUNT           _IOR('r', 3, uint32_t)
#define RAMFSIOC_SET_GENCOUNT           _IOW('r', 4, uint32_t)

static int
rw_authorize_dir_metadata(struct apfs_rwnode *node, vfs_context_t ctx, struct apfs_fs_inode *st)
{
	struct apfs_rwmount *rm = node->n_mount;
	int error = vfs_isrdonly(rm->rm_mp) ? EROFS : rw_may_change(rm, 0);

	if (error == 0) {
		error = node->n_gone ? ENOENT : apfs_fs_stat(&rm->rm_v, node->n_id, st);
	}
	if (error == 0 && !vfs_context_issuser(ctx) && kauth_cred_getuid(vfs_context_ucred(ctx)) != st->owner) {
		error = EPERM;
	}
	if (error == 0 && (st->bsd_flags & (IMMUTABLE | APPEND))) {
		error = EPERM;
	}
	return error;
}

static int
rw_set_sync_root(struct apfs_rwnode *node, vfs_context_t ctx, bool enabled)
{
	struct apfs_rwmount *rm = node->n_mount;
	struct apfs_fs_inode st;
	bool changed;
	int error;

	if (node->n_type != VDIR) {
		return ENOTDIR;
	}
	rw_lock(rm);
	error = rw_authorize_dir_metadata(node, ctx, &st);
	if (error == 0 && ((st.internal_flags & APFS_INODE_IS_SYNC_ROOT) != 0) != enabled) {
		rw_begin(rm);
		error = apfs_fs_set_sync_root(&rm->rm_v, node->n_id, enabled, &changed);
		if (error || changed) {
			error = rw_changed(rm, error, "setting a sync root");
		}
	}
	rw_unlock(rm);
	return error;
}

static int
rw_enable_dir_stats(struct apfs_rwnode *node, vfs_context_t ctx)
{
	struct apfs_rwmount *rm = node->n_mount;
	struct apfs_fs_inode st;
	bool changed;
	int error;

	if (node->n_type != VDIR) {
		return EINVAL;
	}
	rw_lock(rm);
	error = rw_authorize_dir_metadata(node, ctx, &st);
	if (error == 0) {
		rw_begin(rm);
		error = apfs_fs_enable_dir_stats(&rm->rm_v, node->n_id, &changed);
		if (error || changed) {
			error = rw_changed(rm, error, "enabling directory statistics");
		}
	}
	rw_unlock(rm);
	return error;
}

static int
rw_change_dataless(vnode_t vp, vfs_context_t ctx, const struct rw_apfs_dataless_req *req)
{
	struct apfs_rwnode *node = NODE(vp);
	struct apfs_rwmount *rm = node->n_mount;
	struct apfs_fs_inode st;
	void *payload = NULL;
	uint32_t state = 0;
	bool regular = node->n_type == VREG;
	bool changed = false;
	int error;

	if (vfs_isrdonly(rm->rm_mp)) {
		return EROFS;
	}
	if (!IOTaskHasEntitlement(vfs_context_task(ctx), "com.apple.private.vfs.dataless-manipulation")) {
		return EPERM;
	}
	if (!regular && node->n_type != VDIR) {
		return EINVAL;
	}
	if ((error = vnode_authorize(vp, NULLVP, KAUTH_VNODE_WRITE_DATA, ctx)) != 0) {
		return error;
	}
	if (req != NULL) {
		if (req->address == 0 || req->length < sizeof(struct apfs_decmpfs_disk_header) ||
		    req->length > APFS_DATALESS_MAX_ATTR) {
			return EINVAL;
		}
		payload = kalloc_data(req->length, Z_WAITOK);
		if (payload == NULL) {
			return ENOMEM;
		}
		if ((error = copyin((user_addr_t)req->address, payload, req->length)) != 0) {
			goto out;
		}
	}

	if (regular) {
		if ((error = rw_data_transition_start(node, &state)) != 0) {
			goto out;
		}
		/* Flush the in-place stream before publishing UNSET. */
		if (payload != NULL && !(state & RW_DATALESS) &&
		    ((state & RW_DATA_MAP_SEEN) || ubc_getsize(vp) != 0 || ubc_is_mapped(vp, NULL))) {
			error = EBUSY;
			goto end_transition;
		}
		if (payload == NULL && (state & RW_DATALESS) && ubc_getsize(vp) != 0) {
			error = ubc_msync(vp, 0, ubc_getsize(vp), NULL, UBC_PUSHDIRTY | UBC_SYNC);
			if (error) {
				goto end_transition;
			}
		}
	}
	rw_lock(rm);
	if ((error = rw_may_change(rm, 0)) == 0) {
		error = node->n_gone || node->n_orphan ? ENOENT : apfs_fs_stat(&rm->rm_v, node->n_id, &st);
	}
	if (error == 0 && (st.bsd_flags & (IMMUTABLE | APPEND))) {
		error = EPERM;
	}
	if (error == 0) {
		rw_begin(rm);
		error = payload != NULL ? apfs_fs_set_dataless(&rm->rm_v, node->n_id, payload, (uint32_t)req->length, &changed) :
		    apfs_fs_unset_dataless(&rm->rm_v, node->n_id, &changed);
		if (changed) {
			state = (state & RW_DATA_MAP_SEEN) | (payload != NULL ? RW_DATALESS : 0);
			if (regular) {
				map_drop(rm, node);
			} else {
				node->n_dir_dataless_epoch++;
				os_atomic_store(&node->n_data_state, state, release);
			}
			rw_mark_dirty(rm);
		} else if (error == EIO) {
			error = rw_changed(rm, error, "changing dataless state");
		}
	}
	rw_unlock(rm);
end_transition:
	if (regular) {
		if (changed && payload == NULL) {
			(void)ubc_setsize(vp, (off_t)st.size);
		}
		os_atomic_store(&node->n_data_state, state, release);
	} else if (changed) {
		cache_purge_negatives(vp);
	}
out:
	if (payload != NULL) {
		kfree_data(payload, req->length);
	}
	return error;
}

static int
apfs_rw_exchange(struct vnop_exchange_args *ap)
{
	vnode_t fvp = ap->a_fvp, tvp = ap->a_tvp;
	struct apfs_rwnode *src = NODE(fvp), *dst = NODE(tvp);
	struct apfs_rwmount *rm = src->n_mount;
	struct apfs_fs_inode from, to;
	uint32_t src_state, dst_state;
	uint64_t size = 0;
	off_t old_size;
	int error;

	/* XNU's F_MOVEDATAEXTENTS already checked privilege and write access to both vnodes. */
	if (ap->a_options != FSOPT_EXCHANGE_DATA_ONLY || src == dst || rm != dst->n_mount ||
	    src->n_type != VREG || dst->n_type != VREG) {
		return ENOTSUP;
	}
	if (vfs_isrdonly(rm->rm_mp)) {
		return EROFS;
	}
	if ((error = rw_data_transition_start(src, &src_state)) != 0) {
		return error;
	}
	if ((error = rw_data_transition_start(dst, &dst_state)) != 0) {
		goto release_src;
	}
	old_size = ubc_getsize(fvp);
	if ((src_state & RW_DATALESS) || !(dst_state & RW_DATALESS)) {
		error = ENOTSUP;
		goto release_dst;
	}
	if (((src_state | dst_state) & RW_DATA_MAP_SEEN) || ubc_is_mapped(fvp, NULL) ||
	    ubc_is_mapped(tvp, NULL) || ubc_getsize(tvp) != 0) {
		error = EBUSY;
		goto release_dst;
	}
	if (old_size != 0) {
		error = ubc_msync(fvp, 0, old_size, NULL, UBC_PUSHDIRTY | UBC_SYNC);
		if (error != 0) {
			goto release_dst;
		}
		error = ubc_setsize_ex(fvp, 0, 0);
		if (error != 0) {
			(void)ubc_setsize(fvp, old_size);
			goto release_dst;
		}
	}
	rw_lock(rm);
	if ((error = rw_may_change(rm, 0)) == 0) {
		error = src->n_gone || dst->n_gone || dst->n_orphan ? ENOENT : apfs_fs_stat(&rm->rm_v, src->n_id, &from);
	}
	if (error == 0) {
		error = apfs_fs_stat(&rm->rm_v, dst->n_id, &to);
	}
	if (error == 0 && ((from.bsd_flags | to.bsd_flags) & (IMMUTABLE | APPEND))) {
		error = EPERM;
	}
	if (error == 0 && from.size != (uint64_t)old_size) {
		error = EBUSY;
	}
	if (error == 0) {
		rw_begin(rm);
		error = apfs_fs_move_dataless(&rm->rm_v, src->n_id, dst->n_id, &size);
		if (error == 0) {
			map_drop(rm, src);
			map_drop(rm, dst);
			rw_mark_dirty(rm);
		} else if (error == EIO) {
			error = rw_changed(rm, error, "moving dataless content");
		}
	}
	rw_unlock(rm);
	if (error == 0) {
		(void)ubc_setsize(tvp, (off_t)size);
	} else if (old_size != 0) {
		(void)ubc_setsize(fvp, old_size);
	}
release_dst:
	os_atomic_store(&dst->n_data_state, dst_state, release);
release_src:
	os_atomic_store(&src->n_data_state, src_state, release);
	return error;
}

static int
rw_range_target(vnode_t vp, vfs_context_t ctx)
{
	if (vfs_isrdonly(vnode_mount(vp))) {
		return EROFS;
	}
	if (!vnode_isreg(vp)) {
		return EINVAL;
	}
	if (!IOTaskHasEntitlement(vfs_context_task(ctx), "com.apple.private.vfs.dataless-manipulation")) {
		return EPERM;
	}
#if CONFIG_MACF
	int error = mac_vnode_check_write(ctx, vfs_context_ucred(ctx), vp);

	if (error != 0) {
		return error;
	}
#endif
	return vnode_authorize(vp, NULLVP, KAUTH_VNODE_WRITE_DATA, ctx);
}

static int
rw_range_ready(struct apfs_rwnode *node, uint32_t state)
{
	if (!(state & RW_DATALESS)) {
		return ENOTSUP;
	}
	return (state & RW_DATA_MAP_SEEN) || ubc_getsize(node->n_vp) != 0 ||
	       ubc_is_mapped(node->n_vp, NULL) ? EBUSY : 0;
}

/* Check after rw_may_change(), which can let go of the mount lock to commit. */
static int
rw_range_live(struct apfs_rwnode *node, struct apfs_fs_inode *st, uint32_t forbidden)
{
	int error = node->n_gone || node->n_orphan ? ESTALE : apfs_fs_stat(&node->n_mount->rm_v, node->n_id, st);

	return error ? error : (st->bsd_flags & forbidden) ? EPERM : 0;
}

static int
rw_punch_dataless(vnode_t vp, vfs_context_t ctx, const fpunchhole_t *req)
{
	struct apfs_rwnode *node = NODE(vp);
	struct apfs_rwmount *rm = node->n_mount;
	struct apfs_fs_inode st;
	uint32_t state;
	int error;

	if (req == NULL || req->fp_flags != 0 || req->reserved != 0 || req->fp_offset < 0 || req->fp_length <= 0) {
		return EINVAL;
	}
	if (!(os_atomic_load(&node->n_data_state, acquire) & RW_DATALESS)) {
		return ENOTSUP;
	}
	if ((error = rw_range_target(vp, ctx)) != 0 || (error = rw_data_transition_start(node, &state)) != 0) {
		return error;
	}
	if ((error = rw_range_ready(node, state)) == 0) {
		rw_lock(rm);
		if ((error = rw_may_change(rm, 0)) == 0 &&
		    (error = rw_range_live(node, &st, IMMUTABLE | APPEND)) == 0) {
			rw_begin(rm);
			error = apfs_fs_punch_dataless(&rm->rm_v, node->n_id, req->fp_offset, req->fp_length);
			if (error == 0 || error == EIO) {
				map_drop(rm, node);
				error = rw_changed(rm, error, "punching a dataless range");
			}
		}
		rw_unlock(rm);
	}
	os_atomic_store(&node->n_data_state, state, release);
	return error;
}

static int
rw_copy_dataless_range(vnode_t svp, vnode_t dvp, const struct rw_apfs_share_range *req)
{
	struct apfs_rwnode *src = NODE(svp), *dst = NODE(dvp);
	struct apfs_rwmount *rm = dst->n_mount;
	struct apfs_fs_inode from, to;
	uint32_t src_state, dst_state;
	off_t src_size;
	uint32_t alignment = MAX((uint32_t)PAGE_SIZE, rm->rm_w.bs);
	int error;

	if (req->target_offset % alignment != 0) {
		return EINVAL;
	}
	if ((error = rw_data_transition_start(src, &src_state)) != 0) {
		return error;
	}
	if ((error = rw_data_transition_start(dst, &dst_state)) != 0) {
		goto out_src;
	}
	if ((src_state & (RW_DATALESS | RW_DATA_MAP_SEEN)) || ubc_is_mapped(svp, NULL)) {
		error = EBUSY;
		goto out_dst;
	}
	if ((error = rw_range_ready(dst, dst_state)) != 0) {
		goto out_dst;
	}
	src_size = ubc_getsize(svp);
	if (req->source_offset > (uint64_t)src_size || req->length > (uint64_t)src_size - req->source_offset) {
		error = EINVAL;
		goto out_dst;
	}
	if ((error = ubc_msync(svp, 0, src_size, NULL, UBC_PUSHDIRTY | UBC_SYNC)) != 0) {
		goto out_dst;
	}
	rw_lock(rm);
	if ((error = rw_may_change(rm, (req->length + rm->rm_w.bs - 1) / rm->rm_w.bs)) == 0 &&
	    (error = rw_range_live(src, &from, 0)) == 0 &&
	    (error = rw_range_live(dst, &to, IMMUTABLE | APPEND)) == 0) {
		rw_begin(rm);
		error = apfs_fs_share_dataless(&rm->rm_v, src->n_id, dst->n_id,
		    req->source_offset, req->target_offset, req->length);
		if (error == 0 || error == EIO) {
			map_drop(rm, dst);
			error = rw_changed(rm, error, "copying a dataless range");
		}
	}
	rw_unlock(rm);
out_dst:
	os_atomic_store(&dst->n_data_state, dst_state, release);
out_src:
	os_atomic_store(&src->n_data_state, src_state, release);
	return error;
}

static int
rw_range_source(vnode_t vp, vfs_context_t ctx)
{
#if CONFIG_MACF
	int error = mac_vnode_check_read(ctx, vfs_context_ucred(ctx), vp);

	if (error != 0) {
		return error;
	}
#endif
	return vnode_authorize(vp, NULLVP, KAUTH_VNODE_READ_DATA, ctx);
}

static int
rw_share_dataless(vnode_t dvp, vfs_context_t ctx, const struct rw_apfs_share_range *req)
{
	vnode_t svp;
	uint32_t vid;
	int error;

	if (req == NULL || req->reserved != 0 || req->length == 0 || req->length > INT64_MAX ||
	    req->source_offset > INT64_MAX - req->length || req->target_offset > INT64_MAX - req->length ||
	    vfs_context_proc(ctx) != current_proc()) {
		return EINVAL;
	}
	if (!IOTaskHasEntitlement(vfs_context_task(ctx), "com.apple.private.apfs.share-range")) {
		return EPERM;
	}
	if ((error = rw_range_target(dvp, ctx)) != 0 ||
	    (error = file_vnode_ext(req->source_fd, &svp, &vid, FREAD)) != 0) {
		return error;
	}
	if ((error = vnode_getwithvid(svp, vid)) == 0) {
		if (vnode_mount(svp) != vnode_mount(dvp)) {
			error = EXDEV;
		} else if (svp == dvp || !vnode_isreg(svp)) {
			error = EINVAL;
		} else if ((error = rw_range_source(svp, ctx)) == 0) {
			error = rw_copy_dataless_range(svp, dvp, req);
		}
		vnode_put(svp);
	}
	file_drop(req->source_fd);
	return error;
}

static int
rw_seek_data(vnode_t vp, off_t *offset, bool data)
{
	struct apfs_rwnode *node = NODE(vp);
	struct apfs_rwmount *rm = node->n_mount;
	uint32_t state;
	uint64_t off;
	int error;

	if (offset == NULL || *offset < 0 || !vnode_isreg(vp)) {
		return EINVAL;
	}
	if ((error = rw_data_hold(node, &state)) != 0) {
		return error;
	}
	off = (uint64_t)*offset;
	if (!(state & RW_DATALESS) && ubc_getsize(vp) != 0) {
		error = ubc_msync(vp, 0, ubc_getsize(vp), NULL, UBC_PUSHDIRTY | UBC_SYNC);
	}
	if (error == 0) {
		rw_lock_shared(rm);
		error = rm->rm_broken ? EIO : apfs_fs_seek(&rm->rm_v, node->n_id, data, &off);
		rw_unlock_shared(rm);
	}
	rw_data_drop(node);
	if (error == 0) {
		*offset = (off_t)off;
	}
	return error;
}

static int
rw_purgeable_authorize(vnode_t vp, vfs_context_t ctx, bool convert)
{
	if (vfs_isrdonly(vnode_mount(vp))) {
		return EROFS;
	}
	if (convert && !IOTaskHasEntitlement(vfs_context_task(ctx), "com.apple.private.vfs.dataless-manipulation")) {
		return EPERM;
	}
	return vnode_authorize(vp, NULLVP, KAUTH_VNODE_WRITE_DATA, ctx);
}

/* Called with the mount lock held, after any operation that can drop it. */
static int
rw_purgeable_target(struct apfs_rwnode *node, vfs_context_t ctx, struct apfs_fs_inode *st)
{
	int error = node->n_gone || node->n_orphan ? ENOENT : apfs_fs_stat(&node->n_mount->rm_v, node->n_id, st);

	if (error == 0 && ((st->bsd_flags & (IMMUTABLE | APPEND)) ||
	    (kauth_cred_getuid(vfs_context_ucred(ctx)) != st->owner && !vfs_context_issuser(ctx)))) {
		error = EPERM;
	}
	return error;
}

static int
rw_mark_purgeable(vnode_t vp, vfs_context_t ctx, uint64_t flags, uint64_t root, uint64_t start_ns)
{
	struct apfs_rwnode *node = NODE(vp);
	struct apfs_rwmount *rm = node->n_mount;
	struct apfs_fs_inode st;
	bool changed = false;
	bool convert = (flags & APFS_FPFS_PURGE_CONVERT) != 0;
	uint32_t state;
	int error;

	if (node->n_type != VREG) {
		return ENOTSUP;
	}
	if ((error = rw_purgeable_authorize(vp, ctx, convert)) != 0 ||
	    (error = rw_data_transition_start(node, &state)) != 0) {
		return error;
	}
	if (convert && ((state & RW_DATA_MAP_SEEN) || ubc_is_mapped(vp, NULL))) {
		error = EBUSY;
		goto release;
	}
	rw_lock(rm);
	if ((error = rw_may_change(rm, 0)) == 0 && (error = rw_purgeable_target(node, ctx, &st)) == 0) {
		rw_begin(rm);
		error = apfs_fs_mark_purgeable_at(&rm->rm_v, node->n_id, flags, root, start_ns, &changed);
		if (changed || error == EIO) {
			error = rw_changed(rm, error, "changing purgeable state");
		}
	}
	rw_unlock(rm);
release:
	os_atomic_store(&node->n_data_state, state, release);
	return error;
}

static int
rw_query_purgeable(struct apfs_rwnode *node, vfs_context_t ctx, u_long cmd, void *data)
{
	struct apfs_rwmount *rm = node->n_mount;
	struct apfs_fs_purgeable info;
	uint64_t flags, extended;
	int error;

	if (data == NULL) {
		return EINVAL;
	}
	if (cmd == RW_APFSIOC_GET_PURGE_FLAGS_EXT &&
	    !IOTaskHasEntitlement(vfs_context_task(ctx), "com.apple.apfs.spec_telemetry")) {
		return EPERM;
	}
	rw_lock_shared(rm);
	error = node->n_gone || node->n_orphan ? ENOENT : apfs_fs_get_purgeable(&rm->rm_v, node->n_id, &info);
	rw_unlock_shared(rm);
	if (error) {
		return error;
	}
	flags = info.flags & UINT64_C(0xffff);
	if (info.flags != 0 && !(flags & APFS_FPFS_PURGE_CLASSES)) {
		flags |= APFS_FPFS_PURGE_DEFAULT;
	}
	switch (cmd) {
	case RW_APFSIOC_GET_PURGE_FLAGS:
		*(uint64_t *)data = flags;
		break;
	case RW_APFSIOC_GET_PURGE_FLAGS_EXT:
		extended = ((info.flags & APFS_FPFS_PURGE_URGENCY) >> APFS_FPFS_PURGE_URGENCY_SHIFT) << 50;
		*(struct rw_apfs_purge_flags_ext *)data = (struct rw_apfs_purge_flags_ext){ .flags = extended };
		break;
	case RW_APFSIOC_GET_PURGE_INFO:
		*(struct rw_apfs_purge_info *)data = (struct rw_apfs_purge_info){
			.flags = flags, .uid = info.uid, .sync_root = info.sync_root,
		};
		break;
	}
	return 0;
}

static int
rw_evict(vnode_t vp, vfs_context_t ctx, struct rw_apfs_purge_file *req)
{
	struct apfs_rwnode *node = NODE(vp);
	struct apfs_rwmount *rm = node->n_mount;
	struct apfs_fs_inode st;
	uint32_t state;
	off_t size;
	bool changed = false;
	int error;

	if (req == NULL) {
		return EINVAL;
	}
	req->bytes = 0;
	/* The regular-file fpfs_evict call sends an all-zero request. */
	if (req->flags != 0 || req->reason != 0 || req->reserved[0] != 0 || req->reserved[1] != 0 ||
	    node->n_type != VREG) {
		return ENOTSUP;
	}
	if ((error = rw_purgeable_authorize(vp, ctx, true)) != 0 ||
	    (error = rw_data_transition_start(node, &state)) != 0) {
		return error;
	}
	if (state & RW_DATALESS) {
		goto release;
	}
	if ((state & RW_DATA_MAP_SEEN) || ubc_is_mapped(vp, NULL)) {
		error = EBUSY;
		goto release;
	}
	rw_lock_shared(rm);
	if ((error = rw_purgeable_target(node, ctx, &st)) == 0) {
		error = apfs_fs_check_evict(&rm->rm_v, node->n_id, rw_now_ns());
	}
	rw_unlock_shared(rm);
	if (error) {
		goto release;
	}

	/* The transition excludes new I/O and mappings; let UBC call back without the mount lock. */
	size = ubc_getsize(vp);
	if (size != 0) {
		(void)cluster_push_err(vp, IO_SYNC, NULL, NULL, &error);
		if (error == 0) {
			error = ubc_msync(vp, 0, size, NULL, UBC_PUSHDIRTY | UBC_SYNC | UBC_INVALIDATE);
		}
		if (error == 0) {
			error = vnode_waitforwrites(vp, 0, PINOD | PCATCH, 0, "apfs-rw-evict");
		}
		if (error) {
			goto release;
		}
		error = ubc_setsize_ex(vp, 0, 0);
		if (error) {
			goto restore;
		}
	}
	rw_lock(rm);
	if ((error = rw_may_change(rm, 0)) == 0 && (error = rw_purgeable_target(node, ctx, &st)) == 0 &&
	    (st.size != (uint64_t)size || ubc_is_mapped(vp, NULL))) {
		error = EBUSY;
	}
	if (error == 0) {
		rw_begin(rm);
		error = apfs_fs_evict(&rm->rm_v, node->n_id, &req->bytes, &changed);
		if (changed) {
			map_drop(rm, node);
		}
		if (changed || error == EIO) {
			error = rw_changed(rm, error, "evicting local file contents");
		}
	}
	rw_unlock(rm);
restore:
	if (changed) {
		state |= RW_DATALESS;
	} else if (size != 0) {
		(void)ubc_setsize(vp, size);
	}
release:
	os_atomic_store(&node->n_data_state, state, release);
	return error;
}

static int
rw_get_purge_stats(struct apfs_rwnode *node, vfs_context_t ctx, struct rw_apfs_purge_stats *req)
{
	struct apfs_rwmount *rm = node->n_mount;
	uint32_t uid = kauth_cred_getuid(vfs_context_ucred(ctx));
	int error;

	if (req == NULL) {
		return EINVAL;
	}
	/* File Provider requests the per-reason counts and bytes. */
	if (req->options != 4) {
		return ENOTSUP;
	}
	rw_lock_shared(rm);
	error = node->n_gone || node->n_orphan ? ENOENT :
	    apfs_fs_purge_totals(&rm->rm_v, 0, req->classes, uid, rw_now_ns(), &req->totals);
	rw_unlock_shared(rm);
	return error;
}

static int
rw_query_purge_bytes(vnode_t vp, vfs_context_t ctx, struct rw_apfs_purge_bytes *req)
{
	struct apfs_rwnode *node = NODE(vp);
	struct apfs_rwmount *rm = node->n_mount;
	struct apfs_fs_purge_totals totals;
	uint64_t access;
	int error;

	if (req == NULL) {
		return EINVAL;
	}
	if (req->level != 3 || req->operation != 0 || req->options != 1) {
		return ENOTSUP;
	}
	access = node->n_type == VDIR ? KAUTH_VNODE_LIST_DIRECTORY | KAUTH_VNODE_SEARCH : KAUTH_VNODE_READ_ATTRIBUTES;
	if ((error = vnode_authorize(vp, NULLVP, access, ctx)) != 0) {
		return error;
	}
	rw_lock_shared(rm);
	error = node->n_gone || node->n_orphan ? ENOENT :
	    apfs_fs_purge_totals(&rm->rm_v, node->n_id, 0, 0, rw_now_ns(), &totals);
	rw_unlock_shared(rm);
	if (error == 0) {
		*req = (struct rw_apfs_purge_bytes){ .level = 3, .valid = 2, .inode = node->n_id, .bytes = totals.bytes[0] };
	}
	return error;
}

struct rw_purge_children {
	struct apfs_rwnode *dir;
	bool check_only;
	uint64_t id, next;
	vnode_t vp;
	uint32_t vid;
	size_t name_len;
	char name[256];
};

static int
rw_purge_child(void *ctx, const char *name, size_t len, uint64_t id, uint8_t dtype, uint64_t next)
{
	struct rw_purge_children *scan = ctx;
	struct apfs_rwmount *rm = scan->dir->n_mount;
	struct apfs_rwnode *child;

	(void)dtype;
	if (id == scan->dir->n_id || id < APFS_MIN_USER_INO_NUM || len == 0 || len >= sizeof(scan->name)) {
		return EIO;
	}
	/* Reclaim must unhash the vnode before it can be recycled. */
	lck_mtx_lock(&rm->rm_nlock);
	child = node_find(rm, id);
	if (child != NULL && (child->n_state & N_CREATING)) {
		scan->id = id;
	} else if (child != NULL && child->n_vp != NULLVP) {
		if (scan->check_only) {
			if (vnode_usecount(child->n_vp) > 0) {
				scan->id = id;
			}
		} else {
			/* Hold the allocation until we can acquire an iocount outside these locks. */
			vnode_hold(child->n_vp);
			scan->id = id;
			scan->vp = child->n_vp;
			scan->vid = child->n_vid;
			scan->next = next;
			scan->name_len = len;
			memcpy(scan->name, name, len);
		}
	}
	lck_mtx_unlock(&rm->rm_nlock);
	return scan->id != 0 ? -1 : 0;
}

static int
rw_force_revoke_child(struct rw_purge_children *scan, uint64_t epoch, vfs_context_t ctx)
{
	struct apfs_rwnode *dir = scan->dir;
	struct apfs_rwmount *rm = dir->n_mount;
	uint64_t id;
	uint8_t dtype;
	int error;

	if (scan->vp == NULLVP) {
		return EBUSY; /* vnode creation is still in flight */
	}
	error = vnode_getwithvid(scan->vp, scan->vid);
	vnode_drop(scan->vp);
	if (error != 0) {
		return 0; /* the vnode has already been recycled */
	}
	rw_lock_shared(rm);
	if (rm->rm_broken || dir->n_gone || dir->n_dir_dataless_epoch != epoch) {
		error = rm->rm_broken ? EIO : dir->n_gone ? ENOENT : EAGAIN;
	} else {
		error = apfs_fs_lookup(&rm->rm_v, dir->n_id, scan->name, scan->name_len, &id, &dtype);
		if (error == ENOENT || (error == 0 && id != scan->id)) {
			rw_unlock_shared(rm);
			vnode_put(scan->vp);
			return 0;
		}
	}
	rw_unlock_shared(rm);
	/* Revoke may call inactive and reclaim. The iocount keeps the selected vnode stable. */
	if (error == 0 && (vnode_isblk(scan->vp) || vnode_ischr(scan->vp))) {
		/* XNU can revoke aliases on other mounts for a device vnode. */
		error = ENOTSUP;
	} else if (error == 0) {
		error = vn_revoke(scan->vp, REVOKEALL, ctx);
		if (error == ENOENT) {
			error = 0;
		}
	}
	vnode_put(scan->vp);
	return error;
}

static int
rw_revoke_children(vnode_t vp, vfs_context_t ctx, uint64_t *req)
{
	struct apfs_rwnode *node = NODE(vp);
	struct apfs_rwmount *rm = node->n_mount;
	uint64_t cookie = APFS_COOKIE_FIRST, epoch;
	bool check_only;
	int error;

	if (req == NULL || *req > 1 || node->n_type != VDIR) {
		return EINVAL;
	}
	if ((error = rw_purgeable_authorize(vp, ctx, true)) != 0) {
		return error;
	}
	check_only = *req == 1;
	rw_lock_shared(rm);
	epoch = node->n_dir_dataless_epoch;
	for (;;) {
		struct rw_purge_children scan = { .dir = node, .check_only = check_only };

		if (rm->rm_broken || node->n_gone || node->n_dir_dataless_epoch != epoch) {
			error = rm->rm_broken ? EIO : node->n_gone ? ENOENT : EAGAIN;
		} else {
			error = apfs_fs_readdir_dataless(&rm->rm_v, node->n_id, cookie, rw_purge_child, &scan);
		}
		rw_unlock_shared(rm);
		if (error == 0 || (error == -1 && check_only)) {
			*req = scan.id;
			return 0;
		}
		if (error != -1) {
			return error;
		}
		if ((error = rw_force_revoke_child(&scan, epoch, ctx)) != 0) {
			return error;
		}
		if (scan.next <= cookie) {
			return EIO;
		}
		cookie = scan.next;
		rw_lock_shared(rm);
	}
}

static int
apfs_rw_ioctl(struct vnop_ioctl_args *ap)
{
	struct apfs_rwnode *node = NODE(ap->a_vp);
	struct apfs_rwmount *rm = node->n_mount;
	uint32_t *value = (uint32_t *)(void *)ap->a_data;
	struct apfs_fs_inode st;
	struct apfs_fs_attr a;
	int error;

	switch (ap->a_command) {
	case F_PUNCHHOLE:
		/* fcntl supplies the fpunchhole_t and passes zero here. */
		if (ap->a_fflag != 0) {
			return ENOTTY;
		}
		return rw_punch_dataless(ap->a_vp, ap->a_context, (const fpunchhole_t *)(const void *)ap->a_data);
	case RW_APFSIOC_SHARE_RANGE:
		return rw_share_dataless(ap->a_vp, ap->a_context, (const struct rw_apfs_share_range *)(const void *)ap->a_data);
	case FSIOC_FIOSEEKHOLE:
	case FSIOC_FIOSEEKDATA:
		return rw_seek_data(ap->a_vp, (off_t *)(void *)ap->a_data, ap->a_command == FSIOC_FIOSEEKDATA);
	case RW_APFSIOC_SET_DATALESS:
		return ap->a_data == NULL ? EINVAL :
		    rw_change_dataless(ap->a_vp, ap->a_context, (const struct rw_apfs_dataless_req *)(const void *)ap->a_data);
	case RW_APFSIOC_UNSET_DATALESS:
		/* The 23G90 handler consumes the ioctl envelope but ignores this word. */
		return ap->a_data == NULL ? EINVAL : rw_change_dataless(ap->a_vp, ap->a_context, NULL);
	case RW_APFSIOC_MAINTAIN_DIR_STATS:
		/* The legacy enable request takes a uint64_t; 23G90 callers pass zero. */
		return ap->a_data == NULL ? EINVAL : rw_enable_dir_stats(node, ap->a_context);
	case RW_APFSIOC_GET_DIR_STATS: {
		struct rw_apfs_dir_stats *req = (struct rw_apfs_dir_stats *)(void *)ap->a_data;

		if (req == NULL || node->n_type != VDIR) {
			return EINVAL;
		}
		rw_lock_shared(rm);
		error = node->n_gone ? ENOENT : apfs_fs_get_dir_stats(&rm->rm_v, node->n_id, (req->flags & 1) != 0, &req->stats);
		if (error == 0 && (os_atomic_load(&node->n_data_state, acquire) & RW_DATALESS)) {
			struct apfs_fs_dataless_dir dataless;

			error = apfs_fs_dataless_dir_info(&rm->rm_v, node->n_id, &dataless);
			if (error == 0 && dataless.package) {
				req->stats.bytes = dataless.package_bytes;
			}
		}
		rw_unlock_shared(rm);
		return error;
	}
	case RW_APFSIOC_SYNC_ROOT_SET_FLAG:
		return value == NULL ? EINVAL : rw_set_sync_root(node, ap->a_context, *value != 0);
	case RW_APFSIOC_SYNC_ROOT_GET_FLAG:
		if (value == NULL) {
			return EINVAL;
		}
		rw_lock_shared(rm);
		error = node->n_gone ? ENOENT : apfs_fs_stat(&rm->rm_v, node->n_id, &st);
		rw_unlock_shared(rm);
		if (error == 0) {
			*value = node->n_type == VDIR && (st.internal_flags & APFS_INODE_IS_SYNC_ROOT) != 0;
		}
		return error;
	case RW_APFSIOC_GET_SYNC_ROOT_ID:
	case RW_APFSIOC_GET_SYNC_ROOT:
		if (ap->a_data == NULL) {
			return EINVAL;
		}
		rw_lock_shared(rm);
		error = (node->n_gone || node->n_orphan) ? ENOENT : apfs_fs_find_sync_root(&rm->rm_v, node->n_id,
		    ap->a_command == RW_APFSIOC_GET_SYNC_ROOT, (uint64_t *)(void *)ap->a_data);
		rw_unlock_shared(rm);
		return error;
	case RW_APFSIOC_MARK_PURGEABLE: {
		uint64_t *flags = (uint64_t *)(void *)ap->a_data;

		if (flags == NULL) {
			return EINVAL;
		}
		/* Keep the older directory-store request used by PosterBoard. */
		if (node->n_type != VREG || (*flags != 0 &&
		    (!(*flags & APFS_FPFS_PURGE_MARK) || (*flags & APFS_FPFS_PURGE_CONVERT)))) {
			return 0;
		}
		return rw_mark_purgeable(ap->a_vp, ap->a_context, *flags, 0, 0);
	}
	case RW_APFSIOC_MARK_PURGEABLE_SHORT: {
		const struct rw_apfs_purge_mark *req = (const struct rw_apfs_purge_mark *)(const void *)ap->a_data;

		return req == NULL || req->reserved != 0 ? EINVAL :
		    rw_mark_purgeable(ap->a_vp, ap->a_context, req->flags, req->sync_root, 0);
	}
	case RW_APFSIOC_MARK_PURGEABLE_TIMED: {
		const struct rw_apfs_purge_timed *req = (const struct rw_apfs_purge_timed *)(const void *)ap->a_data;

		if (req == NULL || req->start_ns == 0) {
			return EINVAL;
		}
		if (req->options != 0x80000 || req->reserved != 0 || req->reserved2 != 0) {
			return ENOTSUP;
		}
		return rw_mark_purgeable(ap->a_vp, ap->a_context, req->flags, req->sync_root, req->start_ns);
	}
	case RW_APFSIOC_GET_PURGE_STATS:
		return rw_get_purge_stats(node, ap->a_context, (struct rw_apfs_purge_stats *)(void *)ap->a_data);
	case RW_APFSIOC_QUERY_PURGE_BYTES:
		return rw_query_purge_bytes(ap->a_vp, ap->a_context, (struct rw_apfs_purge_bytes *)(void *)ap->a_data);
	case RW_APFSIOC_REVOKE_CHILDREN:
		return rw_revoke_children(ap->a_vp, ap->a_context, (uint64_t *)(void *)ap->a_data);
	case RW_APFSIOC_GET_PURGE_FLAGS:
	case RW_APFSIOC_GET_PURGE_FLAGS_EXT:
	case RW_APFSIOC_GET_PURGE_INFO:
		return rw_query_purgeable(node, ap->a_context, ap->a_command, ap->a_data);
	case RW_APFSIOC_PURGE_SINGLE_FILE:
		return rw_evict(ap->a_vp, ap->a_context, (struct rw_apfs_purge_file *)(void *)ap->a_data);
	case SPOTLIGHT_IOC_GET_MOUNT_TIME:
		*value = rm->rm_mount_time;
		return 0;
	case SPOTLIGHT_IOC_GET_LAST_MTIME:
		*value = rm->rm_last_mtime;
		return 0;
	case F_FULLFSYNC:
	case F_BARRIERFSYNC:
		if (vnode_isreg(ap->a_vp)) {
			(void)cluster_push(ap->a_vp, IO_SYNC);
		}
		rm->rm_fsyncs++;
		return rw_commit(rm, false);
	case RAMFSIOC_GET_DOCID:
	case RAMFSIOC_GET_GENCOUNT:
		rw_lock_shared(rm);
		error = apfs_fs_stat(&rm->rm_v, node->n_id, &st);
		rw_unlock_shared(rm);
		if (error == 0) {
			*value = ap->a_command == RAMFSIOC_GET_DOCID ? st.docid : st.gencount;
		}
		return error;
	case RAMFSIOC_SET_DOCID:
	case RAMFSIOC_SET_GENCOUNT:
		if (!vfs_context_issuser(ap->a_context)) {
			return EPERM;
		}
		if (ap->a_command == RAMFSIOC_SET_GENCOUNT && *value == 0) {
			return EINVAL;
		}
		bzero(&a, sizeof(a));
		a.docid = *value;
		a.gencount = *value;
		rw_lock(rm);
		if ((error = rw_may_change(rm, 0)) == 0) {
			rw_begin(rm);
			error = rw_changed(rm, apfs_fs_setattr(&rm->rm_v, node->n_id,
			    ap->a_command == RAMFSIOC_SET_DOCID ? APFS_SET_DOCID : APFS_SET_GENCOUNT, &a), "setting a number");
		}
		rw_unlock(rm);
		return error;
	}
	return ENOTTY;
}

/* ---- the end of a vnode ---- */

/* An orphan purged: its pages gone first (the lock not held) */
static void
rw_purge(vnode_t vp, struct apfs_rwnode *node)
{
	struct apfs_rwmount *rm = node->n_mount;

	if (vnode_isreg(vp)) {
		(void)ubc_setsize(vp, 0);
	}
	rw_lock(rm);
	if (node->n_orphan && !rm->rm_broken) {
		uint64_t t0 = mach_absolute_time();

		rw_begin(rm);
		if (rw_changed(rm, apfs_fs_purge(&rm->rm_v, node->n_id), "purging an orphan") == 0) {
			rm->rm_purged++;
		}
		rm->rm_t_purge += rw_us(t0);
	}
	node->n_orphan = false;
	node->n_gone = true;
	map_drop(rm, node);
	rw_unlock(rm);
}

static int
apfs_rw_inactive(struct vnop_inactive_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct apfs_rwnode *node = NODE(vp);

	if (node->n_orphan && !vnode_isinuse(vp, 0)) {
		rw_purge(vp, node);
	}
	if (node->n_gone) {
		vnode_recycle(vp);
	}
	return 0;
}

static int
apfs_rw_reclaim(struct vnop_reclaim_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct apfs_rwnode *node = NODE(vp);
	struct apfs_rwmount *rm = node->n_mount;

	if (node->n_orphan) {
		rw_purge(vp, node);
	}
	lck_mtx_lock(&rm->rm_nlock);
	node->n_vp = NULLVP;
	node->n_vid = 0;
	node_unhash(rm, node);
	lck_mtx_unlock(&rm->rm_nlock);
	kfree_type(struct apfs_rwnode, node);
	vnode_clearfsnode(vp);
	return 0;
}

static int
apfs_rw_pathconf(struct vnop_pathconf_args *ap)
{
	struct apfs_rwmount *rm = NODE(ap->a_vp)->n_mount;

	switch (ap->a_name) {
	case _PC_LINK_MAX:
		*ap->a_retval = 65535;
		return 0;
	case _PC_NAME_MAX:
		*ap->a_retval = 255;
		return 0;
	case _PC_PATH_MAX:
		*ap->a_retval = MAXPATHLEN;
		return 0;
	case _PC_PIPE_BUF:
		*ap->a_retval = PIPE_BUF;
		return 0;
	case _PC_CHOWN_RESTRICTED:
	case _PC_NO_TRUNC:
		*ap->a_retval = 200112;
		return 0;
	case _PC_CASE_SENSITIVE:
		*ap->a_retval = rm->rm_v.case_fold ? 0 : 1;
		return 0;
	case _PC_CASE_PRESERVING:
		*ap->a_retval = 1;
		return 0;
	case _PC_FILESIZEBITS:
		*ap->a_retval = 64;
		return 0;
	case _PC_XATTR_SIZE_BITS:
		*ap->a_retval = 25;
		return 0;
	default:
		return EINVAL;
	}
}

/* ---- extended attributes ---- */

static int
apfs_rw_getxattr(struct vnop_getxattr_args *ap)
{
	struct apfs_rwnode *node = NODE(ap->a_vp);
	struct apfs_rwmount *rm = node->n_mount;
	uint32_t len = 0, room;
	void *copy = NULL;
	int error;

	if (strcmp(ap->a_name, APFS_SYMLINK_EA_NAME) == 0) {
		return ENOATTR;
	}
	rw_lock_shared(rm);
	error = apfs_fs_getxattr(&rm->rm_v, node->n_id, ap->a_name, NULL, 0, &len);
	rw_unlock_shared(rm);
	if (error || ap->a_uio == NULL) {
		if (error == 0) {
			*ap->a_size = len;
		}
		return error;
	}
	if ((size_t)uio_resid(ap->a_uio) < len) {
		return ERANGE;
	}
	if (len == 0) {
		return 0;
	}
	room = len;
	if (len > APFS_RW_MAX_XATTR || (copy = kalloc_data(room, Z_WAITOK)) == NULL) {
		return ENOMEM;
	}
	rw_lock_shared(rm);
	error = apfs_fs_getxattr(&rm->rm_v, node->n_id, ap->a_name, copy, room, &len);
	rw_unlock_shared(rm);
	if (error == 0) {
		error = uiomove(copy, (int)MIN(len, room), ap->a_uio);
	}
	kfree_data(copy, room);
	return error;
}

static int
apfs_rw_setxattr(struct vnop_setxattr_args *ap)
{
	struct apfs_rwnode *node = NODE(ap->a_vp);
	struct apfs_rwmount *rm = node->n_mount;
	size_t size = (size_t)uio_resid(ap->a_uio);
	void *data = NULL;
	uint32_t state;
	bool preparing = false;
	int error, xflags = 0;

	if (size > APFS_RW_MAX_XATTR || strlen(ap->a_name) > XATTR_MAXNAMELEN) {
		return E2BIG;
	}
	if (strcmp(ap->a_name, APFS_SYMLINK_EA_NAME) == 0) {
		return EPERM;
	}
	if (size != 0) {
		if ((data = kalloc_data(size, Z_WAITOK)) == NULL) {
			return ENOMEM;
		}
		if ((error = uiomove(data, (int)size, ap->a_uio)) != 0) {
			kfree_data(data, size);
			return error;
		}
	}
	if (ap->a_options & XATTR_CREATE) {
		xflags |= APFS_XATTR_CREATE;
	}
	if (ap->a_options & XATTR_REPLACE) {
		xflags |= APFS_XATTR_REPLACE;
	}
	if (node->n_type == VREG && strcmp(ap->a_name, APFS_DECMPFS_XATTR_NAME) == 0 &&
	    size >= sizeof(struct apfs_decmpfs_disk_header)) {
		struct apfs_decmpfs_disk_header header;

		memcpy(&header, data, sizeof(header));
		if (header.compression_magic == APFS_DECMPFS_MAGIC && header.compression_type == APFS_DATALESS_FILE_TYPE) {
			error = size > APFS_DATALESS_MAX_ATTR ? EINVAL : rw_purgeable_authorize(ap->a_vp, ap->a_context, true);
			if (error || (error = rw_data_transition_start(node, &state)) != 0) {
				goto out;
			}
			preparing = true;
			if ((state & (RW_DATA_MAP_SEEN | RW_DATALESS)) || ubc_is_mapped(ap->a_vp, NULL)) {
				error = EBUSY;
				goto out;
			}
		}
	}
	rw_lock(rm);
	if ((error = rw_may_change(rm, size / 4096 + 1)) == 0) {
		rw_begin(rm);
		error = rw_changed(rm, apfs_fs_setxattr(&rm->rm_v, node->n_id, ap->a_name, data, (uint32_t)size, xflags),
		    "setting an attribute");
	}
	rw_unlock(rm);
out:
	if (preparing) {
		os_atomic_store(&node->n_data_state, state, release);
	}
	if (data != NULL) {
		kfree_data(data, size);
	}
	return error;
}

static int
apfs_rw_removexattr(struct vnop_removexattr_args *ap)
{
	struct apfs_rwnode *node = NODE(ap->a_vp);
	struct apfs_rwmount *rm = node->n_mount;
	int error;

	if (strcmp(ap->a_name, APFS_SYMLINK_EA_NAME) == 0) {
		return ENOATTR;
	}
	if ((ap->a_options & XATTR_SHOWCOMPRESSION) && strcmp(ap->a_name, APFS_DECMPFS_XATTR_NAME) == 0 &&
	    (os_atomic_load(&node->n_data_state, acquire) & RW_DATALESS)) {
		/* FileProvider also publishes a backfill by removing the compression attribute. */
		return rw_change_dataless(ap->a_vp, ap->a_context, NULL);
	}
	rw_lock(rm);
	if ((error = rw_may_change(rm, 0)) == 0) {
		rw_begin(rm);
		error = rw_changed(rm, apfs_fs_removexattr(&rm->rm_v, node->n_id, ap->a_name), "removing an attribute");
	}
	rw_unlock(rm);
	return error;
}

struct lx_ctx {
	char   *buf;
	size_t  used, room;
};

static int
lx_cb(void *ctx, const char *name, size_t len)
{
	struct lx_ctx *lx = ctx;

	if (lx->buf != NULL && lx->used + len + 1 <= lx->room) {
		memcpy(lx->buf + lx->used, name, len);
		lx->buf[lx->used + len] = 0;
	}
	lx->used += len + 1;
	return 0;
}

static int
apfs_rw_listxattr(struct vnop_listxattr_args *ap)
{
	struct apfs_rwnode *node = NODE(ap->a_vp);
	struct apfs_rwmount *rm = node->n_mount;
	struct lx_ctx lx = { NULL, 0, 0 };
	int error;

	for (int tries = 0; tries < 4; tries++) {
		lx.used = 0;
		rw_lock_shared(rm);
		error = apfs_fs_listxattr(&rm->rm_v, node->n_id, lx_cb, &lx);
		rw_unlock_shared(rm);
		if (error || lx.buf != NULL || ap->a_uio == NULL || lx.used == 0) {
			if (error || lx.used <= lx.room || ap->a_uio == NULL || lx.used == 0) {
				break;
			}
			kfree_data(lx.buf, lx.room);
			lx.buf = NULL;
		}
		lx.room = lx.used + 256;
		lx.buf = kalloc_data(lx.room, Z_WAITOK | Z_NOFAIL);
	}
	if (error == 0) {
		if (ap->a_uio == NULL) {
			*ap->a_size = lx.used;
		} else if (lx.used != 0) {
			error = (size_t)uio_resid(ap->a_uio) < lx.used ? ERANGE : uiomove(lx.buf, (int)lx.used, ap->a_uio);
		}
	}
	if (lx.buf != NULL) {
		kfree_data(lx.buf, lx.room);
	}
	return error;
}

static int
apfs_rw_blktooff(struct vnop_blktooff_args *ap)
{
	*ap->a_offset = (off_t)ap->a_lblkno * 4096;
	return 0;
}

static int
apfs_rw_offtoblk(struct vnop_offtoblk_args *ap)
{
	*ap->a_lblkno = (daddr64_t)(ap->a_offset / 4096);
	return 0;
}

#define VOPFUNC int (*)(void *)

static const struct vnodeopv_entry_desc apfs_rw_vnodeop_entries[] = {
	{ .opve_op = &vnop_default_desc, .opve_impl = (VOPFUNC)vn_default_error },
	{ .opve_op = &vnop_lookup_desc, .opve_impl = (VOPFUNC)apfs_rw_lookup },
	{ .opve_op = &vnop_create_desc, .opve_impl = (VOPFUNC)apfs_rw_create },
	{ .opve_op = &vnop_mknod_desc, .opve_impl = (VOPFUNC)apfs_rw_mknod },
	{ .opve_op = &vnop_open_desc, .opve_impl = (VOPFUNC)apfs_rw_open },
	{ .opve_op = &vnop_close_desc, .opve_impl = (VOPFUNC)apfs_rw_close },
	{ .opve_op = &vnop_getattr_desc, .opve_impl = (VOPFUNC)apfs_rw_getattr },
	{ .opve_op = &vnop_setattr_desc, .opve_impl = (VOPFUNC)apfs_rw_setattr },
	{ .opve_op = &vnop_read_desc, .opve_impl = (VOPFUNC)apfs_rw_read },
	{ .opve_op = &vnop_write_desc, .opve_impl = (VOPFUNC)apfs_rw_write },
	{ .opve_op = &vnop_ioctl_desc, .opve_impl = (VOPFUNC)apfs_rw_ioctl },
	{ .opve_op = &vnop_exchange_desc, .opve_impl = (VOPFUNC)apfs_rw_exchange },
	{ .opve_op = &vnop_fsync_desc, .opve_impl = (VOPFUNC)apfs_rw_fsync },
	{ .opve_op = &vnop_remove_desc, .opve_impl = (VOPFUNC)apfs_rw_remove },
	{ .opve_op = &vnop_link_desc, .opve_impl = (VOPFUNC)apfs_rw_link },
	{ .opve_op = &vnop_rename_desc, .opve_impl = (VOPFUNC)apfs_rw_rename },
	{ .opve_op = &vnop_renamex_desc, .opve_impl = (VOPFUNC)apfs_rw_renamex },
	{ .opve_op = &vnop_clonefile_desc, .opve_impl = (VOPFUNC)apfs_rw_clonefile },
	{ .opve_op = &vnop_mkdir_desc, .opve_impl = (VOPFUNC)apfs_rw_mkdir },
	{ .opve_op = &vnop_rmdir_desc, .opve_impl = (VOPFUNC)apfs_rw_rmdir },
	{ .opve_op = &vnop_symlink_desc, .opve_impl = (VOPFUNC)apfs_rw_symlink },
	{ .opve_op = &vnop_readdir_desc, .opve_impl = (VOPFUNC)apfs_rw_readdir },
	{ .opve_op = &vnop_readlink_desc, .opve_impl = (VOPFUNC)apfs_rw_readlink },
	{ .opve_op = &vnop_inactive_desc, .opve_impl = (VOPFUNC)apfs_rw_inactive },
	{ .opve_op = &vnop_reclaim_desc, .opve_impl = (VOPFUNC)apfs_rw_reclaim },
	{ .opve_op = &vnop_pathconf_desc, .opve_impl = (VOPFUNC)apfs_rw_pathconf },
	{ .opve_op = &vnop_mmap_check_desc, .opve_impl = (VOPFUNC)apfs_rw_mmap_check },
	{ .opve_op = &vnop_mmap_desc, .opve_impl = (VOPFUNC)apfs_rw_mmap },
	{ .opve_op = &vnop_mnomap_desc, .opve_impl = (VOPFUNC)apfs_rw_mnomap },
	{ .opve_op = &vnop_pagein_desc, .opve_impl = (VOPFUNC)apfs_rw_pagein },
	{ .opve_op = &vnop_pageout_desc, .opve_impl = (VOPFUNC)apfs_rw_pageout },
	{ .opve_op = &vnop_blockmap_desc, .opve_impl = (VOPFUNC)apfs_rw_blockmap },
	{ .opve_op = &vnop_strategy_desc, .opve_impl = (VOPFUNC)apfs_rw_strategy },
	{ .opve_op = &vnop_getxattr_desc, .opve_impl = (VOPFUNC)apfs_rw_getxattr },
	{ .opve_op = &vnop_setxattr_desc, .opve_impl = (VOPFUNC)apfs_rw_setxattr },
	{ .opve_op = &vnop_removexattr_desc, .opve_impl = (VOPFUNC)apfs_rw_removexattr },
	{ .opve_op = &vnop_listxattr_desc, .opve_impl = (VOPFUNC)apfs_rw_listxattr },
	{ .opve_op = &vnop_blktooff_desc, .opve_impl = (VOPFUNC)apfs_rw_blktooff },
	{ .opve_op = &vnop_offtoblk_desc, .opve_impl = (VOPFUNC)apfs_rw_offtoblk },
	{ .opve_op = (struct vnodeop_desc *)NULL, .opve_impl = (VOPFUNC)NULL }
};

const struct vnodeopv_desc apfs_rw_vnodeop_opv_desc = {
	.opv_desc_vector_p = &apfs_rw_vnodeop_p,
	.opv_desc_ops = apfs_rw_vnodeop_entries
};

/* ---- the mount ---- */

bool
apfs_rw_owns(mount_t mp)
{
	bool owns = false;

	lck_mtx_lock(&apfs_rw_list_lock);
	for (struct apfs_rwmount *rm = apfs_rw_mounts; rm != NULL; rm = rm->rm_next) {
		if (rm->rm_mp == mp) {
			owns = true;
			break;
		}
	}
	lck_mtx_unlock(&apfs_rw_list_lock);
	return owns;
}

static int
rw_purge_cb(void *ctx, uint64_t id)
{
	struct apfs_rwmount *rm = ctx;
	int error = apfs_fs_purge(&rm->rm_v, id);

	if (error == 0) {
		rw_mark_dirty(rm);
		rm->rm_purged++;
	}
	return error;
}

static void
rw_free(struct apfs_rwmount *rm)
{
	apfs_wvol_close(&rm->rm_v);
	apfs_w_close(&rm->rm_w);
	if (rm->rm_hash != NULL) {
		kfree_type(struct apfs_rwnode *, APFS_RW_HASH, rm->rm_hash);
	}
	lck_rw_destroy(&rm->rm_lock, &apfs_rw_grp);
	lck_mtx_destroy(&rm->rm_nlock, &apfs_rw_grp);
	lck_mtx_destroy(&rm->rm_cmtx, &apfs_rw_grp);
	lck_mtx_destroy(&rm->rm_clock, &apfs_rw_grp);
	lck_mtx_destroy(&rm->rm_wake, &apfs_rw_grp);
	lck_spin_destroy(&rm->rm_map_spin, &apfs_rw_grp);
	kfree_type(struct apfs_rwmount, rm);
}

#if defined(ACE6_FULL_PERFORMANCE)
/*
 * DEVVP (opened here, with a usecount kept until unmount) mounted read-write: the
 * container's live checkpoint read, VOLUME (the first if -1) opened, the orphans a crash left purged.
 */
#else /* Ace 6 build profile */
/*
 * DEVVP (opened here, its iocount ours from now on: dropped at unmount, or on a failure) mounted read-write: the
 * container's live checkpoint read, VOLUME (the first if -1) opened, the orphans a crash left purged.
 */
#endif /* Ace 6 build profile */
int
apfs_rw_mount(mount_t mp, vnode_t devvp, const char *path, int volume, vfs_context_t ctx)
{
	struct apfs_rwmount *rm;
	struct vfsstatfs *sp;
	struct timespec now;
	uint32_t devblock = 0;
	int error;

#if defined(ACE6_FULL_PERFORMANCE)
	error = vnode_ref(devvp);
	if (error != 0) {
		vnode_put(devvp);
		return error;
	}
#endif /* Ace 6 build profile */
	if ((error = VNOP_OPEN(devvp, FREAD | FWRITE, ctx)) != 0) {
#if defined(ACE6_FULL_PERFORMANCE)
		vnode_rele(devvp);
#endif /* Ace 6 build profile */
		vnode_put(devvp);
		return error;
	}
	if (VNOP_IOCTL(devvp, DKIOCGETBLOCKSIZE, (caddr_t)&devblock, 0, ctx) != 0 || devblock == 0 || devblock > 4096 ||
	    4096 % devblock != 0) {
#if defined(ACE6_FULL_PERFORMANCE)
		vnode_rele(devvp);
#endif /* Ace 6 build profile */
		(void)VNOP_CLOSE(devvp, FREAD | FWRITE, ctx);
		vnode_put(devvp);
		return ENXIO;
	}
	rm = kalloc_type(struct apfs_rwmount, Z_WAITOK | Z_ZERO | Z_NOFAIL);
	lck_rw_init(&rm->rm_lock, &apfs_rw_grp, LCK_ATTR_NULL);
	lck_mtx_init(&rm->rm_nlock, &apfs_rw_grp, LCK_ATTR_NULL);
	lck_mtx_init(&rm->rm_cmtx, &apfs_rw_grp, LCK_ATTR_NULL);
	lck_mtx_init(&rm->rm_clock, &apfs_rw_grp, LCK_ATTR_NULL);
	lck_mtx_init(&rm->rm_wake, &apfs_rw_grp, LCK_ATTR_NULL);
	lck_spin_init(&rm->rm_map_spin, &apfs_rw_grp, LCK_ATTR_NULL);
	rm->rm_mp = mp;
	rm->rm_devvp = devvp;
	rm->rm_devblock = devblock;
	rm->rm_volume = volume < 0 ? 0 : volume;
	rm->rm_hash = kalloc_type(struct apfs_rwnode *, APFS_RW_HASH, Z_WAITOK | Z_ZERO | Z_NOFAIL);
	rm->rm_dev.ctx = rm;
	rm->rm_dev.read = rw_dev_read;
	rm->rm_dev.read_data = rw_dev_read;
	rm->rm_dev.write = rw_dev_write;
	rm->rm_dev.flush = rw_dev_flush;
	nanotime(&now);
	rm->rm_mount_time = rm->rm_last_mtime = (uint32_t)now.tv_sec;

	rw_lock(rm);
	error = apfs_w_open(&rm->rm_w, &rm->rm_dev);
	apfs_w_set_deferred(&rm->rm_w, true);
	rm->rm_w.cache_lock = rw_cache_lock;
	rm->rm_w.cache_unlock = rw_cache_unlock;
	rm->rm_w.cache_ctx = &rm->rm_clock;
	if (error == 0) {
		error = apfs_wvol_open(&rm->rm_w, (uint32_t)rm->rm_volume, &rm->rm_v);
	}
	if (error == 0) {
		rw_begin(rm);
		error = apfs_fs_orphans(&rm->rm_v, rw_purge_cb, rm);
	}
	rw_unlock(rm);
	if (error == 0) {
		error = rw_commit(rm, false);
	}
	if (error != 0) {
		printf("apfs-rw: %s: not mounted read-write (%d, %s)\n", path, error, rm->rm_w.why != NULL ? rm->rm_w.why : "");
		rw_free(rm);
#if defined(ACE6_FULL_PERFORMANCE)
		vnode_rele(devvp);
#endif /* Ace 6 build profile */
		(void)VNOP_CLOSE(devvp, FREAD | FWRITE, ctx);
		vnode_put(devvp);
		return error;
	}

#if defined(ACE6_FULL_PERFORMANCE)
	vnode_put(devvp);
#endif /* Ace 6 build profile */
	vfs_setfsprivate(mp, rm);
	vfs_setlocklocal(mp);
	vfs_setextendedsecurity(mp);
	vfs_getnewfsid(mp);
	sp = vfs_statfs(mp);
	sp->f_bsize = 4096;
	sp->f_iosize = 131072;
	sp->f_blocks = rm->rm_w.block_count;
	sp->f_bfree = sp->f_bavail = apfs_w_space(&rm->rm_w);
	sp->f_bused = sp->f_blocks - sp->f_bfree;
	sp->f_files = sp->f_blocks;
	sp->f_ffree = sp->f_bfree;
	snprintf(sp->f_mntfromname, MAXPATHLEN, "%s,rw", path);

	lck_mtx_lock(&apfs_rw_list_lock);
	rm->rm_next = apfs_rw_mounts;
	apfs_rw_mounts = rm;
	lck_mtx_unlock(&apfs_rw_list_lock);
	{
		thread_t th;

		rm->rm_committer_on = true;
		if (kernel_thread_start(rw_committer, rm, &th) == KERN_SUCCESS) {
			thread_deallocate(th);
		} else {
			rm->rm_committer_on = false;
		}
	}
	printf("apfs-rw: %s mounted read-write: volume %d \"%s\", %llu blocks, %llu free, transaction %llu; %llu orphans "
	    "purged\n", path, rm->rm_volume, apfs_wvol_name(&rm->rm_v), (unsigned long long)rm->rm_w.block_count,
	    (unsigned long long)apfs_w_space(&rm->rm_w), (unsigned long long)rm->rm_w.xid, (unsigned long long)rm->rm_purged);
	return 0;
}

int
apfs_rw_unmount(mount_t mp, int mntflags, vfs_context_t ctx)
{
	struct apfs_rwmount *rm = RM(mp);
	int error = vflush(mp, NULLVP, (mntflags & MNT_FORCE) ? FORCECLOSE : 0);

	if (error) {
		return error;
	}
	lck_mtx_lock(&rm->rm_wake);
	rm->rm_stopping = true;
	wakeup(&rm->rm_dirty);
	while (rm->rm_committer_on) {
		msleep(&rm->rm_committer_on, &rm->rm_wake, PRIBIO, "apfs-rw-stop", NULL);
	}
	lck_mtx_unlock(&rm->rm_wake);
	error = rw_commit(rm, false);
	printf("apfs-rw: unmounted: %llu commits (%llu ms in them, the longest %llu ms), %llu operations, %llu fsyncs%s\n",
	    (unsigned long long)rm->rm_commits, (unsigned long long)rm->rm_commit_us / 1000,
	    (unsigned long long)rm->rm_commit_us_max / 1000, (unsigned long long)rm->rm_ops, (unsigned long long)rm->rm_fsyncs,
	    rm->rm_broken ? "; BROKEN, the last changes not written" : "");
	lck_mtx_lock(&apfs_rw_list_lock);
	for (struct apfs_rwmount **pp = &apfs_rw_mounts; *pp != NULL; pp = &(*pp)->rm_next) {
		if (*pp == rm) {
			*pp = rm->rm_next;
			break;
		}
	}
	lck_mtx_unlock(&apfs_rw_list_lock);
#if defined(ACE6_FULL_PERFORMANCE)
	vnode_getalways(rm->rm_devvp);
	vnode_rele(rm->rm_devvp);
#endif /* Ace 6 build profile */
	(void)VNOP_CLOSE(rm->rm_devvp, FREAD | FWRITE, ctx);
	vnode_put(rm->rm_devvp);
	vfs_setfsprivate(mp, NULL);
	rw_free(rm);
	return error;
}

int
apfs_rw_root(mount_t mp, vnode_t *vpp, __unused vfs_context_t ctx)
{
	return rw_vget(RM(mp), APFS_ROOT_DIR_INO_NUM, NULLVP, NULL, vpp);
}

int
apfs_rw_vget(mount_t mp, ino64_t ino, vnode_t *vpp, __unused vfs_context_t ctx)
{
	if (ino < APFS_ROOT_DIR_INO_NUM || ino == APFS_PRIV_DIR_INO_NUM) {
		return ENOENT;
	}
	return rw_vget(RM(mp), (uint64_t)ino, NULLVP, NULL, vpp);
}

int
apfs_rw_sync(mount_t mp, __unused int waitfor, __unused vfs_context_t ctx)
{
	return rw_commit(RM(mp), true);
}

/* K90 apfs_data_flush: pin each mount and issue one synchronous page
 * push and commit. New mutations during I/O belong to a later transaction. */
static int
ace6_sync_mount(mount_t mp, __unused void *arg)
{
	if (!apfs_rw_owns(mp)) {
		return VFS_RETURNED;
	}
	int error = vfs_busy(mp, LK_NOWAIT);
	if (error) {
		hakios_tl("ace6-ufs: Data failed busy=%d\n", error);
		return VFS_RETURNED;
	}
	struct apfs_rwmount *rm = RM(mp);
	uint64_t start = mach_absolute_time();
	int push_error = 0;
	hakios_tl("ace6-ufs: Data sync start\n");
	(void)vnode_iterate(mp, 0, rw_push_cb, &push_error);
	error = rw_commit(rm, false);
	hakios_tl("ace6-ufs: Data sync us=%llu push=%d commit=%d\n",
	    (unsigned long long)rw_us(start), push_error, error);
	vfs_unbusy(mp);
	return VFS_RETURNED;
}

void
apfs_rw_sync_all(void)
{
	(void)vfs_iterate(0, ace6_sync_mount, NULL);
}

int
apfs_rw_vfs_getattr(mount_t mp, struct vfs_attr *fsap, __unused vfs_context_t ctx)
{
	struct apfs_rwmount *rm = RM(mp);
	struct apfs_superblock *vsb;
	uint64_t free, files, dirs;
	uuid_t uuid;
	char name[256];

	rw_lock_shared(rm);
	vsb = VSBW(rm);
	free = apfs_w_space(&rm->rm_w);
	files = vsb->apfs_num_files + vsb->apfs_num_symlinks + vsb->apfs_num_other_fsobjects;
	dirs = vsb->apfs_num_directories;
	memcpy(uuid, vsb->apfs_vol_uuid, sizeof(uuid));
	strlcpy(name, apfs_wvol_name(&rm->rm_v), sizeof(name));
	rw_unlock_shared(rm);

	VFSATTR_RETURN(fsap, f_objcount, files + dirs);
	VFSATTR_RETURN(fsap, f_filecount, files);
	VFSATTR_RETURN(fsap, f_dircount, dirs);
	VFSATTR_RETURN(fsap, f_maxobjcount, rm->rm_w.block_count);
	VFSATTR_RETURN(fsap, f_bsize, 4096);
	VFSATTR_RETURN(fsap, f_iosize, 131072);
	VFSATTR_RETURN(fsap, f_blocks, rm->rm_w.block_count);
	VFSATTR_RETURN(fsap, f_bfree, free);
	VFSATTR_RETURN(fsap, f_bavail, free);
	VFSATTR_RETURN(fsap, f_bused, rm->rm_w.block_count - MIN(free, rm->rm_w.block_count));
	VFSATTR_RETURN(fsap, f_files, rm->rm_w.block_count);
	VFSATTR_RETURN(fsap, f_ffree, free);
	if (VFSATTR_IS_ACTIVE(fsap, f_capabilities)) {
		vol_capabilities_attr_t *cap = &fsap->f_capabilities;

		bzero(cap, sizeof(*cap));
		cap->capabilities[VOL_CAPABILITIES_FORMAT] =
		    VOL_CAP_FMT_PERSISTENTOBJECTIDS | VOL_CAP_FMT_SYMBOLICLINKS | VOL_CAP_FMT_HARDLINKS | VOL_CAP_FMT_JOURNAL |
		    VOL_CAP_FMT_JOURNAL_ACTIVE | VOL_CAP_FMT_SPARSE_FILES | VOL_CAP_FMT_ZERO_RUNS |
		    (rm->rm_v.case_fold ? 0 : VOL_CAP_FMT_CASE_SENSITIVE) | VOL_CAP_FMT_CASE_PRESERVING | VOL_CAP_FMT_FAST_STATFS |
		    VOL_CAP_FMT_2TB_FILESIZE | VOL_CAP_FMT_HIDDEN_FILES | VOL_CAP_FMT_PATH_FROM_ID | VOL_CAP_FMT_DOCUMENT_ID |
		    VOL_CAP_FMT_WRITE_GENERATION_COUNT;
		cap->capabilities[VOL_CAPABILITIES_INTERFACES] =
		    VOL_CAP_INT_ATTRLIST | VOL_CAP_INT_ADVLOCK | VOL_CAP_INT_FLOCK | VOL_CAP_INT_EXTENDED_SECURITY |
		    VOL_CAP_INT_EXTENDED_ATTR | VOL_CAP_INT_RENAME_SWAP | VOL_CAP_INT_RENAME_EXCL | VOL_CAP_INT_CLONE;
		cap->valid[VOL_CAPABILITIES_FORMAT] =
		    VOL_CAP_FMT_PERSISTENTOBJECTIDS | VOL_CAP_FMT_SYMBOLICLINKS | VOL_CAP_FMT_HARDLINKS | VOL_CAP_FMT_JOURNAL |
		    VOL_CAP_FMT_JOURNAL_ACTIVE | VOL_CAP_FMT_NO_ROOT_TIMES | VOL_CAP_FMT_SPARSE_FILES | VOL_CAP_FMT_ZERO_RUNS |
		    VOL_CAP_FMT_CASE_SENSITIVE | VOL_CAP_FMT_CASE_PRESERVING | VOL_CAP_FMT_FAST_STATFS | VOL_CAP_FMT_2TB_FILESIZE |
		    VOL_CAP_FMT_OPENDENYMODES | VOL_CAP_FMT_HIDDEN_FILES | VOL_CAP_FMT_PATH_FROM_ID | VOL_CAP_FMT_DOCUMENT_ID |
		    VOL_CAP_FMT_WRITE_GENERATION_COUNT;
		cap->valid[VOL_CAPABILITIES_INTERFACES] =
		    VOL_CAP_INT_SEARCHFS | VOL_CAP_INT_ATTRLIST | VOL_CAP_INT_NFSEXPORT | VOL_CAP_INT_READDIRATTR |
		    VOL_CAP_INT_EXCHANGEDATA | VOL_CAP_INT_COPYFILE | VOL_CAP_INT_ALLOCATE | VOL_CAP_INT_VOL_RENAME |
		    VOL_CAP_INT_ADVLOCK | VOL_CAP_INT_FLOCK | VOL_CAP_INT_EXTENDED_SECURITY | VOL_CAP_INT_USERACCESS |
		    VOL_CAP_INT_MANLOCK | VOL_CAP_INT_EXTENDED_ATTR | VOL_CAP_INT_NAMEDSTREAMS | VOL_CAP_INT_RENAME_SWAP |
		    VOL_CAP_INT_RENAME_EXCL | VOL_CAP_INT_CLONE;
		VFSATTR_SET_SUPPORTED(fsap, f_capabilities);
	}
	VFSATTR_RETURN(fsap, f_owner, 0);
	VFSATTR_RETURN(fsap, f_fssubtype, 0);
	VFSATTR_RETURN(fsap, f_signature, 0x4244);
	VFSATTR_RETURN(fsap, f_carbon_fsid, 0);
	VFSATTR_RETURN(fsap, f_quota, 0);
	VFSATTR_RETURN(fsap, f_reserved, 0);
	if (VFSATTR_IS_ACTIVE(fsap, f_fsid)) {
		fsap->f_fsid = vfs_statfs(mp)->f_fsid;
		VFSATTR_SET_SUPPORTED(fsap, f_fsid);
	}
	if (VFSATTR_IS_ACTIVE(fsap, f_create_time) || VFSATTR_IS_ACTIVE(fsap, f_modify_time) ||
	    VFSATTR_IS_ACTIVE(fsap, f_access_time) || VFSATTR_IS_ACTIVE(fsap, f_backup_time)) {
		struct timespec t = { (time_t)rm->rm_mount_time, 0 }, z = { 0, 0 };

		VFSATTR_RETURN(fsap, f_create_time, t);
		VFSATTR_RETURN(fsap, f_modify_time, t);
		VFSATTR_RETURN(fsap, f_access_time, t);
		VFSATTR_RETURN(fsap, f_backup_time, z);
	}
	if (VFSATTR_IS_ACTIVE(fsap, f_uuid)) {
		memcpy(fsap->f_uuid, uuid, sizeof(uuid_t));
		VFSATTR_SET_SUPPORTED(fsap, f_uuid);
	}
	if (VFSATTR_IS_ACTIVE(fsap, f_attributes)) {
		vol_attributes_attr_t *attr = &fsap->f_attributes;

		attr->validattr.commonattr = ATTR_CMN_VALIDMASK;
		attr->validattr.volattr = ATTR_VOL_VALIDMASK;
		attr->validattr.dirattr = ATTR_DIR_VALIDMASK;
		attr->validattr.fileattr = ATTR_FILE_VALIDMASK;
		attr->validattr.forkattr = 0;
		attr->nativeattr = attr->validattr;
		VFSATTR_SET_SUPPORTED(fsap, f_attributes);
	}
	if (VFSATTR_IS_ACTIVE(fsap, f_vol_name)) {
		strlcpy(fsap->f_vol_name, name, MAXPATHLEN);
		VFSATTR_SET_SUPPORTED(fsap, f_vol_name);
	}
	return 0;
}

/* ---- what it has done: sysctl kern.apfs_rw ---- */

static int
apfs_rw_sysctl(__unused struct sysctl_oid *oidp, __unused void *arg1, __unused int arg2, struct sysctl_req *req)
{
	char *buf = kalloc_data(8192, Z_WAITOK | Z_ZERO | Z_NOFAIL);
	size_t used = 0;
	int error;

	lck_mtx_lock(&apfs_rw_list_lock);
	for (struct apfs_rwmount *rm = apfs_rw_mounts; rm != NULL && used < 4000; rm = rm->rm_next) {
		used += (size_t)snprintf(buf + used, 8192 - used,
		    "%s: xid %llu, %llu free of %llu, %llu commits (%llu ms, longest %llu ms), %llu ops, %llu fsyncs, %llu purged, "
		    "%llu blocks held (%llu dirty)%s%s%s\n", vfs_statfs(rm->rm_mp)->f_mntonname, (unsigned long long)rm->rm_w.xid,
		    (unsigned long long)apfs_w_space(&rm->rm_w), (unsigned long long)rm->rm_w.block_count,
		    (unsigned long long)rm->rm_commits, (unsigned long long)rm->rm_commit_us / 1000,
		    (unsigned long long)rm->rm_commit_us_max / 1000, (unsigned long long)rm->rm_ops,
		    (unsigned long long)rm->rm_fsyncs, (unsigned long long)rm->rm_purged, (unsigned long long)rm->rm_w.nblocks,
		    (unsigned long long)rm->rm_w.ndirty, rm->rm_broken ? ", BROKEN at " : "",
		    rm->rm_broken ? rm->rm_broken_why : "", rm->rm_dirty ? ", changes not committed yet" : "");
		used += (size_t)snprintf(buf + used, 8192 - used,
		    "  us/count: device reads %llu/%llu, writes %llu/%llu, flushes %llu/%llu; make %llu/%llu, vnode_create %llu/%llu, "
		    "remove %llu/%llu, purge %llu, blockmap %llu/%llu, a write's metadata %llu/%llu, cluster_write %llu, "
		    "push at close %llu/%llu, the lock waited %llu/%llu (shared %llu/%llu), strategy %llu/%llu\n",
		    rm->rm_t_dread, rm->rm_n_dread, rm->rm_t_dwrite, rm->rm_n_dwrite, rm->rm_t_flush, rm->rm_n_flush, rm->rm_t_make,
		    rm->rm_n_make, rm->rm_t_vcreate, rm->rm_n_vcreate, rm->rm_t_remove, rm->rm_n_remove, rm->rm_t_purge, rm->rm_t_map,
		    rm->rm_n_map, rm->rm_t_wmeta, rm->rm_n_wmeta, rm->rm_t_cwrite, rm->rm_t_push, rm->rm_n_push, rm->rm_t_lock,
		    rm->rm_n_lock, rm->rm_t_slock, rm->rm_n_slock, rm->rm_t_strategy, rm->rm_n_strategy);
		used += (size_t)snprintf(buf + used, 8192 - used, "  the lock held (us: count, all, longest):");
		for (int i = 0; i < HOLD_SITES && rm->rm_hold[i].name != NULL && used < 7800; i++) {
			used += (size_t)snprintf(buf + used, 8192 - used, " %s %llu/%llu/%llu;", rm->rm_hold[i].name,
			    rm->rm_hold[i].n, rm->rm_hold[i].us, rm->rm_hold[i].max);
		}
		used += (size_t)snprintf(buf + used, 8192 - used, "\n");
	}
	lck_mtx_unlock(&apfs_rw_list_lock);
	error = SYSCTL_OUT(req, buf, used + 1);
	kfree_data(buf, 8192);
	return error;
}

SYSCTL_PROC(_kern, OID_AUTO, apfs_rw, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED, NULL, 0, apfs_rw_sysctl, "A",
    "the read-write APFS volumes: transactions, commits, space");
