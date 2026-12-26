/* SPDX-License-Identifier: MIT */
#ifndef ACE6_SN28_GENI_H
#define ACE6_SN28_GENI_H

#include <sys/ace6_rpmh.h>
#include "Sn28Read.h"
#include "geni_i2c.h"
#include "qcom_cc.h"

/* PLQ110 live FDT: qupv3_hub_i2c1, with GCC S1, core and the shared AHB gate. */
#define SN28_GENI_BASE     0x984000u
#define SN28_GCC_BASE      0x100000u
#define SN28_GCC_VOTE      0x52008u
#define SN28_GCC_AHB       0x23000u
#define SN28_GCC_CORE      0x23004u
#define SN28_GCC_SE        0x17020u
#define SN28_GCC_SE_RCG    0x17024u
#define SN28_GCC_BYTES     (SN28_GCC_VOTE + sizeof(uint32_t))
#define SN28_IO_STATUS     0x908u
#define SN28_SE_ACTIVE     ((1u << 12) | 1u)
#define SN28_CLOCK_VOTES   ((1u << 7) | (1u << 8) | (1u << 11))
#define SN28_PIN_CFG_MASK  0x3ffu
#define SN28_PIN_I2C       ((1u << 2) | 3u) /* mux 1, 2 mA, pull up, hardware owns OE */
enum { SN28_GENI_IDLE_WAIT_US = 5000, SN28_GENI_IDLE_POLL_US = 10 };

struct xg_geni {
	struct hakios_cc gcc;
	struct hakios_cc_journal clocks;
	struct hakios_geni_i2c i2c;
	vm_offset_t pins[2];
	uint32_t pin_cfg[2], votes_before;
	bool pins_owned, icc_owned;
};

static inline bool
xg_geni_icc(struct xg_geni *geni, bool acquire)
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
	enum ace6_rpmh_bcm_result result = ace6_rpmh_bcm_batch(ACE6_RPMH_CLIENT_SN28,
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
xg_geni_wait_complete(struct xg_geni *geni)
{
	const struct hakios_geni_se *se = &geni->i2c.se;
	for (unsigned waited = 0;; waited += SN28_GENI_IDLE_POLL_US) {
		if (!(hakios_geni_se_rd(se, GENI_SE_STATUS) & SN28_SE_ACTIVE)) return true;
		if (waited == SN28_GENI_IDLE_WAIT_US) return false;
		spin_us(SN28_GENI_IDLE_POLL_US);
	}
}

static inline const char *
xg_geni_begin(struct xg_geni *geni)
{
	const struct hakios_cc *gcc = &geni->gcc;
	struct hakios_cc_rcg current;
	if (!xg_geni_icc(geni, true)) return "I2C hub interconnect vote failed";
	geni->votes_before = rd(gcc->base + SN28_GCC_VOTE);
	if (geni->votes_before == UINT32_MAX) return "GCC vote register inaccessible";

	/* gcc-sun.c: S1 is sourced only by the 19.2 MHz XO. Keep a matching RCG intact. */
	uint32_t clock_khz = hakios_cc_rcg_get(gcc, SN28_GCC_SE_RCG, 0, 19200, &current);
	if ((clock_khz != 19200 || current.source != 0) &&
	    !hakios_cc_rcg_set(&geni->clocks, gcc, SN28_GCC_SE_RCG,
	    &(struct hakios_cc_rcg){ .source = 0, .halves = 2 }, 0, "gauge I2C XO")) {
		return "S1 clock source update failed";
	}
	if (!hakios_cc_vote_on(&geni->clocks, gcc, SN28_GCC_VOTE, 8, SN28_GCC_CORE, "I2C hub core") ||
	    !hakios_cc_vote_on(&geni->clocks, gcc, SN28_GCC_VOTE, 7, 0, "I2C hub AHB") ||
	    !hakios_cc_vote_on(&geni->clocks, gcc, SN28_GCC_VOTE, 11, SN28_GCC_SE, "I2C hub S1")) {
		return "I2C hub clock vote failed";
	}
	uint32_t ahb = rd(gcc->base + SN28_GCC_AHB);
	if (ahb == UINT32_MAX || !hakios_cc_cbcr_ready(ahb)) return "I2C hub AHB not ready";
	for (unsigned pin = 0; pin < 2; pin++) {
		geni->pin_cfg[pin] = rd(geni->pins[pin]);
		uint32_t cfg = geni->pin_cfg[pin];
		unsigned mux = (cfg >> 2) & 15;
		if ((cfg & 0x1800u) || mux > 1 || (mux == 0 && (cfg & (1u << 9)))) {
			return "gauge pins are already in use or inaccessible";
		}
	}
	const char *error = hakios_geni_i2c_setup(&geni->i2c, 100000);
	if (error) return error;
	geni->pins_owned = true;
	for (unsigned pin = 0; pin < 2; pin++) {
		uint32_t cfg = (geni->pin_cfg[pin] & ~SN28_PIN_CFG_MASK) | SN28_PIN_I2C;
		if (cfg != geni->pin_cfg[pin]) wr(geni->pins[pin], cfg);
		if (rd(geni->pins[pin]) != cfg) return "gauge mux readback failed";
	}
	/* Allow the GENI outputs to settle as on stock resume. The controller
	 * reports protocol and arbitration errors during the transfer. A sampled
	 * pin level alone does not establish that setup failed. */
	spin_us(10);
	return NULL;
}

static inline bool
xg_geni_end(struct xg_geni *geni)
{
	const struct hakios_geni_se *se = &geni->i2c.se;
	if (se->saved && (hakios_geni_se_rd(se, GENI_SE_STATUS) & SN28_SE_ACTIVE)) {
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
		restored &= ((rd(geni->gcc.base + SN28_GCC_VOTE) ^ geni->votes_before) & SN28_CLOCK_VOTES) == 0;
	}
	if (geni->icc_owned) restored &= xg_geni_icc(geni, false);
	return restored;
}

static inline enum xg_result
xg_geni_read(void *ctx, unsigned reg, uint8_t *data, unsigned count)
{
	struct xg_geni *geni = ctx;
	return hakios_geni_i2c_read_reg(&geni->i2c, XgAddress, (uint8_t)reg, data, count) ? XgIo : XgOk;
}

static inline enum xg_result
xg_geni_select_mac(void *ctx, uint16_t selector)
{
	struct xg_geni *geni = ctx;
	if (selector != XgDaStatus1 && selector != XgItStatus3 && selector != XgOplusData) return XgRegister;
	const uint8_t command[] = { selector & 0xff, selector >> 8 };
	return hakios_geni_i2c_write_reg(&geni->i2c, XgAddress, XgMac, command, sizeof(command)) ? XgIo : XgOk;
}

#endif
