#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#include "esp_err.h"
#include "doubao_text.h"

#define DOUBAO_MAX_SPEECH_SEGMENTS 16
#define DOUBAO_SEGMENT_TEXT_MAX    96

typedef struct {
    char text[DOUBAO_SEGMENT_TEXT_MAX];
    char emotion[16];
} doubao_speech_segment_t;

typedef struct {
    doubao_speech_segment_t segments[DOUBAO_MAX_SPEECH_SEGMENTS];
    int count;
} doubao_llm_reply_t;

esp_err_t doubao_api_init(void);
bool doubao_api_credentials_ready(void);
esp_err_t doubao_asr_recognize(const uint8_t *pcm, size_t pcm_bytes, char *text, size_t text_size);
esp_err_t doubao_llm_chat_segments(const char *user_text, doubao_llm_reply_t *reply);
void doubao_llm_clear_history(void);
int doubao_llm_get_history_turns(void);
esp_err_t doubao_tts_synthesize(const char *text, uint8_t **pcm, size_t *pcm_bytes);
void doubao_api_release_pcm(uint8_t *pcm);

extern char g_doubao_device_id[32];
