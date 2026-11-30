#pragma once

#include <Arduino.h>
#include <stdint.h>
#include "configs.h"   // HAS_LORA must be visible when this header is read

// PURE WARDRIVER LoRa capture (tester): an RX-only sniffer for MeshCore /
// Meshtastic traffic on the Cap LoRa-1262 (SX1262) of the M5 Cardputer
// ADV. The cap shares the FSPI bus with the SD card (own CS only), the
// radio never transmits - this is wardriving, not talking.
//
// The design mirrors the Cardputer Zero implementation1:1 so both halves
// of the project behave the same (see CardputerZero-launcher/wardrive/
// main/ui/wardrive_lora.* and Wardrive-test-package/lora.txt.example):
//
//   - the same config keys in the same file (/lora.txt in SPIFFS here):
//       proto   = meshcore (default) | meshtastic
//       region  = eu (default) | us
//       freq=... bw=... sf=... cr=... sync=...   (manual overrides)
//   - the same preset table (lora.txt.example):
//       meshcore   eu: 869.618 MHz / SF8 / BW62.5 / CR8  / sync 0x12
//       meshcore   us: 910.525 MHz / SF7 / BW62.5 / CR5  / sync 0x12
//       meshtastic eu: 869.525 MHz / SF11 / BW250 / CR5  / sync 0x2B
//       meshtastic us: 906.875 MHz / SF11 / BW250 / CR5  / sync 0x2B
//   - fixed frequency while receiving (no hopping - the Zero does not
//     hop either; the sweep channel/dwell config is the WiFi scan's)
//
// PLUS one ESP-only convenience: region "auto" measures energy on the eu
// and us preset frequencies and picks the one with traffic (fallback us -
// most users). A radio cannot hear a band it is not tuned to, so even the
// companion apps make the user pick the region; auto just does the picking
// by listening, once, at capture start.
//
// Selection is reachable from three places that all talk to the same
// setters: the portal (http://wardrive.ui), Settings > LoRa capture and
// the boot checklist row.

#ifdef HAS_LORA

#include <Arduino.h>
#include <stdint.h>

class SX1262;  // RadioLib radio class, only held as a pointer here

enum LoRaCaptureMode : uint8_t {
    LORA_OFF = 0,
    LORA_MESHCORE = 1,     // default, like lora.txt
    LORA_MESHTASTIC = 2
};

enum LoRaRegion : uint8_t {
    LORA_REGION_AUTO = 0,  // ESP-only: energy scan, fallback us
    LORA_REGION_EU = 1,
    LORA_REGION_US = 2
};

class LoRaCapture {
public:
    // Load /lora.txt from SPIFFS (defaults match lora.txt.example).
    void begin();

    // Called from the sketch loop: IRQ drain + counters.
    void poll(uint32_t now_ms);

    // (Re)configure and start/stop the radio from the current selection.
    void applyConfig();

    // Setters: persist (/lora.txt, same keys as the Zero) and re-apply a
    // running capture immediately.
    void setMode(uint8_t mode);
    void setRegion(uint8_t region);
    void setOverride(const char* key, const String& value);  // freq/bw/sf/cr/sync, "" clears

    uint8_t mode() const { return mode_; }
    uint8_t region() const { return region_; }
    bool meshtastic() const { return mode_ == LORA_MESHTASTIC; }

    // Live counters for the menu / checklist / portal line.
    uint32_t packets() const { return packets_; }   // decoded as our proto
    uint32_t other() const { return other_; }       // heard but not ours
    int8_t lastRssi() const { return last_rssi_; }  // dBm,0 = none yet
    uint32_t currentHz() const { return current_hz_; }
    bool moduleOk() const { return module_ok_; }    // cap answered
    bool radioUp() const { return rx_running_; }

    // e.g. "meshcore eu869.61812f/3o" or "off"
    String statusLine() const;

    // Portal helper: the current manual override for a key
    // (freq/bw/sf/cr/sync), "" = use the preset.
    String overrideValue(const char* key) const;

    static const char* modeName(uint8_t mode);
    static const char* regionName(uint8_t region);

private:
    static void onDio1ISR();          // trampoline into the instance
    void handlePacket(const uint8_t* data, size_t len, uint32_t now_ms);
    void loadPrefs();
    void savePrefs() const;

    // Persisted selection (/lora.txt keys - identical to the Zero).
    uint8_t mode_ = LORA_MESHCORE;
    uint8_t region_ = LORA_REGION_EU;
    String o_freq_, o_bw_, o_sf_, o_cr_, o_sync_;  // "" = use preset

    // Resolved radio state.
    uint32_t current_hz_ = 0;
    uint8_t active_region_ = LORA_REGION_EU;

    // Live counters.
    uint32_t packets_ = 0;
    uint32_t other_ = 0;
    int8_t last_rssi_ = 0;

    bool module_ok_ = false;
    bool rx_running_ = false;
    volatile bool irq_flag_ = false;
    SX1262* radio_ = nullptr;   // created in applyConfig (needs the SD bus)
};

extern LoRaCapture lora_capture;

#endif  // HAS_LORA
