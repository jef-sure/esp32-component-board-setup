/* The page of settings: the form of the program over HTTP, its address on the display. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mdns.h"

#include "board_setup_form_priv.h"
#include "board_setup_http.h"
#include "board_setup_priv.h"

static const char *TAG = "board_setup";

#define TITLE "Settings"
/* the page waits for somebody so long after it was opened last */
#define WAIT_MS (5 * 60 * 1000)
#define LOOK_MS 100
/* the last page gets to the browser */
#define LAST_MS 1500

static const board_setup_form_t *form;
static volatile bool             done;
static board_setup_asked_t       asked;
static volatile TickType_t       opened;

static esp_err_t on_get(httpd_req_t *req)
{
    opened       = xTaskGetTickCount();
    void *values = malloc(form->size);
    if (!values) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
    board_setup_form_get(form, values);
    const esp_err_t err = board_setup_http_page(req, form, values, NULL, NULL);
    free(values);
    return err;
}

static esp_err_t on_post(httpd_req_t *req)
{
    opened = xTaskGetTickCount();
    return board_setup_http_post(req, form, 0, NULL, &asked);
}

/* A page of the outcome: the one at the browser knows it, so the setup has done its work. */
static esp_err_t on_outcome(httpd_req_t *req)
{
    const char     *text = req->user_ctx;
    const esp_err_t err  = board_setup_http_text(req, TITLE, "", text, "");
    done                 = true;
    return err;
}

static esp_err_t on_favicon(httpd_req_t *req)
{
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

static httpd_handle_t serve(void)
{
    static const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = on_get},
        {.uri = "/", .method = HTTP_POST, .handler = on_post},
        {.uri = "/thankyou", .method = HTTP_GET, .handler = on_outcome, .user_ctx = "The settings are saved. The device restarts with them."},
        {.uri = "/nochanges", .method = HTTP_GET, .handler = on_outcome, .user_ctx = "Nothing is changed. The device restarts."},
        {.uri = "/cleared", .method = HTTP_GET, .handler = on_outcome, .user_ctx = "Everything is cleared. The device restarts as a new one."},
        {.uri = "/favicon.ico", .method = HTTP_GET, .handler = on_favicon},
    };
    return board_setup_http_start(uris, sizeof(uris) / sizeof(uris[0]));
}

/* "192.168.1.5  −61 dBm": a page that loads badly is explained by a weak signal */
static void show_address(const board_setup_t *setup, const char *host_name)
{
    char                url[32], state[48];
    esp_netif_ip_info_t info = {0};
    wifi_ap_record_t    ap;
    esp_netif_get_ip_info(esp_netif_get_handle_from_ifkey("WIFI_STA_DEF"), &info);
    snprintf(url, sizeof(url), "http://" IPSTR "/", IP2STR(&info.ip));
    /* the minus sign of the font, U+2212: its hyphen is too low before a digit */
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        snprintf(state, sizeof(state), IPSTR "  %s%d dBm", IP2STR(&info.ip), ap.rssi < 0 ? "\xE2\x88\x92" : "", abs(ap.rssi));
    } else {
        snprintf(state, sizeof(state), IPSTR, IP2STR(&info.ip));
    }
    ESP_LOGI(TAG, "the page of settings is at %s, as http://%s.local/ too", url, host_name);
    board_setup_show(setup, TITLE, url, state);
}

void board_setup_page(const board_setup_t *setup, const char *host_name)
{
    form   = setup->form;
    opened = xTaskGetTickCount();
    done   = false;
    asked  = (board_setup_asked_t){0};
    httpd_handle_t server = serve();
    if (!server) return;
    board_setup_failed("mdns_service_add", mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0));
    show_address(setup, host_name);
    while (!done && (TickType_t)(xTaskGetTickCount() - opened) < pdMS_TO_TICKS(WAIT_MS)) vTaskDelay(pdMS_TO_TICKS(LOOK_MS));
    vTaskDelay(pdMS_TO_TICKS(LAST_MS));
    httpd_stop(server);
    if (asked.clears_all) {
        ESP_LOGI(TAG, "everything is cleared");
        board_setup_form_erase(form);
    }
    if (asked.clears_all || asked.clears_wifi) board_setup_forget();
}
