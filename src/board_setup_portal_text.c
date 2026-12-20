#include "board_setup_portal_text.h"

#include <stdio.h>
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

/*
 * The look of the section, every rule under its class so that it styles nothing else of the page; the program's CSS can
 * change any of it. A row is as high as a finger needs; the bars and the lock stand at its right.
 */
static const char STYLE[] =
    "<style>"
    ".board-setup-wifi{border:1px solid #ccc;border-radius:8px;padding:4px 12px 12px;margin:0 0 16px;min-width:0}"
    ".board-setup-wifi legend{padding:0 4px;font-weight:600}"
    ".board-setup-wifi .problem{border-left:4px solid #c62828;background:#fdecea;padding:8px 12px;margin:8px 0;font-weight:600}"
    ".board-setup-wifi .again{text-align:right;margin:0 0 4px}"
    ".board-setup-wifi .net{display:flex;align-items:center;gap:10px;min-height:44px;border-bottom:1px solid #e4e4e4}"
    ".board-setup-wifi .net input{flex:none;width:20px;height:20px;margin:0}"
    ".board-setup-wifi .ssid{flex:1;min-width:0;overflow-wrap:anywhere}"
    ".board-setup-wifi .bars{flex:none;display:flex;align-items:flex-end;gap:2px;height:16px}"
    ".board-setup-wifi .bars i{width:4px;background:#ccc}"
    ".board-setup-wifi .bars i:nth-child(1){height:25%}"
    ".board-setup-wifi .bars i:nth-child(2){height:50%}"
    ".board-setup-wifi .bars i:nth-child(3){height:75%}"
    ".board-setup-wifi .bars i:nth-child(4){height:100%}"
    ".board-setup-wifi .bars .on{background:#333}"
    ".board-setup-wifi .lock{flex:none;width:2.5em;text-align:right;color:#555}"
    ".board-setup-wifi .missing{flex:none;color:#555}"
    ".board-setup-wifi .field{display:block;margin-top:12px}"
    ".board-setup-wifi .show{display:flex;align-items:center;gap:10px;min-height:44px}"
    ".board-setup-wifi .show input{flex:none;width:20px;height:20px;margin:0}"
    ".board-setup-wifi input:not([type=radio]):not([type=checkbox]),.board-setup-wifi select{display:block;width:100%;box-sizing:border-box;padding:8px;"
    "margin-top:4px;font:inherit}"
    "</style>";

int board_setup_network_bars(int rssi)
{
    return rssi >= -55 ? 4 : rssi >= -65 ? 3 : rssi >= -75 ? 2 : 1;
}

/* The bars of the signal, the lit ones first, with the signal in dBm for a finger held on them and for a reader. */
static bool send_bars(int rssi, board_setup_write_t write, void *ctx)
{
    char      text[96];
    const int lit = board_setup_network_bars(rssi);
    snprintf(text, sizeof(text), "<span class=\"bars\" role=\"img\" title=\"%d dBm\" aria-label=\"%d dBm\">", rssi, rssi);
    if (!board_setup_write_text(write, ctx, text)) return false;
    for (int i = 0; i < 4; ++i)
        if (!board_setup_write_text(write, ctx, i < lit ? "<i class=\"on\"></i>" : "<i></i>")) return false;
    return board_setup_write_text(write, ctx, "</span>");
}

/* A row of the list: the name as the value, its signal, and a lock, or "open" for a network without a password. */
static bool send_choice(const board_setup_network_t *network, bool checked, board_setup_write_t write, void *ctx)
{
    return board_setup_write_text(write, ctx, "<label class=\"net\"><input type=\"radio\" name=\"wifi_ssid\" value=\"") &&
           board_setup_write_escaped(write, ctx, network->ssid) &&
           board_setup_write_text(write, ctx, checked ? "\" checked><span class=\"ssid\">" : "\"><span class=\"ssid\">") &&
           board_setup_write_escaped(write, ctx, network->ssid) && board_setup_write_text(write, ctx, "</span>") &&
           send_bars(network->rssi, write, ctx) &&
           board_setup_write_text(write, ctx, network->open ? "<span class=\"lock\">open</span></label>"
                                                            : "<span class=\"lock\" role=\"img\" aria-label=\"secured\">\xF0\x9F\x94\x92</span></label>");
}

/*
 * The network chosen that the scan has not found: its name, checked, and "not found" in place of the signal; nothing
 * there while the first scan still runs, as nothing has been looked for yet.
 */
static bool send_missing(const char *ssid, bool scanning, board_setup_write_t write, void *ctx)
{
    return board_setup_write_text(write, ctx, "<label class=\"net\"><input type=\"radio\" name=\"wifi_ssid\" value=\"") &&
           board_setup_write_escaped(write, ctx, ssid) && board_setup_write_text(write, ctx, "\" checked><span class=\"ssid\">") &&
           board_setup_write_escaped(write, ctx, ssid) &&
           board_setup_write_text(write, ctx, scanning ? "</span></label>" : "</span><span class=\"missing\">not found</span></label>");
}

bool board_setup_network_send(void *view_, board_setup_write_t write, void *ctx)
{
    const board_setup_network_view_t *view   = view_;
    bool                              listed = false;
    if (!board_setup_write_text(write, ctx, "<fieldset class=\"board-setup-wifi\" id=\"" BOARD_SETUP_NETWORK_ID "\"><legend>Wi-Fi</legend>") ||
        !board_setup_write_text(write, ctx, STYLE))
        return false;
    /* what went wrong stands first, where the page is opened, so it is seen before anything is sent again */
    if (view->problem && (!board_setup_write_text(write, ctx, "<p class=\"problem\" role=\"alert\">") ||
                          !board_setup_write_escaped(write, ctx, view->problem) || !board_setup_write_text(write, ctx, "</p>")))
        return false;
    if (!board_setup_write_text(write, ctx, "<p class=\"again\"><a href=\"/\">Look for networks again</a></p>"))
        return false;
    if (!view->count &&
        !board_setup_write_text(write, ctx, view->scanning ? "<p>Looking for networks\xE2\x80\xA6</p>" : "<p>No networks found.</p>"))
        return false;
    /* the network chosen is checked where it is: in the list, or in a row of its own when the scan has not found it */
    for (size_t i = 0; i < view->count && view->current && !listed; ++i) listed = strcmp(view->current, view->list[i].ssid) == 0;
    if (view->current && *view->current && !listed && !send_missing(view->current, view->scanning, write, ctx)) return false;
    bool checked_one = false;
    for (size_t i = 0; i < view->count; ++i) {
        const bool checked = !checked_one && view->current && strcmp(view->current, view->list[i].ssid) == 0;
        checked_one        = checked_one || checked;
        if (!send_choice(&view->list[i], checked, write, ctx)) return false;
    }
    /* the field comes after the list: a name typed in is the last one sent, and is taken over the one chosen */
    if (!board_setup_write_text(write, ctx,
                                "<label class=\"field\">Other network<input name=\"wifi_ssid\" maxlength=\"32\" autocapitalize=\"none\" "
                                "autocorrect=\"off\" spellcheck=\"false\" value=\"\"></label>"
                                "<label class=\"field\">Password<input type=\"password\" name=\"wifi_password\" maxlength=\"64\" "
                                "autocomplete=\"current-password\"></label>"
                                /* no name: the form never sends it; it only lets the password typed be read */
                                "<label class=\"show\"><input type=\"checkbox\" "
                                "onclick=\"this.form.wifi_password.type=this.checked?'text':'password'\">Show the password</label>"))
        return false;
    return board_setup_write_text(write, ctx, "</fieldset>");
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
