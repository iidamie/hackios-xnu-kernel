/* SPDX-License-Identifier: MIT */

static void
ufcs_pump_preflight(unsigned mode)
{
    const unsigned requests[] = { 5000, 7000, 8000, 8100, 8200 };
    const int32_t rails[] = { 4984000, 6998000, 7993000, 8098000, 8206000 };
    ufcs_initial_ready(mode, 12000, ACE6_UFCS_VERIFIED, true);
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
        ufcs_pump_preflight(ACE6_BATTERY_SN28_UFCS_PUMP_PROBE);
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

static void
ufcs_pump_loaded_readback(unsigned source_mv, unsigned source_ma, int32_t rail_uv)
{
    ufcs_pump_sample_begin();
    ufcs_pump_reply_source(source_mv, source_ma);
    assert(pending && query == ACE6_USB_VOLTAGE && !set_pending);
    ufcs_reply(rail_uv);
    assert(pending && query == ACE6_UFCS_ADSP_MOS && !set_pending);
    ufcs_reply(0);
}

static void
test_ufcs_loaded_current_probe(void)
{
    enum { COMPLETE, REFRESH, NO_READY, STALE_ACK, TEMPERATURE_CHANGE, STOP_IN_FLIGHT,
        PORT_CHANGE, LOADED_SHORT, OVER_CURRENT, OVERSHOOT, DERATE };
    for (unsigned scenario = COMPLETE; scenario <= DERATE; scenario++) {
        ufcs_pump_preflight(ACE6_BATTERY_SN28_UFCS_CURRENT_PROBE);
        mock_gauge.temperature_centi = scenario == DERATE ? 800 : 2410;
        mock_gauge.soc = 53;
        ufcs_reply(0);
        assert(battery.ufcs_current_probe && mock_pump_active && mock_watchdog_armed);
        assert(!pending && !set_pending && battery.ufcs.phase == BATT_UFCS_PUMP_SETTLE);
        ufcs_pump_loaded_readback(8040, 630, 8010000);
        assert(battery.ufcs.phase == BATT_UFCS_PDO_REQUEST && !pending && !set_pending);
        assert(battery.ufcs.pdo.acknowledged.mv == 8200 && battery.ufcs.pdo.acknowledged.ma == 800);
        assert(battery.ufcs.pdo.request.mv == 11000 && battery.ufcs.pdo.request.ma == 800);
        assert(battery_poll() && !pending && !set_pending);

        if (scenario == REFRESH || scenario == NO_READY) {
            uint64_t ready_deadline = battery.ufcs.pdo.send_deadline;
            now = battery.ufcs.pdo_valid_through_ms + 1;
            mock_btb.started_ms = mock_btb.sampled_ms = now;
            assert(battery_poll() && battery.ufcs.pdo.refresh_needed && !pending && !set_pending);
            ufcs_pump_loaded_readback(8040, 630, 8010000);
            assert(battery.ufcs.pdo.send_deadline == ready_deadline && !battery.ufcs.pdo.refresh_needed);
        }

        for (unsigned ma = 800; scenario != NO_READY && ma <= 1600; ma += 200) {
            struct ace6_ufcs_request applied = battery.ufcs.pdo.acknowledged;
            assert(battery.ufcs.pdo.request.ma == ma && battery.ufcs.pdo.request.mv == 11000);
            ufcs_notices |= ACE6_UFCS_POWER_READY;
            assert(battery_poll() && set_pending && set_control == ACE6_PMIC_UFCS_PDO_MV && set_value == 11000);
            assert(battery.ufcs.pdo.acknowledged.ma == applied.ma);
            if (scenario == STALE_ACK || scenario == TEMPERATURE_CHANGE || scenario == STOP_IN_FLIGHT ||
                scenario == PORT_CHANGE) {
                if (scenario == STALE_ACK) now = battery.ufcs.pdo_valid_through_ms + 1;
                if (scenario == TEMPERATURE_CHANGE) mock_gauge.temperature_centi = 2050;
                if (scenario == STOP_IN_FLIGHT) ufcs_notices |= ACE6_UFCS_STOP_PUMP;
                if (scenario == PORT_CHANGE) mock_ufcs_epoch.role++;
                mock_btb.started_ms = mock_btb.sampled_ms = now;
                ufcs_reply(0);
                assert(!pending && !set_pending && !mock_pump_active && !mock_watchdog_armed);
                break;
            }
            ufcs_reply(0);
            assert(set_pending && set_control == ACE6_PMIC_UFCS_PDO_MA && set_value == ma);
            assert(battery.ufcs.pdo.acknowledged.mv == applied.mv && battery.ufcs.pdo.acknowledged.ma == applied.ma);
            ufcs_reply(0);
            assert(battery.ufcs.pdo.acknowledged.mv == 11000 && battery.ufcs.pdo.acknowledged.ma == ma);
            assert(battery.ufcs.due_ms - now == (ma == 800 ? 500 : 200));
            assert(!pending && !set_pending && battery_poll() && !pending && !set_pending);
            if (scenario == LOADED_SHORT || scenario == OVER_CURRENT || scenario == OVERSHOOT) {
                ufcs_pump_sample_begin();
                ufcs_pump_reply_source(8040, scenario == OVER_CURRENT ? 810 : 640);
                if (scenario != OVER_CURRENT) ufcs_reply(scenario == LOADED_SHORT ? 5300000 : 11000001);
                if (scenario == LOADED_SHORT) ufcs_reply(0);
                break;
            }
            /* A loaded 11 V request does not imply an 11 V measurement. */
            ufcs_pump_loaded_readback(8040 + (ma - 800) / 4, ma - 160, 8020000 + (ma - 800) * 250);
            assert(mock_pump_active && mock_watchdog_armed && battery.ufcs.owns_pump);
        }
        if (scenario == NO_READY) {
            now = battery.ufcs.pdo.send_deadline / 1000;
            mock_btb.started_ms = mock_btb.sampled_ms = now;
            assert(battery_poll() && !pending && !set_pending);
        }
        if (scenario == DERATE) {
            /* Select a stock low-voltage curve row whose next step has a
             * lower current vote, without changing the hardware ceiling. */
            const struct ace6_ufcs_curve *curve = &battery.ufcs.pump_curve;
            assert(curve->profile->rows[0].ibus_ma == 1700 && curve->profile->rows[1].ibus_ma == 1500);
            mock_gauge.cell_max_mv = 4090;
            mock_gauge.cell_min_mv = 4080;
            for (unsigned cycle = 0; cycle < 7 && battery.ufcs.phase != BATT_UFCS_PDO_REQUEST; cycle++)
                ufcs_pump_loaded_readback(8240, 1440, 8220000);
            assert(battery.ufcs.phase == BATT_UFCS_PDO_REQUEST && battery.ufcs.pdo.request.ma == 1500);
            ufcs_notices |= ACE6_UFCS_POWER_READY;
            assert(battery_poll() && set_pending && set_control == ACE6_PMIC_UFCS_PDO_MV);
            ufcs_reply(0);
            assert(set_pending && set_control == ACE6_PMIC_UFCS_PDO_MA && set_value == 1500);
            ufcs_reply(0);
            mock_gauge.cell_max_mv = 4075;
            mock_gauge.cell_min_mv = 4068;
            ufcs_pump_loaded_readback(8240, 1340, 8220000);
        }
        if (scenario == COMPLETE || scenario == REFRESH || scenario == DERATE) {
            unsigned steady_ma = scenario == DERATE ? 1500 : 1600;
            assert(battery.ufcs.pump_adjustment_sampled && battery.ufcs.phase == BATT_UFCS_PDO_SOURCE_LOW);
            const uint64_t deadline = battery.ufcs.pump_monitor.armed_ms + UFCS_PUMP_PROBE_MS;
            while (battery.ufcs.due_ms < deadline) {
                ufcs_pump_loaded_readback(8240, steady_ma - 160, 8220000);
                assert(!set_pending && battery.ufcs.pdo.acknowledged.ma == steady_ma);
            }
            now = deadline;
            mock_btb.started_ms = mock_btb.sampled_ms = now;
            assert(battery_poll() && !pending && !set_pending);
        }
        assert(!mock_pump_active && !mock_watchdog_armed && !battery.ufcs.owns_pump);
        assert(mock_pump_stop_attempts == 1 && battery.ufcs.buck_suspend_queued);
        ufcs_complete_exit(true);
    }
    puts("UFCS mode 16: loaded 11 V, current steps and derating, readiness, interlocks and verified handoff passed");
}

static void
ufcs_apply_loaded_current(unsigned ma)
{
    assert(battery.ufcs.pdo.request.mv == ACE6_UFCS_TARGET_MV && battery.ufcs.pdo.request.ma == ma);
    ufcs_notices |= ACE6_UFCS_POWER_READY;
    assert(battery_poll() && set_pending && set_control == ACE6_PMIC_UFCS_PDO_MV);
    ufcs_reply(0);
    assert(set_pending && set_control == ACE6_PMIC_UFCS_PDO_MA && set_value == ma);
    ufcs_reply(0);
}

static void
test_ufcs_impedance_probe(void)
{
    enum { COMPLETE, FAST_TIMEOUT, RESTORE_TIMEOUT, STOP_WHILE_WAITING, HIGH_IMPEDANCE, FULL_BOUNDARY, REPLACEMENT };
    for (unsigned scenario = COMPLETE; scenario <= REPLACEMENT; scenario++) {
        ufcs_pump_preflight(ACE6_BATTERY_SN28_UFCS_IMPEDANCE_PROBE);
        mock_gauge.soc = 45;
        mock_gauge.temperature_centi = 2700;
        ufcs_reply(0);
        assert(battery.ufcs_impedance_probe && mock_pump_active && mock_watchdog_armed);
        ufcs_pump_loaded_readback(8050, 650, 8000000);
        for (unsigned ma = 800; ma <= ACE6_UFCS_IMPEDANCE_CHECK_MA; ma += 200) {
            ufcs_apply_loaded_current(ma);
            ufcs_pump_loaded_readback(8200, ma - 100, 8080000);
        }
        assert(battery.ufcs.impedance_samples == 1 && !set_pending);
        assert(battery_poll() && set_pending && set_control == ACE6_PMIC_UFCS_SM_PERIOD &&
            set_value == ACE6_UFCS_SM_FAST_MS && battery.ufcs.sm_period_owned);
        if (scenario == FAST_TIMEOUT) {
            now = battery.ufcs.deadline_ms;
            mock_btb.started_ms = mock_btb.sampled_ms = now;
            assert(battery_poll());
        } else if (scenario == STOP_WHILE_WAITING) {
            ufcs_notices |= ACE6_UFCS_STOP_PUMP;
            assert(battery_poll() && set_pending && !mock_pump_active);
            ufcs_reply(0);
        } else {
            ufcs_reply(0);
            assert(!set_pending && battery.ufcs.due_ms - now == ACE6_UFCS_IMPEDANCE_CHECK_MS);
            if (scenario == FULL_BOUNDARY) {
                mock_gauge.cell_max_mv = 4570;
                assert(battery_poll() && !pending && !set_pending);
            }
            if (scenario == REPLACEMENT) {
                mock_ufcs_session.attachment++;
                ufcs_notices |= ACE6_UFCS_ATTACHMENT_CHANGED;
                assert(battery_poll() && !pending && !set_pending);
            }
            for (unsigned seen = 2; mock_pump_active && seen <= ACE6_UFCS_IMPEDANCE_CHECK_SAMPLES; seen++) {
                if (scenario == HIGH_IMPEDANCE) {
                    ufcs_pump_loaded_readback(10800, 3900, 8200000);
                    if (!mock_pump_active) break;
                } else {
                    ufcs_pump_loaded_readback(8200, 3900, 8080000);
                    assert(battery.ufcs.impedance_samples == seen && !set_pending);
                }
            }
            if (scenario == COMPLETE || scenario == RESTORE_TIMEOUT) {
                assert(battery_poll() && set_pending && set_control == ACE6_PMIC_UFCS_SM_PERIOD &&
                    set_value == ACE6_UFCS_SM_DEFAULT_MS);
                if (scenario == RESTORE_TIMEOUT) {
                    now = battery.ufcs.deadline_ms;
                    mock_btb.started_ms = mock_btb.sampled_ms = now;
                    assert(battery_poll());
                } else {
                    ufcs_reply(0);
                    assert(battery.ufcs.impedance_complete && !battery.ufcs.sm_period_owned);
                    assert(battery.ufcs.due_ms - now == ACE6_UFCS_MONITOR_MS);
                    const uint64_t deadline = battery.ufcs.pump_monitor.armed_ms + UFCS_PUMP_PROBE_MS;
                    while (battery.ufcs.due_ms < deadline) {
                        ufcs_pump_loaded_readback(8200, 3900, 8080000);
                        assert(!set_pending && mock_pump_active);
                    }
                    now = deadline;
                    mock_btb.started_ms = mock_btb.sampled_ms = now;
                    assert(battery_poll());
                }
            }
        }
        assert(!pending && !set_pending && !mock_pump_active && !mock_watchdog_armed);
        assert(battery.ufcs.sm_period_owned == (scenario != COMPLETE));
        ufcs_complete_exit(scenario != REPLACEMENT);
        assert(!battery.ufcs.sm_period_owned);
    }
    puts("UFCS mode 17: bounded 4 A hold, period restoration, derating, stop, replacement and lost replies passed");
}

static void
test_ufcs_fcl_vote(void)
{
    const struct { int32_t mv, ua; uint32_t ma; } points[] = {
        { 4510,  3999999,    0 },
        { 4511,  3999999, 3950 },
        { 4550, -3999999, 3950 },
        { 4551, -3999999, 3750 },
        { 4580,  3999999, 3750 },
        { 4581,  3999999, 3450 },
        { 4581,  -700000,  800 },
    };
    for (unsigned i = 0; i < sizeof(points) / sizeof(points[0]); i++) {
        struct ace6_ufcs_fcl fcl = { 0 };
        const struct ace6_charge_gauge gauge = {
            .sampled_ms = 10, .cell_max_mv = points[i].mv, .current_ua = points[i].ua,
        };
        assert(ace6_ufcs_fcl_update(&fcl, &gauge, 4000, 4000) == points[i].ma);
    }

    struct ace6_ufcs_fcl fcl = { 0 };
    struct ace6_charge_gauge gauge = { .sampled_ms = 10, .cell_max_mv = 4511, .current_ua = 3750000 };
    assert(ace6_ufcs_fcl_update(&fcl, &gauge, 4000, 4000) == 3750);
    gauge.current_ua = 2900000;
    for (unsigned i = 0; i < 8; i++) {
        assert(ace6_ufcs_fcl_update(&fcl, &gauge, 3500, 3750) == 3750);
        assert(fcl.triggered && !fcl.settling_samples);
    }
    for (unsigned i = 0; i < 4; i++) {
        gauge.sampled_ms++;
        assert(ace6_ufcs_fcl_update(&fcl, &gauge, 3750, 3750) == 3750 && fcl.triggered);
    }
    gauge.sampled_ms++;
    assert(ace6_ufcs_fcl_update(&fcl, &gauge, 3500, 3750) == 3750 && !fcl.triggered);
    gauge.sampled_ms++;
    assert(ace6_ufcs_fcl_update(&fcl, &gauge, 3500, 3750) == 2900 && fcl.triggered);
    puts("UFCS FCL vote: stock voltage crossings, signed microamps, floor, quantization and sample dedup passed");
}

static void
test_ufcs_fcl_handoff(void)
{
    enum { COMPLETE, PLAN_REFRESH, PROTECTION_BEFORE_SET, PROTECTION_AFTER_SET, RESTORE_TIMEOUT, REPLACEMENT };
    for (unsigned scenario = COMPLETE; scenario <= REPLACEMENT; scenario++) {
        ufcs_pump_preflight(ACE6_BATTERY_SN28_UFCS_IMPEDANCE_PROBE);
        mock_gauge.soc = 45;
        mock_gauge.temperature_centi = 2700;
        ufcs_reply(0);
        ufcs_pump_loaded_readback(8050, 650, 8000000);
        for (unsigned ma = 800; ma <= ACE6_UFCS_IMPEDANCE_CHECK_MA; ma += 200) {
            ufcs_apply_loaded_current(ma);
            ufcs_pump_loaded_readback(8200, ma - 100, 8080000);
        }
        assert(battery_poll() && set_pending && set_control == ACE6_PMIC_UFCS_SM_PERIOD &&
            set_value == ACE6_UFCS_SM_FAST_MS);
        ufcs_reply(0);
        mock_gauge.cell_max_mv = 4510;
        mock_gauge.cell_min_mv = 4500;
        mock_gauge.current_ua = 3512000;
        ufcs_pump_loaded_readback(9160, 3900, 9100000);
        assert(battery.ufcs.impedance_samples == 2 && !battery.ufcs.pump_monitor.fcl.limit_ma);

        mock_gauge.cell_max_mv = 4511;
        ufcs_pump_loaded_readback(9160, 3900, 9100000);
        assert(battery.ufcs.phase == BATT_UFCS_PDO_REQUEST && !set_pending);
        assert(battery.ufcs.pdo.request.ma == 3500 && battery.ufcs.pdo.acknowledged.ma == 4000);
        assert(battery.ufcs.sm_period_owned && !battery.ufcs.impedance_interrupted);
        if (scenario == PLAN_REFRESH) {
            uint64_t ready_deadline = battery.ufcs.pdo.send_deadline;
            /* Invalidate the source epoch while READY is pending. */
            mock_ufcs_epoch.role++;
            assert(battery_poll() && battery.ufcs.pdo.refresh_needed && !set_pending);
            assert(battery.ufcs.pdo.acknowledged.ma == 4000 && !battery.ufcs.impedance_interrupted);
            ufcs_pump_loaded_readback(9160, 3900, 9100000);
            assert(battery.ufcs.pdo.send_deadline == ready_deadline && !battery.ufcs.pdo.refresh_needed);
        }

        if (scenario == PROTECTION_BEFORE_SET) {
            battery.ufcs.pump_monitor.impedance_ma = 3000;
            assert(battery_poll() && !set_pending && !mock_pump_active);
        } else if (scenario == PROTECTION_AFTER_SET) {
            ufcs_notices |= ACE6_UFCS_POWER_READY;
            assert(battery_poll() && set_pending && set_control == ACE6_PMIC_UFCS_PDO_MV);
            battery.ufcs.pump_monitor.impedance_ma = 3000;
            ufcs_reply(0);
            assert(!set_pending && !mock_pump_active && battery.ufcs.pdo.acknowledged.ma == 4000);
        } else {
            ufcs_apply_loaded_current(3500);
            assert(battery.ufcs.impedance_interrupted && battery.ufcs.sm_period_owned);
            ufcs_pump_loaded_readback(9130, 3400, 9060000);
            assert(battery_poll() && set_pending && set_control == ACE6_PMIC_UFCS_SM_PERIOD &&
                set_value == ACE6_UFCS_SM_DEFAULT_MS);
            if (scenario == RESTORE_TIMEOUT) {
                now = battery.ufcs.deadline_ms;
                mock_btb.started_ms = mock_btb.sampled_ms = now;
                assert(battery_poll() && battery.ufcs.sm_period_owned);
            } else if (scenario == REPLACEMENT) {
                mock_ufcs_session.attachment++;
                ufcs_notices |= ACE6_UFCS_ATTACHMENT_CHANGED;
                assert(battery_poll() && set_pending && !mock_pump_active);
                ufcs_reply(0);
                assert(battery.ufcs.sm_period_owned);
            } else {
                ufcs_reply(0);
                assert(!battery.ufcs.sm_period_owned && !battery.ufcs.impedance_interrupted &&
                    !battery.ufcs.impedance_complete && !battery.ufcs.impedance_samples);
                assert(battery.ufcs.due_ms - now == ACE6_UFCS_MONITOR_MS);
                ufcs_pump_loaded_readback(9130, 3400, 9060000);
                assert(battery.ufcs.pdo.acknowledged.ma == 3500 && mock_pump_active && !set_pending);
                now = battery.ufcs.pump_monitor.armed_ms + UFCS_PUMP_PROBE_MS;
                mock_btb.started_ms = mock_btb.sampled_ms = now;
                assert(battery_poll());
            }
        }
        assert(!set_pending && !pending && !mock_pump_active && !mock_watchdog_armed);
        ufcs_complete_exit(scenario != REPLACEMENT);
        assert(!battery.ufcs.pump_monitor.fcl.limit_ma && !battery.ufcs.sm_period_owned);
    }
    puts("UFCS FCL handoff: 4 A derate, READY refresh, independent stop, period ACK and attachment reset passed");
}
