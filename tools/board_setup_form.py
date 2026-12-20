#!/usr/bin/env python3
"""
The HTML page of settings made C: board_setup_form.py PAGE.html OUT_DIR NAME writes NAME.c and NAME.h.

The fields of the one form of the page are the fields of the structure NAME_t, in their order. The page is cut at what
depends on their values. The rules are in README.md of the component; a page that breaks one is an error, with its line.
"""

import html
import re
import sys
from html.parser import HTMLParser
from pathlib import Path

COMMANDS = ("cancel", "clear_wifi", "clear_all")
# names the form of the page may not have: the commands, and the network section of the portal
NETWORK = ("wifi_ssid", "wifi_password")
RESERVED = COMMANDS + NETWORK
TEXTS = ("text", "email", "url", "tel", "search")
BUTTONS = ("submit", "button", "reset", "image", "hidden")
RAW = ("script", "style", "pre", "textarea")  # what is inside stays as it is
OPTIONS_SIZE = 64  # of a field whose options come from the program
LABEL_MOST = 32  # the bytes of the label a browser sends for a submit input without a value
KEY_MOST = 15  # of a key of NVS
BODY_WARNS = 2048
INT_MIN, INT_MAX = -(2**31), 2**31 - 1
KEYWORDS = set(
    "auto break case char const continue default do double else enum extern float for goto if inline int long register "
    "restrict return short signed sizeof static struct switch typedef union unsigned void volatile while bool true false "
    "nullptr constexpr thread_local alignas alignof typeof static_assert class delete new private protected public this "
    "template operator namespace friend virtual try catch throw using explicit mutable export and or not xor".split()
)


class PageError(Exception):
    pass


class Field:
    def __init__(self, name, kind, line):
        self.name, self.kind, self.line = name, kind, line
        self.size, self.min, self.max, self.start = 0, 0, 0, 0
        self.text, self.choices, self.options, self.chosen = "", [], None, False


class Page(HTMLParser):
    def __init__(self):
        super().__init__(convert_charrefs=False)
        self.fields, self.pieces, self.html = [], [], ""
        self.texts = []  # of the program: data-placeholder
        self.raw = []  # the open elements of RAW
        self.forms, self.in_form, self.saved = 0, False, False
        self.select = self.area = None
        self.ids = set()
        self.sent = []  # (name, value) of the hidden inputs and the buttons with a name: not fields, but in the body

    def fail(self, text):
        raise PageError(f"{self.getpos()[0]}: {text}")

    # the page in pieces

    def put(self, text):
        if self.area is None:
            self.html += text

    def cut(self, insert, field=None, choice=None, text=None):
        self.pieces.append((self.html, insert, field, choice, text))
        self.html = ""

    def tag(self, name, attrs, without, inserts=(), closed=False):
        """A start tag written again: without some attributes, with inserts in their place."""
        self.put("<" + name)
        for key, value in attrs:
            if key not in without:
                self.put(f" {key}" if value is None else f' {key}="{html.escape(value)}"')
        for before, after, args in inserts:
            self.put(before)
            self.cut(*args)
            self.put(after)
        self.put("/>" if closed else ">")

    # fields

    def field(self, attrs, kind):
        name = attrs.get("name")
        if not name:
            self.fail("a field of the form without a name")
        if not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", name) or name in KEYWORDS:
            self.fail(f'"{name}" is not a name of C')
        if name in COMMANDS:
            self.fail(f'"{name}" is a command: a button or a checkbox')
        if name in RESERVED:
            self.fail(f'"{name}" is a reserved name: the network section of the page has it')
        if any(f.name == name for f in self.fields):
            self.fail(f'two fields "{name}"')
        field = Field(name, kind, self.getpos()[0])
        self.fields.append(field)
        return field

    def number(self, attrs, key, default):
        text = attrs.get(key)
        if text is None or text == "":
            return default
        if not re.fullmatch(r"[+-]?[0-9]+", text.strip()) or not INT_MIN <= int(text) <= INT_MAX:
            self.fail(f'{key}="{text}" is not a whole number of 32 bits')
        return int(text)

    def text_size(self, attrs, field):
        most = self.number(attrs, "data-bytes", None)
        if most is None:
            most = self.number(attrs, "maxlength", None)
        if most is None or most < 1:
            self.fail(f'"{field.name}" needs maxlength, the size of its text')
        field.size = most + 1

    def start_text(self, field, text):
        if len(text.encode()) >= field.size:
            self.fail(f'the value of "{field.name}" is longer than {field.size - 1} bytes')
        field.text = text

    def program_name(self, name, what):
        if not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", name or ""):
            self.fail(f'{what}="{name}" is not a name of C')
        return name

    def placeholder(self, attrs):
        if "data-placeholder" not in attrs:
            return []
        name = self.program_name(attrs["data-placeholder"], "data-placeholder")
        if name not in self.texts:
            self.texts.append(name)
        return [(' placeholder="', '"', ("TEXT_OF", None, None, name))]

    def network_name(self, name):
        """The network section of the portal sends these names: no element of the form may have them."""
        if name in NETWORK:
            self.fail(f'"{name}" is a reserved name: the network section of the page has it')

    def named(self, name, value):
        """A hidden input or a button with a name: its value is sent besides the fields."""
        if name:
            self.sent.append((name, value))

    def input(self, pairs, attrs, closed):
        kind = (attrs.get("type") or "text").lower()
        ours = {"value", "data-bytes"}
        if "data-placeholder" in attrs:
            ours |= {"data-placeholder", "placeholder"}
        self.network_name(attrs.get("name"))
        if attrs.get("name") in COMMANDS:
            if kind not in ("checkbox", "submit"):
                self.fail(f'the command "{attrs["name"]}" is a button or a checkbox')
            if kind == "submit":
                self.named(attrs["name"], attrs.get("value", "x" * LABEL_MOST))
            return self.tag("input", pairs, (), (), closed)
        if kind in BUTTONS:
            value = attrs.get("value")
            self.named(attrs.get("name"), "x" * LABEL_MOST if value is None and kind in ("submit", "image") else value or "")
            return self.tag("input", pairs, (), (), closed)
        if kind in TEXTS or kind == "password":
            field = self.field(attrs, "PASSWORD" if kind == "password" else "TEXT")
            self.text_size(attrs, field)
            self.start_text(field, attrs.get("value") or "")
            value = [] if kind == "password" else [(' value="', '"', ("VALUE", field))]
            return self.tag("input", pairs, ours, value + self.placeholder(attrs), closed)
        if kind in ("number", "range"):
            field = self.field(attrs, "INT")
            field.min = self.number(attrs, "min", 0 if kind == "range" else INT_MIN)
            field.max = self.number(attrs, "max", 100 if kind == "range" else INT_MAX)
            middle = field.min + (field.max - field.min) // 2 if kind == "range" else min(max(0, field.min), field.max)
            field.start = self.number(attrs, "value", middle)
            if not field.min <= field.start <= field.max:
                self.fail(f'the value of "{field.name}" is not between its min and max')
            return self.tag("input", pairs, ours, [(' value="', '"', ("VALUE", field))] + self.placeholder(attrs), closed)
        if kind == "checkbox":
            field = self.field(attrs, "BOOL")
            field.start = int("checked" in attrs)
            return self.tag("input", pairs, {"checked"}, [("", "", ("CHECKED", field))], closed)
        if kind == "radio":
            name, value = attrs.get("name"), attrs.get("value")
            if value is None:
                self.fail(f'a radio of "{name}" without a value')
            field = next((f for f in self.fields if f.name == name and f.kind == "RADIO"), None) or self.field(attrs, "RADIO")
            self.choice(field, value, "checked" in attrs)
            return self.tag("input", pairs, {"checked"}, [("", "", ("CHECKED", field, value))], closed)
        self.fail(f'an input of the type "{kind}" is not known')

    def choice(self, field, value, chosen):
        if value in field.choices:
            self.fail(f'two choices "{value}" of "{field.name}"')
        field.choices.append(value)
        if chosen and not field.chosen:
            field.text, field.chosen = value, True

    # what the parser meets

    def handle_starttag(self, name, pairs):
        self.start(name, pairs, False)

    def handle_startendtag(self, name, pairs):
        self.start(name, pairs, True)

    def start(self, name, pairs, closed):
        attrs = dict(pairs)
        if name == "form":
            self.forms += 1
            if self.forms > 1:
                self.fail("a second form: a page of settings has one")
            if (attrs.get("method") or "").lower() != "post":
                self.fail('the form needs method="post"')
            if attrs.get("action") not in (None, "", "/"):
                self.fail('the form is sent to "/": no other action')
            if (attrs.get("enctype") or "application/x-www-form-urlencoded").lower() != "application/x-www-form-urlencoded":
                self.fail("the enctype of the form is not known")
            self.in_form, self.saved = True, "data-saved" in attrs
            self.tag(name, pairs, {"data-saved", "action"}, (('', ' action="/"', ("NOTHING",)),), closed)
            # the network section of the portal goes right after the tag
            return self.cut("NETWORK")
        if name in ("input", "select", "textarea", "button") and "form" in attrs:
            self.fail("the attribute form is not known: the field stands in the form")
        if self.in_form:
            if name == "input":
                return self.input(pairs, attrs, closed)
            if name == "button":
                self.network_name(attrs.get("name"))
                if attrs.get("name") in COMMANDS and (attrs.get("type") or "submit").lower() != "submit":
                    self.fail(f'the command "{attrs["name"]}" is a button or a checkbox')
                self.named(attrs.get("name"), attrs.get("value") or "")
            if name == "select":
                if "multiple" in attrs:
                    self.fail("a select of many choices is not known")
                self.select = self.field(attrs, "SELECT")
                if "data-options" in attrs:
                    self.select.options = self.program_name(attrs["data-options"], "data-options")
                return self.tag(name, pairs, {"data-options"})
            if name == "option" and self.select:
                if attrs.get("value") is None:
                    self.fail(f'an option of "{self.select.name}" without a value')
                self.choice(self.select, attrs["value"], "selected" in attrs)
                return self.tag(name, pairs, {"selected"}, [("", "", ("SELECTED", self.select, attrs["value"]))])
            if name == "textarea":
                field = self.field(attrs, "TEXT")
                self.text_size(attrs, field)
                ours = {"data-bytes"} | ({"data-placeholder", "placeholder"} if "data-placeholder" in attrs else set())
                self.tag(name, pairs, ours, self.placeholder(attrs))
                # the first line break after the tag is not of the text
                self.put("\n")
                self.cut("VALUE", field)
                self.area, self.area_text = field, ""
                return
        self.put(self.get_starttag_text())
        if name in RAW and not closed:
            self.raw.append(name)

    def handle_endtag(self, name):
        if name == "textarea" and self.area:
            text, field, self.area = html.unescape(self.area_text), self.area, None
            self.start_text(field, text[1:] if text.startswith("\n") else text)
        elif name == "select" and self.select:
            field, self.select = self.select, None
            if not field.choices and not field.options:
                self.fail(f'"{field.name}" has no options')
            if field.choices and not field.chosen:
                field.text = field.choices[0]
            if field.options:
                self.cut("OPTIONS", field)
        elif name == "form":
            self.in_form = False
        if self.raw and self.raw[-1] == name:
            self.raw.pop()
        self.put(f"</{name}>")

    def handle_data(self, data):
        if self.area is not None:
            self.area_text += data
        else:
            self.put(data if self.raw else re.sub(r"\s+", " ", data))

    def handle_entityref(self, name):
        self.handle_data(f"&{name};")

    def handle_charref(self, name):
        self.handle_data(f"&#{name};")

    def handle_decl(self, decl):
        self.put(f"<!{decl}>")

    def handle_comment(self, data):
        pass

    def finish(self):
        self.close()
        if not self.forms:
            raise PageError("1: the page has no form")
        if not self.fields:
            raise PageError("1: the form has no fields")
        if self.in_form or self.select or self.area:
            raise PageError(f"{self.getpos()[0]}: the form, a select or a textarea is not closed")
        for field in self.fields:
            if field.kind in ("RADIO", "SELECT"):
                field.size = max([len(c.encode()) for c in field.choices] + [0]) + 1
                if field.options:
                    if field.size > OPTIONS_SIZE:
                        raise PageError(f'{field.line}: an option of "{field.name}" is longer than {OPTIONS_SIZE - 1} bytes')
                    field.size = OPTIONS_SIZE
        self.cut("NOTHING")


def c_string(text):
    """A string of C, in lines."""
    out, line = [], ""
    for byte in text.encode():
        char = chr(byte)
        if char == "\n":
            part = "\\n"
        elif char in '"\\?':
            part = "\\" + char
        elif 32 <= byte < 127:
            part = char
        else:
            part = f"\\{byte:03o}"
        line += part
        if len(line) >= 110 or char == "\n":
            out.append(f'"{line}"')
            line = ""
    if line or not out:
        out.append(f'"{line}"')
    return "\n     ".join(out)


def body_most(page):
    """The longest body: every byte of a text as %XX, a line break of a textarea as two of them."""
    total = sum(len(c) + len("=on&") + 8 for c in COMMANDS)
    for f in page.fields:
        value = 2 * 3 * f.size if f.kind == "TEXT" else 12 if f.kind == "INT" else 3 * max(f.size, 8)
        total += len(f.name) + 2 + value
    # the hidden inputs and the named buttons, whose values the page does not change
    for name, value in page.sent:
        total += len(name) + 2 + 3 * len(value.encode())
    return total


def make(page, name, source):
    kinds = {"RADIO": "CHOICE", "SELECT": "CHOICE"}
    members, fields, choices, wrappers, declared = [], [], [], [], []
    for f in page.fields:
        kind = kinds.get(f.kind, f.kind)
        c_type = {"INT": f"int32_t {f.name}", "BOOL": f"bool {f.name}"}.get(kind, f"char {f.name}[{f.size}]")
        members.append(f"    {c_type};")
        size = {"INT": "sizeof(int32_t)", "BOOL": "sizeof(bool)"}.get(kind, str(f.size))
        listed, options = "NULL", "NULL"
        if kind == "CHOICE":
            listed = f"choices_{f.name}"
            items = "".join(f"    {c_string(c)},\n" for c in f.choices)
            choices.append(f"static const char *const {listed}[] = {{\n{items}    NULL,\n}};")
        if f.options:
            options = f"options_{f.options}"
            line = f"void {name}_options_{f.options}(board_setup_options_t *to, const {name}_t *now);"
            if line not in declared:
                declared.append(line)
                wrappers.append(
                    f"static void {options}(board_setup_options_t *to, const void *now)\n{{\n"
                    f"    {name}_options_{f.options}(to, now);\n}}"
                )
        # INT_MIN is written so: the number itself is not a constant of C
        low = "INT32_MIN" if f.min == INT_MIN else str(f.min)
        start = "INT32_MIN" if f.start == INT_MIN else str(f.start)
        fields.append(
            f'    {{"{f.name}", BOARD_SETUP_{kind}, offsetof({name}_t, {f.name}), {size}, {low}, {f.max}, {start},\n'
            f"     {c_string(f.text)}, {listed}, {options}}},"
        )
    for text in page.texts:
        declared.append(f"void {name}_text_{text}(char *out, size_t size, const {name}_t *now);")
        wrappers.append(
            f"static void text_{text}(char *out, size_t size, const void *now)\n{{\n    {name}_text_{text}(out, size, now);\n}}"
        )
    saved = "NULL"
    if page.saved:
        saved = "saved"
        declared.append(f"void {name}_saved(const {name}_t *before, {name}_t *after);")
        wrappers.append(f"static void saved(const void *before, void *after)\n{{\n    {name}_saved(before, after);\n}}")
    index = {id(f): i for i, f in enumerate(page.fields)}
    pieces = []
    for text, insert, field, choice, program in page.pieces:
        at = f"&fields[{index[id(field)]}]" if field else "NULL"
        pieces.append(
            f"    {{{c_string(text)},\n     BOARD_SETUP_{insert}, {at}, "
            f"{c_string(choice) if choice is not None else 'NULL'}, {'text_' + program if program else 'NULL'}}},"
        )
    made = f"/* Made from {source} by board_setup_form.py: do not edit. */\n"
    nl, end = "\n", "\n\n"
    header = f"""{made}#pragma once

#include "board_setup_form.h"

#ifdef __cplusplus
extern "C" {{
#endif

typedef struct {name}_t {{
{nl.join(members)}
}} {name}_t;

extern const board_setup_form_t {name}_form;

/* The settings as they are kept, and kept anew. */
void      {name}_get({name}_t *out);
esp_err_t {name}_put(const {name}_t *in);
{("" + nl + "/* The program gives these, as the page asks. */" + nl + nl.join(declared) + nl) if declared else ""}
#ifdef __cplusplus
}}
#endif
"""
    source_c = f"""{made}#include "{name}.h"

{"".join(c + end for c in choices)}{"".join(w + end for w in wrappers)}static const board_setup_field_t fields[] = {{
{nl.join(fields)}
}};

static const board_setup_piece_t pieces[] = {{
{nl.join(pieces)}
}};

static {name}_t kept;
static bool read;

const board_setup_form_t {name}_form = {{
    .name = "{name}",
    .fields = fields,
    .field_count = sizeof(fields) / sizeof(fields[0]),
    .pieces = pieces,
    .piece_count = sizeof(pieces) / sizeof(pieces[0]),
    .size = sizeof({name}_t),
    .body_most = {body_most(page)},
    .saved = {saved},
    .kept = &kept,
    .read = &read,
}};

void {name}_get({name}_t *out)
{{
    board_setup_form_get(&{name}_form, out);
}}

esp_err_t {name}_put(const {name}_t *in)
{{
    return board_setup_form_put(&{name}_form, in);
}}
"""
    return header, source_c


def main():
    if len(sys.argv) != 4:
        print(f"usage: {sys.argv[0]} PAGE.html OUT_DIR NAME", file=sys.stderr)
        return 2
    path, out, name = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3]
    page = Page()
    try:
        if not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", name) or name in KEYWORDS or len(name) > KEY_MOST:
            raise PageError(f'1: "{name}" is not a name of C of at most {KEY_MOST} letters: rename the file')
        page.feed(path.read_text(encoding="utf-8-sig"))
        page.finish()
    except PageError as error:
        print(f"{path}:{error}", file=sys.stderr)
        return 1
    if body_most(page) > BODY_WARNS:
        print(f"{path}: warning: the form may be {body_most(page)} bytes when sent", file=sys.stderr)
    header, source = make(page, name, path.name)
    (out / f"{name}.h").write_text(header, encoding="utf-8")
    (out / f"{name}.c").write_text(source, encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
