#pragma once

#include <ArduinoJson.h>

#include <string>
#include <strings.h>

/** on/off, true/false, yes/no, 1/0. Leaves `on` alone and returns false for anything else. */
inline bool parse_switch(const char *text, bool &on)
{
    for (const char *word : { "on", "true", "yes", "1" }) {
        if (!strcasecmp(text, word))
            return on = true, true;
    }
    for (const char *word : { "off", "false", "no", "0" }) {
        if (!strcasecmp(text, word))
            return on = false, true;
    }
    return false;
}

inline bool parse_switch_json(JsonVariantConst value, bool &on)
{
    return parse_switch(value.as<std::string>().c_str(), on);
}
