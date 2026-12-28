#pragma once

#include "esp_err.h"

#include <cstdint>

/**
 * CH422G I/O expander of the Waveshare ESP32-S3-Touch-LCD-7. Backlight and SD card share its output register,
 * so both must go through here. Safe to call from any task.
 */
constexpr uint8_t CH422G_BACKLIGHT = 1 << 2;  // high = on
constexpr uint8_t CH422G_SD_CS = 1 << 4;      // low = card selected

/** Sets or clears outputs. The first call also sets up the expander. */
esp_err_t ch422g_set(uint8_t pins, bool high);
