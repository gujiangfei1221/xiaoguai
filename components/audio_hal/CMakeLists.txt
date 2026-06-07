idf_component_register(
    SRCS "audio_hal.c" "pca9557.c"
    INCLUDE_DIRS "."
    REQUIRES driver esp_driver_i2c esp_driver_i2s board
    PRIV_REQUIRES esp_codec_dev
)
