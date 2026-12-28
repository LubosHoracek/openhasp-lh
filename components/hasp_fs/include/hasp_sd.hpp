#pragma once

#include "esp_err.h"

/** SD card, mounted on /sdcard = drive "S:" of LVGL. Pins: menuconfig, "openHASP SD Card". */

struct HaspSdHooks
{
    esp_err_t (*select)(bool selected);  // card select that is not a GPIO, otherwise nullptr; called for every command
    bool (*lock)();                      // keeps LVGL away from the card while it is being unmounted
    void (*unlock)();
};

/** Mounts the card if there is one. Call once, after hasp_fs_init(). */
esp_err_t hasp_sd_init(const HaspSdHooks &hooks);

/** This board has a card slot (or the Board Manager has mounted a card). */
bool hasp_sd_supported();

/**
 * Mounts a card inserted in the meantime and drops one that was removed. May take about a second.
 * ESP_OK: mounted, ESP_ERR_NOT_FOUND: no card answers, ESP_ERR_NOT_SUPPORTED: no FAT32 on the card or no slot,
 * other values: the card or the bus failed.
 */
esp_err_t hasp_sd_refresh();
