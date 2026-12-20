/* The commands board_setup of Tcl: the network, the clock, the page of settings, and the form as a dictionary. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_setup_form_priv.h"
#include "board_setup_priv.h"
#include "board_setup_tcl.h"

#define NUMBER_MOST 11 /* "-2147483648" */

static dgx_tcl_status_t no_form(dgx_tcl_call_t *call)
{
    return dgx_tcl_error(call, DGX_TCL_LIT("no form: board_setup_start() was given none"));
}

dgx_tcl_status_t board_setup_tcl_connected(dgx_tcl_call_t *call)
{
    return dgx_tcl_return_bool(call, board_setup_connected());
}

dgx_tcl_status_t board_setup_tcl_has_time(dgx_tcl_call_t *call)
{
    return dgx_tcl_return_bool(call, board_setup_has_time());
}

dgx_tcl_status_t board_setup_tcl_settings(dgx_tcl_call_t *call)
{
    (void)call;
    board_setup_settings();
    return DGX_TCL_OK;
}

/*
 * The text as an element of a Tcl list, each character a list or a script reads as its own after a backslash; the
 * empty text is {}. Returns the bytes it takes; with an out of NULL only counts them.
 */
static size_t element(const char *text, char *out)
{
    size_t n = 0;
    if (!*text) {
        if (out) memcpy(out, "{}", 2);
        return 2;
    }
    for (; *text; ++text) {
        char letter = *text;
        switch (*text) {
        case '\n':
            letter = 'n';
            break;
        case '\t':
            letter = 't';
            break;
        case '\r':
            letter = 'r';
            break;
        case '\v':
            letter = 'v';
            break;
        case '\f':
            letter = 'f';
            break;
        case ' ':
        case '{':
        case '}':
        case '[':
        case ']':
        case '$':
        case ';':
        case '"':
        case '\\':
            break;
        default:
            if (out) out[n] = *text;
            ++n;
            continue;
        }
        if (out) out[n] = '\\', out[n + 1] = letter;
        n += 2;
    }
    return n;
}

/* The values as the list "name value ...", in the order of the fields; returns its length, with an out of NULL only
 * counts it. */
static size_t dictionary(const board_setup_form_t *form, const void *values, char *out)
{
    size_t n = 0;
    for (size_t i = 0; i < form->field_count; ++i) {
        const board_setup_field_t *field = &form->fields[i];
        const char                *at    = (const char *)values + field->offset;
        if (i) {
            if (out) out[n] = ' ';
            ++n;
        }
        n += element(field->name, out ? out + n : NULL);
        if (out) out[n] = ' ';
        ++n;
        char number[NUMBER_MOST + 1];
        switch (field->kind) {
        case BOARD_SETUP_INT: {
            int32_t value;
            memcpy(&value, at, sizeof(value));
            snprintf(number, sizeof(number), "%ld", (long)value);
            n += element(number, out ? out + n : NULL);
            break;
        }
        case BOARD_SETUP_BOOL: {
            bool flag;
            memcpy(&flag, at, sizeof(flag));
            if (out) out[n] = flag ? '1' : '0';
            ++n;
            break;
        }
        default:
            n += element(at, out ? out + n : NULL);
            break;
        }
    }
    return n;
}

dgx_tcl_status_t board_setup_tcl_get(dgx_tcl_call_t *call)
{
    const board_setup_form_t *form = board_setup_started_form();
    if (!form) return no_form(call);
    void *values = malloc(form->size);
    if (!values) return dgx_tcl_error(call, DGX_TCL_LIT("out of memory"));
    board_setup_form_get(form, values);
    const size_t     length = dictionary(form, values, NULL);
    char            *text   = malloc(length + 1);
    dgx_tcl_status_t status = DGX_TCL_ERROR;
    if (text) {
        dictionary(form, values, text);
        text[length] = 0;
        status       = dgx_tcl_return_str(call, text, length);
    } else {
        dgx_tcl_error(call, DGX_TCL_LIT("out of memory"));
    }
    free(text);
    free(values);
    return status;
}

/* One name and its value put into the values; an error of the command when either is not taken. */
static dgx_tcl_status_t put_one(dgx_tcl_call_t *call, const board_setup_form_t *form, void *values, dgx_tcl_list_t list, size_t i)
{
    dgx_tcl_str_t name;
    if (dgx_tcl_value_str(call, dgx_tcl_list_item(list, i), &name) != DGX_TCL_OK) return DGX_TCL_ERROR;
    const board_setup_field_t *field = strlen(name.text) == name.len ? board_setup_form_field(form, name.text) : NULL;
    if (!field) return dgx_tcl_errorf(call, "no field \"%.*s\" in the form", (int)name.len, name.text);
    bool taken;
    switch (field->kind) {
    case BOARD_SETUP_INT: {
        int32_t number;
        /* not a number of 32 bits: refused as a number out of range is */
        taken = dgx_tcl_list_int(call, list, i + 1, &number) == DGX_TCL_OK && board_setup_form_set_int(field, values, number);
        break;
    }
    case BOARD_SETUP_BOOL: {
        bool flag;
        taken = dgx_tcl_list_bool(call, list, i + 1, &flag) == DGX_TCL_OK && board_setup_form_set_int(field, values, flag);
        break;
    }
    default: {
        dgx_tcl_str_t text;
        if (dgx_tcl_value_str(call, dgx_tcl_list_item(list, i + 1), &text) != DGX_TCL_OK) return DGX_TCL_ERROR;
        /* a NUL inside would cut the text short */
        taken = strlen(text.text) == text.len && board_setup_form_set_text(form, field, values, text.text);
        break;
    }
    }
    if (!taken) return dgx_tcl_errorf(call, "the value of \"%s\" is not allowed", field->name);
    return DGX_TCL_OK;
}

/* As the program's settings_put(): the fields named take their values, all of them or none. */
dgx_tcl_status_t board_setup_tcl_put(dgx_tcl_call_t *call, dgx_tcl_value_t values)
{
    const board_setup_form_t *form = board_setup_started_form();
    if (!form) return no_form(call);
    dgx_tcl_list_t list;
    if (dgx_tcl_value_list(call, values, &list) != DGX_TCL_OK) return DGX_TCL_ERROR;
    const size_t count = dgx_tcl_list_count(list);
    if (count % 2) return dgx_tcl_error(call, DGX_TCL_LIT("put takes a dictionary of the form's fields"));
    /* a copy takes the values, and is kept only when it has taken them all */
    void *copy = malloc(form->size);
    if (!copy) return dgx_tcl_error(call, DGX_TCL_LIT("out of memory"));
    board_setup_form_get(form, copy);
    dgx_tcl_status_t status = DGX_TCL_OK;
    for (size_t i = 0; i < count && status == DGX_TCL_OK; i += 2)
        status = put_one(call, form, copy, list, i);
    if (status == DGX_TCL_OK) {
        const esp_err_t err = board_setup_form_put(form, copy);
        if (err != ESP_OK) status = dgx_tcl_error_code(call, "the settings are not kept", "ESP_ERR", esp_err_to_name(err), err);
    }
    free(copy);
    return status;
}
