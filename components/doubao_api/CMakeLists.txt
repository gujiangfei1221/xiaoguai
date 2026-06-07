idf_component_register(
    SRCS "doubao_api.c" "doubao_asr.c" "doubao_llm.c" "doubao_tts.c" "doubao_http.c" "doubao_text.c"
    INCLUDE_DIRS "."
    REQUIRES esp_http_client mbedtls json board freertos
    PRIV_REQUIRES esp_wifi
)
