#pragma once

#include <stdbool.h>
#include <stddef.h>

#include <curl/curl.h>

typedef struct MemoryStruct {
    char *memory;
    size_t size;
} MemoryStruct;

CURLcode nerd_trader_curl_global_init(void);
void nerd_trader_curl_global_cleanup(void);

bool nerd_trader_memory_init(MemoryStruct *chunk);
void nerd_trader_memory_reset(MemoryStruct *chunk);
void nerd_trader_memory_free(MemoryStruct *chunk);

CURL *nerd_trader_curl_init(MemoryStruct *chunk);
void nerd_trader_curl_cleanup(CURL *curl_handle);
CURLcode nerd_trader_curl_get(CURL *curl_handle, MemoryStruct *chunk,
                              const char *url, long *http_status);
size_t nerd_trader_curl_write_memory_callback(void *contents, size_t size,
                                              size_t nmemb, void *userp);
