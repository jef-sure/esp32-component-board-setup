/*
 * A program that starts the setup with the form of the tests, so that it is built as a program would build it. The
 * page is made in the component settings; its header comes from there.
 */
#include <stdio.h>

#include "board_setup.h"
#include "sample.h"

void app_main(void)
{
    sample_t values;
    sample_get(&values);
    printf("brightness %ld\n", (long)values.brightness);
    const board_setup_t setup = {.name = "BUILD", .pop = "board-setup", .form = &sample_form};
    if (board_setup_start(&setup)) printf("the network is set up\n");
}
