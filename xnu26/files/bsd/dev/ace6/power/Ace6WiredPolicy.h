/* SPDX-License-Identifier: MIT */
#ifndef ACE6_WIRED_POLICY_H
#define ACE6_WIRED_POLICY_H

#include "../adsp/Ace6PmicControl.h"

enum ace6_wired_block {
	ACE6_WIRED_INPUT = 1u << 0,
	ACE6_WIRED_GAUGE = 1u << 1,
	ACE6_WIRED_TEMPERATURE = 1u << 2,
	ACE6_WIRED_FULL = 1u << 3,
	ACE6_WIRED_CONNECTOR = 1u << 4,
	ACE6_WIRED_SINK = 1u << 5,
	ACE6_WIRED_PACK = 1u << 6,
	ACE6_WIRED_VOTES = 1u << 7,
	ACE6_WIRED_CHARGER = 1u << 8,
	ACE6_WIRED_DISCHARGE = 1u << 9,
	ACE6_WIRED_USER_SUSPEND = 1u << 10,
	ACE6_WIRED_USER_DISABLE = 1u << 11,
};

enum {
	ACE6_USB_TYPE_SDP = 1, ACE6_USB_TYPE_DCP = 2, ACE6_USB_TYPE_BRICK_ID = 9,
	ACE6_USB_TYPE_HVDCP = 0x80, ACE6_USB_TYPE_HVDCP_3 = 0x81, ACE6_USB_TYPE_HVDCP_3P5 = 0x82,
	ACE6_USB_SUBTYPE_QC = 4,
	ACE6_QC2_TRANSITION_UA = 500000, ACE6_QC2_ICL_UA = 2000000,
	ACE6_QC2_LOW_MV = 5000, ACE6_QC2_HIGH_MV = 9000,
	ACE6_QC2_HIGH_MIN_UV = 8000000, ACE6_QC2_HIGH_MAX_UV = 11000000,
	ACE6_QC2_BOOST_CELL_MV = 5000, ACE6_QC2_BUCK_CELL_MV = 5100,
};

/* Match stock subtype 4 for BC1.2 inputs. Also accept an explicit HVDCP
 * type, but exclude PD and the distinct HVDCP_3/HVDCP_3P5 types. */
static inline bool
ace6_wired_qc2_type(int32_t type, int32_t subtype)
{
	return (type == ACE6_USB_TYPE_HVDCP && (subtype == 0 || subtype == ACE6_USB_SUBTYPE_QC)) ||
	    ((type == ACE6_USB_TYPE_DCP || type == ACE6_USB_TYPE_BRICK_ID) && subtype == ACE6_USB_SUBTYPE_QC);
}

static inline bool
ace6_wired_qc3_type(int32_t type)
{
	return type == ACE6_USB_TYPE_HVDCP_3 || type == ACE6_USB_TYPE_HVDCP_3P5;
}

/* PLQ110's stock ADSP buck HAL routes these raw types through the
 * fixed-voltage request only with the QC subtype. Its QC 3.0 SET API
 * rejects continuous targets. */
static inline bool
ace6_wired_fixed_qc_type(int32_t type, int32_t subtype, bool qc3_compat)
{
	return ace6_wired_qc2_type(type, subtype) ||
	    (qc3_compat && ace6_wired_qc3_type(type) && subtype == ACE6_USB_SUBTYPE_QC);
}

static inline bool
ace6_wired_qc2_rail(int32_t uv, unsigned mv)
{
	if (mv == ACE6_QC2_HIGH_MV) return uv >= ACE6_QC2_HIGH_MIN_UV && uv < ACE6_QC2_HIGH_MAX_UV;
	return mv == ACE6_QC2_LOW_MV && uv >= 4300000 && uv <= 5500000;
}

/* Same-device get_charger_type() maps BRICK_ID to DCP. Its non-PD
 * subtype overrides are VOOC=1, SVOOC=2 and QC=4. A missing subtype
 * cannot qualify a newly attached charger. */
static inline bool
ace6_wired_plain_type(int32_t type, int32_t subtype)
{
	return (type == ACE6_USB_TYPE_SDP || type == ACE6_USB_TYPE_DCP ||
	    type == ACE6_USB_TYPE_BRICK_ID) && subtype >= 0 && subtype != 1 && subtype != 2 && subtype != 4;
}

struct ace6_wired_input {
	int32_t first_present, last_present, usb_type;
	int32_t usb_subtype;
	bool dcp_allowed, fixed_qc, qc2_high_verified, display_asleep;
	int32_t vbus_uv, port_limit_ua;
	uint32_t protection_icl_ua; /* Zero means no independent input-current vote. */
	int32_t temperature_centi, cell_max_mv, soc;
	int32_t power_role, charger_status;
	unsigned temp_region;
	bool temp_region_valid;
	/* Positive results from native providers, all belonging to this attachment. */
	bool gauge_fresh, connector_safe, sink_confirmed, pack_verified, votes_allow;
	bool discharge_safe;
	bool user_input_suspend, user_output_disable;
	bool high_fcc_gear;
	int32_t fv_decrease_mv; /* Effective native FV reduction, or -1 when unknown. */
	int32_t fv_over_decrease_mv; /* Latched stock over-FV reduction, or zero. */
};

struct ace6_wired_limits {
	uint32_t icl_ua, fcc_ua, base_fv_mv, fv_mv, blocked;
};

/* PLQ110 wired/comm device tree, charging spec version 2. These are the
 * nine DT columns before the Android driver expands the common enum. */
static const int16_t ace6_wired_temp_upper_deci[] = { -100, 0, 50, 120, 160, 350, 450, 530 };
static const uint16_t ace6_wired_fcc_ma[][9] = {
	{ 0, 600, 600, 600, 600, 600, 600, 600, 0 },
	{ 0, 380, 600, 600, 600, 600, 600, 600, 0 },
};
static const uint16_t ace6_dcp_fcc_ma[][9] = {
	{ 0, 722, 2170, 2200, 2200, 2200, 2200, 2200, 0 },
	{ 0, 380, 722, 1446, 2170, 2200, 2200, 1000, 0 },
};
/* Stock QC column, 18 W input. Use the DCP FCC table at 5 V until
 * negotiated high voltage is proven, retaining the 500 mA transition vote. */
static const uint16_t ace6_qc2_fcc_ma[][9] = {
	{ 0, 722, 2170, 3618, 4400, 4400, 4400, 4190, 0 },
	{ 0, 380, 722, 1446, 2170, 3618, 4400, 1000, 0 },
};
static const uint16_t ace6_wired_led_fcc_ma[] = {
	0, 722, 2170, 3618, 4400, 4400, 4400, 1000, 0,
};
static const uint16_t ace6_wired_base_fv_mv[] = {
	4530, 4530, 4530, 4530, 4530, 4530, 4510, 4130, 4130,
};
static const uint16_t ace6_wired_gear_shake_mv[] = {
	400, 400, 400, 300, 300, 180, 180, 180, 180,
};

struct ace6_wired_gear {
	bool valid, high;
	unsigned region;
};

/* OnePlus stores these thresholds in 0.1 C units. HakiOS gauge samples are
 * hundredths of a degree, so the table is converted once at the boundary. */
enum { ACE6_WIRED_TEMP_REGIONS = 9, ACE6_WIRED_TEMP_HYST_CENTI = 200 };
struct ace6_wired_temp_state {
	bool valid;
	unsigned region;
	int32_t threshold_centi[ACE6_WIRED_TEMP_REGIONS - 1];
};

static inline unsigned ace6_wired_temp_region(int32_t temperature_centi);

static inline void
ace6_wired_temp_state_init(struct ace6_wired_temp_state *state)
{
	if (!state) return;
	for (unsigned i = 0; i < ACE6_WIRED_TEMP_REGIONS - 1; i++)
		state->threshold_centi[i] = 10 * ace6_wired_temp_upper_deci[i];
	state->valid = false;
	state->region = 0;
}

/* Mirrors oplus_comm_temp_thr_update(). A downward transition raises the
 * crossed boundary, while an upward transition lowers it. The adjusted
 * boundary remains in the table until the reverse transition, including when
 * one sample crosses more than one region. */
static inline unsigned
ace6_wired_update_temp_region(struct ace6_wired_temp_state *state, int32_t temperature_centi)
{
	if (!state) return ace6_wired_temp_region(temperature_centi);
	if (!state->valid) {
		ace6_wired_temp_state_init(state);
		state->region = ace6_wired_temp_region(temperature_centi);
		state->valid = true;
		return state->region;
	}
	unsigned candidate = 0;
	while (candidate < ACE6_WIRED_TEMP_REGIONS - 1 &&
	    temperature_centi >= state->threshold_centi[candidate]) candidate++;
	if (candidate == state->region) return state->region;
	if (state->region > candidate && candidate < ACE6_WIRED_TEMP_REGIONS - 1)
		state->threshold_centi[candidate] = 10 * ace6_wired_temp_upper_deci[candidate] +
		    ACE6_WIRED_TEMP_HYST_CENTI;
	else if (state->region < candidate && state->region < ACE6_WIRED_TEMP_REGIONS - 1)
		state->threshold_centi[state->region] = 10 * ace6_wired_temp_upper_deci[state->region] -
		    ACE6_WIRED_TEMP_HYST_CENTI;
	state->region = candidate;
	state->valid = true;
	return state->region;
}

struct ace6_wired_fv_state {
	unsigned over_count;
	bool over;
};

/* The stock comm worker requires three consecutive over-FV samples and then
 * latches OVER_FV_VOTER until full or a new attachment. */
static inline bool
ace6_wired_update_fv_over(struct ace6_wired_fv_state *state, bool eligible,
    unsigned region, int32_t cell_max_mv)
{
	static const uint16_t stock_over_mv[] = { 4538, 4538, 4538, 4538, 4538, 4538, 4518, 4138, 4138 };
	if (!state) return false;
	if (!eligible || region >= sizeof(stock_over_mv) / sizeof(stock_over_mv[0]) || cell_max_mv <= 0) {
		state->over_count = 0;
		return state->over;
	}
	if (cell_max_mv > stock_over_mv[region]) {
		if (state->over_count < 3) state->over_count++;
		if (state->over_count >= 3) state->over = true;
	} else {
		state->over_count = 0;
	}
	return state->over;
}

static inline void
ace6_wired_reset_fv_over(struct ace6_wired_fv_state *state)
{
	if (state) *state = (struct ace6_wired_fv_state){ 0 };
}

static inline unsigned
ace6_wired_temp_region(int32_t temperature_centi)
{
	unsigned region = 0;
	while (region < sizeof(ace6_wired_temp_upper_deci) / sizeof(ace6_wired_temp_upper_deci[0]) &&
	    temperature_centi >= 10 * ace6_wired_temp_upper_deci[region]) region++;
	return region;
}

/* PLQ110 raises the FCC gear at 3980 mV. Within the same temperature
 * region, retain the high gear until the measured voltage drops below
 * the region's lower threshold. */
static inline bool
ace6_wired_update_gear(struct ace6_wired_gear *gear, int32_t temperature_centi, int32_t cell_max_mv)
{
	unsigned region = ace6_wired_temp_region(temperature_centi);
	int boundary_mv = 3980;
	if (gear->valid && gear->high && gear->region == region)
		boundary_mv -= ace6_wired_gear_shake_mv[region];
	*gear = (struct ace6_wired_gear){ .valid = true, .high = cell_max_mv >= boundary_mv, .region = region };
	return gear->high;
}

static inline struct ace6_wired_limits
ace6_wired_limits(const struct ace6_wired_input *input)
{
	/* PLQ110 wired input budget and undervoltage threshold. Limit the
	 * candidate to a non-PD 5 V connection (Type-C R2.0 Figure 4-38). */
	enum { SDP_ICL_UA = 500000, DCP_ICL_UA = 2000000, MIN_UV = 4300000, MAX_UV = 5500000 };
	struct ace6_wired_limits out = { 0 };
	const bool qc2 = input->fixed_qc;
	const bool qc2_high = qc2 && input->qc2_high_verified;
	const bool dcp = input->dcp_allowed && (input->usb_type == ACE6_USB_TYPE_DCP ||
	    input->usb_type == ACE6_USB_TYPE_BRICK_ID) && !qc2;
	const bool source_valid = qc2 ? ace6_wired_qc2_rail(input->vbus_uv,
	    qc2_high ? ACE6_QC2_HIGH_MV : ACE6_QC2_LOW_MV) :
	    ace6_wired_plain_type(input->usb_type, input->usb_subtype) &&
	    (dcp || (input->usb_type == ACE6_USB_TYPE_SDP && input->port_limit_ua > 0)) &&
	    input->vbus_uv >= MIN_UV && input->vbus_uv <= MAX_UV;
	if (input->first_present != 1 || input->last_present != 1 || !source_valid) {
		out.blocked |= ACE6_WIRED_INPUT;
	} else {
		/* Stock wired_current_set() derives DCP ICL from 10 W / 5 V.
		 * USB_CURRENT_MAX is only a bound for the existing SDP path. */
		if (qc2) out.icl_ua = qc2_high ? ACE6_QC2_ICL_UA : ACE6_QC2_TRANSITION_UA;
		else if (dcp) out.icl_ua = DCP_ICL_UA;
		else out.icl_ua = (uint32_t)input->port_limit_ua < SDP_ICL_UA ?
		    (uint32_t)input->port_limit_ua : SDP_ICL_UA;
		if (input->protection_icl_ua && out.icl_ua > input->protection_icl_ua)
			out.icl_ua = input->protection_icl_ua;
	}
	if (!input->connector_safe) out.blocked |= ACE6_WIRED_CONNECTOR;
	if (!input->discharge_safe) out.blocked |= ACE6_WIRED_DISCHARGE;
	if (input->user_input_suspend) out.blocked |= ACE6_WIRED_USER_SUSPEND;
	if (input->user_output_disable) out.blocked |= ACE6_WIRED_USER_DISABLE;
	if (!input->sink_confirmed || input->power_role != ACE6_USB_NOT_REVERSE) out.blocked |= ACE6_WIRED_SINK;
	if (!input->pack_verified) out.blocked |= ACE6_WIRED_PACK;
	if (!input->votes_allow) out.blocked |= ACE6_WIRED_VOTES;
	switch (input->charger_status) {
	case ACE6_BATT_STATUS_FULL:
		out.blocked |= ACE6_WIRED_FULL;
		break;
	case ACE6_BATT_STATUS_CHARGING:
	case ACE6_BATT_STATUS_NOT_CHARGING:
		break;
	default:
		out.blocked |= ACE6_WIRED_CHARGER;
		break;
	}
	if (!input->gauge_fresh || input->soc < 0 || input->soc > 100 || input->cell_max_mv <= 0) {
		out.blocked |= ACE6_WIRED_GAUGE;
		return out;
	}

	unsigned region = input->temp_region_valid ? input->temp_region :
	    ace6_wired_temp_region(input->temperature_centi);
	if (region >= sizeof(ace6_wired_fcc_ma[0]) / sizeof(ace6_wired_fcc_ma[0][0])) {
		out.blocked |= ACE6_WIRED_TEMPERATURE;
		return out;
	}
	const uint16_t *fcc = qc2_high ? ace6_qc2_fcc_ma[input->high_fcc_gear] :
	    (dcp || qc2) ? ace6_dcp_fcc_ma[input->high_fcc_gear] : ace6_wired_fcc_ma[input->high_fcc_gear];
	uint32_t fcc_ma = fcc[region];
	if ((dcp || qc2) && !input->display_asleep && fcc_ma > ace6_wired_led_fcc_ma[region])
		fcc_ma = ace6_wired_led_fcc_ma[region];
	out.fcc_ua = 1000u * fcc_ma;
	out.base_fv_mv = ace6_wired_base_fv_mv[region];
	if (!out.fcc_ua) out.blocked |= ACE6_WIRED_TEMPERATURE;
	if (input->fv_decrease_mv >= 0 && input->fv_over_decrease_mv >= 0 &&
	    (uint32_t)input->fv_decrease_mv + (uint32_t)input->fv_over_decrease_mv < out.base_fv_mv) {
		out.fv_mv = out.base_fv_mv - (uint32_t)input->fv_decrease_mv -
		    (uint32_t)input->fv_over_decrease_mv;
	} else {
		out.blocked |= ACE6_WIRED_VOTES;
	}
	if (input->soc == 100 || (out.fv_mv && (uint32_t)input->cell_max_mv >= out.fv_mv)) {
		out.blocked |= ACE6_WIRED_FULL;
	}
	return out;
}

struct ace6_wired_write {
	enum ace6_pmic_control control;
	uint32_t value;
};

enum {
	ACE6_WIRED_RELEASE_STEP = 1, ACE6_WIRED_ICL_STEP, ACE6_WIRED_FV_STEP,
	ACE6_WIRED_FCC_STEP, ACE6_WIRED_ENABLE_STEP, ACE6_WIRED_START_WRITES = 8,
};
enum { ACE6_WIRED_STOP_WRITES = 2 };

/* The caller must keep the protection verdict current and confirm each
 * operation before proceeding. Clamp the input and program FCC/FV with
 * the output disabled. The stock HAL releases the input-suspend command
 * independently of its finite ICL vote. Reapply that vote before output
 * enable and keep every step subject to the current protection verdict. */
static inline bool
ace6_wired_start_plan(const struct ace6_wired_input *input,
    struct ace6_wired_write plan[ACE6_WIRED_START_WRITES])
{
	struct ace6_wired_limits limits = ace6_wired_limits(input);
	if (limits.blocked) return false;
	plan[0] = (struct ace6_wired_write){ ACE6_PMIC_SET_CHARGE_ENABLED, 0 };
	plan[ACE6_WIRED_RELEASE_STEP] = (struct ace6_wired_write){ ACE6_PMIC_SET_ICL_UA, UINT32_MAX };
	plan[ACE6_WIRED_ICL_STEP] = (struct ace6_wired_write){ ACE6_PMIC_SET_ICL_UA, limits.icl_ua };
	plan[ACE6_WIRED_FV_STEP] = (struct ace6_wired_write){ ACE6_PMIC_SET_FV_MV, limits.fv_mv };
	plan[ACE6_WIRED_FCC_STEP] = (struct ace6_wired_write){ ACE6_PMIC_SET_FCC_UA, limits.fcc_ua };
	plan[ACE6_WIRED_ENABLE_STEP] = (struct ace6_wired_write){ ACE6_PMIC_SET_CHARGE_ENABLED, 1 };
	/* The OnePlus output-resume callback reruns the effective FCC and ICL
	 * votes after enabling output. Preserve the bounds across that transition. */
	plan[6] = plan[ACE6_WIRED_FCC_STEP];
	plan[7] = plan[ACE6_WIRED_ICL_STEP];
	return true;
}

static inline unsigned
ace6_wired_stop_plan(struct ace6_wired_write plan[ACE6_WIRED_STOP_WRITES])
{
	if (!plan) return 0;
	/* Match the wired provider's output-disable then input-suspend order. */
	plan[0] = (struct ace6_wired_write){ ACE6_PMIC_SET_CHARGE_ENABLED, 0 };
	plan[1] = (struct ace6_wired_write){ ACE6_PMIC_SET_ICL_UA, 0 };
	return ACE6_WIRED_STOP_WRITES;
}

#endif
