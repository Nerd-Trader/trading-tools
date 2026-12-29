#pragma once

#include "common.h"

typedef struct Candle {
    double  open;
    double  high;
    double  low;
    double  close;
    int64_t volume;
    int64_t datetime;
} Candle;

typedef struct ChartOptions {
    const char *output_path;
    bool        log_scale;
    bool        calendar_axis;
    double      fixed_max_price; /* <= 0.0 enables auto-scaling */
    int         sma_period;      /* <= 0 disables SMA overlay */
} ChartOptions;
