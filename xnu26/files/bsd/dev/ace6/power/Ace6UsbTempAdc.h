/* SPDX-License-Identifier: MIT */
#ifndef ACE6_USB_TEMP_ADC_H
#define ACE6_USB_TEMP_ADC_H

#include <stdbool.h>
#include <stdint.h>

/* PLQ110 uses PMK8550 ADC5 SDAM0 slot 0 for immediate conversions.
 * Input IDs use the device-tree encoding (SID << 8 | channel). */
enum {
	ACE6_ADC_HS = 0x45, ACE6_ADC_STATUS = 0x46,
	ACE6_ADC_EOC = 0x4a, ACE6_ADC_EOC_CLR = 0x4b,
	ACE6_ADC_ERR_CLR = 0x4e, ACE6_ADC_SID = 0x4f,
	ACE6_ADC_SLOT = 0x50, ACE6_ADC_TIMER = 0x51, ACE6_ADC_DATA = 0x5c,
	ACE6_ADC_ERRORS = 0x6e, ACE6_ADC_REQUEST = 0xe5,
	ACE6_ADC_READY = 1, ACE6_ADC_DONE = 1, ACE6_ADC_FAULT = 0x80,
	ACE6_ADC_START = 1, ACE6_ADC_SAMPLE = 0x80,
	ACE6_ADC_LEFT = 0x74a, ACE6_ADC_RIGHT = 0x75e,
	ACE6_ADC_BATT_BTB = 0x744, ACE6_ADC_USB_BTB = 0x747, ACE6_ADC_MOS_BTB = 0x74b,
	ACE6_ADC_SKIN = 0x144, ACE6_ADC_CAM_FLASH = 0x145, ACE6_ADC_WLAN = 0x146,
	ACE6_ADC_PA1 = 0x147, ACE6_ADC_REAR_TOF = 0x148, ACE6_ADC_GPIO04 = 0x14b,
};

enum ace6_adc_result {
	ACE6_ADC_OK, ACE6_ADC_IO, ACE6_ADC_TIMEOUT, ACE6_ADC_CONVERSION_FAULT, ACE6_ADC_INVALID,
	ACE6_ADC_CONFIG_MISMATCH,
};

enum ace6_adc_wait_stage {
	ACE6_ADC_WAIT_READY, ACE6_ADC_WAIT_DISABLE, ACE6_ADC_WAIT_DRAIN,
	ACE6_ADC_WAIT_EOC, ACE6_ADC_WAIT_ACK,
};

enum ace6_adc_slot_state {
	ACE6_ADC_SLOT_IDLE, ACE6_ADC_SLOT_UNRESOLVED, ACE6_ADC_SLOT_CLEARING,
};

enum {
	ACE6_ADC_HS_POLLS = 150,
	ACE6_ADC_HS_POLL_US = 100,
	/* The PLQ110 Android module uses 13 jiffies at CONFIG_HZ=250. */
	ACE6_ADC_EOC_WINDOW_US = 52000,
	ACE6_ADC_EOC_WINDOWS = 10,
	ACE6_ADC_EOC_TIMEOUT_US = ACE6_ADC_EOC_WINDOW_US * ACE6_ADC_EOC_WINDOWS,
	ACE6_ADC_POLL_US = 1000,
};

struct ace6_adc_io {
	void *ctx;
	bool (*read)(void *, uint8_t, uint8_t *, unsigned);
	bool (*write)(void *, uint8_t, const uint8_t *, unsigned);
	uint64_t (*now_us)(void);
	void (*wait_us)(unsigned);
	unsigned (*irq_sequence)(void);
	void (*wait_completion)(unsigned, unsigned);
	uint64_t deadline_us; /* Optional budget for low-priority conversions. */
	enum ace6_adc_wait_stage wait_stage;
	enum ace6_adc_slot_state slot_state;
};

static inline bool
ace6_adc_write_byte(const struct ace6_adc_io *io, uint8_t reg, uint8_t value)
{
	return io->write(io->ctx, reg, &value, 1);
}

static inline enum ace6_adc_result
ace6_adc_wait_idle(const struct ace6_adc_io *io)
{
	/* The PLQ110 module bounds handshake reads, including when the
	 * sleep or the SPMI transaction takes longer than its nominal time. */
	for (unsigned poll = 0; poll < ACE6_ADC_HS_POLLS; poll++) {
		if (io->deadline_us && io->now_us() >= io->deadline_us) return ACE6_ADC_TIMEOUT;
		if (poll) io->wait_us(ACE6_ADC_HS_POLL_US);
		uint8_t hs, request;
		if (!io->read(io->ctx, ACE6_ADC_HS, &hs, 1)) return ACE6_ADC_IO;
		if (hs == ACE6_ADC_READY) {
			if (!io->read(io->ctx, ACE6_ADC_REQUEST, &request, 1)) return ACE6_ADC_IO;
			if (!request) return ACE6_ADC_OK;
		}
	}
	return ACE6_ADC_TIMEOUT;
}

/* The status-only request acknowledges just immediate slot 0. Leave the
 * thermal-monitor slots alone and confirm the acknowledgment before use. */
static inline enum ace6_adc_result
ace6_adc_clear_slot(struct ace6_adc_io *io, uint8_t eoc, uint8_t errors)
{
	if (!((eoc | errors) & 1)) return ACE6_ADC_OK;
	if ((eoc & 1) && !ace6_adc_write_byte(io, ACE6_ADC_EOC_CLR, 1)) return ACE6_ADC_IO;
	if ((errors & 1) && !ace6_adc_write_byte(io, ACE6_ADC_ERR_CLR, 1)) return ACE6_ADC_IO;
	if (!ace6_adc_write_byte(io, ACE6_ADC_SLOT, 0)) return ACE6_ADC_IO;
	/* An ambiguous request write here can only clear status. A later
	 * idle mailbox with the slot flags cleared resolves this transaction. */
	io->slot_state = ACE6_ADC_SLOT_CLEARING;
	if (!ace6_adc_write_byte(io, ACE6_ADC_REQUEST, ACE6_ADC_START)) return ACE6_ADC_IO;
	enum ace6_adc_result result = ace6_adc_wait_idle(io);
	if (result != ACE6_ADC_OK) return result;
	if (!io->read(io->ctx, ACE6_ADC_EOC, &eoc, 1) ||
	    !io->read(io->ctx, ACE6_ADC_ERRORS, &errors, 1)) return ACE6_ADC_IO;
	if ((eoc | errors) & 1) return ACE6_ADC_CONVERSION_FAULT;
	io->slot_state = ACE6_ADC_SLOT_IDLE;
	return ACE6_ADC_OK;
}

static inline enum ace6_adc_result
ace6_adc_disable_slot(struct ace6_adc_io *io)
{
	io->wait_stage = ACE6_ADC_WAIT_DISABLE;
	enum ace6_adc_result result = ace6_adc_wait_idle(io);
	if (result != ACE6_ADC_OK) return result;
	/* OnePlus adc5_gen3_shutdown() disables a selected slot with timer 0.
	 * Keep the request ambiguous until the firmware consumes that command,
	 * verify its configuration and drain any old completion before reuse.
	 * Only SDAM0 slot 0 belongs to this immediate-conversion client. */
	io->slot_state = ACE6_ADC_SLOT_UNRESOLVED;
	if (!ace6_adc_write_byte(io, ACE6_ADC_TIMER, 0) ||
	    !ace6_adc_write_byte(io, ACE6_ADC_SLOT, ACE6_ADC_SAMPLE) ||
	    !ace6_adc_write_byte(io, ACE6_ADC_REQUEST, ACE6_ADC_START)) return ACE6_ADC_IO;
	result = ace6_adc_wait_idle(io);
	if (result != ACE6_ADC_OK) return result;
	uint8_t config[2], eoc, errors;
	if (!io->read(io->ctx, ACE6_ADC_SLOT, config, sizeof(config)) ||
	    !io->read(io->ctx, ACE6_ADC_EOC, &eoc, 1) ||
	    !io->read(io->ctx, ACE6_ADC_ERRORS, &errors, 1)) return ACE6_ADC_IO;
	/* Firmware may consume PERPH_CH's request bit. The selected slot and
	 * disabled timer must still match the acknowledged command. */
	if ((config[0] & ~ACE6_ADC_SAMPLE) != 0 || config[1] != 0) return ACE6_ADC_CONFIG_MISMATCH;
	result = ace6_adc_clear_slot(io, eoc, errors);
	if (result == ACE6_ADC_OK) io->slot_state = ACE6_ADC_SLOT_IDLE;
	return result;
}

static inline enum ace6_adc_result
ace6_adc_prepare_slot(struct ace6_adc_io *io)
{
	io->wait_stage = ACE6_ADC_WAIT_READY;
	enum ace6_adc_result result = ace6_adc_wait_idle(io);
	if (result != ACE6_ADC_OK) return result;
	uint8_t eoc, errors;
	if (!io->read(io->ctx, ACE6_ADC_EOC, &eoc, 1) ||
	    !io->read(io->ctx, ACE6_ADC_ERRORS, &errors, 1)) return ACE6_ADC_IO;
	/* An unresolved conversion can still complete after HS returns idle.
	 * A status-only clear cannot produce a new result. */
	if (io->slot_state == ACE6_ADC_SLOT_UNRESOLVED && !((eoc | errors) & 1))
		return ace6_adc_disable_slot(io);
	io->wait_stage = ACE6_ADC_WAIT_DRAIN;
	result = ace6_adc_clear_slot(io, eoc, errors);
	if (result == ACE6_ADC_OK) io->slot_state = ACE6_ADC_SLOT_IDLE;
	return result;
}

static inline enum ace6_adc_result
ace6_adc_read_code(struct ace6_adc_io *io, uint16_t input, uint16_t *code)
{
	uint8_t digital;
	switch (input) {
	case ACE6_ADC_LEFT:
	case ACE6_ADC_RIGHT:
		digital = 0x24; /* Gen4 absolute calibration, decimation 340. */
		break;
	case ACE6_ADC_BATT_BTB:
	case ACE6_ADC_USB_BTB:
	case ACE6_ADC_MOS_BTB:
		digital = 0x14; /* Gen4 ratiometric calibration, decimation 340. */
		break;
	case ACE6_ADC_SKIN:
	case ACE6_ADC_CAM_FLASH:
	case ACE6_ADC_WLAN:
	case ACE6_ADC_PA1:
	case ACE6_ADC_REAR_TOF:
	case ACE6_ADC_GPIO04:
		digital = 0x18; /* Gen3 ratiometric calibration, decimation 1360. */
		break;
	default:
		return ACE6_ADC_INVALID;
	}
	enum ace6_adc_result result = ace6_adc_prepare_slot(io);
	if (result != ACE6_ADC_OK) return result;

	uint8_t config[7];
	if (!io->read(io->ctx, ACE6_ADC_SID, config, sizeof(config))) return ACE6_ADC_IO;
	config[0] = input >> 8;
	config[1] = ACE6_ADC_SAMPLE;
	config[2] = 1; /* Immediate timer. */
	config[3] = (config[3] & ~0x3c) | digital;
	config[4] = (config[4] & ~0x07) | 0x80; /* Fast average with one sample. */
	config[5] = input & 0xff;
	config[6] = (config[6] & ~0x0f) | 0x02; /* 200 µs hardware settling. */
	if (!io->write(io->ctx, ACE6_ADC_SID, config, sizeof(config))) return ACE6_ADC_IO;
	/* Check both SPMI data words before starting a conversion. A successful
	 * bus transaction alone does not qualify the selected sensor. */
	uint8_t readback[sizeof(config)];
	if (!io->read(io->ctx, ACE6_ADC_SID, readback, sizeof(readback))) return ACE6_ADC_IO;
	for (unsigned i = 0; i < sizeof(config); i++) {
		if (readback[i] != config[i]) return ACE6_ADC_CONFIG_MISMATCH;
	}
	if (io->deadline_us && io->now_us() >= io->deadline_us) return ACE6_ADC_TIMEOUT;
	io->slot_state = ACE6_ADC_SLOT_UNRESOLVED;
	if (!ace6_adc_write_byte(io, ACE6_ADC_REQUEST, ACE6_ADC_START)) return ACE6_ADC_IO;

	io->wait_stage = ACE6_ADC_WAIT_EOC;
	const uint64_t start = io->now_us();
	for (;;) {
		/* Sample the notification sequence before reading the slot. An IRQ
		 * arriving between those reads and wait registration must wake us. */
		const unsigned irq = io->irq_sequence ? io->irq_sequence() : 0;
		uint8_t status, eoc, errors;
		if (!io->read(io->ctx, ACE6_ADC_STATUS, &status, 1) ||
		    !io->read(io->ctx, ACE6_ADC_EOC, &eoc, 1) ||
		    !io->read(io->ctx, ACE6_ADC_ERRORS, &errors, 1)) return ACE6_ADC_IO;
		if ((errors & 1) || ((status & ACE6_ADC_FAULT) && !errors)) {
			if (errors & 1) {
				io->wait_stage = ACE6_ADC_WAIT_ACK;
				result = ace6_adc_clear_slot(io, eoc, errors);
				if (result != ACE6_ADC_OK) return result;
			}
			return ACE6_ADC_CONVERSION_FAULT;
		}
		/* The stock polling path uses the immediate slot's latched EOC.
		 * STATUS1.EOC is checked by its interrupt handler, not by the poll. */
		if (eoc & 1) {
			uint8_t data[2];
			bool read = io->read(io->ctx, ACE6_ADC_DATA, data, sizeof(data));
			io->wait_stage = ACE6_ADC_WAIT_ACK;
			result = ace6_adc_clear_slot(io, eoc, errors);
			if (result != ACE6_ADC_OK) return result;
			if (!read) return ACE6_ADC_IO;
			*code = (uint16_t)data[0] | (uint16_t)data[1] << 8;
			return ACE6_ADC_OK;
		}
		/* Poll after every wait, including the last. An early or unrelated
		 * IRQ cannot move the next polling deadline or qualify a sample. */
		const uint64_t now = io->now_us();
		const uint64_t elapsed = now - start;
		if (elapsed >= ACE6_ADC_EOC_TIMEOUT_US) return ACE6_ADC_TIMEOUT;
		unsigned interval = ACE6_ADC_EOC_WINDOW_US - elapsed % ACE6_ADC_EOC_WINDOW_US;
		if (io->deadline_us) {
			if (now >= io->deadline_us) return ACE6_ADC_TIMEOUT;
			const uint64_t remaining = io->deadline_us - now;
			if (remaining < interval) interval = (unsigned)remaining;
		}
		if (io->wait_completion) io->wait_completion(interval, irq);
		else io->wait_us(interval < ACE6_ADC_POLL_US ? interval : ACE6_ADC_POLL_US);
	}
}

#endif
