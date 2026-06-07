#include "doubao_api.h"

#include <stdio.h>

#include "esp_log.h"
#include "esp_mac.h"
#include "sdkconfig.h"

static const char *TAG = "doubao_api";
char g_doubao_device_id[32];

esp_err_t doubao_api_init(void)
{
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(g_doubao_device_id, sizeof(g_doubao_device_id), "xg_%02x%02x%02x%02x%02x%02x",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    ESP_LOGI(TAG, "device_id=%s", g_doubao_device_id);
    return ESP_OK;
}

bool doubao_api_credentials_ready(void)
{
    return CONFIG_XIAOGUIAI_VOLC_APP_ID[0] && CONFIG_XIAOGUIAI_VOLC_TOKEN[0] &&
           CONFIG_XIAOGUIAI_DOUBAO_API_KEY[0] && CONFIG_XIAOGUIAI_DOUBAO_ENDPOINT_ID[0];
}
