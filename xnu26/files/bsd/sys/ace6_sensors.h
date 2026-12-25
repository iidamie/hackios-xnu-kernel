#ifndef _SYS_ANNIBALE_SENSORS_H_
#define _SYS_ANNIBALE_SENSORS_H_

#include <sys/ioccom.h>
#include <sys/types.h>
#include <stdint.h>

#define ACE6_SENSORS_DEVICE          "/dev/annibale-sensors"

/* Apple Vendor HID usage page (0xFF00) usages for ALS and Proximity */
#define HID_PAGE_APPLE_VENDOR           0xff00
#define HID_USAGE_APPLE_ALS             0x0004
#define HID_USAGE_APPLE_PROXIMITY       0x0008

/* Sensor sample source flags. Publication contract with input26-service: the ALS HID service
 * is registered, and the auto-brightness control loop with it fed, only while at least one of
 * HW_I2C, ADSP_SSC or INJECTED is set; the compile-time placeholder carries DEFAULT alone and
 * never reaches the system. INJECTED is asserted only by writes that carry ALS data (the als_lux
 * boot-arg, the kern.annibale.als_lux sysctl, lux or plain-number writes and whole-sample writes
 * to /dev/annibale-sensors); proximity-only writes must not assert it, or the placeholder
 * als_lux would become publishable. */
#define ACE6_SENSOR_SRC_DEFAULT      (1u << 0)
#define ACE6_SENSOR_SRC_HW_I2C       (1u << 1)
#define ACE6_SENSOR_SRC_ADSP_SSC     (1u << 2)
#define ACE6_SENSOR_SRC_INJECTED     (1u << 3)
#define ACE6_SENSOR_SRC_FRONT_OK     (1u << 4)
#define ACE6_SENSOR_SRC_BACK_OK      (1u << 5)

/* K90 (annibale, SM8750) factory calibration defaults from persist/sensors */
#define ACE6_GLS6151_I2C_ADDR       0x31
#define ACE6_GLS6151_IRQ_GPIO       163
#define ACE6_GLS6151_PROX_OFFSET    585
#define ACE6_GLS6151_PROX_NEAR      1041
#define ACE6_GLS6151_PROX_FAR       747

#define ACE6_STK6A2X_I2C_ADDR       0x47
#define ACE6_STK6A2X_IRQ_GPIO       35

struct ace6_sensor_sample {
	uint64_t timestamp;             /* mach_absolute_time() of latest update */
	uint32_t als_lux;               /* calibrated ambient light illuminance in lux */
	uint32_t clear_raw;             /* front ALS clear channel raw count */
	uint32_t ir_raw;                /* front ALS IR channel raw count */
	uint32_t prox_raw;              /* proximity raw ADC count (crosstalk baseline = 585) */
	uint16_t prox_distance_mm;      /* estimated distance in mm (0 = near, 50 = far) */
	uint8_t  prox_near;             /* 1 = near (detected), 0 = far */
	uint8_t  source_flags;          /* ANNIBALE_SENSOR_SRC_* bitmask */
};

struct ace6_sensors_state {
	struct ace6_sensor_sample sample;
	uint32_t back_als_lux;          /* rear ALS (stk6a2x) illuminance in lux */
	uint32_t prox_crosstalk;        /* proximity crosstalk baseline offset (default 585) */
	uint32_t prox_near_thresh;      /* proximity near threshold (default 1041) */
	uint32_t prox_far_thresh;       /* proximity far threshold (default 747) */
	uint32_t als_scale_milli;       /* ALS calibration multiplier in milli-units (1000 = 1.0x) */
	uint32_t front_irq_gpio;        /* TLMM GPIO 163 pin state */
	uint32_t back_irq_gpio;         /* TLMM GPIO 35 pin state */
	uint32_t poll_count;            /* cumulative sensor poll/update count */
};

#define ACE6_SENSORS_GET_STATE       _IOR('S', 1, struct ace6_sensors_state)
#define ACE6_SENSORS_SET_STATE       _IOW('S', 2, struct ace6_sensor_sample)
#define ACE6_SENSORS_CALIBRATE       _IOWR('S', 3, struct ace6_sensors_state)

/* Opt-in diagnostic; EAGAIN until a fresh SSC sample is available. */
struct ace6_accel_snapshot_v1 {
	uint64_t received_at;           /* AP mach_absolute_time(), not the SSC sample clock */
	uint64_t ssc_status;            /* raw SSC status; missing protobuf field decodes as 0 */
	uint32_t sequence;              /* accepted finite SSC samples since boot, modulo 2^32 */
	int32_t sensor_xyz_milli[3];    /* SSC axes: mm/s², mrad/s, or milli-microtesla by sensor */
};
#define ACE6_SENSORS_GET_ACCEL_V1    _IOR('S', 4, struct ace6_accel_snapshot_v1)

typedef struct ace6_accel_snapshot_v1 ace6_motion_snapshot_v1;
#define ACE6_SENSORS_GET_GYRO_V1     _IOR('S', 5, ace6_motion_snapshot_v1)

/* Per-channel AP receive times are zero until that channel has a valid sample. */
struct ace6_environment_snapshot_v1 {
	struct ace6_sensor_sample sample;
	uint64_t als_received_at;
	uint64_t prox_received_at;
};
#define ACE6_SENSORS_GET_ENVIRONMENT_V1 _IOR('S', 6, struct ace6_environment_snapshot_v1)

/* Each timestamp belongs to this sample. The SSC clock has not been aligned to Mach time. */
struct ace6_motion_snapshot_v2 {
	ace6_motion_snapshot_v1 sample;
	uint64_t ssc_ticks;
	uint64_t flags;
};
#define ACE6_MOTION_HAS_SSC_TICKS  (1ULL << 0)
#define ACE6_SENSORS_GET_ACCEL_V2  _IOR('S', 4, struct ace6_motion_snapshot_v2)
#define ACE6_SENSORS_GET_GYRO_V2   _IOR('S', 5, struct ace6_motion_snapshot_v2)

enum { ACE6_MOTION_ACCEL, ACE6_MOTION_GYRO, ACE6_MOTION_INERTIAL_STREAMS,
	ACE6_MOTION_MAG = ACE6_MOTION_INERTIAL_STREAMS, ACE6_MOTION_STREAMS };

/* Wait for a new sample or invalidation, then read both streams under one lock. */
struct ace6_motion_update {
	uint64_t revision;             /* initialize to zero; pass the last value on each read */
	struct ace6_motion_snapshot_v2 streams[ACE6_MOTION_INERTIAL_STREAMS];
};
#define ACE6_SENSORS_WAIT_MOTION _IOWR('S', 12, struct ace6_motion_update)

struct ace6_motion_update_v2 {
	uint64_t revision;
	struct ace6_motion_snapshot_v2 streams[ACE6_MOTION_STREAMS];
};
#define ACE6_SENSORS_WAIT_MOTION_V2 _IOWR('S', 13, struct ace6_motion_update_v2)

#define ACE6_MOTION_BATCH_SIZE 16
#define ACE6_MOTION_CURSOR_LATEST UINT64_MAX

struct ace6_motion_frame {
	struct ace6_motion_snapshot_v2 snapshot;
	uint64_t sampled_at; /* estimated AP Mach time of the SSC sample, 0 if unavailable */
};

struct ace6_motion_batch_stream {
	/* Start at 0 for history or LATEST for live delivery. Echo the returned cursor. */
	uint64_t cursor;
	uint32_t count;
	uint32_t discontinuity; /* queued data was overwritten or the stream was invalidated */
	struct ace6_motion_frame frames[ACE6_MOTION_BATCH_SIZE];
};

struct ace6_motion_batch {
	struct ace6_motion_batch_stream streams[ACE6_MOTION_STREAMS];
};
#define ACE6_SENSORS_WAIT_BATCH _IOWR('S', 14, struct ace6_motion_batch)

/* Latest on-change SSC calibration. Coefficients are IEEE-754 binary32 bits.
 * Presence is independent of accuracy (0 = unreliable, 3 = high). */
#define ACE6_MAG_CAL_BIAS    (1u << 0)
#define ACE6_MAG_CAL_SCALE   (1u << 1)
#define ACE6_MAG_CAL_MATRIX  (1u << 2)
#define ACE6_MAG_CAL_ID      (1u << 3)
struct ace6_mag_calibration_v1 {
	uint64_t received_at;    /* AP mach_absolute_time() */
	uint64_t ssc_ticks;      /* apply only to samples at or after these SSC ticks */
	uint32_t flags;
	uint32_t status;
	uint32_t cal_id;
	uint32_t bias[3];        /* in microtesla */
	uint32_t scale[3];
	uint32_t matrix[9];      /* row-major */
};

/* Latest calibration and physical sample from the same subscription lifetime.
 * The sample can still predate the calibration or lack an SSC timestamp. */
struct ace6_mag_cal_snapshot_v1 {
	struct ace6_mag_calibration_v1 calibration;
	struct ace6_motion_snapshot_v2 raw;
};
#define ACE6_SENSORS_GET_MAG_CAL_V1 _IOR('S', 15, struct ace6_mag_cal_snapshot_v1)

/* SSC rotv orientation from East-North-Up to device coordinates. */
struct ace6_rotv_snapshot_v1 {
	uint64_t received_at;    /* AP mach_absolute_time() */
	uint64_t sampled_at;     /* projected AP time, 0 if unavailable */
	uint64_t ssc_ticks;
	uint32_t xyzw[4];        /* unit quaternion as IEEE-754 binary32 bits */
	uint32_t status;         /* SSC reliability, 0–3 */
	uint32_t sequence;
};
#define ACE6_SENSORS_GET_ROTV_V1 _IOR('S', 16, struct ace6_rotv_snapshot_v1)

/* Coherent SSC capture for the native compass. A zero rotation timestamp
 * means the necessary streams or a time-matched calibration are unavailable. */
struct ace6_compass_snapshot_v1 {
	struct ace6_rotv_snapshot_v1 rotation;
	struct ace6_motion_snapshot_v2 raw[ACE6_MOTION_STREAMS];
	struct ace6_mag_calibration_v1 calibration;
};

struct ace6_motion_compass_batch_v1 {
	struct ace6_motion_batch motion;
	uint64_t revision; /* Start at zero. Echo it along with the motion cursors. */
	struct ace6_compass_snapshot_v1 compass;
};
#define ACE6_SENSORS_WAIT_COMPASS_BATCH_V1 _IOWR('S', 17, struct ace6_motion_compass_batch_v1)

enum { ACE6_ENV_ALS, ACE6_ENV_PROXIMITY, ACE6_ENV_CHANNELS };
#define ACE6_ENV_PROXIMITY_QUEUE 16

struct ace6_environment_reading {
	uint64_t received_at; /* zero until a valid sample, even when the measured value is zero */
	uint64_t ssc_ticks;
	uint32_t value;       /* ALS: lux as binary32 bits. Proximity: zero far, one near. */
	uint32_t status;      /* SSC accuracy, 0–3 */
};

struct ace6_environment_update {
	uint64_t revision; /* start at zero, echo for the next wait */
	uint64_t proximity_cursor; /* echo with revision to drain near/far transitions */
	uint64_t proximity_generation; /* advances when pending edges are invalidated */
	uint32_t available;        /* channels known to SSC, 1u << ACE6_ENV_* */
	uint32_t proximity_count;
	struct ace6_environment_reading channels[ACE6_ENV_CHANNELS];
	struct ace6_environment_reading proximity_edges[ACE6_ENV_PROXIMITY_QUEUE];
};
#define ACE6_SENSORS_GET_ENVIRONMENT_V2 _IOR('S', 18, struct ace6_environment_update)
#define ACE6_SENSORS_WAIT_ENVIRONMENT_V2 _IOWR('S', 19, struct ace6_environment_update)
#define ACE6_SENSORS_ENABLE_PROXIMITY _IOW('S', 20, uint32_t)
#define ACE6_SENSORS_BIND_ALS_HID _IOW('S', 21, uint64_t)
#define ACE6_SENSORS_UNBIND_ALS_HID _IOW('S', 22, uint64_t)

#ifdef KERNEL
void ace6_sensors_init(void);
void ace6_sensors_report(uint32_t als_lux, uint32_t clear_raw, uint32_t ir_raw,
    uint32_t prox_raw, uint8_t prox_near, uint8_t source_flags);
#endif

#endif /* _SYS_ANNIBALE_SENSORS_H_ */
