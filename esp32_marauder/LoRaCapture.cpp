/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 * SPDX-License-Identifier: MIT
 *
 * PURE WARDRIVER (ESP): LoRa capture on the Cap LoRa-1262 (SX1262) via
 * RadioLib. See LoRaCapture.h for the design notes - config keys, presets
 * and counters mirror the Cardputer Zero implementation, so /lora.txt
 * here means the same thing as lora.txt on the Zero.
 */

#include "LoRaCapture.h"

#ifdef HAS_LORA

#include <RadioLib.h>
#include <SPI.h>
#include <stdio.h>
#include "SDInterface.h"

#ifdef HAS_SD
#include <SD.h>
#endif

// Same global pattern as wifi_scan_obj (defined in the sketch).
extern SDInterface sd_obj;

namespace {

// Cap LoRa-1262 on the Cardputer ADV: shares the FSPI bus with the SD
// card, own chip selects (M5 docs + hardware-doc pinout).
constexpr uint32_t kNss = 5;
constexpr uint32_t kIrq = 4;
constexpr uint32_t kRst = 3;
constexpr uint32_t kBusy = 6;

struct Preset {
    uint32_t freq_hz;
    uint32_t bw_hz;
    uint8_t sf;
    uint8_t cr;
    uint8_t sync;
};

// [proto][region]: row0 = meshcore, row1 = meshtastic / col0 = eu, col1 = us.
// Copied from Wardrive-test-package/lora.txt.example so the ESP and the
// Zero hear the same networks with the same radio settings.
const Preset kPresets[2][2] = {
    { { 869618000UL,  62500UL,  8, 8, 0x12 },   // meshcore eu
      { 910525000UL,  62500UL,  7, 5, 0x12 } }, // meshcore us
    { { 869525000UL, 250000UL, 11, 5, 0x2B },   // meshtastic eu
      { 906875000UL, 250000UL, 11, 5, 0x2B } }  // meshtastic us
};

LoRaCapture* s_active = nullptr;  // for the ISR trampoline

// MeshCore ADVERT parser (trimmed port of the Zero's parseMeshAdvert):
// returns the node id (first8 bytes of the Ed25519 key as16 hex) or "".
String parseMeshCoreAdvert(const uint8_t* d, size_t len)
{
    if (d == nullptr || len < 2)
        return String();
    const uint8_t header = d[0];
    const unsigned route = header & 0x03u;
    const unsigned ptype = (header >> 2) & 0x0Fu;
    const unsigned pver = header >> 6;
    if (pver != 0)            // only payload version1 is defined
        return String();
    if (ptype != 0x04)        // ADVERT only
        return String();
    size_t off = 1;
    if (route == 0x00 || route == 0x03) {  // transport rides along
        if (len < off + 5)
            return String();
        off += 4;
    }
    const uint8_t path_length = d[off++];
    const unsigned hops = path_length & 0x3Fu;
    const unsigned hash_code = path_length >> 6;
    if (hash_code == 3)
        return String();
    const size_t path_bytes = hops * (hash_code + 1u);
    if (path_bytes > 64 || off + path_bytes > len)
        return String();
    off += path_bytes;
    if (len - off < 100)      // key(32)+ts(4)+sig(64)+appdata...
        return String();
    char id[17];
    for (uint8_t i = 0; i < 8; i++)
        sprintf(id + (i * 2), "%02x", d[off + i]);
    id[16] = '\0';
    return String(id);
}

// Meshtastic: V1 keeps counts honest with the header only - [0] header,
// [1..4] to-node, [5..8] from-node (little endian). Full message decode
// (positions, names) can be added later, like the Zero's decoder.
String parseMeshtasticFrom(const uint8_t* d, size_t len)
{
    if (len < 9)
        return String();
    char id[9];
    snprintf(id, sizeof(id), "%02x%02x%02x%02x", d[8], d[7], d[6], d[5]);
    return String(id);
}

void appendCsv(uint32_t now_ms, const char* proto, const String& id,
               int rssi)
{
#ifdef HAS_SD
    if (!sd_obj.supported)
        return;
    const bool fresh = !SD.exists("/lora.csv");
    File f = SD.open("/lora.csv", FILE_APPEND);
    if (!f)
        return;
    if (fresh)
        f.println("uptime_ms,proto,node_id,rssi");
    f.println(String(now_ms) + "," + proto + "," + id + "," + String(rssi));
    f.close();
#else
    (void)now_ms; (void)proto; (void)id; (void)rssi;
#endif
}

}  // namespace

void LoRaCapture::onDio1ISR()
{
    if (s_active != nullptr)
        s_active->irq_flag_ = true;
}

void LoRaCapture::begin()
{
    this->loadPrefs();
    if (mode_ != LORA_OFF)
        this->applyConfig();
}

String LoRaCapture::overrideValue(const char* key) const
{
    if (strcmp(key, "freq") == 0) return o_freq_;
    if (strcmp(key, "bw") == 0)   return o_bw_;
    if (strcmp(key, "sf") == 0)   return o_sf_;
    if (strcmp(key, "cr") == 0)   return o_cr_;
    if (strcmp(key, "sync") == 0) return o_sync_;
    return String();
}

void LoRaCapture::setMode(uint8_t mode)
{
    if (mode > LORA_MESHTASTIC)
        mode = LORA_OFF;
    const bool changed = (mode != mode_);
    mode_ = mode;
    this->savePrefs();
    if (changed)
        this->applyConfig();   // only touch the radio when it matters
}

void LoRaCapture::setRegion(uint8_t region)
{
    if (region > LORA_REGION_US)
        region = LORA_REGION_EU;
    const bool changed = (region != region_);
    region_ = region;
    this->savePrefs();
    if (changed)
        this->applyConfig();
}

void LoRaCapture::setOverride(const char* key, const String& value)
{
    String* slot = nullptr;
    if (strcmp(key, "freq") == 0) slot = &o_freq_;
    else if (strcmp(key, "bw") == 0) slot = &o_bw_;
    else if (strcmp(key, "sf") == 0) slot = &o_sf_;
    else if (strcmp(key, "cr") == 0) slot = &o_cr_;
    else if (strcmp(key, "sync") == 0) slot = &o_sync_;
    else return;
    if (*slot == value)
        return;                    // nothing changed - keep the radio up
    *slot = value;
    this->savePrefs();
    if (mode_ != LORA_OFF)
        this->applyConfig();
}

const char* LoRaCapture::modeName(uint8_t mode)
{
    switch (mode) {
    case LORA_MESHCORE:   return "meshcore";
    case LORA_MESHTASTIC: return "meshtastic";
    default:              return "off";
    }
}

const char* LoRaCapture::regionName(uint8_t region)
{
    switch (region) {
    case LORA_REGION_AUTO: return "auto";
    case LORA_REGION_US:   return "us";
    default:               return "eu";
    }
}

String LoRaCapture::statusLine() const
{
    if (mode_ == LORA_OFF || !module_ok_)
        return String(modeName(mode_)) + (module_ok_ ? "" : " (no radio)");
    char buf[56];
    snprintf(buf, sizeof(buf), "%s %s %luf/%luo rssi%d",
             modeName(mode_), regionName(active_region_),
             (unsigned long)packets_, (unsigned long)other_,
             (int)last_rssi_);
    return String(buf);
}

void LoRaCapture::loadPrefs()
{
    if (!SPIFFS.begin(false))
        return;
    File f = SPIFFS.open("/lora.txt", "r");
    if (!f)
        return;
    while (f.available()) {
        String line = f.readStringUntil('\n');
        line.trim();
        if (line.length() == 0 || line.charAt(0) == '#')
            continue;
        const int eq = line.indexOf('=');
        if (eq <= 0)
            continue;
        String key = line.substring(0, eq);
        key.trim();
        String val = line.substring(eq + 1);
        val.trim();
        if (key == "proto") {
            if (val == "meshtastic") mode_ = LORA_MESHTASTIC;
            else if (val == "meshcore") mode_ = LORA_MESHCORE;
        } else if (key == "region") {
            if (val == "us") region_ = LORA_REGION_US;
            else if (val == "eu") region_ = LORA_REGION_EU;
            else if (val == "auto") region_ = LORA_REGION_AUTO;
        } else if (key == "freq") o_freq_ = val;
        else if (key == "bw")    o_bw_ = val;
        else if (key == "sf")    o_sf_ = val;
        else if (key == "cr")    o_cr_ = val;
        else if (key == "sync")  o_sync_ = val;
    }
    f.close();
}

void LoRaCapture::savePrefs() const
{
    if (!SPIFFS.begin(false))
        return;
    File f = SPIFFS.open("/lora.txt", "w");
    if (!f)
        return;
    // Same key names as the Zero's lora.txt.example.
    f.print("proto=");
    f.println(modeName(mode_));
    f.print("region=");
    f.println(regionName(region_));
    if (o_freq_.length()) { f.print("freq="); f.println(o_freq_); }
    if (o_bw_.length())   { f.print("bw=");   f.println(o_bw_); }
    if (o_sf_.length())   { f.print("sf=");   f.println(o_sf_); }
    if (o_cr_.length())   { f.print("cr=");   f.println(o_cr_); }
    if (o_sync_.length()) { f.print("sync="); f.println(o_sync_); }
    f.close();
}

void LoRaCapture::applyConfig()
{
    if (mode_ == LORA_OFF) {
        if (radio_ != nullptr)
            radio_->standby();
        rx_running_ = false;
        module_ok_ = false;
        s_active = nullptr;
        return;
    }

    SPIClass* bus = sd_obj.extSpi();
    if (bus == nullptr) {
        module_ok_ = false;
        rx_running_ = false;
        Serial.println(F("[LORA] no SPI bus (SD not initialised)"));
        return;
    }
    if (radio_ == nullptr)
        radio_ = new SX1262(new Module(kNss, kIrq, kRst, kBusy, *bus));

    const uint8_t pi = (mode_ == LORA_MESHTASTIC) ? 1 : 0;

    auto buildCfg = [this, pi](uint8_t reg) {
        const Preset& p = kPresets[pi][reg == LORA_REGION_US ? 1 : 0];
        ConfigLoRa_t c;
        c.frequency = o_freq_.length()
            ? (uint32_t)(o_freq_.toFloat() * 1000000.0f) : p.freq_hz;
        c.bandwidth = o_bw_.length()
            ? (uint32_t)(o_bw_.toFloat() * 1000.0f) : p.bw_hz;
        c.spreadingFactor = o_sf_.length() ? (uint8_t)o_sf_.toInt() : p.sf;
        c.codingRate = o_cr_.length() ? (uint8_t)o_cr_.toInt() : p.cr;
        c.syncWord = o_sync_.length()
            ? (uint8_t)strtoul(o_sync_.c_str(), nullptr, 0) : p.sync;
        c.preambleLength = 8;
        return c;
    };

    uint8_t reg = region_;
    if (region_ == LORA_REGION_AUTO) {
        // Probe with the eu base config, then measure both candidates.
        ConfigLoRa_t probe = buildCfg(LORA_REGION_EU);
        int16_t st = radio_->begin(probe);
        if (st != RADIOLIB_ERR_NONE) {
            module_ok_ = false;
            rx_running_ = false;
            Serial.println(String(F("[LORA] begin failed: ")) + st);
            return;
        }
        float rs[2] = { -127.0f, -127.0f };
        for (uint8_t r = 0; r < 2; r++) {
            radio_->setFrequency(kPresets[pi][r].freq_hz);
            radio_->startReceive();
            delay(60);
            rs[r] = radio_->getRSSI(false);
        }
        // The louder band wins; quiet falls back to eu (the lora.txt
        // default) - a radio cannot hear a band it is not tuned to.
        reg = (rs[1] > rs[0] + 3.0f) ? LORA_REGION_US : LORA_REGION_EU;
        Serial.println(String(F("[LORA] auto region -> ")) + regionName(reg));
    }
    active_region_ = reg;

    ConfigLoRa_t cfg = buildCfg(reg);
    int16_t st = radio_->begin(cfg);
    module_ok_ = (st == RADIOLIB_ERR_NONE);
    if (!module_ok_) {
        rx_running_ = false;
        Serial.println(String(F("[LORA] begin failed: ")) + st);
        return;
    }

    s_active = this;
    radio_->setDio1Action(&LoRaCapture::onDio1ISR);
    radio_->startReceive();
    rx_running_ = true;
    current_hz_ = cfg.frequency;
    Serial.println(String(F("[LORA] rx at ")) + (current_hz_ / 1000000UL) +
                   "." + String((current_hz_ % 1000000UL) / 1000UL) +
                   " MHz proto=" + modeName(mode_) +
                   " region=" + regionName(active_region_));
}

void LoRaCapture::poll(uint32_t now_ms)
{
    if (!rx_running_ || radio_ == nullptr || !module_ok_)
        return;
    if (!irq_flag_)
        return;
    irq_flag_ = false;

    size_t len = radio_->getPacketLength(true);
    if (len == 0 || len > 256) {
        radio_->startReceive();  // error or oversize: re-arm
        return;
    }
    uint8_t buf[128];
    const size_t n = (len > sizeof(buf)) ? sizeof(buf) : len;
    const int16_t st = radio_->readData(buf, n);
    if (st == RADIOLIB_ERR_NONE)
        this->handlePacket(buf, n, now_ms);
    radio_->startReceive();
}

void LoRaCapture::handlePacket(const uint8_t* data, size_t len,
                               uint32_t now_ms)
{
    const char* proto = "meshcore";
    String id;
    if (mode_ == LORA_MESHTASTIC) {
        proto = "meshtastic";
        id = parseMeshtasticFrom(data, len);
    } else {
        id = parseMeshCoreAdvert(data, len);
    }
    last_rssi_ = (int8_t)constrain((int)radio_->getRSSI(true), -127, 0);

    if (id.length() == 0) {
        other_++;
        return;
    }
    packets_++;
    appendCsv(now_ms, proto, id, last_rssi_);
}

// The one instance - global like wifi_scan_obj, used by setup()/loop().
LoRaCapture lora_capture;

#endif  // HAS_LORA
