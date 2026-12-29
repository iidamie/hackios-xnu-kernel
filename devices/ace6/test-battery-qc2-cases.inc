/* SPDX-License-Identifier: MIT */
static void reset_qc(unsigned profile)
{
    reset_dcp();
    mode = profile;
    assert(battery_start() && battery.qc2_policy && battery.dcp_policy && battery.cv_available);
    assert(battery.qc3_compat == (profile == ACE6_BATTERY_SN28_QC3_COMPAT_POLICY));
}

static void qc_reach_request(void)
{
    assert(battery.qc2.phase == BATT_QC2_CLAMP);
    poll();
    assert(set_pending && set_control == ACE6_PMIC_SET_ICL_UA && set_value == 500000);
    reply_error = 0;
    poll();
    assert(pending && query == ACE6_USB_INPUT_LIMIT);
    respond(ACE6_USB_INPUT_LIMIT, 500000);
    assert(set_pending && set_control == ACE6_PMIC_SET_QC_MV);
}

static void qc_complete_voltage(int measured_uv)
{
    reply_error = 0;
    poll();
    assert(battery.qc2.phase == BATT_QC2_SETTLE && !pending && !set_pending);
    now = battery.qc2.due_ms - 2;
    poll();
    assert(!pending);
    poll();
    respond(ACE6_USB_VOLTAGE, measured_uv);
    assert(battery.qc2.phase == BATT_QC2_IDLE);
}

static void qc_begin_boost(unsigned profile, int type)
{
    reset_qc(profile);
    dcp_round(type, 4, 0, 0);
    assert(battery.setting && battery.set_limits.icl_ua == 500000);
    complete_sdp_sets();
    dcp_round(type, 4, 1, 500000);
    qc_reach_request();
    assert(set_value == 9000 && battery.qc2.may_be_high && !battery.qc2.high_verified);
}

static void test_qc_success(unsigned profile, int type)
{
    qc_begin_boost(profile, type);
    qc_complete_voltage(8990000);
    assert(battery.qc2.high_verified && battery.qc2.may_be_high);
    wired_round(type, 4, 1, 500000, 8990000);
    assert(battery.setting && battery.set_update && battery.set_limits.fcc_ua == 3618000);
    complete_sdp_sets();
    wired_round(type, 4, 1, 500000, 8990000);
    assert(battery.aicl_phase == BATT_AICL_SET && battery.aicl.threshold_uv == ACE6_QC2_HIGH_MIN_UV);
    complete_aicl(0, false);
    assert(battery.aicl_result_ua == 2000000);
    assert(!ace6_wired_qc2_type(6, 4) && !ace6_wired_qc2_type(0x81, 4));
    assert(!ace6_wired_qc2_type(9, 1) && !ace6_wired_qc2_type(9, 2));
    assert(!ace6_wired_qc2_rail(11000000, 9000) && !ace6_wired_qc2_rail(7999999, 9000));
}

static void test_qc_detection(unsigned profile)
{
    reset_qc(profile);
    dcp_round(9, 0, 0, 0);
    assert(battery.setting && battery.set_limits.icl_ua == 500000);
    complete_sdp_sets();
    dcp_round(9, 0, 1, 500000);
    qc_reach_request();
    assert(set_value == 0);
    reply_error = 0;
    notice_on_reply = true;
    poll();
    assert(battery.qc2.phase == BATT_QC2_IDLE && battery.qc2.detect_attempted);
    dcp_round(9, 0, 1, 500000);
    assert(!battery.setting && battery.aicl_phase == BATT_AICL_IDLE);
    now = battery.qc2.detect_until_ms;
    dcp_round(9, 0, 1, 500000);
    assert(battery.aicl_phase == BATT_AICL_SET);
}

static void test_qc_failed_transitions(unsigned profile, int type)
{
    qc_begin_boost(profile, type);
    qc_complete_voltage(5200000);
    assert(!battery.qc2.high_verified && battery.qc2.may_be_high);
    dcp_round(type, 4, 1, 500000);
    poll();
    respond(ACE6_USB_INPUT_LIMIT, 500000);
    assert(set_pending && set_control == ACE6_PMIC_SET_QC_MV && set_value == 5000);
    qc_complete_voltage(5100000);
    assert(!battery.qc2.may_be_high && battery.qc2.retry_ms > now);

    qc_begin_boost(profile, type);
    reply_error = EPROTO;
    poll();
    assert(battery.policy_stopped && battery.setting && !battery.qc2.high_verified);

    qc_begin_boost(profile, type);
    now = battery.qc2.deadline_ms;
    poll();
    assert(battery.policy_stopped && battery.setting && !battery.qc2.high_verified && !set_pending);

    qc_begin_boost(profile, type);
    reply_error = 0;
    notice_on_reply = true;
    poll();
    assert(battery.qc2.phase == BATT_QC2_IDLE && !battery.qc2.high_verified);
    now = battery.qc2.verify_high_after_ms;
    wired_round(type, 4, 1, 500000, 8990000);
    assert(battery.qc2.high_verified);
    assert(battery.setting && battery.set_limits.icl_ua == 500000);

    reset_qc(profile);
    dcp_round(type, 4, 0, 0);
    complete_sdp_sets();
    dcp_round(type, 4, 1, 500000);
    poll();
    reply_error = 0;
    poll();
    respond(ACE6_USB_INPUT_LIMIT, 1000000);
    assert(!set_pending && battery.setting && battery.policy_stopped);
}

static void test_qc_revocation(unsigned profile, int type)
{
    qc_begin_boost(profile, type);
    qc_complete_voltage(9000000);
    connector.trip = true;
    wired_round(type, 4, 1, 500000, 8990000);
    assert(battery.protection.active && battery.qc2.phase == BATT_QC2_IDLE);

    qc_begin_boost(profile, type);
    qc_complete_voltage(9000000);
    mock_gauge.pack_verified = false;
    wired_round(type, 4, 1, 500000, 8990000);
    assert(battery.setting && battery.policy_stopped && battery.qc2.may_be_high);
    complete_sdp_sets();
    wired_round(type, 4, 0, 0, 8990000);
    assert(battery.qc2.phase == BATT_QC2_READ_CLAMP);
    poll();
    respond(ACE6_USB_INPUT_LIMIT, 0);
    assert(set_control == ACE6_PMIC_SET_QC_MV && set_value == 5000);
    qc_complete_voltage(9000000);
    assert(battery.qc2.low_failed && battery.policy_stopped);
}

static void test_qc_exit(unsigned profile, int type)
{
    qc_begin_boost(profile, type);
    qc_complete_voltage(9000000);
    unsigned writes = 0;
    unsigned interval = battery_qc2_quiesce();
    for (unsigned i = 0; interval && i < 30; i++) {
        if (set_pending) {
            if (writes == 0) assert(set_control == ACE6_PMIC_SET_CHARGE_ENABLED && set_value == 0);
            if (writes == 1) assert(set_control == ACE6_PMIC_SET_ICL_UA && set_value == 500000);
            if (writes == 2) assert(set_control == ACE6_PMIC_SET_QC_MV && set_value == 5000);
            writes++;
            reply_error = 0;
        } else if (pending) {
            switch (query) {
            case ACE6_USB_IN_STATUS: reply_value = 1; break;
            case ACE6_USB_TYPE: reply_value = type; break;
            case ACE6_USB_SUBTYPE: reply_value = 4; break;
            case ACE6_USB_POWER_ROLE: reply_value = ACE6_USB_NOT_REVERSE; break;
            case ACE6_USB_MOISTURE: reply_value = 0; break;
            case ACE6_USB_INPUT_LIMIT: reply_value = writes == 1 ? 2000000 : 500000; break;
            case ACE6_USB_VOLTAGE: reply_value = 5100000; break;
            default: assert(false);
            }
            reply_error = 0;
        } else {
            assert(now < battery.qc2_exit.due_ms);
            now = battery.qc2_exit.due_ms;
        }
        interval = battery_qc2_quiesce();
    }
    assert(interval == 0 && writes == 3 && !battery.qc2.may_be_high);
}

static void test_qc3_classification(void)
{
    for (int type = ACE6_USB_TYPE_HVDCP_3; type <= ACE6_USB_TYPE_HVDCP_3P5; type++) {
        assert(!ace6_wired_fixed_qc_type(type, ACE6_USB_SUBTYPE_QC, false));
        assert(ace6_wired_fixed_qc_type(type, ACE6_USB_SUBTYPE_QC, true));
        for (int subtype = -1; subtype <= 5; subtype++) {
            if (subtype == ACE6_USB_SUBTYPE_QC) continue;
            reset_qc(ACE6_BATTERY_SN28_QC3_COMPAT_POLICY);
            battery.value[ACE6_USB_TYPE] = type;
            battery.value[ACE6_USB_SUBTYPE] = subtype;
            battery_qualify_sdp(now, 1);
            assert(!battery_supported_type() && !battery.setting &&
                battery.qc2.phase == BATT_QC2_IDLE && battery.aicl_phase == BATT_AICL_IDLE);
        }
    }
    assert(!ace6_wired_fixed_qc_type(6, ACE6_USB_SUBTYPE_QC, true));
    assert(ace6_wired_fixed_qc_type(9, ACE6_USB_SUBTYPE_QC, true));
}

int main(void)
{
    uint8_t request[ACE6_BATT_BYTES];
    assert(ace6_pmic_encode_control(ACE6_PMIC_SET_QC_MV, 9000, request));
    assert(ace6_battery_word(request) == 32778 && ace6_battery_word(request + 4) == 1);
    assert(ace6_battery_word(request + 8) == 0x31 && ace6_battery_word(request + 12) == 0);
    assert(ace6_battery_word(request + 16) == 0x1a && ace6_battery_word(request + 20) == 9000);
    assert(!ace6_pmic_encode_control(ACE6_PMIC_SET_QC_MV, 12000, request));
    const unsigned qc2 = ACE6_BATTERY_SN28_QC2_POLICY;
    const unsigned qc3 = ACE6_BATTERY_SN28_QC3_COMPAT_POLICY;
    test_qc_success(qc2, 9);
    test_qc_detection(qc2);
    test_qc_failed_transitions(qc2, 9);
    test_qc_revocation(qc2, 9);
    test_qc_exit(qc2, 9);
    test_qc3_classification();
    test_qc_detection(qc3);
    test_qc_success(qc3, ACE6_USB_TYPE_HVDCP_3);
    test_qc_success(qc3, ACE6_USB_TYPE_HVDCP_3P5);
    test_qc_failed_transitions(qc3, ACE6_USB_TYPE_HVDCP_3);
    test_qc_revocation(qc3, ACE6_USB_TYPE_HVDCP_3);
    test_qc_exit(qc3, ACE6_USB_TYPE_HVDCP_3);
    puts("Fixed-voltage QC: classification, SET, detection, VBUS, AICL, protection and return passed");
    return 0;
}
