#pragma once

#include <cstdint>

/** Display backlight: PWM ("backlight" device of the board) or an on/off output of a CH422G expander. */

/** Call once after board_lvgl_init(). Returns false when this board cannot control its backlight. */
bool backlight_init();

/** The backlight can be switched off. */
bool backlight_available();

/** The backlight has levels, not only on and off. */
bool backlight_can_dim();

/** 0 = off, 255 = full. Does nothing when the backlight is not controllable. */
void backlight_set(uint8_t level);
