/* SPDX-License-Identifier: MIT */
#include "../../bsd/sys/ace6_battery.h"

enum { PLQ_CHARGE_LUN = 5, PLQ_CHARGE_CV_OFFSET = 0x48a51f };

static uint8_t charge_cv_record[ACE6_CHARGE_CV_RECORD_SIZE];
static bool charge_cv_available;

/* The scan runs before publishing the block devices or starting their queue.
 * The only Android partition data copied out is the charger service record.
 * The temporary LUN capacity cannot change the Darwin devices' bounds. */
static bool
plq_read_charge_cv(uint8_t *scratch)
{
    static const uint8_t reserve_type[16] = {
        0xf0, 0x60, 0x50, 0xcc, 0x81, 0x60, 0xcc, 0x4a, 0xb5, 0xae, 0x12, 0xce, 0x5e, 0x5f, 0xd8, 0x2a,
    };
    uint64_t capacity;
    if (plq_ufs_issue(0x25, PLQ_CHARGE_LUN, 0, 0, 0) ||
        !plq110_ufs_parse_capacity10(plq->data_va, &capacity) || !plq_read_gpt(PLQ_CHARGE_LUN, capacity, scratch))
        return false;
    const uint8_t *table = scratch + 2 * PLQ_UFS_BLOCK;
    uint64_t start = 0, length = 0;
    for (uint32_t i = 0; i < plq_gpt_u32(scratch + 80); i++) {
        const uint8_t *entry = table + i * 128u;
        if (plq_gpt_zero(entry, 16) || !plq_gpt_name(entry, "oplusreserve1")) continue;
        if (length || !plq_gpt_equal(entry, reserve_type, sizeof(reserve_type))) return false;
        start = plq_gpt_u64(entry + 32);
        length = plq_gpt_u64(entry + 40) - start + 1;
    }
    const uint32_t block = PLQ_CHARGE_CV_OFFSET / PLQ_UFS_BLOCK;
    const uint32_t offset = PLQ_CHARGE_CV_OFFSET % PLQ_UFS_BLOCK;
    _Static_assert(PLQ_CHARGE_CV_OFFSET % PLQ_UFS_BLOCK + ACE6_CHARGE_CV_RECORD_SIZE <= PLQ_UFS_BLOCK,
        "charge CV record spans blocks");
    if (block >= length || plq_ufs_issue(0x28, PLQ_CHARGE_LUN, capacity, (uint32_t)(start + block), 1))
        return false;
    memcpy(charge_cv_record, plq->data_va + offset, sizeof(charge_cv_record));
    return true;
}

bool
ace6_ufs_charge_cv_record(uint8_t out[ACE6_CHARGE_CV_RECORD_SIZE])
{
    if (!charge_cv_available) return false;
    memcpy(out, charge_cv_record, sizeof(charge_cv_record));
    return true;
}
