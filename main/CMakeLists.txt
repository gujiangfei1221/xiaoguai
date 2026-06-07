idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES wifi_manager audio_hal doubao_api lcd_display board nvs_flash esp_event driver
)
