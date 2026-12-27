#pragma once

#include "hasp_service.hpp"
#include <atomic>
#include <string>
#include "esp_event_base.h"

class HaspWifi : public HaspService {
public:
    HaspWifi() = default;
    ~HaspWifi() override;

    const char* name() const override { return "wifi"; }
    bool isRunning() const override;

    esp_err_t get_config(JsonObject doc) const override;
    esp_err_t set_config(const JsonObjectConst doc) override;

    // Optional helpers
    bool isConnected() const;
    std::string getIp() const;
    /** The setup access point is open because there is no connection. */
    bool isApActive() const { return ap_active_; }
    /** Why the last attempt failed (wifi_err_reason_t), 0 = no failure since the last connection. */
    uint8_t lastFailure() const { return last_failure_; }
    static const char* apSsid();

protected:
    esp_err_t start_backend() override;
    esp_err_t stop_backend() override;

    void on_network_up() override;
    void on_network_down() override;

private:
    std::atomic<bool> started_{false};
    std::atomic<bool> connected_{false};
    std::atomic<bool> ap_active_{false};        // setup access point is on
    std::atomic<bool> trial_active_{false};     // new credentials are being tried
    std::atomic<bool> link_task_running_{false};
    std::atomic<uint8_t> last_failure_{0};

    std::string ssid_;
    std::string password_;
    std::string hostname_;

    // Event handling
    static void wifi_event_handler(void* arg, esp_event_base_t base,
                                   int32_t id, void* data);
    static void ip_event_handler(void* arg, esp_event_base_t base,
                                 int32_t id, void* data);

    esp_err_t load_from_nvs();          // fill ssid_/password_/hostname_
    esp_err_t apply_and_start();        // set config + start the radio

    // Runs only while there is no connection: opens the setup access point when
    // connecting takes too long and closes it again once the station has an IP.
    void ensure_link_task();
    static void link_task(void* arg);
    esp_err_t start_ap();
    void stop_ap();

    // Credentials that replace working ones are on trial until they connect once;
    // otherwise the previous ones are restored.
    void start_trial_if_pending();
    static void trial_task(void* arg);
};