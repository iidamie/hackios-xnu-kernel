/* SPDX-License-Identifier: MIT */
static void test_dcp_policy(void)
{
    struct ace6_wired_input input = {
        .first_present = 1, .last_present = 1, .usb_type = ACE6_USB_TYPE_DCP,
        .dcp_allowed = true, .vbus_uv = 5000000, .port_limit_ua = 500000,
        .temperature_centi = 2700, .cell_max_mv = 4000, .soc = 60,
        .power_role = ACE6_USB_NOT_REVERSE, .charger_status = ACE6_BATT_STATUS_CHARGING,
        .gauge_fresh = true, .connector_safe = true, .sink_confirmed = true,
        .pack_verified = true, .votes_allow = true, .discharge_safe = true, .fv_decrease_mv = 20,
    };
    struct ace6_wired_limits limits = ace6_wired_limits(&input);
    assert(!limits.blocked && limits.icl_ua == 2000000 && limits.fcc_ua == 2200000 && limits.fv_mv == 4510);
    input.usb_type = ACE6_USB_TYPE_BRICK_ID;
    assert(ace6_wired_limits(&input).icl_ua == 2000000);
    const int excluded[] = { -1, 1, 2, 4 };
    for (unsigned i = 0; i < sizeof(excluded) / sizeof(excluded[0]); i++) {
        input.usb_subtype = excluded[i];
        assert(ace6_wired_limits(&input).blocked & ACE6_WIRED_INPUT);
    }
    input.usb_subtype = 0;
    input.dcp_allowed = false;
    assert(ace6_wired_limits(&input).blocked & ACE6_WIRED_INPUT);
    input.dcp_allowed = true;
    for (int type = 0; type < 19; type++) {
        input.usb_type = type;
        bool expected = type == 1 || type == 2 || type == 9;
        assert((ace6_wired_limits(&input).blocked == 0) == expected);
    }
    input.usb_type = ACE6_USB_TYPE_DCP;
    input.high_fcc_gear = true;
    static const int temperatures[] = { -1100, -500, 100, 700, 1300, 2700, 4000, 5000, 5500 };
    for (unsigned i = 0; i < 9; i++) {
        input.temperature_centi = temperatures[i];
        input.display_asleep = true;
        assert(ace6_wired_limits(&input).fcc_ua == 1000u * ace6_dcp_fcc_ma[1][i]);
    }
    input.temperature_centi = 5000;
    input.cell_max_mv = 3800;
    input.high_fcc_gear = false;
    input.display_asleep = true;
    assert(ace6_wired_limits(&input).fcc_ua == 2200000);
    input.display_asleep = false;
    assert(ace6_wired_limits(&input).fcc_ua == 1000000);
    puts("DCP policy: same-device type/subtype, 10 W budget, temperature gears and display vote passed");
}

static void test_aicl_table(void)
{
    struct ace6_dcp_aicl state;
    assert(!ace6_dcp_aicl_start(&state, 2500000, 4000));
    assert(!ace6_dcp_aicl_start(&state, 2000000, 0));
    static const uint32_t targets[] = { 300000, 500000, 900000, 1200000, 1350000, 1500000, 1750000, 2000000 };
    static const unsigned last_probe[] = { 0, 1, 2, 5, 5, 5, 5, 7 };
    static const unsigned committed[] = { 0, 1, 2, 3, 3, 5, 5, 7 };
    for (unsigned t = 0; t < 8; t++) {
        assert(ace6_dcp_aicl_start(&state, targets[t], 4100));
        assert(state.threshold_uv == 4500000);
        unsigned index = state.index;
        while (!state.final) {
            index = state.index;
            ace6_dcp_aicl_observe(&state, false, 5000000);
        }
        assert(index == last_probe[t] && state.index == committed[t]);
    }
    for (unsigned failure = 1; failure <= 7; failure++) {
        for (unsigned collapse = 0; collapse <= 1; collapse++) {
            assert(ace6_dcp_aicl_start(&state, 2000000, 4101));
            assert(state.threshold_uv == 4550000);
            for (unsigned i = 1; i < failure; i++) ace6_dcp_aicl_observe(&state, false, 5000000);
            assert(state.index == failure);
            ace6_dcp_aicl_observe(&state, collapse, collapse ? 5000000 : 4549999);
            assert(state.final && state.index == ace6_dcp_aicl_fallback[failure]);
            assert(state.first_collapse == (collapse && failure == 1));
        }
    }
    puts("DCP AICL table: every target, probe, low-VBUS and collapse fallback passed");
}

static void reset_dcp(void)
{
    memset(&battery, 0, sizeof(battery));
    mode = ACE6_BATTERY_SN28_DCP_POLICY;
    notice = notice_on_reply = disconnected = peer_closed = pending = set_pending = false;
    reply_error = EAGAIN;
    fresh_gauge = discharge_readable = true;
    discharge_write_ok = recovery_finish_ok = true;
    discharge_active = false;
    connector = (struct ace6_usbtemp_status){ .fresh = true };
    mock_gauge = (struct ace6_charge_gauge){ .pack_verified = true,
        .temperature_centi = 2700, .cell_max_mv = 4000, .soc = 60, .cycles = 374 };
    ace6_battery_display_power(true);
    assert(battery_start());
}

static void wired_round(int type, int subtype, int output, int icl, int vbus_uv)
{
    if (!pending) {
        if (now < battery.due_ms) now = battery.due_ms;
        poll();
    }
    for (unsigned i = 0; i < 32; i++) {
        assert(pending);
        int value = 0;
        switch (query) {
        case ACE6_USB_IN_STATUS: case ACE6_BATT_PRESENT: case ACE6_USB_CID:
        case ACE6_BATT_FW_AUTH: case ACE6_BATT_FW_HMAC: value = 1; break;
        case ACE6_USB_TYPE: value = type; break;
        case ACE6_USB_SUBTYPE: value = subtype; break;
        case ACE6_USB_VOLTAGE: value = vbus_uv; break;
        case ACE6_USB_CURRENT: case ACE6_USB_PORT_LIMIT: value = 500000; break;
        case ACE6_USB_INPUT_LIMIT: value = icl; break;
        case ACE6_BATT_CHG_EN: value = output; break;
        case ACE6_BATT_FCC: value = 6500000; break;
        case ACE6_BATT_FV_RAW: value = 4510; break;
        case ACE6_BATT_CHARGER_STATE:
            value = output ? ACE6_BATT_STATUS_CHARGING : ACE6_BATT_STATUS_NOT_CHARGING;
            reply_typec = ACE6_TYPEC_SINK;
            break;
        default: break;
        }
        respond(query, value);
        if (!pending && (battery.step == 0 || battery.ufcs.phase != BATT_UFCS_IDLE)) return;
    }
    assert(false);
}

static void dcp_round(int type, int subtype, int output, int icl)
{
    wired_round(type, subtype, output, icl, 5100000);
}

static void complete_aicl(unsigned bad_index, bool collapse)
{
    unsigned writes = 0;
    for (unsigned i = 0; i < 100 && battery.aicl_phase != BATT_AICL_IDLE; i++) {
        if (set_pending) {
            assert(set_control == ACE6_PMIC_SET_ICL_UA);
            assert(set_value == ace6_dcp_aicl_current(&battery.aicl));
            writes++;
            reply_error = 0;
        } else if (pending) {
            assert(query == ACE6_USB_COLLAPSE || query == ACE6_USB_VOLTAGE || query == ACE6_USB_INPUT_LIMIT);
            bool bad = bad_index && battery.aicl.index == bad_index;
            if (query == ACE6_USB_INPUT_LIMIT) reply_value = ace6_dcp_aicl_current(&battery.aicl);
            else reply_value = query == ACE6_USB_COLLAPSE ? bad && collapse : bad ? 4400000 : battery.aicl_input.qc2_high_verified ? 9000000 : 5100000;
            reply_error = 0;
        } else if (battery.aicl_phase == BATT_AICL_SETTLE) {
            assert(now <= battery.aicl_due_ms);
            now = battery.aicl_due_ms;
        }
        poll();
    }
    assert(battery.aicl_phase == BATT_AICL_IDLE && !pending && !set_pending);
    assert(writes > 1 && battery.aicl_valid);
}

static void start_dcp_aicl(void)
{
    reset_dcp();
    dcp_round(9, 0, 0, 500000);
    assert(battery.setting && battery.set_limits.icl_ua == 500000);
    assert(battery.set_limits.fcc_ua == 2200000);
    for (unsigned i = 0; i < battery.set_count; i++)
        if (battery.set_plan[i].control == ACE6_PMIC_SET_ICL_UA)
            assert(battery.set_plan[i].value == UINT32_MAX || battery.set_plan[i].value == 500000);
    complete_sdp_sets();
    assert(battery.requested_icl_ua == 500000);
    dcp_round(9, 0, 1, 500000);
    assert(!battery.setting && battery.aicl_phase == BATT_AICL_SET);
}

static void test_dcp_worker(void)
{
    start_dcp_aicl();
    complete_aicl(0, false);
    assert(battery.aicl_result_ua == 2000000 && battery.aicl_target_ua == 2000000);
    for (unsigned round = 0; round < 3; round++) {
        dcp_round(9, 0, 1, 2000000);
        assert(!battery.setting && battery.aicl_phase == BATT_AICL_IDLE);
    }
    dcp_round(9, 4, 1, 2000000);
    assert(battery.setting && battery.policy_stopped && !battery.aicl_valid);
    complete_sdp_sets();
    connector = (struct ace6_usbtemp_status){ .fresh = true };
    dcp_round(1, 0, 0, 0);
    assert(battery.setting && battery.set_limits.icl_ua == 500000 && battery.set_limits.fcc_ua == 600000);
    complete_sdp_sets();
    assert(battery.aicl_phase == BATT_AICL_IDLE);

    start_dcp_aicl();
    complete_aicl(7, false);
    assert(battery.aicl_result_ua == 1500000);
    dcp_round(9, 0, 1, 1500000);
    assert(!battery.setting && battery.aicl_phase == BATT_AICL_IDLE);

    start_dcp_aicl();
    complete_aicl(1, true);
    assert(battery.aicl_result_ua == 500000 && battery.aicl_retries == 2 && battery.aicl_retry_ms > now);
    now = battery.aicl_retry_ms;
    dcp_round(9, 0, 1, 500000);
    assert(battery.aicl_phase == BATT_AICL_SET);
    complete_aicl(0, false);
    assert(battery.aicl_retry_ms == 0 && battery.aicl_result_ua == 2000000);
    puts("DCP worker: guarded startup, async AICL, stable cap, bounded rerun and protocol transitions passed");
}

static void test_aicl_cancellation(void)
{
    for (unsigned event = 0; event < 5; event++) {
        start_dcp_aicl();
        poll();
        assert(set_pending && set_value == 500000);
        if (event == 0) notice = true;
        if (event == 1) connector.trip = ACE6_USBTEMP_ABSOLUTE;
        if (event == 2) now += 3000;
        if (event == 3) mock_gauge.pack_verified = false;
        if (event == 4) peer_closed = true;
        if (event != 2) {
            poll();
            assert(set_pending && battery.aicl_waiting);
            reply_error = 0;
        }
        poll();
        assert(battery.setting && battery.policy_stopped && !battery.aicl_valid);
        assert(battery.set_plan[0].control == ACE6_PMIC_SET_CHARGE_ENABLED && !battery.set_plan[0].value);
        assert(battery.set_plan[1].control == ACE6_PMIC_SET_ICL_UA && !battery.set_plan[1].value);
        peer_closed = false;
        complete_sdp_sets();
    }
    puts("DCP cancellation: drain pending ACK, USB generation, thermal/auth revocation, timeout and channel close passed");
}

static void begin_usb_trip(void)
{
    reset_dcp();
    dcp_round(9, 0, 0, 500000);
    complete_sdp_sets();
    connector.trip = ACE6_USBTEMP_ABSOLUTE;
    connector.recovery = ACE6_USBTEMP_RECOVERY_CHECKING;
    dcp_round(9, 0, 1, 500000);
    assert(battery.protection.active && !battery.protection.applied);
}

static void test_aicl_readback(void)
{
    static const int values[] = { 0, -1, 2000001, 1500000, 2000000 };
    for (unsigned i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
        start_dcp_aicl();
        /* Isolate the final ACK-to-GET boundary using the qualified input. */
        battery.aicl.index = 7;
        battery.aicl.final = true;
        battery.aicl_phase = BATT_AICL_FINAL;
        poll();
        assert(set_pending && set_value == 2000000);
        reply_error = 0;
        poll();
        assert(pending && query == ACE6_USB_INPUT_LIMIT && !battery.aicl_valid);
        respond(ACE6_USB_INPUT_LIMIT, values[i]);
        if (i < 3) {
            assert(battery.setting && battery.policy_stopped && !battery.aicl_valid);
            complete_sdp_sets();
        } else {
            assert(battery.aicl_valid && battery.requested_icl_ua == 2000000);
            assert(!battery.setting && battery.aicl_phase == BATT_AICL_IDLE);
        }
    }
    puts("DCP final readback: separate ACK/GET, zero, invalid and excessive limits, firmware lower vote passed");
}

static void protection_reply(int error, int value)
{
    assert(pending || set_pending);
    reply_error = error;
    reply_value = value;
    poll();
}

static void finish_usb_trip(void)
{
    poll();
    assert(set_pending && set_control == ACE6_PMIC_SET_TYPEC_MODE && set_value == 3);
    protection_reply(0, 0);
    assert(!set_pending && !pending && !discharge_active);
    now = battery.protection.due_ms - 2;
    poll();
    assert(!set_pending);
    now = battery.protection.due_ms;
    poll();
    assert(set_pending && set_control == ACE6_PMIC_SET_ICL_UA && set_value == 0);
    protection_reply(0, 0);
    assert(!pending && !discharge_active);
    now = battery.protection.due_ms;
    poll();
    assert(pending && query == ACE6_USB_INPUT_LIMIT);
    protection_reply(0, 0);
    assert(!battery.protection.active && battery.protection.applied && discharge_active);
    assert(connector.trip && battery.policy_stopped);
}

static void begin_usb_recovery(void)
{
    connector.fresh = true;
    connector.recovery = ACE6_USBTEMP_RECOVERY_COOL;
    poll();
    assert(battery.protection.active && battery.protection.recovering);
    poll();
    assert(!discharge_active && !pending && !set_pending && connector.trip);
    poll();
    assert(set_pending && set_control == ACE6_PMIC_SET_TYPEC_MODE && set_value == 4);
}

static void test_usb_protection(void)
{
    begin_usb_trip();
    finish_usb_trip();
    begin_usb_recovery();
    protection_reply(0, 0);
    assert(!battery.protection.applied && !battery.protection.active && !connector.trip);
    assert(battery.policy_stopped && !battery.setting && !discharge_active);
    /* A full coherent round must requalify all protections before resuming. */
    dcp_round(9, 0, 0, 0);
    assert(battery.setting && battery.set_limits.icl_ua == 500000);
    complete_sdp_sets();

    for (unsigned scenario = 0; scenario < 6; scenario++) {
        const unsigned failure = scenario % 3;
        begin_usb_trip();
        poll();
        if (failure > 0) {
            protection_reply(0, 0);
            now = battery.protection.due_ms;
            poll();
        }
        if (failure > 1) {
            protection_reply(0, 0);
            now = battery.protection.due_ms;
            poll();
        }
        if (scenario >= 3) now = battery.protection.deadline_ms;
        protection_reply(scenario >= 3 ? EAGAIN : EIO, 0);
        assert(connector.trip && battery.protection.active && !discharge_active);
        assert(!pending && !set_pending);
        unsigned before = sent;
        poll();
        assert(sent == before);
        now = battery.protection.due_ms;
        poll();
        assert(set_pending);
        assert(set_control == (failure ? ACE6_PMIC_SET_ICL_UA : ACE6_PMIC_SET_TYPEC_MODE));
    }

    begin_usb_trip();
    poll();
    protection_reply(0, 0);
    now = battery.protection.due_ms;
    poll();
    protection_reply(0, 0);
    now = battery.protection.due_ms;
    poll();
    protection_reply(0, 500000);
    assert(!discharge_active && connector.trip && battery.protection.active);
    now = battery.protection.due_ms;
    poll();
    assert(set_pending && set_control == ACE6_PMIC_SET_ICL_UA && set_value == 0);

    begin_usb_trip();
    discharge_write_ok = false;
    poll();
    protection_reply(0, 0);
    now = battery.protection.due_ms;
    poll();
    protection_reply(0, 0);
    now = battery.protection.due_ms;
    poll();
    protection_reply(0, 0);
    assert(battery.protection.active && !battery.protection.applied && connector.trip);
    discharge_write_ok = true;
    now = battery.protection.due_ms;
    poll();
    assert(battery.protection.applied && discharge_active);
    begin_usb_recovery();
    protection_reply(EIO, 0);
    assert(connector.trip && battery.protection.applied && battery.protection.active);
    now = battery.protection.due_ms;
    poll();
    assert(set_pending && set_control == ACE6_PMIC_SET_TYPEC_MODE && set_value == 4);
    /* Cooling is withdrawn while CC restoration is in flight. Drain ACK,
     * then repeat shutdown before clearing any thermal state. */
    connector.recovery = ACE6_USBTEMP_RECOVERY_CHECKING;
    protection_reply(0, 0);
    assert(set_pending && set_control == ACE6_PMIC_SET_TYPEC_MODE && set_value == 3);
    assert(connector.trip && !battery.protection.recovering);

    begin_usb_trip();
    finish_usb_trip();
    begin_usb_recovery();
    recovery_finish_ok = false;
    protection_reply(0, 0);
    assert(connector.trip && battery.protection.applied && battery.protection.active);
    recovery_finish_ok = true;
    now = battery.protection.due_ms;
    poll();
    assert(!connector.trip && !battery.protection.applied && !battery.setting);
    puts("USB protection: stock ACK semantics, suspend readback, GPIO verification, retry, reheat and guarded restart passed");
}

int main(void)
{
    sdp_main();
    test_dcp_policy();
    test_aicl_table();
    test_dcp_worker();
    test_aicl_cancellation();
    test_aicl_readback();
    test_usb_protection();
}
