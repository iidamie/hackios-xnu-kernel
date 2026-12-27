/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CHARGE_CV_H
#define ACE6_CHARGE_CV_H

#include <sys/ace6_battery.h>
#include "../adsp/Ace6PmicControl.h"

struct ace6_charge_cv {
    uint32_t cycles, fv_mv, vct_mv;
};

static inline bool
ace6_charge_cv_decode(const uint8_t *raw, size_t bytes, struct ace6_charge_cv *cv)
{
    static const uint8_t tag[] = "cycle_cv_down";
    if (bytes != ACE6_CHARGE_CV_RECORD_SIZE) return false;
    for (size_t i = 0; i < sizeof(tag); i++) {
        if (raw[i] != tag[i]) return false;
    }
    struct ace6_charge_cv decoded = {
        ace6_battery_word(raw + 16), ace6_battery_word(raw + 20), ace6_battery_word(raw + 24),
    };
    if (decoded.cycles > 5000 || decoded.fv_mv > 150 || decoded.vct_mv > 180) return false;
    *cv = decoded;
    return true;
}

static inline uint32_t
ace6_charge_cv_step(uint32_t current, uint32_t target)
{
    const uint32_t step = 20; /* PLQ110 oplus_spec,dec_step. */
    if (target > current && target - current > step) return current + step;
    if (current > target && current - target > step) return current - step;
    return target;
}

/* PLQ110 full CV policy, with the SN28 cycle counter as its aging input.
 * Compute the prospective record in memory. The caller owns persistence
 * and must not recommit this snapshot as if Android had stored it. */
static inline bool
ace6_charge_cv_effective(struct ace6_charge_cv record, int32_t cycles, int32_t delta_mv,
    struct ace6_charge_cv *effective)
{
    static const uint8_t fv[] = { 0, 20, 40, 40, 60, 60 };
    static const uint8_t vct[] = { 100, 120, 140, 140, 160, 160 };
    if (cycles < 0 || cycles > 5000 || delta_mv < -100 || delta_mv > 100) return false;
    unsigned index = (unsigned)cycles / 200;
    if (index >= sizeof(fv)) index = sizeof(fv) - 1;
    int fv_target = fv[index] - delta_mv, vct_target = vct[index] - delta_mv;
    uint32_t fv_mv = fv_target > 0 ? (uint32_t)fv_target : 0;
    uint32_t vct_mv = vct_target > 0 ? (uint32_t)vct_target : 0;
    if (record.fv_mv != fv_mv || record.vct_mv != vct_mv) {
        if (record.cycles == 0 || (uint32_t)cycles >= record.cycles + 20 ||
            !record.fv_mv || !record.vct_mv) {
            record.cycles = (uint32_t)cycles;
            record.fv_mv = ace6_charge_cv_step(record.fv_mv, fv_mv);
            record.vct_mv = ace6_charge_cv_step(record.vct_mv, vct_mv);
        } else if ((uint32_t)cycles < record.cycles) {
            record = (struct ace6_charge_cv){ (uint32_t)cycles, fv_mv, vct_mv };
        }
        if (record.fv_mv > 150) record.fv_mv = 150;
        if (record.vct_mv > 180) record.vct_mv = 180;
    }
    *effective = record;
    return true;
}
#endif
