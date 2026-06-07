#include "ui_face.h"

#include "board_config.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include <math.h>
#include <string.h>

static const char *TAG = "ui_face";

#define EYE_COLOR        0x4DE8FF
#define WIFI_DOT_ON      0x44DD66
#define WIFI_DOT_OFF     0x664444

typedef struct {
    int w;
    int h;
    int radius;
    int y_ofs;
    int gap;
} eye_shape_t;

static lv_obj_t *s_eye_left;
static lv_obj_t *s_eye_right;
static lv_obj_t *s_wifi_dot;

static lcd_app_state_t s_mode = LCD_APP_STATE_BOOT;
static lcd_face_emotion_t s_emotion = LCD_FACE_EMO_NEUTRAL;
static int s_audio_level;
static bool s_wifi_connected;

static lv_timer_t *s_anim_timer;
static int s_anim_phase;
static int s_scan_dx;
static int s_bob_dy;
static bool s_blinking;
static bool s_wink_left;
static bool s_wink_right;

typedef enum {
    IDLE_ACT_NEUTRAL = 0,
    IDLE_ACT_HAPPY,
    IDLE_ACT_PEEK,
    IDLE_ACT_SURPRISED,
    IDLE_ACT_WINK,
    IDLE_ACT_CURIOUS,
    IDLE_ACT_GENTLE,
} idle_action_t;

static idle_action_t s_idle_action;
static int s_idle_action_ticks;
static int s_idle_play_idx;

static const idle_action_t s_idle_playlist[] = {
    IDLE_ACT_NEUTRAL,
    IDLE_ACT_HAPPY,
    IDLE_ACT_PEEK,
    IDLE_ACT_NEUTRAL,
    IDLE_ACT_SURPRISED,
    IDLE_ACT_WINK,
    IDLE_ACT_CURIOUS,
    IDLE_ACT_GENTLE,
    IDLE_ACT_NEUTRAL,
};

static void apply_visuals(void);

static void idle_action_advance(void)
{
    s_idle_action_ticks = 0;
    s_wink_left = false;
    s_wink_right = false;
    s_blinking = false;
    s_scan_dx = 0;

    s_idle_play_idx = (s_idle_play_idx + 1) % (int)(sizeof(s_idle_playlist) / sizeof(s_idle_playlist[0]));
    s_idle_action = s_idle_playlist[s_idle_play_idx];
}

static void idle_anim_update(void)
{
    s_idle_action_ticks++;
    s_bob_dy = (int)(3 * sinf(s_anim_phase * 0.08f));

    switch (s_idle_action) {
    case IDLE_ACT_NEUTRAL:
        s_emotion = LCD_FACE_EMO_NEUTRAL;
        if ((s_anim_phase % 120) == 0) {
            s_blinking = true;
        } else if ((s_anim_phase % 120) == 4) {
            s_blinking = false;
        }
        if (s_idle_action_ticks >= 160) {
            idle_action_advance();
        }
        break;

    case IDLE_ACT_HAPPY:
        s_emotion = LCD_FACE_EMO_HAPPY;
        s_scan_dx = (int)(5 * sinf(s_anim_phase * 0.22f));
        s_bob_dy = (int)(4 * sinf(s_anim_phase * 0.18f));
        if (s_idle_action_ticks >= 90) {
            idle_action_advance();
        }
        break;

    case IDLE_ACT_PEEK:
        s_emotion = LCD_FACE_EMO_NEUTRAL;
        s_scan_dx = (s_idle_action_ticks < 55) ? -14 : 14;
        if (s_idle_action_ticks >= 110) {
            idle_action_advance();
        }
        break;

    case IDLE_ACT_SURPRISED:
        s_emotion = LCD_FACE_EMO_SURPRISED;
        s_bob_dy = 0;
        if (s_idle_action_ticks >= 40) {
            idle_action_advance();
        }
        break;

    case IDLE_ACT_WINK:
        s_emotion = LCD_FACE_EMO_HAPPY;
        s_wink_left = (s_idle_action_ticks >= 8 && s_idle_action_ticks < 55);
        if (s_idle_action_ticks >= 65) {
            idle_action_advance();
        }
        break;

    case IDLE_ACT_CURIOUS:
        s_emotion = LCD_FACE_EMO_CURIOUS;
        s_scan_dx = (int)(6 * sinf(s_anim_phase * 0.16f));
        if (s_idle_action_ticks >= 100) {
            idle_action_advance();
        }
        break;

    case IDLE_ACT_GENTLE:
        s_emotion = LCD_FACE_EMO_GENTLE;
        s_bob_dy = (int)(5 * sinf(s_anim_phase * 0.1f));
        if (s_idle_action_ticks >= 110) {
            idle_action_advance();
        }
        break;

    default:
        idle_action_advance();
        break;
    }

    apply_visuals();
}

static void idle_anim_reset(void)
{
    s_idle_action = IDLE_ACT_NEUTRAL;
    s_idle_action_ticks = 0;
    s_idle_play_idx = 0;
    s_wink_left = false;
    s_wink_right = false;
    s_emotion = LCD_FACE_EMO_NEUTRAL;
}

static eye_shape_t shape_for_emotion(lcd_face_emotion_t emotion)
{
    switch (emotion) {
    case LCD_FACE_EMO_HAPPY:
        return (eye_shape_t){ .w = 30, .h = 14, .radius = 14, .y_ofs = -8, .gap = 52 };
    case LCD_FACE_EMO_SAD:
        return (eye_shape_t){ .w = 26, .h = 12, .radius = 12, .y_ofs = 10, .gap = 50 };
    case LCD_FACE_EMO_SERIOUS:
        return (eye_shape_t){ .w = 20, .h = 52, .radius = 8, .y_ofs = 0, .gap = 54 };
    case LCD_FACE_EMO_SURPRISED:
        return (eye_shape_t){ .w = 34, .h = 34, .radius = 17, .y_ofs = 0, .gap = 58 };
    case LCD_FACE_EMO_THINKING:
        return (eye_shape_t){ .w = 14, .h = 14, .radius = 7, .y_ofs = -12, .gap = 48 };
    case LCD_FACE_EMO_CURIOUS:
        return (eye_shape_t){ .w = 28, .h = 36, .radius = 12, .y_ofs = -4, .gap = 56 };
    case LCD_FACE_EMO_GENTLE:
        return (eye_shape_t){ .w = 22, .h = 44, .radius = 11, .y_ofs = 2, .gap = 50 };
    case LCD_FACE_EMO_NEUTRAL:
    default:
        return (eye_shape_t){ .w = 26, .h = 52, .radius = 12, .y_ofs = 0, .gap = 52 };
    }
}

static void eye_style(lv_obj_t *eye)
{
    lv_obj_set_style_bg_color(eye, lv_color_hex(EYE_COLOR), 0);
    lv_obj_set_style_bg_opa(eye, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(eye, 0, 0);
    lv_obj_set_style_shadow_width(eye, 8, 0);
    lv_obj_set_style_shadow_color(eye, lv_color_hex(EYE_COLOR), 0);
    lv_obj_set_style_shadow_opa(eye, LV_OPA_40, 0);
}

static void apply_eye_shape(const eye_shape_t *shape, int level_boost)
{
    if (!s_eye_left || !s_eye_right) {
        return;
    }

    int h = shape->h + level_boost;
    if (h < 6) {
        h = 6;
    }

    lv_obj_set_size(s_eye_left, shape->w, h);
    lv_obj_set_size(s_eye_right, shape->w, h);
    lv_obj_set_style_radius(s_eye_left, shape->radius, 0);
    lv_obj_set_style_radius(s_eye_right, shape->radius, 0);

    int lx = BOARD_LCD_WIDTH / 2 - shape->gap / 2 - shape->w / 2;
    int rx = BOARD_LCD_WIDTH / 2 + shape->gap / 2 - shape->w / 2;
    int cy = BOARD_LCD_HEIGHT / 2 + shape->y_ofs - h / 2;

    if (s_emotion == LCD_FACE_EMO_CURIOUS) {
        lv_obj_set_size(s_eye_right, shape->w - 8, h - 10);
        rx = BOARD_LCD_WIDTH / 2 + shape->gap / 2 - (shape->w - 8) / 2;
    }

    if (s_wink_left) {
        lv_obj_set_height(s_eye_left, 4);
    }
    if (s_wink_right) {
        lv_obj_set_height(s_eye_right, 4);
    }

    lv_obj_set_pos(s_eye_left, lx + s_scan_dx, cy + s_bob_dy);
    lv_obj_set_pos(s_eye_right, rx + s_scan_dx, cy + s_bob_dy);
}

static void apply_visuals(void)
{
    eye_shape_t shape = shape_for_emotion(s_emotion);
    int boost = 0;

    if (s_mode == LCD_APP_STATE_RECORDING || s_mode == LCD_APP_STATE_PLAYING) {
        boost = (s_audio_level * 18) / 100;
    }
    if (s_blinking) {
        boost = -shape.h + 4;
    }

    apply_eye_shape(&shape, boost);

    if (s_wifi_dot) {
        lv_obj_set_style_bg_color(s_wifi_dot, lv_color_hex(s_wifi_connected ? WIFI_DOT_ON : WIFI_DOT_OFF), 0);
    }
}

static void anim_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    s_anim_phase++;

    switch (s_mode) {
    case LCD_APP_STATE_IDLE:
        idle_anim_update();
        break;

    case LCD_APP_STATE_CONNECTING:
        s_blinking = false;
        s_audio_level = 35 + (int)(25 * (1 + sinf(s_anim_phase * 0.12f)));
        apply_visuals();
        break;

    case LCD_APP_STATE_WIFI_CONFIG:
        s_blinking = (s_anim_phase / 20) % 2;
        apply_visuals();
        break;

    case LCD_APP_STATE_ASR:
        s_blinking = false;
        s_scan_dx = (int)(10 * sinf(s_anim_phase * 0.18f));
        apply_visuals();
        break;

    case LCD_APP_STATE_LLM:
        s_emotion = LCD_FACE_EMO_THINKING;
        s_blinking = false;
        s_bob_dy = (int)(6 * sinf(s_anim_phase * 0.15f));
        apply_visuals();
        break;

    case LCD_APP_STATE_TTS:
        s_blinking = false;
        s_audio_level = 20 + (int)(30 * (1 + sinf(s_anim_phase * 0.25f)));
        apply_visuals();
        break;

    case LCD_APP_STATE_RECORDING:
    case LCD_APP_STATE_PLAYING:
        s_blinking = false;
        apply_visuals();
        break;

    default:
        break;
    }
}

void ui_face_create(lv_obj_t *scr)
{
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    s_eye_left = lv_obj_create(scr);
    s_eye_right = lv_obj_create(scr);
    eye_style(s_eye_left);
    eye_style(s_eye_right);
    lv_obj_clear_flag(s_eye_left, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(s_eye_right, LV_OBJ_FLAG_SCROLLABLE);

    s_wifi_dot = lv_obj_create(scr);
    lv_obj_set_size(s_wifi_dot, 6, 6);
    lv_obj_set_style_radius(s_wifi_dot, 3, 0);
    lv_obj_set_style_border_width(s_wifi_dot, 0, 0);
    lv_obj_set_style_bg_opa(s_wifi_dot, LV_OPA_COVER, 0);
    lv_obj_align(s_wifi_dot, LV_ALIGN_TOP_MID, 0, 8);

    s_anim_timer = lv_timer_create(anim_timer_cb, 40, NULL);

    s_mode = LCD_APP_STATE_BOOT;
    s_emotion = LCD_FACE_EMO_NEUTRAL;
    idle_anim_reset();
    apply_visuals();
    ESP_LOGI(TAG, "face UI ready");
}

void ui_face_set_mode(lcd_app_state_t state)
{
    s_mode = state;
    s_anim_phase = 0;
    s_blinking = false;
    s_scan_dx = 0;
    s_bob_dy = 0;
    s_wink_left = false;
    s_wink_right = false;

    switch (state) {
    case LCD_APP_STATE_RECORDING:
        s_emotion = LCD_FACE_EMO_NEUTRAL;
        break;
    case LCD_APP_STATE_ASR:
        s_emotion = LCD_FACE_EMO_NEUTRAL;
        break;
    case LCD_APP_STATE_LLM:
        s_emotion = LCD_FACE_EMO_THINKING;
        break;
    case LCD_APP_STATE_TTS:
        s_emotion = LCD_FACE_EMO_NEUTRAL;
        break;
    case LCD_APP_STATE_PLAYING:
        break;
    case LCD_APP_STATE_WIFI_CONFIG:
        s_emotion = LCD_FACE_EMO_CURIOUS;
        break;
    case LCD_APP_STATE_CONNECTING:
        s_emotion = LCD_FACE_EMO_NEUTRAL;
        break;
    case LCD_APP_STATE_IDLE:
        idle_anim_reset();
        break;
    default:
        break;
    }

    apply_visuals();
}

void ui_face_set_emotion(lcd_face_emotion_t emotion)
{
    s_emotion = emotion;
    apply_visuals();
}

void ui_face_set_audio_level(int level)
{
    if (level < 0) {
        level = 0;
    }
    if (level > 100) {
        level = 100;
    }
    s_audio_level = level;
    if (s_mode == LCD_APP_STATE_RECORDING || s_mode == LCD_APP_STATE_PLAYING) {
        apply_visuals();
    }
}

void ui_face_set_wifi_dot(bool connected)
{
    s_wifi_connected = connected;
    apply_visuals();
}

void ui_face_poll(void)
{
    /* LVGL timer drives animations; hook for future use */
}

lcd_face_emotion_t ui_face_emotion_from_string(const char *name)
{
    if (!name || !name[0]) {
        return LCD_FACE_EMO_NEUTRAL;
    }
    if (strcmp(name, "happy") == 0) {
        return LCD_FACE_EMO_HAPPY;
    }
    if (strcmp(name, "sad") == 0) {
        return LCD_FACE_EMO_SAD;
    }
    if (strcmp(name, "serious") == 0) {
        return LCD_FACE_EMO_SERIOUS;
    }
    if (strcmp(name, "surprised") == 0) {
        return LCD_FACE_EMO_SURPRISED;
    }
    if (strcmp(name, "thinking") == 0) {
        return LCD_FACE_EMO_THINKING;
    }
    if (strcmp(name, "curious") == 0) {
        return LCD_FACE_EMO_CURIOUS;
    }
    if (strcmp(name, "gentle") == 0) {
        return LCD_FACE_EMO_GENTLE;
    }
    return LCD_FACE_EMO_NEUTRAL;
}
