/* SPDX-License-Identifier: MIT */

static void
ufcs_pump_preflight(void)
{
    const unsigned requests[] = { 5000, 7000, 8000, 8100, 8200 };
    const int32_t rails[] = { 4984000, 6998000, 7993000, 8098000, 8206000 };
    ufcs_initial_ready(ACE6_BATTERY_SN28_UFCS_PUMP_PROBE, 12000, ACE6_UFCS_VERIFIED, true);
    assert(battery.ufcs_pump_probe && pending && query == ACE6_USB_MOISTURE);
    mock_gauge.cell_max_mv = 3887;
    mock_gauge.cell_min_mv = 3880;
    mock_gauge.current_ua = 710000;
    ufcs_reply(0);
    assert(set_pending && set_control == ACE6_PMIC_SET_ICL_UA && !set_value);
    mock_buck_control = ACE6_BUCK_USB_SUSPEND;
    ufcs_reply(0);
    for (unsigned i = 0; i < sizeof(requests) / sizeof(requests[0]); i++) {
        if (i) {
            ufcs_notices |= ACE6_UFCS_POWER_READY;
            assert(battery_poll());
        }
        assert(set_pending && set_control == ACE6_PMIC_UFCS_PDO_MV && set_value == requests[i]);
        ufcs_reply(0);
        assert(set_pending && set_control == ACE6_PMIC_UFCS_PDO_MA && set_value == 800);
        ufcs_reply(0);
        now = battery.ufcs.due_ms;
        mock_btb.started_ms = mock_btb.sampled_ms = now;
        assert(battery_poll());
        ufcs_reply_bypass_source(requests[i]);
        ufcs_reply(rails[i]);
        assert(pending && query == ACE6_UFCS_ADSP_MOS);
        if (i + 1 == sizeof(requests) / sizeof(requests[0])) break;
        ufcs_reply(0);
    }
    assert(!mock_pump_start_attempts && !battery.ufcs.owns_pump);
}

static void
ufcs_pump_sample_begin(void)
{
    now = battery.ufcs.due_ms;
    mock_btb.started_ms = mock_btb.sampled_ms = now;
    assert(battery_poll() && pending && query == ACE6_UFCS_SOURCE_LOW && !set_pending);
}

static void
ufcs_pump_reply_source(unsigned mv, unsigned ma)
{
    assert(pending && query == ACE6_UFCS_SOURCE_LOW);
    ufcs_reply((mv / 10) << 16 | (ma / 10));
    assert(pending && query == ACE6_UFCS_SOURCE_HIGH && !set_pending);
    ufcs_reply(80 | (85 << 8));
}

static void
test_ufcs_loaded_probe(void)
{
    enum { COMPLETE, ENTRY_TEMP, ENTRY_REVOKED, DENIED, GAUGE_LOST, HOT,
        BUCK_LOST, ADSP_MOS, PHYSICAL_MOS, LOW_RAIL, OVERSHOOT, OVER_CURRENT, MISSING_REPLY,
        REPLACEMENT, SHUTDOWN_RETRY, CONNECTOR_TRIP };
    for (unsigned scenario = COMPLETE; scenario <= CONNECTOR_TRIP; scenario++) {
        if (scenario == DENIED) {
            ufcs_initial_ready(ACE6_BATTERY_SN28_UFCS_PUMP_PROBE, 12000, ACE6_UFCS_DENIED, true);
            assert(!mock_pump_start_attempts && !mock_pump_active);
            ufcs_complete_exit(true);
            continue;
        }
        ufcs_pump_preflight();
        if (scenario == ENTRY_TEMP) mock_gauge.temperature_centi = 3201;
        if (scenario == ENTRY_REVOKED) mock_revoke_pump_start = true;
        ufcs_reply(0);
        if (scenario == ENTRY_TEMP || scenario == ENTRY_REVOKED) {
            assert(mock_pump_start_attempts == (scenario == ENTRY_REVOKED));
            assert(!battery.ufcs.owns_pump && !mock_pump_active && !mock_watchdog_armed);
            ufcs_complete_exit(true);
            continue;
        }
        assert(mock_pump_start_attempts == 1 && battery.ufcs.owns_pump && mock_pump_active && mock_watchdog_armed);
        assert(battery.ufcs.phase == BATT_UFCS_PUMP_SETTLE && !pending && !set_pending);
        assert(battery_poll() && !pending && !set_pending);
        for (unsigned cycle = 0; cycle < 2; cycle++) {
            ufcs_pump_sample_begin();
            ufcs_pump_reply_source(8090, 800);
            assert(pending && query == ACE6_USB_VOLTAGE);
            ufcs_reply(8010000);
            assert(pending && query == ACE6_UFCS_ADSP_MOS);
            ufcs_reply(0);
            assert(battery.ufcs.pump_monitor.sampled && battery.ufcs.owns_pump && !pending && !set_pending);
        }
        if (scenario == COMPLETE) {
            uint64_t deadline = battery.ufcs.pump_monitor.armed_ms + UFCS_PUMP_PROBE_MS;
            while (battery.ufcs.due_ms < deadline) {
                ufcs_pump_sample_begin();
                /* battery-105 saw loaded PMIC VIN below the sum of the
                 * two asynchronously sampled cells at positive IBAT. */
                mock_gauge.cell_min_mv = 3967;
                mock_gauge.cell_max_mv = 3970;
                mock_gauge.current_ua = 307000;
                ufcs_pump_reply_source(7830, 640);
                ufcs_reply(7862000);
                ufcs_reply(0);
                assert(battery.ufcs.owns_pump && battery.ufcs.pump_monitor.sampled);
            }
            now = deadline;
            mock_btb.started_ms = mock_btb.sampled_ms = now;
            assert(battery_poll() && !pending && !set_pending);
        } else {
            ufcs_pump_sample_begin();
            switch (scenario) {
            case GAUGE_LOST: mock_gauge_pending = true; break;
            case HOT: mock_gauge.temperature_centi = 3300; break;
            case BUCK_LOST: mock_buck_control = 0; break;
            case REPLACEMENT:
                mock_ufcs_session.attachment++;
                ufcs_notices |= ACE6_UFCS_ATTACHMENT_CHANGED;
                break;
            case SHUTDOWN_RETRY:
                mock_pump_stop_error = EIO;
                ufcs_notices |= ACE6_UFCS_STOP_PUMP;
                break;
            case CONNECTOR_TRIP: connector.trip = true; break;
            case MISSING_REPLY:
                now = battery.ufcs.source_deadline_ms;
                mock_btb.started_ms = mock_btb.sampled_ms = now;
                break;
            default: break;
            }
            if (scenario == OVER_CURRENT) {
                ufcs_pump_reply_source(8090, 810);
                assert(!pending && !set_pending);
            } else if (scenario == ADSP_MOS || scenario == PHYSICAL_MOS ||
                scenario == LOW_RAIL || scenario == OVERSHOOT) {
                ufcs_pump_reply_source(8090, 800);
                int32_t rail_uv = 8010000;
                if (scenario == LOW_RAIL) rail_uv = 5500000;
                if (scenario == OVERSHOOT) rail_uv = 8500001;
                ufcs_reply(rail_uv);
                if (scenario == PHYSICAL_MOS) mock_pump_active = false;
                ufcs_reply(scenario == ADSP_MOS ? 1 : 0);
            } else {
                assert(battery_poll() && !set_pending);
                if (scenario == MISSING_REPLY) {
                    assert(!pending);
                } else {
                    assert(pending && query == ACE6_UFCS_SOURCE_LOW && !battery.protection.active);
                    assert(!battery.ufcs.owns_pump || scenario == SHUTDOWN_RETRY);
                    ufcs_reply((809 << 16) | 80);
                }
            }
        }
        assert(!pending && !set_pending && mock_pump_stop_attempts == 1);
        assert(battery.ufcs.buck_suspend_queued && battery.ufcs.owns_session && !mock_gauge_request);
        mock_gauge_pending = false;
        if (scenario == SHUTDOWN_RETRY) {
            assert(mock_pump_active && mock_watchdog_armed && battery.ufcs.owns_pump);
            assert(battery.ufcs.phase == BATT_UFCS_EXIT_STOP_PUMP);
            mock_pump_stop_error = 0;
            now = battery.ufcs.pump_retry_ms;
            assert(battery_poll() && mock_pump_stop_attempts == 2);
        }
        assert(!mock_pump_active && !mock_watchdog_armed && !battery.ufcs.owns_pump);
        if (scenario == CONNECTOR_TRIP) {
            assert(!battery.protection.active);
            /* Thermal work starts only after the interrupted source reply drains. */
            assert(battery_poll() && battery.protection.active && !pending && !set_pending);
            connector.trip = false;
            assert(battery_poll() && set_pending && set_control == ACE6_PMIC_SET_TYPEC_MODE);
            ufcs_reply(0);
            now = battery.protection.due_ms;
            assert(battery_poll() && set_pending && set_control == ACE6_PMIC_SET_ICL_UA);
            ufcs_reply(0);
            now = battery.protection.due_ms;
            assert(battery_poll() && pending && query == ACE6_USB_INPUT_LIMIT);
            ufcs_reply(0);
            assert(battery.protection.applied && !battery.protection.active && discharge_active);
        }
        ufcs_complete_exit(scenario != REPLACEMENT);
        assert(!battery.ufcs.pump_monitor.active && battery.policy_stopped);
    }
    puts("UFCS mode 15: loaded readback, 12 s limit, interlocks, physical shutdown, slot drain and 5 V handoff passed");
}
