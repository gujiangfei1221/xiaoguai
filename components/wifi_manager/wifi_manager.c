#include "wifi_manager.h"

#include <string.h>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_smartconfig.h"
#include "esp_wifi.h"
#include "freertos/event_groups.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

static const char *TAG = "wifi_mgr";

#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT      BIT1
#define WIFI_SC_DONE_BIT   BIT2

#define NVS_NS_WIFI   "wifi_cfg"
#define NVS_KEY_SSID  "ssid"
#define NVS_KEY_PASS  "pass"

static EventGroupHandle_t s_wifi_events;
static wifi_mgr_event_cb_t s_event_cb;
static void *s_event_user;
static bool s_connected;
static bool s_smartconfig_running;
static int s_retry;

static void wifi_emit(wifi_mgr_event_t evt)
{
    if (s_event_cb) {
        s_event_cb(evt, s_event_user);
    }
}

static esp_err_t wifi_load_nvs(char *ssid, size_t ssid_len, char *pass, size_t pass_len)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NS_WIFI, NVS_READONLY, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    size_t len = ssid_len;
    err = nvs_get_str(nvs, NVS_KEY_SSID, ssid, &len);
    if (err == ESP_OK) {
        len = pass_len;
        err = nvs_get_str(nvs, NVS_KEY_PASS, pass, &len);
    }
    nvs_close(nvs);
    return err;
}

static esp_err_t wifi_save_nvs(const char *ssid, const char *pass)
{
    nvs_handle_t nvs;
    ESP_RETURN_ON_ERROR(nvs_open(NVS_NS_WIFI, NVS_READWRITE, &nvs), TAG, "nvs open");
    ESP_RETURN_ON_ERROR(nvs_set_str(nvs, NVS_KEY_SSID, ssid), TAG, "save ssid");
    ESP_RETURN_ON_ERROR(nvs_set_str(nvs, NVS_KEY_PASS, pass), TAG, "save pass");
    ESP_RETURN_ON_ERROR(nvs_commit(nvs), TAG, "commit");
    nvs_close(nvs);
    return ESP_OK;
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT) {
        switch (id) {
        case WIFI_EVENT_STA_START:
            s_retry = 0;
            esp_wifi_connect();
            wifi_emit(WIFI_MGR_EVT_CONNECTING);
            break;
        case WIFI_EVENT_STA_DISCONNECTED:
            s_connected = false;
            wifi_emit(WIFI_MGR_EVT_DISCONNECTED);
            if (s_smartconfig_running) {
                break;
            }
            if (s_retry < 5) {
                s_retry++;
                esp_wifi_connect();
            } else {
                xEventGroupSetBits(s_wifi_events, WIFI_FAIL_BIT);
            }
            break;
        default:
            break;
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        s_connected = true;
        xEventGroupSetBits(s_wifi_events, WIFI_CONNECTED_BIT);
        wifi_emit(WIFI_MGR_EVT_CONNECTED);
        ESP_LOGI(TAG, "got ip");
    } else if (base == SC_EVENT) {
        switch (id) {
        case SC_EVENT_SCAN_DONE:
            ESP_LOGI(TAG, "smartconfig scan done");
            break;
        case SC_EVENT_FOUND_CHANNEL:
            ESP_LOGI(TAG, "smartconfig found channel");
            break;
        case SC_EVENT_GOT_SSID_PSWD: {
            smartconfig_event_got_ssid_pswd_t *evt = data;
            wifi_config_t cfg = {0};
            memcpy(cfg.sta.ssid, evt->ssid, sizeof(cfg.sta.ssid));
            memcpy(cfg.sta.password, evt->password, sizeof(cfg.sta.password));
            ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
            wifi_save_nvs((char *)cfg.sta.ssid, (char *)cfg.sta.password);
            s_smartconfig_running = false;
            esp_smartconfig_stop();
            xEventGroupSetBits(s_wifi_events, WIFI_SC_DONE_BIT);
            esp_wifi_connect();
            break;
        }
        case SC_EVENT_SEND_ACK_DONE:
            ESP_LOGI(TAG, "smartconfig ack sent");
            break;
        default:
            break;
        }
    }
}

static esp_err_t wifi_connect_with_config(const char *ssid, const char *pass)
{
    wifi_config_t cfg = {0};
    strncpy((char *)cfg.sta.ssid, ssid, sizeof(cfg.sta.ssid) - 1);
    strncpy((char *)cfg.sta.password, pass, sizeof(cfg.sta.password) - 1);
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "mode");
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &cfg), TAG, "config");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "start");
    return ESP_OK;
}

esp_err_t wifi_manager_init(void)
{
    s_wifi_events = xEventGroupCreate();
    ESP_RETURN_ON_FALSE(s_wifi_events, ESP_ERR_NO_MEM, TAG, "events");

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(SC_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL));

    ESP_LOGI(TAG, "init ok");
    return ESP_OK;
}

esp_err_t wifi_manager_start(void)
{
    char ssid[33] = {0};
    char pass[65] = {0};

    if (strlen(CONFIG_XIAOGUIAI_WIFI_SSID) > 0) {
        strncpy(ssid, CONFIG_XIAOGUIAI_WIFI_SSID, sizeof(ssid) - 1);
        strncpy(pass, CONFIG_XIAOGUIAI_WIFI_PASSWORD, sizeof(pass) - 1);
    } else if (wifi_load_nvs(ssid, sizeof(ssid), pass, sizeof(pass)) != ESP_OK) {
        ESP_LOGW(TAG, "no saved Wi-Fi, use smartconfig");
        return wifi_manager_start_smartconfig();
    }

    xEventGroupClearBits(s_wifi_events, WIFI_CONNECTED_BIT | WIFI_FAIL_BIT);
    ESP_RETURN_ON_ERROR(wifi_connect_with_config(ssid, pass), TAG, "connect");

    EventBits_t bits = xEventGroupWaitBits(s_wifi_events, WIFI_CONNECTED_BIT | WIFI_FAIL_BIT, pdFALSE, pdFALSE,
                                           pdMS_TO_TICKS(15000));
    if (bits & WIFI_CONNECTED_BIT) {
        return ESP_OK;
    }
    ESP_LOGW(TAG, "connect timeout, fallback smartconfig");
    esp_wifi_stop();
    return wifi_manager_start_smartconfig();
}

esp_err_t wifi_manager_start_smartconfig(void)
{
    s_smartconfig_running = true;
    wifi_emit(WIFI_MGR_EVT_SMARTCONFIG);

    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "mode");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "start");

    smartconfig_start_config_t sc_cfg = SMARTCONFIG_START_CONFIG_DEFAULT();
    sc_cfg.enable_log = true;
    ESP_RETURN_ON_ERROR(esp_smartconfig_set_type(SC_TYPE_ESPTOUCH), TAG, "sc type");
    ESP_RETURN_ON_ERROR(esp_smartconfig_start(&sc_cfg), TAG, "sc start");

    ESP_LOGI(TAG, "SmartConfig (ESP-Touch) started");
    return ESP_OK;
}

bool wifi_manager_is_connected(void)
{
    return s_connected;
}

esp_err_t wifi_manager_wait_connected(TickType_t timeout)
{
    EventBits_t bits = xEventGroupWaitBits(s_wifi_events, WIFI_CONNECTED_BIT, pdFALSE, pdFALSE, timeout);
    return (bits & WIFI_CONNECTED_BIT) ? ESP_OK : ESP_ERR_TIMEOUT;
}

void wifi_manager_set_event_cb(wifi_mgr_event_cb_t cb, void *user_data)
{
    s_event_cb = cb;
    s_event_user = user_data;
}

int8_t wifi_manager_get_rssi(void)
{
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        return ap.rssi;
    }
    return -127;
}
