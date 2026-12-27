#pragma once

#include "mqtt_client.h"
#include <atomic>
#include <mutex>
#include <string>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "hasp_event.hpp"
#include "hasp_service.hpp"
#include "hasp_service_manager.hpp"

#include "utils/HaspParseContext.hpp"

#include "utils/HaspMessage.hpp"
#include "utils/HaspMessageWriter.hpp"

class HaspMqtt : public HaspService {
  public:
    explicit HaspMqtt(ServiceManager &mgr) : mgr_(mgr)
    {
        mode_ = ServiceMode::KeepAlive;  // default for http

        esp_event_handler_instance_register(HASP_EVENT,
            HASP_EVENT_CONNECTED,
            &HaspMqtt::hasp_event_handler,
            this,
            nullptr);

        esp_event_handler_instance_register(HASP_EVENT,
            HASP_EVENT_DISCONNECTED,
            &HaspMqtt::hasp_event_handler,
            this,
            nullptr);
    }
    ~HaspMqtt() override;

    const char *name() const override
    {
        return "mqtt";
    }

    esp_err_t start() override;
    esp_err_t stop() override;
    bool isRunning() const override;

    esp_err_t get_config(JsonObject obj) const override;
    esp_err_t set_config(JsonObjectConst obj) override;

    /** Publish UTF-8 payload (no-op if not connected) */
    esp_err_t publish(const char *topic, const char *data, int qos = 0, bool retain = false);

    bool isConnected() const
    {
        return connected_;
    }

    /** The last attempt to reach the broker failed; the client keeps retrying. */
    bool hasFailed() const
    {
        return failed_;
    }

  private:
    ServiceManager &mgr_;
    esp_mqtt_client_handle_t client_ = nullptr;
    // HaspTaskParseContext context_;
    /**
     * @brief Builds single-frame MQTT messages and reassembles split MQTT payloads in PSRAM.
     */
    HaspMessageWriter _writer{ MessageSource::Mqtt, 128 * 1024, 8 * 1024, "MQTT" };

    bool started_ = false;
    std::atomic<bool> connected_{ false };
    std::atomic<bool> failed_{ false };
    bool handlers_registered_ = false;

    std::string host_;
    uint32_t port_ = 1883;
    std::string user_;
    std::string password_;
    std::string client_id_;
    std::string lwt_topic_;  // hasp/<client_id>/LWT: "online" / "offline", retained

    esp_event_handler_instance_t hasp_conn_inst_ = nullptr;
    esp_event_handler_instance_t hasp_disc_inst_ = nullptr;

    // Object events are published by a separate task, so a slow network never blocks the LVGL thread
    QueueHandle_t state_queue_ = nullptr;
    TaskHandle_t state_task_ = nullptr;
    std::mutex client_mutex_;  // keeps client_ alive while the state task publishes

    void start_state_task();
    static void on_object_state(const char *object, const char *payload, void *user);
    static void state_task(void *arg);

    esp_err_t load_from_nvs();
    esp_err_t start_backend();
    esp_err_t stop_backend();

    void register_hasp_handlers();
    void unregister_hasp_handlers();

    static void mqtt_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data);
    static void hasp_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data);

    void on_mqtt_connected();
    void on_mqtt_disconnected();
    void on_network_up();
    void on_network_down();

    void on_mqtt_data(esp_mqtt_event_handle_t event);
    void handle_single_frame_mqtt(const char *topic, const char *data, size_t len);
    void handle_chunked_mqtt(
        const char *topic, const char *data, size_t chunk_len, size_t offset, size_t total_len, uint32_t now_ms);

    void subscribe_to_topics();
};