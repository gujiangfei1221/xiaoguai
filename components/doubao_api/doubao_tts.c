#include "doubao_api.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "board_config.h"
#include "cJSON.h"
#include "doubao_http.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "mbedtls/base64.h"
#include "sdkconfig.h"

static const char *TAG = "doubao_tts";

#define TTS_V3_SSE_URL "https://openspeech.bytedance.com/api/v3/tts/unidirectional/sse"
#define TTS_RESP_BUF_SIZE (512 * 1024)

static void tts_make_reqid(char *buf, size_t len)
{
    uint32_t a = esp_random();
    uint32_t b = esp_random();
    uint32_t c = esp_random();
    uint32_t d = esp_random();
    snprintf(buf, len, "%08" PRIx32 "-%04x-%04x-%04x-%08" PRIx32 "%04x", a, (unsigned)(b >> 16) & 0xffff,
             (unsigned)b & 0xffff, (unsigned)(c >> 16) & 0xffff, c, (unsigned)d & 0xffff);
}

static char *tts_build_body_v3(const char *text, const char *speaker)
{
    cJSON *root = cJSON_CreateObject();
    cJSON *user = cJSON_CreateObject();
    cJSON *req_params = cJSON_CreateObject();
    cJSON *audio_params = cJSON_CreateObject();

    cJSON_AddStringToObject(user, "uid", g_doubao_device_id);
    cJSON_AddItemToObject(root, "user", user);

    cJSON_AddStringToObject(req_params, "text", text);
    cJSON_AddStringToObject(req_params, "speaker", speaker);
    cJSON_AddStringToObject(audio_params, "format", "pcm");
    cJSON_AddNumberToObject(audio_params, "sample_rate", BOARD_AUDIO_SAMPLE_RATE);
    cJSON_AddNumberToObject(audio_params, "speech_rate", 0);
    cJSON_AddNumberToObject(audio_params, "loudness_rate", 0);
    cJSON_AddItemToObject(req_params, "audio_params", audio_params);
    cJSON_AddItemToObject(root, "req_params", req_params);

    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return body;
}

static esp_err_t tts_append_b64_pcm_len(uint8_t **buf, size_t *total, const char *b64, size_t b64_len)
{
    if (!b64 || b64_len == 0) {
        return ESP_OK;
    }

    const char *decode_src = b64;
    size_t decode_len = b64_len;
    char *pad_heap = NULL;
    if (b64_len % 4 != 0) {
        size_t pad = 4 - (b64_len % 4);
        pad_heap = heap_caps_malloc(b64_len + pad, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!pad_heap) {
            return ESP_ERR_NO_MEM;
        }
        memcpy(pad_heap, b64, b64_len);
        memset(pad_heap + b64_len, '=', pad);
        decode_src = pad_heap;
        decode_len = b64_len + pad;
    }

    size_t max_out = (decode_len / 4) * 3;
    uint8_t *chunk = heap_caps_malloc(max_out, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!chunk) {
        free(pad_heap);
        return ESP_ERR_NO_MEM;
    }

    size_t olen = 0;
    int rc = mbedtls_base64_decode(chunk, max_out, &olen, (const unsigned char *)decode_src, decode_len);
    free(pad_heap);
    if (rc != 0 || olen == 0) {
        free(chunk);
        return ESP_FAIL;
    }

    uint8_t *next = *buf ? heap_caps_realloc(*buf, *total + olen, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
                         : heap_caps_malloc(olen, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!next) {
        free(chunk);
        return ESP_ERR_NO_MEM;
    }
    memcpy(next + *total, chunk, olen);
    free(chunk);
    *buf = next;
    *total += olen;
    return ESP_OK;
}

static esp_err_t tts_append_data_field(char *json, size_t json_len, uint8_t **pcm, size_t *pcm_bytes)
{
    const char *data_key = "\"data\":\"";
    const char *end = json + json_len;
    const char *data_start = NULL;
    for (const char *p = json; p + 9 <= end; ++p) {
        if (memcmp(p, data_key, 9) == 0) {
            data_start = p + 9;
            break;
        }
    }
    if (!data_start) {
        return ESP_OK;
    }

    const char *data_end = data_start;
    while (data_end < end && *data_end != '"') {
        ++data_end;
    }
    if (data_end <= data_start) {
        return ESP_OK;
    }
    return tts_append_b64_pcm_len(pcm, pcm_bytes, data_start, (size_t)(data_end - data_start));
}

static esp_err_t tts_parse_json_chunk(char *json, size_t json_len, uint8_t **pcm, size_t *pcm_bytes)
{
    if (!json || json_len == 0) {
        return ESP_OK;
    }

    char saved = json[json_len];
    json[json_len] = '\0';

    cJSON *root = cJSON_Parse(json);
    if (!root) {
        json[json_len] = saved;
        int api_code = -1;
        const char *code_key = "\"code\"";
        for (const char *p = json; p + 8 <= json + json_len; ++p) {
            if (memcmp(p, code_key, 6) == 0) {
                p += 6;
                while (p < json + json_len && (*p == ' ' || *p == ':')) {
                    ++p;
                }
                api_code = atoi(p);
                break;
            }
        }
        if (api_code == 20000000) {
            return ESP_OK;
        }
        if (api_code != 0 && api_code != -1) {
            ESP_LOGW(TAG, "TTS stream code=%d (manual)", api_code);
            return ESP_FAIL;
        }
        if (api_code == 0) {
            esp_err_t err = tts_append_data_field(json, json_len, pcm, pcm_bytes);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "TTS manual chunk decode failed");
                return ESP_OK;
            }
            return ESP_OK;
        }
        return ESP_OK;
    }

    json[json_len] = saved;

    cJSON *code = cJSON_GetObjectItem(root, "code");
    cJSON *message = cJSON_GetObjectItem(root, "message");
    cJSON *data = cJSON_GetObjectItem(root, "data");
    int api_code = cJSON_IsNumber(code) ? code->valueint : -1;

    esp_err_t err = ESP_OK;
    if (api_code == 20000000) {
        cJSON_Delete(root);
        return ESP_OK;
    }
    if (api_code != 0 && api_code != -1) {
        ESP_LOGW(TAG, "TTS stream code=%d msg=%s", api_code,
                 cJSON_IsString(message) ? message->valuestring : "-");
        cJSON_Delete(root);
        return ESP_FAIL;
    }
    if (api_code == 0 && cJSON_IsString(data) && data->valuestring[0]) {
        err = tts_append_b64_pcm_len(pcm, pcm_bytes, data->valuestring, strlen(data->valuestring));
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "TTS chunk decode failed len=%u", (unsigned)strlen(data->valuestring));
            err = ESP_OK;
        }
    }
    cJSON_Delete(root);
    return err;
}

static esp_err_t tts_parse_stream_pcm(char *resp, size_t resp_len, uint8_t **pcm, size_t *pcm_bytes)
{
    *pcm = NULL;
    *pcm_bytes = 0;

    const char *p = resp;
    const char *end = resp + resp_len;
    size_t chunks = 0;

    while (p < end) {
        const char *line_end = memchr(p, '\n', (size_t)(end - p));
        size_t line_len = line_end ? (size_t)(line_end - p) : (size_t)(end - p);
        while (line_len > 0 && (p[line_len - 1] == '\r' || p[line_len - 1] == ' ')) {
            --line_len;
        }

        const char *payload = p;
        size_t payload_len = line_len;
        while (payload_len > 0 && (*payload == ' ' || *payload == '\r')) {
            ++payload;
            --payload_len;
        }

        if (payload_len >= 5 && strncmp(payload, "data:", 5) == 0) {
            payload += 5;
            payload_len -= 5;
            while (payload_len > 0 && (*payload == ' ' || *payload == '\r')) {
                ++payload;
                --payload_len;
            }
            if (payload_len > 0) {
                size_t before = *pcm_bytes;
                esp_err_t err = tts_parse_json_chunk((char *)payload, payload_len, pcm, pcm_bytes);
                if (err == ESP_FAIL) {
                    free(*pcm);
                    *pcm = NULL;
                    *pcm_bytes = 0;
                    return ESP_FAIL;
                }
                if (*pcm_bytes > before) {
                    ++chunks;
                }
            }
        } else if (payload_len > 0 && payload[0] == '{') {
            size_t before = *pcm_bytes;
            esp_err_t err = tts_parse_json_chunk((char *)payload, payload_len, pcm, pcm_bytes);
            if (err == ESP_FAIL) {
                free(*pcm);
                *pcm = NULL;
                *pcm_bytes = 0;
                return ESP_FAIL;
            }
            if (*pcm_bytes > before) {
                ++chunks;
            }
        }

        if (!line_end) {
            break;
        }
        p = line_end + 1;
    }

    if (*pcm_bytes == 0) {
        ESP_LOGW(TAG, "TTS no pcm chunks parsed, resp_len=%u", (unsigned)resp_len);
        free(*pcm);
        *pcm = NULL;
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "TTS parsed %u chunk(s), pcm=%u bytes", (unsigned)chunks, (unsigned)*pcm_bytes);
    return ESP_OK;
}

static void tts_fill_headers(doubao_http_header_t *headers, size_t *count, const char *request_id)
{
    size_t i = 0;
    headers[i++] = (doubao_http_header_t){"X-Api-App-Key", CONFIG_XIAOGUIAI_VOLC_APP_ID};
    headers[i++] = (doubao_http_header_t){"X-Api-Access-Key", CONFIG_XIAOGUIAI_VOLC_TOKEN};
    headers[i++] = (doubao_http_header_t){"X-Api-Resource-Id", CONFIG_XIAOGUIAI_TTS_RESOURCE_ID};
    headers[i++] = (doubao_http_header_t){"X-Api-Request-Id", request_id};
    *count = i;
}

static esp_err_t tts_request_once(const char *text, const char *speaker, uint8_t **pcm, size_t *pcm_bytes)
{
    char reqid[40];
    tts_make_reqid(reqid, sizeof(reqid));

    char *body = tts_build_body_v3(text, speaker);
    if (!body) {
        return ESP_ERR_NO_MEM;
    }

    char *resp = heap_caps_malloc(TTS_RESP_BUF_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!resp) {
        free(body);
        return ESP_ERR_NO_MEM;
    }

    doubao_http_header_t headers[4];
    size_t header_count = 0;
    tts_fill_headers(headers, &header_count, reqid);

    doubao_http_meta_t meta = {0};
    size_t body_len = 0;
    int status = 0;
    esp_err_t err = doubao_http_post_json_headers_len(TTS_V3_SSE_URL, headers, header_count, body, resp,
                                                      TTS_RESP_BUF_SIZE, &body_len, &status, &meta);
    free(body);

    if (err != ESP_OK || status < 200 || status >= 300) {
        ESP_LOGW(TAG, "TTS http failed speaker=%s status=%d api=%s msg=%s err=%s resp=%.180s", speaker, status,
                 meta.api_status[0] ? meta.api_status : "-", meta.api_message[0] ? meta.api_message : "-",
                 esp_err_to_name(err), resp);
        free(resp);
        return ESP_FAIL;
    }

    *pcm = NULL;
    *pcm_bytes = 0;
    err = tts_parse_stream_pcm(resp, body_len, pcm, pcm_bytes);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "TTS parse failed speaker=%s body=%u resp=%.180s", speaker, (unsigned)body_len, resp);
    } else if (body_len + 1024 >= TTS_RESP_BUF_SIZE) {
        ESP_LOGW(TAG, "TTS response truncated body=%u cap=%u", (unsigned)body_len, TTS_RESP_BUF_SIZE);
        free(*pcm);
        *pcm = NULL;
        *pcm_bytes = 0;
        err = ESP_FAIL;
    } else {
        ESP_LOGI(TAG, "TTS ok speaker=%s pcm=%u bytes", speaker, (unsigned)*pcm_bytes);
    }
    free(resp);
    return err;
}

esp_err_t doubao_tts_synthesize(const char *text, uint8_t **pcm, size_t *pcm_bytes)
{
    if (!text || !text[0] || !pcm || !pcm_bytes) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!doubao_api_credentials_ready()) {
        return ESP_ERR_INVALID_STATE;
    }

    char speech[280];
    doubao_text_sanitize_speech(text, speech, sizeof(speech));
    if (!speech[0]) {
        ESP_LOGW(TAG, "TTS text empty after sanitize");
        return ESP_ERR_INVALID_ARG;
    }

    return tts_request_once(speech, CONFIG_XIAOGUIAI_TTS_VOICE_TYPE, pcm, pcm_bytes);
}

void doubao_api_release_pcm(uint8_t *pcm)
{
    free(pcm);
}
