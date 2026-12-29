#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

const char *marketplace_to_str(const MarketPlace marketplace)
{
    switch (marketplace) {
        case MPLACE_NASDAQ:
            return MPLACE_NASDAQ_STR;

        case MPLACE_NYSE:
            return MPLACE_NYSE_STR;

        case MPLACE_OTCQB:
            return MPLACE_OTCQB_STR;

        case MPLACE_OTCQX:
            return MPLACE_OTCQX_STR;

        case MPLACE_PINK:
            return MPLACE_PINK_STR;

        default:
        case MPLACE_UNKNOWN:
            return MPLACE_UNKNOWN_STR;
    }
}

int64_t parse_marketcap_str(const char *mcap_str)
{
    if (mcap_str == NULL || *mcap_str == '\0') {
        return 0;
    }

    char *endptr = NULL;
    errno = 0;
    double value = strtod(mcap_str, &endptr);

    if (errno == ERANGE || endptr == mcap_str || !isfinite(value) || value < 0.0) {
        return 0;
    }

    while (*endptr != '\0' && isspace((unsigned char)*endptr)) {
        endptr++;
    }

    double multiplier = 1.0;
    switch (toupper((unsigned char)*endptr)) {
        case 'K':
            multiplier = 1e3;
            endptr++;
            break;
        case 'M':
            multiplier = 1e6;
            endptr++;
            break;
        case 'B':
            multiplier = 1e9;
            endptr++;
            break;
        case 'T':
            multiplier = 1e12;
            endptr++;
            break;
        case '\0':
            break;
        default:
            return 0;
    }

    while (*endptr != '\0' && isspace((unsigned char)*endptr)) {
        endptr++;
    }
    if (*endptr != '\0') {
        return 0;
    }

    double scaled = value * multiplier;
    if (!isfinite(scaled) || scaled >= (double)INT64_MAX) {
        return INT64_MAX;
    }

    return (int64_t)(scaled + 0.5);
}

MarketPlace str_to_marketplace(const char *mplace_str)
{
    if (mplace_str == NULL) {
        return MPLACE_UNKNOWN;
    }

    if (strcmp(mplace_str, MPLACE_NASDAQ_STR) == 0) {
        return MPLACE_NASDAQ;
    } else if (strcmp(mplace_str, MPLACE_NYSE_STR) == 0) {
        return MPLACE_NYSE;
    } else if (strcmp(mplace_str, MPLACE_OTCQB_STR) == 0) {
        return MPLACE_OTCQB;
    } else if (strcmp(mplace_str, MPLACE_OTCQX_STR) == 0) {
        return MPLACE_OTCQX;
    } else if (strcmp(mplace_str, MPLACE_PINK_STR) == 0) {
        return MPLACE_PINK;
    }

    return MPLACE_UNKNOWN;
}

void copy_str_bounded(char *dst, size_t dst_size, const char *src, size_t src_len)
{
    if (dst == NULL || dst_size == 0) {
        return;
    }
    if (src == NULL || src_len == 0) {
        dst[0] = '\0';
        return;
    }

    size_t n = src_len < (dst_size - 1) ? src_len : (dst_size - 1);
    memcpy(dst, src, n);
    dst[n] = '\0';
}

void sanitize_filename_component(char *dst, size_t dst_size, const char *src)
{
    if (dst == NULL || dst_size == 0) {
        return;
    }
    if (src == NULL || *src == '\0') {
        copy_str_bounded(dst, dst_size, "UNKNOWN", 7);
        return;
    }

    size_t out = 0;
    for (size_t i = 0; src[i] != '\0' && out < dst_size - 1; i++) {
        unsigned char c = (unsigned char)src[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.') {
            /* Prevent ".." traversal components */
            if (c == '.' && out > 0 && dst[out - 1] == '.') {
                dst[out++] = '_';
            } else {
                dst[out++] = (char)c;
            }
        } else {
            dst[out++] = '_';
        }
    }
    dst[out] = '\0';

    if (out == 0 || strcmp(dst, ".") == 0 || strcmp(dst, "..") == 0) {
        copy_str_bounded(dst, dst_size, "UNKNOWN", 7);
    }
}
