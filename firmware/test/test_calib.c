#include "unity.h"
#include "calib_math.h"

void setUp(void)
{
}
void tearDown(void)
{
}

static const calib_point_t CAL = {.dry_mv = 2400, .wet_mv = 1200};

static void test_endpoints_map_to_0_and_100(void)
{
    uint8_t pct = 255;
    TEST_ASSERT_EQUAL(CALIB_OK, calib_to_percent(&CAL, 2400, &pct));
    TEST_ASSERT_EQUAL_UINT8(0, pct);
    TEST_ASSERT_EQUAL(CALIB_OK, calib_to_percent(&CAL, 1200, &pct));
    TEST_ASSERT_EQUAL_UINT8(100, pct);
}

static void test_midpoint_and_rounding(void)
{
    uint8_t pct = 0;
    TEST_ASSERT_EQUAL(CALIB_OK, calib_to_percent(&CAL, 1800, &pct));
    TEST_ASSERT_EQUAL_UINT8(50, pct);
    /* 2394 mV is 0.5 % wet: rounds to 1 %, 2395 mV is 0.42 %: rounds to 0 % */
    TEST_ASSERT_EQUAL(CALIB_OK, calib_to_percent(&CAL, 2394, &pct));
    TEST_ASSERT_EQUAL_UINT8(1, pct);
    TEST_ASSERT_EQUAL(CALIB_OK, calib_to_percent(&CAL, 2395, &pct));
    TEST_ASSERT_EQUAL_UINT8(0, pct);
}

static void test_inside_margin_is_clamped(void)
{
    uint8_t pct = 77;
    /* span 1200 mV, margin 20 % = 240 mV */
    TEST_ASSERT_EQUAL(CALIB_OK, calib_to_percent(&CAL, 2600, &pct));
    TEST_ASSERT_EQUAL_UINT8(0, pct);
    TEST_ASSERT_EQUAL(CALIB_OK, calib_to_percent(&CAL, 1000, &pct));
    TEST_ASSERT_EQUAL_UINT8(100, pct);
}

static void test_out_of_range_raises_alert(void)
{
    uint8_t pct = 77;
    TEST_ASSERT_EQUAL(CALIB_ERR_RANGE, calib_to_percent(&CAL, 2700, &pct));
    TEST_ASSERT_EQUAL(CALIB_ERR_RANGE, calib_to_percent(&CAL, 900, &pct));
    TEST_ASSERT_EQUAL(CALIB_ERR_RANGE, calib_to_percent(&CAL, 3300, &pct)); /* floating */
    TEST_ASSERT_EQUAL(CALIB_ERR_RANGE, calib_to_percent(&CAL, 20, &pct));   /* shorted */
    TEST_ASSERT_EQUAL_UINT8(77, pct);                                       /* untouched on error */
}

static void test_validation(void)
{
    const calib_point_t inverted = {.dry_mv = 1200, .wet_mv = 2400};
    const calib_point_t narrow = {.dry_mv = 1500, .wet_mv = 1300};
    const calib_point_t too_high = {.dry_mv = 3200, .wet_mv = 1200};
    const calib_point_t too_low = {.dry_mv = 2000, .wet_mv = 50};
    const calib_point_t def = calib_default();
    TEST_ASSERT_EQUAL(CALIB_OK, calib_validate(&CAL));
    TEST_ASSERT_EQUAL(CALIB_OK, calib_validate(&def));
    TEST_ASSERT_EQUAL(CALIB_ERR_SPAN, calib_validate(&inverted));
    TEST_ASSERT_EQUAL(CALIB_ERR_SPAN, calib_validate(&narrow));
    TEST_ASSERT_EQUAL(CALIB_ERR_LIMITS, calib_validate(&too_high));
    TEST_ASSERT_EQUAL(CALIB_ERR_LIMITS, calib_validate(&too_low));
    TEST_ASSERT_EQUAL(CALIB_ERR_NULL, calib_validate(NULL));
}

static void test_invalid_calibration_never_yields_a_value(void)
{
    const calib_point_t inverted = {.dry_mv = 1200, .wet_mv = 2400};
    uint8_t pct = 9;
    TEST_ASSERT_EQUAL(CALIB_ERR_SPAN, calib_to_percent(&inverted, 1800, &pct));
    TEST_ASSERT_EQUAL(CALIB_ERR_NULL, calib_to_percent(&CAL, 1800, NULL));
    TEST_ASSERT_EQUAL_UINT8(9, pct);
}

static void test_monotonic_over_full_band(void)
{
    uint8_t prev = 0;
    for (uint16_t mv = 2400; mv >= 1200; mv -= 5) {
        uint8_t pct = 0;
        TEST_ASSERT_EQUAL(CALIB_OK, calib_to_percent(&CAL, mv, &pct));
        TEST_ASSERT_TRUE(pct >= prev);
        prev = pct;
    }
    TEST_ASSERT_EQUAL_UINT8(100, prev);
}

static void test_status_strings(void)
{
    TEST_ASSERT_EQUAL_STRING("ok", calib_status_str(CALIB_OK));
    TEST_ASSERT_EQUAL_STRING("reading out of range", calib_status_str(CALIB_ERR_RANGE));
    TEST_ASSERT_EQUAL_STRING("unknown", calib_status_str((calib_status_t)99));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_endpoints_map_to_0_and_100);
    RUN_TEST(test_midpoint_and_rounding);
    RUN_TEST(test_inside_margin_is_clamped);
    RUN_TEST(test_out_of_range_raises_alert);
    RUN_TEST(test_validation);
    RUN_TEST(test_invalid_calibration_never_yields_a_value);
    RUN_TEST(test_monotonic_over_full_band);
    RUN_TEST(test_status_strings);
    return UNITY_END();
}
