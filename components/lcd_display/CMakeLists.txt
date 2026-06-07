idf_component_register(
    SRCS "lcd_display.c" "ui_face.c"
    INCLUDE_DIRS "."
    REQUIRES driver esp_lcd board audio_hal lvgl esp_lvgl_port
)
