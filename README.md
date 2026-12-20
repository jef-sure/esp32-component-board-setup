# board-setup

Wi-Fi from a phone, the time from the network and a page of settings, for a program of ESP-IDF.
[По-русски](https://github.com/jef-sure/esp32-component-board-setup/blob/main/README-ru.md)

A program of ESP-IDF usually takes all of its settings from `sdkconfig`: the Wi-Fi network and its password, and
whatever the program itself needs set - the keys of services, a city, a time zone, the brightness, a name of the
device. They are described in Kconfig, set in menuconfig, and the program uses them as constants from `sdkconfig.h`,
compiled in. The scheme is fine for a personal project, but to give a device - a clock, a weather station, a display on
a wall - to someone as a gift, you have to either teach that person to compile the firmware or ask them for their Wi-Fi
and its password, and for everything else the program needs.

board-setup keeps all of that out of the firmware. The project configuration holds only the hardware; the network and
the settings of the program are kept in NVS on the device and survive reflashing. They are set in two places, and
neither needs a computer: the Wi-Fi network from a phone - in its browser on an access point of the device, or over BLE
with the ESP BLE Provisioning app of Espressif - and the rest on a web page that the device serves itself. Once
connected, the device sets its clock from a time server. The program, in C or in Tcl, only reads its settings.

The page is an ordinary HTML file of the program, with its form: you can open it from disk, edit it in any editor and
hand it to a web designer. At build time it is cut into pieces around the values of the form, and the device sends it
from flash, the values put in.

On first power-up the program finds that it has no network and shows a QR code: for the phone's camera, which joins the
access point of the device and opens the page to choose the network, with the form of the program below it, or for the
ESP BLE Provisioning app. Once Wi-Fi is set, the device restarts in that network and runs the program. The rest of the
settings, such as the location or the key of a weather service, are entered through a web interface. To turn it on, the
owner presses a button of the program: the device restarts, joins its network and shows a QR code with the address of
the page, and the same address as text. As soon as the form is sent, the web interface turns off and the device restarts
with the new settings.

The way the phone gives the network is chosen at build time:

- On an access point of the device, the default on chips without BLE, such as ESP32-S2. The display shows the QR code of
  the access point; the phone's camera reads it and joins, and the page to choose the network opens by itself, as a
  captive portal. No application is needed.
- Over BLE, the default on chips that have it. The display shows a QR code; the application ESP BLE Provisioning of
  Espressif (Google Play, App Store) reads it, and the phone gives the device a network over BLE.

The access point or Bluetooth works only during the setup, so the program has its memory.

## Use

```yaml
# main/idf_component.yml
dependencies:
  jef-sure/board-setup: "^0.1.0"
```

The first build needs a few lines in `sdkconfig.defaults`: over BLE a larger partition table, on the access point 16
sockets, or the build stops. They are listed in [Configuration](https://github.com/jef-sure/esp32-component-board-setup/blob/main/README.md#configuration).

```c
#include <stdlib.h>
#include <time.h>

#include "board_setup.h"

extern dgx_screen_t *screen; /* the program's display, started before; NULL without one */

void app_main(void)
{
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
    tzset();
    board_setup_start(&(board_setup_t){.name = "CLOCK", .pop = "morphing", .screen = screen});
    /* the program: there may be no connection yet, board_setup_connected() and board_setup_has_time() say */
}
```

- `name` gives the device its names by the last three bytes of its MAC address: `CLOCK-A1B2C3` over BLE or as the access
  point, and `clock-a1b2c3` in the network: the router is given this name, and mDNS answers for `clock-a1b2c3.local`.
  With the suffix the name has at most 29 bytes, so `name` has at most 22; a longer one makes `board_setup_start()`
  return false.
- `pop` is the proof of possession. The QR code carries it, so it is no secret: it pairs the phone with this device.
  Over BLE neither `pop` nor `name` may have `"` or `\`, and the text of the QR code with both must fit into 160 bytes,
  or the setup does not start. On the access point `pop` is the password of the access point, any characters, 8 to 63
  bytes long. Over BLE the log prints `pop` at the Info level. On the access point it prints the name of the access
  point and the address of the page at the Info level, and the password only at the Debug level.
- `screen` is a `dgx_screen_t *` of [jef-sure/dgx](https://components.espressif.com/components/jef-sure/dgx), which the
  component brings: 0.12.21 or a later 0.12. The setup only draws on it; no touch panel is needed. NULL: no picture.
  Over BLE the device is then chosen in the application by its name, with the proof of possession typed; on the access
  point the phone joins it by its name, with `pop` as the password.
- `ntp` is the time server; NULL is `pool.ntp.org`.
- `form` is the page of settings, `&settings_form` made from the program's HTML form; NULL: no page. See
  [The page of settings](https://github.com/jef-sure/esp32-component-board-setup/blob/main/README.md#the-page-of-settings).
- `without_network = true` lets a device that keeps no network run the program without one; the setup is then started
  by `board_setup_settings()`.
- The time zone is the program's: `TZ`, as above.

With a network kept, `board_setup_start()` connects in the background and returns true at once. With none it does not
return: it waits for the phone or the browser without a limit, and restarts the device once a network is kept. A wrong
password does not end the setup: the display says "no connection, try again", and the phone may send another network.
With `without_network = true` it returns false at once instead, and the program runs without a network.

`board_setup_start()` also returns false, and the log names the reason, when `name` or `pop` is NULL, `name` is too
long, NVS, the radio or the setup does not start, or `pop` does not fit the way of the setup. The program then runs
without a network.

`board_setup_start()` sets up what Wi-Fi needs: NVS (erased and set up again when it has no free pages or was written by
a newer version), esp_netif, the default event loop, the default station interface, Wi-Fi as a station, mDNS and SNTP.
It keeps its own values in the NVS namespaces `board_setup` and `board_setup_st`. The program may create the default
event loop before the call, but does not set up Wi-Fi, mDNS or SNTP again. Wi-Fi runs without power saving. The call
comes early in `app_main()`: the access point takes a task of 6 KB for the HTTP server, one of 3 KB for the DNS and 11
sockets, until the restart.

## The access point

The access point `CLOCK-A1B2C3` uses WPA2 with `pop` as its password and takes at most 4 phones at a time. The display
shows the QR code `WIFI:T:WPA;S:CLOCK-A1B2C3;P:morphing;;` titled "Wi-Fi: scan with the camera", which the camera of a
phone reads to join the network; `;`, `,`, `:`, `"` and `\` in the name or in `pop` are escaped with `\` in it. Without a
display the network is chosen in the phone's list by its name, and `pop` is typed as the password.

Then the phone opens the page by itself: the device answers every DNS question with its own address, and the addresses
by which Android, Apple and Windows check the internet are redirected to the page. The access point has the address
`4.3.2.1` (netmask 255.255.255.0, the phones get 4.3.2.x), not 192.168.4.1 of ESP-IDF: Android takes the answer to its
check only when the name it checks resolves to a public address; with a private one it shows "No internet connection"
and does not offer to sign in to the network. When the page does not open, the display helps: once a phone is on the
access point, the QR code of the network is replaced by the QR code of the page, titled "Open the page", with
`http://4.3.2.1/` under it. When the last phone leaves, the code of the network comes back, but not while a network is
tried: the phone may leave the access point for a while then and come back. Once the network has connected and is kept,
the display shows "connected, restarting…" with no code, and the device restarts into the program.

The page starts with the section Wi-Fi, and below it is the form of the program, when it has one. The section and the
messages of the portal are in English.

- The link "Look for networks again" stands at the top right of the section and opens the page anew. Opening the page
  starts a scan, at most once in 10 seconds, and the list shows the last scan finished. The first page waits up to 4
  seconds for the first scan, so it does not come up empty while the networks are still being looked for. When the
  first scan takes longer, as on a chip that also looks at 5 GHz, the section says "Looking for networks…", and the
  link brings the list.
- The networks found around the device are rows of radio buttons, at most 20, the strongest first, each the full width
  of the page: the name, the signal as bars (4 at -55 dBm and stronger, 3 down to -65 dBm, 2 down to -75 dBm, 1 below;
  the value in dBm is the hint of the bars) and a lock, or "open" for a network without a password. Hidden networks and
  repeated names are left out, and so is a name that is not valid UTF-8, because a browser would change its bytes. With
  none found the section says "No networks found.".
- The network the device has is chosen already: in the list, or, when the scan has not found it, in a row of its own
  above the list, with "not found" in place of the signal.
- The field "Other network" below the list takes a network that is not in it, such as a hidden one. The browser lets
  32 characters be typed there; a name longer than 32 bytes gets "no such network". A name typed there is taken instead
  of the one chosen in the list.
- Then the password, up to 64 characters, and the checkbox "Show the password". A password of 1 to 7 bytes is
  refused at once as "wrong password"; one of 64 characters is taken only as a key in hex.

The section is a `<fieldset class="board-setup-wifi" id="board-setup-wifi">` with a small style of its own: rows 44 px
high, the fields the full width, the font of the page. Every rule of the style begins with `.board-setup-wifi`, so it
changes nothing else on the page, and the program's CSS can change the section through the same class. The style of the
section stands in the body, after the styles of the head, so a rule of the program needs a more specific selector to
win, such as `form .board-setup-wifi .net`. The page of the program should have `<meta name="viewport"
content="width=device-width, initial-scale=1">` in its head, or a phone shows it as a shrunk desktop page. A program
without a form gets a page of the component itself, with the system font in a column of 28rem and a button "Connect"
the full width. The short pages of the component, "Connecting to the network…" and the outcomes, look the same.

When the form is sent:

- A network is tried with the access point still up, for 20 seconds at most. Meanwhile the page says "Connecting to the
  network…" and reloads itself. The access point follows the station to the channel of the router, so the phone may
  lose the page for a while; it joins again and the page comes back.
- A network that connects is kept with the values of the form. The page says "Connected. The device restarts.", and the
  device restarts; when the values cannot be kept, the page says "Connected, but the settings are not saved. The device
  restarts." One that does not connect brings the page back with the reason (wrong password, no such network, no
  connection) and the values typed, and the network tried is chosen again: in the list, or in a row of its own when it
  is not listed. The display says "no connection, try again".
- The reason, like "Choose a network." below, stands first in the section Wi-Fi, in a box with a red bar at its left
  (`<p class="problem" role="alert">`), and the page opens scrolled to the section (`/#board-setup-wifi`, the id of
  the fieldset), so the reason is seen even below a long form.
- A network with an empty password is tried as an open one.
- The network the device already has, with the password left empty, is not tried: the form is saved at once, and the
  device restarts. So the settings are changed without typing the password of the network again. A form with no
  network chosen keeps the network too.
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
    <input type="text" name="host_name" maxlength="32">
    <input type="text" name="weather_key" maxlength="47">
    <input type="checkbox" name="auto_location" checked>
    <input type="number" name="brightness" min="1" max="100" value="80">
    <select name="timezone" data-options="timezones">
        <option value="UTC0">UTC</option>
    </select>
    <label><input type="checkbox" name="clear_wifi"> Forget the Wi-Fi network</label>
    <button type="submit">Save</button>
    <button type="submit" name="cancel" value="1">Cancel</button>
</form>
```

```c
#include <stdlib.h>
#include <time.h>

#include "board_setup.h"
#include "settings.h" /* made from settings.html */

extern dgx_screen_t *screen;

/* the options after UTC, when the page is served, and to check a time zone sent */
void settings_options_timezones(board_setup_options_t *to, const settings_t *now)
{
    board_setup_option(to, "CET-1CEST,M3.5.0,M10.5.0/3", "Berlin");
    board_setup_option(to, "MSK-3", "Moscow");
}

void app_main(void)
{
    settings_t settings;
    /* char host_name[33], char weather_key[48], bool auto_location, int32_t brightness, char timezone[64] */
    settings_get(&settings);
    setenv("TZ", settings.timezone, 1);
    tzset();
    board_setup_start(&(board_setup_t){.name = "CLOCK", .pop = "morphing", .screen = screen, .form = &settings_form});
    /* the program uses settings.brightness, settings.weather_key and the rest */
}
```

The values written in the HTML - `value`, `checked`, `selected`, or the first option - are the start values: the
structure has them until something is saved, and `clear_all` brings them back. When the device serves the page, it puts
the values kept in NVS in their place, so the page shows what is saved; the file opened from the disk shows the start
values. A form sent is saved in NVS, the device restarts, and `settings_get()` gives the new values in the next boot.

The options of `<select data-options="timezones">` come from the program: after the page's own `UTC`,
`settings_options_timezones()` adds its own each time the page is served, and the option kept is marked selected. The
same function is asked again to check a value sent. The value of the option chosen is what the program reads in
`settings.timezone`; for a time zone it goes into `TZ`, as above.

`host_name` gives the device its name in the network, and `clear_wifi` forgets the network so that another one can be
chosen; both are told below.

The name of the file gives the names in C, so it must be a C identifier of at most 15 characters, the length of a key
of NVS. From `settings.html` the build makes `settings.h` and `settings.c` in the build directory and compiles them into
the component that calls `board_setup_form()`; the directory of the header is public, so the components that require
that one include `settings.h` too. That component needs a source file of its own: a component without any is an
interface library, which takes no sources. `settings.h` brings `board_setup_form.h`, not `board_setup.h`. It has:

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

`settings_options_x()` gives the options of the page, and is also called to check every value sent for that field.
`settings_text_x()` writes into a buffer of 128 bytes.

`settings_saved()` cannot refuse a form; it may change `after`, and then a number out of its limits, or a choice out of
the page's own list, takes its start value; a choice of `data-options` is not checked again. It is called for the page
only, not for `settings_put()`. On the access point a form sent with another network is not saved until that network
connects, so `settings_saved()` is called once, then, and not for a network that fails. For the page
`settings_saved()`, `settings_options_x()` and `settings_text_x()` run in the task of the HTTP server, whose stack has
6 KB. The one exception is logged: when the server takes no more work at the moment a network connects, the settings
are saved in the task that called `board_setup_start()`. `put` of Tcl calls `settings_options_x()` in the task of the
script.

When the form is sent, the device saves it and restarts with the settings, and the page says "The settings are saved.
The device restarts with them.", or "Nothing is changed. The device restarts." when nothing is. A value the form does
not take, such as a number out of its limits, gets a plain page "Nothing is saved. Go back and correct the field:
brightness", and nothing is saved.

`board_setup_settings()`, called by a button or a widget, restarts the device into the settings. `board_setup_start()`
does not return in that boot: the device connects to its network and serves the page there, with its address on the
display as a QR code titled "Settings", and the address and the signal in dBm under it. Without a display the page is
at `http://clock-a1b2c3.local/`, by the name of the device in the network, and the log prints both addresses.
The page waits for a browser for 5 minutes after it was last opened, or after it came up when nobody opens it; then the
device restarts into the program. When the network does not connect in a minute, over BLE the next boot is the setup by
the phone for 3 minutes, and the network kept stays unless the phone gives another. With the access point the same page
comes up on it at once, with the section Wi-Fi, for the same 5 minutes, its QR code titled "Settings: scan with the
camera".

The page in the home network has no section Wi-Fi: another network is chosen with the command `clear_wifi`, as in the
example, or when the network kept is not reached.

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
| `select data-options="x"` | `char name[64]`; after its own options those of `settings_options_x()`, each value at most 63 bytes |
| `data-bytes="128"` | on a text, a password or a `textarea`: `char name[129]`, the size in bytes instead of `maxlength`, which counts characters, and a letter outside ASCII takes 2 to 4 bytes |
| `data-placeholder="x"` | the placeholder is the text of `settings_text_x()` |
| `<form data-saved>` | `settings_saved(before, after)` is called before the settings are kept |
| `host_name` | a text field: the name of the device in the network too, see below |
| `input` `hidden`, `submit`, `button`, `reset`, `image`, and the element `<button>` | accepted and not kept |
| `cancel`, `clear_wifi`, `clear_all` | commands, see below |
| `wifi_ssid`, `wifi_password` | taken by the network section of the access point: an error of the build on any element, with BLE too |

A command is a submit button, an `<input type="submit">` or a `<button>`, or a checkbox, with any value:

- `cancel`: nothing is saved, and the device restarts;
- `clear_wifi`: the form is saved, the network is forgotten, and the device restarts into the setup of the network, or
  with `without_network = true` into the program without a network;
- `clear_all`: the settings and the network are erased, and the device restarts as a new one.

The rules of the page, each checked by the build:

- one form, `method="post"`, with no `action` or `action="/"`, and no `enctype` but the default one;
- every field stands inside the form: the attribute `form` is refused;
- the name of a field is a C identifier, not a keyword of C or C++, and no two fields share it;
- a `select` has options and no `multiple`.

Anything else, such as an `input` of a type that is not listed, is an error of the build with the line of the page.
The device puts the values into the page when it serves it: the file opened from the disk shows its own.

`host_name` keeps its ASCII letters and digits; any other run of characters becomes one hyphen, a hyphen at the ends is
dropped, and the name is cut to 32 bytes. An empty one is the device's own, `clock-a1b2c3`.

### How the page is made

A web page on a microcontroller is usually either entirely static or assembled in C from scraps of HTML in `printf`,
and then it can neither be opened in a browser nor handed to a web designer. Here the page is an ordinary HTML file:
it is opened from disk, edited in any editor, and the values of its fields are those it starts with.

At build time `tools/board_setup_form.py` reads the page with the HTML parser of Python. Each field of the form becomes
a field of the structure, with its kind, its size, its limits, its start value and its allowed choices. At each place
where a value belongs the HTML is cut, and the pieces become a table of pairs "constant piece of HTML, what to put after
it". The places are found from the form itself: nothing in the page is marked by hand. Comments are dropped, and a run
of spaces and line breaks becomes one space, except inside `script`, `style`, `pre` and `textarea`.

A request for the page is served by walking the table: a piece, then the value kept in NVS with `&`, `<`, `>` and both
quotes as entities, or ` checked` and ` selected`, the options of the program, or the section Wi-Fi. The pieces go out
chunked, straight from flash; the page is never assembled in memory, only collected a kilobyte at a time.

The form sent comes back as the body of a POST and is taken apart in place, in the string received: `%XX` and `+` are
decoded where they lie. Each value is checked by the rules of its field - the bytes, the range, the choices - and the
first that fails is named on the page. When nothing differs from what is kept, nothing is written.

The settings are kept in NVS as one record, each field by its name. So the form may gain, lose and reorder its fields
from one version of the firmware to the next, and the others keep their values; a field renamed loses its value.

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
| `board_setup put dict` | the fields named take their values, the others stay; a checkbox takes any Tcl boolean |

```tcl
set s [board_setup get]
if {[dict get $s brightness] < 10} { board_setup put {brightness 10} }
board_setup put [list weather_key "a1b2 c3d4" auto_location 0]
```

`put` checks a value as the page does: the length in bytes, `min` and `max`, the options of a `select`, those of
`settings_options_x()` too. A field that is not in the form is the error `no field "x" in the form`, a value it refuses
is `the value of "brightness" is not allowed`, and nothing is written. `put` works as `settings_put()` of C, not as the
page: `settings_saved()` is not called, and an empty password is written empty. Without a form `get` and `put` give
`no form: board_setup_start() was given none`. Other errors of `put`: a list of an odd length is `put takes a dictionary
of the form's fields`, and NVS that does not keep the settings gives `the settings are not kept` with the error code
`ESP_ERR <name> <number>`. On the computer `connected` and `has_time` give 1, and `get` and `put` use the NVS of the
computer.

## Configuration

The way of the setup is chosen in menuconfig, "Component config" → "Board setup" → "Setup of the network", or in
`sdkconfig.defaults` of the program. Only that way is built in: with the access point the firmware has neither Bluetooth
nor network_provisioning. The component manager downloads network_provisioning, and the build compiles it, with either
way; with the access point nothing of it is linked.

Over BLE:

```
# NimBLE takes less flash and RAM than Bluedroid, which ESP-IDF takes unless told
CONFIG_BT_NIMBLE_ENABLED=y
# Wi-Fi and Bluetooth do not fit into the 1 MB of the default partition table; this one has 1500 KB for the program
CONFIG_PARTITION_TABLE_SINGLE_APP_LARGE=y
```

Bluetooth and security 1 of the setup are turned on by the component. With ESP-IDF 6.1 the test program of `test/build`,
which draws nothing, takes 1234 KB on ESP32-S3, but 1570 KB on C5, 1561 KB on C6 and 1512 KB on C61: more
than the 1500 KB of that table. ESP32-C5, C6 and C61 need a partition table of their own, with a larger app partition,
and so does a large program on any chip.

The display over BLE is titled "Wi-Fi: ESP BLE Provisioning". Without the QR code, the application lists only devices
whose names begin with `PROV_`: on the screen of that list the Android application shows the line "Prefix" with the
button "Change", where the prefix is set to the program's `name`, such as `CLOCK-`. The iOS application filters by the
same prefix by default.

On the access point:

```
# on a chip with BLE; on one without it this is the default
CONFIG_BOARD_SETUP_BY_AP=y
# 16 at least, or the build stops: the portal takes 11, a socket for the DNS, 3 for the HTTP server and up to 7 for
# browsers; with fewer than 11 a new connection of a browser is closed at once instead of the oldest one, and 16
# leave the program a few; a program that uses more sockets of its own sets more
CONFIG_LWIP_MAX_SOCKETS=16
# the program gets the 1500 KB of this table instead of 1 MB
CONFIG_PARTITION_TABLE_SINGLE_APP_LARGE=y
```

With ESP-IDF 6.1 the test program of `test/build` on the access point takes 904 KB on ESP32-S2, 934 KB on S3,
1000 KB on C3 and 1095 KB on C6. The 1024 KB of the default table leave a program little room on the first three;
ESP32-C6 needs the large table.

`CONFIG_BOARD_SETUP_QR_IN_LOG=y` prints the QR code to the console as well, for debugging; it is off by default.

## Limits

- The chip needs Wi-Fi of its own: ESP32-P4 is not served. ESP32-S2, which has no BLE, is set up on the access point.
- The page has no password and no encryption: anyone in the network opens it while it is shown. The access point takes
  only those who know `pop`, and the QR code on the display carries it.
- On the computer (the linux target of ESP-IDF) there is nothing to set up: `board_setup_start()` returns true at once.

## License

MIT. `src/qrcodegen/` is the QR Code generator library of Project Nayuki 1.8.0, MIT, its notice in the files.
