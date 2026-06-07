#include "lcd_display.h"

#include "board_config.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "audio_hal.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "ui_face.h"
#include "lvgl.h"

static const char *TAG = "lcd";

#define LCD_BACKLIGHT_FREQ_HZ  25000
#define LCD_BACKLIGHT_DUTY_MAX 1023

static esp_err_t lcd_backlight_set_percent(int percent)
{
    if (percent < 0) {
        percent = 0;
    }
    if (percent > 100) {
        percent = 100;
    }
    uint32_t duty = (LCD_BACKLIGHT_DUTY_MAX * (uint32_t)percent) / 100;
    ESP_RETURN_ON_ERROR(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty), TAG, "duty");
    ESP_RETURN_ON_ERROR(ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0), TAG, "duty upd");
    return ESP_OK;
}

static esp_err_t lcd_backlight_init(void)
{
    ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = LCD_BACKLIGHT_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "ledc timer");

    ledc_channel_config_t channel = {
        .gpio_num = BOARD_LCD_BACKLIGHT,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
        .hpoint = 0,
        .flags.output_invert = 1,
    };
    ESP_RETURN_ON_ERROR(ledc_channel_config(&channel), TAG, "ledc ch");
    return lcd_backlight_set_percent(100);
}

esp_err_t lcd_display_init(void)
{
    const lvgl_port_cfg_t lvgl_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    ESP_RETURN_ON_ERROR(lvgl_port_init(&lvgl_cfg), TAG, "lvgl port");

    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_panel_handle_t panel = NULL;

    spi_bus_config_t bus_cfg = {
        .mosi_io_num = BOARD_LCD_MOSI,
        .miso_io_num = GPIO_NUM_NC,
        .sclk_io_num = BOARD_LCD_SCLK,
        .quadwp_io_num = GPIO_NUM_NC,
        .quadhd_io_num = GPIO_NUM_NC,
        .max_transfer_sz = BOARD_LCD_WIDTH * BOARD_LCD_HEIGHT * sizeof(uint16_t),
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI3_HOST, &bus_cfg, SPI_DMA_CH_AUTO), TAG, "spi bus");

    esp_lcd_panel_io_spi_config_t io_cfg = {
        .cs_gpio_num = GPIO_NUM_NC,
        .dc_gpio_num = BOARD_LCD_DC,
        .spi_mode = 2,
        .pclk_hz = 80 * 1000 * 1000,
        .trans_queue_depth = 10,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi(SPI3_HOST, &io_cfg, &io), TAG, "panel io");

    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = GPIO_NUM_NC,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_st7789(io, &panel_cfg, &panel), TAG, "st7789");

    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel), TAG, "panel reset");
    ESP_RETURN_ON_ERROR(audio_hal_lcd_reset_for_init(), TAG, "pca9557 lcd reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "panel init");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_invert_color(panel, true), TAG, "invert");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_disp_on_off(panel, true), TAG, "disp on");

    const lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = io,
        .panel_handle = panel,
        .buffer_size = BOARD_LCD_WIDTH * 20,
        .double_buffer = false,
        .hres = BOARD_LCD_WIDTH,
        .vres = BOARD_LCD_HEIGHT,
        .monochrome = false,
        .rotation = {
            .swap_xy = BOARD_LCD_SWAP_XY,
            .mirror_x = BOARD_LCD_MIRROR_X,
            .mirror_y = BOARD_LCD_MIRROR_Y,
        },
        .flags = {
            .buff_dma = true,
            .buff_spiram = false,
        },
    };
    ESP_RETURN_ON_FALSE(lvgl_port_add_disp(&disp_cfg) != NULL, ESP_FAIL, TAG, "lvgl disp");

    lvgl_port_lock(0);
    ui_face_create(lv_scr_act());
    lvgl_port_unlock();

    ESP_RETURN_ON_ERROR(lcd_backlight_init(), TAG, "backlight");

    ESP_LOGI(TAG, "ST7789 %dx%d face UI ready", BOARD_LCD_WIDTH, BOARD_LCD_HEIGHT);
    return ESP_OK;
}

void lcd_display_lock(void)
{
    lvgl_port_lock(0);
}

void lcd_display_unlock(void)
{
    lvgl_port_unlock();
}

void lcd_display_set_state(lcd_app_state_t state)
{
    lvgl_port_lock(0);
    ui_face_set_mode(state);
    lvgl_port_unlock();
}

void lcd_face_set_emotion(lcd_face_emotion_t emotion)
{
    lvgl_port_lock(0);
    ui_face_set_emotion(emotion);
    lvgl_port_unlock();
}

void lcd_face_set_audio_level(int level)
{
    lvgl_port_lock(0);
    ui_face_set_audio_level(level);
    lvgl_port_unlock();
}

void lcd_face_poll(void)
{
    ui_face_poll();
}

lcd_face_emotion_t lcd_face_emotion_from_string(const char *name)
{
    return ui_face_emotion_from_string(name);
}

void lcd_display_set_wifi_status(bool connected, int8_t rssi)
{
    (void)rssi;
    lvgl_port_lock(0);
    ui_face_set_wifi_dot(connected);
    lvgl_port_unlock();
}

void lcd_display_set_hint(const char *hint)
{
    (void)hint;
}

void lcd_display_set_user_text(const char *text)
{
    (void)text;
}

void lcd_display_set_ai_text(const char *text)
{
    (void)text;
}
