#!/usr/bin/env python3
"""The texts of the portal on the computer: python3 test_portal.py. Needs a C compiler; gcc's sanitizers are on."""

import re
import struct
import subprocess
import tempfile
import unittest
from html.parser import HTMLParser
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
ADDRESS = "0104a8c0"  # 192.168.4.1 as the host reads it from the bytes c0 a8 04 01


def query(name="example.com", kind=1, flags=0x0100, questions=1, ident=0x1234):
    labels = b"".join(bytes([len(p)]) + p.encode() for p in name.split(".")) + b"\0"
    return struct.pack(">HHHHHH", ident, flags, questions, 0, 0, 0) + labels + struct.pack(">HH", kind, 1)


class Page(HTMLParser):
    """What a browser would show and send of the network section."""

    def __init__(self, text):
        super().__init__()
        self.inputs, self.links, self.paragraphs, self.rows, self.styles, self.fieldsets = [], [], [], [], [], []
        self.paragraph_attrs = []
        self._p = self._row = self._span = self._style = None
        self.text = text
        self.feed(text)

    def handle_starttag(self, tag, pairs):
        attrs = dict(pairs)
        if tag == "input":
            self.inputs.append(attrs)
            if self._row is not None:
                self._row["radio"] = attrs
        elif tag == "a":
            self.links.append(attrs["href"])
        elif tag == "p":
            self._p = ""
            self.paragraph_attrs.append(attrs)
        elif tag == "fieldset":
            self.fieldsets.append(attrs)
        elif tag == "style":
            self._style = ""
        elif tag == "label" and attrs.get("class") == "net":
            self._row = {"ssid": "", "lit": 0, "bars": 0, "signal": None, "lock": "", "lock_label": None, "missing": ""}
        elif tag == "span" and self._row is not None:
            self._span = attrs.get("class")
            if self._span == "bars":
                self._row["signal"] = (attrs.get("title"), attrs.get("aria-label"))
                self._row["bars_role"] = attrs.get("role")
            elif self._span == "lock":
                self._row["lock_label"] = attrs.get("aria-label")
                self._row["lock_role"] = attrs.get("role")
        elif tag == "i" and self._row is not None:
            self._row["bars"] += 1
            self._row["lit"] += attrs.get("class") == "on"

    def handle_data(self, data):
        if self._p is not None:
            self._p += data
        if self._style is not None:
            self._style += data
        if self._row is not None and self._span in ("ssid", "lock", "missing"):
            self._row[self._span] += data

    def handle_endtag(self, tag):
        if tag == "p":
            self.paragraphs.append(self._p)
            self._p = None
        elif tag == "style":
            self.styles.append(self._style)
            self._style = None
        elif tag == "span":
            self._span = None
        elif tag == "label" and self._row is not None:
            self.rows.append(self._row)
            self._row = None

    def radios(self):
        return [i for i in self.inputs if i.get("type") == "radio"]

    def field(self):
        return next(i for i in self.inputs if i.get("name") == "wifi_ssid" and i.get("type") != "radio")

    def password(self):
        return [i for i in self.inputs if i.get("name") == "wifi_password"]


class PortalTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = tempfile.TemporaryDirectory()
        cls.binary = Path(cls.dir.name) / "harness_portal"
        flags = "-std=gnu11 -Wall -Wextra -Werror -Wno-missing-field-initializers -g -fsanitize=address,undefined".split()
        subprocess.run(
            ["gcc", *flags, f"-I{HERE / 'stubs'}", f"-I{ROOT / 'include'}", f"-I{ROOT / 'src'}",
             str(HERE / "harness_portal.c"), str(ROOT / "src" / "board_setup_portal_text.c"),
             str(ROOT / "src" / "board_setup_form.c"), "-o", str(cls.binary)],
            check=True)

    @classmethod
    def tearDownClass(cls):
        cls.dir.cleanup()

    def run_it(self, *args):
        result = subprocess.run([str(self.binary), *args], capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr.decode())
        return result.stdout.decode()

    def dns(self, data):
        out = self.run_it("dns", data.hex(), ADDRESS).strip()
        return None if out == "none" else bytes.fromhex(out)

    def test_dns_a(self):
        asked = query()
        answer = self.dns(asked)
        self.assertEqual(answer[:2], asked[:2])
        self.assertEqual(struct.unpack(">HHHH", answer[2:10]), (0x8580, 1, 1, 0))
        self.assertEqual(answer[12:len(asked)], asked[12:])
        self.assertEqual(answer[len(asked):len(asked) + 2], b"\xc0\x0c")
        self.assertEqual(struct.unpack(">HHI", answer[len(asked) + 2:len(asked) + 10]), (1, 1, 60))
        self.assertEqual(answer[-6:], b"\x00\x04\xc0\xa8\x04\x01")

    def test_dns_without_recursion_asked(self):
        answer = self.dns(query(flags=0))
        self.assertEqual(struct.unpack(">H", answer[2:4])[0], 0x8480)

    def test_dns_aaaa(self):
        asked = query(kind=28)
        answer = self.dns(asked)
        self.assertEqual(len(answer), len(asked))
        self.assertEqual(struct.unpack(">HHHH", answer[2:10]), (0x8580, 1, 0, 0))

    def test_dns_bad(self):
        self.assertIsNone(self.dns(query()[:11]))
        pointer = query()[:12] + b"\xc0\x0c" + struct.pack(">HH", 1, 1)
        self.assertIsNone(self.dns(pointer))
        self.assertIsNone(self.dns(query(questions=2)))
        self.assertIsNone(self.dns(query(questions=0)))
        long_label = query()[:12] + b"\x3fabc"
        self.assertIsNone(self.dns(long_label))
        self.assertIsNone(self.dns(query()[:-1]))
        self.assertIsNone(self.dns(query(flags=0x8100)))  # a response
        self.assertIsNone(self.dns(query(flags=0x2800)))  # not a plain query

    def test_dns_buffer_size(self):
        for asked in (query(), query(kind=28)):
            whole = self.dns(asked)
            fits = self.run_it("dns-small", asked.hex(), str(len(whole))).strip()
            self.assertEqual(fits, whole.hex())
            self.assertEqual(self.run_it("dns-small", asked.hex(), str(len(whole) - 1)).strip(), "none")

    def test_dns_fuzz(self):
        # every answer given is checked in the harness: the id, a response, one question, the length of its records
        given = int(self.run_it("fuzz", "7", "2000"))
        self.assertGreater(given, 0)

    def qr(self, ssid, password):
        out = self.run_it("qr", ssid, password).rstrip("\n")
        return None if out == "none" else out

    def test_qr_escape(self):
        self.assertEqual(self.qr("My;Net", r'a;b:c"d\1'), r'WIFI:T:WPA;S:My\;Net;P:a\;b\:c\"d\\1;;')

    def test_qr_plain_and_small(self):
        self.assertEqual(self.qr("Net", "secret12"), "WIFI:T:WPA;S:Net;P:secret12;;")
        self.assertEqual(self.run_it("qr-small", "64").strip(), "WIFI:T:WPA;S:a;P:b;;")
        self.assertEqual(self.run_it("qr-small", "20").strip(), "none")
        self.assertEqual(self.run_it("qr-small", "0").strip(), "none")

    def test_networks_tidy(self):
        out = self.run_it("tidy", "A:-70", ":-10", "B:-50", "A:-40").split()
        self.assertEqual(out, ["A:-40:closed", "B:-50:closed"])

    def test_networks_tidy_drops_what_is_not_utf8(self):
        raw = [b"\xff\xfe:-10", b"\xc0\xaf:-11", b"ab\xe2\x82:-12", b"\xed\xa0\x80:-13", b"\xf4\x90\x80\x80:-14",
               "Сеть".encode() + b":-60", b"ok:-70"]
        out = subprocess.run([str(self.binary), "tidy", *raw], capture_output=True)
        self.assertEqual(out.returncode, 0)
        self.assertEqual(out.stdout.decode().split(), ["Сеть:-60:closed", "ok:-70:closed"])

    def test_networks_tidy_keeps_open_of_the_strongest(self):
        out = self.run_it("tidy", "A:-70:open", "A:-40").split()
        self.assertEqual(out, ["A:-40:closed"])

    def test_network_send_escapes(self):
        text = self.run_it("send", "a&b", "-", '<x&"y>:-40:open', "plain:-60")
        self.assertIn("&lt;x&amp;&quot;y&gt;", text)
        self.assertNotIn("<x&", text)
        self.assertNotIn("a&b", text)
        page = Page(text)
        self.assertIn("a&amp;b", text)
        # the network the device has, not found by the scan, is a row of its own above the list
        self.assertEqual([(r["name"], r["value"]) for r in page.radios()],
                         [("wifi_ssid", "a&b"), ("wifi_ssid", '<x&"y>'), ("wifi_ssid", "plain")])
        self.assertEqual([r["value"] for r in page.radios() if "checked" in r], ["a&b"])
        self.assertEqual([(r["ssid"], r["radio"]["value"]) for r in page.rows], [("a&b", "a&b"), ('<x&"y>', '<x&"y>'), ("plain", "plain")])
        field = page.field()
        self.assertEqual(field["value"], "")
        self.assertEqual(field["maxlength"], "32")
        self.assertEqual((field["autocapitalize"], field["autocorrect"], field["spellcheck"]), ("none", "off", "false"))
        password = page.password()
        self.assertEqual([(i["type"], i["maxlength"], i["autocomplete"]) for i in password], [("password", "64", "current-password")])
        self.assertEqual(page.paragraphs, ["Look for networks again"])
        self.assertEqual(page.links, ["/"])

    def test_network_send_link_at_the_top(self):
        text = self.run_it("send", "-", "-", "A:-40")
        self.assertLess(text.index('href="/"'), text.index('type="radio"'))
        self.assertLess(text.index("</legend>"), text.index('href="/"'))

    def test_network_send_checks_the_current(self):
        page = Page(self.run_it("send", "plain", "-", "A:-40:open", "plain:-60"))
        self.assertEqual([r["value"] for r in page.radios() if "checked" in r], ["plain"])
        self.assertEqual(page.field()["value"], "")
        # the radios come first, the field after them: the browser sends the field last
        names = [i.get("name") for i in page.inputs if "name" in i]
        self.assertEqual(names, ["wifi_ssid", "wifi_ssid", "wifi_ssid", "wifi_password"])
        self.assertNotIn("type", page.inputs[2])

    def test_network_send_current_not_listed(self):
        # a row checked with the name and "not found" in place of the signal, no lock; the field for another one stays empty,
        # so a network chosen in the list is not overridden by it
        page = Page(self.run_it("send", "Home", "-", "A:-40:open", "B:-60"))
        self.assertEqual([(r["value"], "checked" in r) for r in page.radios()], [("Home", True), ("A", False), ("B", False)])
        home = page.rows[0]
        self.assertEqual((home["ssid"], home["missing"], home["signal"], home["bars"], home["lock"], home["lock_label"]),
                         ("Home", "not found", None, 0, "", None))
        self.assertEqual([r["missing"] for r in page.rows[1:]], ["", ""])
        self.assertEqual(page.field()["value"], "")
        names = [i.get("name") for i in page.inputs if "name" in i]
        self.assertEqual(names, ["wifi_ssid", "wifi_ssid", "wifi_ssid", "wifi_ssid", "wifi_password"])

    def test_network_send_current_not_listed_without_networks(self):
        page = Page(self.run_it("send", "Home", "-"))
        self.assertEqual([(r["value"], "checked" in r) for r in page.radios()], [("Home", True)])
        self.assertEqual(page.field()["value"], "")
        self.assertEqual(page.paragraphs, ["Look for networks again", "No networks found."])

    def test_network_send_while_the_first_scan_runs(self):
        page = Page(self.run_it("send-scanning", "-", "-"))
        self.assertEqual(page.paragraphs, ["Look for networks again", "Looking for networks\u2026"])
        self.assertEqual(page.links, ["/"])
        self.assertNotIn("No networks found.", page.text)

    def test_network_send_current_while_the_first_scan_runs(self):
        # nothing has been looked for yet: the row of the network kept is checked, with nothing in place of the signal
        page = Page(self.run_it("send-scanning", "Home", "-"))
        self.assertEqual([(r["value"], "checked" in r) for r in page.radios()], [("Home", True)])
        self.assertEqual((page.rows[0]["ssid"], page.rows[0]["missing"], page.rows[0]["signal"], page.rows[0]["lock"]),
                         ("Home", "", None, ""))
        self.assertNotIn("not found", page.text)
        self.assertEqual(page.field()["value"], "")

    def test_network_send_shows_the_password(self):
        page = Page(self.run_it("send", "-", "-", "A:-40"))
        # a checkbox right after the password, without a name, so the form never sends it
        after = page.inputs[[i.get("name") for i in page.inputs].index("wifi_password") + 1]
        self.assertEqual(after["type"], "checkbox")
        self.assertNotIn("name", after)
        self.assertIn("wifi_password", after["onclick"])
        self.assertIn("'text'", after["onclick"])
        self.assertIn("Show the password", page.text)

    def test_network_send_without_networks(self):
        page = Page(self.run_it("send", "-", "-"))
        self.assertEqual(page.radios(), [])
        self.assertEqual(page.field()["value"], "")
        self.assertEqual(page.paragraphs, ["Look for networks again", "No networks found."])
        self.assertEqual(page.links, ["/"])

    def test_network_send_problem(self):
        text = self.run_it("send", "-", "Could not <join>", "A:-40")
        self.assertIn("Could not &lt;join&gt;", text)
        self.assertNotIn("<join>", text)
        page = Page(text)
        self.assertEqual(page.paragraphs, ["Could not <join>", "Look for networks again"])
        self.assertEqual(page.paragraph_attrs[0], {"class": "problem", "role": "alert"})
        # first in the section: right after the legend and the style, above the link and the list
        self.assertLess(text.index("</style>"), text.index('class="problem"'))
        self.assertLess(text.index('class="problem"'), text.index('href="/"'))
        self.assertLess(text.index('class="problem"'), text.index("<input"))

    def test_network_send_problem_without_networks(self):
        page = Page(self.run_it("send", "-", "Choose a network."))
        self.assertEqual(page.paragraphs, ["Choose a network.", "Look for networks again", "No networks found."])

    def test_network_send_without_problem_has_no_box(self):
        text = self.run_it("send", "-", "-", "A:-40")
        self.assertNotIn('class="problem"', text)
        self.assertNotIn('role="alert"', text)

    def test_network_send_problem_style(self):
        style = Page(self.run_it("send", "-", "-", "A:-40")).styles[0]
        rule = re.search(r"\.board-setup-wifi \.problem\{([^}]*)\}", style)
        self.assertIsNotNone(rule)
        self.assertIn("border-left", rule.group(1))
        self.assertIn("background", rule.group(1))

    def test_network_send_bars(self):
        signals = [-30, -55, -56, -65, -66, -75, -76, -95]
        page = Page(self.run_it("send", "-", "-", *(f"n{i}:{rssi}" for i, rssi in enumerate(signals))))
        self.assertEqual([(r["lit"], r["bars"]) for r in page.rows], [(n, 4) for n in (4, 4, 3, 3, 2, 2, 1, 1)])
        self.assertEqual([r["signal"] for r in page.rows], [(f"{rssi} dBm", f"{rssi} dBm") for rssi in signals])
        # a label on a span is read only when the span has a role
        self.assertEqual({r["bars_role"] for r in page.rows}, {"img"})

    def test_network_send_lock(self):
        page = Page(self.run_it("send", "-", "-", "A:-40:open", "B:-50"))
        self.assertEqual([(r["ssid"], r["lock"], r["lock_label"], r["lock_role"]) for r in page.rows],
                         [("A", "open", None, None), ("B", "\U0001F512", "secured", "img")])

    def test_network_send_style_is_scoped(self):
        page = Page(self.run_it("send", "-", "-", "A:-40"))
        # the id is where a page with a problem is opened
        self.assertEqual(page.fieldsets, [{"class": "board-setup-wifi", "id": "board-setup-wifi"}])
        self.assertEqual(len(page.styles), 1)
        style = page.styles[0]
        self.assertNotIn("!important", style)
        rules = re.findall(r"([^{}]+)\{[^{}]*\}", style)
        self.assertEqual(len(rules), style.count("{"))
        self.assertGreater(len(rules), 0)
        for rule in rules:
            for selector in rule.split(","):
                self.assertRegex(selector.strip(), r"^\.board-setup-wifi(?![\w-])")

    def unchanged(self, current, ssid, password):
        return self.run_it("unchanged", current, ssid, password).strip()

    def test_network_unchanged(self):
        self.assertEqual(self.unchanged("Home", "Home", ""), "true")
        self.assertEqual(self.unchanged("Home", "Home", "x"), "false")
        self.assertEqual(self.unchanged("Home", "Cafe", ""), "false")
        self.assertEqual(self.unchanged("Home", "", ""), "true")
        self.assertEqual(self.unchanged("Home", "-", "-"), "true")

    def choice(self, current, ssid, password):
        return self.run_it("choice", current, ssid, password).strip()

    def test_network_choice(self):
        self.assertEqual(self.choice("Home", "Home", ""), "keep")
        self.assertEqual(self.choice("Home", "", ""), "keep")
        self.assertEqual(self.choice("Home", "-", "-"), "keep")
        self.assertEqual(self.choice("Home", "Home", "secret12"), "try")
        self.assertEqual(self.choice("Home", "Cafe", ""), "try")
        # nothing kept: a network must be chosen
        for current in ("", "-"):
            self.assertEqual(self.choice(current, "", ""), "none")
            self.assertEqual(self.choice(current, "-", "-"), "none")
            self.assertEqual(self.choice(current, "", "secret12"), "none")
            self.assertEqual(self.choice(current, "Cafe", ""), "try")
            self.assertEqual(self.choice(current, "Cafe", "secret12"), "try")


if __name__ == "__main__":
    unittest.main()
