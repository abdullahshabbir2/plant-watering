#include "unity.h"
#include "watering.h"

#include <string.h>

static watering_ctrl_t ctrl;
static watering_inputs_t in;

static void reset(void)
{
    pot_config_t cfg[WATERING_MAX_POTS];
    for (int p = 0; p < (int)WATERING_MAX_POTS; p++) {
        cfg[p] = watering_default_config();
        cfg[p].soak_ms = 60000U; /* keep tests short */
    }
    watering_init(&ctrl, cfg, 0);
    memset(&in, 0, sizeof(in));
    in.reservoir_ok = true;
    for (int p = 0; p < (int)WATERING_MAX_POTS; p++) {
        in.moisture_valid[p] = true;
        in.moisture_pct[p] = 50; /* inside the 35..55 band */
    }
}

void setUp(void)
{
    reset();
}
void tearDown(void)
{
}

static watering_output_t tick(uint64_t now)
{
    in.now_ms = now;
    return watering_step(&ctrl, &in);
}

static void test_defaults_are_valid(void)
{
    pot_config_t c = watering_default_config();
    TEST_ASSERT_TRUE(watering_config_valid(&c));
    c.low_pct = 60;
    TEST_ASSERT_FALSE(watering_config_valid(&c)); /* low above high */
    c = watering_default_config();
    c.max_pump_ms = 20000;
    TEST_ASSERT_FALSE(watering_config_valid(&c)); /* above the 10 s hard limit */
    c = watering_default_config();
    c.high_pct = 38; /* less than 5 points of hysteresis */
    TEST_ASSERT_FALSE(watering_config_valid(&c));
    TEST_ASSERT_FALSE(watering_config_valid(NULL));
}

static void test_inside_band_does_nothing(void)
{
    for (uint64_t t = 0; t < 600000; t += 1000) {
        watering_output_t o = tick(t);
        TEST_ASSERT_EQUAL_INT8(WATERING_NO_POT, o.run_pot);
    }
    TEST_ASSERT_EQUAL(POT_IDLE, ctrl.rt[0].state);
}

static void test_dry_pot_gets_burst_capped_at_10s(void)
{
    in.moisture_pct[1] = 20;
    watering_output_t o = tick(1000);
    TEST_ASSERT_EQUAL_INT8(1, o.run_pot);
    TEST_ASSERT_EQUAL_UINT32(10000, o.run_budget_ms);
    TEST_ASSERT_TRUE(o.events & WEV_BURST_START);

    o = tick(6000);
    TEST_ASSERT_EQUAL_INT8(1, o.run_pot);
    TEST_ASSERT_EQUAL_UINT32(5000, o.run_budget_ms);

    o = tick(11000);
    TEST_ASSERT_EQUAL_INT8(WATERING_NO_POT, o.run_pot);
    TEST_ASSERT_TRUE(o.events & WEV_BURST_STOP);
    TEST_ASSERT_EQUAL(STOP_BURST_TIME, o.stop_reason);
    TEST_ASSERT_EQUAL(POT_SOAKING, ctrl.rt[1].state);
    /* 10 s at 2.0 ml/s */
    TEST_ASSERT_EQUAL_UINT32(20, watering_used_today_ml(&ctrl, 1));
}

static void test_soak_delay_then_rewater_until_high(void)
{
    in.moisture_pct[0] = 30;
    (void)tick(0);
    (void)tick(10000); /* burst ends */
    TEST_ASSERT_EQUAL(POT_SOAKING, ctrl.rt[0].state);

    in.moisture_pct[0] = 45; /* above low, below high */
    for (uint64_t t = 11000; t < 70000; t += 1000) {
        watering_output_t o = tick(t);
        TEST_ASSERT_EQUAL_INT8(WATERING_NO_POT, o.run_pot);
    }
    watering_output_t o = tick(70000); /* 60 s soak elapsed: recheck, still < high */
    TEST_ASSERT_EQUAL_INT8(0, o.run_pot);

    in.moisture_pct[0] = 56; /* reached high mid burst */
    o = tick(73000);
    TEST_ASSERT_EQUAL_INT8(WATERING_NO_POT, o.run_pot);
    TEST_ASSERT_EQUAL(STOP_REACHED_HIGH, o.stop_reason);
    TEST_ASSERT_EQUAL(POT_IDLE, ctrl.rt[0].state);
    TEST_ASSERT_EQUAL_UINT32(2, ctrl.rt[0].bursts_today);
    TEST_ASSERT_EQUAL_UINT32(26, watering_used_today_ml(&ctrl, 0)); /* 10 s + 3 s */
}

static void test_hysteresis_no_retrigger_between_low_and_high(void)
{
    in.moisture_pct[2] = 30;
    (void)tick(0);
    in.moisture_pct[2] = 60;
    (void)tick(2000); /* reached high */
    TEST_ASSERT_EQUAL(POT_IDLE, ctrl.rt[2].state);
    in.moisture_pct[2] = 40; /* dried a bit but still >= low */
    for (uint64_t t = 3000; t < 3600000; t += 60000) {
        TEST_ASSERT_EQUAL_INT8(WATERING_NO_POT, tick(t).run_pot);
    }
}

static void test_only_one_pot_at_a_time_driest_first(void)
{
    in.moisture_pct[0] = 30;
    in.moisture_pct[1] = 10;
    in.moisture_pct[2] = 20;
    watering_output_t o = tick(0);
    TEST_ASSERT_EQUAL_INT8(1, o.run_pot);
    TEST_ASSERT_EQUAL(POT_PENDING, ctrl.rt[0].state);
    TEST_ASSERT_EQUAL(POT_PENDING, ctrl.rt[2].state);

    o = tick(10000); /* pot 1 done */
    TEST_ASSERT_EQUAL_INT8(WATERING_NO_POT, o.run_pot);
    o = tick(12000); /* pump rest period */
    TEST_ASSERT_EQUAL_INT8(WATERING_NO_POT, o.run_pot);
    o = tick(15000);
    TEST_ASSERT_EQUAL_INT8(2, o.run_pot); /* next driest */
}

static void test_dry_run_lockout_blocks_and_stops(void)
{
    in.moisture_pct[0] = 10;
    in.reservoir_ok = false;
    watering_output_t o = tick(0);
    TEST_ASSERT_TRUE(o.dry_run_lockout);
    TEST_ASSERT_TRUE(o.events & WEV_DRY_RUN);
    TEST_ASSERT_EQUAL_INT8(WATERING_NO_POT, o.run_pot);
    o = tick(1000);
    TEST_ASSERT_FALSE(o.events & WEV_DRY_RUN); /* edge only */

    in.reservoir_ok = true;
    o = tick(2000);
    TEST_ASSERT_EQUAL_INT8(0, o.run_pot);
    in.reservoir_ok = false; /* runs dry mid burst */
    o = tick(3000);
    TEST_ASSERT_EQUAL_INT8(WATERING_NO_POT, o.run_pot);
    TEST_ASSERT_EQUAL(STOP_RESERVOIR, o.stop_reason);
}

static void test_pump_fault_stops_and_blocks(void)
{
    in.moisture_pct[0] = 10;
    (void)tick(0);
    in.pump_fault = true;
    watering_output_t o = tick(1000);
    TEST_ASSERT_EQUAL(STOP_PUMP_FAULT, o.stop_reason);
    for (uint64_t t = 2000; t < 300000; t += 5000) {
        TEST_ASSERT_EQUAL_INT8(WATERING_NO_POT, tick(t).run_pot);
    }
}

static void test_sensor_fault_stops_and_recovers(void)
{
    in.moisture_pct[0] = 10;
    (void)tick(0);
    in.moisture_valid[0] = false;
    watering_output_t o = tick(1000);
    TEST_ASSERT_EQUAL(STOP_SENSOR, o.stop_reason);
    TEST_ASSERT_EQUAL(POT_SENSOR_FAULT, ctrl.rt[0].state);
    TEST_ASSERT_TRUE(o.events & WEV_SENSOR_FAULT);

    in.moisture_valid[1] = false; /* idle pot faults too */
    o = tick(2000);
    TEST_ASSERT_EQUAL(POT_SENSOR_FAULT, ctrl.rt[1].state);
    TEST_ASSERT_TRUE(o.events & WEV_SENSOR_FAULT);

    in.moisture_valid[0] = true;
    (void)tick(3000);
    TEST_ASSERT_EQUAL(POT_IDLE, ctrl.rt[0].state);
    o = tick(7000); /* rest elapsed, still dry */
    TEST_ASSERT_EQUAL_INT8(0, o.run_pot);
}

static void test_daily_cap_limits_volume_and_resets_next_day(void)
{
    pot_config_t c = watering_default_config();
    c.soak_ms = 10000;
    c.daily_cap_ml = 50; /* 25 s of pump at 2 ml/s */
    TEST_ASSERT_TRUE(watering_set_config(&ctrl, 0, &c, 0));
    in.moisture_pct[0] = 5; /* never gets wet in this test */
    in.day_index = 100;

    uint64_t t = 0;
    uint32_t run_ms = 0;
    for (; t < 3600000; t += 500) {
        watering_output_t o = tick(t);
        if (o.run_pot == 0) {
            run_ms += 500;
        }
    }
    TEST_ASSERT_EQUAL(POT_CAPPED, ctrl.rt[0].state);
    TEST_ASSERT_EQUAL_UINT32(50, watering_used_today_ml(&ctrl, 0));
    TEST_ASSERT_UINT32_WITHIN(500, 25000, run_ms);
    TEST_ASSERT_EQUAL_UINT32(3, ctrl.rt[0].bursts_today); /* 10 + 10 + 5 s */

    TEST_ASSERT_FALSE(watering_request_manual(&ctrl, 0, 5000)); /* capped */

    in.day_index = 101;
    watering_output_t o = tick(t);
    TEST_ASSERT_TRUE(o.events & WEV_DAY_ROLLOVER);
    TEST_ASSERT_EQUAL_UINT32(0, watering_used_today_ml(&ctrl, 0));
    o = tick(t + 1000);
    TEST_ASSERT_EQUAL_INT8(0, o.run_pot);
}

static void test_manual_burst_ignores_band_but_obeys_limits(void)
{
    TEST_ASSERT_TRUE(watering_request_manual(&ctrl, 2, 60000)); /* asks 60 s */
    watering_output_t o = tick(0);
    TEST_ASSERT_EQUAL_INT8(2, o.run_pot);
    TEST_ASSERT_EQUAL_UINT32(10000, o.run_budget_ms); /* clamped */
    in.moisture_pct[2] = 90;                          /* manual bursts do not stop at high */
    o = tick(4000);
    TEST_ASSERT_EQUAL_INT8(2, o.run_pot);
    o = tick(10000);
    TEST_ASSERT_EQUAL(STOP_BURST_TIME, o.stop_reason);
    TEST_ASSERT_EQUAL(POT_IDLE, ctrl.rt[2].state); /* no automatic follow up */

    TEST_ASSERT_FALSE(watering_request_manual(&ctrl, 3, 5000));
    TEST_ASSERT_FALSE(watering_request_manual(&ctrl, 0, 100)); /* too short */
}

static void test_manual_blocked_by_dry_reservoir(void)
{
    in.reservoir_ok = false;
    TEST_ASSERT_TRUE(watering_request_manual(&ctrl, 0, 3000));
    for (uint64_t t = 0; t < 20000; t += 1000) {
        TEST_ASSERT_EQUAL_INT8(WATERING_NO_POT, tick(t).run_pot);
    }
    in.reservoir_ok = true;
    TEST_ASSERT_EQUAL_INT8(0, tick(21000).run_pot);
}

static void test_disable_stops_running_pot(void)
{
    in.moisture_pct[0] = 10;
    (void)tick(0);
    pot_config_t c = watering_default_config();
    c.enabled = false;
    TEST_ASSERT_TRUE(watering_set_config(&ctrl, 0, &c, 500));
    watering_output_t o = tick(1000);
    TEST_ASSERT_EQUAL(STOP_DISABLED, o.stop_reason);
    TEST_ASSERT_EQUAL(POT_DISABLED, ctrl.rt[0].state);
    for (uint64_t t = 2000; t < 60000; t += 1000) {
        TEST_ASSERT_EQUAL_INT8(WATERING_NO_POT, tick(t).run_pot);
    }
    c.enabled = true;
    TEST_ASSERT_TRUE(watering_set_config(&ctrl, 0, &c, 60000));
    TEST_ASSERT_EQUAL_INT8(0, tick(61000).run_pot);
}

static void test_invalid_config_at_init_disables_pot(void)
{
    pot_config_t cfg[WATERING_MAX_POTS];
    for (int p = 0; p < (int)WATERING_MAX_POTS; p++) {
        cfg[p] = watering_default_config();
    }
    cfg[1].max_pump_ms = 60000;
    watering_init(&ctrl, cfg, 0);
    TEST_ASSERT_EQUAL(POT_DISABLED, ctrl.rt[1].state);
    TEST_ASSERT_FALSE(ctrl.cfg[1].enabled);
    TEST_ASSERT_EQUAL(POT_IDLE, ctrl.rt[0].state);
    TEST_ASSERT_FALSE(watering_set_config(&ctrl, 0, &cfg[1], 0));
}

static void test_late_tick_never_overcounts_water(void)
{
    in.moisture_pct[0] = 10;
    (void)tick(0);
    (void)tick(30000); /* control task was late; pump driver cut at 10 s */
    TEST_ASSERT_EQUAL_UINT32(20, watering_used_today_ml(&ctrl, 0));
}

static void test_names(void)
{
    TEST_ASSERT_EQUAL_STRING("soaking", watering_state_str(POT_SOAKING));
    TEST_ASSERT_EQUAL_STRING("daily_cap", watering_stop_str(STOP_DAILY_CAP));
    TEST_ASSERT_EQUAL_STRING("unknown", watering_state_str((pot_state_t)42));
}

/* Simulated six week run: evaporation model, one pot per profile. Every burst
 * must respect 10 s, total per day must respect the cap, and moisture must
 * stay inside the band most of the time once the controller has caught up. */
static void test_long_simulation_respects_all_limits(void)
{
    pot_config_t cfg[WATERING_MAX_POTS];
    for (int p = 0; p < (int)WATERING_MAX_POTS; p++) {
        cfg[p] = watering_default_config();
    }
    watering_init(&ctrl, cfg, 0);
    double m[3] = {40.0, 60.0, 30.0};
    const double dry_per_min[3] = {0.010, 0.020, 0.030}; /* % per minute */
    const double wet_per_s[3] = {0.45, 0.40, 0.35};      /* % per second of pump */
    uint32_t in_band[3] = {0}, samples = 0, longest_burst = 0, cur_burst = 0;
    uint32_t max_day_ml = 0;
    const uint64_t step = 1000;
    const uint64_t end = 42ULL * 24 * 3600 * 1000;

    for (uint64_t t = 0; t < end; t += step) {
        in.now_ms = t;
        in.day_index = (uint32_t)(t / (24ULL * 3600 * 1000));
        for (int p = 0; p < 3; p++) {
            in.moisture_pct[p] = (uint8_t)(m[p] + 0.5);
        }
        watering_output_t o = watering_step(&ctrl, &in);
        for (int p = 0; p < 3; p++) {
            m[p] -= dry_per_min[p] / 60.0;
            if (o.run_pot == p) {
                m[p] += wet_per_s[p];
            }
            if (m[p] < 0)
                m[p] = 0;
            if (m[p] > 100)
                m[p] = 100;
            uint32_t ml = watering_used_today_ml(&ctrl, (uint8_t)p);
            if (ml > max_day_ml)
                max_day_ml = ml;
        }
        cur_burst = (o.run_pot >= 0) ? cur_burst + 1000 : 0;
        if (cur_burst > longest_burst)
            longest_burst = cur_burst;
        if (t > 24ULL * 3600 * 1000 && (t % 60000) == 0) {
            samples++;
            for (int p = 0; p < 3; p++) {
                if (m[p] >= 34.0 && m[p] <= 60.0)
                    in_band[p]++;
            }
        }
    }
    TEST_ASSERT_TRUE(longest_burst <= 10000);
    TEST_ASSERT_TRUE(max_day_ml <= 500);
    for (int p = 0; p < 3; p++) {
        TEST_ASSERT_TRUE_MESSAGE(in_band[p] * 100 >= samples * 95, "pot left the band >5%");
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_defaults_are_valid);
    RUN_TEST(test_inside_band_does_nothing);
    RUN_TEST(test_dry_pot_gets_burst_capped_at_10s);
    RUN_TEST(test_soak_delay_then_rewater_until_high);
    RUN_TEST(test_hysteresis_no_retrigger_between_low_and_high);
    RUN_TEST(test_only_one_pot_at_a_time_driest_first);
    RUN_TEST(test_dry_run_lockout_blocks_and_stops);
    RUN_TEST(test_pump_fault_stops_and_blocks);
    RUN_TEST(test_sensor_fault_stops_and_recovers);
    RUN_TEST(test_daily_cap_limits_volume_and_resets_next_day);
    RUN_TEST(test_manual_burst_ignores_band_but_obeys_limits);
    RUN_TEST(test_manual_blocked_by_dry_reservoir);
    RUN_TEST(test_disable_stops_running_pot);
    RUN_TEST(test_invalid_config_at_init_disables_pot);
    RUN_TEST(test_late_tick_never_overcounts_water);
    RUN_TEST(test_names);
    RUN_TEST(test_long_simulation_respects_all_limits);
    return UNITY_END();
}
