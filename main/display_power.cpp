#include "display_power.hpp"

#include "backlight.hpp"
#include "moodlight.hpp"
#include "switch_word.hpp"

#include "Hasp.hpp"
#include "HaspCompat.hpp"

#include "esp_heap_caps.h"
#include "esp_log.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>

static const char *TAG = "display";

namespace {

constexpr uint32_t TICK_MS = 100;
constexpr uint32_t MAX_SECONDS = 86400;

}  // namespace

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------

esp_err_t DisplayPower::get_config(JsonObject obj) const
{
    JsonObject cfg = obj[name()].to<JsonObject>();
    cfg["brightness"] = cfg_brightness_.load();
    cfg["dim_level"] = cfg_dim_level_.load();
    cfg["dim_after"] = cfg_dim_after_.load();
    cfg["off_after"] = cfg_off_after_.load();
    cfg["dimmable"] = backlight_can_dim();
    cfg["switchable"] = backlight_available();

    // The web UI prepares images for this display
    lv_display_t *disp = lv_display_get_default();
    cfg["width"] = lv_display_get_horizontal_resolution(disp);
    cfg["height"] = lv_display_get_vertical_resolution(disp);
    cfg["psram"] = heap_caps_get_total_size(MALLOC_CAP_SPIRAM) > 0;
    return ESP_OK;
}

esp_err_t DisplayPower::set_config(JsonObjectConst obj)
{
    JsonObjectConst cfg = obj[name()];
    esp_err_t result = ESP_OK;

    auto store = [&](const char *key, std::atomic<uint32_t> &value, uint32_t min, uint32_t max) {
        if (!cfg[key].is<uint32_t>())
            return;
        value = std::clamp<uint32_t>(cfg[key].as<uint32_t>(), min, max);
        const esp_err_t err = nvs_set_u32(key, value);
        if (err != ESP_OK)
            result = err;
    };
    store("brightness", cfg_brightness_, 1, 255);
    store("dim_level", cfg_dim_level_, 1, 255);
    store("dim_after", cfg_dim_after_, 0, MAX_SECONDS);
    store("off_after", cfg_off_after_, 0, MAX_SECONDS);

    cfg_changed_ = true;
    return result;
}

void DisplayPower::begin()
{
    // Without a touch the display may have nothing but MQTT to light it up again: by default it stays on
    if (!lv_indev_get_next(nullptr)) {
        cfg_dim_after_ = 0;
        cfg_off_after_ = 0;
    }

    auto load = [&](const char *key, std::atomic<uint32_t> &value) {
        uint32_t stored;
        if (nvs_get_u32(key, stored) == ESP_OK)
            value = stored;
    };
    load("brightness", cfg_brightness_);
    load("dim_level", cfg_dim_level_);
    load("dim_after", cfg_dim_after_);
    load("off_after", cfg_off_after_);
    cfg_changed_ = true;

    backlight_init();
    moodlight_init();

    shield_ = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(shield_);
    lv_obj_set_size(shield_, LV_PCT(100), LV_PCT(100));
    lv_obj_remove_flag(shield_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(shield_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(
        shield_,
        [](lv_event_t *e) { static_cast<DisplayPower *>(lv_event_get_user_data(e))->on_shield(lv_event_get_code(e)); },
        LV_EVENT_ALL,
        this);

    hasp.set_command_handler(
        [](const char *command, const char *payload, void *user) {
            return static_cast<DisplayPower *>(user)->on_command(command, payload);
        },
        this);

    timer_ = lv_timer_create(
        [](lv_timer_t *t) { static_cast<DisplayPower *>(lv_timer_get_user_data(t))->tick(); }, TICK_MS, this);
    tick();
}

// ---------------------------------------------------------------------------
// Backlight and inactivity
// ---------------------------------------------------------------------------

void DisplayPower::tick()
{
    if (cfg_changed_.exchange(false))
        brightness_ = cfg_brightness_;

    if (hooks_.busy())
        lv_display_trigger_activity(nullptr);

    const uint32_t inactive = lv_display_get_inactive_time(nullptr);
    // The finger that asked for the idle state (e.g. a "good night" button) may still be on the display:
    // only a new touch after a pause counts
    const bool touched = inactive < last_inactive_ && last_inactive_ >= 500;
    last_inactive_ = inactive;
    if (touched && !dark())
        forced_ = Idle::Off;
    if (inactive >= 500)
        shield_pressed_ = false;  // LVGL may drop a touch without telling the object

    // Without backlight control there is nothing to save, but the idle state is still useful for automations
    const uint32_t off_after = cfg_off_after_ * 1000, dim_after = cfg_dim_after_ * 1000;
    Idle idle = Idle::Off;
    if (off_after && inactive >= off_after)
        idle = Idle::Long;
    else if (dim_after && inactive >= dim_after)
        idle = Idle::Short;
    idle = std::max(idle, forced_);

    // Only a touch caught by the shield or a command lights up a dark display
    if (dark())
        idle = std::max(idle, idle_);
    idle_ = idle;

    apply();
    report();
}

void DisplayPower::apply()
{
    int level = brightness_;
    if (backlight_available()) {
        if (switched_off_ || idle_ == Idle::Long)
            level = 0;
        else if (idle_ == Idle::Short && backlight_can_dim())
            level = std::min<int>(level, cfg_dim_level_);
    }

    if (level != level_) {
        ESP_LOGI(TAG, "Backlight %d", level);
        level_ = level;
        backlight_set(level);
    }

    if (dark())
        lv_obj_remove_flag(shield_, LV_OBJ_FLAG_HIDDEN);
    else if (!shield_pressed_)  // otherwise the rest of the touch would reach an object
        lv_obj_add_flag(shield_, LV_OBJ_FLAG_HIDDEN);
}

void DisplayPower::wake()
{
    lv_display_trigger_activity(nullptr);
    last_inactive_ = 0;
    switched_off_ = false;
    forced_ = Idle::Off;
    idle_ = Idle::Off;
    apply();
}

bool DisplayPower::on_button()
{
    if (dark()) {
        wake();
        return false;
    }
    lv_display_trigger_activity(nullptr);
    return true;
}

void DisplayPower::on_shield(lv_event_code_t code)
{
    if (code == LV_EVENT_PRESSED) {
        shield_pressed_ = true;
        wake();
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        shield_pressed_ = false;
        apply();
    }
}

// ---------------------------------------------------------------------------
// MQTT
// ---------------------------------------------------------------------------

void DisplayPower::report()
{
    const bool connected = hooks_.connected();
    if (connected && !was_connected_)
        sent_page_ = sent_idle_ = sent_backlight_ = -1, sent_moodlight_ = false;
    was_connected_ = connected;
    if (!connected)
        return;

    char payload[96];

    const int page = hasp_compat_active_page();
    if (page > 0 && page != sent_page_) {
        sent_page_ = page;
        snprintf(payload, sizeof(payload), "%d", page);
        hasp.publish_state("page", payload);
    }

    if (sent_idle_ != static_cast<int>(idle_)) {
        sent_idle_ = static_cast<int>(idle_);
        static const char *const names[] = { "off", "short", "long" };
        hasp.publish_state("idle", names[sent_idle_]);
    }

    // The set brightness, not the dimmed one: that is only temporary
    const int brightness = backlight_can_dim() ? brightness_ : 255;
    const int backlight = dark() ? -brightness - 1 : brightness;
    if (backlight != sent_backlight_) {
        sent_backlight_ = backlight;
        snprintf(payload, sizeof(payload), "{\"state\":\"%s\",\"brightness\":%d}", dark() ? "off" : "on", brightness);
        hasp.publish_state("backlight", payload);
    }

    if (!sent_moodlight_ && moodlight_available()) {
        sent_moodlight_ = true;
        moodlight_state(payload, sizeof(payload));
        hasp.publish_state("moodlight", payload);
    }
}

bool DisplayPower::on_command(const char *command, const char *payload)
{
    if (!strcmp(command, "backlight")) {
        command_backlight(payload);
        sent_backlight_ = 0;  // answer even when nothing changed
    } else if (!strcmp(command, "idle")) {
        command_idle(payload);
        sent_idle_ = -1;
    } else if (!strcmp(command, "moodlight")) {
        if (!moodlight_available()) {
            ESP_LOGW(TAG, "This board has no RGB LED");
            return true;
        }
        moodlight_command(payload);
        sent_moodlight_ = false;
    } else if (!strcmp(command, "page")) {
        if (*payload && !hasp_compat_go_to_page(payload))
            ESP_LOGW(TAG, "No page '%s'", payload);
        sent_page_ = -1;
    } else if (!strcmp(command, "restart") || !strcmp(command, "reboot")) {
        ESP_LOGW(TAG, "Restart requested by MQTT");
        hooks_.restart();
        return true;
    } else {
        return false;
    }
    report();
    return true;
}

void DisplayPower::command_backlight(const char *payload)
{
    if (!*payload)
        return;  // only asks for the state

    int brightness = -1;
    bool on = false, has_state = false;

    JsonDocument doc;
    if (*payload == '{') {
        if (deserializeJson(doc, payload) != DeserializationError::Ok) {
            ESP_LOGW(TAG, "Invalid JSON in backlight: %s", payload);
            return;
        }
        has_state = !doc["state"].isNull() && parse_switch_json(doc["state"], on);
        if (doc["brightness"].is<int>())
            brightness = doc["brightness"];
    } else {
        // 1 to 255 is a level ("1" too, as in openHASP), 0 switches off
        char *end = nullptr;
        const long number = strtol(payload, &end, 10);
        if (end != payload && *end == '\0') {
            brightness = static_cast<int>(std::clamp(number, 0L, 255L));
            on = brightness > 0;
            has_state = true;
        } else {
            has_state = parse_switch(payload, on);
        }
    }

    if (!has_state && brightness < 0) {
        ESP_LOGW(TAG, "Unknown backlight value: %s", payload);
        return;
    }
    if (brightness == 0 && !has_state)
        has_state = true, on = false;
    if (brightness > 0)
        brightness_ = static_cast<uint8_t>(std::min(brightness, 255));

    if (has_state && on) {
        wake();
    } else {
        // A brightness without a state does not light up a dark display
        if (has_state)
            switched_off_ = true;
        apply();
    }
}

void DisplayPower::command_idle(const char *payload)
{
    if (!strcasecmp(payload, "off")) {
        wake();
    } else if (!strcasecmp(payload, "short") || !strcasecmp(payload, "long")) {
        forced_ = !strcasecmp(payload, "long") ? Idle::Long : Idle::Short;
        idle_ = dark() ? std::max(idle_, forced_) : forced_;
        apply();
    } else if (*payload) {
        ESP_LOGW(TAG, "Unknown idle state: %s", payload);
    }
}
