#pragma once

#include <stddef.h>
#include <stdint.h>

#include "board_setup.h"

enum { BOARD_SETUP_NAME_SIZE = 30 }; /* "CLOCK-XXYYZZ" and its end: a name of BLE has at most 29 bytes */

/*
 * Takes a network over BLE as the device name, and returns true once the device has connected with it. Wi-Fi is
 * initialized and not started.
 */
bool board_setup_phone(const board_setup_t *setup, const char *name);

/* The text as the modules of a QR code, to give to free(); NULL when it cannot be made. */
uint8_t *board_setup_qr(const char *text);

/* The QR code in the log (CONFIG_BOARD_SETUP_QR_IN_LOG). */
void board_setup_qr_log(const uint8_t *modules);

/* The setup on the screen, then a new state of it. A screen of NULL draws nothing; modules may be NULL. */
void board_setup_screen_draw(dgx_screen_t *screen, const char *title, const uint8_t *modules, const char *state);
void board_setup_screen_state(dgx_screen_t *screen, const char *state);
