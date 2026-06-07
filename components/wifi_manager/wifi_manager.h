#pragma once

#include "esp_err.h"
#include "freertos/FreeRTOS.h"

typedef enum {
    WIFI_MGR_EVT_CONNECTING = 0,
    WIFI_MGR_EVT_CONNECTED,
    WIFI_MGR_EVT_DISCONNECTED,
    WIFI_MGR_EVT_SMARTCONFIG,
    WIFI_MGR_EVT_FAILED,
} wifi_mgr_event_t;

typedef void (*wifi_mgr_event_cb_t)(wifi_mgr_event_t event, void *user_data);

esp_err_t wifi_manager_init(void);
esp_err_t wifi_manager_start(void);
esp_err_t wifi_manager_start_smartconfig(void);
bool wifi_manager_is_connected(void);
esp_err_t wifi_manager_wait_connected(TickType_t timeout);
void wifi_manager_set_event_cb(wifi_mgr_event_cb_t cb, void *user_data);
int8_t wifi_manager_get_rssi(void);
