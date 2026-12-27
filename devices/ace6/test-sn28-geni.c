/* SPDX-License-Identifier: MIT */
#include "fakekernel.h"
#include <assert.h>
#include <stdint.h>
#include "geni_model.h"

static uint32_t rd(vm_offset_t address);
static void wr(vm_offset_t address, uint32_t value);
#define KERNEL 1
#include "power/Sn28Geni.h"
#undef KERNEL

enum { TEST_PIN_SDA = 0x1000, TEST_PIN_SCL = 0x2000 };
static uint32_t gcc_votes, rcg, pin_cfg[2];
static unsigned no_clock, command_delays;
static uint64_t wire_time;
static bool stop_requested;
static bool icc_active;
static enum ace6_rpmh_bcm_result icc_acquire_result;

uint32_t
ace6_rpmh_bcm_kbps(const char *name, uint64_t kbps, uint32_t divisor)
{
	assert(strcmp(name, "CN1") == 0 && kbps == 1 && divisor == 4);
	return 1;
}

enum ace6_rpmh_bcm_result
ace6_rpmh_bcm_batch(uint32_t client, const struct ace6_rpmh_bcm_vote *votes, unsigned count)
{
	assert(client == ACE6_RPMH_CLIENT_SN28 && count == 3);
	assert(strcmp(votes[0].name, "QUP0") == 0 && votes[0].x == votes[0].y);
	assert(strcmp(votes[1].name, "CN0") == 0 && votes[1].keepalive_mask == 1 && !votes[1].x);
	assert(strcmp(votes[2].name, "CN1") == 0 && votes[2].x == votes[0].x && votes[2].y == votes[0].y);
	assert((gcc_votes & ((1u << 8) | (1u << 11))) == 0);
	if (votes[0].x && icc_acquire_result == ACE6_RPMH_BCM_NOT_SUBMITTED) return icc_acquire_result;
	icc_active = votes[0].x != 0;
	return icc_active ? icc_acquire_result : ACE6_RPMH_BCM_COMPLETED;
}

static uint32_t
rd(vm_offset_t address)
{
	if (address >= GENI_MODEL_BASE) {
		assert(icc_active);
		assert((gcc_votes & SN28_CLOCK_VOTES) == SN28_CLOCK_VOTES);
		assert(address != GENI_MODEL_BASE + GENI_SE_CLK_SEL);
		assert(address != GENI_MODEL_BASE + GENI_SE_S_CLK_CFG);
		return geni_model_rd(address);
	}
	switch (address) {
	case TEST_PIN_SDA: return pin_cfg[0];
	case TEST_PIN_SCL: return pin_cfg[1];
	case SN28_GCC_BASE + SN28_GCC_VOTE: return gcc_votes;
	case SN28_GCC_BASE + SN28_GCC_SE_RCG + CC_RCG_CFG: return rcg;
	case SN28_GCC_BASE + SN28_GCC_SE_RCG: return 0;
	case SN28_GCC_BASE + SN28_GCC_SE_RCG + CC_RCG_M:
	case SN28_GCC_BASE + SN28_GCC_SE_RCG + CC_RCG_N:
	case SN28_GCC_BASE + SN28_GCC_SE_RCG + CC_RCG_D: return 0;
	case SN28_GCC_BASE + SN28_GCC_AHB: return CC_CBCR_OFF | CC_CBCR_HW_CTL;
	case SN28_GCC_BASE + SN28_GCC_CORE: return no_clock == 8 ? CC_CBCR_OFF : 0;
	case SN28_GCC_BASE + SN28_GCC_SE: return no_clock == 11 ? CC_CBCR_OFF : 0;
	default: assert(false); return 0;
	}
}

static void
wr(vm_offset_t address, uint32_t value)
{
	if (address >= GENI_MODEL_BASE) {
		assert(icc_active);
		assert((gcc_votes & SN28_CLOCK_VOTES) == SN28_CLOCK_VOTES);
		assert(address != GENI_MODEL_BASE + GENI_SE_CLK_SEL);
		assert(address != GENI_MODEL_BASE + GENI_SE_S_CLK_CFG);
		geni_model_wr(address, value);
		return;
	}
	switch (address) {
	case TEST_PIN_SDA: pin_cfg[0] = value; break;
	case TEST_PIN_SCL: pin_cfg[1] = value; break;
	case SN28_GCC_BASE + SN28_GCC_VOTE: gcc_votes = value; break;
	case SN28_GCC_BASE + SN28_GCC_SE_RCG + CC_RCG_CFG: rcg = value; break;
	case SN28_GCC_BASE + SN28_GCC_SE_RCG: break;
	default: assert(false);
	}
}

static struct xg_geni
setup(void)
{
	geni_model_reset(GENI_SE_I2C);
	geni.dev.addr = XgAddress;
	*geni_reg(GENI_I2C_IO_STATUS) = 3;
	*geni_reg(GENI_I2C_SCL_COUNTERS) = 0x123;
	gcc_votes = (1u << 7) | 0x6f;
	rcg = 0x105;
	pin_cfg[0] = 0x44;
	pin_cfg[1] = 0x01;
	no_clock = command_delays = 0;
	wire_time = 0;
	stop_requested = false;
	icc_active = false;
	icc_acquire_result = ACE6_RPMH_BCM_COMPLETED;
	return (struct xg_geni){
		.gcc = { .name = "gcc", .base = SN28_GCC_BASE },
		.i2c = { .se = { .name = "hub S1", .base = GENI_MODEL_BASE, .i2c_hub = true }, .source_hz = 19200000 },
		.pins = { TEST_PIN_SDA, TEST_PIN_SCL },
	};
}

static uint64_t
test_now_us(void)
{
	wire_time += 10;
	return wire_time;
}

static bool
test_wait_us(unsigned delay)
{
	assert(delay && delay <= 1000);
	wire_time += delay;
	if (wire_time >= 3000 && !stop_requested) geni.dev.holds = false;
	return !stop_requested;
}

static void
delay_mac(void *ctx, unsigned usec)
{
	(void)ctx;
	assert(usec == 1000 && geni.commands == 1 && geni.stops == 1);
	assert((geni.dev.reg[XgMac] == XgDaStatus1 || geni.dev.reg[XgMac] == XgItStatus3 ||
	    geni.dev.reg[XgMac] == XgOplusData) &&
	    geni.dev.reg[XgMac + 1] == 0);
	command_delays++;
}

static void
word(unsigned reg, uint16_t value)
{
	geni.dev.reg[reg] = (uint8_t)value;
	geni.dev.reg[reg + 1] = (uint8_t)(value >> 8);
}

static void
restored(void)
{
	assert(!icc_active);
	assert(gcc_votes == ((1u << 7) | 0x6f) && rcg == 0x105);
	assert(pin_cfg[0] == 0x44 && pin_cfg[1] == 0x01);
	assert(*geni_reg(GENI_I2C_SCL_COUNTERS) == 0x123);
}

int
main(void)
{
	struct xg_geni device = setup();
	assert(xg_geni_begin(&device) == NULL);
	assert(*geni_reg(GENI_I2C_SCL_COUNTERS) == ((10u << 20) | (11u << 10) | 26));
	assert(*geni_reg(GENI_SE_M_CLK_CFG) == (7u << 4 | 1));
	assert(pin_cfg[0] == SN28_PIN_I2C && pin_cfg[1] == SN28_PIN_I2C);
	word(XgMac + 2, 3861);
	word(XgMac + 4, 3856);
	word(0x08, 7717);
	word(0x2c, 49);
	word(0x06, 3025);
	word(0x0c, (uint16_t)-139);
	word(XgRemainingCapacity, 2218);
	word(XgFullCapacity, 3191);
	word(XgCycleCount, 374);
	word(XgStateOfHealth, 94);
	struct xg_pack sample;
	const struct xg_gauge_io io = { &device, xg_geni_read, xg_geni_select_mac, delay_mac };
	assert(xg_gauge_read_pack(&io, &sample) == XgOk);
	assert(sample.cell_mv[0] == 3861 && sample.cell_mv[1] == 3856 && sample.pack_mv == 7717);
	assert(sample.soc == 49 && sample.temperature_centi == 2940 && sample.current_ua == -139000);
	assert(sample.remaining_mah == 2218 && sample.full_mah == 3191 && sample.cycles == 374);
	assert(sample.soh_percent == 94);
	assert(command_delays == 1 && geni.commands == 19 && geni.stops == 10);
	assert(xg_geni_wait_complete(&device));
	assert(xg_geni_end(&device));
	restored();
	/* The status left by the first sample must not veto the next transfer. */
	*geni_reg(GENI_I2C_IO_STATUS) = 2;
	assert(xg_geni_begin(&device) == NULL);
	uint16_t capacity = 0;
	assert(xg_gauge_read_word(&io, XgFullCapacity, &capacity) == XgOk && capacity == 3191);
	assert(xg_geni_wait_complete(&device));
	assert(xg_geni_end(&device));
	restored();

	/* A target completing beyond the former 1 ms margin is still within
	 * the stock budget. A shutdown can interrupt the extended wait. */
	device = setup();
	device.i2c.now_us = test_now_us;
	device.i2c.wait_us = test_wait_us;
	assert(xg_geni_begin(&device) == NULL);
	geni.dev.holds = true;
	assert(xg_geni_select_mac(&device, XgDaStatus1) == XgOk);
	assert(wire_time >= 3000 && geni.cancels == 0);
	geni.dev.holds = stop_requested = true;
	assert(xg_geni_select_mac(&device, XgDaStatus1) == XgIo);
	assert(geni.cancels == 1 && xg_geni_wait_complete(&device));
	assert(xg_geni_end(&device));
	restored();

	device = setup();
	assert(xg_geni_begin(&device) == NULL);
	const uint16_t leap_day = (2024 - 1980) << 9 | 2 << 5 | 29;
	word(XgMac + 22, leap_day);
	geni.dev.reg[XgMac + 24] = (uint8_t)(0xff - (leap_day & 0xff) - (leap_day >> 8));
	word(XgMac + 25, 93 | (0xff - 93) << 8);
	assert(xg_geni_select_mac(&device, 0x0030) == XgRegister && geni.commands == 0);
	struct xg_eco_details details = xg_gauge_read_eco_details(&io);
	assert(details.first_use_yyyymmdd == 20240229 && details.ui_soh_percent == 93);
	assert(command_delays == 1 && geni.commands == 3 && geni.stops == 2);
	assert(xg_geni_end(&device));
	restored();

	device = setup();
	assert(xg_geni_begin(&device) == NULL);
	word(XgMac + 2, 3608);
	word(XgMac + 4, 3605);
	uint16_t qmax_mah[2] = { 0 };
	assert(xg_gauge_read_qmax(&io, qmax_mah) == XgOk);
	assert(qmax_mah[0] == 3608 && qmax_mah[1] == 3605);
	assert(command_delays == 1 && geni.commands == 3 && geni.stops == 2);
	assert(xg_geni_end(&device));
	restored();

	device = setup();
	assert(xg_geni_begin(&device) == NULL);
	word(XgMac + 2, 3599);
	word(XgMac + 4, 12001);
	assert(xg_gauge_read_qmax(&io, qmax_mah) == XgData);
	assert(qmax_mah[0] == 3608 && qmax_mah[1] == 3605);
	assert(xg_geni_end(&device));
	restored();

	uint8_t invalid_eco[27] = { 0 };
	/* 2100-02-29 has a valid checksum but is not a leap day. */
	const uint16_t invalid_day = (2100 - 1980) << 9 | 2 << 5 | 29;
	invalid_eco[22] = (uint8_t)invalid_day;
	invalid_eco[23] = invalid_day >> 8;
	invalid_eco[24] = (uint8_t)(0xff - invalid_eco[22] - invalid_eco[23]);
	invalid_eco[25] = 94;
	invalid_eco[26] = 0xff - invalid_eco[25];
	details = xg_decode_eco_details(invalid_eco);
	assert(!details.first_use_yyyymmdd && details.ui_soh_percent == 94);
	invalid_eco[26]--;
	assert(xg_decode_eco_details(invalid_eco).ui_soh_percent == -1);

	device = setup();
	icc_acquire_result = ACE6_RPMH_BCM_UNCONFIRMED;
	assert(xg_geni_begin(&device) && icc_active && geni.reads == 0);
	assert(xg_geni_end(&device));
	restored();

	device = setup();
	icc_acquire_result = ACE6_RPMH_BCM_NOT_SUBMITTED;
	assert(xg_geni_begin(&device) && !icc_active && geni.reads == 0);
	assert(xg_geni_end(&device));
	restored();

	device = setup();
	no_clock = 11;
	assert(xg_geni_begin(&device) && geni.reads == 0);
	assert(xg_geni_end(&device));
	restored();

	device = setup();
	geni.protocol = GENI_SE_SPI;
	assert(xg_geni_begin(&device) && geni.writes == 0);
	assert(xg_geni_end(&device));
	restored();

	device = setup();
	assert(xg_geni_begin(&device) == NULL);
	geni.dev.holds = geni.deaf = true;
	assert(xg_gauge_read_pack(&io, &sample) == XgIo);
	assert(!xg_geni_wait_complete(&device));
	assert(geni.cancels == 1 && geni.aborts == 1 && !xg_geni_end(&device));
	assert((gcc_votes & SN28_CLOCK_VOTES) == SN28_CLOCK_VOTES);
	puts("SN28 GENI register timing, full sample and resource lifecycle PASS");
	return 0;
}
