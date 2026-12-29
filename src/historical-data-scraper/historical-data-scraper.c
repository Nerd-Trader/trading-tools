#include <errno.h>
#include <getopt.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include <csv.h>
#include <json-c/json.h>

#include "config.h"
#include "curl.h"
#include "data-sources/tdameritrade.h"
#include "historical-data-scraper.h"

#define CSV_READ_BUFFER_SIZE 4096

typedef struct ScraperContext {
    CURL         *curl_handle;
    const char   *api_key;
    const char   *output_path;
    FilterConfig  filter;
    DataRow       row;
    int           field_index;
    int           row_index;
} ScraperContext;

static bool parse_double_strict(const char *str, double *out)
{
    if (str == NULL || *str == '\0' || out == NULL) {
        return false;
    }
    char *endptr = NULL;
    errno = 0;
    double val = strtod(str, &endptr);
    if (errno == ERANGE || endptr == str || *endptr != '\0' || !isfinite(val)) {
        return false;
    }
    *out = val;
    return true;
}

bool historical_data_row_matches_filter(const DataRow *row, const FilterConfig *cfg)
{
    if (row == NULL || cfg == NULL || row->ticker[0] == '\0') {
        return false;
    }

    bool price_ok = (row->price <= 0.0)
        ? cfg->include_unset_price
        : ((cfg->min_price <= 0.0 || row->price >= cfg->min_price) &&
           (cfg->max_price <= 0.0 || row->price <= cfg->max_price));

    bool mcap_ok = (row->marketcap <= 0)
        ? cfg->include_unset_market_cap
        : ((cfg->min_market_cap <= 0 || row->marketcap >= cfg->min_market_cap) &&
           (cfg->max_market_cap <= 0 || row->marketcap <= cfg->max_market_cap));

    return price_ok && mcap_ok;
}

static void csv_cb_end_of_field(void *s, size_t l, void *data)
{
    ScraperContext *ctx = (ScraperContext *)data;

    if (ctx->row_index > 0) {
        const char *field = (const char *)s;
        char num_buf[64];

        switch (ctx->field_index) {
            case 0:
                copy_str_bounded(num_buf, sizeof(num_buf), field, l);
                ctx->row.marketplace = str_to_marketplace(num_buf);
                break;
            case 1:
                copy_str_bounded(ctx->row.ticker, sizeof(ctx->row.ticker), field, l);
                break;
            case 2:
                copy_str_bounded(ctx->row.company, sizeof(ctx->row.company), field, l);
                break;
            case 3: {
                copy_str_bounded(num_buf, sizeof(num_buf), field, l);
                double parsed_price = 0.0;
                ctx->row.price = parse_double_strict(num_buf, &parsed_price) ? parsed_price : 0.0;
                break;
            }
            case 4:
                copy_str_bounded(ctx->row.sector, sizeof(ctx->row.sector), field, l);
                break;
            case 5:
                copy_str_bounded(ctx->row.industry, sizeof(ctx->row.industry), field, l);
                break;
            case 6:
                copy_str_bounded(ctx->row.country, sizeof(ctx->row.country), field, l);
                break;
            case 7:
                copy_str_bounded(num_buf, sizeof(num_buf), field, l);
                ctx->row.marketcap = parse_marketcap_str(num_buf);
                break;
            default:
                break;
        }
    }

    ctx->field_index++;
}

static void csv_cb_end_of_row(int c, void *data)
{
    (void)c; // Suppress "unused parameter" compiler warning
    ScraperContext *ctx = (ScraperContext *)data;

    if (ctx->row_index > 0 && historical_data_row_matches_filter(&ctx->row, &ctx->filter)) {
        fprintf(stderr, "Obtaining historical data for ticker %s…", ctx->row.ticker);
        char *historical_data = historical_data_scraper_scrape_tdameritrade(
            ctx->curl_handle, ctx->api_key, &ctx->row);

        if (historical_data != NULL) {
            struct json_object *parsed_json = json_tokener_parse(historical_data);
            free(historical_data);

            if (parsed_json == NULL || !json_object_is_type(parsed_json, json_type_object)) {
                fprintf(stderr, " ❌ (invalid JSON response)\n");
                if (parsed_json != NULL) {
                    json_object_put(parsed_json);
                }
            } else {
                json_object_object_add(parsed_json, "marketplace",
                    json_object_new_string(marketplace_to_str(ctx->row.marketplace)));
                json_object_object_add(parsed_json, "company_name",
                    json_object_new_string(ctx->row.company));
                json_object_object_add(parsed_json, "country",
                    json_object_new_string(ctx->row.country));
                json_object_object_add(parsed_json, "sector",
                    json_object_new_string(ctx->row.sector));
                json_object_object_add(parsed_json, "industry",
                    json_object_new_string(ctx->row.industry));
                json_object_object_add(parsed_json, "scraped_at",
                    json_object_new_int64((int64_t)time(NULL)));

                char safe_ticker[sizeof(Symbol)];
                sanitize_filename_component(safe_ticker, sizeof(safe_ticker), ctx->row.ticker);

                char fpath[2048];
                int n = snprintf(fpath, sizeof(fpath), "%s/%s.json",
                                 ctx->output_path, safe_ticker);
                if (n < 0 || (size_t)n >= sizeof(fpath)) {
                    fprintf(stderr, " ❌ (output path too long)\n");
                } else {
                    FILE *fp = fopen(fpath, "w");
                    if (fp != NULL) {
                        const char *serialized = json_object_to_json_string(parsed_json);
                        if (serialized != NULL && fputs(serialized, fp) != EOF && fputc('\n', fp) != EOF) {
                            fprintf(stderr, " ✅\n");
                        } else {
                            fprintf(stderr, " ❌ (write error)\n");
                        }
                        fclose(fp);
                    } else {
                        fprintf(stderr, " ❌ (unable to open %s: %s)\n", fpath, strerror(errno));
                    }
                }

                json_object_put(parsed_json);
            }
        } else {
            fprintf(stderr, " ❌\n");
        }
    }

    memset(&ctx->row, 0, sizeof(ctx->row));
    ctx->row_index++;
    ctx->field_index = 0;
}

static const char *resolve_api_key(void)
{
    const char *env_key = getenv("TD_AMERITRADE_API_KEY");
    if (env_key != NULL && env_key[0] != '\0') {
        return env_key;
    }
    if (TD_AMERITRADE_API_KEY[0] != '\0') {
        return TD_AMERITRADE_API_KEY;
    }
    return NULL;
}

static void print_usage(const char *prog)
{
    printf("Usage: %s [OPTIONS] FILE...\n", prog);
    puts("Options:");
    puts("  -o PATH, --output-dir=PATH       Specify output directory.");
    puts("  -p VALUE, --min-price=VALUE      Exclude items below minimum price per share.");
    puts("  -P VALUE, --max-price=VALUE      Exclude items above maximum price per share.");
    puts("  -m VALUE, --min-market-cap=VALUE Exclude items below minimum market cap.");
    puts("  -M VALUE, --max-market-cap=VALUE Exclude items above maximum market cap.");
    puts("  --include-missing-price          Omit price limits for items that miss price information.");
    puts("  --include-missing-market-cap     Omit market cap limits for items that miss market cap information.");
    puts("  -h, --help                       Print this help and exit.");
    puts("");
    puts("Environment:");
    puts("  TD_AMERITRADE_API_KEY            API key (overrides inc/config.h).");
}

int main(const int argc, const char **argv)
{
    char output_path[2048] = ".";
    FilterConfig filter = {0};
    int include_unset_price_flag = 0;
    int include_unset_market_cap_flag = 0;

    const struct option long_options[] = {
        { "output-dir",                 required_argument, NULL,                           'o' },
        { "min-price",                  required_argument, NULL,                           'p' },
        { "max-price",                  required_argument, NULL,                           'P' },
        { "min-market-cap",             required_argument, NULL,                           'm' },
        { "max-market-cap",             required_argument, NULL,                           'M' },
        { "include-missing-price",      no_argument,       &include_unset_price_flag,      1   },
        { "include-missing-market-cap", no_argument,       &include_unset_market_cap_flag, 1   },
        { "help",                       no_argument,       NULL,                           'h' },
        { NULL,                         0,                 NULL,                           0   }
    };

    int opt;
    int option_index = 0;
    while ((opt = getopt_long(argc, (char **)argv, "o:p:P:m:M:h",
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

            case 'p':
            case 'P': {
                double value = 0.0;
                if (!parse_double_strict(optarg, &value) || value < 0.0) {
                    fprintf(stderr, "Error: Invalid price value '%s'\n", optarg);
                    return EXIT_FAILURE;
                }
                if (opt == 'p') {
                    filter.min_price = value;
                } else {
                    filter.max_price = value;
                }
                break;
            }

            case 'm':
                filter.min_market_cap = parse_marketcap_str(optarg);
                break;

            case 'M':
                filter.max_market_cap = parse_marketcap_str(optarg);
                break;

            case 'h':
                print_usage(argv[0]);
                return EXIT_SUCCESS;

            default:
                fprintf(stderr, "Try `%s --help' for more information.\n", argv[0]);
                return EXIT_FAILURE;
        }
    }

    filter.include_unset_price = (include_unset_price_flag != 0);
    filter.include_unset_market_cap = (include_unset_market_cap_flag != 0);

    const char *api_key = resolve_api_key();
    if (api_key == NULL) {
        fprintf(stderr, "Error: Missing TD Ameritrade API key (set TD_AMERITRADE_API_KEY env var or inc/config.h)\n");
        return EXIT_FAILURE;
    }

    if (optind >= argc) {
        fprintf(stderr, "Error: No input file(s) specified\n");
        return EXIT_FAILURE;
    }

    if (mkdir(output_path, S_IRWXU) != 0 && errno != EEXIST) {
        fprintf(stderr, "Error: Unable to create output directory %s: %s\n",
                output_path, strerror(errno));
        return EXIT_FAILURE;
    }

    if (nerd_trader_curl_global_init() != CURLE_OK) {
        fprintf(stderr, "Error: Couldn't initialize libcurl\n");
        return EXIT_FAILURE;
    }

    CURL *curl_handle = nerd_trader_curl_init(NULL);
    if (curl_handle == NULL) {
        nerd_trader_curl_global_cleanup();
        return EXIT_FAILURE;
    }

    struct csv_parser parser;
    if (csv_init(&parser, CSV_STRICT) != 0) {
        fprintf(stderr, "Error: Couldn't initialize CSV parser\n");
        nerd_trader_curl_cleanup(curl_handle);
        nerd_trader_curl_global_cleanup();
        return EXIT_FAILURE;
    }
    csv_set_delim(&parser, CSV_COMMA);

    ScraperContext ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.curl_handle = curl_handle;
    ctx.api_key = api_key;
    ctx.output_path = output_path;
    ctx.filter = filter;

    char read_buf[CSV_READ_BUFFER_SIZE];
    while (optind < argc) {
        const char *file_path = argv[optind++];
        FILE *fp = fopen(file_path, "r");
        if (fp == NULL) {
            fprintf(stderr, "Error: Unable to open input file %s: %s\n",
                    file_path, strerror(errno));
            continue;
        }

        memset(&ctx.row, 0, sizeof(ctx.row));
        ctx.row_index = 0;
        ctx.field_index = 0;

        size_t bytes_read;
        while ((bytes_read = fread(read_buf, 1, sizeof(read_buf), fp)) > 0) {
            if (csv_parse(&parser, read_buf, bytes_read,
                          csv_cb_end_of_field, csv_cb_end_of_row, &ctx) != bytes_read) {
                fprintf(stderr, "Error parsing %s: %s\n",
                        file_path, csv_strerror(csv_error(&parser)));
                break;
            }
        }

        if (ferror(fp)) {
            fprintf(stderr, "Error reading input file %s\n", file_path);
        }

        csv_fini(&parser, csv_cb_end_of_field, csv_cb_end_of_row, &ctx);
        fclose(fp);
    }

    csv_free(&parser);
    nerd_trader_curl_cleanup(curl_handle);
    nerd_trader_curl_global_cleanup();

    return EXIT_SUCCESS;
}
