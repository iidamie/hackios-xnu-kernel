/* SPDX-License-Identifier: MIT */
#ifndef ACE6_PMIC_CONTROL_H
#define ACE6_PMIC_CONTROL_H

#include "../power/Ace6BatteryRead.h"

/* OnePlus PLQ110 non-SOCCP SET commands. The input limit accepts
 * 0 (suspend) and UINT32_MAX (release) in addition to a current in µA.
 * With bidirectional charge-pump support the FV SET takes per-cell mV. */
enum ace6_pmic_control {
	ACE6_PMIC_SET_ICL_UA,
	ACE6_PMIC_SET_CHARGE_ENABLED,
	ACE6_PMIC_SET_FCC_UA,
	ACE6_PMIC_SET_FV_MV,
	ACE6_PMIC_SET_TYPEC_MODE,
	ACE6_PMIC_SET_QC_MV,
	ACE6_PMIC_UFCS_START,
	ACE6_PMIC_UFCS_EXIT,
	ACE6_PMIC_UFCS_PDO_MV,
	ACE6_PMIC_UFCS_PDO_MA,
	ACE6_PMIC_UFCS_SM_PERIOD,
	ACE6_PMIC_CONTROL_COUNT,
};

enum { ACE6_UFCS_SM_DEFAULT_MS = 0, ACE6_UFCS_SM_FAST_MS = 100 };

static const struct { uint32_t opcode, property; } ace6_pmic_controls[] = {
	[ACE6_PMIC_SET_ICL_UA] = { 0x33, 5 },
	[ACE6_PMIC_SET_CHARGE_ENABLED] = { 0x31, 0x18 },
	[ACE6_PMIC_SET_FCC_UA] = { 0x31, 10 },
	[ACE6_PMIC_SET_FV_MV] = { 0x31, 8 },
	/* USB_TYPEC_MODE. DRP=0, SNK=1, SRC=2, DISABLE=3, INVALID=4.
	 * Same-device qcom_typec_port_role[6] uses 4 in USB-temperature recovery. */
	[ACE6_PMIC_SET_TYPEC_MODE] = { 0x33, 0x16 },
	[ACE6_PMIC_SET_QC_MV] = { 0x31, 0x1a }, /* BATT_SET_QC */
	[ACE6_PMIC_UFCS_START] = { 0x33, 0x36 }, /* USB_SET_UFCS_START */
	[ACE6_PMIC_UFCS_EXIT] = { 0x33, 0x3d }, /* USB_SET_EXIT */
	[ACE6_PMIC_UFCS_PDO_MV] = { 0x33, 0x37 }, /* USB_SET_UFCS_VOLT */
	[ACE6_PMIC_UFCS_PDO_MA] = { 0x33, 0x38 }, /* USB_SET_UFCS_CURRENT */
	[ACE6_PMIC_UFCS_SM_PERIOD] = { 0x33, 0x42 }, /* USB_SET_UFCS_SM_PERIOD */
};

static inline bool
ace6_pmic_encode_control(unsigned control, uint32_t value, uint8_t out[ACE6_BATT_BYTES])
{
	if (control >= ACE6_PMIC_CONTROL_COUNT ||
	    (control == ACE6_PMIC_SET_CHARGE_ENABLED && value > 1) ||
	    (control == ACE6_PMIC_SET_TYPEC_MODE && value > 4) ||
	    ((control == ACE6_PMIC_UFCS_START || control == ACE6_PMIC_UFCS_EXIT) && value != 1) ||
	    ((control == ACE6_PMIC_UFCS_PDO_MV || control == ACE6_PMIC_UFCS_PDO_MA) && !value) ||
	    (control == ACE6_PMIC_UFCS_SM_PERIOD && value != ACE6_UFCS_SM_DEFAULT_MS && value != ACE6_UFCS_SM_FAST_MS) ||
	    (control == ACE6_PMIC_SET_QC_MV && value != 0 && value != 5000 && value != 9000)) return false;
	ace6_battery_put(out, ACE6_BATT_OWNER);
	ace6_battery_put(out + 4, ACE6_BATT_REQ_RESP);
	ace6_battery_put(out + 8, ace6_pmic_controls[control].opcode);
	ace6_battery_put(out + 12, 0); /* battery ID */
	ace6_battery_put(out + 16, ace6_pmic_controls[control].property);
	ace6_battery_put(out + 20, value);
	return true;
}

static inline enum ace6_battery_reply
ace6_pmic_decode_control(unsigned control, const uint8_t *data, size_t size)
{
	if (control >= ACE6_PMIC_CONTROL_COUNT || size != ACE6_BATT_BYTES || ace6_battery_word(data) != ACE6_BATT_OWNER ||
	    ace6_battery_word(data + 4) != ACE6_BATT_REQ_RESP ||
	    ace6_battery_word(data + 8) != ace6_pmic_controls[control].opcode ||
	    ace6_battery_word(data + 12) != ace6_pmic_controls[control].property) return ACE6_BATT_UNMATCHED;
	/* The response value word is not a readback of the applied setting. */
	return ace6_battery_word(data + 20) ? ACE6_BATT_REJECTED : ACE6_BATT_VALUE;
}

#endif
