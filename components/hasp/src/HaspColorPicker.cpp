#include "HaspColorPicker.hpp"

#include "lvgl_private.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace {

constexpr int32_t KNOB_BORDER = 2;   // white
constexpr int32_t KNOB_OUTLINE = 1;  // dark, keeps the knob visible on bright colors
constexpr int32_t MARGIN = KNOB_BORDER + KNOB_OUTLINE;
constexpr int SEGMENT = 4;  // degrees of the ring drawn in one color
constexpr int32_t MOVE_LIMIT = 10;  // px, a longer move is not a long press
constexpr uint32_t BAR_LONG_PRESS = 1000;  // ms, longer than usual: a color may be picked slowly

struct ColorPicker
{
    lv_obj_t obj;
    lv_color_hsv_t hsv;
    lv_color_t color;  // exactly as set, HSV would round it
    ColorPickerMode mode;
    bool mode_fixed;
    bool dragging;
    bool moved;
    bool mode_changed;  // during this press
    uint32_t pressed_at;
    int32_t scale_width;
    int32_t pad_inner;
    lv_point_t start;
    lv_color_hsv_t start_hsv;
    lv_color_t start_color;
};

ColorPicker *self(const lv_obj_t *obj)
{
    return (ColorPicker *)obj;
}

// lv_color_hsv_to_rgb() is several degrees off, e.g. hue 180 is not quite cyan
lv_color_t to_rgb(int h, int s, int v)
{
    const auto channel = [=](int n) {
        const int k = (n * 60 + h) % 360;  // 0..359
        const int slope = std::clamp(std::min(k, 240 - k), 0, 60);
        return (uint8_t)((v * 255 * (6000 - s * slope) + 300000) / 600000);
    };
    return lv_color_make(channel(5), channel(3), channel(1));
}

/* ---- geometry ---- */

struct Geometry
{
    bool bar;
    lv_area_t area;
    lv_point_t center;
    int32_t radius;  // ring: outer radius, bar: half of its height
    int32_t width;   // ring only
};

Geometry geometry(const ColorPicker *p)
{
    Geometry g = {};
    lv_obj_get_content_coords(&p->obj, &g.area);
    lv_area_increase(&g.area, -MARGIN, -MARGIN);
    const int32_t w = lv_area_get_width(&g.area), h = lv_area_get_height(&g.area);
    g.bar = w > h;
    g.radius = std::max<int32_t>(std::min(w, h) / 2, 0);
    g.center = { g.area.x1 + w / 2, g.area.y1 + h / 2 };
    g.width = std::clamp<int32_t>(p->scale_width, 1, std::max<int32_t>(g.radius, 1));
    return g;
}

// The scale runs over 0..359 in every mode
int position(const ColorPicker *p)
{
    switch (p->mode) {
        case ColorPickerMode::Saturation: return p->hsv.s * 359 / 100;
        case ColorPickerMode::Value: return p->hsv.v * 359 / 100;
        default: return p->hsv.h;
    }
}

lv_color_t color_at(const ColorPicker *p, int pos)
{
    const int percent = (pos * 100 + 179) / 359;
    switch (p->mode) {
        // A black or gray color must not turn the scale black, so the other values stay visible
        case ColorPickerMode::Saturation: return to_rgb(p->hsv.h, percent, p->hsv.v ? p->hsv.v : 100);
        case ColorPickerMode::Value: return to_rgb(p->hsv.h, p->hsv.s, percent);
        default: return to_rgb(pos, 100, 100);
    }
}

lv_area_t knob_area(const ColorPicker *p, const Geometry &g)
{
    lv_point_t c;
    int32_t r;
    const int pos = position(p);
    if (g.bar) {
        r = g.radius;
        const int32_t length = lv_area_get_width(&g.area) - 2 * r;
        c = { g.area.x1 + r + length * pos / 359, g.center.y };
    } else {
        // 0 is at the bottom and it grows counterclockwise, as in LVGL 7
        r = g.width / 2;
        const int32_t distance = g.radius - r;
        c.x = g.center.x + ((distance * lv_trigo_sin(pos)) >> LV_TRIGO_SHIFT);
        c.y = g.center.y + ((distance * lv_trigo_cos(pos)) >> LV_TRIGO_SHIFT);
    }
    return { c.x - r, c.y - r, c.x + r - 1, c.y + r - 1 };
}

int32_t preview_radius(const ColorPicker *p, const Geometry &g)
{
    return g.bar ? 0 : std::max<int32_t>(g.radius - g.width - p->pad_inner, 0);
}

void invalidate_knob(const ColorPicker *p, const Geometry &g)
{
    lv_area_t a = knob_area(p, g);
    lv_area_increase(&a, MARGIN + 1, MARGIN + 1);
    lv_obj_invalidate_area(&p->obj, &a);
}

/* ---- changing the color ---- */

// The scale itself does not depend on the value of its own mode: only the knob and the preview are redrawn
void apply_position(ColorPicker *p, int pos)
{
    const Geometry g = geometry(p);
    invalidate_knob(p, g);
    const int percent = (pos * 100 + 179) / 359;
    if (p->mode == ColorPickerMode::Hue) p->hsv.h = pos;
    else if (p->mode == ColorPickerMode::Saturation) p->hsv.s = percent;
    else p->hsv.v = percent;
    p->color = to_rgb(p->hsv.h, p->hsv.s, p->hsv.v);
    invalidate_knob(p, g);
    if (const int32_t r = preview_radius(p, g)) {
        const lv_area_t a = { g.center.x - r, g.center.y - r, g.center.x + r, g.center.y + r };
        lv_obj_invalidate_area(&p->obj, &a);
    }
}

void set_by_user(ColorPicker *p, int pos)
{
    const lv_color_t before = p->color;
    const int old_position = position(p);
    if (pos == old_position)
        return;
    apply_position(p, pos);
    if (!lv_color_eq(before, p->color))
        lv_obj_send_event(&p->obj, LV_EVENT_VALUE_CHANGED, nullptr);
}

int position_at(const ColorPicker *p, const Geometry &g, const lv_point_t &point)
{
    if (g.bar) {
        const int32_t length = std::max<int32_t>(lv_area_get_width(&g.area) - 2 * g.radius, 1);
        return std::clamp<int32_t>((point.x - g.area.x1 - g.radius) * 359 / length, 0, 359);
    }
    const int32_t x = point.x - g.center.x, y = point.y - g.center.y;
    if (x == 0 && y == 0)
        return position(p);
    // lv_atan2() is up to 2 degrees off
    int pos = ((int)lroundf(atan2f(x, y) * 180.0f / (float)M_PI) + 360) % 360;
    // Saturation and value have two ends: moving past one must not jump to the other
    const int old = position(p);
    if (p->mode != ColorPickerMode::Hue && p->moved && abs(pos - old) > 180)
        pos = old > 180 ? 359 : 0;
    return pos;
}

int32_t distance_squared(const lv_point_t &a, const lv_point_t &b)
{
    return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y);
}

bool on_preview(const ColorPicker *p, const Geometry &g, const lv_point_t &point)
{
    // Half of the gap belongs to the ring, which makes it easier to hit
    const int32_t r = std::max<int32_t>(g.radius - g.width - p->pad_inner / 2, 0);
    return !g.bar && distance_squared(point, g.center) < r * r;
}

void press(ColorPicker *p, const lv_point_t &point)
{
    p->start = point;
    p->start_hsv = p->hsv;
    p->start_color = p->color;
    p->moved = p->mode_changed = false;
    p->pressed_at = lv_tick_get();
    p->dragging = !on_preview(p, geometry(p), point);
}

void drag(ColorPicker *p, const lv_point_t &point)
{
    if (!p->dragging)
        return;
    set_by_user(p, position_at(p, geometry(p), point));
    if (distance_squared(point, p->start) > MOVE_LIMIT * MOVE_LIMIT)
        p->moved = true;
}

void long_press(ColorPicker *p)
{
    if (p->mode_fixed || p->moved || p->mode_changed)
        return;
    if (p->dragging) {
        if (!geometry(p).bar)
            return;  // the ring is held, not the preview
        if (lv_tick_elaps(p->pressed_at) < BAR_LONG_PRESS)
            return;
        // The press has moved the knob of the bar, but it was meant to change the mode
        p->dragging = false;
        const bool changed = !lv_color_eq(p->color, p->start_color);
        p->hsv = p->start_hsv;
        p->color = p->start_color;
        if (changed)
            lv_obj_send_event(&p->obj, LV_EVENT_VALUE_CHANGED, nullptr);
    }
    p->mode_changed = true;
    color_picker_set_mode(&p->obj, (ColorPickerMode)(((int)p->mode + 1) % 3));
}

void draw(ColorPicker *p, lv_layer_t *layer)
{
    const Geometry g = geometry(p);
    const lv_opa_t opa = lv_obj_get_style_opa_recursive(&p->obj, LV_PART_MAIN);
    if (g.radius <= 0 || opa <= LV_OPA_MIN)
        return;
    const lv_area_t clip = layer->_clip_area;

    lv_draw_rect_dsc_t rect;
    lv_draw_rect_dsc_init(&rect);
    rect.bg_opa = opa;

    if (g.bar) {
        // Round ends, in between gradients: hue is linear between its 6 basic colors, the others from end to end
        const int32_t left = g.area.x1 + g.radius, right = g.area.x2 - g.radius;
        rect.radius = LV_RADIUS_CIRCLE;
        rect.bg_color = color_at(p, 0);
        lv_area_t a = { g.area.x1, g.area.y1, g.area.x1 + 2 * g.radius, g.area.y2 };
        lv_draw_rect(layer, &rect, &a);
        rect.bg_color = color_at(p, 359);
        a = { g.area.x2 - 2 * g.radius, g.area.y1, g.area.x2, g.area.y2 };
        lv_draw_rect(layer, &rect, &a);

        rect.radius = 0;
        rect.bg_grad.dir = LV_GRAD_DIR_HOR;
        rect.bg_grad.stops_count = 2;
        const int parts = p->mode == ColorPickerMode::Hue ? 6 : 1;
        for (int i = 0; i < parts; i++) {
            a.x1 = left + (right - left) * i / parts;
            a.x2 = left + (right - left) * (i + 1) / parts;
            rect.bg_grad.stops[0] = { color_at(p, 359 * i / parts), LV_OPA_COVER, 0 };
            rect.bg_grad.stops[1] = { color_at(p, 359 * (i + 1) / parts), LV_OPA_COVER, 255 };
            lv_draw_rect(layer, &rect, &a);
        }
    } else {
        lv_draw_arc_dsc_t arc;
        lv_draw_arc_dsc_init(&arc);
        arc.center = g.center;
        arc.radius = g.radius;
        arc.width = g.width;
        arc.opa = opa;
        for (int pos = 0; pos < 360; pos += SEGMENT) {
            // LVGL angles start on the right and grow clockwise. One more degree hides the seam to the next segment.
            const int end = 90 - pos + 360, start = end - SEGMENT - (opa == LV_OPA_COVER ? 1 : 0);
            arc.start_angle = start % 360;
            arc.end_angle = end % 360;
            lv_area_t a;
            lv_draw_arc_get_area(g.center.x, g.center.y, g.radius, arc.start_angle, arc.end_angle, g.width, false, &a);
            lv_area_increase(&a, 1, 1);
            lv_area_t visible;
            if (!lv_area_intersect(&visible, &a, &clip))
                continue;  // most of them: the display is drawn in stripes and a drag redraws only the knob
            layer->_clip_area = visible;
            arc.color = color_at(p, pos + SEGMENT / 2);
            lv_draw_arc(layer, &arc);
        }
        layer->_clip_area = clip;

        if (const int32_t r = preview_radius(p, g)) {
            rect.radius = LV_RADIUS_CIRCLE;
            rect.bg_color = p->color;
            const lv_area_t a = { g.center.x - r, g.center.y - r, g.center.x + r - 1, g.center.y + r - 1 };
            lv_draw_rect(layer, &rect, &a);
        }
    }

    lv_draw_rect_dsc_t knob;
    lv_draw_rect_dsc_init(&knob);
    knob.radius = LV_RADIUS_CIRCLE;
    knob.bg_color = color_at(p, position(p));
    knob.bg_opa = opa;
    knob.border_color = lv_color_white();
    knob.border_width = KNOB_BORDER;
    knob.border_opa = opa;
    knob.outline_color = lv_color_black();
    knob.outline_width = KNOB_OUTLINE;
    knob.outline_opa = LV_OPA_MIX2(opa, LV_OPA_60);
    lv_area_t a = knob_area(p, g);
    lv_area_increase(&a, KNOB_BORDER, KNOB_BORDER);
    lv_draw_rect(layer, &knob, &a);
}

void constructor(const lv_obj_class_t *, lv_obj_t *obj)
{
    ColorPicker *p = self(obj);
    p->hsv = { 0, 100, 100 };
    p->color = to_rgb(0, 100, 100);
    p->mode = ColorPickerMode::Hue;
    p->mode_fixed = p->dragging = p->moved = p->mode_changed = false;
    p->scale_width = 25;
    p->pad_inner = 10;
    lv_obj_add_flag(obj, LV_OBJ_FLAG_ADV_HITTEST);  // the corners around the ring belong to the page
    lv_obj_set_scrollable(obj, false);
}

void event(const lv_obj_class_t *cls, lv_event_t *e);

const lv_obj_class_t color_picker_class = [] {
    lv_obj_class_t c = {};
    c.base_class = &lv_obj_class;
    c.constructor_cb = constructor;
    c.event_cb = event;
    c.name = "color_picker";
    c.width_def = 200;
    c.height_def = 200;
    c.instance_size = sizeof(ColorPicker);
    return c;
}();

void event(const lv_obj_class_t *, lv_event_t *e)
{
    if (lv_obj_event_base(&color_picker_class, e) != LV_RESULT_OK)
        return;

    ColorPicker *p = self((lv_obj_t *)lv_event_get_current_target(e));
    lv_point_t point = {};
    if (lv_indev_t *indev = lv_indev_active())
        lv_indev_get_point(indev, &point);

    switch (lv_event_get_code(e)) {
        case LV_EVENT_DRAW_MAIN: draw(p, lv_event_get_layer(e)); break;
        case LV_EVENT_PRESSED: press(p, point); break;
        case LV_EVENT_PRESSING: drag(p, point); break;
        case LV_EVENT_LONG_PRESSED:
        case LV_EVENT_LONG_PRESSED_REPEAT: long_press(p); break;
        case LV_EVENT_RELEASED:
        case LV_EVENT_PRESS_LOST: p->dragging = false; break;
        case LV_EVENT_DOUBLE_CLICKED:
            if (on_preview(p, geometry(p), point))
                set_by_user(p, p->mode == ColorPickerMode::Hue ? 0 : 359);
            break;
        case LV_EVENT_HIT_TEST: {
            lv_hit_test_info_t *info = lv_event_get_hit_test_info(e);
            const Geometry g = geometry(p);
            const int32_t r = g.radius + MARGIN;
            if (!g.bar)
                info->res = distance_squared(*info->point, g.center) <= r * r;
            break;
        }
        default: break;
    }
}

}  // namespace

lv_obj_t *color_picker_create(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_class_create_obj(&color_picker_class, parent);
    if (obj)
        lv_obj_class_init_obj(obj);
    return obj;
}

void color_picker_set_color(lv_obj_t *obj, lv_color_t color)
{
    ColorPicker *p = self(obj);
    if (lv_color_eq(p->color, color))
        return;
    lv_color_hsv_t hsv = lv_color_to_hsv(color);
    // Gray has no hue and black no saturation either: keep them for when the color comes back
    if (hsv.v == 0)
        hsv.s = p->hsv.s;
    if (hsv.v == 0 || hsv.s == 0)
        hsv.h = p->hsv.h;
    p->hsv = hsv;
    p->color = color;
    lv_obj_invalidate(obj);
}

lv_color_t color_picker_get_color(const lv_obj_t *obj)
{
    return self(obj)->color;
}

void color_picker_set_mode(lv_obj_t *obj, ColorPickerMode mode)
{
    self(obj)->mode = mode;
    lv_obj_invalidate(obj);
}

void color_picker_set_mode_fixed(lv_obj_t *obj, bool fixed)
{
    self(obj)->mode_fixed = fixed;
}

void color_picker_set_scale_width(lv_obj_t *obj, int32_t width)
{
    self(obj)->scale_width = width;
    lv_obj_invalidate(obj);
}

void color_picker_set_pad_inner(lv_obj_t *obj, int32_t pad)
{
    self(obj)->pad_inner = std::max<int32_t>(pad, 0);
    lv_obj_invalidate(obj);
}

bool color_picker_is_dragged(const lv_obj_t *obj)
{
    return self(obj)->dragging;
}
