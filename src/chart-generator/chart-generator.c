#include <errno.h>
#include <float.h>
#include <getopt.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include <cairo.h>
#include <json-c/json.h>

#include "chart-generator.h"
#include "config.h"

#define CHART_MARGIN_LEFT   110
#define CHART_MARGIN_RIGHT  40
#define CHART_MARGIN_TOP    40
#define CHART_MARGIN_BOTTOM 20
#define CHART_GRID_LINES    10
#define SECONDS_PER_DAY     (24 * 60 * 60)

static cairo_status_t write_image_file(void *closure,
                                       const unsigned char *data,
                                       const unsigned int length)
{
    return (fwrite(data, 1, length, (FILE *)closure) == length)
        ? CAIRO_STATUS_SUCCESS
        : CAIRO_STATUS_WRITE_ERROR;
}

static const char *json_get_str_or_empty(struct json_object *obj, const char *key)
{
    struct json_object *field = NULL;
    if (obj != NULL && json_object_object_get_ex(obj, key, &field) && field != NULL) {
        const char *str = json_object_get_string(field);
        if (str != NULL) {
            return str;
        }
    }
    return "";
}

static double json_get_double_safe(struct json_object *obj, const char *key)
{
    struct json_object *field = NULL;
    if (obj != NULL && json_object_object_get_ex(obj, key, &field) && field != NULL) {
        return json_object_get_double(field);
    }
    return 0.0;
}

static int64_t json_get_int64_safe(struct json_object *obj, const char *key)
{
    struct json_object *field = NULL;
    if (obj != NULL && json_object_object_get_ex(obj, key, &field) && field != NULL) {
        return json_object_get_int64(field);
    }
    return 0;
}

static double price_to_y(double price, double min_price, double max_price,
                         double top_y, double plot_height, bool log_scale)
{
    double norm = 0.0;
    if (log_scale && min_price > 0.0 && max_price > min_price) {
        double clamped = price > min_price ? price : min_price;
        double log_min = log(min_price);
        double log_max = log(max_price);
        norm = (log(clamped) - log_min) / (log_max - log_min);
    } else if (max_price > min_price) {
        norm = (price - min_price) / (max_price - min_price);
    }

    return top_y + plot_height - (norm * plot_height);
}

static double y_to_price(double norm, double min_price, double max_price, bool log_scale)
{
    if (log_scale && min_price > 0.0 && max_price > min_price) {
        double log_min = log(min_price);
        double log_max = log(max_price);
        return exp(log_min + norm * (log_max - log_min));
    }
    return min_price + norm * (max_price - min_price);
}

static void format_price_label(char *buf, size_t buf_size, double price)
{
    if (price < 0.01) {
        snprintf(buf, buf_size, "$%.5f", price);
    } else if (price < 1.0) {
        snprintf(buf, buf_size, "$%.4f", price);
    } else {
        snprintf(buf, buf_size, "$%.2f", price);
    }
}

static void draw_watermark_line(cairo_t *cr, const char *text,
                                double x, double y, double font_size)
{
    if (text == NULL || text[0] == '\0') {
        return;
    }

    cairo_save(cr);
    cairo_text_extents_t extents;
    cairo_set_source_rgba(cr, 1, 1, 1, 0.12);
    cairo_set_font_size(cr, font_size);
    cairo_text_extents(cr, text, &extents);
    cairo_move_to(cr, x, y + extents.height);
    cairo_show_text(cr, text);
    cairo_restore(cr);
}

static void generate_chart(const char *buffer, const ChartOptions *opts)
{
    struct json_object *parsed_json = json_tokener_parse(buffer);
    if (parsed_json == NULL || !json_object_is_type(parsed_json, json_type_object)) {
        fprintf(stderr, "Error: Invalid JSON input\n");
        if (parsed_json != NULL) {
            json_object_put(parsed_json);
        }
        return;
    }

    const char *s_symbol = json_get_str_or_empty(parsed_json, "symbol");
    if (s_symbol[0] == '\0') {
        fprintf(stderr, "Error: JSON missing 'symbol' field (possibly an API error response)\n");
        json_object_put(parsed_json);
        return;
    }

    struct json_object *empty = NULL;
    bool is_empty = false;
    if (json_object_object_get_ex(parsed_json, "empty", &empty) && empty != NULL) {
        is_empty = json_object_get_boolean(empty) != 0;
    }

    fprintf(stderr, "Generating chart for ticker %s…", s_symbol);

    struct json_object *candles_array = NULL;
    if (is_empty ||
        !json_object_object_get_ex(parsed_json, "candles", &candles_array) ||
        candles_array == NULL ||
        !json_object_is_type(candles_array, json_type_array)) {
        fprintf(stderr, " ❌\n");
        json_object_put(parsed_json);
        return;
    }

    size_t candles_count = json_object_array_length(candles_array);
    if (candles_count == 0) {
        fprintf(stderr, " ❌ (no candles)\n");
        json_object_put(parsed_json);
        return;
    }

    Candle *candles = malloc(candles_count * sizeof(Candle));
    if (candles == NULL) {
        fprintf(stderr, " ❌ (out of memory)\n");
        json_object_put(parsed_json);
        return;
    }

    double min_low = DBL_MAX;
    double max_high = 0.0;
    int64_t max_volume = 0;
    int64_t min_datetime = INT64_MAX;
    int64_t max_datetime = INT64_MIN;

    for (size_t i = 0; i < candles_count; i++) {
        struct json_object *item = json_object_array_get_idx(candles_array, i);
        Candle c;
        c.open = json_get_double_safe(item, "open");
        c.high = json_get_double_safe(item, "high");
        c.low = json_get_double_safe(item, "low");
        c.close = json_get_double_safe(item, "close");
        c.volume = json_get_int64_safe(item, "volume");
        c.datetime = json_get_int64_safe(item, "datetime") / 1000;

        if (c.volume < 0) {
            c.volume = 0;
        }

        candles[i] = c;

        if (c.low > 0.0 && c.low < min_low) {
            min_low = c.low;
        }
        if (c.high > max_high) {
            max_high = c.high;
        }
        if (c.volume > max_volume) {
            max_volume = c.volume;
        }
        if (c.datetime < min_datetime) {
            min_datetime = c.datetime;
        }
        if (c.datetime > max_datetime) {
            max_datetime = c.datetime;
        }
    }

    bool use_log_scale = opts->log_scale;
    double y_min_price = 0.0;
    double y_max_price = max_high;

    if (opts->fixed_max_price > 0.0) {
        y_min_price = use_log_scale ? (min_low < DBL_MAX ? min_low : 0.0001) : 0.0;
        y_max_price = opts->fixed_max_price;
    } else {
        if (min_low == DBL_MAX) {
            min_low = 0.0;
        }
        if (use_log_scale) {
            if (min_low <= 0.0 || max_high <= 0.0) {
                use_log_scale = false;
                y_min_price = 0.0;
            } else {
                y_min_price = min_low * 0.95;
                y_max_price = max_high * 1.05;
            }
        } else {
            double range = max_high - min_low;
            double pad = (range > 0.0) ? range * 0.05 : (max_high > 0.0 ? max_high * 0.1 : 1.0);
            y_min_price = (min_low > pad) ? (min_low - pad) : 0.0;
            y_max_price = max_high + pad;
        }
    }

    if (y_max_price <= y_min_price) {
        y_max_price = y_min_price + 1.0;
    }

    const int candle_slot = CHART_IMAGE_CANDLESTICK_WIDTH + CHART_IMAGE_CANDLESTICK_SPACING;
    const int volume_slot = CHART_IMAGE_VOLUMEBAR_WIDTH + CHART_IMAGE_VOLUMEBAR_SPACING;
    const int slot_width = (candle_slot > volume_slot) ? candle_slot : volume_slot;

    int64_t total_slots = (int64_t)candles_count;
    if (opts->calendar_axis && max_datetime > min_datetime) {
        total_slots = (max_datetime - min_datetime) / SECONDS_PER_DAY + 1;
    }
    if (total_slots < 1) {
        total_slots = 1;
    }

    int64_t raw_width = (int64_t)CHART_MARGIN_LEFT + (total_slots * slot_width) + CHART_MARGIN_RIGHT;
    if (raw_width > 32767) {
        fprintf(stderr, " ❌ (chart width %lld exceeds Cairo limit)\n", (long long)raw_width);
        free(candles);
        json_object_put(parsed_json);
        return;
    }

    const int image_width = (int)raw_width;
    const int image_height = CHART_IMAGE_HEIGHT;
    const int volume_bottom_y = image_height - CHART_MARGIN_BOTTOM;
    const int price_bottom_y = volume_bottom_y - CHART_IMAGE_VOLUMEBAR_MAX_HEIGHT;
    const int price_top_y = CHART_MARGIN_TOP;
    const int price_plot_height = price_bottom_y - price_top_y;

    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, image_width, image_height);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        fprintf(stderr, " ❌ (Cairo surface error: %s)\n",
                cairo_status_to_string(cairo_surface_status(surface)));
        cairo_surface_destroy(surface);
        free(candles);
        json_object_put(parsed_json);
        return;
    }

    cairo_t *cr = cairo_create(surface);
    if (cairo_status(cr) != CAIRO_STATUS_SUCCESS) {
        fprintf(stderr, " ❌ (Cairo context error: %s)\n",
                cairo_status_to_string(cairo_status(cr)));
        cairo_destroy(cr);
        cairo_surface_destroy(surface);
        free(candles);
        json_object_put(parsed_json);
        return;
    }

    cairo_set_tolerance(cr, 0.01);

    /* Background */
    cairo_set_source_rgb(cr, 0, 0, 0);
    cairo_paint(cr);

    /* Horizontal price gridlines & labels */
    cairo_save(cr);
    cairo_set_font_size(cr, 18);
    for (int g = 0; g <= CHART_GRID_LINES; g++) {
        double norm = (double)g / (double)CHART_GRID_LINES;
        double grid_price = y_to_price(norm, y_min_price, y_max_price, use_log_scale);
        double pos_y = price_bottom_y - norm * price_plot_height;

        cairo_set_source_rgba(cr, 0.3, 0.3, 0.3, (g == 0) ? 1.0 : 0.45);
        cairo_set_line_width(cr, 1.0);
        cairo_move_to(cr, CHART_MARGIN_LEFT, pos_y);
        cairo_line_to(cr, image_width - CHART_MARGIN_RIGHT, pos_y);
        cairo_stroke(cr);

        char label[32];
        format_price_label(label, sizeof(label), grid_price);
        cairo_set_source_rgba(cr, 0.75, 0.75, 0.75, 0.85);
        cairo_move_to(cr, 10, pos_y + 6);
        cairo_show_text(cr, label);
    }
    cairo_restore(cr);

    /* Vertical year divider lines (detected directly from UTC candle dates; no DST drift) */
    int prev_year = -1;
    for (size_t i = 0; i < candles_count; i++) {
        time_t t = (time_t)candles[i].datetime;
        struct tm utc_tm;
        if (gmtime_r(&t, &utc_tm) == NULL) {
            continue;
        }
        int year = utc_tm.tm_year + 1900;
        if (year != prev_year) {
            int64_t slot_index = opts->calendar_axis
                ? (candles[i].datetime - min_datetime) / SECONDS_PER_DAY
                : (int64_t)i;
            double pos_x = (double)CHART_MARGIN_LEFT + (double)slot_index * slot_width;

            if (prev_year != -1) {
                cairo_save(cr);
                cairo_set_source_rgb(cr, 0.3, 0.3, 0.3);
                cairo_set_line_width(cr, 1.0);
                cairo_move_to(cr, pos_x, price_top_y);
                cairo_line_to(cr, pos_x, volume_bottom_y);
                cairo_stroke(cr);
                cairo_restore(cr);
            }

            char year_str[16];
            snprintf(year_str, sizeof(year_str), "%d", year);
            cairo_save(cr);
            cairo_text_extents_t extents;
            cairo_set_source_rgba(cr, 1, 1, 1, 0.15);
            cairo_set_font_size(cr, 72);
            cairo_text_extents(cr, year_str, &extents);
            cairo_move_to(cr, pos_x + 10, price_top_y + extents.height + 10);
            cairo_show_text(cr, year_str);
            cairo_restore(cr);

            prev_year = year;
        }
    }

    /* Draw candlesticks & centered volume bars */
    for (size_t i = 0; i < candles_count; i++) {
        const Candle candle = candles[i];
        const bool is_bullish = candle.close > candle.open;
        const bool is_bearish = candle.close < candle.open;

        const int64_t slot_index = opts->calendar_axis
            ? (candle.datetime - min_datetime) / SECONDS_PER_DAY
            : (int64_t)i;
        const double center_x = (double)CHART_MARGIN_LEFT +
                                (double)slot_index * slot_width +
                                (double)slot_width / 2.0;

        /* Candlestick wick */
        cairo_save(cr);
        {
            double y_low = price_to_y(candle.low, y_min_price, y_max_price,
                                      price_top_y, price_plot_height, use_log_scale);
            double y_high = price_to_y(candle.high, y_min_price, y_max_price,
                                       price_top_y, price_plot_height, use_log_scale);
            if (is_bullish) {
                cairo_set_source_rgba(cr, 0, 1, 0, 0.75);
            } else if (is_bearish) {
                cairo_set_source_rgba(cr, 1, 0, 0, 0.75);
            } else {
                cairo_set_source_rgba(cr, 0.6, 0.6, 0.6, 0.75);
            }
            cairo_set_line_width(cr, 1.0);
            cairo_move_to(cr, center_x, y_low);
            cairo_line_to(cr, center_x, y_high);
            cairo_stroke(cr);
        }
        cairo_restore(cr);

        /* Candlestick body */
        cairo_save(cr);
        {
            double y_close = price_to_y(candle.close, y_min_price, y_max_price,
                                        price_top_y, price_plot_height, use_log_scale);
            double y_open = price_to_y(candle.open, y_min_price, y_max_price,
                                       price_top_y, price_plot_height, use_log_scale);
            if (is_bullish) {
                cairo_set_source_rgb(cr, 0, 1, 0);
            } else if (is_bearish) {
                cairo_set_source_rgb(cr, 1, 0, 0);
            } else {
                cairo_set_source_rgb(cr, 0.6, 0.6, 0.6);
            }
            cairo_set_line_width(cr, CHART_IMAGE_CANDLESTICK_WIDTH);
            if (fabs(y_open - y_close) < 1.0) {
                y_open = y_close + 1.0;
            }
            cairo_move_to(cr, center_x, y_close);
            cairo_line_to(cr, center_x, y_open);
            cairo_stroke(cr);
        }
        cairo_restore(cr);

        /* Volume bar (centered directly under the candlestick) */
        if (max_volume > 0 && candle.volume > 0) {
            cairo_save(cr);
            double bar_w = (double)CHART_IMAGE_VOLUMEBAR_WIDTH;
            double bar_h = (double)CHART_IMAGE_VOLUMEBAR_MAX_HEIGHT *
                           ((double)candle.volume / (double)max_volume);
            double bar_x = center_x - (bar_w / 2.0);
            double bar_y = (double)volume_bottom_y - bar_h;

            cairo_rectangle(cr, bar_x, bar_y, bar_w, bar_h);
            if (is_bearish) {
                cairo_set_source_rgba(cr, 1, 0, 0, 0.35);
            } else {
                cairo_set_source_rgba(cr, 0, 1, 0, 0.35);
            }
            cairo_fill(cr);
            cairo_restore(cr);
        }
    }

    /* Optional Simple Moving Average (SMA) overlay */
    if (opts->sma_period > 1 && (size_t)opts->sma_period <= candles_count) {
        cairo_save(cr);
        cairo_set_source_rgba(cr, 1.0, 0.82, 0.2, 0.85);
        cairo_set_line_width(cr, 1.5);

        double rolling_sum = 0.0;
        bool started = false;
        const size_t period = (size_t)opts->sma_period;

        for (size_t i = 0; i < candles_count; i++) {
            rolling_sum += candles[i].close;
            if (i >= period) {
                rolling_sum -= candles[i - period].close;
            }
            if (i + 1 >= period) {
                double sma = rolling_sum / (double)period;
                int64_t slot_index = opts->calendar_axis
                    ? (candles[i].datetime - min_datetime) / SECONDS_PER_DAY
                    : (int64_t)i;
                double cx = (double)CHART_MARGIN_LEFT +
                            (double)slot_index * slot_width +
                            (double)slot_width / 2.0;
                double cy = price_to_y(sma, y_min_price, y_max_price,
                                       price_top_y, price_plot_height, use_log_scale);
                if (!started) {
                    cairo_move_to(cr, cx, cy);
                    started = true;
                } else {
                    cairo_line_to(cr, cx, cy);
                }
            }
        }
        cairo_stroke(cr);
        cairo_restore(cr);
    }

    /* Watermark metadata */
    {
        char s_symbol_marketplace[128];
        const char *mplace = json_get_str_or_empty(parsed_json, "marketplace");
        if (mplace[0] != '\0') {
            snprintf(s_symbol_marketplace, sizeof(s_symbol_marketplace),
                     "%s (%s)", s_symbol, mplace);
        } else {
            snprintf(s_symbol_marketplace, sizeof(s_symbol_marketplace), "%s", s_symbol);
        }

        double text_x = (double)CHART_MARGIN_LEFT + 20.0;
        draw_watermark_line(cr, s_symbol_marketplace, text_x, 180, 180);
        draw_watermark_line(cr, json_get_str_or_empty(parsed_json, "company_name"), text_x, 380, 120);
        draw_watermark_line(cr, json_get_str_or_empty(parsed_json, "sector"), text_x, 530, 80);
        draw_watermark_line(cr, json_get_str_or_empty(parsed_json, "industry"), text_x, 630, 80);
        draw_watermark_line(cr, json_get_str_or_empty(parsed_json, "country"), text_x, 730, 80);
    }

    cairo_surface_flush(surface);

    /* Write PNG output */
    {
        char safe_symbol[sizeof(Symbol)];
        sanitize_filename_component(safe_symbol, sizeof(safe_symbol), s_symbol);

        char output_file_path[2048];
        int n = snprintf(output_file_path, sizeof(output_file_path),
                         "%s/%s.png", opts->output_path, safe_symbol);
        if (n < 0 || (size_t)n >= sizeof(output_file_path)) {
            fprintf(stderr, " ❌ (output path too long)\n");
        } else {
            FILE *fp = fopen(output_file_path, "wb");
            if (fp != NULL) {
                cairo_status_t status = cairo_surface_write_to_png_stream(surface, write_image_file, fp);
                int close_err = fclose(fp);
                if (status == CAIRO_STATUS_SUCCESS && close_err == 0) {
                    fprintf(stderr, " ✅\n");
                } else {
                    fprintf(stderr, " ❌ (PNG write failed: %s)\n", cairo_status_to_string(status));
                }
            } else {
                fprintf(stderr, " ❌ (unable to open %s: %s)\n", output_file_path, strerror(errno));
            }
        }
    }

    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    free(candles);
    json_object_put(parsed_json);
}

static char *read_entire_file(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        fprintf(stderr, "Error: Unable to open input file %s: %s\n", path, strerror(errno));
        return NULL;
    }

    if (fseek(fp, 0L, SEEK_END) != 0) {
        fprintf(stderr, "Error: Unable to seek file %s\n", path);
        fclose(fp);
        return NULL;
    }

    long bufsize = ftell(fp);
    if (bufsize < 0) {
        fprintf(stderr, "Error: Unable to determine size of %s\n", path);
        fclose(fp);
        return NULL;
    }

    if (fseek(fp, 0L, SEEK_SET) != 0) {
        fprintf(stderr, "Error: Unable to rewind file %s\n", path);
        fclose(fp);
        return NULL;
    }

    char *buffer = malloc((size_t)bufsize + 1);
    if (buffer == NULL) {
        fprintf(stderr, "Error: Out of memory reading %s\n", path);
        fclose(fp);
        return NULL;
    }

    size_t read_len = fread(buffer, 1, (size_t)bufsize, fp);
    if (ferror(fp) != 0) {
        fprintf(stderr, "Error: Unable to read file %s\n", path);
        free(buffer);
        fclose(fp);
        return NULL;
    }

    buffer[read_len] = '\0';
    fclose(fp);
    return buffer;
}

static void print_usage(const char *prog)
{
    printf("Usage: %s [OPTIONS] FILE...\n", prog);
    puts("Options:");
    puts("  -o PATH, --output-dir=PATH   Specify output directory (default: '.').");
    puts("  -l, --log-scale              Use logarithmic vertical price scaling.");
    puts("  -P VALUE, --max-price=VALUE  Use a fixed vertical price cap (0 = auto-scale).");
    puts("  -s N, --sma=N                Overlay an N-period simple moving average.");
    puts("  --calendar-axis              Space candles by calendar day (includes weekend gaps).");
    puts("  -h, --help                   Print this help and exit.");
}

int main(const int argc, const char **argv)
{
    char output_path[2048] = ".";
    int calendar_axis_flag = 0;

    ChartOptions opts = {
        .output_path = output_path,
        .log_scale = false,
        .calendar_axis = false,
        .fixed_max_price = (double)CHART_IMAGE_VERTICAL_PRICE_SCALE,
        .sma_period = 0
    };

    const struct option long_options[] = {
        { "output-dir",    required_argument, NULL,                'o' },
        { "log-scale",     no_argument,       NULL,                'l' },
        { "max-price",     required_argument, NULL,                'P' },
        { "sma",           required_argument, NULL,                's' },
        { "calendar-axis", no_argument,       &calendar_axis_flag, 1   },
        { "help",          no_argument,       NULL,                'h' },
        { NULL,            0,                 NULL,                0   }
    };

    int opt;
    int option_index = 0;
    while ((opt = getopt_long(argc, (char **)argv, "o:lP:s:h",
                              long_options, &option_index)) != -1) {
        switch (opt) {
            case 0:
                break;

            case 'o':
                if (snprintf(output_path, sizeof(output_path), "%s", optarg) >= (int)sizeof(output_path)) {
                    fprintf(stderr, "Error: Output directory path too long\n");
                    return EXIT_FAILURE;
                }
                break;

            case 'l':
                opts.log_scale = true;
                break;

            case 'P': {
                char *endptr = NULL;
                errno = 0;
                double val = strtod(optarg, &endptr);
                if (errno == ERANGE || endptr == optarg || *endptr != '\0' || !isfinite(val) || val < 0.0) {
                    fprintf(stderr, "Error: Invalid max price '%s'\n", optarg);
                    return EXIT_FAILURE;
                }
                opts.fixed_max_price = val;
                break;
            }

            case 's': {
                char *endptr = NULL;
                errno = 0;
                long val = strtol(optarg, &endptr, 10);
                if (errno == ERANGE || endptr == optarg || *endptr != '\0' || val < 0 || val > 1000) {
                    fprintf(stderr, "Error: Invalid SMA period '%s'\n", optarg);
                    return EXIT_FAILURE;
                }
                opts.sma_period = (int)val;
                break;
            }

            case 'h':
                print_usage(argv[0]);
                return EXIT_SUCCESS;

            default:
                fprintf(stderr, "Try `%s --help' for more information.\n", argv[0]);
                return EXIT_FAILURE;
        }
    }

    opts.calendar_axis = (calendar_axis_flag != 0);

    if (optind >= argc) {
        fprintf(stderr, "Error: No input file(s) specified\n");
        return EXIT_FAILURE;
    }

    if (mkdir(output_path, S_IRWXU) != 0 && errno != EEXIST) {
        fprintf(stderr, "Error: Unable to create output directory %s: %s\n",
                output_path, strerror(errno));
        return EXIT_FAILURE;
    }

    while (optind < argc) {
        char *buffer = read_entire_file(argv[optind++]);
        if (buffer != NULL) {
            generate_chart(buffer, &opts);
            free(buffer);
        }
    }

    return EXIT_SUCCESS;
}
