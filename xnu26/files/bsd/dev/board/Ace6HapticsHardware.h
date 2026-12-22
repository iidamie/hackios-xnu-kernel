/* PLQ110 direct drive, based on OnePlus qcom-hv-haptics.c (HAP530_HV). */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { HAP_CFG, HAP_PTN, HAP_BOOST, HAP_BLOCKS };
enum { HAP_APID_MAP_BYTES = 0x1000 };

static bool
hap_apid_count_valid(unsigned count)
{
	/* The Ace 6 v7 APID table occupies core offsets 0x2000–0x2fff. */
	return count != 0 && count <= HAP_APID_MAP_BYTES / sizeof(uint32_t);
}

enum {
	HAP_REV = 0x00, HAP_MAJOR = 5,
	HAP_HPWR = 0x0b, HAP_HPWR_MASK = 3, HAP_OFF = 0, HAP_READY = 3,
	HAP_FAULT = 0x0c, HAP_HW_CONFIG = 0x0d, HAP_HV = 0x02,
	HAP_ENABLE = 0x46, HAP_ENABLED = 0x80, HAP_VMAX = 0x48,
	HAP_DRIVE = 0x49, HAP_TRIGGER = 0x4b, HAP_IGNORE_SWR = 0x10,
	HAP_PLAY = 0x4c, HAP_PLAYING = 0x80, HAP_BRAKE = 0x08, HAP_DIRECT = 1,
	HAP_BRAKE_MODE = 0x50, HAP_PERIOD = 0x5c, HAP_CAL = 0x72,
	HAP_AUTORES = 0x63, HAP_CLEAR = 0x66, HAP_CLEAR_MASK = 0x17,
	HAP_HEADROOM = 0x67, HAP_FORCE_READY = 0x68, HAP_ZX_SYNC = 0x6f,
	HAP_AMPLITUDE = 0x26, HAP_CL_VDRIVE = 0x4a, HAP_BRAKE_SAMPLES = 0x70,
	HAP_BOOST_FOLLOW = 0x41, HAP_BOOST_FOLLOW_HW = 0x80, HAP_BOOST_ENABLE = 0x46,
	HAP_PERIOD_US = 5880, /* PLQ110 DT 5882 us, rounded down to 5-us hardware steps. */
	HAP_VMAX_MV = 1260, HAP_VMAX_STEP_MV = 50,
	HAP_DEBOUNCE_US = 500, HAP_BRAKE_CYCLES = 3,
};

struct hap_io {
	bool (*read)(unsigned block, uint8_t reg, uint8_t *data, unsigned count);
	bool (*write)(unsigned block, uint8_t reg, const uint8_t *data, unsigned count);
	void (*delay)(unsigned usec);
};

struct hap_setting {
	uint8_t block, reg, count, mask;
	uint8_t value[8];
};

/* For single-byte settings, preserve the register's unrelated fields. */
static const struct hap_setting hap_settings[] = {
	{ HAP_CFG, HAP_TRIGGER, 1, HAP_IGNORE_SWR, { HAP_IGNORE_SWR } },
	{ HAP_CFG, HAP_AUTORES, 1, 0x80, { 0 } },
	{ HAP_CFG, HAP_DRIVE, 1, 0x13, { 1 } },                     /* sine, two's complement */
	{ HAP_CFG, HAP_BRAKE_MODE, 1, 0xcf, { 1 } },                /* open-loop sine brake */
	{ HAP_PTN, HAP_BRAKE_SAMPLES, 8, 0xff, { 0xff, 0x3f, 0x1f } },
	{ HAP_CFG, HAP_CAL, 1, 0x0c, { 0x04 } },                   /* automatic RC clock calibration */
	{ HAP_CFG, HAP_PERIOD, 2, 0x0f, { (HAP_PERIOD_US / 5) >> 8, (HAP_PERIOD_US / 5) & 0xff } },
	{ HAP_CFG, HAP_HEADROOM, 1, 0x7f, { 500 / 50 } },           /* vendor headroom at this VMAX */
	{ HAP_PTN, HAP_CL_VDRIVE, 1, 0x80, { 0 } },
	{ HAP_CFG, HAP_VMAX, 1, 0xff, { HAP_VMAX_MV / HAP_VMAX_STEP_MV } },
	{ HAP_PTN, HAP_AMPLITUDE, 1, 0xff, { 0 } },
	{ HAP_CFG, HAP_ENABLE, 1, HAP_ENABLED, { HAP_ENABLED } },
};

#define HAP_SETTINGS (sizeof(hap_settings) / sizeof(hap_settings[0]))

struct hap_motor {
	uint8_t saved[HAP_SETTINGS][8];
	unsigned touched;
	uint8_t saved_play;
	bool owns_play;
};

static bool
hap_put(const struct hap_io *io, unsigned block, uint8_t reg, uint8_t value)
{
	return io->write(block, reg, &value, 1);
}

static bool
hap_hpwr(const struct hap_io *io, uint8_t wanted, unsigned attempts, unsigned interval)
{
	for (unsigned i = 0; i < attempts; i++) {
		uint8_t status;
		if (!io->read(HAP_CFG, HAP_HPWR, &status, 1)) {
			return false;
		}
		if ((status & HAP_HPWR_MASK) == wanted) {
			return true;
		}
		io->delay(interval);
	}
	return false;
}

static bool
hap_fault_free(const struct hap_io *io, uint8_t *fault)
{
	return io->read(HAP_CFG, HAP_FAULT, fault, 1) && *fault == 0;
}

static bool
hap_probe(const struct hap_io *io, uint8_t revision[HAP_BLOCKS][2])
{
	uint8_t hv;
	for (unsigned i = 0; i < HAP_BLOCKS; i++) {
		if (!io->read(i, HAP_REV, revision[i], 2)) {
			return false;
		}
	}
	return revision[HAP_CFG][1] == HAP_MAJOR && revision[HAP_PTN][1] == HAP_MAJOR &&
	       io->read(HAP_CFG, HAP_HW_CONFIG, &hv, 1) && (hv & HAP_HV) != 0;
}

/* HAP530 uses the hardware boost path. Reject a boost held on by firmware. */
static bool
hap_claimable(const struct hap_io *io, uint8_t *play)
{
	uint8_t follow, boost, force;
	return io->read(HAP_CFG, HAP_PLAY, play, 1) && (*play & HAP_PLAYING) == 0 &&
	       hap_hpwr(io, HAP_OFF, 1, 0) &&
	       io->read(HAP_BOOST, HAP_BOOST_FOLLOW, &follow, 1) &&
	       io->read(HAP_BOOST, HAP_BOOST_ENABLE, &boost, 1) &&
	       io->read(HAP_CFG, HAP_FORCE_READY, &force, 1) && (force & 3) == 0 &&
	       ((boost & HAP_ENABLED) == 0 || (follow & HAP_BOOST_FOLLOW_HW) != 0);
}

static bool
hap_start(const struct hap_io *io, struct hap_motor *m, uint8_t amplitude, uint8_t *fault)
{
	if (!hap_claimable(io, &m->saved_play)) {
		return false;
	}
	for (unsigned i = 0; i < HAP_SETTINGS; i++) {
		const struct hap_setting *s = &hap_settings[i];
		if (!io->read(s->block, s->reg, m->saved[i], s->count)) {
			return false;
		}
	}
	for (unsigned i = 0; i < HAP_SETTINGS; i++) {
		const struct hap_setting *s = &hap_settings[i];
		uint8_t value[8], observed[8];
		for (unsigned b = 0; b < s->count; b++) {
			value[b] = s->value[b];
		}
		value[0] = (m->saved[i][0] & ~s->mask) | (value[0] & s->mask);
		if (s->reg == HAP_ENABLE) {
			io->delay(HAP_DEBOUNCE_US);
		}
		m->touched = i + 1;            /* a failed transfer can have reached the PMIC */
		if (!io->write(s->block, s->reg, value, s->count) ||
		    !io->read(s->block, s->reg, observed, s->count)) {
			return false;
		}
		for (unsigned b = 0; b < s->count; b++) {
			if (observed[b] != value[b]) {
				return false;
			}
		}
		if (s->reg == HAP_TRIGGER && !hap_hpwr(io, HAP_OFF, 10, 1000)) {
			return false;
		}
		if (s->reg == HAP_VMAX) {
			if (!hap_hpwr(io, HAP_OFF, 10, 1000)) {
				return false;
			}
			io->delay(HAP_DEBOUNCE_US);
		}
	}
	if (!hap_put(io, HAP_CFG, HAP_CLEAR, HAP_CLEAR_MASK) ||
	    !hap_fault_free(io, fault) || !hap_put(io, HAP_PTN, HAP_AMPLITUDE, amplitude)) {
		return false;
	}
	m->owns_play = true;
	return hap_put(io, HAP_CFG, HAP_PLAY, HAP_PLAYING | HAP_BRAKE | HAP_DIRECT) &&
	       hap_hpwr(io, HAP_READY, 10, 1000) && hap_fault_free(io, fault);
}

/* STOP keeps BRAKE_EN set until the vendor's braking interval has elapsed. */
static bool
hap_stop(const struct hap_io *io, struct hap_motor *m, bool *clean_stop)
{
	if (m->owns_play) {
		uint8_t play;
		bool stopped = hap_put(io, HAP_CFG, HAP_PLAY, HAP_BRAKE | HAP_DIRECT);
		io->delay(HAP_PERIOD_US / 2);
		stopped = stopped && hap_hpwr(io, HAP_OFF, 2 * (HAP_BRAKE_CYCLES + 1) + 1, HAP_PERIOD_US / 2);
		if (!stopped) {
			*clean_stop = false;
			/* Recover the module only after SWR_IGNORE was asserted and verified. */
			if (!hap_put(io, HAP_CFG, HAP_ENABLE, 0) ||
			    !hap_put(io, HAP_CFG, HAP_PLAY, m->saved_play) ||
			    !hap_hpwr(io, HAP_OFF, 10, 1000)) {
				return false;
			}
		}
		io->delay(HAP_DEBOUNCE_US);
		if (!hap_put(io, HAP_CFG, HAP_PLAY, m->saved_play) ||
		    !io->read(HAP_CFG, HAP_PLAY, &play, 1) || (play & HAP_PLAYING) != 0) {
			return false;
		}
		m->owns_play = false;
	}
	while (m->touched != 0) {
		unsigned i = m->touched - 1;
		const struct hap_setting *s = &hap_settings[i];
		uint8_t observed[8];
		if (s->reg == HAP_ENABLE && (m->saved[i][0] & HAP_ENABLED) != 0) {
			io->delay(HAP_DEBOUNCE_US);
		}
		if (!io->write(s->block, s->reg, m->saved[i], s->count) ||
		    !io->read(s->block, s->reg, observed, s->count)) {
			return false;
		}
		for (unsigned b = 0; b < s->count; b++) {
			if (observed[b] != m->saved[i][b]) {
				return false;
			}
		}
		m->touched--;
	}
	return true;
}
