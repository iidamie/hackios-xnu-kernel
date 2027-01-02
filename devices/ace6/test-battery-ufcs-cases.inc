/* SPDX-License-Identifier: MIT */
#include "dev/ace6/power/Ace6UfcsMonitor.h"

static void
ufcs_reset(void)
{
    reset_dcp();
    mode = ACE6_BATTERY_SN28_UFCS_PROBE;
    assert(battery_start());
    assert(battery.ufcs_probe && battery.cv_available && battery.dcp_policy && !battery.qc2_policy);
    battery.policy_enabled_once = true;
    ufcs_notices = 0;
    ufcs_refresh = 0;
    mock_ufcs_detached = mock_ufcs_reverse = false;
    mock_ufcs_session = (struct ace6_ufcs_session_id){ 1, 1 };
    mock_pump_active = false;
    mock_pump_error = 0;
    mock_pump_stop_error = 0;
    mock_pump_stop_attempts = 0;
    mock_btb = (struct ace6_ufcs_btb_sample){ 0 };
    wired_round(ACE6_USB_TYPE_BRICK_ID, 0, 1, 500000, 5000000);
    assert(battery.ufcs.phase == BATT_UFCS_CHECK_IDLE && !battery.setting);
}

static void
ufcs_reply(int32_t value)
{
    assert(pending || set_pending);
    reply_value = value;
    reply_error = 0;
    ++now;
    assert(battery_poll());
}

static void
ufcs_auth_prepare_mode(bool armed_watchdog, unsigned battery_mode)
{
    reset_dcp();
    mode = battery_mode;
    assert(battery_start() && battery.ufcs_auth && battery.cv_available);
    mock_ufcs_session = (struct ace6_ufcs_session_id){ 100, 200 };
    ufcs_notices = 0;
    ufcs_refresh = 0;
    mock_ufcs_detached = mock_ufcs_reverse = false;
    mock_pump_start_attempts = mock_pump_stop_attempts = 0;
    mock_pump_stop_error = 0;
    mock_revoke_pump_start = false;
    mock_watchdog_armed = armed_watchdog;
    mock_pump_active = false;
    mock_pump_error = 0;
    battery.policy_enabled_once = true;
    wired_round(ACE6_USB_TYPE_BRICK_ID, 0, 1, 500000, 5000000);
    mock_btb = (struct ace6_ufcs_btb_sample){ .valid = true, .started_ms = now, .sampled_ms = now,
        .battery_mc = 25000, .usb_mc = 25000, .mos_mc = 25000 };
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_reply(0);
    assert(pending && query == ACE6_UFCS_ADSP_MOS);
}

static void
ufcs_auth_prepare(bool armed_watchdog)
{
    ufcs_auth_prepare_mode(armed_watchdog, ACE6_BATTERY_SN28_UFCS_AUTH);
}

static void
ufcs_auth_preflight(bool armed_watchdog)
{
    ufcs_auth_prepare(armed_watchdog);
    ufcs_reply(0);
}

static void
test_ufcs_btb_admission(void)
{
    for (unsigned scenario = 0; scenario < 4; scenario++) {
        ufcs_auth_prepare(false);
        mock_btb = (struct ace6_ufcs_btb_sample){ 0 };
        ufcs_reply(0);
        assert(battery.ufcs.phase == BATT_UFCS_WAIT_BTB && !pending && !set_pending);
        assert(mock_provider.phase == UFCS_PROVIDER_IDLE);
        now += 20;
        assert(battery_poll() && battery.ufcs.phase == BATT_UFCS_WAIT_BTB);
        if (scenario == 1) now = battery.ufcs.deadline_ms;
        if (scenario != 1) mock_btb = (struct ace6_ufcs_btb_sample){
            .valid = true, .started_ms = now - 1, .sampled_ms = now,
            .battery_mc = 26000, .usb_mc = 26000,
            .mos_mc = scenario == 2 ? ACE6_UFCS_BTB_LIMIT_MC : 26000,
        };
        if (scenario == 3) ufcs_notices = ACE6_UFCS_ATTACHMENT_CHANGED;
        assert(battery_poll() && !pending && !set_pending && !battery.ufcs.owns_session);
        assert(battery.ufcs.phase == (scenario == 0 ? BATT_UFCS_PROVIDER : BATT_UFCS_IDLE));
        assert((mock_provider.phase != UFCS_PROVIDER_IDLE) == (scenario == 0));
    }
    puts("UFCS admission: wait for the post-attach BTB group, reject timeout, overheat and attachment replacement");
}

static void
ufcs_auth_start_mode(unsigned ready, uint32_t vendor, unsigned battery_mode)
{
    const struct ace6_ufcs_provider_reply provider = { .bytes = { [0] = 0x5a, [15] = 0xa5 } };
    struct ace6_ufcs_provider_command command;
    ufcs_auth_prepare_mode(false, battery_mode);
    ufcs_reply(0);
    assert(ace6_ufcs_provider_issue(&mock_provider, &command));
    ufcs_notices = ACE6_UFCS_STOP_PUMP;
    assert(battery_poll() && !pending && !set_pending && battery.ufcs.phase == BATT_UFCS_PROVIDER);
    assert(ace6_ufcs_same_session(battery.ufcs.session, mock_ufcs_session));
    assert(ace6_ufcs_provider_submit(&mock_provider, &provider));
    assert(!ace6_ufcs_provider_submit(&mock_provider, &provider));
    ace6_ufcs_provider_close(&mock_provider);
    assert(battery_poll() && pending && battery.ufcs.phase == BATT_UFCS_PROVISION);
    ufcs_reply(0);
    assert(set_pending && set_control == ACE6_PMIC_UFCS_START);
    ufcs_notices = ACE6_UFCS_HANDSHAKE | ready;
    ufcs_reply(0);
    assert(pending && query == ACE6_UFCS_DEVICE_LOW);
    ufcs_reply(0x47822206);
    ufcs_reply(vendor);
}

static void
ufcs_auth_start(unsigned ready, uint32_t vendor)
{
    ufcs_auth_start_mode(ready, vendor, ACE6_BATTERY_SN28_UFCS_AUTH);
}

static void
ufcs_auth_verify(void)
{
    const struct ace6_ufcs_provider_reply zero = { 0 };
    assert(!pending && battery.ufcs.phase == BATT_UFCS_WAIT_VERIFY);
    assert(battery_poll() && !pending && battery.ufcs.phase == BATT_UFCS_WAIT_VERIFY);
    ufcs_notices = ACE6_UFCS_VERIFY_READY;
    assert(battery_poll() && pending && battery.ufcs.phase == BATT_UFCS_VERIFY);
    assert(!memcmp(&battery.ufcs.provider, &zero, sizeof(zero)));
}

static void
test_ufcs_auth_bridge(void)
{
    const struct ace6_ufcs_provider_reply provider = { .bytes = { [0] = 0x5a, [15] = 0xa5 } };
    const struct ace6_ufcs_provider_reply zero = { 0 };
    struct ace6_ufcs_provider_command command;
    uint8_t wire[ACE6_UFCS_VERIFY_REQ_BYTES];
    ace6_ufcs_encode_verify(&provider, wire);
    assert(sizeof(wire) == 44 && ace6_battery_word(wire + 8) == ACE6_UFCS_BUFFER &&
        ace6_battery_word(wire + 12) == 0 && ace6_battery_word(wire + 16) == 3 &&
        ace6_battery_word(wire + 20) == 1 && ace6_battery_word(wire + 24) == 16 &&
        !memcmp(wire + 28, &provider, sizeof(provider)));

    ufcs_auth_preflight(true);
    assert(battery.ufcs.foreign_session && mock_provider.phase == UFCS_PROVIDER_IDLE && !set_pending);
    ufcs_auth_preflight(false);
    assert(!pending && !set_pending && battery.ufcs.phase == BATT_UFCS_PROVIDER);
    assert(!ace6_ufcs_provider_submit(&mock_provider, &provider));
    assert(ace6_ufcs_provider_issue(&mock_provider, &command));
    assert(command.bytes[0] == 1 && command.bytes[4] == 4 && command.bytes[8] == 0);
    ace6_ufcs_provider_close(&mock_provider);
    assert(!ace6_ufcs_provider_submit(&mock_provider, &provider));
    assert(battery_poll() && !set_pending && battery.ufcs.phase == BATT_UFCS_IDLE);

    ufcs_auth_preflight(false);
    assert(ace6_ufcs_provider_issue(&mock_provider, &command));
    assert(ace6_ufcs_provider_submit(&mock_provider, &provider));
    ufcs_notices = ACE6_UFCS_ATTACHMENT_CHANGED;
    assert(battery_poll() && !pending && !set_pending && battery.ufcs.phase == BATT_UFCS_IDLE);
    assert(!memcmp(&mock_provider.reply, &zero, sizeof(zero)));

    ufcs_auth_preflight(false);
    assert(ace6_ufcs_provider_issue(&mock_provider, &command));
    ufcs_notices = ACE6_UFCS_STOP_PUMP | ACE6_UFCS_FIRMWARE_RESET;
    assert(battery_poll() && !pending && !set_pending && battery.ufcs.phase == BATT_UFCS_IDLE);
    assert(!ace6_ufcs_provider_submit(&mock_provider, &provider));

    ufcs_auth_preflight(false);
    assert(ace6_ufcs_provider_issue(&mock_provider, &command));
    now = battery.ufcs.deadline_ms;
    assert(battery_poll() && !pending && !set_pending && battery.ufcs.phase == BATT_UFCS_IDLE);
    assert(!ace6_ufcs_provider_submit(&mock_provider, &provider));

    ufcs_auth_preflight(false);
    assert(ace6_ufcs_provider_issue(&mock_provider, &command));
    assert(ace6_ufcs_provider_submit(&mock_provider, &provider));
    ace6_ufcs_provider_close(&mock_provider);
    assert(battery_poll() && pending && battery.ufcs.phase == BATT_UFCS_PROVISION);
    reply_error = EPROTO;
    assert(battery_poll() && !pending && !set_pending && battery.ufcs.phase == BATT_UFCS_IDLE);

    ufcs_auth_start(ACE6_UFCS_PDO_READY | ACE6_UFCS_EMARK_READY | ACE6_UFCS_VENDOR_POWER_READY, 0x22d90000);
    ufcs_auth_verify();
    ufcs_reply(ACE6_UFCS_DENIED);
    assert(!pending && !set_pending && !battery.ufcs.verified_adapter && !battery.ufcs.owns_pump);
    assert(battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);

    ufcs_auth_start(ACE6_UFCS_PDO_READY, 0x12340000);
    assert(pending && query == ACE6_UFCS_PDOS && !battery.ufcs.verified_adapter);
    puts("UFCS provider: pump stop while idle, reset, unplug, timeout, separate ADSP verdict and watchdog interlock passed");
}

static void
ufcs_reply_preflight(int32_t mos)
{
    assert(pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_reply(0);
    assert(pending && query == ACE6_UFCS_ADSP_MOS && !set_pending);
    ufcs_reply(mos);
}

static void
ufcs_start_request(void)
{
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_notices = ACE6_UFCS_SESSION_READY; /* Before START. */
    ufcs_reply_preflight(0);
    assert(set_pending && set_control == ACE6_PMIC_UFCS_START && set_value == 1);
    assert(battery.ufcs.owns_session && battery.ufcs.notices == 0);
}

static void
test_ufcs_usb_handoff(void)
{
    for (unsigned released = 0; released < 2; ++released) {
        ufcs_reset();
        mock_usb_dpdm_busy = true;
        assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
        ufcs_reply_preflight(0);
        assert(battery.ufcs.phase == BATT_UFCS_START && !pending && !set_pending);
        assert(!battery.ufcs.owns_session);
        if (released) {
            mock_usb_dpdm_busy = false;
            assert(battery_poll() && set_pending && set_control == ACE6_PMIC_UFCS_START);
            assert(battery.ufcs.owns_session);
        } else {
            now = battery.ufcs.deadline_ms;
            battery_poll();
            assert(!set_pending && !battery.ufcs.owns_session && battery.ufcs.phase == BATT_UFCS_IDLE);
            assert(battery.ufcs.attempted);
        }
        mock_usb_dpdm_busy = false;
    }
    puts("UFCS START waits for the USB gadget to release DP/DM and aborts safely on timeout");
}

static void
test_ufcs_attachment_refresh(void)
{
    ufcs_reset();
    ufcs_start_request();
    ufcs_refresh = ACE6_UFCS_REFRESH_INPUT | ACE6_UFCS_REFRESH_ROLE;
    ufcs_notices = ACE6_UFCS_HANDSHAKE;
    assert(battery_poll() && set_pending && !pending);
    ufcs_reply(0); /* Drain START and hold the phase until input/role are known. */
    assert(pending && query == ACE6_USB_IN_STATUS && battery.ufcs.response_ready);
    ufcs_notices = ACE6_UFCS_PDO_READY;
    ufcs_reply(1);
    assert(pending && query == ACE6_USB_POWER_ROLE && battery.ufcs.response_ready);
    ufcs_reply(ACE6_USB_NOT_REVERSE);
    assert(pending && query == ACE6_UFCS_DEVICE_LOW && !battery.ufcs.response_ready);
    assert(battery.ufcs.notices & ACE6_UFCS_PDO_READY);

    ufcs_reset();
    ufcs_start_request();
    ufcs_refresh = ACE6_UFCS_REFRESH_INPUT;
    ufcs_notices = ACE6_UFCS_HANDSHAKE;
    ufcs_reply(0);
    assert(pending && query == ACE6_USB_IN_STATUS);
    ufcs_reply(0);
    assert(!pending && !set_pending && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
    assert(!battery.ufcs.response_ready && !battery.ufcs.attempted);

    ufcs_reset();
    ufcs_start_request();
    ufcs_refresh = ACE6_UFCS_REFRESH_INPUT;
    ufcs_reply(0);
    now = battery.ufcs.input_deadline_ms;
    assert(battery_poll() && !pending && !battery.ufcs.response_ready);
    assert(battery.ufcs.phase == BATT_UFCS_EXIT_CHECK && battery.ufcs.attempted);
    puts("UFCS worker: START reply drains first, handshake survives same input, detach and unknown input exit safely");
}

static void
ufcs_reply_exit_input(int32_t present, int32_t uv)
{
    assert(pending && query == ACE6_USB_IN_STATUS && !set_pending);
    ufcs_reply(present);
    assert(pending && query == ACE6_USB_VOLTAGE && !set_pending);
    ufcs_reply(uv);
}

static void
ufcs_complete_exit(bool owns_attachment)
{
    bool attempted = battery.ufcs.attempted;
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_reply(1);
    if (owns_attachment) {
        assert(set_pending && set_control == ACE6_PMIC_UFCS_EXIT && set_value == 1);
        ufcs_reply(0);
        assert(pending && query == ACE6_BATT_UFCS_RUNNING);
        ufcs_reply(1);
    }
    assert(!pending && !set_pending && battery.ufcs.owns_session);
    now = battery.ufcs.due_ms;
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_reply(0);
    assert(!pending && !set_pending && battery.ufcs.owns_session);
    now = battery.ufcs.due_ms - 1;
    assert(battery_poll() && !set_pending);
    now++;
    assert(battery_poll() && pending && query == ACE6_UFCS_ADSP_MOS);
    ufcs_reply(0);
    ufcs_reply_exit_input(1, 5000000);
    if (battery.ufcs.sm_period_owned) {
        assert(set_pending && set_control == ACE6_PMIC_UFCS_SM_PERIOD && set_value == ACE6_UFCS_SM_DEFAULT_MS);
        ufcs_reply(0);
        ufcs_reply_exit_input(1, 5000000);
    }
    assert(!set_pending);
    assert(!battery.ufcs.owns_session && battery.ufcs.phase == BATT_UFCS_IDLE && battery.ufcs.attempted == attempted);
}

static void
ufcs_read_pdo(unsigned extra_notices)
{
    ufcs_reset();
    ufcs_start_request();
    ufcs_notices = ACE6_UFCS_HANDSHAKE | ACE6_UFCS_PDO_READY | extra_notices;
    ufcs_reply(0);
    assert(pending && query == ACE6_UFCS_DEVICE_LOW);
    ufcs_reply(0x47822206);
    assert(pending && query == ACE6_UFCS_DEVICE_HIGH);
    ufcs_reply(0x22d90000);
    assert(pending && query == ACE6_UFCS_PDOS);
    mock_pdo = (struct ace6_ufcs_pdo){ 5000, 11000, 500, 10950, 20, 50, 2 };
    ufcs_reply(1);
}

static void
ufcs_read_probe_vbus(void)
{
    assert(pending && query == ACE6_USB_VOLTAGE && battery.ufcs.phase == BATT_UFCS_PROBE_VBUS);
    ufcs_reply(5000000);
    assert(pending && query == ACE6_UFCS_ADSP_MOS);
}

static void
ufcs_replace_channel(void)
{
    ++mock_ufcs_session.transport;
    ace6_adsp_pmic_reconnect(); /* Closing clears the old channel's slot. */
    reply_error = EAGAIN;
    ++now;
    assert(battery_poll());
}

static void
test_ufcs_verified_capabilities(void)
{
    const unsigned all_ready = ACE6_UFCS_EMARK_READY | ACE6_UFCS_VENDOR_POWER_READY | ACE6_UFCS_PDO_READY;
    for (unsigned scenario = 0; scenario < 5; scenario++) {
        bool early = scenario == 0;
        ufcs_auth_start(early ? all_ready | ACE6_UFCS_POWER_READY : 0, 0x22d90000);
        ufcs_auth_verify();
        uint64_t verify_ready_at = now;
        ufcs_reply(ACE6_UFCS_VERIFIED);
        assert(battery.ufcs.verified_adapter && !battery.ufcs.owns_pump && !set_pending);
        if (!early) {
            assert(!pending && battery.ufcs.phase == BATT_UFCS_WAIT_EMARK);
            now = verify_ready_at + 54;
            ufcs_notices = ACE6_UFCS_EMARK_READY;
            assert(battery_poll());
        }
        assert(pending && query == ACE6_UFCS_EMARK);
        mock_ufcs_word = (UINT64_C(2) << 40) | (UINT64_C(7) << 32) | (UINT64_C(1100) << 16) | 1200;
        ufcs_reply(1);
        if (!early) {
            assert(!pending && battery.ufcs.phase == BATT_UFCS_WAIT_POWER);
            now = verify_ready_at + 95;
            ufcs_notices = ACE6_UFCS_VENDOR_POWER_READY;
            assert(battery_poll());
        }
        assert(pending && query == ACE6_UFCS_POWER_INFO);
        mock_ufcs_word = (UINT64_C(1) << 35) | (UINT64_C(1100) << 16) | 1095;
        ufcs_reply(1);
        if (!early) {
            assert(!pending && battery.ufcs.phase == BATT_UFCS_WAIT_PDO);
            /* Same-device stock trace: 0x74 follows 0x75 by 138 ms. */
            now = verify_ready_at + 138;
            assert(battery_poll() && !pending);
            ufcs_notices = ACE6_UFCS_PDO_READY;
            assert(battery_poll());
        }
        assert(pending && query == ACE6_UFCS_PDOS);
        mock_pdo = (struct ace6_ufcs_pdo){ 5000, 11000, 500, 10950, 20, 50, 2 };
        ufcs_reply(1);
        assert(pending && query == ACE6_USB_VOLTAGE);
        if (!early) {
            ufcs_refresh = ACE6_UFCS_REFRESH_INPUT;
            ufcs_reply(0);
            assert(pending && query == ACE6_USB_IN_STATUS && !battery.ufcs.response_ready);
            ufcs_reply(1);
        }
        ufcs_read_probe_vbus();
        unsigned power_reports = mock_ufcs_power_reports;
        ufcs_reply(0);
        if (!early) {
            assert(battery.ufcs.phase == BATT_UFCS_WAIT_PDO_POWER && !pending && !set_pending);
            switch (scenario) {
            case 1: /* Stock trace: 0x70 follows 0x74 by about 193 ms. */
                now = verify_ready_at + 331;
                ufcs_refresh = ACE6_UFCS_REFRESH_ROLE;
                ufcs_notices = ACE6_UFCS_POWER_READY;
                assert(battery_poll() && pending && query == ACE6_USB_POWER_ROLE);
                assert(mock_ufcs_power_reports == power_reports);
                ufcs_reply(ACE6_USB_NOT_REVERSE);
                break;
            case 2:
                now = battery.ufcs.deadline_ms - 1;
                assert(battery_poll() == 1 && mock_ufcs_power_reports == power_reports);
                now++;
                assert(battery_poll());
                break;
            case 3:
                ufcs_notices = ACE6_UFCS_ATTACHMENT_CHANGED | ACE6_UFCS_POWER_READY;
                assert(battery_poll());
                break;
            case 4:
                ufcs_replace_channel();
                break;
            }
        }
        assert(mock_ufcs_power_reports == power_reports + (scenario < 3));
        if (scenario < 3) assert(mock_ufcs_power_report_ready == (scenario < 2));
        assert(battery.ufcs.phase == BATT_UFCS_EXIT_CHECK && !battery.ufcs.owns_pump);
        ufcs_complete_exit(scenario < 3);
    }

    for (unsigned step = 0; step < 3; step++) {
        unsigned ready = step > 0 ? ACE6_UFCS_EMARK_READY : 0;
        if (step > 1) ready |= ACE6_UFCS_VENDOR_POWER_READY;
        ufcs_auth_start(ready, 0x22d90000);
        ufcs_auth_verify();
        ufcs_reply(ACE6_UFCS_VERIFIED);
        for (unsigned i = 0; i < step; i++) ufcs_reply(1);
        now = battery.ufcs.deadline_ms;
        assert(battery_poll() && !pending && !set_pending && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
        ufcs_complete_exit(true);
    }

    for (unsigned failure = 0; failure < 4; failure++) {
        ufcs_auth_start(all_ready, 0x22d90000);
        ufcs_auth_verify();
        ufcs_reply(ACE6_UFCS_VERIFIED);
        assert(pending && query == ACE6_UFCS_EMARK);
        if (failure == 0) now = battery.ufcs.deadline_ms;
        if (failure == 1) reply_error = EPROTO;
        if (failure == 2) {
            ufcs_notices = ACE6_UFCS_ATTACHMENT_CHANGED;
            reply_error = 0;
        }
        if (failure == 3) ufcs_replace_channel();
        else assert(battery_poll());
        assert(!pending && !set_pending && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
    }
    puts("Verified UFCS order: early and late PDO power readiness, bounded timeout, role refresh and session replacement passed");
}

static void
test_ufcs_capabilities(void)
{
    ufcs_read_pdo(ACE6_UFCS_VERIFY_READY | ACE6_UFCS_EMARK_READY | ACE6_UFCS_VENDOR_POWER_READY);
    assert(pending && query == ACE6_UFCS_EMARK);
    mock_ufcs_word = (UINT64_C(2) << 40) | (UINT64_C(7) << 32) | (UINT64_C(1100) << 16) | 1200;
    ufcs_reply(1);
    assert(pending && query == ACE6_UFCS_POWER_INFO);
    mock_ufcs_word = (UINT64_C(1) << 35) | (UINT64_C(1100) << 16) | 1095;
    ufcs_reply(1);
    ufcs_read_probe_vbus();
    ufcs_reply(0);
    assert(battery.ufcs.phase == BATT_UFCS_EXIT_CHECK && battery.ufcs.owns_session);
    ufcs_complete_exit(true);

    ufcs_read_pdo(0);
    assert(!pending && battery.ufcs.phase == BATT_UFCS_WAIT_EMARK);
    now = battery.ufcs.deadline_ms;
    assert(battery_poll() && !pending && battery.ufcs.phase == BATT_UFCS_WAIT_POWER);
    now = battery.ufcs.deadline_ms;
    assert(battery_poll());
    ufcs_read_probe_vbus();
    ufcs_reply(1);
    assert(battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_reply(0);
    assert(!pending && battery.ufcs.phase == BATT_UFCS_EXIT_MOS);
    now = battery.ufcs.due_ms;
    assert(battery_poll() && pending && query == ACE6_UFCS_ADSP_MOS);
    ufcs_reply(1);
    assert(!pending && !set_pending && battery.ufcs.owns_session);
    now = battery.ufcs.due_ms;
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_reply(0);
    now = battery.ufcs.due_ms;
    assert(battery_poll() && pending && query == ACE6_UFCS_ADSP_MOS);
    ufcs_reply(0);
    ufcs_reply_exit_input(1, 5000000);
    assert(!set_pending && battery.ufcs.phase == BATT_UFCS_IDLE);

    ufcs_read_pdo(ACE6_UFCS_EMARK_READY);
    assert(pending && query == ACE6_UFCS_EMARK);
    ufcs_notices = ACE6_UFCS_ATTACHMENT_CHANGED | ACE6_UFCS_VENDOR_POWER_READY;
    ufcs_reply(1);
    assert(!pending && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
    ufcs_complete_exit(false);
    const int32_t invalid_probe_uv[] = { 0, 4299999, 5500001 };
    for (unsigned i = 0; i < sizeof(invalid_probe_uv) / sizeof(invalid_probe_uv[0]); i++) {
        ufcs_read_pdo(ACE6_UFCS_VENDOR_POWER_READY);
        now = battery.ufcs.deadline_ms;
        assert(battery_poll() && query == ACE6_UFCS_POWER_INFO);
        ufcs_reply(1);
        ufcs_reply(invalid_probe_uv[i]);
        assert(!pending && !set_pending && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
    }
}

static void
test_ufcs_probe(void)
{
    ufcs_reset();
    ufcs_start_request();
    ufcs_reply(0);
    assert(!pending && !set_pending && battery.ufcs.phase == BATT_UFCS_WAIT_HANDSHAKE);
    now = battery.ufcs.deadline_ms;
    assert(battery_poll() && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
    ufcs_complete_exit(true);

    ufcs_reset();
    ufcs_start_request();
    ufcs_notices = ACE6_UFCS_ATTACHMENT_CHANGED | ACE6_UFCS_HANDSHAKE | ACE6_UFCS_PDO_READY;
    notice = true;
    ufcs_reply(0);
    assert(!pending && !set_pending && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
    now = battery.ufcs.due_ms;
    ufcs_complete_exit(false);

    ufcs_reset();
    ufcs_start_request();
    assert(battery_quiesce() && set_pending);
    reply_error = 0;
    assert(battery_quiesce() && battery.ufcs.owns_session && !pending && !set_pending);
    now = battery.ufcs.due_ms;
    ufcs_complete_exit(true);

    ufcs_reset();
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_reply(1);
    assert(battery.ufcs.foreign_session && !battery.ufcs.owns_session && !set_pending);
    assert(!ace6_adsp_battery_client.release());
    assert(battery.ufcs.phase == BATT_UFCS_CHECK_IDLE);
    now = battery.ufcs.due_ms;
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_reply_preflight(0);
    ufcs_reply_exit_input(0, 0);
    assert(!battery.ufcs.owns_session && battery.ufcs.phase == BATT_UFCS_IDLE && !set_pending);
    assert(ace6_adsp_battery_client.release());
    puts("UFCS worker: asynchronous handshake, PDO read, verified release, stale events and interruption passed");
}

static void
test_ufcs_pump_interlocks(void)
{
    ufcs_reset();
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_reply_preflight(1);
    assert(battery.ufcs.foreign_session && !set_pending);
    now = battery.ufcs.due_ms;
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    mock_pump_error = EIO;
    ufcs_reply_preflight(0);
    assert(battery.ufcs.foreign_session && !set_pending);
    now = battery.ufcs.due_ms;
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    mock_pump_error = 0;
    mock_pump_active = true;
    ufcs_reply_preflight(0);
    assert(battery.ufcs.foreign_session && !set_pending && !mock_pump_stop_attempts);
    now = battery.ufcs.due_ms;
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    mock_pump_active = false;
    ufcs_reply_preflight(0);
    ufcs_reply_exit_input(0, 0);
    assert(battery.ufcs.phase == BATT_UFCS_IDLE && !set_pending);

    ufcs_reset();
    ufcs_start_request();
    ufcs_reply(0);
    now = battery.ufcs.deadline_ms;
    assert(battery_poll() && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
    const int failures[] = { EIO, 0, 0 };
    for (unsigned i = 0; i < sizeof(failures) / sizeof(failures[0]); ++i) {
        now = battery.ufcs.due_ms;
        assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
        ufcs_reply(0);
        now = battery.ufcs.due_ms;
        assert(battery_poll() && pending && query == ACE6_UFCS_ADSP_MOS);
        mock_pump_error = failures[i];
        mock_pump_active = i == 1;
        ufcs_reply(0);
        assert(battery.ufcs.owns_session);
        assert(!set_pending);
        assert(pending == (i == 2));
    }
    ufcs_reply_exit_input(0, 0);
    assert(!set_pending && battery.ufcs.phase == BATT_UFCS_IDLE && !battery.ufcs.owns_session);
    puts("UFCS pump: unknown/active preflight and independent ADSP and SC8517 shutdown checks passed");
}

static void
test_ufcs_exit_interlocks(void)
{
    ufcs_reset();
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    reply_error = EPROTO;
    assert(battery_poll() && !pending && !set_pending && battery.ufcs.foreign_session);
    assert(!ace6_adsp_battery_client.release());

    ufcs_reset();
    ufcs_start_request();
    ufcs_reply(0);
    now = battery.ufcs.deadline_ms;
    assert(battery_poll() && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
    const int invalid[] = { -1, 0, 5500001 };
    for (unsigned i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        now = battery.ufcs.due_ms;
        assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
        ufcs_reply(0);
        now = battery.ufcs.due_ms;
        assert(battery_poll() && pending && query == ACE6_UFCS_ADSP_MOS);
        ufcs_reply(0);
        ufcs_reply_exit_input(1, invalid[i]);
        assert(battery.ufcs.phase == BATT_UFCS_EXIT_CHECK && !set_pending);
        assert(!ace6_adsp_battery_client.release());
    }
    for (unsigned i = 0; i < 2; ++i) {
        now = battery.ufcs.due_ms;
        assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
        ufcs_reply(0);
        now = battery.ufcs.due_ms;
        assert(battery_poll() && pending && query == ACE6_UFCS_ADSP_MOS);
        ufcs_reply(0);
        assert(pending && query == ACE6_USB_IN_STATUS);
        ufcs_reply(1);
        assert(pending && query == ACE6_USB_VOLTAGE);
        if (i == 0) {
            ufcs_notices = ACE6_UFCS_ATTACHMENT_CHANGED;
            assert(battery_poll() && pending); /* Notice before GET reply. */
        }
        ufcs_reply(5000000);
        assert(!set_pending && ace6_adsp_battery_client.release() == (i == 1));
    }
    puts("UFCS exit: unknown preflight, invalid VBUS, attachment races and safe handoff passed");
}

static void
test_ufcs_owned_shutdown(void)
{
    ufcs_reset();
    ufcs_start_request();
    /* Stand in for ownership acquired by the future authenticated BYPASS entry. */
    battery.ufcs.owns_pump = mock_pump_active = true;
    mock_btb = (struct ace6_ufcs_btb_sample){ .started_ms = now, .sampled_ms = now, .valid = true };
    assert(battery_poll() && set_pending && !mock_pump_stop_attempts);

    mock_btb.valid = false;
    mock_pump_stop_error = EIO;
    assert(battery_poll() && set_pending && mock_pump_stop_attempts == 1);
    assert(battery.ufcs.owns_pump && !ace6_adsp_battery_client.release());

    mock_btb.valid = true;
    ufcs_reply(0); /* A recovered sample cannot undo the latched shutdown. */
    assert(battery.ufcs.phase == BATT_UFCS_EXIT_STOP_PUMP && !pending && !set_pending);
    now = battery.ufcs.pump_retry_ms - 1;
    assert(battery_poll() && mock_pump_stop_attempts == 1 && !pending);
    mock_pump_stop_error = 0;
    ++now;
    assert(battery_poll() && mock_pump_stop_attempts == 2 && !battery.ufcs.owns_pump);
    assert(!mock_pump_active && !ace6_adsp_battery_client.release());
    ufcs_complete_exit(true);
    assert(ace6_adsp_battery_client.release());

    ufcs_reset();
    ufcs_start_request();
    battery.ufcs.owns_pump = mock_pump_active = true;
    mock_btb = (struct ace6_ufcs_btb_sample){ .started_ms = now, .sampled_ms = now, .valid = true };
    ufcs_notices = ACE6_UFCS_STOP_PUMP;
    assert(battery_poll() && set_pending && mock_pump_stop_attempts == 1);
    assert(!battery.ufcs.owns_pump && !mock_pump_active);
    ufcs_reply(0);
    assert(battery.ufcs.phase == BATT_UFCS_EXIT_CHECK && !ace6_adsp_battery_client.release());
    now = battery.ufcs.due_ms;
    ufcs_complete_exit(true);
    assert(ace6_adsp_battery_client.release());

    ufcs_reset();
    battery.ufcs.owns_pump = mock_pump_active = true;
    mock_pump_stop_error = EIO;
    battery.ufcs.pump_retry_ms = now + ACE6_UFCS_MONITOR_MS;
    ace6_adsp_battery_client.stop();
    assert(mock_pump_stop_attempts == 1 && battery.ufcs.owns_pump);
    assert(!ace6_adsp_battery_client.release());
    mock_pump_stop_error = 0;
    ace6_adsp_battery_client.stop();
    assert(mock_pump_stop_attempts == 2 && !mock_pump_active);
    assert(ace6_adsp_battery_client.release());
    puts("UFCS owned pump: firmware stop, stop before draining PMIC, retry verification and retain handoff interlocks passed");
}

static void
test_ufcs_runtime_btb(void)
{
    now += ACE6_UFCS_BTB_STOP_SAMPLES * ACE6_UFCS_BTB_CHECK_MS;
    ufcs_reset();
    ufcs_start_request();
    battery.ufcs.owns_pump = mock_pump_active = true;
    for (unsigned remaining = ACE6_UFCS_BTB_STOP_SAMPLES - 1; remaining; --remaining) {
        uint64_t sampled = now - remaining * ACE6_UFCS_BTB_CHECK_MS;
        struct ace6_ufcs_btb_sample btb = {
            .started_ms = sampled, .sampled_ms = sampled, .usb_mc = ACE6_UFCS_BTB_LIMIT_MC, .valid = true,
        };
        assert(ace6_ufcs_btb_observe(&battery.ufcs.btb, &btb, sampled));
        mock_btb = btb;
    }
    now = mock_btb.sampled_ms;
    assert(battery_poll() && set_pending && !mock_pump_stop_attempts);
    now += ACE6_UFCS_BTB_CHECK_MS;
    mock_btb.started_ms = mock_btb.sampled_ms = now;
    assert(battery_poll() && set_pending && mock_pump_stop_attempts == 1);
    assert(!battery.ufcs.owns_pump && battery.ufcs.btb.tripped);
    ufcs_reply(0);
    now = battery.ufcs.due_ms;
    ufcs_complete_exit(true);
    wired_round(ACE6_USB_TYPE_BRICK_ID, 0, 1, 500000, 5000000);
    assert(battery.last_sdp.icl_ua == ACE6_UFCS_BTB_FALLBACK_ICL_UA && battery.ufcs.btb.tripped);
    assert(battery.setting && battery.set_limits.icl_ua == 500000);
    complete_sdp_sets();
    wired_round(ACE6_USB_TYPE_BRICK_ID, 0, 1, 500000, 5000000);
    assert(battery.aicl.target_ua == ACE6_UFCS_BTB_FALLBACK_ICL_UA);
    complete_aicl(0, false);
    assert(battery.aicl_result_ua == 900000);
    battery_qualify_sdp(now, 0);
    assert(!battery.ufcs.btb.tripped && !battery.ufcs.attempted);
    puts("UFCS worker BTB: stock disable threshold, 1 A buck vote and unplug clear passed");
}

static void
test_ufcs_start_cleanup(void)
{
    for (unsigned i = 0; i < 3; i++) {
        ufcs_reset();
        ufcs_start_request();
        assert(!ace6_adsp_battery_client.release());
        if (i == 0) {
            ufcs_notices = ACE6_UFCS_ATTACHMENT_CHANGED;
            ufcs_reply(0);
        } else if (i == 1) {
            now = battery.ufcs.deadline_ms;
            assert(battery_poll());
        } else {
            reply_error = EPROTO;
            assert(battery_poll());
        }
        assert(battery.ufcs.phase == BATT_UFCS_EXIT_CHECK && !set_pending);
        assert(!ace6_adsp_battery_client.release());
        if (now < battery.ufcs.due_ms) now = battery.ufcs.due_ms;
        ufcs_complete_exit(i != 0);
        assert(ace6_adsp_battery_client.release());
    }
    puts("PLQ110 UFCS: direct START, cleanup after cancellation, timeout and rejection passed");
}

static void
test_ufcs_channel_replacement(void)
{
    ufcs_read_pdo(ACE6_UFCS_EMARK_READY);
    assert(pending && query == ACE6_UFCS_EMARK);
    ufcs_replace_channel();
    assert(battery.ufcs.phase == BATT_UFCS_EXIT_CHECK && battery.ufcs.owns_session);
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_reply(1);
    assert(!set_pending && !ace6_adsp_battery_client.release());
    now = battery.ufcs.due_ms;
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_reply(0);
    now = battery.ufcs.due_ms;
    assert(battery_poll() && pending && query == ACE6_UFCS_ADSP_MOS);
    ufcs_reply(0);
    ufcs_reply_exit_input(1, 5000000);
    assert(!set_pending && ace6_adsp_battery_client.release());

    ufcs_reset();
    ufcs_start_request();
    battery.ufcs.owns_pump = mock_pump_active = true;
    mock_btb = (struct ace6_ufcs_btb_sample){ .started_ms = now, .sampled_ms = now, .valid = true };
    ufcs_replace_channel();
    assert(mock_pump_stop_attempts == 1 && !battery.ufcs.owns_pump);
    assert(battery.ufcs.phase == BATT_UFCS_EXIT_CHECK && !ace6_adsp_battery_client.release());
    now = battery.ufcs.due_ms;
    ufcs_complete_exit(false);
    assert(ace6_adsp_battery_client.release());
    puts("UFCS channel replacement: stale capability and foreign stop rejected, verified handoff passed");
}

static void
test_ufcs_attachment_replacement(void)
{
    ufcs_reset();
    ufcs_start_request();
    ufcs_reply(0);
    now = battery.ufcs.deadline_ms;
    assert(battery_poll() && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_notices = ACE6_UFCS_ATTACHMENT_CHANGED;
    ufcs_reply(1);
    assert(!pending && !set_pending && battery.ufcs.owns_session);
    now = battery.ufcs.due_ms;
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_reply(1); /* Same transport, new attachment. */
    assert(!pending && !set_pending && !ace6_adsp_battery_client.release());
    now = battery.ufcs.due_ms;
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_reply(0);

    /* A replacement between idle and MOS readback invalidates the entire
     * chain, even if none of its USB event bits survives the channel close. */
    mock_ufcs_session.transport++;
    now = battery.ufcs.due_ms;
    assert(battery_poll() && !pending && !set_pending);
    now = battery.ufcs.due_ms;
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_reply(0);
    now = battery.ufcs.due_ms;
    assert(battery_poll() && pending && query == ACE6_UFCS_ADSP_MOS);
    ufcs_reply(0);
    assert(pending && query == ACE6_USB_IN_STATUS);
    ufcs_reply(1);
    ufcs_replace_channel();
    assert(!pending && !set_pending && !ace6_adsp_battery_client.release());

    /* A complete idle, MOS and VBUS chain in the new generation can
     * hand back the buck path without sending EXIT to a foreign session. */
    now = battery.ufcs.due_ms;
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_reply(0);
    now = battery.ufcs.due_ms;
    assert(battery_poll() && pending && query == ACE6_UFCS_ADSP_MOS);
    ufcs_reply(0);
    ufcs_reply_exit_input(1, 5000000);
    assert(!set_pending && ace6_adsp_battery_client.release());
    puts("UFCS handoff: old replies and foreign EXIT rejected across attachment and transport replacement");
}

static void
test_ufcs_source_ceiling(void)
{
    const uint64_t mark = (UINT64_C(2) << 40) | (UINT64_C(7) << 32) | (UINT64_C(1100) << 16) | 1200;
    const uint64_t vendor = (UINT64_C(1100) << 16) | 1095;
    const uint64_t short_voltage = (UINT64_C(1099) << 16) | 1200;
    const uint64_t words[] = { vendor, short_voltage, vendor | (UINT64_C(1) << 32) };
    assert(ace6_ufcs_vendor_limit(words + 1, 2) == 0);
    assert(ace6_ufcs_vendor_limit(words, 3) == 10950);
    assert(ace6_ufcs_vendor_limit(words, ACE6_UFCS_PDO_MAX + 1) == 0);

    struct ace6_ufcs_caps caps = {
        .pdo = { { 5000, 11000, 500, 10950, 20, 50, 2 } }, .pdo_count = 1,
        .vendor_limit_ma = ace6_ufcs_vendor_limit(words, 3),
    };
    assert(!ace6_ufcs_source_ceiling_ma(&caps, 11000, 10950));
    caps.emark = mark ^ (UINT64_C(3) << 40);
    assert(!ace6_ufcs_source_ceiling_ma(&caps, 11000, 10950));
    caps.emark = (mark & ~UINT64_C(0xffff0000)) | (UINT64_C(1099) << 16);
    assert(!ace6_ufcs_source_ceiling_ma(&caps, 11000, 10950));
    caps.emark = mark;
    assert(ace6_ufcs_source_ceiling_ma(&caps, 11000, 10950) == 10950);
    assert(ace6_ufcs_source_ceiling_ma(&caps, 11000, 10019) == 10000);
    assert(!ace6_ufcs_source_ceiling_ma(&caps, 11000, 499));
    assert(!ace6_ufcs_source_ceiling_ma(&caps, 11000, 0));
    assert(!ace6_ufcs_source_ceiling_ma(&caps, 10990, 10950));
    caps.vendor_limit_ma = 8240;
    assert(ace6_ufcs_source_ceiling_ma(&caps, 11000, 10950) == 8200);
    caps.emark &= ~(UINT64_C(7) << 32);
    assert(ace6_ufcs_source_ceiling_ma(&caps, 11000, 10950) == 6500);
    caps.pdo[0].step_ma = 0;
    assert(!ace6_ufcs_source_ceiling_ma(&caps, 11000, 10950));
    caps.pdo_count = ACE6_UFCS_PDO_MAX + 1;
    assert(!ace6_ufcs_source_ceiling_ma(&caps, 11000, 10950));
    assert(ace6_ufcs_bypass_start_mv(3889) == 8150);
    assert(!ace6_ufcs_bypass_start_mv(0));
    assert(!ace6_ufcs_bypass_start_mv(INT32_MAX));
    puts("UFCS source ceiling: vendor and cable ratings, PDO steps and 2S startup threshold passed");
}

static void
test_ufcs_mos_vote(void)
{
    struct ace6_ufcs_source_info source = ace6_ufcs_source_info((1100u << 16) | 1000, (80u << 8) | 76);
    assert(source.mv == 11000 && source.ma == 10000 && source.connector_c == 26 && source.adapter_c == 30);
    uint32_t vote = 0;
    struct ace6_ufcs_impedance history = { 0 };
    for (unsigned i = 0; i < 10; i++) {
        assert(ace6_ufcs_mos_vote(&history, &source, 3800, &vote)); /* 340 mΩ */
        assert(vote != 0 && history.sum_mohms == 340 * (i + 1));
    }
    assert(vote == 3000);
    source.ma = 0;
    assert(!ace6_ufcs_mos_vote(&history, &source, 3800, &vote));
    assert(vote == 3000 && history.sum_mohms == 3400);
    source.ma = 5000;
    assert(!ace6_ufcs_mos_vote(&history, &source, INT32_MIN, &vote));
    assert(!ace6_ufcs_mos_vote(&history, &source, INT32_MAX, &vote));
    for (unsigned i = 0; i < 10; i++)
        assert(ace6_ufcs_mos_vote(&history, &source, 3800, &vote)); /* 680 mΩ */
    assert(vote == 0 && history.sum_mohms == 6800);
    source.mv = 7500; /* Stock limits negative drop to zero. */
    for (unsigned i = 0; i < 10; i++)
        assert(ace6_ufcs_mos_vote(&history, &source, 3800, &vote));
    assert(vote == 11000 && !history.sum_mohms);

    static const struct { uint32_t mohms, ma; } cases[] = {
        { 124, 11000 }, { 125, 10000 }, { 130, 8000 }, { 190, 5000 },
        { 250, 4000 }, { 340, 3000 }, { 380, 2000 }, { 480, 0 },
    };
    source.ma = 1000;
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        history = (struct ace6_ufcs_impedance){ 0 };
        source.mv = 7600 + cases[i].mohms;
        for (unsigned n = 0; n < 10; n++)
            assert(ace6_ufcs_mos_vote(&history, &source, 3800, &vote));
        assert(vote == cases[i].ma);
    }
    puts("UFCS MOS impedance: stock 10-sample window, every vote threshold, invalid samples and stop passed");
}

static const struct ace6_ufcs_session_id monitor_session = { 10, 20 };

static void
test_ufcs_verdict(void)
{
    struct ace6_ufcs_session_id old_attachment = { 9, 20 }, old_transport = { 10, 19 };
    struct ace6_ufcs_session_id no_request = { 0 };
    uint8_t wire[ACE6_UFCS_BUFFER_REPLY_BYTES] = { 0 };
    ace6_battery_put(wire, ACE6_BATT_OWNER);
    ace6_battery_put(wire + 4, ACE6_PMIC_NOTIFY);
    ace6_battery_put(wire + 8, ACE6_PMIC_NOTIFY_IND);
    ace6_battery_put(wire + 12, 0x75);
    assert(ace6_ufcs_decode_verdict(monitor_session, monitor_session, wire, 16) == ACE6_UFCS_NO_VERDICT);

    ace6_battery_put(wire + 4, ACE6_BATT_REQ_RESP);
    ace6_battery_put(wire + 8, ACE6_UFCS_BUFFER);
    ace6_battery_put(wire + sizeof(wire) - 8, 8);
    assert(ace6_ufcs_decode_verdict(monitor_session, monitor_session, wire, sizeof(wire)) == ACE6_UFCS_NO_VERDICT);
    ace6_battery_put(wire + sizeof(wire) - 4, ACE6_UFCS_VERIFY_MESSAGE_ID);
    assert(ace6_ufcs_decode_verdict(monitor_session, monitor_session, wire, sizeof(wire)) == ACE6_UFCS_DENIED);
    ace6_battery_put(wire + ACE6_UFCS_BUFFER_OFFSET + 4, 1);
    assert(ace6_ufcs_decode_verdict(monitor_session, monitor_session, wire, sizeof(wire)) == ACE6_UFCS_VERIFIED);
    assert(ace6_ufcs_decode_verdict(old_attachment, monitor_session, wire, sizeof(wire)) == ACE6_UFCS_NO_VERDICT);
    assert(ace6_ufcs_decode_verdict(old_transport, monitor_session, wire, sizeof(wire)) == ACE6_UFCS_NO_VERDICT);
    assert(ace6_ufcs_decode_verdict(no_request, monitor_session, wire, sizeof(wire)) == ACE6_UFCS_NO_VERDICT);
    assert(ace6_ufcs_decode_verdict(monitor_session, monitor_session, wire, sizeof(wire) - 1) == ACE6_UFCS_NO_VERDICT);
    ace6_battery_put(wire + sizeof(wire) - 8, 1);
    assert(ace6_ufcs_decode_verdict(monitor_session, monitor_session, wire, sizeof(wire)) == ACE6_UFCS_DENIED);
    wire[ACE6_UFCS_BUFFER_OFFSET] = 1;
    assert(ace6_ufcs_decode_verdict(monitor_session, monitor_session, wire, sizeof(wire)) == ACE6_UFCS_VERIFIED);
    ace6_battery_put(wire + sizeof(wire) - 8, 0);
    assert(ace6_ufcs_decode_verdict(monitor_session, monitor_session, wire, sizeof(wire)) == ACE6_UFCS_INVALID_VERDICT);
    ace6_battery_put(wire + sizeof(wire) - 8, ACE6_UFCS_BUFFER_BYTES + 1);
    assert(ace6_ufcs_decode_verdict(monitor_session, monitor_session, wire, sizeof(wire)) == ACE6_UFCS_INVALID_VERDICT);
    puts("UFCS verdict: reject ready notice, wrong lifetime/ID/length, verify or deny from ADSP");
}

static const struct ace6_ufcs_caps monitor_caps = {
    .pdo = { { 5000, 11000, 500, 10950, 20, 50, 2 } },
    .pdo_count = 1,
    .emark = (UINT64_C(2) << 40) | (UINT64_C(7) << 32) | (UINT64_C(1100) << 16) | 1200,
    .vendor_limit_ma = 10950,
};

static struct ace6_ufcs_monitor_sample
monitor_sample(uint64_t sampled_ms)
{
    return (struct ace6_ufcs_monitor_sample){
        .session = monitor_session, .sampled_ms = sampled_ms,
        .temperature_sampled_ms = sampled_ms,
        .btb = { .started_ms = sampled_ms, .sampled_ms = sampled_ms, .valid = true },
        .source = { .mv = 9600, .ma = 10950 },
        .gauge = { .sampled_ms = sampled_ms, .cell_min_mv = 3800, .current_ua = 6000000, .pack_verified = true },
        .strategy_ma = 10950, .shell_temp_decic = 390,
        .gauge_safe = true, .connector_safe = true, .temperature_valid = true,
        .adsp_mos_off = true, .physical_mos_on = true,
    };
}

static void
test_ufcs_bypass_tracking(void)
{
    struct ace6_ufcs_caps caps = monitor_caps;
    caps.pdo[1] = caps.pdo[0];
    caps.pdo[0] = (struct ace6_ufcs_pdo){ 3300, 5000, 500, 6000, 20, 50, 1 };
    caps.pdo[1].min_mv = 5000;
    caps.pdo[1].index = 2;
    caps.pdo_count = 2;
    struct ace6_ufcs_request request;
    assert(ace6_ufcs_initial_request(&caps, 4000, &request));
    assert(request.mv == 5000 && request.ma == 800);

    /* Same-device Android, 53% SOC. VIN and cell readings are separate. */
    const struct { int32_t cell_mv; uint32_t vin_mv, next_mv; } startup[] = {
        { 3925, 4984, 7000 }, { 3897, 6998, 8000 },
        { 3888, 7993, 8100 }, { 3888, 8098, 8200 },
    };
    for (unsigned i = 0; i < sizeof(startup) / sizeof(startup[0]); i++) {
        assert(ace6_ufcs_bypass_track(&caps, startup[i].cell_mv, startup[i].vin_mv, request.mv,
            4000, &request) == ACE6_UFCS_START_ADJUST);
        assert(request.mv == startup[i].next_mv && request.ma == 800);
    }
    assert(ace6_ufcs_bypass_track(&caps, 3887, 8206, request.mv, 4000, &request) ==
        ACE6_UFCS_START_ENABLE_PUMP);
    assert(request.mv == 0 && request.ma == 0);
    assert(ace6_ufcs_bypass_track(&caps, 3887, 8450, 8200, 800, &request) ==
        ACE6_UFCS_START_ENABLE_PUMP);
    assert(ace6_ufcs_bypass_track(&caps, 3887, 8451, 8200, 800, &request) ==
        ACE6_UFCS_START_ADJUST);
    assert(request.mv == 8000 && request.ma == 800);
    assert(ace6_ufcs_start_request(&caps, ACE6_UFCS_TARGET_MV, 800, &request));
    assert(request.mv == 11000 && request.ma == 800);
    assert(!ace6_ufcs_initial_request(&caps, 799, &request) && !request.mv);
    assert(ace6_ufcs_bypass_track(&caps, 3887, 7000, 11000, 800, &request) == ACE6_UFCS_START_STOP);
    assert(ace6_ufcs_bypass_track(&caps, 3887, 0, 8200, 800, &request) == ACE6_UFCS_START_STOP);
    assert(ace6_ufcs_bypass_track(&caps, 3887, 11001, 8200, 800, &request) == ACE6_UFCS_START_STOP);
    caps.pdo_count = 1;
    assert(ace6_ufcs_bypass_track(&caps, 3925, 4984, 5000, 800, &request) == ACE6_UFCS_START_STOP);
    assert(!request.mv && !request.ma);
    caps.pdo_count = 0;
    assert(!ace6_ufcs_initial_request(&caps, 800, &request));
    puts("UFCS BYPASS tracking: stock VIN replay, 300 mV entry window, PDO and protection limits passed");
}

static void
test_ufcs_current_work(void)
{
    struct ace6_ufcs_monitor monitor = { 0 };
    struct ace6_ufcs_monitor_sample sample = monitor_sample(1000);
    assert(ace6_ufcs_monitor_begin(&monitor, monitor_session, monitor_session, ACE6_UFCS_VERIFIED,
        1000, &sample.btb));
    struct ace6_ufcs_request applied = { 11000, 800 }, request;
    /* PLQ110 Android capture, with the fopbatt state at capture time unknown. */
    const struct { uint32_t target_ma, next_ma; } trace[] = {
        { 4000, 1000 }, { 4000, 1200 }, { 4000, 1400 }, { 4000, 1600 },
        { 500, 600 }, { 500, 500 }, { 750, 700 }, { 750, 750 }, { 750, 750 },
        { 1550, 950 }, { 1550, 1150 }, { 1550, 1350 }, { 1550, 1550 },
    };
    for (unsigned i = 0; i < sizeof(trace) / sizeof(trace[0]); i++) {
        sample = monitor_sample(1000 + i * ACE6_UFCS_CURRENT_STEP_MS);
        sample.strategy_ma = trace[i].target_ma;
        enum ace6_ufcs_monitor_action action = ace6_ufcs_monitor_current(&monitor, &monitor_caps,
            &sample, applied, sample.sampled_ms, true, false, &request);
        if (trace[i].next_ma == applied.ma) {
            assert(action == ACE6_UFCS_MONITOR_LIMIT && !request.mv && !request.ma);
        } else {
            assert(action == ACE6_UFCS_MONITOR_ADJUST && request.mv == 11000 && request.ma == trace[i].next_ma);
            applied = request;
        }
    }
    applied.ma = 4000;
    sample.strategy_ma = 8500;
    assert(ace6_ufcs_monitor_current(&monitor, &monitor_caps, &sample, applied, sample.sampled_ms,
        true, false, &request) == ACE6_UFCS_MONITOR_LIMIT);
    sample = monitor_sample(4000);
    sample.shell_temp_decic = 425;
    assert(ace6_ufcs_monitor_current(&monitor, &monitor_caps, &sample, applied, 4000,
        true, false, &request) == ACE6_UFCS_MONITOR_LIMIT);
    sample = monitor_sample(4500);
    sample.shell_temp_decic = 437;
    assert(ace6_ufcs_monitor_current(&monitor, &monitor_caps, &sample, applied, 4500,
        true, false, &request) == ACE6_UFCS_MONITOR_LIMIT);
    sample = monitor_sample(5000);
    sample.shell_temp_decic = 438;
    assert(ace6_ufcs_monitor_current(&monitor, &monitor_caps, &sample, applied, 5000,
        true, false, &request) == ACE6_UFCS_MONITOR_ADJUST);
    assert(request.ma == 3000);
    sample.session.attachment++;
    assert(ace6_ufcs_monitor_current(&monitor, &monitor_caps, &sample, applied, 5001,
        false, false, &request) == ACE6_UFCS_MONITOR_STOP);
    assert(!request.mv && !request.ma && monitor.stopping);

    assert(ace6_ufcs_oplus_next_current(800, 839, false, false) == 839);
    assert(ace6_ufcs_oplus_next_current(3500, 2999, false, false) == 3000);
    assert(ace6_ufcs_oplus_next_current(3500, 3000, false, false) == 3000);
    assert(ace6_ufcs_oplus_next_current(4000, 1850, true, true) == 1850);
    assert(ace6_ufcs_oplus_next_current(6000, 3000, false, false) == 3500);
    assert(ace6_ufcs_oplus_current_request(&monitor_caps, applied, 5000, 3279, true, false,
        &request) == ACE6_UFCS_CURRENT_ADJUST && request.ma == 3250);
    assert(ace6_ufcs_oplus_current_request(&monitor_caps, applied, 5000, 3279, true, true,
        &request) == ACE6_UFCS_CURRENT_ADJUST && request.ma == 3250);
    assert(ace6_ufcs_oplus_current_request(&monitor_caps, applied, 5000, 499, false, false,
        &request) == ACE6_UFCS_CURRENT_STOP);
    assert(ace6_ufcs_oplus_current_request(&monitor_caps, applied, 0, 10950, false, false,
        &request) == ACE6_UFCS_CURRENT_STOP);
    puts("UFCS current work: PLQ110 PDO replay, curve stepping, hard derating and revoked session passed");
}

static void
test_ufcs_temperature(void)
{
    struct ace6_ufcs_temperature temperature = { 0 };
    const struct { int32_t decic; uint32_t ma; } samples[] = {
        { 390, 11000 }, { 391, 9100 }, { 388, 9100 }, { 387, 11000 },
        { 420, 7500 }, { 431, 5000 }, { 433, 5000 }, { 434, 4000 },
        { 436, 4000 }, { 437, 3000 }, { 438, 3000 }, { 437, 3000 },
        { 434, 3000 }, { 433, 4000 }, { 430, 5000 }, { 406, 9100 },
        { 387, 11000 }, { 450, 4000 }, { 451, 3000 }, { 380, 11000 },
    };
    for (unsigned i = 0; i < sizeof(samples) / sizeof(samples[0]); i++)
        assert(ace6_ufcs_temperature_vote(&temperature, samples[i].decic) == samples[i].ma);
    temperature = (struct ace6_ufcs_temperature){ 0 };
    assert(ace6_ufcs_temperature_vote(&temperature, 437) == 3000);
    puts("UFCS temperature: PLQ110 CGCL entry, directional hysteresis, and multiple-band moves passed");
}

static void
test_ufcs_monitor(void)
{
    struct ace6_ufcs_monitor monitor = { 0 };
    struct ace6_ufcs_monitor_sample sample = monitor_sample(1000);
    uint32_t ceiling = 0;
    assert(!ace6_ufcs_monitor_begin(&monitor, monitor_session, monitor_session, ACE6_UFCS_NO_VERDICT, 1000, &sample.btb));
    assert(!ace6_ufcs_monitor_begin(&monitor, monitor_session, monitor_session, ACE6_UFCS_DENIED, 1000, &sample.btb));
    struct ace6_ufcs_session_id new_attachment = { 11, 20 };
    assert(!ace6_ufcs_monitor_begin(&monitor, monitor_session, new_attachment, ACE6_UFCS_VERIFIED, 1000, &sample.btb));
    assert(ace6_ufcs_monitor_begin(&monitor, monitor_session, monitor_session, ACE6_UFCS_VERIFIED, 1000, &sample.btb));
    assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, 1000, &ceiling) == ACE6_UFCS_MONITOR_LIMIT);
    assert(ceiling == 10950 && monitor.impedance.next == 1);
    sample.shell_temp_decic = 425;
    sample.temperature_sampled_ms = 1499;
    assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, 1499, &ceiling) == ACE6_UFCS_MONITOR_LIMIT);
    assert(ceiling == 6000 && monitor.impedance.next == 1);
    sample.sampled_ms = 1500;
    sample.gauge.sampled_ms = 1500;
    sample.btb.started_ms = sample.btb.sampled_ms = 1500;
    assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, 1500, &ceiling) == ACE6_UFCS_MONITOR_LIMIT);
    assert(ceiling == 6000 && monitor.impedance.next == 2);
    sample.strategy_ma = 4570;
    assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, 1501, &ceiling) == ACE6_UFCS_MONITOR_LIMIT);
    assert(ceiling == 4550 && monitor.impedance.next == 2);

    sample = monitor_sample(2010);
    sample.source.ma = 5000; /* 400 mΩ */
    for (uint64_t ms = 2010; ms <= 7010; ms += 500) {
        sample.sampled_ms = ms;
        sample.temperature_sampled_ms = ms;
        sample.gauge.sampled_ms = ms;
        sample.btb.started_ms = sample.btb.sampled_ms = ms;
        assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, ms, &ceiling) ==
            ACE6_UFCS_MONITOR_LIMIT);
    }
    assert(ceiling == 2000);
    sample.source.ma = 3000;
    for (uint64_t ms = 7510; ms <= 9010; ms += 500) {
        sample.sampled_ms = ms;
        sample.temperature_sampled_ms = ms;
        sample.gauge.sampled_ms = ms;
        sample.btb.started_ms = sample.btb.sampled_ms = ms;
        enum ace6_ufcs_monitor_action action = ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, ms, &ceiling);
        if (ms == 9010) {
            assert(action == ACE6_UFCS_MONITOR_STOP && !ceiling);
        } else {
            assert(action == ACE6_UFCS_MONITOR_LIMIT);
        }
    }
    assert(!ace6_ufcs_monitor_finish_stop(&monitor, false, true, true));
    assert(!ace6_ufcs_monitor_finish_stop(&monitor, true, false, true));
    assert(!ace6_ufcs_monitor_finish_stop(&monitor, true, true, false));
    assert(ace6_ufcs_monitor_finish_stop(&monitor, true, true, true));
    puts("UFCS monitor: dynamic thermal/curve/cable/impedance limits, cadence and verified stop passed");
}

static void
test_ufcs_monitor_faults(void)
{
    uint32_t ceiling;
    const struct ace6_ufcs_monitor_sample initial = monitor_sample(1000);
    for (unsigned i = 0; i < 19; i++) {
        struct ace6_ufcs_monitor monitor = { 0 };
        struct ace6_ufcs_monitor_sample sample = monitor_sample(1500);
        assert(ace6_ufcs_monitor_begin(&monitor, monitor_session, monitor_session, ACE6_UFCS_VERIFIED, 1000, &initial.btb));
        switch (i) {
        case 0: sample.session.attachment++; break;
        case 1: sample.session.transport++; break;
        case 2: sample.sampled_ms = 999; break;
        case 3: sample.sampled_ms = 1501; break;
        case 4: sample.temperature_valid = false; break;
        case 5: sample.gauge_safe = false; break;
        case 6: sample.connector_safe = false; break;
        case 7: sample.adsp_mos_off = false; break;
        case 8: sample.physical_mos_on = false; break;
        case 9: sample.gauge.pack_verified = false; break;
        case 10: sample.gauge.cell_min_mv = 0; break;
        case 11: sample.strategy_ma = 0; break;
        case 12: sample.source.ma = 0; break;
        case 13: sample.btb.valid = false; break;
        case 14: sample.btb.started_ms = 999; break;
        case 15: sample.btb.sampled_ms = 1501; break;
        case 16: sample.btb.started_ms = 1501; break;
        case 17: sample.temperature_sampled_ms = 999; break;
        case 18: sample.temperature_sampled_ms = 1501; break;
        }
        assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, 1500, &ceiling) == ACE6_UFCS_MONITOR_STOP);
        assert(monitor.stopping && !ceiling);
    }
    struct ace6_ufcs_monitor monitor = { 0 };
    struct ace6_ufcs_monitor_sample sample = monitor_sample(1000);
    assert(ace6_ufcs_monitor_begin(&monitor, monitor_session, monitor_session, ACE6_UFCS_VERIFIED, 1000, &initial.btb));
    assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, 1501, &ceiling) == ACE6_UFCS_MONITOR_STOP);
    assert(ace6_ufcs_monitor_finish_stop(&monitor, true, true, true));

    for (unsigned i = 0; i < 3; i++) {
        sample = monitor_sample(1000);
        assert(ace6_ufcs_monitor_begin(&monitor, monitor_session, monitor_session, ACE6_UFCS_VERIFIED, 1000, &initial.btb));
        sample.temperature_sampled_ms = 1100;
        assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, 1100, &ceiling) == ACE6_UFCS_MONITOR_LIMIT);
        sample = monitor_sample(i == 1 ? 2101 : 1200);
        sample.temperature_sampled_ms = i == 0 ? 1099 : 1100;
        if (i == 2) sample.shell_temp_decic++;
        assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, sample.sampled_ms, &ceiling) == ACE6_UFCS_MONITOR_STOP);
        assert(!ceiling && ace6_ufcs_monitor_finish_stop(&monitor, true, true, true));
    }
    puts("UFCS monitor: stale inputs, replaced session, MOS conflict and missing protections passed");
}

static void
test_ufcs_monitor_btb(void)
{
    struct ace6_ufcs_monitor monitor = { 0 };
    struct ace6_ufcs_monitor_sample sample = monitor_sample(1000);
    uint32_t ceiling;
    sample.btb.mos_mc = 80000;
    assert(!ace6_ufcs_monitor_begin(&monitor, monitor_session, monitor_session, ACE6_UFCS_VERIFIED, 1000, &sample.btb));
    sample.btb.mos_mc = 79999;
    assert(!ace6_ufcs_monitor_begin(&monitor, monitor_session, monitor_session, ACE6_UFCS_VERIFIED, 1501, &sample.btb));
    assert(ace6_ufcs_monitor_begin(&monitor, monitor_session, monitor_session, ACE6_UFCS_VERIFIED, 1000, &sample.btb));

    uint64_t ms = 2000;
    for (unsigned i = 0; i < 9 + ACE6_UFCS_BTB_STOP_SAMPLES - 1; i++, ms += ACE6_UFCS_BTB_CHECK_MS) {
        sample = monitor_sample(ms);
        sample.btb.battery_mc = i < 8 ? 80000 : 79999;
        sample.btb.usb_mc = i > 8 ? 80000 : 79999;
        assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, ms, &ceiling) == ACE6_UFCS_MONITOR_LIMIT);
        const unsigned expected = i < 8 ? i + 1 : i - 8;
        assert(monitor.btb.hot_samples == expected);
        assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, ms + 1, &ceiling) == ACE6_UFCS_MONITOR_LIMIT);
        assert(monitor.btb.hot_samples == expected);
        sample = monitor_sample(ms + ACE6_UFCS_MONITOR_MS);
        sample.btb.mos_mc = 80000;
        assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, sample.sampled_ms, &ceiling) ==
            ACE6_UFCS_MONITOR_LIMIT);
        assert(monitor.btb.hot_samples == expected);
    }
    sample = monitor_sample(ms);
    sample.btb.mos_mc = 80000;
    assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, ms, &ceiling) == ACE6_UFCS_MONITOR_STOP);
    assert(monitor.stopping && !ceiling);
    assert(ace6_ufcs_monitor_finish_stop(&monitor, true, true, true));
    assert(monitor.btb.hot_samples == 0);

    sample = monitor_sample(ms);
    assert(ace6_ufcs_monitor_begin(&monitor, monitor_session, monitor_session, ACE6_UFCS_VERIFIED, ms, &sample.btb));
    sample.sampled_ms = ms + 501;
    assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, ms + 501, &ceiling) == ACE6_UFCS_MONITOR_STOP);
    puts("UFCS BTB: admission, independent freshness, distinct hot groups, cooldown and verified stop passed");
}

#include "test-battery-ufcs-initial-cases.inc"
#include "test-battery-ufcs-pump-cases.inc"
#include "test-battery-ufcs-curve-cases.inc"
#include "test-battery-ufcs-protection-cases.inc"

int
main(void)
{
    test_ufcs_auth_bridge();
    test_ufcs_verified_capabilities();
    test_ufcs_initial_pdo();
    test_ufcs_bypass_probe();
    test_ufcs_loaded_probe();
    test_ufcs_loaded_current_probe();
    test_ufcs_impedance_probe();
    test_ufcs_fcl_vote();
    test_ufcs_fcl_handoff();
    test_ufcs_bypass_gauge();
    test_ufcs_bypass_before_voltage_write();
    test_ufcs_bypass_after_voltage_write();
    test_ufcs_usb_handoff();
    test_ufcs_attachment_refresh();
    test_ufcs_capabilities();
    test_ufcs_probe();
    test_ufcs_btb_admission();
    test_ufcs_pump_interlocks();
    test_ufcs_exit_interlocks();
    test_ufcs_owned_shutdown();
    test_ufcs_runtime_btb();
    test_ufcs_start_cleanup();
    test_ufcs_channel_replacement();
    test_ufcs_attachment_replacement();
    test_ufcs_source_ceiling();
    test_ufcs_mos_vote();
    test_ufcs_verdict();
    test_ufcs_bypass_tracking();
    test_ufcs_current_work();
    test_ufcs_temperature();
    test_ufcs_curve_selection();
    test_ufcs_curve_progression();
    test_ufcs_curve_tail();
    test_ufcs_charge_temperature();
    test_ufcs_curve_monitor_vote();
    test_ufcs_monitor();
    test_ufcs_monitor_faults();
    test_ufcs_monitor_btb();
    test_ufcs_ibus_protection();
    test_ufcs_ibat_protection();
    test_ufcs_gauge_regression_between_ibat_checks();
    test_ufcs_full_voltage();
    test_ufcs_full_low_current();
    test_ufcs_monitor_timeout();
    return 0;
}
