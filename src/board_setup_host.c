/* The computer: it has its network and its clock, so there is nothing to set up. */
#include "board_setup.h"

bool board_setup_start(const board_setup_t *setup)
{
    (void)setup;
    return true;
}

bool board_setup_connected(void)
{
    return true;
}

bool board_setup_has_time(void)
{
    return true;
}
