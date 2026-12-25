#include <assert.h>
#include <stdio.h>
#include "../../xnu26/files/bsd/dev/ace6/motion/Ace6EnvironmentHistory.h"
#include "../../xnu26/files/bsd/dev/ace6/motion/Ace6SscEnvironment.h"

static const struct ssc_suid sample_id = { 0x1234, 0x5678 };

static void
receive_axes(void *context, struct ssc_suid id, const struct ssc_event *event)
{
	unsigned *received = context;
	int32_t xyz[3];
	uint64_t status;
	assert(ssc_same_suid(id, sample_id));
	assert(event->type == SSC_EVENT_SAMPLE && event->has_ticks && event->ticks == 125);
	assert(ssc_read_axes(event, xyz, &status));
	assert(xyz[0] == 9812 && xyz[1] == -1000 && xyz[2] == 0 && status == 3);
	++*received;
}

static void
test_encoding(void)
{
	const uint8_t config[] = { 0x0d, 0x00, 0x00, 0xa0, 0x40 };
	uint8_t payload[64], qmi[96];
	size_t size = ssc_encode_client_req(payload, sizeof(payload), sample_id.low, sample_id.high,
	    SSC_MSG_CONFIG, config, sizeof(config));
	assert(size > sizeof(config));
	size_t frame_size = ssc_encode_qmi_req(qmi, sizeof(qmi), 0x1234, payload, size);
	assert(frame_size == QMI_HDR_LEN + 9 + size);
	assert(qmi[0] == QMI_HDR_TYPE_REQ && ssc_load16(qmi + 1) == 0x1234 && ssc_load16(qmi + 3) == 0x20);
	assert(qmi[7] == 1 && ssc_load16(qmi + 8) == size + 2 && ssc_load16(qmi + 10) == size);
	assert(memcmp(qmi + 12, payload, size) == 0);
	assert(!ssc_encode_qmi_req(qmi, frame_size - 1, 1, payload, size));
	assert(!ssc_encode_qmi_req(qmi, sizeof(qmi), 1, payload, SIZE_MAX));
	assert(!ssc_encode_client_req(payload, size - 1, sample_id.low, sample_id.high, SSC_MSG_CONFIG, config, sizeof(config)));

	size = ssc_encode_client_req(payload, sizeof(payload), sample_id.low, sample_id.high,
	    SSC_MSG_ON_CHANGE_CONFIG, NULL, 0);
	struct pb_reader request = { payload, size, 0 };
	struct pb_field field;
	assert(pb_next(&request, &field) && field.number == 1 && field.wire == 2);
	assert(pb_next(&request, &field) && field.number == 2 && field.wire == 5 && field.value == 514);
	assert(pb_next(&request, &field) && field.number == 3 && field.wire == 2);
	assert(pb_next(&request, &field) && field.number == 4 && field.wire == 2 && field.length == 0);
	assert(request.pos == request.len);
}

static void
test_responses(void)
{
	uint8_t response[] = { 2, 0x34, 0x12, 0x20, 0, 14, 0, 2, 4, 0, 0, 0, 0, 0, 0x11, 4, 0, 0, 0, 0, 0 };
	struct ssc_frame frame;
	assert(ssc_read_frame(response, sizeof(response), &frame));
	assert(frame.is_response && frame.success && frame.transaction == 0x1234);
	response[17] = 1;
	assert(ssc_read_frame(response, sizeof(response), &frame) && !frame.success);
	response[16] = 1;
	assert(!ssc_read_frame(response, sizeof(response), &frame));
	for (size_t length = 0; length < sizeof(response); length++) {
		assert(!ssc_read_frame(response, length, &frame));
	}
}

static void
test_samples(void)
{
	uint8_t id_payload[24], sample_payload[24], event_payload[64], report_payload[128];
	struct pb_writer id = { id_payload, sizeof(id_payload), 0, false };
	struct pb_writer sample = { sample_payload, sizeof(sample_payload), 0, false };
	struct pb_writer event = { event_payload, sizeof(event_payload), 0, false };
	struct pb_writer report = { report_payload, sizeof(report_payload), 0, false };
	pb_put_fixed64(&id, 1, sample_id.low);
	pb_put_fixed64(&id, 2, sample_id.high);
	const uint8_t packed[] = { 0x00, 0x00, 0x1d, 0x41, 0x00, 0x00, 0x80, 0xbf };
	pb_put_len_delim(&sample, 1, packed, sizeof(packed));
	pb_put_fixed32(&sample, 1, 0);
	pb_put_tag(&sample, 2, 0);
	pb_put_varint(&sample, 3);
	pb_put_fixed32(&event, 1, SSC_EVENT_SAMPLE);
	pb_put_fixed64(&event, 2, 125);
	pb_put_len_delim(&event, 3, sample.buf, sample.pos);
	/* Protobuf allows the two outer fields in either order. */
	pb_put_len_delim(&report, 2, event.buf, event.pos);
	pb_put_len_delim(&report, 1, id.buf, id.pos);
	assert(!report.overflow && !event.overflow && !sample.overflow && !id.overflow);
	uint8_t qmi[160] = { 4, 0, 0, 0x21, 0 };
	qmi[5] = (uint8_t)(report.pos + 5);
	qmi[7] = 2;
	qmi[8] = (uint8_t)(report.pos + 2);
	qmi[10] = (uint8_t)report.pos;
	memcpy(qmi + 12, report.buf, report.pos);
	struct ssc_frame frame;
	assert(ssc_read_frame(qmi, 12 + report.pos, &frame));
	unsigned received = 0;
	assert(ssc_read_report(&frame, receive_axes, &received) && received == 1);
	qmi[10]--;
	assert(!ssc_read_frame(qmi, 12 + report.pos, &frame));
	frame.report = report.buf;
	frame.report_length = report.pos - 1;
	assert(!ssc_read_report(&frame, receive_axes, &received) && received == 1);
	const uint8_t nonfinite[] = { 0x0d, 0, 0, 0x80, 0x7f, 0x0d, 0, 0, 0, 0, 0x0d, 0, 0, 0, 0 };
	struct ssc_event bad = { .data = nonfinite, .length = sizeof(nonfinite) };
	int32_t xyz[3];
	uint64_t status;
	assert(!ssc_read_axes(&bad, xyz, &status));
}

static void
test_lookup(void)
{
	const uint8_t payload[] = { 0x0a, 5, 'a', 'c', 'c', 'e', 'l' };
	struct ssc_event event = { .type = SSC_EVENT_LOOKUP, .data = payload, .length = sizeof(payload) };
	struct ssc_suid id = sample_id;
	assert(!ssc_read_lookup(&event, "gyro", &id) && ssc_same_suid(id, sample_id));
	assert(ssc_read_lookup(&event, "accel", &id) && !id.low && !id.high);
	const uint8_t overflow[] = { 255, 255, 255, 255, 255, 255, 255, 255, 255, 2 };
	struct pb_reader reader = { overflow, sizeof(overflow), 0 };
	uint64_t value;
	assert(!pb_get_varint(&reader, &value));
}

static void
test_calibration(void)
{
	uint8_t payload[128];
	struct pb_writer writer = { payload, sizeof(payload), 0, false };
	const uint8_t packed_scale[] = { 0, 0, 0, 0x40, 0, 0, 0, 0x3f, 0, 0, 0x80, 0x3f };
	pb_put_tag(&writer, 4, 0);
	pb_put_varint(&writer, 2);
	pb_put_fixed32(&writer, 1, 0xc1200000);
	pb_put_fixed32(&writer, 1, 0x40000000);
	pb_put_fixed32(&writer, 1, 0);
	pb_put_len_delim(&writer, 2, packed_scale, sizeof(packed_scale));
	for (unsigned i = 0; i < 9; i++) pb_put_fixed32(&writer, 3, i % 4 == 0 ? 0x3f800000 : 0);
	pb_put_fixed32(&writer, 5, 7);
	assert(!writer.overflow);
	struct ssc_event event = { .type = SSC_EVENT_CALIBRATION, .data = payload, .length = writer.pos };
	struct ssc_calibration decoded;
	assert(ssc_read_calibration(&event, &decoded));
	assert(decoded.have_bias && decoded.have_scale && decoded.have_matrix && decoded.have_id);
	assert(decoded.status == 2 && decoded.id == 7 && decoded.bias[0] == 0xc1200000);
	assert(decoded.scale[0] == 0x40000000 && decoded.scale[1] == 0x3f000000 && decoded.matrix[8] == 0x3f800000);
	event.length--;
	assert(!ssc_read_calibration(&event, &decoded));
	pb_put_fixed32(&writer, 1, 0);
	event.length = writer.pos;
	assert(!ssc_read_calibration(&event, &decoded));

	const uint8_t unreliable[] = { 0x20, 0 };
	const uint8_t out_of_range[] = { 0x20, 4 };
	const uint8_t missing_status[] = { 0x2d, 1, 0, 0, 0 };
	const uint8_t nonfinite[] = { 0x20, 3, 0x0a, 12, 0, 0, 0x80, 0x7f, 0, 0, 0, 0, 0, 0, 0, 0 };
	event = (struct ssc_event){ .type = SSC_EVENT_CALIBRATION, .data = unreliable, .length = sizeof(unreliable) };
	assert(ssc_read_calibration(&event, &decoded) && decoded.status == 0 && !decoded.have_bias);
	event.data = out_of_range;
	event.length = sizeof(out_of_range);
	assert(!ssc_read_calibration(&event, &decoded));
	event.data = missing_status;
	event.length = sizeof(missing_status);
	assert(!ssc_read_calibration(&event, &decoded));
	event.data = nonfinite;
	event.length = sizeof(nonfinite);
	assert(!ssc_read_calibration(&event, &decoded));
}

static void
test_rotv(void)
{
	uint8_t payload[64];
	struct pb_writer writer = { payload, sizeof(payload), 0, false };
	const uint8_t packed_xy[] = { 0, 0, 0, 0, 0, 0, 0, 0 };
	pb_put_len_delim(&writer, 1, packed_xy, sizeof(packed_xy));
	pb_put_fixed32(&writer, 1, 0xbf3504f3);
	pb_put_fixed32(&writer, 1, 0x3f3504f3);
	pb_put_fixed32(&writer, 1, 0x40000000); /* an optional firmware extension is not part of XYZW */
	pb_put_tag(&writer, 2, 0);
	pb_put_varint(&writer, 3);
	assert(!writer.overflow);
	struct ssc_event event = { .type = SSC_EVENT_SAMPLE, .data = payload, .length = writer.pos };
	uint32_t xyzw[4], status;
	assert(ssc_read_rotv(&event, xyzw, &status));
	assert(xyzw[0] == 0 && xyzw[1] == 0 && xyzw[2] == 0xbf3504f3 && xyzw[3] == 0x3f3504f3 && status == 3);
	event.length -= 2;
	assert(!ssc_read_rotv(&event, xyzw, &status));
	event.length = writer.pos;
	payload[writer.pos - 1] = 4;
	assert(!ssc_read_rotv(&event, xyzw, &status));
	payload[writer.pos - 1] = 3;
	payload[14] = 0x7f; /* out-of-range signed rotation component */
	assert(!ssc_read_rotv(&event, xyzw, &status));
	const uint8_t zero[] = { 0x0a, 16, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0 };
	event.data = zero;
	event.length = sizeof(zero);
	assert(!ssc_read_rotv(&event, xyzw, &status));
}

static void
put_als_attribute(struct pb_writer *report, uint32_t id, const uint8_t *values, size_t length)
{
	uint8_t bytes[64];
	struct pb_writer attribute = { bytes, sizeof(bytes), 0, false };
	pb_put_tag(&attribute, 1, 0);
	pb_put_varint(&attribute, id);
	pb_put_len_delim(&attribute, 2, values, length);
	assert(!attribute.overflow);
	pb_put_len_delim(report, 1, bytes, attribute.pos);
}

static void
test_als_attributes(void)
{
	const uint8_t on_change[] = { 0x0a, 9, 0x21, 1, 0, 0, 0, 0, 0, 0, 0 };
	const uint8_t continuous[] = { 0x0a, 9, 0x21, 0, 0, 0, 0, 0, 0, 0, 0 };
	const uint8_t rates[] = {
		0x0a, 5, 0x1d, 0, 0, 0xa0, 0x40, /* 5 Hz */
		0x0a, 5, 0x1d, 0, 0, 0, 0x80,    /* negative zero */
		0x0a, 5, 0x1d, 0, 0, 0x80, 0x7f, /* infinity */
		0x0a, 5, 0x1d, 0, 0, 0x80, 0x3f, /* 1 Hz */
	};
	uint8_t payload[96];
	struct pb_writer writer = { payload, sizeof(payload), 0, false };
	struct ssc_als_attributes info;
	struct ssc_event event = { .type = SSC_EVENT_ATTRIBUTES, .data = payload };
	put_als_attribute(&writer, SSC_ATTR_STREAM_TYPE, on_change, sizeof(on_change));
	event.length = writer.pos;
	assert(ssc_read_als_attributes(&event, &info) && ssc_als_configuration(&info) == SSC_MSG_ON_CHANGE_CONFIG);
	writer.pos = 0;
	put_als_attribute(&writer, SSC_ATTR_STREAM_TYPE, continuous, sizeof(continuous));
	event.length = writer.pos;
	assert(ssc_read_als_attributes(&event, &info) && !ssc_als_configuration(&info));
	put_als_attribute(&writer, SSC_ATTR_SAMPLE_RATE, rates, sizeof(rates));
	assert(!writer.overflow);
	event.length = writer.pos;
	assert(ssc_read_als_attributes(&event, &info) && ssc_als_configuration(&info) == SSC_MSG_CONFIG);
	assert(info.minimum_rate == 0x3f800000);
	--event.length;
	assert(!ssc_read_als_attributes(&event, &info));
	put_als_attribute(&writer, SSC_ATTR_STREAM_TYPE, on_change, sizeof(on_change));
	event.length = writer.pos;
	assert(!ssc_read_als_attributes(&event, &info));
}

static void
test_environment(void)
{
	const uint8_t raw_channels[36] = { 0, 0, 0x80, 0x3f };
	const uint32_t invalid_lux[] = {
		0xbf800000, /* negative lux */
		0x7f800000, /* infinity */
		0x7fc00000, /* NaN */
	};
	uint8_t payload[72];
	struct pb_writer writer = { payload, sizeof(payload), 0, false };
	struct ssc_event event = { .type = SSC_EVENT_SAMPLE, .data = payload };
	uint32_t value, status;
	pb_put_len_delim(&writer, 1, raw_channels, sizeof(raw_channels));
	size_t next = writer.pos;
	const uint8_t more[] = { 0, 0, 0x46, 0x42, 0, 0, 0x80, 0x3f };
	pb_put_len_delim(&writer, 1, more, sizeof(more));
	pb_put_tag(&writer, 2, 0);
	pb_put_varint(&writer, 3);
	event.length = writer.pos;
	assert(ssc_read_illuminance(&event, &value, &status) && value == 0x42460000 && status == 3);
	writer.pos = next;
	pb_put_fixed32(&writer, 1, 0);
	pb_put_tag(&writer, 2, 0);
	pb_put_varint(&writer, 2);
	size_t valid_size = writer.pos;
	event.length = valid_size;
	assert(ssc_read_illuminance(&event, &value, &status) && value == 0 && status == 2);
	for (size_t length = 0; length < valid_size; length++) {
		event.length = length;
		assert(!ssc_read_illuminance(&event, &value, &status));
	}
	for (unsigned i = 0; i < sizeof(invalid_lux) / sizeof(invalid_lux[0]); i++) {
		writer.pos = next;
		pb_put_fixed32(&writer, 1, invalid_lux[i]);
		event.length = valid_size;
		assert(!ssc_read_illuminance(&event, &value, &status));
	}
	writer.pos = next;
	pb_put_tag(&writer, 2, 0);
	pb_put_varint(&writer, 3);
	event.length = writer.pos;
	assert(!ssc_read_illuminance(&event, &value, &status));

	uint8_t proximity[] = { 0x08, 0, 0x10, 0xa8, 2, 0x18, 3 };
	event = (struct ssc_event){ .type = SSC_EVENT_PROXIMITY, .data = proximity, .length = sizeof(proximity) };
	assert(ssc_read_proximity(&event, &value, &status) && value == 0 && status == 3);
	proximity[1] = 1;
	assert(ssc_read_proximity(&event, &value, &status) && value == 1 && status == 3);
	proximity[1] = 2;
	assert(!ssc_read_proximity(&event, &value, &status));
	proximity[1] = 1;
	for (size_t length = 0; length < sizeof(proximity); length++) {
		event.length = length;
		assert(!ssc_read_proximity(&event, &value, &status));
	}
}

static void
test_proximity_history(void)
{
	struct ace6_proximity_history history = { 0 };
	struct ace6_environment_update update = { 0 };
	for (unsigned i = 1; i <= ACE6_ENV_PROXIMITY_QUEUE + 3; i++) {
		struct ace6_environment_reading edge = { .ssc_ticks = i, .received_at = i * 2, .value = i % 2, .status = 3 };
		proximity_history_push(&history, &edge);
	}
	proximity_history_read(&history, 0, &update);
	assert(update.proximity_count == ACE6_ENV_PROXIMITY_QUEUE);
	assert(update.proximity_edges[0].ssc_ticks == 4 && update.proximity_edges[0].value == 0);
	assert(update.proximity_edges[1].ssc_ticks == 5 && update.proximity_edges[1].value == 1);
	uint64_t cursor = history.head;
	proximity_history_clear(&history);
	update.proximity_count = 0;
	proximity_history_read(&history, 0, &update);
	assert(update.proximity_count == 0 && history.generation == 1);
	struct ace6_environment_reading initial = { .ssc_ticks = 1, .received_at = 100, .value = 0, .status = 3 };
	proximity_history_push(&history, &initial);
	proximity_history_read(&history, cursor, &update);
	assert(update.proximity_count == 1 && update.proximity_edges[0].received_at == 100);
}

int
main(void)
{
	test_encoding();
	test_responses();
	test_samples();
	test_lookup();
	test_calibration();
	test_rotv();
	test_als_attributes();
	test_environment();
	test_proximity_history();
	puts("PLQ110 SSC motion and environmental protocol tests passed");
	return 0;
}
