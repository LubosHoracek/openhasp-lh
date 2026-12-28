#pragma once

#include "lvgl.h"

/**
 * @brief Color picker like `lv_cpicker` of LVGL 7 (LVGL 9 has none), drawn without any image buffer.
 *
 * Wider than high = a bar, otherwise a ring with a preview of the color in the middle.
 * A long press on the preview (or a long press on the bar without moving) goes on to the next mode,
 * a double click there resets the value of the current mode.
 * LV_EVENT_VALUE_CHANGED is sent whenever the user changes the color. LVGL thread only.
 */
enum class ColorPickerMode : uint8_t
{
    Hue,
    Saturation,
    Value
};

lv_obj_t *color_picker_create(lv_obj_t *parent);

void color_picker_set_color(lv_obj_t *obj, lv_color_t color);
lv_color_t color_picker_get_color(const lv_obj_t *obj);

void color_picker_set_mode(lv_obj_t *obj, ColorPickerMode mode);
/** The user cannot change the mode by a long press. */
void color_picker_set_mode_fixed(lv_obj_t *obj, bool fixed);

/** Width of the ring */
void color_picker_set_scale_width(lv_obj_t *obj, int32_t width);
/** Gap between the ring and the preview */
void color_picker_set_pad_inner(lv_obj_t *obj, int32_t pad);

/** The user is moving the knob right now. */
bool color_picker_is_dragged(const lv_obj_t *obj);
