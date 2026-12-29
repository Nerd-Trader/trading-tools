#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "common.h"

static void test_parse_marketcap_str(void)
{
    assert(parse_marketcap_str(NULL) == 0);
    assert(parse_marketcap_str("") == 0);
    assert(parse_marketcap_str("-") == 0);
    assert(parse_marketcap_str("N/A") == 0);
    assert(parse_marketcap_str("-5M") == 0);
    assert(parse_marketcap_str("123X") == 0);
    assert(parse_marketcap_str("12M trailing") == 0);

    assert(parse_marketcap_str("500") == 500);
    assert(parse_marketcap_str("1K") == 1000);
    assert(parse_marketcap_str("1.5k") == 1500);
    assert(parse_marketcap_str("9.23B") == 9230000000LL);
    assert(parse_marketcap_str("52.46B") == 52460000000LL);
    assert(parse_marketcap_str("0.5B") == 500000000LL);
    assert(parse_marketcap_str("12.5M") == 12500000LL);
    assert(parse_marketcap_str(" 2.5 t ") == 2500000000000LL);
}

static void test_marketplace_conversion(void)
{
    assert(strcmp(marketplace_to_str(MPLACE_NASDAQ), "NASDAQ") == 0);
    assert(strcmp(marketplace_to_str(MPLACE_NYSE), "NYSE") == 0);
    assert(strcmp(marketplace_to_str(MPLACE_OTCQB), "OTCQB") == 0);
    assert(strcmp(marketplace_to_str(MPLACE_OTCQX), "OTCQX") == 0);
    assert(strcmp(marketplace_to_str(MPLACE_PINK), "Pink") == 0);
    assert(strcmp(marketplace_to_str(MPLACE_UNKNOWN), "Unknown") == 0);

    assert(str_to_marketplace("NASDAQ") == MPLACE_NASDAQ);
    assert(str_to_marketplace("NYSE") == MPLACE_NYSE);
    assert(str_to_marketplace("OTCQB") == MPLACE_OTCQB);
    assert(str_to_marketplace("OTCQX") == MPLACE_OTCQX);
    assert(str_to_marketplace("Pink") == MPLACE_PINK);
    assert(str_to_marketplace("INVALID") == MPLACE_UNKNOWN);
    assert(str_to_marketplace(NULL) == MPLACE_UNKNOWN);
}

static void test_copy_str_bounded(void)
{
    char buf[8];

    copy_str_bounded(buf, sizeof(buf), "AAPL", 4);
    assert(strcmp(buf, "AAPL") == 0);

    copy_str_bounded(buf, sizeof(buf), "ABCDEFGHIJ", 10);
    assert(strcmp(buf, "ABCDEFG") == 0);

    copy_str_bounded(buf, sizeof(buf), NULL, 5);
    assert(strcmp(buf, "") == 0);

    copy_str_bounded(buf, sizeof(buf), "XYZ", 0);
    assert(strcmp(buf, "") == 0);
}

static void test_sanitize_filename_component(void)
{
    char out[32];

    sanitize_filename_component(out, sizeof(out), "AAPL");
    assert(strcmp(out, "AAPL") == 0);

    sanitize_filename_component(out, sizeof(out), "BRK.B");
    assert(strcmp(out, "BRK.B") == 0);

    sanitize_filename_component(out, sizeof(out), "BRK/B");
    assert(strcmp(out, "BRK_B") == 0);

    sanitize_filename_component(out, sizeof(out), "../../etc/passwd");
    assert(strstr(out, "..") == NULL);
    assert(strchr(out, '/') == NULL);

    sanitize_filename_component(out, sizeof(out), "..");
    assert(strstr(out, "..") == NULL);

    sanitize_filename_component(out, sizeof(out), ".");
    assert(strcmp(out, "UNKNOWN") == 0);

    sanitize_filename_component(out, sizeof(out), "");
    assert(strcmp(out, "UNKNOWN") == 0);

    sanitize_filename_component(out, sizeof(out), NULL);
    assert(strcmp(out, "UNKNOWN") == 0);
}

int main(void)
{
    test_parse_marketcap_str();
    test_marketplace_conversion();
    test_copy_str_bounded();
    test_sanitize_filename_component();

    puts("All common unit tests passed!");
    return 0;
}
