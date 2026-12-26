/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CHARGE_VOTES_H
#define ACE6_CHARGE_VOTES_H

enum {
    ACE6_CHARGE_VOTE_SUSPEND = 1u << 0,
    ACE6_CHARGE_VOTE_DISABLE = 1u << 1,
    ACE6_CHARGE_VOTE_ICL = 1u << 2,
    ACE6_CHARGE_VOTE_FCC = 1u << 3,
    ACE6_CHARGE_VOTE_FV = 1u << 4,
};

struct ace6_charge_votes {
    uint32_t available, stop;
    uint32_t icl_ua, fcc_ua, fv_mv;
};

/* MIN votes and SET_ANY votes use independent results. Zero is an effective
 * limit, and a missing provider cannot accidentally remove a stop. */
static inline void
ace6_charge_min_vote(struct ace6_charge_votes *votes, uint32_t field, uint32_t value)
{
    uint32_t *limit = field == ACE6_CHARGE_VOTE_ICL ? &votes->icl_ua :
        field == ACE6_CHARGE_VOTE_FCC ? &votes->fcc_ua : &votes->fv_mv;
    if (!(votes->available & field) || value < *limit) *limit = value;
    votes->available |= field;
}

static inline void
ace6_charge_stop_vote(struct ace6_charge_votes *votes, uint32_t field, bool active)
{
    votes->available |= field;
    if (active) votes->stop |= field;
}

static inline bool
ace6_charge_votes_allow(const struct ace6_charge_votes *votes)
{
    const uint32_t required = ACE6_CHARGE_VOTE_SUSPEND | ACE6_CHARGE_VOTE_DISABLE |
        ACE6_CHARGE_VOTE_ICL | ACE6_CHARGE_VOTE_FCC | ACE6_CHARGE_VOTE_FV;
    return (votes->available & required) == required && !votes->stop &&
        votes->icl_ua && votes->fcc_ua && votes->fv_mv;
}
#endif
