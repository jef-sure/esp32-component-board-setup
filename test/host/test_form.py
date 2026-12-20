#!/usr/bin/env python3
"""The form on the computer: python3 test_form.py. Needs a C compiler; gcc's sanitizers are on."""

import random
import re
import subprocess
import sys
import tempfile
import unittest
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import urlencode

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
TOOL = ROOT / "tools" / "board_setup_form.py"


class Browser(HTMLParser):
    """What a browser would send of a page, and what it shows."""

    def __init__(self, text):
        super().__init__()
        self.sent, self.placeholder, self.select, self.area, self.options = [], {}, None, None, {}
        self.feed(text)

    def handle_starttag(self, tag, pairs):
        attrs = dict(pairs)
        if "placeholder" in attrs:
            self.placeholder[attrs["name"]] = attrs["placeholder"]
        if tag == "input":
            if attrs.get("type") in ("checkbox", "radio"):
                if "checked" in attrs:
                    self.sent.append((attrs["name"], attrs.get("value", "on")))
            else:
                self.sent.append((attrs["name"], attrs.get("value", "")))
        elif tag == "select":
            self.select, self.options[attrs["name"]] = attrs["name"], []
        elif tag == "option":
            self.options[self.select].append((attrs["value"], "selected" in attrs))
        elif tag == "textarea":
            self.area, self.text = attrs["name"], ""

    def handle_data(self, data):
        if self.area:
            self.text += data

    def handle_endtag(self, tag):
        if tag == "select":
            options = self.options[self.select]
            chosen = [v for v, s in options if s] or [options[0][0]]
            self.sent.append((self.select, chosen[-1]))
            self.select = None
        elif tag == "textarea":
            text = self.text[1:] if self.text.startswith("\n") else self.text
            self.sent.append((self.area, text.replace("\n", "\r\n")))
            self.area = None


def generate(page, out, name="sample"):
    return subprocess.run([sys.executable, str(TOOL), str(page), str(out), name], capture_output=True, text=True)


class FormTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = tempfile.TemporaryDirectory()
        cls.out = Path(cls.dir.name)
        made = generate(HERE / "sample.html", cls.out)
        assert made.returncode == 0, made.stderr
        cls.binary = cls.out / "harness"
        flags = "-std=gnu11 -Wall -Wextra -Werror -Wno-missing-field-initializers -g -fsanitize=address,undefined".split()
        subprocess.run(
            ["gcc", *flags, f"-I{HERE / 'stubs'}", f"-I{ROOT / 'include'}", f"-I{ROOT / 'src'}", f"-I{cls.out}",
             str(HERE / "harness.c"), str(ROOT / "src" / "board_setup_form.c"), str(cls.out / "sample.c"), "-o", str(cls.binary)],
            check=True)

    @classmethod
    def tearDownClass(cls):
        cls.dir.cleanup()

    def setUp(self):
        self.record = self.out / "record"
        self.record.unlink(missing_ok=True)

    def run_it(self, *args):
        result = subprocess.run([str(self.binary), args[0], str(self.record), *args[1:]], capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr.decode())
        return result.stdout.decode()

    def page(self):
        return self.run_it("page")

    def post(self, **changes):
        fields = dict(Browser(self.page()).sent)
        fields.update(changes)
        return self.run_it("post", urlencode({k: v for k, v in fields.items() if v is not None}))

    def values(self):
        names = "host_name place api_key auto_location night brightness shift units face timezone notes".split()
        return dict(zip(names, self.run_it("values").split("|")))

    def test_start_values(self):
        self.assertEqual(self.values(), {
            "host_name": "", "place": 'Санкт & "П"', "api_key": "", "auto_location": "1", "night": "0", "brightness": "80",
            "shift": "-5", "units": "metric", "face": "sq<uare", "timezone": "", "notes": "first\n  second <"})

    def test_page_sent_back_changes_nothing(self):
        self.assertEqual(self.post(), "same")

    def test_page(self):
        page = self.page()
        self.assertNotIn("a comment", page)
        self.assertNotIn("data-", page)
        self.assertIn("var a = 1; // the line ends here\n", page)
        self.assertIn('"a  b" ?? 2', page)
        self.assertIn("label  { user-select", page)
        self.assertIn("<title>Настройки</title>", page)
        self.assertEqual(Browser(page).placeholder["host_name"], '"Санкт & "П""')

    def test_values_are_kept_and_shown(self):
        self.assertEqual(self.post(host_name="a<b>&'\"c", brightness="7", shift="", units="imperial", face="round",
                                   timezone="Asia/Tokyo", auto_location=None, night="on", notes="x\r\n\r\ny"), "changed")
        values = self.values()
        self.assertEqual(values["host_name"], "a<b>&'\"c")
        self.assertEqual((values["brightness"], values["shift"]), ("7", "-5"))
        self.assertEqual((values["auto_location"], values["night"]), ("0", "1"))
        self.assertEqual((values["units"], values["face"], values["timezone"]), ("imperial", "round", "Asia/Tokyo"))
        sent = dict(Browser(self.page()).sent)
        self.assertEqual(sent["host_name"], "a<b>&'\"c")
        self.assertEqual(sent["timezone"], "Asia/Tokyo")
        self.assertEqual(sent["units"], "imperial")
        self.assertNotIn("auto_location", sent)
        self.assertEqual(sent["notes"], "x\r\n\r\ny")
        self.assertEqual(values["notes"], "x\n\ny")

    def test_password_is_not_shown_and_an_empty_one_is_left(self):
        self.post(api_key="secret")
        self.assertNotIn("secret", self.page())
        self.assertEqual(self.post(api_key=""), "same")
        self.assertEqual(self.values()["api_key"], "secret")

    def test_refused(self):
        for field, value in (("brightness", "0"), ("brightness", "101"), ("brightness", "5x"), ("shift", "99999999999999999999"),
                             ("shift", "2147483648"), ("units", "other"), ("face", "other"), ("timezone", "Mars/Base"),
                             ("host_name", "x" * 32), ("place", "я" * 21), ("notes", "x" * 51)):
            with self.subTest(field=field, value=value):
                self.assertEqual(self.post(**{field: value}), f"bad {field}")
        self.assertFalse(self.record.exists())

    def test_longest_texts_fit(self):
        self.assertEqual(self.post(host_name="x" * 31, place="я" * 20, api_key="%" * 20, notes="\x01" * 50), "changed")

    def test_commands(self):
        self.assertEqual(self.post(cancel="1"), "cancel same")
        self.assertEqual(self.post(clear_wifi="on"), "clear_wifi same")
        self.assertEqual(self.post(clear_all="on"), "clear_all same")

    def test_network_section_after_form_tag(self):
        plain, with_net = self.page(), self.run_it("page-net")
        self.assertNotIn("<!--net-->", plain)
        self.assertIn('<form method="post" action="/"><!--net-->', with_net)
        self.assertEqual(with_net.replace("<!--net-->", "", 1), plain)

    def test_wifi_fields_read(self):
        self.assertEqual(self.run_it("wifi", "wifi_ssid=Caf%C3%A9+%3C1%3E&wifi_password=p%26w"), "ssid=Café <1>\npassword=p&w\n")
        self.assertEqual(self.run_it("wifi", "brightness=5"), "ssid=(none)\npassword=(none)\n")

    def test_wifi_ssid_twice(self):
        # a network of the list, then the field for another one: the last name not empty is taken
        for body, ssid in (("wifi_ssid=A&wifi_ssid=", "A"), ("wifi_ssid=A&wifi_ssid=B", "B"), ("wifi_ssid=&wifi_ssid=", ""),
                           ("wifi_ssid=&wifi_ssid=B", "B")):
            with self.subTest(body=body):
                self.assertEqual(self.run_it("wifi", body), f"ssid={ssid}\npassword=(none)\n")

    def test_set_text_rules(self):
        for field, value, answer in (("place", "я" * 20, "ok"), ("place", "я" * 21, "refused"), ("timezone", "Asia/Tokyo", "ok"),
                                     ("timezone", "Mars/Base", "refused"), ("units", "imperial", "ok"), ("units", "other", "refused"),
                                     ("api_key", "", "ok"), ("brightness", "100", "ok"), ("brightness", "101", "refused"),
                                     ("brightness", "x", "refused")):
            with self.subTest(field=field, value=value):
                self.assertEqual(self.run_it("set", field, value), answer)
        self.assertFalse(self.record.exists())

    def test_saved_of_the_program(self):
        self.post(timezone="Asia/Tokyo")
        self.post(place="Paris")
        self.assertEqual(self.values()["timezone"], "")

    def test_record_of_another_form(self):
        record = b"gone\0tvalue\0" + b"brightness\0i\x07\0\0\0" + b"night\0tyes\0" + b"host_name\0tclock\0" + b"shift\0i\xff\xff\xff\xff"
        self.record.write_bytes(record)
        values = self.values()
        self.assertEqual((values["brightness"], values["night"], values["host_name"], values["shift"]), ("7", "0", "clock", "-1"))
        self.assertEqual(values["units"], "metric")

    def test_record_not_allowed_now(self):
        self.record.write_bytes(b"brightness\0i\xff\0\0\0units\0tother\0" + b"host_name\0t" + b"x" * 40 + b"\0")
        values = self.values()
        self.assertEqual((values["brightness"], values["units"], values["host_name"]), ("80", "metric", ""))

    def test_record_broken(self):
        self.post(host_name="clock")
        good = self.record.read_bytes()
        chance = random.Random(1)
        for _ in range(300):
            broken = bytearray(good[: chance.randrange(len(good) + 1)])
            for _ in range(chance.randrange(4)):
                if broken:
                    broken[chance.randrange(len(broken))] = chance.randrange(256)
            self.record.write_bytes(bytes(broken))
            subprocess.run([str(self.binary), "page", str(self.record)], capture_output=True, check=True)

    def test_body_broken(self):
        chance = random.Random(2)
        for _ in range(300):
            body = "".join(chance.choice("%=&+ab0brightnessnotes\n") for _ in range(chance.randrange(60)))
            self.run_it("post", body)


def made(inside):
    """The page with the field and what is inside its form, made C; the result of the tool, with the source as text."""
    with tempfile.TemporaryDirectory() as out:
        page = Path(out) / "page.html"
        page.write_text(f'<html>\n<form method="post">\n{inside}\n</form></html>', encoding="utf-8")
        result = generate(page, out, "page")
        result.source = (Path(out) / "page.c").read_text() if result.returncode == 0 else ""
        return result


def body_most(inside):
    return int(re.search(r"\.body_most = (\d+),", made(inside).source).group(1))


class BodyMostTest(unittest.TestCase):
    FIELD = '<input name="a" maxlength="3">'

    def test_hidden_and_named_buttons_count(self):
        bare = body_most(self.FIELD)
        for inside, more in (('<input type="hidden" name="h" value="' + "x" * 100 + '">', 1 + 2 + 300),
                             ('<input type="submit" name="go" value="Save">', 2 + 2 + 12),
                             ('<button name="mode" value="fast">Go</button>', 4 + 2 + 12),
                             ('<button name="b">Go</button>', 1 + 2),
                             ('<button type="submit" name="cancel" value="1">x</button>', 6 + 2 + 3)):
            with self.subTest(inside=inside):
                self.assertEqual(body_most(self.FIELD + inside), bare + more)

    def test_unnamed_buttons_do_not_count(self):
        bare = body_most(self.FIELD)
        self.assertEqual(body_most(self.FIELD + '<input type="submit" value="Save"><button>Go</button>'), bare)


class PageErrorTest(unittest.TestCase):
    def refused(self, inside, form='<form method="post">'):
        with tempfile.TemporaryDirectory() as out:
            page = Path(out) / "page.html"
            page.write_text(f"<html>\n{form}\n{inside}\n</form></html>", encoding="utf-8")
            result = generate(page, out, "page")
            self.assertEqual(result.returncode, 1, result.stdout)
            self.assertIn(f"{page}:", result.stderr)
            self.assertNotIn("Traceback", result.stderr)
            return result.stderr

    def test_pages(self):
        for inside, text in (
            ('<input name="a">', "needs maxlength"),
            ('<input name="a" maxlength="3" value="яя">', "longer than 3 bytes"),
            ('<input maxlength="3">', "without a name"),
            ('<input name="a-b" maxlength="3">', "not a name of C"),
            ('<input name="int" maxlength="3">', "not a name of C"),
            ('<input name="a" maxlength="3"><input name="a" maxlength="3">', "two fields"),
            ('<input type="date" name="a">', "not known"),
            ('<input type="number" name="a" min="5" max="9" value="1">', "between its min and max"),
            ('<input type="number" name="a" value="1.5">', "whole number"),
            ('<input type="text" name="cancel" maxlength="3">', "command"),
            ('<select name="a"></select>', "no options"),
            ('<select name="a"><option>x</option></select>', "without a value"),
            ('<select name="a" multiple><option value="x">x</option></select>', "many choices"),
            ('<input name="a" maxlength="3" form="other">', "attribute form"),
            ("<p>nothing</p>", "no fields"),
            ('<input name="a" maxlength="3"></form><form method="post">', "second form"),
        ):
            with self.subTest(inside=inside):
                self.assertIn(text, self.refused(inside))

    def test_reserved_wifi_names(self):
        for name in ("wifi_ssid", "wifi_password"):
            with self.subTest(name=name):
                stderr = self.refused(f'<input name="{name}" maxlength="8">')
                self.assertIn(":3:", stderr)
                self.assertIn("reserved", stderr)

    def test_reserved_names_on_any_element(self):
        for inside in ('<input type="hidden" name="wifi_ssid" value="x">', '<input type="submit" name="wifi_password" value="x">',
                       '<input type="button" name="wifi_ssid">', '<button name="wifi_ssid" value="x">x</button>',
                       '<button type="button" name="wifi_password">x</button>',
                       '<select name="wifi_ssid"><option value="x">x</option></select>',
                       '<textarea name="wifi_password" maxlength="8"></textarea>'):
            with self.subTest(inside=inside):
                stderr = self.refused(inside)
                self.assertIn(":3:", stderr)
                self.assertIn("reserved", stderr)

    def test_commands_on_any_element(self):
        for inside in ('<input type="hidden" name="cancel" value="1">', '<input type="radio" name="clear_all" value="1">',
                       '<button type="reset" name="clear_wifi">x</button>', '<select name="cancel"><option value="x">x</option></select>',
                       '<textarea name="clear_all" maxlength="8"></textarea>'):
            with self.subTest(inside=inside):
                stderr = self.refused(inside)
                self.assertIn(":3:", stderr)
                self.assertIn("command", stderr)

    def test_commands_allowed(self):
        for inside in ('<input type="checkbox" name="clear_wifi">', '<input type="submit" name="cancel" value="Cancel">',
                       '<button name="clear_all" value="1">x</button>', '<button type="submit" name="cancel">x</button>'):
            with self.subTest(inside=inside):
                self.assertEqual(made(f'<input name="a" maxlength="3">{inside}').returncode, 0)

    def test_line(self):
        self.assertIn(":4:", self.refused('<p>\n<input name="a">'))

    def test_forms(self):
        field = '<input name="a" maxlength="3">'
        self.assertIn("post", self.refused(field, "<form>"))
        self.assertIn('"/"', self.refused(field, '<form method="post" action="/other">'))
        self.assertIn("enctype", self.refused(field, '<form method="post" enctype="multipart/form-data">'))


if __name__ == "__main__":
    unittest.main()
