/* SPDX-License-Identifier: MIT */
#include "fakekernel.h"
#include <assert.h>
#include <stdint.h>
#include "geni_model.h"

static uint32_t rd(vm_offset_t address);
static void wr(vm_offset_t address, uint32_t value);
#define KERNEL 1
#include "power/Sn28Geni.h"
#include "power/Ace6Sc8517.h"
#undef KERNEL

enum { TEST_PIN_SDA = 0x1000, TEST_PIN_SCL = 0x2000 };
static uint32_t gcc_votes, se8_votes, rcg, pin_cfg[2];
static const struct ace6_hub_port *active_port;
static unsigned no_clock, command_delays;
static uint64_t wire_time;
static bool stop_requested;
static bool icc_active;
static enum ace6_rpmh_bcm_result icc_acquire_result;
static unsigned sc8517_fault_command, sc8517_write_count;
static uint16_t sc8517_writes[16];
static bool sc8517_trace;
static uint8_t sc8517_off_readback;

uint32_t
ace6_rpmh_bcm_kbps(const char *name, uint64_t kbps, uint32_t divisor)
{
	assert(strcmp(name, "CN1") == 0 && kbps == 1 && divisor == 4);
	return 1;
}

enum ace6_rpmh_bcm_result
ace6_rpmh_bcm_batch(uint32_t client, const struct ace6_rpmh_bcm_vote *votes, unsigned count)
{
	assert(client == ACE6_RPMH_CLIENT_POWER_I2C && count == 3);
	assert(strcmp(votes[0].name, "QUP0") == 0 && votes[0].x == votes[0].y);
	assert(strcmp(votes[1].name, "CN0") == 0 && votes[1].keepalive_mask == 1 && !votes[1].x);
	assert(strcmp(votes[2].name, "CN1") == 0 && votes[2].x == votes[0].x && votes[2].y == votes[0].y);
	assert((gcc_votes & ((1u << 8) | (1u << 11))) == 0 ||
	    active_port == &sc8517_hub_port);
	assert((se8_votes & (1u << 14)) == 0);
	if (votes[0].x && icc_acquire_result == ACE6_RPMH_BCM_NOT_SUBMITTED) return icc_acquire_result;
	icc_active = votes[0].x != 0;
	return icc_active ? icc_acquire_result : ACE6_RPMH_BCM_COMPLETED;
}

static uint32_t
rd(vm_offset_t address)
{
	if (address >= GENI_MODEL_BASE) {
		assert(icc_active);
		assert((gcc_votes & 0x180) == 0x180);
		assert((active_port == &sn28_hub_port ? gcc_votes : se8_votes) & (1u << active_port->bit));
		assert(address != GENI_MODEL_BASE + GENI_SE_CLK_SEL);
		assert(address != GENI_MODEL_BASE + GENI_SE_S_CLK_CFG);
		return geni_model_rd(address);
	}
	switch (address) {
	case TEST_PIN_SDA: return pin_cfg[0];
	case TEST_PIN_SCL: return pin_cfg[1];
	case ACE6_HUB_GCC_BASE + ACE6_HUB_GCC_VOTE: return gcc_votes;
	case ACE6_HUB_GCC_BASE + 0x52010: return se8_votes;
	case ACE6_HUB_GCC_BASE + ACE6_HUB_GCC_AHB: return CC_CBCR_OFF | CC_CBCR_HW_CTL;
	case ACE6_HUB_GCC_BASE + ACE6_HUB_GCC_CORE: return no_clock == 8 ? CC_CBCR_OFF : 0;
	default: break;
	}
	uint32_t offset = address - ACE6_HUB_GCC_BASE;
	if (offset == active_port->branch) return no_clock == active_port->bit ? CC_CBCR_OFF : 0;
	if (offset == active_port->rcg + CC_RCG_CFG) return rcg;
	assert(offset == active_port->rcg || offset == active_port->rcg + CC_RCG_M ||
	    offset == active_port->rcg + CC_RCG_N || offset == active_port->rcg + CC_RCG_D);
	return 0;
}

static void
wr(vm_offset_t address, uint32_t value)
{
	if (address >= GENI_MODEL_BASE) {
		assert(icc_active);
		assert((gcc_votes & 0x180) == 0x180);
		assert((active_port == &sn28_hub_port ? gcc_votes : se8_votes) & (1u << active_port->bit));
		assert(address != GENI_MODEL_BASE + GENI_SE_CLK_SEL);
		assert(address != GENI_MODEL_BASE + GENI_SE_S_CLK_CFG);
		if (sc8517_trace && address == GENI_MODEL_BASE + GENI_SE_M_CMD0 &&
		    geni.commands + 1 == sc8517_fault_command) geni.inject = GENI_I2C_NACK;
		bool sc8517_write = sc8517_trace && address == GENI_MODEL_BASE + GENI_SE_TX_FIFO &&
		    geni.running && geni.op == GENI_I2C_WRITE && geni.length == 2;
		geni_model_wr(address, value);
		if (sc8517_write) {
			assert(sc8517_write_count < sizeof(sc8517_writes) / sizeof(sc8517_writes[0]));
			sc8517_writes[sc8517_write_count++] = value;
			if ((uint16_t)value == 0x7802) geni.dev.reg[2] = sc8517_off_readback;
		}
		return;
	}
	switch (address) {
	case TEST_PIN_SDA: pin_cfg[0] = value; break;
	case TEST_PIN_SCL: pin_cfg[1] = value; break;
	case ACE6_HUB_GCC_BASE + ACE6_HUB_GCC_VOTE: gcc_votes = value; break;
	case ACE6_HUB_GCC_BASE + 0x52010: se8_votes = value; break;
	default:
		if (address == ACE6_HUB_GCC_BASE + active_port->rcg + CC_RCG_CFG) rcg = value;
		else assert(address == ACE6_HUB_GCC_BASE + active_port->rcg);
	}
}

static struct ace6_hub_i2c
setup(void)
{
	geni_model_reset(GENI_SE_I2C);
	active_port = &sn28_hub_port;
	se8_votes = 1u << 5;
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
	sc8517_trace = false;
	sc8517_off_readback = SC8517_MOS_OFF;
	sc8517_fault_command = sc8517_write_count = 0;
	return (struct ace6_hub_i2c){
		.gcc = { .name = "gcc", .base = ACE6_HUB_GCC_BASE },
		.i2c = { .se = { .name = "hub S1", .base = GENI_MODEL_BASE, .i2c_hub = true }, .source_hz = 19200000 },
		.pins = { TEST_PIN_SDA, TEST_PIN_SCL },
		.port = active_port,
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

static void
test_sc8517(void)
{
	struct ace6_hub_i2c device = setup();
	device.port = active_port = &sc8517_hub_port;
	geni.dev.addr = 0x69;
	geni.dev.reg[2] = 0x81;
	/* Existing S1 and AHB votes belong to another owner. */
	gcc_votes |= 1u << 11;
	assert(ace6_hub_i2c_begin(&device) == NULL);
	assert(*geni_reg(GENI_I2C_SCL_COUNTERS) == ((7u << 20) | (10u << 10) | 24));
	bool enabled = false;
	assert(!ace6_sc8517_read_work_status(&device.i2c, &enabled) && enabled);
	geni.dev.reg[2] = 0x80;
	assert(!ace6_sc8517_read_work_status(&device.i2c, &enabled) && !enabled);
	assert(geni.commands == 4 && geni.stops == 2 && geni.dev.reg[2] == 0x80);
	bool idle = true;
	geni.dev.reg[SC8517_WORK] = SC8517_MOS_PREPARE;
	geni.dev.reg[SC8517_WATCHDOG] = SC8517_WATCHDOG_OFF;
	assert(!ace6_sc8517_read_idle_state(&device.i2c, &idle) && !idle);
	geni.dev.reg[SC8517_WORK] = SC8517_MOS_OFF;
	geni.dev.reg[SC8517_WATCHDOG] = SC8517_WATCHDOG_1S;
	assert(!ace6_sc8517_read_idle_state(&device.i2c, &idle) && !idle);
	geni.dev.reg[SC8517_WATCHDOG] = SC8517_WATCHDOG_OFF;
	geni.dev.reg[SC8517_CHARGE_MODE] = 0xa3;
	assert(!ace6_sc8517_read_idle_state(&device.i2c, &idle) && !idle);
	geni.dev.reg[SC8517_CHARGE_MODE] = 0xa0;
	assert(!ace6_sc8517_read_idle_state(&device.i2c, &idle) && idle);
	geni.dev.addr = 0x55;
	enabled = true;
	assert(ace6_sc8517_read_work_status(&device.i2c, &enabled) && enabled);
	assert(ace6_hub_i2c_wait_complete(&device));
	assert(ace6_hub_i2c_end(&device));
	assert(se8_votes == (1u << 5) && (gcc_votes & (1u << 11)));
	gcc_votes &= ~(1u << 11);
	restored();

	device = setup();
	device.port = active_port = &sc8517_hub_port;
	no_clock = sc8517_hub_port.bit;
	assert(ace6_hub_i2c_begin(&device) && !geni.reads);
	assert(ace6_hub_i2c_end(&device));
	assert(se8_votes == (1u << 5));
	restored();
}

static unsigned sc8517_eligible_checks, sc8517_revoke_at;

static bool
sc8517_eligible(void)
{
	return ++sc8517_eligible_checks != sc8517_revoke_at;
}

static void
test_sc8517_work_transitions(void)
{
	struct ace6_hub_i2c device = setup();
	device.port = active_port = &sc8517_hub_port;
	geni.dev.addr = SC8517_ADDRESS;
	geni.dev.reg[2] = SC8517_MOS_ON;
	sc8517_trace = true;
	assert(!ace6_hub_i2c_begin(&device));
	bool owned = false;
	assert(ace6_sc8517_stop_work(&device.i2c, &owned));
	assert(ace6_sc8517_start_bypass(&device.i2c, &owned, sc8517_eligible));
	assert(!owned && !sc8517_write_count);

	geni.dev.reg[2] = SC8517_MOS_OFF;
	geni.dev.reg[SC8517_CHARGE_MODE] = 0xa0;
	assert(ace6_sc8517_start_bypass(&device.i2c, &owned, sc8517_eligible));
	assert(!owned && !sc8517_write_count);
	geni.dev.reg[SC8517_WATCHDOG] = SC8517_WATCHDOG_OFF;
	assert(!ace6_sc8517_start_bypass(&device.i2c, &owned, sc8517_eligible) && owned);
	const uint16_t start[] = { 0x3604, 0xd12c, 0xa315, 0x7a02, 0x7b02, 0x3604 };
	assert(sc8517_write_count == 6 && !memcmp(sc8517_writes, start, sizeof(start)));
	assert(ace6_sc8517_start_bypass(&device.i2c, &owned, sc8517_eligible) && sc8517_write_count == 6);
	bool working;
	assert(!ace6_sc8517_read_state(&device.i2c, true, &working) && working);
	geni.dev.reg[SC8517_WATCHDOG] = SC8517_WATCHDOG_OFF;
	assert(!ace6_sc8517_read_state(&device.i2c, true, &working) && !working);
	geni.dev.reg[SC8517_WATCHDOG] = SC8517_WATCHDOG_1S;
	geni.dev.reg[SC8517_CHARGE_MODE] = 0xa0;
	assert(!ace6_sc8517_read_state(&device.i2c, true, &working) && !working);
	geni.dev.reg[SC8517_CHARGE_MODE] = 0xa3;
	sc8517_off_readback = SC8517_MOS_PREPARE;
	assert(ace6_sc8517_stop_work(&device.i2c, &owned) && owned);
	assert(sc8517_write_count == 8 && geni.dev.reg[4] == SC8517_WATCHDOG_1S);
	assert(geni.dev.reg[SC8517_CHARGE_MODE] == 0xa3);
	sc8517_off_readback = SC8517_MOS_OFF;
	/* The two readback commands follow PREPARE, OFF, the MOS read
	 * and watchdog-off. A failed readback must keep ownership. */
	sc8517_fault_command = geni.commands + 6;
	assert(ace6_sc8517_stop_work(&device.i2c, &owned) && owned);
	assert(!ace6_sc8517_stop_work(&device.i2c, &owned) && !owned);
	const uint16_t stop[] = { 0x7a02, 0x7802, 0x0604, 0xa015 };
	assert(sc8517_write_count == 15 && !memcmp(sc8517_writes + 8, stop, 3 * sizeof(stop[0])) &&
	    !memcmp(sc8517_writes + 11, stop, sizeof(stop)));
	assert(geni.dev.reg[SC8517_CHARGE_MODE] == 0xa0);
	assert(ace6_hub_i2c_end(&device));
	restored();

	/* Inject a NACK at each command, including the AUTO read-modify-write
	 * and its readback. An untrusted initial state must receive no writes. */
	for (unsigned command = 1; command <= 22; command++) {
		device = setup();
		device.port = active_port = &sc8517_hub_port;
		geni.dev.addr = SC8517_ADDRESS;
		geni.dev.reg[2] = SC8517_MOS_OFF;
		geni.dev.reg[4] = SC8517_WATCHDOG_OFF;
		geni.dev.reg[SC8517_CHARGE_MODE] = 0xa0;
		sc8517_trace = true;
		sc8517_fault_command = command;
		assert(!ace6_hub_i2c_begin(&device));
		assert(ace6_sc8517_start_bypass(&device.i2c, &owned, sc8517_eligible) && !owned);
		if (command <= 6) assert(!sc8517_write_count);
		assert(geni.dev.reg[2] == SC8517_MOS_OFF && geni.dev.reg[4] == SC8517_WATCHDOG_OFF);
		assert(geni.dev.reg[SC8517_CHARGE_MODE] == 0xa0);
		assert(ace6_hub_i2c_end(&device));
		restored();
	}
	device = setup();
	device.port = active_port = &sc8517_hub_port;
	geni.dev.addr = SC8517_ADDRESS;
	geni.dev.reg[2] = SC8517_MOS_OFF;
	geni.dev.reg[SC8517_WATCHDOG] = SC8517_WATCHDOG_OFF;
	sc8517_trace = true;
	assert(!ace6_hub_i2c_begin(&device));
	assert(!ace6_sc8517_start_bypass(&device.i2c, &owned, sc8517_eligible) && owned);
	/* A fault while clearing AUTO after MOS-off must retain ownership. */
	sc8517_fault_command = geni.commands + 10;
	assert(ace6_sc8517_stop_work(&device.i2c, &owned) && owned);
	assert(geni.dev.reg[SC8517_CHARGE_MODE] == SC8517_CHARGE_AUTO);
	assert(!ace6_sc8517_stop_work(&device.i2c, &owned) && !owned);
	assert(geni.dev.reg[SC8517_CHARGE_MODE] == SC8517_CHARGE_FIXED);
	assert(ace6_hub_i2c_end(&device));
	restored();
	puts("SC8517 BYPASS: watchdog, AUTO mode, failure rollback and shutdown ownership passed");
}

static void
test_sc8517_start_permission(void)
{
	for (unsigned revoke_at = 1; revoke_at <= 2; revoke_at++) {
		struct ace6_hub_i2c device = setup();
		device.port = active_port = &sc8517_hub_port;
		geni.dev.addr = SC8517_ADDRESS;
		geni.dev.reg[SC8517_WORK] = SC8517_MOS_OFF;
		geni.dev.reg[SC8517_CHARGE_MODE] = 0xa0;
		geni.dev.reg[SC8517_WATCHDOG] = SC8517_WATCHDOG_OFF;
		sc8517_trace = true;
		sc8517_eligible_checks = 0;
		sc8517_revoke_at = revoke_at;
		bool owned = false, idle;
		assert(!ace6_hub_i2c_begin(&device));
		assert(ace6_sc8517_start_bypass(&device.i2c, &owned, sc8517_eligible));
		assert(!owned && sc8517_eligible_checks == revoke_at);
		assert(!ace6_sc8517_read_idle_state(&device.i2c, &idle) && idle);
		const uint16_t cancelled[] = { 0x3604, 0xd12c, 0xa315, 0x7a02,
		    0x7a02, 0x7802, 0x0604, 0xa015 };
		if (revoke_at == 1) assert(!sc8517_write_count);
		else assert(sc8517_write_count == 8 && !memcmp(sc8517_writes, cancelled, sizeof(cancelled)));
		assert(ace6_hub_i2c_end(&device));
	}
	sc8517_revoke_at = 0;
}

static void
test_sc8517_egpio_ownership(void)
{
	const uint32_t ap = ACE6_HUB_PIN_EGPIO_PRESENT | ACE6_HUB_PIN_EGPIO_AP_OWNED;
	const uint32_t conflict[] = { ACE6_HUB_PIN_EGPIO_PRESENT, ACE6_HUB_PIN_EGPIO_AP_OWNED,
	    ap | (2u << 2), ap | (1u << 9), UINT32_MAX };
	struct ace6_hub_i2c device = setup();
	device.port = active_port = &sc8517_hub_port;
	pin_cfg[0] |= ap;
	pin_cfg[1] |= ap;
	assert(!ace6_hub_i2c_begin(&device));
	assert(pin_cfg[0] == (ap | ACE6_HUB_PIN_I2C) && pin_cfg[1] == (ap | ACE6_HUB_PIN_I2C));
	assert(ace6_hub_i2c_end(&device));
	assert(pin_cfg[0] == (ap | 0x44) && pin_cfg[1] == (ap | 0x01));
	for (unsigned i = 0; i < sizeof(conflict) / sizeof(conflict[0]); i++) {
		device = setup();
		device.port = active_port = &sc8517_hub_port;
		pin_cfg[1] = conflict[i];
		assert(ace6_hub_i2c_begin(&device) && !geni.reads && !device.pins_owned);
		assert(ace6_hub_i2c_end(&device));
		assert(pin_cfg[0] == 0x44 && pin_cfg[1] == conflict[i]);
	}
	puts("SC8517 TLMM: stock AP eGPIO state accepted and restored, conflicting or inaccessible pins refused");
}

int
main(void)
{
	test_sc8517_egpio_ownership();
	struct ace6_hub_i2c device = setup();
	assert(ace6_hub_i2c_begin(&device) == NULL);
	assert(*geni_reg(GENI_I2C_SCL_COUNTERS) == ((10u << 20) | (11u << 10) | 26));
	assert(*geni_reg(GENI_SE_M_CLK_CFG) == (7u << 4 | 1));
	assert(pin_cfg[0] == ACE6_HUB_PIN_I2C && pin_cfg[1] == ACE6_HUB_PIN_I2C);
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
	assert(ace6_hub_i2c_wait_complete(&device));
	assert(ace6_hub_i2c_end(&device));
	restored();
	/* The status left by the first sample must not veto the next transfer. */
	*geni_reg(GENI_I2C_IO_STATUS) = 2;
	assert(ace6_hub_i2c_begin(&device) == NULL);
	uint16_t capacity = 0;
	assert(xg_gauge_read_word(&io, XgFullCapacity, &capacity) == XgOk && capacity == 3191);
	assert(ace6_hub_i2c_wait_complete(&device));
	assert(ace6_hub_i2c_end(&device));
	restored();

	/* A target completing beyond the former 1 ms margin is still within
	 * the stock budget. A shutdown can interrupt the extended wait. */
	device = setup();
	device.i2c.now_us = test_now_us;
	device.i2c.wait_us = test_wait_us;
	assert(ace6_hub_i2c_begin(&device) == NULL);
	geni.dev.holds = true;
	assert(xg_geni_select_mac(&device, XgDaStatus1) == XgOk);
	assert(wire_time >= 3000 && geni.cancels == 0);
	geni.dev.holds = stop_requested = true;
	assert(xg_geni_select_mac(&device, XgDaStatus1) == XgIo);
	assert(geni.cancels == 1 && ace6_hub_i2c_wait_complete(&device));
	assert(ace6_hub_i2c_end(&device));
	restored();

	device = setup();
	assert(ace6_hub_i2c_begin(&device) == NULL);
	const uint16_t leap_day = (2024 - 1980) << 9 | 2 << 5 | 29;
	word(XgMac + 22, leap_day);
	geni.dev.reg[XgMac + 24] = (uint8_t)(0xff - (leap_day & 0xff) - (leap_day >> 8));
	word(XgMac + 25, 93 | (0xff - 93) << 8);
	assert(xg_geni_select_mac(&device, 0x0030) == XgRegister && geni.commands == 0);
	struct xg_eco_details details = xg_gauge_read_eco_details(&io);
	assert(details.first_use_yyyymmdd == 20240229 && details.ui_soh_percent == 93);
	assert(command_delays == 1 && geni.commands == 3 && geni.stops == 2);
	assert(ace6_hub_i2c_end(&device));
	restored();

	device = setup();
	assert(ace6_hub_i2c_begin(&device) == NULL);
	word(XgMac + 2, 3608);
	word(XgMac + 4, 3605);
	uint16_t qmax_mah[2] = { 0 };
	assert(xg_gauge_read_qmax(&io, qmax_mah) == XgOk);
	assert(qmax_mah[0] == 3608 && qmax_mah[1] == 3605);
	assert(command_delays == 1 && geni.commands == 3 && geni.stops == 2);
	assert(ace6_hub_i2c_end(&device));
	restored();

	device = setup();
	assert(ace6_hub_i2c_begin(&device) == NULL);
	word(XgMac + 2, 3599);
	word(XgMac + 4, 12001);
	assert(xg_gauge_read_qmax(&io, qmax_mah) == XgData);
	assert(qmax_mah[0] == 3608 && qmax_mah[1] == 3605);
	assert(ace6_hub_i2c_end(&device));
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
	assert(ace6_hub_i2c_begin(&device) && icc_active && geni.reads == 0);
	assert(ace6_hub_i2c_end(&device));
	restored();

	device = setup();
	icc_acquire_result = ACE6_RPMH_BCM_NOT_SUBMITTED;
	assert(ace6_hub_i2c_begin(&device) && !icc_active && geni.reads == 0);
	assert(ace6_hub_i2c_end(&device));
	restored();

	device = setup();
	no_clock = 11;
	assert(ace6_hub_i2c_begin(&device) && geni.reads == 0);
	assert(ace6_hub_i2c_end(&device));
	restored();

	device = setup();
	geni.protocol = GENI_SE_SPI;
	assert(ace6_hub_i2c_begin(&device) && geni.writes == 0);
	assert(ace6_hub_i2c_end(&device));
	restored();

	device = setup();
	assert(ace6_hub_i2c_begin(&device) == NULL);
	geni.dev.holds = geni.deaf = true;
	assert(xg_gauge_read_pack(&io, &sample) == XgIo);
	assert(!ace6_hub_i2c_wait_complete(&device));
	assert(geni.cancels == 1 && geni.aborts == 1 && !ace6_hub_i2c_end(&device));
	assert((gcc_votes & 0x180) == 0x180);
		assert((active_port == &sn28_hub_port ? gcc_votes : se8_votes) & (1u << active_port->bit));
	test_sc8517();
	test_sc8517_work_transitions();
	test_sc8517_start_permission();
	puts("SC8517 GENI 400 kHz, status reads, bus errors and shared clock restoration PASS");
	puts("SN28 GENI register timing, full sample and resource lifecycle PASS");
	return 0;
}
