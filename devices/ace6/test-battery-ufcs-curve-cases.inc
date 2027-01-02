#include "dev/ace6/power/Ace6UfcsCurve.h"

static struct ace6_ufcs_curve_start
curve_start(void)
{
    return (struct ace6_ufcs_curve_start){
        .ui_soc = 20, .allowed_soc = -1, .shell_decic = 230,
        .highest_cell_mv = 4000, .shell_valid = true,
    };
}

static void
test_ufcs_curve_selection(void)
{
    static const int32_t soc_max[] = { 20, 35, 55, 75, 85, 90 };
    static const int32_t temp_edges[] = { 0, 50, 120, 160, 210, 350, 440, 510 };
    struct ace6_ufcs_curve curve;
    struct ace6_ufcs_curve_start start = curve_start();
    unsigned rows = 0;
    unsigned timed_rows = 0;

    for (unsigned soc = 0; soc < sizeof(soc_max) / sizeof(soc_max[0]); soc++) {
        for (unsigned temp = 0; temp + 1 < sizeof(temp_edges) / sizeof(temp_edges[0]); temp++) {
            const struct ace6_ufcs_curve_profile *profile = &ace6_ufcs_oplus_curve[soc][temp];
            rows += profile->count;
            start.ui_soc = soc_max[soc];
            start.shell_decic = temp_edges[temp];
            start.highest_cell_mv = profile->rows[0].cell_mv - 1;
            assert(ace6_ufcs_curve_begin(&curve, monitor_session, &start, 0));
            assert(curve.profile == profile && curve.gear == 0);
            start.ui_soc = soc ? soc_max[soc - 1] + 1 : 0;
            start.shell_decic = temp_edges[temp + 1] - 1;
            assert(ace6_ufcs_curve_begin(&curve, monitor_session, &start, 0));
            assert(curve.profile == profile);

            unsigned gear = 0;
            for (unsigned i = 0; i < profile->count; i++) {
                const struct ace6_ufcs_curve_row *row = &profile->rows[i];
                assert(row->vbus_mv == 11000 && row->ibus_ma > 0 && row->ibus_ma <= 10950);
                assert(row->last_gear == (i + 1 == profile->count));
                while (gear + 1 < profile->count && profile->rows[gear].cell_mv <= row->cell_mv)
                    gear++;
                start.highest_cell_mv = row->cell_mv;
                assert(ace6_ufcs_curve_begin(&curve, monitor_session, &start, 0));
                assert(curve.gear == gear);
            }

            start.highest_cell_mv = profile->rows[0].cell_mv - 1;
            assert(ace6_ufcs_curve_begin(&curve, monitor_session, &start, 0));
            uint64_t tick_ms = 0;
            for (unsigned i = 0; i < profile->count; i++) {
                const struct ace6_ufcs_curve_row *row = &profile->rows[i];
                const struct ace6_ufcs_curve_row *vote;
                int32_t cell_mv = row->cell_mv;
                if (row->dwell_seconds) {
                    timed_rows++;
                    tick_ms += row->dwell_seconds * 1000;
                } else {
                    cell_mv++;
                    assert(ace6_ufcs_curve_step(&curve, monitor_session, cell_mv,
                        tick_ms, &vote) == ACE6_UFCS_CURVE_ACTIVE);
                    tick_ms += 2500;
                }
                assert(ace6_ufcs_curve_step(&curve, monitor_session, cell_mv,
                    tick_ms, &vote) == ACE6_UFCS_CURVE_ACTIVE);
                assert(vote == row);
                tick_ms += 4;
                enum ace6_ufcs_curve_result result = ace6_ufcs_curve_step(&curve, monitor_session,
                    cell_mv, tick_ms, &vote);
                assert(curve.gear == i + 1);
                if (row->last_gear) {
                    assert(result == ACE6_UFCS_CURVE_EXIT && !vote);
                } else {
                    assert(result == ACE6_UFCS_CURVE_ACTIVE && vote == row + 1);
                }
            }
        }
    }
    assert(rows == 330);
    assert(timed_rows == 18);

    start = curve_start();
    start.ui_soc = 91;
    assert(!ace6_ufcs_curve_begin(&curve, monitor_session, &start, 0));
    start.allowed_soc = 90;
    assert(ace6_ufcs_curve_begin(&curve, monitor_session, &start, 0));
    assert(curve.profile == &ace6_ufcs_oplus_curve[5][4]);
    start.ui_soc = 92;
    assert(!ace6_ufcs_curve_begin(&curve, monitor_session, &start, 0));
    start = curve_start();
    start.shell_decic = -1;
    assert(!ace6_ufcs_curve_begin(&curve, monitor_session, &start, 0));
    start.shell_decic = 510;
    assert(!ace6_ufcs_curve_begin(&curve, monitor_session, &start, 0));
    start.shell_decic = 350;
    start.temp_region = 5;
    assert(ace6_ufcs_curve_begin(&curve, monitor_session, &start, 0));
    assert(curve.profile == &ace6_ufcs_oplus_curve[0][4]);
    start.shell_valid = false;
    assert(!ace6_ufcs_curve_begin(&curve, monitor_session, &start, 0));
}

static void
test_ufcs_curve_progression(void)
{
    struct ace6_ufcs_curve curve;
    struct ace6_ufcs_curve_start start = curve_start();
    const struct ace6_ufcs_curve_row *vote;
    assert(ace6_ufcs_curve_begin(&curve, monitor_session, &start, 0));
    assert(ace6_ufcs_curve_step(&curve, monitor_session, 4100, 29999, &vote) == ACE6_UFCS_CURVE_ACTIVE);
    assert(vote->ibus_ma == 10950 && vote->cell_mv == 4100 && vote->dwell_seconds == 30);
    assert(ace6_ufcs_curve_step(&curve, monitor_session, 4100, 30000, &vote) == ACE6_UFCS_CURVE_ACTIVE);
    assert(curve.gear == 0);
    assert(ace6_ufcs_curve_step(&curve, monitor_session, 4100, 30004, &vote) == ACE6_UFCS_CURVE_ACTIVE);
    assert(curve.gear == 1 && vote->ibus_ma == 10200 && vote->dwell_seconds == 180);
    assert(ace6_ufcs_curve_step(&curve, monitor_session, 4121, 30400, &vote) == ACE6_UFCS_CURVE_ACTIVE);
    assert(ace6_ufcs_curve_step(&curve, monitor_session, 4120, 32800, &vote) == ACE6_UFCS_CURVE_ACTIVE);
    assert(ace6_ufcs_curve_step(&curve, monitor_session, 4121, 32900, &vote) == ACE6_UFCS_CURVE_ACTIVE);
    assert(ace6_ufcs_curve_step(&curve, monitor_session, 4121, 35400, &vote) == ACE6_UFCS_CURVE_ACTIVE);
    assert(curve.gear == 1);
    assert(ace6_ufcs_curve_step(&curve, monitor_session, 4121, 35404, &vote) == ACE6_UFCS_CURVE_ACTIVE);
    assert(curve.gear == 2 && vote->ibus_ma == 10000 && curve.deadline == 0);
    assert(ace6_ufcs_curve_step(&curve, monitor_session, 4120, 36000, &vote) == ACE6_UFCS_CURVE_ACTIVE);
    assert(curve.gear == 2);

    const struct ace6_ufcs_session_id replacement = { .attachment = 9, .transport = monitor_session.transport };
    assert(ace6_ufcs_curve_step(&curve, replacement, 4121, 36004, &vote) == ACE6_UFCS_CURVE_INVALID);
    assert(!vote && !curve.profile);
    assert(ace6_ufcs_curve_begin(&curve, replacement, &start, 36004));
    assert(curve.gear == 0 && !curve.over_deadline);
    assert(ace6_ufcs_curve_step(&curve, replacement, 4121, 36003, &vote) == ACE6_UFCS_CURVE_INVALID);
    assert(!vote);
}

static void
test_ufcs_curve_tail(void)
{
    struct ace6_ufcs_curve curve;
    struct ace6_ufcs_curve_start start = curve_start();
    const struct ace6_ufcs_curve_row *vote;
    start.shell_decic = 440;
    start.highest_cell_mv = 4130;
    assert(ace6_ufcs_curve_begin(&curve, monitor_session, &start, 0));
    assert(ace6_ufcs_curve_step(&curve, monitor_session, 4131, 100, &vote) == ACE6_UFCS_CURVE_ACTIVE);
    assert(vote->last_gear && vote->ibus_ma == 500);
    assert(ace6_ufcs_curve_step(&curve, monitor_session, 4130, 2500, &vote) == ACE6_UFCS_CURVE_ACTIVE);
    assert(!curve.over_deadline);
    assert(ace6_ufcs_curve_step(&curve, monitor_session, 4131, 2600, &vote) == ACE6_UFCS_CURVE_ACTIVE);
    assert(ace6_ufcs_curve_step(&curve, monitor_session, 4131, 5100, &vote) == ACE6_UFCS_CURVE_ACTIVE);
    assert(ace6_ufcs_curve_step(&curve, monitor_session, 4131, 5104, &vote) == ACE6_UFCS_CURVE_EXIT);
    assert(!vote);
    assert(ace6_ufcs_curve_step(&curve, monitor_session, 4130, 6000, &vote) == ACE6_UFCS_CURVE_EXIT);
    assert(!vote);
}

static void
test_ufcs_charge_temperature(void)
{
    static const struct {
        int32_t gauge, shell_mc, hot, warm, compensation, expected;
        bool shell_valid, wired, wireless, power_off, reverse;
    } cases[] = {
        { 173, 18777, 530, 450,  0, 173, true,  true,  false, false, false },
        { 320, 36000, 530, 450,  0, 320, true,  true,  false, false, false },
        { 321, 36999, 530, 450,  0, 369, true,  true,  false, false, false },
        { 350, 20000, 530, 450,  0, 350, true,  true,  false, false, false },
        { 350, 20100, 530, 450, 12, 189, true,  true,  false, false, false },
        { 350, 49900, 530, 450,  0, 499, true,  true,  false, false, false },
        { 350, 50000, 530, 450,  0, 350, true,  true,  false, false, false },
        { 440, 40000, 530, 440,  0, 400, true,  true,  false, false, false },
        { 441, 40000, 530, 440,  0, 441, true,  true,  false, false, false },
        { 530, 50000, 530, 550,  0, 530, true,  true,  false, false, false },
        { 600, 55000, 650, 650,  0, 600, true,  true,  false, false, false },
        { 345, 41000, 530, 450,  0, 345, false, true,  false, false, false },
        { 345, 41000, 530, 450,  0, 345, true,  false, false, false, false },
        { 345, 41000, 530, 450,  0, 345, true,  true,  true,  false, false },
        { 345, 41000, 530, 450,  0, 345, true,  true,  false, true,  false },
        { 345, 41000, 530, 450,  0, 410, true,  false, false, false, true  },
        { 249, 35000, 530, 450, 12, 237, true,  true,  false, false, false },
        { 250, 35000, 530, 450, 12, 250, true,  true,  false, false, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const struct ace6_ufcs_temperature_inputs inputs = {
            .gauge_decic = cases[i].gauge, .shell_back_mc = cases[i].shell_mc,
            .stock_hot_decic = cases[i].hot, .dynamic_warm_decic = cases[i].warm,
            .bms_heat_compensation_decic = cases[i].compensation,
            .gauge_valid = true,
            .shell_state = cases[i].shell_valid ? ACE6_UFCS_SHELL_VALID : ACE6_UFCS_SHELL_READ_FAILED,
            .wired_online = cases[i].wired, .wireless_online = cases[i].wireless,
            .power_off_charging = cases[i].power_off, .high_reverse_charging = cases[i].reverse,
        };
        int32_t temp;
        assert(ace6_ufcs_charge_temperature(&inputs, &temp));
        assert(temp == cases[i].expected);
    }
    int32_t temp = 369;
    const struct ace6_ufcs_temperature_inputs invalid = { .shell_state = ACE6_UFCS_SHELL_VALID, .shell_back_mc = 36900 };
    assert(!ace6_ufcs_charge_temperature(&invalid, &temp) && !temp);
    struct ace6_ufcs_temperature_inputs unavailable = {
        .gauge_valid = true, .gauge_decic = 321, .stock_hot_decic = 530, .dynamic_warm_decic = 450, .wired_online = true,
    };
    assert(!ace6_ufcs_charge_temperature(&unavailable, &temp) && !temp);
    unavailable.gauge_decic = 320;
    assert(ace6_ufcs_charge_temperature(&unavailable, &temp) && temp == 320);
    const struct ace6_ufcs_temperature_inputs overflow = {
        .gauge_valid = true, .gauge_decic = 200, .bms_heat_compensation_decic = (-2147483647 - 1),
    };
    assert(!ace6_ufcs_charge_temperature(&overflow, &temp) && !temp);
    puts("UFCS temperature input: stock source selection, thermal boundaries and compensation passed");
}

static void
test_ufcs_curve_monitor_vote(void)
{
    struct ace6_ufcs_curve curve;
    struct ace6_ufcs_curve_start start = curve_start();
    struct ace6_ufcs_monitor monitor = { 0 };
    struct ace6_ufcs_monitor_sample sample = monitor_sample(1000);
    const struct ace6_ufcs_curve_row *vote;
    uint32_t ceiling;
    const struct ace6_ufcs_temperature_inputs temperatures = {
        .gauge_decic = 345, .shell_back_mc = 41000, .stock_hot_decic = 530, .dynamic_warm_decic = 450,
        .gauge_valid = true, .shell_state = ACE6_UFCS_SHELL_VALID, .wired_online = true,
    };
    sample.temperature_valid = ace6_ufcs_charge_temperature(&temperatures, &sample.shell_temp_decic);
    assert(sample.temperature_valid && sample.shell_temp_decic == 410);
    start.shell_decic = sample.shell_temp_decic;
    assert(ace6_ufcs_monitor_begin(&monitor, monitor_session, monitor_session, ACE6_UFCS_VERIFIED, 1000, &sample.btb));
    assert(ace6_ufcs_curve_begin(&curve, monitor.session, &start, 1000));
    assert(curve.profile == &ace6_ufcs_oplus_curve[0][5]);
    assert(ace6_ufcs_curve_step(&curve, monitor.session, 4000, 1000, &vote) == ACE6_UFCS_CURVE_ACTIVE);
    sample.strategy_ma = vote->ibus_ma;
    assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, vote->vbus_mv, 1000, &ceiling) == ACE6_UFCS_MONITOR_LIMIT);
    assert(ceiling == 9100 && ceiling < vote->ibus_ma);
    sample.connector_safe = false;
    assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, vote->vbus_mv, 1000, &ceiling) == ACE6_UFCS_MONITOR_STOP);
    assert(!ceiling);
    assert(ace6_ufcs_monitor_finish_stop(&monitor, true, true, true));
    assert(ace6_ufcs_monitor_begin(&monitor, monitor_session, monitor_session, ACE6_UFCS_VERIFIED, 1000, &sample.btb));
    sample.connector_safe = true;
    start.shell_decic = 440;
    start.highest_cell_mv = 4131;
    assert(ace6_ufcs_curve_begin(&curve, monitor.session, &start, 1000));
    assert(ace6_ufcs_curve_step(&curve, monitor.session, 4131, 1000, &vote) == ACE6_UFCS_CURVE_ACTIVE);
    assert(ace6_ufcs_curve_step(&curve, monitor.session, 4131, 3504, &vote) == ACE6_UFCS_CURVE_EXIT);
    sample = monitor_sample(3504);
    sample.strategy_ma = vote ? vote->ibus_ma : 0;
    assert(ace6_ufcs_monitor_poll(&monitor, &monitor_caps, &sample, 11000, 3504, &ceiling) == ACE6_UFCS_MONITOR_STOP);
    assert(!ceiling);
    puts("UFCS curve: 42 stock profiles, gear timing, tail exit and independent stop passed");
}
