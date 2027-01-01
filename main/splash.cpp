#include "splash.hpp"

#include "esp_log.h"
#include "lvgl.h"

#include <algorithm>
#include <cstring>

namespace {

constexpr uint32_t POLL_MS = 250;
constexpr uint32_t HOLD_MS = 2500;       // keep the last news readable
constexpr uint32_t TIME_WAIT_MS = 10000;  // the clock is nice to have, pages do not wait longer for it

constexpr uint32_t COLOR_TOP = 0x0A1033;
constexpr uint32_t COLOR_BOTTOM = 0x4A1766;
constexpr uint32_t COLOR_CYAN = 0x22D3EE;
constexpr uint32_t COLOR_PINK = 0xF472B6;
constexpr uint32_t COLOR_ORANGE = 0xFB923C;
constexpr uint32_t COLOR_GREEN = 0x4ADE80;
constexpr uint32_t COLOR_TEXT = 0xF1F5F9;
constexpr uint32_t COLOR_MUTED = 0x94A3B8;

struct Row {
    lv_obj_t *icon, *text, *dot, *spinner;
};

struct Splash {
    lv_obj_t *root;
    lv_obj_t *bar;
    Row wifi, ip, mqtt, time;
    int32_t ring[3];
    SplashPoll poll;
    uint32_t connected_since, time_since;
    bool connected, time_ok;
};

Splash *g_splash = nullptr;

const lv_font_t *font_large()
{
#if LV_FONT_MONTSERRAT_32
    return &lv_font_montserrat_32;
#elif LV_FONT_MONTSERRAT_24
    return &lv_font_montserrat_24;
#else
    return LV_FONT_DEFAULT;
#endif
}

const lv_font_t *font_medium()
{
#if LV_FONT_MONTSERRAT_20
    return &lv_font_montserrat_20;
#else
    return LV_FONT_DEFAULT;
#endif
}

lv_obj_t *box(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    return obj;
}

lv_obj_t *text(lv_obj_t *parent, const char *str, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, str);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    return label;
}

// Rings around the top right corner, each with a dot travelling along it
void orbit_cb(void *var, int32_t angle)
{
    auto *dot = static_cast<lv_obj_t *>(var);
    const int32_t radius = *static_cast<int32_t *>(lv_obj_get_user_data(dot));
    const int32_t half = lv_obj_get_style_width(dot, LV_PART_MAIN) / 2;
    const int32_t width = lv_display_get_horizontal_resolution(nullptr);
    lv_obj_set_pos(dot,
        width - ((radius * lv_trigo_cos(angle)) >> LV_TRIGO_SHIFT) - half,
        ((radius * lv_trigo_sin(angle)) >> LV_TRIGO_SHIFT) - half);
}

void add_orbit(lv_obj_t *root, int32_t &radius, uint32_t color, uint32_t period_ms)
{
    lv_obj_t *ring = box(root);
    lv_obj_set_size(ring, radius * 2, radius * 2);
    lv_obj_set_pos(ring, lv_display_get_horizontal_resolution(nullptr) - radius, -radius);
    lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(ring, 2, 0);
    lv_obj_set_style_border_color(ring, lv_color_hex(color), 0);
    lv_obj_set_style_border_opa(ring, LV_OPA_40, 0);

    lv_obj_t *dot = box(root);
    lv_obj_set_size(dot, 12, 12);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(dot, lv_color_hex(color), 0);
    lv_obj_set_user_data(dot, &radius);

    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, dot);
    lv_anim_set_exec_cb(&anim, orbit_cb);
    lv_anim_set_values(&anim, 0, 90);
    lv_anim_set_duration(&anim, period_ms);
    lv_anim_set_reverse_duration(&anim, period_ms);
    lv_anim_set_path_cb(&anim, lv_anim_path_ease_in_out);
    lv_anim_set_repeat_count(&anim, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&anim);
}

// On a narrow display the names are left out, the icons have to do
Row add_row(lv_obj_t *list, const char *symbol, const char *name, int32_t height, const lv_font_t *font, bool narrow)
{
    const int32_t lamp_size = std::min<int32_t>(22, height - 2);
    lv_obj_t *line = box(list);
    lv_obj_set_size(line, LV_PCT(100), height);
    lv_obj_set_style_radius(line, height / 3, 0);
    lv_obj_set_style_bg_color(line, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_10, 0);
    lv_obj_set_style_pad_hor(line, narrow ? 4 : 12, 0);
    lv_obj_set_style_pad_column(line, narrow ? 4 : 10, 0);
    lv_obj_set_flex_flow(line, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(line, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    Row row = {};
    const int32_t line_height = lv_font_get_line_height(font);
    row.icon = text(line, symbol, font, COLOR_MUTED);
    lv_obj_set_width(row.icon, line_height * 5 / 4);
    lv_obj_set_style_text_align(row.icon, LV_TEXT_ALIGN_CENTER, 0);

    if (!narrow) {
        lv_obj_t *title = text(line, name, font, COLOR_MUTED);
        lv_obj_set_width(title, line_height * 3);
    }

    row.text = text(line, "", font, COLOR_TEXT);
    lv_obj_set_height(row.text, line_height);
    lv_label_set_long_mode(row.text, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_flex_grow(row.text, 1);

    // Dot and spinner share one place
    lv_obj_t *lamp = box(line);
    lv_obj_set_size(lamp, lamp_size, lamp_size);

    row.dot = box(lamp);
    lv_obj_set_size(row.dot, 12, 12);
    lv_obj_center(row.dot);
    lv_obj_set_style_radius(row.dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(row.dot, LV_OPA_COVER, 0);

    row.spinner = lv_spinner_create(lamp);
    lv_obj_remove_style_all(row.spinner);
    lv_obj_set_size(row.spinner, lamp_size, lamp_size);
    lv_obj_set_style_arc_width(row.spinner, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(row.spinner, true, LV_PART_INDICATOR);
    lv_spinner_set_anim_params(row.spinner, 1200, 100);
    lv_obj_add_flag(row.spinner, LV_OBJ_FLAG_HIDDEN);
    return row;
}

void update_row(Row &row, const SplashRow &status)
{
    uint32_t color = COLOR_MUTED;
    switch (status.state) {
        case SplashState::Busy:
            color = COLOR_CYAN;
            break;
        case SplashState::Ok:
            color = COLOR_GREEN;
            break;
        case SplashState::Error:
            color = COLOR_ORANGE;
            break;
        case SplashState::Waiting:
        case SplashState::Off:
            break;
    }

    // Every setter redraws, so touch only what has changed
    if (strcmp(lv_label_get_text(row.text), status.text.c_str()) != 0)
        lv_label_set_text(row.text, status.text.c_str());

    const lv_color_t c = lv_color_hex(color);
    if (!lv_color_eq(lv_obj_get_style_text_color(row.icon, LV_PART_MAIN), c)) {
        lv_obj_set_style_text_color(row.icon, c, 0);
        lv_obj_set_style_arc_color(row.spinner, c, LV_PART_INDICATOR);
    }
    if (!lv_color_eq(lv_obj_get_style_bg_color(row.dot, LV_PART_MAIN), c))
        lv_obj_set_style_bg_color(row.dot, c, 0);

    const bool spinning = status.state == SplashState::Busy || status.state == SplashState::Error;
    if (lv_obj_has_flag(row.spinner, LV_OBJ_FLAG_HIDDEN) == spinning) {
        lv_obj_set_flag(row.spinner, LV_OBJ_FLAG_HIDDEN, !spinning);
        lv_obj_set_flag(row.dot, LV_OBJ_FLAG_HIDDEN, spinning);
    }
}

void close_splash(lv_timer_t *timer)
{
    lv_timer_delete(timer);
    lv_obj_delete(g_splash->root);  // the animations go with their objects
    delete g_splash;
    g_splash = nullptr;
    lv_indev_enable(nullptr, true);
    ESP_LOGI("SPLASH", "Connected, showing the pages");
}

void timer_cb(lv_timer_t *timer)
{
    Splash &s = *g_splash;
    const SplashStatus status = s.poll();

    update_row(s.wifi, status.wifi);
    update_row(s.ip, status.ip);
    update_row(s.mqtt, status.mqtt);
    update_row(s.time, status.time);

    int32_t done = 0;
    for (const SplashRow *row : { &status.wifi, &status.ip, &status.mqtt, &status.time }) {
        if (row->state == SplashState::Ok || row->state == SplashState::Off)
            done++;
    }
    const int32_t progress = 4 + done * 24;
    if (lv_bar_get_value(s.bar) != progress)
        lv_bar_set_value(s.bar, progress, LV_ANIM_ON);

    const bool time_ok = status.time.state == SplashState::Ok;
    if (time_ok && !s.time_ok)
        s.time_since = lv_tick_get();
    s.time_ok = time_ok;

    if (!status.connected) {
        s.connected = false;
        return;
    }
    if (!s.connected) {
        s.connected = true;
        s.connected_since = lv_tick_get();
    }
    const uint32_t elapsed = lv_tick_elaps(s.connected_since);
    const bool time_done = time_ok ? lv_tick_elaps(s.time_since) >= HOLD_MS : elapsed >= TIME_WAIT_MS;
    if (elapsed >= HOLD_MS && time_done)
        close_splash(timer);
}

}  // namespace

bool splash_active()
{
    return g_splash != nullptr;
}

void splash_show(SplashPoll poll)
{
    if (g_splash || !poll)
        return;

    g_splash = new Splash();
    Splash &s = *g_splash;
    s.poll = poll;

    const int32_t width = lv_display_get_horizontal_resolution(nullptr);
    const int32_t height = lv_display_get_vertical_resolution(nullptr);
    const bool small = std::min(width, height) < 300;
    const bool narrow = width < 300;
    const lv_font_t *font_title = small ? font_medium() : font_large();
    const lv_font_t *font_row = small ? LV_FONT_DEFAULT : font_medium();

    s.root = box(lv_layer_sys());
    lv_obj_move_to_index(s.root, 0);  // below the touch cursor
    lv_obj_set_size(s.root, width, height);
    lv_obj_set_style_bg_opa(s.root, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s.root, lv_color_hex(COLOR_TOP), 0);
    lv_obj_set_style_bg_grad_color(s.root, lv_color_hex(COLOR_BOTTOM), 0);
    lv_obj_set_style_bg_grad_dir(s.root, LV_GRAD_DIR_VER, 0);

    const int32_t unit = std::min(width, height);
    s.ring[0] = unit * 18 / 100;
    s.ring[1] = unit * 28 / 100;
    s.ring[2] = unit * 38 / 100;
    add_orbit(s.root, s.ring[0], COLOR_ORANGE, 3100);
    add_orbit(s.root, s.ring[1], COLOR_PINK, 4300);
    add_orbit(s.root, s.ring[2], COLOR_CYAN, 5900);

    // Title and version
    lv_obj_t *head = box(s.root);
    lv_obj_set_size(head, LV_PCT(100), height * 32 / 100);
    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(head, height / 50, 0);

    lv_obj_t *title = box(head);
    lv_obj_set_size(title, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(title, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(title, 10, 0);
    text(title, "openHASP", font_title, COLOR_CYAN);
    text(title, "+", font_title, COLOR_TEXT);
    text(title, "LVGL", font_title, COLOR_ORANGE);

    lv_obj_t *version = text(head, "", LV_FONT_DEFAULT, COLOR_TEXT);
    lv_label_set_text_fmt(version, "LVGL %d.%d.%d", lv_version_major(), lv_version_minor(), lv_version_patch());
    lv_obj_set_style_pad_hor(version, 12, 0);
    lv_obj_set_style_pad_ver(version, height < 200 ? 1 : 3, 0);
    lv_obj_set_style_radius(version, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(version, 1, 0);
    lv_obj_set_style_border_color(version, lv_color_hex(COLOR_PINK), 0);

    // Status rows
    const int32_t gap = height / 50;
    const int32_t row_height = height * 13 / 100;
    lv_obj_t *list = box(s.root);
    lv_obj_set_size(list, std::min<int32_t>(width * 92 / 100, 620), row_height * 4 + gap * 3);
    lv_obj_align(list, LV_ALIGN_TOP_MID, 0, height * 33 / 100);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, gap, 0);
    s.wifi = add_row(list, LV_SYMBOL_WIFI, "WiFi", row_height, font_row, narrow);
    s.ip = add_row(list, LV_SYMBOL_GPS, "IP", row_height, font_row, narrow);
    s.mqtt = add_row(list, LV_SYMBOL_SHUFFLE, "MQTT", row_height, font_row, narrow);
    s.time = add_row(list, LV_SYMBOL_BELL, "Time", row_height, font_row, narrow);

    // Overall progress along the bottom edge
    s.bar = lv_bar_create(s.root);
    lv_obj_remove_style_all(s.bar);
    lv_obj_set_size(s.bar, LV_PCT(100), std::max<int32_t>(height / 60, 4));
    lv_obj_align(s.bar, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_opa(s.bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s.bar, lv_color_hex(COLOR_CYAN), LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_color(s.bar, lv_color_hex(COLOR_PINK), LV_PART_INDICATOR);
    lv_obj_set_style_bg_grad_dir(s.bar, LV_GRAD_DIR_HOR, LV_PART_INDICATOR);
    lv_obj_set_style_anim_duration(s.bar, 600, 0);

    // Otherwise a tap would reach the pages underneath
    lv_indev_enable(nullptr, false);

    lv_timer_t *timer = lv_timer_create(timer_cb, POLL_MS, nullptr);
    timer_cb(timer);
}
