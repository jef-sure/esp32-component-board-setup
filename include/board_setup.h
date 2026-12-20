#pragma once

/*
 * Wi-Fi from a phone and the time from the network, for a program of ESP-IDF.
 *
 * A device that keeps no network takes one from a phone, in the way chosen at build time: over BLE from the application
 * ESP BLE Provisioning, or in a browser on an access point of the device, whose page opens by itself. The display shows
 * the QR code for it. Wi-Fi itself keeps the network in NVS; the device restarts with it, so neither Bluetooth nor the
 * access point shares the memory and the radio with the program.
 */
#include <stdbool.h>

#include "board_setup_form.h"
#include "dgx_screen.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct board_setup {
    /* CLOCK, at most 22 bytes: by its MAC address the device is CLOCK-XXYYZZ over BLE and as the access point,
     * clock-xxyyzz in the network */
    const char *name;
    /* the proof of possession, which the QR code carries; over BLE no quotes and backslashes in it or the name; on the
     * access point it is the Wi-Fi password, 8 to 63 bytes of any kind */
    const char *pop;
    const char *ntp;  /* the time server, a string that stays; NULL: pool.ntp.org */
    dgx_screen_t *screen; /* shows the setup, its display and touch started; NULL: no display */
    const board_setup_form_t *form; /* made by board_setup_form() from the page of settings, settings_form; NULL: no page */
    bool without_network; /* with no network kept the program runs without one, until board_setup_settings() */
} board_setup_t;

/*
 * Starts Wi-Fi. With a network kept, connects in the background, keeps the connection, sets the system clock, and
 * returns true. With none, waits without a limit for the phone over BLE or for a browser on the access point, as the
 * build chooses, and restarts the device once it is connected; or, with without_network, returns false at once. false
 * too when the radio or the setup does not start, or on the access point when pop is not of 8 to 63 bytes: the log
 * names the reason, and the program goes on without a network. Called once, before the program takes much of the
 * memory. On the computer (the linux target) there is nothing to set up: true.
 */
bool board_setup_start(const board_setup_t *setup);

/*
 * Restarts into the settings, from a button or a widget of the program: the page of the form in the network, its
 * address on the display as a QR code; board_setup_start() does not return in that boot. When there is no form, no
 * network is kept, or it gives no connection: the setup by the phone over BLE, or the page on the access point with the
 * network to choose. It is a boot of its own, and the next one is the program again. From any task; nothing is done on
 * the computer.
 */
void board_setup_settings(void);

/* Whether the device is in its network now. */
bool board_setup_connected(void);

/* Whether the system clock has been set from the network. */
bool board_setup_has_time(void);

#ifdef __cplusplus
}
#endif
