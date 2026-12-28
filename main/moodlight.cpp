#include "moodlight.hpp"

#include "switch_word.hpp"

#include "Hasp.hpp"

#include "sdkconfig.h"

#include "driver/ledc.h"
#include "esp_log.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>

static const char *TAG = "moodlight";

namespace {

struct State {
    bool on = false;
    uint8_t brightness = 255;
    uint8_t rgb[3] = { 255, 255, 255 };
};
State g_state;
bool g_available = false;

#if CONFIG_OPENHASP_MOODLIGHT
// Timer 0 and channel 0 belong to the backlight
constexpr ledc_mode_t MODE = LEDC_LOW_SPEED_MODE;
constexpr ledc_timer_t TIMER = LEDC_TIMER_1;
constexpr ledc_channel_t CHANNELS[3] = { LEDC_CHANNEL_1, LEDC_CHANNEL_2, LEDC_CHANNEL_3 };
constexpr int PINS[3] = { CONFIG_OPENHASP_MOODLIGHT_RED, CONFIG_OPENHASP_MOODLIGHT_GREEN,
    CONFIG_OPENHASP_MOODLIGHT_BLUE };
constexpr uint32_t MAX_DUTY = (1U << 10) - 1;

bool pwm_init()
{
    ledc_timer_config_t timer = {};
    timer.speed_mode = MODE;
    timer.duty_resolution = LEDC_TIMER_10_BIT;
    timer.timer_num = TIMER;
    timer.freq_hz = 5000;
    timer.clk_cfg = LEDC_AUTO_CLK;
    esp_err_t err = ledc_timer_config(&timer);

    for (int i = 0; i < 3 && err == ESP_OK; i++) {
        ledc_channel_config_t channel = {};
        channel.gpio_num = PINS[i];
        channel.speed_mode = MODE;
        channel.channel = CHANNELS[i];
        channel.timer_sel = TIMER;
#if CONFIG_OPENHASP_MOODLIGHT_ACTIVE_LOW
        channel.flags.output_invert = 1;
#endif
        err = ledc_channel_config(&channel);
    }
    if (err != ESP_OK)
        ESP_LOGE(TAG, "Cannot set up the RGB LED: %s", esp_err_to_name(err));
    return err == ESP_OK;
}
#endif

void apply()
{
#if CONFIG_OPENHASP_MOODLIGHT
    for (int i = 0; i < 3; i++) {
        const uint32_t level = g_state.on ? g_state.rgb[i] * g_state.brightness : 0;  // up to 255 * 255
        uint32_t duty = level * MAX_DUTY / (255 * 255);
        if (level && !duty)
            duty = 1;
        ledc_set_duty(MODE, CHANNELS[i], duty);
        ledc_update_duty(MODE, CHANNELS[i]);
    }
#endif
}

}  // namespace

bool moodlight_init()
{
#if CONFIG_OPENHASP_MOODLIGHT
    g_available = pwm_init();
#endif
    return g_available;
}

bool moodlight_available()
{
    return g_available;
}

void moodlight_command(const char *payload)
{
    if (!*payload)
        return;

    State next = g_state;
    if (*payload != '{') {
        if (!parse_switch(payload, next.on)) {
            ESP_LOGW(TAG, "Unknown value: %s", payload);
            return;
        }
        g_state = next;
        apply();
        return;
    }

    JsonDocument doc;
    if (deserializeJson(doc, payload) != DeserializationError::Ok) {
        ESP_LOGW(TAG, "Invalid JSON: %s", payload);
        return;
    }

    static const char *const keys[] = { "r", "g", "b" };
    for (int i = 0; i < 3; i++) {
        if (doc[keys[i]].is<int>())
            next.rgb[i] = static_cast<uint8_t>(std::clamp(doc[keys[i]].as<int>(), 0, 255));
    }

    if (!doc["color"].isNull()) {
        lv_color_t color;
        if (hasp.colors.fromJsonOrRgb565(doc["color"], color)) {
            next.rgb[0] = color.red;
            next.rgb[1] = color.green;
            next.rgb[2] = color.blue;
        } else {
            ESP_LOGW(TAG, "Invalid color (use a name, #RGB, #RRGGBB or a RGB565 number)");
        }
    }

    if (doc["brightness"].is<int>()) {
        const int brightness = std::clamp(doc["brightness"].as<int>(), 0, 255);
        // 0 switches off, but the last brightness is kept for switching on again
        if (brightness)
            next.brightness = static_cast<uint8_t>(brightness);
        else
            next.on = false;
    }

    // Without a state the LED stays on or off
    if (!doc["state"].isNull() && !parse_switch_json(doc["state"], next.on))
        ESP_LOGW(TAG, "Unknown state (use on or off)");

    g_state = next;
    apply();
}

void moodlight_state(char *buffer, size_t size)
{
    const uint8_t r = g_state.rgb[0], g = g_state.rgb[1], b = g_state.rgb[2];
    snprintf(buffer, size, "{\"state\":\"%s\",\"brightness\":%u,\"color\":\"#%02x%02x%02x\",\"r\":%u,\"g\":%u,\"b\":%u}",
        g_state.on ? "on" : "off", g_state.brightness, r, g, b, r, g, b);
}
