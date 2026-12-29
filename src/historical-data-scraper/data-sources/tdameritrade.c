// Reference: https://developer.tdameritrade.com/price-history/apis/get/marketdata/%7Bsymbol%7D/pricehistory
// Note: TD Ameritrade's legacy developer API was retired into the Charles Schwab API in 2024.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "config.h"
#include "curl.h"
#include "data-sources/tdameritrade.h"
#include "historical-data-scraper.h"

#define TD_AMERITRADE_API_URL "https://api.tdameritrade.com/v1/marketdata/"

static void rate_limit_sleep_ms(int milliseconds)
{
    struct timespec ts;
    ts.tv_sec = milliseconds / 1000;
    ts.tv_nsec = (long)(milliseconds % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

char *historical_data_scraper_scrape_tdameritrade(CURL *curl_handle,
                                                  const char *api_key,
                                                  const DataRow *data_row)
{
    if (curl_handle == NULL || api_key == NULL || data_row == NULL) {
        return NULL;
    }

    char *escaped_ticker = curl_easy_escape(curl_handle, data_row->ticker, 0);
    if (escaped_ticker == NULL) {
        fprintf(stderr, "Error: Failed to URL-encode ticker %s\n", data_row->ticker);
        return NULL;
    }

    char *escaped_key = curl_easy_escape(curl_handle, api_key, 0);
    if (escaped_key == NULL) {
        curl_free(escaped_ticker);
        fprintf(stderr, "Error: Failed to URL-encode API key\n");
        return NULL;
    }

    char url[512];
    int written = snprintf(
        url, sizeof(url),
        "%s%s/pricehistory?apikey=%s&periodType=year&period=5&frequencyType=daily&frequency=1&needExtendedHoursData=true",
        TD_AMERITRADE_API_URL, escaped_ticker, escaped_key);

    curl_free(escaped_ticker);
    curl_free(escaped_key);

    if (written < 0 || (size_t)written >= sizeof(url)) {
        fprintf(stderr, "Error: Request URL too long for ticker %s\n", data_row->ticker);
        return NULL;
    }

    MemoryStruct chunk = {0};
    long http_status = 0;
    CURLcode res = nerd_trader_curl_get(curl_handle, &chunk, url, &http_status);

    /* The API rate limit is 120 requests per minute, hence wait 500ms */
    rate_limit_sleep_ms(500);

    if (res != CURLE_OK) {
        fprintf(stderr, " curl_easy_perform() failed: %s", curl_easy_strerror(res));
        nerd_trader_memory_free(&chunk);
        return NULL;
    }

    if (http_status != 200) {
        fprintf(stderr, " HTTP %ld", http_status);
        nerd_trader_memory_free(&chunk);
        return NULL;
    }

    return chunk.memory;
}
