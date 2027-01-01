/* SPDX-License-Identifier: MIT */
#ifndef ACE6_BOARD_THERMALS_H
#define ACE6_BOARD_THERMALS_H

#include "Ace6Adc5Therm.h"
#include "Ace6PmicGpio.h"
#include "Ace6UsbTempAdc.h"
#include "ace6_usbtemp.h"

enum { ACE6_BOARD_THERMALS_INTERVAL_US = 5000000 };

static inline bool
ace6_board_thermals_gpio04_ready(const uint8_t id[2], const uint8_t config[7])
{
	/* Stock PM8550 GPIO4 leaves the digital path disabled with its
	 * boot register state. The ADC has its own analog pull-up. */
	return id[0] == ACE6_PMIC_GPIO_TYPE_GPIO && id[1] == ACE6_PMIC_GPIO_SUBTYPE_LV_VIN2 &&
	    config[0] == ACE6_PMIC_GPIO_INPUT && config[2] == ACE6_PMIC_GPIO_PULL_DOWN &&
	    config[3] == 0 && config[4] == 0 && config[6] == 0;
}

static inline struct ace6_board_thermals
ace6_board_thermals_read(struct ace6_adc_io *io, uint64_t deadline_us)
{
	static const uint16_t inputs[] = {
		ACE6_ADC_SKIN, ACE6_ADC_CAM_FLASH, ACE6_ADC_WLAN,
		ACE6_ADC_PA1, ACE6_ADC_REAR_TOF, ACE6_ADC_GPIO04,
	};
	struct ace6_board_thermals result = { 0 };
	int32_t *const readings[] = {
		&result.skin, &result.cam_flash, &result.wlan,
		&result.pa1, &result.rear_tof, &result.gpio04,
	};
	io->deadline_us = deadline_us;
	bool complete = true;
	for (unsigned i = 0; i < sizeof(inputs) / sizeof(inputs[0]); i++) {
		uint16_t raw;
		if (ace6_adc_read_code(io, inputs[i], &raw) != ACE6_ADC_OK ||
		    !ace6_adc5_therm_processed(raw, ACE6_ADC5_GEN3_FULL_SCALE, readings[i])) {
			complete = false;
			break;
		}
	}
	result.sampled_us = io->now_us();
	result.valid = complete && result.sampled_us < deadline_us;
	io->deadline_us = 0;
	return result.valid ? result : (struct ace6_board_thermals){ 0 };
}

static inline bool
ace6_board_thermals_fresh(const struct ace6_board_thermals *sample, uint64_t now_us)
{
	return sample->valid && sample->sampled_us <= now_us &&
	    now_us - sample->sampled_us < 2 * ACE6_BOARD_THERMALS_INTERVAL_US;
}

#endif
