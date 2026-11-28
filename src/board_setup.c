#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_bt.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "board_setup_priv.h"

static const char *TAG = "board_setup";

#define NTP_SERVER   "pool.ntp.org"
#define RECONNECT_US (2 * 1000000LL)
/* the phone is told the outcome before the restart */
#define RESTART_MS 3000

static esp_timer_handle_t reconnect_timer;
static volatile bool      connected, has_time;

static bool failed(const char *call, esp_err_t err)
{
    if (err != ESP_OK) ESP_LOGE(TAG, "%s: %s", call, esp_err_to_name(err));
    return err != ESP_OK;
}

static void reconnect(void *arg)
{
    (void)arg;
    esp_wifi_connect();
}

static void on_time(struct timeval *tv)
{
    char      text[32];
    struct tm tm;
    localtime_r(&tv->tv_sec, &tm);
    strftime(text, sizeof(text), "%Y-%m-%d %H:%M:%S", &tm);
    ESP_LOGI(TAG, "time from the network: %s", text);
    has_time = true;
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *event = data;
        ESP_LOGW(TAG, "no connection, reason %d: again in %d s", event->reason, (int)(RECONNECT_US / 1000000));
        connected = false;
        esp_timer_stop(reconnect_timer);
        esp_timer_start_once(reconnect_timer, RECONNECT_US);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *event = data;
        wifi_ap_record_t         ap    = {0};
        esp_wifi_sta_get_ap_info(&ap);
        ESP_LOGI(TAG, "connected at %d dBm, address " IPSTR, ap.rssi, IP2STR(&event->ip_info.ip));
        connected = true;
        /* asked now: a request sent before there is a network is repeated only much later */
        esp_netif_sntp_start();
    }
}

static bool nvs_ready(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        if (failed("nvs_flash_erase", nvs_flash_erase())) return false;
        err = nvs_flash_init();
    }
    return !failed("nvs_flash_init", err);
}

static bool wifi_ready(const char *host_name)
{
    if (failed("esp_netif_init", esp_netif_init())) return false;
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_ERR_INVALID_STATE && failed("esp_event_loop_create_default", err)) return false;
    esp_netif_t *netif = esp_netif_create_default_wifi_sta();
    if (!netif) {
        ESP_LOGE(TAG, "esp_netif_create_default_wifi_sta: no interface");
        return false;
    }
    /* before Wi-Fi starts in any way: the router keeps the name it has heard first */
    failed("esp_netif_set_hostname", esp_netif_set_hostname(netif, host_name));
    const wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    return !failed("esp_wifi_init", esp_wifi_init(&config)) && !failed("esp_wifi_set_mode", esp_wifi_set_mode(WIFI_MODE_STA));
}

static bool station_start(wifi_config_t *config, const char *ntp)
{
    /* Bluetooth is for the setup only: its memory goes to the heap until the next restart */
    esp_bt_mem_release(ESP_BT_MODE_BTDM);

    const esp_timer_create_args_t timer = {.callback = reconnect, .name = "board_setup"};
    if (failed("esp_timer_create", esp_timer_create(&timer, &reconnect_timer))) return false;
    if (failed("esp_event_handler_register", esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL)) ||
        failed("esp_event_handler_register", esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL))) {
        return false;
    }

    esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG(ntp);
    sntp.start             = false;
    sntp.sync_cb           = on_time;
    failed("esp_netif_sntp_init", esp_netif_sntp_init(&sntp));

    /* of the access points of one name, the strongest, not the first heard */
    if (config->sta.scan_method != WIFI_ALL_CHANNEL_SCAN || config->sta.sort_method != WIFI_CONNECT_AP_BY_SIGNAL) {
        config->sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
        config->sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
        failed("esp_wifi_set_config", esp_wifi_set_config(WIFI_IF_STA, config));
    }
    if (failed("esp_wifi_start", esp_wifi_start())) return false;
    failed("esp_wifi_set_ps", esp_wifi_set_ps(WIFI_PS_NONE));
    return true;
}

bool board_setup_start(const board_setup_t *setup)
{
    char    name[BOARD_SETUP_NAME_SIZE], host_name[BOARD_SETUP_NAME_SIZE];
    uint8_t mac[6] = {0};
    if (!setup || !setup->name || !setup->pop) {
        ESP_LOGE(TAG, "board_setup_start: a name and a proof of possession");
        return false;
    }
    if (!nvs_ready()) return false;
    esp_read_mac(mac, ESP_MAC_BASE);
    const int length = snprintf(name, sizeof(name), "%s-%02X%02X%02X", setup->name, mac[3], mac[4], mac[5]);
    if (length < 0 || length >= (int)sizeof(name)) {
        ESP_LOGE(TAG, "board_setup_start: the name %s is too long", setup->name);
        return false;
    }
    for (int i = 0; i <= length; ++i)
        host_name[i] = (char)tolower((unsigned char)name[i]);
    if (!wifi_ready(host_name)) return false;

    wifi_config_t config;
    if (failed("esp_wifi_get_config", esp_wifi_get_config(WIFI_IF_STA, &config))) return false;
    if (config.sta.ssid[0]) return station_start(&config, setup->ntp ? setup->ntp : NTP_SERVER);

    if (!board_setup_phone(setup, name)) return false;
    ESP_LOGI(TAG, "the network is kept: restart");
    vTaskDelay(pdMS_TO_TICKS(RESTART_MS));
    esp_restart();
}

bool board_setup_connected(void)
{
    return connected;
}

bool board_setup_has_time(void)
{
    return has_time;
}
