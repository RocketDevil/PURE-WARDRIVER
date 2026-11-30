/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 * SPDX-License-Identifier: MIT
 *
 * PURE WARDRIVER - ESP32 boot profile persistence. See BootProfile.h.
 *
 * Deliberately its own file instead of a settings.json entry: the settings
 * schema is hand-registered per key (JSON index bookkeeping), and the
 * profile must survive a settings reinstall untouched - same reasoning
 * as the Zero's owner.key living outside API.txt.
 */

#include "BootProfile.h"

#include <Arduino.h>
#include <SPIFFS.h>

namespace {

constexpr const char *kPath = "/boot_profile.txt";

}  // namespace

uint8_t g_boot_profile = PROFILE_MASTER;  // until setup() resolves it

uint8_t loadBootProfilePref()
{
    File f = SPIFFS.open(kPath, "r");
    if (!f)
        return PROFILE_MASTER;
    const String v = f.readString();
    f.close();
    return (v.indexOf("node") >= 0) ? PROFILE_NODE : PROFILE_MASTER;
}

void saveBootProfilePref(uint8_t pref)
{
    File f = SPIFFS.open(kPath, "w");
    if (!f) {
        Serial.println(F("[BOOT] cannot persist profile"));
        return;
    }
    f.println(pref == PROFILE_NODE ? "node" : "master");
    f.close();
}
