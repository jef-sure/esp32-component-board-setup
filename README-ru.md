# board-setup

Wi-Fi с телефона и время из сети для программы на ESP-IDF.
[In English](README.md)

Устройство, которое не знает сети, показывает на экране QR-код. Его читает приложение ESP BLE Provisioning от Espressif
(Google Play, App Store), и телефон передаёт сеть по BLE. Устройство запоминает сеть, перезапускается и запускает
программу: подключение идёт в фоне, часы ставятся по серверу времени. Bluetooth работает только во время настройки,
поэтому его память достаётся программе.

Это первая версия: сеть и время, больше ничего. Она собрана для чипов и версий ESP-IDF, перечисленных в CHANGES.md; на
плате её ещё не запускали.

## Как пользоваться

```yaml
# main/idf_component.yml
dependencies:
  jef-sure/board-setup: "^0.0.1"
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

## Настройка сборки

В `sdkconfig.defaults` программы:

```
# NimBLE занимает меньше flash и RAM, чем Bluedroid, который ESP-IDF берёт сам
CONFIG_BT_NIMBLE_ENABLED=y
# Wi-Fi и Bluetooth не помещаются в 1 МБ обычной таблицы разделов
CONFIG_PARTITION_TABLE_SINGLE_APP_LARGE=y
```

Bluetooth и security 1 компонент включает сам. `CONFIG_BOARD_SETUP_QR_IN_LOG=y` печатает QR-код ещё и в консоль, для
отладки; по умолчанию выключено.

## Ограничения

- Чипу нужны и Wi-Fi, и BLE: ESP32-S2 (нет BLE) и ESP32-P4 (нет своего радио) не поддерживаются.
- Другая сеть: `idf.py erase-flash`, и настройка начнётся снова. Вызова для этого пока нет.
- На компьютере (linux target) настраивать нечего: `board_setup_start()` сразу возвращает true.

## Лицензия

MIT. `src/qrcodegen/` — библиотека QR Code generator из Project Nayuki 1.8.0, MIT, её текст лицензии в файлах.
