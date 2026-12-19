#include "unity.h"
#include "pump_guard.h"

static pump_guard_t g;

void setUp(void)
{
    pump_guard_init(&g, 10500, 3000);
}
void tearDown(void)
{
}

static void test_idle_is_always_ok(void)
{
    TEST_ASSERT_EQUAL(PUMP_GUARD_OK, pump_guard_check(&g, 1000000));
    TEST_ASSERT_TRUE(pump_guard_may_start(&g));
}

static void test_fed_run_within_limit_is_ok(void)
{
    TEST_ASSERT_TRUE(pump_guard_on_start(&g, 1000));
    for (uint64_t t = 1000; t <= 11000; t += 1000) {
        pump_guard_feed(&g, t);
        TEST_ASSERT_EQUAL(PUMP_GUARD_OK, pump_guard_check(&g, t + 250));
    }
    TEST_ASSERT_EQUAL_UINT32(10000, pump_guard_on_stop(&g, 11000));
    TEST_ASSERT_FALSE(g.running);
}

static void test_runtime_limit_cuts_without_latching(void)
{
    TEST_ASSERT_TRUE(pump_guard_on_start(&g, 0));
    for (uint64_t t = 0; t <= 10500; t += 500) {
        pump_guard_feed(&g, t);
        TEST_ASSERT_EQUAL(PUMP_GUARD_OK, pump_guard_check(&g, t));
    }
    pump_guard_feed(&g, 10750);
    TEST_ASSERT_EQUAL(PUMP_GUARD_CUT_RUNTIME, pump_guard_check(&g, 10750));
    (void)pump_guard_on_stop(&g, 10750);
    TEST_ASSERT_TRUE(pump_guard_may_start(&g));
    TEST_ASSERT_EQUAL_UINT32(1, g.runtime_trips);
}

static void test_stalled_control_task_latches_fault(void)
{
    TEST_ASSERT_TRUE(pump_guard_on_start(&g, 0));
    pump_guard_feed(&g, 1000);
    TEST_ASSERT_EQUAL(PUMP_GUARD_OK, pump_guard_check(&g, 4000));
    TEST_ASSERT_EQUAL(PUMP_GUARD_CUT_WATCHDOG, pump_guard_check(&g, 4001));
    (void)pump_guard_on_stop(&g, 4001);
    TEST_ASSERT_FALSE(pump_guard_may_start(&g));
    TEST_ASSERT_FALSE(pump_guard_on_start(&g, 5000));
    TEST_ASSERT_FALSE(g.running);
    pump_guard_clear_fault(&g);
    TEST_ASSERT_TRUE(pump_guard_on_start(&g, 6000));
}

static void test_watchdog_has_priority_over_runtime(void)
{
    TEST_ASSERT_TRUE(pump_guard_on_start(&g, 0));
    TEST_ASSERT_EQUAL(PUMP_GUARD_CUT_WATCHDOG, pump_guard_check(&g, 20000));
    TEST_ASSERT_TRUE(g.fault_latched);
}

static void test_stop_when_not_running_returns_zero(void)
{
    TEST_ASSERT_EQUAL_UINT32(0, pump_guard_on_stop(&g, 5000));
    TEST_ASSERT_EQUAL_UINT32(0, pump_guard_on_stop(NULL, 5000));
    TEST_ASSERT_FALSE(pump_guard_may_start(NULL));
    TEST_ASSERT_EQUAL(PUMP_GUARD_OK, pump_guard_check(NULL, 0));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_idle_is_always_ok);
    RUN_TEST(test_fed_run_within_limit_is_ok);
    RUN_TEST(test_runtime_limit_cuts_without_latching);
    RUN_TEST(test_stalled_control_task_latches_fault);
    RUN_TEST(test_watchdog_has_priority_over_runtime);
    RUN_TEST(test_stop_when_not_running_returns_zero);
    return UNITY_END();
}
