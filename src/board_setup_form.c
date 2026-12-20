#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_setup_form_priv.h"

enum { TEXT_MOST = 128 }; /* a text of the program in the page, its end included */

struct board_setup_options {
    const char         *value; /* the one the field has */
    board_setup_write_t write; /* NULL: the value is only looked for */
    void               *ctx;
    bool                found, sent;
};

static char *text_of(const board_setup_field_t *field, const void *values)
{
    return (char *)values + field->offset;
}

static int32_t number_of(const board_setup_field_t *field, const void *values)
{
    int32_t number;
    memcpy(&number, text_of(field, values), sizeof(number));
    return number;
}

static bool flag_of(const board_setup_field_t *field, const void *values)
{
    bool flag;
    memcpy(&flag, text_of(field, values), sizeof(flag));
    return flag;
}

static bool is_text(const board_setup_field_t *field)
{
    return field->kind != BOARD_SETUP_INT && field->kind != BOARD_SETUP_BOOL;
}

/* The text with nothing after its end; false when it does not fit. */
static bool set_text(const board_setup_field_t *field, void *values, const char *text)
{
    const size_t length = strlen(text);
    if (length >= field->size) return false;
    memset(text_of(field, values), 0, field->size);
    memcpy(text_of(field, values), text, length);
    return true;
}

static void set_number(const board_setup_field_t *field, void *values, int32_t number)
{
    memcpy(text_of(field, values), &number, sizeof(number));
}

static void set_flag(const board_setup_field_t *field, void *values, bool flag)
{
    memcpy(text_of(field, values), &flag, sizeof(flag));
}

static void set_start(const board_setup_field_t *field, void *values)
{
    if (is_text(field)) set_text(field, values, field->start_text);
    else if (field->kind == BOARD_SETUP_INT) set_number(field, values, field->start);
    else set_flag(field, values, field->start != 0);
}

static bool in_choices(const board_setup_field_t *field, const char *value)
{
    for (const char *const *choice = field->choices; choice && *choice; ++choice) {
        if (strcmp(*choice, value) == 0) return true;
    }
    return false;
}

static bool in_range(const board_setup_field_t *field, long number)
{
    return number >= field->min && number <= field->max;
}

void board_setup_form_start(const board_setup_form_t *form, void *values)
{
    memset(values, 0, form->size);
    for (size_t i = 0; i < form->field_count; ++i) set_start(&form->fields[i], values);
}

void board_setup_form_tidy(const board_setup_form_t *form, void *values)
{
    for (size_t i = 0; i < form->field_count; ++i) {
        const board_setup_field_t *field = &form->fields[i];
        if (is_text(field)) {
            char  *text = text_of(field, values);
            size_t end  = strnlen(text, field->size - 1);
            memset(text + end, 0, field->size - end);
            /* the options of the program may not be known yet: only a field without them is held to its choices */
            if (field->kind == BOARD_SETUP_CHOICE && !field->options && *text && !in_choices(field, text)) set_start(field, values);
        } else if (field->kind == BOARD_SETUP_INT && !in_range(field, number_of(field, values))) {
            set_start(field, values);
        }
    }
}

bool board_setup_form_equal(const board_setup_form_t *form, const void *a, const void *b)
{
    for (size_t i = 0; i < form->field_count; ++i) {
        const board_setup_field_t *field = &form->fields[i];
        if (is_text(field) ? strcmp(text_of(field, a), text_of(field, b)) != 0 : memcmp(text_of(field, a), text_of(field, b), field->size) != 0) {
            return false;
        }
    }
    return true;
}

const board_setup_field_t *board_setup_form_field(const board_setup_form_t *form, const char *name)
{
    for (size_t i = 0; i < form->field_count; ++i) {
        if (strcmp(form->fields[i].name, name) == 0) return &form->fields[i];
    }
    return NULL;
}

/* what a browser sends */

static int hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + c - 'a';
    if (c >= 'A' && c <= 'F') return 10 + c - 'A';
    return -1;
}

/* A line break is sent as CR LF: it is kept as the LF the page has. */
static void decode(char *text)
{
    char *const start = text;
    char       *to    = text;
    while (*text) {
        if (*text == '%' && hex(text[1]) >= 0 && hex(text[2]) >= 0) {
            *to++ = (char)(hex(text[1]) << 4 | hex(text[2]));
            text += 3;
        } else {
            *to++ = *text == '+' ? ' ' : *text;
            ++text;
        }
    }
    *to = 0;

    to = text = start;
    for (; *text; ++text) {
        if (text[0] != '\r' || text[1] != '\n') *to++ = *text;
    }
    *to = 0;
}

static bool is_allowed(const board_setup_field_t *field, const void *values, const char *value)
{
    if (in_choices(field, value)) return true;
    if (!field->options) return false;
    board_setup_options_t options = {.value = value};
    field->options(&options, values);
    return options.found;
}

bool board_setup_form_set_text(const board_setup_form_t *form, const board_setup_field_t *field, void *values, const char *text)
{
    if (field < form->fields || field >= form->fields + form->field_count || !is_text(field)) return false;
    if (field->kind == BOARD_SETUP_CHOICE && !is_allowed(field, values, text)) return false;
    return set_text(field, values, text);
}

bool board_setup_form_set_int(const board_setup_field_t *field, void *values, int32_t number)
{
    if (field->kind == BOARD_SETUP_BOOL) {
        if (number != 0 && number != 1) return false;
        set_flag(field, values, number != 0);
        return true;
    }
    if (field->kind != BOARD_SETUP_INT || !in_range(field, number)) return false;
    set_number(field, values, number);
    return true;
}

static bool take(const board_setup_form_t *form, const board_setup_field_t *field, void *values, const char *value)
{
    char *end;
    switch (field->kind) {
    case BOARD_SETUP_PASSWORD:
        return !*value || board_setup_form_set_text(form, field, values, value);
    case BOARD_SETUP_TEXT:
    case BOARD_SETUP_CHOICE:
        return board_setup_form_set_text(form, field, values, value);
    case BOARD_SETUP_INT:
        /* a field of numbers left empty has its start value */
        if (!*value) {
            set_start(field, values);
            return true;
        }
        errno             = 0;
        const long number = strtol(value, &end, 10);
        /* a number out of 32 bits is not one of the field */
        return !*end && !errno && number >= INT32_MIN && number <= INT32_MAX && board_setup_form_set_int(field, values, (int32_t)number);
    case BOARD_SETUP_BOOL:
        set_flag(field, values, true);
        return true;
    }
    return false;
}

const board_setup_field_t *board_setup_form_read(const board_setup_form_t *form, void *values, char *body, board_setup_commands_t *commands)
{
    const board_setup_field_t *bad = NULL;
    *commands                      = (board_setup_commands_t){0};
    /* a checkbox not checked is not sent at all */
    for (size_t i = 0; i < form->field_count; ++i) {
        if (form->fields[i].kind == BOARD_SETUP_BOOL) set_flag(&form->fields[i], values, false);
    }
    for (char *next = body; next;) {
        char *name = next;
        next       = strchr(name, '&');
        if (next) *next++ = 0;
        char *value = strchr(name, '=');
        if (!value) continue;
        *value++ = 0;
        decode(name);
        decode(value);
        if (strcmp(name, "cancel") == 0) commands->cancel = true;
        else if (strcmp(name, "clear_wifi") == 0) commands->clear_wifi = true;
        else if (strcmp(name, "clear_all") == 0) commands->clear_all = true;
        /* the network chosen in the list, then the field for another one: a name typed in is taken over the choice */
        else if (strcmp(name, "wifi_ssid") == 0 && (!commands->wifi_ssid || *value)) commands->wifi_ssid = value;
        else if (strcmp(name, "wifi_password") == 0) commands->wifi_password = value;
        const board_setup_field_t *field = board_setup_form_field(form, name);
        if (field && !take(form, field, values, value) && !bad) bad = field;
    }
    return bad;
}

/* the page */

bool board_setup_write_text(board_setup_write_t write, void *ctx, const char *text)
{
    return !*text || write(ctx, text, strlen(text));
}

/* What HTML reads as its own goes as an entity. */
bool board_setup_write_escaped(board_setup_write_t write, void *ctx, const char *text)
{
    while (*text) {
        const size_t plain = strcspn(text, "&<>\"'");
        if (plain && !write(ctx, text, plain)) return false;
        text += plain;
        if (!*text) break;
        const char *entity = *text == '&' ? "&amp;" : *text == '<' ? "&lt;" : *text == '>' ? "&gt;" : *text == '"' ? "&quot;" : "&#39;";
        if (!board_setup_write_text(write, ctx, entity)) return false;
        ++text;
    }
    return true;
}

void board_setup_option(board_setup_options_t *to, const char *value, const char *label)
{
    const bool chosen = strcmp(to->value, value) == 0;
    to->found         = to->found || chosen;
    if (!to->write || !to->sent) return;
    to->sent = board_setup_write_text(to->write, to->ctx, "<option value=\"") && board_setup_write_escaped(to->write, to->ctx, value) &&
               board_setup_write_text(to->write, to->ctx, chosen ? "\" selected>" : "\">") && board_setup_write_escaped(to->write, to->ctx, label) &&
               board_setup_write_text(to->write, to->ctx, "</option>");
}

static bool insert(const board_setup_piece_t *piece, const void *values, board_setup_network_send_t network, void *network_ctx,
                   board_setup_write_t write, void *ctx)
{
    const board_setup_field_t *field = piece->field;
    char                       text[TEXT_MOST] = "";
    bool                       on;
    switch (piece->insert) {
    case BOARD_SETUP_NOTHING:
        return true;
    case BOARD_SETUP_VALUE:
        if (is_text(field)) return board_setup_write_escaped(write, ctx, text_of(field, values));
        snprintf(text, sizeof(text), "%ld", (long)number_of(field, values));
        return board_setup_write_text(write, ctx, text);
    case BOARD_SETUP_CHECKED:
        on = field->kind == BOARD_SETUP_BOOL ? flag_of(field, values) : strcmp(text_of(field, values), piece->choice) == 0;
        return board_setup_write_text(write, ctx, on ? " checked" : "");
    case BOARD_SETUP_SELECTED:
        return board_setup_write_text(write, ctx, strcmp(text_of(field, values), piece->choice) == 0 ? " selected" : "");
    case BOARD_SETUP_OPTIONS: {
        board_setup_options_t options = {.value = text_of(field, values), .write = write, .ctx = ctx, .sent = true};
        field->options(&options, values);
        return options.sent;
    }
    case BOARD_SETUP_TEXT_OF:
        piece->text(text, sizeof(text), values);
        text[sizeof(text) - 1] = 0;
        return board_setup_write_escaped(write, ctx, text);
    case BOARD_SETUP_NETWORK:
        return !network || network(network_ctx, write, ctx);
    }
    return false;
}

bool board_setup_form_send(const board_setup_form_t *form, const void *values, board_setup_network_send_t network, void *network_ctx,
                           board_setup_write_t write, void *ctx)
{
    for (size_t i = 0; i < form->piece_count; ++i) {
        if (!board_setup_write_text(write, ctx, form->pieces[i].html) || !insert(&form->pieces[i], values, network, network_ctx, write, ctx))
            return false;
    }
    return true;
}

/* the record: the name and its end, 't', 'i' or 'b', and the value: a text and its end, 4 bytes, the low first, or 1 */

enum { RECORD_INT = 4, RECORD_BOOL = 1 };

static char mark_of(const board_setup_field_t *field)
{
    return is_text(field) ? 't' : field->kind == BOARD_SETUP_INT ? 'i' : 'b';
}

size_t board_setup_form_record(const board_setup_form_t *form, const void *values, uint8_t *record)
{
    size_t at = 0;
    for (size_t i = 0; i < form->field_count; ++i) {
        const board_setup_field_t *field = &form->fields[i];
        const size_t               name  = strlen(field->name) + 1;
        const size_t value = is_text(field) ? strlen(text_of(field, values)) + 1 : field->kind == BOARD_SETUP_INT ? RECORD_INT : RECORD_BOOL;
        if (record) {
            memcpy(record + at, field->name, name);
            record[at + name] = (uint8_t)mark_of(field);
            uint8_t *to       = record + at + name + 1;
            if (is_text(field)) {
                memcpy(to, text_of(field, values), value);
            } else if (field->kind == BOARD_SETUP_INT) {
                const uint32_t number = (uint32_t)number_of(field, values);
                for (int b = 0; b < RECORD_INT; ++b) to[b] = (uint8_t)(number >> 8 * b);
            } else {
                *to = flag_of(field, values);
            }
        }
        at += name + 1 + value;
    }
    return at;
}

void board_setup_form_unrecord(const board_setup_form_t *form, void *values, const uint8_t *record, size_t size)
{
    board_setup_form_start(form, values);
    for (size_t at = 0; at < size;) {
        const char  *name   = (const char *)record + at;
        const size_t length = strnlen(name, size - at);
        at += length + 1;
        if (at >= size) break;
        const char     mark  = (char)record[at++];
        const uint8_t *value = record + at;
        const size_t   left  = size - at;
        size_t         took  = mark == 'i' ? RECORD_INT : RECORD_BOOL;
        if (mark == 't') took = strnlen((const char *)value, left) + 1;
        else if (mark != 'i' && mark != 'b') break; /* not a record of this component */
        if (took > left) break;
        at += took;
        const board_setup_field_t *field = board_setup_form_field(form, name);
        if (!field || mark_of(field) != mark) continue;
        if (mark == 't') set_text(field, values, (const char *)value);
        else if (mark == 'b') set_flag(field, values, *value != 0);
        else set_number(field, values, (int32_t)(value[0] | value[1] << 8 | value[2] << 16 | (uint32_t)value[3] << 24));
    }
    board_setup_form_tidy(form, values);
}
