#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "board_setup.h"
#include "esp_err.h"
#include "sdkconfig.h"

enum { BOARD_SETUP_NAME_SIZE = 30 }; /* "CLOCK-XXYYZZ" and its end: a name of BLE has at most 29 bytes */

/* Logs the call that failed. */
bool board_setup_failed(const char *call, esp_err_t err);
bool board_setup_nvs(void);

/* What the next boot is for: asked by the one before it, and taken once. */
typedef enum {
    BOARD_SETUP_BOOT_PROGRAM = 0,
    BOARD_SETUP_BOOT_SETTINGS, /* the page, or the phone when no network is kept */
    BOARD_SETUP_BOOT_PHONE,    /* another network */
} board_setup_boot_t;
bool               board_setup_boot_ask(board_setup_boot_t boot);
board_setup_boot_t board_setup_boot_take(void);

#if CONFIG_BOARD_SETUP_BLE
/* The network put aside while the phone gives another one; taking it forgets it. */
bool board_setup_aside_put(const void *data, size_t size);
bool board_setup_aside_take(void *data, size_t size);
#endif

void board_setup_form_erase(const board_setup_form_t *form);

/* The form board_setup_start() was given last; NULL: none, or it has not been called. */
const board_setup_form_t *board_setup_started_form(void);

/*
 * Takes a network over BLE as the device name, and returns true once the device has connected with it; false when the
 * setup does not start, or no phone has come in wait_ms (0: without a limit). Wi-Fi is initialized and not started.
 */
bool board_setup_phone(const board_setup_t *setup, const char *name, uint32_t wait_ms);

/* What the portal is for: the first network, or the settings when the network kept is not reached. */
typedef enum {
    BOARD_SETUP_PORTAL_NETWORK,
    BOARD_SETUP_PORTAL_SETTINGS,
} board_setup_portal_t;

/*
 * The access point of the device as the name, its password the proof of possession, with the page of the form and a
 * section to choose the network on it; a browser that joins is sent to the page. Wi-Fi is initialized as a station, and
 * may be started; nothing else connects the station meanwhile. Returns true when the page has given its outcome: a new
 * network connected and kept, the form kept, or a command done, and the device is to restart; false when the portal does
 * not start, or nobody has opened the page in wait_ms (0: without a limit), a network tried let end first. All it has
 * started is stopped before it returns. The proof of possession has 8 to 63 bytes: board_setup_start() has seen to it.
 */
bool board_setup_portal(const board_setup_t *setup, const char *name, board_setup_portal_t why, uint32_t wait_ms);

/* The page of settings, on a network connected; returns when it is done or nobody has come. */
void board_setup_page(const board_setup_t *setup, const char *host_name);

/* Wi-Fi forgets its network. */
void board_setup_forget(void);

/* The text as the modules of a QR code, to give to free(); NULL when it cannot be made. */
uint8_t *board_setup_qr(const char *text);

/* The QR code in the log (CONFIG_BOARD_SETUP_QR_IN_LOG). */
void board_setup_qr_log(const uint8_t *modules);

/* The setup on the screen, then a new state of it. A screen of NULL draws nothing; modules may be NULL. */
void board_setup_screen_draw(dgx_screen_t *screen, const char *title, const uint8_t *modules, const char *state);
void board_setup_screen_state(dgx_screen_t *screen, const char *state);

/* The screen with the QR code of a text, in the log too when it is asked for. */
void board_setup_show(const board_setup_t *setup, const char *title, const char *text, const char *state);
