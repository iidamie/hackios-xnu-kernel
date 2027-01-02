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
