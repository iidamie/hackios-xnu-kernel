/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../../xnu26/files/bsd/dev/ace6/power/Ace6UsbTempAdc.h"
#include "../../xnu26/files/bsd/dev/ace6/power/Ace6UsbTempNtc.h"

struct fake_sdam {
	uint8_t reg[256];
	unsigned starts, acknowledgments;
	uint64_t conversion_at;
	unsigned conversion_us;
	bool fault, ignore_ack;
	int fail_read, fail_write;
};

static uint64_t elapsed;

static uint64_t
clock_us(void)
{
	return elapsed;
}

static void
wait_us(unsigned us)
{
	elapsed += us;
}

static bool
read_sdam(void *ctx, uint8_t reg, uint8_t *bytes, unsigned count)
{
	struct fake_sdam *sdam = ctx;
	if (reg == sdam->fail_read) return false;
	if (sdam->conversion_at && elapsed >= sdam->conversion_at) {
		sdam->conversion_at = 0;
		sdam->reg[ACE6_ADC_STATUS] = sdam->fault ? ACE6_ADC_FAULT : ACE6_ADC_DONE;
		sdam->reg[ACE6_ADC_EOC] |= sdam->fault ? 0 : 1;
		sdam->reg[ACE6_ADC_ERRORS] |= sdam->fault ? 1 : 0;
		sdam->reg[ACE6_ADC_DATA] = sdam->reg[ACE6_ADC_SID + 5];
		sdam->reg[ACE6_ADC_DATA + 1] = 0x35;
	}
	memcpy(bytes, sdam->reg + reg, count);
	return true;
}

static bool
write_sdam(void *ctx, uint8_t reg, const uint8_t *bytes, unsigned count)
{
	struct fake_sdam *sdam = ctx;
	if (reg == sdam->fail_write) return false;
	memcpy(sdam->reg + reg, bytes, count);
	if (reg != ACE6_ADC_REQUEST) return true;

	assert(bytes[0] == ACE6_ADC_START);
	sdam->reg[ACE6_ADC_REQUEST] = 0;
	if (sdam->reg[ACE6_ADC_SLOT] == ACE6_ADC_SAMPLE) {
		assert(sdam->reg[ACE6_ADC_SID] == 7);
		assert(sdam->reg[ACE6_ADC_SID + 2] == 1);
		assert(sdam->reg[ACE6_ADC_SID + 3] == 0xe7);
		assert(sdam->reg[ACE6_ADC_SID + 4] == 0xf8);
		assert(sdam->reg[ACE6_ADC_SID + 6] == 0xf2);
		assert(!(sdam->reg[ACE6_ADC_EOC] & 1));
		assert(!sdam->conversion_at);
		sdam->starts++;
		sdam->conversion_at = elapsed + sdam->conversion_us;
	} else {
		assert(sdam->reg[ACE6_ADC_SLOT] == 0);
		sdam->acknowledgments++;
		if (!sdam->ignore_ack) {
			sdam->reg[ACE6_ADC_EOC] &= ~sdam->reg[ACE6_ADC_EOC_CLR];
			sdam->reg[ACE6_ADC_ERRORS] &= ~sdam->reg[ACE6_ADC_ERR_CLR];
		}
		assert(sdam->reg[ACE6_ADC_EOC_CLR] <= 1 && sdam->reg[ACE6_ADC_ERR_CLR] <= 1);
		sdam->reg[ACE6_ADC_EOC_CLR] = 0;
		sdam->reg[ACE6_ADC_ERR_CLR] = 0;
	}
	return true;
}

static struct ace6_adc_io
adc_io(struct fake_sdam *sdam)
{
	*sdam = (struct fake_sdam){ .conversion_us = 500, .fail_read = -1, .fail_write = -1 };
	sdam->reg[ACE6_ADC_HS] = ACE6_ADC_READY;
	sdam->reg[ACE6_ADC_SID + 3] = 0xff;
	sdam->reg[ACE6_ADC_SID + 4] = 0x7f;
	sdam->reg[ACE6_ADC_SID + 6] = 0xff;
	elapsed = 0;
	return (struct ace6_adc_io){ .ctx = sdam, .read = read_sdam, .write = write_sdam,
	    .now_us = clock_us, .wait_us = wait_us };
}

int
main(void)
{
	struct fake_sdam sdam;
	struct ace6_adc_io io = adc_io(&sdam);
	uint16_t code;

	sdam.reg[ACE6_ADC_EOC] = 5; /* Old immediate result plus another slot. */
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_OK && code == 0x354a);
	assert(sdam.starts == 1 && sdam.acknowledgments == 2 && sdam.reg[ACE6_ADC_EOC] == 4);
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_OK && code == 0x355e);
	assert(ace6_adc_read_code(&io, 0x4b, &code) == ACE6_ADC_INVALID && sdam.starts == 2);

	io = adc_io(&sdam);
	sdam.reg[ACE6_ADC_HS] = 0x80;
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_TIMEOUT);
	assert(elapsed == 15000 && !sdam.starts);

	io = adc_io(&sdam);
	sdam.conversion_us = 501000;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_TIMEOUT && io.pending);
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_TIMEOUT && sdam.starts == 1);
	wait_us(1000);
	sdam.conversion_us = 500;
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_OK);
	assert(code == 0x355e && !io.pending && sdam.starts == 2 && sdam.acknowledgments == 2);

	io = adc_io(&sdam);
	sdam.fault = true;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_CONVERSION_FAULT);
	assert(!io.pending && !sdam.reg[ACE6_ADC_ERRORS] && sdam.acknowledgments == 1);
	io = adc_io(&sdam);
	sdam.fail_read = ACE6_ADC_DATA;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_IO && !io.pending);
	assert(sdam.acknowledgments == 1);
	io = adc_io(&sdam);
	sdam.fail_write = ACE6_ADC_REQUEST;
	assert(ace6_adc_read_code(&io, ACE6_ADC_LEFT, &code) == ACE6_ADC_IO && io.pending);
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_TIMEOUT && !sdam.starts);
	io = adc_io(&sdam);
	sdam.ignore_ack = true;
	assert(ace6_adc_read_code(&io, ACE6_ADC_RIGHT, &code) == ACE6_ADC_CONVERSION_FAULT && io.pending);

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
	puts("USB connector ADC: isolation, faults, late EOC, acknowledgment and 855 curve passed");
}
