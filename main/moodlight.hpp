#pragma once

#include <cstddef>

/**
 * RGB LED of the board, controlled by the MQTT command `moodlight` as in openHASP 0.7, e.g.
 * `{"state":"on","color":"#ff0033","brightness":128}`. Off after start-up. LVGL thread only.
 */

/** Switches the LED off. Returns false when this board has none. */
bool moodlight_init();

bool moodlight_available();

/** Obeys a JSON object, `on` or `off`. An empty payload changes nothing. */
void moodlight_command(const char *payload);

/** Writes the state as JSON. */
void moodlight_state(char *buffer, size_t size);
