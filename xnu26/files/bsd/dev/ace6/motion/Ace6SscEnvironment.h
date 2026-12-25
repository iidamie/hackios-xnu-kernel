#ifndef ACE6_SSC_ENVIRONMENT_H
#define ACE6_SSC_ENVIRONMENT_H

#include "Ace6SscProtobuf.h"

#define SSC_EVENT_PROXIMITY 769u
#define SSC_MSG_ATTR_REQUEST 1u
#define SSC_EVENT_ATTRIBUTES 128u

enum { SSC_ATTR_SAMPLE_RATE = 6, SSC_ATTR_STREAM_TYPE = 16 };
enum { SSC_STREAM_CONTINUOUS = 0, SSC_STREAM_ON_CHANGE = 1 };

struct ssc_als_attributes {
	bool has_stream_type;
	uint64_t stream_type;
	uint32_t minimum_rate;
};

/* Read the standard stream type and advertised rates from sns_std_attr_event. */
static bool
ssc_read_als_attributes(const struct ssc_event *event, struct ssc_als_attributes *out)
{
	struct ssc_als_attributes info = { 0 };
	struct pb_reader report = { event->data, event->length, 0 };
	struct pb_field field;
	while (report.pos < report.len) {
		if (!pb_next(&report, &field)) return false;
		if (field.number != 1 || field.wire != 2) continue;
		struct pb_reader attribute = { field.bytes, field.length, 0 };
		struct pb_reader values = { 0 };
		uint64_t id = UINT64_MAX;
		while (attribute.pos < attribute.len) {
			if (!pb_next(&attribute, &field)) return false;
			if (field.number == 1 && field.wire == 0) id = field.value;
			if (field.number == 2 && field.wire == 2) {
				values = (struct pb_reader){ field.bytes, field.length, 0 };
			}
		}
		if (id != SSC_ATTR_STREAM_TYPE && id != SSC_ATTR_SAMPLE_RATE) continue;
		while (values.pos < values.len) {
			if (!pb_next(&values, &field)) return false;
			if (field.number != 1 || field.wire != 2) continue;
			struct pb_reader value = { field.bytes, field.length, 0 };
			while (value.pos < value.len) {
				if (!pb_next(&value, &field)) return false;
				if (id == SSC_ATTR_STREAM_TYPE && field.number == 4 && field.wire == 1) {
					if (info.has_stream_type && info.stream_type != field.value) return false;
					info.has_stream_type = true;
					info.stream_type = field.value;
				}
				if (id == SSC_ATTR_SAMPLE_RATE && field.number == 3 && field.wire == 5 &&
				    field.value > 0 && field.value < 0x7f800000u &&
				    (!info.minimum_rate || field.value < info.minimum_rate)) {
					info.minimum_rate = (uint32_t)field.value;
				}
			}
		}
	}
	*out = info;
	return true;
}

static inline uint32_t
ssc_als_configuration(const struct ssc_als_attributes *info)
{
	if (!info->has_stream_type) return 0;
	if (info->stream_type == SSC_STREAM_ON_CHANGE) return SSC_MSG_ON_CHANGE_CONFIG;
	if (info->stream_type == SSC_STREAM_CONTINUOUS && info->minimum_rate) return SSC_MSG_CONFIG;
	return 0;
}

/* PLQ110's TCS3720 wise_rgb SNS_STD_SENSOR_EVENT reports compensated lux in
 * data[9], as read by the stock Oplus high-PWM light HAL. Keep binary32 bits
 * throughout the kernel path. Earlier channels contain other measurements. */
#define ACE6_WISE_RGB_LUX_INDEX 9u

static inline bool
ssc_read_illuminance(const struct ssc_event *event, uint32_t *lux_bits, uint32_t *status)
{
	struct pb_reader reader = { event->data, event->length, 0 };
	struct pb_field field;
	uint32_t lux = 0, accuracy = 0;
	size_t channels = 0;
	bool have_lux = false, have_status = false;
	while (reader.pos < reader.len) {
		if (!pb_next(&reader, &field)) return false;
		if (field.number == 1) {
			if (field.wire == 5) {
				if (channels++ == ACE6_WISE_RGB_LUX_INDEX) {
					lux = (uint32_t)field.value;
					have_lux = true;
				}
			} else if (field.wire == 2 && field.length % 4 == 0) {
				size_t count = field.length / 4;
				if (channels <= ACE6_WISE_RGB_LUX_INDEX && ACE6_WISE_RGB_LUX_INDEX - channels < count) {
					struct pb_reader packed = { field.bytes, field.length, (ACE6_WISE_RGB_LUX_INDEX - channels) * 4 };
					if (!pb_get_fixed32(&packed, &lux)) return false;
					have_lux = true;
				}
				channels += count;
			} else {
				return false;
			}
		} else if (field.number == 2) {
			if (field.wire != 0 || field.value > 3) return false;
			accuracy = (uint32_t)field.value;
			have_status = true;
		}
	}
	uint32_t magnitude = lux & 0x7fffffffu;
	if (!have_lux || !have_status || magnitude >= 0x7f800000u || (magnitude && lux != magnitude)) return false;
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
