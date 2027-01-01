/*
 * SPDX-FileCopyrightText: 2026 Francis Van Roie / openHASP
 *
 * SPDX-License-Identifier: MIT
 */
#include <atomic>
#include <ctime>
#include <string>

#include <sys/stat.h>

#include "esp_log.h"
#include "esp_system.h"
#include "esp_wifi_types.h"
#include "nvs_flash.h"

#include "esp_board_device.h"
#include "esp_board_manager.h"
#include "esp_board_periph.h"

#include "esp_lcd_panel_ops.h"
#include "esp_lcd_touch.h"

#include "dev_display_lcd.h"  // for dev_display_lcd_handles_t
// or the generated / device headers that declare the structs

#include "board_lvgl.hpp"
#include "buttons.hpp"
#include "ch422g.hpp"
#include "display_power.hpp"
#include "splash.hpp"
#include "esp_lv_adapter.h"
#include "lvgl.h"

#include "hasp_fs.hpp"
#include "hasp_sd.hpp"
#include "hasp_ftp.hpp"
#include "hasp_http.hpp"
#include "hasp_log.hpp"
#include "hasp_mqtt.hpp"
#include "hasp_service_manager.hpp"
#include "hasp_time.hpp"
#include "hasp_wifi.hpp"

#include "Hasp.hpp"

static const char *TAG = "main";

static ServiceManager mgr;
static HaspWifi wifi;
static HaspFtp ftp(mgr);        // only knows the manager
static HaspHttp http(mgr);      // only knows the manager
static HaspMqtt mqtt(mgr);      // only knows the manager
static HaspTime time_svc(mgr);  // only knows the manager

/** Says goodbye to the broker first, so that it does not take the display for online until the timeout. */
static void restart_display()
{
    const auto task = [](void *) {
        mqtt.stop();
        esp_restart();
    };
    static bool requested = false;
    if (requested)
        return;
    requested = true;
    if (xTaskCreate(task, "restart", 4096, nullptr, 5, nullptr) != pdPASS)
        esp_restart();
}

static DisplayPower display_power({
    .connected = [] { return mqtt.isConnected(); },
    .busy = splash_active,
    .restart = restart_display,
});

// extern const esp_board_device_desc_t g_esp_board_devices[];

static void lvgl_log_cb(lv_log_level_t level, const char *buf)
{
    /*
    LV_LOG_LEVEL_TRACE: A lot of logs to give detailed information
    LV_LOG_LEVEL_INFO: Log important events.
    LV_LOG_LEVEL_WARN: Log if something unwanted happened but didn't cause a problem.
    LV_LOG_LEVEL_ERROR: Log only critical issues, where the system may fail.
    LV_LOG_LEVEL_USER: Log only custom log messages added by the user.
    */
    esp_log_level_t log_level = ESP_LOG_VERBOSE;

    // Routes directly through the standard formatter engine with an LVGL tag label
    switch (level) {
        case LV_LOG_LEVEL_TRACE:
            log_level = ESP_LOG_DEBUG;
            break;
        case LV_LOG_LEVEL_INFO:
            log_level = ESP_LOG_INFO;
            break;
        case LV_LOG_LEVEL_WARN:
            log_level = ESP_LOG_WARN;
            break;
        case LV_LOG_LEVEL_ERROR:
            log_level = ESP_LOG_ERROR;
            break;
        default:
            log_level = ESP_LOG_VERBOSE;
            break;
    }

    hasp_log_printf_with_tag(log_level, "LVGL", "%s\n", buf);
}

// Copied once the services have started, the LVGL thread then reads them safely
static std::string configured_ssid;
static std::string configured_broker;
static std::atomic<bool> services_started{ false };

/** State of the network for the start-up screen; runs on the LVGL thread. */
static SplashStatus splash_status()
{
    using State = SplashState;
    SplashStatus s;

    if (!services_started) {
        s.wifi = { State::Busy, "Starting" };
        s.mqtt = s.time = { State::Waiting, "Waiting for WiFi" };
        return s;
    }

    const bool wifi_up = wifi.isConnected();
    const bool mqtt_used = !configured_broker.empty();

    if (wifi_up) {
        s.wifi = { State::Ok, configured_ssid };
        s.ip = { State::Ok, wifi.getIp() };
    } else if (wifi.isApActive()) {
        s.wifi = { State::Error, std::string("Setup WiFi: ") + HaspWifi::apSsid() };
        s.ip = { State::Waiting, "http://192.168.4.1" };
    } else {
        switch (wifi.lastFailure()) {
            case 0:
                s.wifi = { State::Busy, "Connecting to " + configured_ssid };
                break;
            case WIFI_REASON_NO_AP_FOUND:
                s.wifi = { State::Error, configured_ssid + " not found" };
                break;
            case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
            case WIFI_REASON_HANDSHAKE_TIMEOUT:
            case WIFI_REASON_AUTH_FAIL:
                s.wifi = { State::Error, "Check the password" };
                break;
            default:
                s.wifi = { State::Error, "Retrying " + configured_ssid };
                break;
        }
    }

    if (!mqtt_used)
        s.mqtt = { State::Off, "Not configured" };
    else if (!wifi_up)
        s.mqtt = { State::Waiting, "Waiting for WiFi" };
    else if (mqtt.isConnected())
        s.mqtt = { State::Ok, configured_broker };
    else if (mqtt.hasFailed())
        s.mqtt = { State::Error, "No reply: " + configured_broker };
    else
        s.mqtt = { State::Busy, "Connecting to " + configured_broker };

    if (time_svc.isSynced()) {
        const struct tm now = HaspTime::localTime();
        char buf[32];
        strftime(buf, sizeof(buf), "%d.%m.%Y %H:%M:%S", &now);
        s.time = { State::Ok, buf };
    } else if (wifi_up) {
        s.time = { State::Busy, "Asking the time server" };
    } else {
        s.time = { State::Waiting, "Waiting for WiFi" };
    }

    s.connected = wifi_up && (!mqtt_used || mqtt.isConnected());
    return s;
}

/** Without pages.jsonl the display would stay empty and look frozen: says where to upload it. LVGL lock held. */
static void show_no_pages_hint()
{
    static lv_obj_t *label = nullptr;
    lv_obj_t *screen = lv_screen_active();

    lv_obj_t *box = lv_obj_create(screen);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(box, lv_color_black(), 0);

    label = lv_label_create(box);
    lv_obj_set_width(label, LV_PCT(96));
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_label_set_text(label, "");
    lv_obj_center(label);

    const auto update = [](lv_timer_t *) {
        const std::string text = "No pages yet\n\nUpload pages.jsonl at\n" +
                                 (wifi.isConnected() ? "http://" + wifi.getIp() : std::string("(waiting for WiFi)")) +
                                 "\nand restart the display";
        if (text != lv_label_get_text(label)) {
            lv_label_set_text(label, text.c_str());
            ESP_LOGI(TAG, "No pages.jsonl, hint: %s", wifi.isConnected() ? wifi.getIp().c_str() : "waiting for WiFi");
        }
    };
    lv_timer_t *timer = lv_timer_create(update, 1000, nullptr);
    // Pages can still come by MQTT, they may also replace the screen
    lv_obj_add_event_cb(
        box,
        [](lv_event_t *e) { lv_timer_delete(static_cast<lv_timer_t *>(lv_event_get_user_data(e))); },
        LV_EVENT_DELETE,
        timer);
    update(timer);
}

static void board_init()
{
    esp_board_manager_print_board_info();
    ESP_ERROR_CHECK(esp_board_manager_init());
    esp_board_manager_print();

// Re-initialize the Makerfabs SD card to ensure it is mounted and ready for use
// after the LVGL display is initialized. This is a workaround for an issue where
// the SD card may not be properly initialized on some boards.
#if 0
    esp_board_manager_deinit_device_by_name("sdcard");
    esp_board_periph_deinit("spi_master");
    esp_board_periph_init("spi_master");
    esp_board_manager_init_device_by_name("sdcard");
#endif
}

extern "C" void app_main()
{
    // Run the board initialization from board manager config
    board_init();  // initialize the board and peripherals (GPIO, I2C, SPI, etc.)

    // Run the LVGL initialization from board manager custom config
    ESP_ERROR_CHECK(board_lvgl_init());

    // From here the LVGL task runs; app_main can return or do other work

    // Set the LVGL log callback
    lv_log_register_print_cb(lvgl_log_cb);
    hasp_log_init();

    ESP_ERROR_CHECK(nvs_flash_init());

    ESP_ERROR_CHECK(hasp_fs_init());  // before network services

    // Before the pages, they may show images from the card. A missing card is not an error.
    hasp_sd_init({
#if CONFIG_OPENHASP_CH422G
        .select = [](bool selected) { return ch422g_set(CH422G_SD_CS, !selected); },
#else
        .select = nullptr,
#endif
        .lock = [] { return esp_lv_adapter_lock(5000) == ESP_OK; },
        .unlock = [] { esp_lv_adapter_unlock(); },
    });

    // Registration order = start order
    mgr.add(&wifi);
    mgr.add(&http);
    mgr.add(&mqtt);
    mgr.add(&ftp);
    mgr.add(&time_svc);
    mgr.add(&display_power);

    // The WiFi network is set in the web UI. Without a working one the display opens the
    // access point ESP32_HASP, with the web UI at http://192.168.4.1
    {
        JsonDocument doc;
        doc["wifi"]["hostname"] = "openhasp";
    //    mgr.set_defaults(doc.as<JsonObject>());
    }

    // First-run defaults only: settings changed later (e.g. in the web UI) are kept
    {
        JsonDocument doc;
        doc["mqtt"]["host"] = "10.0.0.79";
        doc["mqtt"]["port"] = 1883;
        doc["mqtt"]["user"] = "";
        doc["mqtt"]["password"] = "";
        doc["mqtt"]["client_id"] = "openhasp";
    //    mgr.set_defaults(doc.as<JsonObject>());
    }

    {
        JsonDocument doc;
        doc["time"]["server"] = "pool.ntp.org";
        doc["time"]["server2"] = "time.nist.gov";
        doc["time"]["tz"] = "CET-1CEST,M3.5.0,M10.5.0/3";
        doc["time"]["interval"] = 60;  // minutes
        mgr.set_defaults(doc.as<JsonObject>());
    }

    // The LVGL task is already running (renders asynchronously), so all LVGL API
    // calls from this task must be done under the adapter lock.
    if (esp_lv_adapter_lock(-1) == ESP_OK) {
        splash_show(splash_status);  // covers the display until WiFi and MQTT are connected
        hasp.init();                 // initialize fonts, styles, pages
        display_power.begin();       // backlight, inactivity and their MQTT commands
        buttons_init([] { return !splash_active() && display_power.on_button(); });
        struct stat st;
        if (stat("/littlefs/pages.jsonl", &st) != 0)
            show_no_pages_hint();
        esp_lv_adapter_unlock();
    }

    // Build pages from /littlefs/pages.jsonl (e.g. uploaded via FTP); parsed asynchronously by the LVGL timer.
    // They are built under the start-up screen, so values sent right after connecting find their objects.
    // from_lvfs_file() takes the LVGL lock itself, so it must be called WITHOUT holding it.
    {
        HaspTaskParseContext ctx;
        hasp.from_lvfs_file(nullptr, "L:/pages.jsonl", ctx);
    }

    vTaskDelay(pdMS_TO_TICKS(500));  // debug

    mgr.startAll();  // wifi first, then http

    {
        JsonDocument doc;
        mgr.get_config(doc.to<JsonObject>());
        configured_ssid = doc["wifi"]["ssid"] | "";
        configured_broker = doc["mqtt"]["host"] | "";
        services_started = true;
    }

    // Wait until we have an IP (simple polling for MVP)
    while (!wifi.isConnected()) {
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    ESP_LOGI(TAG, "IP: %s", wifi.getIp().c_str());

    // FTP may fail at boot with ESP_ERR_NO_MEM while LVGL is still decoding images
    // (internal RAM is tight). Retry a few times once the system has settled.
    for (int i = 0; i < 10 && ftp.isEnabled() && !ftp.isRunning(); i++)
    {
        vTaskDelay(pdMS_TO_TICKS(3000));
        ESP_LOGW(TAG, "FTP not running, retrying (%d/10)", i + 1);
        ftp.start();
    }

    // Wait for the first NTP answer (max ~30 s)
    for (int i = 0; i < 60 && !time_svc.isSynced(); ++i) {
        vTaskDelay(pdMS_TO_TICKS(500));
    }

    if (time_svc.isSynced()) {
        ESP_LOGI(TAG, "Time: %s (epoch %lld)", time_svc.iso8601().c_str(), static_cast<long long>(time_svc.epoch()));
    } else {
        ESP_LOGW(TAG, "NTP sync did not complete yet");
    }
}
