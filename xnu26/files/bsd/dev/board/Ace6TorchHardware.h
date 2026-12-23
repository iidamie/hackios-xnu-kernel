#ifndef ACE6_TORCH_HARDWARE_H
#define ACE6_TORCH_HARDWARE_H

#include <stdbool.h>
#include <stdint.h>

enum {
	TORCH_TYPE = 0x04, TORCH_STATUS1 = 0x06, TORCH_STATUS2 = 0x07,
	TORCH_RT = 0x10, TORCH_TIMER = 0x3e, TORCH_CURRENT = 0x42,
	TORCH_MODULE = 0x46, TORCH_RESOLUTION = 0x49, TORCH_STROBE = 0x4a,
	TORCH_CHANNELS = 0x4e, TORCH_MODULE_ON = 0x80,
	TORCH_CHANNEL_MASK = 0x09, TORCH_ALL_CHANNELS = 0x0f,
	TORCH_MAX_LEVEL = 1000,
	TORCH_STEP_UA = 12500, TORCH_MAX_TOTAL_UA = 200000,
};

static const uint8_t torch_channels[] = { 0, 3 };

struct torch_io {
	bool (*read)(uint8_t reg, uint8_t *value);
	bool (*write)(uint8_t reg, uint8_t value);
};

struct torch_hardware {
	bool claimed;
	uint8_t timers[2];
	uint8_t currents[2];
	uint8_t resolution;
};

static inline bool
torch_module_healthy(const struct torch_io *io)
{
	uint8_t irq, status1, status2;
	return io->read(TORCH_RT, &irq) && (irq & 0x01) == 0 &&
	       io->read(TORCH_STATUS1, &status1) && status1 == 0 &&
	       io->read(TORCH_STATUS2, &status2) && (status2 & 0x31) == 0;
}

static inline uint8_t
torch_current_code(uint32_t level)
{
	const unsigned step = 2 * TORCH_STEP_UA * TORCH_MAX_LEVEL;
	unsigned steps = (level * TORCH_MAX_TOTAL_UA + step / 2) / step;
	return steps == 0 ? 0 : (uint8_t)(steps - 1);
}

static inline bool
torch_update(const struct torch_io *io, uint8_t reg, uint8_t mask, uint8_t value)
{
	uint8_t old, readback;
	if (!io->read(reg, &old)) {
		return false;
	}
	uint8_t next = (old & ~mask) | (value & mask);
	return next == old || (io->write(reg, next) && io->read(reg, &readback) &&
	       (readback & mask) == (value & mask));
}

static inline bool
torch_set_current(const struct torch_io *io, uint8_t code)
{
	for (unsigned index = 0; index < sizeof(torch_channels); index++) {
		if (!torch_update(io, TORCH_CURRENT + torch_channels[index], 0x7f, code)) {
			return false;
		}
	}
	return true;
}

static inline bool
torch_hardware_off(const struct torch_io *io, struct torch_hardware *hardware)
{
	if (!hardware->claimed) {
		return true;
	}
	bool channels_off = torch_update(io, TORCH_CHANNELS, TORCH_CHANNEL_MASK, 0);
	bool module_off = torch_update(io, TORCH_MODULE, TORCH_MODULE_ON, 0);
	if (!channels_off || !module_off) {
		return false;
	}
	bool restored = torch_update(io, TORCH_RESOLUTION, TORCH_CHANNEL_MASK, hardware->resolution);
	for (unsigned index = 0; index < sizeof(torch_channels); index++) {
		unsigned channel = torch_channels[index];
		restored &= torch_update(io, TORCH_CURRENT + channel, 0x7f, hardware->currents[index]);
		restored &= torch_update(io, TORCH_TIMER + channel, 0x80, hardware->timers[index]);
	}
	hardware->claimed = !restored;
	return restored;
}

static inline bool
torch_hardware_on(const struct torch_io *io, struct torch_hardware *hardware, uint8_t code)
{
	uint8_t enabled, channels;
	if (hardware->claimed || !torch_module_healthy(io) ||
	    !io->read(TORCH_MODULE, &enabled) || (enabled & TORCH_MODULE_ON) ||
	    !io->read(TORCH_CHANNELS, &channels) || (channels & TORCH_ALL_CHANNELS) ||
	    !io->read(TORCH_RESOLUTION, &hardware->resolution)) {
		return false;
	}
	for (unsigned index = 0; index < sizeof(torch_channels); index++) {
		unsigned channel = torch_channels[index];
		uint8_t strobe;
		if (!io->read(TORCH_STROBE + channel, &strobe) || (strobe & 0x74) ||
		    !io->read(TORCH_TIMER + channel, &hardware->timers[index]) ||
		    !io->read(TORCH_CURRENT + channel, &hardware->currents[index])) {
			return false;
		}
	}
	hardware->claimed = true;
	for (unsigned index = 0; index < sizeof(torch_channels); index++) {
		if (!torch_update(io, TORCH_TIMER + torch_channels[index], 0x80, 0)) {
			return false;
		}
	}
	return torch_update(io, TORCH_RESOLUTION, TORCH_CHANNEL_MASK, 0) &&
	       torch_set_current(io, code) &&
	       torch_update(io, TORCH_MODULE, TORCH_MODULE_ON, TORCH_MODULE_ON) &&
	       torch_update(io, TORCH_CHANNELS, TORCH_CHANNEL_MASK, TORCH_CHANNEL_MASK);
}

#endif
