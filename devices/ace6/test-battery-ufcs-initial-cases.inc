/* SPDX-License-Identifier: MIT */

static void
ufcs_initial_ready(unsigned profile, uint32_t cable_limit_ma, enum ace6_ufcs_verdict verdict, bool early_power_ready)
{
    const unsigned ready = ACE6_UFCS_EMARK_READY | ACE6_UFCS_VENDOR_POWER_READY |
        ACE6_UFCS_PDO_READY | (early_power_ready ? ACE6_UFCS_POWER_READY : 0);
    mock_buck_control = 0;
    mock_buck_error = 0;
    ufcs_auth_start_mode(ready, 0x22d90000, profile);
    assert(battery.ufcs_initial_pdo);
    ufcs_auth_verify();
    ufcs_reply(verdict);
    if (verdict != ACE6_UFCS_VERIFIED) return;
    assert(pending && query == ACE6_UFCS_EMARK);
    mock_ufcs_word = UINT64_C(2) << 40 | UINT64_C(7) << 32 | UINT64_C(1100) << 16 | (cable_limit_ma / 10);
    ufcs_reply(1);
    assert(pending && query == ACE6_UFCS_POWER_INFO);
    mock_ufcs_word = UINT64_C(1) << 35 | UINT64_C(1100) << 16 | 1095;
    ufcs_reply(1);
    assert(pending && query == ACE6_UFCS_PDOS);
    const unsigned max_mv = profile == ACE6_BATTERY_SN28_UFCS_BYPASS_PROBE ? 11000 : 5000;
    mock_pdo = (struct ace6_ufcs_pdo){ 3300, max_mv, 500, 6000, 20, 50, 1 };
    ufcs_reply(1);
    ufcs_read_probe_vbus();
    ufcs_reply(0);
    assert(!set_pending && !battery.ufcs.owns_pump);
}

static void
test_ufcs_initial_pdo(void)
{
    enum { OK, LATE_READY, NO_READY, DENIED, CABLE, WATER, BUCK_UNAVAILABLE,
        SUSPEND_NOT_SET, SUSPEND_READ_ERROR, SUSPEND_REFRESH, SUSPEND_LOST,
        ICL_TIMEOUT, SET_REJECT, TEMPERATURE, ROLE_CHANGE,
        UNPLUG, REPLACED, RETURN, MISSING_SOURCE, EXCESS_SOURCE, INVALID_VBUS, PUMP_ACTIVE,
        SOURCE_REFRESH_LOW, SOURCE_REFRESH_HIGH, SOURCE_ROLE_CHANGE, SOURCE_REATTACH,
        SOURCE_CHANNEL_LOST, SOURCE_NO_HIGH, SOURCE_REJECT_HIGH, SOURCE_STALE_HIGH, SOURCE_LOST_SUSPEND,
        VERIFY_REFRESH_VBUS, VERIFY_REFRESH_MOS, VERIFY_REFRESH_EXPIRED, VERIFY_SOURCE_EXPIRED };
    for (unsigned scenario = OK; scenario <= VERIFY_SOURCE_EXPIRED; scenario++) {
        ufcs_initial_ready(ACE6_BATTERY_SN28_UFCS_INITIAL_PDO, scenario == CABLE ? 700 : 12000,
            scenario == DENIED ? ACE6_UFCS_DENIED : ACE6_UFCS_VERIFIED,
            scenario != LATE_READY && scenario != NO_READY);
        if (scenario == DENIED || scenario == CABLE) {
            assert(battery.ufcs.phase == BATT_UFCS_EXIT_CHECK && !battery.ufcs.buck_suspend_queued);
            continue;
        }
        assert(pending && query == ACE6_USB_MOISTURE);
        if (scenario == BUCK_UNAVAILABLE) mock_buck_error = ENODEV;
        ufcs_reply(scenario == WATER);
        if (scenario == WATER || scenario == BUCK_UNAVAILABLE) {
            assert(battery.ufcs.phase == BATT_UFCS_EXIT_CHECK && !battery.ufcs.buck_suspend_queued);
            continue;
        }
        assert(set_pending && set_control == ACE6_PMIC_SET_ICL_UA && set_value == 0);
        assert(battery.ufcs.buck_suspend_queued);
        if (scenario == ICL_TIMEOUT) {
            now = battery.ufcs.deadline_ms;
            assert(battery_poll() && !set_pending && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
            ufcs_complete_exit(true);
            assert(battery.policy_stopped);
            continue;
        }
        if (scenario != SUSPEND_NOT_SET) mock_buck_control = ACE6_BUCK_USB_SUSPEND;
        if (scenario == SUSPEND_READ_ERROR) mock_buck_error = EIO;
        if (scenario == SUSPEND_REFRESH) ufcs_refresh = ACE6_UFCS_REFRESH_INPUT;
        ufcs_reply(0);
        if (scenario == LATE_READY || scenario == NO_READY) {
            assert(!pending && !set_pending && battery.ufcs.phase == BATT_UFCS_WAIT_PDO_POWER);
            assert(battery_poll() && !set_pending);
            if (scenario == NO_READY) {
                now = battery.ufcs.deadline_ms;
                assert(battery_poll() && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK && !set_pending);
                ufcs_complete_exit(true);
                assert(battery.policy_stopped);
                continue;
            }
            ufcs_notices |= ACE6_UFCS_POWER_READY;
            assert(battery_poll());
        }
        if (scenario == SUSPEND_REFRESH) {
            assert(!set_pending && pending && query == ACE6_USB_IN_STATUS);
            mock_buck_control = 0;
            ufcs_reply(1);
        }
        if (scenario == SUSPEND_NOT_SET || scenario == SUSPEND_READ_ERROR || scenario == SUSPEND_REFRESH) {
            assert(battery.ufcs.phase == BATT_UFCS_EXIT_CHECK && !set_pending);
            ufcs_complete_exit(true);
            assert(battery.policy_stopped);
            continue;
        }
        assert(set_pending && set_control == ACE6_PMIC_UFCS_PDO_MV && set_value == 5000);
        if (scenario == SUSPEND_LOST) {
            mock_buck_control = 0;
            assert(battery_poll() && set_pending && battery.ufcs.pdo.cancelled);
            assert(set_control == ACE6_PMIC_UFCS_PDO_MV);
            mock_buck_control = ACE6_BUCK_USB_SUSPEND;
            ufcs_reply(0);
            assert(!set_pending && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
            ufcs_complete_exit(true);
            assert(battery.policy_stopped);
            continue;
        }
        if (scenario == ROLE_CHANGE || scenario == UNPLUG) {
            ufcs_refresh = scenario == ROLE_CHANGE ? ACE6_UFCS_REFRESH_ROLE : ACE6_UFCS_REFRESH_INPUT;
            ufcs_reply(0);
            assert(!pending && !set_pending);
            assert(battery_poll() && pending && query == (scenario == ROLE_CHANGE ? ACE6_USB_POWER_ROLE : ACE6_USB_IN_STATUS));
            ufcs_reply(scenario == ROLE_CHANGE ? ACE6_USB_REVERSE : 0);
            assert(!set_pending && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
            continue;
        }
        if (scenario == REPLACED) {
            ufcs_replace_channel();
            assert(!set_pending && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
            ufcs_complete_exit(false);
            assert(battery.policy_stopped);
            continue;
        }
        if (scenario == TEMPERATURE || scenario == RETURN || scenario == SET_REJECT) {
            if (scenario == TEMPERATURE) mock_btb.usb_mc = ACE6_UFCS_BTB_LIMIT_MC;
            if (scenario == RETURN) assert(battery_quiesce() && set_pending);
            reply_error = scenario == SET_REJECT ? EPROTO : 0;
            assert(battery_poll() && !set_pending && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
            ufcs_complete_exit(true);
            assert(battery.policy_stopped);
            continue;
        }
        ufcs_reply(0);
        assert(set_pending && set_control == ACE6_PMIC_UFCS_PDO_MA && set_value == 800);
        ufcs_reply(0);
        assert(!pending && !set_pending && battery.ufcs.phase == BATT_UFCS_PDO_SOURCE_LOW);
        uint64_t source_deadline = battery.ufcs.deadline_ms;
        assert(source_deadline == now + ACE6_UFCS_MONITOR_MS);
        assert(battery_poll() && pending && query == ACE6_UFCS_SOURCE_LOW);
        if (scenario == SOURCE_REFRESH_LOW) ufcs_refresh = ACE6_UFCS_REFRESH_INPUT;
        ufcs_reply(scenario == MISSING_SOURCE ? 0 : (500 << 16) | (scenario == EXCESS_SOURCE ? 81 : 25));
        if (scenario == SOURCE_REFRESH_LOW) {
            assert(pending && query == ACE6_USB_IN_STATUS && !battery.ufcs.source_low);
            ufcs_reply(1);
            assert(pending && query == ACE6_UFCS_SOURCE_LOW);
            ufcs_reply((500 << 16) | 25);
        }
        assert(pending && query == ACE6_UFCS_SOURCE_HIGH);
        assert(battery.ufcs.deadline_ms == source_deadline);
        if (scenario == SOURCE_REFRESH_HIGH) ufcs_refresh = ACE6_UFCS_REFRESH_INPUT;
        if (scenario == SOURCE_ROLE_CHANGE) ufcs_refresh = ACE6_UFCS_REFRESH_ROLE;
        if (scenario == SOURCE_REATTACH) ufcs_notices = ACE6_UFCS_ATTACHMENT_CHANGED;
        if (scenario == SOURCE_LOST_SUSPEND) mock_buck_control = 0;
        if (scenario == SOURCE_NO_HIGH || scenario == SOURCE_STALE_HIGH) {
            now = source_deadline - 1;
            mock_btb.started_ms = mock_btb.sampled_ms = now;
            reply_error = EAGAIN;
            assert(battery_poll() && pending && query == ACE6_UFCS_SOURCE_HIGH);
            if (scenario == SOURCE_NO_HIGH) {
                now++;
                assert(battery_poll() && !pending);
            } else ufcs_reply(80 | (85 << 8));
        } else if (scenario == SOURCE_CHANNEL_LOST) ufcs_replace_channel();
        else if (scenario == SOURCE_REJECT_HIGH) {
            reply_error = EPROTO;
            assert(battery_poll() && !pending);
        } else ufcs_reply(80 | (85 << 8));
        if (scenario == SOURCE_REFRESH_HIGH || scenario == SOURCE_ROLE_CHANGE) {
            assert(pending && !battery.ufcs.source_low && battery.ufcs.deadline_ms == source_deadline);
            assert(query == (scenario == SOURCE_REFRESH_HIGH ? ACE6_USB_IN_STATUS : ACE6_USB_POWER_ROLE));
            if (scenario == SOURCE_ROLE_CHANGE) ufcs_reply(ACE6_USB_REVERSE);
            else {
                ufcs_reply(1);
                assert(pending && query == ACE6_UFCS_SOURCE_LOW);
                ufcs_reply((501 << 16) | 26);
                assert(pending && query == ACE6_UFCS_SOURCE_HIGH);
                ufcs_reply(81 | (86 << 8));
            }
        }
        if ((scenario < SOURCE_REFRESH_LOW && scenario != MISSING_SOURCE && scenario != EXCESS_SOURCE) ||
            scenario == SOURCE_REFRESH_LOW || scenario == SOURCE_REFRESH_HIGH ||
            scenario >= VERIFY_REFRESH_VBUS) {
            assert(pending && query == ACE6_USB_VOLTAGE);
            if (scenario == VERIFY_REFRESH_VBUS) {
                ufcs_refresh = ACE6_UFCS_REFRESH_INPUT;
                ufcs_reply(4950000);
            } else ufcs_reply(scenario == INVALID_VBUS ? 9000000 : 4950000);
            if (scenario != INVALID_VBUS) {
                if (scenario != VERIFY_REFRESH_VBUS) {
                    assert(pending && query == ACE6_UFCS_ADSP_MOS);
                    if (scenario == VERIFY_REFRESH_MOS || scenario == VERIFY_REFRESH_EXPIRED)
                        ufcs_refresh = ACE6_UFCS_REFRESH_INPUT;
                    if (scenario == VERIFY_SOURCE_EXPIRED) {
                        now = battery.ufcs.source_started_ms + ACE6_UFCS_MONITOR_MS + 1;
                        mock_btb.started_ms = mock_btb.sampled_ms = now;
                    }
                    ufcs_reply(scenario == PUMP_ACTIVE ? 1 : 0);
                }
                if (scenario >= VERIFY_REFRESH_VBUS && scenario <= VERIFY_REFRESH_EXPIRED) {
                    assert(pending && query == ACE6_USB_IN_STATUS && !battery.ufcs.source.mv);
                    assert(battery.ufcs.deadline_ms == source_deadline);
                    if (scenario == VERIFY_REFRESH_EXPIRED) {
                        now = source_deadline;
                        mock_btb.started_ms = mock_btb.sampled_ms = now;
                    }
                    ufcs_reply(1);
                    if (scenario != VERIFY_REFRESH_EXPIRED) {
                        assert(pending && query == ACE6_UFCS_SOURCE_LOW);
                        ufcs_reply((501 << 16) | 26);
                        assert(pending && query == ACE6_UFCS_SOURCE_HIGH);
                        ufcs_reply(81 | (86 << 8));
                        assert(pending && query == ACE6_USB_VOLTAGE);
                        ufcs_reply(4950000);
                        assert(pending && query == ACE6_UFCS_ADSP_MOS);
                        ufcs_reply(0);
                    }
                }
            }
        }
        assert(!pending && !set_pending && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
        assert(!battery.ufcs.source_low);
        ufcs_complete_exit(scenario != SOURCE_REATTACH && scenario != SOURCE_CHANNEL_LOST);
        assert(battery.policy_stopped && !battery.ufcs.buck_suspend_queued);
        assert(!mock_pump_active && !mock_watchdog_armed);
        if (scenario == OK) {
            wired_round(ACE6_USB_TYPE_BRICK_ID, 0, 1, 0, 4950000);
            assert(battery.setting && !battery.set_update && battery.aicl_phase == BATT_AICL_IDLE);
        }
    }
    puts("UFCS initial PDO: PMIH010X suspend, readiness, ordered SETs, source pair freshness and verified handoff passed");
}

static void
ufcs_reply_bypass_source(unsigned mv)
{
    assert(pending && query == ACE6_UFCS_SOURCE_LOW);
    ufcs_reply((mv / 10) << 16); /* Zero IBUS is valid with both pumps off. */
    assert(pending && query == ACE6_UFCS_SOURCE_HIGH && !battery.ufcs.source.mv);
    ufcs_reply(80 | (85 << 8));
    assert(pending && query == ACE6_USB_VOLTAGE);
    assert(battery.ufcs.source.mv == mv && !battery.ufcs.source.ma &&
        battery.ufcs.source.connector_c == 30 && battery.ufcs.source.adapter_c == 35);
}

static void
test_ufcs_bypass_probe(void)
{
    static const uint32_t request_mv[] = { 5000, 7000, 8000, 8100, 8200 };
    static const int32_t readback_uv[] = { 4984000, 6998000, 7993000, 8098000, 8206000 };
    enum { PASS, NO_READY, PARTIAL_ACK, SUSPEND_LOST, STALE_VBUS, STALLED_RAIL, NEW_CHANNEL, HOT, HIGH_EXIT,
        SOURCE_REFRESH, SOURCE_TIMEOUT, HIGH_SOURCE, AGED_SOURCE };
    for (unsigned scenario = PASS; scenario <= AGED_SOURCE; scenario++) {
        ufcs_initial_ready(ACE6_BATTERY_SN28_UFCS_BYPASS_PROBE, 12000, ACE6_UFCS_VERIFIED, true);
        mock_gauge.cell_max_mv = 3887;
        assert(battery.ufcs_bypass_probe && pending && query == ACE6_USB_MOISTURE);
        ufcs_reply(0);
        assert(set_pending && set_control == ACE6_PMIC_SET_ICL_UA && set_value == 0);
        mock_buck_control = ACE6_BUCK_USB_SUSPEND;
        ufcs_reply(0);
        for (unsigned i = 0; i < sizeof(request_mv) / sizeof(request_mv[0]); i++) {
            mock_btb.started_ms = mock_btb.sampled_ms = now;
            if (i) {
                assert(!pending && !set_pending && battery.ufcs.pdo.phase == UFCS_PDO_WAIT_READY);
                assert(battery_poll() && !pending && !set_pending);
                if (scenario == NO_READY) {
                    now = battery.ufcs.pdo.send_deadline / 1000;
                    assert(battery_poll() && !pending && !set_pending);
                    break;
                }
                ufcs_notices |= ACE6_UFCS_POWER_READY;
                assert(battery_poll());
            }
            assert(set_pending && set_control == ACE6_PMIC_UFCS_PDO_MV && set_value == request_mv[i]);
            ufcs_reply(0);
            assert(set_pending && set_control == ACE6_PMIC_UFCS_PDO_MA && set_value == 800);
            if (i && scenario == PARTIAL_ACK) {
                reply_error = EPROTO;
                assert(battery_poll() && !set_pending);
                break;
            }
            if (i && scenario == SUSPEND_LOST) {
                mock_buck_control = 0;
                assert(battery_poll() && set_pending && battery.ufcs.pdo.cancelled);
                ufcs_reply(0);
                break;
            }
            if (i && scenario == NEW_CHANNEL) {
                ufcs_replace_channel();
                break;
            }
            if (i && scenario == HOT) {
                mock_btb.mos_mc = ACE6_UFCS_BTB_LIMIT_MC;
                ufcs_reply(0);
                break;
            }
            ufcs_reply(0);
            assert(battery.ufcs.phase == BATT_UFCS_PDO_SOURCE_LOW && !pending && !set_pending);
            assert(battery.ufcs.due_ms == now + UFCS_ADSP_PDO_SETTLE_MS);
            now = battery.ufcs.due_ms - 1;
            assert(battery_poll() && !pending && !set_pending);
            ++now;
            assert(battery_poll() && pending && query == ACE6_UFCS_SOURCE_LOW);
            if (i == 1 && scenario == HIGH_SOURCE) {
                ufcs_reply(1200 << 16);
                assert(pending && query == ACE6_UFCS_SOURCE_HIGH);
                ufcs_reply(80 | (85 << 8));
                break;
            }
            if (i == 1 && (scenario == SOURCE_REFRESH || scenario == SOURCE_TIMEOUT)) {
                uint64_t source_deadline = battery.ufcs.deadline_ms;
                ufcs_reply(690 << 16);
                assert(pending && query == ACE6_UFCS_SOURCE_HIGH);
                ufcs_refresh = ACE6_UFCS_REFRESH_INPUT;
                ufcs_reply(70 | (75 << 8));
                assert(pending && query == ACE6_USB_IN_STATUS && !battery.ufcs.source_low);
                if (scenario == SOURCE_TIMEOUT) now = source_deadline;
                ufcs_reply(1);
                if (scenario == SOURCE_TIMEOUT) break;
                assert(battery.ufcs.deadline_ms == source_deadline);
            }
            ufcs_reply_bypass_source(request_mv[i]);
            if (i && scenario == STALLED_RAIL) {
                ufcs_reply(readback_uv[i - 1]);
                break;
            }
            ufcs_reply(readback_uv[i]);
            assert(pending && query == ACE6_UFCS_ADSP_MOS);
            if (i && scenario == STALE_VBUS) {
                ufcs_refresh = ACE6_UFCS_REFRESH_INPUT;
                ufcs_reply(0);
                assert(pending && query == ACE6_USB_IN_STATUS && !set_pending);
                assert(!battery.ufcs.source.mv);
                ufcs_reply(1);
                ufcs_reply_bypass_source(request_mv[i]);
                ufcs_reply(readback_uv[i]);
                assert(pending && query == ACE6_UFCS_ADSP_MOS);
            }
            if (i == 1 && scenario == AGED_SOURCE) {
                now = battery.ufcs.source_started_ms + ACE6_UFCS_MONITOR_MS + 1;
                mock_btb.started_ms = mock_btb.sampled_ms = now;
                ufcs_reply(0);
                assert(!set_pending && !battery.ufcs.source.mv);
                assert(battery_poll());
                ufcs_reply_bypass_source(request_mv[i]);
                ufcs_reply(readback_uv[i]);
            }
            ufcs_reply(0);
        }
        assert(!pending && !set_pending && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
        assert(!battery.ufcs.source.mv && !battery.ufcs.source_started_ms);
        assert(!battery.ufcs.owns_pump && !mock_pump_active && !mock_watchdog_armed);
        if (scenario == HIGH_EXIT) {
            assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
            ufcs_reply(0);
            now = battery.ufcs.due_ms;
            assert(battery_poll() && pending && query == ACE6_UFCS_ADSP_MOS);
            ufcs_reply(0);
            ufcs_reply_exit_input(1, 8206000);
            assert(battery.ufcs.phase == BATT_UFCS_EXIT_CHECK && battery.ufcs.owns_session &&
                battery.ufcs.buck_suspend_queued && !set_pending);
            now = battery.ufcs.due_ms;
        }
        ufcs_complete_exit(scenario != NEW_CHANNEL);
        assert(battery.policy_stopped && !battery.ufcs.buck_suspend_queued);
    }
    assert(!mock_gauge_request);
    puts("UFCS BYPASS probe: fresh ready per pair, settled VBUS, interlocks, and verified 5 V handoff passed");
}

static void
test_ufcs_bypass_before_voltage_write(void)
{
    enum { OLD_SOURCE, OLD_GAUGE, PORT_REFRESH, REQUALIFIED, TIMEOUT, DETACH, RETURN, LOST_GAUGE, NEW_TARGET };
    for (unsigned scenario = OLD_SOURCE; scenario <= NEW_TARGET; scenario++) {
        now += 1000;
        ufcs_initial_ready(ACE6_BATTERY_SN28_UFCS_BYPASS_PROBE, 12000, ACE6_UFCS_VERIFIED, true);
        mock_gauge.cell_max_mv = 3887;
        ufcs_reply(0);
        mock_buck_control = ACE6_BUCK_USB_SUSPEND;
        ufcs_reply(0);
        assert(set_pending && set_control == ACE6_PMIC_UFCS_PDO_MV && set_value == 5000);
        ufcs_reply(0);
        ufcs_reply(0);
        now = battery.ufcs.due_ms;
        assert(battery_poll());
        ufcs_reply_bypass_source(4980);
        ufcs_reply(4984000);
        if (scenario == OLD_GAUGE) mock_ufcs_gauge_age_ms = 950;
        assert(pending && query == ACE6_UFCS_ADSP_MOS);
        ufcs_reply(0);
        mock_ufcs_gauge_age_ms = 0;
        assert(!set_pending && !pending && battery.ufcs.pdo.phase == UFCS_PDO_WAIT_READY);
        assert(battery.ufcs.pdo.acknowledged.mv == 5000 && !battery.ufcs.last_pdo_mv);
        const uint64_t ready_deadline = battery.ufcs.pdo.send_deadline;
        if (scenario == OLD_GAUGE) assert(battery.ufcs.pdo_valid_through_ms == now + 50);
        ufcs_notices |= ACE6_UFCS_POWER_READY;
        if (scenario == PORT_REFRESH) {
            ufcs_refresh = ACE6_UFCS_REFRESH_INPUT;
            assert(battery_poll() && pending && query == ACE6_USB_IN_STATUS && !set_pending);
            ufcs_reply(1);
        } else if (scenario == REQUALIFIED) {
            ++mock_ufcs_epoch.input;
            assert(battery_poll() && !set_pending && !pending);
        } else if (scenario == LOST_GAUGE || scenario == NEW_TARGET) {
            assert(now < battery.ufcs.pdo_valid_through_ms);
            if (scenario == LOST_GAUGE) mock_gauge_pending = true;
            else mock_gauge.cell_max_mv = 3100;
            assert(battery_poll() && !set_pending && !pending);
        } else {
            now = battery.ufcs.pdo_valid_through_ms + 1;
            mock_btb.started_ms = mock_btb.sampled_ms = now;
            assert(battery_poll() && !set_pending && !pending);
        }
        assert(battery.ufcs.pdo.refresh_needed && battery.ufcs.pdo.send_deadline == ready_deadline);
        assert(battery.ufcs.phase == BATT_UFCS_PDO_SOURCE_LOW && !battery.ufcs.source.mv);
        assert(!battery.ufcs.last_pdo_mv);
        if (scenario == RETURN) {
            assert(battery_quiesce());
        } else {
            if (!pending) assert(battery_poll());
            assert(pending && query == ACE6_UFCS_SOURCE_LOW && !set_pending);
            if (scenario == DETACH) {
                ufcs_reply(498 << 16);
                assert(pending && query == ACE6_UFCS_SOURCE_HIGH);
                ufcs_notices |= ACE6_UFCS_ATTACHMENT_CHANGED;
                ufcs_reply(80 | (85 << 8));
            } else if (scenario == TIMEOUT) {
                now = ready_deadline / 1000;
                mock_btb.started_ms = mock_btb.sampled_ms = now;
                ufcs_reply(498 << 16);
            } else {
                ufcs_reply_bypass_source(4990);
                ufcs_reply(4988000);
                assert(pending && query == ACE6_UFCS_ADSP_MOS);
                ufcs_reply(0);
                if (scenario == LOST_GAUGE) {
                    assert(battery.ufcs.phase == BATT_UFCS_BYPASS_WAIT_GAUGE && !set_pending);
                    mock_gauge_pending = false;
                    assert(battery_poll() && !pending && !set_pending);
                    assert(battery_poll() && pending && query == ACE6_UFCS_SOURCE_LOW);
                    ufcs_reply_bypass_source(4990);
                    ufcs_reply(4988000);
                    assert(pending && query == ACE6_UFCS_ADSP_MOS);
                    ufcs_reply(0);
                }
                assert(!set_pending && !pending && battery.ufcs.pdo.send_deadline == ready_deadline);
                assert(!battery.ufcs.pdo.refresh_needed && battery.ufcs.pdo.acknowledged.mv == 5000);
                uint32_t expected_mv = scenario == NEW_TARGET ? 6000 : 7000;
                assert(battery_poll() && set_pending && set_control == ACE6_PMIC_UFCS_PDO_MV && set_value == expected_mv);
                assert(battery.ufcs.last_pdo_mv == 5000 && battery.ufcs.last_pdo_vbus_uv == 4988000);
                assert(battery_quiesce() && set_pending);
                ufcs_reply(0);
            }
        }
        assert(!set_pending && !pending && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
        assert(!mock_gauge_request && !battery.ufcs.pdo_valid_through_ms && !battery.ufcs.source.mv);
        ufcs_complete_exit(scenario != DETACH);
    }
    puts("UFCS BYPASS: pre-SET source renewal, new gauge invalidation/retargeting, original deadline and detach passed");
}

static void
test_ufcs_bypass_after_voltage_write(void)
{
    enum { EXPIRED, PORT_CHANGED, LOST_GAUGE, NEW_TARGET };
    for (unsigned scenario = EXPIRED; scenario <= NEW_TARGET; scenario++) {
        now += 1000;
        ufcs_initial_ready(ACE6_BATTERY_SN28_UFCS_BYPASS_PROBE, 12000, ACE6_UFCS_VERIFIED, true);
        mock_gauge.cell_max_mv = 3887;
        ufcs_reply(0);
        mock_buck_control = ACE6_BUCK_USB_SUSPEND;
        ufcs_reply(0);
        ufcs_reply(0);
        ufcs_reply(0);
        now = battery.ufcs.due_ms;
        assert(battery_poll());
        ufcs_reply_bypass_source(4980);
        ufcs_reply(4984000);
        assert(pending && query == ACE6_UFCS_ADSP_MOS);
        ufcs_reply(0);
        ufcs_notices |= ACE6_UFCS_POWER_READY;
        assert(battery_poll() && set_pending && set_control == ACE6_PMIC_UFCS_PDO_MV && set_value == 7000);
        if (scenario == PORT_CHANGED) {
            ufcs_refresh = ACE6_UFCS_REFRESH_INPUT;
        } else if (scenario == LOST_GAUGE || scenario == NEW_TARGET) {
            assert(now < battery.ufcs.pdo_valid_through_ms);
            if (scenario == LOST_GAUGE) mock_gauge_pending = true;
            else mock_gauge.cell_max_mv = 3100;
            assert(battery_poll() && battery.ufcs.pdo.cancelled);
        } else {
            now = battery.ufcs.pdo_valid_through_ms + 1;
            mock_btb.started_ms = mock_btb.sampled_ms = now;
        }
        assert(set_pending && !pending);
        ufcs_reply(0);
        mock_gauge_pending = false;
        assert(!set_pending && !pending && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
        assert(!mock_gauge_request && battery.ufcs.buck_suspend_queued && !battery.ufcs.owns_pump);
        assert(battery_poll() && pending && query == ACE6_BATT_UFCS_RUNNING);
        ufcs_reply(1);
        if (scenario == PORT_CHANGED) {
            assert(pending && query == ACE6_USB_IN_STATUS && !set_pending);
            ufcs_reply(1);
        }
        assert(set_pending && set_control == ACE6_PMIC_UFCS_EXIT);
        ufcs_reply(0);
        assert(pending && query == ACE6_BATT_UFCS_RUNNING);
        ufcs_reply(0);
        now = battery.ufcs.due_ms;
        assert(battery_poll() && pending && query == ACE6_UFCS_ADSP_MOS);
        ufcs_reply(0);
        ufcs_reply_exit_input(1, 5000000);
        assert(!pending && !set_pending && battery.ufcs.phase == BATT_UFCS_IDLE && !battery.ufcs.owns_session);
        assert(battery.policy_stopped && !battery.ufcs.buck_suspend_queued);
    }
    puts("UFCS BYPASS: partial PDOs exit through verified 5 V handoff after expiry, port or gauge changes");
}

static void
test_ufcs_bypass_gauge(void)
{
    enum { DELAYED, TIMEOUT, PORT_REFRESH, PORT_TIMEOUT, RETURN, DISCONNECT, UNAVAILABLE, WORKER_STOP };
    for (unsigned scenario = DELAYED; scenario <= WORKER_STOP; scenario++) {
        assert(!mock_gauge_request);
        mock_gauge_unavailable = scenario == UNAVAILABLE;
        mock_gauge_pending = true;
        ufcs_initial_ready(ACE6_BATTERY_SN28_UFCS_BYPASS_PROBE, 12000, ACE6_UFCS_VERIFIED, true);
        assert(!mock_gauge_request);
        ufcs_reply(0);
        mock_buck_control = ACE6_BUCK_USB_SUSPEND;
        ufcs_reply(0);
        if (scenario == UNAVAILABLE) {
            assert(!mock_gauge_request && !set_pending && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
            ufcs_complete_exit(true);
            continue;
        }

        assert(mock_gauge_request && mock_gauge_request == battery.ufcs.gauge_request);
        assert(set_pending && set_control == ACE6_PMIC_UFCS_PDO_MV && set_value == 5000);
        ufcs_reply(0);
        assert(set_pending && set_control == ACE6_PMIC_UFCS_PDO_MA && set_value == 800);
        ufcs_reply(0);
        now = battery.ufcs.due_ms;
        assert(battery_poll());
        ufcs_reply_bypass_source(4980);
        ufcs_reply(4984000);
        assert(pending && query == ACE6_UFCS_ADSP_MOS);
        ufcs_reply(0);
        assert(battery.ufcs.phase == BATT_UFCS_BYPASS_WAIT_GAUGE && !pending && !set_pending);
        assert(battery_poll() && battery.ufcs.phase == BATT_UFCS_BYPASS_WAIT_GAUGE);
        if (scenario == WORKER_STOP) {
            battery_stop();
            assert(!mock_gauge_request && !battery.ufcs.gauge_request && !set_pending);
            continue;
        }
        uint64_t gauge_deadline = battery.ufcs.gauge_deadline_ms;
        if (scenario == PORT_REFRESH || scenario == PORT_TIMEOUT) {
            ufcs_refresh |= ACE6_UFCS_REFRESH_INPUT;
            assert(battery_poll() && pending && query == ACE6_USB_IN_STATUS);
            ufcs_reply(1);
            assert(!pending && !set_pending && battery.ufcs.phase == BATT_UFCS_BYPASS_WAIT_GAUGE);
            assert(battery.ufcs.gauge_deadline_ms == gauge_deadline);
        }
        if (scenario == TIMEOUT || scenario == PORT_TIMEOUT) {
            now = gauge_deadline;
            mock_btb.started_ms = mock_btb.sampled_ms = now;
            assert(battery_poll());
        } else if (scenario == DISCONNECT) {
            ufcs_notices |= ACE6_UFCS_ATTACHMENT_CHANGED;
            assert(battery_poll());
        } else {
            if (scenario == DELAYED || scenario == PORT_REFRESH) {
                mock_gauge_pending = false;
                assert(battery_poll() && battery.ufcs.phase == BATT_UFCS_PDO_SOURCE_LOW);
                assert(!pending && !set_pending && battery.ufcs.gauge_deadline_ms == gauge_deadline);
                assert(battery_poll());
                ufcs_reply_bypass_source(4980);
                ufcs_reply(4984000);
                assert(pending && query == ACE6_UFCS_ADSP_MOS);
                ufcs_reply(0);
                assert(battery.ufcs.phase == BATT_UFCS_PDO_REQUEST && mock_gauge_request);
                assert(!battery.ufcs.gauge_deadline_ms);
            }
            assert(battery_quiesce());
        }
        assert(!pending && !set_pending && battery.ufcs.phase == BATT_UFCS_EXIT_CHECK);
        assert(!mock_gauge_request && !battery.ufcs.gauge_request && !mock_pump_active);
        assert(!battery.ufcs.gauge_deadline_ms);
        ufcs_complete_exit(scenario != DISCONNECT);
    }
    mock_gauge_pending = mock_gauge_unavailable = false;
    puts("UFCS BYPASS gauge: session acquisition, input recheck, timeout, disconnect and return release passed");
}
