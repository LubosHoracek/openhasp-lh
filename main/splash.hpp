#pragma once

#include <string>

/** Start-up screen: logo, LVGL version and the progress of the network connection. */

enum class SplashState {
    Waiting,  // nothing to do yet
    Busy,     // in progress
    Ok,       // done
    Error,    // failed, still retrying
    Off,      // not used
};

struct SplashRow {
    SplashState state = SplashState::Waiting;
    std::string text;
};

struct SplashStatus {
    SplashRow wifi, ip, mqtt, time;
    bool connected = false;  // everything the pages need is up
};

/** Called a few times per second on the LVGL thread, so it must not block. */
using SplashPoll = SplashStatus (*)();

/**
 * Covers the display until poll() reports `connected`, then removes itself.
 *
 * It lies on the system layer: pages can be loaded and updated underneath without being seen.
 * Touch is off meanwhile. Call with the LVGL lock held.
 */
void splash_show(SplashPoll poll);

/** True until the start-up screen has closed. Call on the LVGL thread. */
bool splash_active();
