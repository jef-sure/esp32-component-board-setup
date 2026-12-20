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
    /* the display and its touch are started before */
    board_setup_start(&(board_setup_t){.name = "CLOCK", .pop = "morphing", .screen = screen});
    /* the program: there may be no connection yet, board_setup_connected() and board_setup_has_time() say */
}
```

- `name` gives the device its names by the last three bytes of its MAC address: `CLOCK-A1B2C3` over BLE or as the access
  point, `clock-a1b2c3` in the network.
- `pop` is the proof of possession. The QR code carries it, so it is no secret: it pairs the phone with this device.
  Over BLE neither `pop` nor `name` may have `"` or `\`, or the setup does not start. On the access point `pop` is the
  password of the access point, any characters, and must have 8 to 63 of them.
- `screen` is a `dgx_screen_t *` of [jef-sure/dgx](https://components.espressif.com/components/jef-sure/dgx), which the
  component brings. NULL: no picture. Over BLE the device is then chosen in the application by its name, with the proof
  of possession typed; on the access point the phone joins it by its name, with `pop` as the password.
- The setup waits for the phone without a limit. A wrong password is shown, and the phone may send another network.
- The time zone is the program's: `TZ`, as above.

`board_setup_start()` returns false when the radio or the setup does not start, or when `pop` does not fit the access
point; the log names the reason.

## The access point

The access point `CLOCK-A1B2C3` uses WPA2 with `pop` as its password. The display shows the QR code
`WIFI:T:WPA;S:CLOCK-A1B2C3;P:morphing;;`, which the camera of a phone reads to join the network. Without a display the
network is chosen in the phone's list by its name, and `pop` is typed as the password.

Then the phone opens the page by itself: the device answers every DNS question with its own address, and the addresses
by which Android, Apple and Windows check the internet are redirected to the page. If it does not open, the page is at
`http://192.168.4.1/`.

On the page are the network and its password, and below them the form of the program, when it has one. The field of the
network offers the networks found around the device; a name that is not valid UTF-8 is not offered, because a browser
would change its bytes. Any name can be typed.

- A network is tried with the access point still up. Meanwhile the page says "Connecting to the network…" and reloads
  itself. A network that connects is kept with the values of the form, and the device restarts. One that does not brings
  the page back with the reason (wrong password, no such network, no connection) and the values typed.
- A network with an empty password is tried as an open one.
- The network the device already has, with the password left empty, is not tried: the form is saved at once. So the
  settings are changed without typing the password of the network again.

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

`board_setup_settings()`, called by a button or a widget, restarts the device into the page, served in its network, with
its address on the display as a QR code. It waits for a browser for 5 minutes after the page was last opened; the next
boot is the program. When the network is not reached in a minute, over BLE the next boot is the setup by the phone for 3
minutes, and the network kept stays unless the phone gives another. With the access point the same page comes up on it
at once, with the network section, for the same 5 minutes. With `without_network = true` a device that keeps no network
runs the program, and this call starts the setup.

| In the form | In the structure |
|---|---|
| `input` `text`, `email`, `url`, `tel`, `search`, and `textarea` | `char name[maxlength + 1]`; `maxlength` is needed |
| `input password` | the same, never shown; an empty one sent leaves it as it is |
| `input checkbox` | `bool`, its start value `checked` |
| `input number`, `range` | `int32_t` from `min` to `max` |
| `select`, `input radio` | `char name[]` for the longest `value`; another value is refused |
| `select data-options="x"` | `char name[64]`; after its own options those of `settings_options_x()` |
| `data-bytes="128"` | the size of a text in bytes: `maxlength` counts letters, and one beyond Latin has 2 bytes or more |
| `data-placeholder="x"` | the placeholder is the text of `settings_text_x()` |
| `<form data-saved>` | `settings_saved(before, after)` is called before the settings are kept |
| `host_name` | the name of the device in the network too |
| `cancel`, `clear_wifi`, `clear_all` | commands: nothing is saved, the network is forgotten, everything is cleared |
| `wifi_ssid`, `wifi_password` | taken by the network section of the access point: an error of the build, with BLE too |

Anything else, as a type that is not listed, is an error of the build with the line of the page. The values are in the page
when it is sent: the page opened from the disk shows its own.

## Tcl

With `CONFIG_DGX_ENABLE_TCL=y` (DGX 0.12.21 or later) the Tcl interpreter of DGX has the commands `board_setup`.
`dgx_tcl_init()` adds them itself, so a script run by `dgx_ui_run()` of dgx-ui has them with no call in C.
`board_setup_start()` stays in C and runs before the interpreter; the commands use the form given to it.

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
an error. On the computer `connected` and `has_time` give 1, and `get` and `put` use the NVS of the computer.

## Configuration

The way of the setup is chosen in menuconfig, "Board setup" → "Setup of the network", or in `sdkconfig.defaults` of the
program. Only that way is built in: with the access point the firmware has neither Bluetooth nor network_provisioning.

Over BLE:

```
# NimBLE takes less flash and RAM than Bluedroid, which ESP-IDF takes unless told
CONFIG_BT_NIMBLE_ENABLED=y
# Wi-Fi and Bluetooth do not fit into the 1 MB of the default partition table; a larger program, or an ESP32-C5, C6 or C61,
# takes a table of its own
CONFIG_PARTITION_TABLE_SINGLE_APP_LARGE=y
```

Bluetooth and security 1 of the setup are turned on by the component.

On the access point:

```
# on a chip with BLE; on one without it this is the default
CONFIG_BOARD_SETUP_BY_AP=y
# the portal takes a socket for the DNS, 3 for the HTTP server and up to 7 for browsers; ESP-IDF gives 10
CONFIG_LWIP_MAX_SOCKETS=16
```

ESP-IDF 5.5 warns "Missing kconfig option" once at the first configuration: the manifest of the component asks for the
way of the setup before it is known. The build goes on.

`CONFIG_BOARD_SETUP_QR_IN_LOG=y` prints the QR code to the console as well, for debugging; it is off by default.

## Limits

- The chip needs Wi-Fi of its own: ESP32-P4 is not served. ESP32-S2, which has no BLE, is set up on the access point.
- The page has no password and no encryption: anyone in the network opens it while it is shown. The access point takes
  only those who know `pop`, and the QR code on the display carries it.
- On the computer (the linux target of ESP-IDF) there is nothing to set up: `board_setup_start()` returns true at once.

## License

MIT. `src/qrcodegen/` is the QR Code generator library of Project Nayuki 1.8.0, MIT, its notice in the files.
