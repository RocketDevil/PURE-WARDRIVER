/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 * SPDX-License-Identifier: MIT
 *
 * PURE WARDRIVER - ESP32: config portal. See ConfigPortal.h.
 */

#include "ConfigPortal.h"

#include "WiFiScan.h"
#include "configs.h"
#include "settings.h"      // WDG_KEY_NAME / WRD_KEY_NAME
#include "NodeLink.h"      // PURE WARDRIVER: neighbour counters for NODE SHARE
#include "LoRaCapture.h"    // PURE WARDRIVER: capture config (CP-ADV only)
#include <ESPmDNS.h>       // core library - http://pw.local
#include <SPIFFS.h>

#ifdef HAS_SD
#include "SDInterface.h"   // sd_obj
#include <SD.h>            // the global SD object for the mirror write
#endif

// The extern lives in four consumer headers, not in WiFiScan.h itself.
extern WiFiScan wifi_scan_obj;
// PURE WARDRIVER: retained scan lists for the portal's LIVE block - the
// globals live in the sketch (declared in CommandLine.h).
extern LinkedList<AccessPoint>* access_points;
extern LinkedList<BleDevice>* ble_devices;

namespace {

const char kApSsid[] = "wardrive-setup";
const char kApPass[] = "wardrive";   // WPA2 wants >= 8 characters
const char kMdnsHost[] = "pw";       // http://pw.local

// Boot window: no phone connected for this long closes the AP again.
constexpr uint32_t kBootWindowMs = 120000;
constexpr const char kBootPrefPath[] = "/boot_portal.txt";

// Minimal form URL-decoding: '+' means space, %XX is a byte.
String urlDecode(String v)
{
    v.replace("+", " ");
    int pct = 0;
    while ((pct = v.indexOf('%', pct)) >= 0 && pct + 2 < (int)v.length()) {
        const char hx[3] = { v[pct + 1], v[pct + 2], 0 };
        char *endp = nullptr;
        const long code = strtol(hx, &endp, 16);
        if (endp == hx + 2)
            v = v.substring(0, pct) + static_cast<char>(code) + v.substring(pct + 3);
        else
            pct += 3;
    }
    return v;
}

}  // namespace

bool ConfigPortal::start()
{
    if (active_)
        return true;
    WiFi.mode(WIFI_MODE_AP);
    if (!WiFi.softAP(kApSsid, kApPass)) {
        WiFi.mode(WIFI_MODE_STA);
        return false;
    }
    delay(100);  // let the DHCP server settle
    // PURE WARDRIVER captive DNS: answer EVERY name with our own IP, so
    // http://wardrive.ui (or any typo) lands here, and the phone's own
    // connectivity probe fails -> the OS offers the sign-in sheet by
    // itself. That is the "browser opens on its own" the tester wanted.
    dns_.setErrorReplyCode(DNSReplyCode::NoError);
    dns_.start(53, "*", WiFi.softAPIP());
    MDNS.begin(kMdnsHost);          // http://pw.local (core ESPmDNS)
    MDNS.addService("http", "tcp", 80);
    server_.begin();
    active_ = true;
    Serial.println(String(F("[PORTAL] ")) + PW_PORTAL_URL +
                   F(" (or http://pw.local)  SSID: ") + kApSsid +
                   F("  pass: ") + kApPass);
    return true;
}

void ConfigPortal::stop()
{
    if (!active_)
        return;
    server_.stop();
    dns_.stop();
    MDNS.end();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_MODE_STA);  // hand the radio back to scans and upload
    active_ = false;
    boot_mode_ = false;
    close_after_reply_ = false;
    resume_mode_ = WIFI_SCAN_OFF;
    Serial.println(F("[PORTAL] stopped"));
}

void ConfigPortal::closeAndResume()
{
    // Capture before stop() clears it: the restart runs a NEW session in
    // the mode that was live when the portal opened.
    const uint8_t resume = resume_mode_;
    stop();
    if (resume != WIFI_SCAN_OFF) {
        Serial.println(F("[PORTAL] resuming scan as a new run"));
        wifi_scan_obj.StartScan(resume);
    }
}

bool ConfigPortal::startBoot()
{
    if (!start())
        return false;
    boot_mode_ = true;
    last_activity_ms_ = millis();
    Serial.println(F("[PORTAL] boot window: closes on Save or after 120 s"));
    return true;
}

bool ConfigPortal::bootWindowOpen() const
{
    return active_ && boot_mode_ &&
           (millis() - last_activity_ms_ < kBootWindowMs);
}

void ConfigPortal::poll()
{
    if (!active_)
        return;
    dns_.processNextRequest();  // captive DNS must be pumped every pass
    // A phone that stays associated holds the boot window open - only
    // 120 s without any client ends it (tester spec).
    if (boot_mode_ && WiFi.softAPgetStationNum() > 0)
        last_activity_ms_ = millis();
    WiFiClient client = server_.available();
    if (client)
        serve(client);
    if (close_after_reply_) {          // Save was answered -> close now
        close_after_reply_ = false;
        closeAndResume();
        return;
    }
    if (boot_mode_ && millis() - last_activity_ms_ >= kBootWindowMs) {
        Serial.println(F("[PORTAL] boot window closed (no client)"));
        closeAndResume();
    }
}

void ConfigPortal::serve(WiFiClient &client)
{
    last_activity_ms_ = millis();
    // Read head (and body for POST) under a hard deadline so a rude
    // client cannot pin the main loop.
    String head;
    String body;
    bool head_done = false;
    size_t body_need = 0;
    const uint32_t start = millis();
    while (client.connected() && millis() - start < 3000) {
        while (client.available()) {
            const char ch = static_cast<char>(client.read());
            if (!head_done) {
                head += ch;
                if (head.endsWith("\r\n\r\n")) {
                    head_done = true;
                    int cl = head.indexOf("Content-Length:");
                    if (cl < 0)
                        cl = head.indexOf("content-length:");
                    if (cl >= 0)
                        body_need = head.substring(cl + 15).toInt();
                    if (body_need == 0)
                        break;
                }
            } else {
                body += ch;
                if (body.length() >= body_need)
                    break;
            }
        }
        if (head_done && body_need == 0)
            break;
        if (head_done && body.length() >= body_need)
            break;
        delay(1);
    }

    if (head.length() == 0) {
        client.stop();
        return;
    }
    const int line_end = head.indexOf("\r\n");
    const String first =
        head.substring(0, line_end < 0 ? (int)head.length() : line_end);
    const int sp1 = first.indexOf(' ');
    const int sp2 = first.indexOf(' ', sp1 + 1);
    const String method = (sp1 >= 0) ? first.substring(0, sp1) : String();
    const String path =
        (sp1 >= 0 && sp2 > sp1) ? first.substring(sp1 + 1, sp2) : String("/");

    if (method == "POST" && path == "/save") {
        const String note = saveForm(body);
        String reply =
            String("<html><body style=\"font-family:sans-serif;background:#111;"
                   "color:#eee;max-width:24em;margin:2em auto\">"
                   "<h2>Saved.</h2>");
        if (note.length() > 0)
            reply += "<p style=\"background:#161d27;border:1px solid #60a5fa;"
                     "border-radius:8px;padding:8px\">" + note + "</p>";
        reply += "<p>The node uses these values for its next upload. "
                 "<a href=\"/\" style=\"color:#3ddc97\">back to settings</a>"
                 " - or close this page.</p></body></html>";
        client.print(
            "HTTP/1.1200 OK\r\nContent-Type: text/html\r\n"
            "Connection: close\r\n\r\n");
        client.print(reply);
        // Inside the boot window a Save is the user being done - close
        // after the reply went out. From the settings menu the portal
        // stays up so several things can be changed in one visit.
        if (boot_mode_)
            close_after_reply_ = true;
    } else if (method == "POST") {
        client.print("HTTP/1.1404 Not Found\r\nConnection: close\r\n\r\n");
    } else {
        const String page = renderPage();
        client.print("HTTP/1.1200 OK\r\nContent-Type: text/html\r\n"
                     "Content-Length: " + String(page.length()) +
                     "\r\nConnection: close\r\n\r\n");
        client.print(page);
    }
    delay(1);  // let the stack push the response
    client.stop();
}

String ConfigPortal::renderPage() const
{
    // Saved-WiFi rows (issue #1): the obfuscated profile store is the
    // source of truth for uploads - the legacy single-credential file is
    // only the fallback for installs without any profile, so nothing is
    // pre-filled from it anymore. Escape order matters: & first.
    String wifi_rows;
    const uint8_t wifi_count = settings_obj.getSavedWifiCount();
    for (uint8_t i = 0; i < wifi_count; i++) {
        String entry, ignored_pass;
        if (!settings_obj.loadSavedWifiCredential(i, entry, ignored_pass))
            continue;
        entry.replace("&", "&" "amp;");
        entry.replace("<", "&" "lt;");
        entry.replace(">", "&" "gt;");
        entry.replace("\"", "&" "quot;");
        wifi_rows +=
            "<div style=\"display:flex;justify-content:space-between;"
            "align-items:center;padding:.2em 0\">"
            "<b>" + entry + "</b>"
            "<button name=wifidel value=" + String(i) +
            " style=\"background:#7a2b2b;color:#eee;border:0;"
            "border-radius:4px;padding:.2em .9em\">remove</button></div>";
    }
    // (single-credential prefill removed - the saved-wifi rows above are
    // the list now; the legacy file stays a write-only fallback.)

    // PURE WARDRIVER: LIVE block numbers - the retained scan lists are
    // refreshed by the running scan; "recent" counts hits within the last
    //30 s (the same window as the design mockup).
    const uint32_t now = millis();
    int wifi_recent = 0;
    int ble_recent = 0;
    if (access_points != nullptr) {
      for (int i = 0; i < access_points->size(); i++) {
        if ((uint32_t)(now - access_points->get(i).last_seen_ms) <= 30000)
          wifi_recent++;
      }
    }
    if (ble_devices != nullptr) {
      for (int i = 0; i < ble_devices->size(); i++) {
        if ((uint32_t)(now - ble_devices->get(i).last_seen_ms) <= 30000)
          ble_recent++;
      }
    }
    uint32_t session_s = 0;
    if (wifi_scan_obj.wardrive_start_ms != 0)
      session_s = (now - wifi_scan_obj.wardrive_start_ms) / 1000;
    const String session = String(session_s / 60) + ":" +
        ((session_s % 60 < 10) ? "0" : "") + String(session_s % 60);

    // NODE SHARE rows: this board first, then the live neighbours from the
    // UDP link (stale rows stay visible but greyed as "offline").
    const uint32_t own_total = wifi_scan_obj.beacon_frames +
                               wifi_scan_obj.bt_frames +
                               wifi_scan_obj.flock_devices;
    uint32_t share_total = own_total;
    for (uint8_t i = 0; i < NodeLink::kMaxNodes; i++) {
      const NodeLink::Stat& s = node_link.node(i);
      if (s.valid && (uint32_t)(now - s.last_seen_ms) <= NodeLink::kStaleMs)
        share_total += s.wifi + s.ble + s.flock;
    }
    auto share_pct = [share_total](uint32_t v) -> String {
      if (share_total == 0)
        return String("0%");
      return String((unsigned long)((v * 100UL) / share_total)) + "%";
    };
    String share_rows =
        "<div style=\"display:flex;justify-content:space-between\">"
        "MASTER (this board)<b style=\"color:#3ddc97\">" +
        share_pct(own_total) + "</b></div>";
    for (uint8_t i = 0; i < NodeLink::kMaxNodes; i++) {
      const NodeLink::Stat& s = node_link.node(i);
      if (!s.valid)
        continue;
      const bool live =
          (uint32_t)(now - s.last_seen_ms) <= NodeLink::kStaleMs;
      char idbuf[16];
      snprintf(idbuf, sizeof(idbuf), "NODE-%04x", s.id);
      share_rows += "<div style=\"display:flex;justify-content:space-between;"
                    "color:" + String(live ? "#e8eef7" : "#8b96a8") +
                    "\">" + idbuf +
                    " <span style=\"font-size:.8em\">W" + String(s.wifi) +
                    " B" + String(s.ble) +
                    (live ? String(" F") + String(s.flock) : String("")) +
                    "</span><b>" +
                    (live ? share_pct(s.wifi + s.ble + s.flock)
                          : String("offline")) +
                    "</b></div>";
    }

    return String(
        "<!doctype html><meta name=viewport "
        "content=\"width=device-width,initial-scale=1\">"
        "<title>PW Wardrive</title>"
        "<body style=\"font-family:sans-serif;background:#111;color:#eee;"
        "max-width:24em;margin:1em auto\">"
        "<h2>PURE WARDRIVER</h2>"
        "<form method=POST action=/save>"
        "<h3>WiFi for uploads (" + String(wifi_count) + "/" +
        String(MAX_SAVED_WIFI_PROFILES) + ")</h3>"
        "<p style=\"color:#888;font-size:.8em\">The upload joins the saved "
        "network that is visible - best signal first.</p>" +
        wifi_rows +
        "<p>Add network<br><input name=newssid placeholder=\"network name\">"
        "<br>Password<br><input name=newpass type=password></p>"
        "<p><button name=wifiadd value=1 style=\"background:#2a6;"
        "color:#000;border:0;border-radius:4px;padding:.4em 1em\">"
        "Add WiFi</button></p>") +
        "<p>WDGWars key<br><input name=wdg placeholder=\"(unchanged)\"></p>"
        "<p>Wardrift key<br><input name=wrd placeholder=\"(unchanged)\"></p>"
        "<p>WiGLE API name<br><input name=wu placeholder=\"(unchanged)\"></p>"
        "<p>WiGLE API token<br><input name=wt placeholder=\"(unchanged)\"></p>"
        "<h3>SWEEP</h3>"
        "<p>Channel list (empty = the weighted US/EU schedule)<br>"
        "<input name=sweepch placeholder=\"e.g.1,6,11\" value=\"" +
        wifi_scan_obj.sweepChannels() + "\"></p>"
        "<p>Dwell per channel,50-2000 ms<br>"
        "<input type=range name=sweepms min=50 max=2000 step=25 value=\"" +
        String(wifi_scan_obj.sweepDwell()) + "\"> <b>" +
        String(wifi_scan_obj.sweepDwell()) + " ms</b><br>"
        "<span style=\"color:#888;font-size:.8em\">applies on save, the "
        "next scan hops with these values</span></p>"
#ifdef HAS_LORA
        "<h3>LORA</h3>"
        "<p>Capture proto<br><select name=lora>"
        "<option value=off" + String(lora_capture.mode() == LORA_OFF ? " selected" : "") + ">off</option>"
        "<option value=meshcore" + String(lora_capture.mode() == LORA_MESHCORE ? " selected" : "") + ">meshcore (default)</option>"
        "<option value=meshtastic" + String(lora_capture.mode() == LORA_MESHTASTIC ? " selected" : "") + ">meshtastic</option>"
        "</select></p>"
        "<p>Region (auto = energy scan, else the preset)<br>"
        "<select name=lora_region>"
        "<option value=auto" + String(lora_capture.region() == LORA_REGION_AUTO ? " selected" : "") + ">auto</option>"
        "<option value=eu" + String(lora_capture.region() == LORA_REGION_EU ? " selected" : "") + ">eu</option>"
        "<option value=us" + String(lora_capture.region() == LORA_REGION_US ? " selected" : "") + ">us</option>"
        "</select></p>"
        "<p>Manual overrides, empty = preset (same keys as lora.txt)<br>"
        "freq MHz <input name=lora_freq size=8 value=\"" +
        lora_capture.overrideValue("freq") + "\"> "
        "bw kHz <input name=lora_bw size=5 value=\"" +
        lora_capture.overrideValue("bw") + "\"><br>"
        "sf <input name=lora_sf size=3 value=\"" +
        lora_capture.overrideValue("sf") + "\"> "
        "cr <input name=lora_cr size=3 value=\"" +
        lora_capture.overrideValue("cr") + "\"> "
        "sync <input name=lora_sync size=6 value=\"" +
        lora_capture.overrideValue("sync") + "\"></p>"
#endif
        "<p><button style=\"width:100%;padding:.6em;background:#2a6;"
        "color:#000;border:0;border-radius:4px\">Save</button></p>"
        "</form>"
        "<p style=\"color:#888;font-size:.8em\">Empty fields keep their "
        "current value. If a search was paused for this portal, it starts "
        "again as a new run after Save.</p>"

        "<h3>LIVE</h3>"
        "<p style=\"display:flex;gap:8px;flex-wrap:wrap\">"
        "<span style=\"background:#161d27;border:1px solid #3ddc97;"
        "border-radius:8px;padding:6px10px\">APs captured "
        "<b style=\"color:#3ddc97\">" +
        String(wifi_scan_obj.beacon_frames + wifi_scan_obj.bt_frames) +
        "</b></span>"
        "<span style=\"background:#161d27;border:1px solid #60a5fa;"
        "border-radius:8px;padding:6px10px\">wifi recent30s "
        "<b style=\"color:#60a5fa\">" + String(wifi_recent) +
        "</b></span>"
        "<span style=\"background:#161d27;border:1px solid #c084fc;"
        "border-radius:8px;padding:6px10px\">ble recent30s "
        "<b style=\"color:#c084fc\">" + String(ble_recent) +
        "</b></span>"
        "<span style=\"background:#161d27;border:1px solid #1c2530;"
        "border-radius:8px;padding:6px10px\">this run W" +
        String(wifi_scan_obj.beacon_frames) + " B" +
        String(wifi_scan_obj.bt_frames) + " F" +
        String(wifi_scan_obj.flock_devices) +
        "</span>"
        "<span style=\"background:#161d27;border:1px solid #1c2530;"
        "border-radius:8px;padding:6px10px\">session " + session +
        "</span>"
#ifdef HAS_LORA
        "<span style=\"background:#161d27;border:1px solid #f59e0b;"
        "border-radius:8px;padding:6px10px\">LoRa "
        "<b style=\"color:#f59e0b\">" + lora_capture.statusLine() +
        "</b></span>"
#endif
        "</p>"

        "<div style=\"background:#0f141c;border:1px solid #1c2530;"
        "border-radius:8px;padding:8px10px\">"
        "<span style=\"color:#8b96a8;font-size:.8em\">NODE SHARE</span><br>"
        + share_rows +
        "</div>"

        "<p style=\"color:#8b96a8;font-size:.8em\">Reload the page for "
        "fresh numbers - the scan is paused while this portal is open.</p>"
        "</body>";
}

String ConfigPortal::saveForm(const String &body)
{
    // One URL-encoded parameter lookup: name=value pairs split by '&'.
    auto param = [&body](const String &name) -> String {
        int pos = 0;
        while (pos < (int)body.length()) {
            const int amp = body.indexOf('&', pos);
            const String pair =
                body.substring(pos, amp < 0 ? (int)body.length() : amp);
            const int eq = pair.indexOf('=');
            if (eq > 0 && pair.substring(0, eq) == name)
                return urlDecode(pair.substring(eq + 1));
            if (amp < 0)
                break;
            pos = amp + 1;
        }
        return String();
    };

    // Multi-AP list actions (issue #1): "Add WiFi" appends or updates a
    // profile - the store rotates a new/updated entry to the front, so
    // the network just configured is tried first. "remove" drops one.
    // Both ride the main Save form; when both are present the add wins.
    String note = "";
    const String newssid = param("newssid");
    const String newpass = param("newpass");
    if (newssid.length() > 0) {
        String esc = newssid;
        esc.replace("&", "&" "amp;");
        esc.replace("<", "&" "lt;");
        esc.replace(">", "&" "gt;");
        esc.replace("\"", "&" "quot;");
        const WifiCredentialSaveResult res =
            settings_obj.saveWifiCredential(newssid, newpass, -1);
        if (res == WIFI_CREDENTIAL_FULL)
            note = "The WiFi list is full (" +
                   String(MAX_SAVED_WIFI_PROFILES) +
                   " networks) - remove one first.";
        else if (res == WIFI_CREDENTIAL_ERROR)
            note = "Could not store '" + esc +
                   "' (SSID up to 32, password up to 63 characters).";
        else if (res == WIFI_CREDENTIAL_UPDATED)
            note = "Updated '" + esc + "' and moved it to the front.";
        else
            note = "Added '" + esc + "' (" +
                   String(settings_obj.getSavedWifiCount()) + "/" +
                   String(MAX_SAVED_WIFI_PROFILES) + ").";
    } else if (param("wifidel").length() > 0) {
        const int idx = param("wifidel").toInt();
        if (idx >= 0 &&
            settings_obj.removeSavedWifiCredential((uint8_t)idx))
            note = "Network removed.";
        else
            note = "Could not remove that entry.";
    }

    const String ssid = param("ssid");
    const String pass = param("pass");
    if (ssid.length() > 0) {
        // Same file, two homes: SPIFFS always (works cardless), plus the
        // SD mirror when a card is present - loadUploadCredentials reads
        // SD first and falls back, so both stay identical.
        File f = SPIFFS.open(UPLOAD_WIFI_FILE, "w");
        if (f) {
            f.print("ssid=");
            f.println(ssid);
            f.print("pass=");
            f.println(pass);
            f.close();
            Serial.println(F("[PORTAL] wifi credentials written to SPIFFS"));
        }
#ifdef HAS_SD
        if (sd_obj.supported) {
            File s = SD.open(UPLOAD_WIFI_FILE, "w");
            if (s) {
                s.print("ssid=");
                s.println(ssid);
                s.print("pass=");
                s.println(pass);
                s.close();
                Serial.println(F("[PORTAL] wifi credentials written to SD"));
            }
        }
#endif
    }

    struct {
        const char *field;
        const char *skey;
    } const keys[] = {
        { "wdg", WDG_KEY_NAME },
        { "wu",  "wu" },
        { "wt",  "wt" },
        { "wrd", WRD_KEY_NAME },
    };
    for (const auto &k : keys) {
        const String v = param(k.field);
        if (v.length() > 0 && !WiFiScan::applyUploadApiKey(k.skey, v))
            Serial.println(String(F("[PORTAL] key ")) + k.field +
                           F(" not stored"));
    }

    // PURE WARDRIVER: sweep config - empty list keeps the US/EU schedule,
    // the dwell slider is clamped by the setter.
    const String sweepch = param("sweepch");
    wifi_scan_obj.setSweepChannels(sweepch);  // "" = schedule again
    const String sweepms = param("sweepms");
    if (sweepms.length() > 0)
        wifi_scan_obj.setSweepDwell((uint16_t)sweepms.toInt());

#ifdef HAS_LORA
    // PURE WARDRIVER: capture config - the same lora.txt keys the Zero
    // reads; the setters only touch the radio when a value changed.
    const String lm = param("lora");
    if (lm.length() > 0) {
        if (lm == "meshcore")        lora_capture.setMode(LORA_MESHCORE);
        else if (lm == "meshtastic") lora_capture.setMode(LORA_MESHTASTIC);
        else                         lora_capture.setMode(LORA_OFF);
    }
    const String lr = param("lora_region");
    if (lr.length() > 0) {
        if (lr == "us")      lora_capture.setRegion(LORA_REGION_US);
        else if (lr == "eu") lora_capture.setRegion(LORA_REGION_EU);
        else                 lora_capture.setRegion(LORA_REGION_AUTO);
    }
    lora_capture.setOverride("freq", param("lora_freq"));
    lora_capture.setOverride("bw",   param("lora_bw"));
    lora_capture.setOverride("sf",   param("lora_sf"));
    lora_capture.setOverride("cr",   param("lora_cr"));
    lora_capture.setOverride("sync", param("lora_sync"));
#endif
    return note;
}

bool loadBootPortalPref()
{
    File f = SPIFFS.open(kBootPrefPath, "r");
    if (!f)
        return true;  // default: the tester wants the hotspot at boot
    const String v = f.readString();
    f.close();
    return v.indexOf("off") < 0;
}

void saveBootPortalPref(bool on)
{
    File f = SPIFFS.open(kBootPrefPath, "w");
    if (!f) {
        Serial.println(F("[PORTAL] cannot persist boot preference"));
        return;
    }
    f.println(on ? "on" : "off");
    f.close();
}
