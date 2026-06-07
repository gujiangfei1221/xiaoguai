#include "doubao_http.h"

#include <strings.h>
#include <string.h>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"

static const char *TAG = "doubao_http";

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
    doubao_http_meta_t *meta;
} http_buf_t;

static void http_copy_header(doubao_http_meta_t *meta, const char *key, const char *value)
{
    if (!meta || !key || !value) {
        return;
    }
    if (strcasecmp(key, "X-Api-Status-Code") == 0) {
        strncpy(meta->api_status, value, sizeof(meta->api_status) - 1);
        meta->api_status[sizeof(meta->api_status) - 1] = '\0';
    } else if (strcasecmp(key, "X-Tt-Logid") == 0) {
        strncpy(meta->logid, value, sizeof(meta->logid) - 1);
        meta->logid[sizeof(meta->logid) - 1] = '\0';
    } else if (strcasecmp(key, "X-Api-Message") == 0) {
        strncpy(meta->api_message, value, sizeof(meta->api_message) - 1);
        meta->api_message[sizeof(meta->api_message) - 1] = '\0';
    }
}

static esp_err_t http_event(esp_http_client_event_t *evt)
{
    http_buf_t *out = evt->user_data;
    if (!out) {
        return ESP_OK;
    }
    if (evt->event_id == HTTP_EVENT_ON_HEADER) {
        http_copy_header(out->meta, evt->header_key, evt->header_value);
        return ESP_OK;
    }
    if (evt->event_id != HTTP_EVENT_ON_DATA || !out->buf || !evt->data || evt->data_len <= 0) {
        return ESP_OK;
    }
    size_t copy = evt->data_len;
    if (out->len + copy >= out->cap) {
        copy = out->cap - out->len - 1;
    }
    if (copy > 0) {
        memcpy(out->buf + out->len, evt->data, copy);
        out->len += copy;
        out->buf[out->len] = '\0';
    }
    return ESP_OK;
}

esp_err_t doubao_http_post_json(const char *url, const char *auth_header, const char *body,
                                char *response, size_t response_size, int *http_status)
{
    if (!url || !body || !response || response_size == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    http_buf_t out = {
        .buf = response,
        .cap = response_size,
        .len = 0,
        .meta = NULL,
    };
    response[0] = '\0';

    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 30000,
        .event_handler = http_event,
        .user_data = &out,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        return ESP_FAIL;
    }

    esp_http_client_set_header(client, "Content-Type", "application/json");
    if (auth_header && auth_header[0]) {
        esp_http_client_set_header(client, "Authorization", auth_header);
    }
    esp_http_client_set_post_field(client, body, strlen(body));

    esp_err_t err = esp_http_client_perform(client);
    if (http_status) {
        *http_status = esp_http_client_get_status_code(client);
    }
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "HTTP %d, body %u bytes", out.len > 0 ? esp_http_client_get_status_code(client) : 0,
                 (unsigned)out.len);
    } else {
        ESP_LOGE(TAG, "http perform failed: %s", esp_err_to_name(err));
    }
    esp_http_client_cleanup(client);
    return err;
}

static void copy_response_header(esp_http_client_handle_t client, const char *key, char *dst, size_t dst_size)
{
    if (!dst || dst_size == 0) {
        return;
    }
    dst[0] = '\0';
    char *value = NULL;
    if (esp_http_client_get_header(client, key, &value) == ESP_OK && value) {
        strncpy(dst, value, dst_size - 1);
        dst[dst_size - 1] = '\0';
    }
}

esp_err_t doubao_http_post_json_headers(const char *url, const doubao_http_header_t *headers, size_t header_count,
                                        const char *body, char *response, size_t response_size, int *http_status,
                                        doubao_http_meta_t *meta)
{
    return doubao_http_post_json_headers_len(url, headers, header_count, body, response, response_size, NULL,
                                             http_status, meta);
}

esp_err_t doubao_http_post_json_headers_len(const char *url, const doubao_http_header_t *headers, size_t header_count,
                                            const char *body, char *response, size_t response_size, size_t *body_len,
                                            int *http_status, doubao_http_meta_t *meta)
{
    if (!url || !body || !response || response_size == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    http_buf_t out = {
        .buf = response,
        .cap = response_size,
        .len = 0,
        .meta = meta,
    };
    response[0] = '\0';
    if (meta) {
        meta->api_status[0] = '\0';
        meta->logid[0] = '\0';
        meta->api_message[0] = '\0';
    }

    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 30000,
        .event_handler = http_event,
        .user_data = &out,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        return ESP_FAIL;
    }

    esp_http_client_set_header(client, "Content-Type", "application/json");
    for (size_t i = 0; i < header_count; ++i) {
        if (headers[i].name && headers[i].value) {
            esp_http_client_set_header(client, headers[i].name, headers[i].value);
        }
    }
    esp_http_client_set_post_field(client, body, strlen(body));

    esp_err_t err = esp_http_client_perform(client);
    if (http_status) {
        *http_status = esp_http_client_get_status_code(client);
    }
    if (meta) {
        copy_response_header(client, "X-Api-Status-Code", meta->api_status, sizeof(meta->api_status));
        copy_response_header(client, "X-Tt-Logid", meta->logid, sizeof(meta->logid));
        copy_response_header(client, "X-Api-Message", meta->api_message, sizeof(meta->api_message));
    }
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "HTTP %d api=%s msg=%s body %u bytes", esp_http_client_get_status_code(client),
                 (meta && meta->api_status[0]) ? meta->api_status : "-",
                 (meta && meta->api_message[0]) ? meta->api_message : "-", (unsigned)out.len);
    } else {
        ESP_LOGE(TAG, "http perform failed: %s", esp_err_to_name(err));
    }
    if (body_len) {
        *body_len = out.len;
    }
    esp_http_client_cleanup(client);
    return err;
}
