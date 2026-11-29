# board-setup

Wi-Fi from a phone, the time from the network and a page of settings, for a program of ESP-IDF.
[По-русски](README-ru.md)

A device that keeps no network shows a QR code on its display. The application ESP BLE Provisioning of Espressif (Google
Play, App Store) reads it, and the phone gives the device a network over BLE. The device keeps the network, restarts and
runs the program: connected in the background, its clock set from a time server. Bluetooth works only during the setup,
so the program has its memory.

CHANGES.md tells, for each version, the chips and
the versions of ESP-IDF it was built for and what it was tried on.

## Use

```yaml
# main/idf_component.yml
dependencies:
  jef-sure/board-setup: "^0.0.2"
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

- `name` gives the device its names by the last three bytes of its MAC address: `CLOCK-A1B2C3` over BLE, `clock-a1b2c3`
  in the network.
- `pop` is the proof of possession. The QR code carries it, so it is no secret: it pairs the phone with this device.
- `screen` is a `dgx_screen_t *` of [jef-sure/dgx](https://components.espressif.com/components/jef-sure/dgx), which the
  component brings. NULL: no picture, and the device is chosen in the application by its name, with the proof of
  possession typed.
- The setup waits for the phone without a limit. A wrong password is shown, and the phone may send another network.
- The time zone is the program's: `TZ`, as above.

`board_setup_start()` returns false when the radio or the setup does not start; the log names the call that failed.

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

`board_setup_settings()`, called by a button or a widget, restarts the device into the page. It waits for a browser for 5
minutes; the next boot is the program. With `without_network = true` a device that keeps no network runs the program, and
this call starts the setup by the phone.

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

Anything else, as a type that is not listed, is an error of the build with the line of the page. The values are in the page
when it is sent: the page opened from the disk shows its own.

## Configuration

In `sdkconfig.defaults` of the program:

```
# NimBLE takes less flash and RAM than Bluedroid, which ESP-IDF takes unless told
CONFIG_BT_NIMBLE_ENABLED=y
# Wi-Fi and Bluetooth do not fit into the 1 MB of the default partition table; a larger program, or an ESP32-C5, C6 or C61,
# takes a table of its own
CONFIG_PARTITION_TABLE_SINGLE_APP_LARGE=y
```

Bluetooth and security 1 of the setup are turned on by the component. `CONFIG_BOARD_SETUP_QR_IN_LOG=y` prints the QR code
to the console as well, for debugging; it is off by default.

## Limits

- The chip needs Wi-Fi and BLE: ESP32-S2 (no BLE) and ESP32-P4 (no radio of its own) are not served.
- The page has no password and no encryption: anyone in the network opens it while it is shown.
- On the computer (the linux target of ESP-IDF) there is nothing to set up: `board_setup_start()` returns true at once.

## License

MIT. `src/qrcodegen/` is the QR Code generator library of Project Nayuki 1.8.0, MIT, its notice in the files.
