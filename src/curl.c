#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <curl/curl.h>

#include "config.h"
#include "curl.h"

CURLcode nerd_trader_curl_global_init(void)
{
    return curl_global_init(CURL_GLOBAL_ALL);
}

void nerd_trader_curl_global_cleanup(void)
{
    curl_global_cleanup();
}

bool nerd_trader_memory_init(MemoryStruct *chunk)
{
    if (chunk == NULL) {
        return false;
    }

    chunk->memory = malloc(1);
    if (chunk->memory == NULL) {
        chunk->size = 0;
        return false;
    }

    chunk->memory[0] = '\0';
    chunk->size = 0;
    return true;
}

void nerd_trader_memory_reset(MemoryStruct *chunk)
{
    if (chunk == NULL) {
        return;
    }

    chunk->size = 0;
    if (chunk->memory != NULL) {
        chunk->memory[0] = '\0';
    }
}

void nerd_trader_memory_free(MemoryStruct *chunk)
{
    if (chunk == NULL) {
        return;
    }

    free(chunk->memory);
    chunk->memory = NULL;
    chunk->size = 0;
}

size_t nerd_trader_curl_write_memory_callback(void *contents, size_t size,
                                              size_t nmemb, void *userp)
{
    if (size != 0 && nmemb > SIZE_MAX / size) {
        return 0;
    }

    size_t realsize = size * nmemb;
    MemoryStruct *mem = (MemoryStruct *)userp;
    if (mem == NULL) {
        return 0;
    }

    if (realsize > SIZE_MAX - mem->size - 1) {
        return 0;
    }

    char *ptr = realloc(mem->memory, mem->size + realsize + 1);
    if (ptr == NULL) {
#if DEBUG
        fprintf(stderr, "Out of memory!\n");
#endif
        return 0;
    }

    mem->memory = ptr;
    if (realsize > 0) {
        memcpy(&(mem->memory[mem->size]), contents, realsize);
        mem->size += realsize;
    }
    mem->memory[mem->size] = '\0';

    return realsize;
}

CURL *nerd_trader_curl_init(MemoryStruct *chunk)
{
    CURL *curl_handle = curl_easy_init();
    if (curl_handle == NULL) {
        fprintf(stderr, "Error: curl_easy_init() failed\n");
        return NULL;
    }

    /* Send all data to our memory callback */
    curl_easy_setopt(curl_handle, CURLOPT_WRITEFUNCTION,
                     nerd_trader_curl_write_memory_callback);
    curl_easy_setopt(curl_handle, CURLOPT_WRITEDATA, (void *)chunk);

    /* Provide a browser User-Agent and enable built-in decompression */
    curl_easy_setopt(curl_handle, CURLOPT_USERAGENT, USER_AGENT);
    curl_easy_setopt(curl_handle, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl_handle, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl_handle, CURLOPT_IPRESOLVE, (long)CURL_IPRESOLVE_V4);
    curl_easy_setopt(curl_handle, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl_handle, CURLOPT_TIMEOUT, 60L);

    /* Keep TLS certificate and hostname verification enabled */
    curl_easy_setopt(curl_handle, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl_handle, CURLOPT_SSL_VERIFYHOST, 2L);

    return curl_handle;
}

CURLcode nerd_trader_curl_get(CURL *curl_handle, MemoryStruct *chunk,
                              const char *url, long *http_status)
{
    if (http_status != NULL) {
        *http_status = 0;
    }
    if (curl_handle == NULL || chunk == NULL || url == NULL) {
        return CURLE_BAD_FUNCTION_ARGUMENT;
    }

    if (chunk->memory == NULL) {
        if (!nerd_trader_memory_init(chunk)) {
            return CURLE_OUT_OF_MEMORY;
        }
    } else {
        nerd_trader_memory_reset(chunk);
    }

    curl_easy_setopt(curl_handle, CURLOPT_WRITEDATA, (void *)chunk);
    curl_easy_setopt(curl_handle, CURLOPT_URL, url);

    CURLcode res = curl_easy_perform(curl_handle);
    if (res == CURLE_OK && http_status != NULL) {
        curl_easy_getinfo(curl_handle, CURLINFO_RESPONSE_CODE, http_status);
    }

    return res;
}

void nerd_trader_curl_cleanup(CURL *curl_handle)
{
    if (curl_handle != NULL) {
        curl_easy_cleanup(curl_handle);
    }
}
