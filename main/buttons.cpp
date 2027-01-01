#include "buttons.hpp"

#include "sdkconfig.h"

#if CONFIG_OPENHASP_BUTTON_NEXT >= 0 || CONFIG_OPENHASP_BUTTON_PRESS >= 0

#include "HaspCompat.hpp"

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "lvgl.h"

#include <cstdint>

static const char *TAG = "buttons";

namespace {

constexpr uint64_t SAMPLE_US = 10000;
constexpr uint8_t STABLE_SAMPLES = 3;  // 30 ms, longer than the contacts bounce

enum class Action : uint8_t { NextPage, Press };

struct Button {
    int gpio;
    Action action;
    bool down;
    uint8_t changed;  // samples in a row that differ from `down`
};

Button g_buttons[] = {
    { CONFIG_OPENHASP_BUTTON_NEXT, Action::NextPage, false, 0 },
    { CONFIG_OPENHASP_BUTTON_PRESS, Action::Press, false, 0 },
};

struct Event {
    Action action;
    bool down;
};

QueueHandle_t g_queue = nullptr;
bool (*g_allow)() = nullptr;
lv_obj_t *g_pressed = nullptr;

// Timer task: a slow redraw of the display must not lose a short press
void sample(void *)
{
    for (Button &b : g_buttons) {
        if (b.gpio < 0)
            continue;
        const bool down = gpio_get_level(static_cast<gpio_num_t>(b.gpio)) == 0;
        if (down == b.down) {
            b.changed = 0;
        } else if (++b.changed >= STABLE_SAMPLES) {
            b.changed = 0;
            b.down = down;
            const Event event = { b.action, down };
            xQueueSend(g_queue, &event, 0);
        }
    }
}

// The same order of events as from a touch
void release()
{
    lv_obj_t *obj = g_pressed;
    g_pressed = nullptr;
    if (obj && lv_obj_is_valid(obj) && lv_obj_send_event(obj, LV_EVENT_RELEASED, nullptr) == LV_RESULT_OK)
        lv_obj_send_event(obj, LV_EVENT_CLICKED, nullptr);
}

void handle(const Event &event)
{
    if (!event.down) {
        if (event.action == Action::Press)
            release();
        return;
    }
    if (g_allow && !g_allow())
        return;

    if (event.action == Action::NextPage) {
        ESP_LOGI(TAG, "Next page");
        hasp_compat_go_to_page("next");
        return;
    }
    release();  // normally nothing is pressed any more
    g_pressed = hasp_compat_first_control();
    if (!g_pressed) {
        ESP_LOGI(TAG, "No button, checkbox or switch on this page");
        return;
    }
    const char *name = lv_obj_get_name(g_pressed);
    ESP_LOGI(TAG, "Press %s", name ? name : "?");
    lv_obj_send_event(g_pressed, LV_EVENT_PRESSED, nullptr);
}

}  // namespace

void buttons_init(bool (*allow)())
{
    if (g_queue)
        return;
    g_allow = allow;

    for (const Button &b : g_buttons) {
        if (b.gpio < 0)
            continue;
        const gpio_num_t pin = static_cast<gpio_num_t>(b.gpio);
        gpio_config_t cfg = {};
        cfg.pin_bit_mask = 1ULL << b.gpio;
        cfg.mode = GPIO_MODE_INPUT;
        // Input-only pins have no pull-up of their own, the board has to bring one
        cfg.pull_up_en = GPIO_IS_VALID_OUTPUT_GPIO(pin) ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
        ESP_ERROR_CHECK(gpio_config(&cfg));
    }

    g_queue = xQueueCreate(8, sizeof(Event));
    esp_timer_create_args_t args = {};
    args.callback = sample;
    args.name = "buttons";
    args.skip_unhandled_events = true;
    esp_timer_handle_t timer = nullptr;
    if (!g_queue || esp_timer_create(&args, &timer) != ESP_OK || esp_timer_start_periodic(timer, SAMPLE_US) != ESP_OK) {
        ESP_LOGE(TAG, "Could not start the buttons");
        return;
    }

    lv_timer_create(
        [](lv_timer_t *) {
            Event event;
            while (xQueueReceive(g_queue, &event, 0) == pdTRUE)
                handle(event);
        },
        20,
        nullptr);
    ESP_LOGI(TAG, "Buttons: next page GPIO %d, press GPIO %d", CONFIG_OPENHASP_BUTTON_NEXT, CONFIG_OPENHASP_BUTTON_PRESS);
}

#else

void buttons_init(bool (*)()) {}

#endif
