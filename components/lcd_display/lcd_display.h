#pragma once

#include <stdbool.h>

#include "esp_err.h"

typedef enum {
    LCD_APP_STATE_BOOT = 0,
    LCD_APP_STATE_WIFI_CONFIG,
    LCD_APP_STATE_CONNECTING,
    LCD_APP_STATE_IDLE,
    LCD_APP_STATE_RECORDING,
    LCD_APP_STATE_ASR,
    LCD_APP_STATE_LLM,
    LCD_APP_STATE_TTS,
    LCD_APP_STATE_PLAYING,
} lcd_app_state_t;

typedef enum {
    LCD_FACE_EMO_NEUTRAL = 0,
    LCD_FACE_EMO_HAPPY,
    LCD_FACE_EMO_SAD,
    LCD_FACE_EMO_SERIOUS,
    LCD_FACE_EMO_SURPRISED,
    LCD_FACE_EMO_THINKING,
    LCD_FACE_EMO_CURIOUS,
    LCD_FACE_EMO_GENTLE,
} lcd_face_emotion_t;

esp_err_t lcd_display_init(void);
void lcd_display_set_state(lcd_app_state_t state);
void lcd_face_set_emotion(lcd_face_emotion_t emotion);
void lcd_face_set_audio_level(int level);
void lcd_face_poll(void);
lcd_face_emotion_t lcd_face_emotion_from_string(const char *name);
void lcd_display_set_wifi_status(bool connected, int8_t rssi);
void lcd_display_lock(void);
void lcd_display_unlock(void);

/* Legacy no-op APIs kept for minimal churn in other modules */
void lcd_display_set_hint(const char *hint);
void lcd_display_set_user_text(const char *text);
void lcd_display_set_ai_text(const char *text);
