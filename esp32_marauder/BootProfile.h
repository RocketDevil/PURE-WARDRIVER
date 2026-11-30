/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 * SPDX-License-Identifier: MIT
 *
 * PURE WARDRIVER - ESP32 boot profile (the tester's "two profile way").
 *
 * Shown on every boot before the menu is built:
 *
 *   MASTER - the archivar: local SD CSV, direct upload, stream optional
 *   NODE   - the sensor:    streams to whoever leads, saves nothing
 *            locally (owner key and sightings live in NVS, no card)
 *
 * The preference survives reboots in a small SPIFFS file; the session
 * value can diverge from it - the "NO SD CARD" countdown demotes a
 * master to node for this boot only, keeping the preference so a card
 * inserted later gets the archivar back on the next start.
 */

#pragma once

#include <stdint.h>

enum BootProfile : uint8_t {
    PROFILE_NODE = 0,
    PROFILE_MASTER = 1,
};

// Session profile: resolved in setup() BEFORE MenuFunctions::RunSetup()
// (which filters the entries by it) and read at runtime by Buffer
// (local-save gate). Default is master until setup() says otherwise.
extern uint8_t g_boot_profile;

inline bool bootProfileIsMaster()
{
    return g_boot_profile == PROFILE_MASTER;
}

// Preference persistence: "/boot_profile.txt" in SPIFFS ("master"/"node").
uint8_t loadBootProfilePref();
void saveBootProfilePref(uint8_t pref);
