/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 * SPDX-License-Identifier: MIT
 *
 * PURE WARDRIVER screen flip (tester D2). See ScreenFlip.h.
 *
 * Deliberately its own file like BootProfile.cpp: the setting must be
 * readable before the first setRotation() in Display::RunSetup(), and the
 * settings schema is hand-registered per key anyway.
 */

#include "ScreenFlip.h"

#include <Arduino.h>
#include <SPIFFS.h>
#include "configs.h"

bool g_screen_flip = false;  // until setup() reads the preference

namespace {

constexpr const char *kPath = "/screen_flip.txt";

}  // namespace

bool loadScreenFlipPref()
{
    if (!SPIFFS.begin(false))
        return false;  // no filesystem yet -> normal rotation
    File f = SPIFFS.open(kPath, "r");
    if (!f)
        return false;
    const String v = f.readString();
    f.close();
    return v.indexOf("flip") >= 0;
}

void saveScreenFlipPref(bool flip)
{
    if (!SPIFFS.begin(false))
        return;
    File f = SPIFFS.open(kPath, "w");
    if (!f) {
        Serial.println(F("[FLIP] cannot persist rotation"));
        return;
    }
    f.println(flip ? "flip" : "normal");
    f.close();
}

uint8_t pwRotation()
{
    // setRotation counts quarter turns: the opposite way is +2.
    // Headless targets have no DISPLAY DEFINITIONS block and therefore no
    // SCREEN_ORIENTATION - there is nothing to rotate on them.
#ifdef SCREEN_ORIENTATION
    return (uint8_t)((SCREEN_ORIENTATION + (g_screen_flip ? 2 : 0)) & 3);
#else
    return 0;
#endif
}

uint8_t pwTouchRotation()
{
    // The XPT2046 controllers on the CYD-style boards start at rotation0.
    return (uint8_t)((g_screen_flip ? 2 : 0) & 3);
}
