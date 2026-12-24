/*
 * SSC protobuf and SNS_CLIENT encoders adapted from REDMI K90 HakiOS,
 * xnu/files/bsd/dev/annibale/annibale_sensors_ssc.inc (iola1999, f0ace83).
 * The wire encoding is shared by SM8750 sensor clients.
 */
#ifndef ACE6_SSC_PROTOBUF_H
#define ACE6_SSC_PROTOBUF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef KERNEL
#include <libkern/libkern.h>
#else
#include <string.h>
#endif

#define QMI_SNS_CLIENT_REQ             0x0020u
#define QMI_HDR_LEN                    7u
#define QMI_HDR_TYPE_REQ               0u
#define SNS_STD_CLIENT_PROCESSOR_APSS  1u
#define SNS_CLIENT_DELIVERY_WAKEUP     0u
#define SSC_LOOKUP_SUID                UINT64_C(0xabababababababab)
#define SSC_MSG_LOOKUP                 512u
#define SSC_MSG_CONFIG                 513u
#define SSC_MSG_ON_CHANGE_CONFIG       514u
#define SSC_EVENT_LOOKUP               768u
#define SSC_EVENT_CALIBRATION          1022u
#define SSC_EVENT_SAMPLE               1025u

struct pb_writer {
	uint8_t *buf;
	size_t   cap;
	size_t   pos;
	bool     overflow;
};

static void
pb_put_byte(struct pb_writer *w, uint8_t b)
{
	if (w->pos < w->cap) {
		w->buf[w->pos++] = b;
	} else {
		w->overflow = true;
	}
}

static void
pb_put_bytes(struct pb_writer *w, const void *src, size_t n)
{
	if (n <= w->cap - w->pos) {
		if (n != 0) {
			memcpy(w->buf + w->pos, src, n);
		}
		w->pos += n;
	} else {
		w->overflow = true;
	}
}

static void
pb_put_varint(struct pb_writer *w, uint64_t v)
{
	do {
		uint8_t b = (uint8_t)(v & 0x7fu);
		v >>= 7;
		if (v != 0) {
			b |= 0x80u;
		}
		pb_put_byte(w, b);
	} while (v != 0);
}

static void
pb_put_tag(struct pb_writer *w, uint32_t field, uint32_t wire)
{
	pb_put_varint(w, ((uint64_t)field << 3) | (wire & 7u));
}

static void
pb_put_fixed32(struct pb_writer *w, uint32_t field, uint32_t v)
{
	uint8_t le[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };

	pb_put_tag(w, field, 5u);
	pb_put_bytes(w, le, 4u);
}

static void
pb_put_fixed64(struct pb_writer *w, uint32_t field, uint64_t v)
{
	uint8_t le[8];

	for (unsigned i = 0; i < 8u; i++) {
		le[i] = (uint8_t)(v >> (8u * i));
	}
	pb_put_tag(w, field, 1u);
	pb_put_bytes(w, le, 8u);
}

static void
pb_put_len_delim(struct pb_writer *w, uint32_t field, const void *data, size_t len)
{
	pb_put_tag(w, field, 2u);
	pb_put_varint(w, len);
	pb_put_bytes(w, data, len);
}

/* ---- Minimal bounds-checked Protobuf decoder --------------------------------------------------- */

struct pb_reader {
	const uint8_t *buf;
	size_t         len;
	size_t         pos;
};

static bool
pb_get_varint(struct pb_reader *r, uint64_t *out)
{
	uint64_t v = 0;
	unsigned shift = 0;

	while (r->pos < r->len && shift < 64u) {
		uint8_t b = r->buf[r->pos++];
		if (shift == 63u && b > 1u) {
			return false;
		}
		v |= (uint64_t)(b & 0x7fu) << shift;
		if ((b & 0x80u) == 0) {
			*out = v;
			return true;
		}
		shift += 7u;
	}
	return false;
}

static bool
pb_get_fixed32(struct pb_reader *r, uint32_t *out)
{
	if (r->len - r->pos < 4u) {
		return false;
	}
	uint32_t v = 0;
	memcpy(&v, r->buf + r->pos, 4u);
	r->pos += 4u;
	*out = v;
	return true;
}

static bool
pb_get_fixed64(struct pb_reader *r, uint64_t *out)
{
	if (r->len - r->pos < 8u) {
		return false;
	}
	uint64_t v = 0;
	memcpy(&v, r->buf + r->pos, 8u);
	r->pos += 8u;
	*out = v;
	return true;
}

struct pb_field {
	uint32_t number, wire;
	uint64_t value;
	const uint8_t *bytes;
	size_t length;
};

static bool
pb_next(struct pb_reader *reader, struct pb_field *field)
{
	uint64_t tag, length;
	uint32_t fixed;
	if (!pb_get_varint(reader, &tag) || tag < 8 || tag > UINT32_MAX) {
		return false;
	}
	*field = (struct pb_field){ .number = (uint32_t)(tag >> 3), .wire = (uint32_t)(tag & 7) };
	switch (field->wire) {
	case 0:
		return pb_get_varint(reader, &field->value);
	case 1:
		return pb_get_fixed64(reader, &field->value);
	case 2:
		if (!pb_get_varint(reader, &length) || length > reader->len - reader->pos) {
			return false;
		}
		field->bytes = reader->buf + reader->pos;
		field->length = (size_t)length;
		reader->pos += field->length;
		return true;
	case 5:
		if (!pb_get_fixed32(reader, &fixed)) {
			return false;
		}
		field->value = fixed;
		return true;
	default:
		return false;
	}
}

/* ---- SNS_CLIENT request encoding & QMI send ---------------------------------------------------- */

static size_t
ssc_encode_client_req(uint8_t *out, size_t cap, uint64_t suid_low, uint64_t suid_high,
    uint32_t msg_id, const uint8_t *inner_payload, size_t inner_len)
{
	uint8_t suid_buf[24];
	struct pb_writer sw = { suid_buf, sizeof(suid_buf), 0, false };
	pb_put_fixed64(&sw, 1u, suid_low);
	pb_put_fixed64(&sw, 2u, suid_high);

	uint8_t susp_buf[8];
	struct pb_writer cw = { susp_buf, sizeof(susp_buf), 0, false };
	pb_put_tag(&cw, 1u, 0u); pb_put_varint(&cw, SNS_STD_CLIENT_PROCESSOR_APSS);
	pb_put_tag(&cw, 2u, 0u); pb_put_varint(&cw, SNS_CLIENT_DELIVERY_WAKEUP);

	uint8_t std_buf[128];
	struct pb_writer rw = { std_buf, sizeof(std_buf), 0, false };
	if (inner_payload != NULL && inner_len > 0) {
		pb_put_len_delim(&rw, 2u, inner_payload, inner_len);
	}

	struct pb_writer mw = { out, cap, 0, false };
	pb_put_len_delim(&mw, 1u, suid_buf, sw.pos);
	pb_put_fixed32(&mw, 2u, msg_id);
	pb_put_len_delim(&mw, 3u, susp_buf, cw.pos);
	pb_put_len_delim(&mw, 4u, std_buf, rw.pos);
	return (sw.overflow || cw.overflow || rw.overflow || mw.overflow) ? 0u : mw.pos;
}

static size_t
ssc_encode_qmi_req(uint8_t *qmi, size_t cap, uint16_t txn, const uint8_t *pb, size_t pb_len)
{
	/* 7B QMI header + TLV 0x01 (3B hdr + 2B len + pb_len) + TLV 0x10 (3B hdr + 1B use_jumbo=0) */
	if (pb_len > 998u) {
		return 0;
	}
	size_t tlv1_len = 2u + pb_len;
	size_t body_len = (3u + tlv1_len) + 4u;
	size_t total = QMI_HDR_LEN + body_len;
	uint16_t msg_id = QMI_SNS_CLIENT_REQ;
	uint16_t blen16 = (uint16_t)body_len;
	uint16_t t1len16 = (uint16_t)tlv1_len;
	uint16_t plen16 = (uint16_t)pb_len;

	if (total > cap) {
		return 0u;
	}
	qmi[0] = QMI_HDR_TYPE_REQ;
	memcpy(qmi + 1, &txn, 2u);
	memcpy(qmi + 3, &msg_id, 2u);
	memcpy(qmi + 5, &blen16, 2u);
	size_t at = QMI_HDR_LEN;
	qmi[at++] = 0x01u;
	memcpy(qmi + at, &t1len16, 2u); at += 2u;
	memcpy(qmi + at, &plen16, 2u); at += 2u;
	memcpy(qmi + at, pb, pb_len); at += pb_len;
	qmi[at++] = 0x10u;
	qmi[at++] = 0x01u;
	qmi[at++] = 0x00u;
	qmi[at++] = 0x00u;
	return at;
}

struct ssc_suid { uint64_t low, high; };

static bool
ssc_same_suid(struct ssc_suid a, struct ssc_suid b)
{
	return a.low == b.low && a.high == b.high;
}

static bool
ssc_read_suid(const struct pb_field *container, struct ssc_suid *id)
{
	struct pb_reader reader = { container->bytes, container->length, 0 };
	struct pb_field field;
	unsigned seen = 0;
	while (reader.pos < reader.len) {
		if (!pb_next(&reader, &field)) return false;
		if (field.wire == 1 && field.number >= 1 && field.number <= 2) {
			unsigned bit = 1u << (field.number - 1);
			if (seen & bit) return false;
			seen |= bit;
			if (field.number == 1) id->low = field.value;
			else id->high = field.value;
		}
	}
	return seen == 3 && (id->low != 0 || id->high != 0);
}

struct ssc_frame {
	uint16_t transaction;
	bool is_response, success;
	const uint8_t *report;
	size_t report_length;
};

static uint16_t
ssc_load16(const uint8_t *bytes)
{
	return (uint16_t)bytes[0] | (uint16_t)bytes[1] << 8;
}

static bool
ssc_read_frame(const uint8_t *bytes, size_t length, struct ssc_frame *out)
{
	if (length < QMI_HDR_LEN || ssc_load16(bytes + 5) != length - QMI_HDR_LEN) return false;
	uint16_t message = ssc_load16(bytes + 3);
	bool response = bytes[0] == 2 && message == QMI_SNS_CLIENT_REQ;
	if (!response && !(bytes[0] == 4 && (message == 0x21 || message == 0x22))) return false;
	struct ssc_frame frame = { .transaction = ssc_load16(bytes + 1), .is_response = response };
	bool result_seen = false, sensor_ok = true;
	for (size_t at = QMI_HDR_LEN; at < length;) {
		if (length - at < 3) return false;
		uint8_t type = bytes[at];
		uint16_t size = ssc_load16(bytes + at + 1);
		at += 3;
		if (size > length - at) return false;
		if (type == 2 && response) {
			if (result_seen || size != 4) return false;
			result_seen = true;
			frame.success = ssc_load16(bytes + at) == 0 && ssc_load16(bytes + at + 2) == 0;
		} else if (type == 0x11 && response) {
			if (size != 4) return false;
			sensor_ok &= (bytes[at] | bytes[at + 1] | bytes[at + 2] | bytes[at + 3]) == 0;
		} else if (type == 2) {
			if (frame.report || size < 2 || ssc_load16(bytes + at) != size - 2) return false;
			frame.report = bytes + at + 2;
			frame.report_length = size - 2;
		}
		at += size;
	}
	if (!(response ? result_seen : frame.report != NULL)) return false;
	frame.success &= sensor_ok;
	*out = frame;
	return true;
}

struct ssc_event {
	uint32_t type;
	uint64_t ticks;
	bool has_ticks;
	const uint8_t *data;
	size_t length;
};

static bool
ssc_read_event(const struct pb_field *container, struct ssc_event *out)
{
	struct pb_reader reader = { container->bytes, container->length, 0 };
	struct ssc_event event = { 0 };
	struct pb_field field;
	while (reader.pos < reader.len) {
		if (!pb_next(&reader, &field)) return false;
		if (field.number == 1 && (field.wire == 5 || field.wire == 0) && field.value <= UINT32_MAX) {
			event.type = (uint32_t)field.value;
		} else if (field.number == 2 && field.wire == 1) {
			event.ticks = field.value;
			event.has_ticks = true;
		} else if (field.number == 3 && field.wire == 2) {
			event.data = field.bytes;
			event.length = field.length;
		}
	}
	if (event.type == 0 || !event.data) return false;
	*out = event;
	return true;
}

typedef void (*ssc_event_fn)(void *, struct ssc_suid, const struct ssc_event *);

static bool
ssc_read_report_at(const struct ssc_frame *frame, ssc_event_fn visit, void *context, uint64_t *newest_sample)
{
	struct pb_reader reader = { frame->report, frame->report_length, 0 };
	struct pb_field field;
	struct ssc_suid source = { 0 };
	struct ssc_event event;
	bool have_source = false;
	uint64_t newest = 0;
	while (reader.pos < reader.len) {
		if (!pb_next(&reader, &field)) return false;
		if (field.number == 1 && field.wire == 2) {
			if (have_source || !ssc_read_suid(&field, &source)) return false;
			have_source = true;
		}
		if (field.number == 2 && field.wire == 2) {
			if (!ssc_read_event(&field, &event)) return false;
			if (newest_sample && event.type == SSC_EVENT_SAMPLE && event.has_ticks && event.ticks > newest) {
				newest = event.ticks;
			}
		}
	}
	if (!have_source) return false;
	if (newest_sample) *newest_sample = newest;
	reader.pos = 0;
	while (reader.pos < reader.len) {
		if (!pb_next(&reader, &field)) return false;
		if (field.number == 2 && field.wire == 2 && ssc_read_event(&field, &event)) {
			visit(context, source, &event);
		}
	}
	return true;
}

static inline bool
ssc_read_report(const struct ssc_frame *frame, ssc_event_fn visit, void *context)
{
	return ssc_read_report_at(frame, visit, context, NULL);
}

/* Use the default SUID returned by the lookup sensor. An empty list is a valid update. */
static bool
ssc_read_lookup(const struct ssc_event *event, const char *name, struct ssc_suid *id)
{
	struct pb_reader reader = { event->data, event->length, 0 };
	struct pb_field field;
	struct ssc_suid first = { 0 };
	bool matches = false, found = false;
	size_t length = strlen(name);
	while (reader.pos < reader.len) {
		if (!pb_next(&reader, &field)) return false;
		if (field.number == 1 && field.wire == 2) {
			matches = field.length == length && memcmp(field.bytes, name, length) == 0;
		} else if (field.number == 2 && field.wire == 2 && !found) {
			if (!ssc_read_suid(&field, &first)) return false;
			found = true;
		}
	}
	if (matches) *id = first;
	return matches;
}

/* Integer-only IEEE-754 conversion, as in the K90 driver's milliscale snapshot. */
static int32_t
ssc_to_milli(uint32_t bits)
{
	unsigned exponent = (bits >> 23) & 255;
	uint64_t value = (UINT64_C(1) << 23 | (bits & 0x7fffffu)) * 1000;
	int shift = (int)exponent - 150;
	if (shift >= 0) value = INT32_MAX;
	else value = shift <= -64 ? 0 : value >> -shift;
	if (value > INT32_MAX) value = INT32_MAX;
	return (bits >> 31) != 0 ? -(int32_t)value : (int32_t)value;
}

static bool
ssc_read_axes(const struct ssc_event *event, int32_t axes[3], uint64_t *status)
{
	struct pb_reader reader = { event->data, event->length, 0 };
	struct pb_field field;
	uint32_t values[3];
	unsigned count = 0;
	*status = 0;
	while (reader.pos < reader.len) {
		if (!pb_next(&reader, &field)) return false;
		if (field.number == 1 && field.wire == 5 && count < 3) {
			values[count++] = (uint32_t)field.value;
		} else if (field.number == 1 && field.wire == 2) {
			if (field.length % 4 != 0) return false;
			struct pb_reader packed = { field.bytes, field.length, 0 };
			while (count < 3 && pb_get_fixed32(&packed, &values[count])) count++;
		} else if (field.number == 2 && field.wire == 0) {
			*status = field.value;
		}
	}
	if (count != 3) return false;
	for (unsigned i = 0; i < 3; i++) {
		if (((values[i] >> 23) & 255) == 255) return false;
		axes[i] = ssc_to_milli(values[i]);
	}
	return true;
}

struct ssc_calibration {
	uint32_t bias[3], scale[3], matrix[9], status, id;
	bool have_bias, have_scale, have_matrix, have_id;
};

/* Qualcomm sensinghub sns_rotv.proto: the first four values are XYZW.
 * Keep the unitless binary32 values intact for the userspace consumer. */
static inline bool
ssc_read_rotv(const struct ssc_event *event, uint32_t xyzw[4], uint32_t *status)
{
	struct pb_reader reader = { event->data, event->length, 0 };
	struct pb_field field;
	unsigned count = 0;
	bool have_status = false;
	while (reader.pos < reader.len) {
		if (!pb_next(&reader, &field)) return false;
		if (field.number == 1 && field.wire == 5) {
			if (count < 4) xyzw[count++] = (uint32_t)field.value;
		} else if (field.number == 1 && field.wire == 2) {
			if (field.length % 4 != 0) return false;
			struct pb_reader packed = { field.bytes, field.length, 0 };
			while (count < 4 && pb_get_fixed32(&packed, &xyzw[count])) count++;
		} else if (field.number == 2 && field.wire == 0 && field.value <= 3) {
			*status = (uint32_t)field.value;
			have_status = true;
		} else if (field.number <= 2) {
			return false;
		}
	}
	if (count != 4 || !have_status) return false;
	uint32_t magnitude = 0;
	for (unsigned i = 0; i < 4; i++) {
		uint32_t component = xyzw[i] & 0x7fffffffu;
		if (component > 0x3f800008u) return false; /* allow binary32 rounding around one */
		magnitude |= component;
	}
	return magnitude != 0;
}

static inline bool
ssc_cal_array(const struct pb_field *field, uint32_t *out, unsigned *count, unsigned max)
{
	struct pb_reader packed = { field->bytes, field->length, 0 };
	if (field->wire == 5) {
		if (*count == max || (field->value & 0x7f800000u) == 0x7f800000u) return false;
		out[(*count)++] = (uint32_t)field->value;
		return true;
	}
	if (field->wire != 2 || field->length % 4 != 0) return false;
	while (packed.pos < packed.len) {
		uint32_t bits;
		if (*count == max || !pb_get_fixed32(&packed, &bits) || (bits & 0x7f800000u) == 0x7f800000u) return false;
		out[(*count)++] = bits;
	}
	return true;
}

/* Qualcomm sensinghub sns_cal.proto, calibration event 1022. Keep coefficients as bits in XNU. */
static inline bool
ssc_read_calibration(const struct ssc_event *event, struct ssc_calibration *out)
{
	struct pb_reader reader = { event->data, event->length, 0 };
	struct ssc_calibration calibration = { 0 };
	unsigned bias = 0, scale = 0, matrix = 0;
	bool have_status = false;
	while (reader.pos < reader.len) {
		struct pb_field field;
		if (!pb_next(&reader, &field)) return false;
		switch (field.number) {
		case 1: if (!ssc_cal_array(&field, calibration.bias, &bias, 3)) return false; break;
		case 2: if (!ssc_cal_array(&field, calibration.scale, &scale, 3)) return false; break;
		case 3: if (!ssc_cal_array(&field, calibration.matrix, &matrix, 9)) return false; break;
		case 4:
			if (field.wire != 0 || field.value > 3) return false;
			calibration.status = (uint32_t)field.value;
			have_status = true;
			break;
		case 5:
			if (field.wire != 5) return false;
			calibration.id = (uint32_t)field.value;
			calibration.have_id = true;
			break;
		}
	}
	if (!have_status || (bias && bias != 3) || (scale && scale != 3) || (matrix && matrix != 9)) return false;
	calibration.have_bias = bias != 0;
	calibration.have_scale = scale != 0;
	calibration.have_matrix = matrix != 0;
	*out = calibration;
	return true;
}
#endif
