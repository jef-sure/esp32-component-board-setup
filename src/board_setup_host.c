/* The computer: it has its network and its clock, so there is nothing to set up. */
#include "esp_log.h"

#include "board_setup.h"
#include "board_setup_priv.h"

/* read by the commands of Tcl in a task of their own */
static const board_setup_form_t *volatile started_form;

bool board_setup_start(const board_setup_t *setup)
{
    started_form = setup ? setup->form : NULL;
    return true;
}

const board_setup_form_t *board_setup_started_form(void)
{
    return started_form;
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
