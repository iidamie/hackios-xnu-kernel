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
ufcs_start_request(void)
{
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_reply(0);
    assert(set_pending && set_control == ACE6_PMIC_UFCS_PREPARE_DPDM && set_value == 0);
    ufcs_notices = ACE6_UFCS_HANDSHAKE | ACE6_UFCS_PDO_READY; /* Before START. */
    ufcs_reply(0);
    assert(set_pending && set_control == ACE6_PMIC_UFCS_START && set_value == 1);
    assert(battery.ufcs.owns_session && battery.ufcs.notices == 0);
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
    assert(battery_poll() && set_pending && set_control == ACE6_PMIC_UFCS_PREPARE_DPDM && set_value == 0);
    ufcs_reply(0);
    assert(!battery.ufcs.owns_session && battery.ufcs.phase == BATT_UFCS_IDLE && battery.ufcs.attempted);
}

static void
test_ufcs_probe(void)
{
    ufcs_reset();
    ufcs_start_request();
    ufcs_notices = ACE6_UFCS_HANDSHAKE | ACE6_UFCS_PDO_READY;
    ufcs_reply(0);
    assert(pending && query == ACE6_UFCS_DEVICE_LOW);
    ufcs_reply(0x47822206);
    assert(pending && query == ACE6_UFCS_DEVICE_HIGH);
    ufcs_reply(0x22d90000);
    assert(pending && query == ACE6_UFCS_PDOS);
    mock_pdo = (struct ace6_ufcs_pdo){ 5000, 11000, 500, 10950, 20, 50, 2 };
    ufcs_reply(1);
    assert(pending && query == ACE6_UFCS_SOURCE_LOW);
    ufcs_reply((520 << 16) | 50);
    assert(pending && query == ACE6_UFCS_SOURCE_HIGH);
    ufcs_reply((80 << 8) | 76);
    assert(battery.ufcs.phase == BATT_UFCS_EXIT_CHECK && battery.ufcs.owns_session);
    ufcs_complete_exit();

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
    assert(battery.ufcs.phase == BATT_UFCS_CHECK_IDLE);
    now = battery.ufcs.due_ms;
    assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
    ufcs_reply(0);
    assert(!battery.ufcs.owns_session && battery.ufcs.phase == BATT_UFCS_IDLE && !set_pending);
    puts("UFCS worker: asynchronous handshake, PDO read, verified release, stale events and interruption passed");
}

int
main(void)
{
    test_ufcs_probe();
    return 0;
}
