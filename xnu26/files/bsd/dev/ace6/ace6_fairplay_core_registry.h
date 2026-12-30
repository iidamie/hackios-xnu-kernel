/* SPDX-License-Identifier: MIT */
/*
 * Derived from GIT-LINCC/nx789j-hakios-ios26
 * HakiosFairPlayCore.h at f8cc66343be075d99d8eba204110374ce1972001.
 * Request validation, immutable entries, snapshots and registry lifetime.
 * Ace 6 keeps the integer-only page-decryption and bounded registry logic;
 * internal identifiers use the Ace 6 prefix while the ioctl ABI is unchanged.
 */
#ifndef ACE6_FAIRPLAY_CORE_REGISTRY_H
#define ACE6_FAIRPLAY_CORE_REGISTRY_H

#include "ace6_fairplay_core_crypto.h"

/* ============================================================================
 * UAPI Request Validation Helpers
 * ============================================================================ */

static inline int32_t
ace6_fp_validate_reg_req(const struct ace6_fp_reg_req *req)
{
	if (req == NULL) {
		return ACE6_FP_ERR_INVAL;
	}
	if (req->magic != ACE6_FP_ABI_MAGIC || req->version != ACE6_FP_ABI_VERSION) {
		return ACE6_FP_ERR_FORMAT;
	}
	if (req->reserved0 != 0u || (req->flags & ~ACE6_FP_VALID_FLAGS) != 0u) {
		return ACE6_FP_ERR_INVAL;
	}
	if (req->ino == 0ULL || req->file_size == 0ULL || req->records_user_addr == 0ULL) {
		return ACE6_FP_ERR_INVAL;
	}
	if ((req->slice_offset & (uint64_t)ACE6_FP_PAGE_MASK) != 0ULL ||
	    (req->cryptoff & ACE6_FP_PAGE_MASK) != 0u ||
	    req->cryptsize == 0u || (req->cryptsize & ACE6_FP_PAGE_MASK) != 0u) {
		return ACE6_FP_ERR_INVAL;
	}
	uint32_t expected_pages = req->cryptsize >> ACE6_FP_PAGE_SHIFT;
	if (req->page_count == 0u || req->page_count != expected_pages) {
		return ACE6_FP_ERR_INVAL;
	}
	if (req->page_count > ACE6_FP_MAX_PAGES_PER_ENT) {
		return ACE6_FP_ERR_BOUNDS;
	}
	uint64_t expected_rec_bytes = (uint64_t)req->page_count << 5;
	if (req->records_bytes != expected_rec_bytes ||
	    req->records_bytes > ACE6_FP_MAX_TOTAL_REC_MEM) {
		return ACE6_FP_ERR_BOUNDS;
	}
	if (req->slice_offset > UINT64_MAX - (uint64_t)req->cryptoff) {
		return ACE6_FP_ERR_BOUNDS;
	}
	uint64_t crypt_start = req->slice_offset + (uint64_t)req->cryptoff;
	if (crypt_start > UINT64_MAX - (uint64_t)req->cryptsize) {
		return ACE6_FP_ERR_BOUNDS;
	}
	uint64_t crypt_end = crypt_start + (uint64_t)req->cryptsize;
	if (crypt_end > req->file_size) {
		return ACE6_FP_ERR_BOUNDS;
	}
	return ACE6_FP_OK;
}

static inline int32_t
ace6_fp_validate_unreg_req(const struct ace6_fp_unreg_req *req)
{
	if (req == NULL) {
		return ACE6_FP_ERR_INVAL;
	}
	if (req->magic != ACE6_FP_ABI_MAGIC || req->version != ACE6_FP_ABI_VERSION) {
		return ACE6_FP_ERR_FORMAT;
	}
	if (req->reserved0 != 0u || req->ino == 0ULL) {
		return ACE6_FP_ERR_INVAL;
	}
	return ACE6_FP_OK;
}

static inline int32_t
ace6_fp_reg_params_from_req(const struct ace6_fp_reg_req *req,
    const Ace6FpPageRecord *copied_records, Ace6FpRegParams *out)
{
	if (out == NULL || copied_records == NULL) {
		return ACE6_FP_ERR_INVAL;
	}
	int32_t rc = ace6_fp_validate_reg_req(req);
	if (rc != ACE6_FP_OK) {
		return rc;
	}
	memset(out, 0, sizeof(*out));
	out->key = ace6_fp_key_from_dev_ino(req->dev, req->ino, req->slice_offset);
	out->file_size = req->file_size;
	out->cpu_type = req->cpu_type;
	out->cpu_subtype = req->cpu_subtype;
	out->cryptoff = req->cryptoff;
	out->cryptsize = req->cryptsize;
	out->flags = req->flags;
	out->page_count = req->page_count;
	memcpy(out->work16, req->work16, ACE6_FP_KEY_BYTES);
	out->records = copied_records;
	return ACE6_FP_OK;
}

/* ============================================================================
 * Internal Allocator, Lock & Refcount Helpers
 * ============================================================================ */

#if !defined(KERNEL) && !defined(ACE6_FP_NO_STDLIB)
static inline void *
ace6_fp_default_alloc(size_t bytes, void *ctx)
{
	(void)ctx;
	return calloc(1u, bytes);
}

static inline void
ace6_fp_default_free(void *ptr, size_t bytes, void *ctx)
{
	(void)bytes;
	(void)ctx;
	free(ptr);
}
#endif

static inline void
ace6_fp_cpu_relax(void)
{
#if defined(__aarch64__) || defined(__arm64__)
	__asm__ __volatile__("yield" ::: "memory");
#elif defined(__x86_64__) || defined(__i386__)
	__asm__ __volatile__("pause" ::: "memory");
#else
	__asm__ __volatile__("" ::: "memory");
#endif
}

static inline void
ace6_fp_reg_lock(Ace6FpRegistry *reg)
{
	if (reg->lock_ops.lock_fn != NULL) {
		reg->lock_ops.lock_fn(reg->lock_ops.ctx);
		return;
	}
	while (__atomic_exchange_n(&reg->spinlock, 1u, __ATOMIC_ACQUIRE) != 0u) {
		while (__atomic_load_n(&reg->spinlock, __ATOMIC_RELAXED) != 0u) {
			ace6_fp_cpu_relax();
		}
	}
}

static inline void
ace6_fp_reg_unlock(Ace6FpRegistry *reg)
{
	if (reg->lock_ops.unlock_fn != NULL) {
		reg->lock_ops.unlock_fn(reg->lock_ops.ctx);
		return;
	}
	__atomic_store_n(&reg->spinlock, 0u, __ATOMIC_RELEASE);
}

static inline void
ace6_fp_entry_destroy_unlocked(Ace6FpEntry *entry)
{
	if (entry == NULL) {
		return;
	}
	void (*free_fn)(void *, size_t, void *) = entry->mem_ops.free_fn;
	void *alloc_ctx = entry->mem_ops.ctx;
	Ace6FpPageRecord *recs = entry->records;
	size_t recs_bytes = entry->records_bytes;

	if (recs != NULL) {
		ace6_fp_secure_zero(recs, recs_bytes);
		if (free_fn != NULL) {
			free_fn(recs, recs_bytes, alloc_ctx);
		}
	}
	ace6_fp_secure_zero(entry, sizeof(*entry));
	if (free_fn != NULL) {
		free_fn(entry, sizeof(*entry), alloc_ctx);
	}
}

/*
 * Atomically retain an entry reference. Refuses resurrection from 0 or overflow.
 */
static inline bool
ace6_fp_entry_retain(Ace6FpEntry *entry)
{
	if (entry == NULL) {
		return false;
	}
	uint32_t cur = __atomic_load_n(&entry->refcnt, __ATOMIC_RELAXED);
	for (;;) {
		if (cur == 0u || cur >= ACE6_FP_REFCNT_MAX) {
			return false;
		}
		if (__atomic_compare_exchange_n(&entry->refcnt, &cur, cur + 1u,
		    true, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
			return true;
		}
	}
}

/*
 * Atomically release an entry reference. When refcnt drops 1 -> 0, securely
 * wipes all key material and page records before freeing.
 * Uses ACQ_REL so all concurrent readers happen-before final destruction under
 * both ARM64 weak ordering and host ThreadSanitizer.
 */
static inline void
ace6_fp_entry_release(Ace6FpEntry *entry)
{
	if (entry == NULL) {
		return;
	}
	uint32_t prev = __atomic_fetch_sub(&entry->refcnt, 1u, __ATOMIC_ACQ_REL);
	if (prev != 1u) {
		return;
	}
	ace6_fp_entry_destroy_unlocked(entry);
}

/*
 * Idempotent pager-binding helpers (for refcount-mode callers).
 */
static inline bool
ace6_fp_entry_bind_pager(Ace6FpEntry *entry)
{
	if (entry == NULL) {
		return false;
	}
	uint32_t expected = 0u;
	if (__atomic_compare_exchange_n(&entry->pager_bound, &expected, 1u,
	    false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
		if (!ace6_fp_entry_retain(entry)) {
			__atomic_store_n(&entry->pager_bound, 0u, __ATOMIC_RELEASE);
			return false;
		}
		return true;
	}
	return false;
}

static inline void
ace6_fp_entry_unbind_pager(Ace6FpEntry *entry)
{
	if (entry == NULL) {
		return;
	}
	uint32_t prev = __atomic_exchange_n(&entry->pager_bound, 0u, __ATOMIC_ACQ_REL);
	if (prev != 0u) {
		ace6_fp_entry_release(entry);
	}
}

/* ============================================================================
 * Hot-Path 4 KB Page Decryption (O(1), 0 Heap Alloc, 0 printf, 0 Lock)
 * ============================================================================ */

static inline void
ace6_fp_note_decrypt_ok(Ace6FpEntry *entry, Ace6FpStats *stats)
{
	if (entry != NULL) {
		(void)__atomic_fetch_add(&entry->pages_decrypted, 1ULL, __ATOMIC_RELAXED);
	}
	if (stats != NULL) {
		(void)__atomic_fetch_add(&stats->pages_decrypted, 1ULL, __ATOMIC_RELAXED);
	}
}

static inline void
ace6_fp_note_decrypt_err(Ace6FpEntry *entry, Ace6FpStats *stats)
{
	if (entry != NULL) {
		(void)__atomic_fetch_add(&entry->decrypt_errors, 1ULL, __ATOMIC_RELAXED);
	}
	if (stats != NULL) {
		(void)__atomic_fetch_add(&stats->decrypt_errors, 1ULL, __ATOMIC_RELAXED);
	}
}

/*
 * Phase 1 (brief shared read-lock ~20 ns, caller holds lock):
 * Validate handle + 4 KB alignment + encrypted range and copy pre-expanded
 * work_rk[176] + 32B page record into caller's stack-local Ace6FpPageSnapshot.
 */
static inline int32_t
ace6_fp_snapshot_page_unlocked(const Ace6FpRegistry *reg, uint64_t handle,
    uint64_t src_file_offset, Ace6FpPageSnapshot *snap_out)
{
	if (reg == NULL || snap_out == NULL) {
		return ACE6_FP_ERR_INVAL;
	}
	if ((src_file_offset & (uint64_t)ACE6_FP_PAGE_MASK) != 0ULL) {
		return ACE6_FP_ERR_INVAL;
	}
	uint32_t slot_idx = 0u;
	uint64_t gen = 0ULL;
	if (!ace6_fp_handle_decode(handle, &slot_idx, &gen)) {
		return ACE6_FP_ERR_STALE;
	}
	uint32_t limit = reg->max_entries;
	if (limit > ACE6_FP_MAX_ENTRIES) {
		limit = ACE6_FP_MAX_ENTRIES;
	}
	if (slot_idx >= limit) {
		return ACE6_FP_ERR_STALE;
	}
	const Ace6FpEntry *e = reg->slots[slot_idx];
	if (e == NULL || e->generation != gen || e->records == NULL) {
		return ACE6_FP_ERR_STALE;
	}
	if (src_file_offset >= e->key.slice_offset && src_file_offset < e->crypt_file_start) {
		return ACE6_FP_ERR_UNENCRYPTED;
	}
	if (src_file_offset < e->crypt_file_start || src_file_offset >= e->crypt_file_end) {
		return ACE6_FP_ERR_BOUNDS;
	}
	uint32_t page_index = (uint32_t)((src_file_offset - e->crypt_file_start) >> ACE6_FP_PAGE_SHIFT);
	if (page_index >= e->page_count) {
		return ACE6_FP_ERR_BOUNDS;
	}
	snap_out->page_file_offset = src_file_offset;
	snap_out->flags = e->flags;
	snap_out->reserved0 = 0u;
	memcpy(snap_out->work_rk, e->work_rk, ACE6_FP_AES128_RK_BYTES);
	snap_out->record = e->records[page_index];
	return ACE6_FP_OK;
}

static inline int32_t
ace6_fp_snapshot_page(Ace6FpRegistry *reg, uint64_t handle,
    uint64_t src_file_offset, Ace6FpPageSnapshot *snap_out)
{
	if (reg == NULL || snap_out == NULL) {
		return ACE6_FP_ERR_INVAL;
	}
	ace6_fp_reg_lock(reg);
	int32_t rc = ace6_fp_snapshot_page_unlocked(reg, handle, src_file_offset, snap_out);
	ace6_fp_reg_unlock(reg);
	if (rc != ACE6_FP_OK && rc != ACE6_FP_ERR_UNENCRYPTED) {
		ace6_fp_note_decrypt_err(NULL, &reg->stats);
	}
	return rc;
}

/*
 * Phase 2 (completely lock-free, 0 heap alloc, 0 printf, supports src4k == dst4k):
 * Decrypt one 4 KB page using a captured Ace6FpPageSnapshot.
 */
static inline int32_t
ace6_fp_decrypt_page_with_snap(const Ace6FpPageSnapshot *snap,
    const uint8_t *src4k, uint8_t *dst4k, Ace6FpStats *stats)
{
	if (snap == NULL || src4k == NULL || dst4k == NULL) {
		ace6_fp_note_decrypt_err(NULL, stats);
		return ACE6_FP_ERR_INVAL;
	}
	uint8_t page_key[ACE6_FP_KEY_BYTES];
	uint8_t page_rk[ACE6_FP_AES128_RK_BYTES];
	int32_t rc = ace6_fp_derive_page_key_rk(snap->record.wrapped16,
	    snap->page_file_offset, snap->work_rk, page_key);
	if (rc != ACE6_FP_OK) {
		ace6_fp_secure_zero(page_key, sizeof(page_key));
		ace6_fp_note_decrypt_err(NULL, stats);
		return rc;
	}
	ace6_fp_aes128_expand_key(page_key, page_rk);
	ace6_fp_secure_zero(page_key, sizeof(page_key));

	const uint8_t *iv = ((snap->flags & ACE6_FP_FLAG_ZERO_IV) != 0u)
	    ? NULL : snap->record.page_iv;
	rc = ace6_fp_aes128_cbc_decrypt_rk(page_rk, iv, src4k, dst4k, ACE6_FP_PAGE_SIZE);
	ace6_fp_secure_zero(page_rk, sizeof(page_rk));

	if (rc != ACE6_FP_OK) {
		ace6_fp_note_decrypt_err(NULL, stats);
		return rc;
	}
	ace6_fp_note_decrypt_ok(NULL, stats);
	return ACE6_FP_OK;
}

/*
 * Convenience variant that automatically wipes *snap on return so stack key
 * schedules and wrapped page records are never left resident on kernel stack.
 */
static inline int32_t
ace6_fp_decrypt_page_with_snap_and_wipe(Ace6FpPageSnapshot *snap,
    const uint8_t *src4k, uint8_t *dst4k, Ace6FpStats *stats)
{
	int32_t rc = ace6_fp_decrypt_page_with_snap(snap, src4k, dst4k, stats);
	if (snap != NULL) {
		ace6_fp_secure_zero(snap, sizeof(*snap));
	}
	return rc;
}

/*
 * Core O(1) 4 KB page decrypt by zero-based encrypted page index (0..page_count-1)
 * on a retained immutable Ace6FpEntry*.
 * Supports both in-place (src4k == dst4k) and out-of-place (src4k != dst4k).
 * Peak stack footprint: < 512 bytes; zero dynamic allocations; zero locks.
 */
static inline int32_t
ace6_fp_decrypt_page_by_index(Ace6FpEntry *entry, uint32_t page_index,
    const uint8_t *src4k, uint8_t *dst4k, Ace6FpStats *stats)
{
	if (entry == NULL || src4k == NULL || dst4k == NULL || entry->records == NULL) {
		ace6_fp_note_decrypt_err(entry, stats);
		return ACE6_FP_ERR_INVAL;
	}
	if (page_index >= entry->page_count) {
		ace6_fp_note_decrypt_err(entry, stats);
		return ACE6_FP_ERR_BOUNDS;
	}
	uint64_t rel_bytes = (uint64_t)page_index << ACE6_FP_PAGE_SHIFT;
	if (rel_bytes > UINT64_MAX - entry->crypt_file_start) {
		ace6_fp_note_decrypt_err(entry, stats);
		return ACE6_FP_ERR_BOUNDS;
	}
	uint64_t page_file_off = entry->crypt_file_start + rel_bytes;
	const Ace6FpPageRecord *rec = &entry->records[page_index];

	uint8_t page_key[ACE6_FP_KEY_BYTES];
	uint8_t page_rk[ACE6_FP_AES128_RK_BYTES];
	int32_t rc = ace6_fp_derive_page_key_rk(rec->wrapped16, page_file_off,
	    entry->work_rk, page_key);
	if (rc != ACE6_FP_OK) {
		ace6_fp_secure_zero(page_key, sizeof(page_key));
		ace6_fp_note_decrypt_err(entry, stats);
		return rc;
	}
	ace6_fp_aes128_expand_key(page_key, page_rk);
	ace6_fp_secure_zero(page_key, sizeof(page_key));

	const uint8_t *iv = ((entry->flags & ACE6_FP_FLAG_ZERO_IV) != 0u)
	    ? NULL : rec->page_iv;
	rc = ace6_fp_aes128_cbc_decrypt_rk(page_rk, iv, src4k, dst4k, ACE6_FP_PAGE_SIZE);
	ace6_fp_secure_zero(page_rk, sizeof(page_rk));

	if (rc != ACE6_FP_OK) {
		ace6_fp_note_decrypt_err(entry, stats);
		return rc;
	}
	ace6_fp_note_decrypt_ok(entry, stats);
	return ACE6_FP_OK;
}

/*
 * Decrypt a 4 KB page at byte offset page_rel_off relative to cryptoff
 * (valid offsets: 0, 4096, ..., cryptsize - 4096).
 * Computes exact FairPlay file offset = slice_offset + cryptoff + page_rel_off.
 */
static inline int32_t
ace6_fp_decrypt_page_ex(Ace6FpEntry *entry, uint64_t page_rel_off,
    const uint8_t *src4k, uint8_t *dst4k, Ace6FpStats *stats)
{
	if (entry == NULL || src4k == NULL || dst4k == NULL) {
		ace6_fp_note_decrypt_err(entry, stats);
		return ACE6_FP_ERR_INVAL;
	}
	if ((page_rel_off & (uint64_t)ACE6_FP_PAGE_MASK) != 0ULL) {
		ace6_fp_note_decrypt_err(entry, stats);
		return ACE6_FP_ERR_INVAL;
	}
	if (page_rel_off >= (uint64_t)entry->cryptsize) {
		ace6_fp_note_decrypt_err(entry, stats);
		return ACE6_FP_ERR_BOUNDS;
	}
	uint32_t page_index = (uint32_t)(page_rel_off >> ACE6_FP_PAGE_SHIFT);
	return ace6_fp_decrypt_page_by_index(entry, page_index, src4k, dst4k, stats);
}

static inline int32_t
ace6_fp_decrypt_page(Ace6FpEntry *entry, uint64_t page_rel_off,
    const uint8_t *src4k, uint8_t *dst4k)
{
	return ace6_fp_decrypt_page_ex(entry, page_rel_off, src4k, dst4k, NULL);
}

/*
 * Decrypt a 4 KB page addressed by absolute Mach-O file offset src_file_offset,
 * matching XNU apple_protect_pager_data_request()'s src_offset parameter:
 *   - [crypt_file_start, crypt_file_end): decrypts 4 KB page -> ACE6_FP_OK
 *   - [slice_offset, crypt_file_start):   unencrypted header -> ACE6_FP_ERR_UNENCRYPTED
 *   - outside slice / unaligned:          fails closed       -> ACE6_FP_ERR_BOUNDS / INVAL
 */
static inline int32_t
ace6_fp_decrypt_page_at_file_offset(Ace6FpEntry *entry, uint64_t src_file_offset,
    const uint8_t *src4k, uint8_t *dst4k, Ace6FpStats *stats)
{
	if (entry == NULL || src4k == NULL || dst4k == NULL) {
		ace6_fp_note_decrypt_err(entry, stats);
		return ACE6_FP_ERR_INVAL;
	}
	if ((src_file_offset & (uint64_t)ACE6_FP_PAGE_MASK) != 0ULL) {
		ace6_fp_note_decrypt_err(entry, stats);
		return ACE6_FP_ERR_INVAL;
	}
	if (src_file_offset >= entry->key.slice_offset &&
	    src_file_offset < entry->crypt_file_start) {
		return ACE6_FP_ERR_UNENCRYPTED;
	}
	if (src_file_offset < entry->crypt_file_start ||
	    src_file_offset >= entry->crypt_file_end) {
		ace6_fp_note_decrypt_err(entry, stats);
		return ACE6_FP_ERR_BOUNDS;
	}
	uint64_t rel = src_file_offset - entry->crypt_file_start;
	uint32_t page_index = (uint32_t)(rel >> ACE6_FP_PAGE_SHIFT);
	return ace6_fp_decrypt_page_by_index(entry, page_index, src4k, dst4k, stats);
}

static inline int32_t
ace6_fp_decrypt_page_at_slice_offset(Ace6FpEntry *entry, uint64_t slice_rel_off,
    const uint8_t *src4k, uint8_t *dst4k, Ace6FpStats *stats)
{
	if (entry == NULL || src4k == NULL || dst4k == NULL) {
		ace6_fp_note_decrypt_err(entry, stats);
		return ACE6_FP_ERR_INVAL;
	}
	if (slice_rel_off > UINT64_MAX - entry->key.slice_offset) {
		ace6_fp_note_decrypt_err(entry, stats);
		return ACE6_FP_ERR_BOUNDS;
	}
	return ace6_fp_decrypt_page_at_file_offset(entry,
	    entry->key.slice_offset + slice_rel_off, src4k, dst4k, stats);
}

/*
 * XNU pager_crypt_info.page_decrypt adapter helper (entry-pointer mode):
 *   - Encrypted pages [crypt_file_start, crypt_file_end): decrypts in-place or out-of-place.
 *   - Unencrypted slice header pages [slice_offset, crypt_file_start): copies verbatim if src != dst.
 *   - Out-of-bounds or invalid args: fails closed with non-zero error and leaves dst untouched.
 */
static inline int
ace6_fp_pager_decrypt_page(const void *src_vaddr, void *dst_vaddr,
    uint64_t src_file_offset, Ace6FpEntry *entry, Ace6FpStats *stats)
{
	const uint8_t *src4k = (const uint8_t *)src_vaddr;
	uint8_t *dst4k = (uint8_t *)dst_vaddr;
	int32_t rc = ace6_fp_decrypt_page_at_file_offset(entry, src_file_offset,
	    src4k, dst4k, stats);
	if (rc == ACE6_FP_ERR_UNENCRYPTED) {
		if (src4k != dst4k) {
			memcpy(dst4k, src4k, ACE6_FP_PAGE_SIZE);
		}
		return 0;
	}
	return (int)rc;
}

/*
 * XNU pager_crypt_info.page_decrypt adapter helper (opaque-handle 2-phase mode):
 * Captures snapshot under reg lock, releases lock, then decrypts lock-free and wipes snapshot.
 */
static inline int
ace6_fp_pager_decrypt_handle(Ace6FpRegistry *reg, uint64_t handle,
    const void *src_vaddr, void *dst_vaddr, uint64_t src_file_offset)
{
	if (reg == NULL || src_vaddr == NULL || dst_vaddr == NULL) {
		if (reg != NULL) {
			ace6_fp_note_decrypt_err(NULL, &reg->stats);
		}
		return (int)ACE6_FP_ERR_INVAL;
	}
	Ace6FpPageSnapshot snap;
	int32_t rc = ace6_fp_snapshot_page(reg, handle, src_file_offset, &snap);
	if (rc == ACE6_FP_ERR_UNENCRYPTED) {
		if (src_vaddr != dst_vaddr) {
			memcpy(dst_vaddr, src_vaddr, ACE6_FP_PAGE_SIZE);
		}
		return 0;
	}
	if (rc != ACE6_FP_OK) {
		return (int)rc;
	}
	return (int)ace6_fp_decrypt_page_with_snap_and_wipe(
	    &snap, (const uint8_t *)src_vaddr, (uint8_t *)dst_vaddr, &reg->stats);
}

/* ============================================================================
 * Registry Validation & Lifecycle State Machine
 * ============================================================================ */

static inline int32_t
ace6_fp_validate_reg_params(const Ace6FpRegParams *p)
{
	if (p == NULL || p->records == NULL) {
		return ACE6_FP_ERR_INVAL;
	}
	if (p->key.fileid == 0ULL) {
		return ACE6_FP_ERR_INVAL;
	}
	if ((p->flags & ~ACE6_FP_VALID_FLAGS) != 0u) {
		return ACE6_FP_ERR_INVAL;
	}
	if ((p->key.slice_offset & (uint64_t)ACE6_FP_PAGE_MASK) != 0ULL) {
		return ACE6_FP_ERR_INVAL;
	}
	if ((p->cryptoff & ACE6_FP_PAGE_MASK) != 0u) {
		return ACE6_FP_ERR_INVAL;
	}
	if (p->cryptsize == 0u || (p->cryptsize & ACE6_FP_PAGE_MASK) != 0u) {
		return ACE6_FP_ERR_INVAL;
	}
	uint32_t expected_pages = p->cryptsize >> ACE6_FP_PAGE_SHIFT;
	if (p->page_count == 0u || p->page_count != expected_pages) {
		return ACE6_FP_ERR_INVAL;
	}
	if (p->page_count > ACE6_FP_MAX_PAGES_PER_ENT) {
		return ACE6_FP_ERR_BOUNDS;
	}
	if (p->key.slice_offset > UINT64_MAX - (uint64_t)p->cryptoff) {
		return ACE6_FP_ERR_BOUNDS;
	}
	uint64_t crypt_start = p->key.slice_offset + (uint64_t)p->cryptoff;
	if (crypt_start > UINT64_MAX - (uint64_t)p->cryptsize) {
		return ACE6_FP_ERR_BOUNDS;
	}
	if (p->file_size > 0ULL && crypt_start + (uint64_t)p->cryptsize > p->file_size) {
		return ACE6_FP_ERR_BOUNDS;
	}
	return ACE6_FP_OK;
}

static inline int32_t
ace6_fp_registry_init(Ace6FpRegistry *reg, const Ace6FpMemOps *mem_ops,
    const Ace6FpLockOps *lock_ops)
{
	if (reg == NULL) {
		return ACE6_FP_ERR_INVAL;
	}
	memset(reg, 0, sizeof(*reg));
	if (mem_ops != NULL && mem_ops->alloc_fn != NULL && mem_ops->free_fn != NULL) {
		reg->mem_ops = *mem_ops;
	} else if (mem_ops != NULL && (mem_ops->alloc_fn != NULL || mem_ops->free_fn != NULL)) {
		return ACE6_FP_ERR_INVAL;
	} else {
#if !defined(KERNEL) && !defined(ACE6_FP_NO_STDLIB)
		reg->mem_ops.alloc_fn = ace6_fp_default_alloc;
		reg->mem_ops.free_fn = ace6_fp_default_free;
		reg->mem_ops.ctx = NULL;
#else
		return ACE6_FP_ERR_INVAL;
#endif
	}
	if (lock_ops != NULL && lock_ops->lock_fn != NULL && lock_ops->unlock_fn != NULL) {
		reg->lock_ops = *lock_ops;
	} else if (lock_ops != NULL && (lock_ops->lock_fn != NULL || lock_ops->unlock_fn != NULL)) {
		return ACE6_FP_ERR_INVAL;
	}
	reg->max_entries = ACE6_FP_MAX_ENTRIES;
	reg->max_total_record_bytes = ACE6_FP_MAX_TOTAL_REC_MEM;
	reg->next_generation = 0ULL;
	reg->spinlock = 0u;
	return ACE6_FP_OK;
}

/*
 * Lock-free atomic snapshot of registry observability counters (for sysctl).
 */
static inline void
ace6_fp_registry_get_stats(const Ace6FpRegistry *reg, Ace6FpStats *out)
{
	if (reg == NULL || out == NULL) {
		return;
	}
	out->reg_count = __atomic_load_n(&reg->stats.reg_count, __ATOMIC_ACQUIRE);
	out->reg_total = __atomic_load_n(&reg->stats.reg_total, __ATOMIC_RELAXED);
	out->reg_replaced = __atomic_load_n(&reg->stats.reg_replaced, __ATOMIC_RELAXED);
	out->reg_removed = __atomic_load_n(&reg->stats.reg_removed, __ATOMIC_RELAXED);
	out->idempotent_hits = __atomic_load_n(&reg->stats.idempotent_hits, __ATOMIC_RELAXED);
	out->hit_attach = __atomic_load_n(&reg->stats.hit_attach, __ATOMIC_RELAXED);
	out->miss_attach = __atomic_load_n(&reg->stats.miss_attach, __ATOMIC_RELAXED);
	out->pages_decrypted = __atomic_load_n(&reg->stats.pages_decrypted, __ATOMIC_RELAXED);
	out->decrypt_errors = __atomic_load_n(&reg->stats.decrypt_errors, __ATOMIC_RELAXED);
	out->total_pages = __atomic_load_n(&reg->stats.total_pages, __ATOMIC_RELAXED);
	out->total_record_bytes = __atomic_load_n(&reg->stats.total_record_bytes, __ATOMIC_RELAXED);
}

/*
 * Populate the 80-byte UAPI struct ace6_fp_stats for ACE6_FP_IOC_GET_STATS / sysctl.
 */
static inline void
ace6_fp_export_uapi_stats(const Ace6FpRegistry *reg, struct ace6_fp_stats *out)
{
	if (reg == NULL || out == NULL) {
		return;
	}
	Ace6FpStats s;
	ace6_fp_registry_get_stats(reg, &s);
	out->magic = ACE6_FP_ABI_MAGIC;
	out->version = ACE6_FP_ABI_VERSION;
	out->reg_count = (uint32_t)s.reg_count;
	out->max_entries = reg->max_entries;
	out->total_pages = s.total_pages;
	out->total_rec_bytes = s.total_record_bytes;
	out->hit_attach = s.hit_attach;
	out->miss_attach = s.miss_attach;
	out->pages_decrypted = s.pages_decrypted;
	out->decrypt_errors = s.decrypt_errors;
	out->idempotent_hits = s.idempotent_hits;
	out->unreg_count = s.reg_removed;
}
#endif
