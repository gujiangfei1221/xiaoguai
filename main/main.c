#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "nvs_flash.h"
#include "sdkconfig.h"
#include <string.h>

#include "audio_hal.h"
#include "board_config.h"
#include "doubao_api.h"
#include "lcd_display.h"
#include "wifi_manager.h"

static const char *TAG = "main";

typedef struct {
    size_t pcm_offset;
    size_t pcm_bytes;
    lcd_face_emotion_t emotion;
} tts_play_segment_t;

#define TTS_MAX_PLAY_SEGMENTS 16

static void app_set_ui_state(lcd_app_state_t state);

static esp_err_t tts_pcm_append(uint8_t **buf, size_t *total, const uint8_t *add, size_t add_len)
{
    if (add_len == 0) {
        return ESP_OK;
    }

    size_t new_total = *total + add_len;
    uint8_t *next = *buf
                        ? heap_caps_realloc(*buf, new_total, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
                        : heap_caps_malloc(new_total, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!next) {
        return ESP_ERR_NO_MEM;
    }

    memcpy(next + *total, add, add_len);
    *buf = next;
    *total = new_total;
    return ESP_OK;
}

static int pcm_to_level(const uint8_t *pcm, size_t pcm_bytes)
{
    int peak = audio_hal_get_record_peak(pcm, pcm_bytes);
    int level = (peak * 100) / 16000;
    if (level > 100) {
        level = 100;
    }
    return level;
}

static esp_err_t synthesize_reply_tts(const doubao_llm_reply_t *reply, uint8_t **pcm_out, size_t *pcm_bytes_out,
                                      tts_play_segment_t *play_segs, int *play_seg_count)
{
    *pcm_out = NULL;
    *pcm_bytes_out = 0;
    *play_seg_count = 0;

    esp_err_t err = ESP_OK;
    for (int i = 0; i < reply->count && *play_seg_count < TTS_MAX_PLAY_SEGMENTS; ++i) {
        const char *text = reply->segments[i].text;
        if (!text[0]) {
            continue;
        }

        uint8_t *pcm = NULL;
        size_t pcm_bytes = 0;
        esp_err_t one = doubao_tts_synthesize(text, &pcm, &pcm_bytes);
        if (one != ESP_OK || pcm_bytes == 0) {
            ESP_LOGW(TAG, "TTS seg failed idx=%d text=%.60s", i, text);
            if (err == ESP_OK) {
                err = one != ESP_OK ? one : ESP_FAIL;
            }
            continue;
        }

        tts_play_segment_t *seg = &play_segs[*play_seg_count];
        seg->pcm_offset = *pcm_bytes_out;
        seg->pcm_bytes = pcm_bytes;
        seg->emotion = lcd_face_emotion_from_string(reply->segments[i].emotion);

        esp_err_t append_err = tts_pcm_append(pcm_out, pcm_bytes_out, pcm, pcm_bytes);
        doubao_api_release_pcm(pcm);
        if (append_err != ESP_OK) {
            doubao_api_release_pcm(*pcm_out);
            *pcm_out = NULL;
            *pcm_bytes_out = 0;
            *play_seg_count = 0;
            return append_err;
        }

        ++(*play_seg_count);
    }

    ESP_LOGI(TAG, "TTS synthesized play_segs=%d pcm=%u bytes", *play_seg_count, (unsigned)*pcm_bytes_out);
    return (*play_seg_count > 0 && *pcm_bytes_out > 0) ? ESP_OK : err;
}

static esp_err_t play_tts_with_emotions(const uint8_t *pcm, const tts_play_segment_t *play_segs, int play_seg_count)
{
    if (!pcm || play_seg_count <= 0) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = audio_hal_play_pcm_begin();
    if (err != ESP_OK) {
        return err;
    }

    app_set_ui_state(LCD_APP_STATE_PLAYING);

    for (int i = 0; i < play_seg_count; ++i) {
        const tts_play_segment_t *seg = &play_segs[i];
        const uint8_t *chunk = pcm + seg->pcm_offset;

        lcd_face_set_emotion(seg->emotion);
        lcd_face_set_audio_level(pcm_to_level(chunk, seg->pcm_bytes));

        esp_err_t write_err = audio_hal_play_pcm_write(chunk, seg->pcm_bytes);
        if (write_err != ESP_OK) {
            err = write_err;
            break;
        }
    }

    esp_err_t end_err = audio_hal_play_pcm_end();
    if (err == ESP_OK) {
        err = end_err;
    }
    return err;
}

typedef enum {
    APP_STATE_IDLE = 0,
    APP_STATE_RECORDING,
    APP_STATE_PROCESSING,
} app_runtime_state_t;

static app_runtime_state_t s_runtime = APP_STATE_IDLE;
static bool s_wifi_ready;

static void app_set_ui_state(lcd_app_state_t state)
{
    lcd_display_set_state(state);
}

static void wifi_event_cb(wifi_mgr_event_t event, void *user_data)
{
    (void)user_data;
    switch (event) {
    case WIFI_MGR_EVT_CONNECTING:
        app_set_ui_state(LCD_APP_STATE_CONNECTING);
        break;
    case WIFI_MGR_EVT_CONNECTED:
        s_wifi_ready = true;
        app_set_ui_state(LCD_APP_STATE_IDLE);
        lcd_display_set_wifi_status(true, wifi_manager_get_rssi());
        break;
    case WIFI_MGR_EVT_DISCONNECTED:
        s_wifi_ready = false;
        lcd_display_set_wifi_status(false, -127);
        break;
    case WIFI_MGR_EVT_SMARTCONFIG:
        app_set_ui_state(LCD_APP_STATE_WIFI_CONFIG);
        break;
    default:
        break;
    }
}

static void voice_pipeline_task(void *arg)
{
    (void)arg;
    uint8_t *pcm = NULL;
    size_t pcm_bytes = 0;
    char user_text[256] = {0};
    doubao_llm_reply_t llm_reply = {0};

    app_set_ui_state(LCD_APP_STATE_ASR);

    if (audio_hal_stop_record(&pcm, &pcm_bytes) != ESP_OK || pcm_bytes < 1600) {
        ESP_LOGW(TAG, "recording too short: %u bytes", (unsigned)pcm_bytes);
        app_set_ui_state(LCD_APP_STATE_IDLE);
        s_runtime = APP_STATE_IDLE;
        vTaskDelete(NULL);
        return;
    }
    audio_record_stats_t stats = {0};
    audio_hal_analyze_record(pcm, pcm_bytes, &stats);
    ESP_LOGI(TAG, "recorded %u bytes, peak=%d min=%d hot=%d%%, starting ASR",
             (unsigned)pcm_bytes, stats.peak, stats.min_abs, stats.hot_pct);
    if (stats.peak < 800) {
        ESP_LOGW(TAG, "recording too quiet, peak=%d", stats.peak);
        app_set_ui_state(LCD_APP_STATE_IDLE);
        s_runtime = APP_STATE_IDLE;
        vTaskDelete(NULL);
        return;
    }
    if (!audio_hal_record_usable(&stats)) {
        ESP_LOGW(TAG, "recording unusable, peak=%d hot=%d%%", stats.peak, stats.hot_pct);
        app_set_ui_state(LCD_APP_STATE_IDLE);
        s_runtime = APP_STATE_IDLE;
        vTaskDelete(NULL);
        return;
    }

    if (!s_wifi_ready || !doubao_api_credentials_ready()) {
        ESP_LOGW(TAG, "wifi=%d credentials=%d", s_wifi_ready, doubao_api_credentials_ready());
        app_set_ui_state(LCD_APP_STATE_IDLE);
        s_runtime = APP_STATE_IDLE;
        vTaskDelete(NULL);
        return;
    }

    if (doubao_asr_recognize(pcm, pcm_bytes, user_text, sizeof(user_text)) != ESP_OK) {
        ESP_LOGW(TAG, "ASR failed");
        app_set_ui_state(LCD_APP_STATE_IDLE);
        s_runtime = APP_STATE_IDLE;
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "ASR: %s", user_text);

    app_set_ui_state(LCD_APP_STATE_LLM);
    if (doubao_llm_chat_segments(user_text, &llm_reply) != ESP_OK) {
        ESP_LOGW(TAG, "LLM failed");
        app_set_ui_state(LCD_APP_STATE_IDLE);
        s_runtime = APP_STATE_IDLE;
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "chat turn %d/%d", doubao_llm_get_history_turns(), CONFIG_XIAOGUIAI_CHAT_MAX_TURNS);

    app_set_ui_state(LCD_APP_STATE_TTS);
    uint8_t *tts_pcm = NULL;
    size_t tts_pcm_bytes = 0;
    tts_play_segment_t play_segs[TTS_MAX_PLAY_SEGMENTS];
    int play_seg_count = 0;
    if (synthesize_reply_tts(&llm_reply, &tts_pcm, &tts_pcm_bytes, play_segs, &play_seg_count) != ESP_OK) {
        app_set_ui_state(LCD_APP_STATE_IDLE);
        s_runtime = APP_STATE_IDLE;
        doubao_api_release_pcm(tts_pcm);
        vTaskDelete(NULL);
        return;
    }

    if (play_tts_with_emotions(tts_pcm, play_segs, play_seg_count) != ESP_OK) {
        ESP_LOGW(TAG, "TTS playback failed");
    }
    doubao_api_release_pcm(tts_pcm);

    app_set_ui_state(LCD_APP_STATE_IDLE);
    s_runtime = APP_STATE_IDLE;
    vTaskDelete(NULL);
}

static void app_task(void *arg)
{
    (void)arg;
    bool was_pressed = false;
    const TickType_t boot_guard_until = xTaskGetTickCount() + pdMS_TO_TICKS(2000);

    while (true) {
        int level = gpio_get_level(BOARD_BOOT_BUTTON);
        bool pressed = (level == 0);
        bool ready = xTaskGetTickCount() >= boot_guard_until;

        if (ready && pressed && !was_pressed && s_runtime == APP_STATE_IDLE) {
            ESP_LOGI(TAG, "BOOT pressed, start recording");
            s_runtime = APP_STATE_RECORDING;
            app_set_ui_state(LCD_APP_STATE_RECORDING);
            audio_hal_start_record();
        } else if (ready && !pressed && was_pressed && s_runtime == APP_STATE_RECORDING) {
            ESP_LOGI(TAG, "BOOT released, start voice pipeline");
            s_runtime = APP_STATE_PROCESSING;
            xTaskCreate(voice_pipeline_task, "voice", 12288, NULL, 5, NULL);
        }

        if (s_runtime == APP_STATE_RECORDING) {
            lcd_face_set_audio_level(audio_hal_get_recording_level());
        }

        was_pressed = pressed;
        audio_hal_poll();
        lcd_face_poll();
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    ESP_LOGI(TAG, "XiaoguAI start");

    wifi_manager_set_event_cb(wifi_event_cb, NULL);

    ESP_ERROR_CHECK(wifi_manager_init());
    ESP_ERROR_CHECK(audio_hal_init());
    ESP_ERROR_CHECK(lcd_display_init());
    ESP_ERROR_CHECK(doubao_api_init());
    ESP_ERROR_CHECK(audio_hal_set_volume(CONFIG_XIAOGUIAI_SPEAKER_VOLUME));

    gpio_config_t btn_cfg = {
        .pin_bit_mask = 1ULL << BOARD_BOOT_BUTTON,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&btn_cfg));

    xTaskCreate(app_task, "app", 6144, NULL, 5, NULL);

    if (wifi_manager_start() != ESP_OK) {
        app_set_ui_state(LCD_APP_STATE_WIFI_CONFIG);
    }
}
