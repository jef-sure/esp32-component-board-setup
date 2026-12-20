/* A program that starts the setup with the form of the tests, so that it is built as a program would build it. */
#include <stdio.h>
#include <string.h>

#include "board_setup.h"
#include "sample.h"

void sample_options_timezones(board_setup_options_t *to, const sample_t *now)
{
    (void)now;
    board_setup_option(to, "CET-1CEST,M3.5.0,M10.5.0/3", "Berlin");
}

void sample_text_city(char *out, size_t size, const sample_t *now)
{
    snprintf(out, size, "%s", now->place);
}

void sample_saved(const sample_t *before, sample_t *after)
{
    (void)before;
    (void)after;
}

void app_main(void)
{
    const board_setup_t setup = {.name = "BUILD", .pop = "board-setup", .form = &sample_form};
    if (board_setup_start(&setup)) printf("the network is set up\n");
}
