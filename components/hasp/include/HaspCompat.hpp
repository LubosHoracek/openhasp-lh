#pragma once

#include <ArduinoJson.h>

#include "lvgl.h"

#include "utils/HaspParseContext.hpp"

class Hasp;

/**
 * @brief Compatibility layer for the classic openHASP 0.7 `pages.jsonl` format.
 *
 * Classic records look like `{"page":1}` (select/create page), `{"obj":"btn","id":4,"x":5,...}`
 * (object on the current page) and `page 0` = objects shown on every page.
 * `"obj"` is only required to create an object. Updates need just page + id: `{"page":1,"id":4,"text":"Hi"}`.
 * They carry no `"class"` key, which the native parser requires.
 *
 * @return `true` when the record was recognised as classic format (handled, even if only partially),
 *         `false` when it is not a classic record and the native parser should handle it.
 */
bool hasp_compat_is_classic(JsonObjectConst json);

/** Handles one classic record. Must run on the LVGL thread / with the LVGL lock held. */
bool hasp_compat_parse(Hasp &hasp, JsonObjectConst json, HaspParseContext &ctx);

/**
 * @brief Handles a classic property topic: `.../command/p<page>b<id>.<property>` with the plain value as payload.
 *
 * E.g. `hasp/plate/command/p1b8.text` with payload `Hello`. `text` and `value_str` are always taken literally,
 * other properties accept numbers, true/false and JSON as well as strings. Only updates existing objects.
 *
 * @return `true` when the topic has this form (the message is consumed, even if the object doesn't exist),
 *         `false` when the message should be parsed as JSONL. Must run with the LVGL lock held.
 */
bool hasp_compat_parse_topic(
    Hasp &hasp, const char *topic, const char *payload, size_t payload_len, HaspParseContext &ctx);

/** Number of the page on the display, 0 when no numbered page is shown. LVGL thread only. */
int hasp_compat_active_page();

/** `target` is a page number, `next`, `prev` or `back`. Returns `false` when there is no such page. LVGL thread only. */
bool hasp_compat_go_to_page(const char *target);

/**
 * First button, checkbox or switch of the page on the display, in the order of `pages.jsonl`. Hidden and disabled ones
 * are skipped. `nullptr` when there is none. LVGL thread only.
 */
lv_obj_t *hasp_compat_first_control();
