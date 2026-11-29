/*
 * The form made of sample.html, driven by test_form.py over its arguments. A record is kept in a file between runs:
 *   page RECORD            the page with the values of the record
 *   post RECORD BODY       the body read; prints the commands, the field refused, and writes the record
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_setup_form_priv.h"
#include "sample.h"

void sample_options_timezones(board_setup_options_t *to, const sample_t *now)
{
    (void)now;
    board_setup_option(to, "Europe/Berlin", "Berlin <DE>");
    board_setup_option(to, "Asia/Tokyo", "Tokyo & more");
}

void sample_text_city(char *out, size_t size, const sample_t *now)
{
    snprintf(out, size, "\"%s\"", now->place);
}

void sample_saved(const sample_t *before, sample_t *after)
{
    if (strcmp(before->place, after->place) != 0) after->timezone[0] = 0;
}

/* kept in a file by the tests instead */
void board_setup_form_get(const board_setup_form_t *form, void *out)
{
    (void)form, (void)out;
}

esp_err_t board_setup_form_put(const board_setup_form_t *form, const void *in)
{
    (void)form, (void)in;
    return 0;
}

static bool out(void *ctx, const char *data, size_t size)
{
    return fwrite(data, 1, size, ctx) == size;
}

int main(int argc, char **argv)
{
    static uint8_t bytes[4096];
    if (argc < 3) return 2;
    FILE        *file = fopen(argv[2], "rb");
    const size_t size = file ? fread(bytes, 1, sizeof(bytes), file) : 0;
    if (file) fclose(file);
    /* the exact size on the heap: a read past the end of the record is seen */
    uint8_t *record = malloc(size ? size : 1);
    memcpy(record, bytes, size);
    sample_t values, updated;
    board_setup_form_unrecord(&sample_form, &values, record, size);
    free(record);
    if (strcmp(argv[1], "page") == 0) return !board_setup_form_send(&sample_form, &values, out, stdout);
    if (strcmp(argv[1], "values") == 0) {
        printf("%s|%s|%s|%d|%d|%d|%d|%s|%s|%s|%s", values.host_name, values.place, values.api_key, values.auto_location, values.night,
               (int)values.brightness, (int)values.shift, values.units, values.face, values.timezone, values.notes);
        return 0;
    }
    if (argc < 4) return 2;
    if (strlen(argv[3]) > sample_form.body_most) {
        printf("too long");
        return 0;
    }
    board_setup_commands_t commands;
    char                  *body    = strdup(argv[3]);
    updated                        = values;
    const board_setup_field_t *bad = board_setup_form_read(&sample_form, &updated, body, &commands);
    free(body);
    if (!bad) {
        sample_form.saved(&values, &updated);
        board_setup_form_tidy(&sample_form, &updated);
        const size_t length = board_setup_form_record(&sample_form, &updated, NULL);
        record              = malloc(length);
        if (board_setup_form_record(&sample_form, &updated, record) != length) return 3;
        file = fopen(argv[2], "wb");
        fwrite(record, 1, length, file);
        fclose(file);
        free(record);
    }
    printf("%s%s%s%s%s", commands.cancel ? "cancel " : "", commands.clear_wifi ? "clear_wifi " : "", commands.clear_all ? "clear_all " : "",
           bad ? "bad " : board_setup_form_equal(&sample_form, &values, &updated) ? "same" : "changed", bad ? bad->name : "");
    return 0;
}
