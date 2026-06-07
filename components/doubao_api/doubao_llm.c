#include "doubao_api.h"

#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "doubao_http.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "sdkconfig.h"

static const char *TAG = "doubao_llm";

#define CHAT_USER_TEXT_MAX      256
#define CHAT_ASSISTANT_TEXT_MAX 512

typedef struct {
    char user[CHAT_USER_TEXT_MAX];
    char assistant[CHAT_ASSISTANT_TEXT_MAX];
} chat_turn_t;

static chat_turn_t s_history[CONFIG_XIAOGUIAI_CHAT_MAX_TURNS];
static int s_history_turns;

static const char *k_json_system_suffix =
    " 你必须只输出一个 JSON 对象，格式为："
    "{\"segments\":[{\"text\":\"口语短句\",\"emotion\":\"情绪\"}, ...]}。"
    "emotion 只能从以下选一个：neutral, happy, sad, serious, surprised, thinking, curious, gentle。"
    "每句 text 8-40 字，按口语断句，不要 markdown，不要 emoji，不要任何 JSON 以外的文字。"
    "若存在历史对话，请结合上下文理解当前用户问题后再回答。";

static void llm_strip_code_fence(const char *in, char *out, size_t out_size)
{
    if (!in || !out || out_size == 0) {
        return;
    }

    const char *start = in;
    while (*start == ' ' || *start == '\n' || *start == '\r' || *start == '\t') {
        ++start;
    }

    if (strncmp(start, "```", 3) == 0) {
        start += 3;
        while (*start == ' ' || *start == '\n' || *start == '\r') {
            ++start;
        }
        if (strncmp(start, "json", 4) == 0) {
            start += 4;
        }
        while (*start == ' ' || *start == '\n' || *start == '\r') {
            ++start;
        }
    }

    size_t len = strlen(start);
    while (len > 0 && (start[len - 1] == ' ' || start[len - 1] == '\n' || start[len - 1] == '\r')) {
        --len;
    }
    if (len >= 3 && start[len - 3] == '`' && start[len - 2] == '`' && start[len - 1] == '`') {
        len -= 3;
    }

    if (len >= out_size) {
        len = out_size - 1;
    }
    memcpy(out, start, len);
    out[len] = '\0';
}

static esp_err_t llm_parse_segments_json(const char *content, doubao_llm_reply_t *reply)
{
    reply->count = 0;

    char json_buf[4096];
    llm_strip_code_fence(content, json_buf, sizeof(json_buf));

    cJSON *root = cJSON_Parse(json_buf);
    if (!root) {
        return ESP_FAIL;
    }

    cJSON *segments = cJSON_GetObjectItem(root, "segments");
    if (!cJSON_IsArray(segments)) {
        cJSON_Delete(root);
        return ESP_FAIL;
    }

    int n = cJSON_GetArraySize(segments);
    for (int i = 0; i < n && reply->count < DOUBAO_MAX_SPEECH_SEGMENTS; ++i) {
        cJSON *item = cJSON_GetArrayItem(segments, i);
        cJSON *text = item ? cJSON_GetObjectItem(item, "text") : NULL;
        cJSON *emotion = item ? cJSON_GetObjectItem(item, "emotion") : NULL;
        if (!cJSON_IsString(text) || !text->valuestring[0]) {
            continue;
        }

        doubao_speech_segment_t *seg = &reply->segments[reply->count];
        doubao_text_sanitize_speech(text->valuestring, seg->text, sizeof(seg->text));
        if (!seg->text[0]) {
            continue;
        }

        if (cJSON_IsString(emotion) && emotion->valuestring[0]) {
            strncpy(seg->emotion, emotion->valuestring, sizeof(seg->emotion) - 1);
        } else {
            strncpy(seg->emotion, "neutral", sizeof(seg->emotion) - 1);
        }
        ++reply->count;
    }

    cJSON_Delete(root);
    return (reply->count > 0) ? ESP_OK : ESP_FAIL;
}

static void llm_fallback_plain(const char *content, doubao_llm_reply_t *reply)
{
    reply->count = 1;
    doubao_text_sanitize_speech(content, reply->segments[0].text, sizeof(reply->segments[0].text));
    if (!reply->segments[0].text[0]) {
        reply->count = 0;
        return;
    }
    strncpy(reply->segments[0].emotion, "neutral", sizeof(reply->segments[0].emotion) - 1);
}

static void reply_to_assistant_text(const doubao_llm_reply_t *reply, char *out, size_t out_size)
{
    if (!out || out_size == 0) {
        return;
    }
    out[0] = '\0';
    if (!reply) {
        return;
    }

    size_t o = 0;
    for (int i = 0; i < reply->count; ++i) {
        const char *part = reply->segments[i].text;
        if (!part[0]) {
            continue;
        }
        if (o > 0 && o + 1 < out_size) {
            out[o++] = ' ';
        }
        size_t part_len = strlen(part);
        if (o + part_len >= out_size) {
            part_len = out_size - o - 1;
        }
        if (part_len == 0) {
            break;
        }
        memcpy(out + o, part, part_len);
        o += part_len;
        out[o] = '\0';
    }
}

static void history_store_user(const char *user_text, char *dst, size_t dst_size)
{
    if (!dst || dst_size == 0) {
        return;
    }
    dst[0] = '\0';
    if (!user_text) {
        return;
    }
    doubao_text_sanitize_speech(user_text, dst, dst_size);
}

static void history_append_turn(const char *user_text, const char *assistant_text)
{
    int max_turns = CONFIG_XIAOGUIAI_CHAT_MAX_TURNS;
    if (max_turns <= 0) {
        return;
    }

    if (s_history_turns >= max_turns) {
        memmove(&s_history[0], &s_history[1], (size_t)(max_turns - 1) * sizeof(chat_turn_t));
        s_history_turns = max_turns - 1;
    }

    chat_turn_t *turn = &s_history[s_history_turns++];
    history_store_user(user_text, turn->user, sizeof(turn->user));
    turn->assistant[0] = '\0';
    if (assistant_text && assistant_text[0]) {
        doubao_text_sanitize_speech(assistant_text, turn->assistant, sizeof(turn->assistant));
    }
}

void doubao_llm_clear_history(void)
{
    memset(s_history, 0, sizeof(s_history));
    s_history_turns = 0;
    ESP_LOGI(TAG, "chat history cleared");
}

int doubao_llm_get_history_turns(void)
{
    return s_history_turns;
}

esp_err_t doubao_llm_chat_segments(const char *user_text, doubao_llm_reply_t *reply)
{
    if (!user_text || !reply) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!doubao_api_credentials_ready()) {
        return ESP_ERR_INVALID_STATE;
    }

    reply->count = 0;

    char system_prompt[768];
    snprintf(system_prompt, sizeof(system_prompt), "%s%s", CONFIG_XIAOGUIAI_SYSTEM_PROMPT, k_json_system_suffix);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "model", CONFIG_XIAOGUIAI_DOUBAO_ENDPOINT_ID);
    cJSON *messages = cJSON_AddArrayToObject(root, "messages");
    cJSON *sys = cJSON_CreateObject();
    cJSON_AddStringToObject(sys, "role", "system");
    cJSON_AddStringToObject(sys, "content", system_prompt);
    cJSON_AddItemToArray(messages, sys);

    for (int i = 0; i < s_history_turns; ++i) {
        if (s_history[i].user[0]) {
            cJSON *hist_user = cJSON_CreateObject();
            cJSON_AddStringToObject(hist_user, "role", "user");
            cJSON_AddStringToObject(hist_user, "content", s_history[i].user);
            cJSON_AddItemToArray(messages, hist_user);
        }
        if (s_history[i].assistant[0]) {
            cJSON *hist_asst = cJSON_CreateObject();
            cJSON_AddStringToObject(hist_asst, "role", "assistant");
            cJSON_AddStringToObject(hist_asst, "content", s_history[i].assistant);
            cJSON_AddItemToArray(messages, hist_asst);
        }
    }

    cJSON *user = cJSON_CreateObject();
    cJSON_AddStringToObject(user, "role", "user");
    cJSON_AddStringToObject(user, "content", user_text);
    cJSON_AddItemToArray(messages, user);
    cJSON_AddNumberToObject(root, "max_tokens", CONFIG_XIAOGUIAI_LLM_MAX_TOKENS);
    cJSON_AddBoolToObject(root, "stream", false);
    cJSON *response_format = cJSON_CreateObject();
    cJSON_AddStringToObject(response_format, "type", "json_object");
    cJSON_AddItemToObject(root, "response_format", response_format);

    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!body) {
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "LLM request history_turns=%d/%d user=%.80s", s_history_turns, CONFIG_XIAOGUIAI_CHAT_MAX_TURNS,
             user_text);

    char auth[160];
    snprintf(auth, sizeof(auth), "Bearer %s", CONFIG_XIAOGUIAI_DOUBAO_API_KEY);

    char *resp = heap_caps_malloc(32768, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!resp) {
        free(body);
        return ESP_ERR_NO_MEM;
    }

    int status = 0;
    esp_err_t err = doubao_http_post_json("https://ark.cn-beijing.volces.com/api/v3/chat/completions", auth, body,
                                          resp, 32768, &status);
    free(body);

    if (err != ESP_OK || status < 200 || status >= 300) {
        ESP_LOGW(TAG, "LLM HTTP status=%d err=%s resp=%.120s", status, esp_err_to_name(err), resp);
        free(resp);
        return ESP_FAIL;
    }

    cJSON *json = cJSON_Parse(resp);
    free(resp);
    if (!json) {
        return ESP_FAIL;
    }

    cJSON *choices = cJSON_GetObjectItem(json, "choices");
    cJSON *first = cJSON_GetArrayItem(choices, 0);
    cJSON *msg = first ? cJSON_GetObjectItem(first, "message") : NULL;
    cJSON *content = msg ? cJSON_GetObjectItem(msg, "content") : NULL;
    if (!cJSON_IsString(content) || !content->valuestring[0]) {
        cJSON_Delete(json);
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "LLM raw: %.180s%s", content->valuestring, strlen(content->valuestring) > 180 ? "..." : "");

    if (llm_parse_segments_json(content->valuestring, reply) != ESP_OK) {
        ESP_LOGW(TAG, "LLM JSON parse failed, fallback plain text");
        llm_fallback_plain(content->valuestring, reply);
    }

    cJSON_Delete(json);

    if (reply->count <= 0) {
        return ESP_FAIL;
    }

    char assistant_text[CHAT_ASSISTANT_TEXT_MAX];
    reply_to_assistant_text(reply, assistant_text, sizeof(assistant_text));
    history_append_turn(user_text, assistant_text);

    ESP_LOGI(TAG, "LLM segments=%d stored_turns=%d/%d", reply->count, s_history_turns,
             CONFIG_XIAOGUIAI_CHAT_MAX_TURNS);
    for (int i = 0; i < reply->count; ++i) {
        ESP_LOGI(TAG, "  [%d] emo=%s text=%.60s", i, reply->segments[i].emotion, reply->segments[i].text);
    }
    return ESP_OK;
}
