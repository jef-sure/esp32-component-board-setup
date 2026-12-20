/*
 * The texts of the portal, driven by test_portal.py over its arguments:
 *   dns HEX ADDRESS_HEX     the answer to the query, in hex; "none" when there is no answer
 *   dns-small HEX SIZE      the answer in a buffer of exactly SIZE bytes, as dns prints it
 *   fuzz SEED COUNT         answers to random buffers; prints how many were given, or "bad" for one not well formed
 *   qr SSID PASSWORD        the Wi-Fi QR text, or "none" when it does not fit
 *   qr-small SIZE           the QR text of "a" and "b" in a buffer of SIZE; prints the result or "none"
 *   tidy NAME:RSSI[:open]...  the list made tidy, as NAME:RSSI:open|closed lines
 *   send CURRENT PROBLEM NAME:RSSI[:open]...  the network section ("-" for no current or problem)
 *   send-scanning CURRENT PROBLEM NAME:RSSI[:open]...  the same while the first scan still runs
 *   unchanged CURRENT SSID PASSWORD  whether the network sent is the one kept: "true" or "false" ("-" for NULL)
 *   choice CURRENT SSID PASSWORD     what the form does with the network: "try", "keep" or "none" ("-" for NULL)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_setup_portal_text.h"

static bool to_stdout(void *ctx, const char *data, size_t size)
{
    (void)ctx;
    return fwrite(data, 1, size, stdout) == size;
}

static size_t parse_hex(const char *text, uint8_t *out, size_t size)
{
    size_t n = 0;
    for (; text[0] && text[1] && n < size; text += 2) {
        char pair[3] = {text[0], text[1], 0};
        out[n++]     = (uint8_t)strtoul(pair, NULL, 16);
    }
    return n;
}

/* The end of the question, read here apart from the code under test; 0 when the query has none to read. */
static size_t question_end(const uint8_t *query, size_t length)
{
    size_t at = 12;
    while (at < length && query[at] && query[at] < 64) at += 1 + query[at];
    return at < length && !query[at] && at + 5 <= length ? at + 5 : 0;
}

/* An answer as a client reads it: the id of the query, a response, one question and no more than one record. */
static bool well_formed(const uint8_t *query, size_t length, const uint8_t *answer, size_t size)
{
    const size_t end = question_end(query, length);
    if (!end || size < 12 || memcmp(answer, query, 2) != 0 || !(answer[2] & 0x80)) return false;
    const unsigned count = (unsigned)answer[6] << 8 | answer[7];
    if (answer[4] != 0 || answer[5] != 1 || count > 1) return false;
    return size == end + (count ? 16 : 0);
}

static size_t parse_networks(int count, char **args, board_setup_network_t *list)
{
    size_t n = 0;
    for (int i = 0; i < count; ++i) {
        char *rssi = strrchr(args[i], ':');
        bool open  = false;
        if (rssi && strcmp(rssi, ":open") == 0) {
            *rssi = 0;
            open  = true;
            rssi  = strrchr(args[i], ':');
        }
        if (!rssi) continue;
        *rssi = 0;
        snprintf(list[n].ssid, sizeof list[n].ssid, "%s", args[i]);
        list[n].rssi = (int8_t)atoi(rssi + 1);
        list[n].open = open;
        ++n;
    }
    return n;
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    if (strcmp(argv[1], "dns") == 0 && argc == 4) {
        uint8_t query[512], answer[512];
        const size_t length = parse_hex(argv[2], query, sizeof query);
        const size_t n      = board_setup_dns_answer(query, length, (uint32_t)strtoul(argv[3], NULL, 16), answer, sizeof answer);
        if (!n) return puts("none"), 0;
        for (size_t i = 0; i < n; ++i) printf("%02x", answer[i]);
        puts("");
    } else if (strcmp(argv[1], "dns-small") == 0 && argc == 4) {
        uint8_t      query[512];
        const size_t length = parse_hex(argv[2], query, sizeof query), size = (size_t)atoi(argv[3]);
        /* the buffer is as large as asked, so the sanitizer sees a byte written beyond it */
        uint8_t     *answer = malloc(size ? size : 1);
        const size_t n      = board_setup_dns_answer(query, length, 0x0104a8c0, answer, size);
        if (!n) puts("none");
        for (size_t i = 0; i < n; ++i) printf("%02x", answer[i]);
        if (n) puts("");
        free(answer);
    } else if (strcmp(argv[1], "fuzz") == 0 && argc == 4) {
        srand((unsigned)atoi(argv[2]));
        size_t given = 0;
        for (int i = 0; i < atoi(argv[3]); ++i) {
            uint8_t query[300], answer[512];
            const size_t length = (size_t)rand() % 301;
            for (size_t j = 0; j < length; ++j) query[j] = (uint8_t)rand();
            /* a plausible header and name make the questions get read */
            if (length >= 12 + 9 && (i & 1)) {
                static const uint8_t question[] = {3, 'a', 'b', 'c', 0, 0, 1, 0, 1};
                query[2] &= 0x07;
                query[4] = 0, query[5] = 1;
                memcpy(query + 12, question, sizeof question);
                query[12 + 4 + 1 + (unsigned)(rand() & 1)] = (uint8_t)(rand() & 0x1f);
                if (i & 2) query[12] = (uint8_t)rand();
            }
            const size_t n = board_setup_dns_answer(query, length, 0x0104a8c0, answer, sizeof answer);
            if (n && !well_formed(query, length, answer, n)) return puts("bad"), 1;
            given += n != 0;
        }
        printf("%zu\n", given);
    } else if (strcmp(argv[1], "qr") == 0 && argc == 4) {
        char out[256];
        puts(board_setup_wifi_qr(out, sizeof out, argv[2], argv[3]) ? out : "none");
    } else if (strcmp(argv[1], "qr-small") == 0 && argc == 3) {
        char out[64];
        puts(board_setup_wifi_qr(out, (size_t)atoi(argv[2]), "a", "b") ? out : "none");
    } else if (strcmp(argv[1], "tidy") == 0) {
        board_setup_network_t list[32];
        const size_t count = board_setup_networks_tidy(list, parse_networks(argc - 2, argv + 2, list));
        for (size_t i = 0; i < count; ++i) printf("%s:%d:%s\n", list[i].ssid, list[i].rssi, list[i].open ? "open" : "closed");
    } else if ((strcmp(argv[1], "send") == 0 || strcmp(argv[1], "send-scanning") == 0) && argc >= 4) {
        board_setup_network_t list[32];
        board_setup_network_view_t view = {
            .list    = list,
            .count   = parse_networks(argc - 4, argv + 4, list),
            .current = strcmp(argv[2], "-") ? argv[2] : NULL,
            .problem = strcmp(argv[3], "-") ? argv[3] : NULL,
            .scanning = strcmp(argv[1], "send-scanning") == 0,
        };
        return board_setup_network_send(&view, to_stdout, NULL) ? 0 : 1;
    } else if (strcmp(argv[1], "unchanged") == 0 && argc == 5) {
        const char *ssid = strcmp(argv[3], "-") ? argv[3] : NULL, *password = strcmp(argv[4], "-") ? argv[4] : NULL;
        puts(board_setup_network_unchanged(argv[2], ssid, password) ? "true" : "false");
    } else if (strcmp(argv[1], "choice") == 0 && argc == 5) {
        const char *current = strcmp(argv[2], "-") ? argv[2] : NULL, *ssid = strcmp(argv[3], "-") ? argv[3] : NULL,
                   *password = strcmp(argv[4], "-") ? argv[4] : NULL;
        static const char *const names[] = {[BOARD_SETUP_NETWORK_TRY] = "try", [BOARD_SETUP_NETWORK_KEEP] = "keep", [BOARD_SETUP_NETWORK_NONE] = "none"};
        puts(names[board_setup_network_choice(current, ssid, password)]);
    } else {
        return 2;
    }
    return 0;
}
