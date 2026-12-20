/*
 * Starts the setup with the form of the tests and runs test.tcl, which checks the commands board_setup; with
 * BOARD_SETUP_NO_FORM=1 in the environment starts it without a form and runs no_form.tcl. Exits with 1 when a check fails.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_setup.h"
#include "dgx_assets.h"
#include "dgx_tcl.h"
#include "dgx_tcl_freertos.h"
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

static bool failed;

static void error(void *arg, const char *message, const char *file, int line, const char *info)
{
    (void)arg;
    (void)message;
    fprintf(stderr, "%s:%d: %s\n", file, line, info);
    failed = true;
}

void app_main(void)
{
    static dgx_tcl_memory_t memory = DGX_TCL_MEMORY_HEAP(64 * 1024);
    static dgx_tcl_t        tcl;
    static dgx_tcl_unit_t   test;

    const char         *no_form = getenv("BOARD_SETUP_NO_FORM");
    const bool          without = no_form && strcmp(no_form, "1") == 0;
    const board_setup_t setup   = {.name = "TCL", .pop = "board-setup", .form = without ? NULL : &sample_form};
    if (!board_setup_start(&setup)) exit(1);
    dgx_tcl_config_t config = dgx_tcl_config_default(&memory);
    config.error            = error;
    if (dgx_tcl_init(&tcl, &config) != DGX_TCL_OK || dgx_tcl_load(&tcl, without ? dgx_asset_no_form : dgx_asset_test,
                                                                 without ? dgx_asset_no_form_size : dgx_asset_test_size, &test) != DGX_TCL_OK
        || dgx_tcl_start(&tcl, &test, 0) != DGX_TCL_OK)
        exit(1);
    /* the script waits for nothing: it has run when no context is ready */
    while (dgx_tcl_step(&tcl, 0, 1000) == 0) {
    }
    fflush(stdout);
    exit(failed ? 1 : 0);
}
