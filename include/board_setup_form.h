#pragma once

/*
 * What board_setup_form() of CMake makes from the HTML page of a program: the fields of its form and the page in pieces.
 * A program includes the header made beside it, settings.h from settings.html, which includes this one.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The options of a <select data-options="...">: the function of the program calls board_setup_option() for each. */
typedef struct board_setup_options board_setup_options_t;
void                               board_setup_option(board_setup_options_t *to, const char *value, const char *label);

/* The rest is for the code made from the page. */

typedef enum {
    BOARD_SETUP_TEXT,
    BOARD_SETUP_PASSWORD, /* a text the page never shows; an empty one sent leaves it as it is */
    BOARD_SETUP_CHOICE,   /* a text out of a list */
    BOARD_SETUP_INT,
    BOARD_SETUP_BOOL,
} board_setup_kind_t;

typedef struct board_setup_field {
    const char        *name;
    board_setup_kind_t kind;
    size_t             offset, size;   /* in the structure; the size of a text counts its end */
    int32_t            min, max, start; /* of an INT; start of a BOOL too */
    const char        *start_text;
    const char *const *choices; /* of a CHOICE, ended by NULL */
    void (*options)(board_setup_options_t *to, const void *now); /* and more of them, from the program */
} board_setup_field_t;

typedef enum {
    BOARD_SETUP_NOTHING,
    BOARD_SETUP_VALUE,    /* the value as text */
    BOARD_SETUP_CHECKED,  /* " checked" when the field is true or has the choice */
    BOARD_SETUP_SELECTED, /* " selected" when the field has the choice */
    BOARD_SETUP_OPTIONS,  /* the options of the program */
    BOARD_SETUP_TEXT_OF,  /* a text of the program */
    BOARD_SETUP_NETWORK,  /* the section of the network, when the page is sent with one: right after the tag of the form */
} board_setup_insert_t;

/* A piece of the page, then what is inserted after it. */
typedef struct board_setup_piece {
    const char                *html;
    board_setup_insert_t       insert;
    const board_setup_field_t *field;
    const char                *choice;
    void (*text)(char *out, size_t size, const void *now);
} board_setup_piece_t;

typedef struct board_setup_form {
    const char                *name; /* the key it is kept under */
    const board_setup_field_t *fields;
    size_t                     field_count;
    const board_setup_piece_t *pieces;
    size_t                     piece_count;
    size_t                     size;      /* of the structure */
    size_t                     body_most; /* the longest form a browser may send */
    void (*saved)(const void *before, void *after);
    void *kept; /* the structure as it is kept now */
    bool *read; /* kept is read */
} board_setup_form_t;

void      board_setup_form_get(const board_setup_form_t *form, void *out);
esp_err_t board_setup_form_put(const board_setup_form_t *form, const void *in);

#ifdef __cplusplus
}
#endif
