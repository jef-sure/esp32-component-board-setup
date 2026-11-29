# Changes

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
  of ESP-IDF 6.1 and opened in a browser. This version has not been run on a board yet.

## 0.0.1 - 2026-11-28

- `board_setup_start()`: a device that keeps no network shows a QR code on its display, takes a network over BLE from the
  application ESP BLE Provisioning and restarts with it; with a network kept it connects in the background, keeps the
  connection and sets the system clock by SNTP. `board_setup_connected()` and `board_setup_has_time()` tell the state.
- The QR code and the state of the setup are drawn by DGX 0.12.13 or a later 0.12. `CONFIG_BOARD_SETUP_QR_IN_LOG` prints
  the code to the console too, for debugging.
- Built with ESP-IDF 6.1 for ESP32, S3, C2, C3, C5, C6, C61 and for the computer, with 6.0.3 for ESP32 and S3, and with
  5.5.5 for ESP32, S3 and C3. The picture was drawn on the computer and its code read by a decoder. Not run on a board yet.
