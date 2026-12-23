/* PLQ110 TX SoundWire host regression. HCTRL writes have no readback mirror. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../../xnu26/files/bsd/dev/annibale/audio/PLQ110MicRoute.h"

enum { MIC_SWR };
#define NSEC_PER_USEC 1000u
#define NSEC_PER_MSEC 1000000u
#define say(...) do { if (false) fprintf(stderr, __VA_ARGS__); } while (0)

static uint32_t registers[0x6000 / 4];
static uint8_t codec[0x3500];
static uint16_t reject_write;
static uint32_t fifo_word;
static bool ready, reject_bank_switch, reject_link_start, reject_link_stop, reject_divider;
static unsigned hctrl_writes, reset_writes, divider_writes, continued_acks;

static void delay_for_interval(unsigned count, unsigned unit) { (void)count; (void)unit; }

static uint32_t
mic_read(unsigned window, uint16_t reg)
{
	assert(window == MIC_SWR);
	if (reg == 0x5050) return ready ? 0x10000 : 0;
	if (reg == 0x5040) {
		ready = false;
		return fifo_word;
	}
	return registers[reg / 4];
}

static void
mic_write(unsigned window, uint16_t reg, uint32_t value)
{
	assert(window == MIC_SWR);
	uint16_t address = value;
	if (reg == 0x0008) {
		assert(value == 1 && !(registers[0x0004 / 4] & 1));
		registers[0x104c / 4] = 0;
		registers[0x1090 / 4] = 0;
		registers[0x5064 / 4] = 0;
		registers[0x1048 / 4] = 0;
		registers[0x1044 / 4] = 0;
		reset_writes++;
	} else if (reg == 0x5060) {
		assert(value == 1 && registers[0x1044 / 4] == 1);
		assert(registers[0x0004 / 4] == 3 && registers[0x5000 / 4] == 0);
		if (!reject_link_start) {
			registers[0x5064 / 4] = 1;
			/* The target can enumerate after another slave. */
			registers[0x1090 / 4] = 0x14;
		}
	} else if (reg == 0x0004) {
		if ((registers[reg / 4] & 1) && !(value & 1)) {
			assert(registers[0x1048 / 4] & 2);
			if (!reject_link_stop) registers[0x5064 / 4] = 0;
		}
		registers[reg / 4] = value;
	} else if (reg == 0x5020) {
		assert(address < sizeof(codec));
		unsigned device = (value >> 20) & 15;
		unsigned id = (value >> 16) & 15;
		if (device != 15) {
			if (address != reject_write) codec[address] = value >> 24;
		} else if (id != 15) {
			assert(address == 0xe0 || address == 0xf0);
			assert((value >> 24) == 1);
			if (!reject_divider) codec[address] = value >> 24;
			divider_writes++;
		} else if (!reject_bank_switch) {
			assert(address == 0x60 || address == 0x70);
			unsigned bank = (address >> 4) & 1;
			registers[0x104c / 4] = bank;
			registers[0x5000 / 4] |= 0x80400;
			codec[0x44] = bank << 6;
		}
	} else if (reg == 0x5024) {
		assert(address < sizeof(codec));
		fifo_word = ((value >> 8) & 0xf00) | codec[address];
		ready = true;
	} else if (reg == 0x5008) {
		if (value == 0x80000) continued_acks++;
		registers[0x5000 / 4] &= ~value;
	} else if ((reg & 0xff) == 0x34 || (reg & 0xff) == 0x74) {
		/* Model the observed HCTRL window only. Leave other registers readable. */
		assert(reg >= 0x1334 && reg <= 0x1474);
		assert(value == 0xf0);
		hctrl_writes++;
	} else {
		registers[reg / 4] = value;
	}
}

static bool
mic_update(unsigned window, uint16_t reg, uint32_t mask, uint32_t value)
{
	mic_write(window, reg, (mic_read(window, reg) & ~mask) | (value & mask));
	return (mic_read(window, reg) & mask) == (value & mask);
}

#include "../../xnu26/files/bsd/dev/annibale/audio/annibale_audio_mic_swr.inc"
#include "../../xnu26/files/bsd/dev/annibale/audio/annibale_audio_mic_wcd.inc"

static void
test_handset_route(void)
{
	/* The PLQ110 reset selects two extra inputs. Also exercise spare bits. */
	codec[0x3402] = 1;
	codec[0x3417] = 0x1e;
	codec[0x3457] = 1;
	codec[0x3127] = 0x40 | 0x11;
	codec[0x3128] = 0x80 | 0x23;
	codec[0x300e] = 0x2c;
	codec[0x3011] = 0x0c;
	uint8_t before[0x500];
	memcpy(before, codec + 0x3000, sizeof(before));
	reject_write = 0x3128;
	assert(!wcd_prepare_route() && wcd_saved_count != 0);
	reject_write = 0;
	assert(wcd_restore() && !memcmp(before, codec + 0x3000, sizeof(before)));
	assert(wcd_prepare_route());
	assert(codec[0x3127] == 0x41 && codec[0x3128] == 0xa0);
	assert(codec[0x300e] == 0x20 && codec[0x3011] == 0);
	assert(wcd_enable_bias() && wcd_start_adc() && swr_ports_changed);
	assert(codec[0x3022] == 0x62 && codec[0x3026] == 0x62);
	assert(codec[0x3408] == 0x18 && codec[0x3417] == 0x1f && codec[0x3457] == 2);
	assert(codec[0x3410] == 1 && codec[0x3411] == 0x10);
}

int
main(void)
{
	registers[SWR_HW_VERSION / 4] = SWR_VERSION_2;
	registers[SWR_COMP_PARAMS / 4] = 0x03b84081;
	registers[SWR_MCP_STATUS / 4] = 1;
	registers[SWR_IRQ_STATUS / 4] = SWR_CMD_ERRORS | SWR_BROADCAST_DONE;
	registers[(SWR_ENUM_ID + 8) / 4] = 0x123456;
	registers[(SWR_ENUM_ID + 16) / 4] = (uint32_t)SWR_WCD939X_TX_ID;
	registers[(SWR_ENUM_ID + 20) / 4] = SWR_WCD939X_TX_ID >> 32;
	assert(swr_start() && swr_claimed && swr_slave == 2 && reset_writes == 2);
	test_handset_route();
	assert(divider_writes == 1 && codec[0xf0] == 1 && continued_acks == 1);
	assert(codec[0x102] == 0 && codec[0x202] == 0);
	assert(hctrl_writes == 4);
	assert(mic_read(MIC_SWR, 0x1474) == 0);
	assert(mic_read(MIC_SWR, 0x1464) == 0x02000001);
	assert(mic_read(MIC_SWR, 0x1364) == 0x01000001);
	assert(swr_set_ports(false) && !swr_ports_changed);
	assert(mic_read(MIC_SWR, 0x1464) == 0 && codec[0x230] == 0);
	reject_write = 0x3127;
	assert(!wcd_restore() && wcd_saved_count != 0);
	reject_write = 0;
	assert(wcd_restore() && wcd_saved_count == 0);
	assert(codec[0x3127] == 0x51 && codec[0x3128] == 0xa3);
	assert(codec[0x3022] == 0 && codec[0x3026] == 0);
	assert(swr_stop() && !swr_claimed);
	assert(swr_start() && swr_slave == 2 && reset_writes == 4);
	codec[0xf0] = 0;
	reject_divider = true;
	assert(!swr_set_ports(true) && mic_read(MIC_SWR, SWR_MCP_STATUS) == 0);
	reject_divider = false;
	reject_bank_switch = true;
	assert(!swr_set_ports(true) && swr_ports_changed);
	reject_bank_switch = false;
	assert(swr_set_ports(false) && !swr_ports_changed);
	reject_link_stop = true;
	assert(!swr_stop() && swr_claimed);
	registers[SWR_LINK_STATUS / 4] = 0;
	assert(swr_stop() && !swr_claimed);
	reject_link_start = true;
	assert(!swr_start() && swr_claimed && swr_slave == 0 && reset_writes == 6);
	assert(swr_stop() && !swr_claimed);
	puts("PLQ110 WCD939x routing, rollback, SoundWire restart, link, bank and HCTRL regression passed");
	return 0;
}
