"""Exercise production battery_poll with a deterministic PMIC and clock."""
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
bsd = root / "xnu26/files/bsd"
driver = bsd / "dev/ace6/power/ace6_battery.c"
socinfo = root / "common/drivers/board/ace6"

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
#include "dev/ace6/power/Ace6ChargeCv.h"
#include "dev/ace6/power/Ace6ChargeVotes.h"
#include "dev/ace6/power/Ace6Sn28Auth.h"
#include "Sm8750SocInfo.h"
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
static struct ace6_pmic_typec reply_port;
static bool pending, set_pending, notice, disconnected, notice_on_reply, peer_closed;
static enum ace6_pmic_control set_control;
static uint32_t set_value;
static bool fresh_gauge;
static bool monitor_active;
static struct ace6_usbtemp_status connector;
static bool discharge_readable, discharge_active, discharge_configured;
bool ace6_usbtemp_start(void) { return true; }
void ace6_usbtemp_stop(void) { ace6_usbtemp_invalidate(); }
bool ace6_usbdischg_start(bool configure) { discharge_configured = configure; return true; }
void ace6_usbdischg_stop(void) {}
bool ace6_usbdischg_snapshot(struct ace6_usbdischg_state *state)
{
    if (!discharge_readable) return false;
    *state = (struct ace6_usbdischg_state){
        .found = true, .writable = true, .identity_valid = true, .output_high = discharge_active,
        .gpio = {
            .type = 0x10, .subtype = 0x13, .pull = 5, .out_ctl = 1, .mode = 2, .enable = 0x80,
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
bool ace6_ufs_charge_cv_record(uint8_t out[ACE6_CHARGE_CV_RECORD_SIZE])
{
    memset(out, 0, ACE6_CHARGE_CV_RECORD_SIZE);
    memcpy(out, "cycle_cv_down", sizeof("cycle_cv_down"));
    ace6_battery_put(out + 16, 200);
    ace6_battery_put(out + 20, 20);
    ace6_battery_put(out + 24, 120);
    return true;
}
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
void ace6_adsp_pmic_reconnect(void) { pending = false; set_pending = false; }
bool ace6_adsp_pmic_take_usb_notice(bool *connected)
{
    bool result = notice;
    notice = false;
    if (connected) *connected = !disconnected && !peer_closed;
    return result;
}
int ace6_adsp_pmic_send(unsigned requested) { if (disconnected) return ENXIO; assert(!pending); query = requested; sent++; pending = true; return 0; }
int ace6_adsp_pmic_set(enum ace6_pmic_control control, uint32_t value)
{
    if (disconnected) return ENXIO;
    assert(!pending && !set_pending);
    set_control = control;
    set_value = value;
    set_pending = true;
    sent++;
    return 0;
}
int ace6_adsp_pmic_result(struct ace6_pmic_sample *sample)
{
    assert(pending || set_pending);
    if (reply_error == EAGAIN) return EAGAIN;
    int current_error = reply_error;
    if (!current_error && pending)
        *sample = (struct ace6_pmic_sample){ .value = reply_value, .typec = reply_typec, .port = reply_port };
    reply_typec = ACE6_TYPEC_UNKNOWN;
    reply_port = (struct ace6_pmic_typec){ 0 };
    if (notice_on_reply) { notice = true; notice_on_reply = false; }
    reply_error = EAGAIN;
    pending = false;
    set_pending = false;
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
    assert(plan[ACE6_SDP_RELEASE_STEP].control == ACE6_PMIC_SET_ICL_UA &&
        plan[ACE6_SDP_RELEASE_STEP].value == UINT32_MAX);
    assert(plan[ACE6_SDP_ICL_STEP].control == ACE6_PMIC_SET_ICL_UA && plan[ACE6_SDP_ICL_STEP].value == 500000);
    assert(plan[ACE6_SDP_FV_STEP].control == ACE6_PMIC_SET_FV_MV && plan[ACE6_SDP_FV_STEP].value == 4490);
    assert(plan[ACE6_SDP_FCC_STEP].control == ACE6_PMIC_SET_FCC_UA && plan[ACE6_SDP_FCC_STEP].value == 600000);
    assert(plan[ACE6_SDP_ENABLE_STEP].control == ACE6_PMIC_SET_CHARGE_ENABLED && plan[ACE6_SDP_ENABLE_STEP].value == 1);
    assert(plan[6].control == ACE6_PMIC_SET_FCC_UA && plan[6].value == 600000);
    assert(plan[7].control == ACE6_PMIC_SET_ICL_UA && plan[7].value == 500000);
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
test_native_protection_state(void)
{
    struct ace6_sdp_temp_state temp = { 0 };
    assert(ace6_sdp_update_temp_region(&temp, 2500) == 5);
    assert(ace6_sdp_update_temp_region(&temp, 3499) == 5);
    assert(ace6_sdp_update_temp_region(&temp, 3510) == 6);
    assert(ace6_sdp_update_temp_region(&temp, 3290) == 5);
    assert(ace6_sdp_update_temp_region(&temp, 3200) == 5);
    assert(ace6_sdp_update_temp_region(&temp, 3600) == 5);
    assert(ace6_sdp_update_temp_region(&temp, 3700) == 6);
    assert(ace6_sdp_update_temp_region(&temp, 3490) == 6);
    assert(ace6_sdp_update_temp_region(&temp, 3290) == 5);
    assert(ace6_sdp_update_temp_region(&temp, 1000) == 3);
    assert(ace6_sdp_update_temp_region(&temp, 1300) == 3);
    assert(ace6_sdp_update_temp_region(&temp, 1400) == 4);

    struct ace6_sdp_fv_state fv = { 0 };
    assert(!ace6_sdp_update_fv_over(&fv, true, 5, 4540));
    assert(!ace6_sdp_update_fv_over(&fv, true, 5, 4540));
    assert(ace6_sdp_update_fv_over(&fv, true, 5, 4540));
    assert(fv.over_count == 3);
    ace6_sdp_reset_fv_over(&fv);
    assert(!fv.over && fv.over_count == 0);

    struct ace6_sdp_input in = {
        .first_present = 1, .last_present = 1, .usb_type = ACE6_USB_TYPE_SDP,
        .vbus_uv = 5000000, .port_limit_ua = 500000, .temperature_centi = 2500,
        .temp_region = 5, .temp_region_valid = true, .cell_max_mv = 4340, .soc = 80,
        .power_role = ACE6_USB_NOT_REVERSE, .charger_status = ACE6_BATT_STATUS_CHARGING,
        .gauge_fresh = true, .connector_safe = true, .sink_confirmed = true,
        .pack_verified = true, .votes_allow = true, .discharge_safe = true,
        .fv_decrease_mv = 20, .fv_over_decrease_mv = 10,
    };
    assert(ace6_sdp_limits(&in).fv_mv == 4500);
    in.user_input_suspend = true;
    assert(ace6_sdp_limits(&in).blocked & ACE6_SDP_USER_SUSPEND);
    in.user_input_suspend = false;
    in.user_output_disable = true;
    assert(ace6_sdp_limits(&in).blocked & ACE6_SDP_USER_DISABLE);

    struct ace6_sdp_write plan[ACE6_SDP_STOP_WRITES];
    assert(ace6_sdp_stop_plan(plan) == 2);
    assert(plan[0].control == ACE6_PMIC_SET_CHARGE_ENABLED && plan[0].value == 0);
    assert(plan[1].control == ACE6_PMIC_SET_ICL_UA && plan[1].value == 0);
    puts("Native SDP protection: temperature hysteresis, three-sample over-FV latch, user stops and FV composition passed");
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

static void complete_sdp_sets(void)
{
    unsigned count = 0;
    while (battery.setting && count++ < ACE6_SDP_START_WRITES + ACE6_SDP_STOP_WRITES + 2) {
        poll();
        if (set_pending) {
            reply_error = 0;
            poll();
        }
    }
    assert(!battery.setting && !set_pending);
}

static void sdp_pack_telemetry(int firmware_auth, int firmware_hmac)
{
    respond(ACE6_USB_CID, 1);
    respond(ACE6_USB_MOISTURE, 0);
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
    assert(!discharge_configured);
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
    respond(ACE6_USB_MOISTURE, 0);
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
    respond(ACE6_USB_MOISTURE, 0);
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
    respond(ACE6_USB_MOISTURE, 0);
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


struct auth_mock {
    unsigned step, fail_at;
    bool mismatch;
    struct ace6_sn28_auth_slot slot;
};

static bool auth_write(void *context, uint8_t reg, const uint8_t *bytes, unsigned length)
{
    struct auth_mock *mock = context;
    unsigned step = ++mock->step;
    if (step == 1) {
        assert(reg == 0x3f && length == 1 && bytes[0] == 0);
    } else if (step == 2) {
        assert(reg == 0x40 && length == sizeof(mock->slot.challenge));
        assert(!memcmp(bytes, mock->slot.challenge, length));
    } else {
        assert(step == 4 && reg == 0x54 && length == 1 && bytes[0] == 0x2d);
    }
    return step != mock->fail_at;
}

static void auth_wait(void *context, unsigned ms)
{
    struct auth_mock *mock = context;
    unsigned step = ++mock->step;
    assert((step == 3 && ms == 5) || (step == 5 && ms == 10));
}

static bool auth_read(void *context, uint8_t reg, uint8_t *bytes, unsigned length)
{
    struct auth_mock *mock = context;
    assert(++mock->step == 6 && reg == 0x40 && length == sizeof(mock->slot.expected));
    for (unsigned i = 0; i < length; i++) bytes[i] = mock->slot.expected[length - 1 - i];
    bytes[0] ^= mock->mismatch;
    return mock->step != mock->fail_at;
}

static void test_auth_slot(void)
{
    struct auth_mock mock = { 0 };
    const struct ace6_sn28_auth_io io = { &mock, auth_write, auth_read, auth_wait };
    assert(!ace6_sn28_verify_slot(&io, &mock.slot) && !mock.step);
    for (unsigned i = 0; i < ACE6_SN28_AUTH_BYTES; i++) {
        mock.slot.challenge[i] = i + 1;
        mock.slot.expected[i] = i + 32;
    }
    const unsigned failures[] = { 1, 2, 4, 6 };
    for (unsigned i = 0; i < sizeof(failures) / sizeof(failures[0]); ++i) {
        mock.step = 0;
        mock.fail_at = failures[i];
        assert(!ace6_sn28_verify_slot(&io, &mock.slot) && mock.step == failures[i]);
    }
    mock.step = mock.fail_at = 0;
    mock.slot.result = 0;
    assert(ace6_sn28_verify_slot(&io, &mock.slot) && mock.step == 6);
    mock.step = 0;
    mock.slot.result = 1;
    mock.mismatch = true;
    assert(!ace6_sn28_verify_slot(&io, &mock.slot) && mock.step == 6);
}

static uint8_t auth_smem[Sm8750SmemBytes];

static int auth_smem_read(void *ctx, uint32_t offset, uint32_t *out)
{
    assert(ctx == auth_smem);
    assert(!(offset & 3) && (offset >= Sm8750SmemTocOffset ||
        (offset >= Sm8750SmemGlobalStart && offset < Sm8750SmemGlobalEnd)));
    *out = ace6_battery_word(auth_smem + offset);
    return 0;
}

static void test_auth_smem(void)
{
    const Sm8750SocInfoIo io = { auth_smem, auth_smem_read };
    uint8_t *toc = auth_smem + Sm8750SmemTocOffset;
    uint8_t *part = auth_smem + Sm8750SmemGlobalStart;
    uint32_t words[22];
    memcpy(toc, "$TOC", 4);
    ace6_battery_put(toc + 4, 1);
    ace6_battery_put(toc + 8, 1);
    ace6_battery_put(toc + 32, Sm8750SmemGlobalStart);
    ace6_battery_put(toc + 36, 0x1000);
    ace6_battery_put(toc + 44, 0xfffefffe);
    ace6_battery_put(toc + 48, 32);
    memcpy(part, "$PRT", 4);
    ace6_battery_put(part + 4, 0xfffefffe);
    ace6_battery_put(part + 8, 0x1000);
    ace6_battery_put(part + 12, 48 + sizeof(words));
    ace6_battery_put(part + 16, 0x1000);
    ace6_battery_put(part + 32, (ACE6_SN28_AUTH_ITEM << 16) | 0xa5a5);
    ace6_battery_put(part + 36, sizeof(words));
    ace6_battery_put(part + 48 + sizeof(words) - 4, 0x11223344);
    assert(Sm8750SmemReadItemPrefix(&io, ACE6_SN28_AUTH_ITEM, words, sizeof(words)) == Sm8750SocInfoOk);
    assert(words[0] == 0 && words[21] == 0x11223344);
    assert(Sm8750SmemReadItemPrefix(&io, 419, words, sizeof(words)) == Sm8750SocInfoMissing);
    ace6_battery_put(part + 40, 4);
    assert(Sm8750SmemReadItemPrefix(&io, ACE6_SN28_AUTH_ITEM, words, sizeof(words)) == Sm8750SocInfoShort);
    ace6_battery_put(toc + 32, Sm8750SmemGlobalEnd);
    assert(Sm8750SmemReadItemPrefix(&io, ACE6_SN28_AUTH_ITEM, words, sizeof(words)) == Sm8750SocInfoOutOfBounds);
}

static void test_cv_and_votes(void)
{
    uint8_t raw[ACE6_CHARGE_CV_RECORD_SIZE];
    struct ace6_charge_cv record, effective;
    assert(ace6_ufs_charge_cv_record(raw));
    assert(!ace6_charge_cv_decode(raw, sizeof(raw) - 1, &record));
    raw[13] = 1;
    assert(!ace6_charge_cv_decode(raw, sizeof(raw), &record));
    raw[13] = 0;
    assert(ace6_charge_cv_decode(raw, sizeof(raw), &record));
    assert(ace6_charge_cv_effective(record, 374, 0, &effective));
    assert(effective.cycles == 200 && effective.fv_mv == 20 && effective.vct_mv == 120);
    assert(ace6_charge_cv_effective(record, 400, 0, &effective));
    assert(effective.cycles == 400 && effective.fv_mv == 40 && effective.vct_mv == 140);
    assert(ace6_charge_cv_effective(record, 199, 0, &effective));
    assert(effective.cycles == 199 && effective.fv_mv == 0 && effective.vct_mv == 100);
    assert(ace6_charge_cv_effective(record, 400, 100, &effective));
    assert(effective.fv_mv == 0 && effective.vct_mv == 100);
    assert(!ace6_charge_cv_effective(record, -1, 0, &effective));
    assert(!ace6_charge_cv_effective(record, 374, 101, &effective));
    ace6_battery_put(raw + 16, 5001);
    assert(!ace6_charge_cv_decode(raw, sizeof(raw), &record));
    assert(ace6_ufs_charge_cv_record(raw));
    ace6_battery_put(raw + 20, UINT32_MAX);
    assert(!ace6_charge_cv_decode(raw, sizeof(raw), &record));
    assert(ace6_ufs_charge_cv_record(raw));
    ace6_battery_put(raw + 24, 181);
    assert(!ace6_charge_cv_decode(raw, sizeof(raw), &record));

    struct ace6_charge_votes votes = { 0 };
    ace6_charge_stop_vote(&votes, ACE6_CHARGE_VOTE_SUSPEND, false);
    ace6_charge_stop_vote(&votes, ACE6_CHARGE_VOTE_DISABLE, false);
    ace6_charge_min_vote(&votes, ACE6_CHARGE_VOTE_ICL, 500000);
    ace6_charge_min_vote(&votes, ACE6_CHARGE_VOTE_ICL, 1500000);
    ace6_charge_min_vote(&votes, ACE6_CHARGE_VOTE_ICL, 100000);
    ace6_charge_min_vote(&votes, ACE6_CHARGE_VOTE_FCC, 600000);
    assert(!ace6_charge_votes_allow(&votes));
    ace6_charge_min_vote(&votes, ACE6_CHARGE_VOTE_FV, 4510);
    assert(votes.icl_ua == 100000 && ace6_charge_votes_allow(&votes));
    ace6_charge_stop_vote(&votes, ACE6_CHARGE_VOTE_DISABLE, true);
    ace6_charge_stop_vote(&votes, ACE6_CHARGE_VOTE_DISABLE, false);
    assert(!ace6_charge_votes_allow(&votes));
    votes.stop = 0;
    ace6_charge_min_vote(&votes, ACE6_CHARGE_VOTE_ICL, 0);
    assert(votes.icl_ua == 0 && !ace6_charge_votes_allow(&votes));
}

static void test_native_sdp(void)
{
    mode = ACE6_BATTERY_SN28_SDP_POLICY;
    memset(&battery, 0, sizeof(battery));
    mock_gauge = (struct ace6_charge_gauge){
        .temperature_centi = 2790, .cell_max_mv = 4340, .soc = 87, .cycles = 374, .pack_verified = true,
    };
    fresh_gauge = true;
    connector = (struct ace6_usbtemp_status){ .fresh = true };
    discharge_active = false;
    assert(battery_enabled() && battery_start() && battery.cv_available);
    assert(discharge_configured);
    poll();
    input_round(1);
    respond(ACE6_USB_PORT_LIMIT, 500000);
    respond(ACE6_USB_POWER_ROLE, ACE6_USB_NOT_REVERSE);
    sdp_pack_telemetry(0, 0);
    sdp_readbacks(500000, 0, 600000, 8900000);
    reply_typec = ACE6_TYPEC_SINK;
    policy_end(ACE6_BATT_STATUS_NOT_CHARGING);
    assert(battery.last_sdp.fv_mv == 4510 && battery.last_sdp.blocked == 0);
    assert(battery.last_votes.available == (ACE6_CHARGE_VOTE_SUSPEND | ACE6_CHARGE_VOTE_DISABLE |
        ACE6_CHARGE_VOTE_ICL | ACE6_CHARGE_VOTE_FCC | ACE6_CHARGE_VOTE_FV));
    complete_sdp_sets();
    assert(battery.requested_icl_ua == 500000 &&
        battery.requested_fcc_ua == 600000 && battery.requested_fv_mv == 4510);
    assert((battery.last_votes.available & ACE6_CHARGE_VOTE_FV) != 0);
    assert(ace6_battery_usb_snapshot().status == ACE6_BATT_STATUS_NOT_CHARGING);
    advance_period();
    input_round(1);
    respond(ACE6_USB_PORT_LIMIT, 500000);
    respond(ACE6_USB_POWER_ROLE, ACE6_USB_NOT_REVERSE);
    sdp_pack_telemetry(1, 1);
    sdp_readbacks(0, 0, 6500000, 4510);
    reply_typec = ACE6_TYPEC_SINK;
    policy_end(ACE6_BATT_STATUS_NOT_CHARGING);
    assert(!battery.last_sdp.blocked && !battery.last_votes.stop && !battery.setting);

    advance_period();
    mock_gauge.pack_verified = false;
    input_round(1);
    respond(ACE6_USB_PORT_LIMIT, 500000);
    respond(ACE6_USB_POWER_ROLE, ACE6_USB_NOT_REVERSE);
    sdp_pack_telemetry(1, 1);
    sdp_readbacks(0, 0, 600000, 8900000);
    reply_typec = ACE6_TYPEC_SINK;
    policy_end(ACE6_BATT_STATUS_NOT_CHARGING);
    assert(battery.last_sdp.blocked & ACE6_SDP_PACK);
    assert(battery.last_votes.stop == ACE6_CHARGE_VOTE_DISABLE && battery.setting);
    battery_stop();
    puts("Native SDP providers: boot authentication sequence, CV aging, torn or absent votes and unsafe limits passed");
}

static void test_sdp_moisture(void)
{
    mode = ACE6_BATTERY_SN28_SDP_POLICY;
    memset(&battery, 0, sizeof(battery));
    mock_gauge = (struct ace6_charge_gauge){
        .temperature_centi = 2790, .cell_max_mv = 4340, .soc = 87, .cycles = 374, .pack_verified = true,
    };
    fresh_gauge = true;
    connector = (struct ace6_usbtemp_status){ .fresh = true };
    discharge_active = false;
    assert(battery_start());
    const struct { int moisture; unsigned misc; bool blocked; } cases[] = {
        { 1, 0xab, true }, { -1, 0xab, true }, { 0, 0xbb, true },
        { 0, 0xab, false }, { 1, 0x29, true }, { 0, 0x29, false },
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        advance_period();
        input_round(1);
        respond(ACE6_USB_PORT_LIMIT, 500000);
        respond(ACE6_USB_POWER_ROLE, ACE6_USB_NOT_REVERSE);
        respond(ACE6_USB_CID, 1);
        if (cases[i].moisture < 0) {
            assert(query == ACE6_USB_MOISTURE && pending);
            reply_error = EPROTO;
            poll();
        } else respond(ACE6_USB_MOISTURE, cases[i].moisture);
        respond(ACE6_BATT_PRESENT, 1);
        respond(ACE6_BATT_FW_AUTH, 0);
        respond(ACE6_BATT_FW_HMAC, 0);
        sdp_readbacks(500000, 0, 6500000, 4510);
        uint8_t registers[ACE6_OEM_DATA_BYTES] = { 0 };
        ace6_battery_put(registers + 99 * 4, 0x2b09);
        ace6_battery_put(registers + 100 * 4, 0xa3);
        ace6_battery_put(registers + 103 * 4, 0x2b0b);
        ace6_battery_put(registers + 104 * 4, cases[i].misc);
        reply_typec = ace6_battery_decode_typec(registers, sizeof(registers), &reply_port);
        policy_end(ACE6_BATT_STATUS_NOT_CHARGING);
        assert(battery.last_readback.moisture == cases[i].moisture);
        assert(battery.last_readback.port.valid && battery.last_readback.port.misc == cases[i].misc);
        assert((battery.last_sdp.blocked != 0) == cases[i].blocked);
        assert(battery.policy_stopped == cases[i].blocked);
        if (!cases[i].blocked) assert(battery.setting);
        assert(battery.value[ACE6_USB_MOISTURE] == -1 && !battery.port.valid);
        complete_sdp_sets();
    }
    advance_period();
    input_round(1);
    respond(ACE6_USB_PORT_LIMIT, 500000);
    respond(ACE6_USB_POWER_ROLE, ACE6_USB_NOT_REVERSE);
    respond(ACE6_USB_CID, 1);
    notice_on_reply = true;
    respond(ACE6_USB_MOISTURE, 0);
    assert(!pending && battery.value[ACE6_USB_MOISTURE] == -1 && !battery.port.valid);
    poll();
    input_round(1);
    respond(ACE6_USB_PORT_LIMIT, 500000);
    respond(ACE6_USB_POWER_ROLE, ACE6_USB_NOT_REVERSE);
    respond(ACE6_USB_CID, 1);
    assert(pending && query == ACE6_USB_MOISTURE);
    now += BATT_RESPONSE_MS;
    poll();
    assert(!pending && battery.value[ACE6_USB_MOISTURE] == -1 && !battery.port.valid);
    assert(ace6_battery_usb_snapshot().status == ACE6_BATT_STATUS_UNKNOWN);
    battery_stop();
    puts("SDP Type-C: stock attached water candidate, firmware moisture, VBUS error, unknown verdict and edge isolation passed");
}

static void test_sdp_start_guard(void)
{
    memset(&battery, 0, sizeof(battery));
    mode = ACE6_BATTERY_SN28_SDP_POLICY;
    assert(battery_start());
    struct ace6_sdp_input input = {
        .first_present = 1, .last_present = 1, .usb_type = ACE6_USB_TYPE_SDP,
        .vbus_uv = 5000000, .port_limit_ua = 500000, .temperature_centi = 2790,
        .cell_max_mv = 4340, .soc = 87, .power_role = ACE6_USB_NOT_REVERSE,
        .charger_status = ACE6_BATT_STATUS_CHARGING, .gauge_fresh = true,
        .connector_safe = true, .sink_confirmed = true, .pack_verified = true,
        .votes_allow = true, .discharge_safe = true, .high_fcc_gear = true,
        .fv_decrease_mv = 20,
    };
    struct ace6_sdp_limits limits = ace6_sdp_limits(&input);
    assert(!limits.blocked);
    battery.policy_enabled_once = true;
    battery.requested_icl_ua = limits.icl_ua;
    battery.requested_fcc_ua = limits.fcc_ua;
    battery.requested_fv_mv = limits.fv_mv;
    battery.value[ACE6_USB_INPUT_LIMIT] = (int32_t)limits.icl_ua;
    battery.value[ACE6_BATT_FCC] = 6500000;
    battery.value[ACE6_BATT_CHG_EN] = 1;
    battery_schedule_sdp_plan(&input, &limits);
    assert(!battery.setting);
    assert(battery.requested_fcc_ua == limits.fcc_ua);

    battery.value[ACE6_USB_TYPE] = -1;
    battery_qualify_sdp(now, 1);
    assert(battery.policy_enabled_once);

    battery.value[ACE6_BATT_CHG_EN] = -1;
    battery_schedule_sdp_plan(&input, &limits);
    assert(!battery.setting);
    input.fv_over_decrease_mv = 10;
    limits = ace6_sdp_limits(&input);
    battery.value[ACE6_BATT_CHG_EN] = 0;
    battery_schedule_sdp_plan(&input, &limits);
    assert(!battery.setting);

    battery.value[ACE6_BATT_CHG_EN] = 1;
    mock_gauge = (struct ace6_charge_gauge){ .pack_verified = true,
        .temperature_centi = 2790, .cell_max_mv = 4340, .soc = 87 };
    fresh_gauge = true;
    discharge_readable = true;
    discharge_active = false;
    connector = (struct ace6_usbtemp_status){ .fresh = true };
    battery_schedule_sdp_plan(&input, &limits);
    assert(battery.setting && battery.set_update && battery.set_count == 1);
    poll();
    assert(set_pending && set_control == ACE6_PMIC_SET_FV_MV && set_value == limits.fv_mv);
    complete_sdp_sets();
    assert(battery.requested_fv_mv == limits.fv_mv);

    /* A known lower AP FCC vote and an excessive ICL readback only program
     * their respective limits. Leave output and the FV vote alone. */
    battery.requested_fcc_ua = 2200000;
    battery.value[ACE6_BATT_CHG_EN] = 1;
    battery.value[ACE6_USB_INPUT_LIMIT] = 1500000;
    battery_schedule_sdp_plan(&input, &limits);
    assert(battery.setting && battery.set_update && battery.set_count == 2);
    poll();
    assert(set_pending && set_control == ACE6_PMIC_SET_ICL_UA && set_value == limits.icl_ua);
    reply_error = 0;
    poll();
    assert(set_pending && set_control == ACE6_PMIC_SET_FCC_UA && set_value == limits.fcc_ua);
    complete_sdp_sets();
    assert(battery.requested_fcc_ua == limits.fcc_ua);

    battery.requested_fcc_ua = 2200000;
    battery.value[ACE6_BATT_CHG_EN] = 1;
    battery.value[ACE6_USB_INPUT_LIMIT] = (int32_t)limits.icl_ua;
    battery_schedule_sdp_plan(&input, &limits);
    assert(battery.setting && battery.set_update);
    connector.fresh = false;
    poll();
    assert(!set_pending && battery.setting && battery.policy_stopped);
    complete_sdp_sets();

    connector.fresh = true;
    battery_schedule_sdp_plan(&input, &limits);
    assert(battery.setting && !battery.set_update);
    poll();
    assert(set_pending && set_control == ACE6_PMIC_SET_CHARGE_ENABLED && set_value == 0);
    notice = true;
    reply_error = 0;
    poll();
    assert(!set_pending && battery.setting && battery.policy_stopped && battery.usb_dirty);
    complete_sdp_sets();

    battery.usb_dirty = false;
    battery_schedule_sdp_plan(&input, &limits);
    battery.set_step = ACE6_SDP_RELEASE_STEP;
    connector = (struct ace6_usbtemp_status){ .fresh = false };
    poll();
    assert(!set_pending && battery.setting && battery.policy_stopped);
    complete_sdp_sets();

    /* A protection failure after input release must reassert both stops. */
    battery_schedule_sdp_plan(&input, &limits);
    battery.set_step = ACE6_SDP_RELEASE_STEP + 1;
    poll();
    assert(!set_pending && battery.setting && battery.policy_stopped);
    complete_sdp_sets();

    battery.usb_dirty = false;
    battery_schedule_sdp_plan(&input, &limits);
    battery.set_step = ACE6_SDP_ENABLE_STEP;
    mock_gauge.pack_verified = true;
    connector = (struct ace6_usbtemp_status){ .fresh = true, .trip = ACE6_USBTEMP_ABSOLUTE };
    poll();
    assert(!set_pending && battery.setting && battery.policy_stopped);
    complete_sdp_sets();
    battery_schedule_sdp_plan(&input, &limits);
    battery.set_step = ACE6_SDP_ENABLE_STEP + 1;
    poll();
    assert(!set_pending && battery.setting && battery.policy_stopped);
    complete_sdp_sets();
    battery_stop();
    battery_qualify_sdp(now, 0);
    assert(!battery.policy_enabled_once && !battery.policy_stopped);
    puts("SDP start and update: independent ICL/FCC/FV, inhibited readback, edge drain and thermal stop passed");
}

static void test_sdp_set_failure(void)
{
    const struct ace6_sdp_input input = {
        .first_present = 1, .last_present = 1, .usb_type = ACE6_USB_TYPE_SDP,
        .vbus_uv = 5000000, .port_limit_ua = 500000, .temperature_centi = 2790,
        .cell_max_mv = 4340, .soc = 87, .power_role = ACE6_USB_NOT_REVERSE,
        .charger_status = ACE6_BATT_STATUS_NOT_CHARGING, .gauge_fresh = true,
        .connector_safe = true, .sink_confirmed = true, .pack_verified = true,
        .votes_allow = true, .discharge_safe = true, .high_fcc_gear = true,
        .fv_decrease_mv = 20,
    };
    struct ace6_sdp_limits limits = ace6_sdp_limits(&input);
    for (unsigned timeout = 0; timeout < 2; timeout++) {
        for (unsigned fail = 0; fail < ACE6_SDP_START_WRITES; fail++) {
            memset(&battery, 0, sizeof(battery));
            mode = ACE6_BATTERY_SN28_SDP_POLICY;
            assert(battery_start());
            mock_gauge = (struct ace6_charge_gauge){ .pack_verified = true,
                .temperature_centi = 2790, .cell_max_mv = 4340, .soc = 87 };
            fresh_gauge = true;
            connector = (struct ace6_usbtemp_status){ .fresh = true };
            battery.usb_dirty = false;
            battery_schedule_sdp_plan(&input, &limits);
            poll();
            for (unsigned step = 0; step < fail; step++) {
                assert(set_pending && battery.set_step == step);
                reply_error = 0;
                poll();
            }
            assert(set_pending && battery.set_step == fail);
            if (timeout) now += 3000;
            else reply_error = EPROTO;
            poll();
            assert(!set_pending && battery.setting && battery.policy_stopped);
            assert(battery.set_step == 0 && battery.requested_fv_mv == 0);
            assert(battery.set_plan[0].control == ACE6_PMIC_SET_CHARGE_ENABLED &&
                battery.set_plan[0].value == 0);
            assert(battery.set_plan[1].control == ACE6_PMIC_SET_ICL_UA &&
                battery.set_plan[1].value == 0);
            poll();
            assert(set_pending && set_value == 0);
            reply_error = EPROTO;
            poll();
            assert(!battery.setting && battery.policy_stop_failed);
            battery_schedule_sdp_plan(&input, &limits);
            assert(battery.setting && battery.policy_stopped &&
                battery.set_count == ACE6_SDP_STOP_WRITES);
            complete_sdp_sets();
            battery_stop();
        }
    }
    puts("SDP SET failures: rejection and timeout at all eight steps reassert output-disable and input-suspend passed");
}

int main(void)
{
    test_usb();
    test_probe();
    test_policy();
    test_optional_usb_details();
    test_sdp_plan();
    test_native_protection_state();
    test_sdp_actions();
    test_sdp_poll();
    test_auth_slot();
    test_auth_smem();
    test_cv_and_votes();
    test_native_sdp();
    test_sdp_moisture();
    test_sdp_start_guard();
    test_sdp_set_failure();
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
             "-I", str(bsd), "-I", str(socinfo), str(source), str(socinfo / "Sm8750SocInfo.c"), "-o", str(binary)],
            check=True,
        )
        subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    main()
