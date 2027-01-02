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
	ACE6_BATT_CHARGER_STATE, ACE6_USB_PORT_LIMIT, ACE6_USB_POWER_ROLE,
	ACE6_USB_INPUT_LIMIT, ACE6_BATT_FCC, ACE6_BATT_FV_RAW, ACE6_USB_CID,
	ACE6_BATT_FW_AUTH, ACE6_BATT_FW_HMAC, ACE6_USB_MOISTURE,
	ACE6_USB_SUBTYPE, ACE6_USB_COLLAPSE, ACE6_BATT_UFCS_RUNNING,
	ACE6_UFCS_PDOS, ACE6_UFCS_POWER_INFO, ACE6_UFCS_EMARK,
	ACE6_UFCS_DEVICE_LOW, ACE6_UFCS_DEVICE_HIGH, ACE6_UFCS_SOURCE_LOW, ACE6_UFCS_SOURCE_HIGH,
	ACE6_UFCS_ADSP_MOS, ACE6_USB_SUSPEND_PMIC,
	ACE6_BATT_QUERY_COUNT,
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

/* Distinct from an absent sample (-1). The native ICL release value
 * removes the AP limit and is not a current measurement. */
enum { ACE6_USB_ICL_RELEASED = -2 };

enum ace6_typec_attachment {
	ACE6_TYPEC_UNKNOWN, ACE6_TYPEC_DETACHED, ACE6_TYPEC_SOURCE, ACE6_TYPEC_SINK, ACE6_TYPEC_FAULT,
};

enum { ACE6_UFCS_PDO_MAX = 7 };

struct ace6_ufcs_pdo {
	uint32_t min_mv, max_mv, min_ma, max_ma;
	uint8_t step_mv, step_ma, index;
};

struct ace6_pmic_sample {
	int32_t value;
	enum ace6_typec_attachment typec;
	struct ace6_pmic_typec {
		bool valid;
		uint8_t state, misc;
	} port;
	struct ace6_pmic_chgr {
		bool valid, enable_valid;
		uint8_t status, reg260c, reg260e, reg2642, reg2646;
	} chgr;
	union {
		struct ace6_ufcs_pdo pdo[ACE6_UFCS_PDO_MAX];
		uint64_t ufcs_words[ACE6_UFCS_PDO_MAX];
	};
};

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
	[ACE6_USB_INPUT_LIMIT] = { 0x32, 5 },
	[ACE6_BATT_FCC] = { 0x30, 10 },
	/* Keep BATT_VOLT_MAX in its GET representation. The PLQ110 SET
	 * uses per-cell mV, whereas the observed GET returned 8900000. */
	[ACE6_BATT_FV_RAW] = { 0x30, 8 },
	[ACE6_USB_CID] = { 0x32, 0x15 },
	/* These are firmware verdicts, not the AP-side SN28 authentication. */
	[ACE6_BATT_FW_AUTH] = { 0x30, 0x1e },
	[ACE6_BATT_FW_HMAC] = { 0x30, 0x28 },
	/* Stock USB_MOISTURE_DET_STS is the firmware's evaluated LPD verdict. */
	[ACE6_USB_MOISTURE] = { 0x32, 9 },
	[ACE6_USB_SUBTYPE] = { 0x32, 13 },
	[ACE6_USB_COLLAPSE] = { 0x32, 14 },
	[ACE6_BATT_UFCS_RUNNING] = { 0x30, 0x38 },
	[ACE6_UFCS_DEVICE_LOW] = { 0x32, 0x3a },
	[ACE6_UFCS_DEVICE_HIGH] = { 0x32, 0x3b },
	[ACE6_UFCS_SOURCE_LOW] = { 0x32, 0x3e },
	[ACE6_UFCS_SOURCE_HIGH] = { 0x32, 0x3f },
	/* Same-device oplus_chg_adsp_cp_get_work_status, USB_PPS_MOS_CTRL. */
	[ACE6_UFCS_ADSP_MOS] = { 0x32, 0x27 },
	/* Stock PLQ110 reads the USB input suspend state separately from ICL. */
	[ACE6_USB_SUSPEND_PMIC] = { 0x32, 0x1d },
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
	return notice == 0x32 || notice == 0x54 || notice == 0x55 || notice == 0x57 || notice == 0x58;
}

static inline unsigned
ace6_battery_request_bytes(unsigned query)
{
	return query == ACE6_BATT_CHARGER_STATE ? ACE6_OEM_REQ_BYTES : ACE6_BATT_BYTES;
}

static inline bool
ace6_battery_ufcs_buffer(unsigned query)
{
	return query >= ACE6_UFCS_PDOS && query <= ACE6_UFCS_EMARK;
}

static inline bool
ace6_battery_encode(unsigned query, uint8_t *out, size_t size)
{
	if (query >= ACE6_BATT_QUERY_COUNT || ace6_battery_ufcs_buffer(query) ||
	    !out || size < ace6_battery_request_bytes(query)) return false;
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

/* The PLQ110 OEM dump carries the Type-C state machine and misc status
 * alongside CHGR. Use the electrical role and CC attach state, not the
 * configured port mode or the vendor reverse-charge property. */
static inline enum ace6_typec_attachment
ace6_battery_decode_typec(const uint8_t *registers, uint32_t bytes, struct ace6_pmic_typec *port)
{
	enum {
		TYPEC_STATE_REG = 0x2b09, TYPEC_MISC_REG = 0x2b0b,
		TYPEC_STATE_WORD = 99, TYPEC_MISC_WORD = 103,
		ATTACH_STATE = 0x20, WATER = 0x80, SOURCE = 0x40,
		VBUS_ERROR = 0x10, CC_DEBOUNCED = 0x08, CC_ATTACHED = 0x01,
	};
	*port = (struct ace6_pmic_typec){ 0 };
	if (bytes < (TYPEC_MISC_WORD + 2) * 4 ||
	    ace6_battery_word(registers + TYPEC_STATE_WORD * 4) != TYPEC_STATE_REG ||
	    ace6_battery_word(registers + TYPEC_MISC_WORD * 4) != TYPEC_MISC_REG) return ACE6_TYPEC_UNKNOWN;

	uint32_t state = ace6_battery_word(registers + (TYPEC_STATE_WORD + 1) * 4);
	uint32_t misc = ace6_battery_word(registers + (TYPEC_MISC_WORD + 1) * 4);
	if (state > UINT8_MAX || misc > UINT8_MAX) return ACE6_TYPEC_UNKNOWN;
	*port = (struct ace6_pmic_typec){ true, state, misc };
	/* Qualcomm LPD excludes a debounced attachment from the raw water
	 * candidate path. Stock PLQ110 charges with 0xa3/0xab. Keep VBUS errors
	 * blocking, and qualify moisture separately with USB_MOISTURE_DET_STS. */
	if ((misc & VBUS_ERROR) || ((misc & WATER) && !(misc & CC_DEBOUNCED))) return ACE6_TYPEC_FAULT;
	if (!(state & ATTACH_STATE) && !(misc & CC_ATTACHED)) return ACE6_TYPEC_DETACHED;
	if (!(state & ATTACH_STATE) || (misc & (CC_DEBOUNCED | CC_ATTACHED)) != (CC_DEBOUNCED | CC_ATTACHED))
		return ACE6_TYPEC_UNKNOWN;
	return misc & SOURCE ? ACE6_TYPEC_SOURCE : ACE6_TYPEC_SINK;
}

/* The PLQ110 stock HAL's register dump stores address/value word pairs. */
static inline enum ace6_battery_reply
ace6_battery_decode_charger(const uint8_t *data, size_t size, struct ace6_pmic_sample *sample)
{
	enum {
		CHGR_STATUS_1 = 0x2606, CHGR_STATUS_5 = 0x260b,
		CHGR_STATUS_1_WORD = 15, CHGR_STATUS_5_WORD = 25,
		CHGR_CURRENT_LIMIT_WORD = 27, CHGR_CURRENT_TARGET_WORD = 31, CHGR_COMMAND_WORD = 41,
		CHGR_ENABLE_WORD = 43,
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
	/* Retain the stock dump's raw CHGR data separately from GLINK FCC GET.
	 * The address/value layout is known, but the units are firmware-specific. */
	sample->chgr = (struct ace6_pmic_chgr){ 0 };
	if (bytes >= (CHGR_COMMAND_WORD + 2) * 4 &&
	    ace6_battery_word(registers + CHGR_CURRENT_LIMIT_WORD * 4) == 0x260c &&
	    ace6_battery_word(registers + CHGR_CURRENT_TARGET_WORD * 4) == 0x260e &&
	    ace6_battery_word(registers + CHGR_COMMAND_WORD * 4) == 0x2642) {
		uint32_t limit = ace6_battery_word(registers + (CHGR_CURRENT_LIMIT_WORD + 1) * 4);
		uint32_t target = ace6_battery_word(registers + (CHGR_CURRENT_TARGET_WORD + 1) * 4);
		uint32_t command = ace6_battery_word(registers + (CHGR_COMMAND_WORD + 1) * 4);
		if (limit <= UINT8_MAX && target <= UINT8_MAX && command <= UINT8_MAX) {
			sample->chgr = (struct ace6_pmic_chgr){
				.valid = true, .status = status, .reg260c = limit, .reg260e = target, .reg2642 = command,
			};
		}
	}
	/* The PLQ110 ADSP's final BATT_CHG_EN GET reads 0x2646 bit 0.
	 * Capture it with the phase, independently of the earlier GLINK GET. */
	if (bytes >= (CHGR_ENABLE_WORD + 2) * 4 &&
	    ace6_battery_word(registers + CHGR_ENABLE_WORD * 4) == 0x2646) {
		uint32_t enable = ace6_battery_word(registers + (CHGR_ENABLE_WORD + 1) * 4);
		if (enable <= UINT8_MAX) {
			sample->chgr.enable_valid = true;
			sample->chgr.reg2646 = enable;
		}
	}

	uint32_t phase = status & CHGR_PHASE_MASK;
	sample->typec = ace6_battery_decode_typec(registers, bytes, &sample->port);
	sample->value = ACE6_BATT_STATUS_NOT_CHARGING;
	if (phase >= CHGR_TRICKLE && phase <= CHGR_TAPER && (modes & CHGR_CHARGE_MODES)) {
		sample->value = ACE6_BATT_STATUS_CHARGING;
	} else if (phase == CHGR_TERMINATE) {
		/* The gauge publisher also requires a full SOC. */
		sample->value = ACE6_BATT_STATUS_FULL;
	}
	return ACE6_BATT_VALUE;
}

static inline enum ace6_battery_reply
ace6_battery_decode(unsigned query, const uint8_t *data, size_t size, struct ace6_pmic_sample *sample)
{
	if (query >= ACE6_BATT_QUERY_COUNT || ace6_battery_ufcs_buffer(query) || !data || !sample || size < 12 ||
	    ace6_battery_word(data) != ACE6_BATT_OWNER || ace6_battery_word(data + 4) != ACE6_BATT_REQ_RESP ||
	    ace6_battery_word(data + 8) != (query == ACE6_BATT_CHARGER_STATE ?
	    ACE6_OEM_READ_BUFFER : ace6_battery_properties[query].opcode)) return ACE6_BATT_UNMATCHED;
	if (query == ACE6_BATT_CHARGER_STATE) return ace6_battery_decode_charger(data, size, sample);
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
	case ACE6_USB_CID:
	case ACE6_BATT_FW_AUTH:
	case ACE6_BATT_FW_HMAC:
	case ACE6_USB_MOISTURE:
	case ACE6_BATT_UFCS_RUNNING:
	case ACE6_UFCS_ADSP_MOS:
	case ACE6_USB_SUSPEND_PMIC:
		if (raw != 0 && raw != 1) return ACE6_BATT_REJECTED;
		break;
	case ACE6_USB_COLLAPSE:
		if (raw < 0) return ACE6_BATT_REJECTED;
		raw = raw != 0;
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
	case ACE6_BATT_FV_RAW:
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
	case ACE6_BATT_FCC:
		if (raw < 0 || raw > 20000000) return ACE6_BATT_REJECTED;
		break;
	case ACE6_USB_INPUT_LIMIT:
		if (raw == -1) raw = ACE6_USB_ICL_RELEASED;
		else if (raw < 0 || raw > 20000000) return ACE6_BATT_REJECTED;
		break;
	case ACE6_USB_TYPE:
	case ACE6_USB_SUBTYPE:
		/* Preserve known USB classes. Darwin treats other positive values as USB unknown. */
		if (raw < 0 || raw > 255) return ACE6_BATT_REJECTED;
		break;
	case ACE6_UFCS_DEVICE_LOW:
	case ACE6_UFCS_DEVICE_HIGH:
	case ACE6_UFCS_SOURCE_LOW:
	case ACE6_UFCS_SOURCE_HIGH:
		/* The signed sample slot carries each raw 32-bit word unchanged. */
		break;
	}
	*sample = (struct ace6_pmic_sample){ .value = raw };
	return ACE6_BATT_VALUE;
}

static inline bool
ace6_battery_coherent(int32_t first_online, int32_t last_online, int32_t status, int32_t present)
{
	return first_online == last_online &&
	    (status != ACE6_BATT_STATUS_CHARGING || (last_online && present));
}

#endif
