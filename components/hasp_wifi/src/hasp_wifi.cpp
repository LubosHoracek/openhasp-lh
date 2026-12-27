#include "hasp_wifi.hpp"
#include "hasp_event.hpp"
#include "sdkconfig.h"

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "nvs_flash.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <cstring>
static const char *TAG = "HASP_WIFI";

// Setup access point, reachable at the ESP-IDF default address 192.168.4.1.
// It is open; the web interface behind it asks for its own password.
static constexpr char AP_SSID[] = "ESP32_HASP";
// The ESP-IDF default region only covers channels 1-11 properly; Europe also uses 12 and 13
static constexpr char COUNTRY[] = "CZ";
static constexpr int AP_AFTER_S = 45;            // time without a connection before the AP opens
static constexpr int AP_RETRY_S = 30;            // station retry interval while the AP is on
static constexpr int AP_RETRY_CLIENT_S = 120;    // same with a client: each retry disturbs the AP

#if CONFIG_ESP_HOSTED_HOST
#include "esp_hosted.h"
#include "esp_hosted_ota.h"
#define CONFIG_OTA_VERSION_CHECK_HOST_SLAVE 1

#ifdef CONFIG_OTA_VERSION_CHECK_HOST_SLAVE
/* Compare host and slave firmware versions */
static int compare_self_version_with_slave_version(uint32_t slave_version)
{
    uint32_t host_version =
        ESP_HOSTED_VERSION_VAL(ESP_HOSTED_VERSION_MAJOR_1, ESP_HOSTED_VERSION_MINOR_1, ESP_HOSTED_VERSION_PATCH_1);

    // mask out patch level
    // compare major.minor only
    slave_version &= 0xFFFFFF00;
    host_version &= 0xFFFFFF00;

    if (host_version == slave_version) {
        // versions match
        return 0;
    } else if (host_version > slave_version) {
        // host version > slave version
#ifndef CONFIG_ESP_HOSTED_FW_VERSION_MISMATCH_WARNING_SUPPRESS
        ESP_LOGW(TAG,
            "Version mismatch: Host [%u.%u.%u] > Co-proc [%u.%u.%u] ==> Upgrade co-proc to avoid RPC timeouts",
            ESP_HOSTED_VERSION_PRINTF_ARGS(host_version),
            ESP_HOSTED_VERSION_PRINTF_ARGS(slave_version));
#endif
        return -1;
    } else {
        // host version < slave version
#ifndef CONFIG_ESP_HOSTED_FW_VERSION_MISMATCH_WARNING_SUPPRESS
        ESP_LOGW(TAG,
            "Version mismatch: Host [%u.%u.%u] < Co-proc [%u.%u.%u] ==> Upgrade host to avoid compatibility issues",
            ESP_HOSTED_VERSION_PRINTF_ARGS(host_version),
            ESP_HOSTED_VERSION_PRINTF_ARGS(slave_version));
#endif
        return 1;
    }
}

/* Check host-slave version compatibility */
static int compare_host_slave_version(void)
{
    ESP_LOGI(TAG,
        "Host firmware version: %d.%d.%d",
        ESP_HOSTED_VERSION_MAJOR_1,
        ESP_HOSTED_VERSION_MINOR_1,
        ESP_HOSTED_VERSION_PATCH_1);

    /* Get slave version via RPC */
    esp_hosted_coprocessor_fwver_t slave_version_struct = { 0 };
    esp_err_t ret = esp_hosted_get_coprocessor_fwversion(&slave_version_struct);

    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Could not get slave firmware version (error: %s)", esp_err_to_name(ret));
        ESP_LOGW(TAG, "Proceeding without version compatibility check");
        return ESP_OK;
    }

    /* Convert slave version to 32-bit value for comparison */
    uint32_t slave_version =
        ESP_HOSTED_VERSION_VAL(slave_version_struct.major1, slave_version_struct.minor1, slave_version_struct.patch1);

    /* Log versions */
    ESP_LOGI(TAG,
        "Slave firmware version: %" PRIu32 ".%" PRIu32 ".%" PRIu32,
        slave_version_struct.major1,
        slave_version_struct.minor1,
        slave_version_struct.patch1);

    return compare_self_version_with_slave_version(slave_version);
}
#endif

#endif  // CONFIG_ESP_HOSTED_HOST

// ---------------------------------------------------------------------------
// Construction / destruction
// ---------------------------------------------------------------------------

HaspWifi::~HaspWifi()
{
    stop_backend();
}

// ---------------------------------------------------------------------------
// Config
// ---------------------------------------------------------------------------

esp_err_t HaspWifi::get_config(JsonObject obj) const
{
    // We write into obj[name()]  i.e. obj["wifi"]
    JsonObject wifi = obj[name()].to<JsonObject>();

    std::string ssid, password, hostname;

    if (!ssid_.empty())
        ssid = ssid_;
    else
        nvs_get_string("ssid", ssid);

    if (!password_.empty())
        password = password_;
    else
        nvs_get_string("password", password);

    if (!hostname_.empty())
        hostname = hostname_;
    else
        nvs_get_string("hostname", hostname);

    wifi["ssid"] = ssid;
    wifi["password"] = "******";  // always masked
    wifi["hostname"] = hostname;

    return ESP_OK;
}

esp_err_t HaspWifi::set_config(JsonObjectConst obj)
{
    // Caller may pass either the full document or just the "wifi" object.
    // Prefer the nested object if it exists.
    JsonObjectConst wifi = obj[name()] | obj;  // fallback to obj itself

    // Keep the working credentials until the new ones have proven themselves. Without a
    // connection there is nothing worth keeping: if the new ones fail, the AP opens again.
    std::string old_ssid, old_password;
    nvs_get_string("ssid", old_ssid);
    nvs_get_string("password", old_password);

    if (wifi["ssid"].is<const char *>()) {
        ssid_ = wifi["ssid"].as<std::string>();
        nvs_set_string("ssid", ssid_);
    }

    if (wifi["password"].is<const char *>()) {
        std::string pw = wifi["password"].as<std::string>();
        if (pw != "******") {  // only set when it really changed
            password_ = pw;
            nvs_set_string("password", password_);
        }
    }

    std::string new_ssid, new_password;
    nvs_get_string("ssid", new_ssid);
    nvs_get_string("password", new_password);
    if (connected_ && !old_ssid.empty() && (new_ssid != old_ssid || new_password != old_password)) {
        bool pending = false;
        nvs_get_bool("trial", pending);
        if (!pending) {  // a pending trial already holds the last working credentials
            nvs_set_string("prev_ssid", old_ssid);
            nvs_set_string("prev_password", old_password);
            nvs_set_bool("trial", true);
        }
    }

    if (wifi["hostname"].is<const char *>()) {
        hostname_ = wifi["hostname"].as<std::string>();
        nvs_set_string("hostname", hostname_);
    }

    return ESP_OK;
}

esp_err_t HaspWifi::load_from_nvs()
{
    nvs_get_string("ssid", ssid_);
    nvs_get_string("password", password_);
    nvs_get_string("hostname", hostname_);

    if (ssid_.empty()) {
        ESP_LOGW(TAG, "No SSID configured");
        return ESP_ERR_INVALID_STATE;
    }
    return ESP_OK;
}

// ---------------------------------------------------------------------------
// Start / Stop
// ---------------------------------------------------------------------------

esp_err_t HaspWifi::start_backend()
{
    if (started_)
        return ESP_OK;

#ifdef CONFIG_ESP_HOSTED_HOST
    ESP_ERROR_CHECK(esp_hosted_init());

    if (esp_hosted_connect_to_slave() == ESP_OK) {
        ESP_LOGI(TAG, "ESP-Hosted initialized successfully");
    } else {
        ESP_LOGE(TAG, "Failed to connect to slave");
        // return ESP_FAIL;
    }

#ifdef CONFIG_OTA_VERSION_CHECK_HOST_SLAVE
    /* Check host-slave version compatibility */
    int host_slave_version_not_compatible = compare_host_slave_version();
#endif

#endif  // CONFIG_ESP_HOSTED_HOST

    log_memory();

    // Without credentials only the setup access point is started
    load_from_nvs();

    // TCP/IP stack + default event loop (safe to call multiple times)
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    // ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    esp_err_t err = esp_wifi_init(&cfg);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_init failed: %s (0x%x)", esp_err_to_name(err), (unsigned int)err);
        return err;  // Temporary diagnostic: avoid rebooting
    }

    // Register handlers
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT,
        ESP_EVENT_ANY_ID,
        &HaspWifi::wifi_event_handler,
        this,
        nullptr));
    ESP_ERROR_CHECK(
        esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &HaspWifi::ip_event_handler, this, nullptr));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));

    // Hostname (optional)
    if (!hostname_.empty()) {
        esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        if (netif) {
            esp_netif_set_hostname(netif, hostname_.c_str());
        }
    }

    // Our own NVS keys are the only place where credentials are kept
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));

    // true: follow the country announced by the access point once connected
    err = esp_wifi_set_country_code(COUNTRY, true);
    if (err != ESP_OK)
        ESP_LOGW(TAG, "Could not set the WiFi country: %s", esp_err_to_name(err));

    if (ssid_.empty()) {
        err = start_ap();
        if (err == ESP_OK)
            err = esp_wifi_start();
        if (err != ESP_OK)
            return err;
        started_ = true;
    } else {
        start_trial_if_pending();
        started_ = true;  // before the radio starts: the event handler checks it
        err = apply_and_start();
        if (err != ESP_OK) {
            started_ = false;
            return err;
        }
        ensure_link_task();
        ESP_LOGI(TAG, "WiFi service started, connecting to '%s'", ssid_.c_str());
    }

    log_memory();
    return ESP_OK;
}

void HaspWifi::start_trial_if_pending()
{
    bool pending = false;
    if (nvs_get_bool("trial", pending) != ESP_OK || !pending)
        return;

    ESP_LOGW(TAG, "Trying new WiFi credentials for '%s'", ssid_.c_str());
    // Writes NVS, so the stack must be in internal RAM (xTaskCreate default)
    trial_active_ = true;
    if (xTaskCreate(trial_task, "wifi_trial", 4096, this, 3, nullptr) != pdPASS) {
        trial_active_ = false;
        ESP_LOGE(TAG, "Could not start WiFi trial task");
    }
}

void HaspWifi::trial_task(void *arg)
{
    auto *self = static_cast<HaspWifi *>(arg);
    constexpr int TIMEOUT_S = 90;

    for (int i = 0; i < TIMEOUT_S * 2 && !self->connected_; ++i)
        vTaskDelay(pdMS_TO_TICKS(500));

    if (self->connected_) {
        ESP_LOGI(TAG, "New WiFi credentials work");
        self->nvs_set_bool("trial", false);
        self->nvs_erase_key("prev_ssid");
        self->nvs_erase_key("prev_password");
        self->trial_active_ = false;
    } else {
        std::string ssid, password;
        self->nvs_get_string("prev_ssid", ssid);
        self->nvs_get_string("prev_password", password);
        ESP_LOGE(TAG, "No connection after %d s, going back to '%s'", TIMEOUT_S, ssid.c_str());
        if (!ssid.empty()) {
            self->nvs_set_string("ssid", ssid);
            self->nvs_set_string("password", password);
        }
        self->nvs_set_bool("trial", false);
        esp_restart();
    }
    vTaskDelete(nullptr);
}

// ---------------------------------------------------------------------------
// Setup access point
// ---------------------------------------------------------------------------

esp_err_t HaspWifi::start_ap()
{
    if (!esp_netif_get_handle_from_ifkey("WIFI_AP_DEF"))
        esp_netif_create_default_wifi_ap();

    wifi_config_t conf = {};
    memcpy(conf.ap.ssid, AP_SSID, sizeof(AP_SSID) - 1);
    conf.ap.ssid_len = sizeof(AP_SSID) - 1;
    conf.ap.channel = 1;
    conf.ap.authmode = WIFI_AUTH_OPEN;
    conf.ap.max_connection = 4;

    // Set first: from now on the event handler leaves reconnecting to link_task
    ap_active_ = true;
    if (started_)
        esp_wifi_disconnect();  // a permanently scanning station would make the AP unusable

    esp_err_t err = esp_wifi_set_mode(ssid_.empty() ? WIFI_MODE_AP : WIFI_MODE_APSTA);
    if (err == ESP_OK)
        err = esp_wifi_set_config(WIFI_IF_AP, &conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Could not open the setup access point: %s", esp_err_to_name(err));
        stop_ap();
        return err;
    }

    ESP_LOGW(TAG, "Setup access point '%s' is open, go to http://192.168.4.1", AP_SSID);
    log_memory();
    return ESP_OK;
}

void HaspWifi::stop_ap()
{
    esp_wifi_set_mode(WIFI_MODE_STA);
    ap_active_ = false;
    ESP_LOGI(TAG, "Setup access point closed");
}

void HaspWifi::ensure_link_task()
{
    if (link_task_running_.exchange(true))
        return;
    if (xTaskCreate(link_task, "wifi_link", 4096, this, 3, nullptr) != pdPASS) {
        link_task_running_ = false;
        ESP_LOGE(TAG, "Could not start WiFi link task");
    }
}

void HaspWifi::link_task(void *arg)
{
    auto *self = static_cast<HaspWifi *>(arg);

    do {
        int waited = 0;  // seconds since the start or since the last retry
        while (self->started_ && !self->connected_) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            waited++;

            if (!self->ap_active_) {
                if (waited >= AP_AFTER_S && !self->trial_active_ && !self->connected_) {
                    // On failure keep connecting and try the AP again later
                    if (self->start_ap() != ESP_OK)
                        esp_wifi_connect();
                    waited = 0;
                }
                continue;
            }

            wifi_sta_list_t clients = {};
            esp_wifi_ap_get_sta_list(&clients);
            if (waited >= (clients.num > 0 ? AP_RETRY_CLIENT_S : AP_RETRY_S)) {
                esp_wifi_connect();
                waited = 0;
            }
        }

        if (self->started_ && self->ap_active_)
            self->stop_ap();

        self->link_task_running_ = false;
        // The connection may have dropped while the AP was being closed
    } while (self->started_ && !self->connected_ && !self->link_task_running_.exchange(true));

    vTaskDelete(nullptr);
}

esp_err_t HaspWifi::apply_and_start()
{
    wifi_config_t conf = {};
    strncpy(reinterpret_cast<char *>(conf.sta.ssid), ssid_.c_str(), sizeof(conf.sta.ssid) - 1);
    strncpy(reinterpret_cast<char *>(conf.sta.password), password_.c_str(), sizeof(conf.sta.password) - 1);
    conf.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    // Several access points can share the SSID: take the strongest, not the first one found
    conf.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    conf.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;

    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &conf));
    // 20 MHz is plenty for a display and copes better with interference and a weak signal
    esp_err_t err = esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW20);
    if (err != ESP_OK)
        ESP_LOGW(TAG, "Could not set the WiFi bandwidth: %s", esp_err_to_name(err));

    // Mains powered: modem sleep would only add latency and lose packets on a weak signal
    err = esp_wifi_set_ps(WIFI_PS_NONE);
    if (err != ESP_OK)
        ESP_LOGW(TAG, "Could not turn off WiFi power save: %s", esp_err_to_name(err));

    return esp_wifi_start();  // WIFI_EVENT_STA_START then connects
}

esp_err_t HaspWifi::stop_backend()
{
    if (!started_)
        return ESP_OK;

    started_ = false;  // first, so that link_task ends and nothing reconnects
    esp_wifi_disconnect();
    esp_wifi_stop();
    esp_wifi_deinit();

    // Note: we leave the default event loop and netif alone
    // (other services may still need them)

    connected_ = false;
    ap_active_ = false;
    ESP_LOGI(TAG, "WiFi service stopped");
    return ESP_OK;
}

bool HaspWifi::isRunning() const
{
    return started_;
}

bool HaspWifi::isConnected() const
{
    return connected_;
}

std::string HaspWifi::getIp() const
{
    if (!connected_)
        return {};

    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!netif)
        return {};

    esp_netif_ip_info_t info;
    if (esp_netif_get_ip_info(netif, &info) != ESP_OK)
        return {};

    char buf[16];
    snprintf(buf, sizeof(buf), IPSTR, IP2STR(&info.ip));

    return buf;
}

// ---------------------------------------------------------------------------
// Event handlers
// ---------------------------------------------------------------------------

static void diag_task(void *)
{
    for (int n = 0; n < 5; n++) {
        esp_err_t e = esp_wifi_scan_start(nullptr, true);
        uint16_t c = 12;
        static wifi_ap_record_t r[12];
        esp_wifi_scan_get_ap_records(&c, r);
        ESP_LOGW("DIAG", "scan %d: %s, %u APs", n, esp_err_to_name(e), c);
        for (int i = 0; i < c; i++)
            ESP_LOGW("DIAG", "  %-14s ch%2d %d dBm", (char *)r[i].ssid, r[i].primary, r[i].rssi);
    }
    esp_wifi_connect();
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(3000));
        wifi_ap_record_t a;
        if (esp_wifi_sta_get_ap_info(&a) == ESP_OK) ESP_LOGW("DIAG", "rssi %d ch%d", a.rssi, a.primary);
    }
}

void HaspWifi::wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    auto *self = static_cast<HaspWifi *>(arg);

    switch (id) {
        case WIFI_EVENT_STA_START:
            xTaskCreate(diag_task, "diag", 4096, nullptr, 3, nullptr);
            break;

        case WIFI_EVENT_STA_DISCONNECTED: {
            // Reasons: wifi_err_reason_t, e.g. 200 = beacons lost, 201 = network not found, 15/204 = wrong password
            const auto *event = static_cast<wifi_event_sta_disconnected_t *>(data);
            ESP_LOGW(TAG, "Link lost: reason %u, RSSI %d dBm", (unsigned)event->reason, (int)event->rssi);
            self->on_network_down();
            if (!self->started_)
                break;
            self->ensure_link_task();
            if (!self->ap_active_)  // otherwise link_task reconnects at a slower pace
                esp_wifi_connect();
            break;
        }

        default:
            break;
    }
}

void HaspWifi::ip_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    auto *self = static_cast<HaspWifi *>(arg);

    if (id == IP_EVENT_STA_GOT_IP) {
        auto *event = static_cast<ip_event_got_ip_t *>(data);
        char buf[16];
        snprintf(buf, sizeof(buf), IPSTR, IP2STR(&event->ip_info.ip));
        ESP_LOGI(TAG, "Got IP: %s", buf);
        self->on_network_up();
    }
}

void HaspWifi::on_network_up()
{
    connected_ = true;
    std::string ip = getIp();
    ESP_LOGI(TAG, "Got IP: %s", ip.c_str());
    esp_event_post(HASP_EVENT, HASP_EVENT_CONNECTED, nullptr, 0, 0);
}

void HaspWifi::on_network_down()
{
    connected_ = false;
    ESP_LOGW(TAG, "Disconnected");
    esp_event_post(HASP_EVENT, HASP_EVENT_DISCONNECTED, nullptr, 0, 0);
}