/* The network taken from the application ESP BLE Provisioning, which reads the QR code of the display. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "network_provisioning/manager.h"
#include "network_provisioning/scheme_ble.h"
#include "sdkconfig.h"

#include "board_setup_priv.h"

static const char *TAG = "board_setup";

#define TITLE        "Wi-Fi: ESP BLE Provisioning"
#define PAYLOAD_SIZE 160
/* the manager stops its service so long after the device is connected */
#define STOP_MS 1000

enum {
    RECEIVED = BIT0,
    REFUSED  = BIT1,
    ACCEPTED = BIT2,
};

static EventGroupHandle_t events;

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    if (id == NETWORK_PROV_WIFI_CRED_RECV) {
        const wifi_sta_config_t *config = data;
        ESP_LOGI(TAG, "connecting to \"%.32s\"", (const char *)config->ssid);
        xEventGroupSetBits(events, RECEIVED);
    } else if (id == NETWORK_PROV_WIFI_CRED_FAIL) {
        const network_prov_wifi_sta_fail_reason_t *reason = data;
        ESP_LOGW(TAG, "no connection: %s; the phone may send another",
                 *reason == NETWORK_PROV_WIFI_STA_AUTH_ERROR ? "wrong password" : "no such network");
        network_prov_mgr_reset_wifi_sm_state_on_failure();
        xEventGroupSetBits(events, REFUSED);
    } else if (id == NETWORK_PROV_WIFI_CRED_SUCCESS) {
        xEventGroupSetBits(events, ACCEPTED);
    }
}

static void show(const board_setup_t *setup, const char *name, const char *payload)
{
    uint8_t *modules = board_setup_qr(payload);
    board_setup_screen_draw(setup->screen, TITLE, modules, name);
#if CONFIG_BOARD_SETUP_QR_IN_LOG
    if (modules) board_setup_qr_log(modules);
#endif
    free(modules);
}

bool board_setup_phone(const board_setup_t *setup, const char *name)
{
    char      payload[PAYLOAD_SIZE];
    const int length = snprintf(payload, sizeof(payload), "{\"ver\":\"v1\",\"name\":\"%s\",\"pop\":\"%s\",\"transport\":\"ble\"}", name, setup->pop);
    if (length < 0 || length >= (int)sizeof(payload)) {
        ESP_LOGE(TAG, "the proof of possession is too long");
        return false;
    }
    if (strpbrk(name, "\"\\") || strpbrk(setup->pop, "\"\\")) {
        ESP_LOGE(TAG, "a quote or a backslash in the name or the proof of possession");
        return false;
    }
    events = xEventGroupCreate();
    if (!events) {
        ESP_LOGE(TAG, "xEventGroupCreate: no memory");
        return false;
    }
    const network_prov_mgr_config_t config = {.scheme = network_prov_scheme_ble, .scheme_event_handler = NETWORK_PROV_EVENT_HANDLER_NONE};
    esp_err_t                       err    = esp_event_handler_register(NETWORK_PROV_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_event_handler_register: %s", esp_err_to_name(err));
        goto no_handler;
    }
    err = network_prov_mgr_init(config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "network_prov_mgr_init: %s", esp_err_to_name(err));
        goto no_manager;
    }
    network_prov_mgr_disable_auto_stop(STOP_MS);
    err = network_prov_mgr_start_provisioning(NETWORK_PROV_SECURITY_1, setup->pop, name, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "network_prov_mgr_start_provisioning: %s", esp_err_to_name(err));
        goto no_service;
    }
    ESP_LOGI(TAG, "Wi-Fi setup in the application ESP BLE Provisioning: %s, proof of possession %s", name, setup->pop);
    show(setup, name, payload);

    /* drawn here, not in the handler: the stack of the task of the events is small */
    for (;;) {
        const EventBits_t bits = xEventGroupWaitBits(events, RECEIVED | REFUSED | ACCEPTED, pdTRUE, pdFALSE, portMAX_DELAY);
        if (bits & ACCEPTED) break;
        board_setup_screen_state(setup->screen, bits & REFUSED ? "no connection, try again" : "connecting…");
    }
    board_setup_screen_state(setup->screen, "connected");
    /* the service stays up: the phone still asks for the outcome until the restart */
    return true;

no_service:
    network_prov_mgr_deinit();
no_manager:
    esp_event_handler_unregister(NETWORK_PROV_EVENT, ESP_EVENT_ANY_ID, on_event);
no_handler:
    vEventGroupDelete(events);
    events = NULL;
    return false;
}
