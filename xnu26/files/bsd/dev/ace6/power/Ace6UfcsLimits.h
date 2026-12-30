/* SPDX-License-Identifier: MIT */
#ifndef ACE6_UFCS_LIMITS_H
#define ACE6_UFCS_LIMITS_H

#include "Ace6BatteryRead.h"

enum { ACE6_UFCS_TARGET_MV = 11000, ACE6_UFCS_BOARD_MAX_MA = 10950 };
enum { ACE6_UFCS_IMPEDANCE_SAMPLES = 10 };

struct ace6_ufcs_caps {
	struct ace6_ufcs_pdo pdo[ACE6_UFCS_PDO_MAX];
	unsigned pdo_count;
	uint64_t emark;
	uint32_t vendor_limit_ma;
};

struct ace6_ufcs_source_info {
	uint32_t mv, ma;
	int connector_c, adapter_c;
};

struct ace6_ufcs_impedance {
	uint32_t mohms[ACE6_UFCS_IMPEDANCE_SAMPLES];
	uint64_t sum_mohms;
	unsigned next;
};

static inline struct ace6_ufcs_source_info
ace6_ufcs_source_info(uint32_t low, uint32_t high)
{
	return (struct ace6_ufcs_source_info){
		.mv = (low >> 16) * 10, .ma = (low & 0xffff) * 10,
		.connector_c = (int)(high & 0xff) - 50, .adapter_c = (int)((high >> 8) & 0xff) - 50,
	};
}

/* PLQ110's impedance unit resolves to the ufcs_mos node. Update only
 * with fresh source and gauge measurements from active 2S BYPASS. The
 * caller initializes history for each attachment as stock does. */
static inline bool
ace6_ufcs_mos_vote(struct ace6_ufcs_impedance *history, const struct ace6_ufcs_source_info *source,
    int32_t min_cell_mv, uint32_t *vote_ma)
{
	if (!source->mv || source->mv > UINT16_MAX * 10u || !source->ma ||
	    min_cell_mv <= 0 || min_cell_mv > ACE6_UFCS_TARGET_MV / 2) return false;

	int32_t drop_mv = (int32_t)source->mv - 2 * min_cell_mv;
	uint32_t mohms = drop_mv > 0 ? (uint32_t)drop_mv * 1000 / source->ma : 0;
	history->sum_mohms -= history->mohms[history->next];
	history->mohms[history->next] = mohms;
	history->next = (history->next + 1) % ACE6_UFCS_IMPEDANCE_SAMPLES;
	history->sum_mohms += mohms;
	uint32_t average = history->sum_mohms / ACE6_UFCS_IMPEDANCE_SAMPLES;
	static const struct { uint16_t threshold, ma; } drops[] = {
		{ 125, 10000 }, { 130, 8000 }, { 190, 5000 }, { 250, 4000 },
		{ 340, 3000 }, { 380, 2000 }, { 480, 0 },
	};
	*vote_ma = 11000;
	for (unsigned i = 0; i < sizeof(drops) / sizeof(drops[0]) && average >= drops[i].threshold; i++)
		*vote_ma = drops[i].ma;
	return true;
}

static inline uint32_t
ace6_ufcs_bypass_start_mv(int32_t cell_mv)
{
	/* Stock UFCS startup uses twice the highest cell for the 2S pack,
	 * rounds down to 100 mV and adds 450 mV for BYPASS. */
	if (cell_mv <= 0 || cell_mv > ACE6_UFCS_TARGET_MV / 2) return 0;
	uint32_t mv = (uint32_t)cell_mv * 2 / 100 * 100 + 450;
	return mv <= ACE6_UFCS_TARGET_MV ? mv : 0;
}

static inline uint32_t
ace6_ufcs_vendor_limit(const uint64_t *words, unsigned count)
{
	if (count > ACE6_UFCS_PDO_MAX) return 0;
	uint32_t limit = 0;
	for (unsigned i = 0; i < count; i++) {
		uint64_t entry = words[i];
		uint32_t max_mv = ((entry >> 16) & 0xffff) * 10;
		uint32_t max_ma = (entry & 0xffff) * 10;
		/* Only UFCS entries that cover the actual board target contribute. */
		if (((entry >> 32) & 7) == 0 && max_mv >= ACE6_UFCS_TARGET_MV && max_ma > limit)
			limit = max_ma;
	}
	return limit;
}

static inline uint32_t
ace6_ufcs_source_ceiling_ma(const struct ace6_ufcs_caps *caps, uint32_t mv, uint32_t policy_ma)
{
	uint32_t cable_mv = ((caps->emark >> 16) & 0xffff) * 10;
	uint32_t cable_ma = (caps->emark & 0xffff) * 10;
	unsigned version = (caps->emark >> 32) & 0xff;
	/* Report an upper bound for the private OnePlus path only when
	 * the cable declares its class and a sufficient voltage rating. */
	if (!mv || ((caps->emark >> 40) & 3) != 2 || cable_mv < ACE6_UFCS_TARGET_MV ||
	    mv > ACE6_UFCS_TARGET_MV || !cable_ma || !caps->vendor_limit_ma ||
	    caps->pdo_count > ACE6_UFCS_PDO_MAX) return 0;
	static const uint16_t rated_ma[] = { 10000, 12000, 13700, 15000, 20000, 24000 };
	uint32_t rated = version == 0 ? 6500 : version >= 6 && version <= 11 ?
	    rated_ma[version - 6] : cable_ma;
	uint32_t ceiling = ACE6_UFCS_BOARD_MAX_MA;
	if (rated < ceiling) ceiling = rated;
	if (cable_ma < ceiling) ceiling = cable_ma;
	if (caps->vendor_limit_ma < ceiling) ceiling = caps->vendor_limit_ma;
	if (policy_ma < ceiling) ceiling = policy_ma;

	uint32_t best = 0;
	for (unsigned i = 0; i < caps->pdo_count; i++) {
		const struct ace6_ufcs_pdo *pdo = &caps->pdo[i];
		if (!pdo->step_mv || !pdo->step_ma || mv < pdo->min_mv || mv > pdo->max_mv ||
		    (mv - pdo->min_mv) % pdo->step_mv != 0) continue;
		uint32_t ma = ceiling < pdo->max_ma ? ceiling : pdo->max_ma;
		if (ma < pdo->min_ma) continue;
		ma -= (ma - pdo->min_ma) % pdo->step_ma;
		if (ma > best) best = ma;
	}
	return best;
}

#endif
