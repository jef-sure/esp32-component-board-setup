#include "board_setup_portal_text.h"

#include <string.h>

#define DNS_HEADER 12
#define DNS_TYPE_A 1
#define DNS_CLASS_IN 1
#define DNS_TTL 60

/* the end of the question, or 0 when it is not one name without compression */
static size_t question_end(const uint8_t *query, size_t length)
{
    size_t at = DNS_HEADER;
    while (at < length && query[at]) {
        if (query[at] > 63) return 0; /* a pointer or a label that is not allowed */
        at += 1 + (size_t)query[at];
        if (at - DNS_HEADER > 255) return 0;
    }
    if (at >= length) return 0;
    at += 1 + 4; /* the zero, the type and the class */
    return at <= length ? at : 0;
}

size_t board_setup_dns_answer(const uint8_t *query, size_t length, uint32_t address, uint8_t *answer, size_t size)
{
    if (length < DNS_HEADER) return 0;
    if (query[2] & 0xf8) return 0; /* a response, or not a plain query */
    if (query[4] != 0 || query[5] != 1) return 0;
    const size_t end = question_end(query, length);
    if (!end) return 0;
    const unsigned type = (unsigned)query[end - 4] << 8 | query[end - 3], class = (unsigned)query[end - 2] << 8 | query[end - 1];
    const bool a        = type == DNS_TYPE_A && class == DNS_CLASS_IN;
    const size_t total  = end + (a ? 16 : 0);
    if (total > size) return 0;
    memcpy(answer, query, end);
    answer[2] = 0x80 | 0x04 | (query[2] & 0x01); /* a response, from the authority, the recursion as asked */
    answer[3] = 0x80;                             /* the recursion is available, no error */
    memset(answer + 6, 0, 6);
    if (!a) return end;
    answer[7] = 1;
    static const uint8_t record[] = {0xc0, 0x0c, 0, DNS_TYPE_A, 0, DNS_CLASS_IN, 0, 0, 0, DNS_TTL, 0, 4};
    memcpy(answer + end, record, sizeof record);
    memcpy(answer + end + sizeof record, &address, 4);
    return total;
}

static bool put(char *out, size_t size, size_t *at, char c)
{
    if (*at + 1 >= size) return false;
    out[(*at)++] = c;
    return true;
}

static bool put_escaped(char *out, size_t size, size_t *at, const char *text)
{
    for (; *text; ++text) {
        if (strchr("\\;,:\"", *text) && !put(out, size, at, '\\')) return false;
        if (!put(out, size, at, *text)) return false;
    }
    return true;
}

static bool put_text(char *out, size_t size, size_t *at, const char *text)
{
    for (; *text; ++text)
        if (!put(out, size, at, *text)) return false;
    return true;
}

bool board_setup_wifi_qr(char *out, size_t size, const char *ssid, const char *password)
{
    size_t at = 0;
    if (!size) return false;
    const bool fits = put_text(out, size, &at, "WIFI:T:WPA;S:") && put_escaped(out, size, &at, ssid) && put_text(out, size, &at, ";P:") &&
                      put_escaped(out, size, &at, password) && put_text(out, size, &at, ";;");
    out[fits ? at : 0] = 0;
    return fits;
}

/* Well-formed UTF-8: no overlong forms, surrogates, code points above U+10FFFF or cut sequences. */
static bool utf8_valid(const char *text)
{
    const uint8_t *s = (const uint8_t *)text;
    while (*s) {
        const uint8_t c = *s;
        size_t        extra;
        uint32_t      point, least;
        if (c < 0x80) extra = 0, point = c, least = 0;
        else if (c >= 0xc2 && c <= 0xdf) extra = 1, point = c & 0x1f, least = 0x80;
        else if ((c & 0xf0) == 0xe0) extra = 2, point = c & 0x0f, least = 0x800;
        else if (c >= 0xf0 && c <= 0xf4) extra = 3, point = c & 0x07, least = 0x10000;
        else return false;
        for (size_t i = 1; i <= extra; ++i) {
            if ((s[i] & 0xc0) != 0x80) return false;
            point = point << 6 | (s[i] & 0x3f);
        }
        if (point < least || point > 0x10ffff || (point >= 0xd800 && point <= 0xdfff)) return false;
        s += extra + 1;
    }
    return true;
}

size_t board_setup_networks_tidy(board_setup_network_t *list, size_t count)
{
    /* strongest first; the order of equal signals stays */
    for (size_t i = 1; i < count; ++i) {
        const board_setup_network_t now = list[i];
        size_t                      at  = i;
        for (; at > 0 && list[at - 1].rssi < now.rssi; --at) list[at] = list[at - 1];
        list[at] = now;
    }
    size_t kept = 0;
    for (size_t i = 0; i < count; ++i) {
        bool seen = !list[i].ssid[0] || !utf8_valid(list[i].ssid);
        for (size_t k = 0; k < kept && !seen; ++k) seen = strcmp(list[k].ssid, list[i].ssid) == 0;
        if (!seen) list[kept++] = list[i];
    }
    return kept;
}

/* A choice of the list: the name as the value, and "open" after it for a network without a password. */
static bool send_choice(const board_setup_network_t *network, bool checked, board_setup_write_t write, void *ctx)
{
    return board_setup_write_text(write, ctx, "<label><input type=\"radio\" name=\"wifi_ssid\" value=\"") &&
           board_setup_write_escaped(write, ctx, network->ssid) && board_setup_write_text(write, ctx, checked ? "\" checked> " : "\"> ") &&
           board_setup_write_escaped(write, ctx, network->ssid) &&
           board_setup_write_text(write, ctx, network->open ? " (open)</label><br>" : "</label><br>");
}

bool board_setup_network_send(void *view_, board_setup_write_t write, void *ctx)
{
    const board_setup_network_view_t *view   = view_;
    bool                              listed = false;
    if (!board_setup_write_text(write, ctx, "<fieldset><legend>Wi-Fi</legend>")) return false;
    for (size_t i = 0; i < view->count; ++i) {
        const bool checked = !listed && view->current && strcmp(view->current, view->list[i].ssid) == 0;
        listed             = listed || checked;
        if (!send_choice(&view->list[i], checked, write, ctx)) return false;
    }
    /* the field comes after the list: a name typed in is the last one sent, and is taken over the one chosen */
    if (!board_setup_write_text(write, ctx, "<label>Other network <input name=\"wifi_ssid\" maxlength=\"32\" value=\"") ||
        (view->current && !listed && !board_setup_write_escaped(write, ctx, view->current)) ||
        !board_setup_write_text(write, ctx,
                                "\"></label><br><label>Password <input type=\"password\" name=\"wifi_password\" maxlength=\"64\" autocomplete=\"off\"></label>"))
        return false;
    if (view->problem && (!board_setup_write_text(write, ctx, "<p>") || !board_setup_write_escaped(write, ctx, view->problem) ||
                          !board_setup_write_text(write, ctx, "</p>")))
        return false;
    return board_setup_write_text(write, ctx, "<p><a href=\"/\">Look for networks again</a></p></fieldset>");
}

bool board_setup_network_unchanged(const char *current, const char *ssid, const char *password)
{
    if (!ssid || !*ssid) return true;
    return (!password || !*password) && current && strcmp(ssid, current) == 0;
}

board_setup_network_choice_t board_setup_network_choice(const char *current, const char *ssid, const char *password)
{
    if (!board_setup_network_unchanged(current, ssid, password)) return BOARD_SETUP_NETWORK_TRY;
    return current && *current ? BOARD_SETUP_NETWORK_KEEP : BOARD_SETUP_NETWORK_NONE;
}
