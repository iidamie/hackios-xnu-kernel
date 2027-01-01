/* SPDX-License-Identifier: MIT */
#ifndef ACE6_HUB_I2C_H
#define ACE6_HUB_I2C_H

#include <sys/ace6_rpmh.h>
#include "geni_i2c.h"
#include "qcom_cc.h"

/* Sun hub gates shared by PLQ110's hardware I2C controllers. */
#define ACE6_HUB_GCC_BASE  0x100000u
#define ACE6_HUB_GCC_VOTE  0x52008u
#define ACE6_HUB_GCC_AHB   0x23000u
#define ACE6_HUB_GCC_CORE  0x23004u
#define ACE6_HUB_GCC_BYTES (0x52010u + sizeof(uint32_t))
#define ACE6_HUB_SE_ACTIVE ((1u << 12) | 1u)
#define ACE6_HUB_PIN_CFG_MASK 0x3ffu
#define ACE6_HUB_PIN_I2C ((1u << 2) | 3u) /* mux 1, 2 mA, pull up, hardware owns OE */
#define ACE6_HUB_PIN_EGPIO_PRESENT (1u << 11)
#define ACE6_HUB_PIN_EGPIO_AP_OWNED (1u << 12)
enum { ACE6_HUB_IDLE_WAIT_US = 5000, ACE6_HUB_IDLE_POLL_US = 10 };

struct ace6_hub_port {
	uint32_t vote, branch, rcg, frequency;
	unsigned bit;
};

struct ace6_hub_i2c {
	struct hakios_cc gcc;
	struct hakios_cc_journal clocks;
	struct hakios_geni_i2c i2c;
	vm_offset_t pins[2];
	const struct ace6_hub_port *port;
	uint32_t pin_cfg[2], shared_before, se_before;
	bool pins_owned, icc_owned;
};

static inline bool
ace6_hub_i2c_icc(struct ace6_hub_i2c *geni, bool acquire)
{
	/* Sun FDT: qup-core is QUP0 (vote_scale=1), qup-config crosses CN0 and CN1.
	 * Linux's GENI_DEFAULT_BW is 1 kB/s avg/peak. QUP0 takes the minimum nonzero
	 * vote at that rate. CN1 uses a 4-byte endpoint and the default BCM scale. */
	uint32_t cn1 = acquire ? ace6_rpmh_bcm_kbps("CN1", 1, 4) : 0;
	if (acquire && !cn1) return false;
	const struct ace6_rpmh_bcm_vote votes[] = {
		{ .name = "QUP0", .x = acquire, .y = acquire },
		{ .name = "CN0", .keepalive_mask = 1 },
		{ .name = "CN1", .x = cn1, .y = cn1 },
	};
	enum ace6_rpmh_bcm_result result = ace6_rpmh_bcm_batch(ACE6_RPMH_CLIENT_POWER_I2C,
	    votes, sizeof(votes) / sizeof(votes[0]));
	if (acquire) geni->icc_owned = result != ACE6_RPMH_BCM_NOT_SUBMITTED;
	else if (result == ACE6_RPMH_BCM_COMPLETED) geni->icc_owned = false;
	return result == ACE6_RPMH_BCM_COMPLETED;
}

/* CMD_DONE reports the transfer result before the hub necessarily releases
 * its sequencer. Wait for the sequencer to finish before restoring the engine,
 * matching the completion ordering used by the stock GENI driver. The line
 * sample belongs to the restored pin state and is not a precondition here. */
static inline bool
ace6_hub_i2c_wait_complete(struct ace6_hub_i2c *geni)
{
	const struct hakios_geni_se *se = &geni->i2c.se;
	for (unsigned waited = 0;; waited += ACE6_HUB_IDLE_POLL_US) {
		if (!(hakios_geni_se_rd(se, GENI_SE_STATUS) & ACE6_HUB_SE_ACTIVE)) return true;
		if (waited == ACE6_HUB_IDLE_WAIT_US) return false;
		spin_us(ACE6_HUB_IDLE_POLL_US);
	}
}

static inline const char *
ace6_hub_i2c_begin(struct ace6_hub_i2c *geni)
{
	const struct hakios_cc *gcc = &geni->gcc;
	struct hakios_cc_rcg current;
	if (!ace6_hub_i2c_icc(geni, true)) return "I2C hub interconnect vote failed";
	geni->shared_before = rd(gcc->base + ACE6_HUB_GCC_VOTE);
	geni->se_before = rd(gcc->base + geni->port->vote);
	if (geni->shared_before == UINT32_MAX || geni->se_before == UINT32_MAX) return "GCC vote register inaccessible";

	/* gcc-sun.c: S1 and S8 use the 19.2 MHz XO. Keep a matching RCG intact. */
	uint32_t clock_khz = hakios_cc_rcg_get(gcc, geni->port->rcg, 0, 19200, &current);
	if ((clock_khz != 19200 || current.source != 0) &&
	    !hakios_cc_rcg_set(&geni->clocks, gcc, geni->port->rcg,
	    &(struct hakios_cc_rcg){ .source = 0, .halves = 2 }, 0, "I2C hub engine XO")) {
		return "I2C hub clock source update failed";
	}
	if (!hakios_cc_vote_on(&geni->clocks, gcc, ACE6_HUB_GCC_VOTE, 8, ACE6_HUB_GCC_CORE, "I2C hub core") ||
	    !hakios_cc_vote_on(&geni->clocks, gcc, ACE6_HUB_GCC_VOTE, 7, 0, "I2C hub AHB") ||
	    !hakios_cc_vote_on(&geni->clocks, gcc, geni->port->vote, geni->port->bit,
	    geni->port->branch, geni->i2c.se.name)) {
		return "I2C hub clock vote failed";
	}
	uint32_t ahb = rd(gcc->base + ACE6_HUB_GCC_AHB);
	if (ahb == UINT32_MAX || !hakios_cc_cbcr_ready(ahb)) return "I2C hub AHB not ready";
	for (unsigned pin = 0; pin < 2; pin++) {
		geni->pin_cfg[pin] = rd(geni->pins[pin]);
		uint32_t cfg = geni->pin_cfg[pin];
		unsigned mux = (cfg >> 2) & 15;
		if (cfg == UINT32_MAX) return "I2C hub pin register inaccessible";
		/* Sun TLMM marks eGPIO-capable pins separately from AP ownership.
		 * Stock pinctrl sets the ownership bit for ordinary GPIO/GENI.
		 * Preserve both bits and leave pins routed to eGPIO untouched. */
		uint32_t ownership = cfg & (ACE6_HUB_PIN_EGPIO_PRESENT | ACE6_HUB_PIN_EGPIO_AP_OWNED);
		if (ownership == ACE6_HUB_PIN_EGPIO_PRESENT || ownership == ACE6_HUB_PIN_EGPIO_AP_OWNED)
			return "I2C hub pin is not AP-owned";
		if (mux > 1 || (mux == 0 && (cfg & (1u << 9)))) return "I2C hub pin has a conflicting function";
	}
	const char *error = hakios_geni_i2c_setup(&geni->i2c, geni->port->frequency);
	if (error) return error;
	geni->pins_owned = true;
	for (unsigned pin = 0; pin < 2; pin++) {
		uint32_t cfg = (geni->pin_cfg[pin] & ~ACE6_HUB_PIN_CFG_MASK) | ACE6_HUB_PIN_I2C;
		if (cfg != geni->pin_cfg[pin]) wr(geni->pins[pin], cfg);
		if (rd(geni->pins[pin]) != cfg) return "I2C hub mux readback failed";
	}
	/* Allow the GENI outputs to settle as on stock resume. The controller
	 * reports protocol and arbitration errors during the transfer. A sampled
	 * pin level alone does not establish that setup failed. */
	spin_us(10);
	return NULL;
}

static inline bool
ace6_hub_i2c_end(struct ace6_hub_i2c *geni)
{
	const struct hakios_geni_se *se = &geni->i2c.se;
	if (se->saved && (hakios_geni_se_rd(se, GENI_SE_STATUS) & ACE6_HUB_SE_ACTIVE)) {
		return false;
	}
	bool restored = true;
	if (geni->pins_owned) {
		for (unsigned pin = 0; pin < 2; pin++) {
			if (rd(geni->pins[pin]) != geni->pin_cfg[pin]) wr(geni->pins[pin], geni->pin_cfg[pin]);
			restored &= rd(geni->pins[pin]) == geni->pin_cfg[pin];
		}
		geni->pins_owned = !restored;
	}
	if (se->saved) {
		hakios_geni_i2c_release(&geni->i2c);
		restored &= hakios_geni_se_rd(se, GENI_I2C_SCL_COUNTERS) == geni->i2c.found_scl;
	}
	if (geni->clocks.count) {
		restored &= hakios_cc_undo(&geni->clocks) == 0;
		restored &= ((rd(geni->gcc.base + ACE6_HUB_GCC_VOTE) ^ geni->shared_before) & ((1u << 7) | (1u << 8))) == 0;
		restored &= ((rd(geni->gcc.base + geni->port->vote) ^ geni->se_before) & (1u << geni->port->bit)) == 0;
	}
	if (geni->icc_owned) restored &= ace6_hub_i2c_icc(geni, false);
	return restored;
}

#endif
