#pragma once

#include "utils/HaspParseContext.hpp"

#include "lvgl.h"
#include <ArduinoJson.h>
#include <string.h>

class Hasp;        // Forward declaration of the Hasp class
class HaspParser;  // Forward declaration

class HaspColors {
  public:
    explicit HaspColors(Hasp &parent);

    bool parse(JsonObjectConst json, HaspParseContext &ctx)
    {
        return false;
    };

    bool fromJson(JsonVariantConst value, lv_color_t &color) const;
    /** Also takes a RGB565 number as classic openHASP does, e.g. 13891. */
    bool fromJsonOrRgb565(JsonVariantConst value, lv_color_t &color) const;
    void toJson(lv_color_t color, JsonVariant value) const;

  private:
    friend class HaspParser;
    Hasp &parent;
};