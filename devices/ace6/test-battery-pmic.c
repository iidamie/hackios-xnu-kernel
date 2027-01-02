/* SPDX-License-Identifier: MIT */
/* Host regression for the PLQ110 wire codec and GLINK channel. */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "../../xnu26/files/bsd/dev/ace6/adsp/ace6_adsp_pmic.h"
#include "../../xnu26/files/bsd/dev/ace6/power/Ace6UfcsMonitor.h"

enum { GLINK_CLOSE = 3, GLINK_INTENT = 5, GLINK_RX_INTENT_REQ = 7,
	GLINK_RX_INTENT_REQ_ACK = 8, GLINK_TX_DATA = 9, GLINK_TX_DATA_CONT = 12, GLINK_DONE_REUSE = 14 };
struct glink_remote_intent { uint32_t id; };
struct glink_intent_pool { struct glink_remote_intent *head; };
static struct glink_remote_intent peer = { 42 };
static bool adsp_hw_up, blocked, available, reused;
static int glink_rx_lock;
static uint32_t glink_our_q, glink_our_q_size = 1024, glink_tx_write_pos;
static uint32_t glink_their_q, glink_their_q_size = 64;
static uint8_t incoming[64], outgoing[64];
static unsigned sent_count;
static uint64_t clock_us;

#define say(...) printf(__VA_ARGS__)

static uint64_t now_us(void) { return clock_us; }
static void lck_mtx_lock(int *lock) { assert(!(*lock)++); }
static void lck_mtx_unlock(int *lock) { assert(--(*lock) == 0); }
static bool
smem_peek(uint32_t offset, void *data, uint32_t bytes)
{
	assert(offset + bytes <= sizeof(incoming));
	memcpy(data, incoming + offset, bytes);
	return true;
}

static bool
glink_q_write(uint32_t queue, uint32_t size, uint32_t *position, const void *data, uint32_t bytes)
{
	assert(queue == glink_our_q && size == glink_our_q_size && position == &glink_tx_write_pos);
	assert(bytes <= sizeof(outgoing));
	if (blocked) return false;
	sent_count++;
	memcpy(outgoing, data, bytes);
	return true;
}

static bool
glink_send_cmd2(uint16_t cmd, uint16_t cid, uint32_t value)
{
	uint32_t words[] = { cmd | (uint32_t)cid << 16, value };
	return glink_q_write(glink_our_q, glink_our_q_size, &glink_tx_write_pos, words, sizeof(words));
}

static bool
glink_send_open(uint16_t cid, const char *name)
{
	assert(cid == 3 && strcmp(name, "PMIC_RTR_ADSP_APPS") == 0);
	return !blocked;
}

static void
glink_complete_their_intent(struct glink_intent_pool *pool, uint32_t id, bool reuse)
{
	assert(pool->head == &peer && id == peer.id);
	available = reused = reuse;
	if (!reuse) pool->head = NULL;
}

static bool
glink_try_take_their_intent(struct glink_intent_pool *pool, uint32_t size, uint32_t *id)
{
	assert(size == ACE6_BATT_BYTES || size == ACE6_PMIC_SUBSCRIBE_BYTES || size == ACE6_OEM_REQ_BYTES ||
	    size == ACE6_UFCS_BUFFER_REQ_BYTES || size == ACE6_UFCS_VERIFY_REQ_BYTES);
	if (!pool->head || !available) return false;
	available = false;
	*id = peer.id;
	return true;
}

#include "../../xnu26/files/bsd/dev/ace6/adsp/ace6_adsp_pmic.inc"

static void
make_reply(unsigned query, uint32_t value, uint32_t result, uint8_t *frame)
{
	assert(ace6_battery_encode(query, frame, ACE6_BATT_BYTES));
	ace6_battery_put(frame + 12, ace6_battery_properties[query].property);
	ace6_battery_put(frame + 16, value);
	ace6_battery_put(frame + 20, result);
}

static void
test_codec(void)
{
	const uint32_t ids[] = { 0, 2, 4, 7, 9, 12, 0, 1, 3, 7, 0x32, 0x18 };
	const int32_t samples[] = { 1, 1, 4750, 3880000, -212000, -125, 1, 5000000, 500000, 1, 0x101, 1 };
	const int32_t decoded[] = { 1, 1, 4750, 3880000, 212000, -125, 1, 5000000, 500000, 1, 1, 1 };
	for (unsigned query = 0; query < ACE6_BATT_CHARGER_STATE; query++) {
		uint8_t frame[ACE6_BATT_BYTES];
		assert(ace6_battery_encode(query, frame, sizeof(frame)));
		assert(ace6_battery_word(frame) == 32778 && ace6_battery_word(frame + 4) == 1);
		bool usb = query >= ACE6_USB_ONLINE && query <= ACE6_USB_IN_STATUS;
		assert(ace6_battery_word(frame + 8) == (usb ? 0x32u : 0x30u));
		assert(ace6_battery_word(frame + 12) == 0 && ace6_battery_word(frame + 16) == ids[query]);
		assert(ace6_battery_word(frame + 20) == 0);
		struct ace6_pmic_sample value = { .value = INT32_MIN };
		make_reply(query, (uint32_t)samples[query], 0, frame);
		assert(ace6_battery_decode(query, frame, sizeof(frame) - 1, &value) == ACE6_BATT_UNMATCHED);
		assert(value.value == INT32_MIN);
		assert(ace6_battery_decode(query, frame, sizeof(frame), &value) == ACE6_BATT_VALUE);
		assert(value.value == decoded[query]);
		make_reply(query, (uint32_t)samples[query], 9, frame);
		assert(ace6_battery_decode(query, frame, sizeof(frame), &value) == ACE6_BATT_REJECTED);
		make_reply(query, (uint32_t)INT32_MIN, 0, frame);
		assert(ace6_battery_decode(query, frame, sizeof(frame), &value) == ACE6_BATT_REJECTED);
	}
	uint8_t no_input[ACE6_BATT_BYTES];
	struct ace6_pmic_sample present = { .value = 1 };
	assert(ace6_battery_encode(ACE6_USB_PORT_LIMIT, no_input, sizeof(no_input)));
	assert(ace6_battery_word(no_input + 8) == 0x32 && ace6_battery_word(no_input + 16) == 4);
	make_reply(ACE6_USB_PORT_LIMIT, 500000, 0, no_input);
	assert(ace6_battery_decode(ACE6_USB_PORT_LIMIT, no_input, sizeof(no_input), &present) == ACE6_BATT_VALUE);
	assert(present.value == 500000);
	assert(ace6_battery_encode(ACE6_USB_POWER_ROLE, no_input, sizeof(no_input)));
	assert(ace6_battery_word(no_input + 8) == 0x32 && ace6_battery_word(no_input + 16) == 0x47);
	make_reply(ACE6_USB_POWER_ROLE, ACE6_USB_REVERSE, 0, no_input);
	assert(ace6_battery_decode(ACE6_USB_POWER_ROLE, no_input, sizeof(no_input), &present) == ACE6_BATT_VALUE);
	assert(present.value == ACE6_USB_REVERSE);
	make_reply(ACE6_USB_POWER_ROLE, 2, 0, no_input);
	assert(ace6_battery_decode(ACE6_USB_POWER_ROLE, no_input, sizeof(no_input), &present) == ACE6_BATT_REJECTED);
	present.value = 1;
	make_reply(ACE6_USB_TYPE, 3, 0, no_input);
	ace6_battery_put(no_input + 12, 6);
	assert(ace6_battery_decode(ACE6_USB_TYPE, no_input, sizeof(no_input), &present) == ACE6_BATT_UNMATCHED);
	assert(present.value == 1);
	make_reply(ACE6_USB_IN_STATUS, 0, 0, no_input);
	assert(ace6_battery_decode(ACE6_USB_ONLINE, no_input, sizeof(no_input), &present) == ACE6_BATT_UNMATCHED);
	assert(ace6_battery_decode(ACE6_USB_IN_STATUS, no_input, sizeof(no_input), &present) == ACE6_BATT_VALUE);
	assert(present.value == 0);
	const struct {
		unsigned query;
		uint32_t opcode, property, raw;
		int32_t value;
	} readbacks[] = {
		{ ACE6_USB_INPUT_LIMIT, 0x32, 5, 1500000, 1500000 },
		{ ACE6_USB_INPUT_LIMIT, 0x32, 5, 0, 0 },
		{ ACE6_USB_INPUT_LIMIT, 0x32, 5, UINT32_MAX, ACE6_USB_ICL_RELEASED },
		{ ACE6_BATT_FCC, 0x30, 10, 6500000, 6500000 },
		{ ACE6_BATT_FV_RAW, 0x30, 8, 8900000, 8900000 },
		{ ACE6_USB_CID, 0x32, 0x15, 1, 1 },
		{ ACE6_USB_MOISTURE, 0x32, 9, 0, 0 },
		{ ACE6_USB_MOISTURE, 0x32, 9, 1, 1 },
		{ ACE6_BATT_FW_AUTH, 0x30, 0x1e, 1, 1 },
		{ ACE6_BATT_FW_HMAC, 0x30, 0x28, 0, 0 },
	};
	for (unsigned i = 0; i < sizeof(readbacks) / sizeof(readbacks[0]); i++) {
		unsigned query = readbacks[i].query;
		assert(ace6_battery_encode(query, no_input, sizeof(no_input)));
		assert(ace6_battery_word(no_input + 8) == readbacks[i].opcode);
		assert(ace6_battery_word(no_input + 16) == readbacks[i].property);
		struct ace6_pmic_sample value = { .value = -1 };
		make_reply(query, readbacks[i].raw, 0, no_input);
		assert(ace6_battery_decode(query, no_input, sizeof(no_input), &value) == ACE6_BATT_VALUE);
		assert(value.value == readbacks[i].value);
		make_reply(query, UINT32_MAX - 1, 0, no_input);
		assert(ace6_battery_decode(query, no_input, sizeof(no_input), &value) == ACE6_BATT_REJECTED);
		assert(value.value == readbacks[i].value);
	}
	for (int32_t status = ACE6_BATT_STATUS_UNKNOWN; status <= ACE6_BATT_STATUS_FULL; status++) {
		struct ace6_pmic_sample actual = { .value = -1 };
		make_reply(ACE6_BATT_STATUS, (uint32_t)status, 0, no_input);
		assert(ace6_battery_decode(ACE6_BATT_STATUS, no_input, sizeof(no_input), &actual) == ACE6_BATT_VALUE);
		assert(actual.value == status);
		assert(ace6_battery_decode(ACE6_BATT_CHG_EN, no_input, sizeof(no_input), &actual) == ACE6_BATT_UNMATCHED);
	}
	make_reply(ACE6_BATT_STATUS, ACE6_BATT_STATUS_FULL + 1, 0, no_input);
	assert(ace6_battery_decode(ACE6_BATT_STATUS, no_input, sizeof(no_input), &present) == ACE6_BATT_REJECTED);
	make_reply(ACE6_BATT_CHG_EN, 0, 0, no_input);
	assert(ace6_battery_decode(ACE6_BATT_CHG_EN, no_input, sizeof(no_input), &present) == ACE6_BATT_VALUE);
	assert(present.value == 0);
	make_reply(ACE6_USB_MOISTURE, 2, 0, no_input);
	assert(ace6_battery_decode(ACE6_USB_MOISTURE, no_input, sizeof(no_input), &present) == ACE6_BATT_REJECTED);
	assert(present.value == 0);
	make_reply(ACE6_BATT_CHG_EN, 2, 0, no_input);
	assert(ace6_battery_decode(ACE6_BATT_CHG_EN, no_input, sizeof(no_input), &present) == ACE6_BATT_REJECTED);
	assert(present.value == 0);
	assert(ace6_battery_coherent(0, 0, 2, 1));
	assert(ace6_battery_coherent(1, 1, 1, 1));
	assert(!ace6_battery_coherent(1, 0, 2, 1));
	assert(!ace6_battery_coherent(0, 0, 1, 1));
}

static void
make_charger_reply(uint8_t frame[ACE6_OEM_REPLY_BYTES], uint32_t phase, uint32_t modes)
{
	memset(frame, 0, ACE6_OEM_REPLY_BYTES);
	ace6_battery_put(frame, ACE6_BATT_OWNER);
	ace6_battery_put(frame + 4, ACE6_BATT_REQ_RESP);
	ace6_battery_put(frame + 8, ACE6_OEM_READ_BUFFER);
	ace6_battery_put(frame + (3 + 15) * 4, 0x2606);
	ace6_battery_put(frame + (3 + 16) * 4, phase);
	ace6_battery_put(frame + (3 + 25) * 4, 0x260b);
	ace6_battery_put(frame + (3 + 26) * 4, modes);
	ace6_battery_put(frame + (3 + 27) * 4, 0x260c);
	ace6_battery_put(frame + (3 + 28) * 4, 0x0c);
	ace6_battery_put(frame + (3 + 31) * 4, 0x260e);
	ace6_battery_put(frame + (3 + 32) * 4, 0x0c);
	ace6_battery_put(frame + (3 + 41) * 4, 0x2642);
	ace6_battery_put(frame + (3 + 42) * 4, 0x05);
	ace6_battery_put(frame + (3 + 43) * 4, 0x2646);
	ace6_battery_put(frame + (3 + 44) * 4, 1);
	ace6_battery_put(frame + (3 + 99) * 4, 0x2b09);
	ace6_battery_put(frame + (3 + 100) * 4, 0x63);
	ace6_battery_put(frame + (3 + 103) * 4, 0x2b0b);
	ace6_battery_put(frame + (3 + 104) * 4, 0x29);
	ace6_battery_put(frame + 12 + ACE6_OEM_DATA_BYTES, ACE6_OEM_DATA_BYTES);
}

static void
test_charger_codec(void)
{
	uint8_t request[ACE6_OEM_REQ_BYTES];
	assert(!ace6_battery_encode(ACE6_BATT_CHARGER_STATE, request, sizeof(request) - 1));
	assert(ace6_battery_encode(ACE6_BATT_CHARGER_STATE, request, sizeof(request)));
	assert(ace6_battery_word(request) == 32778 && ace6_battery_word(request + 4) == 1);
	assert(ace6_battery_word(request + 8) == 0x10000 && ace6_battery_word(request + 12) == 512);
	const int32_t expected[] = { 3, 1, 1, 1, 1, 4, 3, 3 };
	uint8_t frame[ACE6_OEM_REPLY_BYTES];
	struct ace6_pmic_sample value = { .value = -1 };
	for (unsigned phase = 0; phase < 8; phase++) {
		make_charger_reply(frame, 0x80 | phase, 0xb2);
		assert(ace6_battery_decode(ACE6_BATT_CHARGER_STATE, frame, sizeof(frame), &value) == ACE6_BATT_VALUE);
		assert(value.value == expected[phase]);
		assert(value.typec == ACE6_TYPEC_SINK);
		assert(value.chgr.valid && value.chgr.status == (0x80 | phase) &&
		    value.chgr.reg260c == 0x0c && value.chgr.reg260e == 0x0c && value.chgr.reg2642 == 0x05);
		assert(value.chgr.enable_valid && value.chgr.reg2646 == 1);
	}
	make_charger_reply(frame, 0x83, 0xb2);
	ace6_battery_put(frame + (3 + 44) * 4, 0);
	assert(ace6_battery_decode(ACE6_BATT_CHARGER_STATE, frame, sizeof(frame), &value) == ACE6_BATT_VALUE);
	assert(value.chgr.enable_valid && value.chgr.reg2646 == 0 && value.value == ACE6_BATT_STATUS_CHARGING);
	ace6_battery_put(frame + (3 + 44) * 4, 0x100);
	assert(ace6_battery_decode(ACE6_BATT_CHARGER_STATE, frame, sizeof(frame), &value) == ACE6_BATT_VALUE);
	assert(!value.chgr.enable_valid && value.chgr.valid);
	ace6_battery_put(frame + 12 + ACE6_OEM_DATA_BYTES, 42 * 4);
	assert(ace6_battery_decode(ACE6_BATT_CHARGER_STATE, frame, sizeof(frame), &value) == ACE6_BATT_VALUE);
	assert(!value.chgr.valid);
	make_charger_reply(frame, 0x83, 0xb0);
	assert(ace6_battery_decode(ACE6_BATT_CHARGER_STATE, frame, sizeof(frame), &value) == ACE6_BATT_VALUE);
	assert(value.value == ACE6_BATT_STATUS_NOT_CHARGING);
	assert(ace6_battery_decode(ACE6_BATT_CHARGER_STATE, frame, sizeof(frame) - 1, &value) == ACE6_BATT_REJECTED);
	ace6_battery_put(frame + 12 + ACE6_OEM_DATA_BYTES, 26 * 4);
	assert(ace6_battery_decode(ACE6_BATT_CHARGER_STATE, frame, sizeof(frame), &value) == ACE6_BATT_REJECTED);
	make_charger_reply(frame, 0x83, 0xb2);
	ace6_battery_put(frame + (3 + 25) * 4, 0x260a);
	assert(ace6_battery_decode(ACE6_BATT_CHARGER_STATE, frame, sizeof(frame), &value) == ACE6_BATT_REJECTED);
	assert(ace6_battery_decode(ACE6_BATT_STATUS, frame, sizeof(frame), &value) == ACE6_BATT_UNMATCHED);

	make_charger_reply(frame, 0x83, 0xb2);
	const struct {
		uint32_t state, misc;
		enum ace6_typec_attachment expected;
	} cases[] = {
		{ 0x63, 0x29, ACE6_TYPEC_SINK },
		{ 0x63, 0x69, ACE6_TYPEC_SOURCE },
		{ 0x63, 0xa9, ACE6_TYPEC_SINK },
		/* PLQ110 stock snapshot with CHGR=0x83, output enabled and CID=1. */
		{ 0xa3, 0xab, ACE6_TYPEC_SINK },
		{ 0x63, 0x39, ACE6_TYPEC_FAULT },
		{ 0xa3, 0xbb, ACE6_TYPEC_FAULT },
		{ 0x43, 0x80, ACE6_TYPEC_FAULT },
		{ 0x63, 0xa1, ACE6_TYPEC_FAULT },
		{ 0x63, 0xe9, ACE6_TYPEC_SOURCE },
		{ 0x63, 0x21, ACE6_TYPEC_UNKNOWN },
		{ 0x43, 0x29, ACE6_TYPEC_UNKNOWN },
		{ 0x43, 0x00, ACE6_TYPEC_DETACHED },
		{ 0x63, 0x129, ACE6_TYPEC_UNKNOWN },
	};
	for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		ace6_battery_put(frame + (3 + 100) * 4, cases[i].state);
		ace6_battery_put(frame + (3 + 104) * 4, cases[i].misc);
		assert(ace6_battery_decode(ACE6_BATT_CHARGER_STATE, frame, sizeof(frame), &value) == ACE6_BATT_VALUE);
		assert(value.typec == cases[i].expected && value.value == ACE6_BATT_STATUS_CHARGING);
		assert(value.port.valid == (cases[i].misc <= UINT8_MAX));
		if (value.port.valid)
			assert(value.port.state == cases[i].state && value.port.misc == cases[i].misc);
	}
	ace6_battery_put(frame + (3 + 104) * 4, 0x29);
	ace6_battery_put(frame + 12 + ACE6_OEM_DATA_BYTES, 104 * 4);
	assert(ace6_battery_decode(ACE6_BATT_CHARGER_STATE, frame, sizeof(frame), &value) == ACE6_BATT_VALUE);
	assert(value.typec == ACE6_TYPEC_UNKNOWN && !value.port.valid);
	ace6_battery_put(frame + 12 + ACE6_OEM_DATA_BYTES, ACE6_OEM_DATA_BYTES);
	ace6_battery_put(frame + (3 + 103) * 4, 0x2b0c);
	assert(ace6_battery_decode(ACE6_BATT_CHARGER_STATE, frame, sizeof(frame), &value) == ACE6_BATT_VALUE);
	assert(value.typec == ACE6_TYPEC_UNKNOWN && !value.port.valid);
}

static void
test_channel(void)
{
	struct ace6_pmic_sample value = { .value = 0 };
	assert(!ace6_adsp_pmic_start(false));
	assert(ace6_adsp_pmic_send(ACE6_BATT_STATUS) == ENXIO);
	adsp_hw_up = true;
	assert(ace6_adsp_pmic_start(false));
	assert(ace6_adsp_pmic_send(ACE6_BATT_QUERY_COUNT) == EINVAL);
	assert(ace6_adsp_pmic_send(ACE6_BATT_CAPACITY) == EAGAIN && pmic.open_sent);
	pmic.opened = true;
	pmic.remote = 17;
	assert(ace6_adsp_pmic_send(ACE6_BATT_CAPACITY) == EAGAIN);
	assert(pmic.advertised == PMIC_INITIAL_INTENTS && sent_count == PMIC_INITIAL_INTENTS + 1);
	assert(ace6_battery_word(outgoing) == (GLINK_RX_INTENT_REQ | (PMIC_CID << 16)));
	assert(ace6_adsp_pmic_send(ACE6_BATT_CAPACITY) == EAGAIN && sent_count == PMIC_INITIAL_INTENTS + 1);
	assert(pmic_intent_request(PMIC_INTENT_BYTES + 1) && ace6_battery_word(outgoing + 4) == 0);
	assert(pmic_intent_request(PMIC_INTENT_BYTES) && ace6_battery_word(outgoing + 4) == 1);
	pmic.intents.head = &peer;
	available = true;
	blocked = true;
	assert(ace6_adsp_pmic_send(ACE6_BATT_CAPACITY) == EAGAIN && available && reused);
	blocked = false;
	assert(!ace6_adsp_pmic_send(ACE6_BATT_CAPACITY));
	assert(ace6_battery_word(outgoing + 4) == peer.id);
	assert(ace6_adsp_pmic_send(ACE6_BATT_STATUS) == EAGAIN && pmic.pending);
	make_reply(ACE6_BATT_PRESENT, 1, 0, incoming + 16);
	assert(pmic_receive(GLINK_TX_DATA, 1, 0, 24, 0));
	assert(ace6_adsp_pmic_result(&value) == EAGAIN);
	make_reply(ACE6_BATT_CAPACITY, 4750, 0, incoming + 16);
	assert(pmic_receive(GLINK_TX_DATA, 1, 0, 12, 12));
	memcpy(incoming + 16, incoming + 28, 12);
	blocked = true;
	assert(!pmic_receive(GLINK_TX_DATA_CONT, 1, 0, 12, 0));
	assert(ace6_adsp_pmic_result(&value) == EAGAIN);
	blocked = false;
	assert(pmic_receive(GLINK_TX_DATA_CONT, 1, 0, 12, 0));
	assert(!ace6_adsp_pmic_result(&value) && value.value == 4750);

	uint8_t reply[ACE6_OEM_REPLY_BYTES];
	make_charger_reply(reply, 0x83, 0xb2);
	available = true;
	assert(!ace6_adsp_pmic_send(ACE6_BATT_CHARGER_STATE));
	assert(ace6_battery_word(outgoing + 8) == 16 && ace6_battery_word(outgoing + 24) == 0x10000);
	for (unsigned offset = 0; offset < sizeof(reply); offset += 16) {
		/* Start payload at ring byte 56, crossing the boundary in every fragment. */
		memcpy(incoming + 56, reply + offset, 8);
		memcpy(incoming, reply + offset + 8, 8);
		unsigned remaining = sizeof(reply) - offset - 16;
		unsigned command = offset ? GLINK_TX_DATA_CONT : GLINK_TX_DATA;
		if (!remaining) {
			blocked = true;
			assert(!pmic_receive(command, 1, 40, 16, remaining));
			assert(ace6_adsp_pmic_result(&value) == EAGAIN);
			blocked = false;
		}
		assert(pmic_receive(command, 1, 40, 16, remaining));
	}
	assert(!ace6_adsp_pmic_result(&value) && value.value == ACE6_BATT_STATUS_CHARGING);
	assert(value.typec == ACE6_TYPEC_SINK);
	available = true;
	assert(!ace6_adsp_pmic_send(ACE6_BATT_STATUS));
	ace6_adsp_pmic_reconnect();
	assert(pmic.closing && pmic.close_sent && ace6_adsp_pmic_result(&value) == ENOTCONN);
	make_reply(ACE6_BATT_STATUS, 1, 0, incoming + 16);
	assert(pmic_receive(GLINK_TX_DATA, 1, 0, 24, 0));
	pmic.close_ack = true;
	pmic_finish_close();
	assert(pmic.closing);
	pmic.remote = 0;
	pmic_finish_close();
	assert(pmic.wanted && !pmic.opened && !pmic.intents.head && !pmic.pending);
	assert(ace6_adsp_pmic_send(ACE6_BATT_STATUS) == EAGAIN && pmic.open_sent);
	ace6_adsp_pmic_stop();
	assert(!pmic.wanted && ace6_adsp_pmic_send(ACE6_BATT_STATUS) == ENXIO);
}

static void
test_usb_notification(void)
{
	memset(&pmic, 0, sizeof(pmic));
	assert(ace6_adsp_pmic_start(true));
	assert(ace6_adsp_pmic_send(ACE6_USB_ONLINE) == EAGAIN && pmic.open_sent);
	pmic.opened = true;
	pmic.remote = 17;
	pmic.intents.head = &peer;
	available = true;
	assert(ace6_adsp_pmic_send(ACE6_USB_ONLINE) == EAGAIN);
	assert(pmic.subscribed && !pmic.pending);
	uint8_t expected[ACE6_PMIC_SUBSCRIBE_BYTES];
	ace6_pmic_encode_subscribe(expected);
	assert(ace6_battery_word(outgoing + 8) == sizeof(expected));
	assert(ace6_battery_word(expected) == ACE6_BATT_OWNER);
	assert(ace6_battery_word(expected + 4) == 2 && ace6_battery_word(expected + 8) == 4);
	assert(!memcmp(outgoing + 16, expected, sizeof(expected)));
	for (unsigned i = 12; i < sizeof(expected); i++) assert(!expected[i]);

	available = true;
	assert(!ace6_adsp_pmic_send(ACE6_USB_ONLINE) && pmic.pending);
	uint8_t *message = incoming + 16;
	ace6_battery_put(message, ACE6_BATT_OWNER);
	ace6_battery_put(message + 4, ACE6_PMIC_NOTIFY);
	ace6_battery_put(message + 8, ACE6_PMIC_NOTIFY_IND);
	ace6_battery_put(message + 12, 0x30);
	assert(pmic_receive(GLINK_TX_DATA, 1, 0, 16, 0));
	bool connected = false;
	assert(!ace6_adsp_pmic_take_usb_notice(&connected) && connected);
	ace6_battery_put(message + 12, 0x57);
	assert(pmic_receive(GLINK_TX_DATA, 1, 0, 8, 8));
	memcpy(message, message + 8, 8);
	blocked = true;
	assert(!pmic_receive(GLINK_TX_DATA_CONT, 1, 0, 8, 0));
	assert(!ace6_adsp_pmic_take_usb_notice(NULL));
	blocked = false;
	assert(pmic_receive(GLINK_TX_DATA_CONT, 1, 0, 8, 0));
	assert(ace6_adsp_pmic_take_usb_notice(NULL) && !ace6_adsp_pmic_take_usb_notice(NULL));
	struct ace6_pmic_sample value = { .value = -1 };
	assert(ace6_adsp_pmic_result(&value) == EAGAIN && value.value == -1);
	make_reply(ACE6_USB_ONLINE, 0, 0, message);
	assert(pmic_receive(GLINK_TX_DATA, 1, 0, ACE6_BATT_BYTES, 0));
	assert(!ace6_adsp_pmic_result(&value) && value.value == 0);
	ace6_adsp_pmic_reconnect();
	pmic.close_ack = true;
	pmic.remote = 0;
	pmic_finish_close();
	assert(pmic.subscribe_usb && !pmic.subscribed && !ace6_adsp_pmic_take_usb_notice(&connected) && !connected);
}

static void
make_set_reply(uint8_t frame[ACE6_BATT_BYTES], uint32_t opcode, uint32_t property, uint32_t result)
{
	ace6_battery_put(frame, 32778);
	ace6_battery_put(frame + 4, 1);
	ace6_battery_put(frame + 8, opcode);
	ace6_battery_put(frame + 12, property);
	ace6_battery_put(frame + 16, 0); /* ACK has no authoritative readback. */
	ace6_battery_put(frame + 20, result);
}

static void
test_set_requests(void)
{
	const struct { enum ace6_pmic_control control; uint32_t opcode, property, value; } requests[] = {
		{ ACE6_PMIC_SET_ICL_UA, 0x33, 5, 0 },
		{ ACE6_PMIC_SET_ICL_UA, 0x33, 5, UINT32_MAX },
		{ ACE6_PMIC_SET_ICL_UA, 0x33, 5, 500000 },
		{ ACE6_PMIC_SET_CHARGE_ENABLED, 0x31, 0x18, 0 },
		{ ACE6_PMIC_SET_CHARGE_ENABLED, 0x31, 0x18, 1 },
		{ ACE6_PMIC_SET_FCC_UA, 0x31, 10, 600000 },
		{ ACE6_PMIC_SET_FV_MV, 0x31, 8, 4490 },
		{ ACE6_PMIC_SET_TYPEC_MODE, 0x33, 0x16, 0 },
		{ ACE6_PMIC_SET_TYPEC_MODE, 0x33, 0x16, 1 },
		{ ACE6_PMIC_SET_TYPEC_MODE, 0x33, 0x16, 2 },
		{ ACE6_PMIC_SET_TYPEC_MODE, 0x33, 0x16, 3 },
		{ ACE6_PMIC_SET_TYPEC_MODE, 0x33, 0x16, 4 },
	};
	memset(&pmic, 0, sizeof(pmic));
	assert(ace6_adsp_pmic_start(true));
	assert(ace6_adsp_pmic_set(ACE6_PMIC_CONTROL_COUNT, 0) == EINVAL);
	assert(ace6_adsp_pmic_set(ACE6_PMIC_SET_CHARGE_ENABLED, 2) == EINVAL);
	assert(ace6_adsp_pmic_set(ACE6_PMIC_SET_TYPEC_MODE, 5) == EINVAL);
	assert(ace6_adsp_pmic_set(ACE6_PMIC_SET_CHARGE_ENABLED, 0) == EAGAIN);
	pmic.opened = pmic.subscribed = true;
	pmic.remote = 17;
	pmic.intents.head = &peer;

	uint8_t *frame = incoming + 16;
	for (unsigned i = 0; i < sizeof(requests) / sizeof(requests[0]); i++) {
		available = true;
		assert(!ace6_adsp_pmic_set(requests[i].control, requests[i].value));
		assert(ace6_battery_word(outgoing + 8) == ACE6_BATT_BYTES);
		assert(ace6_battery_word(outgoing + 16) == 32778 && ace6_battery_word(outgoing + 20) == 1);
		assert(ace6_battery_word(outgoing + 24) == requests[i].opcode);
		assert(ace6_battery_word(outgoing + 28) == 0);
		assert(ace6_battery_word(outgoing + 32) == requests[i].property);
		assert(ace6_battery_word(outgoing + 36) == requests[i].value);
		assert(ace6_adsp_pmic_send(ACE6_BATT_STATUS) == EAGAIN);
		assert(ace6_adsp_pmic_set(ACE6_PMIC_SET_ICL_UA, 0) == EAGAIN);

		struct ace6_pmic_sample value = { .value = -1 };
		assert(ace6_adsp_pmic_result(&value) == EINVAL && value.value == -1);
		make_set_reply(frame, requests[i].opcode - 1, requests[i].property, 0);
		assert(pmic_receive(GLINK_TX_DATA, 1, 0, ACE6_BATT_BYTES, 0));
		make_set_reply(frame, requests[i].opcode, requests[i].property + 1, 0);
		assert(pmic_receive(GLINK_TX_DATA, 1, 0, ACE6_BATT_BYTES, 0));
		make_set_reply(frame, requests[i].opcode, requests[i].property, 0);
		assert(pmic_receive(GLINK_TX_DATA, 1, 0, ACE6_BATT_BYTES - 1, 0));
		assert(ace6_adsp_pmic_result(NULL) == EAGAIN);

		assert(pmic_receive(GLINK_TX_DATA, 1, 0, 16, 8));
		memmove(frame, frame + 16, 8);
		assert(pmic_receive(GLINK_TX_DATA_CONT, 1, 0, 8, 0));
		assert(!ace6_adsp_pmic_result(NULL));
	}

	available = true;
	assert(!ace6_adsp_pmic_set(ACE6_PMIC_SET_FCC_UA, 0));
	make_set_reply(frame, 0x31, 10, 9);
	assert(pmic_receive(GLINK_TX_DATA, 1, 0, ACE6_BATT_BYTES, 0));
	assert(ace6_adsp_pmic_result(NULL) == EPROTO);

	available = true;
	assert(!ace6_adsp_pmic_set(ACE6_PMIC_SET_CHARGE_ENABLED, 0));
	clock_us += PMIC_SET_TIMEOUT_US;
	make_set_reply(frame, 0x31, 0x18, 0);
	assert(pmic_receive(GLINK_TX_DATA, 1, 0, ACE6_BATT_BYTES, 0));
	assert(ace6_adsp_pmic_result(NULL) == ETIMEDOUT);
	assert(pmic.closing && pmic.close_sent && !pmic.pending);
	assert(ace6_adsp_pmic_set(ACE6_PMIC_SET_CHARGE_ENABLED, 0) == EAGAIN);
	assert(ace6_adsp_pmic_result(NULL) == ENOTCONN);
	pmic.close_ack = true;
	pmic.remote = 0;
	pmic_finish_close();
	assert(!pmic.set_deadline && !pmic.pending && pmic.wanted);
	ace6_adsp_pmic_stop();
	assert(ace6_adsp_pmic_set(ACE6_PMIC_SET_CHARGE_ENABLED, 0) == ENXIO);
}

static void
make_ufcs_pdo(uint8_t *frame, unsigned index, unsigned min_mv, unsigned max_mv,
    unsigned min_ma, unsigned max_ma)
{
	/* 20 mV / 50 mA steps from the stock adapter's published capabilities. */
	uint64_t word = (uint64_t)index << 60 | UINT64_C(9) << 56 |
	    (uint64_t)(max_mv / 10) << 40 | (uint64_t)(min_mv / 10) << 24 |
	    (uint64_t)(max_ma / 10) << 8 | min_ma / 10;
	ace6_battery_put(frame, (uint32_t)word);
	ace6_battery_put(frame + 4, (uint32_t)(word >> 32));
}

static void
receive_ufcs_buffer(const uint8_t frame[ACE6_UFCS_BUFFER_REPLY_BYTES])
{
	for (unsigned offset = 0; offset < ACE6_UFCS_BUFFER_REPLY_BYTES;) {
		unsigned chunk = ACE6_UFCS_BUFFER_REPLY_BYTES - offset;
		if (chunk > 32) chunk = 32;
		memcpy(incoming + 16, frame + offset, chunk);
		unsigned command = offset ? GLINK_TX_DATA_CONT : GLINK_TX_DATA;
		offset += chunk;
		assert(pmic_receive(command, 1, 0, chunk, ACE6_UFCS_BUFFER_REPLY_BYTES - offset));
	}
}

static int
ufcs_test_get(unsigned query, int32_t value)
{
	available = true;
	assert(!ace6_adsp_pmic_send(query));
	make_reply(query, value, 0, incoming + 16);
	assert(pmic_receive(GLINK_TX_DATA, 1, 0, ACE6_BATT_BYTES, 0));
	struct ace6_pmic_sample sample;
	return ace6_adsp_pmic_result(&sample);
}

static void
test_ufcs_wire(void)
{
	uint8_t frame[ACE6_UFCS_BUFFER_REPLY_BYTES] = { 0 };
	ace6_battery_put(frame, ACE6_BATT_OWNER);
	ace6_battery_put(frame + 4, ACE6_BATT_REQ_RESP);
	ace6_battery_put(frame + 8, 0x10005);
	ace6_battery_put(frame + 144, 128);
	make_ufcs_pdo(frame + 16, 1, 3300, 5000, 500, 6000);
	make_ufcs_pdo(frame + 24, 2, 5000, 11000, 500, 10950);
	struct ace6_pmic_sample sample = { 0 };
	assert(ace6_ufcs_decode_buffer(ACE6_UFCS_PDOS, frame, sizeof(frame), &sample) == ACE6_BATT_VALUE);
	assert(sample.value == 2 && sample.pdo[0].index == 1 && sample.pdo[1].index == 2);
	assert(sample.pdo[0].min_mv == 3300 && sample.pdo[0].max_mv == 5000 && sample.pdo[0].max_ma == 6000);
	assert(sample.pdo[1].min_mv == 5000 && sample.pdo[1].max_mv == 11000 && sample.pdo[1].max_ma == 10950);
	assert(sample.pdo[1].min_ma == 500 && sample.pdo[1].step_mv == 20 && sample.pdo[1].step_ma == 50);
	assert(ace6_ufcs_decode_buffer(ACE6_UFCS_PDOS, frame, sizeof(frame) - 1, &sample) == ACE6_BATT_UNMATCHED);
	ace6_battery_put(frame + 148, 1);
	assert(ace6_ufcs_decode_buffer(ACE6_UFCS_PDOS, frame, sizeof(frame), &sample) == ACE6_BATT_UNMATCHED);
	ace6_battery_put(frame + 148, 0);
	ace6_battery_put(frame + 144, 17);
	assert(ace6_ufcs_decode_buffer(ACE6_UFCS_PDOS, frame, sizeof(frame), &sample) == ACE6_BATT_REJECTED);
	ace6_battery_put(frame + 144, 136);
	assert(ace6_ufcs_decode_buffer(ACE6_UFCS_PDOS, frame, sizeof(frame), &sample) == ACE6_BATT_REJECTED);
	ace6_battery_put(frame + 144, 128);
	make_ufcs_pdo(frame + 24, 1, 5000, 11000, 500, 10950);
	assert(ace6_ufcs_decode_buffer(ACE6_UFCS_PDOS, frame, sizeof(frame), &sample) == ACE6_BATT_REJECTED);
	assert(sample.value == 2 && sample.pdo[1].index == 2);
	make_ufcs_pdo(frame + 24, 2, 5000, 11000, 500, 10950);

	memset(&pmic, 0, sizeof(pmic));
	assert(ace6_adsp_pmic_start(true));
	pmic.open_sent = pmic.opened = pmic.subscribed = true;
	pmic.remote = 17;
	pmic.intents.head = &peer;
	available = true;
	assert(!ace6_adsp_pmic_send(ACE6_UFCS_PDOS));
	assert(ace6_battery_word(outgoing + 8) == 20);
	assert(ace6_battery_word(outgoing + 24) == 0x10005);
	assert(ace6_battery_word(outgoing + 28) == 128 && ace6_battery_word(outgoing + 32) == 0);
	assert(ace6_adsp_pmic_set(ACE6_PMIC_UFCS_START, 1) == EAGAIN);

	uint8_t *message = incoming + 16;
	ace6_battery_put(message, ACE6_BATT_OWNER);
	ace6_battery_put(message + 4, ACE6_PMIC_NOTIFY);
	ace6_battery_put(message + 8, ACE6_PMIC_NOTIFY_IND);
	ace6_battery_put(message + 12, 0x74);
	assert(pmic_receive(GLINK_TX_DATA, 2, 0, 16, 0));
	assert(ace6_adsp_pmic_take_ufcs_notices(NULL) == ACE6_UFCS_PDO_READY);
	assert(ace6_adsp_pmic_take_ufcs_notices(NULL) == 0);
	assert(ace6_adsp_pmic_result(&sample) == EAGAIN);
	receive_ufcs_buffer(frame);
	assert(!ace6_adsp_pmic_result(&sample) && sample.value == 2 && sample.pdo[1].max_ma == 10950);

	available = true;
	assert(!ace6_adsp_pmic_send(ACE6_UFCS_EMARK));
	assert(ace6_battery_word(outgoing + 24) == 0x10005 && ace6_battery_word(outgoing + 32) == 2);
	ace6_battery_put(message, ACE6_BATT_OWNER);
	ace6_battery_put(message + 4, ACE6_PMIC_NOTIFY);
	ace6_battery_put(message + 8, ACE6_PMIC_NOTIFY_IND);
	for (unsigned code = 0x75; code <= 0x77; code++) {
		ace6_battery_put(message + 12, code);
		assert(pmic_receive(GLINK_TX_DATA, 2, 0, 16, 0));
	}
	assert(ace6_adsp_pmic_take_ufcs_notices(NULL) ==
	    (ACE6_UFCS_VERIFY_READY | ACE6_UFCS_EMARK_READY | ACE6_UFCS_VENDOR_POWER_READY));
	ace6_battery_put(message + 12, 0x70);
	assert(pmic_receive(GLINK_TX_DATA, 2, 0, 16, 0));
	struct ace6_ufcs_session_id power_session;
	assert(!ace6_adsp_pmic_take_ufcs_notices(&power_session));
	assert(ace6_adsp_pmic_ufcs_power_ready(&power_session));
	assert(ace6_adsp_pmic_result(&sample) == EAGAIN);
	memset(frame + 16, 0, sizeof(frame) - 16);
	ace6_battery_put(frame + 16, (1100u << 16) | 1200);
	ace6_battery_put(frame + 20, (2u << 8) | 7);
	ace6_battery_put(frame + 144, 8);
	ace6_battery_put(frame + 148, 1); /* A vendor power reply cannot complete an e-marker request. */
	receive_ufcs_buffer(frame);
	assert(ace6_adsp_pmic_result(&sample) == EAGAIN);
	ace6_battery_put(frame + 148, 2);
	receive_ufcs_buffer(frame);
	assert(!ace6_adsp_pmic_result(&sample) && sample.value == 1 &&
	    sample.ufcs_words[0] == ((UINT64_C(0x207) << 32) | (1100u << 16) | 1200));

	available = true;
	assert(!ace6_adsp_pmic_send(ACE6_UFCS_POWER_INFO));
	assert(ace6_battery_word(outgoing + 32) == 1);
	ace6_battery_put(frame + 16, (1100u << 16) | 1095);
	ace6_battery_put(frame + 20, 8);
	ace6_battery_put(frame + 144, 16);
	ace6_battery_put(frame + 148, 1);
	receive_ufcs_buffer(frame);
	assert(!ace6_adsp_pmic_result(&sample) && sample.value == 1 &&
	    sample.ufcs_words[0] == ((UINT64_C(8) << 32) | (1100u << 16) | 1095));
	ace6_battery_put(frame + 144, 4);
	assert(ace6_ufcs_decode_buffer(ACE6_UFCS_POWER_INFO, frame, sizeof(frame), &sample) == ACE6_BATT_REJECTED);

	/* Cancellation under the transport lock rejects START after an
	 * attachment change that raced with preflight. */
	pmic.ufcs_notices = ACE6_UFCS_SESSION_READY | ACE6_UFCS_ATTACHMENT_CHANGED;
	available = true;
	assert(ace6_adsp_pmic_set(ACE6_PMIC_UFCS_START, 1) == ECANCELED);
	assert(available && !pmic.pending);
	assert(ace6_adsp_pmic_take_ufcs_notices(NULL) ==
	    ((ACE6_UFCS_SESSION_READY & ~ACE6_UFCS_POWER_READY) | ACE6_UFCS_ATTACHMENT_CHANGED));
	pmic.ufcs_notices = ACE6_UFCS_FIRMWARE_RESET;
	assert(ace6_adsp_pmic_set(ACE6_PMIC_UFCS_START, 1) == ECANCELED);
	assert(available && !pmic.pending);
	assert(ace6_adsp_pmic_take_ufcs_notices(NULL) == ACE6_UFCS_FIRMWARE_RESET);

	/* A new START drops old ready events but preserves a new handshake. */
	pmic.ufcs_notices = ACE6_UFCS_SESSION_READY;
	assert(!ace6_adsp_pmic_set(ACE6_PMIC_UFCS_START, 1));
	assert(ace6_adsp_pmic_take_ufcs_notices(NULL) == 0);
	assert(!ace6_adsp_pmic_ufcs_power_ready(&power_session));
	ace6_battery_put(message, ACE6_BATT_OWNER);
	ace6_battery_put(message + 4, ACE6_PMIC_NOTIFY);
	ace6_battery_put(message + 8, ACE6_PMIC_NOTIFY_IND);
	ace6_battery_put(message + 12, 0x71);
	assert(pmic_receive(GLINK_TX_DATA, 2, 0, 16, 0));
	make_set_reply(message, 0x33, 0x36, 0);
	assert(pmic_receive(GLINK_TX_DATA, 1, 0, ACE6_BATT_BYTES, 0));
	assert(!ace6_adsp_pmic_result(NULL));
	assert(ace6_adsp_pmic_take_ufcs_notices(NULL) == ACE6_UFCS_HANDSHAKE);
	struct ace6_ufcs_session_id previous, live;
	assert(!ace6_adsp_pmic_take_ufcs_notices(&previous));
	assert(!ufcs_test_get(ACE6_USB_IN_STATUS, 1));
	ace6_battery_put(message, ACE6_BATT_OWNER);
	ace6_battery_put(message + 4, ACE6_PMIC_NOTIFY);
	ace6_battery_put(message + 8, ACE6_PMIC_NOTIFY_IND);
	ace6_battery_put(message + 12, 0x70);
	assert(pmic_receive(GLINK_TX_DATA, 2, 0, 16, 0));
	ace6_battery_put(message + 12, 0x50);
	assert(pmic_receive(GLINK_TX_DATA, 2, 0, 16, 0));
	assert(!ace6_adsp_pmic_take_ufcs_notices(&live) && ace6_ufcs_same_session(previous, live));
	assert(ace6_adsp_pmic_ufcs_power_ready(&live));
	assert(!ufcs_test_get(ACE6_USB_IN_STATUS, 0));
	assert(ace6_adsp_pmic_take_ufcs_notices(&live) == ACE6_UFCS_ATTACHMENT_CHANGED);
	assert(!ace6_adsp_pmic_ufcs_power_ready(&live) && !ace6_adsp_pmic_ufcs_power_ready(&previous));
	assert(!ace6_ufcs_same_session(previous, live) && ace6_ufcs_same_transport(previous, live));
	previous = live;
	pmic_finish_close(); /* An unsolicited close ACK cannot replace a live channel. */
	assert(!ace6_adsp_pmic_take_ufcs_notices(&live) && ace6_ufcs_same_session(previous, live));
	ace6_adsp_pmic_reconnect();
	assert(!ace6_adsp_pmic_take_ufcs_notices(&live) && !live.transport);
	pmic.close_ack = true;
	pmic.remote = 0;
	pmic_finish_close();
	pmic.open_sent = pmic.opened = true;
	pmic.remote = 17;
	assert(!ace6_adsp_pmic_take_ufcs_notices(&live));
	assert(live.attachment == previous.attachment && live.transport != previous.transport);

	/* A channel can reopen with the same CID. Guard before taking a TX
	 * intent, even when the worker already consumed the old notices. */
	const struct ace6_ufcs_session_id unavailable = { 0 };
	available = true;
	assert(ace6_adsp_pmic_send_in_session(ACE6_BATT_UFCS_RUNNING, &unavailable) == EAGAIN);
	assert(ace6_adsp_pmic_send_in_session(ACE6_BATT_UFCS_RUNNING, &previous) == ECANCELED);
	assert(ace6_adsp_pmic_set_in_session(ACE6_PMIC_UFCS_EXIT, 1, &previous) == ECANCELED);
	assert(available && !pmic.pending);
	previous = live;
	pmic.intents.head = &peer;
	pmic.subscribed = true;
	assert(!ufcs_test_get(ACE6_USB_IN_STATUS, 1));
	ace6_battery_put(message, ACE6_BATT_OWNER);
	ace6_battery_put(message + 4, ACE6_PMIC_NOTIFY);
	ace6_battery_put(message + 8, ACE6_PMIC_NOTIFY_IND);
	ace6_battery_put(message + 12, 0x57);
	pmic.advertised = 2;
	assert(pmic_receive(GLINK_TX_DATA, 2, 0, 16, 0));
	assert(!ace6_adsp_pmic_take_ufcs_notices(&live) && ace6_ufcs_same_session(previous, live));
	assert(!ufcs_test_get(ACE6_USB_IN_STATUS, 0));
	assert(ace6_adsp_pmic_take_ufcs_notices(&live) == ACE6_UFCS_ATTACHMENT_CHANGED);
	assert(ace6_ufcs_same_transport(previous, live));
	available = true;
	assert(ace6_adsp_pmic_set_in_session(ACE6_PMIC_UFCS_EXIT, 1, &previous) == ECANCELED);
	assert(available && !pmic.pending);
	pmic.intents.head = &peer;
	pmic.subscribed = true;
	assert(!ace6_adsp_pmic_send_in_session(ACE6_BATT_UFCS_RUNNING, &live) && pmic.pending);
	make_reply(ACE6_BATT_UFCS_RUNNING, 0, 0, message);
	assert(pmic_receive(GLINK_TX_DATA, 1, 0, ACE6_BATT_BYTES, 0));
	assert(!ace6_adsp_pmic_result(&sample) && sample.value == 0);

	uint8_t wire[ACE6_BATT_BYTES];
	assert(!ace6_pmic_encode_control(ACE6_PMIC_UFCS_START, 0, wire));
	assert(!ace6_pmic_encode_control(ACE6_PMIC_UFCS_EXIT, 0, wire));
	assert(ace6_pmic_encode_control(ACE6_PMIC_UFCS_START, 1, wire) && ace6_battery_word(wire + 16) == 0x36);
	assert(!ace6_pmic_encode_control(ACE6_PMIC_UFCS_SM_PERIOD, 200, wire));
	assert(ace6_pmic_encode_control(ACE6_PMIC_UFCS_SM_PERIOD, ACE6_UFCS_SM_FAST_MS, wire));
	assert(ace6_battery_word(wire + 8) == 0x33 && ace6_battery_word(wire + 16) == 0x42 &&
	    ace6_battery_word(wire + 20) == 100);
	assert(ace6_pmic_encode_control(ACE6_PMIC_UFCS_SM_PERIOD, ACE6_UFCS_SM_DEFAULT_MS, wire));
	assert(ace6_battery_word(wire + 20) == 0);
	assert(ace6_adsp_pmic_set(ACE6_PMIC_UFCS_SM_PERIOD, 0) == EINVAL);
	assert(ace6_pmic_encode_control(ACE6_PMIC_UFCS_EXIT, 1, wire) && ace6_battery_word(wire + 16) == 0x3d);
	make_reply(ACE6_BATT_UFCS_RUNNING, 1, 0, wire);
	assert(ace6_battery_word(wire + 8) == 0x30 && ace6_battery_word(wire + 12) == 0x38);
	assert(ace6_battery_decode(ACE6_BATT_UFCS_RUNNING, wire, sizeof(wire), &sample) == ACE6_BATT_VALUE);
	make_reply(ACE6_BATT_UFCS_RUNNING, 2, 0, wire);
	assert(ace6_battery_decode(ACE6_BATT_UFCS_RUNNING, wire, sizeof(wire), &sample) == ACE6_BATT_REJECTED);
	assert(ace6_battery_encode(ACE6_UFCS_SOURCE_LOW, wire, sizeof(wire)));
	assert(ace6_battery_word(wire + 8) == 0x32 && ace6_battery_word(wire + 16) == 0x3e);
	assert(ace6_battery_encode(ACE6_UFCS_SOURCE_HIGH, wire, sizeof(wire)));
	assert(ace6_battery_word(wire + 8) == 0x32 && ace6_battery_word(wire + 16) == 0x3f);
	assert(ace6_battery_encode(ACE6_UFCS_ADSP_MOS, wire, sizeof(wire)));
	assert(ace6_battery_word(wire + 8) == 0x32 && ace6_battery_word(wire + 16) == 0x27);
	make_reply(ACE6_UFCS_ADSP_MOS, 1, 0, wire);
	assert(ace6_battery_decode(ACE6_UFCS_ADSP_MOS, wire, sizeof(wire), &sample) == ACE6_BATT_VALUE && sample.value == 1);
	make_reply(ACE6_UFCS_ADSP_MOS, 2, 0, wire);
	assert(ace6_battery_decode(ACE6_UFCS_ADSP_MOS, wire, sizeof(wire), &sample) == ACE6_BATT_REJECTED);
	make_reply(ACE6_UFCS_DEVICE_HIGH, 0x89abcdef, 0, wire);
	assert(ace6_battery_word(wire + 8) == 0x32 && ace6_battery_word(wire + 12) == 0x3b);
	assert(ace6_battery_decode(ACE6_UFCS_DEVICE_HIGH, wire, sizeof(wire), &sample) == ACE6_BATT_VALUE);
	assert((uint32_t)sample.value == 0x89abcdef);
	puts("UFCS PMIC codec: PDOs, cable and vendor power, MOS readback, fragmented replies and interleaved events passed");
}

#include "test-battery-ufcs-pdo.inc"

static void
test_ufcs_source_input(void)
{
	ufcs_pdo_test_open();
	struct ace6_ufcs_session_id session = pmic_ufcs_session;
	struct ace6_pmic_sample sample;
	assert(!ace6_adsp_pmic_send_in_session(ACE6_UFCS_SOURCE_LOW, &session));
	make_reply(ACE6_UFCS_SOURCE_LOW, (500 << 16) | 25, 0, incoming + 16);
	assert(pmic_receive(GLINK_TX_DATA, 1, 0, ACE6_BATT_BYTES, 0));
	assert(!ace6_adsp_pmic_result_in_session(&sample, &session));
	assert(sample.value == ((500 << 16) | 25));

	/* A plugin IRQ invalidates input even when the attachment ID stays. */
	available = true;
	ufcs_pdo_notice(0x57);
	assert(ace6_adsp_pmic_send_in_session(ACE6_UFCS_SOURCE_HIGH, &session) == EAGAIN);
	assert(!pmic.pending && available);
	assert(!ufcs_test_get(ACE6_USB_IN_STATUS, 1));
	available = true;
	assert(ace6_ufcs_same_session(pmic_ufcs_session, session));
	ufcs_pdo_notice(0x73);
	assert(ace6_adsp_pmic_send_in_session(ACE6_UFCS_SOURCE_LOW, &session) == ECANCELED);
	assert(!pmic.pending && available);
	assert(ace6_adsp_pmic_take_ufcs_notices(NULL) == ACE6_UFCS_STOP_PUMP);
}

static void
test_ufcs_sm_period(void)
{
	ufcs_pdo_test_open();
	struct ace6_ufcs_session_id session = pmic_ufcs_session;
	struct ace6_ufcs_session_id verified = pmic.verified_session;
	pmic.verified_session = (struct ace6_ufcs_session_id){ 0 };
	assert(ace6_adsp_pmic_set_in_session(ACE6_PMIC_UFCS_SM_PERIOD, 100, &session) == ECANCELED);
	pmic.verified_session = verified;
	ufcs_pdo_notice(0x57);
	assert(ace6_adsp_pmic_set_in_session(ACE6_PMIC_UFCS_SM_PERIOD, 100, &session) == EAGAIN);
	assert(!pmic.pending && available && !ufcs_test_get(ACE6_USB_IN_STATUS, 1));
	available = true;
	assert(!ace6_adsp_pmic_set_in_session(ACE6_PMIC_UFCS_SM_PERIOD, 100, &session));
	ufcs_pdo_check_write(0x42, 100);
	make_set_reply(incoming + 16, 0x33, 0x38, 0);
	assert(pmic_receive(GLINK_TX_DATA, 1, 0, ACE6_BATT_BYTES, 0));
	assert(ace6_adsp_pmic_result_in_session(NULL, &session) == EAGAIN);
	make_set_reply(incoming + 16, 0x33, 0x42, 0);
	assert(pmic_receive(GLINK_TX_DATA, 2, 0, ACE6_BATT_BYTES, 0));
	assert(!ace6_adsp_pmic_result_in_session(NULL, &session));
	available = true;
	ufcs_pdo_notice(0x73);
	assert(ace6_adsp_pmic_set_in_session(ACE6_PMIC_UFCS_SM_PERIOD, 100, &session) == ECANCELED);
	assert(!ace6_adsp_pmic_set_in_session(ACE6_PMIC_UFCS_SM_PERIOD, 0, &session));
	ufcs_pdo_check_write(0x42, 0);
	make_set_reply(incoming + 16, 0x33, 0x42, 0);
	assert(pmic_receive(GLINK_TX_DATA, 1, 0, ACE6_BATT_BYTES, 0));
	assert(!ace6_adsp_pmic_result_in_session(NULL, &session));
	puts("UFCS ADSP period: same-session authorization, port refresh, exact ACK and stop restore passed");
}

static void
test_ufcs_auth_slot(void)
{
	memset(&pmic, 0, sizeof(pmic));
	assert(ace6_adsp_pmic_start(true));
	pmic.open_sent = pmic.opened = pmic.subscribed = true;
	pmic.remote = 17;
	pmic.intents.head = &peer;
	assert(!ufcs_test_get(ACE6_USB_IN_STATUS, 1));
	assert(!ufcs_test_get(ACE6_USB_POWER_ROLE, ACE6_USB_NOT_REVERSE));
	const struct ace6_ufcs_provider_reply material = { .bytes = { [15] = 0x7b } };
	struct ace6_ufcs_session_id session = pmic_ufcs_session;
	enum ace6_ufcs_verdict verdict;
	struct ace6_pmic_sample sample;
	uint8_t frame[ACE6_UFCS_BUFFER_REPLY_BYTES] = { 0 };
	ace6_battery_put(frame, ACE6_BATT_OWNER);
	ace6_battery_put(frame + 4, ACE6_BATT_REQ_RESP);
	ace6_battery_put(frame + 8, ACE6_UFCS_BUFFER);
	ace6_battery_put(frame + 16, 1);
	const struct { uint32_t bytes; bool stale; int error; } provisioning[] = {
		{ 0, false, EPROTO }, { 1, false, 0 }, { 4, false, 0 }, { 7, true, ECANCELED },
		{ 8, false, 0 }, { ACE6_UFCS_BUFFER_BYTES, false, 0 }, { ACE6_UFCS_BUFFER_BYTES + 1, false, EPROTO },
	};
	for (unsigned check = 0; check < sizeof(provisioning) / sizeof(provisioning[0]); check++) {
		available = true;
		assert(!ace6_adsp_pmic_ufcs_auth_send(&material, true, &session));
		assert(ace6_adsp_pmic_result(&sample) == EINVAL);
		ace6_battery_put(frame + 144, provisioning[check].bytes);
		ace6_battery_put(frame + 148, 2);
		receive_ufcs_buffer(frame);
		assert(ace6_adsp_pmic_ufcs_auth_result(NULL, &session) == EAGAIN);
		ace6_battery_put(frame + 148, 3);
		if (provisioning[check].stale) pmic_ufcs_session.attachment++;
		receive_ufcs_buffer(frame);
		assert(ace6_adsp_pmic_ufcs_auth_result(&verdict, &session) == EINVAL && verdict == ACE6_UFCS_NO_VERDICT);
		assert(ace6_adsp_pmic_ufcs_auth_result(NULL, &session) == provisioning[check].error);
		assert(!pmic.pending);
		session = pmic_ufcs_session;
	}
	const struct {
		uint32_t bytes;
		uint8_t result;
		bool stale;
		int error;
		enum ace6_ufcs_verdict verdict;
	} verification[] = {
		{ 1, 1, false, 0, ACE6_UFCS_VERIFIED },
		{ 0, 1, false, EPROTO, ACE6_UFCS_NO_VERDICT },
		{ 1, 1, true, ECANCELED, ACE6_UFCS_NO_VERDICT },
		{ 1, 0, false, 0, ACE6_UFCS_DENIED },
		{ 8, 0, false, 0, ACE6_UFCS_VERIFIED },
	};
	for (unsigned check = 0; check < sizeof(verification) / sizeof(verification[0]); check++) {
		available = true;
		assert(!ace6_adsp_pmic_ufcs_auth_send(&material, false, &session));
		assert(ace6_battery_word(outgoing + 8) == 44 && ace6_battery_word(outgoing + 32) == 3);
		assert(ace6_battery_word(outgoing + 36) == 1 && ace6_battery_word(outgoing + 40) == 16);
		assert(outgoing[59] == 0x7b);
		assert(ace6_adsp_pmic_result(&sample) == EINVAL);
		assert(ace6_adsp_pmic_send(ACE6_UFCS_PDOS) == EAGAIN);
		ace6_battery_put(frame + 148, 2);
		receive_ufcs_buffer(frame);
		assert(ace6_adsp_pmic_ufcs_auth_result(&verdict, &session) == EAGAIN && verdict == ACE6_UFCS_NO_VERDICT);
		ace6_battery_put(frame + 148, 3);
		ace6_battery_put(frame + 144, verification[check].bytes);
		ace6_battery_put(frame + 16, verification[check].result);
		ace6_battery_put(frame + 20, 1); /* Padding for the one-byte case. */
		if (verification[check].stale) pmic_ufcs_session.attachment++;
		receive_ufcs_buffer(frame);
		assert(ace6_adsp_pmic_ufcs_auth_result(NULL, &session) == EINVAL);
		assert(ace6_adsp_pmic_ufcs_auth_result(&verdict, &session) == verification[check].error &&
		    verdict == verification[check].verdict);
		assert(!pmic.pending);
		struct ace6_ufcs_pdo_transaction pdo = { 0 };
		assert(ace6_adsp_pmic_ufcs_begin_pdo(&pdo, session, &ufcs_pdo_test_caps, ufcs_pdo_test_initial) ==
		    (verification[check].verdict == ACE6_UFCS_VERIFIED));
		if (pdo.phase == UFCS_PDO_WAIT_READY) {
			available = true;
			ufcs_pdo_notice(0x70);
			assert(ace6_adsp_pmic_ufcs_poll_pdo(&pdo, session, 800, UINT64_MAX, NULL) == EAGAIN);
			ufcs_pdo_check_write(0x37, 5000);
			ufcs_pdo_reply(0x37, 0);
			assert(ace6_adsp_pmic_ufcs_poll_pdo(&pdo, session, 800, UINT64_MAX, NULL) == EAGAIN);
			ufcs_pdo_check_write(0x38, 800);
			ufcs_pdo_reply(0x38, 0);
			assert(!ace6_adsp_pmic_ufcs_poll_pdo(&pdo, session, 800, UINT64_MAX, NULL));
		}
		session = pmic_ufcs_session;
	}
	puts("UFCS GLINK authentication: separate provisioning and verdict, fragmented replies, malformed and stale replies passed");
}

int
main(void)
{
	test_codec();
	test_charger_codec();
	test_channel();
	test_usb_notification();
	test_set_requests();
	test_ufcs_wire();
	test_ufcs_pdo_transaction();
	test_ufcs_pdo_loaded();
	test_ufcs_pdo_sample_deadline();
	test_ufcs_pdo_input_epoch();
	test_ufcs_loaded_plan();
	test_ufcs_full_cancels_current();
	test_ufcs_pdo_partial_pair();
	test_ufcs_pdo_failures();
	test_ufcs_session_results();
	test_ufcs_input_confirmation();
	test_ufcs_source_input();
	test_ufcs_sm_period();
	test_ufcs_auth_slot();
	puts("PLQ110 PMIC GET/SET, USB notifications, GLINK intents, fragmented replies, and channel close passed");
	return 0;
}
