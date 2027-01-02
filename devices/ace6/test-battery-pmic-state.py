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
#include "dev/ace6/power/Ace6WiredPolicy.h"
#include "dev/ace6/power/Ace6DcpAicl.h"
#include "dev/ace6/power/Ace6ChargeCv.h"
#include "dev/ace6/power/Ace6ChargeVotes.h"
#include "dev/ace6/power/Ace6UfcsLimits.h"
#include "dev/ace6/power/Ace6UfcsProvider.h"
#include "dev/ace6/power/Ace6UfcsMonitor.h"
#include "dev/ace6/power/ace6_buck.h"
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
static unsigned wakeups, sent, query, probes, ufcs_notices;
static unsigned ufcs_refresh;
static unsigned mock_ufcs_power_reports, mock_ufcs_power_report_ready;
static bool mock_ufcs_power_ready;
static uint8_t mock_buck_control;
static int mock_buck_error;
static bool mock_ufcs_detached, mock_ufcs_reverse;
static struct ace6_ufcs_session_id mock_ufcs_session = { 1, 1 };
static struct ace6_ufcs_pdo mock_pdo;
static uint64_t mock_ufcs_word;
static struct ace6_ufcs_btb_sample mock_btb;
static bool mock_pump_active, mock_watchdog_armed;
static bool mock_usb_dpdm_busy;
static int mock_pump_error, mock_pump_stop_error;
static unsigned mock_pump_start_attempts, mock_pump_stop_attempts;
static bool mock_revoke_pump_start;
static struct ace6_ufcs_provider mock_provider;

bool hakios_ace6_usb_dpdm_idle(void) { return !mock_usb_dpdm_busy; }

int ace6_buck_input_control(uint8_t *value)
{
    if (mock_buck_error) return mock_buck_error;
    *value = mock_buck_control;
    return 0;
}
void ace6_buck_stop(void) {}

int ace6_sc8517_read_enabled(bool *enabled)
{
    if (mock_pump_error) return mock_pump_error;
    *enabled = mock_pump_active;
    return 0;
}
int ace6_sc8517_read_idle(bool *idle)
{
    if (mock_watchdog_armed) return EIO;
    bool enabled;
    int error = ace6_sc8517_read_enabled(&enabled);
    if (!error) *idle = !enabled;
    return error;
}
int ace6_sc8517_read_bypass(bool *working)
{
    if (mock_pump_error) return mock_pump_error;
    *working = mock_pump_active && mock_watchdog_armed;
    return 0;
}
int ace6_sc8517_start_owned(bool *owned, bool (*eligible)(void))
{
    assert(!*owned && !mock_pump_active && !mock_watchdog_armed);
    ++mock_pump_start_attempts;
    if (mock_revoke_pump_start) ufcs_notices |= ACE6_UFCS_STOP_PUMP;
    if (!eligible()) return EPERM;
    *owned = mock_pump_active = mock_watchdog_armed = true;
    return 0;
}
int ace6_sc8517_shutdown_owned(bool *owned)
{
    assert(*owned);
    ++mock_pump_stop_attempts;
    if (mock_pump_stop_error) return mock_pump_stop_error;
    mock_pump_active = false;
    mock_watchdog_armed = false;
    *owned = false;
    return 0;
}
static bool battery_ufcs_provider_start(void)
{
    mock_provider = (struct ace6_ufcs_provider){ .open = true };
    return true;
}
static void battery_ufcs_provider_clear(bool stop)
{
    ace6_ufcs_provider_clear(&mock_provider);
    if (stop) ace6_ufcs_provider_close(&mock_provider);
}
static bool battery_ufcs_provider_request(struct ace6_ufcs_session_id session)
{
    return ace6_ufcs_provider_queue(&mock_provider, session);
}
static int battery_ufcs_provider_result(struct ace6_ufcs_session_id session, struct ace6_ufcs_provider_reply *reply)
{
    if (ace6_ufcs_provider_take(&mock_provider, session, reply)) return 0;
    if (ace6_ufcs_same_session(mock_provider.session, session) &&
        (mock_provider.phase == UFCS_PROVIDER_QUEUED || mock_provider.phase == UFCS_PROVIDER_ISSUED)) return EAGAIN;
    return ECANCELED;
}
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
static bool discharge_write_ok = true, recovery_finish_ok = true;
bool ace6_usbtemp_start(bool ufcs) { (void)ufcs; return true; }
void ace6_usbtemp_stop(void) { ace6_usbtemp_invalidate(); }
bool ace6_usbdischg_start(bool configure) { discharge_configured = configure; return true; }
void ace6_usbdischg_stop(void) {}
bool ace6_usbdischg_set(bool enabled)
{
    if (!discharge_write_ok) return false;
    discharge_active = enabled;
    return true;
}
bool ace6_usbtemp_finish_recovery(void)
{
    if (!recovery_finish_ok || !connector.fresh || !connector.trip ||
        connector.recovery != ACE6_USBTEMP_RECOVERY_COOL) return false;
    connector = (struct ace6_usbtemp_status){ .fresh = true };
    return true;
}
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
struct ace6_ufcs_btb_sample ace6_usbtemp_btb_snapshot(void) { return mock_btb; }
struct ace6_board_thermals ace6_usbtemp_board_snapshot(void) { return (struct ace6_board_thermals){ 0 }; }
static struct ace6_charge_gauge mock_gauge;
static uint64_t mock_gauge_request, mock_gauge_epoch;
static bool mock_gauge_unavailable, mock_gauge_pending;
static uint64_t mock_ufcs_gauge_age_ms;
bool ace6_ufs_charge_cv_record(uint8_t out[ACE6_CHARGE_CV_RECORD_SIZE])
{
    memset(out, 0, ACE6_CHARGE_CV_RECORD_SIZE);
    memcpy(out, "cycle_cv_down", sizeof("cycle_cv_down"));
    ace6_battery_put(out + 16, 200);
    ace6_battery_put(out + 20, 20);
    ace6_battery_put(out + 24, 120);
    return true;
}
bool ace6_sn28_charge_snapshot(struct ace6_charge_gauge *out)
{
    if (fresh_gauge) *out = mock_gauge;
    return fresh_gauge;
}
uint64_t ace6_sn28_ufcs_begin_sampling(void)
{
    assert(!mock_gauge_request);
    if (mock_gauge_unavailable) return 0;
    mock_gauge_epoch += 2;
    return mock_gauge_request = mock_gauge_epoch | 1;
}
void ace6_sn28_ufcs_end_sampling(uint64_t request)
{
    assert(request && request == mock_gauge_request);
    mock_gauge_request = 0;
}
bool ace6_sn28_ufcs_snapshot(uint64_t request, struct ace6_charge_gauge *out)
{
    assert(request && request == mock_gauge_request);
    if (mock_gauge_pending || mock_ufcs_gauge_age_ms > ACE6_SN28_UFCS_MAX_AGE_MS ||
        now < mock_ufcs_gauge_age_ms || !ace6_sn28_charge_snapshot(out)) return false;
    out->sampled_ms = now - mock_ufcs_gauge_age_ms;
    return true;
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
    if (strstr(fmt, "UFCS PDO power_ready=")) {
        va_list args;
        va_start(args, fmt);
        mock_ufcs_power_report_ready = va_arg(args, unsigned);
        va_end(args);
        mock_ufcs_power_reports++;
        return;
    }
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
void ace6_adsp_pmic_reconnect(void) { pending = false; set_pending = false; mock_ufcs_power_ready = false; }
bool ace6_adsp_pmic_take_usb_notice(bool *connected)
{
    bool result = notice;
    notice = false;
    if (connected) *connected = !disconnected && !peer_closed;
    return result;
}
unsigned ace6_adsp_pmic_take_ufcs_notices(struct ace6_ufcs_session_id *session)
{
    unsigned result = ufcs_notices & ~ACE6_UFCS_POWER_READY;
    if (ufcs_notices & ACE6_UFCS_POWER_READY) mock_ufcs_power_ready = true;
    ufcs_notices = 0;
    if (result & ACE6_UFCS_SESSION_ABORT) {
        mock_ufcs_session.attachment++;
        mock_ufcs_power_ready = false;
    }
    if (session) *session = disconnected || peer_closed ? (struct ace6_ufcs_session_id){ 0 } : mock_ufcs_session;
    return result;
}
bool ace6_adsp_pmic_ufcs_power_ready(const struct ace6_ufcs_session_id *session)
{
    return !disconnected && !peer_closed && ace6_ufcs_same_session(*session, mock_ufcs_session) &&
        mock_ufcs_power_ready;
}
int ace6_adsp_pmic_ufcs_input(const struct ace6_ufcs_session_id *session, bool sink, unsigned *requested)
{
    if (disconnected || peer_closed) return ENOTCONN;
    if (!ace6_ufcs_same_session(*session, mock_ufcs_session)) return ECANCELED;
    if (ufcs_refresh & ACE6_UFCS_REFRESH_INPUT) {
        if (requested) *requested = ACE6_USB_IN_STATUS;
        return EAGAIN;
    }
    if (!sink) return 0;
    if (mock_ufcs_detached) return ENXIO;
    if (ufcs_refresh & ACE6_UFCS_REFRESH_ROLE) {
        if (requested) *requested = ACE6_USB_POWER_ROLE;
        return EAGAIN;
    }
    return mock_ufcs_reverse ? EPERM : 0;
}
static struct ace6_ufcs_input_epoch mock_ufcs_epoch;
int ace6_adsp_pmic_ufcs_input_epoch(const struct ace6_ufcs_session_id *session, struct ace6_ufcs_input_epoch *epoch)
{
    int error = ace6_adsp_pmic_ufcs_input(session, true, NULL);
    if (!error) *epoch = mock_ufcs_epoch;
    return error;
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
int ace6_adsp_pmic_send_in_session(unsigned requested, const struct ace6_ufcs_session_id *session)
{
    if (session && !session->transport) return EAGAIN;
    if (session && !ace6_ufcs_same_session(*session, mock_ufcs_session)) return ECANCELED;
    return ace6_adsp_pmic_send(requested);
}
int ace6_adsp_pmic_set_in_session(enum ace6_pmic_control control, uint32_t value,
    const struct ace6_ufcs_session_id *session)
{
    if (!session || !ace6_ufcs_same_session(*session, mock_ufcs_session)) return ECANCELED;
    if (control == ACE6_PMIC_UFCS_EXIT && (ufcs_refresh & ACE6_UFCS_REFRESH_INPUT)) return EAGAIN;
    int error = ace6_adsp_pmic_set(control, value);
    if (!error && (control == ACE6_PMIC_UFCS_START || control == ACE6_PMIC_UFCS_EXIT))
        mock_ufcs_power_ready = false;
    return error;
}
int ace6_adsp_pmic_result(struct ace6_pmic_sample *sample)
{
    assert(pending || set_pending);
    if ((!sample) != set_pending) return EINVAL;
    if (reply_error == EAGAIN) return EAGAIN;
    int current_error = reply_error;
    if (!current_error && pending) {
        *sample = (struct ace6_pmic_sample){ .value = reply_value, .typec = reply_typec, .port = reply_port };
        if (query == ACE6_UFCS_PDOS) sample->pdo[0] = mock_pdo;
        if (query == ACE6_UFCS_EMARK || query == ACE6_UFCS_POWER_INFO)
            sample->ufcs_words[0] = mock_ufcs_word;
        if (query == ACE6_USB_IN_STATUS && (ufcs_refresh & ACE6_UFCS_REFRESH_INPUT)) {
            ufcs_refresh &= ~ACE6_UFCS_REFRESH_INPUT;
            mock_ufcs_epoch.input++;
            if (mock_ufcs_detached != (reply_value == 0)) {
                mock_ufcs_detached = reply_value == 0;
                ufcs_notices &= ~ACE6_UFCS_SESSION_READY;
                ufcs_notices |= ACE6_UFCS_ATTACHMENT_CHANGED;
            }
        }
        if (query == ACE6_USB_POWER_ROLE && (ufcs_refresh & ACE6_UFCS_REFRESH_ROLE)) {
            ufcs_refresh &= ~ACE6_UFCS_REFRESH_ROLE;
            mock_ufcs_epoch.role++;
            mock_ufcs_reverse = reply_value == ACE6_USB_REVERSE;
        }
    }
    reply_typec = ACE6_TYPEC_UNKNOWN;
    reply_port = (struct ace6_pmic_typec){ 0 };
    if (notice_on_reply) { notice = true; notice_on_reply = false; }
    reply_error = EAGAIN;
    pending = false;
    set_pending = false;
    return current_error;
}
int ace6_adsp_pmic_result_in_session(struct ace6_pmic_sample *sample, const struct ace6_ufcs_session_id *session)
{
    if (!ace6_ufcs_same_transport(*session, mock_ufcs_session)) return ECANCELED;
    struct ace6_pmic_sample ignored;
    bool stale = !ace6_ufcs_same_session(*session, mock_ufcs_session);
    int error = ace6_adsp_pmic_result(stale && sample ? &ignored : sample);
    return stale && error != EAGAIN ? ECANCELED : error;
}
int ace6_adsp_pmic_ufcs_auth_send(const struct ace6_ufcs_provider_reply *provider, bool provision,
    const struct ace6_ufcs_session_id *session)
{
    assert(provider->bytes[0] == 0x5a && provider->bytes[15] == 0xa5);
    return ace6_adsp_pmic_send_in_session(ACE6_BATT_QUERY_COUNT + (provision ? 0 : 1), session);
}
int ace6_adsp_pmic_ufcs_auth_result(enum ace6_ufcs_verdict *verdict, const struct ace6_ufcs_session_id *session)
{
    assert(query == ACE6_BATT_QUERY_COUNT + (verdict ? 1u : 0u));
    struct ace6_pmic_sample sample;
    int error = ace6_adsp_pmic_result_in_session(&sample, session);
    if (verdict) *verdict = error ? ACE6_UFCS_NO_VERDICT : sample.value;
    return error;
}
bool ace6_adsp_pmic_ufcs_begin_pdo(struct ace6_ufcs_pdo_transaction *pdo, struct ace6_ufcs_session_id verified,
    const struct ace6_ufcs_caps *caps, struct ace6_ufcs_request request)
{
    assert(!pending && !set_pending);
    assert(request.ma == ACE6_UFCS_START_MA);
    bool refreshing = pdo->phase == UFCS_PDO_WAIT_READY && pdo->refresh_needed;
    if (!ace6_ufcs_same_session(verified, mock_ufcs_session) ||
        (refreshing && now * 1000 >= pdo->send_deadline) ||
        ace6_ufcs_source_ceiling_ma(caps, request.mv, request.ma) != request.ma) return false;
    *pdo = (struct ace6_ufcs_pdo_transaction){
        .session = verified, .request = request, .acknowledged = pdo->acknowledged, .phase = UFCS_PDO_WAIT_READY,
        .send_deadline = refreshing ? pdo->send_deadline : (now + ACE6_UFCS_POWER_READY_MS) * 1000,
    };
    return true;
}
int ace6_adsp_pmic_ufcs_poll_pdo(struct ace6_ufcs_pdo_transaction *pdo, struct ace6_ufcs_session_id verified,
    uint32_t protection_ma, uint64_t valid_through_ms, const struct ace6_ufcs_input_epoch *epoch)
{
    if (!ace6_ufcs_same_transport(verified, mock_ufcs_session)) return ECANCELED;
    if (!protection_ma || !ace6_ufcs_same_session(verified, mock_ufcs_session)) pdo->cancelled = true;
    if (ace6_ufcs_pdo_ack_pending(pdo)) {
        int error = ace6_adsp_pmic_result_in_session(NULL, &pdo->session);
        if (error) return error;
        if (pdo->cancelled) return ECANCELED;
        if (pdo->phase == UFCS_PDO_WAIT_CURRENT_ACK) {
            mock_ufcs_power_ready = false;
            pdo->acknowledged = pdo->request;
            pdo->phase = UFCS_PDO_FINISHED;
            return 0;
        }
        pdo->phase = UFCS_PDO_SEND_CURRENT;
    }
    if (pdo->cancelled) return ECANCELED;
    bool stale = now > valid_through_ms || (epoch && !ace6_ufcs_same_input_epoch(*epoch, mock_ufcs_epoch));
    if (pdo->phase == UFCS_PDO_SEND_CURRENT && (stale || (pdo->voltage_qualified &&
        (ufcs_refresh || !epoch || !ace6_ufcs_same_input_epoch(pdo->voltage_epoch, mock_ufcs_epoch)))))
        return ECANCELED;
    int error = ace6_adsp_pmic_ufcs_input(&verified, true, NULL);
    if (error) return error;
    bool voltage = pdo->phase == UFCS_PDO_WAIT_READY;
    if (voltage) {
        if (now * 1000 >= pdo->send_deadline) return ETIMEDOUT;
        if (pdo->refresh_needed || stale) {
            pdo->refresh_needed = true;
            return ESTALE;
        }
        if (!mock_ufcs_power_ready) return EAGAIN;
    }
    error = ace6_adsp_pmic_set(voltage ? ACE6_PMIC_UFCS_PDO_MV : ACE6_PMIC_UFCS_PDO_MA,
        voltage ? pdo->request.mv : pdo->request.ma);
    if (error) return error;
    if (voltage && epoch) {
        pdo->voltage_epoch = *epoch;
        pdo->voltage_qualified = true;
    }
    pdo->phase = voltage ? UFCS_PDO_WAIT_VOLTAGE_ACK : UFCS_PDO_WAIT_CURRENT_ACK;
    return EAGAIN;
}
'''

test = Path(__file__).with_name('test-battery-pmic-cases.inc').read_text()

def run_cases(cases):
    body = driver.read_text()
    for include in ('ace6_dcp_aicl.inc', 'ace6_qc2.inc', 'ace6_wired_protection.inc', 'ace6_qc2_exit.inc',
                    'ace6_ufcs.inc', 'ace6_ufcs_pump.inc'):
        body = body.replace(f'#include "{include}"', driver.with_name(include).read_text())
    body = "\n".join(line for line in body.splitlines() if not line.startswith("#include"))
    with tempfile.TemporaryDirectory(prefix="ace6-battery-pmic-state-") as workspace:
        source = Path(workspace) / "battery-pmic-state.c"
        binary = source.with_suffix("")
        source.write_text(preamble + body + cases)
        subprocess.run(
            [os.environ.get("CC", "cc"), "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-variable",
             "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-fno-pie", "-no-pie",
             "-I", str(bsd), "-I", str(socinfo), str(source), str(socinfo / "Sm8750SocInfo.c"), "-o", str(binary)],
            check=True,
        )
        subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    run_cases(test)
