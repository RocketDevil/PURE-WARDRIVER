#pragma once

#include <Arduino.h>

// PURE WARDRIVER (tester D2 + echo_name): the panel rotation mode -
// normal, flipped 180 degrees ("one click, one turn"), or side 90 for
// the wardrive dashboard. Session flag plus SPIFFS preference, the same
// pattern as BootProfile, so the mode survives a reboot. The three
// states are mutually exclusive by design.
enum ScreenMode : uint8_t {
    SCREEN_MODE_NORMAL = 0,
    SCREEN_MODE_FLIP   = 1,
    SCREEN_MODE_SIDE   = 2
};
extern ScreenMode g_screen_mode;

// Reads /screen_flip.txt (default: normal). Mounts SPIFFS itself if it
// is not mounted yet, so it can run before the display is initialised.
ScreenMode loadScreenModePref();
void saveScreenModePref(ScreenMode mode);

// The board's own orientation plus the flip - the value for
// tft.setRotation() (0..3,180 degrees = +2). Side mode does NOT change
// this: every screen except the wardrive dashboard stays portrait.
uint8_t pwRotation();

// The wardrive dashboard's rotation: side mode adds a quarter turn,
// everything else follows pwRotation().
uint8_t pwHomeRotation();

// The resistive (XPT2046) touch controller follows the same flip; its
// base rotation on the CYD-style boards is0.
uint8_t pwTouchRotation();
