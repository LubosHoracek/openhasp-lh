#pragma once
#include "lvgl.h"
#include <ArduinoJson.h>
#include <string.h>

#include "HaspColors.hpp"
#include "HaspFonts.hpp"
#include "HaspObjects.hpp"
#include "HaspPages.hpp"
#include "HaspParser.hpp"
#include "HaspStyles.hpp"

#include "utils/HaspParseContext.hpp"
#include "utils/hasp_enums.hpp"

#include "utils/HaspMessage.hpp"
#include "utils/HaspMessageReader.hpp"
#include "utils/HaspMessageWriter.hpp"

#define HASP_PROPERTY_ID_TYPE(id) (LV_PROPERTY_ID_TYPE(id) & 0x0F)
#define HASP_PROPERTY_ID_TYPE2(id) (((id) >> LV_PROPERTY_TYPE2_SHIFT) & 0x0F)
#define HASP_PROPERTY_ID_INDEX(id) ((id) & 0x00FFFFFF)

class HaspParser;  // Forward declaration

class Hasp {
  public:
    Hasp();  // Constructor

    void init();

    // Current page
    lv_obj_t *current_page();

    // Object lookup
    lv_obj_t *find_object(const char *name);

    // Property operations
    bool set(const char *object, const char *property, JsonVariantConst value);

    bool get(const char *object, const char *property, JsonVariant output);

    // Conversion from JSONL string to JsonVariantConst before parsing
    void from_jsonl_str(const char *topic, const char *value, size_t value_len, HaspParseContext &ctx);
    void from_lvfs_file(const char *topic, const char *path, HaspParseContext &ctx);

    // Parse JSON variant and dispatch to appropriate handler
    bool parse_json_variant(const char *topic, JsonVariantConst json, HaspParseContext &ctx);
    bool parse_json_object(const char *topic, JsonObjectConst json, HaspParseContext &ctx);
    bool parse_json_array(const char *topic, JsonArrayConst json, HaspParseContext &ctx);
    bool parse_json_string(const char *topic, const char *value, HaspParseContext &ctx);

    HaspColors colors;
    HaspFonts fonts;
    HaspObjects objects;
    HaspPages pages;
    HaspStyles styles;
    HaspParser parser;

    bool enqueue(HaspMessage &msg);

    /**
     * @brief Receives object events, e.g. object "p1b13", payload `{"event":"up","val":28,"tag":{...}}`.
     *
     * Called on the LVGL thread, so the handler must not block.
     */
    using StateHandler = void (*)(const char *object, const char *payload, void *user);

    void set_state_handler(StateHandler handler, void *user)
    {
        _state_user = user;
        _state_handler = handler;
    }

    void publish_state(const char *object, const char *payload)
    {
        if (_state_handler)
            _state_handler(object, payload, _state_user);
    }

    /**
     * @brief Handles commands without an object, e.g. topic `hasp/plate/command/page`, payload `2`.
     *
     * Called on the LVGL thread. Returns `false` for an unknown command, which is then parsed as JSONL.
     */
    using CommandHandler = bool (*)(const char *command, const char *payload, void *user);

    void set_command_handler(CommandHandler handler, void *user)
    {
        _command_user = user;
        _command_handler = handler;
    }

    bool run_command(const char *topic, const char *payload);

  private:
    CommandHandler _command_handler = nullptr;
    void *_command_user = nullptr;
    StateHandler _state_handler = nullptr;
    void *_state_user = nullptr;

    friend class HaspParser;

    // struct HaspMessage
    // {
    //     char *topic;
    //     char *payload;
    //     size_t payload_len;
    // };

    static constexpr uint32_t QUEUE_LENGTH = 32;
    static constexpr uint32_t TIMER_PERIOD_MS = 10;
    static constexpr uint32_t MAX_MESSAGES_PER_TICK = 2;

    // QueueHandle_t message_queue = nullptr;
    // lv_timer_t *message_timer = nullptr;

    // static void timer_callback(lv_timer_t *timer);

    // void process_messages(uint32_t max_messages);
    // void free_message(HaspMessage &msg);

    // Conversion

    void test_property_ids();
};

// Global instance
extern Hasp hasp;