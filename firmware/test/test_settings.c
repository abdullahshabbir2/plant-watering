#include "unity.h"
#include "settings.h"

#include <string.h>

static app_settings_t s;
static char why[64];

void setUp(void)
{
    settings_defaults(&s);
}
void tearDown(void)
{
}

static void test_defaults_valid(void)
{
    TEST_ASSERT_TRUE(settings_validate(&s, why, sizeof(why)));
    TEST_ASSERT_EQUAL_STRING("ok", why);
    TEST_ASSERT_EQUAL_UINT16(60, s.sample_period_s);
    TEST_ASSERT_EQUAL_STRING("plantwater", s.hostname);
}

static void test_rejects_bad_periods(void)
{
    s.sample_period_s = 1;
    TEST_ASSERT_FALSE(settings_validate(&s, why, sizeof(why)));
    settings_defaults(&s);
    s.log_period_s = 30;
    TEST_ASSERT_FALSE(settings_validate(&s, why, sizeof(why)));
    settings_defaults(&s);
    s.sample_period_s = 900;
    s.log_period_s = 600; /* must not log faster than we sample */
    TEST_ASSERT_FALSE(settings_validate(&s, why, sizeof(why)));
}

static void test_rejects_bad_pot_config(void)
{
    s.pot[2].high_pct = 20;
    TEST_ASSERT_FALSE(settings_validate(&s, why, sizeof(why)));
    TEST_ASSERT_EQUAL_STRING("pot 3 config invalid", why);
}

static void test_ota_url_must_be_https(void)
{
    strcpy(s.ota_url, "http://example.com/fw.bin");
    TEST_ASSERT_FALSE(settings_validate(&s, why, sizeof(why)));
    strcpy(s.ota_url, "https://example.com/fw.bin");
    TEST_ASSERT_TRUE(settings_validate(&s, why, sizeof(why)));
}

static void test_hostname_rules(void)
{
    strcpy(s.hostname, "Plant");
    TEST_ASSERT_FALSE(settings_validate(&s, NULL, 0));
    strcpy(s.hostname, "-plant");
    TEST_ASSERT_FALSE(settings_validate(&s, NULL, 0));
    strcpy(s.hostname, "balcony-2");
    TEST_ASSERT_TRUE(settings_validate(&s, NULL, 0));
}

static void test_unterminated_strings_rejected(void)
{
    memset(s.tz, 'A', sizeof(s.tz));
    TEST_ASSERT_FALSE(settings_validate(&s, why, sizeof(why)));
}

static void test_token_format_and_compare(void)
{
    const char *tok = "0123456789abcdef0123456789abcdef";
    TEST_ASSERT_TRUE(settings_token_well_formed(tok));
    TEST_ASSERT_FALSE(settings_token_well_formed("0123456789ABCDEF0123456789abcdef"));
    TEST_ASSERT_FALSE(settings_token_well_formed("abc"));
    strcpy(s.api_token, tok);
    TEST_ASSERT_TRUE(settings_validate(&s, why, sizeof(why)));
    TEST_ASSERT_TRUE(settings_token_equal(tok, "0123456789abcdef0123456789abcdef"));
    TEST_ASSERT_FALSE(settings_token_equal(tok, "0123456789abcdef0123456789abcdee"));
    TEST_ASSERT_FALSE(settings_token_equal(tok, "0123"));
    TEST_ASSERT_FALSE(settings_token_equal("", ""));
    TEST_ASSERT_FALSE(settings_token_equal(NULL, tok));
}

static void test_version_mismatch(void)
{
    s.version = 1;
    TEST_ASSERT_FALSE(settings_validate(&s, why, sizeof(why)));
    TEST_ASSERT_FALSE(settings_validate(NULL, why, sizeof(why)));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_defaults_valid);
    RUN_TEST(test_rejects_bad_periods);
    RUN_TEST(test_rejects_bad_pot_config);
    RUN_TEST(test_ota_url_must_be_https);
    RUN_TEST(test_hostname_rules);
    RUN_TEST(test_unterminated_strings_rejected);
    RUN_TEST(test_token_format_and_compare);
    RUN_TEST(test_version_mismatch);
    return UNITY_END();
}
