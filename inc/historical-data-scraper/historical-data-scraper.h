#pragma once

#include "common.h"

typedef struct DataRow {
    Symbol      ticker;
    MarketPlace marketplace;
    char        company[512];
    double      price;
    char        sector[512];
    char        industry[512];
    char        country[512];
    int64_t     marketcap;
} DataRow;

typedef struct FilterConfig {
    double  min_price;
    double  max_price;
    int64_t min_market_cap;
    int64_t max_market_cap;
    bool    include_unset_price;
    bool    include_unset_market_cap;
} FilterConfig;

bool historical_data_row_matches_filter(const DataRow *row, const FilterConfig *cfg);
