# board-setup

Wi-Fi с телефона, время из сети и страница настроек для программы на ESP-IDF.
[In English](README.md)

Устройство, которое не знает сети, показывает на экране QR-код. Его читает приложение ESP BLE Provisioning от Espressif
(Google Play, App Store), и телефон передаёт сеть по BLE. Устройство запоминает сеть, перезапускается и запускает
программу: подключение идёт в фоне, часы ставятся по серверу времени. Bluetooth работает только во время настройки,
поэтому его память достаётся программе.

CHANGES.md говорит о каждой версии, для каких чипов и версий ESP-IDF она собрана и на чём проверена.

## Как пользоваться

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
    /* дисплей и его касание уже запущены */
    board_setup_start(&(board_setup_t){.name = "CLOCK", .pop = "morphing", .screen = screen});
    /* программа: связи может ещё не быть, об этом скажут board_setup_connected() и board_setup_has_time() */
}
```

- `name` даёт устройству имена по трём последним байтам MAC-адреса: `CLOCK-A1B2C3` в BLE и `clock-a1b2c3` в сети.
- `pop` — подтверждение владения (proof of possession). Его несёт QR-код, поэтому это не секрет: оно связывает телефон с
  этим устройством.
- `screen` — `dgx_screen_t *` из [jef-sure/dgx](https://components.espressif.com/components/jef-sure/dgx), которую
  компонент приносит. NULL — картинки нет, и устройство выбирают в приложении по имени, а подтверждение вводят руками.
- Настройка ждёт телефон без ограничения времени. О неверном пароле экран скажет, и телефон может прислать другую сеть.
- Часовой пояс задаёт программа: `TZ`, как выше.

`board_setup_start()` возвращает false, если радио или настройка не запустились; журнал называет вызов, который не удался.

## Страница настроек

Страница — HTML-файл программы, с её разметкой, стилями и скриптами. Всё остальное сборка делает из формы:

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
    <button type="submit">Сохранить</button>
    <button type="submit" name="cancel" value="1">Отмена</button>
</form>
```

```c
#include "settings.h" /* сделан из settings.html */

void settings_options_timezones(board_setup_options_t *to, const settings_t *now)
{
    board_setup_option(to, "CET-1CEST,M3.5.0,M10.5.0/3", "Berlin");
}

    settings_t settings;
    settings_get(&settings); /* char weather_key[48], bool auto_location, int32_t brightness, char timezone[64] */
    board_setup_start(&(board_setup_t){.name = "CLOCK", .pop = "morphing", .screen = screen, .form = &settings_form});
```

`board_setup_settings()`, вызванная кнопкой или виджетом, перезапускает устройство в страницу. Она ждёт браузер 5 минут,
следующая загрузка — снова программа. С `without_network = true` устройство, которое не знает сети, запускает программу, и
этот вызов начинает настройку с телефона.

| В форме | В структуре |
|---|---|
| `input` `text`, `email`, `url`, `tel`, `search` и `textarea` | `char name[maxlength + 1]`; `maxlength` обязателен |
| `input password` | то же, но не показывается; пустое поле оставляет прежнее значение |
| `input checkbox` | `bool`, начальное значение по `checked` |
| `input number`, `range` | `int32_t` от `min` до `max` |
| `select`, `input radio` | `char name[]` под самый длинный `value`; другое значение не принимается |
| `select data-options="x"` | `char name[64]`; после своих вариантов — варианты `settings_options_x()` |
| `data-bytes="128"` | размер текста в байтах: `maxlength` считает буквы, а нелатинская занимает 2 байта и больше |
| `data-placeholder="x"` | подсказка в пустом поле — текст `settings_text_x()` |
| `<form data-saved>` | перед сохранением вызывается `settings_saved(before, after)` |
| `host_name` | ещё и имя устройства в сети |
| `cancel`, `clear_wifi`, `clear_all` | команды: ничего не сохранять, забыть сеть, сбросить всё |

Всё остальное, например тип не из списка, — ошибка сборки с номером строки страницы. Значения попадают в страницу при
отправке: открытая с диска, она показывает свои.

## Настройка сборки

В `sdkconfig.defaults` программы:

```
# NimBLE занимает меньше flash и RAM, чем Bluedroid, который ESP-IDF берёт сам
CONFIG_BT_NIMBLE_ENABLED=y
# Wi-Fi и Bluetooth не помещаются в 1 МБ обычной таблицы разделов; программе больше или ESP32-C5, C6 и C61 нужна своя таблица
CONFIG_PARTITION_TABLE_SINGLE_APP_LARGE=y
```

Bluetooth и security 1 компонент включает сам. `CONFIG_BOARD_SETUP_QR_IN_LOG=y` печатает QR-код ещё и в консоль, для
отладки; по умолчанию выключено.

## Ограничения

- Чипу нужны и Wi-Fi, и BLE: ESP32-S2 (нет BLE) и ESP32-P4 (нет своего радио) не поддерживаются.
- На странице нет ни пароля, ни шифрования: пока она показана, её откроет любой в сети.
- На компьютере (linux target) настраивать нечего: `board_setup_start()` сразу возвращает true.

## Лицензия

MIT. `src/qrcodegen/` — библиотека QR Code generator из Project Nayuki 1.8.0, MIT, её текст лицензии в файлах.
