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
#include "board_setup_priv.h"

static const char *TAG = "board_setup";

#define TITLE "Settings"
/* the page waits for somebody so long after it was opened last */
#define WAIT_MS (5 * 60 * 1000)
#define LOOK_MS 100
/* the last page gets to the browser */
#define LAST_MS 1500
enum { CHUNK = 1024, STACK = 6144 };

static const board_setup_form_t *form;
static volatile bool             done, clears_wifi, clears_all;
static volatile TickType_t       opened;

/* the pieces of the page go to the network a kilobyte at a time, not one by one */
typedef struct {
    httpd_req_t *req;
    size_t       length;
    char         bytes[CHUNK];
} chunk_t;

static bool flush(chunk_t *chunk)
{
    const size_t length = chunk->length;
    chunk->length       = 0;
    return !length || httpd_resp_send_chunk(chunk->req, chunk->bytes, (ssize_t)length) == ESP_OK;
}

static bool write_chunk(void *ctx, const char *data, size_t size)
{
    chunk_t *chunk = ctx;
    while (size) {
        const size_t room = CHUNK - chunk->length, part = size < room ? size : room;
        memcpy(chunk->bytes + chunk->length, data, part);
        chunk->length += part;
        data += part;
        size -= part;
        if (chunk->length == CHUNK && !flush(chunk)) return false;
    }
    return true;
}

static esp_err_t on_get(httpd_req_t *req)
{
    chunk_t *chunk  = malloc(sizeof(*chunk));
    void    *values = malloc(form->size);
    bool     sent   = false;
    opened          = xTaskGetTickCount();
    if (!chunk || !values) {
        free(chunk);
        free(values);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
    }
    chunk->req    = req;
    chunk->length = 0;
    board_setup_form_get(form, values);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    /* what the page shows is as kept now: a browser asks for it again */
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    sent = board_setup_form_send(form, values, NULL, NULL, write_chunk, chunk) && flush(chunk);
    free(values);
    free(chunk);
    /* a page cut short is not ended, so the browser knows it is not whole */
    return sent ? httpd_resp_send_chunk(req, NULL, 0) : ESP_FAIL;
}

static esp_err_t redirect(httpd_req_t *req, const char *path)
{
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", path);
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t send_text(httpd_req_t *req, const char *title, const char *text, const char *field)
{
    char      page[384];
    const int length = snprintf(page, sizeof(page),
                                "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" "
                                "content=\"width=device-width, initial-scale=1\"><title>%s</title></head><body><p>%s%s</p></body></html>",
                                title, text, field);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, page, length < (int)sizeof(page) ? length : (int)sizeof(page) - 1);
}

/* The body of the request, with an end; NULL when it cannot be had, and the browser is told why. */
static char *receive(httpd_req_t *req)
{
    if (req->content_len > form->body_most) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "The form is too long");
        return NULL;
    }
    char *body = malloc(req->content_len + 1);
    if (!body) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
        return NULL;
    }
    for (size_t got = 0; got < req->content_len;) {
        const int received = httpd_req_recv(req, body + got, req->content_len - got);
        if (received == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (received <= 0) {
            free(body);
            return NULL;
        }
        got += (size_t)received;
    }
    body[req->content_len] = 0;
    return body;
}

static esp_err_t answer(httpd_req_t *req, char *body, void *before, void *after)
{
    board_setup_commands_t commands;
    board_setup_form_get(form, before);
    memcpy(after, before, form->size);
    const board_setup_field_t *bad = board_setup_form_read(form, after, body, &commands);
    /* what this form asks for, not one sent before it */
    clears_wifi = clears_all = false;
    if (commands.cancel) return redirect(req, "/nochanges");
    if (commands.clear_all) {
        clears_all = true;
        return redirect(req, "/cleared");
    }
    if (bad) {
        httpd_resp_set_status(req, "400 Bad Request");
        return send_text(req, "Not saved", "Nothing is saved. Go back and correct the field: ", bad->name);
    }
    if (form->saved) form->saved(before, after);
    board_setup_form_tidy(form, after);
    const bool changed = !board_setup_form_equal(form, before, after);
    if (changed && board_setup_form_put(form, after) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "The settings are not saved");
    }
    clears_wifi = commands.clear_wifi;
    return redirect(req, changed || clears_wifi ? "/thankyou" : "/nochanges");
}

static esp_err_t on_post(httpd_req_t *req)
{
    opened     = xTaskGetTickCount();
    char *body = receive(req);
    if (!body) return ESP_FAIL;
    void     *before = malloc(form->size), *after = malloc(form->size);
    esp_err_t err = before && after ? answer(req, body, before, after)
                                    : httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
    free(after);
    free(before);
    free(body);
    return err;
}

/* A page of the outcome: the one at the browser knows it, so the setup has done its work. */
static esp_err_t on_outcome(httpd_req_t *req)
{
    const char     *text = req->user_ctx;
    const esp_err_t err  = send_text(req, TITLE, text, "");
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
    httpd_handle_t server = NULL;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    /* a browser keeps its connections; when all are taken the oldest gives way to a new one */
    config.lru_purge_enable = true;
    /* the functions of the program for its options and texts run in the task of the server */
    config.stack_size = STACK;
    if (board_setup_failed("httpd_start", httpd_start(&server, &config))) return NULL;
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); ++i) {
        if (board_setup_failed("httpd_register_uri_handler", httpd_register_uri_handler(server, &uris[i]))) {
            httpd_stop(server);
            return NULL;
        }
    }
    return server;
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
    done = clears_wifi = clears_all = false;
    httpd_handle_t server           = serve();
    if (!server) return;
    board_setup_failed("mdns_service_add", mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0));
    show_address(setup, host_name);
    while (!done && (TickType_t)(xTaskGetTickCount() - opened) < pdMS_TO_TICKS(WAIT_MS)) vTaskDelay(pdMS_TO_TICKS(LOOK_MS));
    vTaskDelay(pdMS_TO_TICKS(LAST_MS));
    httpd_stop(server);
    if (clears_all) {
        ESP_LOGI(TAG, "everything is cleared");
        board_setup_form_erase(form);
    }
    if (clears_all || clears_wifi) board_setup_forget();
}
