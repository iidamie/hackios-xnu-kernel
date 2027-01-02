/* SPDX-License-Identifier: MIT */
#ifndef ACE6_UFCS_FULL_H
#define ACE6_UFCS_FULL_H

#include <sys/ace6_battery.h>
#include "Ace6UfcsBtb.h"

/* Current thresholds and status from the charge temperature policy. */
struct ace6_ufcs_full_temperature {
	int32_t cool_decic;
	bool warm;
};

enum { ACE6_UFCS_COOL_NORMAL_SW_FULL_MV = 4570, ACE6_UFCS_NORMAL_HW_FULL_MV = 4580 };

enum ace6_ufcs_full_vote {
	ACE6_UFCS_FULL_DISABLE = 1,
	ACE6_UFCS_FULL_COOL_RECHECK = 2,
	ACE6_UFCS_FULL_WARM_RECHECK = 4,
};

struct ace6_ufcs_full {
	uint64_t gauge_ms;
	unsigned cool, normal_sw, normal_hw, warm, low_current;
	unsigned low_band, pending_band, pending_count, votes;
	bool seen, switch_to_ffc;
};

static inline unsigned
ace6_ufcs_full_voltage_vote(int32_t shell_decic)
{
	return shell_decic <= 210 ? ACE6_UFCS_FULL_COOL_RECHECK : ACE6_UFCS_FULL_DISABLE;
}

static inline unsigned
ace6_ufcs_full_count(unsigned count, bool reached)
{
	return reached ? count + 1 : 0;
}

/* PLQ110 ufcs_oplus_lcf_strategy, charging spec 3.7. Each row is a
 * paired current ceiling and highest-cell voltage floor. The board has
 * no alarm offset, so the alarm callback cannot contribute a sample. */
static inline bool
ace6_ufcs_full_low_current(struct ace6_ufcs_full *full, int32_t shell_decic,
    const struct ace6_charge_gauge *gauge)
{
	static const int16_t edges[] = { 0, 50, 120, 160, 210, 380, 440 };
	static const struct { uint16_t ma, mv; } rows[][5] = {
		{ {190, 4530}, {165, 4520}, {140, 4510}, {115, 4500}, { 90, 4490} },
		{ {500, 4570}, {465, 4565}, {430, 4550}, {395, 4540}, {360, 4530} },
		{ {550, 4570}, {505, 4565}, {460, 4550}, {415, 4540}, {370, 4530} },
		{ {600, 4570}, {555, 4565}, {510, 4550}, {465, 4540}, {420, 4530} },
		{ {900, 4570}, {850, 4565}, {750, 4550}, {650, 4540}, {500, 4530} },
		{ {1600, 4564}, {1450, 4558}, {1300, 4535}, {1150, 4535}, {1000, 4510} },
	};
	const unsigned bands = sizeof(rows) / sizeof(rows[0]);
	unsigned band = bands;
	if (shell_decic >= edges[0] && shell_decic < edges[bands]) {
		for (band = 0; shell_decic >= edges[band + 1]; band++) {}
	}
	if (!full->seen) full->low_band = band;
	if (band == full->low_band) {
		full->pending_count = 0;
	} else {
		if (band != full->pending_band) full->pending_count = 0;
		full->pending_band = band;
		if (++full->pending_count == 2) {
			full->low_band = band;
			full->pending_count = 0;
		}
	}
	if (full->low_band == bands) return false;
	const unsigned entries = sizeof(rows[0]) / sizeof(rows[0][0]);
	for (unsigned i = 0; i < entries; i++) {
		if (gauge->current_ua <= rows[full->low_band][i].ma * 1000 &&
		    gauge->cell_max_mv >= rows[full->low_band][i].mv) return true;
	}
	return false;
}

/* Non-PR OnePlus session. Evaluate at the stock monitor cadence using new
 * gauge snapshots. Polling a PDO cannot turn one sample into multiple votes. */
static inline bool
ace6_ufcs_full_check(struct ace6_ufcs_full *full, struct ace6_ufcs_full_temperature temp,
    int32_t shell_decic, const struct ace6_charge_gauge *gauge, bool last_gear)
{
	if (full->votes) return true;
	if (full->seen && (gauge->sampled_ms <= full->gauge_ms ||
	    gauge->sampled_ms - full->gauge_ms < ACE6_UFCS_MONITOR_MS)) return false;
	bool normal = shell_decic >= temp.cool_decic && shell_decic < 510;
	int32_t mv = gauge->cell_max_mv;
	full->cool = ace6_ufcs_full_count(full->cool, shell_decic < temp.cool_decic && mv > ACE6_UFCS_COOL_NORMAL_SW_FULL_MV);
	full->normal_sw = ace6_ufcs_full_count(full->normal_sw, normal && last_gear && mv > ACE6_UFCS_COOL_NORMAL_SW_FULL_MV);
	full->normal_hw = ace6_ufcs_full_count(full->normal_hw, normal && mv > ACE6_UFCS_NORMAL_HW_FULL_MV);
	full->warm = ace6_ufcs_full_count(full->warm, temp.warm && mv > 4130);
	bool low = ace6_ufcs_full_low_current(full, shell_decic, gauge);
	full->low_current = ace6_ufcs_full_count(full->low_current, low);
	if (full->cool >= 6 || full->normal_sw >= 6 || full->normal_hw >= 3)
		full->votes |= ace6_ufcs_full_voltage_vote(shell_decic);
	else if (full->warm >= 6)
		full->votes |= ACE6_UFCS_FULL_WARM_RECHECK;
	if (full->low_current >= 7) full->votes |= ACE6_UFCS_FULL_DISABLE;
	full->switch_to_ffc = (full->votes & (ACE6_UFCS_FULL_DISABLE | ACE6_UFCS_FULL_COOL_RECHECK)) != 0;
	full->seen = true;
	full->gauge_ms = gauge->sampled_ms;
	return full->votes != 0;
}

#endif
