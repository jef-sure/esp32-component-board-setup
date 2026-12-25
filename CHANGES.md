# Changes

## 0.2.0 - 2026-12-25

- DGX 0.13.0 or a later 0.13 is needed, instead of 0.12.21. The calls, the form, the page and the Tcl commands
  `board_setup` are those of 0.1.0, and the settings and the network a device keeps are read as before. A program that
  stays on DGX 0.12 stays on board-setup 0.1.
- DGX 0.13 changes calls of its own, so a program moves its own code with this version: the constructors of displays
  and buses take other arguments, names deprecated in 0.12 are gone, some calls return `esp_err_t` in place of `bool`,
  which the compiler does not notice, and the Tcl commands that draw have new names, `dgx text draw` for `dgx text`
  among them. What to write instead is in
  [The API of DGX 1.0](https://github.com/jef-sure/esp32-component-dgx/blob/main/docs/changes-1.0-en.md) and, for Tcl,
  in the [changes of DGX 0.13.0](https://github.com/jef-sure/esp32-component-dgx/blob/main/CHANGES.md).
- Built with DGX 0.13.0 of the registry: with ESP-IDF 6.1 for ESP32 over BLE and on the access point, with Tcl and
  without, for S3 with Tcl both ways, for S2, C3 and C6 on the access point, and for the computer with Tcl, where the
  tests of the commands pass; with 5.5.5 for ESP32 on the access point and S3 over BLE. Not tried on a board.

## 0.1.0 - 2026-12-20

- The setup on an access point of the device, chosen at build time instead of BLE: `CONFIG_BOARD_SETUP_BY_AP`, the
  default on chips without BLE. The access point `<name>-XXYYZZ` uses WPA2 with `pop` as its password, which must then
  be 8 to 63 bytes long; its QR code is read by the phone's camera. The access point has the public address 4.3.2.1,
  because Android takes the answer to its internet check only when the name it checks resolves to a public address. The
  device answers every DNS question with that address and redirects the internet checks of Android, Apple and Windows,
  so the page opens by itself; once a phone has joined, the display shows the QR code of the page `http://4.3.2.1/`
  instead. On the page are the networks around as rows with the signal in bars and a lock, the network the device has
  in a row of its own when the scan has not found it, a field for one not in the list, such as a hidden one, and the
  password, above the form of the program; the section is a fieldset of the class `board-setup-wifi` with a style of
  its own, made for a phone. A network is tried with the access point up and kept only when it connects; the network
  the device has, with the password left empty, is not tried, and the form is saved. On the first setup a form with no
  network chosen is not saved: the page asks to choose one. With the access point the firmware has no Bluetooth and no
  network_provisioning.
- A program of 0.0.2 moved to the access point needs a `pop` of 8 to 63 bytes, or `board_setup_start()` returns false,
  and `CONFIG_LWIP_MAX_SOCKETS` of 16 or more, or the build stops: the portal takes 11 sockets, and 16 leave the
  program a few.
- DGX 0.12.21 or a later 0.12 is needed, instead of 0.12.13.
- `board_setup_settings()` on the access point: when the network is not reached in a minute, the same page comes up on
  the access point, for 5 minutes after it was last opened.
- ESP32-S2 is served, set up on the access point.
- `wifi_ssid` and `wifi_password` are reserved names of the form, as `cancel`, `clear_wifi` and `clear_all` are, with
  either way of the setup: a page with such a field, a hidden input or a button among them, which built before, now
  stops the build. A command on an element that is not a checkbox or a submit button stops it too. The values of
  hidden inputs and named buttons count in the longest form a browser may send.
- The header made by `board_setup_form()` is public: the components that require the component of the page include
  it too.
- Over BLE the memory of Bluetooth goes to the heap when `board_setup_start()` returns false too, as it did when it
  returned true.
- The Tcl commands `board_setup` with `CONFIG_DGX_ENABLE_TCL`: `connected`, `has_time`, `settings`, and `get` and
  `put` of the form as a dictionary. `put` works as `settings_put()`.
- Tried on a CYD (ESP32-2432S028, ESP32-D0WD-V3) with ESP-IDF 6.1 and a Samsung phone on Android 17: the phone opened
  the page by itself on the access point 4.3.2.1, and the QR code of the page replaced the one of the network when it
  joined; the networks around were listed with their signal and lock, and a form sent with no network chosen got the
  box "Choose a network." at the top of the section; a wrong password gave "Connecting to the network…", then the page
  again with the reason; the right one connected, the display said "connected, restarting…", the network was written to
  flash, and the device came back in it with the time from the network. `board_setup_settings()`, which the program on
  the board calls on its button BOOT, restarted the device into the page of settings in the home network, opened by its
  QR code and by `http://<host_name>.local/`; a value changed there (the brightness, 80 to 60) went through
  `settings_saved()` and was read back after the restart; `clear_wifi` sent there restarted the device into the access
  point, and its page came up with the checkbox `clear_wifi` cleared.
- Built with ESP-IDF 6.1 for ESP32 and S3 over BLE and on the access point, for S2, C3 and C6 on the access point, for
  S3 with Tcl both ways, and for the computer with Tcl, where the commands are tested with a form and without one
  (`test/tcl`); with 5.5.5 for ESP32, S3 and C3 over BLE and on the access point, and for S2 on the access point. Over
  BLE the test program for C5, C6 and C61 compiles with 6.1 but is larger than the 1500 KB app partition of the large
  table. The form and the texts of the portal (the DNS answer, the QR code, the network section of the page) are tested
  on the computer (`test/host`).

## 0.0.2 - 2026-11-29

- The page of settings. `board_setup_form(settings.html)` in CMake makes a structure, its record in NVS and the page
  itself from the HTML form of the program: `settings_t`, `settings_get()`, `settings_put()`, `settings_form`. A record
  keeps each field by its name, so the form may gain, lose and reorder its fields; a field renamed loses its value.
- `board_setup_settings()` restarts into the page, with its address on the display as a QR code; with no network kept, or
  none reached in a minute, into the setup by the phone. `form` and `without_network` of `board_setup_t`.
- The network kept is put aside while the phone gives another one, and taken back when none is accepted.
- mDNS: the device is `<name>.local`, its name the field `host_name` of the form when it has one.
- Built with ESP-IDF 6.1 for ESP32, S3, C2, C3, C5, C6, C61 and for the computer, with 6.0.3 for S3, and with 5.5.5 for
  ESP32, S3 and C3. The form is tested on the computer (`test/host`), and the page was served there by `esp_http_server`
  of ESP-IDF 6.1 and opened in a browser.

## 0.0.1 - 2026-11-28

- `board_setup_start()`: a device that keeps no network shows a QR code on its display, takes a network over BLE from the
  application ESP BLE Provisioning and restarts with it; with a network kept it connects in the background, keeps the
  connection and sets the system clock by SNTP. `board_setup_connected()` and `board_setup_has_time()` tell the state.
- The QR code and the state of the setup are drawn by DGX 0.12.13 or a later 0.12. `CONFIG_BOARD_SETUP_QR_IN_LOG` prints
  the code to the console too, for debugging.
- Built with ESP-IDF 6.1 for ESP32, S3, C2, C3, C5, C6, C61 and for the computer, with 6.0.3 for ESP32 and S3, and with
  5.5.5 for ESP32, S3 and C3. The picture was drawn on the computer and its code read by a decoder.
