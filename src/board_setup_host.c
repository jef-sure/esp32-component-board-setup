/* The computer: it has its network and its clock, so there is nothing to set up. */
#include "esp_log.h"

#include "board_setup.h"

bool board_setup_start(const board_setup_t *setup)
{
    (void)setup;
    return true;
}

void board_setup_settings(void)
{
    ESP_LOGI("board_setup", "the settings are on the board: nothing to set up on the computer");
}

bool board_setup_connected(void)
{
    return true;
}

bool board_setup_has_time(void)
{
    return true;
}
