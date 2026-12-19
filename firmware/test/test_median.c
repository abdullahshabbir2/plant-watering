#include "unity.h"
#include "median.h"

void setUp(void)
{
}
void tearDown(void)
{
}

static void test_single_sample(void)
{
    uint16_t b[1] = {42};
    TEST_ASSERT_EQUAL_UINT16(42, median_u16(b, 1));
}

static void test_odd_window_rejects_spikes(void)
{
    uint16_t b[9] = {1200, 1210, 4095, 1190, 1205, 0, 1199, 1201, 1203};
    TEST_ASSERT_EQUAL_UINT16(1201, median_u16(b, 9));
}

static void test_even_window_returns_lower_middle(void)
{
    uint16_t b[4] = {40, 10, 30, 20};
    TEST_ASSERT_EQUAL_UINT16(20, median_u16(b, 4));
}

static void test_sorted_in_place(void)
{
    uint16_t b[5] = {5, 4, 3, 2, 1};
    (void)median_u16(b, 5);
    for (int i = 0; i < 5; i++) {
        TEST_ASSERT_EQUAL_UINT16(i + 1, b[i]);
    }
}

static void test_invalid_arguments(void)
{
    uint16_t b[MEDIAN_MAX_WINDOW + 1] = {0};
    TEST_ASSERT_EQUAL_UINT16(0, median_u16(NULL, 3));
    TEST_ASSERT_EQUAL_UINT16(0, median_u16(b, 0));
    TEST_ASSERT_EQUAL_UINT16(0, median_u16(b, MEDIAN_MAX_WINDOW + 1));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_single_sample);
    RUN_TEST(test_odd_window_rejects_spikes);
    RUN_TEST(test_even_window_returns_lower_middle);
    RUN_TEST(test_sorted_in_place);
    RUN_TEST(test_invalid_arguments);
    return UNITY_END();
}
