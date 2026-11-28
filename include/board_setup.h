#pragma once

/*
 * Wi-Fi from a phone and the time from the network, for a program of ESP-IDF.
 *
 * A device that keeps no network takes one over BLE from the application ESP BLE Provisioning: the display shows the
 * QR code for it. Wi-Fi itself keeps the network in NVS; the device restarts with it, so Bluetooth never shares the
 * memory and the radio with the program.
 */
#include <stdbool.h>

#include "dgx_screen.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct board_setup {
    const char *name; /* CLOCK: the device is CLOCK-XXYYZZ over BLE and clock-xxyyzz in the network, by its MAC address */
    const char *pop;  /* the proof of possession, which the QR code carries; no quotes and backslashes in it or the name */
    const char *ntp;  /* the time server, a string that stays; NULL: pool.ntp.org */
    dgx_screen_t *screen; /* shows the setup, its display and touch started; NULL: no display */
} board_setup_t;

/*
 * Starts Wi-Fi. With a network kept, connects in the background, keeps the connection, sets the system clock, and
 * returns. With none, waits for the phone without a limit and restarts the device once it is connected. false when the
 * radio or the setup did not start: the log names the call, and the program goes on without a network. Called once,
 * before the program takes much of the memory. On the computer (the linux target) there is nothing to set up: true.
 */
bool board_setup_start(const board_setup_t *setup);

/* Whether the device is in its network now. */
bool board_setup_connected(void);

/* Whether the system clock has been set from the network. */
bool board_setup_has_time(void);

#ifdef __cplusplus
}
#endif
