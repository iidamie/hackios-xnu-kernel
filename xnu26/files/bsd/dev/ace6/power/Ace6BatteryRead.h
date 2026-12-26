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
	ACE6_USB_CURRENT, ACE6_USB_TYPE, ACE6_USB_IN_STATUS, ACE6_BATT_CHG_EN, ACE6_BATT_QUERY_COUNT,
};
enum ace6_battery_reply {
	ACE6_BATT_UNMATCHED, ACE6_BATT_REJECTED, ACE6_BATT_VALUE,
};

/* Linux power_supply status values carried by the stock BATT_STATUS reply. */
enum ace6_battery_status {
	ACE6_BATT_STATUS_UNKNOWN = 0, ACE6_BATT_STATUS_CHARGING, ACE6_BATT_STATUS_DISCHARGING,
	ACE6_BATT_STATUS_NOT_CHARGING, ACE6_BATT_STATUS_FULL,
};

enum { ACE6_BATT_BYTES = 24, ACE6_BATT_OWNER = 32778, ACE6_BATT_REQ_RESP = 1 };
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
	[ACE6_USB_TYPE] = { 0x32, 6 },
	/* Stock PLQ110 USB_IN_STATUS on the non-SOCCP USB GET path. */
	[ACE6_USB_IN_STATUS] = { 0x32, 0x32 },
	/* Stock non-SOCCP oplus_chg_8350_output_is_suspend(). Read-only. */
	[ACE6_BATT_CHG_EN] = { 0x30, 0x18 },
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

static inline bool
ace6_battery_encode(unsigned query, uint8_t *out, size_t size)
{
	if (query >= ACE6_BATT_QUERY_COUNT || !out || size < ACE6_BATT_BYTES) return false;
	ace6_battery_put(out, ACE6_BATT_OWNER);
	ace6_battery_put(out + 4, ACE6_BATT_REQ_RESP);
	ace6_battery_put(out + 8, ace6_battery_properties[query].opcode);
	ace6_battery_put(out + 12, 0); /* battery ID */
	ace6_battery_put(out + 16, ace6_battery_properties[query].property);
	ace6_battery_put(out + 20, 0);
	return true;
}

static inline enum ace6_battery_reply
ace6_battery_decode(unsigned query, const uint8_t *data, size_t size, int32_t *value)
{
	if (query >= ACE6_BATT_QUERY_COUNT || !data || !value || size != ACE6_BATT_BYTES ||
	    ace6_battery_word(data) != ACE6_BATT_OWNER || ace6_battery_word(data + 4) != ACE6_BATT_REQ_RESP ||
	    ace6_battery_word(data + 8) != ace6_battery_properties[query].opcode ||
	    ace6_battery_word(data + 12) != ace6_battery_properties[query].property) return ACE6_BATT_UNMATCHED;
	if (ace6_battery_word(data + 20)) return ACE6_BATT_REJECTED;
	int32_t raw = (int32_t)ace6_battery_word(data + 16);
	switch (query) {
	case ACE6_BATT_STATUS:
		if (raw < ACE6_BATT_STATUS_UNKNOWN || raw > ACE6_BATT_STATUS_FULL) return ACE6_BATT_REJECTED;
		break;
	case ACE6_BATT_PRESENT:
	case ACE6_USB_ONLINE:
		if (raw != 0 && raw != 1) return ACE6_BATT_REJECTED;
		break;
	case ACE6_BATT_CHG_EN:
		raw = raw != 0; /* Matches the stock output-suspend read's boolean conversion. */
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
