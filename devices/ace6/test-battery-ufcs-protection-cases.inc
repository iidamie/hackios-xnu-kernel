/* SPDX-License-Identifier: MIT */

static void
test_ufcs_ibus_protection(void)
{
    struct ace6_ufcs_monitor monitor = { 0 };
    struct ace6_ufcs_monitor_sample sample = monitor_sample(1000);
    uint32_t ceiling;
    assert(ace6_ufcs_monitor_begin(&monitor, monitor_session, monitor_session, ACE6_UFCS_VERIFIED, 1000, &sample.btb));
    const uint32_t measured_ma[] = { 12360, 12360, 12360, 12350, 12360, 12360, 12360, 12360, 10950 };
    for (unsigned i = 0; i < sizeof(measured_ma) / sizeof(measured_ma[0]); i++) {
        uint64_t ms = 1000 + i * ACE6_UFCS_MONITOR_MS;
        sample = monitor_sample(ms);
        sample.source.ma = measured_ma[i];
        assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, ms, &ceiling) == ACE6_UFCS_MONITOR_LIMIT);
        assert(ceiling == (i < 7 ? 10950 : 2000));
        struct ace6_ufcs_request next;
        enum ace6_ufcs_monitor_action action = ace6_ufcs_monitor_current(&monitor, &monitor_caps, &sample,
            (struct ace6_ufcs_request){ 11000, 10950 }, ms + 1, false, false, &next);
        assert(action == (i < 7 ? ACE6_UFCS_MONITOR_LIMIT : ACE6_UFCS_MONITOR_ADJUST));
        if (i >= 7) assert(next.mv == 11000 && next.ma == 2000);
    }
    assert(!ace6_ufcs_monitor_finish_stop(&monitor, true, true, true));
    ace6_ufcs_monitor_stop(&monitor);
    assert(ace6_ufcs_monitor_finish_stop(&monitor, true, true, true));
    assert(!monitor.ibus_limited);
    puts("UFCS IBUS: stock threshold, distinct reads, latched 2 A derating and verified session reset passed");
}

static void
test_ufcs_ibat_protection(void)
{
    for (unsigned discharge = 0; discharge < 2; discharge++) {
        struct ace6_ufcs_monitor monitor = { 0 };
        struct ace6_ufcs_monitor_sample sample = monitor_sample(1000);
        uint32_t ceiling;
        assert(ace6_ufcs_monitor_begin(&monitor, monitor_session, monitor_session, ACE6_UFCS_VERIFIED, 1000, &sample.btb));
        int32_t edge = discharge ? -2000000 : 12350000;
        int32_t fault = discharge ? edge - 1000 : edge + 1000;
        for (unsigned i = 0; i < 12; i++) {
            uint64_t ms = 1000 * (i + 1);
            sample = monitor_sample(ms);
            sample.source.mv = 8000;
            sample.gauge.current_ua = i == 3 ? edge : fault;
            enum ace6_ufcs_monitor_action action = ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample,
                11000, ms, &ceiling);
            if (i == 11) {
                assert(action == ACE6_UFCS_MONITOR_STOP && !ceiling);
                break;
            }
            assert(action == ACE6_UFCS_MONITOR_LIMIT && ceiling == 10950);
            assert((discharge ? monitor.ibat_discharge_samples : monitor.ibat_over_samples) ==
                (i < 3 ? i + 1 : i - 3));
            sample.sampled_ms += 500;
            assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, ms + 500, &ceiling) ==
                ACE6_UFCS_MONITOR_LIMIT);
        }
    }

    enum { BEFORE_SESSION, FUTURE, EXPIRED, OUT_OF_ORDER };
    for (unsigned fault = BEFORE_SESSION; fault <= OUT_OF_ORDER; fault++) {
        struct ace6_ufcs_monitor monitor = { 0 };
        struct ace6_ufcs_monitor_sample sample = monitor_sample(1000);
        uint32_t ceiling;
        assert(ace6_ufcs_monitor_begin(&monitor, monitor_session, monitor_session, ACE6_UFCS_VERIFIED, 1000, &sample.btb));
        sample = monitor_sample(2000);
        assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, 2000, &ceiling) == ACE6_UFCS_MONITOR_LIMIT);
        sample = monitor_sample(3001);
        switch (fault) {
        case BEFORE_SESSION: sample.gauge.sampled_ms = 999; break;
        case FUTURE: sample.gauge.sampled_ms = 3002; break;
        case EXPIRED: sample.gauge.sampled_ms = 2000; break;
        case OUT_OF_ORDER:
            sample = monitor_sample(2500);
            sample.gauge.sampled_ms = 1999;
            break;
        }
        assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, sample.sampled_ms, &ceiling) ==
            ACE6_UFCS_MONITOR_STOP && !ceiling);
    }
    puts("UFCS IBAT: signed thresholds, eight independent 1 s samples and stale gauge shutdown passed");
}

static void
test_ufcs_gauge_regression_between_ibat_checks(void)
{
    struct ace6_ufcs_monitor monitor = { 0 };
    struct ace6_ufcs_monitor_sample sample = monitor_sample(1000);
    uint32_t ceiling;
    assert(ace6_ufcs_monitor_begin(&monitor, monitor_session, monitor_session, ACE6_UFCS_VERIFIED, 1000, &sample.btb));
    assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, 1000, &ceiling) == ACE6_UFCS_MONITOR_LIMIT);
    sample = monitor_sample(1500);
    assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, 1500, &ceiling) == ACE6_UFCS_MONITOR_LIMIT);
    assert(monitor.gauge_ms == 1500 && monitor.ibat_check_ms == 1000);
    sample = monitor_sample(1600);
    sample.gauge.sampled_ms = 1400;
    assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, 1600, &ceiling) == ACE6_UFCS_MONITOR_STOP);
    assert(!ceiling);
}

static void
test_ufcs_full_voltage(void)
{
    static const struct {
        int shell, edge, mv;
        bool warm, last;
        unsigned count, vote;
    } cases[] = {
        { 119, 120, 4570, false, false, 6, ACE6_UFCS_FULL_COOL_RECHECK },
        { 120, 120, 4570, false, true, 6, ACE6_UFCS_FULL_COOL_RECHECK },
        { 210, 120, 4570, false, true, 6, ACE6_UFCS_FULL_COOL_RECHECK },
        { 211, 120, 4570, false, true, 6, ACE6_UFCS_FULL_DISABLE },
        { 230, 120, 4580, false, false, 3, ACE6_UFCS_FULL_DISABLE },
        { 450, 120, 4130, true, false, 6, ACE6_UFCS_FULL_WARM_RECHECK },
        { 230, 120, 4570, false, false, 6, 0 },
        { 450, 120, 4130, false, false, 6, 0 },
        { 510, 120, 4580, false, false, 6, 0 },
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        struct ace6_ufcs_full full = { 0 };
        struct ace6_charge_gauge gauge = { .sampled_ms = 1000, .current_ua = 2000000 };
        struct ace6_ufcs_full_temperature temp = { .cool_decic = cases[i].edge, .warm = cases[i].warm };
        int shell = cases[i].shell;
        for (unsigned j = 0; j < cases[i].count; j++) {
            gauge.cell_max_mv = cases[i].mv;
            assert(!ace6_ufcs_full_check(&full, temp, shell, &gauge, cases[i].last));
            gauge.sampled_ms += ACE6_UFCS_MONITOR_MS;
        }
        gauge.cell_max_mv++;
        for (unsigned j = 0; j < cases[i].count; j++) {
            bool stop = cases[i].vote && j + 1 == cases[i].count;
            assert(ace6_ufcs_full_check(&full, temp, shell, &gauge, cases[i].last) == stop);
            assert(ace6_ufcs_full_check(&full, temp, shell, &gauge, cases[i].last) == stop);
            gauge.sampled_ms++;
            assert(ace6_ufcs_full_check(&full, temp, shell, &gauge, cases[i].last) == stop);
            gauge.sampled_ms += ACE6_UFCS_MONITOR_MS - 1;
        }
        assert(full.votes == cases[i].vote);
        assert(full.switch_to_ffc == (cases[i].vote && cases[i].vote != ACE6_UFCS_FULL_WARM_RECHECK));
    }
    struct ace6_ufcs_full full = { 0 };
    struct ace6_ufcs_full_temperature temp = { .cool_decic = 120 };
    struct ace6_charge_gauge gauge = { .sampled_ms = 1000, .cell_max_mv = 4581, .current_ua = 2000000 };
    assert(!ace6_ufcs_full_check(&full, temp, 230, &gauge, true));
    assert(full.normal_sw == 1 && full.normal_hw == 1);
    gauge.sampled_ms += 500;
    assert(!ace6_ufcs_full_check(&full, temp, 230, &gauge, false));
    assert(full.normal_sw == 0 && full.normal_hw == 2);
    gauge.sampled_ms += 500;
    gauge.cell_max_mv = 4570;
    assert(!ace6_ufcs_full_check(&full, temp, 230, &gauge, true));
    assert(full.normal_sw == 0 && full.normal_hw == 0);
    puts("UFCS voltage full: strict edges, last gear, cooldown/FFC, sample deduplication and resets passed");
}

static void
test_ufcs_full_low_current(void)
{
    static const struct { int shell, ma, mv; } endpoints[] = {
        { 49, 190, 4530 }, { 50, 500, 4570 }, { 120, 550, 4570 },
        { 160, 600, 4570 }, { 210, 900, 4570 }, { 380, 1600, 4564 },
    };
    struct ace6_ufcs_full_temperature temp = { .cool_decic = 120 };
    for (unsigned i = 0; i < sizeof(endpoints) / sizeof(endpoints[0]); i++) {
        struct ace6_ufcs_full full = { 0 };
        struct ace6_charge_gauge gauge = { .sampled_ms = 1000, .cell_max_mv = endpoints[i].mv };
        int shell = endpoints[i].shell;
        gauge.current_ua = endpoints[i].ma * 1000 + 1;
        assert(!ace6_ufcs_full_check(&full, temp, shell, &gauge, false));
        assert(full.low_current == 0);
        gauge.sampled_ms += 500;
        gauge.current_ua--;
        gauge.cell_max_mv--;
        assert(!ace6_ufcs_full_check(&full, temp, shell, &gauge, false));
        assert(full.low_current == 0);
        gauge.cell_max_mv++;
        for (unsigned j = 0; j < 7; j++) {
            gauge.sampled_ms += 500;
            assert(ace6_ufcs_full_check(&full, temp, shell, &gauge, false) == (j == 6));
            assert(full.low_current == j + 1);
        }
        assert(full.votes == ACE6_UFCS_FULL_DISABLE && full.switch_to_ffc);
    }

    struct ace6_ufcs_full full = { 0 };
    struct ace6_charge_gauge gauge = { .sampled_ms = 1000, .current_ua = 750000, .cell_max_mv = 4550 };
    const int shell[] = { 379, 380, 379, 380, 380, 440, 440 };
    const unsigned band[] = { 4, 4, 4, 4, 5, 5, 6 };
    const unsigned count[] = { 1, 2, 3, 4, 5, 6, 0 };
    for (unsigned i = 0; i < sizeof(shell) / sizeof(shell[0]); i++) {
        assert(!ace6_ufcs_full_check(&full, temp, shell[i], &gauge, false));
        assert(full.low_band == band[i] && full.low_current == count[i]);
        gauge.sampled_ms += 500;
    }
    puts("UFCS taper: paired inclusive edges, seven samples, band debounce and reset passed");
}

static void
test_ufcs_monitor_timeout(void)
{
    struct ace6_ufcs_monitor monitor = { 0 };
    struct ace6_ufcs_monitor_sample sample = monitor_sample(1000);
    uint32_t ceiling;
    assert(ace6_ufcs_monitor_begin(&monitor, monitor_session, monitor_session, ACE6_UFCS_VERIFIED, 1000, &sample.btb));
    uint64_t deadline = 1000 + UINT64_C(19594000);
    sample = monitor_sample(deadline - 1);
    assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, deadline - 1, &ceiling) == ACE6_UFCS_MONITOR_LIMIT);
    sample = monitor_sample(deadline);
    assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, deadline, &ceiling) == ACE6_UFCS_MONITOR_STOP);
    assert(!ceiling && monitor.stopping);
    puts("UFCS non-PLC timeout: stock PLQ110 deadline and stop passed");
}
