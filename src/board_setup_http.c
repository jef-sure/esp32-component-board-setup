/* What the page of settings and the portal share: the server, the page sent in pieces, a form taken from a browser. */
#include "board_setup_http.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_setup_priv.h"

/* TIMEOUTS: the waits of the server for the body, one after another, after which the request is given up */
enum { CHUNK = 1024, STACK = 6144, TIMEOUTS = 3 };

httpd_handle_t board_setup_http_start(const httpd_uri_t *uris, size_t count)
{
    httpd_handle_t server = NULL;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    /* a browser keeps its connections; when all are taken the oldest gives way to a new one */
    config.lru_purge_enable = true;
    /* the functions of the program for its options and texts run in the task of the server */
    config.stack_size       = STACK;
    config.max_uri_handlers = count;
    if (board_setup_failed("httpd_start", httpd_start(&server, &config))) return NULL;
    for (size_t i = 0; i < count; ++i) {
        if (board_setup_failed("httpd_register_uri_handler", httpd_register_uri_handler(server, &uris[i]))) {
            httpd_stop(server);
            return NULL;
        }
    }
    return server;
}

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

esp_err_t board_setup_http_page(httpd_req_t *req, const board_setup_form_t *form, const void *values, board_setup_network_send_t network,
                                void *network_ctx)
{
    chunk_t *chunk = malloc(sizeof(*chunk));
    if (!chunk) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
    chunk->req    = req;
    chunk->length = 0;
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    /* what the page shows is as kept now: a browser asks for it again */
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const bool sent = board_setup_form_send(form, values, network, network_ctx, write_chunk, chunk) && flush(chunk);
    free(chunk);
    /* a page cut short is not ended, so the browser knows it is not whole */
    return sent ? httpd_resp_send_chunk(req, NULL, 0) : ESP_FAIL;
}

esp_err_t board_setup_http_no_content(httpd_req_t *req)
{
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

esp_err_t board_setup_http_redirect(httpd_req_t *req, const char *status, const char *location)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_hdr(req, "Location", location);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, NULL, 0);
}

esp_err_t board_setup_http_text(httpd_req_t *req, const char *title, const char *head, const char *text, const char *field)
{
    char      page[576];
    const int length = snprintf(page, sizeof(page),
                                "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" "
                                "content=\"width=device-width, initial-scale=1\">%s<title>%s</title><style>" BOARD_SETUP_HTTP_STYLE
                                "</style></head><body><p>%s%s</p></body></html>",
                                head, title, text, field);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, page, length < (int)sizeof(page) ? length : (int)sizeof(page) - 1);
}

/* The body of the request, with an end; NULL when it cannot be had, and the browser is told why. */
static char *receive(httpd_req_t *req, size_t most)
{
    if (req->content_len > most) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "The form is too long");
        return NULL;
    }
    char *body = malloc(req->content_len + 1);
    if (!body) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
        return NULL;
    }
    /*
     * A phone may leave the access point in the middle of a request, as it follows the station to the channel of the
     * router: the rest of the body would never come, and waiting for it without an end would hold the task of the server.
     */
    for (size_t got = 0, timeouts = 0; got < req->content_len;) {
        const int received = httpd_req_recv(req, body + got, req->content_len - got);
        if (received == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < TIMEOUTS) continue;
        if (received <= 0) {
            /* the answer is ESP_FAIL, and the server closes the connection */
            free(body);
            return NULL;
        }
        timeouts = 0;
        got += (size_t)received;
    }
    body[req->content_len] = 0;
    return body;
}

static esp_err_t answer(httpd_req_t *req, const board_setup_form_t *form, char *body, void *before, void *after,
                        board_setup_http_try_t try_network, board_setup_asked_t *asked)
{
    board_setup_commands_t commands;
    board_setup_form_get(form, before);
    memcpy(after, before, form->size);
    const board_setup_field_t *bad = board_setup_form_read(form, after, body, &commands);
    /* what this form asks for, not one sent before it */
    *asked = (board_setup_asked_t){0};
    if (commands.cancel) return board_setup_http_redirect(req, "303 See Other", "/nochanges");
    if (commands.clear_all) {
        asked->clears_all = true;
        return board_setup_http_redirect(req, "303 See Other", "/cleared");
    }
    if (bad) {
        httpd_resp_set_status(req, "400 Bad Request");
        return board_setup_http_text(req, "Not saved", "", "Nothing is saved. Go back and correct the field: ", bad->name);
    }
    esp_err_t tried;
    /* the network that is forgotten is not tried; the values tried with a network meet saved() when it connects */
    if (try_network && !commands.clear_wifi && try_network(req, &commands, after, &tried)) return tried;
    if (form->saved) form->saved(before, after);
    board_setup_form_tidy(form, after);
    const bool changed = !board_setup_form_equal(form, before, after);
    if (changed && board_setup_form_put(form, after) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "The settings are not saved");
    }
    asked->clears_wifi = commands.clear_wifi;
    return board_setup_http_redirect(req, "303 See Other", changed || asked->clears_wifi ? "/thankyou" : "/nochanges");
}

esp_err_t board_setup_http_post(httpd_req_t *req, const board_setup_form_t *form, size_t extra, board_setup_http_try_t try_network,
                                board_setup_asked_t *asked)
{
    char *body = receive(req, form->body_most + extra);
    if (!body) return ESP_FAIL;
    void     *before = malloc(form->size), *after = malloc(form->size);
    esp_err_t err    = before && after ? answer(req, form, body, before, after, try_network, asked)
                                       : httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
    free(after);
    free(before);
    free(body);
    return err;
}
