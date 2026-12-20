# board-setup

Wi-Fi from a phone, the time from the network and a page of settings, for a program of ESP-IDF.
[По-русски](https://github.com/jef-sure/esp32-component-board-setup/blob/main/README-ru.md)

A device that keeps no network takes one from a phone, in one of two ways chosen at build time:

- Over BLE, the default on chips that have it. The display shows a QR code; the application ESP BLE Provisioning of
  Espressif (Google Play, App Store) reads it, and the phone gives the device a network over BLE.
- On an access point of the device, the default on chips without BLE, such as ESP32-S2. The display shows the QR code of
  the access point; the phone's camera reads it and joins, and the page to choose the network opens by itself, as a
  captive portal. No application is needed.

The device keeps the network, restarts and runs the program: connected in the background, its clock set from a time
server. Bluetooth or the access point works only during the setup, so the program has its memory.

CHANGES.md tells, for each version, the chips and the versions of ESP-IDF it was built for and what it was tried on.

## Use

```yaml
# main/idf_component.yml
dependencies:
  jef-sure/board-setup: "^0.1.0"
```

```c
#include "board_setup.h"

void app_main(void)
{
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
    tzset();
    /* the display and its touch panel are started before */
    board_setup_start(&(board_setup_t){.name = "CLOCK", .pop = "morphing", .screen = screen});
    /* the program: there may be no connection yet, board_setup_connected() and board_setup_has_time() say */
}
```

- `name` gives the device its names by the last three bytes of its MAC address: `CLOCK-A1B2C3` over BLE or as the access
  point, and `clock-a1b2c3` in the network: the router is given this name, and mDNS answers for `clock-a1b2c3.local`.
  With the suffix the name has at most 29 bytes, so `name` has at most 22.
- `pop` is the proof of possession. The QR code carries it, so it is no secret: it pairs the phone with this device.
  Over BLE neither `pop` nor `name` may have `"` or `\`, or the setup does not start. On the access point `pop` is the
  password of the access point, any characters, 8 to 63 bytes long. When the access point comes up, the log prints its
  name and the address of the page at the Info level, and the password only at the Debug level.
- `screen` is a `dgx_screen_t *` of [jef-sure/dgx](https://components.espressif.com/components/jef-sure/dgx), which the
  component brings: 0.12.21 or a later 0.12. NULL: no picture. Over BLE the device is then chosen in the application
  by its name, with the proof of possession typed; on the access point the phone joins it by its name, with `pop` as
  the password.
- `ntp` is the time server; NULL is `pool.ntp.org`.
- The time zone is the program's: `TZ`, as above.

With a network kept, `board_setup_start()` connects in the background and returns true at once. With none it does not
return: it waits for the phone or the browser without a limit, and restarts the device once a network is kept. A wrong
password does not end the setup: the display says "no connection, try again", and the phone may send another network.
With `without_network = true` it returns false at once instead, and the program runs without a network.

`board_setup_start()` also returns false when the radio or the setup does not start, or when `pop` does not fit the
access point; the log names the reason.

## The access point

The access point `CLOCK-A1B2C3` uses WPA2 with `pop` as its password. The display shows the QR code
`WIFI:T:WPA;S:CLOCK-A1B2C3;P:morphing;;`, which the camera of a phone reads to join the network; `;`, `,`, `:`, `"` and
`\` in the name or in `pop` are escaped with `\` in it. Without a display the network is chosen in the phone's list by
its name, and `pop` is typed as the password.

Then the phone opens the page by itself: the device answers every DNS question with its own address, and the addresses
by which Android, Apple and Windows check the internet are redirected to the page. The access point has the address
`4.3.2.1` (netmask 255.255.255.0, the phones get 4.3.2.x), not 192.168.4.1 of ESP-IDF: Android takes the answer to its
check only when the name it checks resolves to a public address; with a private one it shows "No internet connection"
and does not offer to sign in to the network. A program that runs an access point of its own gets its address and
DHCP settings back when the portal ends. When the page does not open, the display helps: once a phone is on the
access point, the QR code of the network is replaced by the QR code of the page, titled "Open the page", with
`http://4.3.2.1/` under it. When the last phone leaves, the code of the network comes back, but not while a network is
tried: the phone may leave the access point for a while then and come back. Once the network has connected and is kept,
the display shows "connected, restarting…" with no code, and the device restarts into the program.

The page starts with the section Wi-Fi, and below it is the form of the program, when it has one. The section and the
messages of the portal are in English.

- The link "Look for networks again" stands at the top right of the section and opens the page anew. Opening the page
  starts a scan, at most once in 10 seconds, and the list shows the last scan finished. The first page waits up to 4
  seconds for the first scan, so it does not come up empty while the networks are still being looked for.
- The networks found around the device are rows of radio buttons, the strongest first, each the full width of the page:
  the name, the signal as bars (4 at -55 dBm and stronger, 3 down to -65 dBm, 2 down to -75 dBm, 1 below; the value in
  dBm is the hint of the bars) and a lock, or "open" for a network without a password. The network the device has is
  chosen already. A name that is not valid UTF-8 is not listed, because a browser would change its bytes. With none
  found the section says "No networks found.".
- The field "Other network" below the list takes a network that is not in it, such as a hidden one, up to 32 bytes. A
  name typed there is taken instead of the one chosen in the list.
- Then the password, up to 64 characters.

The section is a `<fieldset class="board-setup-wifi" id="board-setup-wifi">` with a small style of its own: rows 44 px
high, the fields the full width, the font of the page. Every rule of the style begins with `.board-setup-wifi`, so it
changes nothing else on the page, and the program's CSS can change the section through the same class. The style comes
later than one in the head, so a rule of the program needs a more specific selector to win, such as `form
.board-setup-wifi .net`. The page of the program should have `<meta name="viewport" content="width=device-width,
initial-scale=1">` in its head, or a phone shows it as a shrunk desktop page. A program without a form gets a page of
the component itself, with the system font in a column of 28rem and a button "Connect" the full width. The short pages
of the component, "Connecting to the network…" and the outcomes, look the same.

When the form is sent:

- A network is tried with the access point still up, for 20 seconds at most. Meanwhile the page says "Connecting to the
  network…" and reloads itself. The access point follows the station to the channel of the router, so the phone may
  lose the page for a while; it joins again and the page comes back.
- A network that connects is kept with the values of the form. The page says "Connected. The device restarts.", and the
  device restarts. One that does not brings the page back with the reason (wrong password, no such network, no
  connection) and the values typed, and the network tried is chosen again: in the list, or in the field when it is not
  listed. The display says "no connection, try again".
- The reason, like "Choose a network." below, stands first in the section Wi-Fi, in a box with a red bar at its left
  (`<p class="problem" role="alert">`), and the page opens scrolled to the section (`/#board-setup-wifi`, the id of
  the fieldset), so the reason is seen even below a long form.
- A network with an empty password is tried as an open one.
- The network the device already has, with the password left empty, is not tried: the form is saved at once. So the
  settings are changed without typing the password of the network again. A form with no network chosen keeps the
  network too.
- On the first setup, when the device keeps no network, a form with no network chosen is not saved: the page comes back
  with "Choose a network." and the values typed, with no network chosen and the field empty. While a network is tried,
  such a form only brings the browser back to the trial.

Nothing of a network tried is written to flash until it connects, so the network kept before stays when it fails.

## The page of settings

The page is an HTML file of the program, with its own markup, styles and scripts. The build makes everything else from its
form:

```cmake
# main/CMakeLists.txt
idf_component_register(SRCS "main.c")
board_setup_form(settings.html)
```

```html
<form method="post">
    <input type="text" name="weather_key" maxlength="47">
    <input type="checkbox" name="auto_location" checked>
    <input type="number" name="brightness" min="1" max="100" value="80">
    <select name="timezone" data-options="timezones"></select>
    <button type="submit">Save</button>
    <button type="submit" name="cancel" value="1">Cancel</button>
</form>
```

```c
#include "settings.h" /* made from settings.html */

void settings_options_timezones(board_setup_options_t *to, const settings_t *now)
{
    board_setup_option(to, "CET-1CEST,M3.5.0,M10.5.0/3", "Berlin");
}

    settings_t settings;
    settings_get(&settings); /* char weather_key[48], bool auto_location, int32_t brightness, char timezone[64] */
    board_setup_start(&(board_setup_t){.name = "CLOCK", .pop = "morphing", .screen = screen, .form = &settings_form});
```

The name of the file gives the names in C, so it must be a name of C of at most 15 characters, the length of a key of
NVS. From `settings.html` the build makes `settings.h` with:

```c
typedef struct settings_t { /* the fields of the form, in their order */ } settings_t;
extern const board_setup_form_t settings_form;
void      settings_get(settings_t *out);      /* the settings as they are kept */
esp_err_t settings_put(const settings_t *in); /* kept anew in NVS */
/* the program gives these when the page asks for them */
void settings_options_x(board_setup_options_t *to, const settings_t *now); /* data-options="x" */
void settings_text_x(char *out, size_t size, const settings_t *now);       /* data-placeholder="x" */
void settings_saved(const settings_t *before, settings_t *after);          /* <form data-saved> */
```

`settings_saved()` cannot refuse a form; it may change `after`, and then a number or a choice out of its limits takes
its start value. It is called for the page only, not for `settings_put()`. On the access point a form sent with another
network is not saved until that network connects, so `settings_saved()` is called once, then, and not for a network
that fails. For the page `settings_saved()`, `settings_options_x()` and `settings_text_x()` run in the task of the HTTP
server, whose stack has 6 KB; `put` of Tcl calls `settings_options_x()` in the task of the script.

`board_setup_settings()`, called by a button or a widget, restarts the device into the settings. `board_setup_start()`
does not return in that boot: the device connects to its network and serves the page there, with its address on the
display as a QR code. Without a display the page is at `http://clock-a1b2c3.local/`, by the name of the device in the
network, and the log prints both addresses.
The page waits for a browser for 5 minutes after it was last opened, or after it came up when nobody opens it; then the
device restarts into the program. When the network does not connect in a minute, over BLE the next boot is the setup by
the phone for 3 minutes, and the network kept stays unless the phone gives another. With the access point the same page
comes up on it at once, with the section Wi-Fi, for the same 5 minutes.

Without a form, or with no network kept, the call starts the setup of the network instead: over BLE for 3 minutes, on
the access point for 5. With `without_network = true` a device that keeps no network runs the program, and this call is
the way to set it up.

| In the form | In the structure |
|---|---|
| `input` `text`, `email`, `url`, `tel`, `search`, and `textarea` | `char name[maxlength + 1]`; `maxlength` is needed |
| `input password` | the same, never shown; an empty one sent leaves it as it is |
| `input checkbox` | `bool`, its start value `checked` |
| `input number`, `range` | `int32_t` from `min` to `max` |
| `select`, `input radio` | `char name[]` for the longest `value`; another value is refused |
| `select data-options="x"` | `char name[64]`; after its own options those of `settings_options_x()` |
| `data-bytes="128"` | on a text, a password or a `textarea`: `char name[129]`, the size in bytes instead of `maxlength`, which counts letters, and one beyond Latin has 2 bytes or more |
| `data-placeholder="x"` | the placeholder is the text of `settings_text_x()` |
| `<form data-saved>` | `settings_saved(before, after)` is called before the settings are kept |
| `host_name` | a text field: the name of the device in the network too, see below |
| `cancel`, `clear_wifi`, `clear_all` | commands: nothing is saved, the network is forgotten, everything is cleared |
| `wifi_ssid`, `wifi_password` | taken by the network section of the access point: an error of the build, with BLE too |

The rules of the page, each checked by the build:

- one form, `method="post"`, with no `action` or `action="/"`, and no `enctype` but the default one;
- every field stands inside the form: the attribute `form` is refused;
- the name of a field is a name of C, not a keyword of C or C++, and no two fields share it;
- a `select` has options and no `multiple`.

Anything else, such as an `input` of a type that is not listed, is an error of the build with the line of the page.
The device puts the values into the page when it serves it: the file opened from the disk shows its own.

`host_name` keeps its ASCII letters and digits; any other run of characters becomes one hyphen, a hyphen at the ends is
dropped, and the name is cut to 32 bytes. An empty one is the device's own, `clock-a1b2c3`.

## Tcl

With `CONFIG_DGX_ENABLE_TCL=y` the Tcl interpreter of DGX has the commands `board_setup`.
`dgx_tcl_init()` adds them itself, so a script run by `dgx_ui_run()` of dgx-ui has them with no call in C.
`board_setup_start()` stays in C and runs before the interpreter; the commands use the form given to it. They run on the
computer too (the linux target of ESP-IDF).

| Command | Does |
|---|---|
| `board_setup connected` | 1 when the device is in its network |
| `board_setup has_time` | 1 when the clock is set from the network |
| `board_setup settings` | restarts into the settings, as `board_setup_settings()` |
| `board_setup get` | the form as a dictionary, each field by its name; a checkbox is 0 or 1, a password in clear text |
| `board_setup put dict` | the fields named take their values, the others stay |

```tcl
set s [board_setup get]
if {[dict get $s brightness] < 10} { board_setup put {brightness 10} }
board_setup put [list weather_key "a1b2 c3d4" auto_location 0]
```

`put` checks a value as the page does: the length in bytes, `min` and `max`, the options of a `select`, those of
`settings_options_x()` too. A field that is not in the form, or a value it refuses, is an error that names the field,
such as `the value of "brightness" is not allowed`, and nothing is written. `put` works as `settings_put()` of C, not as
the page: `settings_saved()` is not called, and an empty password is written empty. Without a form `get` and `put` are
an error. Other errors of `put`: a list of an odd length is `put takes a dictionary of the form's fields`, and NVS that
does not keep the settings gives `the settings are not kept` with the error code `ESP_ERR <name> <number>`.
On the computer `connected` and `has_time` give 1, and `get` and `put` use the NVS of the computer.

## Configuration

The way of the setup is chosen in menuconfig, "Board setup" → "Setup of the network", or in `sdkconfig.defaults` of the
program. Only that way is built in: with the access point the firmware has neither Bluetooth nor network_provisioning. The
component manager downloads network_provisioning, and the build compiles it, with either way; with the access point
nothing of it is linked.

Over BLE:

```
# NimBLE takes less flash and RAM than Bluedroid, which ESP-IDF takes unless told
CONFIG_BT_NIMBLE_ENABLED=y
# Wi-Fi and Bluetooth do not fit into the 1 MB of the default partition table; this one has 1500 KB for the program
CONFIG_PARTITION_TABLE_SINGLE_APP_LARGE=y
```

Bluetooth and security 1 of the setup are turned on by the component. With ESP-IDF 6.1 the test program of `test/build`,
which draws nothing, takes 1234 KB on ESP32-S3, but 1570 KB on C5, 1561 KB on C6 and 1512 KB on C61: more than the 1500
KB of that table. ESP32-C5, C6 and C61 need a partition table of their own, with a larger app partition, and so does a
large program on any chip.

On the access point:

```
# on a chip with BLE; on one without it this is the default
CONFIG_BOARD_SETUP_BY_AP=y
# 16 at least, or the build stops: the portal takes a socket for the DNS, 3 for the HTTP server and up to 7 for
# browsers, and with the 10 ESP-IDF gives a seventh connection of the browsers is closed at once instead of the oldest
# one; a program that uses sockets of its own sets more
CONFIG_LWIP_MAX_SOCKETS=16
# the program gets the 1500 KB of this table instead of 1 MB
CONFIG_PARTITION_TABLE_SINGLE_APP_LARGE=y
```

With ESP-IDF 6.1 the test program of `test/build` on the access point takes 899 KB on ESP32-S2, 930 KB on S3, 996 KB on
C3 and 1090 KB on C6. The 1024 KB of the default table leave a program little room on the first three; ESP32-C6 needs
the large table.

`CONFIG_BOARD_SETUP_QR_IN_LOG=y` prints the QR code to the console as well, for debugging; it is off by default.

## Limits

- The chip needs Wi-Fi of its own: ESP32-P4 is not served. ESP32-S2, which has no BLE, is set up on the access point.
- The page has no password and no encryption: anyone in the network opens it while it is shown. The access point takes
  only those who know `pop`, and the QR code on the display carries it.
- On the computer (the linux target of ESP-IDF) there is nothing to set up: `board_setup_start()` returns true at once.

## License

MIT. `src/qrcodegen/` is the QR Code generator library of Project Nayuki 1.8.0, MIT, its notice in the files.
