#pragma once

#include "lcd_display.h"
#include "lvgl.h"

void ui_face_create(lv_obj_t *scr);
void ui_face_set_mode(lcd_app_state_t state);
void ui_face_set_emotion(lcd_face_emotion_t emotion);
void ui_face_set_audio_level(int level);
void ui_face_set_wifi_dot(bool connected);
void ui_face_poll(void);

lcd_face_emotion_t ui_face_emotion_from_string(const char *name);
