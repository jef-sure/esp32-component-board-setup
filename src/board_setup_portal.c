/*
 * The access point of the device with its portal: the page of the form with a section to choose the network, a DNS that
 * gives the address of the device for any name, so that a phone opens the page by itself, and the network tried in APSTA,
 * the access point still up, before it is kept.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "dhcpserver/dhcpserver.h"
#include "lwip/sockets.h"
#include "sdkconfig.h"

#include "board_setup_form_priv.h"
#include "board_setup_http.h"
#include "board_setup_portal_text.h"
#include "board_setup_priv.h"

/*
 * The portal takes 11 sockets: one for the DNS, 3 of the HTTP server's own and 7 for the browsers. With fewer the server
 * still sees a free place among its 7 and closes a new connection at once instead of the oldest one; 16 leave the
 * program a few of its own.
 */
#if CONFIG_LWIP_MAX_SOCKETS < 16
#error "board-setup: the access point needs CONFIG_LWIP_MAX_SOCKETS=16 or more; put CONFIG_LWIP_MAX_SOCKETS=16 into sdkconfig.defaults"
#endif

static const char *TAG = "board_setup";

#define LOOK_MS 100
/* the last page gets to the browser */
#define LAST_MS 1500
/* the networks around are looked for at most so often */
#define SCAN_MS 10000
/* a network tried that has given no outcome in so long has none */
#define TRY_MS 20000
/* a network kept leaves the portal up so long for the browser to show the outcome */
#define KEPT_MS 5000
/* the station takes a new network after it has left the one before; it is asked again so long */
#define LEAVE_MS 2000
/* the DNS task looks so often whether it is to stop */
#define DNS_LOOK_MS 250
/* the task that has started the DNS waits so long for it to stop */
#define DNS_STOP_MS 2000
/* the mark of a trial waits so long for a place in the queue of the events */
#define MARK_MS 1000
/* the waiting task waits so long for the server to keep the values of a network connected */
#define KEEP_MS 5000
/* the first page waits so long at most for the first scan */
#define FIRST_SCAN_MS 4000
/* the page opened at its network section, where a problem is shown */
#define PROBLEM_URL "/#" BOARD_SETUP_NETWORK_ID

/*
 * The address of the access point is a public one, not 192.168.4.1 of ESP-IDF: Android takes the answer to its check
 * for a portal only when the name of the check resolves to an address that is not private; with a private one it shows
 * "No internet connection" and offers no page.
 */
#define AP_ADDRESS ESP_IP4TOADDR(4, 3, 2, 1)
#define AP_NETMASK ESP_IP4TOADDR(255, 255, 255, 0)

ESP_EVENT_DEFINE_BASE(BOARD_SETUP_PORTAL_EVENT);
enum { PORTAL_EVENT_TRIAL = 0 }; /* a trial has started; its data is its number */

enum {
    NETWORKS_MOST = 20,
    SSID_MOST     = 32,
    PASSWORD_MOST = 64,
    AP_CLIENTS    = 4,
    AP_CHANNEL    = 1,
    PHRASE_LEAST  = 8, /* a password of WPA2 as text; 64 characters are the key in hex */
    QR_SIZE       = 256,
    URL_SIZE      = 32,
    DNS_PORT      = 53,
    DNS_SIZE      = 512, /* a message over UDP */
    DNS_STACK     = 3072,
    /* wifi_ssid and wifi_password, each byte as %XX, which the form of the program does not count */
    NETWORK_BODY = sizeof("&wifi_ssid=&wifi_password=") + 3 * (SSID_MOST + PASSWORD_MOST),
};

typedef enum {
    TRIAL_NONE,
    TRIAL_CONNECTING,
    TRIAL_CONNECTED,
    TRIAL_FAILED,
} trial_t;

/*
 * Two mutexes. control: the station and the network tried are changed only with it taken, by the server (a network
 * sent) and by the waiting task (a trial ended, a network kept), so one never undoes the other; the Wi-Fi calls are made
 * with it. lock: what the handler of the events of Wi-Fi shares, held briefly, taken inside control and never around a
 * Wi-Fi call; the handler takes only lock, so it never waits for a Wi-Fi call.
 */
static SemaphoreHandle_t     control;
static SemaphoreHandle_t     lock;
static trial_t               trial;
static uint32_t              trial_number; /* of the trial last started */
static bool                  trial_heard;  /* its mark has come through the queue of the events */
static const char           *problem;     /* why the last network tried has not connected, or that none was chosen */
static char                  tried[SSID_MOST + 1];
static bool                  scanning;
static bool                  scan_heard; /* a scan has given its list since the portal started */
static TickType_t            first_scan_at; /* when the first scan was started, before the server */
static board_setup_network_t networks[NETWORKS_MOST];
static size_t                network_count;

/* Under control, or before the server starts and after it stops. */
static const board_setup_form_t *form;
static wifi_config_t             kept;      /* the station as it was: its network stays unless another connects */
static char                      kept_ssid[SSID_MOST + 1];
static wifi_config_t             trying;
static TickType_t                tried_at, scanned_at;
static void                     *held;      /* the values sent with the network tried, which are kept when it connects */
static bool                      holds, tried_any, kept_new, kept_form;
static TickType_t                kept_at;
/* The server, while it runs; the work of keeping the values goes to its task. */
static httpd_handle_t            serving;
static SemaphoreHandle_t         kept_by_server;
static volatile bool             keep_queued;
/* Of the server; the waiting task reads it once the server has stopped. */
static board_setup_asked_t       asked;
static char                      url[URL_SIZE];
static char                      problem_url[URL_SIZE + sizeof("#" BOARD_SETUP_NETWORK_ID)]; /* the page at its network section */
static volatile bool             done;
static volatile TickType_t       opened;
/* A phone has joined the access point or left it: the waiting task looks how many are on it and redraws the screen. */
static volatile bool             stations_changed;

/* The page of a program that has no form: only the network. */
static bool                      own_read = true;
static char                      own_kept;
static const board_setup_piece_t own_pieces[] = {
    {"<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
     "<title>Wi-Fi</title><style>" BOARD_SETUP_HTTP_STYLE
     "button{display:block;width:100%;padding:12px;font:inherit}</style></head><body><form method=\"post\">",
     BOARD_SETUP_NETWORK, NULL, NULL, NULL},
    {"<button type=\"submit\">Connect</button></form></body></html>", BOARD_SETUP_NOTHING, NULL, NULL, NULL},
};
static const board_setup_form_t own_form = {
    .name        = "board_setup_ap",
    .pieces      = own_pieces,
    .piece_count = sizeof(own_pieces) / sizeof(own_pieces[0]),
    .size        = sizeof(own_kept),
    .kept        = &own_kept,
    .read        = &own_read,
};

static void take(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
}

static void give(void)
{
    xSemaphoreGive(lock);
}

static void hold(void)
{
    xSemaphoreTake(control, portMAX_DELAY);
}

static void release(void)
{
    xSemaphoreGive(control);
}

/* With control: the station leaves its network and takes the config; while it is still leaving it is asked again. */
static esp_err_t set_station(const wifi_config_t *config)
{
    esp_wifi_disconnect();
    esp_err_t err = ESP_OK;
    for (int waited = 0;; waited += LOOK_MS) {
        err = esp_wifi_set_config(WIFI_IF_STA, (wifi_config_t *)config);
        if (err != ESP_ERR_WIFI_STATE || waited >= LEAVE_MS) break;
        vTaskDelay(pdMS_TO_TICKS(LOOK_MS));
    }
    return err;
}

static const char *problem_of(uint8_t reason)
{
    switch (reason) {
    case WIFI_REASON_ASSOC_LEAVE:
        return NULL; /* the station has left the network itself */
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
        return "wrong password";
    case WIFI_REASON_NO_AP_FOUND:
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
        return "no such network";
    default:
        return "no connection";
    }
}

/* With the lock taken: the event is of the network tried, not of one before it. */
static bool of_tried(const uint8_t *ssid, size_t length)
{
    return trial == TRIAL_CONNECTING && length == strlen(tried) && memcmp(ssid, tried, length) == 0;
}

/* The scan this portal has asked for: the networks of the list; the list of any other is let go. */
static void take_scan(const wifi_event_sta_scan_done_t *event)
{
    take();
    const bool ours = scanning;
    scanning        = false;
    give();
    if (!ours) {
        /* the list of a scan nobody reads would hold its memory until the next scan */
        esp_wifi_clear_ap_list();
        return;
    }
    uint16_t          count   = NETWORKS_MOST;
    wifi_ap_record_t *records = event->status == 0 ? calloc(NETWORKS_MOST, sizeof(*records)) : NULL;
    if (!records || esp_wifi_scan_get_ap_records(&count, records) != ESP_OK) {
        esp_wifi_clear_ap_list();
        free(records);
        return;
    }
    take();
    scan_heard = true;
    for (size_t i = 0; i < count; ++i) {
        snprintf(networks[i].ssid, sizeof(networks[i].ssid), "%s", (const char *)records[i].ssid);
        networks[i].rssi = records[i].rssi;
        networks[i].open = records[i].authmode == WIFI_AUTH_OPEN;
    }
    network_count = board_setup_networks_tidy(networks, count);
    give();
    free(records);
}

/* Notes what Wi-Fi tells for the server and the waiting task, which drive the station: the stack of the task of events is small. */
static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == BOARD_SETUP_PORTAL_EVENT && id == PORTAL_EVENT_TRIAL) {
        take();
        if (*(const uint32_t *)data == trial_number) trial_heard = true;
        give();
    } else if (base == WIFI_EVENT && (id == WIFI_EVENT_AP_STACONNECTED || id == WIFI_EVENT_AP_STADISCONNECTED)) {
        stations_changed = true;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        take_scan(data);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *event = data;
        const char                          *why   = problem_of(event->reason);
        take();
        /*
         * A trial of the same name before this one may still have its failure in the queue of the events: only those
         * after the mark of this trial count. The default loop delivers the events in the order they were posted, so
         * an event posted before the mark, which is posted after the station has been told to connect, is delivered
         * before it; a failure of this trial can only be posted after esp_wifi_connect(). An address got needs no mark:
         * the station has the network tried, whichever trial asked for it.
         */
        if (why && trial_heard && of_tried(event->ssid, event->ssid_len)) {
            trial   = TRIAL_FAILED;
            problem = why;
        }
        give();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        wifi_ap_record_t ap = {0};
        if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return;
        take();
        if (of_tried(ap.ssid, strnlen((const char *)ap.ssid, SSID_MOST))) trial = TRIAL_CONNECTED;
        give();
    }
}

/* The networks around, when the list is old and no network is tried: a scan changes the channel of the station. */
static void scan(void)
{
    const TickType_t now = xTaskGetTickCount();
    hold();
    take();
    const bool starts = !scanning && trial != TRIAL_CONNECTING && !kept_new &&
                        (!scanned_at || (TickType_t)(now - scanned_at) >= pdMS_TO_TICKS(SCAN_MS));
    if (starts) scanning = true;
    give();
    if (starts) {
        scanned_at          = now ? now : 1;
        const esp_err_t err = esp_wifi_scan_start(NULL, false);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "esp_wifi_scan_start: %s", esp_err_to_name(err));
            take();
            scanning = false;
            give();
        }
    }
    release();
}

/*
 * With control: the values sent with the network connected are kept, as the page keeps a form, so settings_saved() of
 * the program sees them once, when they are kept, and not at each trial.
 */
static bool keep_held(void)
{
    if (form->saved) {
        void *before = malloc(form->size);
        if (!before) {
            ESP_LOGE(TAG, "the settings are not kept: no memory");
            return false;
        }
        board_setup_form_get(form, before);
        form->saved(before, held);
        free(before);
    }
    /* it takes a number or a choice out of its limits back to its start value, after settings_saved() too */
    return board_setup_form_put(form, held) == ESP_OK;
}

/*
 * The trial ends whatever the browser does: a network tried too long has no connection, and one connected is kept in
 * flash with the values sent with it, in the task that calls it, when it may keep.
 */
static void settle_here(bool may_keep)
{
    hold();
    take();
    const trial_t now     = trial;
    const bool    expires = now == TRIAL_CONNECTING && (TickType_t)(xTaskGetTickCount() - tried_at) >= pdMS_TO_TICKS(TRY_MS);
    if (expires) {
        trial   = TRIAL_FAILED;
        problem = "no connection";
    }
    give();
    if (expires) esp_wifi_disconnect();
    if (may_keep && now == TRIAL_CONNECTED && !kept_new) {
        /*
         * The driver writes its flash only for a config that differs from the one it has, and it has this one in RAM
         * since the trial: a config that differs in the listen interval alone goes first, then this one.
         */
        wifi_config_t other       = trying;
        other.sta.listen_interval = trying.sta.listen_interval == 1 ? 2 : 1;
        if (board_setup_failed("esp_wifi_set_storage", esp_wifi_set_storage(WIFI_STORAGE_FLASH)) ||
            board_setup_failed("esp_wifi_set_config", esp_wifi_set_config(WIFI_IF_STA, &other)) ||
            board_setup_failed("esp_wifi_set_config", esp_wifi_set_config(WIFI_IF_STA, &trying))) {
            esp_wifi_set_storage(WIFI_STORAGE_RAM);
            esp_wifi_disconnect();
            take();
            trial   = TRIAL_FAILED;
            problem = "no connection";
            give();
        } else {
            kept_new  = true;
            kept_at   = xTaskGetTickCount();
            kept_form = keep_held();
            ESP_LOGI(TAG, "\"%s\" is connected and kept", tried);
        }
    }
    release();
}

static void keep_work(void *arg)
{
    (void)arg;
    settle_here(true);
    keep_queued = false;
    xSemaphoreGive(kept_by_server);
}

/*
 * settle_here() for the pages, which run in the task of the server, and for the waiting task. The values of a network
 * connected meet settings_saved() of the program, whose functions run in the task of the server with its stack, so the
 * waiting task hands that work to the server and waits for it; it does the work itself only when the server takes none.
 * A network that connects between the look and the work is kept by the next call, never by the waiting task unasked.
 */
static void settle(bool in_server)
{
    if (in_server) {
        settle_here(true);
        return;
    }
    hold();
    take();
    const bool keeps = trial == TRIAL_CONNECTED && !kept_new;
    give();
    release();
    if (!keeps) {
        settle_here(false);
        return;
    }
    if (keep_queued) return; /* the server has it to do */
    keep_queued = true;
    /* a give left by an earlier work that came after its wait had ended would cut this wait short */
    xSemaphoreTake(kept_by_server, 0);
    if (board_setup_failed("httpd_queue_work", httpd_queue_work(serving, keep_work, NULL))) {
        keep_queued = false;
        ESP_LOGW(TAG, "the server takes no work: the settings are kept in the waiting task");
        settle_here(true);
        return;
    }
    if (xSemaphoreTake(kept_by_server, pdMS_TO_TICKS(KEEP_MS)) != pdTRUE) ESP_LOGW(TAG, "the server has not kept the settings yet");
}

/* Whether a network is tried, or kept: the browser is shown that, not the form. */
static bool trial_open(void)
{
    hold();
    take();
    const bool open = trial == TRIAL_CONNECTING || kept_new;
    give();
    release();
    return open;
}

/* The page: the values sent with the network tried last, or those kept; the network chosen and the list. */
typedef struct {
    board_setup_network_t      list[NETWORKS_MOST];
    char                       current[SSID_MOST + 1];
    board_setup_network_view_t view;
} shown_t;

/* The page with the values held or kept, and the problem of the last form, if it has one. */
static esp_err_t send_page(httpd_req_t *req)
{
    shown_t *shown  = malloc(sizeof(*shown));
    void    *values = malloc(form->size);
    if (!shown || !values) {
        free(shown);
        free(values);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
    }
    hold();
    if (holds) memcpy(values, held, form->size);
    snprintf(shown->current, sizeof(shown->current), "%s", holds ? tried : kept_ssid);
    take();
    memcpy(shown->list, networks, network_count * sizeof(networks[0]));
    shown->view = (board_setup_network_view_t){
        .list    = shown->list,
        .count   = network_count,
        .current = shown->current[0] ? shown->current : NULL,
        .problem = trial == TRIAL_FAILED || trial == TRIAL_NONE ? problem : NULL,
    };
    give();
    const bool from_held = holds;
    release();
    if (!from_held) board_setup_form_get(form, values);
    const esp_err_t err = board_setup_http_page(req, form, values, board_setup_network_send, &shown->view);
    free(values);
    free(shown);
    return err;
}

static esp_err_t on_get(httpd_req_t *req)
{
    opened = xTaskGetTickCount();
    settle(true);
    if (trial_open()) return board_setup_http_redirect(req, "303 See Other", "/connecting");
    scan();
    /*
     * The first scan starts with the access point and takes a few seconds over all channels, and a phone opens the page
     * as soon as it has joined: without this wait the first page would say "No networks found." while the networks
     * are still being looked for. Only lock is taken to look, never control, so the waiting task and the events of
     * Wi-Fi go on meanwhile; a scan that fails or is stopped ends the wait too.
     */
    /* counted from the start of the first scan, not from each request: a scan that never says it is done holds no page long */
    while ((TickType_t)(xTaskGetTickCount() - first_scan_at) < pdMS_TO_TICKS(FIRST_SCAN_MS)) {
        take();
        const bool waits = scanning && !scan_heard;
        give();
        if (!waits) break;
        vTaskDelay(pdMS_TO_TICKS(LOOK_MS));
    }
    return send_page(req);
}

/* With control: a network tried; the values sent with it are held until it connects. */
static void try_held(const char *ssid, const char *password, const void *values)
{
    const size_t length = strlen(ssid), password_length = strlen(password);
    memcpy(held, values, form->size);
    holds = tried_any = true;
    /* the events of the network tried before no longer count */
    take();
    trial    = TRIAL_NONE;
    scanning = false; /* a scan stopped may not say so: the next one is not waited for */
    give();
    esp_wifi_scan_stop();
    memset(&trying, 0, sizeof(trying));
    const char *why = NULL;
    if (length > SSID_MOST) why = "no such network";
    else if (password_length > PASSWORD_MOST || (password_length && password_length < PHRASE_LEAST)) why = "wrong password";
    if (!why) {
        memcpy(trying.sta.ssid, ssid, length);
        memcpy(trying.sta.password, password, password_length);
        /* of the access points of one name, the strongest, not the first heard */
        trying.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
        trying.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    }
    const esp_err_t set = set_station(why ? &kept : &trying);
    board_setup_failed("esp_wifi_set_config", set);
    if (!why && set != ESP_OK) why = set == ESP_ERR_WIFI_PASSWORD ? "wrong password" : "no connection";
    if (!why && board_setup_failed("esp_wifi_connect", esp_wifi_connect())) why = "no connection";
    take();
    snprintf(tried, sizeof(tried), "%.*s", SSID_MOST, ssid);
    trial        = why ? TRIAL_FAILED : TRIAL_CONNECTING;
    problem      = why;
    tried_at     = xTaskGetTickCount();
    trial_heard  = false;
    const uint32_t number = ++trial_number;
    give();
    if (why) return;
    if (board_setup_failed("esp_event_post", esp_event_post(BOARD_SETUP_PORTAL_EVENT, PORTAL_EVENT_TRIAL, &number, sizeof(number),
                                                            pdMS_TO_TICKS(MARK_MS)))) {
        /* without the mark every failure of the name counts, as an older one may */
        take();
        trial_heard = true;
        give();
    }
    ESP_LOGI(TAG, "connecting to \"%s\"", tried);
}

/*
 * The network the form names, unless it is the one kept and no password is given: then the form is kept at once. With no
 * network kept, a form that names none is held, and the browser is sent back to its page, opened at the network section
 * that asks to choose one: there is nothing to restart with. While a network is tried or once one is kept, the browser
 * is sent to the outcome instead.
 */
static bool try_network(httpd_req_t *req, const board_setup_commands_t *commands, const void *values, esp_err_t *err)
{
    const board_setup_network_choice_t choice = board_setup_network_choice(kept_ssid, commands->wifi_ssid, commands->wifi_password);
    if (choice == BOARD_SETUP_NETWORK_KEEP) return false;
    const char *ssid     = commands->wifi_ssid;
    const char *password = commands->wifi_password ? commands->wifi_password : "";
    hold();
    take();
    /* a network kept ends the portal, and a form without a network leaves the one tried to its outcome */
    const bool ends = kept_new || (choice == BOARD_SETUP_NETWORK_NONE && trial == TRIAL_CONNECTING);
    if (!ends && choice == BOARD_SETUP_NETWORK_NONE) {
        /* the values held name no network, and the failure of a network tried before is no longer theirs */
        tried[0] = 0;
        trial    = TRIAL_NONE;
        problem  = "Choose a network.";
    }
    give();
    if (!ends && choice == BOARD_SETUP_NETWORK_TRY) try_held(ssid, password, values);
    if (!ends && choice == BOARD_SETUP_NETWORK_NONE) {
        memcpy(held, values, form->size);
        holds = true;
    }
    release();
    if (!ends && choice == BOARD_SETUP_NETWORK_NONE) *err = board_setup_http_redirect(req, "303 See Other", PROBLEM_URL);
    else *err = board_setup_http_redirect(req, "303 See Other", "/connecting");
    return true;
}

static esp_err_t on_post(httpd_req_t *req)
{
    opened = xTaskGetTickCount();
    return board_setup_http_post(req, form, NETWORK_BODY, try_network, &asked);
}

static esp_err_t on_connecting(httpd_req_t *req)
{
    opened = xTaskGetTickCount();
    settle(true);
    hold();
    take();
    const trial_t now = trial;
    give();
    const bool kept_now = kept_new, saved = kept_form;
    release();
    if (kept_now) {
        const esp_err_t err = board_setup_http_text(req, "Wi-Fi", "",
                                                    saved ? "Connected. The device restarts." : "Connected, but the settings are not saved. The device restarts.", "");
        done = true;
        return err;
    }
    if (now != TRIAL_CONNECTING) return board_setup_http_redirect(req, "303 See Other", now == TRIAL_FAILED ? PROBLEM_URL : "/");
    /* the page asks again by itself until there is an outcome */
    return board_setup_http_text(req, "Wi-Fi", "<meta http-equiv=\"refresh\" content=\"2\">", "Connecting to the network…", "");
}

/* A page of the outcome: the one at the browser knows it, so the setup has done its work. */
static esp_err_t on_outcome(httpd_req_t *req)
{
    const esp_err_t err = board_setup_http_text(req, "Settings", "", req->user_ctx, "");
    done                = true;
    return err;
}

/*
 * A GET of any other address goes to the page, the checks of the systems among them: /generate_204 and /gen_204 of
 * Android, /hotspot-detect.html and /library/test/success.html of Apple, /connecttest.txt and /ncsi.txt of Windows. An
 * answer that is not the one they expect tells them that the network has a portal; Apple wants a body with it. So does a
 * POST to an unknown address, and a GET whose address or headers are too long for the server: the request was not read
 * to its end then, and the connection is closed after the answer. Any other method, such as HEAD, gets the plain error
 * (405 at a known address), so nothing is sent round and round.
 */
static esp_err_t on_missing(httpd_req_t *req, httpd_err_code_t code)
{
    const bool keeps = code == HTTPD_404_NOT_FOUND || code == HTTPD_405_METHOD_NOT_ALLOWED;
    if (req->method != HTTP_GET && !(req->method == HTTP_POST && code == HTTPD_404_NOT_FOUND)) {
        httpd_resp_send_err(req, code, NULL);
        return ESP_FAIL;
    }
    /* a check of the system after a form with a problem opens the page where the problem is shown */
    take();
    const bool shows_problem = problem && (trial == TRIAL_FAILED || trial == TRIAL_NONE);
    give();
    const char *to = shows_problem ? problem_url : url;
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", to);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_type(req, "text/plain");
    const esp_err_t err = httpd_resp_sendstr(req, to);
    return keeps ? err : ESP_FAIL;
}

static httpd_handle_t serve(void)
{
    static const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = on_get},
        {.uri = "/", .method = HTTP_POST, .handler = on_post},
        {.uri = "/connecting", .method = HTTP_GET, .handler = on_connecting},
        {.uri = "/thankyou", .method = HTTP_GET, .handler = on_outcome, .user_ctx = "The settings are saved. The device restarts with them."},
        {.uri = "/nochanges", .method = HTTP_GET, .handler = on_outcome, .user_ctx = "Nothing is changed. The device restarts."},
        {.uri = "/cleared", .method = HTTP_GET, .handler = on_outcome, .user_ctx = "Everything is cleared. The device restarts as a new one."},
        BOARD_SETUP_HTTP_ICONS,
    };
    static const httpd_err_code_t missing[] = {HTTPD_404_NOT_FOUND, HTTPD_405_METHOD_NOT_ALLOWED, HTTPD_414_URI_TOO_LONG,
                                               HTTPD_431_REQ_HDR_FIELDS_TOO_LARGE};
    httpd_handle_t                server    = board_setup_http_start(uris, sizeof(uris) / sizeof(uris[0]));
    for (size_t i = 0; server && i < sizeof(missing) / sizeof(missing[0]); ++i) {
        if (board_setup_failed("httpd_register_err_handler", httpd_register_err_handler(server, missing[i], on_missing))) {
            httpd_stop(server);
            server = NULL;
        }
    }
    return server;
}

/*
 * The DNS: every question of an address is answered with the device's. Each start has its own state, given to its task:
 * a task that has not stopped in time is left with it, and cleans up only its own. The state of such a task, about 1 KB,
 * is not freed: nobody knows when the task is done with it, and it happens at most once a portal.
 */
typedef struct {
    int               sock;
    uint32_t          address; /* in the order of the network */
    volatile bool     stops;
    SemaphoreHandle_t stopped;
    uint8_t           query[DNS_SIZE], answer[DNS_SIZE];
} dns_t;

static dns_t *dns;

static void dns_task(void *arg)
{
    dns_t *const self = arg;
    while (!self->stops) {
        struct sockaddr_in from;
        socklen_t          from_size = sizeof(from);
        const int length = recvfrom(self->sock, self->query, sizeof(self->query), 0, (struct sockaddr *)&from, &from_size);
        if (length <= 0) continue; /* the time to look whether to stop */
        const size_t size = board_setup_dns_answer(self->query, (size_t)length, self->address, self->answer, sizeof(self->answer));
        if (size) sendto(self->sock, self->answer, size, 0, (struct sockaddr *)&from, from_size);
    }
    /* the socket is closed by the task that reads it, so no other can be given its number meanwhile */
    close(self->sock);
    xSemaphoreGive(self->stopped);
    vTaskDelete(NULL);
}

static bool dns_start(uint32_t address)
{
    const struct sockaddr_in at      = {.sin_family = AF_INET, .sin_port = htons(DNS_PORT), .sin_addr.s_addr = address};
    const struct timeval     timeout = {.tv_sec = 0, .tv_usec = DNS_LOOK_MS * 1000};
    dns_t                   *self    = calloc(1, sizeof(*self));
    if (!self || !(self->stopped = xSemaphoreCreateBinary())) {
        ESP_LOGE(TAG, "the DNS: no memory");
        free(self);
        return false;
    }
    self->address = address;
    self->sock    = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (self->sock < 0 || setsockopt(self->sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) != 0 ||
        bind(self->sock, (const struct sockaddr *)&at, sizeof(at)) != 0) {
        ESP_LOGE(TAG, "the DNS on port %d: errno %d", DNS_PORT, errno);
    } else if (xTaskCreate(dns_task, "board_setup_dns", DNS_STACK, self, tskIDLE_PRIORITY + 1, NULL) != pdPASS) {
        ESP_LOGE(TAG, "the DNS task: no memory");
    } else {
        dns = self;
        return true;
    }
    if (self->sock >= 0) close(self->sock);
    vSemaphoreDelete(self->stopped);
    free(self);
    return false;
}

static void dns_stop(void)
{
    dns_t *const self = dns;
    dns               = NULL;
    if (!self) return;
    self->stops = true;
    if (xSemaphoreTake(self->stopped, pdMS_TO_TICKS(DNS_STOP_MS)) != pdTRUE) {
        /* the task still uses its state: it is left to it, not freed under it, and the task ends by itself */
        ESP_LOGW(TAG, "the DNS task has not stopped");
        return;
    }
    vSemaphoreDelete(self->stopped);
    free(self);
}

/* What the portal has started, to stop it, and the address and the DHCP server of an access point that was there before it. */
typedef struct {
    esp_netif_t         *ap;
    bool                 ap_made, handlers, mode_set, wifi_started;
    wifi_mode_t          mode;
    httpd_handle_t       server;
    bool                 dhcp_set, dhcp_stopped, lease_got;
    dhcps_offer_t        dns_offered;
    dhcps_lease_t        lease_before;
    esp_netif_dns_info_t dns_before;
    esp_netif_ip_info_t  ip_before;
} up_t;
static up_t up;

/* The access point takes the address of the portal, and its DHCP server gives that address as the DNS. */
static bool dhcp_options(esp_netif_t *ap)
{
    const esp_netif_ip_info_t info  = {.ip.addr = AP_ADDRESS, .netmask.addr = AP_NETMASK, .gw.addr = AP_ADDRESS};
    dhcps_offer_t             offer = OFFER_DNS;
    esp_netif_dns_info_t      dns   = {.ip.type = ESP_IPADDR_TYPE_V4, .ip.u_addr.ip4 = info.ip};
    if (!up.ap_made) {
        /*
         * the program's access point gets its address and options back; ESP-IDF tells whether the DNS is offered unless
         * its DHCP server is stopped. One that is not stopped, waiting to start (INIT) too, is started again after.
         */
        if (board_setup_failed("esp_netif_get_ip_info", esp_netif_get_ip_info(ap, &up.ip_before))) return false;
        esp_netif_dhcp_status_t status  = ESP_NETIF_DHCP_INIT;
        uint8_t                 offered = 0;
        up.dhcp_stopped = esp_netif_dhcps_get_status(ap, &status) == ESP_OK && status == ESP_NETIF_DHCP_STOPPED;
        if (!up.dhcp_stopped) esp_netif_dhcps_option(ap, ESP_NETIF_OP_GET, ESP_NETIF_DOMAIN_NAME_SERVER, &offered, sizeof(offered));
        /*
         * The range of leases: the DHCP server drops one outside 4.3.2.x when it starts there. It is asked for in any
         * state; ESP-IDF answers unless the server is stopped, so a range set on a stopped server is not kept.
         */
        up.lease_got = esp_netif_dhcps_option(ap, ESP_NETIF_OP_GET, ESP_NETIF_REQUESTED_IP_ADDRESS, &up.lease_before,
                                              sizeof(up.lease_before)) == ESP_OK;
        up.dns_offered = offered ? OFFER_DNS : 0;
        if (esp_netif_get_dns_info(ap, ESP_NETIF_DNS_MAIN, &up.dns_before) != ESP_OK) memset(&up.dns_before, 0, sizeof(up.dns_before));
        up.dhcp_set = true;
    }
    /* the address is changed only with the DHCP server stopped */
    esp_netif_dhcps_stop(ap);
    if (board_setup_failed("esp_netif_set_ip_info", esp_netif_set_ip_info(ap, &info))) return false;
    board_setup_failed("esp_netif_dhcps_option", esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER, &offer, sizeof(offer)));
    board_setup_failed("esp_netif_set_dns_info", esp_netif_set_dns_info(ap, ESP_NETIF_DNS_MAIN, &dns));
    board_setup_failed("esp_netif_dhcps_start", esp_netif_dhcps_start(ap));
    return true;
}

/* The address and the DHCP options of the program's access point as they were. */
static void dhcp_restore(esp_netif_t *ap)
{
    esp_netif_dhcps_stop(ap);
    board_setup_failed("esp_netif_set_ip_info", esp_netif_set_ip_info(ap, &up.ip_before));
    /* after the address, which the range is checked against */
    if (up.lease_got)
        board_setup_failed("esp_netif_dhcps_option",
                           esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET, ESP_NETIF_REQUESTED_IP_ADDRESS, &up.lease_before, sizeof(up.lease_before)));
    board_setup_failed("esp_netif_dhcps_option",
                       esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER, &up.dns_offered, sizeof(up.dns_offered)));
    /* the address offered when the DNS is offered; none was set when it is 0 */
    if (up.dns_before.ip.type == ESP_IPADDR_TYPE_V4 && up.dns_before.ip.u_addr.ip4.addr)
        board_setup_failed("esp_netif_set_dns_info", esp_netif_set_dns_info(ap, ESP_NETIF_DNS_MAIN, &up.dns_before));
    /* on an interface that is down the server is left waiting to start, as ESP-IDF leaves it */
    if (!up.dhcp_stopped) board_setup_failed("esp_netif_dhcps_start", esp_netif_dhcps_start(ap));
}

static void stop(void)
{
    if (up.server) httpd_stop(up.server);
    serving = NULL;
    dns_stop();
    esp_wifi_scan_stop();
    if (up.handlers) {
        esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event);
        esp_event_handler_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event);
        esp_event_handler_unregister(BOARD_SETUP_PORTAL_EVENT, PORTAL_EVENT_TRIAL, on_event);
    }
    /* the server and the handler are gone: only this task changes the station now */
    /* a network tried and not kept leaves the station as it was, the trial ended first; flash has kept it all along */
    if (tried_any && !kept_new) board_setup_failed("esp_wifi_set_config", set_station(&kept));
    board_setup_failed("esp_wifi_set_storage", esp_wifi_set_storage(WIFI_STORAGE_FLASH));
    if (up.dhcp_set) dhcp_restore(up.ap);
    if (up.wifi_started) board_setup_failed("esp_wifi_stop", esp_wifi_stop());
    if (up.mode_set) board_setup_failed("esp_wifi_set_mode", esp_wifi_set_mode(up.mode));
    if (up.ap_made) esp_netif_destroy_default_wifi(up.ap);
    free(held);
    held = NULL;
    vSemaphoreDelete(lock);
    vSemaphoreDelete(control);
    vSemaphoreDelete(kept_by_server);
    lock = control = kept_by_server = NULL;
}

/* The access point and all on it; false when something does not start, and the log says what. */
static bool start(const char *name, const char *pop)
{
    wifi_config_t       ap   = {.ap = {.max_connection = AP_CLIENTS, .channel = AP_CHANNEL, .authmode = WIFI_AUTH_WPA2_PSK}};
    esp_netif_ip_info_t info = {0};
    up.ap                    = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    if (!up.ap) {
        up.ap      = esp_netif_create_default_wifi_ap();
        up.ap_made = up.ap != NULL;
    }
    if (!up.ap) {
        ESP_LOGE(TAG, "esp_netif_create_default_wifi_ap: no interface");
        return false;
    }
    if (!dhcp_options(up.ap)) return false;
    if (board_setup_failed("esp_netif_get_ip_info", esp_netif_get_ip_info(up.ap, &info))) return false;
    snprintf(url, sizeof(url), "http://" IPSTR "/", IP2STR(&info.ip));
    snprintf(problem_url, sizeof(problem_url), "%s#" BOARD_SETUP_NETWORK_ID, url);
    if (!dns_start(info.ip.addr)) return false;
    if (board_setup_failed("esp_event_handler_register", esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL))) return false;
    if (board_setup_failed("esp_event_handler_register", esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL))) {
        esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event);
        return false;
    }
    if (board_setup_failed("esp_event_handler_register",
                           esp_event_handler_register(BOARD_SETUP_PORTAL_EVENT, PORTAL_EVENT_TRIAL, on_event, NULL))) {
        esp_event_handler_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event);
        esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event);
        return false;
    }
    up.handlers = true;

    /* nothing of the portal is kept in flash: the network tried neither, until it connects */
    if (board_setup_failed("esp_wifi_set_storage", esp_wifi_set_storage(WIFI_STORAGE_RAM)) ||
        board_setup_failed("esp_wifi_get_mode", esp_wifi_get_mode(&up.mode)) ||
        board_setup_failed("esp_wifi_set_mode", esp_wifi_set_mode(WIFI_MODE_APSTA))) {
        return false;
    }
    up.mode_set = true;
    memcpy(ap.ap.ssid, name, strlen(name));
    ap.ap.ssid_len = (uint8_t)strlen(name);
    memcpy(ap.ap.password, pop, strlen(pop));
    if (board_setup_failed("esp_wifi_set_config", esp_wifi_set_config(WIFI_IF_AP, &ap))) return false;
    /* the station may run already; Wi-Fi started here is stopped here */
    int8_t power;
    if (esp_wifi_get_max_tx_power(&power) == ESP_ERR_WIFI_NOT_STARTED) {
        if (board_setup_failed("esp_wifi_start", esp_wifi_start())) return false;
        up.wifi_started = true;
    }
    first_scan_at = xTaskGetTickCount();
    scan();
    up.server = serve();
    serving   = up.server;
    return up.server != NULL;
}

/*
 * Whether a phone is on the access point, as Wi-Fi tells it once a phone has joined; while one is on it, it is asked at
 * each look, so a phone gone is seen even when the list still had it at the event.
 */
static bool stations_on(bool before)
{
    static wifi_sta_list_t list; /* off the stack of the program's task */
    if (!stations_changed && !before) return before;
    stations_changed = false;
    if (esp_wifi_ap_get_sta_list(&list) != ESP_OK) return before;
    return list.num > 0;
}

/* The state under the code; idle: the text when no network is tried. */
static const char *state_of(trial_t now, const char *idle)
{
    switch (now) {
    case TRIAL_CONNECTING:
        return "connecting…";
    case TRIAL_CONNECTED:
        return "connected";
    case TRIAL_FAILED:
        return "no connection, try again";
    default:
        return idle;
    }
}

bool board_setup_portal(const board_setup_t *setup, const char *name, board_setup_portal_t why, uint32_t wait_ms)
{
    char qr[QR_SIZE];
    if (!board_setup_wifi_qr(qr, sizeof(qr), name, setup->pop)) {
        ESP_LOGE(TAG, "the name and the proof of possession are too long");
        return false;
    }
    form = setup->form ? setup->form : &own_form;
    lock           = xSemaphoreCreateMutex();
    control        = xSemaphoreCreateMutex();
    kept_by_server = xSemaphoreCreateBinary();
    held           = malloc(form->size);
    if (!lock || !control || !kept_by_server || !held) {
        ESP_LOGE(TAG, "the portal: no memory");
        if (lock) vSemaphoreDelete(lock);
        if (control) vSemaphoreDelete(control);
        if (kept_by_server) vSemaphoreDelete(kept_by_server);
        free(held);
        lock = control = kept_by_server = NULL;
        held = NULL;
        return false;
    }
    trial        = TRIAL_NONE;
    trial_heard  = false;
    problem      = NULL;
    tried[0]     = 0;
    scanning = scan_heard = holds = tried_any = kept_new = kept_form = done = keep_queued = false;
    network_count = 0;
    scanned_at    = 0;
    asked         = (board_setup_asked_t){0};
    up            = (up_t){0};
    /* a phone may be on the program's access point already */
    stations_changed = true;
    if (board_setup_failed("esp_wifi_get_config", esp_wifi_get_config(WIFI_IF_STA, &kept))) memset(&kept, 0, sizeof(kept));
    snprintf(kept_ssid, sizeof(kept_ssid), "%.*s", SSID_MOST, (const char *)kept.sta.ssid);

    /*
     * The screen: the QR code that joins the access point, and once a phone is on it the code of the page, for a phone
     * that does not open the page by itself; the code of the network again when the last phone has left.
     */
    const char *title = why == BOARD_SETUP_PORTAL_SETTINGS ? "Settings: scan with the camera" : "Wi-Fi: scan with the camera";
    opened            = xTaskGetTickCount();
    const bool runs   = start(name, setup->pop);
    if (runs) {
        ESP_LOGI(TAG, "Wi-Fi setup on the access point %s: the page is %s", name, url);
        ESP_LOGD(TAG, "the password of the access point: %s", setup->pop);
        board_setup_show(setup, title, qr, name);
    }
    bool joined_shown = false, kept_shown = false;
    for (trial_t shown = TRIAL_NONE; runs && !done;) {
        settle(false);
        hold();
        take();
        const trial_t now = trial;
        give();
        const bool       kept_now = kept_new;
        const TickType_t at       = kept_at;
        release();
        /*
         * while a network is tried the code of the page stays: the phone may leave the access point for a while as it
         * follows the station to the channel of the router; once the network is kept, no code is wanted any more
         */
        const bool busy   = now == TRIAL_CONNECTING || now == TRIAL_CONNECTED;
        const bool joined = stations_on(joined_shown) || (joined_shown && busy);
        if (kept_now) {
            if (!kept_shown) board_setup_screen_draw(setup->screen, "Wi-Fi", NULL, "connected, restarting…");
            kept_shown = true;
        } else if (joined != joined_shown) {
            if (joined) board_setup_show(setup, "Open the page", url, state_of(now, url));
            else board_setup_show(setup, title, qr, state_of(now, name));
            joined_shown = joined;
        } else if (now != shown) {
            board_setup_screen_state(setup->screen, state_of(now, joined ? url : name));
        }
        /* the wait starts anew when a trial ends, so the browser that has waited for it still sees the outcome */
        if (shown == TRIAL_CONNECTING && now != TRIAL_CONNECTING) opened = xTaskGetTickCount();
        shown = now;
        /* a network kept ends the portal, once the browser has shown it or has had the time to */
        if (kept_now && (TickType_t)(xTaskGetTickCount() - at) >= pdMS_TO_TICKS(KEPT_MS)) break;
        /*
         * a trial is let end, TRY_MS at most: a phone that follows the station to its channel may lose the page
         * meanwhile; a network connected is let be kept first
         */
        if (!kept_now && now != TRIAL_CONNECTING && now != TRIAL_CONNECTED && !keep_queued && wait_ms && (TickType_t)(xTaskGetTickCount() - opened) >= pdMS_TO_TICKS(wait_ms)) {
            ESP_LOGI(TAG, "nobody has come to the portal");
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(LOOK_MS));
    }
    if (done) vTaskDelay(pdMS_TO_TICKS(LAST_MS));
    stop();
    if (asked.clears_all && setup->form) {
        ESP_LOGI(TAG, "everything is cleared");
        board_setup_form_erase(setup->form);
    }
    if (asked.clears_all || asked.clears_wifi) board_setup_forget();
    /* as it stands after stop(): a network kept at the last moment restarts the device too */
    return done || kept_new;
}
