#pragma once

#include "curl.h"
#include "historical-data-scraper.h"

char *historical_data_scraper_scrape_tdameritrade(CURL *curl_handle,
                                                  const char *api_key,
                                                  const DataRow *data_row);
