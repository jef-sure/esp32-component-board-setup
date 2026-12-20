/* The functions the page of the tests asks the program for, in the component that has the page. */
#include <stdio.h>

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
