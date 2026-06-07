#include "doubao_api.h"

#include <stdlib.h>
#include <string.h>
#include <inttypes.h>

#include "board_config.h"
#include "cJSON.h"
#include "doubao_http.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "sdkconfig.h"

static const char *TAG = "doubao_asr";

#define ASR_SUBMIT_URL "https://openspeech.bytedance.com/api/v3/auc/bigmodel/submit"
#define ASR_QUERY_URL  "https://openspeech.bytedance.com/api/v3/auc/bigmodel/query"

static esp_err_t encode_base64(const uint8_t *in, size_t in_len, char **out_b64)
{
    size_t olen = 0;
    mbedtls_base64_encode(NULL, 0, &olen, in, in_len);
    char *buf = calloc(1, olen + 1);
    ESP_RETURN_ON_FALSE(buf, ESP_ERR_NO_MEM, TAG, "b64 buf");
    ESP_RETURN_ON_ERROR(mbedtls_base64_encode((unsigned char *)buf, olen + 1, &olen, in, in_len), TAG, "b64 enc");
    *out_b64 = buf;
    return ESP_OK;
}

static esp_err_t pcm_to_wav(const uint8_t *pcm, size_t pcm_bytes, uint8_t **wav, size_t *wav_bytes)
{
    const size_t hdr_size = 44;
    uint8_t *buf = heap_caps_malloc(hdr_size + pcm_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    ESP_RETURN_ON_FALSE(buf, ESP_ERR_NO_MEM, TAG, "wav buf");

    uint32_t data_size = (uint32_t)pcm_bytes;
    uint32_t riff_size = 36 + data_size;
    uint32_t sample_rate = BOARD_AUDIO_SAMPLE_RATE;
    uint16_t channels = 1;
    uint16_t bits = 16;
    uint32_t byte_rate = sample_rate * channels * bits / 8;
    uint16_t block_align = channels * bits / 8;

    memcpy(buf + 0, "RIFF", 4);
    memcpy(buf + 4, &riff_size, 4);
    memcpy(buf + 8, "WAVE", 4);
    memcpy(buf + 12, "fmt ", 4);
    uint32_t fmt_size = 16;
    uint16_t audio_format = 1;
    memcpy(buf + 16, &fmt_size, 4);
    memcpy(buf + 20, &audio_format, 2);
    memcpy(buf + 22, &channels, 2);
    memcpy(buf + 24, &sample_rate, 4);
    memcpy(buf + 28, &byte_rate, 4);
    memcpy(buf + 32, &block_align, 2);
    memcpy(buf + 34, &bits, 2);
    memcpy(buf + 36, "data", 4);
    memcpy(buf + 40, &data_size, 4);
    memcpy(buf + hdr_size, pcm, pcm_bytes);

    *wav = buf;
    *wav_bytes = hdr_size + pcm_bytes;
    return ESP_OK;
}

static void make_request_id(char *buf, size_t len)
{
    uint32_t a = esp_random();
    uint32_t b = esp_random();
    uint32_t c = esp_random();
    uint32_t d = esp_random();
    snprintf(buf, len, "%08" PRIx32 "-%04x-%04x-%04x-%08" PRIx32 "%04x", a, (unsigned)(b >> 16) & 0xffff,
             (unsigned)b & 0xffff, (unsigned)(c >> 16) & 0xffff, c, (unsigned)d & 0xffff);
}

static void asr_fill_headers(doubao_http_header_t *headers, size_t *count, const char *request_id,
                             const char *logid)
{
    size_t i = 0;
    headers[i++] = (doubao_http_header_t){"X-Api-App-Key", CONFIG_XIAOGUIAI_VOLC_APP_ID};
    headers[i++] = (doubao_http_header_t){"X-Api-Access-Key", CONFIG_XIAOGUIAI_VOLC_TOKEN};
    headers[i++] = (doubao_http_header_t){"X-Api-Resource-Id", CONFIG_XIAOGUIAI_ASR_RESOURCE_ID};
    headers[i++] = (doubao_http_header_t){"X-Api-Request-Id", request_id};
    headers[i++] = (doubao_http_header_t){"X-Api-Sequence", "-1"};
    if (logid && logid[0]) {
        headers[i++] = (doubao_http_header_t){"X-Tt-Logid", logid};
    }
    *count = i;
}

static char *asr_build_submit_body(const char *b64)
{
    cJSON *root = cJSON_CreateObject();
    cJSON *user = cJSON_CreateObject();
    cJSON *audio = cJSON_CreateObject();
    cJSON *request = cJSON_CreateObject();
    cJSON_AddStringToObject(user, "uid", g_doubao_device_id);
    cJSON_AddItemToObject(root, "user", user);
    cJSON_AddStringToObject(audio, "format", "wav");
    cJSON_AddStringToObject(audio, "data", b64);
    cJSON_AddItemToObject(root, "audio", audio);
    cJSON_AddStringToObject(request, "model_name", "bigmodel");
    cJSON_AddBoolToObject(request, "enable_itn", true);
    cJSON_AddBoolToObject(request, "enable_punc", true);
    cJSON_AddItemToObject(root, "request", request);
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return body;
}

static bool asr_parse_text(const char *resp, char *text, size_t text_size)
{
    cJSON *json = cJSON_Parse(resp);
    if (!json) {
        return false;
    }

    cJSON *result = cJSON_GetObjectItem(json, "result");
    cJSON *t = result ? cJSON_GetObjectItem(result, "text") : cJSON_GetObjectItem(json, "text");
    if (cJSON_IsString(t) && t->valuestring[0]) {
        strncpy(text, t->valuestring, text_size - 1);
        text[text_size - 1] = '\0';
        cJSON_Delete(json);
        return true;
    }

    cJSON *hdr = cJSON_GetObjectItem(json, "header");
    cJSON *msg = hdr ? cJSON_GetObjectItem(hdr, "message") : cJSON_GetObjectItem(json, "message");
    if (cJSON_IsString(msg)) {
        ESP_LOGW(TAG, "ASR server message: %s", msg->valuestring);
    }
    cJSON_Delete(json);
    return false;
}

static bool asr_response_finished(const char *resp)
{
    cJSON *json = cJSON_Parse(resp);
    if (!json) {
        return false;
    }
    cJSON *result = cJSON_GetObjectItem(json, "result");
    cJSON *audio_info = cJSON_GetObjectItem(json, "audio_info");
    bool finished = cJSON_IsObject(result) && (cJSON_IsObject(audio_info) || cJSON_GetObjectItem(result, "additions"));
    cJSON_Delete(json);
    return finished;
}

static esp_err_t asr_http_post(const char *url, doubao_http_header_t *headers, size_t header_count,
                               const char *body, char *resp, size_t resp_size, int *http_status,
                               doubao_http_meta_t *meta)
{
    return doubao_http_post_json_headers(url, headers, header_count, body, resp, resp_size, http_status, meta);
}

esp_err_t doubao_asr_recognize(const uint8_t *pcm, size_t pcm_bytes, char *text, size_t text_size)
{
    if (!pcm || pcm_bytes == 0 || !text || text_size == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!doubao_api_credentials_ready()) {
        ESP_LOGW(TAG, "credentials missing");
        return ESP_ERR_INVALID_STATE;
    }

    text[0] = '\0';

    uint8_t *wav = NULL;
    size_t wav_bytes = 0;
    ESP_RETURN_ON_ERROR(pcm_to_wav(pcm, pcm_bytes, &wav, &wav_bytes), TAG, "wav");

    char *b64 = NULL;
    esp_err_t err = encode_base64(wav, wav_bytes, &b64);
    free(wav);
    ESP_RETURN_ON_ERROR(err, TAG, "encode");

    char *submit_body = asr_build_submit_body(b64);
    free(b64);
    ESP_RETURN_ON_FALSE(submit_body, ESP_ERR_NO_MEM, TAG, "submit body");

    char request_id[40];
    make_request_id(request_id, sizeof(request_id));

    char *resp = heap_caps_malloc(8192, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!resp) {
        free(submit_body);
        return ESP_ERR_NO_MEM;
    }

    doubao_http_header_t headers[6];
    size_t header_count = 0;
    asr_fill_headers(headers, &header_count, request_id, NULL);

    int http_status = 0;
    doubao_http_meta_t meta = {0};
    err = asr_http_post(ASR_SUBMIT_URL, headers, header_count, submit_body, resp, 8192, &http_status, &meta);
    free(submit_body);

    if (err != ESP_OK || http_status < 200 || http_status >= 300) {
        ESP_LOGW(TAG, "ASR submit failed http=%d err=%s", http_status, esp_err_to_name(err));
        free(resp);
        return ESP_FAIL;
    }

    if (asr_parse_text(resp, text, text_size)) {
        free(resp);
        return ESP_OK;
    }

    if (strcmp(meta.api_status, "20000000") == 0) {
        ESP_LOGW(TAG, "ASR submit ok but empty text, resp=%s", resp);
        free(resp);
        return ESP_FAIL;
    }

    if (meta.api_status[0] && strcmp(meta.api_status, "20000001") != 0 && strcmp(meta.api_status, "20000002") != 0) {
        ESP_LOGW(TAG, "ASR submit api=%s msg=%s resp=%s", meta.api_status, meta.api_message, resp);
        free(resp);
        return ESP_FAIL;
    }

    asr_fill_headers(headers, &header_count, request_id, meta.logid);
    const char *query_body = "{}";

    for (int i = 0; i < 20; ++i) {
        vTaskDelay(pdMS_TO_TICKS(500));
        memset(resp, 0, 8192);
        memset(&meta, 0, sizeof(meta));
        err = asr_http_post(ASR_QUERY_URL, headers, header_count, query_body, resp, 8192, &http_status, &meta);
        if (err != ESP_OK || http_status < 200 || http_status >= 300) {
            continue;
        }
        if (asr_parse_text(resp, text, text_size)) {
            free(resp);
            return ESP_OK;
        }
        if (strcmp(meta.api_status, "20000000") == 0 || asr_response_finished(resp)) {
            ESP_LOGW(TAG, "ASR empty text, resp=%s", resp);
            break;
        }
        if (meta.api_status[0] && strcmp(meta.api_status, "20000001") != 0 && strcmp(meta.api_status, "20000002") != 0) {
            ESP_LOGW(TAG, "ASR query api=%s msg=%s resp=%s", meta.api_status, meta.api_message, resp);
            break;
        }
    }

    ESP_LOGW(TAG, "ASR query timeout/fail resp=%s", resp);
    free(resp);
    return ESP_FAIL;
}
