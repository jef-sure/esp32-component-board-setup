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

#include "board_setup_form_priv.h"
#include "board_setup_http.h"
#include "board_setup_portal_text.h"
#include "board_setup_priv.h"

static const char *TAG = "board_setup";

#define LOOK_MS 100
/* the last page gets to the browser */
#define LAST_MS 1500
/* the networks around are looked for at most so often */
#define SCAN_MS 10000
/* a network tried that has given no outcome in so long has none */
#define TRY_MS 20000
/* the DNS task looks so often whether it is to stop */
#define DNS_LOOK_MS 250
/* the task that has started the DNS waits so long for it to stop */
#define DNS_STOP_MS 2000

enum {
    NETWORKS_MOST = 20,
    SSID_MOST     = 32,
    PASSWORD_MOST = 64,
    AP_CLIENTS    = 4,
    AP_CHANNEL    = 1,
    PHRASE_LEAST  = 8, /* a password of WPA2 as text; 64 characters are the key in hex */
    PHRASE_MOST   = 63,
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

/* What the handler of the events of Wi-Fi shares with the server and the waiting task: under the lock. */
static SemaphoreHandle_t     lock;
static trial_t               trial;
static const char           *problem;     /* why the last network tried has not connected */
static char                  tried[SSID_MOST + 1];
static bool                  scanning;
static board_setup_network_t networks[NETWORKS_MOST];
static size_t                network_count;

/* The rest belongs to the server, or is read by the waiting task once the server has stopped. */
static const board_setup_form_t *form;
static wifi_config_t             kept;      /* the station as it was: its network stays unless another connects */
static char                      kept_ssid[SSID_MOST + 1];
static wifi_config_t             trying;
static TickType_t                tried_at, scanned_at;
static void                     *held;      /* the values sent with the network tried, which are kept when it connects */
static bool                      holds, tried_any, kept_new;
static board_setup_asked_t       asked;
static char                      url[URL_SIZE];
static volatile bool             done;
static volatile TickType_t       opened;

/* The page of a program that has no form: only the network. */
static bool                      own_read = true;
static char                      own_kept;
static const board_setup_piece_t own_pieces[] = {
    {"<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
     "<title>Wi-Fi</title></head><body><form method=\"post\">",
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

/* The scan this portal has asked for: the networks of the list. */
static void take_scan(const wifi_event_sta_scan_done_t *event)
{
    take();
    const bool ours = scanning;
    scanning        = false;
    give();
    if (!ours) return;
    uint16_t          count   = NETWORKS_MOST;
    wifi_ap_record_t *records = event->status == 0 ? calloc(NETWORKS_MOST, sizeof(*records)) : NULL;
    if (!records || esp_wifi_scan_get_ap_records(&count, records) != ESP_OK) {
        esp_wifi_clear_ap_list();
        free(records);
        return;
    }
    take();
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
    if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        take_scan(data);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *event = data;
        const char                          *why   = problem_of(event->reason);
        take();
        if (why && of_tried(event->ssid, event->ssid_len)) {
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
    take();
    const bool starts = !scanning && trial != TRIAL_CONNECTING && (!scanned_at || (TickType_t)(now - scanned_at) >= pdMS_TO_TICKS(SCAN_MS));
    if (starts) scanning = true;
    give();
    if (!starts) return;
    scanned_at          = now ? now : 1;
    const esp_err_t err = esp_wifi_scan_start(NULL, false);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_scan_start: %s", esp_err_to_name(err));
        take();
        scanning = false;
        give();
    }
}

/* A network tried too long has no connection. */
static void expire(void)
{
    take();
    const bool expires = trial == TRIAL_CONNECTING && (TickType_t)(xTaskGetTickCount() - tried_at) >= pdMS_TO_TICKS(TRY_MS);
    if (expires) {
        trial   = TRIAL_FAILED;
        problem = "no connection";
    }
    give();
    if (expires) esp_wifi_disconnect();
}

/* The page: the values sent with the network tried last, or those kept; the network in the field and the list. */
typedef struct {
    board_setup_network_t      list[NETWORKS_MOST];
    char                       current[SSID_MOST + 1];
    board_setup_network_view_t view;
} shown_t;

static esp_err_t on_get(httpd_req_t *req)
{
    opened = xTaskGetTickCount();
    expire();
    scan();
    shown_t *shown  = malloc(sizeof(*shown));
    void    *values = malloc(form->size);
    if (!shown || !values) {
        free(shown);
        free(values);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
    }
    if (holds) memcpy(values, held, form->size);
    else board_setup_form_get(form, values);
    snprintf(shown->current, sizeof(shown->current), "%s", holds ? tried : kept_ssid);
    take();
    memcpy(shown->list, networks, network_count * sizeof(networks[0]));
    shown->view = (board_setup_network_view_t){
        .list    = shown->list,
        .count   = network_count,
        .current = shown->current[0] ? shown->current : NULL,
        .problem = trial == TRIAL_FAILED ? problem : NULL,
    };
    give();
    const esp_err_t err = board_setup_http_page(req, form, values, board_setup_network_send, &shown->view);
    free(values);
    free(shown);
    return err;
}

/* The network the form names, unless it is the one kept and no password is given: then the form is kept at once. */
static bool try_network(httpd_req_t *req, const board_setup_commands_t *commands, const void *values, esp_err_t *err)
{
    const char  *ssid     = commands->wifi_ssid ? commands->wifi_ssid : "";
    const char  *password = commands->wifi_password ? commands->wifi_password : "";
    const size_t length = strlen(ssid), password_length = strlen(password);
    if (!length || (!password_length && strcmp(ssid, kept_ssid) == 0)) return false;

    memcpy(held, values, form->size);
    holds = tried_any = true;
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
        /* a scan stopped may not say so: the next one is not waited for */
        esp_wifi_scan_stop();
        take();
        scanning = false;
        give();
        esp_wifi_disconnect();
        const esp_err_t set = esp_wifi_set_config(WIFI_IF_STA, &trying);
        if (set != ESP_OK) why = set == ESP_ERR_WIFI_PASSWORD ? "wrong password" : "no connection";
        board_setup_failed("esp_wifi_set_config", set);
    }
    take();
    snprintf(tried, sizeof(tried), "%.*s", SSID_MOST, ssid);
    trial    = why ? TRIAL_FAILED : TRIAL_CONNECTING;
    problem  = why;
    tried_at = xTaskGetTickCount();
    give();
    if (!why) {
        ESP_LOGI(TAG, "connecting to \"%s\"", tried);
        if (board_setup_failed("esp_wifi_connect", esp_wifi_connect())) {
            take();
            trial   = TRIAL_FAILED;
            problem = "no connection";
            give();
        }
    }
    *err = board_setup_http_redirect(req, "303 See Other", "/connecting");
    return true;
}

static esp_err_t on_post(httpd_req_t *req)
{
    opened = xTaskGetTickCount();
    return board_setup_http_post(req, form, NETWORK_BODY, try_network, &asked);
}

/* The network has connected: it is kept in flash now, and the values sent with it. */
static esp_err_t keep(httpd_req_t *req)
{
    if (board_setup_failed("esp_wifi_set_storage", esp_wifi_set_storage(WIFI_STORAGE_FLASH)) ||
        board_setup_failed("esp_wifi_set_config", esp_wifi_set_config(WIFI_IF_STA, &trying))) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "The network is not saved");
    }
    kept_new = true;
    ESP_LOGI(TAG, "\"%s\" is connected and kept", tried);
    const bool      saved = board_setup_form_put(form, held) == ESP_OK;
    const esp_err_t err   = board_setup_http_text(req, "Wi-Fi", "", saved ? "Connected. The device restarts." : "Connected, but the settings are not saved. The device restarts.", "");
    done                  = true;
    return err;
}

static esp_err_t on_connecting(httpd_req_t *req)
{
    opened = xTaskGetTickCount();
    expire();
    take();
    const trial_t now = trial;
    give();
    if (now == TRIAL_CONNECTED) return keep(req);
    if (now != TRIAL_CONNECTING) return board_setup_http_redirect(req, "303 See Other", "/");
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

static esp_err_t on_favicon(httpd_req_t *req)
{
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

/*
 * Any other address goes to the page, the checks of the systems among them: /generate_204 and /gen_204 of Android,
 * /hotspot-detect.html and /library/test/success.html of Apple, /connecttest.txt and /ncsi.txt of Windows. An answer that
 * is not the one they expect tells them that the network has a portal; Apple wants a body with it.
 */
static esp_err_t on_missing(httpd_req_t *req, httpd_err_code_t code)
{
    (void)code;
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", url);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, url);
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
        {.uri = "/favicon.ico", .method = HTTP_GET, .handler = on_favicon},
    };
    httpd_handle_t server = board_setup_http_start(uris, sizeof(uris) / sizeof(uris[0]));
    if (server && board_setup_failed("httpd_register_err_handler", httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, on_missing))) {
        httpd_stop(server);
        server = NULL;
    }
    return server;
}

/* The DNS: every question of an address is answered with the device's. */
static volatile bool     dns_stops;
static SemaphoreHandle_t dns_stopped;
static uint32_t          dns_address; /* in the order of the network */

static void dns_task(void *arg)
{
    static uint8_t query[DNS_SIZE], answer[DNS_SIZE];
    const int      sock = (int)(intptr_t)arg;
    while (!dns_stops) {
        struct sockaddr_in from;
        socklen_t          from_size = sizeof(from);
        const int          length    = recvfrom(sock, query, sizeof(query), 0, (struct sockaddr *)&from, &from_size);
        if (length <= 0) continue; /* the time to look whether to stop */
        const size_t size = board_setup_dns_answer(query, (size_t)length, dns_address, answer, sizeof(answer));
        if (size) sendto(sock, answer, size, 0, (struct sockaddr *)&from, from_size);
    }
    /* the socket is closed by the task that reads it, so no other can be given its number meanwhile */
    close(sock);
    xSemaphoreGive(dns_stopped);
    vTaskDelete(NULL);
}

static bool dns_start(uint32_t address)
{
    const struct sockaddr_in at      = {.sin_family = AF_INET, .sin_port = htons(DNS_PORT), .sin_addr.s_addr = address};
    const struct timeval     timeout = {.tv_sec = 0, .tv_usec = DNS_LOOK_MS * 1000};
    const int                sock    = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(TAG, "socket: errno %d", errno);
        return false;
    }
    if (setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) != 0 || bind(sock, (const struct sockaddr *)&at, sizeof(at)) != 0) {
        ESP_LOGE(TAG, "the DNS on port %d: errno %d", DNS_PORT, errno);
        close(sock);
        return false;
    }
    dns_stops   = false;
    dns_address = address;
    dns_stopped = xSemaphoreCreateBinary();
    if (!dns_stopped || xTaskCreate(dns_task, "board_setup_dns", DNS_STACK, (void *)(intptr_t)sock, tskIDLE_PRIORITY + 1, NULL) != pdPASS) {
        ESP_LOGE(TAG, "the DNS task: no memory");
        if (dns_stopped) vSemaphoreDelete(dns_stopped);
        dns_stopped = NULL;
        close(sock);
        return false;
    }
    return true;
}

static void dns_stop(void)
{
    if (!dns_stopped) return;
    dns_stops = true;
    if (xSemaphoreTake(dns_stopped, pdMS_TO_TICKS(DNS_STOP_MS)) != pdTRUE) {
        /* the task still has the semaphore to give: it is left, not deleted under it */
        ESP_LOGW(TAG, "the DNS task has not stopped");
        dns_stopped = NULL;
        return;
    }
    vSemaphoreDelete(dns_stopped);
    dns_stopped = NULL;
}

/* The access point gives its own address as the DNS, and the address of the portal (DHCP option 114, RFC 8910). */
static void dhcp_options(esp_netif_t *ap, const esp_netif_ip_info_t *info)
{
    dhcps_offer_t        offer = OFFER_DNS;
    esp_netif_dns_info_t dns   = {.ip.type = ESP_IPADDR_TYPE_V4, .ip.u_addr.ip4 = info->ip};
    esp_netif_dhcps_stop(ap);
    board_setup_failed("esp_netif_dhcps_option", esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER, &offer, sizeof(offer)));
    board_setup_failed("esp_netif_set_dns_info", esp_netif_set_dns_info(ap, ESP_NETIF_DNS_MAIN, &dns));
    /* the server keeps the pointer: the text stays */
    board_setup_failed("esp_netif_dhcps_option", esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET, ESP_NETIF_CAPTIVEPORTAL_URI, url, strlen(url)));
    board_setup_failed("esp_netif_dhcps_start", esp_netif_dhcps_start(ap));
}

/* What the portal has started, to stop it. */
typedef struct {
    esp_netif_t   *ap;
    bool           ap_made, handlers, mode_set, wifi_started;
    wifi_mode_t    mode;
    httpd_handle_t server;
} up_t;
static up_t up;

static void stop(void)
{
    if (up.server) httpd_stop(up.server);
    dns_stop();
    esp_wifi_scan_stop();
    if (up.handlers) {
        esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event);
        esp_event_handler_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event);
    }
    /* a network tried and not kept leaves the station as it was; flash has kept it all along */
    if (tried_any && !kept_new) board_setup_failed("esp_wifi_set_config", esp_wifi_set_config(WIFI_IF_STA, &kept));
    board_setup_failed("esp_wifi_set_storage", esp_wifi_set_storage(WIFI_STORAGE_FLASH));
    if (up.wifi_started) board_setup_failed("esp_wifi_stop", esp_wifi_stop());
    if (up.mode_set) board_setup_failed("esp_wifi_set_mode", esp_wifi_set_mode(up.mode));
    if (up.ap_made) esp_netif_destroy_default_wifi(up.ap);
    free(held);
    held = NULL;
    vSemaphoreDelete(lock);
    lock = NULL;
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
    if (board_setup_failed("esp_netif_get_ip_info", esp_netif_get_ip_info(up.ap, &info))) return false;
    snprintf(url, sizeof(url), "http://" IPSTR "/", IP2STR(&info.ip));
    dhcp_options(up.ap, &info);
    if (!dns_start(info.ip.addr)) return false;
    if (board_setup_failed("esp_event_handler_register", esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL))) return false;
    if (board_setup_failed("esp_event_handler_register", esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL))) {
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
    scan();
    up.server = serve();
    return up.server != NULL;
}

/* The state under the code. */
static const char *state_of(trial_t now, const char *name)
{
    switch (now) {
    case TRIAL_CONNECTING:
        return "connecting…";
    case TRIAL_CONNECTED:
        return "connected";
    case TRIAL_FAILED:
        return "no connection, try again";
    default:
        return name;
    }
}

bool board_setup_portal(const board_setup_t *setup, const char *name, board_setup_portal_t why, uint32_t wait_ms)
{
    char         qr[QR_SIZE];
    const size_t pop_length = strlen(setup->pop);
    if (pop_length < PHRASE_LEAST || pop_length > PHRASE_MOST) {
        ESP_LOGE(TAG, "the proof of possession is the password of the access point: %d to %d characters", PHRASE_LEAST, PHRASE_MOST);
        return false;
    }
    if (!board_setup_wifi_qr(qr, sizeof(qr), name, setup->pop)) {
        ESP_LOGE(TAG, "the name and the proof of possession are too long");
        return false;
    }
    form = setup->form ? setup->form : &own_form;
    lock = xSemaphoreCreateMutex();
    held = malloc(form->size);
    if (!lock || !held) {
        ESP_LOGE(TAG, "the portal: no memory");
        if (lock) vSemaphoreDelete(lock);
        free(held);
        lock = held = NULL;
        return false;
    }
    trial    = TRIAL_NONE;
    problem  = NULL;
    tried[0] = 0;
    scanning = holds = tried_any = kept_new = done = false;
    network_count = 0;
    scanned_at    = 0;
    asked         = (board_setup_asked_t){0};
    up            = (up_t){0};
    if (board_setup_failed("esp_wifi_get_config", esp_wifi_get_config(WIFI_IF_STA, &kept))) memset(&kept, 0, sizeof(kept));
    snprintf(kept_ssid, sizeof(kept_ssid), "%.*s", SSID_MOST, (const char *)kept.sta.ssid);

    opened          = xTaskGetTickCount();
    const bool runs = start(name, setup->pop);
    if (runs) {
        ESP_LOGI(TAG, "Wi-Fi setup on the access point %s, password %s: the page is %s", name, setup->pop, url);
        board_setup_show(setup, why == BOARD_SETUP_PORTAL_SETTINGS ? "Settings: scan with the camera" : "Wi-Fi: scan with the camera", qr, name);
    }
    for (trial_t shown = TRIAL_NONE; runs && !done;) {
        if (wait_ms && (TickType_t)(xTaskGetTickCount() - opened) >= pdMS_TO_TICKS(wait_ms)) {
            ESP_LOGI(TAG, "nobody has come to the portal");
            break;
        }
        take();
        const trial_t now = trial;
        give();
        if (now != shown) board_setup_screen_state(setup->screen, state_of(now, name));
        shown = now;
        vTaskDelay(pdMS_TO_TICKS(LOOK_MS));
    }
    if (done) vTaskDelay(pdMS_TO_TICKS(LAST_MS));
    stop();
    if (asked.clears_all && setup->form) {
        ESP_LOGI(TAG, "everything is cleared");
        board_setup_form_erase(setup->form);
    }
    if (asked.clears_all || asked.clears_wifi) board_setup_forget();
    return done;
}
