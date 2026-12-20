#pragma once

/* The form without ESP-IDF: read from what a browser sends, sent as the page, kept as a record. */
#include "board_setup_form.h"

/* Takes a part of the page; false: no more of it can be sent. */
typedef bool (*board_setup_write_t)(void *ctx, const char *data, size_t size);

typedef struct board_setup_commands {
    bool        cancel, clear_wifi, clear_all;
    /* decoded, in the body; NULL when the body has not the field; of several wifi_ssid the last one not empty */
    const char *wifi_ssid, *wifi_password;
} board_setup_commands_t;

void board_setup_form_start(const board_setup_form_t *form, void *values);

/* The texts end, and nothing is after their ends; a number or a choice that is not allowed takes its start value. */
void board_setup_form_tidy(const board_setup_form_t *form, void *values);

bool board_setup_form_equal(const board_setup_form_t *form, const void *a, const void *b);

const board_setup_field_t *board_setup_form_field(const board_setup_form_t *form, const char *name);

/* The body of a POST, taken apart in place, into the values. The field that cannot be taken, or NULL. */
const board_setup_field_t *board_setup_form_read(const board_setup_form_t *form, void *values, char *body, board_setup_commands_t *commands);

/* Sends the text as it is; an empty one is not sent. False: no more can be sent. */
bool board_setup_write_text(board_setup_write_t write, void *ctx, const char *text);

/* Sends the text with what HTML reads as its own as entities; false: no more can be sent. */
bool board_setup_write_escaped(board_setup_write_t write, void *ctx, const char *text);

/* Sends the section of the network of the portal; false: no more of the page can be sent. */
typedef bool (*board_setup_network_send_t)(void *network, board_setup_write_t write, void *ctx);

/* The page; a network of NULL leaves the place of its section empty. */
bool board_setup_form_send(const board_setup_form_t *form, const void *values, board_setup_network_send_t network, void *network_ctx,
                           board_setup_write_t write, void *ctx);

/* A value put in as the page would take it; false: it is not allowed, and the values are as they were. */
bool board_setup_form_set_text(const board_setup_form_t *form, const board_setup_field_t *field, void *values, const char *text);
bool board_setup_form_set_int(const board_setup_field_t *field, void *values, int32_t number);

/*
 * The record: each field by its name, so the form may gain, lose and reorder its fields. Returns the bytes it takes; with
 * a record of NULL only counts them.
 */
size_t board_setup_form_record(const board_setup_form_t *form, const void *values, uint8_t *record);

/* The values from a record; a field it has not, or of another kind or not fitting, has its start value. */
void board_setup_form_unrecord(const board_setup_form_t *form, void *values, const uint8_t *record, size_t size);
