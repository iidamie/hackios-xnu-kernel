/* SPDX-License-Identifier: MIT */
#ifndef ACE6_UFCS_WIRE_H
#define ACE6_UFCS_WIRE_H

#include "../power/Ace6BatteryRead.h"
#include <sys/ace6_ufcs_provider.h>

/* PLQ110 oplus_chg_v2.ko uses opcode 0x10005, message IDs 0/1/2 for
 * PDOs, vendor power information and vendor e-marker, respectively.
 * The reply has four bytes of alignment before the 16 little-endian words. */
enum {
	ACE6_UFCS_BUFFER = 0x10005, ACE6_UFCS_BUFFER_REQ_BYTES = 20,
	ACE6_UFCS_BUFFER_OFFSET = 16, ACE6_UFCS_BUFFER_BYTES = 128,
	ACE6_UFCS_BUFFER_REPLY_BYTES = ACE6_UFCS_BUFFER_OFFSET + ACE6_UFCS_BUFFER_BYTES + 8,
	ACE6_UFCS_VERIFY_MESSAGE_ID = 3, ACE6_UFCS_VERIFY_REQ_BYTES = 44,
	ACE6_UFCS_POWER_READY_POLL_MS = 20, /* OnePlus HAL PDO SET */
	ACE6_UFCS_POWER_READY_MS = 37 * ACE6_UFCS_POWER_READY_POLL_MS,
	ACE6_UFCS_HANDSHAKE = 1u << 0, ACE6_UFCS_PDO_READY = 1u << 1,
	ACE6_UFCS_STOP_PUMP = 1u << 2, ACE6_UFCS_ATTACHMENT_CHANGED = 1u << 3,
	ACE6_UFCS_VERIFY_READY = 1u << 4, ACE6_UFCS_EMARK_READY = 1u << 5,
	ACE6_UFCS_VENDOR_POWER_READY = 1u << 6, ACE6_UFCS_POWER_READY = 1u << 7,
	ACE6_UFCS_FIRMWARE_RESET = 1u << 8,
	ACE6_UFCS_REFRESH_INPUT = 1u << 9, ACE6_UFCS_REFRESH_ROLE = 1u << 10,
	ACE6_UFCS_SESSION_READY = ACE6_UFCS_HANDSHAKE | ACE6_UFCS_PDO_READY |
	    ACE6_UFCS_VERIFY_READY | ACE6_UFCS_EMARK_READY | ACE6_UFCS_VENDOR_POWER_READY |
	    ACE6_UFCS_POWER_READY,
	ACE6_UFCS_SESSION_ABORT = ACE6_UFCS_ATTACHMENT_CHANGED | ACE6_UFCS_FIRMWARE_RESET,
};

enum ace6_ufcs_verdict {
	ACE6_UFCS_NO_VERDICT, ACE6_UFCS_INVALID_VERDICT, ACE6_UFCS_DENIED, ACE6_UFCS_VERIFIED,
};

struct ace6_ufcs_session_id {
	uint64_t attachment, transport;
};

static inline void
ace6_ufcs_clear(void *buffer, size_t size)
{
	volatile uint8_t *bytes = buffer;
	for (size_t i = 0; i < size; i++) bytes[i] = 0;
}

/* Match the original HAL adapter_verify_req_msg, including its zero
 * data_size and the alignment after the adapter key index. */
static inline void
ace6_ufcs_encode_verify(const struct ace6_ufcs_provider_reply *provider,
    uint8_t out[ACE6_UFCS_VERIFY_REQ_BYTES])
{
	ace6_battery_put(out, ACE6_BATT_OWNER);
	ace6_battery_put(out + 4, ACE6_BATT_REQ_RESP);
	ace6_battery_put(out + 8, ACE6_UFCS_BUFFER);
	ace6_battery_put(out + 12, 0);
	ace6_battery_put(out + 16, ACE6_UFCS_VERIFY_MESSAGE_ID);
	ace6_battery_put(out + 20, 1);
	ace6_battery_put(out + 24, sizeof(provider->bytes));
	for (size_t i = 0; i < sizeof(provider->bytes); i++) out[28 + i] = provider->bytes[i];
}

static inline bool
ace6_ufcs_same_session(struct ace6_ufcs_session_id a, struct ace6_ufcs_session_id b)
{
	return a.attachment && a.transport && a.attachment == b.attachment && a.transport == b.transport;
}

static inline bool
ace6_ufcs_same_transport(struct ace6_ufcs_session_id a, struct ace6_ufcs_session_id b)
{
	return a.transport && a.transport == b.transport;
}

static inline bool
ace6_ufcs_verify_reply(const uint8_t *data, size_t size, uint32_t *bytes)
{
	if (size != ACE6_UFCS_BUFFER_REPLY_BYTES || ace6_battery_word(data) != ACE6_BATT_OWNER ||
	    ace6_battery_word(data + 4) != ACE6_BATT_REQ_RESP || ace6_battery_word(data + 8) != ACE6_UFCS_BUFFER ||
	    ace6_battery_word(data + ACE6_UFCS_BUFFER_REPLY_BYTES - 4) != ACE6_UFCS_VERIFY_MESSAGE_ID)
		return false;
	*bytes = ace6_battery_word(data + ACE6_UFCS_BUFFER_REPLY_BYTES - 8);
	return true;
}

/* Stock completes the initial dispatch for a nonempty, in-bounds buffer.
 * Its contents do not establish the adapter's identity. */
static inline enum ace6_battery_reply
ace6_ufcs_decode_provision(const uint8_t *data, size_t size)
{
	uint32_t bytes;
	if (!ace6_ufcs_verify_reply(data, size, &bytes)) return ACE6_BATT_UNMATCHED;
	return bytes && bytes <= ACE6_UFCS_BUFFER_BYTES ? ACE6_BATT_VALUE : ACE6_BATT_REJECTED;
}

/* Reply to an in-flight adapter verification on the serialized PMIC slot.
 * The request owner supplies its saved attachment and channel lifetime,
 * and must retire the slot on timeout or invalidation before issuing another.
 * Notification 0x75 and the provider's ioctl have no verdict semantics. */
static inline enum ace6_ufcs_verdict
ace6_ufcs_decode_verdict(struct ace6_ufcs_session_id request, struct ace6_ufcs_session_id live,
    const uint8_t *data, size_t size)
{
	uint32_t bytes;
	if (!ace6_ufcs_same_session(request, live) || !ace6_ufcs_verify_reply(data, size, &bytes))
		return ACE6_UFCS_NO_VERDICT;
	if (!bytes || bytes > ACE6_UFCS_BUFFER_BYTES) return ACE6_UFCS_INVALID_VERDICT;

	/* The stock callback tests the first result word as a boolean in a
	 * fixed-size frame. PLQ110 can declare a one-byte result. Bytes outside
	 * the declared result are padding and cannot authorize the adapter. */
	if (bytes > sizeof(uint64_t)) bytes = sizeof(uint64_t);
	const uint8_t *word = data + ACE6_UFCS_BUFFER_OFFSET;
	uint8_t result = 0;
	for (uint32_t i = 0; i < bytes; ++i) result |= word[i];
	return result ? ACE6_UFCS_VERIFIED : ACE6_UFCS_DENIED;
}

static inline void
ace6_ufcs_encode_buffer(unsigned query, uint8_t out[ACE6_UFCS_BUFFER_REQ_BYTES])
{
	ace6_battery_put(out, ACE6_BATT_OWNER);
	ace6_battery_put(out + 4, ACE6_BATT_REQ_RESP);
	ace6_battery_put(out + 8, ACE6_UFCS_BUFFER);
	ace6_battery_put(out + 12, ACE6_UFCS_BUFFER_BYTES);
	ace6_battery_put(out + 16, query - ACE6_UFCS_PDOS);
}

static inline enum ace6_battery_reply
ace6_ufcs_decode_buffer(unsigned query, const uint8_t *data, size_t size, struct ace6_pmic_sample *sample)
{
	if (size != ACE6_UFCS_BUFFER_REPLY_BYTES || ace6_battery_word(data) != ACE6_BATT_OWNER ||
	    ace6_battery_word(data + 4) != ACE6_BATT_REQ_RESP ||
	    ace6_battery_word(data + 8) != ACE6_UFCS_BUFFER ||
	    ace6_battery_word(data + ACE6_UFCS_BUFFER_REPLY_BYTES - 4) != query - ACE6_UFCS_PDOS)
		return ACE6_BATT_UNMATCHED;
	uint32_t bytes = ace6_battery_word(data + ACE6_UFCS_BUFFER_REPLY_BYTES - 8);
	if (!bytes || bytes > ACE6_UFCS_BUFFER_BYTES || bytes % 8) return ACE6_BATT_REJECTED;

	struct ace6_pmic_sample parsed = { 0 };
	bool terminated = false;
	for (unsigned offset = 0; offset < bytes; offset += 8) {
		const uint8_t *p = data + ACE6_UFCS_BUFFER_OFFSET + offset;
		uint64_t word = ace6_battery_word(p) | (uint64_t)ace6_battery_word(p + 4) << 32;
		if (query == ACE6_UFCS_EMARK) {
			/* Stock consumes only the first word. Zero is a reported
			 * cable error, distinct from a missing reply. */
			parsed.ufcs_words[0] = word;
			parsed.value = 1;
			break;
		}
		if (!word) {
			terminated = true;
			continue;
		}
		if (terminated || parsed.value == ACE6_UFCS_PDO_MAX) return ACE6_BATT_REJECTED;
		if (query == ACE6_UFCS_POWER_INFO) {
			parsed.ufcs_words[parsed.value++] = word;
			continue;
		}
		struct ace6_ufcs_pdo pdo = {
			.min_mv = ((word >> 24) & 0xffff) * 10, .max_mv = ((word >> 40) & 0xffff) * 10,
			.min_ma = (word & 0xff) * 10, .max_ma = ((word >> 8) & 0xffff) * 10,
			.step_mv = (1 + ((word >> 56) & 1)) * 10,
			.step_ma = (1 + ((word >> 57) & 7)) * 10,
			.index = (unsigned)(word >> 60),
		};
		if (!pdo.min_mv || pdo.min_mv > pdo.max_mv || !pdo.min_ma || pdo.min_ma > pdo.max_ma ||
		    pdo.index == 0 || pdo.index > ACE6_UFCS_PDO_MAX) return ACE6_BATT_REJECTED;
		for (int32_t i = 0; i < parsed.value; i++)
			if (parsed.pdo[i].index == pdo.index) return ACE6_BATT_REJECTED;
		parsed.pdo[parsed.value++] = pdo;
	}
	if (!parsed.value && query == ACE6_UFCS_PDOS) return ACE6_BATT_REJECTED;
	*sample = parsed;
	return ACE6_BATT_VALUE;
}

static inline unsigned
ace6_ufcs_notice(const uint8_t *data, size_t size)
{
	if (size != ACE6_PMIC_NOTIFY_BYTES || ace6_battery_word(data) != ACE6_BATT_OWNER ||
	    ace6_battery_word(data + 4) != ACE6_PMIC_NOTIFY ||
	    ace6_battery_word(data + 8) != ACE6_PMIC_NOTIFY_IND) return 0;
	switch (ace6_battery_word(data + 12)) {
	/* The stock ADSP HAL only updates its factory-test flag for these. */
	case 0x68: case 0x69: return 0;
	case 0x70: return ACE6_UFCS_POWER_READY;
	case 0x71: return ACE6_UFCS_HANDSHAKE;
	/* BC_UFCS_DISABLE_MOS queues CP_SET_WORK_START(false) in the stock worker. */
	case 0x73: return ACE6_UFCS_STOP_PUMP;
	case 0x74: return ACE6_UFCS_PDO_READY;
	case 0x75: return ACE6_UFCS_VERIFY_READY;
	case 0x76: return ACE6_UFCS_EMARK_READY;
	case 0x77: return ACE6_UFCS_VENDOR_POWER_READY;
	case 0x7e: return ACE6_UFCS_FIRMWARE_RESET;
	/* Plug IRQ schedules USB_IN_STATUS in the stock HAL. OTG, CC and
	 * role events can also change whether the port is a wired sink. */
	case 0x32: case 0x57: return ACE6_UFCS_REFRESH_INPUT;
	case 0x50: case 0x51: case 0x53: case 0x55: case 0x7d:
		return ACE6_UFCS_REFRESH_INPUT | ACE6_UFCS_REFRESH_ROLE;
	default: return 0;
	}
}

#endif
