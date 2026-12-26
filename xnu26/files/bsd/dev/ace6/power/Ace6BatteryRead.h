/* SPDX-License-Identifier: MIT */
#ifndef ACE6_BATTERY_READ_H
#define ACE6_BATTERY_READ_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * PLQ110 oplus,hal_sm8350 (OnePlusOSS SM8750 oplus_hal_adsp.h).
 * The Qualcomm GET request and response are different 24-byte structures.
 * Neither carries a transaction ID. One request at a time per channel.
 */
enum ace6_battery_query {
	ACE6_BATT_STATUS, ACE6_BATT_PRESENT, ACE6_BATT_CAPACITY, ACE6_BATT_VOLTAGE,
	ACE6_BATT_CURRENT, ACE6_BATT_TEMP, ACE6_USB_ONLINE, ACE6_USB_VOLTAGE,
	ACE6_USB_CURRENT, ACE6_USB_TYPE, ACE6_USB_IN_STATUS, ACE6_BATT_CHG_EN,
	ACE6_BATT_CHARGER_STATE, ACE6_USB_PORT_LIMIT, ACE6_USB_POWER_ROLE, ACE6_BATT_QUERY_COUNT,
};
enum ace6_battery_reply {
	ACE6_BATT_UNMATCHED, ACE6_BATT_REJECTED, ACE6_BATT_VALUE,
};

/* Linux power_supply status values carried by the stock BATT_STATUS reply. */
enum ace6_battery_status {
	ACE6_BATT_STATUS_UNKNOWN = 0, ACE6_BATT_STATUS_CHARGING, ACE6_BATT_STATUS_DISCHARGING,
	ACE6_BATT_STATUS_NOT_CHARGING, ACE6_BATT_STATUS_FULL,
};

/* PLQ110 HAL starts reverse charging when USB_GET_POWER_ROLE reports 1. */
enum { ACE6_USB_NOT_REVERSE = 0, ACE6_USB_REVERSE = 1 };

enum { ACE6_BATT_BYTES = 24, ACE6_BATT_OWNER = 32778, ACE6_BATT_REQ_RESP = 1 };
enum {
	ACE6_OEM_READ_BUFFER = 0x10000, ACE6_OEM_REQ_BYTES = 16, ACE6_OEM_DATA_BYTES = 512,
	ACE6_OEM_REPLY_BYTES = 12 + ACE6_OEM_DATA_BYTES + 4,
};
enum {
	ACE6_PMIC_NOTIFY = 2, ACE6_PMIC_SUBSCRIBE = 0x04, ACE6_PMIC_NOTIFY_IND = 0x07,
	ACE6_PMIC_SUBSCRIBE_BYTES = 28, ACE6_PMIC_NOTIFY_BYTES = 16,
};
static const struct { uint32_t opcode, property; } ace6_battery_properties[] = {
	[ACE6_BATT_STATUS] = { 0x30, 0 },
	[ACE6_BATT_PRESENT] = { 0x30, 2 },
	[ACE6_BATT_CAPACITY] = { 0x30, 4 },
	[ACE6_BATT_VOLTAGE] = { 0x30, 7 },
	[ACE6_BATT_CURRENT] = { 0x30, 9 },
	[ACE6_BATT_TEMP] = { 0x30, 12 },
	[ACE6_USB_ONLINE] = { 0x32, 0 },
	[ACE6_USB_VOLTAGE] = { 0x32, 1 },
	[ACE6_USB_CURRENT] = { 0x32, 3 },
	/* POWER_SUPPLY_PROP_USB_TYPE uses the stock USB_ADAP_TYPE property. */
	[ACE6_USB_TYPE] = { 0x32, 7 },
	/* Stock PLQ110 USB_IN_STATUS on the non-SOCCP USB GET path. */
	[ACE6_USB_IN_STATUS] = { 0x32, 0x32 },
	/* Stock non-SOCCP output enable property. Read-only. */
	[ACE6_BATT_CHG_EN] = { 0x30, 0x18 },
	/* USB_CURRENT_MAX is the port capability, separate from active ICL. */
	[ACE6_USB_PORT_LIMIT] = { 0x32, 4 },
	[ACE6_USB_POWER_ROLE] = { 0x32, 0x47 },
};

static inline uint32_t
ace6_battery_word(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline void
ace6_battery_put(uint8_t *p, uint32_t word)
{
	for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(word >> (i * 8));
}

/* OnePlus battery_charger_set_notify_msg. The notification subscription
 * has a separate opcode from charger control and from the telemetry GETs. */
static inline void
ace6_pmic_encode_subscribe(uint8_t out[ACE6_PMIC_SUBSCRIBE_BYTES])
{
	ace6_battery_put(out, ACE6_BATT_OWNER);
	ace6_battery_put(out + 4, ACE6_PMIC_NOTIFY);
	ace6_battery_put(out + 8, ACE6_PMIC_SUBSCRIBE);
	for (unsigned offset = 12; offset < ACE6_PMIC_SUBSCRIBE_BYTES; offset += 4)
		ace6_battery_put(out + offset, 0);
}

static inline bool
ace6_pmic_usb_notice(const uint8_t *data, size_t size)
{
	if (size != ACE6_PMIC_NOTIFY_BYTES || ace6_battery_word(data) != ACE6_BATT_OWNER ||
	    ace6_battery_word(data + 4) != ACE6_PMIC_NOTIFY ||
	    ace6_battery_word(data + 8) != ACE6_PMIC_NOTIFY_IND) return false;
	uint32_t notice = ace6_battery_word(data + 12);
	return notice == 0x32 || notice == 0x55 || notice == 0x57 || notice == 0x58;
}

static inline unsigned
ace6_battery_request_bytes(unsigned query)
{
	return query == ACE6_BATT_CHARGER_STATE ? ACE6_OEM_REQ_BYTES : ACE6_BATT_BYTES;
}

static inline bool
ace6_battery_encode(unsigned query, uint8_t *out, size_t size)
{
	if (query >= ACE6_BATT_QUERY_COUNT || !out || size < ace6_battery_request_bytes(query)) return false;
	ace6_battery_put(out, ACE6_BATT_OWNER);
	ace6_battery_put(out + 4, ACE6_BATT_REQ_RESP);
	if (query == ACE6_BATT_CHARGER_STATE) {
		ace6_battery_put(out + 8, ACE6_OEM_READ_BUFFER);
		ace6_battery_put(out + 12, ACE6_OEM_DATA_BYTES);
		return true;
	}
	ace6_battery_put(out + 8, ace6_battery_properties[query].opcode);
	ace6_battery_put(out + 12, 0); /* battery ID */
	ace6_battery_put(out + 16, ace6_battery_properties[query].property);
	ace6_battery_put(out + 20, 0);
	return true;
}

/* The PLQ110 stock HAL's register dump stores address/value word pairs.
 * Use the actual CHGR phase and mode bits from one firmware snapshot. */
static inline enum ace6_battery_reply
ace6_battery_decode_charger(const uint8_t *data, size_t size, int32_t *value)
{
	enum {
		CHGR_STATUS_1 = 0x2606, CHGR_STATUS_5 = 0x260b,
		CHGR_STATUS_1_WORD = 15, CHGR_STATUS_5_WORD = 25,
		CHGR_PHASE_MASK = 7, CHGR_CHARGE_MODES = 7,
		CHGR_TRICKLE = 1, CHGR_TAPER = 4, CHGR_TERMINATE = 5,
	};
	if (size != ACE6_OEM_REPLY_BYTES) return ACE6_BATT_REJECTED;
	const uint8_t *registers = data + 12;
	uint32_t bytes = ace6_battery_word(registers + ACE6_OEM_DATA_BYTES);
	if (bytes < (CHGR_STATUS_5_WORD + 2) * 4 || bytes > ACE6_OEM_DATA_BYTES ||
	    ace6_battery_word(registers + CHGR_STATUS_1_WORD * 4) != CHGR_STATUS_1 ||
	    ace6_battery_word(registers + CHGR_STATUS_5_WORD * 4) != CHGR_STATUS_5) {
		return ACE6_BATT_REJECTED;
	}
	uint32_t status = ace6_battery_word(registers + (CHGR_STATUS_1_WORD + 1) * 4);
	uint32_t modes = ace6_battery_word(registers + (CHGR_STATUS_5_WORD + 1) * 4);
	if (status > UINT8_MAX || modes > UINT8_MAX) return ACE6_BATT_REJECTED;

	uint32_t phase = status & CHGR_PHASE_MASK;
	*value = ACE6_BATT_STATUS_NOT_CHARGING;
	if (phase >= CHGR_TRICKLE && phase <= CHGR_TAPER && (modes & CHGR_CHARGE_MODES)) {
		*value = ACE6_BATT_STATUS_CHARGING;
	} else if (phase == CHGR_TERMINATE) {
		/* The gauge publisher also requires a full SOC. */
		*value = ACE6_BATT_STATUS_FULL;
	}
	return ACE6_BATT_VALUE;
}

static inline enum ace6_battery_reply
ace6_battery_decode(unsigned query, const uint8_t *data, size_t size, int32_t *value)
{
	if (query >= ACE6_BATT_QUERY_COUNT || !data || !value || size < 12 ||
	    ace6_battery_word(data) != ACE6_BATT_OWNER || ace6_battery_word(data + 4) != ACE6_BATT_REQ_RESP ||
	    ace6_battery_word(data + 8) != (query == ACE6_BATT_CHARGER_STATE ?
	    ACE6_OEM_READ_BUFFER : ace6_battery_properties[query].opcode)) return ACE6_BATT_UNMATCHED;
	if (query == ACE6_BATT_CHARGER_STATE) return ace6_battery_decode_charger(data, size, value);
	if (size != ACE6_BATT_BYTES ||
	    ace6_battery_word(data + 12) != ace6_battery_properties[query].property) return ACE6_BATT_UNMATCHED;
	if (ace6_battery_word(data + 20)) return ACE6_BATT_REJECTED;
	int32_t raw = (int32_t)ace6_battery_word(data + 16);
	switch (query) {
	case ACE6_BATT_STATUS:
		if (raw < ACE6_BATT_STATUS_UNKNOWN || raw > ACE6_BATT_STATUS_FULL) return ACE6_BATT_REJECTED;
		break;
	case ACE6_BATT_PRESENT:
	case ACE6_USB_ONLINE:
	case ACE6_BATT_CHG_EN:
		if (raw != 0 && raw != 1) return ACE6_BATT_REJECTED;
		break;
	case ACE6_USB_POWER_ROLE:
		if (raw != ACE6_USB_NOT_REVERSE && raw != ACE6_USB_REVERSE) return ACE6_BATT_REJECTED;
		break;
	case ACE6_USB_IN_STATUS:
		if (raw < 0) return ACE6_BATT_REJECTED;
		raw = raw != 0;
		break;
	case ACE6_BATT_CAPACITY:
		if (raw < 0 || raw > 10000) return ACE6_BATT_REJECTED;
		break;
	case ACE6_BATT_VOLTAGE:
		if (raw < 0 || raw > 10000000) return ACE6_BATT_REJECTED;
		break;
	case ACE6_BATT_CURRENT:
		if (raw < -30000000 || raw > 30000000) return ACE6_BATT_REJECTED;
		raw = -raw; /* OnePlus reports sink current negative; Darwin reports charge current positive. */
		break;
	case ACE6_BATT_TEMP:
		if (raw < -4000 || raw > 10000) return ACE6_BATT_REJECTED;
		break;
	case ACE6_USB_VOLTAGE:
		if (raw < 0 || raw > 50000000) return ACE6_BATT_REJECTED;
		break;
	case ACE6_USB_CURRENT:
	case ACE6_USB_PORT_LIMIT:
		if (raw < 0 || raw > 20000000) return ACE6_BATT_REJECTED;
		break;
	case ACE6_USB_TYPE:
		/* Preserve known USB classes. Darwin treats other positive values as USB unknown. */
		if (raw < 0 || raw > 255) return ACE6_BATT_REJECTED;
		break;
	}
	*value = raw;
	return ACE6_BATT_VALUE;
}

static inline bool
ace6_battery_coherent(int32_t first_online, int32_t last_online, int32_t status, int32_t present)
{
	return first_online == last_online &&
	    (status != ACE6_BATT_STATUS_CHARGING || (last_online && present));
}

#endif
