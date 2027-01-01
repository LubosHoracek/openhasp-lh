# openhasp-lh
openHASP-lh system originaly forked from https://github.com/fvanroie/openhasp-mvp
Build as an alternative to unmaintained https://openhasp.com/0.7.0/ using
latest lvgl library


## Tooling and Framework

- ESP IDF 6.1.0
- Board Manager 0.7.5
- LVGL 9.6.1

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
- [ESP32s3 Touch Lcd 7"](https://github.com/waveshareteam/waveshare_boards/tree/ea1460dd27fbe620810666b599d283141ce2b08b/boards/esp32_s3_touch_lcd_7/) (@LubosHoracek)
- [Sunton ESP32-3248S035R (3.5\" 480x320, resistive touch) - 4MB](https://esp3d.io/esp3d-tft/version_1x/hardware/esp32/sunton-35-3248/) (@LubosHoracek)
- [LilyGO TTGO T-Display (1.14\" 240x135, no touch) - 16MB](https://github.com/Xinyuan-LilyGO/TTGO-T-Display) (@LubosHoracek)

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
On a board without a touch it stays on unless you set the times yourself; then only MQTT or a
hardware button lights it up again.

### Hardware buttons

Boards without a touch can have two buttons (menuconfig, "openHASP Board Configuration"). On the LilyGO TTGO T-Display:

| Button | Function |
|---|---|
| GPIO 0 | shows the next page, after the last one the first |
| GPIO 35 | presses the first `btn`, `checkbox` or `switch` of the page (order of `pages.jsonl`), same events as a touch |

On a dark display a button only lights it up. Hidden and disabled objects are skipped, objects on page 0 are not used.
Touching the dark display only lights it up. Boards whose backlight cannot be dimmed only switch it on and off.

`moodlight` is the RGB LED of the board (Sunton ESP32-3248S035R). It is off after start-up, and a color without a
state does not switch it on. Other boards: menuconfig, "openHASP Board Configuration".

## MQTT messages of objects

Every object in `pages.jsonl` has a name made of its `page` and `id`: page 1, id 11 is `p1b11`. Objects on page 0 are
visible on all pages. `<client_id>` is the MQTT client ID of the display from the web UI.

| Direction | Topic | Payload |
|---|---|---|
| to the display, one property | `hasp/<client_id>/command/p1b11.val` | the plain value |
| to the display, more at once | `hasp/<client_id>/command/jsonl` | JSON lines as in `pages.jsonl` |
| from the display | `hasp/<client_id>/state/p1b11` | `{"event":"up","val":28}` |
| from the display | `hasp/<client_id>/LWT` | `online` or `offline`, retained |

Use `plates` instead of `<client_id>` to send a command to all displays.

The examples below use a display with the client ID `plate` and this `pages.jsonl`:

```json
{"page":1,"id":10,"obj":"label","x":5,"y":10,"w":200,"text":"Lamp"}
{"page":1,"id":11,"obj":"slider","x":5,"y":45,"w":200,"h":30,"min":0,"max":100,"val":25,"tag":{"type":"dimmer","idx":"462"}}
{"page":1,"id":12,"obj":"switch","x":5,"y":90,"w":64,"h":32}
{"page":1,"id":13,"obj":"dropdown","x":5,"y":140,"w":200,"options":["Off","Eco","Comfort"]}
```

### Setting values

```bash
mosquitto_pub -h <broker> -t 'hasp/plate/command/p1b10.text' -m 'Lamp 60 %'
mosquitto_pub -h <broker> -t 'hasp/plate/command/p1b10.text_color' -m '#ff8800'
mosquitto_pub -h <broker> -t 'hasp/plate/command/p1b11.val' -m '60'
mosquitto_pub -h <broker> -t 'hasp/plate/command/p1b12.val' -m '1'
mosquitto_pub -h <broker> -t 'hasp/plate/command/p1b13.selected' -m '2'
```

Several properties or objects in one message; always give `page` and `id`, `obj` is not needed for an existing object:

```bash
mosquitto_pub -h <broker> -t 'hasp/plate/command/jsonl' -m '{"page":1,"id":10,"text":"Lamp","text_color":"green"}
{"page":1,"id":11,"val":60}'
```

A record with `obj` and an unused `id` creates a new object. It is not saved to `pages.jsonl`.

| Property | Objects | Value |
|---|---|---|
| `val` | `slider`, `bar`, `arc`, `spinbox` | number |
| `val` | `switch`, `checkbox`, `btn` with `"checkable":true`, `led` | `1` or `0` (not `on`/`off`) |
| `selected` | `dropdown`, `roller` | index from 0 |
| `options` | `dropdown`, `roller` | `["Off","Eco"]`, or lines of text |
| `text` | `label`, `btn`, `checkbox`, `textarea` | text |
| `src` | `img` | path, e.g. `S:/images/photo.bin` |
| `color` | `led`, `cpicker` | color |
| `text_color`, `bg_color`, `border_color` | all | name, `#RGB` or `#RRGGBB` |
| `hidden`, `enabled` | all | `true` or `false` |
| `x`, `y`, `w`, `h` | all | pixels |

Most other properties of `pages.jsonl` can be changed the same way, with these limits:

- Send `min` and `max` together in one JSON line. The missing one is reset to 0 or 100.
- Content such as the `series` of a `chart` or the `items` of a `list` is only read when the object is created.
- In `p1b10.text`, send an icon as the UTF-8 character. The form `\uE6B5` only works in JSON.
- Setting a value does not send an event back, so an automation cannot get into a loop with the display.

### Receiving events

```bash
mosquitto_sub -h <broker> -v -t 'hasp/plate/state/#'
```

```
hasp/plate/state/p1b11 {"event":"down","val":25,"tag":{"type":"dimmer","idx":"462"}}
hasp/plate/state/p1b11 {"event":"up","val":60,"tag":{"type":"dimmer","idx":"462"}}
hasp/plate/state/p1b12 {"event":"up","val":1}
hasp/plate/state/p1b13 {"event":"changed","val":2,"text":"Comfort"}
```

| Event | Meaning |
|---|---|
| `down` | touched; the value is still the old one |
| `up` | released; the value is the new one |
| `changed` | new selection or color (`dropdown`, `roller`, `btnmatrix`, `cpicker`) |
| `lost` | the touch became a page swipe or left the object: not a click, ignore it |

| Object | Data besides `event` |
|---|---|
| `slider`, `arc` | `val`: number |
| `switch`, `checkbox`, `btn` with `"checkable":true` | `val`: `1` or `0` |
| `dropdown`, `roller`, `btnmatrix` | `val`: index from 0, `text`: its text |
| `cpicker` | `color`, `r`, `g`, `b` |
| `btn`, `label`, `img` and others | none |

React to `up` for buttons, switches and sliders, and to `changed` for `dropdown`, `roller` and `btnmatrix`. A slider
sends nothing while it is being dragged, only its final value.

`tag` is any JSON you add to an object, for example its ID in the home automation. It is sent back unchanged with every
event of the object.

Events are not retained, and those that happen while the broker is not connected are lost. After a restart the objects
have the values from `pages.jsonl`, so send the current values when `LWT` changes to `online`.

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

## Donate

Please contribute back or donate to the project in oder to keep it expanding.
When you get value from these board configuration, your support is greatly appreciated!

[![Buy a coffee](https://img.shields.io/badge/Kofi-donate-FF5E5B?style=for-the-badge&logo=kofi)](https://ko-fi.com/lhoracek)
