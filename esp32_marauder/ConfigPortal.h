/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 * SPDX-License-Identifier: MIT
 *
 * PURE WARDRIVER - ESP32: config portal (the tester's http://wardrive.ui).
 *
 * A soft AP with one HTML page: the upload WiFi credentials plus the
 * three upload keys, saved through the SAME storage the firmware reads
 * (a SPIFFS twin of /wifi-upload-credentials.txt and applyUploadApiKey),
 * so a board without an SD card can be configured from a phone - no
 * card pulling, no serial console. The radio returns to STA mode on
 * stop(), so scans and auto-upload continue where they left off.
 */

#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <DNSServer.h>  // PURE WARDRIVER: captive DNS so any URL reaches us

// PURE WARDRIVER portal address. The captive DNS on the AP answers EVERY
// name with our own IP, so this does not have to be a real domain - it only
// has to be short enough to read off the screen. http://pw.local (mDNS) stays
// working as a second way in.
#define PW_PORTAL_URL "http://wardrive.ui"

class ConfigPortal {
public:
    // Bring the AP + page up. false = the radio refused.
    bool start();

    // Boot window (tester spec): opens with the startup check and closes
    // on Save or after 120 s without a connected phone.
    bool startBoot();

    // True while the boot window is still counting (checklist row).
    bool bootWindowOpen() const;

    // Remember a running scan so closeAndResume() can start it again as
    // a NEW run once the portal is gone (tester spec).
    void setResumeMode(uint8_t scan_mode) { resume_mode_ = scan_mode; }

    // Close and, if a scan was paused for the portal, start it again.
    void closeAndResume();

    // Tear down and hand the radio back to STA mode.
    void stop();

    // Called from loop(): serve one pending client, deadline-bounded.
    void poll();

    bool active() const { return active_; }

private:
    void serve(WiFiClient &client);
    String renderPage() const;
    // Returns a note for the Saved page (what changed, or why the WiFi
    // list action failed - e.g. the five-profile limit).
    String saveForm(const String &body);

    WiFiServer server_{80};
    DNSServer dns_;                  // captive: *.anything -> our IP
    bool active_ = false;
    bool boot_mode_ = false;         // this AP was opened by startBoot()
    bool close_after_reply_ = false; // Save answered -> close in poll()
    uint32_t last_activity_ms_ = 0;  // last client/station seen
    uint8_t resume_mode_ = 0;        // scan mode to restart on close
};

// Global like wifi_scan_obj - the settings menu and loop() share it.
extern ConfigPortal config_portal;

// Boot-time hotspot on/off, its own SPIFFS file like the boot profile
// (settings schema is hand-registered per key - see BootProfile.cpp).
bool loadBootPortalPref();   // default: on
void saveBootPortalPref(bool on);
