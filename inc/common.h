#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Ticker type
typedef char Symbol[32];

typedef enum MarketPlaces {
    MPLACE_UNKNOWN = 1 << 0,
    // US
    MPLACE_NASDAQ  = 1 << 1,
    MPLACE_NYSE    = 1 << 2,
    // OTC
    MPLACE_OTCQB   = 1 << 3,
    MPLACE_OTCQX   = 1 << 4,
    MPLACE_PINK    = 1 << 5
} MarketPlace;

#define MPLACE_UNKNOWN_STR "Unknown"
#define MPLACE_NASDAQ_STR  "NASDAQ"
#define MPLACE_NYSE_STR    "NYSE"
#define MPLACE_OTCQB_STR   "OTCQB"
#define MPLACE_OTCQX_STR   "OTCQX"
#define MPLACE_PINK_STR    "Pink"

const char *marketplace_to_str(const MarketPlace marketplace);
int64_t parse_marketcap_str(const char *mcap_str);
MarketPlace str_to_marketplace(const char *mplace_str);
void copy_str_bounded(char *dst, size_t dst_size, const char *src, size_t src_len);
void sanitize_filename_component(char *dst, size_t dst_size, const char *src);
