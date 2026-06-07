#pragma once

#include <stddef.h>

#include "esp_err.h"

typedef struct {
    const char *name;
    const char *value;
} doubao_http_header_t;

typedef struct {
    char api_status[32];
    char logid[80];
    char api_message[128];
} doubao_http_meta_t;

esp_err_t doubao_http_post_json(const char *url, const char *auth_header, const char *body,
                                char *response, size_t response_size, int *http_status);

esp_err_t doubao_http_post_json_headers(const char *url, const doubao_http_header_t *headers, size_t header_count,
                                        const char *body, char *response, size_t response_size, int *http_status,
                                        doubao_http_meta_t *meta);

esp_err_t doubao_http_post_json_headers_len(const char *url, const doubao_http_header_t *headers, size_t header_count,
                                            const char *body, char *response, size_t response_size, size_t *body_len,
                                            int *http_status, doubao_http_meta_t *meta);
