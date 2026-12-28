# openhasp-mvp
Minimal Viable Project for openHASP testing

## Tooling and Framework

- ESP IDF 6.1.0
- Board Manager 0.7.5
- LVGL 9.6

## Services and testing

- LVGL display and touch
- WiFi / networking
- HTTP(S) and WS(s)
- MQTT(S)
- LittleFS flash
- SD Card (FAT)
- FTP (optional)

## Tested hardware

- CYD ESP32-8040S043C (@fvanroie)
- CYD ESP32-8040S050C (@fvanroie)
- CYD ESP32-8040S070C (@fvanroie)
- Makerfabs ESP32-S3 Parallel TFT 4.0" (@fvanroie)
- Wireless-Tag WT32-SC01 Plus (@fvanroie)
- [ESP32s3 Touch Lcd 7"](https://github.com/waveshareteam/waveshare_boards/tree/ea1460dd27fbe620810666b599d283141ce2b08b/boards/esp32_s3_touch_lcd_7/)
- [Sunton ESP32-3248S035R (3.5\" 480x320, resistive touch) - 4MB](https://esp3d.io/esp3d-tft/version_1x/hardware/esp32/sunton-35-3248/)

## MQTT commands

Publish to `hasp/<client_id>/command/<command>` (one display) or `hasp/plates/command/<command>` (all displays).
An empty payload of `backlight`, `idle`, `moodlight` or `page` only asks for the current state.

| Command | Payload | Reported in |
|---|---|---|
| `backlight` | `on`, `off`, `1`–`255`, `0`, `{"state":"on","brightness":128}` | `state/backlight` |
| `idle` | `off` (wake up), `short` (dim), `long` (switch off) | `state/idle` |
| `moodlight` | `{"state":"on","color":"#ff0033","brightness":128}`, `r`, `g`, `b` instead of `color`, `on`, `off` | `state/moodlight` |
| `page` | page number, `next`, `prev` | `state/page` |
| `restart` | ignored; retained messages are not obeyed | `LWT` |

`state/...` is published under `hasp/<client_id>/` on every change and after connecting to the broker.
A brightness without a state does not light up a dark display. It is not stored; the start-up value is set in the web UI.

The display dims after 60 s and switches off after 120 s without a touch (web UI, section Display).
Touching the dark display only lights it up. Boards whose backlight cannot be dimmed only switch it on and off.

`moodlight` is the RGB LED of the board (Sunton ESP32-3248S035R). It is off after start-up, and a color without a
state does not switch it on. Other boards: menuconfig, "openHASP Board Configuration".

## SD card and images

Insert a FAT32 card (exFAT is not supported). It is mounted at start-up as drive `S:`, the internal memory is `L:`.
Manage both in the web UI, section Files: folders, upload, download, delete. After inserting a card later, choose
Refresh there. A card is never formatted by the display.

Use the full path of an image in `pages.jsonl` and restart the display after changing files:

```json
{"page":1,"id":1,"obj":"img","src":"S:/images/photo.bin","x":0,"y":0}
```

| Format | Boards with PSRAM | Boards without PSRAM |
|---|---|---|
| `.bin` (LVGL) | yes | yes, any size: read line by line, cannot be rotated or zoomed |
| `.png` | yes | icons only, up to about 100x100 |
| `.jpg` (baseline) | yes | up to about 140x140 |

On upload the web UI converts pictures the display could not show to `.bin` and scales them down to its resolution.
The Convert button does the same for a picture that is already on the card. Extensions must be in lower case.

A progressive `.jpg` is not displayed (the log says `Not supported JPEG standard`). Convert it, or save it as baseline.

To add a card slot to another board, set `CONFIG_OPENHASP_SDCARD` and its pins (menuconfig, "openHASP SD Card"), or use
an `fs_fat` device mounted on `/sdcard` in its Board Manager configuration.

## Color picker

`cpicker` works as in openHASP 0.7. It is a ring, or a bar when it is wider than high:

```json
{"page":2,"id":1,"obj":"cpicker","x":20,"y":10,"w":200,"h":200,"color":"#ff8800"}
```

| Property | Default | Description |
|---|---|---|
| `color` | `#ff0000` | name, `#RGB`, `#RRGGBB` or a RGB565 number; also `hasp/<client_id>/command/p2b1.color` |
| `mode` | `hue` | `hue`, `saturation` or `value` |
| `mode_fixed` | `false` | the user cannot change the mode |
| `scale_width` | 25 | width of the ring |
| `pad_inner` | 10 | gap between the ring and the preview |

Hold the preview in the middle (or a bar, for 1 s) to go on to the next mode, double-click the preview to reset it.
Events are `down` (old color), `changed` (at most 10 per second) and `up` (final color):
`{"event":"up","color":"#6200ff","r":98,"g":0,"b":255}`. A color received during a drag is ignored.

## Contributing

If you want to add/test a new device, please open an issue with the board title. This will serve as a tasl, follow-up, collaboration and support hub.
When a hardware board is working using the [Espressif Board Manager](https://board-manager.espressif.com/) ([Guide](https://docs.espressif.com/projects/esp-board-manager/en/latest/index.html)), it can be merged via PR.

## Donate

Please contribute back or donate to the project in oder to keep it expanding.
When you get value from these board configuration, your support is greatly appreciated!

[![Paypal donation](https://img.shields.io/badge/Paypal-donate-00457C?style=for-the-badge&logo=paypal)](https://www.paypal.com/donate/?business=E76SN28JLZCXU&currency_code=EUR)
[![Buy a coffee](https://img.shields.io/badge/Kofi-donate-FF5E5B?style=for-the-badge&logo=kofi)](https://ko-fi.com/openhasp)
[![Buy me a coffee](https://img.shields.io/badge/Buy_Me_a_Coffee-donate-FFDD00?style=for-the-badge&logo=buymeacoffee)](https://www.buymeacoffee.com/aktdCofU)
