#pragma once

#include <Arduino.h>

// PURE WARDRIVER (tester D2): flip the panel by180 degrees so the device
// can be used exactly upside down - "one click, one turn". Session flag
// plus SPIFFS preference, the same pattern as BootProfile, so the flip
// survives a reboot.
extern bool g_screen_flip;

// Reads /screen_flip.txt (default: normal). Mounts SPIFFS itself if it
// is not mounted yet, so it can run before the display is initialised.
bool loadScreenFlipPref();
void saveScreenFlipPref(bool flip);

// The board's own orientation plus the flip - the value for
// tft.setRotation() (0..3,180 degrees = +2).
uint8_t pwRotation();

// The resistive (XPT2046) touch controller follows the same flip; its
// base rotation on the CYD-style boards is0.
uint8_t pwTouchRotation();
