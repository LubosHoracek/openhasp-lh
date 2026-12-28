#include "ch422g.hpp"

#include "sdkconfig.h"

#if CONFIG_OPENHASP_CH422G

#include "driver/i2c_master.h"
#include "esp_board_manager_includes.h"

#include <mutex>

namespace {

// The CH422G has no register addresses: each register is an I2C address of its own
constexpr uint16_t MODE = 0x24;
constexpr uint16_t OUTPUT = 0x38;
constexpr uint8_t MODE_OUTPUTS = 0x01;

std::mutex g_mutex;
i2c_master_dev_handle_t g_mode = nullptr, g_output = nullptr;
bool g_ready = false;

// High: touch reset (1), backlight, LCD reset (3) and SD card select, i.e. backlight on and the rest inactive.
// Low: USB select (5), so the connector stays USB and does not become CAN.
uint8_t g_pins = (1 << 1) | CH422G_BACKLIGHT | (1 << 3) | CH422G_SD_CS;

esp_err_t write(i2c_master_dev_handle_t reg, uint8_t value)
{
    return i2c_master_transmit(reg, &value, 1, 50);
}

esp_err_t add(i2c_master_bus_handle_t bus, uint16_t address, i2c_master_dev_handle_t *dev)
{
    if (*dev)
        return ESP_OK;
    i2c_device_config_t cfg = {};
    cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    cfg.scl_speed_hz = 400000;
    cfg.device_address = address;
    return i2c_master_bus_add_device(bus, &cfg, dev);
}

esp_err_t setup()
{
    void *bus = nullptr;
    esp_err_t err = esp_board_manager_get_periph_handle("i2c_master", &bus);
    if (err != ESP_OK || !bus)
        return err != ESP_OK ? err : ESP_ERR_INVALID_STATE;
    if ((err = add(static_cast<i2c_master_bus_handle_t>(bus), MODE, &g_mode)) != ESP_OK ||
        (err = add(static_cast<i2c_master_bus_handle_t>(bus), OUTPUT, &g_output)) != ESP_OK)
        return err;

    // Levels first, then the output mode: no pin sees a wrong level in between
    if ((err = write(g_output, g_pins)) != ESP_OK)
        return err;
    return write(g_mode, MODE_OUTPUTS);
}

}  // namespace

esp_err_t ch422g_set(uint8_t pins, bool high)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_ready) {
        const esp_err_t err = setup();
        if (err != ESP_OK)
            return err;
        g_ready = true;
    }
    g_pins = high ? (g_pins | pins) : (g_pins & ~pins);
    return write(g_output, g_pins);
}

#else

esp_err_t ch422g_set(uint8_t, bool)
{
    return ESP_ERR_NOT_SUPPORTED;
}

#endif
