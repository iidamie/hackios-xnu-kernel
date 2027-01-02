/* SPDX-License-Identifier: MIT */
#ifndef ACE6_BATTERY_H
#define ACE6_BATTERY_H

#include <stdbool.h>
#include <stdint.h>

enum {
	ACE6_BATTERY_PMIC = 1, ACE6_BATTERY_SN28_GPIO = 2, ACE6_BATTERY_SN28_GENI = 3,
	ACE6_BATTERY_SN28_CHARGE_PROBE = 4, ACE6_BATTERY_SN28_CHARGE_POLICY = 5,
	ACE6_BATTERY_SN28_SDP_QUALIFY = 6, ACE6_BATTERY_SN28_SDP_POLICY = 7,
	ACE6_BATTERY_SN28_DCP_POLICY = 8, ACE6_BATTERY_SN28_QC2_POLICY = 9,
	ACE6_BATTERY_SN28_QC3_COMPAT_POLICY = 10,
	ACE6_BATTERY_SN28_UFCS_PROBE = 11,
	ACE6_BATTERY_SN28_UFCS_AUTH = 12,
	ACE6_BATTERY_SN28_UFCS_INITIAL_PDO = 13,
	ACE6_BATTERY_SN28_UFCS_BYPASS_PROBE = 14,
	ACE6_BATTERY_SN28_UFCS_PUMP_PROBE = 15,
	ACE6_BATTERY_SN28_UFCS_CURRENT_PROBE = 16,
	ACE6_BATTERY_SN28_UFCS_IMPEDANCE_PROBE = 17,
};

static inline bool
ace6_battery_is_sn28(unsigned mode)
{
	return mode == ACE6_BATTERY_SN28_GPIO || mode == ACE6_BATTERY_SN28_GENI ||
	    mode == ACE6_BATTERY_SN28_CHARGE_PROBE || mode == ACE6_BATTERY_SN28_CHARGE_POLICY ||
	    mode == ACE6_BATTERY_SN28_SDP_QUALIFY || mode == ACE6_BATTERY_SN28_SDP_POLICY ||
	    mode == ACE6_BATTERY_SN28_DCP_POLICY || mode == ACE6_BATTERY_SN28_QC2_POLICY ||
	    mode == ACE6_BATTERY_SN28_QC3_COMPAT_POLICY || mode == ACE6_BATTERY_SN28_UFCS_PROBE ||
	    mode == ACE6_BATTERY_SN28_UFCS_AUTH || mode == ACE6_BATTERY_SN28_UFCS_INITIAL_PDO ||
	    mode == ACE6_BATTERY_SN28_UFCS_BYPASS_PROBE || mode == ACE6_BATTERY_SN28_UFCS_PUMP_PROBE ||
	    mode == ACE6_BATTERY_SN28_UFCS_CURRENT_PROBE || mode == ACE6_BATTERY_SN28_UFCS_IMPEDANCE_PROBE;
}

static inline bool
ace6_battery_has_wired_policy(unsigned mode)
{
	return mode == ACE6_BATTERY_SN28_SDP_POLICY || mode == ACE6_BATTERY_SN28_DCP_POLICY ||
	    mode == ACE6_BATTERY_SN28_QC2_POLICY || mode == ACE6_BATTERY_SN28_QC3_COMPAT_POLICY ||
	    mode == ACE6_BATTERY_SN28_UFCS_PROBE || mode == ACE6_BATTERY_SN28_UFCS_AUTH ||
	    mode == ACE6_BATTERY_SN28_UFCS_INITIAL_PDO || mode == ACE6_BATTERY_SN28_UFCS_BYPASS_PROBE ||
	    mode == ACE6_BATTERY_SN28_UFCS_PUMP_PROBE || mode == ACE6_BATTERY_SN28_UFCS_CURRENT_PROBE ||
	    mode == ACE6_BATTERY_SN28_UFCS_IMPEDANCE_PROBE;
}

/* PLQ110 PMIC USB_ADAP_TYPE values. */
enum {
	ACE6_USB_TYPE_SDP = 1, ACE6_USB_TYPE_DCP = 2, ACE6_USB_TYPE_CDP = 3,
	ACE6_USB_TYPE_ACA = 4, ACE6_USB_TYPE_C = 5, ACE6_USB_TYPE_PD = 6,
	ACE6_USB_TYPE_PD_DRP = 7, ACE6_USB_TYPE_PD_PPS = 8, ACE6_USB_TYPE_BRICK_ID = 9,
	ACE6_USB_TYPE_HVDCP = 0x80, ACE6_USB_TYPE_HVDCP_3 = 0x81, ACE6_USB_TYPE_HVDCP_3P5 = 0x82,
};

struct ace6_battery_usb {
	int32_t online;
	int32_t voltage_uv, current_ua, type; /* -1 when the PMIC has no valid reading. */
	int32_t status; /* Opt-in CHGR phase. Zero while unknown; FULL requires gauge confirmation. */
	uint32_t generation;
};

enum { ACE6_CHARGE_CV_RECORD_SIZE = 28 };
enum { ACE6_SN28_UFCS_MAX_AGE_MS = 1000 };

struct ace6_charge_gauge {
	uint64_t sampled_ms;
	int32_t temperature_centi, cell_min_mv, cell_max_mv, soc, cycles;
	int32_t current_ua; /* Positive when the pack is charging. */
	bool pack_verified;
};

bool ace6_ufs_charge_cv_record(uint8_t out[ACE6_CHARGE_CV_RECORD_SIZE]);

unsigned ace6_battery_mode(void);
void ace6_battery_display_power(bool on);
bool ace6_sn28_charge_snapshot(struct ace6_charge_gauge *sample);
uint64_t ace6_sn28_ufcs_begin_sampling(void);
void ace6_sn28_ufcs_end_sampling(uint64_t request);
bool ace6_sn28_ufcs_snapshot(uint64_t request, struct ace6_charge_gauge *sample);
struct ace6_battery_usb ace6_battery_usb_snapshot(void);
uint32_t ace6_battery_usb_generation(void);
void ace6_sn28_usb_changed(void);
void ace6_sn28_init(void);
void ace6_sn28_stop(void);
bool ace6_sn28_can_return(void);
bool ace6_power_i2c_can_return(void);

#endif
