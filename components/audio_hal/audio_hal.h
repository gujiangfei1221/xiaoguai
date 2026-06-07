#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

typedef struct {
    int peak;
    int min_abs;
    int hot_pct;
} audio_record_stats_t;

esp_err_t audio_hal_init(void);
esp_err_t audio_hal_start_record(void);
esp_err_t audio_hal_stop_record(uint8_t **pcm, size_t *pcm_bytes);
void audio_hal_release_record_buffer(uint8_t *pcm);
esp_err_t audio_hal_play_pcm(const uint8_t *pcm, size_t pcm_bytes);
esp_err_t audio_hal_play_pcm_begin(void);
esp_err_t audio_hal_play_pcm_write(const uint8_t *pcm, size_t pcm_bytes);
esp_err_t audio_hal_play_pcm_end(void);
int audio_hal_get_recording_level(void);
esp_err_t audio_hal_set_volume(int volume_percent);
esp_err_t audio_hal_enable_pa(bool enable);
esp_err_t audio_hal_lcd_reset_for_init(void);
void audio_hal_poll(void);
int audio_hal_get_record_peak(const uint8_t *pcm, size_t pcm_bytes);
void audio_hal_analyze_record(const uint8_t *pcm, size_t pcm_bytes, audio_record_stats_t *stats);
bool audio_hal_record_usable(const audio_record_stats_t *stats);
