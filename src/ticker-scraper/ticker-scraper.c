#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <csv.h>

#include "config.h"
#include "curl.h"
#include "data-sources/finviz.h"
#include "data-sources/otcmarkets.h"
#include "ticker-scraper.h"

static const char *const csv_output_columns[] = {
    "marketplace",
    "ticker",
    "company",
    "price",
    "sector",
    "industry",
    "country",
    "marketcap",
};

static const size_t csv_output_column_count =
    sizeof(csv_output_columns) / sizeof(csv_output_columns[0]);

static bool write_csv_row(FILE *out, const char *const *fields, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        const char *field = fields[i] != NULL ? fields[i] : "";
        if (i > 0 && fputc(CSV_COMMA, out) == EOF) {
            return false;
        }
        if (csv_fwrite(out, field, strlen(field)) == EOF) {
            return false;
        }
    }

    return fputc('\n', out) != EOF;
}

int ticker_scraper_add(const DataRow *data_row)
{
    if (data_row == NULL) {
        return 0;
    }

    const char *fields[] = {
        marketplace_to_str(data_row->marketplace),
        data_row->ticker,
        data_row->company,
        data_row->price,
        data_row->sector,
        data_row->industry,
        data_row->country,
        data_row->marketcap,
    };

    return write_csv_row(stdout, fields, sizeof(fields) / sizeof(fields[0])) ? 1 : 0;
}

int scrape_ticker_symbols(const MarketPlace marketplace)
{
    int count = 0;

    switch (marketplace) {
        case MPLACE_NYSE:
        case MPLACE_NASDAQ:
            fprintf(stderr, "Scraping %s tickers from %s…\n",
                    marketplace_to_str(marketplace), "FINVIZ");
            count = ticker_scraper_scrape_finviz(marketplace);
            break;

        case MPLACE_OTCQB:
        case MPLACE_OTCQX:
        case MPLACE_PINK:
            fprintf(stderr, "Scraping %s tickers from %s…\n",
                    marketplace_to_str(marketplace), "OTC Markets");
            count = ticker_scraper_scrape_otcmarkets(marketplace);
            break;

        default:
        case MPLACE_UNKNOWN:
            fprintf(stderr, "Error: Unknown marketplace\n");
            break;
    }

    return count;
}

static void print_usage(const char *prog)
{
    printf("Usage: %s [OPTIONS] [MARKETPLACE ...]\n", prog);
    puts("Marketplaces:");
    puts("  NASDAQ, NYSE, US (NASDAQ + NYSE)");
    puts("  OTCQB, OTCQX, Pink, OTC (OTCQB + OTCQX + Pink)");
    puts("  (Defaults to US if no marketplace is specified.)");
    puts("Options:");
    puts("  --no-csv-header    Omit the CSV header row.");
    puts("  -h, --help         Print this help and exit.");
}

int main(const int argc, const char **argv)
{
    bool output_csv_header = true;
    bool marketplace_params_provided = false;
    bool scrape_nasdaq = false,
         scrape_nyse = false,
         scrape_otcqb = false,
         scrape_otcqx = false,
         scrape_pink = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--no-csv-header") == 0) {
            output_csv_header = false;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage(argv[0]);
            return EXIT_SUCCESS;
        } else if (strcmp(argv[i], "NASDAQ") == 0) {
            scrape_nasdaq = true;
            marketplace_params_provided = true;
        } else if (strcmp(argv[i], "NYSE") == 0) {
            scrape_nyse = true;
            marketplace_params_provided = true;
        } else if (strcmp(argv[i], "OTCQB") == 0) {
            scrape_otcqb = true;
            marketplace_params_provided = true;
        } else if (strcmp(argv[i], "OTCQX") == 0) {
            scrape_otcqx = true;
            marketplace_params_provided = true;
        } else if (strcmp(argv[i], "Pink") == 0) {
            scrape_pink = true;
            marketplace_params_provided = true;
        } else if (strcmp(argv[i], "US") == 0) {
            scrape_nasdaq = true;
            scrape_nyse = true;
            marketplace_params_provided = true;
        } else if (strcmp(argv[i], "OTC") == 0) {
            scrape_otcqb = true;
            scrape_otcqx = true;
            scrape_pink = true;
            marketplace_params_provided = true;
        } else {
            fprintf(stderr, "Error: Unrecognized parameter %s\n", argv[i]);
            fprintf(stderr, "Try `%s --help' for more information.\n", argv[0]);
            return EXIT_FAILURE;
        }
    }

    if (!marketplace_params_provided) {
        // Scrape only US stocks by default
        scrape_nasdaq = true;
        scrape_nyse = true;
    }

    if (nerd_trader_curl_global_init() != CURLE_OK) {
        fprintf(stderr, "Error: Couldn't initialize libcurl\n");
        return EXIT_FAILURE;
    }

    if (output_csv_header) {
        if (!write_csv_row(stdout, csv_output_columns, csv_output_column_count)) {
            fprintf(stderr, "Error: Failed to write CSV header\n");
            nerd_trader_curl_global_cleanup();
            return EXIT_FAILURE;
        }
    }

    int total_symbols_retrieved = 0;

    // US
    if (scrape_nasdaq) {
        total_symbols_retrieved += scrape_ticker_symbols(MPLACE_NASDAQ);
    }
    if (scrape_nyse) {
        total_symbols_retrieved += scrape_ticker_symbols(MPLACE_NYSE);
    }

    // OTC
    if (scrape_otcqb) {
        total_symbols_retrieved += scrape_ticker_symbols(MPLACE_OTCQB);
    }
    if (scrape_otcqx) {
        total_symbols_retrieved += scrape_ticker_symbols(MPLACE_OTCQX);
    }
    if (scrape_pink) {
        total_symbols_retrieved += scrape_ticker_symbols(MPLACE_PINK);
    }

    fprintf(stderr, "Total tickers scraped: %d\n", total_symbols_retrieved);

    nerd_trader_curl_global_cleanup();
    return EXIT_SUCCESS;
}
