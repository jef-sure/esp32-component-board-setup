#include <stdio.h>
#include <stdlib.h>

#include "esp_log.h"
#include "sdkconfig.h"

#include "board_setup_priv.h"
#include "qrcodegen/qrcodegen.h"

static const char *TAG = "board_setup";

enum {
    VERSION_MOST = 10
}; /* 271 bytes at the lowest correction */

uint8_t *board_setup_qr(const char *text)
{
    const size_t length  = qrcodegen_BUFFER_LEN_FOR_VERSION(VERSION_MOST);
    uint8_t     *modules = malloc(length), *work = malloc(length);
    const bool   made = modules && work &&
                      qrcodegen_encodeText(text, work, modules, qrcodegen_Ecc_LOW, qrcodegen_VERSION_MIN, VERSION_MOST, qrcodegen_Mask_AUTO, true);
    if (!made) {
        ESP_LOGE(TAG, "no QR code: no memory, or the text is too long");
        free(modules);
        modules = NULL;
    }
    free(work);
    return modules;
}

#if CONFIG_BOARD_SETUP_QR_IN_LOG

enum {
    QUIET = 4
}; /* the white modules around the code, as the standard asks */

#define BLACK_ON_WHITE "\033[30;107m"
#define COLORS_BACK    "\033[0m"

void board_setup_qr_log(const uint8_t *modules)
{
    /* two rows of modules a line, by the half blocks of Unicode: the upper module, then the lower one */
    static const char *const half[2][2] = {
        {" ", "▄"},
        {"▀", "█"}
    };

    const int end = qrcodegen_getSize(modules) + QUIET;
    /* a module outside the code is white */
    for (int y = -QUIET; y < end; y += 2) {
        printf(BLACK_ON_WHITE);
        for (int x = -QUIET; x < end; ++x) {
            printf("%s", half[qrcodegen_getModule(modules, x, y)][qrcodegen_getModule(modules, x, y + 1)]);
        }
        printf(COLORS_BACK "\n");
    }
}

#endif

void board_setup_show(const board_setup_t *setup, const char *title, const char *text, const char *state)
{
    uint8_t *modules = board_setup_qr(text);
    board_setup_screen_draw(setup->screen, title, modules, state);
#if CONFIG_BOARD_SETUP_QR_IN_LOG
    if (modules) board_setup_qr_log(modules);
#endif
    free(modules);
}
