#ifndef ACE6_SSC_ENVIRONMENT_H
#define ACE6_SSC_ENVIRONMENT_H

#include "Ace6SscProtobuf.h"

#define SSC_EVENT_PROXIMITY 769u

/* sns_std_sensor_event uses repeated binary32 data. Only the first ALS
 * channel is illuminance. Keep its bits so XNU need not use floating point. */
static inline bool
ssc_read_illuminance(const struct ssc_event *event, uint32_t *lux_bits, uint32_t *status)
{
	struct pb_reader reader = { event->data, event->length, 0 };
	struct pb_field field;
	uint32_t first = 0, accuracy = 0;
	bool have_first = false, have_status = false;
	while (reader.pos < reader.len) {
		if (!pb_next(&reader, &field)) return false;
		if (field.number == 1) {
			uint32_t bits;
			if (field.wire == 5) {
				bits = (uint32_t)field.value;
			} else if (field.wire == 2 && field.length % 4 == 0) {
				if (!field.length) continue;
				struct pb_reader packed = { field.bytes, field.length, 0 };
				if (!pb_get_fixed32(&packed, &bits)) return false;
			} else {
				return false;
			}
			if (!have_first) first = bits;
			have_first = true;
		} else if (field.number == 2) {
			if (field.wire != 0 || field.value > 3) return false;
			accuracy = (uint32_t)field.value;
			have_status = true;
		}
	}
	uint32_t magnitude = first & 0x7fffffffu;
	if (!have_first || !have_status || magnitude >= 0x7f800000u || (magnitude && first != magnitude)) return false;
	*lux_bits = magnitude;
	*status = accuracy;
	return true;
}

/* sns_proximity_event: enum in field 1, raw ADC in 2, accuracy in 3.
 * Only the measured near/far state goes to HID. */
static inline bool
ssc_read_proximity(const struct ssc_event *event, uint32_t *near, uint32_t *status)
{
	struct pb_reader reader = { event->data, event->length, 0 };
	struct pb_field field;
	uint32_t state = 0, accuracy = 0;
	bool have_state = false, have_adc = false, have_status = false;
	while (reader.pos < reader.len) {
		if (!pb_next(&reader, &field)) return false;
		if (field.number == 1) {
			if (field.wire != 0 || field.value > 1) return false;
			state = (uint32_t)field.value;
			have_state = true;
		} else if (field.number == 2) {
			if (field.wire != 0 || field.value > UINT32_MAX) return false;
			have_adc = true;
		} else if (field.number == 3) {
			if (field.wire != 0 || field.value > 3) return false;
			accuracy = (uint32_t)field.value;
			have_status = true;
		}
	}
	if (!have_state || !have_adc || !have_status) return false;
	*near = state;
	*status = accuracy;
	return true;
}
#endif
