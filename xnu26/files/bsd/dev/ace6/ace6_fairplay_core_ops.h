/* SPDX-License-Identifier: MIT */
/*
 * Derived from GIT-LINCC/nx789j-hakios-ios26
 * HakiosFairPlayCore.h at f8cc66343be075d99d8eba204110374ce1972001.
 * Registration, lookup, removal, replacement and flush operations.
 * Ace 6 keeps the integer-only page-decryption and bounded registry logic;
 * internal identifiers use the Ace 6 prefix while the ioctl ABI is unchanged.
 */
#ifndef ACE6_FAIRPLAY_CORE_OPS_H
#define ACE6_FAIRPLAY_CORE_OPS_H

#include "ace6_fairplay_core_registry.h"

static inline bool
ace6_fp_entry_content_identical(const Ace6FpEntry *existing, const Ace6FpEntry *cand)
{
	if (existing == NULL || cand == NULL) {
		return false;
	}
	if (!ace6_fp_key_equal(&existing->key, &cand->key) ||
	    existing->file_size != cand->file_size ||
	    existing->cpu_type != cand->cpu_type ||
	    existing->cpu_subtype != cand->cpu_subtype ||
	    existing->cryptoff != cand->cryptoff ||
	    existing->cryptsize != cand->cryptsize ||
	    existing->page_count != cand->page_count ||
	    existing->flags != cand->flags ||
	    existing->records_bytes != cand->records_bytes) {
		return false;
	}
	if (memcmp(existing->work_rk, cand->work_rk, ACE6_FP_KEY_BYTES) != 0) {
		return false;
	}
	return memcmp(existing->records, cand->records, existing->records_bytes) == 0;
}

/*
 * Core register / idempotent-keep / replace implementation.
 * - If an existing slot has the exact same key AND byte-identical payload
 *   (geometry, work16, records): preserves existing generation & handle untouched
 *   (zero disruption to running apps) and increments idempotent_hits!
 * - If an existing slot has the same key with DIFFERENT payload:
 *   if require_replace_flag is true and !(params->flags & ACE6_FP_FLAG_REPLACE),
 *   fails closed with ACE6_FP_ERR_EXISTS; otherwise replaces atomically and
 *   releases the old entry OUTSIDE the registry lock.
 */
static inline int32_t
ace6_fp_registry_register_impl(Ace6FpRegistry *reg, const Ace6FpRegParams *params,
    bool require_replace_flag, uint64_t *handle_out, uint64_t *generation_out)
{
	if (handle_out != NULL) {
		*handle_out = 0ULL;
	}
	if (generation_out != NULL) {
		*generation_out = 0ULL;
	}
	if (reg == NULL || reg->mem_ops.alloc_fn == NULL || reg->mem_ops.free_fn == NULL) {
		return ACE6_FP_ERR_INVAL;
	}
	int32_t verr = ace6_fp_validate_reg_params(params);
	if (verr != ACE6_FP_OK) {
		return verr;
	}
	size_t rec_bytes = (size_t)params->page_count * sizeof(Ace6FpPageRecord);
	if ((uint64_t)rec_bytes > reg->max_total_record_bytes) {
		return ACE6_FP_ERR_BOUNDS;
	}

	Ace6FpEntry *entry = (Ace6FpEntry *)reg->mem_ops.alloc_fn(
	    sizeof(Ace6FpEntry), reg->mem_ops.ctx);
	if (entry == NULL) {
		return ACE6_FP_ERR_NOMEM;
	}
	memset(entry, 0, sizeof(*entry));

	Ace6FpPageRecord *recs = (Ace6FpPageRecord *)reg->mem_ops.alloc_fn(
	    rec_bytes, reg->mem_ops.ctx);
	if (recs == NULL) {
		reg->mem_ops.free_fn(entry, sizeof(Ace6FpEntry), reg->mem_ops.ctx);
		return ACE6_FP_ERR_NOMEM;
	}
	memcpy(recs, params->records, rec_bytes);

	entry->key = params->key;
	entry->file_size = params->file_size;
	entry->cpu_type = params->cpu_type;
	entry->cpu_subtype = params->cpu_subtype;
	entry->cryptoff = params->cryptoff;
	entry->cryptsize = params->cryptsize;
	entry->page_count = params->page_count;
	entry->flags = params->flags & ACE6_FP_ENTRY_FLAGS_MASK;
	entry->crypt_file_start = params->key.slice_offset + (uint64_t)params->cryptoff;
	entry->crypt_file_end = entry->crypt_file_start + (uint64_t)params->cryptsize;
	ace6_fp_aes128_expand_key(params->work16, entry->work_rk);
	entry->records = recs;
	entry->records_bytes = rec_bytes;
	entry->mem_ops = reg->mem_ops;
	__atomic_store_n(&entry->refcnt, 1u, __ATOMIC_RELAXED);
	__atomic_store_n(&entry->pager_bound, 0u, __ATOMIC_RELAXED);
	__atomic_store_n(&entry->pages_decrypted, 0ULL, __ATOMIC_RELAXED);
	__atomic_store_n(&entry->decrypt_errors, 0ULL, __ATOMIC_RELAXED);

	Ace6FpEntry *old_entry = NULL;
	bool idempotent_hit = false;
	int32_t rc = ACE6_FP_OK;
	uint64_t assigned_gen = 0ULL;
	uint64_t assigned_handle = 0ULL;

	ace6_fp_reg_lock(reg);
	uint32_t limit = reg->max_entries;
	if (limit > ACE6_FP_MAX_ENTRIES) {
		limit = ACE6_FP_MAX_ENTRIES;
	}
	int32_t match_idx = -1;
	int32_t free_idx = -1;
	for (uint32_t i = 0u; i < limit; i++) {
		Ace6FpEntry *cur = reg->slots[i];
		if (cur == NULL) {
			if (free_idx < 0) {
				free_idx = (int32_t)i;
			}
			continue;
		}
		if (ace6_fp_key_equal(&cur->key, &entry->key)) {
			match_idx = (int32_t)i;
			break;
		}
	}

	uint64_t cur_rec_bytes = __atomic_load_n(&reg->stats.total_record_bytes, __ATOMIC_RELAXED);
	uint64_t cur_pages = __atomic_load_n(&reg->stats.total_pages, __ATOMIC_RELAXED);

	if (match_idx >= 0) {
		Ace6FpEntry *existing = reg->slots[match_idx];
		if (ace6_fp_entry_content_identical(existing, entry)) {
			idempotent_hit = true;
			assigned_gen = existing->generation;
			assigned_handle = existing->handle;
			(void)__atomic_fetch_add(&reg->stats.idempotent_hits, 1ULL, __ATOMIC_RELAXED);
		} else if (require_replace_flag && (params->flags & ACE6_FP_FLAG_REPLACE) == 0u) {
			rc = ACE6_FP_ERR_EXISTS;
		} else {
			uint64_t base_bytes = (cur_rec_bytes >= (uint64_t)existing->records_bytes)
			    ? (cur_rec_bytes - (uint64_t)existing->records_bytes) : 0ULL;
			uint64_t base_pages = (cur_pages >= (uint64_t)existing->page_count)
			    ? (cur_pages - (uint64_t)existing->page_count) : 0ULL;
			if ((uint64_t)rec_bytes > reg->max_total_record_bytes - base_bytes) {
				rc = ACE6_FP_ERR_BOUNDS;
			} else if (reg->next_generation >= ACE6_FP_GEN_MAX) {
				rc = ACE6_FP_ERR_BUSY;
			} else {
				old_entry = existing;
				assigned_gen = ++reg->next_generation;
				assigned_handle = ace6_fp_handle_make(assigned_gen, (uint32_t)match_idx);
				entry->generation = assigned_gen;
				entry->handle = assigned_handle;
				reg->slots[match_idx] = entry;
				__atomic_store_n(&reg->stats.total_record_bytes,
				    base_bytes + (uint64_t)rec_bytes, __ATOMIC_RELAXED);
				__atomic_store_n(&reg->stats.total_pages,
				    base_pages + (uint64_t)entry->page_count, __ATOMIC_RELAXED);
				(void)__atomic_fetch_add(&reg->stats.reg_total, 1ULL, __ATOMIC_RELAXED);
				(void)__atomic_fetch_add(&reg->stats.reg_replaced, 1ULL, __ATOMIC_RELAXED);
			}
		}
	} else if (free_idx < 0) {
		rc = ACE6_FP_ERR_FULL;
	} else if ((uint64_t)rec_bytes > reg->max_total_record_bytes - cur_rec_bytes) {
		rc = ACE6_FP_ERR_BOUNDS;
	} else if (reg->next_generation >= ACE6_FP_GEN_MAX) {
		rc = ACE6_FP_ERR_BUSY;
	} else {
		assigned_gen = ++reg->next_generation;
		assigned_handle = ace6_fp_handle_make(assigned_gen, (uint32_t)free_idx);
		entry->generation = assigned_gen;
		entry->handle = assigned_handle;
		reg->slots[free_idx] = entry;
		__atomic_store_n(&reg->stats.total_record_bytes,
		    cur_rec_bytes + (uint64_t)rec_bytes, __ATOMIC_RELAXED);
		__atomic_store_n(&reg->stats.total_pages,
		    cur_pages + (uint64_t)entry->page_count, __ATOMIC_RELAXED);
		(void)__atomic_fetch_add(&reg->stats.reg_count, 1ULL, __ATOMIC_RELEASE);
		(void)__atomic_fetch_add(&reg->stats.reg_total, 1ULL, __ATOMIC_RELAXED);
	}
	ace6_fp_reg_unlock(reg);

	if (rc != ACE6_FP_OK || idempotent_hit) {
		ace6_fp_entry_destroy_unlocked(entry);
	}
	if (old_entry != NULL) {
		ace6_fp_entry_release(old_entry);
	}
	if (rc == ACE6_FP_OK) {
		if (handle_out != NULL) {
			*handle_out = assigned_handle;
		}
		if (generation_out != NULL) {
			*generation_out = assigned_gen;
		}
	}
	return rc;
}

static inline int32_t
ace6_fp_registry_register(Ace6FpRegistry *reg, const Ace6FpRegParams *params,
    uint64_t *generation_out)
{
	return ace6_fp_registry_register_impl(reg, params, false, NULL, generation_out);
}

static inline int32_t
ace6_fp_registry_register_req(Ace6FpRegistry *reg, const struct ace6_fp_reg_req *req,
    const Ace6FpPageRecord *copied_records, uint64_t *handle_out)
{
	Ace6FpRegParams rp;
	int32_t rc = ace6_fp_reg_params_from_req(req, copied_records, &rp);
	if (rc != ACE6_FP_OK) {
		return rc;
	}
	rc = ace6_fp_registry_register_impl(reg, &rp, true, handle_out, NULL);
	ace6_fp_secure_zero(rp.work16, sizeof(rp.work16));
	return rc;
}

/*
 * Remove a specific slice by exact (fsid_val0, fsid_val1, fileid, slice_offset).
 */
static inline int32_t
ace6_fp_registry_unregister(Ace6FpRegistry *reg, const Ace6FpSliceKey *key)
{
	if (reg == NULL || key == NULL) {
		return ACE6_FP_ERR_INVAL;
	}
	Ace6FpEntry *removed = NULL;

	ace6_fp_reg_lock(reg);
	uint32_t limit = reg->max_entries;
	if (limit > ACE6_FP_MAX_ENTRIES) {
		limit = ACE6_FP_MAX_ENTRIES;
	}
	for (uint32_t i = 0u; i < limit; i++) {
		Ace6FpEntry *cur = reg->slots[i];
		if (cur != NULL && ace6_fp_key_equal(&cur->key, key)) {
			removed = cur;
			reg->slots[i] = NULL;
			uint64_t cur_bytes = __atomic_load_n(&reg->stats.total_record_bytes,
			    __ATOMIC_RELAXED);
			uint64_t next_bytes = (cur_bytes >= (uint64_t)cur->records_bytes)
			    ? (cur_bytes - (uint64_t)cur->records_bytes) : 0ULL;
			uint64_t cur_pages = __atomic_load_n(&reg->stats.total_pages, __ATOMIC_RELAXED);
			uint64_t next_pages = (cur_pages >= (uint64_t)cur->page_count)
			    ? (cur_pages - (uint64_t)cur->page_count) : 0ULL;
			__atomic_store_n(&reg->stats.total_record_bytes, next_bytes, __ATOMIC_RELAXED);
			__atomic_store_n(&reg->stats.total_pages, next_pages, __ATOMIC_RELAXED);
			(void)__atomic_fetch_sub(&reg->stats.reg_count, 1ULL, __ATOMIC_RELEASE);
			(void)__atomic_fetch_add(&reg->stats.reg_removed, 1ULL, __ATOMIC_RELAXED);
			break;
		}
	}
	ace6_fp_reg_unlock(reg);

	if (removed == NULL) {
		return ACE6_FP_ERR_NOT_FOUND;
	}
	ace6_fp_entry_release(removed);
	return ACE6_FP_OK;
}

/*
 * Remove all slices belonging to a given inode (fsid_val0, fsid_val1, fileid).
 * Useful on vnode reclaim or app reinstall. Returns number of slices removed.
 */
static inline uint32_t
ace6_fp_registry_unregister_inode(Ace6FpRegistry *reg,
    int32_t fsid_val0, int32_t fsid_val1, uint64_t fileid)
{
	if (reg == NULL || fileid == 0ULL) {
		return 0u;
	}
	uint32_t total_removed = 0u;
	for (;;) {
		Ace6FpEntry *removed = NULL;
		ace6_fp_reg_lock(reg);
		uint32_t limit = reg->max_entries;
		if (limit > ACE6_FP_MAX_ENTRIES) {
			limit = ACE6_FP_MAX_ENTRIES;
		}
		for (uint32_t i = 0u; i < limit; i++) {
			Ace6FpEntry *cur = reg->slots[i];
			if (cur != NULL &&
			    cur->key.fsid_val0 == fsid_val0 &&
			    cur->key.fsid_val1 == fsid_val1 &&
			    cur->key.fileid == fileid) {
				removed = cur;
				reg->slots[i] = NULL;
				uint64_t cur_bytes = __atomic_load_n(&reg->stats.total_record_bytes,
				    __ATOMIC_RELAXED);
				uint64_t next_bytes = (cur_bytes >= (uint64_t)cur->records_bytes)
				    ? (cur_bytes - (uint64_t)cur->records_bytes) : 0ULL;
				uint64_t cur_pages = __atomic_load_n(&reg->stats.total_pages,
				    __ATOMIC_RELAXED);
				uint64_t next_pages = (cur_pages >= (uint64_t)cur->page_count)
				    ? (cur_pages - (uint64_t)cur->page_count) : 0ULL;
				__atomic_store_n(&reg->stats.total_record_bytes,
				    next_bytes, __ATOMIC_RELAXED);
				__atomic_store_n(&reg->stats.total_pages,
				    next_pages, __ATOMIC_RELAXED);
				(void)__atomic_fetch_sub(&reg->stats.reg_count, 1ULL, __ATOMIC_RELEASE);
				(void)__atomic_fetch_add(&reg->stats.reg_removed, 1ULL, __ATOMIC_RELAXED);
				break;
			}
		}
		ace6_fp_reg_unlock(reg);
		if (removed == NULL) {
			break;
		}
		ace6_fp_entry_release(removed);
		total_removed++;
	}
	return total_removed;
}

/*
 * Unregister by UAPI struct ace6_fp_unreg_req:
 *   - cpu_type == 0: remove all slices for (dev, ino)
 *   - cpu_type != 0: remove slice matching (dev, ino, cpu_type, cpu_subtype)
 */
static inline int32_t
ace6_fp_registry_unregister_req(Ace6FpRegistry *reg,
    const struct ace6_fp_unreg_req *req, uint32_t *removed_out)
{
	if (removed_out != NULL) {
		*removed_out = 0u;
	}
	if (reg == NULL) {
		return ACE6_FP_ERR_INVAL;
	}
	int32_t vrc = ace6_fp_validate_unreg_req(req);
	if (vrc != ACE6_FP_OK) {
		return vrc;
	}
	if (req->cpu_type == 0u) {
		uint32_t n = ace6_fp_registry_unregister_inode(reg, (int32_t)req->dev, 0, req->ino);
		if (removed_out != NULL) {
			*removed_out = n;
		}
		return (n > 0u) ? ACE6_FP_OK : ACE6_FP_ERR_NOT_FOUND;
	}

	Ace6FpEntry *removed = NULL;
	uint32_t masked_sub = req->cpu_subtype & ACE6_FP_SUBTYPE_MASK;

	ace6_fp_reg_lock(reg);
	uint32_t limit = reg->max_entries;
	if (limit > ACE6_FP_MAX_ENTRIES) {
		limit = ACE6_FP_MAX_ENTRIES;
	}
	int32_t exact_idx = -1;
	int32_t masked_idx = -1;
	for (uint32_t i = 0u; i < limit; i++) {
		Ace6FpEntry *cur = reg->slots[i];
		if (cur == NULL ||
		    cur->key.fsid_val0 != (int32_t)req->dev ||
		    cur->key.fsid_val1 != 0 ||
		    cur->key.fileid != req->ino ||
		    cur->cpu_type != req->cpu_type) {
			continue;
		}
		if (cur->cpu_subtype == req->cpu_subtype) {
			exact_idx = (int32_t)i;
			break;
		}
		if (masked_idx < 0 &&
		    (cur->cpu_subtype & ACE6_FP_SUBTYPE_MASK) == masked_sub) {
			masked_idx = (int32_t)i;
		}
	}
	int32_t idx = (exact_idx >= 0) ? exact_idx : masked_idx;
	if (idx >= 0) {
		removed = reg->slots[idx];
		reg->slots[idx] = NULL;
		uint64_t cur_bytes = __atomic_load_n(&reg->stats.total_record_bytes, __ATOMIC_RELAXED);
		uint64_t next_bytes = (cur_bytes >= (uint64_t)removed->records_bytes)
		    ? (cur_bytes - (uint64_t)removed->records_bytes) : 0ULL;
		uint64_t cur_pages = __atomic_load_n(&reg->stats.total_pages, __ATOMIC_RELAXED);
		uint64_t next_pages = (cur_pages >= (uint64_t)removed->page_count)
		    ? (cur_pages - (uint64_t)removed->page_count) : 0ULL;
		__atomic_store_n(&reg->stats.total_record_bytes, next_bytes, __ATOMIC_RELAXED);
		__atomic_store_n(&reg->stats.total_pages, next_pages, __ATOMIC_RELAXED);
		(void)__atomic_fetch_sub(&reg->stats.reg_count, 1ULL, __ATOMIC_RELEASE);
		(void)__atomic_fetch_add(&reg->stats.reg_removed, 1ULL, __ATOMIC_RELAXED);
	}
	ace6_fp_reg_unlock(reg);

	if (removed == NULL) {
		return ACE6_FP_ERR_NOT_FOUND;
	}
	ace6_fp_entry_release(removed);
	if (removed_out != NULL) {
		*removed_out = 1u;
	}
	return ACE6_FP_OK;
}

/*
 * Lookup opaque handle for XNU text_crypter_create() under caller's read lock.
 * Matches (fsid_val0, fsid_val1, fileid, cpu_type, cpu_subtype) + optional
 * file_size anti-inode-reuse check, with masked-subtype fallback.
 */
static inline uint64_t
ace6_fp_lookup_handle_unlocked(Ace6FpRegistry *reg,
    int32_t fsid_val0, int32_t fsid_val1, uint64_t fileid, uint64_t file_size,
    uint32_t cpu_type, uint32_t cpu_subtype)
{
	if (reg == NULL || fileid == 0ULL) {
		return 0ULL;
	}
	uint32_t limit = reg->max_entries;
	if (limit > ACE6_FP_MAX_ENTRIES) {
		limit = ACE6_FP_MAX_ENTRIES;
	}
	const Ace6FpEntry *exact = NULL;
	const Ace6FpEntry *masked = NULL;
	const Ace6FpEntry *sole = NULL;
	uint32_t inode_matches = 0u;
	uint32_t masked_sub = cpu_subtype & ACE6_FP_SUBTYPE_MASK;

	for (uint32_t i = 0u; i < limit; i++) {
		const Ace6FpEntry *cur = reg->slots[i];
		if (cur == NULL ||
		    cur->key.fsid_val0 != fsid_val0 ||
		    cur->key.fsid_val1 != fsid_val1 ||
		    cur->key.fileid != fileid) {
			continue;
		}
		if (file_size > 0ULL && cur->file_size > 0ULL && cur->file_size != file_size) {
			continue;
		}
		inode_matches++;
		sole = cur;
		if (cpu_type != 0u && cur->cpu_type == cpu_type) {
			if (cur->cpu_subtype == cpu_subtype) {
				exact = cur;
				break;
			}
			if (masked == NULL &&
			    (cur->cpu_subtype & ACE6_FP_SUBTYPE_MASK) == masked_sub) {
				masked = cur;
			}
		}
	}
	const Ace6FpEntry *chosen = exact;
	if (chosen == NULL && masked != NULL) {
		chosen = masked;
	} else if (chosen == NULL && cpu_type == 0u && inode_matches == 1u) {
		chosen = sole;
	}
	if (chosen != NULL) {
		(void)__atomic_fetch_add(&reg->stats.hit_attach, 1ULL, __ATOMIC_RELAXED);
		return chosen->handle;
	}
	(void)__atomic_fetch_add(&reg->stats.miss_attach, 1ULL, __ATOMIC_RELAXED);
	return 0ULL;
}

static inline uint64_t
ace6_fp_registry_lookup_handle(Ace6FpRegistry *reg,
    int32_t fsid_val0, int32_t fsid_val1, uint64_t fileid, uint64_t file_size,
    uint32_t cpu_type, uint32_t cpu_subtype)
{
	if (reg == NULL || fileid == 0ULL) {
		return 0ULL;
	}
	ace6_fp_reg_lock(reg);
	uint64_t h = ace6_fp_lookup_handle_unlocked(
	    reg, fsid_val0, fsid_val1, fileid, file_size, cpu_type, cpu_subtype);
	ace6_fp_reg_unlock(reg);
	return h;
}

/*
 * Lookup and retain an entry by exact (fsid_val0, fsid_val1, fileid, slice_offset).
 * Caller MUST call ace6_fp_entry_release() on a non-NULL return.
 */
static inline Ace6FpEntry *
ace6_fp_registry_attach(Ace6FpRegistry *reg, const Ace6FpSliceKey *key)
{
	if (reg == NULL || key == NULL) {
		return NULL;
	}
	Ace6FpEntry *found = NULL;

	ace6_fp_reg_lock(reg);
	uint32_t limit = reg->max_entries;
	if (limit > ACE6_FP_MAX_ENTRIES) {
		limit = ACE6_FP_MAX_ENTRIES;
	}
	for (uint32_t i = 0u; i < limit; i++) {
		Ace6FpEntry *cur = reg->slots[i];
		if (cur != NULL && ace6_fp_key_equal(&cur->key, key)) {
			if (ace6_fp_entry_retain(cur)) {
				found = cur;
			}
			break;
		}
	}
	ace6_fp_reg_unlock(reg);

	if (found != NULL) {
		(void)__atomic_fetch_add(&reg->stats.hit_attach, 1ULL, __ATOMIC_RELAXED);
	} else {
		(void)__atomic_fetch_add(&reg->stats.miss_attach, 1ULL, __ATOMIC_RELAXED);
	}
	return found;
}

/*
 * Lookup and retain an entry by (fsid_val0, fsid_val1, fileid, cpu_type, cpu_subtype).
 */
static inline Ace6FpEntry *
ace6_fp_registry_attach_cpu(Ace6FpRegistry *reg,
    int32_t fsid_val0, int32_t fsid_val1, uint64_t fileid,
    uint32_t cpu_type, uint32_t cpu_subtype)
{
	if (reg == NULL || fileid == 0ULL) {
		return NULL;
	}
	Ace6FpEntry *found = NULL;

	ace6_fp_reg_lock(reg);
	uint32_t limit = reg->max_entries;
	if (limit > ACE6_FP_MAX_ENTRIES) {
		limit = ACE6_FP_MAX_ENTRIES;
	}
	Ace6FpEntry *cand_masked = NULL;
	Ace6FpEntry *cand_sole = NULL;
	uint32_t inode_matches = 0u;
	uint32_t masked_sub = cpu_subtype & ACE6_FP_SUBTYPE_MASK;

	for (uint32_t i = 0u; i < limit; i++) {
		Ace6FpEntry *cur = reg->slots[i];
		if (cur == NULL ||
		    cur->key.fsid_val0 != fsid_val0 ||
		    cur->key.fsid_val1 != fsid_val1 ||
		    cur->key.fileid != fileid) {
			continue;
		}
		inode_matches++;
		cand_sole = cur;
		if (cpu_type != 0u && cur->cpu_type == cpu_type) {
			if (cur->cpu_subtype == cpu_subtype) {
				found = cur;
				break;
			}
			if (cand_masked == NULL &&
			    (cur->cpu_subtype & ACE6_FP_SUBTYPE_MASK) == masked_sub) {
				cand_masked = cur;
			}
		}
	}
	if (found == NULL && cand_masked != NULL) {
		found = cand_masked;
	} else if (found == NULL && cpu_type == 0u && inode_matches == 1u) {
		found = cand_sole;
	}
	if (found != NULL && !ace6_fp_entry_retain(found)) {
		found = NULL;
	}
	ace6_fp_reg_unlock(reg);

	if (found != NULL) {
		(void)__atomic_fetch_add(&reg->stats.hit_attach, 1ULL, __ATOMIC_RELAXED);
	} else {
		(void)__atomic_fetch_add(&reg->stats.miss_attach, 1ULL, __ATOMIC_RELAXED);
	}
	return found;
}

/*
 * Lookup and retain the slice for (fsid_val0, fsid_val1, fileid) whose encrypted
 * file range [crypt_file_start, crypt_file_end) contains file_offset.
 */
static inline Ace6FpEntry *
ace6_fp_registry_attach_by_file_offset(Ace6FpRegistry *reg,
    int32_t fsid_val0, int32_t fsid_val1, uint64_t fileid, uint64_t file_offset)
{
	if (reg == NULL || fileid == 0ULL) {
		return NULL;
	}
	Ace6FpEntry *found = NULL;

	ace6_fp_reg_lock(reg);
	uint32_t limit = reg->max_entries;
	if (limit > ACE6_FP_MAX_ENTRIES) {
		limit = ACE6_FP_MAX_ENTRIES;
	}
	for (uint32_t i = 0u; i < limit; i++) {
		Ace6FpEntry *cur = reg->slots[i];
		if (cur != NULL &&
		    cur->key.fsid_val0 == fsid_val0 &&
		    cur->key.fsid_val1 == fsid_val1 &&
		    cur->key.fileid == fileid &&
		    file_offset >= cur->crypt_file_start &&
		    file_offset < cur->crypt_file_end) {
			if (ace6_fp_entry_retain(cur)) {
				found = cur;
			}
			break;
		}
	}
	ace6_fp_reg_unlock(reg);

	if (found != NULL) {
		(void)__atomic_fetch_add(&reg->stats.hit_attach, 1ULL, __ATOMIC_RELAXED);
	} else {
		(void)__atomic_fetch_add(&reg->stats.miss_attach, 1ULL, __ATOMIC_RELAXED);
	}
	return found;
}

/*
 * Flush all active entries from the registry (matches ACE6_FP_IOC_FLUSH_ALL).
 * Releases every entry outside the lock; any entry still retained by an active
 * caller remains valid until that caller drops its final reference.
 */
static inline uint32_t
ace6_fp_registry_flush_all(Ace6FpRegistry *reg)
{
	if (reg == NULL) {
		return 0u;
	}
	uint32_t flushed = 0u;
	for (;;) {
		Ace6FpEntry *e = NULL;
		ace6_fp_reg_lock(reg);
		uint32_t limit = reg->max_entries;
		if (limit > ACE6_FP_MAX_ENTRIES) {
			limit = ACE6_FP_MAX_ENTRIES;
		}
		for (uint32_t i = 0u; i < limit; i++) {
			if (reg->slots[i] != NULL) {
				e = reg->slots[i];
				reg->slots[i] = NULL;
				uint64_t cur_bytes = __atomic_load_n(&reg->stats.total_record_bytes,
				    __ATOMIC_RELAXED);
				uint64_t next_bytes = (cur_bytes >= (uint64_t)e->records_bytes)
				    ? (cur_bytes - (uint64_t)e->records_bytes) : 0ULL;
				uint64_t cur_pages = __atomic_load_n(&reg->stats.total_pages,
				    __ATOMIC_RELAXED);
				uint64_t next_pages = (cur_pages >= (uint64_t)e->page_count)
				    ? (cur_pages - (uint64_t)e->page_count) : 0ULL;
				__atomic_store_n(&reg->stats.total_record_bytes,
				    next_bytes, __ATOMIC_RELAXED);
				__atomic_store_n(&reg->stats.total_pages,
				    next_pages, __ATOMIC_RELAXED);
				(void)__atomic_fetch_sub(&reg->stats.reg_count, 1ULL, __ATOMIC_RELEASE);
				(void)__atomic_fetch_add(&reg->stats.reg_removed, 1ULL, __ATOMIC_RELAXED);
				break;
			}
		}
		ace6_fp_reg_unlock(reg);
		if (e == NULL) {
			break;
		}
		ace6_fp_entry_release(e);
		flushed++;
	}
	return flushed;
}

static inline void
ace6_fp_registry_destroy(Ace6FpRegistry *reg)
{
	(void)ace6_fp_registry_flush_all(reg);
}
#endif
