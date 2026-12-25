/* PLQ110 motion and front environmental sensors over ADSP SNS_CLIENT. */
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <mach/mach_time.h>
#include <miscfs/devfs/devfs.h>
#include <pexpert/pexpert.h>
#include <sys/ace6_qrtr.h>
#include <sys/ace6_sensors.h>
#include <sys/conf.h>
#include <sys/errno.h>
#include <sys/kauth.h>
#include <sys/proc.h>
#include <sys/systm.h>
#include "Ace6EnvironmentHistory.h"
#include "Ace6MotionHistory.h"
#include "Ace6SscEnvironment.h"
#include <sys/ace6_adsp.h>
#include "../adsp/ace6_adsp_services.h"
#include "../adsp/ace6_adsp_dma.h"

extern void hakios_tl(const char *format, ...) __printflike(1, 2);
extern const uint8_t *ace6_image_file(const char *dir, const char *name, uint64_t *size, int *disk_out);
extern void ace6_ambient_light_publish(bool ready);
extern void ace6_ambient_light_stop(void);
extern int ace6_ambient_light_bind_hid(uint64_t id, bool bind);

enum { SSC_NODE = 5, SSC_SERVICE = 400, SSC_VERSION = 1, SSC_DISABLE = 10 };
enum { MOBILE_GID = 501 };
enum { MOTION_MAG_CAL = ACE6_MOTION_STREAMS, MOTION_ROTV, MOTION_SSC_STREAMS };
enum { SSC_ALS = MOTION_SSC_STREAMS, SSC_PROXIMITY, SSC_STREAM_COUNT };
enum request_kind { MOTION_IDLE, MOTION_LOOKUP, MOTION_CONFIGURE, MOTION_DISABLE, MOTION_ATTRIBUTES };
static const char *const types[SSC_STREAM_COUNT] = {
	[ACE6_MOTION_ACCEL] = "accel", [ACE6_MOTION_GYRO] = "gyro", [ACE6_MOTION_MAG] = "mag",
	[MOTION_MAG_CAL] = "mag_cal", [MOTION_ROTV] = "rotv",
	[SSC_ALS] = "wise_rgb", [SSC_PROXIMITY] = "proximity",
};
static const struct ssc_suid lookup_suid = { SSC_LOOKUP_SUID, SSC_LOOKUP_SUID };
static const uint32_t rate_bits = 0x40a00000u; /* K90's initial 5 Hz stream request */

struct motion_request {
	enum request_kind kind;
	struct ssc_suid id;
	unsigned index;
	uint16_t transaction;
};

static LCK_GRP_DECLARE(motion_group, "ace6-motion");
static LCK_MTX_DECLARE(motion_lock, &motion_group);
static struct motion_stream {
	struct ssc_suid desired, subscribed;
	struct ace6_motion_snapshot_v2 sample;
	struct ace6_motion_clock clock;
	uint64_t last_ssc_ticks;
	uint32_t sequence;
	bool looked_up, first_empty, resubscribe;
} streams[SSC_STREAM_COUNT];
static struct ace6_motion_history histories[ACE6_MOTION_STREAMS];
static struct ace6_mag_calibration_v1 mag_calibration, pending_calibration;
static struct ace6_rotv_snapshot_v1 rotv_sample;
static struct ace6_environment_reading environment[ACE6_ENV_CHANNELS];
static struct ace6_environment_reading pending_environment;
static struct ace6_proximity_history proximity_history;
static struct ssc_als_attributes als_attributes;
static uint64_t als_query_after;
static bool als_validated;
static uint64_t environment_revision = 1;
static bool environment_enabled, environment_config_changed, proximity_wanted;
static uint64_t compass_epoch;
static struct ssc_suid calibration_source;
static uint64_t motion_revision = 1;
static bool motion_live;
static struct motion_request pending;
static uint32_t service_port;
static uint16_t transaction;
static unsigned next_stream;
static unsigned stream_count = ACE6_MOTION_INERTIAL_STREAMS;
static uint32_t motion_ap_hz;
static uint64_t retry_at;
static struct ace6_qrtr_port *motion_port;
static void *motion_node;
static int motion_major = -1;

static bool
valid_id(struct ssc_suid id)
{
	return id.low != 0 || id.high != 0;
}

static bool
stream_enabled(unsigned index)
{
	return index < stream_count || (environment_enabled && index >= SSC_ALS);
}

static void
environment_updated(void)
{
	++environment_revision;
	thread_wakeup((event_t)&environment_revision);
}

static void
invalidate_environment(unsigned index)
{
	environment[index - SSC_ALS] = (struct ace6_environment_reading){ 0 };
	if (index == SSC_PROXIMITY) proximity_history_clear(&proximity_history);
	if (index == SSC_ALS) {
		als_attributes = (struct ssc_als_attributes){ 0 };
		als_query_after = 0;
		als_validated = false;
	}
	struct motion_stream *stream = &streams[index];
	stream->resubscribe = valid_id(stream->subscribed);
	if (pending.kind == MOTION_CONFIGURE && pending.index == index) {
		environment_config_changed = true;
		pending_environment = (struct ace6_environment_reading){ 0 };
	}
}

/* As in K90's sensors wait ioctl, publication and wait use the same lock. */
static void
motion_updated(void)
{
	++motion_revision;
	thread_wakeup((event_t)&motion_revision);
}

/* Called under motion_lock when the provider of either side changes. */
static void
clear_calibration(void)
{
	mag_calibration = (struct ace6_mag_calibration_v1){ 0 };
	pending_calibration = (struct ace6_mag_calibration_v1){ 0 };
	calibration_source = (struct ssc_suid){ 0 };
}

static bool
mag_source_ready(void)
{
	const struct motion_stream *mag = &streams[ACE6_MOTION_MAG];
	return valid_id(mag->subscribed) && ssc_same_suid(mag->desired, mag->subscribed);
}

static void
reset_service(uint32_t port)
{
	service_port = port;
	pending.kind = MOTION_IDLE;
	retry_at = 0;
	for (unsigned i = 0; i < SSC_STREAM_COUNT; i++) {
		streams[i] = (struct motion_stream){ .sequence = streams[i].sequence };
		if (i < ACE6_MOTION_STREAMS) motion_history_clear(&histories[i]);
	}
	clear_calibration();
	rotv_sample = (struct ace6_rotv_snapshot_v1){ 0 };
	compass_epoch = 0;
	motion_updated();
	if (environment_enabled) {
		memset(environment, 0, sizeof(environment));
		als_attributes = (struct ssc_als_attributes){ 0 };
		als_query_after = 0;
		als_validated = false;
		proximity_history_clear(&proximity_history);
		pending_environment = (struct ace6_environment_reading){ 0 };
		environment_config_changed = false;
		environment_updated();
	}
}

static void
motion_server(void *context __unused, bool added, uint32_t service, uint32_t version,
    uint32_t instance, uint32_t node, uint32_t port)
{
	if (node != SSC_NODE || service != SSC_SERVICE || version != SSC_VERSION || instance != 0 || !port) {
		return;
	}
	lck_mtx_lock(&motion_lock);
	bool changed = added ? port != service_port : port == service_port;
	if (changed) reset_service(added ? port : 0);
	lck_mtx_unlock(&motion_lock);
	if (changed) hakios_tl("ace6-motion: SSC %s, port %u\n", added ? "online" : "offline", port);
}

struct motion_report {
	uint64_t absolute, continuous, newest_ssc;
	bool changed, environment_changed;
};

static uint64_t
motion_sample_time(struct motion_stream *stream, const struct motion_report *report, uint64_t ticks)
{
	if (!motion_ap_hz) return 0;
	motion_clock_observe(&stream->clock, report->newest_ssc, report->continuous, motion_ap_hz);
	return motion_clock_project(&stream->clock, ticks, report->continuous, report->absolute, motion_ap_hz);
}

static void
read_rotv(struct motion_stream *stream, const struct ssc_event *event, struct motion_report *report)
{
	if (!event->has_ticks || !event->ticks || (rotv_sample.received_at && event->ticks <= rotv_sample.ssc_ticks)) return;
	struct ace6_rotv_snapshot_v1 sample = { .received_at = report->absolute, .ssc_ticks = event->ticks };
	if (!ssc_read_rotv(event, sample.xyzw, &sample.status)) return;
	sample.sampled_at = motion_sample_time(stream, report, event->ticks);
	sample.sequence = ++stream->sequence;
	if (!rotv_sample.received_at) hakios_tl("ace6-motion: first rotv sample accepted, status=%u\n", sample.status);
	rotv_sample = sample;
	report->changed = true;
}

static void
publish_calibration(const struct ace6_mag_calibration_v1 *cal)
{
	if (!mag_calibration.received_at || cal->status != mag_calibration.status || cal->cal_id != mag_calibration.cal_id) {
		hakios_tl("ace6-motion: SSC mag_cal status=%u flags=%#x id=%u\n", cal->status, cal->flags, cal->cal_id);
	}
	mag_calibration = *cal;
}

static void
read_calibration(struct ssc_suid sender, const struct ssc_event *event, struct motion_report *report)
{
	const struct motion_stream *stream = &streams[MOTION_MAG_CAL];
	if (stream_count <= MOTION_MAG_CAL || !event->has_ticks || !mag_source_ready() ||
	    !ssc_same_suid(sender, stream->desired)) return;
	const bool subscribed = ssc_same_suid(sender, stream->subscribed) &&
	    ssc_same_suid(calibration_source, streams[ACE6_MOTION_MAG].subscribed);
	const bool configuring = pending.kind == MOTION_CONFIGURE && pending.index == MOTION_MAG_CAL && ssc_same_suid(sender, pending.id);
	if (!subscribed && !configuring) return;
	const struct ace6_mag_calibration_v1 *previous = subscribed ? &mag_calibration : &pending_calibration;
	if (previous->received_at && event->ticks <= previous->ssc_ticks) return;
	struct ssc_calibration data;
	if (!ssc_read_calibration(event, &data)) return;
	struct ace6_mag_calibration_v1 cal = {
		.received_at = report->absolute, .ssc_ticks = event->ticks, .status = data.status, .cal_id = data.id,
		.flags = (data.have_bias ? ACE6_MAG_CAL_BIAS : 0) | (data.have_scale ? ACE6_MAG_CAL_SCALE : 0) |
		    (data.have_matrix ? ACE6_MAG_CAL_MATRIX : 0) | (data.have_id ? ACE6_MAG_CAL_ID : 0),
	};
	memcpy(cal.bias, data.bias, sizeof(cal.bias));
	memcpy(cal.scale, data.scale, sizeof(cal.scale));
	memcpy(cal.matrix, data.matrix, sizeof(cal.matrix));
	if (subscribed) {
		publish_calibration(&cal);
		report->changed |= stream_count > MOTION_ROTV;
	} else {
		pending_calibration = cal; /* an initial on-change event can precede the configure ACK */
	}
}

static void
publish_environment(unsigned index, const struct ace6_environment_reading *reading)
{
	struct ace6_environment_reading *current = &environment[index - SSC_ALS];
	if (!current->received_at) {
		hakios_tl("ace6-env: first %s sample accepted, status=%u\n", types[index], reading->status);
	}
	if (index == SSC_PROXIMITY) {
		if (!reading->status && current->status) proximity_history_clear(&proximity_history);
		if (reading->status && (!current->status || current->value != reading->value)) {
			proximity_history_push(&proximity_history, reading);
		}
	} else if (reading->status && !als_validated) {
		als_validated = true;
		hakios_tl("ace6-env: %s first reliable illuminance, binary32=%08x\n", types[index], reading->value);
	}
	*current = *reading;
}

static bool
read_environment(unsigned index, struct ssc_suid sender, const struct ssc_event *event, struct motion_report *report)
{
	struct motion_stream *stream = &streams[index];
	uint32_t type = index == SSC_ALS ? SSC_EVENT_SAMPLE : SSC_EVENT_PROXIMITY;
	if (index == SSC_PROXIMITY && !proximity_wanted) return false;
	if (event->type != type || !event->has_ticks || !event->ticks || !ssc_same_suid(sender, stream->desired)) {
		return false;
	}
	bool subscribed = !stream->resubscribe && ssc_same_suid(sender, stream->subscribed);
	bool configuring = pending.kind == MOTION_CONFIGURE && pending.index == index &&
	    !environment_config_changed && ssc_same_suid(sender, pending.id);
	if (!subscribed && !configuring) return false;
	const struct ace6_environment_reading *previous = subscribed ? &environment[index - SSC_ALS] :
	    &pending_environment;
	if (event->ticks <= previous->ssc_ticks) return true;
	struct ace6_environment_reading sample = { .received_at = report->absolute, .ssc_ticks = event->ticks };
	bool valid = index == SSC_ALS ? ssc_read_illuminance(event, &sample.value, &sample.status) :
	    ssc_read_proximity(event, &sample.value, &sample.status);
	if (!valid) return true;
	if (subscribed) {
		publish_environment(index, &sample);
		report->environment_changed = true;
	} else {
		pending_environment = sample;
	}
	return true;
}

/* The router calls this under its callback lock. Requests are sent by the worker. */
static void
motion_event(void *context, struct ssc_suid sender, const struct ssc_event *event)
{
	struct motion_report *report = context;
	if (environment_enabled && event->type == SSC_EVENT_ATTRIBUTES &&
	    valid_id(sender) && ssc_same_suid(sender, streams[SSC_ALS].desired)) {
		struct ssc_als_attributes info;
		if (!ssc_read_als_attributes(event, &info)) return;
		uint32_t old_config = ssc_als_configuration(&als_attributes);
		if (info.has_stream_type) {
			als_attributes.has_stream_type = true;
			als_attributes.stream_type = info.stream_type;
		}
		if (info.minimum_rate) als_attributes.minimum_rate = info.minimum_rate;
		uint32_t config = ssc_als_configuration(&als_attributes);
		if (config && !old_config) {
			hakios_tl("ace6-env: %s supports config message %u\n", types[SSC_ALS], config);
		}
		return;
	}
	if (event->type == SSC_EVENT_CALIBRATION) {
		read_calibration(sender, event, report);
		return;
	}
	for (unsigned i = 0; i < SSC_STREAM_COUNT; i++) {
		if (!stream_enabled(i)) continue;
		struct motion_stream *stream = &streams[i];
		if (event->type == SSC_EVENT_LOOKUP && ssc_same_suid(sender, lookup_suid)) {
			struct ssc_suid id;
			if (!ssc_read_lookup(event, types[i], &id)) continue;
			if (!ssc_same_suid(id, stream->desired)) {
				stream->desired = id;
				if (i >= SSC_ALS) {
					invalidate_environment(i);
					report->environment_changed = true;
				} else {
					stream->sample = (struct ace6_motion_snapshot_v2){ 0 };
					stream->clock = (struct ace6_motion_clock){ 0 };
					stream->last_ssc_ticks = 0;
					if (i < ACE6_MOTION_STREAMS) motion_history_clear(&histories[i]);
					if (i == ACE6_MOTION_MAG || i == MOTION_MAG_CAL) clear_calibration();
					if (i == MOTION_ROTV) rotv_sample = (struct ace6_rotv_snapshot_v1){ 0 };
					compass_epoch = report->absolute;
					report->changed = true;
				}
			}
			if (!valid_id(id) && !stream->first_empty) {
				stream->first_empty = true;
				hakios_tl("ace6-motion: waiting for %s in SSC registry\n", types[i]);
			}
			return;
		}
		if (i >= SSC_ALS) {
			if (read_environment(i, sender, event, report)) return;
			continue;
		}
		if (i == MOTION_MAG_CAL || event->type != SSC_EVENT_SAMPLE || !ssc_same_suid(sender, stream->desired) ||
		    !ssc_same_suid(sender, stream->subscribed)) continue;
		if (i == MOTION_ROTV) {
			read_rotv(stream, event, report);
			return;
		}
		struct ace6_motion_snapshot_v2 sample = { 0 };
		if (!ssc_read_axes(event, sample.sample.sensor_xyz_milli, &sample.sample.ssc_status)) return;
		uint64_t sampled_at = 0;
		if (event->has_ticks && event->ticks) {
			if (event->ticks <= stream->last_ssc_ticks) return;
			stream->last_ssc_ticks = event->ticks;
			sample.ssc_ticks = event->ticks;
			sample.flags = ACE6_MOTION_HAS_SSC_TICKS;
			sampled_at = motion_sample_time(stream, report, event->ticks);
		}
		sample.sample.sequence = ++stream->sequence;
		sample.sample.received_at = report->absolute;
		bool first = stream->sample.sample.received_at == 0;
		stream->sample = sample;
		motion_history_push(&histories[i], &(struct ace6_motion_frame){ .snapshot = sample, .sampled_at = sampled_at });
		report->changed = true;
		if (first) hakios_tl("ace6-motion: first %s sample accepted, milli xyz=%d/%d/%d status=%llu\n",
		    types[i], sample.sample.sensor_xyz_milli[0], sample.sample.sensor_xyz_milli[1],
	    sample.sample.sensor_xyz_milli[2], (unsigned long long)sample.sample.ssc_status);
		return;
	}
}

static void
motion_receive(void *context __unused, uint32_t node, uint32_t port, const void *bytes, size_t length)
{
	struct ssc_frame frame;
	if (node != SSC_NODE || !ssc_read_frame(bytes, length, &frame)) return;
	lck_mtx_lock(&motion_lock);
	if (service_port != 0 && service_port == port) {
		if (!frame.is_response) {
			struct motion_report report = { .absolute = mach_absolute_time(), .continuous = mach_continuous_time() };
			if (ssc_read_report_at(&frame, motion_event, &report, &report.newest_ssc)) {
				if (report.changed) motion_updated();
				if (report.environment_changed) environment_updated();
			}
		} else if (pending.kind != MOTION_IDLE && frame.transaction == pending.transaction) {
			struct motion_stream *stream = &streams[pending.index];
			if (frame.success) {
				if (pending.kind == MOTION_LOOKUP) stream->looked_up = true;
				if (pending.kind == MOTION_CONFIGURE) {
					stream->subscribed = pending.id;
					if (pending.index >= SSC_ALS) {
						stream->resubscribe = environment_config_changed ||
						    (pending.index == SSC_PROXIMITY && !proximity_wanted) ||
						    !ssc_same_suid(stream->desired, pending.id);
						if (!stream->resubscribe && pending_environment.received_at) {
							publish_environment(pending.index, &pending_environment);
							environment_updated();
						}
						if (!stream->resubscribe && pending.index == SSC_ALS) {
							hakios_tl("ace6-env: %s configuration acknowledged\n", types[SSC_ALS]);
						}
					}
					if (pending.index == MOTION_MAG_CAL && mag_source_ready() && ssc_same_suid(pending.id, stream->desired)) {
						calibration_source = streams[ACE6_MOTION_MAG].subscribed;
						hakios_tl("ace6-motion: SSC mag_cal configured\n");
						if (pending_calibration.received_at) {
							publish_calibration(&pending_calibration);
							if (stream_count > MOTION_ROTV) motion_updated();
						}
					}
				}
				if (pending.kind == MOTION_DISABLE) {
					stream->subscribed = (struct ssc_suid){ 0 };
					stream->resubscribe = false;
				}
				retry_at = 0;
			}
			pending_calibration = (struct ace6_mag_calibration_v1){ 0 };
			pending_environment = (struct ace6_environment_reading){ 0 };
			pending.kind = MOTION_IDLE;
		}
	}
	lck_mtx_unlock(&motion_lock);
}

static struct motion_request
next_request(uint64_t now)
{
	for (unsigned offset = 0; offset < SSC_STREAM_COUNT; offset++) {
		unsigned i = (next_stream + offset) % SSC_STREAM_COUNT;
		if (!stream_enabled(i)) continue;
		struct motion_stream *stream = &streams[i];
		if (i == MOTION_MAG_CAL) {
			bool ready = mag_source_ready();
			if (valid_id(stream->subscribed) && (!ready ||
			    !ssc_same_suid(calibration_source, streams[ACE6_MOTION_MAG].subscribed))) {
				return (struct motion_request){ MOTION_DISABLE, stream->subscribed, i, 0 };
			}
			if (!ready) continue;
		}
		if (!stream->looked_up) return (struct motion_request){ MOTION_LOOKUP, lookup_suid, i, 0 };
		if (i == SSC_PROXIMITY && !proximity_wanted) {
			if (valid_id(stream->subscribed)) return (struct motion_request){ MOTION_DISABLE, stream->subscribed, i, 0 };
			continue;
		}
		if (!stream->resubscribe && ssc_same_suid(stream->desired, stream->subscribed)) continue;
		if (valid_id(stream->subscribed)) return (struct motion_request){ MOTION_DISABLE, stream->subscribed, i, 0 };
		if (i == SSC_ALS && !ssc_als_configuration(&als_attributes)) {
			if (now >= als_query_after) return (struct motion_request){ MOTION_ATTRIBUTES, stream->desired, i, 0 };
			continue;
		}
		return (struct motion_request){ MOTION_CONFIGURE, stream->desired, i, 0 };
	}
	return (struct motion_request){ 0 };
}

static int
send_request(uint32_t port, struct motion_request request, const struct ssc_als_attributes *attributes)
{
	uint8_t inner[32], protobuf[96], qmi[128];
	struct pb_writer writer = { inner, sizeof(inner), 0, false };
	uint32_t message = SSC_DISABLE;
	if (request.kind == MOTION_LOOKUP) {
		const char *name = types[request.index];
		message = SSC_MSG_LOOKUP;
		pb_put_len_delim(&writer, 1, name, strlen(name));
		pb_put_tag(&writer, 2, 0);
		pb_put_varint(&writer, 1); /* register_updates */
		/* default_only defaults to true, but wise_rgb has no stock default_sensors group. */
		pb_put_tag(&writer, 3, 0);
		pb_put_varint(&writer, request.index != SSC_ALS);
	} else if (request.kind == MOTION_ATTRIBUTES) {
		message = SSC_MSG_ATTR_REQUEST;
		pb_put_tag(&writer, 2, 0);
		pb_put_varint(&writer, 0); /* One-shot attributes. */
	} else if (request.kind == MOTION_CONFIGURE) {
		if (request.index == SSC_ALS) {
			message = ssc_als_configuration(attributes);
			if (message == SSC_MSG_CONFIG) pb_put_fixed32(&writer, 1, attributes->minimum_rate);
		} else if (request.index == MOTION_MAG_CAL || request.index == SSC_PROXIMITY) {
			message = SSC_MSG_ON_CHANGE_CONFIG;
		} else {
			message = SSC_MSG_CONFIG;
			pb_put_fixed32(&writer, 1, rate_bits);
		}
	}
	if (writer.overflow) return EMSGSIZE;
	size_t pb_len = ssc_encode_client_req(protobuf, sizeof(protobuf), request.id.low, request.id.high,
	    message, inner, writer.pos);
	size_t qmi_len = pb_len ? ssc_encode_qmi_req(qmi, sizeof(qmi), request.transaction, protobuf, pb_len) : 0;
	return qmi_len ? ace6_qrtr.send(motion_port, SSC_NODE, port, qmi, qmi_len) : EMSGSIZE;
}

/* The ADSP worker owns motion_port and runs start, poll and stop serially. */
static void
ace6_motion_poll(void)
{
	if (!motion_port) return;
	uint64_t now = mach_absolute_time();
	lck_mtx_lock(&motion_lock);
	if (now < retry_at) {
		lck_mtx_unlock(&motion_lock);
		return;
	}
	uint32_t port = service_port;
	if (pending.kind == MOTION_CONFIGURE && pending.index >= SSC_ALS) {
		/* The DSP may have accepted a request whose ACK was lost. Retire
		 * that subscription before retrying or leaving proximity disabled. */
		struct motion_stream *stream = &streams[pending.index];
		stream->subscribed = pending.id;
		stream->resubscribe = true;
	}
	struct motion_request request = port ? next_request(now) : (struct motion_request){ 0 };
	struct ssc_als_attributes attributes = als_attributes;
	if (request.kind == MOTION_ATTRIBUTES) {
		uint64_t interval;
		nanoseconds_to_absolutetime(2ull * NSEC_PER_SEC, &interval);
		als_query_after = now + interval;
	}
	if (request.kind != MOTION_IDLE) {
		request.transaction = ++transaction;
		next_stream = (request.index + 1) % SSC_STREAM_COUNT;
	}
	pending = request;
	pending_calibration = (struct ace6_mag_calibration_v1){ 0 };
	pending_environment = (struct ace6_environment_reading){ 0 };
	environment_config_changed = false;
	uint64_t interval;
	nanoseconds_to_absolutetime((request.kind != MOTION_IDLE ? 1000 : 250) * (uint64_t)NSEC_PER_MSEC, &interval);
	retry_at = now + interval;
	lck_mtx_unlock(&motion_lock);
	if (!port) {
		ace6_qrtr_fresh();
	} else if (request.kind != MOTION_IDLE && send_request(port, request, &attributes) != 0) {
		lck_mtx_lock(&motion_lock);
		if (pending.kind != MOTION_IDLE && pending.transaction == request.transaction) {
			pending.kind = MOTION_IDLE;
			nanoseconds_to_absolutetime(250 * (uint64_t)NSEC_PER_MSEC, &interval);
			retry_at = now + interval;
		}
		lck_mtx_unlock(&motion_lock);
	}
}

static bool
ace6_motion_service_online(void)
{
	lck_mtx_lock(&motion_lock);
	bool online = service_port != 0;
	lck_mtx_unlock(&motion_lock);
	return online;
}

static int
motion_open(dev_t dev __unused, int flags, int mode __unused, struct proc *proc __unused)
{
	return (flags & FWRITE) ? EACCES : 0;
}

static int
motion_close(dev_t dev __unused, int flags __unused, int mode __unused, struct proc *proc __unused)
{
	return 0;
}

static int
motion_wait(uint64_t *revision, struct ace6_motion_snapshot_v2 *snapshots, unsigned count)
{
	lck_mtx_lock(&motion_lock);
	while (motion_live && *revision == motion_revision) {
		if (lck_mtx_sleep(&motion_lock, LCK_SLEEP_DEFAULT, (event_t)&motion_revision,
		    THREAD_ABORTSAFE) != THREAD_AWAKENED) {
			lck_mtx_unlock(&motion_lock);
			return EINTR;
		}
	}
	if (!motion_live) {
		lck_mtx_unlock(&motion_lock);
		return ENXIO;
	}
	*revision = motion_revision;
	for (unsigned i = 0; i < count; i++) snapshots[i] = streams[i].sample;
	lck_mtx_unlock(&motion_lock);
	return 0;
}

/* Pair before dropping motion_lock, so subscription changes cannot mix sources. */
static void
motion_read_compass(struct ace6_compass_snapshot_v1 *snapshot)
{
	*snapshot = (struct ace6_compass_snapshot_v1){ 0 };
	if (!rotv_sample.sampled_at || !rotv_sample.status || rotv_sample.received_at < compass_epoch ||
	    !mag_calibration.received_at || !mag_calibration.ssc_ticks || !mag_calibration.status ||
	    rotv_sample.ssc_ticks < mag_calibration.ssc_ticks) return;
	uint64_t max_age;
	nanoseconds_to_absolutetime(NSEC_PER_SEC / 2, &max_age);
	if (mach_absolute_time() - rotv_sample.sampled_at > max_age) return;
	/* The physical streams run at 50 Hz or faster on PLQ110. Allow two
	 * periods for delivery skew without pairing across an expired sample. */
	struct ace6_compass_snapshot_v1 pair = { .rotation = rotv_sample, .calibration = mag_calibration };
	for (unsigned i = 0; i < ACE6_MOTION_STREAMS; i++) {
		if (!motion_history_nearest(&histories[i], rotv_sample.ssc_ticks, ACE6_SSC_QTIMER_HZ / 25, &pair.raw[i])) return;
	}
	if (!pair.raw[ACE6_MOTION_MAG].sample.ssc_status ||
	    pair.raw[ACE6_MOTION_MAG].ssc_ticks < mag_calibration.ssc_ticks) return;
	*snapshot = pair;
}

static int
motion_wait_batch(struct ace6_motion_batch *batch, struct ace6_motion_compass_batch_v1 *compass)
{
	lck_mtx_lock(&motion_lock);
	while (motion_live) {
		bool changed = compass && compass->revision != motion_revision;
		for (unsigned i = 0; i < ACE6_MOTION_STREAMS; i++) {
			if (batch->streams[i].cursor != histories[i].head) changed = true;
		}
		if (changed) {
			for (unsigned i = 0; i < ACE6_MOTION_STREAMS; i++) {
				motion_history_read(&histories[i], &batch->streams[i]);
			}
			if (compass) {
				motion_read_compass(&compass->compass);
				compass->revision = motion_revision;
			}
			lck_mtx_unlock(&motion_lock);
			return 0;
		}
		if (lck_mtx_sleep(&motion_lock, LCK_SLEEP_DEFAULT, (event_t)&motion_revision,
		    THREAD_ABORTSAFE) != THREAD_AWAKENED) {
			lck_mtx_unlock(&motion_lock);
			return EINTR;
		}
	}
	lck_mtx_unlock(&motion_lock);
	return ENXIO;
}

static int
environment_read(struct ace6_environment_update *update, bool wait)
{
	lck_mtx_lock(&motion_lock);
	if (!environment_enabled) {
		lck_mtx_unlock(&motion_lock);
		return ENOTTY;
	}
	while (wait && motion_live && update->revision == environment_revision) {
		if (lck_mtx_sleep(&motion_lock, LCK_SLEEP_DEFAULT, (event_t)&environment_revision,
		    THREAD_ABORTSAFE) != THREAD_AWAKENED) {
			lck_mtx_unlock(&motion_lock);
			return EINTR;
		}
	}
	int error = motion_live ? 0 : ENXIO;
	if (!error) {
		uint64_t cursor = wait ? update->proximity_cursor : proximity_history.head;
		memset(update, 0, sizeof(*update));
		update->revision = environment_revision;
		update->proximity_cursor = proximity_history.head;
		update->proximity_generation = proximity_history.generation;
		for (unsigned i = 0; i < ACE6_ENV_CHANNELS; i++) {
			if (valid_id(streams[i + SSC_ALS].desired)) update->available |= 1u << i;
			update->channels[i] = environment[i];
		}
		proximity_history_read(&proximity_history, cursor, update);
	}
	lck_mtx_unlock(&motion_lock);
	return error;
}

static int
environment_set_proximity(uint32_t enable)
{
	if (enable > 1) return EINVAL;
	lck_mtx_lock(&motion_lock);
	int error = !environment_enabled ? ENOTTY : !motion_live ? ENXIO : 0;
	if (!error && proximity_wanted != (enable != 0)) {
		proximity_wanted = enable != 0;
		invalidate_environment(SSC_PROXIMITY);
		if (pending.kind == MOTION_IDLE) retry_at = 0;
		environment_updated();
	}
	lck_mtx_unlock(&motion_lock);
	return error;
}

static int
motion_ioctl(dev_t dev __unused, u_long cmd, caddr_t data, int flags __unused, struct proc *proc __unused)
{
	unsigned index;
	bool timed;
	switch (cmd) {
	case ACE6_SENSORS_GET_ENVIRONMENT_V2:
	case ACE6_SENSORS_WAIT_ENVIRONMENT_V2:
		return environment_read((struct ace6_environment_update *)data, cmd == ACE6_SENSORS_WAIT_ENVIRONMENT_V2);
	case ACE6_SENSORS_ENABLE_PROXIMITY:
		return environment_set_proximity(*(const uint32_t *)data);
	case ACE6_SENSORS_BIND_ALS_HID:
	case ACE6_SENSORS_UNBIND_ALS_HID:
		return ace6_ambient_light_bind_hid(*(const uint64_t *)data, cmd == ACE6_SENSORS_BIND_ALS_HID);
	case ACE6_SENSORS_GET_ROTV_V1: {
		if (stream_count <= MOTION_ROTV) return ENOTTY;
		lck_mtx_lock(&motion_lock);
		bool live = motion_live;
		struct ace6_rotv_snapshot_v1 sample = rotv_sample;
		lck_mtx_unlock(&motion_lock);
		if (!live) return ENXIO;
		uint64_t max_age;
		nanoseconds_to_absolutetime(2ull * NSEC_PER_SEC, &max_age);
		if (!sample.received_at || mach_absolute_time() - sample.received_at > max_age) return EAGAIN;
		memcpy(data, &sample, sizeof(sample));
		return 0;
	}
	case ACE6_SENSORS_GET_MAG_CAL_V1: {
		if (stream_count <= MOTION_MAG_CAL) return ENOTTY;
		struct ace6_mag_cal_snapshot_v1 *snapshot = (struct ace6_mag_cal_snapshot_v1 *)data;
		lck_mtx_lock(&motion_lock);
		int error = !motion_live ? ENXIO : !mag_calibration.received_at ? EAGAIN : 0;
		if (!error) {
			snapshot->calibration = mag_calibration;
			snapshot->raw = streams[ACE6_MOTION_MAG].sample;
		}
		lck_mtx_unlock(&motion_lock);
		return error;
	}
	case ACE6_SENSORS_WAIT_BATCH: return motion_wait_batch((struct ace6_motion_batch *)data, NULL);
	case ACE6_SENSORS_WAIT_COMPASS_BATCH_V1: {
		if (stream_count <= MOTION_ROTV) return ENOTTY;
		struct ace6_motion_compass_batch_v1 *batch = (struct ace6_motion_compass_batch_v1 *)data;
		return motion_wait_batch(&batch->motion, batch);
	}
	case ACE6_SENSORS_WAIT_MOTION: {
		struct ace6_motion_update *update = (struct ace6_motion_update *)data;
		return motion_wait(&update->revision, update->streams, ACE6_MOTION_INERTIAL_STREAMS);
	}
	case ACE6_SENSORS_WAIT_MOTION_V2: {
		struct ace6_motion_update_v2 *update = (struct ace6_motion_update_v2 *)data;
		return motion_wait(&update->revision, update->streams, ACE6_MOTION_STREAMS);
	}
	case ACE6_SENSORS_GET_ACCEL_V1: index = ACE6_MOTION_ACCEL; timed = false; break;
	case ACE6_SENSORS_GET_ACCEL_V2: index = ACE6_MOTION_ACCEL; timed = true; break;
	case ACE6_SENSORS_GET_GYRO_V1: index = ACE6_MOTION_GYRO; timed = false; break;
	case ACE6_SENSORS_GET_GYRO_V2: index = ACE6_MOTION_GYRO; timed = true; break;
	default: return ENOTTY;
	}
	lck_mtx_lock(&motion_lock);
	struct ace6_motion_snapshot_v2 sample = streams[index].sample;
	lck_mtx_unlock(&motion_lock);
	uint64_t max_age;
	nanoseconds_to_absolutetime(2ull * NSEC_PER_SEC, &max_age);
	if (sample.sample.received_at == 0 || mach_absolute_time() - sample.sample.received_at > max_age) return EAGAIN;
	memcpy(data, &sample, timed ? sizeof(sample) : sizeof(sample.sample));
	return 0;
}

static const struct cdevsw motion_cdevsw = {
	.d_open = motion_open, .d_close = motion_close, .d_read = eno_rdwrt, .d_write = eno_rdwrt,
	.d_ioctl = motion_ioctl, .d_stop = eno_stop, .d_reset = eno_reset, .d_select = eno_select,
	.d_mmap = eno_mmap, .d_strategy = eno_strat, .d_type = 0,
};

static void ace6_motion_stop(void);

static bool
ace6_motion_enabled(void)
{
	uint32_t requested = 0;
	if (PE_parse_boot_argn("ace6_motion", &requested, sizeof(requested))) return requested == 1;
	uint64_t size = 0;
	return ace6_image_file("etc", "ace6-environment", &size, NULL) != NULL;
}

static bool
ace6_motion_start(void)
{
	uint64_t ticks_per_second;
	nanoseconds_to_absolutetime(NSEC_PER_SEC, &ticks_per_second);
	motion_ap_hz = (uint32_t)ticks_per_second;
	uint32_t mag = 0;
	PE_parse_boot_argn("ace6_mag", &mag, sizeof(mag));
	switch (mag) {
	case 3: stream_count = MOTION_SSC_STREAMS; break;
	case 2: stream_count = MOTION_ROTV; break;
	case 1: stream_count = ACE6_MOTION_STREAMS; break;
	default: stream_count = ACE6_MOTION_INERTIAL_STREAMS; break;
	}
	uint64_t environment_flag_size = 0;
	environment_enabled = ace6_image_file("etc", "ace6-environment", &environment_flag_size, NULL) != NULL;
	motion_port = ace6_qrtr.open(motion_receive, motion_server, NULL);
	if (!motion_port || ace6_qrtr.lookup(motion_port, SSC_SERVICE, SSC_VERSION, 0) != 0) {
		hakios_tl("ace6-motion: SSC lookup registration failed\n");
		ace6_motion_stop();
		return false;
	}
	lck_mtx_lock(&motion_lock);
	motion_live = true;
	lck_mtx_unlock(&motion_lock);
	motion_major = cdevsw_add(-1, &motion_cdevsw);
	if (motion_major >= 0) {
		/* backboardd runs as mobile and reads the snapshots for the HID event system. */
		motion_node = devfs_make_node(makedev(motion_major, 0), DEVFS_CHAR, UID_ROOT, MOBILE_GID,
		    0440, "annibale-sensors");
	}
	if (!motion_node) {
		hakios_tl("ace6-motion: snapshot device registration failed\n");
		ace6_motion_stop();
		return false;
	}
	if (!ace6_adsp_fastrpc_start(ace6_motion_service_online)) {
		ace6_motion_stop();
		return false;
	}
	ace6_motion_poll();
	return true;
}

static void
ace6_motion_stop(void)
{
	if (!motion_port && !motion_node && motion_major < 0) return;
	if (motion_port) {
		ace6_qrtr.close(motion_port);
		motion_port = NULL;
	}
	lck_mtx_lock(&motion_lock);
	motion_live = false;
	proximity_wanted = false;
	reset_service(0);
	lck_mtx_unlock(&motion_lock);
	if (motion_node) {
		devfs_remove(motion_node);
		motion_node = NULL;
	}
	if (motion_major >= 0 && cdevsw_remove(motion_major, &motion_cdevsw) == motion_major) motion_major = -1;
}

static unsigned
motion_client_poll(void)
{
	ace6_motion_poll();
	if (environment_enabled) {
		lck_mtx_lock(&motion_lock);
		bool ready = als_validated;
		lck_mtx_unlock(&motion_lock);
		ace6_ambient_light_publish(ready);
	}
	return 25;
}

static void
motion_client_stop(void)
{
	if (environment_enabled) ace6_ambient_light_stop();
	ace6_adsp_fastrpc_stop();
	ace6_motion_stop();
}

const struct ace6_adsp_client ace6_adsp_motion_client = {
	.enabled = ace6_motion_enabled,
	.start = ace6_motion_start,
	.poll = motion_client_poll,
	.stop = motion_client_stop,
	.release = ace6_fastrpc_dma_release,
};
