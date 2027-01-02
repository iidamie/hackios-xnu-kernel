/* SPDX-License-Identifier: MIT */
/* PLQ110 battery telemetry and wired charging on the existing ADSP worker. */
#include <kern/clock.h>
#include <kern/locks.h>
#include <mach/mach_time.h>
#include <pexpert/pexpert.h>
#include <sys/errno.h>
#include <string.h>
#include <sys/ace6_adsp.h>
#include <sys/ace6_battery.h>
#include <sys/ace6_usb.h>
#include <sys/board/input.h>
#include "../adsp/ace6_adsp_pmic.h"
#include "Ace6WiredPolicy.h"
#include "Ace6DcpAicl.h"
#include "Ace6ChargeCv.h"
#include "Ace6ChargeVotes.h"
#include "Ace6UfcsLimits.h"
#include "Ace6UfcsMonitor.h"
#include "ace6_buck.h"
#include "ace6_usbtemp.h"
#include "ace6_usbdischg.h"
#include "ace6_power_i2c.h"

extern void hakios_tl(const char *format, ...) __printflike(1, 2);

#include "ace6_ufcs_provider.inc"

enum {
	BATT_RESPONSE_MS = 1000, BATT_PERIOD_MS = 2000, BATT_INITIAL_MS = 15000,
	BATT_USB_FRESH_MS = 10000, BATT_USB_DETAIL_RETRY_MS = 10000,
};
static const unsigned battery_round[] = {
	ACE6_USB_ONLINE, ACE6_BATT_PRESENT, ACE6_BATT_CAPACITY, ACE6_BATT_VOLTAGE, ACE6_BATT_CURRENT,
	ACE6_BATT_TEMP, ACE6_USB_VOLTAGE, ACE6_USB_CURRENT, ACE6_USB_TYPE, ACE6_BATT_STATUS, ACE6_USB_ONLINE,
};
static const unsigned usb_round[] = {
	ACE6_USB_IN_STATUS, ACE6_USB_VOLTAGE, ACE6_USB_CURRENT, ACE6_USB_TYPE, ACE6_USB_IN_STATUS,
};
static const unsigned charge_probe_round[] = {
	ACE6_USB_IN_STATUS, ACE6_USB_VOLTAGE, ACE6_USB_CURRENT, ACE6_USB_TYPE,
	ACE6_BATT_STATUS, ACE6_BATT_CHG_EN, ACE6_BATT_CAPACITY, ACE6_USB_IN_STATUS,
};
static const unsigned charge_policy_round[] = {
	ACE6_USB_IN_STATUS, ACE6_USB_VOLTAGE, ACE6_USB_CURRENT, ACE6_USB_TYPE,
	ACE6_BATT_CHARGER_STATE, ACE6_USB_IN_STATUS,
};
static const unsigned sdp_qualification_round[] = {
	ACE6_USB_IN_STATUS, ACE6_USB_VOLTAGE, ACE6_USB_CURRENT, ACE6_USB_TYPE,
	ACE6_USB_PORT_LIMIT, ACE6_USB_POWER_ROLE, ACE6_USB_CID, ACE6_USB_MOISTURE,
	ACE6_BATT_PRESENT, ACE6_BATT_FW_AUTH, ACE6_BATT_FW_HMAC,
	ACE6_USB_INPUT_LIMIT, ACE6_BATT_CHG_EN, ACE6_BATT_FCC, ACE6_BATT_FV_RAW,
	ACE6_BATT_CHARGER_STATE, ACE6_USB_IN_STATUS,
};
static const unsigned dcp_qualification_round[] = {
	ACE6_USB_IN_STATUS, ACE6_USB_VOLTAGE, ACE6_USB_CURRENT, ACE6_USB_TYPE, ACE6_USB_SUBTYPE,
	ACE6_USB_PORT_LIMIT, ACE6_USB_POWER_ROLE, ACE6_USB_CID, ACE6_USB_MOISTURE,
	ACE6_BATT_PRESENT, ACE6_BATT_FW_AUTH, ACE6_BATT_FW_HMAC,
	ACE6_USB_INPUT_LIMIT, ACE6_BATT_CHG_EN, ACE6_BATT_FCC, ACE6_BATT_FV_RAW,
	ACE6_BATT_CHARGER_STATE, ACE6_USB_IN_STATUS,
};
static LCK_GRP_DECLARE(usb_lock_group, "ace6-battery-usb");
static LCK_MTX_DECLARE(usb_lock, &usb_lock_group);
static struct ace6_battery_usb usb_sample = {
	.online = -1, .voltage_uv = -1, .current_ua = -1, .type = -1,
};
static uint64_t usb_updated_ms;
static uint32_t usb_generation;
static bool display_on = true;

void
ace6_battery_display_power(bool on)
{
	__atomic_store_n(&display_on, on, __ATOMIC_RELEASE);
}

enum battery_aicl_phase {
	BATT_AICL_IDLE, BATT_AICL_SET, BATT_AICL_SETTLE, BATT_AICL_COLLAPSE,
	BATT_AICL_VOLTAGE, BATT_AICL_FINAL, BATT_AICL_READBACK,
};

enum battery_qc2_phase {
	BATT_QC2_IDLE, BATT_QC2_CLAMP, BATT_QC2_READ_CLAMP, BATT_QC2_SET,
	BATT_QC2_SETTLE, BATT_QC2_READ_VBUS,
};

struct battery_sdp_readback {
	int32_t icl_ua, output_enabled, fcc_ua, fv_raw;
	int32_t cid, moisture, firmware_auth, firmware_hmac;
	enum ace6_typec_attachment typec;
	struct ace6_pmic_typec port;
	struct ace6_pmic_chgr chgr;
};

enum battery_ufcs_phase {
	BATT_UFCS_IDLE, BATT_UFCS_CHECK_IDLE, BATT_UFCS_CHECK_MOS, BATT_UFCS_WAIT_BTB, BATT_UFCS_PROVIDER,
	BATT_UFCS_PROVISION, BATT_UFCS_START,
	BATT_UFCS_WAIT_HANDSHAKE, BATT_UFCS_DEVICE_LOW, BATT_UFCS_DEVICE_HIGH,
	BATT_UFCS_WAIT_VERIFY, BATT_UFCS_VERIFY,
	BATT_UFCS_WAIT_PDO, BATT_UFCS_READ_PDO, BATT_UFCS_WAIT_EMARK, BATT_UFCS_READ_EMARK,
	BATT_UFCS_WAIT_POWER, BATT_UFCS_READ_POWER, BATT_UFCS_PROBE_VBUS,
	BATT_UFCS_READ_ADSP_MOS, BATT_UFCS_PDO_CHECK_MOISTURE, BATT_UFCS_PDO_SUSPEND_BUCK,
	BATT_UFCS_WAIT_PDO_POWER,
	BATT_UFCS_PDO_REQUEST, BATT_UFCS_PDO_SOURCE_LOW, BATT_UFCS_PDO_SOURCE_HIGH,
	BATT_UFCS_PDO_VERIFY_VBUS, BATT_UFCS_PDO_VERIFY_MOS, BATT_UFCS_BYPASS_WAIT_GAUGE, BATT_UFCS_PUMP_SETTLE,
	BATT_UFCS_PUMP_SM_PERIOD,
	BATT_UFCS_EXIT_STOP_PUMP,
	BATT_UFCS_EXIT_CHECK, BATT_UFCS_EXIT, BATT_UFCS_EXIT_MOS, BATT_UFCS_EXIT_PUMP,
	BATT_UFCS_EXIT_INPUT, BATT_UFCS_EXIT_VBUS, BATT_UFCS_EXIT_SM_PERIOD,
};

struct battery_ufcs {
	enum battery_ufcs_phase phase;
	struct ace6_ufcs_caps caps;
	struct ace6_ufcs_pdo_transaction pdo;
	struct ace6_ufcs_source_info source;
	struct ace6_ufcs_input_epoch source_epoch;
	struct ace6_ufcs_btb_window btb;
	struct ace6_ufcs_monitor pump_monitor;
	struct ace6_ufcs_curve pump_curve;
	struct ace6_ufcs_session_id session, request_session, idle_session;
	struct ace6_ufcs_provider_reply provider;
	struct ace6_pmic_sample response;
	enum ace6_ufcs_verdict verdict;
	struct ace6_ufcs_session_id verified_session;
	unsigned notices, exit_polls, impedance_samples;
	uint32_t info_low, source_low, last_pdo_mv;
	uint64_t due_ms, deadline_ms, pump_retry_ms, input_deadline_ms;
	uint64_t ramp_deadline_ms, gauge_request, gauge_deadline_ms;
	uint64_t source_started_ms, source_deadline_ms, pdo_valid_through_ms;
	int32_t pdo_vbus_uv, last_pdo_vbus_uv;
	bool attempted, waiting, owns_session, exit_sent, foreign_session, exit_input_present;
	bool owns_pump, pump_stop_requested, input_waiting, response_ready;
	bool pump_adjustment_sampled, impedance_complete, impedance_interrupted, sm_period_owned;
	bool verified_adapter, buck_suspend_queued;
};

/* Only the ADSP worker accesses this state. The GLINK transport owns the reply slot. */
static struct {
	int32_t value[ACE6_BATT_QUERY_COUNT];
	bool charge_probe_timed_out[ACE6_BATT_QUERY_COUNT];
	uint64_t usb_detail_retry_ms[ACE6_BATT_QUERY_COUNT];
	int32_t first_online, last_external, last_status;
	int32_t last_sdp_role;
	enum ace6_typec_attachment typec;
	struct ace6_pmic_typec port;
	struct ace6_pmic_chgr chgr;
	struct ace6_usbtemp_status last_connector;
	struct ace6_wired_limits last_sdp;
	struct ace6_charge_votes last_votes;
	struct battery_sdp_readback last_readback;
	struct ace6_wired_gear sdp_gear;
	unsigned step;
	uint64_t due_ms, deadline_ms, initial_ms;
	bool waiting, confirmed, initial_warned, usb_only, usb_dirty, charge_probe, charge_policy, sdp_qualify;
	struct ace6_charge_cv cv_record;
	struct ace6_wired_temp_state temp_state;
	struct ace6_wired_fv_state fv_state;
	struct ace6_wired_write set_plan[ACE6_WIRED_START_WRITES];
	struct ace6_wired_input set_input;
	struct ace6_wired_limits set_limits;
	unsigned set_count, set_step;
	enum ace6_pmic_control set_control;
	uint32_t set_value, requested_icl_ua, requested_fcc_ua, requested_fv_mv;
	uint64_t set_deadline_ms;
	bool setting, set_waiting, set_update, policy_stopped, policy_stop_failed, policy_enabled_once;
	bool sdp_reported, native_policy, cv_available;
	bool dcp_policy, aicl_valid, aicl_waiting;
	int32_t active_type;
	bool qc2_policy;
	bool qc3_compat;
	bool ufcs_probe, ufcs_auth, ufcs_initial_pdo, ufcs_bypass_probe, ufcs_pump_probe;
	bool ufcs_current_probe, ufcs_impedance_probe;
	struct battery_ufcs ufcs;
	struct {
		enum battery_qc2_phase phase;
		struct ace6_wired_input input;
		struct ace6_wired_limits limits;
		unsigned target_mv, attempts, abnormal;
		uint64_t due_ms, deadline_ms, retry_ms, detect_until_ms, verify_high_after_ms;
		bool waiting, detect_attempted, may_be_high, high_verified, low_failed, boost_disabled;
	} qc2;
	struct {
		unsigned step;
		uint64_t due_ms, deadline_ms;
		int32_t type;
		bool started, waiting, dirty;
	} qc2_exit;
	uint64_t vbus_sample_ms;
	enum battery_aicl_phase aicl_phase;
	struct ace6_dcp_aicl aicl;
	struct ace6_wired_input aicl_input;
	struct ace6_wired_limits aicl_limits;
	uint32_t aicl_result_ua, aicl_target_ua;
	uint64_t aicl_due_ms, aicl_deadline_ms, aicl_retry_ms;
	unsigned aicl_retries;
	struct {
		bool active, applied, waiting, recovering;
		unsigned step;
		uint64_t due_ms, deadline_ms;
	} protection;
} battery;

static uint64_t
battery_now_ms(void)
{
	uint64_t ns;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / NSEC_PER_MSEC;
}

unsigned
ace6_battery_mode(void)
{
	uint32_t enabled = 0;
	PE_parse_boot_argn("ace6_battmgr", &enabled, sizeof(enabled));
	return enabled;
}

static bool
battery_enabled(void)
{
	unsigned mode = ace6_battery_mode();
	return mode == ACE6_BATTERY_PMIC || ace6_battery_is_sn28(mode);
}

static bool
battery_start(void)
{
	battery.initial_ms = battery_now_ms() + BATT_INITIAL_MS;
	unsigned mode = ace6_battery_mode();
	battery.usb_only = ace6_battery_is_sn28(mode);
	battery.charge_probe = mode == ACE6_BATTERY_SN28_CHARGE_PROBE;
	battery.qc3_compat = mode == ACE6_BATTERY_SN28_QC3_COMPAT_POLICY;
	if (battery.qc3_compat) hakios_tl("ace6-battery: QC3 fixed-voltage qualification\n");
	battery.qc2_policy = mode == ACE6_BATTERY_SN28_QC2_POLICY || battery.qc3_compat;
	battery.ufcs_auth = false;
	battery.ufcs_impedance_probe = mode == ACE6_BATTERY_SN28_UFCS_IMPEDANCE_PROBE;
	battery.ufcs_current_probe = mode == ACE6_BATTERY_SN28_UFCS_CURRENT_PROBE || battery.ufcs_impedance_probe;
	battery.ufcs_pump_probe = mode == ACE6_BATTERY_SN28_UFCS_PUMP_PROBE || battery.ufcs_current_probe;
	battery.ufcs_bypass_probe = mode == ACE6_BATTERY_SN28_UFCS_BYPASS_PROBE || battery.ufcs_pump_probe;
	battery.ufcs_initial_pdo = mode == ACE6_BATTERY_SN28_UFCS_INITIAL_PDO || battery.ufcs_bypass_probe;
	battery.ufcs_probe = mode == ACE6_BATTERY_SN28_UFCS_PROBE;
	if (battery.ufcs_probe) hakios_tl("ace6-battery: UFCS capability qualification\n");
	battery.ufcs = (struct battery_ufcs){ 0 };
	battery.dcp_policy = mode == ACE6_BATTERY_SN28_DCP_POLICY || battery.qc2_policy || battery.ufcs_probe;
	memset(&battery.qc2, 0, sizeof(battery.qc2));
	memset(&battery.qc2_exit, 0, sizeof(battery.qc2_exit));
	battery.native_policy = ace6_battery_has_wired_policy(mode);
	battery.sdp_qualify = battery.native_policy || mode == ACE6_BATTERY_SN28_SDP_QUALIFY;
	ace6_wired_temp_state_init(&battery.temp_state);
	ace6_wired_reset_fv_over(&battery.fv_state);
	battery.setting = false;
	battery.set_waiting = false;
	battery.policy_stopped = false;
	battery.policy_stop_failed = false;
	battery.policy_enabled_once = false;
	battery.active_type = -1;
	battery.aicl_phase = BATT_AICL_IDLE;
	battery.aicl_valid = battery.aicl_waiting = false;
	battery.aicl_retry_ms = 0;
	battery.aicl_retries = ACE6_DCP_RERUN_MAX;
	memset(&battery.protection, 0, sizeof(battery.protection));
	if (battery.native_policy) {
		uint8_t raw[ACE6_CHARGE_CV_RECORD_SIZE];
		battery.cv_available = ace6_ufs_charge_cv_record(raw) &&
		    ace6_charge_cv_decode(raw, sizeof(raw), &battery.cv_record);
	}
	battery.sdp_reported = false;
	battery.sdp_gear.valid = false;
	battery.charge_policy = mode == ACE6_BATTERY_SN28_CHARGE_POLICY || battery.sdp_qualify;
	if (!ace6_adsp_pmic_start(battery.usb_only)) return false;
	if (mode == ACE6_BATTERY_SN28_UFCS_AUTH || battery.ufcs_initial_pdo) {
		battery.ufcs_probe = battery.ufcs_auth = battery_ufcs_provider_start();
		battery.dcp_policy = true;
		hakios_tl("ace6-battery: UFCS 5V authorization endpoint ready=%u\n", (unsigned)battery.ufcs_auth);
		if (battery.ufcs_initial_pdo) hakios_tl("ace6-battery: UFCS initial PDO qualification\n");
		if (battery.ufcs_bypass_probe) hakios_tl("ace6-battery: UFCS BYPASS voltage qualification\n");
		if (battery.ufcs_current_probe) hakios_tl("ace6-battery: UFCS loaded current qualification\n");
		else if (battery.ufcs_pump_probe) hakios_tl("ace6-battery: UFCS 800 mA physical pump qualification\n");
		if (battery.ufcs_impedance_probe) hakios_tl("ace6-battery: UFCS preliminary impedance qualification\n");
	}
	if (battery.sdp_qualify && !ace6_usbdischg_start(battery.native_policy))
		hakios_tl("ace6-battery: PM8550VS USB discharge GPIO not ready\n");
	if (battery.sdp_qualify && !ace6_usbtemp_start(battery.ufcs_probe))
		hakios_tl("ace6-battery: SDP connector ADC unavailable\n");
	return true;
}

uint32_t
ace6_battery_usb_generation(void)
{
	return __atomic_load_n(&usb_generation, __ATOMIC_ACQUIRE);
}

struct ace6_battery_usb
ace6_battery_usb_snapshot(void)
{
	struct ace6_battery_usb sample = {
		.online = -1, .voltage_uv = -1, .current_ua = -1, .type = -1,
	};
	lck_mtx_lock(&usb_lock);
	if (usb_sample.online >= 0 && battery_now_ms() - usb_updated_ms < BATT_USB_FRESH_MS) {
		sample = usb_sample;
	}
	sample.generation = ace6_battery_usb_generation();
	lck_mtx_unlock(&usb_lock);
	return sample;
}

static void
battery_invalidate_charge_status(bool input_changed)
{
	if (!battery.charge_policy) return;
	battery.sdp_reported = false;
	battery.sdp_gear.valid = false;
	if (battery.sdp_qualify && input_changed) ace6_usbtemp_invalidate();
	lck_mtx_lock(&usb_lock);
	bool changed = usb_sample.status != ACE6_BATT_STATUS_UNKNOWN;
	if (changed) {
		usb_sample.status = ACE6_BATT_STATUS_UNKNOWN;
		__atomic_add_fetch(&usb_generation, 1, __ATOMIC_RELEASE);
	}
	lck_mtx_unlock(&usb_lock);
	if (changed) ace6_sn28_usb_changed();
}

static void
battery_publish_usb(uint64_t now, int32_t present, bool with_telemetry)
{
	struct ace6_battery_usb sample = {
		.online = present, .voltage_uv = -1, .current_ua = -1, .type = -1,
	};
	if (with_telemetry && present) {
		sample.voltage_uv = battery.value[ACE6_USB_VOLTAGE];
		sample.current_ua = battery.value[ACE6_USB_CURRENT];
		sample.type = battery.value[ACE6_USB_TYPE];
		int32_t charger_state = battery.value[ACE6_BATT_CHARGER_STATE];
		if (battery.charge_policy && charger_state >= 0) sample.status = charger_state;
	}
	lck_mtx_lock(&usb_lock);
	bool input_changed = present != usb_sample.online;
	bool changed = input_changed || now - usb_updated_ms >= BATT_USB_FRESH_MS ||
	    (with_telemetry && (sample.status != usb_sample.status || sample.type != usb_sample.type ||
	    (sample.voltage_uv < 0) != (usb_sample.voltage_uv < 0) ||
	    (sample.current_ua < 0) != (usb_sample.current_ua < 0)));
	if (changed || with_telemetry) {
		usb_sample = sample;
		usb_updated_ms = now;
	}
	if (changed) __atomic_add_fetch(&usb_generation, 1, __ATOMIC_RELEASE);
	lck_mtx_unlock(&usb_lock);
	if (input_changed) {
		memset(battery.usb_detail_retry_ms, 0, sizeof(battery.usb_detail_retry_ms));
		if (battery.charge_probe) {
			memset(battery.charge_probe_timed_out, 0, sizeof(battery.charge_probe_timed_out));
		}
	}
	if (changed) ace6_sn28_usb_changed();
	if (input_changed) hakios_tl("ace6-battery: PMIC USB input present=%d\n", present);
	battery.confirmed = true;
}

static void
battery_publish(void)
{
	const int32_t *value = battery.value;
	struct hakios_battery_state state = {
		.size = sizeof(state),
		.percent_hundredths = value[ACE6_BATT_CAPACITY],
		.voltage_uv = value[ACE6_BATT_VOLTAGE],
		.current_ua = value[ACE6_BATT_CURRENT],
		.temperature_hundredths = value[ACE6_BATT_TEMP],
		.present = value[ACE6_BATT_PRESENT],
		.external = value[ACE6_USB_ONLINE],
		.status = value[ACE6_BATT_STATUS],
		.usb_type = value[ACE6_USB_TYPE],
		.usb_voltage_uv = value[ACE6_USB_VOLTAGE],
		.usb_current_ua = value[ACE6_USB_CURRENT],
	};
	hakios_battery_report(&state);
	if (!battery.confirmed || state.external != battery.last_external || state.status != battery.last_status) {
		hakios_tl("ace6-battery: PMIC sample soc=%d/100%% present=%d external=%d status=%d "
		    "battery_uV=%d battery_uA=%d temp_centi=%d usb_type=%d usb_uV=%d usb_uA=%d\n",
		    state.percent_hundredths, state.present, state.external, state.status,
		    state.voltage_uv, state.current_ua, state.temperature_hundredths,
		    state.usb_type, state.usb_voltage_uv, state.usb_current_ua);
	}
	battery.confirmed = true;
	battery.last_external = state.external;
	battery.last_status = state.status;
}

static bool
battery_sdp_query(unsigned query)
{
	return battery.sdp_qualify && (query == ACE6_USB_PORT_LIMIT || query == ACE6_USB_POWER_ROLE ||
	    query == ACE6_USB_SUBTYPE || query == ACE6_USB_COLLAPSE ||
	    query == ACE6_USB_CID || query == ACE6_USB_MOISTURE ||
	    query == ACE6_BATT_FW_AUTH || query == ACE6_BATT_FW_HMAC ||
	    query == ACE6_BATT_PRESENT || query == ACE6_USB_INPUT_LIMIT || query == ACE6_BATT_CHG_EN ||
	    query == ACE6_BATT_FCC || query == ACE6_BATT_FV_RAW);
}

static bool
battery_usb_detail(unsigned query)
{
	return query == ACE6_USB_VOLTAGE || query == ACE6_USB_CURRENT || query == ACE6_USB_TYPE ||
	    query == ACE6_BATT_CHARGER_STATE || battery_sdp_query(query);
}

static void battery_restart(uint64_t deadline_ms);
static bool battery_check_notice(void);

static bool
battery_fixed_qc_type(int32_t type, int32_t subtype)
{
	return battery.qc2_policy && ace6_wired_fixed_qc_type(type, subtype, battery.qc3_compat);
}

static bool
battery_supported_type(void)
{
	int32_t type = battery.value[ACE6_USB_TYPE];
	int32_t subtype = battery.value[ACE6_USB_SUBTYPE];
	if (!battery.dcp_policy) return type == ACE6_USB_TYPE_SDP;
	return ace6_wired_plain_type(type, subtype) ||
	    battery_fixed_qc_type(type, subtype);
}

static bool
battery_dcp_type(int32_t type)
{
	return battery.dcp_policy && (type == ACE6_USB_TYPE_DCP || type == ACE6_USB_TYPE_BRICK_ID);
}

static bool
battery_connector_safe(struct ace6_usbtemp_status connector)
{
	return connector.fresh && !connector.checking && !connector.trip && !connector.cooldown &&
	    connector.recovery == ACE6_USBTEMP_RECOVERY_IDLE;
}

static bool
battery_discharge_safe(void)
{
	struct ace6_usbdischg_state discharge;
	return ace6_usbdischg_snapshot(&discharge) && discharge.writable &&
	    ace6_pmic_gpio_output_valid(&discharge.gpio, false);
}

static void
battery_begin_sdp_stop(void)
{
	battery.aicl_valid = false;
	battery.aicl_phase = BATT_AICL_IDLE;
	battery.set_count = ace6_wired_stop_plan(battery.set_plan);
	battery.set_step = 0;
	battery.setting = true;
	battery.set_waiting = false;
	battery.set_update = false;
	battery.policy_stopped = true;
	battery.policy_stop_failed = false;
}

static void
battery_schedule_sdp_plan(const struct ace6_wired_input *input,
    const struct ace6_wired_limits *limits)
{
	if (!battery.native_policy || battery.setting || !input || !limits) return;
	if (limits->blocked || battery.policy_stop_failed) {
		if (battery.policy_stopped && !battery.policy_stop_failed) return;
		battery_begin_sdp_stop();
		return;
	}
	struct ace6_wired_limits effective = *limits;
	const bool adjustable_icl = battery_dcp_type(input->usb_type) || input->fixed_qc;
	if (adjustable_icl) {
		effective.icl_ua = battery.aicl_valid && battery.aicl_target_ua == limits->icl_ua ?
		    battery.aicl_result_ua : 500000;
		if (effective.icl_ua > limits->icl_ua) effective.icl_ua = limits->icl_ua;
	}
	limits = &effective;
	const bool update = battery.policy_enabled_once && !battery.policy_stopped;
	unsigned count = 0;
	if (update) {
		/* A missing or inhibited readback cannot authorize an automatic
		 * restart. Independent protection stops above still take effect. */
		if (battery.value[ACE6_BATT_CHG_EN] != 1 ||
		    battery.value[ACE6_USB_INPUT_LIMIT] <= 0) return;
		/* OnePlus WIRED_ICL, WIRED_FCC and FV callbacks apply each effective
		 * vote independently. An update must not cycle output or release ICL.
		 * Use the last acknowledged AP targets for FCC and FV. */
		if (battery.requested_icl_ua != limits->icl_ua ||
		    battery.value[ACE6_USB_INPUT_LIMIT] > (int32_t)limits->icl_ua)
			battery.set_plan[count++] = (struct ace6_wired_write){ ACE6_PMIC_SET_ICL_UA, limits->icl_ua };
		if (battery.requested_fcc_ua != limits->fcc_ua)
			battery.set_plan[count++] = (struct ace6_wired_write){ ACE6_PMIC_SET_FCC_UA, limits->fcc_ua };
		if (battery.requested_fv_mv != limits->fv_mv)
			battery.set_plan[count++] = (struct ace6_wired_write){ ACE6_PMIC_SET_FV_MV, limits->fv_mv };
	} else if (ace6_wired_start_plan(input, battery.set_plan)) {
		count = ACE6_WIRED_START_WRITES;
	}
	if (count == 0) return;
	battery.set_input = *input;
	battery.set_limits = *limits;
	if (adjustable_icl) {
		/* Establish load at 500 mA before measuring source capability.
		 * Only the AICL executor may raise DCP ICL above this value. */
		for (unsigned i = 0; i < count; i++) {
			if (battery.set_plan[i].control == ACE6_PMIC_SET_ICL_UA &&
			    battery.set_plan[i].value != UINT32_MAX) battery.set_plan[i].value = limits->icl_ua;
		}
	}
	battery.set_count = count;
	battery.set_step = 0;
	battery.set_update = update;
	battery.policy_stopped = false;
	battery.policy_stop_failed = false;
	battery.setting = true;
	battery.set_waiting = false;
}

/* Recheck the live gauge and connector at every asynchronous write boundary.
 * Cached USB identity remains usable only while no GLINK notice intervenes. */
static bool
battery_charge_still_safe(struct ace6_wired_input input, struct ace6_wired_limits planned)
{
	struct ace6_charge_gauge gauge;
	input.gauge_fresh = ace6_sn28_charge_snapshot(&gauge);
	if (input.gauge_fresh) {
		input.pack_verified = gauge.pack_verified;
		input.soc = gauge.soc;
		input.cell_max_mv = gauge.cell_max_mv;
		input.temperature_centi = gauge.temperature_centi;
		input.temp_region = ace6_wired_update_temp_region(&battery.temp_state, gauge.temperature_centi);
		input.high_fcc_gear = ace6_wired_update_gear(&battery.sdp_gear,
		    gauge.temperature_centi, gauge.cell_max_mv);
	}
	input.display_asleep = !__atomic_load_n(&display_on, __ATOMIC_ACQUIRE);
	input.connector_safe = input.connector_safe && battery_connector_safe(ace6_usbtemp_snapshot());
	input.discharge_safe = battery_discharge_safe();
	struct ace6_wired_limits limits = ace6_wired_limits(&input);
	return !limits.blocked && planned.icl_ua <= limits.icl_ua &&
	    planned.fcc_ua <= limits.fcc_ua && planned.fv_mv <= limits.fv_mv;
}

static void
battery_abort_sdp_plan(uint64_t now)
{
	/* A missing SET reply may still mean the firmware applied the write.
	 * Close/drain at the transport layer, then withdraw both controls before
	 * collecting another qualification round. Stop failures are retried by
	 * that round instead of being recorded as a successful policy stop. */
	bool stopping = battery.policy_stopped;
	battery_begin_sdp_stop();
	if (stopping) {
		battery.set_count = 0;
		battery.setting = false;
	}
	battery.policy_stop_failed = stopping;
	battery_restart(now + BATT_PERIOD_MS);
}

static unsigned
battery_poll_sdp_set(uint64_t now)
{
	if (!battery.setting) return 0;
	bool connected = battery_check_notice();
	if (battery.set_waiting) {
		int error = ace6_adsp_pmic_result(NULL);
		if (error == EAGAIN) {
			if (now < battery.set_deadline_ms) return 25;
			hakios_tl("ace6-battery: SDP SET control=%u timed out; reopening the channel\n",
			    battery.set_control);
			ace6_adsp_pmic_reconnect();
			battery_abort_sdp_plan(now);
			return 25;
		}
		battery.set_waiting = false;
		if (error) {
			hakios_tl("ace6-battery: SDP SET control=%u value=%u rejected=%d\n",
			    battery.set_control, battery.set_value, error);
			ace6_adsp_pmic_reconnect();
			battery_abort_sdp_plan(now);
			return 25;
		}
		battery.set_step++;
		if (battery.set_step == battery.set_count) {
			battery.setting = false;
			if (!battery.policy_stopped) {
				battery.requested_icl_ua = battery.set_limits.icl_ua;
				battery.requested_fcc_ua = battery.set_limits.fcc_ua;
				battery.requested_fv_mv = battery.set_limits.fv_mv;
				hakios_tl("ace6-battery: SDP request acknowledged icl=%u fcc_uA=%u fv_mV=%u\n",
				    battery.requested_icl_ua, battery.requested_fcc_ua, battery.requested_fv_mv);
				battery.policy_enabled_once = true;
			}
			battery_restart(now);
			return 25;
		}
	}
	if (!battery.set_waiting && battery.set_step < battery.set_count) {
		const struct ace6_wired_write *write = &battery.set_plan[battery.set_step];
		if (!battery.policy_stopped) {
			bool valid = connected && !battery.usb_dirty;
			if (valid && (battery.set_update || battery.set_step >= ACE6_WIRED_RELEASE_STEP)) {
				valid = battery_charge_still_safe(battery.set_input, battery.set_limits);
			}
			if (!valid) {
				/* Drain the pending reply before replacing a stale plan.
				 * Both a partial start and an active update need a stop. */
				battery.setting = false;
				if (connected && (battery.set_update || battery.set_step > 0))
					battery_begin_sdp_stop();
				battery_restart(now);
				return 25;
			}
		}
		int error = ace6_adsp_pmic_set(write->control, write->value);
		if (error == EAGAIN) return 25;
		if (error) {
			hakios_tl("ace6-battery: SDP SET control=%u value=%u start=%d\n",
			    write->control, write->value, error);
			battery_abort_sdp_plan(now);
			return 25;
		}
		battery.set_control = write->control;
		battery.set_value = write->value;
		battery.set_deadline_ms = now + 3000;
		battery.set_waiting = true;
	}
	return 25;
}

#include "ace6_dcp_aicl.inc"
#include "ace6_qc2.inc"
#include "ace6_wired_protection.inc"
#include "ace6_qc2_exit.inc"

static void
battery_forget_wired_attachment(void)
{
	battery.ufcs.attempted = false;
	battery.ufcs.btb = (struct ace6_ufcs_btb_window){ 0 };
	battery.policy_stopped = false;
	battery.policy_stop_failed = false;
	battery.policy_enabled_once = false;
	battery.active_type = -1;
	memset(&battery.qc2, 0, sizeof(battery.qc2));
	battery.aicl_valid = false;
	battery.aicl_retry_ms = 0;
	battery.aicl_retries = ACE6_DCP_RERUN_MAX;
	battery.sdp_gear.valid = false;
	ace6_wired_reset_fv_over(&battery.fv_state);
}

#include "ace6_ufcs.inc"

static bool
battery_skip_query(unsigned query, uint64_t now)
{
	return (!battery.first_online && battery_usb_detail(query)) ||
	    (battery_sdp_query(query) && query != ACE6_USB_SUBTYPE && !battery_supported_type()) ||
	    battery.charge_probe_timed_out[query] || now < battery.usb_detail_retry_ms[query];
}

static void
battery_qualify_sdp(uint64_t now, int32_t present)
{
	if (present != 1 || !battery_supported_type()) {
		battery.sdp_reported = false;
		battery.sdp_gear.valid = false;
		/* A lost or transient USB type report does not end an attachment.
		 * Forget our previous actuation only on a confirmed removal. */
		if (present == 0) battery_forget_wired_attachment();
		/* Withdraw a previously active protocol when classification changes. */
		if (present == 1 && battery.native_policy && battery.policy_enabled_once && !battery.policy_stopped)
			battery_begin_sdp_stop();
		else battery.setting = false;
		battery.set_waiting = false;
		battery.aicl_valid = false;
		battery.aicl_retry_ms = 0;
		ace6_wired_reset_fv_over(&battery.fv_state);
		ace6_usbtemp_invalidate();
		return;
	}
	struct ace6_charge_gauge gauge = { 0 };
	const bool battery_present = battery.value[ACE6_BATT_PRESENT] == 1;
	bool fresh = ace6_sn28_charge_snapshot(&gauge) && battery_present;
	if (!fresh) battery.sdp_gear.valid = false;
	/* SN28 is the native battery temperature provider. Keep the region latch
	 * separate from the FCC voltage gear, as the OnePlus comm worker does. */
	unsigned temp_region = fresh ? ace6_wired_update_temp_region(&battery.temp_state,
	    gauge.temperature_centi) : 0;
	bool high_fcc_gear = fresh &&
	    ace6_wired_update_gear(&battery.sdp_gear, gauge.temperature_centi, gauge.cell_max_mv);
	struct ace6_wired_input input = {
		.first_present = battery.first_online,
		.last_present = present,
		.usb_type = battery.value[ACE6_USB_TYPE],
		.usb_subtype = battery.dcp_policy ? battery.value[ACE6_USB_SUBTYPE] : 0,
		.dcp_allowed = battery.dcp_policy,
		.fixed_qc = battery_fixed_qc_type(battery.value[ACE6_USB_TYPE], battery.value[ACE6_USB_SUBTYPE]),
		.qc2_high_verified = battery.qc2.high_verified,
		.display_asleep = !__atomic_load_n(&display_on, __ATOMIC_ACQUIRE),
		.vbus_uv = battery.value[ACE6_USB_VOLTAGE],
		.port_limit_ua = battery.value[ACE6_USB_PORT_LIMIT],
		.protection_icl_ua = battery.ufcs.btb.tripped ? ACE6_UFCS_BTB_FALLBACK_ICL_UA : 0,
		.temperature_centi = gauge.temperature_centi,
		.cell_max_mv = gauge.cell_max_mv,
		.soc = gauge.soc,
		.temp_region = temp_region,
		.temp_region_valid = fresh,
		.power_role = battery.value[ACE6_USB_POWER_ROLE],
		.charger_status = battery.value[ACE6_BATT_CHARGER_STATE],
		.gauge_fresh = fresh,
		.sink_confirmed = battery.typec == ACE6_TYPEC_SINK && battery.value[ACE6_USB_CID] == 1,
		.discharge_safe = battery_discharge_safe(),
		/* Only an independent user request may cast USER_VOTER. The
		 * PMIC readbacks report actuation and are not request sources. */
		.high_fcc_gear = high_fcc_gear,
		/* The PLQ110 virtual gauge selects the SN28 AP authentication.
		 * ADSP verdicts are evidence only. The AP's FV vote is also separate. */
		.fv_decrease_mv = -1,
	};
	if (input.first_present == 1 && input.last_present == 1 && battery_supported_type() &&
	    input.power_role != ACE6_USB_REVERSE) ace6_usbtemp_monitor(battery_present);
	const struct ace6_usbtemp_status connector = ace6_usbtemp_snapshot();
	if (battery.dcp_policy && connector.trip && !battery.protection.applied &&
	    battery_start_usb_protection(false)) return;
	input.connector_safe = battery_connector_safe(connector) && battery.typec != ACE6_TYPEC_FAULT &&
	    battery.value[ACE6_USB_MOISTURE] == 0;
	struct ace6_charge_cv cv = { 0 };
	if (battery.native_policy) {
		input.pack_verified = fresh && gauge.pack_verified;
		/* The Android live delta has no HakiOS provider yet. Compute the
		 * stock baseline for comparison. */
		if (fresh && battery.cv_available &&
		    ace6_charge_cv_effective(battery.cv_record, gauge.cycles, 0, &cv)) {
			input.fv_decrease_mv = (int32_t)cv.fv_mv;
		}
	}
	const bool fv_eligible = fresh && battery.value[ACE6_BATT_CHARGER_STATE] == ACE6_BATT_STATUS_CHARGING &&
	    !input.user_input_suspend && !input.user_output_disable;
	if (battery.value[ACE6_BATT_CHARGER_STATE] == ACE6_BATT_STATUS_FULL)
		ace6_wired_reset_fv_over(&battery.fv_state);
	const bool fv_over = ace6_wired_update_fv_over(&battery.fv_state, fv_eligible,
	    temp_region, fresh ? gauge.cell_max_mv : -1);
	input.fv_over_decrease_mv = fv_over ? 10 : 0;
	/* Calculate limits before collecting votes. The final pass below includes
	 * the resulting candidate and stop votes, so no vote can authorize itself. */
	input.votes_allow = true;
	struct ace6_wired_limits limits = ace6_wired_limits(&input);
	struct ace6_charge_votes votes = { 0 };
	if (battery.native_policy) {
		ace6_charge_stop_vote(&votes, ACE6_CHARGE_VOTE_SUSPEND,
		    input.user_input_suspend);
		ace6_charge_stop_vote(&votes, ACE6_CHARGE_VOTE_DISABLE,
		    input.user_output_disable || (limits.blocked & (ACE6_WIRED_FULL |
		    ACE6_WIRED_TEMPERATURE | ACE6_WIRED_PACK | ACE6_WIRED_GAUGE)) != 0);
		if (!(limits.blocked & ACE6_WIRED_INPUT))
			ace6_charge_min_vote(&votes, ACE6_CHARGE_VOTE_ICL, limits.icl_ua);
		if (fresh) {
			ace6_charge_min_vote(&votes, ACE6_CHARGE_VOTE_FCC, limits.fcc_ua);
		}
		if (limits.fv_mv) ace6_charge_min_vote(&votes, ACE6_CHARGE_VOTE_FV, limits.fv_mv);
		if (limits.blocked & (ACE6_WIRED_CONNECTOR | ACE6_WIRED_DISCHARGE | ACE6_WIRED_SINK))
			ace6_charge_stop_vote(&votes, ACE6_CHARGE_VOTE_DISABLE, true);
		input.votes_allow = ace6_charge_votes_allow(&votes);
		const bool qc2 = input.fixed_qc;
		/* A notification during SET requires a new coherent qualification.
		 * Only accept the pending raise after settle, at the transition ICL. */
		if (qc2 && battery.qc2.verify_high_after_ms && battery.vbus_sample_ms >= battery.qc2.verify_high_after_ms &&
		    ace6_wired_qc2_rail(input.vbus_uv, ACE6_QC2_HIGH_MV) &&
		    battery.value[ACE6_USB_INPUT_LIMIT] > 0 &&
		    battery.value[ACE6_USB_INPUT_LIMIT] <= ACE6_QC2_TRANSITION_UA) {
			input.qc2_high_verified = battery.qc2.high_verified = true;
			battery.qc2.verify_high_after_ms = 0;
			/* INPUT was the only unavailable vote until VBUS was proven.
			 * Recalculate the same ICL vote now that the rail is qualified. */
			ace6_charge_min_vote(&votes, ACE6_CHARGE_VOTE_ICL, ACE6_QC2_ICL_UA);
			input.votes_allow = ace6_charge_votes_allow(&votes);
			hakios_tl("ace6-battery: QC2 VBUS target_mV=9000 measured_uV=%d type=%#x subtype=%d after USB event\n",
			    input.vbus_uv, (unsigned)input.usb_type, input.usb_subtype);
		}
		limits = ace6_wired_limits(&input);
		if (qc2 && (battery.qc2.low_failed ||
		    (battery.qc2.may_be_high && input.cell_max_mv >= ACE6_QC2_BUCK_CELL_MV)))
			limits.blocked |= ACE6_WIRED_INPUT;
		const int32_t type = qc2 ? ACE6_USB_TYPE_HVDCP : input.usb_type;
		if (battery.active_type != type) {
			battery.aicl_valid = false;
			battery.aicl_retry_ms = 0;
			if (battery.active_type >= 0 && battery.policy_enabled_once && !battery.policy_stopped) {
				battery_begin_sdp_stop();
				battery.active_type = type;
				return;
			}
			battery.active_type = type;
		}
		if (battery_qc2_qualify(&input, &limits, &gauge, now)) return;
		const bool ufcs_qualifying = battery_ufcs_qualify(&input, &limits, now);
		if (battery.ufcs.phase != BATT_UFCS_IDLE) return;
		const bool detecting = !qc2 && battery_qc2_detect(&input, &limits, now);
		if (battery.qc2.phase != BATT_QC2_IDLE) return;
		battery_schedule_sdp_plan(&input, &limits);
		if (!ufcs_qualifying && !detecting && ((qc2 && battery.qc2.high_verified) ||
		    (!qc2 && battery_dcp_type(input.usb_type))) && !limits.blocked && !battery.setting &&
		    battery.policy_enabled_once && !battery.policy_stopped &&
		    battery.value[ACE6_BATT_CHG_EN] == 1 &&
		    (!battery.aicl_valid || battery.aicl_target_ua != limits.icl_ua ||
		    (battery.aicl_retry_ms && now >= battery.aicl_retry_ms))) {
			battery_start_aicl(input, limits);
		}
	}
	const struct battery_sdp_readback readback = {
		.icl_ua = battery.value[ACE6_USB_INPUT_LIMIT],
		.output_enabled = battery.value[ACE6_BATT_CHG_EN],
		.fcc_ua = battery.value[ACE6_BATT_FCC],
		.fv_raw = battery.value[ACE6_BATT_FV_RAW],
		.cid = battery.value[ACE6_USB_CID],
		.moisture = battery.value[ACE6_USB_MOISTURE],
		.firmware_auth = battery.value[ACE6_BATT_FW_AUTH],
		.firmware_hmac = battery.value[ACE6_BATT_FW_HMAC],
		.typec = battery.typec,
		.port = battery.port,
		.chgr = battery.chgr,
	};
	const struct battery_sdp_readback *last = &battery.last_readback;
	const struct ace6_pmic_chgr chgr = readback.chgr;
	if (chgr.valid && (!battery.sdp_reported || !last->chgr.valid || chgr.status != last->chgr.status ||
	    chgr.reg260c != last->chgr.reg260c || chgr.reg260e != last->chgr.reg260e || chgr.reg2642 != last->chgr.reg2642 ||
	    chgr.enable_valid != last->chgr.enable_valid || chgr.reg2646 != last->chgr.reg2646 ||
	    readback.output_enabled != last->output_enabled)) {
		hakios_tl("ace6-battery: SDP CHGR 2606=%#x 260c=%#x 260e=%#x 2642=%#x 2646=%d status=%d output_get=%d\n",
		    chgr.status, chgr.reg260c, chgr.reg260e, chgr.reg2642, chgr.enable_valid ? chgr.reg2646 : -1,
		    battery.value[ACE6_BATT_CHARGER_STATE], readback.output_enabled);
	}
	if (!battery.sdp_reported || readback.icl_ua != last->icl_ua ||
	    readback.output_enabled != last->output_enabled || readback.fcc_ua != last->fcc_ua ||
	    readback.fv_raw != last->fv_raw || readback.cid != last->cid || readback.typec != last->typec ||
	    readback.moisture != last->moisture || readback.port.valid != last->port.valid ||
	    readback.port.state != last->port.state || readback.port.misc != last->port.misc ||
	    readback.firmware_auth != last->firmware_auth || readback.firmware_hmac != last->firmware_hmac) {
		hakios_tl("ace6-battery: SDP readback icl=%d output=%d fcc_property_uA=%d fv_raw=%d\n",
		    readback.icl_ua, readback.output_enabled, readback.fcc_ua, readback.fv_raw);
		hakios_tl("ace6-battery: SDP Type-C state=%d cid=%d firmware auth=%d hmac=%d\n",
		    readback.typec, readback.cid, readback.firmware_auth, readback.firmware_hmac);
		hakios_tl("ace6-battery: SDP Type-C raw valid=%u 2b09=%#x 2b0b=%#x moisture=%d\n",
		    (unsigned)readback.port.valid, readback.port.state, readback.port.misc, readback.moisture);
	}
	battery.last_readback = readback;
	const struct ace6_usbtemp_status *previous = &battery.last_connector;
	if (battery.sdp_reported && connector.fresh == previous->fresh &&
	    connector.left.celsius == previous->left.celsius &&
	    connector.right.celsius == previous->right.celsius &&
	    connector.cooldown == previous->cooldown && connector.trip == previous->trip &&
	    connector.recovery == previous->recovery && connector.checking == previous->checking &&
	    input.power_role == battery.last_sdp_role &&
	    limits.icl_ua == battery.last_sdp.icl_ua &&
	    limits.fcc_ua == battery.last_sdp.fcc_ua && limits.base_fv_mv == battery.last_sdp.base_fv_mv && limits.fv_mv == battery.last_sdp.fv_mv &&
	    limits.blocked == battery.last_sdp.blocked &&
	    votes.available == battery.last_votes.available && votes.stop == battery.last_votes.stop) return;
	battery.sdp_reported = true;
	battery.last_connector = connector;
	battery.last_sdp_role = input.power_role;
	battery.last_sdp = limits;
	battery.last_votes = votes;
	if (battery.native_policy) {
		hakios_tl("ace6-battery: SDP AP auth=%u CV record=%u baseline FV=%u mV VCT=%u mV votes=%#x stop=%#x\n",
		    (unsigned)input.pack_verified, (unsigned)battery.cv_available, limits.fv_mv, cv.vct_mv,
		    votes.available, votes.stop);
	}
	if (battery.dcp_policy) hakios_tl("ace6-battery: wired type=%d subtype=%d DCP=%u\n",
	    input.usb_type, input.usb_subtype, (unsigned)battery_dcp_type(input.usb_type));
	hakios_tl("ace6-battery: SDP qualification icl_uA=%u fcc_uA=%u base_fv_mV=%u role=%d ntc=%d blocked=%#x\n",
	    limits.icl_ua, limits.fcc_ua, limits.base_fv_mv, input.power_role, connector.fresh, limits.blocked);
	hakios_tl("ace6-battery: SDP thermal cooldown=%d checking=%d trip=%d recovery=%d\n",
	    connector.cooldown, connector.checking, connector.trip, connector.recovery);
	if (connector.fresh) {
		hakios_tl("ace6-battery: SDP connector L=%u uV/%d C R=%u uV/%d C\n",
		    connector.left.uv, connector.left.celsius, connector.right.uv, connector.right.celsius);
	}
}

static bool
battery_probe_query(unsigned query)
{
	return battery.charge_probe &&
	    (query == ACE6_BATT_STATUS || query == ACE6_BATT_CHG_EN || query == ACE6_BATT_CAPACITY);
}

static void
battery_restart(uint64_t deadline_ms)
{
	battery.step = 0;
	battery.due_ms = deadline_ms;
	battery.value[ACE6_USB_VOLTAGE] = battery.usb_only ? -1 : 0;
	battery.value[ACE6_USB_CURRENT] = battery.usb_only ? -1 : 0;
	battery.value[ACE6_USB_TYPE] = battery.usb_only ? -1 : 0;
	battery.value[ACE6_USB_PORT_LIMIT] = -1;
	battery.value[ACE6_USB_POWER_ROLE] = -1;
	battery.value[ACE6_USB_SUBTYPE] = -1;
	battery.typec = ACE6_TYPEC_UNKNOWN;
	battery.port = (struct ace6_pmic_typec){ 0 };
	battery.chgr = (struct ace6_pmic_chgr){ 0 };
	if (battery.sdp_qualify) {
		battery.value[ACE6_USB_CID] = -1;
		battery.value[ACE6_USB_MOISTURE] = -1;
		battery.value[ACE6_BATT_FW_AUTH] = -1;
		battery.value[ACE6_BATT_FW_HMAC] = -1;
		battery.value[ACE6_BATT_PRESENT] = -1;
		battery.value[ACE6_USB_INPUT_LIMIT] = -1;
		battery.value[ACE6_BATT_CHG_EN] = -1;
		battery.value[ACE6_BATT_FCC] = -1;
		battery.value[ACE6_BATT_FV_RAW] = -1;
	}
	battery.value[ACE6_BATT_CHARGER_STATE] = -1;
	if (battery.charge_probe) {
		battery.value[ACE6_BATT_STATUS] = -1;
		battery.value[ACE6_BATT_CHG_EN] = -1;
		battery.value[ACE6_BATT_CAPACITY] = -1;
	}
}

static bool
battery_check_notice(void)
{
	if (!battery.usb_only) return true;
	bool connected = false;
	bool notice = ace6_adsp_pmic_take_usb_notice(battery.charge_policy ? &connected : NULL);
	if (notice) battery.usb_dirty = true;
	if (battery.charge_policy && (notice || !connected)) battery_invalidate_charge_status(false);
	return !battery.charge_policy || connected;
}

static unsigned
battery_poll(void)
{
	uint64_t now = battery_now_ms();
	if (battery.protection.active) {
		battery_ufcs_stop_owned(now, false);
		return battery_poll_usb_protection(now);
	}
	if (battery.ufcs.phase != BATT_UFCS_IDLE) {
		unsigned interval = battery_poll_ufcs(now, false);
		return interval ? interval : 10;
	}
	if (battery.setting) return battery_poll_sdp_set(now);
	if (battery.aicl_phase != BATT_AICL_IDLE) return battery_poll_aicl(now);
	if (battery.qc2.phase != BATT_QC2_IDLE) return battery_poll_qc2(now);
	if (battery.dcp_policy && !battery.waiting && battery_start_usb_protection(true)) return 25;
	battery_check_notice();
	if (!battery.confirmed && !battery.initial_warned && now >= battery.initial_ms) {
		hakios_tl("ace6-battery: no complete PMIC sample within %u ms (step %u)\n",
		    BATT_INITIAL_MS, battery.step);
		battery.initial_warned = true;
	}
	if (now < battery.due_ms && !battery.usb_dirty) return 25;
	if (battery.usb_dirty && !battery.waiting && battery.step) battery_restart(now);

	const unsigned *round = battery.usb_only ? usb_round : battery_round;
	unsigned count = battery.usb_only ? sizeof(usb_round) / sizeof(usb_round[0]) :
	    sizeof(battery_round) / sizeof(battery_round[0]);
	if (battery.charge_probe) {
		round = charge_probe_round;
		count = sizeof(charge_probe_round) / sizeof(charge_probe_round[0]);
	}
	if (battery.charge_policy) {
		round = charge_policy_round;
		count = sizeof(charge_policy_round) / sizeof(charge_policy_round[0]);
	}
	if (battery.sdp_qualify) {
		round = sdp_qualification_round;
		count = sizeof(sdp_qualification_round) / sizeof(sdp_qualification_round[0]);
	}
	if (battery.dcp_policy) {
		round = dcp_qualification_round;
		count = sizeof(dcp_qualification_round) / sizeof(dcp_qualification_round[0]);
	}
	unsigned query = round[battery.step];
	if (battery.waiting) {
		struct ace6_pmic_sample result = { 0 };
		int error = ace6_adsp_pmic_result(&result);
		int32_t value = result.value;
		if (error == EAGAIN) {
			if (now < battery.deadline_ms) return 25;
			hakios_tl("ace6-battery: PMIC query %u timed out; reopening the channel\n", query);
			/* No request ID on the wire. Never reuse the channel for a new round
			 * until both old directions have closed. */
			ace6_adsp_pmic_reconnect();
			battery_invalidate_charge_status(false);
			/* Continue with the other probes after reopening. Retry this one after a physical input change. */
			if (battery_probe_query(query)) battery.charge_probe_timed_out[query] = true;
			/* An unanswered optional input measurement must not starve later GETs. */
			if (battery.usb_only && battery_usb_detail(query)) {
				battery.usb_detail_retry_ms[query] = now + BATT_USB_DETAIL_RETRY_MS;
			}
			battery.waiting = false;
			battery_restart(now + BATT_PERIOD_MS);
			return 25;
		}
		battery.waiting = false;
		if (!battery_check_notice()) {
			battery_restart(now + BATT_PERIOD_MS);
			return 25;
		}
		if (battery.usb_dirty) {
			/* Drain the outstanding request before restarting on the new event. */
			battery_restart(now);
			return 25;
		}
		if (error && (error != EPROTO ||
		    (!battery_usb_detail(query) && !battery_probe_query(query)))) {
			battery_invalidate_charge_status(true);
			battery_restart(now + BATT_PERIOD_MS);
			return 25;
		}
		if (query == ACE6_BATT_CHARGER_STATE) {
			if (error) battery_invalidate_charge_status(false);
			else {
				battery.typec = result.typec;
				battery.port = result.port;
				battery.chgr = result.chgr;
			}
		}
		if (!error) {
			battery.value[query] = value;
			if (query == ACE6_USB_VOLTAGE) battery.vbus_sample_ms = now;
		}
		else if (battery.usb_only || !battery_usb_detail(query)) battery.value[query] = -1;
		if (battery.sdp_qualify && ((query == ACE6_USB_TYPE && (error ||
		    (value != ACE6_USB_TYPE_SDP && !battery_dcp_type(value) &&
		    !(battery.qc2_policy && value == ACE6_USB_TYPE_HVDCP) &&
		    !(battery.qc3_compat && ace6_wired_qc3_type(value))))) ||
		    (query == ACE6_USB_SUBTYPE && !battery_supported_type()) ||
		    (query == ACE6_USB_POWER_ROLE && !error && value == ACE6_USB_REVERSE) ||
		    (query == ACE6_USB_IN_STATUS && !error && value == 0))) {
			ace6_usbtemp_invalidate();
		}
		if (query == ACE6_USB_IN_STATUS) {
			/* The input result is independent of charger classification and VBUS telemetry. */
			bool coherent = battery.step + 1 == count && battery.first_online == value;
			battery_publish_usb(now, value, coherent);
		}
		if (!battery.step) battery.first_online = value;
		battery.step++;
		if (battery.step == count) {
			int32_t last_online = battery.value[ACE6_USB_ONLINE];
			bool coherent = battery.usb_only ? value == battery.first_online :
			    ace6_battery_coherent(battery.first_online, last_online,
			    battery.value[ACE6_BATT_STATUS], battery.value[ACE6_BATT_PRESENT]);
			if (coherent) {
				if (!battery.usb_only) battery_publish();
				if (battery.sdp_qualify) battery_qualify_sdp(now, value);
				if (battery.ufcs.phase != BATT_UFCS_IDLE) return 10;
				/* Firmware fields are evidence only until qualified across physical states. */
				if (battery.charge_probe) {
					hakios_tl("ace6-battery: charge probe ms=%llu usb=%d status=%d chg_en=%d pmic_soc=%d\n",
					    (unsigned long long)now, value, battery.value[ACE6_BATT_STATUS],
					    battery.value[ACE6_BATT_CHG_EN], battery.value[ACE6_BATT_CAPACITY]);
				}
				uint64_t next = battery.setting ? now : now + BATT_PERIOD_MS;
				if (battery.qc2.verify_high_after_ms > now &&
				    battery.qc2.verify_high_after_ms < next)
					next = battery.qc2.verify_high_after_ms;
				battery_restart(next);
			} else {
				if (battery.sdp_qualify) battery_invalidate_charge_status(true);
				battery_restart(now + 50);
			}
			return 25;
		}
		/* When unplugged there is no USB adapter to describe. */
		while (battery_skip_query(round[battery.step], now)) battery.step++;
		query = round[battery.step];
	}
	int error = ace6_adsp_pmic_send(query);
	if (!error) {
		/* If an edge arrives during a round, keep it pending until a new round starts. */
		if (battery.step == 0) {
			battery.due_ms = 0;
			battery.usb_dirty = false;
		}
		battery.waiting = true;
		battery.deadline_ms = now + BATT_RESPONSE_MS;
	}
	if (error == ENXIO) battery_invalidate_charge_status(true);
	return error == ENXIO ? 0 : 25;
}

static void
battery_stop(void)
{
	if (battery.ufcs_auth) battery_ufcs_provider_clear(true);
	ace6_ufcs_clear(&battery.ufcs.provider, sizeof(battery.ufcs.provider));
	/* A lost GLINK transport can end the worker without calling quiesce. */
	battery_ufcs_stop_owned(battery_now_ms(), true);
	ace6_adsp_pmic_stop();
	if (battery.ufcs_initial_pdo) ace6_buck_stop();
	if (battery.sdp_qualify) ace6_usbdischg_stop();
	if (battery.sdp_qualify) ace6_usbtemp_stop();
	if (battery.usb_only) {
		lck_mtx_lock(&usb_lock);
		bool changed = usb_sample.online >= 0;
		usb_sample = (struct ace6_battery_usb){
			.online = -1, .voltage_uv = -1, .current_ua = -1, .type = -1,
		};
		if (changed) __atomic_add_fetch(&usb_generation, 1, __ATOMIC_RELEASE);
		lck_mtx_unlock(&usb_lock);
		if (changed) ace6_sn28_usb_changed();
	}
}

static bool
battery_release(void)
{
	/* ADSP requests a hardware reset when the client cannot hand off. */
	return !battery.ufcs.owns_pump && !battery.ufcs.owns_session && !battery.ufcs.foreign_session;
}

const struct ace6_adsp_client ace6_adsp_battery_client = {
	.enabled = battery_enabled,
	.start = battery_start,
	.poll = battery_poll,
	.quiesce = battery_quiesce,
	.stop = battery_stop,
	.release = battery_release,
};
