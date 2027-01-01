#pragma once

#include "hasp_service.hpp"
#include "lvgl.h"

#include <atomic>
#include <cstdint>

/**
 * Backlight and inactivity of the display.
 *
 * After `dim_after` seconds without a touch the display dims (idle state "short"), after `off_after`
 * seconds it goes dark ("long"). A touch on the dark display only lights it up, it reaches no object.
 *
 * MQTT commands: `backlight`, `idle`, `moodlight`, `page`, `restart`. Reports `state/backlight`, `state/idle`,
 * `state/moodlight` and `state/page` on every change and after each connection to the broker.
 */
class DisplayPower : public HaspService {
  public:
    struct Hooks {
        bool (*connected)();  // state messages can be sent
        bool (*busy)();       // e.g. the start-up screen is shown: the display stays lit
        void (*restart)();    // must return quickly
    };

    explicit DisplayPower(const Hooks &hooks) : hooks_(hooks) {}

    /** Loads the settings and starts. Call with the LVGL lock held, after hasp.init(). */
    void begin();

    /** A hardware button was pressed: counts as a touch. `false` when it only lights up a dark display. LVGL thread. */
    bool on_button();

    const char *name() const override
    {
        return "display";
    }
    bool isRunning() const override
    {
        return timer_ != nullptr;
    }
    esp_err_t get_config(JsonObject obj) const override;
    esp_err_t set_config(JsonObjectConst obj) override;

  protected:
    void on_network_up() override {}
    void on_network_down() override {}
    esp_err_t start_backend() override
    {
        return ESP_OK;  // runs since begin(), independent of the network
    }
    esp_err_t stop_backend() override
    {
        return ESP_OK;
    }

  private:
    enum class Idle : uint8_t { Off, Short, Long };

    const Hooks hooks_;

    // Settings; written by the web server, read by the LVGL thread
    std::atomic<uint32_t> cfg_brightness_{ 255 };
    std::atomic<uint32_t> cfg_dim_level_{ 25 };
    std::atomic<uint32_t> cfg_dim_after_{ 60 };   // s, 0 = never
    std::atomic<uint32_t> cfg_off_after_{ 120 };  // s, 0 = never
    std::atomic<bool> cfg_changed_{ false };

    // Everything below belongs to the LVGL thread
    lv_timer_t *timer_ = nullptr;
    lv_obj_t *shield_ = nullptr;  // catches the touch that lights up a dark display
    bool shield_pressed_ = false;
    int level_ = -1;           // what the backlight shows now
    uint8_t brightness_ = 255;
    bool switched_off_ = false;  // by the backlight command
    Idle idle_ = Idle::Off;
    Idle forced_ = Idle::Off;  // by the idle command, until the next touch
    uint32_t last_inactive_ = 0;
    bool was_connected_ = false;

    // Last reported values
    int sent_page_ = -1;
    int sent_idle_ = -1;
    int sent_backlight_ = -1;
    bool sent_moodlight_ = false;

    bool dark() const
    {
        return level_ == 0;
    }
    void tick();
    void apply();
    void wake();
    void report();
    void on_shield(lv_event_code_t code);

    bool on_command(const char *command, const char *payload);
    void command_backlight(const char *payload);
    void command_idle(const char *payload);
};
