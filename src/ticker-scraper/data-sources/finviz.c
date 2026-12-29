#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <curl/curl.h>

typedef unsigned int uint;
#if !defined(__APPLE__)
typedef unsigned long ulong;
#endif

#if defined(__has_include)
#  if __has_include(<tidybuffio.h>)
#    include <tidybuffio.h>
#  elif __has_include(<tidy/tidybuffio.h>)
#    include <tidy/tidybuffio.h>
#  elif __has_include(<tidy/buffio.h>)
#    include <tidy/buffio.h>
#  else
#    error "libtidy buffer header not found"
#  endif
#elif defined(__APPLE__)
#  include <tidybuffio.h>
#else
#  include <tidy/tidybuffio.h>
#endif

#include "config.h"
#include "curl.h"
#include "data-sources/finviz.h"
#include "ticker-scraper.h"

#define FINVIZ_PP          20 /* How many results per page finviz.com displays */
#define FINVIZ_URL         "https://finviz.com/screener.ashx?v=110" /* Base URL */
#define FINVIZ_MAX_RETRIES 3

typedef enum FINVIZ_MarketPlaces {
    FINVIZ_MPLACE_AMEX   = 1 << 0, // Legacy
    FINVIZ_MPLACE_NASDAQ = 1 << 1,
    FINVIZ_MPLACE_NYSE   = 1 << 2
} FINVIZ_MarketPlace;

typedef struct FinvizContext {
    CURL *curl_handle;
    MarketPlace marketplace;
    int page;
    int total;
    int added;
} FinvizContext;

static const struct {
    const char *entity;
    const char *replacement;
} html_entities[] = {
    { "&amp;",  "&"  },
    { "&apos;", "'"  },
    { "&gt;",   ">"  },
    { "&lt;",   "<"  },
    { "&quot;", "\"" },
    { "&copy;", "©"  }
};

static TidyNode first_child_safe(TidyNode node)
{
    return node != NULL ? tidyGetChild(node) : NULL;
}

static TidyNode next_sibling_n(TidyNode node, int steps)
{
    for (int i = 0; i < steps && node != NULL; i++) {
        node = tidyGetNext(node);
    }
    return node;
}

static void decode_html_entities(const char *src, char *dst, size_t dst_size)
{
    if (dst == NULL || dst_size == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }

    size_t out = 0;
    size_t max_out = dst_size - 1;
    const size_t entity_count = sizeof(html_entities) / sizeof(html_entities[0]);

    for (size_t i = 0; src[i] != '\0' && out < max_out; ) {
        bool matched = false;
        if (src[i] == '&') {
            for (size_t e = 0; e < entity_count; e++) {
                size_t ent_len = strlen(html_entities[e].entity);
                if (strncmp(&src[i], html_entities[e].entity, ent_len) == 0) {
                    const char *rep = html_entities[e].replacement;
                    size_t rep_len = strlen(rep);
                    if (out + rep_len <= max_out) {
                        memcpy(&dst[out], rep, rep_len);
                        out += rep_len;
                    } else {
                        out = max_out;
                    }
                    i += ent_len;
                    matched = true;
                    break;
                }
            }
        }
        if (!matched) {
            dst[out++] = src[i++];
        }
    }

    while (out > 0 && (dst[out - 1] == '\n' || dst[out - 1] == '\r')) {
        out--;
    }
    dst[out] = '\0';
}

static void extract_text(const TidyDoc doc, const TidyNode tnod,
                         char *destination, const size_t max_size)
{
    if (destination == NULL || max_size == 0) {
        return;
    }
    destination[0] = '\0';

    if (tnod == NULL) {
        return;
    }

    TidyBuffer buf;
    tidyBufInit(&buf);
    if (tidyNodeGetText(doc, tnod, &buf) && buf.bp != NULL) {
        decode_html_entities((const char *)buf.bp, destination, max_size);
    }
    tidyBufFree(&buf);
}

static void extract_cell_link_text(const TidyDoc doc, const TidyNode td,
                                   char *dst, const size_t dst_size)
{
    TidyNode anchor = first_child_safe(td);
    TidyNode text = first_child_safe(anchor);
    extract_text(doc, text, dst, dst_size);
}

/* Traverse the document tree */
static int process_node(TidyDoc doc, TidyNode tnod, FinvizContext *ctx)
{
    int tt = -1;

    /* Loop through children of tnod, looking for div#screener-content */
    for (TidyNode child = first_child_safe(tnod); child != NULL; child = tidyGetNext(child)) {
        ctmbstr name = tidyNodeGetName(child);

        if (name != NULL && strcmp(name, "div") == 0) {
            for (TidyAttr attr = tidyAttrFirst(child); attr != NULL; attr = tidyAttrNext(attr)) {
                ctmbstr attr_name = tidyAttrName(attr);
                ctmbstr attr_val = tidyAttrValue(attr);
                if (attr_name != NULL && attr_val != NULL &&
                    strcmp(attr_name, "id") == 0 &&
                    strcmp(attr_val, "screener-content") == 0) {
                    /* Found <div id="screener-content"> */
                    const TidyNode outer_table = first_child_safe(child);

                    /* Dig into the DOM and find "Total:" value */
                    {
                        TidyNode header_tr = next_sibling_n(first_child_safe(outer_table), 2);
                        TidyNode header_td = first_child_safe(header_tr);
                        TidyNode inner_table = first_child_safe(header_td);
                        TidyNode inner_tr = first_child_safe(inner_table);
                        TidyNode inner_td = first_child_safe(inner_tr);
                        TidyNode bold = first_child_safe(inner_td);
                        TidyNode text = next_sibling_n(bold, 1);

                        if (text != NULL) {
                            TidyBuffer buf;
                            tidyBufInit(&buf);
                            if (tidyNodeGetText(doc, text, &buf) && buf.bp != NULL) {
                                int t = 0;
                                tt = (sscanf((const char *)buf.bp, " %d #", &t) == 1) ? t : 0;
                            }
                            tidyBufFree(&buf);
                        }
                    }

                    /* Go back up to main table and parse all rows */
                    {
                        TidyNode rows_container_tr = next_sibling_n(first_child_safe(outer_table), 3);
                        TidyNode rows_td = first_child_safe(rows_container_tr);
                        TidyNode rows_table = first_child_safe(rows_td);
                        TidyNode row_tr = next_sibling_n(first_child_safe(rows_table), 1);

                        for (; row_tr != NULL; row_tr = tidyGetNext(row_tr)) {
                            DataRow data_row;
                            memset(&data_row, 0, sizeof(data_row));
                            data_row.marketplace = ctx->marketplace;

                            /* Skip first column (row index) */
                            TidyNode cell = next_sibling_n(first_child_safe(row_tr), 1);
                            if (cell == NULL) {
                                continue;
                            }

                            /* Ticker */
                            extract_cell_link_text(doc, cell, data_row.ticker, sizeof(data_row.ticker));

                            /* Company */
                            cell = next_sibling_n(cell, 1);
                            extract_cell_link_text(doc, cell, data_row.company, sizeof(data_row.company));

                            /* Sector */
                            cell = next_sibling_n(cell, 1);
                            extract_cell_link_text(doc, cell, data_row.sector, sizeof(data_row.sector));

                            /* Industry */
                            cell = next_sibling_n(cell, 1);
                            extract_cell_link_text(doc, cell, data_row.industry, sizeof(data_row.industry));

                            /* Country */
                            cell = next_sibling_n(cell, 1);
                            extract_cell_link_text(doc, cell, data_row.country, sizeof(data_row.country));

                            /* Market Cap */
                            cell = next_sibling_n(cell, 1);
                            extract_cell_link_text(doc, cell, data_row.marketcap, sizeof(data_row.marketcap));
                            if (strcmp(data_row.marketcap, "-") == 0) {
                                data_row.marketcap[0] = '\0';
                            }

                            /* Skip P/E column, then parse Price */
                            cell = next_sibling_n(cell, 2);
                            {
                                TidyNode anchor = first_child_safe(cell);
                                TidyNode span = first_child_safe(anchor);
                                TidyNode text = first_child_safe(span);
                                extract_text(doc, text != NULL ? text : span,
                                             data_row.price, sizeof(data_row.price));
                            }

                            if (data_row.ticker[0] != '\0') {
                                ctx->added += ticker_scraper_add(&data_row);
                                ctx->total++;
                            }
                        }
                    }
                }
            }
        }

        /* Dig deeper if couldn't find #screener-content above */
        if (tt <= 0) {
            tt = process_node(doc, child, ctx);
        }
    }

    return tt;
}

static int finviz_parse_page_extract_symbols(const MemoryStruct *chunk, FinvizContext *ctx)
{
    if (chunk == NULL || chunk->memory == NULL || chunk->size == 0) {
        return 0;
    }

    int t = 0;
    TidyBuffer docbuf = {0};
    TidyBuffer tidy_errbuf = {0};

    TidyDoc tdoc = tidyCreate();
    if (tdoc == NULL) {
        return 0;
    }

    tidyOptSetBool(tdoc, TidyForceOutput, yes); /* Try harder */
    tidyOptSetInt(tdoc, TidyWrapLen, 4096);
    tidySetErrorBuffer(tdoc, &tidy_errbuf);
    tidyBufInit(&docbuf);
    tidyBufAttach(&docbuf, (byte *)chunk->memory, (unsigned int)chunk->size);

    int err = tidyParseBuffer(tdoc, &docbuf); /* Parse the input */
    if (err >= 0) {
        err = tidyCleanAndRepair(tdoc); /* Fix problems */
        if (err >= 0) {
            err = tidyRunDiagnostics(tdoc); /* Load tidy error buffer */
            if (err >= 0) {
                t = process_node(tdoc, tidyGetRoot(tdoc), ctx); /* Walk the tree */
#if DEBUG
                if (tidy_errbuf.bp != NULL) {
                    fprintf(stderr, "%s\n", (const char *)tidy_errbuf.bp);
                }
#endif
            }
        }
    }

    tidyBufDetach(&docbuf);
    tidyBufFree(&docbuf);
    tidyBufFree(&tidy_errbuf);
    tidyRelease(tdoc);

    return t;
}

static bool finviz_build_url(char *url, size_t url_size,
                             const FINVIZ_MarketPlace finviz_marketplace,
                             const int page)
{
    const char *exch_filter = NULL;
    switch (finviz_marketplace) {
        case FINVIZ_MPLACE_AMEX:
            exch_filter = "exch_amex";
            break;
        case FINVIZ_MPLACE_NYSE:
            exch_filter = "exch_nyse";
            break;
        case FINVIZ_MPLACE_NASDAQ:
            exch_filter = "exch_nasd";
            break;
        default:
            return false;
    }

    int written;
    if (page > 1) {
        int start_row = (page - 1) * FINVIZ_PP + 1;
        written = snprintf(url, url_size, "%s&f=%s&r=%d",
                           FINVIZ_URL, exch_filter, start_row);
    } else {
        written = snprintf(url, url_size, "%s&f=%s", FINVIZ_URL, exch_filter);
    }

    return written > 0 && (size_t)written < url_size;
}

static bool finviz_scrape_page(FinvizContext *ctx, MemoryStruct *chunk,
                               const FINVIZ_MarketPlace finviz_marketplace)
{
    char url[256];
    if (!finviz_build_url(url, sizeof(url), finviz_marketplace, ctx->page)) {
        fprintf(stderr, "Error: Failed to construct FINVIZ URL\n");
        ctx->page = -1;
        return false;
    }

    long http_status = 0;
    CURLcode res = nerd_trader_curl_get(ctx->curl_handle, chunk, url, &http_status);

    if (res != CURLE_OK) {
        fprintf(stderr, "curl_easy_perform() failed: %s\n", curl_easy_strerror(res));
        return false;
    }
    if (http_status != 200) {
        fprintf(stderr, "FINVIZ returned HTTP %ld for %s\n", http_status, url);
        return false;
    }

    int t = finviz_parse_page_extract_symbols(chunk, ctx);
    fprintf(stderr, "Scraped %s tickers from FINVIZ page %d [%s]\n",
            marketplace_to_str(ctx->marketplace), ctx->page, url);
    ctx->page = (ctx->page * FINVIZ_PP < t) ? ctx->page + 1 : -1;
    return true;
}

static int ticker_scraper_scrape_finviz_internal(const FINVIZ_MarketPlace finviz_marketplace,
                                                 const MarketPlace marketplace)
{
    MemoryStruct chunk = {0};
    if (!nerd_trader_memory_init(&chunk)) {
        fprintf(stderr, "Error: Out of memory\n");
        return 0;
    }

    FinvizContext ctx = {
        .curl_handle = nerd_trader_curl_init(&chunk),
        .marketplace = marketplace,
        .page = 1,
        .total = 0,
        .added = 0
    };

    if (ctx.curl_handle == NULL) {
        nerd_trader_memory_free(&chunk);
        return 0;
    }

    int consecutive_failures = 0;
    while (ctx.page > 0) {
        if (ctx.page > 1 || consecutive_failures > 0) {
            /* Delay to avoid HTTP 429 Too Many Requests */
            unsigned int delay = consecutive_failures > 0
                ? (1u << consecutive_failures)
                : 1u;
            sleep(delay);
        }

        if (finviz_scrape_page(&ctx, &chunk, finviz_marketplace)) {
            consecutive_failures = 0;
        } else {
            consecutive_failures++;
            if (consecutive_failures >= FINVIZ_MAX_RETRIES) {
                fprintf(stderr, "Error: Aborting FINVIZ scrape after %d consecutive failures\n",
                        consecutive_failures);
                break;
            }
        }
    }

    nerd_trader_curl_cleanup(ctx.curl_handle);
    nerd_trader_memory_free(&chunk);

    return ctx.added;
}

int ticker_scraper_scrape_finviz(const MarketPlace marketplace)
{
    int item_count = 0;

    if (marketplace == MPLACE_NASDAQ) {
        item_count += ticker_scraper_scrape_finviz_internal(FINVIZ_MPLACE_NASDAQ, MPLACE_NASDAQ);
    } else if (marketplace == MPLACE_NYSE) {
        item_count += ticker_scraper_scrape_finviz_internal(FINVIZ_MPLACE_NYSE, MPLACE_NYSE);
        // Finviz requires NYSE American to be scraped separately, as legacy "AMEX"
        item_count += ticker_scraper_scrape_finviz_internal(FINVIZ_MPLACE_AMEX, MPLACE_NYSE);
    } else {
        fprintf(stderr, "FINVIZ does not provide data for given marketplace\n");
    }

    return item_count;
}
