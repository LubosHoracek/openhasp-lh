#pragma once

/**
 * Hardware buttons of boards without a touch (Kconfig: OPENHASP_BUTTON_NEXT, OPENHASP_BUTTON_PRESS).
 *
 * The first one shows the next page. The second one presses the first button, checkbox or switch of the
 * page, with the same events as a touch.
 *
 * `allow` is asked on every press, on the LVGL thread; `false` swallows the press, e.g. when it only lights
 * up a dark display. Does nothing when the board has no buttons. Call with the LVGL lock held.
 */
void buttons_init(bool (*allow)());
