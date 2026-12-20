#pragma once

/* The texts of the access point without ESP-IDF: the DNS answer, the Wi-Fi QR code, the section of the network. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "board_setup_form_priv.h"

/*
 * The answer to a DNS query that has one question with a name that is not compressed: an A question of class IN is
 * answered with the address (as it lies in memory, network order), any other with no answer. Returns the bytes of the
 * answer, or 0 when the query is not to be answered.
 */
size_t board_setup_dns_answer(const uint8_t *query, size_t length, uint32_t address, uint8_t *answer, size_t size);

/* The text of a QR code that joins a phone to the network; false: it does not fit in the size. */
bool board_setup_wifi_qr(char *out, size_t size, const char *ssid, const char *password);

typedef struct {
    char   ssid[33]; /* the name, ended with NUL */
    int8_t rssi;
    bool   open;
} board_setup_network_t;

/*
 * Takes out the empty names, those that are not valid UTF-8 (a browser would change their bytes, so the list cannot send them
 * back; such a network can still be typed in by hand) and repeats, the strongest signal of a name stays, strongest first; returns the new count.
 */
size_t board_setup_networks_tidy(board_setup_network_t *list, size_t count);

typedef struct {
    const board_setup_network_t *list;
    size_t                       count;
    const char                  *current; /* the network chosen, checked in the list or else in a row of its own; or NULL */
    const char                  *problem; /* what went wrong the last time, or NULL */
    bool                         scanning; /* the first scan still runs: an empty list is not yet "No networks found." */
} board_setup_network_view_t;

/* The bars of a signal of so many dBm, 1 to 4, as the network section shows them. */
int board_setup_network_bars(int rssi);

/* The id of the network section: a page with a problem is opened at "/#" BOARD_SETUP_NETWORK_ID. */
#define BOARD_SETUP_NETWORK_ID "board-setup-wifi"

/*
 * The section of the network of the page, for board_setup_network_send_t; the view is a board_setup_network_view_t. The
 * networks are a choice of wifi_ssid, then a field of it for one not in the list: of the two, the browser sends the field last.
 * The network chosen that the scan has not found is a row of its own, checked, above the list, so the field stays empty
 * and a network chosen in the list is not overridden by it.
 * The section is a fieldset of the class board-setup-wifi with a style of its own, each rule under that class; a problem
 * stands first in it, in a paragraph of the class problem with the role alert.
 */
bool board_setup_network_send(void *view, board_setup_write_t write, void *ctx);

/*
 * Whether the network sent leaves the one kept as it is: no name given, or the name kept and no password, so the form is
 * kept at once and nothing is tried. Another name with no password is tried as an open network.
 */
bool board_setup_network_unchanged(const char *current, const char *ssid, const char *password);

typedef enum {
    BOARD_SETUP_NETWORK_TRY,  /* the network sent is tried */
    BOARD_SETUP_NETWORK_KEEP, /* the network kept stays, the form is kept at once */
    BOARD_SETUP_NETWORK_NONE, /* no network is kept and none is chosen: the page is shown again */
} board_setup_network_choice_t;

/* What a form sent does with the network; current is the one kept, empty or NULL when there is none. */
board_setup_network_choice_t board_setup_network_choice(const char *current, const char *ssid, const char *password);
