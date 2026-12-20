#pragma once

/* What the page of settings and the portal share: the server, the page sent in pieces, a form taken from a browser. */
#include <stdbool.h>
#include <stddef.h>

#include "esp_http_server.h"

#include "board_setup_form_priv.h"

/* The server with its addresses; NULL when it does not start, and the log says why. */
httpd_handle_t board_setup_http_start(const httpd_uri_t *uris, size_t count);

/* The page of the form with the values; network as board_setup_form_send() takes it. */
esp_err_t board_setup_http_page(httpd_req_t *req, const board_setup_form_t *form, const void *values, board_setup_network_send_t network,
                                void *network_ctx);

/* The icons browsers ask for, answered with no content: else each request logs two warnings of ESP-IDF. */
esp_err_t board_setup_http_no_content(httpd_req_t *req);
#define BOARD_SETUP_HTTP_ICONS                                                                        \
    {.uri = "/favicon.ico", .method = HTTP_GET, .handler = board_setup_http_no_content},             \
    {.uri = "/favicon.png", .method = HTTP_GET, .handler = board_setup_http_no_content},             \
    {.uri = "/apple-touch-icon.png", .method = HTTP_GET, .handler = board_setup_http_no_content},    \
    {.uri = "/apple-touch-icon-precomposed.png", .method = HTTP_GET, .handler = board_setup_http_no_content}

/* status: "303 See Other" after a form, "302 Found" to send a browser to the portal. */
esp_err_t board_setup_http_redirect(httpd_req_t *req, const char *status, const char *location);

/* The look of the pages the component makes itself: the font of the system, in a column that a phone shows whole. */
#define BOARD_SETUP_HTTP_STYLE "body{font-family:system-ui,sans-serif;max-width:28rem;margin:0 auto;padding:16px;line-height:1.4}"

/* A short page: the title, what head adds to its head, a line of text and the field it names. */
esp_err_t board_setup_http_text(httpd_req_t *req, const char *title, const char *head, const char *text, const char *field);

/* What the last form sent asks for besides its values. */
typedef struct {
    bool clears_wifi, clears_all;
} board_setup_asked_t;

/*
 * Tries the network the form names, with the values to keep when it connects; returns false when the form is to be kept
 * at once, or true when it has answered the browser itself, with *err the answer.
 */
typedef bool (*board_setup_http_try_t)(httpd_req_t *req, const board_setup_commands_t *commands, const void *values, esp_err_t *err);

/*
 * Takes a form sent: cancel, clear_all and a field that cannot be taken are answered at once; then the values are given
 * to try_network when it is not NULL and clear_wifi is not sent; else the form's saved() sees them, they are tidied and
 * kept, and the browser is sent to the page of the outcome.
 * extra: the bytes the form may have besides its fields.
 */
esp_err_t board_setup_http_post(httpd_req_t *req, const board_setup_form_t *form, size_t extra, board_setup_http_try_t try_network,
                                board_setup_asked_t *asked);
