#include "unity.h"
#include "http_util.h"

#include <string.h>

void setUp(void)
{
}
void tearDown(void)
{
}

static void test_decode_plus_and_percent(void)
{
    char out[64];
    const char *in = "My+Home%20Wi-Fi%21";
    TEST_ASSERT_EQUAL_size_t(14, http_url_decode(in, strlen(in), out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("My Home Wi-Fi!", out);
}

static void test_decode_rejects_bad_escapes(void)
{
    char out[16];
    TEST_ASSERT_EQUAL_size_t((size_t)-1, http_url_decode("%G1", 3, out, sizeof(out)));
    TEST_ASSERT_EQUAL_size_t((size_t)-1, http_url_decode("abc%2", 5, out, sizeof(out)));
    TEST_ASSERT_EQUAL_size_t((size_t)-1, http_url_decode("a%00b", 5, out, sizeof(out)));
    TEST_ASSERT_EQUAL_size_t((size_t)-1,
                             http_url_decode("abcdef", 6, out, 6)); /* no room for NUL */
    TEST_ASSERT_EQUAL_size_t(5, http_url_decode("abcde", 5, out, 6));
}

static void test_form_lookup(void)
{
    char v[33];
    const char *body = "ssid=Casa+Rossi&pass=s3cr%26t%3D1&x";
    TEST_ASSERT_TRUE(http_form_get(body, "ssid", v, sizeof(v)));
    TEST_ASSERT_EQUAL_STRING("Casa Rossi", v);
    TEST_ASSERT_TRUE(http_form_get(body, "pass", v, sizeof(v)));
    TEST_ASSERT_EQUAL_STRING("s3cr&t=1", v);
    TEST_ASSERT_TRUE(http_form_get(body, "x", v, sizeof(v)));
    TEST_ASSERT_EQUAL_STRING("", v);
    TEST_ASSERT_FALSE(http_form_get(body, "ss", v, sizeof(v))); /* prefix is not a match */
    TEST_ASSERT_FALSE(http_form_get(body, "missing", v, sizeof(v)));
    TEST_ASSERT_FALSE(http_form_get("ssid=aaaaaaaaaa", "ssid", v, 4)); /* too long */
}

static void test_html_escape(void)
{
    char out[64];
    http_html_escape("<b>\"Tom's\" & co</b>", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("&lt;b&gt;&quot;Tom&#39;s&quot; &amp; co&lt;/b&gt;", out);
    char small[5];
    http_html_escape("a<b", small, sizeof(small)); /* truncates on entity boundary */
    TEST_ASSERT_EQUAL_STRING("a", small);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_decode_plus_and_percent);
    RUN_TEST(test_decode_rejects_bad_escapes);
    RUN_TEST(test_form_lookup);
    RUN_TEST(test_html_escape);
    return UNITY_END();
}
