/*
 * Sunton ESP32-3248S035R: ST7796 panel factory and XPT2046 touch device.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdlib.h>

#include "esp_check.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_st7796.h"
#include "esp_lcd_touch.h"
#include "esp_lcd_touch_xpt2046.h"
#include "esp_log.h"

#include "dev_custom.h"
#include "dev_lcd_touch.h"
#include "esp_board_entry.h"
#include "esp_board_periph.h"
#include "gen_board_device_custom.h"
#include "periph_spi.h"

static const char *TAG = "3248S035R";

static const dev_custom_lcd_touch_config_t *s_touch_cfg;

esp_err_t lcd_panel_factory_entry_t(esp_lcd_panel_io_handle_t io,
    const esp_lcd_panel_dev_config_t *panel_dev_config,
    esp_lcd_panel_handle_t *ret_panel)
{
    return esp_lcd_new_panel_st7796(io, panel_dev_config, ret_panel);
}

/* Maps raw (between raw_start and raw_end, in either direction) to 0..size-1 */
static uint16_t raw_to_pixel(int raw, int raw_start, int raw_end, int size)
{
    int pos = (raw - raw_start) * size / (raw_end - raw_start);
    if (pos < 0) {
        pos = 0;
    } else if (pos >= size) {
        pos = size - 1;
    }
    return (uint16_t)pos;
}

/* The driver delivers raw ADC values (CONFIG_XPT2046_CONVERT_ADC_TO_COORDS=n) */
static void touch_process_coordinates(esp_lcd_touch_handle_t tp,
    uint16_t *x,
    uint16_t *y,
    uint16_t *strength,
    uint8_t *point_num,
    uint8_t max_point_num)
{
    (void)tp;
    (void)strength;
    const dev_custom_lcd_touch_config_t *cfg = s_touch_cfg;

    for (int i = 0; i < *point_num && i < max_point_num; i++) {
        const int raw_x = x[i];
        const int raw_y = y[i];
        x[i] = raw_to_pixel(raw_y, cfg->raw_y_left, cfg->raw_y_right, cfg->width);
        y[i] = raw_to_pixel(raw_x, cfg->raw_x_top, cfg->raw_x_bottom, cfg->height);
        ESP_LOGD(TAG, "Touch raw %d,%d -> %u,%u", raw_x, raw_y, x[i], y[i]);
    }
}

static int lcd_touch_init(void *config, int cfg_size, void **device_handle)
{
    (void)cfg_size;
    const dev_custom_lcd_touch_config_t *cfg = config;
    periph_spi_handle_t *spi = NULL;
    esp_err_t ret = ESP_OK;

    dev_lcd_touch_handles_t *handles = calloc(1, sizeof(*handles));
    ESP_RETURN_ON_FALSE(handles, ESP_ERR_NO_MEM, TAG, "No memory for touch handles");
    ESP_GOTO_ON_ERROR(
        esp_board_periph_ref_handle(cfg->peripheral_name, (void **)&spi), err_free, TAG, "SPI bus not available");

    esp_lcd_panel_io_spi_config_t io_cfg = ESP_LCD_TOUCH_IO_SPI_XPT2046_CONFIG(cfg->cs_gpio_num);
    io_cfg.pclk_hz = cfg->pclk_hz;
    ESP_GOTO_ON_ERROR(
        esp_lcd_new_panel_io_spi(spi->spi_port, &io_cfg, &handles->io_handle), err_unref, TAG, "Touch IO failed");

    s_touch_cfg = cfg;
    const esp_lcd_touch_config_t touch_cfg = {
        .x_max = cfg->width,
        .y_max = cfg->height,
        .rst_gpio_num = GPIO_NUM_NC,
        .int_gpio_num = GPIO_NUM_NC,  // Polled; PENIRQ (GPIO36) is not needed
        .process_coordinates = touch_process_coordinates,
    };
    ESP_GOTO_ON_ERROR(esp_lcd_touch_new_spi_xpt2046(handles->io_handle, &touch_cfg, &handles->touch_handle),
        err_io, TAG, "XPT2046 init failed");

    *device_handle = handles;
    return 0;

err_io:
    esp_lcd_panel_io_del(handles->io_handle);
err_unref:
    esp_board_periph_unref_handle(cfg->peripheral_name);
err_free:
    free(handles);
    return ret;
}

static int lcd_touch_deinit(void *device_handle)
{
    dev_lcd_touch_handles_t *handles = device_handle;
    esp_lcd_touch_del(handles->touch_handle);
    esp_lcd_panel_io_del(handles->io_handle);
    esp_board_periph_unref_handle(s_touch_cfg->peripheral_name);
    free(handles);
    return 0;
}

CUSTOM_DEVICE_IMPLEMENT(lcd_touch, lcd_touch_init, lcd_touch_deinit);
