/* SPDX-License-Identifier: MIT */
static void
ufcs_reset(void)
{
    reset_dcp();
    mode = ACE6_BATTERY_SN28_UFCS_PROBE;
    assert(battery_start());
    assert(battery.ufcs_probe && battery.cv_available && battery.dcp_policy && !battery.qc2_policy);
    battery.policy_enabled_once = true;
    ufcs_notices = 0;
    mock_pump_active = false;
    mock_pump_error = 0;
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
    ufcs_reply_preflight(0);
    assert(set_pending && set_control == ACE6_PMIC_UFCS_PREPARE_DPDM && set_value == 0);
    ufcs_notices = ACE6_UFCS_SESSION_READY; /* Before START. */
    ufcs_reply(0);
    assert(set_pending && set_control == ACE6_PMIC_UFCS_START && set_value == 1);
    assert(battery.ufcs.owns_session && battery.ufcs.notices == 0);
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
ufcs_complete_exit(void)
{
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_reply(1);
    assert(set_pending && set_control == ACE6_PMIC_UFCS_EXIT && set_value == 1);
    ufcs_reply(0);
    assert(pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_reply(1);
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
    assert(set_pending && set_control == ACE6_PMIC_UFCS_PREPARE_DPDM && set_value == 0);
    ufcs_reply(0);
    assert(!battery.ufcs.owns_session && battery.ufcs.phase == BATT_UFCS_IDLE && battery.ufcs.attempted);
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
ufcs_read_source(void)
{
    assert(pending && query == ACE6_UFCS_SOURCE_LOW);
    ufcs_reply((520 << 16) | 50);
    assert(pending && query == ACE6_UFCS_SOURCE_HIGH);
    ufcs_reply((80 << 8) | 76);
    assert(pending && query == ACE6_UFCS_ADSP_MOS);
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
    ufcs_read_source();
    ufcs_reply(0);
    assert(battery.ufcs.phase == BATT_UFCS_EXIT_CHECK && battery.ufcs.owns_session);
    ufcs_complete_exit();

    ufcs_read_pdo(0);
    assert(!pending && battery.ufcs.phase == BATT_UFCS_WAIT_EMARK);
    now = battery.ufcs.deadline_ms;
    assert(battery_poll() && !pending && battery.ufcs.phase == BATT_UFCS_WAIT_POWER);
    now = battery.ufcs.deadline_ms;
    assert(battery_poll());
    ufcs_read_source();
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
    assert(set_pending && set_control == ACE6_PMIC_UFCS_PREPARE_DPDM);
    ufcs_reply(0);
    assert(battery.ufcs.phase == BATT_UFCS_IDLE);

    ufcs_read_pdo(ACE6_UFCS_EMARK_READY);
    assert(pending && query == ACE6_UFCS_EMARK);
    ufcs_notices = ACE6_UFCS_ATTACHMENT_CHANGED | ACE6_UFCS_VENDOR_POWER_READY;
    ufcs_reply(1);
    assert(!pending && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
    ufcs_complete_exit();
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
    ufcs_complete_exit();

    ufcs_reset();
    ufcs_start_request();
    ufcs_notices = ACE6_UFCS_ATTACHMENT_CHANGED | ACE6_UFCS_HANDSHAKE | ACE6_UFCS_PDO_READY;
    notice = true;
    ufcs_reply(0);
    assert(!pending && !set_pending && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
    now = battery.ufcs.due_ms;
    ufcs_complete_exit();

    ufcs_reset();
    ufcs_start_request();
    assert(battery_quiesce() && set_pending);
    reply_error = 0;
    assert(battery_quiesce() && battery.ufcs.owns_session && !pending && !set_pending);
    now = battery.ufcs.due_ms;
    ufcs_complete_exit();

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
    assert(battery.ufcs.foreign_session && !set_pending);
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
    assert(set_control == ACE6_PMIC_UFCS_PREPARE_DPDM);
    ufcs_reply(0);
    assert(battery.ufcs.phase == BATT_UFCS_IDLE && !battery.ufcs.owns_session);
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
    for (unsigned i = 0; i < 3; ++i) {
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
        if (i == 1) {
            assert(set_pending && !ace6_adsp_battery_client.release());
            ufcs_notices = ACE6_UFCS_ATTACHMENT_CHANGED;
            ufcs_reply(0); /* Attachment changed while the SET was in flight. */
        }
        assert(set_pending == (i == 2));
        assert(!ace6_adsp_battery_client.release());
    }
    ufcs_reply(0);
    assert(ace6_adsp_battery_client.release());
    puts("UFCS exit: unknown preflight, invalid VBUS, attachment races and safe handoff passed");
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

int
main(void)
{
    test_ufcs_capabilities();
    test_ufcs_probe();
    test_ufcs_pump_interlocks();
    test_ufcs_exit_interlocks();
    test_ufcs_source_ceiling();
    test_ufcs_mos_vote();
    return 0;
}
