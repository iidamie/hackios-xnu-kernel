/* SPDX-License-Identifier: MIT */
#ifndef ACE6_UFCS_BTB_ADC_H
#define ACE6_UFCS_BTB_ADC_H

#include "Ace6Adc5Therm.h"
#include "Ace6UfcsBtb.h"
#include "Ace6UsbTempAdc.h"

static inline struct ace6_ufcs_btb_sample
ace6_ufcs_btb_read(struct ace6_adc_io *io, uint64_t started_us, uint64_t deadline_us)
{
	struct ace6_ufcs_btb_sample result = { .started_ms = started_us / 1000 };
	const struct {
		uint16_t channel;
		int32_t *temperature_mc;
	} inputs[] = {
		{ ACE6_ADC_BATT_BTB, &result.battery_mc },
		{ ACE6_ADC_USB_BTB, &result.usb_mc },
		{ ACE6_ADC_MOS_BTB, &result.mos_mc },
	};
	io->deadline_us = deadline_us;
	bool complete = true;
	for (unsigned i = 0; i < sizeof(inputs) / sizeof(inputs[0]); i++) {
		uint16_t raw;
		if (ace6_adc_read_code(io, inputs[i].channel, &raw) != ACE6_ADC_OK ||
		    !ace6_adc5_therm_processed(raw, ACE6_ADC5_GEN4_FULL_SCALE, inputs[i].temperature_mc)) {
			complete = false;
			break;
		}
	}
	const uint64_t now = io->now_us();
	result.sampled_ms = now / 1000;
	result.valid = complete && now < deadline_us;
	io->deadline_us = 0;
	return result;
}

#endif
