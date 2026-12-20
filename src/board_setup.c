#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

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
#include "mdns.h"
#include "sdkconfig.h"
#if CONFIG_BOARD_SETUP_BLE
#include "esp_bt.h"
#endif

#include "board_setup_form_priv.h"
#include "board_setup_priv.h"

static const char *TAG = "board_setup";

#define NTP_SERVER   "pool.ntp.org"
#define RECONNECT_US (2 * 1000000LL)
/* the phone is told the outcome before the restart */
#define RESTART_MS 3000
/* the page of settings waits for the network so long, and a setup that has another way out waits so long for the phone */
#define NETWORK_MS 60000
#define PHONE_MS   180000
/*
 * a portal that has another way out, of the settings or of the network, waits so long after the page was last opened,
 * or after it has come up when nobody has opened it
 */
#define PORTAL_MS (5 * 60 * 1000)
#define LOOK_MS    100
enum { HOST_NAME_SIZE = 33 }; /* a name in the network has at most 32 bytes */

static esp_timer_handle_t reconnect_timer;
static volatile bool      connected, has_time;
/* the station is the portal's: a reconnection already under way does not connect it */
static volatile bool      station_left;
/* read by the commands of Tcl in a task of their own */
static const board_setup_form_t *volatile started_form;

static void reconnect(void *arg)
{
    (void)arg;
    if (!station_left) esp_wifi_connect();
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

static bool wifi_ready(const char *host_name)
{
    if (board_setup_failed("esp_netif_init", esp_netif_init())) return false;
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_ERR_INVALID_STATE && board_setup_failed("esp_event_loop_create_default", err)) return false;
    esp_netif_t *netif = esp_netif_create_default_wifi_sta();
    if (!netif) {
        ESP_LOGE(TAG, "esp_netif_create_default_wifi_sta: no interface");
        return false;
    }
    /* before Wi-Fi starts in any way: the router keeps the name it has heard first */
    board_setup_failed("esp_netif_set_hostname", esp_netif_set_hostname(netif, host_name));
    const wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    return !board_setup_failed("esp_wifi_init", esp_wifi_init(&config)) && !board_setup_failed("esp_wifi_set_mode", esp_wifi_set_mode(WIFI_MODE_STA));
}

#if CONFIG_BOARD_SETUP_BLE
/*
 * Bluetooth is for the setup only: its memory goes to the heap until the next restart, whenever the program runs. Once:
 * the memory released is the heap's. A controller still up refuses, and keeps its memory.
 */
static void bluetooth_release(void)
{
    static bool released;
    if (!released) released = esp_bt_mem_release(ESP_BT_MODE_BTDM) == ESP_OK;
}
#endif

static bool station_start(wifi_config_t *config, const char *host_name, const char *ntp)
{
#if CONFIG_BOARD_SETUP_BLE
    bluetooth_release();
#endif

    const esp_timer_create_args_t timer = {.callback = reconnect, .name = "board_setup"};
    if (board_setup_failed("esp_timer_create", esp_timer_create(&timer, &reconnect_timer))) return false;
    if (board_setup_failed("esp_event_handler_register", esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL)) ||
        board_setup_failed("esp_event_handler_register", esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL))) {
        return false;
    }

    /* the same name is <name>.local in the network */
    if (!board_setup_failed("mdns_init", mdns_init())) board_setup_failed("mdns_hostname_set", mdns_hostname_set(host_name));

    esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG(ntp);
    sntp.start             = false;
    sntp.sync_cb           = on_time;
    board_setup_failed("esp_netif_sntp_init", esp_netif_sntp_init(&sntp));

    /* of the access points of one name, the strongest, not the first heard */
    if (config->sta.scan_method != WIFI_ALL_CHANNEL_SCAN || config->sta.sort_method != WIFI_CONNECT_AP_BY_SIGNAL) {
        config->sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
        config->sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
        board_setup_failed("esp_wifi_set_config", esp_wifi_set_config(WIFI_IF_STA, config));
    }
    if (board_setup_failed("esp_wifi_start", esp_wifi_start())) return false;
    board_setup_failed("esp_wifi_set_ps", esp_wifi_set_ps(WIFI_PS_NONE));
    return true;
}

void board_setup_forget(void)
{
    wifi_config_t empty = {0};
    esp_wifi_disconnect();
    board_setup_failed("esp_wifi_set_config", esp_wifi_set_config(WIFI_IF_STA, &empty));
}

#if CONFIG_BOARD_SETUP_BLE
/*
 * What the phone sends is kept at once, before it is tried, and a wrong password would leave the device with no network.
 * So the network it has is put aside before the setup, and taken back unless another one is accepted: after the setup,
 * or at the next boot when the power has gone in between.
 */
static void take_back(bool wanted)
{
    wifi_config_t config = {0};
    if (board_setup_aside_take(&config.sta, sizeof(config.sta)) && wanted) {
        ESP_LOGW(TAG, "no other network is accepted: \"%.32s\" is taken back", (const char *)config.sta.ssid);
        esp_wifi_set_storage(WIFI_STORAGE_FLASH);
        board_setup_failed("esp_wifi_set_config", esp_wifi_set_config(WIFI_IF_STA, &config));
    }
}
#else
/* The station is left to the portal, which tries the networks itself: nothing here connects it again. */
static void station_leave(void)
{
    station_left = true;
    esp_event_handler_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event);
    esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event);
    if (reconnect_timer) esp_timer_stop(reconnect_timer);
    esp_wifi_disconnect();
}
#endif

/* The name of the form, its letters, digits and hyphens between them; an empty one is the device's own. */
static void choose_host_name(const board_setup_form_t *form, const char *name, char *out, size_t size)
{
    char *end = out;
    char *values = form && board_setup_form_field(form, "host_name") ? malloc(form->size) : NULL;
    if (values) {
        const board_setup_field_t *field = board_setup_form_field(form, "host_name");
        board_setup_form_get(form, values);
        if (field->kind == BOARD_SETUP_TEXT) {
            for (const char *c = values + field->offset; *c && end < out + size - 1; ++c) {
                if (isalnum((unsigned char)*c) && (unsigned char)*c < 0x80) *end++ = *c;
                else if (end > out && end[-1] != '-') *end++ = '-';
            }
            while (end > out && end[-1] == '-') --end;
        }
        free(values);
    }
    *end = 0;
    if (end > out) return;
    snprintf(out, size, "%s", name);
    for (char *c = out; *c; ++c) *c = (char)tolower((unsigned char)*c);
}

/* A boot of its own, with the screen and the memory to itself; does not return. */
static void settings_boot(const board_setup_t *setup, wifi_config_t *config, const char *name, const char *host_name)
{
#if CONFIG_BOARD_SETUP_BLE
    (void)name; /* the phone comes in the next boot */
#endif
    board_setup_screen_draw(setup->screen, "Settings", NULL, "connecting…");
    bool reached = station_start(config, host_name, setup->ntp ? setup->ntp : NTP_SERVER);
    for (int waited = 0; reached && !connected; waited += LOOK_MS) {
        reached = waited < NETWORK_MS;
        vTaskDelay(pdMS_TO_TICKS(LOOK_MS));
    }
    if (reached) {
        board_setup_page(setup, host_name);
    } else {
#if CONFIG_BOARD_SETUP_BLE
        /* no way to the page: the next boot offers another network, and keeps this one if none is given */
        ESP_LOGW(TAG, "no connection: the setup by the phone is next");
        board_setup_boot_ask(BOARD_SETUP_BOOT_PHONE);
#else
        /* no way to the page: the same page on the access point, with another network to choose */
        ESP_LOGW(TAG, "no connection: the settings on the access point");
        station_leave();
        board_setup_portal(setup, name, BOARD_SETUP_PORTAL_SETTINGS, PORTAL_MS);
#endif
    }
    esp_restart();
}

#if CONFIG_BOARD_SETUP_BLE
/* The network by the phone; returns only when the setup has not started and nothing can be done for it. */
static void phone_boot(const board_setup_t *setup, const wifi_config_t *config, const char *name)
{
    const bool kept  = config->sta.ssid[0];
    const bool waits = !kept && !setup->without_network;
    if (kept && !board_setup_aside_put(&config->sta, sizeof(config->sta))) esp_restart();
    const bool accepted = board_setup_phone(setup, name, waits ? 0 : PHONE_MS);
    if (kept) take_back(!accepted);
    if (accepted) {
        ESP_LOGI(TAG, "the network is kept: restart");
        vTaskDelay(pdMS_TO_TICKS(RESTART_MS));
    }
    if (accepted || !waits) esp_restart();
}
#else
/*
 * The network on the access point; returns only when the portal has not started and nothing can be done for it. The
 * network kept stays unless another one connects: the portal keeps nothing in flash before that.
 */
static void portal_boot(const board_setup_t *setup, const wifi_config_t *config, const char *name)
{
    const bool waits = !config->sta.ssid[0] && !setup->without_network;
    if (board_setup_portal(setup, name, BOARD_SETUP_PORTAL_NETWORK, waits ? 0 : PORTAL_MS)) {
        ESP_LOGI(TAG, "the setup is done: restart");
        esp_restart();
    }
    if (!waits) esp_restart();
}
#endif

static bool start(const board_setup_t *setup)
{
    char    name[BOARD_SETUP_NAME_SIZE], host_name[HOST_NAME_SIZE];
    uint8_t mac[6] = {0};
    if (!setup || !setup->name || !setup->pop) {
        ESP_LOGE(TAG, "board_setup_start: a name and a proof of possession");
        return false;
    }
    /* the settings are the program's whatever the network does */
    started_form = setup->form;
#if !CONFIG_BOARD_SETUP_BLE
    /* it is the password of the access point, which WPA2 takes as a passphrase */
    const size_t pop_length = strlen(setup->pop);
    if (pop_length < 8 || pop_length > 63) {
        ESP_LOGE(TAG, "board_setup_start: the access point takes a proof of possession of 8 to 63 bytes");
        return false;
    }
#endif
    if (!board_setup_nvs()) return false;
    esp_read_mac(mac, ESP_MAC_BASE);
    const int length = snprintf(name, sizeof(name), "%s-%02X%02X%02X", setup->name, mac[3], mac[4], mac[5]);
    if (length < 0 || length >= (int)sizeof(name)) {
        ESP_LOGE(TAG, "board_setup_start: the name %s is too long", setup->name);
        return false;
    }
    choose_host_name(setup->form, name, host_name, sizeof(host_name));
    /* taken before Wi-Fi: a boot asked for that fails is not tried again and again */
    board_setup_boot_t boot = board_setup_boot_take();
#if CONFIG_BOARD_SETUP_BLE
    if (!wifi_ready(host_name)) return false;
    take_back(true);
#else
    /* asked by a build with BLE before this one: there is no phone here */
    if (boot == BOARD_SETUP_BOOT_PHONE) boot = BOARD_SETUP_BOOT_PROGRAM;
    if (!wifi_ready(host_name)) return false;
#endif

    wifi_config_t config;
    if (board_setup_failed("esp_wifi_get_config", esp_wifi_get_config(WIFI_IF_STA, &config))) return false;
    const bool kept = config.sta.ssid[0];
    if (kept && boot == BOARD_SETUP_BOOT_PROGRAM) return station_start(&config, host_name, setup->ntp ? setup->ntp : NTP_SERVER);
    if (kept && boot == BOARD_SETUP_BOOT_SETTINGS && setup->form) settings_boot(setup, &config, name, host_name);
    if (boot == BOARD_SETUP_BOOT_PROGRAM && setup->without_network) return false;
#if CONFIG_BOARD_SETUP_BLE
    phone_boot(setup, &config, name);
#else
    portal_boot(setup, &config, name);
#endif
    return false;
}

bool board_setup_start(const board_setup_t *setup)
{
    const bool started = start(setup);
#if CONFIG_BOARD_SETUP_BLE
    /* the program runs without a network: Bluetooth is not wanted in this boot any more */
    if (!started) bluetooth_release();
#endif
    return started;
}

void board_setup_settings(void)
{
    if (board_setup_boot_ask(BOARD_SETUP_BOOT_SETTINGS)) esp_restart();
}

const board_setup_form_t *board_setup_started_form(void)
{
    return started_form;
}

bool board_setup_connected(void)
{
    return connected;
}

bool board_setup_has_time(void)
{
    return has_time;
}
