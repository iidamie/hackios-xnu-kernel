/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../../xnu26/files/bsd/dev/ace6/power/Ace6BoardThermals.h"
#include "../../xnu26/files/bsd/dev/ace6/power/Ace6UfcsBtbAdc.h"
#include "../../xnu26/files/bsd/dev/ace6/power/Ace6UsbTempNtc.h"
#include "../../xnu26/files/bsd/dev/ace6/power/Ace6UsbTempPolicy.h"

struct fake_sdam {
	uint8_t reg[256];
	unsigned starts, acknowledgments, disables, hs_reads;
	uint64_t conversion_at, disable_at, ack_at;
	unsigned conversion_us, disable_us, ack_us;
	bool fault, ignore_ack, slot_eoc_only, drop_config_tail, ignore_disable, late_eoc;
	bool drop_conversion;
	int fail_read, fail_write;
	uint16_t invalid_input;
};

/* Same-read SPMI codes and processed values from stock PLQ110 IIO. */
static const struct {
	uint16_t input, raw;
	int32_t processed;
} stock_board[] = {
	{ 0x144, 0x1aef, 32662 }, { 0x145, 0x1d33, 29451 },
	{ 0x146, 0x1ac5, 32900 }, { 0x147, 0x1b0e, 32490 },
	{ 0x148, 0x1b3e, 32222 }, { 0x14b, 0x1a97, 33164 },
};

static uint64_t elapsed;
static uint64_t interrupt_at;
static unsigned interrupts, completion_waits;
static unsigned short_wait_overhead_us;
static bool interrupt_during_poll;

static uint64_t
clock_us(void)
{
	return elapsed;
}

static void
wait_us(unsigned us)
{
	elapsed += us + (us == 100 ? short_wait_overhead_us : 0);
}

static unsigned
irq_sequence(void)
{
	return interrupts;
}

static void
wait_completion(unsigned us, unsigned observed)
{
	completion_waits++;
	if (interrupts != observed) return;
	if (interrupt_at > elapsed && interrupt_at - elapsed <= us) {
		elapsed = interrupt_at;
		interrupts++;
	} else {
		wait_us(us);
	}
}

static void
ack_sdam(struct fake_sdam *sdam)
{
	sdam->ack_at = 0;
	sdam->reg[ACE6_ADC_REQUEST] = 0;
	sdam->reg[ACE6_ADC_HS] = ACE6_ADC_READY;
	sdam->reg[ACE6_ADC_EOC] &= ~sdam->reg[ACE6_ADC_EOC_CLR];
	sdam->reg[ACE6_ADC_ERRORS] &= ~sdam->reg[ACE6_ADC_ERR_CLR];
	sdam->reg[ACE6_ADC_EOC_CLR] = 0;
	sdam->reg[ACE6_ADC_ERR_CLR] = 0;
}

static bool
read_sdam(void *ctx, uint8_t reg, uint8_t *bytes, unsigned count)
{
	struct fake_sdam *sdam = ctx;
	if (reg == sdam->fail_read) return false;
	if (reg == ACE6_ADC_HS) sdam->hs_reads++;
	if (sdam->ack_at && elapsed >= sdam->ack_at) ack_sdam(sdam);
	if (sdam->disable_at && elapsed >= sdam->disable_at) {
		sdam->disable_at = 0;
		sdam->conversion_at = 0;
		sdam->reg[ACE6_ADC_HS] = ACE6_ADC_READY;
		sdam->reg[ACE6_ADC_REQUEST] = 0;
		sdam->reg[ACE6_ADC_SLOT] &= ~ACE6_ADC_SAMPLE;
		if (sdam->late_eoc) sdam->reg[ACE6_ADC_EOC] |= 1;
	}
	if (sdam->conversion_at && elapsed >= sdam->conversion_at) {
		sdam->conversion_at = 0;
		sdam->reg[ACE6_ADC_STATUS] = sdam->fault ? ACE6_ADC_FAULT :
		    sdam->slot_eoc_only ? 0 : ACE6_ADC_DONE;
		sdam->reg[ACE6_ADC_EOC] |= sdam->fault ? 0 : 1;
		sdam->reg[ACE6_ADC_ERRORS] |= sdam->fault ? 1 : 0;
		const uint16_t input = (uint16_t)sdam->reg[ACE6_ADC_SID] << 8 | sdam->reg[ACE6_ADC_SID + 5];
		uint16_t code = 0x3500 | (input & 0xff);
		for (unsigned i = 0; i < sizeof(stock_board) / sizeof(stock_board[0]); i++) {
			if (stock_board[i].input == input) code = stock_board[i].raw;
		}
		if (sdam->invalid_input == input) code = 0xffff;
		sdam->reg[ACE6_ADC_DATA] = code & 0xff;
		sdam->reg[ACE6_ADC_DATA + 1] = code >> 8;
	}
	memcpy(bytes, sdam->reg + reg, count);
	if (interrupt_during_poll && reg == ACE6_ADC_ERRORS && sdam->conversion_at) {
		/* The previous reads missed EOC and the waiter has yet to arm. */
		elapsed = sdam->conversion_at;
		interrupts++;
		interrupt_during_poll = false;
	}
	return true;
}

static bool
write_sdam(void *ctx, uint8_t reg, const uint8_t *bytes, unsigned count)
{
	struct fake_sdam *sdam = ctx;
	if (reg == sdam->fail_write) return false;
	unsigned applied = reg == ACE6_ADC_SID && sdam->drop_config_tail ? 4 : count;
	memcpy(sdam->reg + reg, bytes, applied);
	if (reg != ACE6_ADC_REQUEST) return true;

	assert(bytes[0] == ACE6_ADC_START);
	sdam->reg[ACE6_ADC_REQUEST] = 0;
	if (sdam->reg[ACE6_ADC_SLOT] == ACE6_ADC_SAMPLE) {
		if (sdam->reg[ACE6_ADC_TIMER] == 0) {
			sdam->disables++;
			sdam->reg[ACE6_ADC_REQUEST] = ACE6_ADC_START;
			sdam->reg[ACE6_ADC_HS] = 0x80;
			if (!sdam->ignore_disable) sdam->disable_at = elapsed + sdam->disable_us;
			return true;
		}
		assert(sdam->reg[ACE6_ADC_SID + 2] == 1);
		const uint8_t sid = sdam->reg[ACE6_ADC_SID];
		const uint16_t input = (uint16_t)sid << 8 | sdam->reg[ACE6_ADC_SID + 5];
		assert(sid == 1 || sid == 7);
		const uint8_t expected = sid == 1 ? 0xdb :
		    (input == ACE6_ADC_LEFT || input == ACE6_ADC_RIGHT) ? 0xe7 : 0xd7;
		assert(sdam->reg[ACE6_ADC_SID + 3] == expected);
		assert(sdam->reg[ACE6_ADC_SID + 4] == 0xf8);
		assert(sdam->reg[ACE6_ADC_SID + 6] == 0xf2);
		assert(!(sdam->reg[ACE6_ADC_EOC] & 1));
		assert(!sdam->conversion_at);
		sdam->starts++;
		if (!sdam->drop_conversion) sdam->conversion_at = elapsed + sdam->conversion_us;
	} else {
		assert(sdam->reg[ACE6_ADC_SLOT] == 0);
		sdam->acknowledgments++;
		assert(sdam->reg[ACE6_ADC_EOC_CLR] <= 1 && sdam->reg[ACE6_ADC_ERR_CLR] <= 1);
		if (sdam->ignore_ack) {
			sdam->reg[ACE6_ADC_EOC_CLR] = 0;
			sdam->reg[ACE6_ADC_ERR_CLR] = 0;
		} else if (sdam->ack_us) {
			/* PLQ110 can leave HS ready while CONV_REQ is still set. */
			sdam->reg[ACE6_ADC_REQUEST] = ACE6_ADC_START;
			sdam->ack_at = elapsed + sdam->ack_us;
		} else {
			ack_sdam(sdam);
		}
	}
	return true;
}

static struct ace6_adc_io
adc_io(struct fake_sdam *sdam)
{
	*sdam = (struct fake_sdam){ .conversion_us = 500, .disable_us = 300,
	    .fail_read = -1, .fail_write = -1 };
	sdam->reg[ACE6_ADC_HS] = ACE6_ADC_READY;
	sdam->reg[ACE6_ADC_SID + 3] = 0xff;
	sdam->reg[ACE6_ADC_SID + 4] = 0x7f;
	sdam->reg[ACE6_ADC_SID + 6] = 0xff;
	elapsed = 0;
	interrupt_at = 0;
	interrupts = completion_waits = 0;
	short_wait_overhead_us = 0;
	interrupt_during_poll = false;
	return (struct ace6_adc_io){ .ctx = sdam, .read = read_sdam, .write = write_sdam,
	    .now_us = clock_us, .wait_us = wait_us };
}

static void
test_adc(void)
{
	struct fake_sdam sdam;
	struct ace6_adc_io io = adc_io(&sdam);
	uint16_t code;

	sdam.reg[ACE6_ADC_EOC] = 5; /* Old immediate result plus another slot. */
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_OK && code == 0x354a);
	assert(sdam.starts == 1 && sdam.acknowledgments == 2 && sdam.reg[ACE6_ADC_EOC] == 4);
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_OK && code == 0x355e);
	assert(ace6_adc_read_code(&io, 0x74c, &code) == ACE6_ADC_INVALID && sdam.starts == 2);
	assert(ace6_adc_read_code(&io, ACE6_ADC_BATT_BTB, &code) == ACE6_ADC_OK && code == 0x3544);
	assert(ace6_adc_read_code(&io, ACE6_ADC_USB_BTB, &code) == ACE6_ADC_OK && code == 0x3547);
	assert(ace6_adc_read_code(&io, ACE6_ADC_MOS_BTB, &code) == ACE6_ADC_OK && code == 0x354b);
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_OK && code == 0x355e);
	assert(sdam.reg[ACE6_ADC_EOC] == 4);

	io = adc_io(&sdam);
	sdam.conversion_us = 55000;
	io.deadline_us = 50000;
	assert(ace6_adc_read_code(&io, ACE6_ADC_MOS_BTB, &code) == ACE6_ADC_TIMEOUT);
	assert(elapsed == 50000 && io.slot_state == ACE6_ADC_SLOT_UNRESOLVED);
	io.deadline_us = 0;
	sdam.conversion_us = 500;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_OK && code == 0x354a);
	assert(io.slot_state == ACE6_ADC_SLOT_IDLE && sdam.disables == 1);

	io = adc_io(&sdam);
	sdam.slot_eoc_only = true;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_OK && code == 0x354a);
	assert(io.slot_state == ACE6_ADC_SLOT_IDLE && sdam.starts == 1 && sdam.acknowledgments == 1);

	io = adc_io(&sdam);
	io.irq_sequence = irq_sequence;
	io.wait_completion = wait_completion;
	interrupt_at = 100; /* Unrelated slot: no EOC for the pending request. */
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_OK && code == 0x354a);
	assert(elapsed == 52000 && completion_waits == 2);
	io = adc_io(&sdam);
	io.irq_sequence = irq_sequence;
	io.wait_completion = wait_completion;
	interrupt_at = 500;
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_OK && code == 0x355e);
	assert(elapsed == 500);
	io = adc_io(&sdam);
	io.irq_sequence = irq_sequence;
	io.wait_completion = wait_completion;
	interrupt_during_poll = true;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_OK && code == 0x354a);
	assert(elapsed == 500 && interrupts == 1 && completion_waits == 1);

	io = adc_io(&sdam);
	sdam.drop_config_tail = true;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_CONFIG_MISMATCH);
	assert(io.slot_state == ACE6_ADC_SLOT_IDLE && !sdam.starts);
	sdam.drop_config_tail = false;
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_OK && code == 0x355e);

	io = adc_io(&sdam);
	sdam.reg[ACE6_ADC_HS] = 0x80;
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_TIMEOUT);
	assert(!sdam.starts);

	io = adc_io(&sdam);
	sdam.conversion_us = 521000;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_TIMEOUT);
	assert(io.slot_state == ACE6_ADC_SLOT_UNRESOLVED);
	wait_us(1000);
	sdam.conversion_us = 500;
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_OK);
	assert(code == 0x355e && io.slot_state == ACE6_ADC_SLOT_IDLE && sdam.starts == 2 && sdam.acknowledgments == 2);

	io = adc_io(&sdam);
	sdam.fault = true;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_CONVERSION_FAULT);
	assert(io.slot_state == ACE6_ADC_SLOT_IDLE && !sdam.reg[ACE6_ADC_ERRORS] && sdam.acknowledgments == 1);
	io = adc_io(&sdam);
	sdam.fail_read = ACE6_ADC_DATA;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_IO);
	assert(io.slot_state == ACE6_ADC_SLOT_IDLE && sdam.acknowledgments == 1);
	io = adc_io(&sdam);
	sdam.fail_write = ACE6_ADC_REQUEST;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_IO);
	assert(io.slot_state == ACE6_ADC_SLOT_UNRESOLVED);
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_IO && !sdam.starts);
	io = adc_io(&sdam);
	sdam.ignore_ack = true;
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_CONVERSION_FAULT);
	assert(io.slot_state == ACE6_ADC_SLOT_CLEARING);

	for (unsigned i = 0; i < sizeof(ace6_ntc_855_mv) / sizeof(ace6_ntc_855_mv[0]); i++) {
		assert(ace6_ntc_celsius(ace6_ntc_855_mv[i]) == (int)i - 20);
		if (i > 0) assert(ace6_ntc_855_mv[i] < ace6_ntc_855_mv[i - 1]);
	}
	struct ace6_ntc temp;
	assert(ace6_ntc_decode(0x354a, &temp) && temp.uv == 885077 && temp.mv == 885 && temp.celsius == 27);
	/* Codes corresponding to the PLQ110 Android IIO comparison pair. */
	assert(ace6_ntc_decode(0x36ce, &temp) && temp.uv == 910250 && temp.mv == 910 && temp.celsius == 26);
	assert(ace6_ntc_decode(0x36a7, &temp) && temp.uv == 907720 && temp.mv == 907 && temp.celsius == 26);
	assert(ace6_ntc_decode(0x70e4, &temp) && temp.mv == 950 && temp.celsius == 24);
	assert(!ace6_ntc_decode(0, &temp) && !ace6_ntc_decode(0x8000, &temp));
	assert(ace6_ntc_celsius(0) == 125);
	/* Same-device IIO output and raw SDAM0 results from the same reads. */
	int32_t mc;
	const uint16_t gen4 = ACE6_ADC5_GEN4_FULL_SCALE;
	assert(ace6_adc5_therm_processed(0x6316, gen4, &mc) && mc == 35850);
	assert(ace6_adc5_therm_processed(0x62e5, gen4, &mc) && mc == 35924);
	assert(ace6_adc5_therm_processed(0x644e, gen4, &mc) && mc == 35398);
	assert(ace6_adc5_therm_processed(0x7fff, gen4, &mc) && mc == 25600);
	assert(!ace6_adc5_therm_processed(0, gen4, &mc) && !ace6_adc5_therm_processed(0xfffe, gen4, &mc) &&
	    !ace6_adc5_therm_processed(UINT16_MAX, gen4, &mc));
	assert(ace6_usbtemp_pair_safe(true, 26, 27));
	assert(!ace6_usbtemp_pair_safe(false, 26, 27) && !ace6_usbtemp_pair_safe(true, 26, 100) &&
	    !ace6_usbtemp_pair_safe(true, 26, 125) && !ace6_usbtemp_pair_safe(true, -21, 27));
	puts("USB connector ADC: isolation, faults, late EOC, acknowledgment and 855 curve passed");
}

static void
test_adc_deadline(void)
{
	struct fake_sdam sdam;
	struct ace6_adc_io io = adc_io(&sdam);
	uint16_t code = 0xbeef;
	const unsigned deadline_us = 520000;
	sdam.slot_eoc_only = true;
	sdam.conversion_us = deadline_us;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_OK && code == 0x354a);
	assert(io.slot_state == ACE6_ADC_SLOT_IDLE && sdam.starts == 1 && sdam.acknowledgments == 1 && elapsed == deadline_us);

	io = adc_io(&sdam);
	io.irq_sequence = irq_sequence;
	io.wait_completion = wait_completion;
	sdam.slot_eoc_only = true;
	sdam.conversion_us = deadline_us;
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_OK && code == 0x355e);
	assert(io.slot_state == ACE6_ADC_SLOT_IDLE && elapsed == deadline_us && completion_waits == 10);

	io = adc_io(&sdam);
	io.irq_sequence = irq_sequence;
	io.wait_completion = wait_completion;
	sdam.drop_conversion = true;
	code = 0xbeef;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_TIMEOUT);
	assert(io.wait_stage == ACE6_ADC_WAIT_EOC && io.slot_state == ACE6_ADC_SLOT_UNRESOLVED && code == 0xbeef);
	assert(completion_waits == 10 && elapsed == deadline_us && sdam.acknowledgments == 0);
	assert(sdam.reg[ACE6_ADC_HS] == ACE6_ADC_READY && sdam.reg[ACE6_ADC_REQUEST] == 0);
	assert(sdam.reg[ACE6_ADC_EOC] == 0 && sdam.reg[ACE6_ADC_ERRORS] == 0);

	io = adc_io(&sdam);
	sdam.ack_us = 20000;
	sdam.slot_eoc_only = true;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_TIMEOUT);
	assert(io.wait_stage == ACE6_ADC_WAIT_ACK && io.slot_state == ACE6_ADC_SLOT_CLEARING && code == 0xbeef);
	assert(sdam.acknowledgments == 1 && sdam.reg[ACE6_ADC_EOC] == 1);
	/* A late clear gives the same post-timeout register snapshot as a
	 * missing conversion. The wait stage is needed to distinguish them. */
	wait_us(20000);
	uint8_t eoc;
	assert(read_sdam(&sdam, ACE6_ADC_EOC, &eoc, 1) && eoc == 0);
	assert(sdam.reg[ACE6_ADC_HS] == ACE6_ADC_READY && sdam.reg[ACE6_ADC_REQUEST] == 0);
	assert(sdam.reg[ACE6_ADC_STATUS] == 0 && sdam.reg[ACE6_ADC_ERRORS] == 0);
	puts("ADC completion: IRQ before wait, ten stock windows, final EOC and conversion versus acknowledgment timeout passed");
}

static void
test_adc_mailbox_polling(void)
{
	struct fake_sdam sdam;
	struct ace6_adc_io io = adc_io(&sdam);
	uint16_t code = 0xbeef;
	/* With 150 us effective spacing, the host can resume past the old
	 * 15 ms deadline before checking a clear that just completed. */
	short_wait_overhead_us = 50;
	sdam.ack_us = 15000;
	sdam.reg[ACE6_ADC_EOC] = 4;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_OK && code == 0x354a);
	assert(sdam.hs_reads == 102 && sdam.reg[ACE6_ADC_EOC] == 4);
	assert(io.slot_state == ACE6_ADC_SLOT_IDLE && sdam.acknowledgments == 1 && sdam.disables == 0);

	io = adc_io(&sdam);
	short_wait_overhead_us = 50;
	sdam.reg[ACE6_ADC_REQUEST] = ACE6_ADC_START;
	code = 0xbeef;
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_TIMEOUT);
	assert(sdam.hs_reads == 150 && !sdam.starts && code == 0xbeef);
	puts("ADC mailbox: delayed wake and stock poll-count limit passed");
}

static void
test_adc_late_ack_recovery(void)
{
	struct fake_sdam sdam;
	struct ace6_adc_io io = adc_io(&sdam);
	uint16_t code = 0xbeef;
	sdam.ack_us = 20000;
	sdam.reg[ACE6_ADC_EOC] = 4;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_TIMEOUT);
	assert(io.wait_stage == ACE6_ADC_WAIT_ACK && io.slot_state == ACE6_ADC_SLOT_CLEARING && code == 0xbeef);
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_TIMEOUT);
	assert(io.wait_stage == ACE6_ADC_WAIT_ACK && io.slot_state == ACE6_ADC_SLOT_CLEARING && code == 0xbeef);
	assert(sdam.starts == 2 && sdam.acknowledgments == 2 && sdam.disables == 0);

	wait_us(20000);
	sdam.ack_us = 0;
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_OK && code == 0x355e);
	assert(sdam.starts == 3 && sdam.acknowledgments == 3 && sdam.disables == 0);
	assert(io.slot_state == ACE6_ADC_SLOT_IDLE && sdam.reg[ACE6_ADC_EOC] == 4);
	puts("ADC mailbox: late status clear recovery without slot disable passed");
}

static void
test_adc_recovery(void)
{
	struct fake_sdam sdam;
	struct ace6_adc_io io = adc_io(&sdam);
	uint16_t code = 0xbeef;
	sdam.conversion_us = 521000;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_TIMEOUT);
	assert(io.slot_state == ACE6_ADC_SLOT_UNRESOLVED && code == 0xbeef);
	sdam.reg[ACE6_ADC_EOC] = 4; /* Preserve another slot through disable and clear. */
	sdam.late_eoc = true;
	sdam.conversion_us = 500;
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_OK);
	assert(code == 0x355e && io.slot_state == ACE6_ADC_SLOT_IDLE && sdam.disables == 1 && sdam.starts == 2);
	assert(sdam.reg[ACE6_ADC_EOC] == 4 && sdam.acknowledgments == 2);
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_OK && code == 0x354a);

	io = adc_io(&sdam);
	io.slot_state = ACE6_ADC_SLOT_UNRESOLVED;
	sdam.ignore_disable = true;
	code = 0xbeef;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_TIMEOUT);
	assert(io.slot_state == ACE6_ADC_SLOT_UNRESOLVED && code == 0xbeef && !sdam.starts && sdam.disables == 1);
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_TIMEOUT);
	assert(io.slot_state == ACE6_ADC_SLOT_UNRESOLVED && !sdam.starts && sdam.disables == 1);
	/* The firmware eventually acknowledges the old disable request. */
	sdam.reg[ACE6_ADC_HS] = ACE6_ADC_READY;
	sdam.reg[ACE6_ADC_REQUEST] = 0;
	sdam.ignore_disable = false;
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_OK && code == 0x355e);

	io = adc_io(&sdam);
	io.slot_state = ACE6_ADC_SLOT_UNRESOLVED;
	sdam.late_eoc = true;
	sdam.ignore_ack = true;
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_CONVERSION_FAULT);
	assert(io.slot_state == ACE6_ADC_SLOT_CLEARING && !sdam.starts);
	sdam.ignore_ack = false;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_OK && code == 0x354a);

	const int writes[] = { ACE6_ADC_TIMER, ACE6_ADC_SLOT, ACE6_ADC_REQUEST };
	for (unsigned i = 0; i < sizeof(writes) / sizeof(writes[0]); i++) {
		io = adc_io(&sdam);
		io.slot_state = ACE6_ADC_SLOT_UNRESOLVED;
		sdam.fail_write = writes[i];
		assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_IO);
		assert(io.slot_state == ACE6_ADC_SLOT_UNRESOLVED && !sdam.starts);
		sdam.fail_write = -1;
		assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_OK && code == 0x354a);
	}
	struct ace6_usbtemp_policy policy = { .trip = ACE6_USBTEMP_ABSOLUTE };
	const int16_t pair[] = { 24, 24 };
	ace6_usbtemp_observe(&policy, 100, pair, false, 2400, true);
	assert(policy.trip == ACE6_USBTEMP_ABSOLUTE);
	puts("ADC recovery: slot-0 disable acknowledgment, late-EOC drain, failed termination, retry and thermal latch passed");
}

struct thermal_run {
	struct ace6_usbtemp_policy policy;
	uint64_t now_ms;
	unsigned delay_ms;
};

static unsigned
observe(struct thermal_run *run, int left, int right, int battery, bool pair_valid, bool battery_valid)
{
	const int16_t pair[2] = { left, right };
	run->now_ms += run->delay_ms;
	run->delay_ms = ace6_usbtemp_observe(&run->policy, run->now_ms, pair, pair_valid, battery, battery_valid);
	return run->delay_ms;
}

static void
test_cooldown(void)
{
	struct thermal_run run = { 0 };
	assert(observe(&run, 53, 20, 4500, true, true) == 50);
	assert(observe(&run, 54, 20, 4500, true, true) == 50);
	assert(observe(&run, 49, 54, 4500, true, true) == 50);
	assert(observe(&run, 54, 54, 4500, true, true) == 50);
	assert(!run.policy.cooldown);
	assert(observe(&run, 54, 49, 4500, true, true) == 50 && run.policy.cooldown);
	for (unsigned i = 0; i < 3; i++) {
		observe(&run, 48, 49, 4200, true, true);
		assert(run.policy.cooldown);
	}
	observe(&run, 49, 48, 4200, true, true);
	observe(&run, 49, 48, 4200, true, true);
	observe(&run, 100, 48, 4200, true, true);
	assert(run.policy.cooldown);
	observe(&run, 48, 48, 4200, true, false);
	assert(run.policy.cooldown);
	observe(&run, 48, 48, 4200, true, true);
	assert(!run.policy.cooldown);
	for (unsigned i = 0; i < 3; i++) observe(&run, 37, 25, 2500, true, true);
	assert(run.policy.cooldown);
	observe(&run, 28, 29, 2500, true, true);
	assert(!run.policy.cooldown);
	puts("USB connector cooldown: per-side votes, neutral samples, gap and recovery hysteresis passed");
}

static void
test_trip(void)
{
	struct thermal_run run = { 0 };
	assert(observe(&run, 57, 25, 5000, true, true) == 5);
	assert(observe(&run, 25, 57, 5000, true, true) == 5);
	assert(observe(&run, 57, 25, 5000, true, true) == 50 && !run.policy.trip);
	assert(observe(&run, 57, 100, 5000, true, true) == 5);
	assert(observe(&run, 57, 100, 5000, true, true) == 5);
	assert(observe(&run, 57, 100, 5000, true, true) == 2000);
	assert(run.policy.trip == ACE6_USBTEMP_ABSOLUTE);
	assert(observe(&run, 54, 100, 5000, true, true) == 2000);
	assert(observe(&run, 54, 54, 5000, false, true) == 2000);
	assert(observe(&run, 55, 54, 5000, true, true) == 2000);
	ace6_usbtemp_clear_history(&run.policy);
	assert(run.policy.trip == ACE6_USBTEMP_ABSOLUTE);
	assert(observe(&run, 54, 54, 5000, true, true) == 2000);
	assert(run.policy.recovery == ACE6_USBTEMP_RECOVERY_COOL && run.policy.trip == ACE6_USBTEMP_ABSOLUTE);
	assert(observe(&run, 54, 54, 5000, true, true) == 2000);
	assert(observe(&run, 55, 54, 5000, true, true) == 2000);
	assert(run.policy.recovery == ACE6_USBTEMP_RECOVERY_CHECKING && run.policy.trip);
	assert(observe(&run, 54, 54, 5000, false, true) == 2000);
	assert(run.policy.recovery == ACE6_USBTEMP_RECOVERY_CHECKING);
	assert(observe(&run, 54, 54, 5000, true, true) == 2000);
	assert(run.policy.recovery == ACE6_USBTEMP_RECOVERY_COOL && run.policy.trip);

	run = (struct thermal_run){ 0 };
	assert(observe(&run, 57, 57, 5100, true, true) == 50);
	assert(observe(&run, 58, 57, 5100, true, true) == 5);
	assert(observe(&run, 57, 58, 5100, true, true) == 5);
	assert(observe(&run, 58, 57, 5100, true, true) == 5);
	assert(observe(&run, 58, 57, 5100, true, true) == 2000);
	assert(run.policy.trip == ACE6_USBTEMP_RELATIVE);
	for (unsigned i = 1; i < ACE6_USBTEMP_RECOVERY_POLLS; i++) {
		assert(observe(&run, 60, 60, 5100, true, true) == 2000);
	}
	assert(observe(&run, 54, 54, 5100, true, true) == 0);
	assert(run.policy.recovery == ACE6_USBTEMP_RECOVERY_EXPIRED && run.policy.trip == ACE6_USBTEMP_RELATIVE);
	puts("USB connector overheat: same-side confirmation, relative retry, latched recovery and timeout passed");
}

static void
test_rise(void)
{
	struct thermal_run run = { 0 };
	assert(observe(&run, 37, 27, 2500, true, true) == 50);
	assert(observe(&run, 40, 27, 2500, true, true) == 5);
	assert(observe(&run, 40, 27, 2500, true, true) == 5);
	assert(observe(&run, 39, 27, 2500, true, true) == 5);
	assert(observe(&run, 40, 27, 2500, true, true) == 2000 && run.policy.trip == ACE6_USBTEMP_RISE);

	for (unsigned warm = 0; warm < 2; warm++) {
		run = (struct thermal_run){ 0 };
		const int base = warm ? 41 : 36;
		const unsigned window = warm ? 30 : 10;
		for (unsigned i = 0; i < window / 2; i++) assert(observe(&run, base, 24, 2400, true, true) == 50);
		assert(observe(&run, base + 3, 24, 2400, true, true) == 5);
		assert(observe(&run, base + 3, 24, 2400, true, true) == 5);
		assert(observe(&run, base + 3, 24, 2400, true, true) == 5);
		assert(observe(&run, base + 3, 24, 2400, true, true) == 2000);
		assert(run.policy.trip == ACE6_USBTEMP_RISE);
	}

	run = (struct thermal_run){ 0 };
	for (unsigned i = 0; i < 11; i++) assert(observe(&run, 36, 24, 2400, true, true) == 50);
	assert(run.policy.history == 11);
	assert(observe(&run, 39, 24, 2400, true, true) == 50);
	assert(!run.policy.trip && run.policy.baseline[0] == 39 && run.policy.history == 1);

	run = (struct thermal_run){ 0 };
	observe(&run, 37, 27, 2500, true, true);
	assert(observe(&run, 40, 27, 2500, true, false) == 50 && !run.policy.history);
	assert(observe(&run, 57, 57, 2500, true, false) == 5);
	assert(observe(&run, 57, 57, 2500, false, true) == 50 && !run.policy.checking);
	assert(observe(&run, 57, 57, 2500, true, true) == 5);
	assert(observe(&run, 57, 57, 2500, true, true) == 5);
	run.now_ms += 100;
	assert(observe(&run, 57, 57, 2500, true, true) == 5 && !run.policy.trip);
	assert(run.policy.remaining == 2);
	ace6_usbtemp_clear_history(&run.policy);
	assert(observe(&run, 50, 50, 2500, true, true) == 50 && !run.policy.trip);
	puts("USB connector rapid rise: cool and warm windows, baseline rollover, gauge loss, stalled sampler and invalidation passed");
}

static void
test_board_thermals(void)
{
	const uint8_t id[] = { 0x10, 0x12 };
	uint8_t gpio[] = { 0, 0, 4, 0, 0, 1, 0 };
	assert(ace6_board_thermals_gpio04_ready(id, gpio));
	gpio[0] = ACE6_PMIC_GPIO_INPUT_OUTPUT;
	assert(!ace6_board_thermals_gpio04_ready(id, gpio));
	gpio[0] = 0;
	gpio[6] = ACE6_PMIC_GPIO_ENABLED;
	assert(!ace6_board_thermals_gpio04_ready(id, gpio));

	struct fake_sdam sdam;
	struct ace6_adc_io io = adc_io(&sdam);
	uint16_t raw;
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &raw) == ACE6_ADC_OK && raw == 0x355e);
	struct ace6_board_thermals sample = ace6_board_thermals_read(&io, 50000);
	assert(sample.valid && sdam.starts == 7 && !io.deadline_us);
	const int32_t values[] = { sample.skin, sample.cam_flash, sample.wlan, sample.pa1, sample.rear_tof, sample.gpio04 };
	for (unsigned i = 0; i < sizeof(values) / sizeof(values[0]); i++)
		assert(values[i] == stock_board[i].processed);
	assert(!ace6_board_thermals_fresh(&sample, sample.sampled_us - 1));
	assert(ace6_board_thermals_fresh(&sample, sample.sampled_us + 9999999));
	assert(!ace6_board_thermals_fresh(&sample, sample.sampled_us + 10000000));
	assert(ace6_adc_read_code(&io, ACE6_ADC_MOS_BTB, &raw) == ACE6_ADC_OK && raw == 0x354b);

	io = adc_io(&sdam);
	sdam.invalid_input = ACE6_ADC_WLAN;
	sample = ace6_board_thermals_read(&io, 50000);
	assert(!sample.valid && !sample.skin && !sample.sampled_us && sdam.starts == 3);
	assert(io.slot_state == ACE6_ADC_SLOT_IDLE && !io.deadline_us);

	io = adc_io(&sdam);
	sdam.conversion_us = 7000;
	sample = ace6_board_thermals_read(&io, 19000);
	assert(!sample.valid && !sample.skin && elapsed == 19000 && sdam.starts == 3);
	assert(io.slot_state == ACE6_ADC_SLOT_UNRESOLVED && !io.deadline_us);
	sdam.conversion_us = 500;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &raw) == ACE6_ADC_OK && raw == 0x354a);
	assert(io.slot_state == ACE6_ADC_SLOT_IDLE && sdam.disables == 1);
	puts("PLQ110 board thermals: Gen3 IIO parity, GPIO4 guard, stale and invalid groups, bounded timeout and Gen4 recovery passed");
}

static void
test_ufcs_btb_adc(void)
{
	struct fake_sdam sdam;
	struct ace6_adc_io io = adc_io(&sdam);
	elapsed = 1000;
	struct ace6_ufcs_btb_sample sample = ace6_ufcs_btb_read(&io, elapsed, 51000);
	assert(sample.valid && sdam.starts == 3 && !io.deadline_us);
	assert(sample.started_ms == 1 && elapsed > 1000 && sample.sampled_ms == elapsed / 1000);
	const uint16_t raw[] = { 0x3544, 0x3547, 0x354b };
	const int32_t values[] = { sample.battery_mc, sample.usb_mc, sample.mos_mc };
	for (unsigned i = 0; i < sizeof(raw) / sizeof(raw[0]); i++) {
		int32_t expected;
		assert(ace6_adc5_therm_processed(raw[i], ACE6_ADC5_GEN4_FULL_SCALE, &expected));
		assert(values[i] == expected);
	}

	io = adc_io(&sdam);
	sdam.invalid_input = ACE6_ADC_MOS_BTB;
	sample = ace6_ufcs_btb_read(&io, elapsed, 50000);
	assert(!sample.valid && sdam.starts == 3 && !io.deadline_us);
	assert(io.slot_state == ACE6_ADC_SLOT_IDLE);

	io = adc_io(&sdam);
	sdam.conversion_us = 20000;
	sample = ace6_ufcs_btb_read(&io, elapsed, 50000);
	assert(!sample.valid && elapsed == 50000 && sdam.starts == 3 && !io.deadline_us);
	assert(io.slot_state == ACE6_ADC_SLOT_UNRESOLVED);
	sdam.conversion_us = 500;
	sample = ace6_ufcs_btb_read(&io, elapsed, elapsed + 50000);
	assert(sample.valid && sdam.starts == 6 && sdam.disables == 1 && !io.deadline_us);
	puts("UFCS BTB ADC: exactly three channels, conversion mapping, invalid sample and timeout recovery passed");
}

int
main(void)
{
	test_adc();
	test_board_thermals();
	test_ufcs_btb_adc();
	test_adc_deadline();
	test_adc_mailbox_polling();
	test_adc_late_ack_recovery();
	test_adc_recovery();
	test_cooldown();
	test_trip();
	test_rise();
}
