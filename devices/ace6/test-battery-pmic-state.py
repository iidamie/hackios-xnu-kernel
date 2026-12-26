"""Exercise production battery_poll with a deterministic PMIC and clock."""
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
bsd = root / "xnu26/files/bsd"
driver = bsd / "dev/ace6/power/ace6_battery.c"

preamble = r'''
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdarg.h>
#include <string.h>
#include <stdio.h>
#include "sys/ace6_adsp.h"
#include "sys/ace6_battery.h"
#include "dev/ace6/adsp/ace6_adsp_pmic.h"
#include "dev/ace6/power/Ace6SdpPolicy.h"
#include "dev/ace6/power/Ace6SdpActuation.h"
#include "dev/ace6/power/ace6_usbdischg.h"
#include "dev/ace6/power/ace6_usbtemp.h"
#define LCK_GRP_DECLARE(name, label) int name
#define LCK_MTX_DECLARE(name, group) int name
#define NSEC_PER_MSEC 1000000
#define __printflike(fmt, args)
struct hakios_battery_state {
    int32_t size, percent_hundredths, voltage_uv, current_ua, temperature_hundredths;
    int32_t present, external, status, usb_type, usb_voltage_uv, usb_current_ua;
};
static uint64_t now = 100;
static unsigned wakeups, sent, query, probes;
static unsigned usbtemp_requests, usbtemp_invalidations;
static unsigned mode = ACE6_BATTERY_SN28_GENI;
static int last_probe[4];
static int reply_error = EAGAIN;
static int32_t reply_value;
static enum ace6_typec_attachment reply_typec;
static bool pending, notice, disconnected, notice_on_reply, peer_closed;
static bool fresh_gauge;
static bool monitor_active;
static struct ace6_usbtemp_status connector;
static bool discharge_readable, discharge_active;
bool ace6_usbtemp_start(void) { return true; }
void ace6_usbtemp_stop(void) { ace6_usbtemp_invalidate(); }
bool ace6_usbdischg_start(void) { return true; }
void ace6_usbdischg_stop(void) {}
bool ace6_usbdischg_snapshot(struct ace6_usbdischg_state *state)
{
    if (!discharge_readable) return false;
    *state = (struct ace6_usbdischg_state){
        .found = true, .writable = true, .identity_valid = true, .output_high = discharge_active,
        .gpio = {
            .type = 0x04, .subtype = 0x05, .pull = 5, .out_ctl = 3, .mode = 1, .enable = 0x80,
            .source = discharge_active ? 0x80 : 0, .rt_sts = discharge_active,
        },
    };
    return true;
}
void ace6_usbtemp_monitor(bool present)
{
    assert(present);
    if (!monitor_active) usbtemp_requests++;
    monitor_active = true;
}
void ace6_usbtemp_invalidate(void)
{
    monitor_active = false;
    connector.fresh = false;
    usbtemp_invalidations++;
}
struct ace6_usbtemp_status ace6_usbtemp_snapshot(void) { return connector; }
static struct ace6_charge_gauge mock_gauge;
bool ace6_sn28_charge_snapshot(struct ace6_charge_gauge *out, uint64_t now_ms)
{
    assert(now_ms == now);
    if (fresh_gauge) *out = mock_gauge;
    return fresh_gauge;
}
static uint64_t mach_absolute_time(void) { return now; }
static void absolutetime_to_nanoseconds(uint64_t ticks, uint64_t *ns) { *ns = ticks * NSEC_PER_MSEC; }
static void lck_mtx_lock(int *lock) { assert((*lock)++ == 0); }
static void lck_mtx_unlock(int *lock) { assert(--*lock == 0); }
static void PE_parse_boot_argn(const char *arg, uint32_t *target, unsigned size)
{
    assert(arg && size == sizeof(*target));
    *target = mode;
}
void hakios_tl(const char *fmt, ...)
{
    if (!strstr(fmt, "charge probe")) return;
    va_list args;
    va_start(args, fmt);
    (void)va_arg(args, unsigned long long);
    for (unsigned i = 0; i < 4; i++) last_probe[i] = va_arg(args, int);
    va_end(args);
    probes++;
}
void ace6_sn28_usb_changed(void) { wakeups++; }
static void hakios_battery_report(const struct hakios_battery_state *state) { (void)state; assert(false); }
bool ace6_adsp_pmic_start(bool subscribed) { return subscribed; }
void ace6_adsp_pmic_stop(void) {}
void ace6_adsp_pmic_reconnect(void) { pending = false; }
bool ace6_adsp_pmic_take_usb_notice(bool *connected)
{
    bool result = notice;
    notice = false;
    if (connected) *connected = !disconnected && !peer_closed;
    return result;
}
int ace6_adsp_pmic_send(unsigned requested) { if (disconnected) return ENXIO; assert(!pending); query = requested; sent++; pending = true; return 0; }
int ace6_adsp_pmic_result(struct ace6_pmic_sample *sample)
{
    assert(pending);
    if (reply_error == EAGAIN) return EAGAIN;
    int current_error = reply_error;
    if (!current_error) *sample = (struct ace6_pmic_sample){ .value = reply_value, .typec = reply_typec };
    reply_typec = ACE6_TYPEC_UNKNOWN;
    if (notice_on_reply) { notice = true; notice_on_reply = false; }
    reply_error = EAGAIN;
    pending = false;
    return current_error;
}
'''

test = r'''
static void poll(void) { ++now; assert(battery_poll() == 25); }
static void respond(unsigned expected_query, int value)
{
    if (!pending || query != expected_query)
        fprintf(stderr, "PMIC: expected query %u, got %u (pending=%d)\n", expected_query, query, pending);
    assert(pending && query == expected_query);
    reply_value = value;
    reply_error = 0;
    poll();
}
static void test_usb(void)
{
    assert(battery_start());
    poll();
    respond(ACE6_USB_IN_STATUS, 0);
    assert(ace6_battery_usb_snapshot().online == 0 && wakeups == 1);
    respond(ACE6_USB_IN_STATUS, 0);
    assert(wakeups == 1 && sent == 2);
    notice = true;
    poll();
    respond(ACE6_USB_IN_STATUS, 1);
    assert(ace6_battery_usb_snapshot().online == 1 && wakeups == 2);
    assert(query == ACE6_USB_VOLTAGE && pending);
    poll();
    assert(ace6_battery_usb_snapshot().online == 1);
    respond(ACE6_USB_VOLTAGE, 5000000);
    respond(ACE6_USB_CURRENT, 500000);
    respond(ACE6_USB_TYPE, 1);
    respond(ACE6_USB_IN_STATUS, 1);
    assert(ace6_battery_usb_snapshot().voltage_uv == 5000000 && wakeups == 3);
    notice = true;
    poll();
    respond(ACE6_USB_IN_STATUS, 1);
    notice_on_reply = true;
    unsigned before = sent;
    respond(ACE6_USB_VOLTAGE, 4800000);
    assert(sent == before && !pending);
    poll();
    respond(ACE6_USB_IN_STATUS, 0);
    assert(ace6_battery_usb_snapshot().online == 0);
    assert(ace6_battery_usb_snapshot().voltage_uv == -1 && wakeups == 4);
    respond(ACE6_USB_IN_STATUS, 0);
    battery_stop();
    assert(ace6_battery_usb_snapshot().online == -1 && wakeups == 5);
    assert(probes == 0);
    assert(usbtemp_requests == 0 && usbtemp_invalidations == 0);
    puts("Immediate confirmed state, coherent telemetry, in-flight edge and stop passed");
}
static void advance_period(void)
{
    now += BATT_PERIOD_MS;
    poll();
}
static void input_round(int external)
{
    respond(ACE6_USB_IN_STATUS, external);
    assert(ace6_battery_usb_snapshot().online == external);
    if (external) {
        respond(ACE6_USB_VOLTAGE, 5000000);
        respond(ACE6_USB_CURRENT, 500000);
        respond(ACE6_USB_TYPE, 1);
    }
}
static void complete_probe(int external, int status, int enabled, int soc)
{
    respond(ACE6_BATT_STATUS, status);
    respond(ACE6_BATT_CHG_EN, enabled);
    respond(ACE6_BATT_CAPACITY, soc);
    respond(ACE6_USB_IN_STATUS, external);
    assert(last_probe[0] == external && last_probe[1] == status);
    assert(last_probe[2] == enabled && last_probe[3] == soc);
}
static void test_probe(void)
{
    mode = ACE6_BATTERY_SN28_CHARGE_PROBE;
    memset(&battery, 0, sizeof(battery));
    assert(battery_enabled() && battery_start());
    poll();
    input_round(1);
    complete_probe(1, 1, 1, 6430);
    advance_period();
    input_round(1);
    complete_probe(1, 3, 0, 6500);
    advance_period();
    input_round(1);
    complete_probe(1, 4, 0, 10000);
    assert(probes == 3);
    advance_period();
    input_round(1);
    respond(ACE6_BATT_STATUS, 4);
    reply_error = EPROTO;
    poll();
    respond(ACE6_BATT_CAPACITY, 9900);
    respond(ACE6_USB_IN_STATUS, 1);
    assert(probes == 4 && last_probe[2] == -1);
    advance_period();
    input_round(1);
    assert(query == ACE6_BATT_STATUS);
    now += BATT_RESPONSE_MS;
    poll();
    assert(!pending && probes == 4 && battery.charge_probe_timed_out[ACE6_BATT_STATUS]);
    advance_period();
    input_round(1);
    respond(ACE6_BATT_CHG_EN, 0);
    respond(ACE6_BATT_CAPACITY, 9900);
    respond(ACE6_USB_IN_STATUS, 1);
    assert(probes == 5 && last_probe[1] == -1);
    advance_period();
    input_round(1);
    notice = true;
    respond(ACE6_BATT_CHG_EN, 1);
    assert(probes == 5 && !pending);
    poll();
    input_round(0);
    assert(!battery.charge_probe_timed_out[ACE6_BATT_STATUS]);
    complete_probe(0, 2, 0, 9900);
    advance_period();
    input_round(1);
    respond(ACE6_BATT_STATUS, 1);
    respond(ACE6_BATT_CHG_EN, 1);
    respond(ACE6_BATT_CAPACITY, 9900);
    respond(ACE6_USB_IN_STATUS, 0);
    assert(probes == 6 && ace6_battery_usb_snapshot().online == 0);
    battery_stop();
    assert(ace6_battery_usb_snapshot().online == -1);
    puts("Charge probe: four states, rejected and timed-out GETs, mixed-input rejection and recovery passed");
}
static void
policy_begin(void)
{
    advance_period();
    input_round(1);
}

static void
policy_end(int status)
{
    int before = ace6_battery_usb_snapshot().status;
    respond(ACE6_BATT_CHARGER_STATE, status);
    assert(ace6_battery_usb_snapshot().status == before);
    respond(ACE6_USB_IN_STATUS, 1);
    assert(ace6_battery_usb_snapshot().status == status);
}

static void
test_policy(void)
{
    mode = ACE6_BATTERY_SN28_CHARGE_POLICY;
    memset(&battery, 0, sizeof(battery));
    assert(battery_enabled() && battery_start());
    poll();
    input_round(1);
    assert(ace6_battery_usb_snapshot().status == ACE6_BATT_STATUS_UNKNOWN);
    policy_end(ACE6_BATT_STATUS_CHARGING);

    uint32_t generation = ace6_battery_usb_generation();
    policy_begin();
    policy_end(ACE6_BATT_STATUS_NOT_CHARGING);
    assert(ace6_battery_usb_generation() == generation + 1);
    policy_begin();
    policy_end(ACE6_BATT_STATUS_FULL);
    policy_begin();
    assert(query == ACE6_BATT_CHARGER_STATE);
    reply_error = EPROTO;
    poll();
    assert(ace6_battery_usb_snapshot().online == 1 && ace6_battery_usb_snapshot().status == 0);
    respond(ACE6_USB_IN_STATUS, 1);
    assert(ace6_battery_usb_snapshot().status == 0);

    policy_begin();
    policy_end(ACE6_BATT_STATUS_FULL);
    policy_begin();
    assert(query == ACE6_BATT_CHARGER_STATE);
    now += BATT_RESPONSE_MS;
    poll();
    assert(!pending && ace6_battery_usb_snapshot().status == 0);
    policy_begin();
    respond(ACE6_USB_IN_STATUS, 1);
    assert(ace6_battery_usb_snapshot().online == 1 && ace6_battery_usb_snapshot().status == 0);

    now += BATT_USB_DETAIL_RETRY_MS;
    policy_begin();
    respond(ACE6_BATT_CHARGER_STATE, ACE6_BATT_STATUS_FULL);
    notice_on_reply = true;
    respond(ACE6_USB_IN_STATUS, 1);
    assert(!pending && ace6_battery_usb_snapshot().status == 0);
    poll();
    input_round(0);
    respond(ACE6_USB_IN_STATUS, 0);
    assert(ace6_battery_usb_snapshot().online == 0 && ace6_battery_usb_snapshot().status == 0);

    policy_begin();
    respond(ACE6_BATT_CHARGER_STATE, ACE6_BATT_STATUS_FULL);
    respond(ACE6_USB_IN_STATUS, 0);
    assert(!pending && ace6_battery_usb_snapshot().online == 0 && ace6_battery_usb_snapshot().status == 0);

    policy_begin();
    policy_end(ACE6_BATT_STATUS_FULL);
    now += BATT_USB_FRESH_MS;
    assert(ace6_battery_usb_snapshot().online == -1 && ace6_battery_usb_snapshot().status == 0);
    policy_begin();
    policy_end(ACE6_BATT_STATUS_CHARGING);
    peer_closed = true;
    poll();
    assert(!pending && ace6_battery_usb_snapshot().status == 0);
    peer_closed = false;
    policy_begin();
    policy_end(ACE6_BATT_STATUS_CHARGING);
    disconnected = true;
    now += BATT_PERIOD_MS;
    assert(battery_poll() == 0);
    assert(ace6_battery_usb_snapshot().online == 1 && ace6_battery_usb_snapshot().status == 0);
    disconnected = false;
    battery_stop();
    assert(ace6_battery_usb_snapshot().online == -1 && ace6_battery_usb_snapshot().status == 0);
    puts("CHGR state: coherent input, malformed replies, timeout isolation, unplug, expiry and channel loss passed");
}

static void test_optional_usb_details(void)
{
    memset(&battery, 0, sizeof(battery));
    assert(battery_start());
    poll();
    respond(ACE6_USB_IN_STATUS, 1);
    assert(ace6_battery_usb_snapshot().voltage_uv == -1);
    assert(pending && query == ACE6_USB_VOLTAGE);
    reply_error = EPROTO;
    poll();
    respond(ACE6_USB_CURRENT, 0);
    assert(pending && query == ACE6_USB_TYPE);
    now += BATT_RESPONSE_MS;
    poll();
    assert(!pending && ace6_battery_usb_snapshot().online == 1);

    advance_period();
    respond(ACE6_USB_IN_STATUS, 1);
    assert(pending && query == ACE6_USB_VOLTAGE);
    reply_error = EPROTO;
    poll();
    respond(ACE6_USB_CURRENT, 0);
    policy_end(ACE6_BATT_STATUS_NOT_CHARGING);
    struct ace6_battery_usb sample = ace6_battery_usb_snapshot();
    assert(sample.online == 1 && sample.voltage_uv == -1 && sample.current_ua == 0 && sample.type == -1);

    now += BATT_USB_DETAIL_RETRY_MS;
    const int adapter_types[] = { 3, 6 };
    for (unsigned i = 0; i < sizeof(adapter_types) / sizeof(adapter_types[0]); i++) {
        advance_period();
        respond(ACE6_USB_IN_STATUS, 1);
        respond(ACE6_USB_VOLTAGE, 5000000);
        respond(ACE6_USB_CURRENT, 500000);
        respond(ACE6_USB_TYPE, adapter_types[i]);
        uint32_t generation = ace6_battery_usb_generation();
        policy_end(ACE6_BATT_STATUS_NOT_CHARGING);
        assert(ace6_battery_usb_snapshot().type == adapter_types[i]);
        assert(ace6_battery_usb_generation() == generation + 1);
    }
    battery_stop();
    puts("Optional USB details: timed-out GET isolation, absent readings, recovery and adapter changes passed");
}

static void
test_sdp_plan(void)
{
    struct ace6_sdp_input in = {
        .first_present = 1, .last_present = 1, .usb_type = 1,
        .vbus_uv = 4881000, .port_limit_ua = 500000, .temperature_centi = 2790,
        .cell_max_mv = 4340, .soc = 87, .gauge_fresh = true,
        .power_role = ACE6_USB_NOT_REVERSE, .charger_status = ACE6_BATT_STATUS_NOT_CHARGING,
        .connector_safe = true, .sink_confirmed = true, .pack_verified = true, .votes_allow = true,
        .discharge_safe = true,
        .high_fcc_gear = true, .fv_decrease_mv = 40,
    };
    struct ace6_sdp_write plan[ACE6_SDP_START_WRITES];
    assert(ace6_sdp_start_plan(&in, plan));
    assert(plan[0].control == ACE6_PMIC_SET_CHARGE_ENABLED && plan[0].value == 0);
    assert(plan[1].control == ACE6_PMIC_SET_ICL_UA && plan[1].value == 500000);
    assert(plan[2].control == ACE6_PMIC_SET_FV_MV && plan[2].value == 4490);
    assert(plan[3].control == ACE6_PMIC_SET_FCC_UA && plan[3].value == 600000);
    assert(plan[4].control == ACE6_PMIC_SET_CHARGE_ENABLED && plan[4].value == 1);
    in.port_limit_ua = 100000;
    assert(ace6_sdp_limits(&in).icl_ua == 100000);
    in.port_limit_ua = 1500000;
    assert(ace6_sdp_limits(&in).icl_ua == 500000);
    in.temperature_centi = -1;
    assert(ace6_sdp_limits(&in).fcc_ua == 380000);
    in.high_fcc_gear = false;
    assert(ace6_sdp_limits(&in).fcc_ua == 600000);
    in.temperature_centi = -1001;
    assert(ace6_sdp_limits(&in).blocked & ACE6_SDP_TEMPERATURE);
    in.temperature_centi = 5300;
    assert(ace6_sdp_limits(&in).blocked & ACE6_SDP_TEMPERATURE);
    in.temperature_centi = 4500;
    assert(ace6_sdp_limits(&in).base_fv_mv == 4130);
    assert(ace6_sdp_limits(&in).blocked & ACE6_SDP_FULL);
    in.temperature_centi = 2500;
    in.soc = 100;
    assert(!ace6_sdp_start_plan(&in, plan));
    in.soc = 87;
    in.fv_decrease_mv = -1;
    assert(!ace6_sdp_start_plan(&in, plan));
    in.fv_decrease_mv = 40;
    in.last_present = 0;
    assert(!ace6_sdp_start_plan(&in, plan));
    in.last_present = 1;
    in.vbus_uv = 4299999;
    assert(ace6_sdp_limits(&in).blocked & ACE6_SDP_INPUT);
    in.vbus_uv = 5500001;
    assert(ace6_sdp_limits(&in).blocked & ACE6_SDP_INPUT);
    in.vbus_uv = 4881000;
    in.power_role = ACE6_USB_REVERSE;
    assert(ace6_sdp_limits(&in).blocked & ACE6_SDP_SINK);
    in.power_role = -1;
    assert(!ace6_sdp_start_plan(&in, plan));
    in.power_role = ACE6_USB_NOT_REVERSE;
    in.charger_status = ACE6_BATT_STATUS_FULL;
    assert(ace6_sdp_limits(&in).blocked & ACE6_SDP_FULL);
    in.charger_status = -1;
    assert(ace6_sdp_limits(&in).blocked & ACE6_SDP_CHARGER);
    in.charger_status = ACE6_BATT_STATUS_NOT_CHARGING;
    in.discharge_safe = false;
    assert(ace6_sdp_limits(&in).blocked == ACE6_SDP_DISCHARGE);
    assert(!ace6_sdp_start_plan(&in, plan));
    in.discharge_safe = true;
    in.gauge_fresh = false;
    in.connector_safe = in.sink_confirmed = in.pack_verified = in.votes_allow = false;
    assert(ace6_sdp_limits(&in).blocked == (ACE6_SDP_GAUGE | ACE6_SDP_CONNECTOR |
        ACE6_SDP_SINK | ACE6_SDP_PACK | ACE6_SDP_VOTES));
    assert(!ace6_sdp_start_plan(&in, plan));
    struct ace6_sdp_gear gear = { 0 };
    assert(!ace6_sdp_update_gear(&gear, -1, 3979));
    assert(ace6_sdp_update_gear(&gear, -1, 3980));
    assert(ace6_sdp_update_gear(&gear, -1, 3580));
    assert(!ace6_sdp_update_gear(&gear, -1, 3579));
    assert(ace6_sdp_update_gear(&gear, 2790, 3980));
    assert(ace6_sdp_update_gear(&gear, 2790, 3800));
    assert(!ace6_sdp_update_gear(&gear, 3500, 3979));
    puts("SDP policy: ICL, FCC/FV, gear hysteresis, ordered SET plan and protection denials passed");
}

static void
test_sdp_actions(void)
{
    struct ace6_sdp_action plan[3];
    struct ace6_sdp_action_guard guard = {
        .attachment_generation = 7, .attached = true, .sdp = true, .sink = true,
        .connector_safe = true, .thermal_recovered = false, .gauge_fresh = true,
        .pack_verified = true, .votes_allow = true, .typec_detected = true,
        .discharge_active = false, .charger_status = ACE6_BATT_STATUS_NOT_CHARGING,
    };
    assert(ace6_sdp_overheat_plan(&guard, plan) == 3);
    assert(plan[0].op == ACE6_SDP_ACTION_TYPEC_MODE && plan[0].value == 3 && plan[0].wait_ms == 15);
    assert(plan[1].op == ACE6_SDP_ACTION_INPUT_LIMIT && plan[1].value == 0 && plan[1].wait_ms == 20);
    assert(plan[2].op == ACE6_SDP_ACTION_DISCHARGE && plan[2].value == 1 && plan[2].wait_ms == 0);
    guard.discharge_active = true;
    assert(ace6_sdp_overheat_plan(&guard, plan) == 0);
    guard.thermal_recovered = true;
    assert(ace6_sdp_recover_plan(&guard, 500000, plan) == 3);
    assert(plan[0].op == ACE6_SDP_ACTION_DISCHARGE && plan[0].value == 0);
    assert(plan[1].op == ACE6_SDP_ACTION_TYPEC_MODE && plan[1].value == 0);
    assert(plan[2].op == ACE6_SDP_ACTION_INPUT_LIMIT && plan[2].value == 500000);
    assert(ace6_sdp_recover_plan(&guard, 0, plan) == 0);
    assert(ace6_sdp_recover_plan(&guard, UINT32_MAX, plan) == 0);
    guard.attachment_generation = 0;
    assert(ace6_sdp_recover_plan(&guard, 500000, plan) == 0);
    puts("SDP actuation: guarded CC disable, suspend, discharge and bounded recovery order passed");
}

static void sdp_readbacks(int icl, int output, int fcc, int fv)
{
    respond(ACE6_USB_INPUT_LIMIT, icl);
    respond(ACE6_BATT_CHG_EN, output);
    respond(ACE6_BATT_FCC, fcc);
    respond(ACE6_BATT_FV_RAW, fv);
}

static void sdp_pack_telemetry(int firmware_auth, int firmware_hmac)
{
    respond(ACE6_USB_CID, 1);
    respond(ACE6_BATT_PRESENT, 1);
    respond(ACE6_BATT_FW_AUTH, firmware_auth);
    respond(ACE6_BATT_FW_HMAC, firmware_hmac);
}

static void
test_sdp_poll(void)
{
    mode = ACE6_BATTERY_SN28_SDP_QUALIFY;
    memset(&battery, 0, sizeof(battery));
    mock_gauge = (struct ace6_charge_gauge){ .temperature_centi = 2790, .cell_max_mv = 4340, .soc = 87 };
    fresh_gauge = true;
    discharge_readable = true;
    discharge_active = false;
    assert(battery_enabled() && battery_start());
    poll();
    input_round(1);
    respond(ACE6_USB_PORT_LIMIT, 500000);
    respond(ACE6_USB_POWER_ROLE, ACE6_USB_NOT_REVERSE);
    sdp_pack_telemetry(1, 1);
    assert(!monitor_active);
    sdp_readbacks(1500000, 0, 6500000, 8900000);
    reply_typec = ACE6_TYPEC_SINK;
    policy_end(ACE6_BATT_STATUS_NOT_CHARGING);
    assert(battery.last_readback.icl_ua == 1500000 && battery.last_readback.output_enabled == 0);
    assert(battery.last_readback.fcc_ua == 6500000 && battery.last_readback.fv_raw == 8900000);
    assert(ace6_battery_usb_snapshot().status == ACE6_BATT_STATUS_NOT_CHARGING);
    assert(battery.sdp_reported && battery.last_sdp.icl_ua == 500000 && battery.last_sdp.fcc_ua == 600000);
    assert(battery.last_sdp.base_fv_mv == 4530 && battery.last_sdp.fv_mv == 0);
    assert(battery.last_sdp.blocked == (ACE6_SDP_CONNECTOR | ACE6_SDP_PACK | ACE6_SDP_VOTES));
    assert(battery.last_readback.firmware_auth == 1 && battery.last_readback.firmware_hmac == 1);
    assert(battery.last_sdp_role == ACE6_USB_NOT_REVERSE && battery.sdp_gear.high);
    assert(!battery.last_connector.fresh && monitor_active && usbtemp_requests == 1);
    connector = (struct ace6_usbtemp_status){ .fresh = true, .left.celsius = 27, .right.celsius = 28 };
    advance_period();
    input_round(1);
    respond(ACE6_USB_PORT_LIMIT, 500000);
    assert(pending && query == ACE6_USB_POWER_ROLE);
    reply_error = EPROTO;
    poll();
    respond(ACE6_USB_CID, 1);
    respond(ACE6_BATT_PRESENT, 1);
    respond(ACE6_BATT_FW_AUTH, 0);
    assert(pending && query == ACE6_BATT_FW_HMAC);
    reply_error = EPROTO;
    poll();
    respond(ACE6_USB_INPUT_LIMIT, ACE6_USB_ICL_RELEASED);
    respond(ACE6_BATT_CHG_EN, 1);
    assert(pending && query == ACE6_BATT_FCC);
    reply_error = EPROTO;
    poll();
    respond(ACE6_BATT_FV_RAW, 8900000);
    policy_end(ACE6_BATT_STATUS_FULL);
    assert(battery.last_readback.icl_ua == ACE6_USB_ICL_RELEASED && battery.last_readback.output_enabled == 1);
    assert(battery.last_readback.fcc_ua == -1 && battery.last_readback.fv_raw == 8900000);
    assert(battery.last_readback.firmware_auth == 0 && battery.last_readback.firmware_hmac == -1);
    assert(battery.last_sdp_role == -1 && (battery.last_sdp.blocked & ACE6_SDP_FULL));
    assert(usbtemp_requests == 1 && battery.last_connector.fresh);
    assert(battery.last_connector.left.celsius == 27 && battery.last_connector.right.celsius == 28);
    advance_period();
    input_round(1);
    respond(ACE6_USB_PORT_LIMIT, 500000);
    respond(ACE6_USB_POWER_ROLE, ACE6_USB_NOT_REVERSE);
    sdp_pack_telemetry(1, 1);
    sdp_readbacks(500000, 1, 600000, 8900000);
    assert(pending && query == ACE6_BATT_CHARGER_STATE);
    reply_error = EPROTO;
    poll();
    respond(ACE6_USB_IN_STATUS, 1);
    assert(usbtemp_requests == 1 && battery.last_connector.fresh);
    assert(battery.last_sdp.blocked & ACE6_SDP_CHARGER);
    advance_period();
    input_round(1);
    respond(ACE6_USB_PORT_LIMIT, 500000);
    respond(ACE6_USB_POWER_ROLE, ACE6_USB_NOT_REVERSE);
    respond(ACE6_USB_CID, 1);
    respond(ACE6_BATT_PRESENT, 1);
    respond(ACE6_BATT_FW_AUTH, 1);
    assert(pending && query == ACE6_BATT_FW_HMAC);
    now += BATT_RESPONSE_MS;
    poll();
    assert(!pending && !battery.sdp_reported && battery.typec == ACE6_TYPEC_UNKNOWN);
    assert(ace6_battery_usb_snapshot().status == ACE6_BATT_STATUS_UNKNOWN);
    advance_period();
    input_round(1);
    respond(ACE6_USB_PORT_LIMIT, 500000);
    respond(ACE6_USB_POWER_ROLE, ACE6_USB_NOT_REVERSE);
    respond(ACE6_USB_CID, 1);
    respond(ACE6_BATT_PRESENT, 1);
    respond(ACE6_BATT_FW_AUTH, 1);
    sdp_readbacks(500000, 0, 600000, 8900000);
    reply_typec = ACE6_TYPEC_FAULT;
    policy_end(ACE6_BATT_STATUS_NOT_CHARGING);
    assert(battery.last_readback.typec == ACE6_TYPEC_FAULT && battery.last_readback.firmware_hmac == -1);
    assert((battery.last_sdp.blocked & (ACE6_SDP_CONNECTOR | ACE6_SDP_SINK)) ==
        (ACE6_SDP_CONNECTOR | ACE6_SDP_SINK));
    advance_period();
    respond(ACE6_USB_IN_STATUS, 1);
    respond(ACE6_USB_VOLTAGE, 4881000);
    respond(ACE6_USB_CURRENT, 490000);
    respond(ACE6_USB_TYPE, 2);
    policy_end(ACE6_BATT_STATUS_NOT_CHARGING);
    assert(!battery.sdp_reported && !battery.sdp_gear.valid);
    assert(!connector.fresh && !monitor_active && usbtemp_invalidations > 0 && usbtemp_requests == 1);
    now = battery.usb_detail_retry_ms[ACE6_BATT_FW_HMAC];
    advance_period();
    input_round(1);
    respond(ACE6_USB_PORT_LIMIT, 500000);
    respond(ACE6_USB_POWER_ROLE, ACE6_USB_REVERSE);
    sdp_pack_telemetry(1, 1);
    discharge_active = true;
    sdp_readbacks(0, 0, 0, 8900000);
    reply_typec = ACE6_TYPEC_SOURCE;
    policy_end(ACE6_BATT_STATUS_NOT_CHARGING);
    assert(!monitor_active && (battery.last_sdp.blocked & ACE6_SDP_SINK));
    assert(battery.last_sdp.blocked & ACE6_SDP_DISCHARGE);
    advance_period();
    input_round(1);
    assert(pending && query == ACE6_USB_PORT_LIMIT);
    notice_on_reply = true;
    respond(ACE6_USB_PORT_LIMIT, 500000);
    assert(!battery.sdp_reported && !pending);
    poll();
    input_round(0);
    respond(ACE6_USB_IN_STATUS, 0);
    assert(!battery.sdp_reported && ace6_battery_usb_snapshot().online == 0);
    battery_stop();
    puts("SDP qualification: connector safety, optional errors, timeout recovery, reverse role and unplug passed");
}

int main(void)
{
    test_usb();
    test_probe();
    test_policy();
    test_optional_usb_details();
    test_sdp_plan();
    test_sdp_actions();
    test_sdp_poll();
}
'''

def main():
    body = "\n".join(line for line in driver.read_text().splitlines() if not line.startswith("#include"))
    with tempfile.TemporaryDirectory(prefix="ace6-battery-pmic-state-") as workspace:
        source = Path(workspace) / "battery-pmic-state.c"
        binary = source.with_suffix("")
        source.write_text(preamble + body + test)
        subprocess.run(
            [os.environ.get("CC", "cc"), "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-variable",
             "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-fno-pie", "-no-pie",
             "-I", str(bsd), str(source), "-o", str(binary)],
            check=True,
        )
        subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    main()
