#include "backlight.hpp"

#include "sdkconfig.h"

#include "esp_board_manager_includes.h"
#include "esp_err.h"
#include "esp_log.h"

#include "board_lvgl.hpp"
#include "ch422g.hpp"

#include <cstring>

static const char *TAG = "backlight";

namespace {

enum class Kind { None, Pwm, Ch422g };
Kind g_kind = Kind::None;

#if CONFIG_ESP_BOARD_DEV_LEDC_CTRL_SUPPORT
periph_ledc_handle_t *g_ledc = nullptr;
uint32_t g_max_duty = 0;

bool pwm_init()
{
    auto *d = static_cast<board_lvgl_display_t *>(lv_display_get_driver_data(lv_display_get_default()));
    if (!d || !d->backlight)
        return false;

    dev_ledc_ctrl_config_t *dev = nullptr;
    periph_ledc_config_t *periph = nullptr;
    const char *name = static_cast<const char *>(d->lvgl_cfg->backlight);
    if (esp_board_manager_get_device_config(name, reinterpret_cast<void **>(&dev)) != ESP_OK || !dev ||
        !dev->type || strcmp(dev->type, "ledc_ctrl") != 0 ||
        esp_board_manager_get_periph_config(dev->ledc_name, reinterpret_cast<void **>(&periph)) != ESP_OK || !periph)
        return false;

    g_ledc = static_cast<periph_ledc_handle_t *>(d->backlight);
    g_max_duty = (1U << periph->duty_resolution) - 1;
    return true;
}

void pwm_set(uint8_t level)
{
    uint32_t duty = g_max_duty * level / 255;
    if (level && !duty)
        duty = 1;
    ledc_set_duty(g_ledc->speed_mode, g_ledc->channel, duty);
    ledc_update_duty(g_ledc->speed_mode, g_ledc->channel);
}
#endif

}  // namespace

bool backlight_init()
{
#if CONFIG_ESP_BOARD_DEV_LEDC_CTRL_SUPPORT
    if (g_kind == Kind::None && pwm_init())
        g_kind = Kind::Pwm;
#endif
#if CONFIG_OPENHASP_CH422G
    if (g_kind == Kind::None && ch422g_set(CH422G_BACKLIGHT, true) == ESP_OK)
        g_kind = Kind::Ch422g;
#endif

    static const char *const names[] = { "not controllable", "PWM", "on/off (CH422G)" };
    ESP_LOGI(TAG, "Backlight: %s", names[static_cast<int>(g_kind)]);
    return g_kind != Kind::None;
}

bool backlight_available()
{
    return g_kind != Kind::None;
}

bool backlight_can_dim()
{
    return g_kind == Kind::Pwm;
}

void backlight_set(uint8_t level)
{
#if CONFIG_ESP_BOARD_DEV_LEDC_CTRL_SUPPORT
    if (g_kind == Kind::Pwm)
        pwm_set(level);
#endif
#if CONFIG_OPENHASP_CH422G
    if (g_kind == Kind::Ch422g) {
        const esp_err_t err = ch422g_set(CH422G_BACKLIGHT, level > 0);
        if (err != ESP_OK)
            ESP_LOGW(TAG, "CH422G does not answer: %s", esp_err_to_name(err));
    }
#endif
    (void)level;
}
