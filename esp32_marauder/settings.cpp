#include "settings.h"

#include <Preferences.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>

// PURE WARDRIVER: multi-firmware setups (bmorcelli Launcher and compatible)
// keep their app registry in the NVS namespace "l_apps" - its presence means a
// launcher selected the firmware we are running in right now.
bool runningUnderLauncher() {
  Preferences prefs;
  if (!prefs.begin("l_apps", true)) return false;   // read-only fails when absent
  prefs.end();
  return true;
}

// PURE WARDRIVER: the launcher lists every installed app under a name it keeps
// in "l_apps", keyed by our partition label, and seeds it from the .bin file
// name (20 chars max, e.g. "Pure-Wardrive-CP-AD"). Register "PURE WARDRIVER"
// once that namespace exists - only then we really run under a launcher. A
// name the user picked with Rename is never our file-name default, so it stays
// untouched.
static void registerLauncherAppName() {
  if (!runningUnderLauncher()) return;

  const esp_partition_t* boot = esp_ota_get_boot_partition();
  if (boot == nullptr || boot->label[0] == '\0') return;

  Preferences prefs;
  if (!prefs.begin("l_apps", true)) return;
  String current = prefs.getString(boot->label, "");
  prefs.end();

  if (current.length() > 0 && !current.startsWith("Pure-Wardrive")) return;

  if (!prefs.begin("l_apps", false)) return;
  prefs.putString(boot->label, "PURE WARDRIVER");
  prefs.end();
}

// PURE WARDRIVER: mount /settings.json without the old blind format-on-fail.
// The firmware can run on a partition table it does not own (launcher
// installs), where the "spiffs" partition may belong to another firmware -
// formatting on a failed mount would wipe it. Format only a completely blank
// partition (one a launcher just created for us) and leave everything else
// alone; without any spiffs partition the firmware runs on defaults.
static bool mountSettingsSpiffs() {
  if (SPIFFS.begin(false)) return true;

  const esp_partition_t* part = esp_partition_find_first(
      ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "spiffs");
  if (part == nullptr) {
    Serial.println(F("[SETTINGS] no spiffs partition - running with default settings"));
    return false;
  }

  uint8_t buf[512];
  bool blank = true;
  const size_t limit = (part->size < (64 * 1024)) ? part->size : (64 * 1024);
  for (size_t off = 0; off < limit; off += sizeof(buf)) {
    size_t n = sizeof(buf);
    if (off + n > limit) n = limit - off;
    if (esp_partition_read(part, off, buf, n) != ESP_OK) { blank = false; break; }
    for (size_t i = 0; i < n; i++) {
      if (buf[i] != 0xFF) { blank = false; break; }
    }
    if (!blank) break;
  }

  if (!blank) {
    Serial.println(F("[SETTINGS] spiffs partition holds foreign data - not formatting"));
    return false;
  }
  if (!SPIFFS.begin(true)) {
    Serial.println(F("[SETTINGS] fresh spiffs partition could not be formatted"));
    return false;
  }
  Serial.println(F("[SETTINGS] formatted fresh spiffs partition"));
  return true;
}

static JsonObject findSavedWifiSetting(DynamicJsonDocument& json) {
  JsonArray settings = json["Settings"].as<JsonArray>();
  for (JsonObject setting : settings) {
    if (strcmp(setting["name"] | "", SAVED_WIFI_KEY_NAME) == 0)
      return setting;
  }
  return JsonObject();
}

static JsonObject ensureSavedWifiSetting(DynamicJsonDocument& json) {
  JsonObject setting = findSavedWifiSetting(json);
  if (!setting.isNull())
    return setting;

  JsonArray settings = json["Settings"].as<JsonArray>();
  setting = settings.createNestedObject();
  setting["name"] = SAVED_WIFI_KEY_NAME;
  setting["type"] = "wifi_list";
  setting.createNestedArray("value");
  JsonObject range = setting.createNestedObject("range");
  range["min"] = 0;
  range["max"] = MAX_SAVED_WIFI_PROFILES;
  return setting;
}

static JsonObject findGeofenceSetting(DynamicJsonDocument& json) {
  for (JsonObject setting : json["Settings"].as<JsonArray>()) {
    if (strcmp(setting["name"] | "", GEOFENCES_KEY_NAME) == 0)
      return setting;
  }
  return JsonObject();
}

static JsonObject ensureGeofenceSetting(DynamicJsonDocument& json) {
  JsonObject setting = findGeofenceSetting(json);
  if (!setting.isNull()) return setting;
  setting = json["Settings"].as<JsonArray>().createNestedObject();
  setting["name"] = GEOFENCES_KEY_NAME;
  setting["type"] = "geofence_list";
  setting.createNestedArray("value");
  setting["range"]["min"] = 0;
  setting["range"]["max"] = MAX_GEOFENCES;
  return setting;
}

static JsonObject findRegionSetting(DynamicJsonDocument& json) {
  for (JsonObject setting : json["Settings"].as<JsonArray>()) {
    if (strcmp(setting["name"] | "", "Region") == 0)
      return setting;
  }
  return JsonObject();
}

// PURE WARDRIVER: the Region setting came later - older installations
// do not have the entry. Without it saveSetting fails (no match in the
// loop) and the toggle only holds until the reboot.
static JsonObject ensureRegionSetting(DynamicJsonDocument& json) {
  JsonObject setting = findRegionSetting(json);
  if (!setting.isNull()) return setting;
  setting = json["Settings"].as<JsonArray>().createNestedObject();
  setting["name"] = "Region";
  setting["type"] = "String";
  setting["value"] = "EU";
  setting["range"]["min"] = "";
  setting["range"]["max"] = "";
  return setting;
}

// PURE WARDRIVER: the setting was called "Swarm" until 26.10. and is named
// "Cluster" now (app-agnostic, it serves more than the Swarm app). The entry
// is renamed in place so the stored value and its position in the list
// survive - same idea as the Region migration above.
static JsonObject findClusterSetting(DynamicJsonDocument& json) {
  for (JsonObject setting : json["Settings"].as<JsonArray>()) {
    if (strcmp(setting["name"] | "", "Cluster") == 0)
      return setting;
  }
  return JsonObject();
}

// Returns true when a legacy "Swarm" entry was renamed, so the caller knows
// the file on SPIFFS has to be written back.
static bool migrateSwarmSetting(DynamicJsonDocument& json) {
  if (!findClusterSetting(json).isNull()) return false;   // already renamed
  for (JsonObject setting : json["Settings"].as<JsonArray>()) {
    if (strcmp(setting["name"] | "", "Swarm") == 0) {
      setting["name"] = "Cluster";
      return true;
    }
  }
  return false;
}

static JsonObject ensureClusterSetting(DynamicJsonDocument& json) {
  JsonObject setting = findClusterSetting(json);
  if (!setting.isNull()) return setting;
  setting = json["Settings"].as<JsonArray>().createNestedObject();
  setting["name"] = "Cluster";
  setting["type"] = "bool";
  setting["value"] = false;
  setting["range"]["min"] = false;
  setting["range"]["max"] = true;
  return setting;
}

// PURE WARDRIVER: LogNoFix came later - same migration.
static JsonObject findLogNoFixSetting(DynamicJsonDocument& json) {
  for (JsonObject setting : json["Settings"].as<JsonArray>()) {
    if (strcmp(setting["name"] | "", "LogNoFix") == 0)
      return setting;
  }
  return JsonObject();
}

static JsonObject ensureLogNoFixSetting(DynamicJsonDocument& json) {
  JsonObject setting = findLogNoFixSetting(json);
  if (!setting.isNull()) return setting;
  setting = json["Settings"].as<JsonArray>().createNestedObject();
  setting["name"] = "LogNoFix";
  setting["type"] = "bool";
  setting["value"] = false;
  setting["range"]["min"] = false;
  setting["range"]["max"] = true;
  return setting;
}

// PURE WARDRIVER: "Reboot Resume Scan" - whether a wardrive run that was
// active before a reboot is continued automatically on the next boot.
// Default off: the phone stays the only authority for starting a scan.
static JsonObject findRebootResumeSetting(DynamicJsonDocument& json) {
  for (JsonObject setting : json["Settings"].as<JsonArray>()) {
    if (strcmp(setting["name"] | "", "Reboot Resume Scan") == 0)
      return setting;
  }
  return JsonObject();
}

static JsonObject ensureRebootResumeSetting(DynamicJsonDocument& json) {
  JsonObject setting = findRebootResumeSetting(json);
  if (!setting.isNull()) return setting;
  setting = json["Settings"].as<JsonArray>().createNestedObject();
  setting["name"] = "Reboot Resume Scan";
  setting["type"] = "bool";
  setting["value"] = false;
  setting["range"]["min"] = false;
  setting["range"]["max"] = true;
  return setting;
}

// PURE WARDRIVER: GPSGrove - CP-ADV: run the GPS UART on the Grove port
// (G1/G2) instead of the EXT header (G15/G13). Added later, same migration
// pattern as the other settings.
static JsonObject findGpsGroveSetting(DynamicJsonDocument& json) {
  for (JsonObject setting : json["Settings"].as<JsonArray>()) {
    if (strcmp(setting["name"] | "", "GPSGrove") == 0)
      return setting;
  }
  return JsonObject();
}

static JsonObject ensureGpsGroveSetting(DynamicJsonDocument& json) {
  JsonObject setting = findGpsGroveSetting(json);
  if (!setting.isNull()) return setting;
  setting = json["Settings"].as<JsonArray>().createNestedObject();
  setting["name"] = "GPSGrove";
  setting["type"] = "bool";
  setting["value"] = false;
  setting["range"]["min"] = false;
  setting["range"]["max"] = true;
  return setting;
}

// PURE WARDRIVER wave B: SYNC upload targets. Generic on purpose - the
// three keys share one shape and arrive in a single migration. They carry
// no SettingsCache field: loadSetting<bool>() falls back to the JSON for
// unknown keys and saveSetting() rewrites that JSON, so the read and the
// write stay consistent without touching the cache struct.
static JsonObject findBoolSettingNamed(DynamicJsonDocument& json, const char* name) {
  for (JsonObject setting : json["Settings"].as<JsonArray>()) {
    if (strcmp(setting["name"] | "", name) == 0)
      return setting;
  }
  return JsonObject();
}

static JsonObject ensureBoolSettingNamed(DynamicJsonDocument& json, const char* name, bool def) {
  JsonObject setting = findBoolSettingNamed(json, name);
  if (!setting.isNull()) return setting;
  setting = json["Settings"].as<JsonArray>().createNestedObject();
  setting["name"] = name;
  setting["type"] = "bool";
  setting["value"] = def;
  setting["range"]["min"] = false;
  setting["range"]["max"] = true;
  return setting;
}

// PURE WARDRIVER: TouchCal - the touch calibration measured at runtime.
// Empty means the board default from the panel setup is used.
static JsonObject findTouchCalSetting(DynamicJsonDocument& json) {
  for (JsonObject setting : json["Settings"].as<JsonArray>()) {
    if (strcmp(setting["name"] | "", "TouchCal") == 0)
      return setting;
  }
  return JsonObject();
}

static JsonObject ensureTouchCalSetting(DynamicJsonDocument& json) {
  JsonObject setting = findTouchCalSetting(json);
  if (!setting.isNull()) return setting;
  setting = json["Settings"].as<JsonArray>().createNestedObject();
  setting["name"] = "TouchCal";
  setting["type"] = "String";
  setting["value"] = "";
  setting["range"]["min"] = "";
  setting["range"]["max"] = "";
  return setting;
}

// PURE WARDRIVER: a "Node Mode" switch (swarm | wardrive) existed for a few
// hours on 26.10. and is gone again - both node protocols now run side by
// side on one server, so there is nothing left to choose. Boards that got the
// switch while it existed still carry the entry in settings.json; drop it so
// the settings list and the JSON stay clean.
static bool removeNodeModeSetting(DynamicJsonDocument& json) {
  JsonArray settings = json["Settings"].as<JsonArray>();
  for (size_t i = 0; i < settings.size(); i++) {
    if (strcmp(settings[i]["name"] | "", "Node Mode") == 0) {
      settings.remove(i);
      return true;
    }
  }
  return false;
}

// PURE WARDRIVER: Wardrift key — same secret handling as the other keys.
static JsonObject findWrdKeySetting(DynamicJsonDocument& json) {
  for (JsonObject setting : json["Settings"].as<JsonArray>()) {
    if (strcmp(setting["name"] | "", WRD_KEY_NAME) == 0)
      return setting;
  }
  return JsonObject();
}

static JsonObject ensureWrdKeySetting(DynamicJsonDocument& json) {
  JsonObject setting = findWrdKeySetting(json);
  if (!setting.isNull()) return setting;
  setting = json["Settings"].as<JsonArray>().createNestedObject();
  setting["name"] = WRD_KEY_NAME;
  setting["type"] = "String";
  setting["value"] = "";
  setting["range"]["min"] = "";
  setting["range"]["max"] = "";
  return setting;
}

static bool writeSettingsDocument(DynamicJsonDocument& json, String& cache) {
  File file = SPIFFS.open("/settings.json", FILE_WRITE);
  if (!file) return false;
  const bool ok = serializeJson(json, file) > 0;
  file.close();
  if (ok) {
    // ArduinoJson appends when serializing into an existing String. Replace
    // the cache so runtime readers see the document just written to SPIFFS,
    // rather than continuing to parse the stale document at the front.
    cache = "";
    serializeJson(json, cache);
  }
  return ok;
}

// ---------------------------------------------------------------------------
// PURE WARDRIVER: at-rest secret obfuscation (see settings.h).
// ---------------------------------------------------------------------------
#define PW_SECRET_PREFIX "PW$"
static const char PW_OBF_SALT[] = "PureWardriver-v1";

bool Settings::_isSecretKey(const char* key) {
  return strcmp(key, "ClientPW") == 0 ||
         strcmp(key, "wu") == 0 ||
         strcmp(key, "wt") == 0 ||
         strcmp(key, WDG_KEY_NAME) == 0 ||
         strcmp(key, WRD_KEY_NAME) == 0;
}

static uint8_t _pwKeyByte(size_t pos) {
  static uint64_t mac = 0;
  static bool macInit = false;
  if (!macInit) {
    mac = ESP.getEfuseMac();
    macInit = true;
  }
  const size_t saltLen = sizeof(PW_OBF_SALT) - 1;
  return ((uint8_t*)&mac)[pos % 8] ^ (uint8_t)PW_OBF_SALT[pos % saltLen] ^ (uint8_t)(pos * 31);
}

String Settings::_obfuscateSecret(const String& plain) {
  const size_t n = plain.length();
  if (n == 0) return "";
  static const char HEXCHARS[] = "0123456789ABCDEF";
  String out;
  out.reserve(strlen(PW_SECRET_PREFIX) + n * 2);
  out += PW_SECRET_PREFIX;
  for (size_t i = 0; i < n; i++) {
    uint8_t c = ((const uint8_t*)plain.c_str())[i] ^ _pwKeyByte(i);
    out += HEXCHARS[c >> 4];
    out += HEXCHARS[c & 0x0F];
  }
  return out;
}

static uint8_t _pwHexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return 0;
}

String Settings::_deobfuscateSecret(const String& stored) {
  if (!stored.startsWith(PW_SECRET_PREFIX)) return stored;  // legacy plaintext
  String hex = stored.substring(strlen(PW_SECRET_PREFIX));
  if (hex.length() == 0 || (hex.length() & 1)) return "";
  const size_t n = hex.length() / 2;
  String out;
  out.reserve(n + 1);
  for (size_t i = 0; i < n; i++) {
    uint8_t c = (_pwHexVal(hex.charAt(i * 2)) << 4) | _pwHexVal(hex.charAt(i * 2 + 1));
    out += (char)(c ^ _pwKeyByte(i));
  }
  return out;
}

// ---------------------------------------------------------------------------
// _buildCache — called once after json_settings_string is loaded/updated.
// Parses the JSON exactly once and fills every field of _cache.
// All loadSetting<T>() reads hit the cache; no heap is allocated on read.
// ---------------------------------------------------------------------------
void Settings::_buildCache() {
  DynamicJsonDocument json(JSON_SETTING_SIZE);

  if (deserializeJson(json, this->json_settings_string)) {
    Serial.println(F("_buildCache: could not parse json"));
    return;
  }

  // One-shot migration: plaintext secrets from older builds are re-stored
  // obfuscated. Runs once (afterwards everything carries the PW$ prefix).
  bool migrateSecrets = false;
  auto loadSecret = [&](const char* name, int i, String& cacheField) {
    String stored = json["Settings"][i]["value"].as<String>();
    if (stored.length() > 0 && !stored.startsWith(PW_SECRET_PREFIX)) {
      json["Settings"][i]["value"] = _obfuscateSecret(stored);
      migrateSecrets = true;
    }
    cacheField = _deobfuscateSecret(stored);
    (void)name;
  };

  for (int i = 0; i < (int)json["Settings"].size(); i++) {
    const char* name = json["Settings"][i]["name"] | "";

    if (strcmp(name, "ForcePMKID") == 0)
      _cache.ForcePMKID = json["Settings"][i]["value"].as<bool>();
    else if (strcmp(name, "ForceProbe") == 0)
      _cache.ForceProbe = json["Settings"][i]["value"].as<bool>();
    else if (strcmp(name, "SavePCAP") == 0)
      _cache.SavePCAP = json["Settings"][i]["value"].as<bool>();
    else if (strcmp(name, "EnableLED") == 0)
      _cache.EnableLED = json["Settings"][i]["value"].as<bool>();
    else if (strcmp(name, "EPDeauth") == 0)
      _cache.EPDeauth = json["Settings"][i]["value"].as<bool>();
    else if (strcmp(name, "ChanHop") == 0)
      _cache.ChanHop = json["Settings"][i]["value"].as<bool>();
    else if (strcmp(name, "Cluster") == 0)
      _cache.Cluster = json["Settings"][i]["value"].as<bool>();
    else if (strcmp(name, "LogNoFix") == 0)
      _cache.LogNoFix = json["Settings"][i]["value"].as<bool>();
    else if (strcmp(name, "Reboot Resume Scan") == 0)
      _cache.RebootResume = json["Settings"][i]["value"].as<bool>();
    else if (strcmp(name, "GPSGrove") == 0)
      _cache.GPSGrove = json["Settings"][i]["value"].as<bool>();
    else if (strcmp(name, "ClientSSID") == 0)
      _cache.ClientSSID = json["Settings"][i]["value"].as<String>();
    else if (strcmp(name, "ClientPW") == 0)
      loadSecret(name, i, _cache.ClientPW);
    else if (strcmp(name, "wu") == 0)
      loadSecret(name, i, _cache.wu);
    else if (strcmp(name, "wt") == 0)
      loadSecret(name, i, _cache.wt);
    else if (strcmp(name, WDG_KEY_NAME) == 0)
      loadSecret(name, i, _cache.wdg_key);
    else if (strcmp(name, WRD_KEY_NAME) == 0)
      loadSecret(name, i, _cache.wrd_key);
    else if (strcmp(name, WRD_KEY_NAME) == 0)
      loadSecret(name, i, _cache.wrd_key);
    else if (strcmp(name, "Region") == 0)
      _cache.Region = json["Settings"][i]["value"].as<String>();
    else if (strcmp(name, "TouchCal") == 0)
      _cache.TouchCal = json["Settings"][i]["value"].as<String>();
  }

  if (migrateSecrets) {
    if (writeSettingsDocument(json, this->json_settings_string))
      Serial.println(F("[SETTINGS] Plaintext secrets migrated to obfuscated storage"));
  }
}

// ---------------------------------------------------------------------------

String Settings::getSettingsString() { return this->json_settings_string; }

bool Settings::begin() {
  // PURE WARDRIVER: tell a launcher our display name, then mount the settings
  // file without ever formatting data that is not ours (see mountSettingsSpiffs).
  registerLauncherAppName();

  if (!mountSettingsSpiffs()) {
    return false;
  }

  File settingsFile;

  // SPIFFS.remove("/settings.json"); // NEED TO REMOVE THIS LINE

  if (SPIFFS.exists("/settings.json")) {
    settingsFile = SPIFFS.open("/settings.json", FILE_READ);

    if (!settingsFile) {
      settingsFile.close();
      if (this->createDefaultSettings(SPIFFS))
        return true;
      else
        return false;
    }
  } else {
    if (this->createDefaultSettings(SPIFFS))
      return true;
    else
      return false;
  }

  String json_string;
  DynamicJsonDocument jsonBuffer(JSON_SETTING_SIZE);
  DeserializationError error = deserializeJson(jsonBuffer, settingsFile);
  if (error)
    Serial.println(error.f_str());

  settingsFile.close();

  bool settings_changed = false;
  JsonObject saved_wifi_setting = findSavedWifiSetting(jsonBuffer);
  if (saved_wifi_setting.isNull()) {
    saved_wifi_setting = ensureSavedWifiSetting(jsonBuffer);
    settings_changed = true;
  }
  if (findGeofenceSetting(jsonBuffer).isNull()) {
    ensureGeofenceSetting(jsonBuffer);
    settings_changed = true;
  }
  if (findRegionSetting(jsonBuffer).isNull()) {
    ensureRegionSetting(jsonBuffer);
    settings_changed = true;
  }
  if (migrateSwarmSetting(jsonBuffer))
    settings_changed = true;
  if (findClusterSetting(jsonBuffer).isNull()) {
    ensureClusterSetting(jsonBuffer);
    settings_changed = true;
  }
  if (findLogNoFixSetting(jsonBuffer).isNull()) {
    ensureLogNoFixSetting(jsonBuffer);
    settings_changed = true;
  }
  if (findRebootResumeSetting(jsonBuffer).isNull()) {
    ensureRebootResumeSetting(jsonBuffer);
    settings_changed = true;
  }
  if (findGpsGroveSetting(jsonBuffer).isNull()) {
    ensureGpsGroveSetting(jsonBuffer);
    settings_changed = true;
  }
  // PURE WARDRIVER wave B: SYNC target toggles - all three on by default,
  // which is exactly the old "Upload all" behaviour.
  if (findBoolSettingNamed(jsonBuffer, "Upload WDG").isNull()) {
    ensureBoolSettingNamed(jsonBuffer, "Upload WDG", true);
    settings_changed = true;
  }
  if (findBoolSettingNamed(jsonBuffer, "Upload WiGLE").isNull()) {
    ensureBoolSettingNamed(jsonBuffer, "Upload WiGLE", true);
    settings_changed = true;
  }
  if (findBoolSettingNamed(jsonBuffer, "Upload Wardrift").isNull()) {
    ensureBoolSettingNamed(jsonBuffer, "Upload Wardrift", true);
    settings_changed = true;
  }
  if (findTouchCalSetting(jsonBuffer).isNull()) {
    ensureTouchCalSetting(jsonBuffer);
    settings_changed = true;
  }
  if (findWrdKeySetting(jsonBuffer).isNull()) {
    ensureWrdKeySetting(jsonBuffer);
    settings_changed = true;
  }
  if (removeNodeModeSetting(jsonBuffer))
    settings_changed = true;

  // One-time, backward-compatible migration of the previous single profile.
  JsonArray saved_wifi = saved_wifi_setting["value"].as<JsonArray>();
  if (saved_wifi.isNull()) {
    saved_wifi = saved_wifi_setting.createNestedArray("value");
    settings_changed = true;
  }
  if (saved_wifi.size() == 0) {
    const char* legacy_ssid = "";
    const char* legacy_password = "";
    for (JsonObject setting : jsonBuffer["Settings"].as<JsonArray>()) {
      const char* setting_name = setting["name"] | "";
      if (strcmp(setting_name, "ClientSSID") == 0)
        legacy_ssid = setting["value"] | "";
      else if (strcmp(setting_name, "ClientPW") == 0)
        legacy_password = setting["value"] | "";
    }
    if (legacy_ssid[0] != '\0') {
      JsonObject profile = saved_wifi.createNestedObject();
      profile["ssid"] = legacy_ssid;
      profile["password"] = legacy_password;
      settings_changed = true;
    }
  }

  if (settings_changed) {
    File updated_settings = SPIFFS.open("/settings.json", FILE_WRITE);
    if (!updated_settings)
      return false;
    serializeJson(jsonBuffer, updated_settings);
    updated_settings.close();
  }

  serializeJson(jsonBuffer, json_string);

  this->json_settings_string = json_string;

  // Populate the flat cache from the freshly loaded JSON.
  this->_buildCache();

  return true;
}

// ---------------------------------------------------------------------------
// loadSetting<T> — O(1), zero heap, reads straight from the cache struct.
// ---------------------------------------------------------------------------

template <typename T> T Settings::loadSetting(const char* key) {}

// Get type int settings
template <> int Settings::loadSetting<int>(const char* key) {
  // No int settings are defined currently; fall back to parsing if ever added.
  DynamicJsonDocument json(JSON_SETTING_SIZE);
  deserializeJson(json, this->json_settings_string);

  for (int i = 0; i < (int)json["Settings"].size(); i++) {
    const char* setting_name = json["Settings"][i]["name"] | "";

    if (strcmp(setting_name, key) == 0)
      return json["Settings"][i]["value"];
  }

  return 0;
}

// Get type String settings — read from cache, no JSON parse
template <> String Settings::loadSetting<String>(const char* key) {
  if (strcmp(key, "ClientSSID") == 0)
    return _cache.ClientSSID;
  if (strcmp(key, "ClientPW") == 0)
    return _cache.ClientPW;
    if (strcmp(key, "wu") == 0)
    return _cache.wu;
  if (strcmp(key, "wt") == 0)
    return _cache.wt;
  if (strcmp(key, WDG_KEY_NAME) == 0)
    return _cache.wdg_key;
  if (strcmp(key, WRD_KEY_NAME) == 0)
    return _cache.wrd_key;
  if (strcmp(key, "Region") == 0)
    return _cache.Region;
  if (strcmp(key, "TouchCal") == 0)
    return _cache.TouchCal;

  // Unknown String key: fall back to JSON so the setting can be auto-created.
  DynamicJsonDocument json(JSON_SETTING_SIZE);
  deserializeJson(json, this->json_settings_string);

  for (int i = 0; i < (int)json["Settings"].size(); i++) {
    const char* setting_name = json["Settings"][i]["name"] | "";

    if (strcmp(setting_name, key) == 0)
      return json["Settings"][i]["value"].as<String>();
  }

  // Serial.print("Did not find setting named ");
  // Serial.print(key);
  // Serial.println(". Creating...");

  if (this->createDefaultSettings(
          SPIFFS,
          true,
          json["Settings"].size(),
          "String",
          key))
    return "";

  return "";
}

// Get type bool settings — read from cache, no JSON parse
template <> bool Settings::loadSetting<bool>(const char* key) {
  if (strcmp(key, "ForcePMKID") == 0)
    return _cache.ForcePMKID;
  if (strcmp(key, "ForceProbe") == 0)
    return _cache.ForceProbe;
  if (strcmp(key, "SavePCAP") == 0)
    return _cache.SavePCAP;
  if (strcmp(key, "EnableLED") == 0)
    return _cache.EnableLED;
  if (strcmp(key, "EPDeauth") == 0)
    return _cache.EPDeauth;
  if (strcmp(key, "ChanHop") == 0)
    return _cache.ChanHop;
  if (strcmp(key, "Cluster") == 0)
    return _cache.Cluster;
  if (strcmp(key, "LogNoFix") == 0)
    return _cache.LogNoFix;
  if (strcmp(key, "Reboot Resume Scan") == 0)
    return _cache.RebootResume;
  if (strcmp(key, "GPSGrove") == 0)
    return _cache.GPSGrove;

  // Unknown bool key: fall back to JSON so the setting can be auto-created.
  DynamicJsonDocument json(JSON_SETTING_SIZE);
  deserializeJson(json, this->json_settings_string);

  for (int i = 0; i < (int)json["Settings"].size(); i++) {
    const char* setting_name = json["Settings"][i]["name"] | "";

    if (strcmp(setting_name, key) == 0) {
      return json["Settings"][i]["value"].as<bool>();
    }
  }

  // Serial.print("Did not find setting named ");
  // Serial.print(key);
  // Serial.println(". Creating...");

  if (this->createDefaultSettings(SPIFFS, true, json["Settings"].size(), "bool", key))
    return true;

  return false;
}

// Get type uint8_t settings — read from cache, no JSON parse
template <> uint8_t Settings::loadSetting<uint8_t>(const char* key) {
  // uint8_t settings reuse bool cache fields where applicable.
  if (strcmp(key, "ForcePMKID") == 0)
    return (uint8_t)_cache.ForcePMKID;

  if (strcmp(key, "ForceProbe") == 0)
    return (uint8_t)_cache.ForceProbe;

  if (strcmp(key, "SavePCAP") == 0)
    return (uint8_t)_cache.SavePCAP;

  if (strcmp(key, "EnableLED") == 0)
    return (uint8_t)_cache.EnableLED;

  if (strcmp(key, "EPDeauth") == 0)
    return (uint8_t)_cache.EPDeauth;

  if (strcmp(key, "ChanHop") == 0)
    return (uint8_t)_cache.ChanHop;

  if (strcmp(key, "GPSGrove") == 0)
    return (uint8_t)_cache.GPSGrove;

  DynamicJsonDocument json(JSON_SETTING_SIZE);
  deserializeJson(json, this->json_settings_string);

  for (int i = 0; i < (int)json["Settings"].size(); i++) {
    const char* setting_name = json["Settings"][i]["name"] | "";

    if (strcmp(setting_name, key) == 0)
      return json["Settings"][i]["value"].as<uint8_t>();
  }

  return 0;
}

// ---------------------------------------------------------------------------
// saveSetting — writes SPIFFS, updates json_settings_string, rebuilds cache.
// ---------------------------------------------------------------------------

template <typename T>
T Settings::saveSetting(const char* key, bool value) {}

template <> bool Settings::saveSetting<bool>(const char* key, bool value) {
  DynamicJsonDocument json(JSON_SETTING_SIZE);

  if (deserializeJson(json, this->json_settings_string)) {
    return false;
  }

  String settings_string;

  for (int i = 0; i < (int)json["Settings"].size(); i++) {
    const char* setting_name = json["Settings"][i]["name"] | "";

    if (strcmp(setting_name, key) == 0) {
      json["Settings"][i]["value"] = value;

      File settingsFile = SPIFFS.open("/settings.json", FILE_WRITE);

      if (!settingsFile) {
        return false;
      }

      serializeJson(json, settingsFile);
      serializeJson(json, settings_string);

      settingsFile.close();

      this->json_settings_string = settings_string;

      // Keep the cache in sync — no re-parse needed, just update the field.
      if (strcmp(key, "ForcePMKID") == 0)
        _cache.ForcePMKID = value;
      else if (strcmp(key, "ForceProbe") == 0)
        _cache.ForceProbe = value;
      else if (strcmp(key, "SavePCAP") == 0)
        _cache.SavePCAP = value;
      else if (strcmp(key, "EnableLED") == 0)
        _cache.EnableLED = value;
      else if (strcmp(key, "EPDeauth") == 0)
        _cache.EPDeauth = value;
      else if (strcmp(key, "ChanHop") == 0)
        _cache.ChanHop = value;
      else if (strcmp(key, "Cluster") == 0)
        _cache.Cluster = value;
      else if (strcmp(key, "LogNoFix") == 0)
        _cache.LogNoFix = value;
      else if (strcmp(key, "Reboot Resume Scan") == 0)
        _cache.RebootResume = value;
      else if (strcmp(key, "GPSGrove") == 0)
        _cache.GPSGrove = value;

      this->printJsonSettings(settings_string);

      return true;
    }
  }

  return false;
}

template <typename T>
T Settings::saveSetting(const char* key, String value) {}

template <> bool Settings::saveSetting<bool>(const char* key, String value) {
  DynamicJsonDocument json(JSON_SETTING_SIZE);

  if (deserializeJson(json, this->json_settings_string)) {
    return false;
  }

  String settings_string;

  for (int i = 0; i < (int)json["Settings"].size(); i++) {
    const char* setting_name = json["Settings"][i]["name"] | "";

    if (strcmp(setting_name, key) == 0) {
      // Secrets rest obfuscated in SPIFFS; the cache keeps plaintext.
      if (_isSecretKey(key))
        json["Settings"][i]["value"] = _obfuscateSecret(value);
      else
        json["Settings"][i]["value"] = value;

      File settingsFile = SPIFFS.open("/settings.json", FILE_WRITE);

      if (!settingsFile) {
        return false;
      }

      serializeJson(json, settingsFile);
      serializeJson(json, settings_string);

      settingsFile.close();

      this->json_settings_string = settings_string;

      // Keep the cache in sync for String fields (plaintext — SPIFFS holds
      // the obfuscated form, see above).
      if (strcmp(key, "ClientSSID") == 0)
        _cache.ClientSSID = value;
      else if (strcmp(key, "ClientPW") == 0)
        _cache.ClientPW = value;
      else if (strcmp(key, "wu") == 0)
        _cache.wu = value;
      else if (strcmp(key, "wt") == 0)
        _cache.wt = value;
      else if (strcmp(key, WDG_KEY_NAME) == 0)
        _cache.wdg_key = value;
      else if (strcmp(key, WRD_KEY_NAME) == 0)
        _cache.wrd_key = value;
      else if (strcmp(key, "Region") == 0)
        _cache.Region = value;
      else if (strcmp(key, "TouchCal") == 0)
        _cache.TouchCal = value;

      this->printJsonSettings(settings_string);

      return true;
    }
  }

  return false;
}

// ---------------------------------------------------------------------------
// toggleSetting — reads current bool value from cache (fast), then delegates
// to saveSetting which will update the cache again.
// ---------------------------------------------------------------------------
bool Settings::toggleSetting(const char* key) {
  // Use the cached value to decide direction — avoids an extra JSON parse.
  bool current = this->loadSetting<bool>(key);
  if (current) {
    saveSetting<bool>(key, false);
    //Serial.println("Setting value to false");
    return false;
  } else {
    saveSetting<bool>(key, true);
    //Serial.println("Setting value to true");
    return true;
  }
}

// ---------------------------------------------------------------------------
// Rarely-called utility functions — keep JSON parsing, they are not hot paths.
// ---------------------------------------------------------------------------

String Settings::setting_index_to_name(int i) {
  DynamicJsonDocument json(JSON_SETTING_SIZE);

  deserializeJson(json, this->json_settings_string);

  return json["Settings"][i]["name"];
}

int Settings::getNumberSettings() {
  DynamicJsonDocument json(JSON_SETTING_SIZE);

  deserializeJson(json, this->json_settings_string);

  return json["Settings"].size();
}

const char* Settings::getSettingType(const char* key) {
  static char type_buf[16];  // persistent buffer (adjust size if needed)

  DynamicJsonDocument json(JSON_SETTING_SIZE);
  deserializeJson(json, this->json_settings_string);

  for (int i = 0; i < (int)json["Settings"].size(); i++) {
    const char* name = json["Settings"][i]["name"];
    
    if (name && strcmp(name, key) == 0) {
      const char* type = json["Settings"][i]["type"];
      
      if (type) {
        strncpy(type_buf, type, sizeof(type_buf));
        type_buf[sizeof(type_buf) - 1] = '\0';
        return type_buf;
      }
    }
  }

  return "";
}

void Settings::printJsonSettings(String json_string) {
  DynamicJsonDocument json(JSON_SETTING_SIZE);

  deserializeJson(json, json_string);

  Serial.println("Settings\n----------------------------------------------");
  for (int i = 0; i < (int)json["Settings"].size(); i++) {
    String setting_name = json["Settings"][i]["name"].as<String>();
    Serial.println("Name: " + setting_name);
    Serial.println("Type: " + json["Settings"][i]["type"].as<String>());
    if (setting_name == "ClientPW" || setting_name == SAVED_WIFI_KEY_NAME ||
        setting_name == "wu" || setting_name == "wt" || setting_name == WDG_KEY_NAME)
      Serial.println(F("Value: [redacted]\n"));
    else
      Serial.println("Value: " + json["Settings"][i]["value"].as<String>() + "\n");
  }
}

// ---------------------------------------------------------------------------
// createDefaultSettings — sets json_settings_string then rebuilds the cache.
// ---------------------------------------------------------------------------

bool Settings::createDefaultSettings(fs::FS &fs, bool spec, uint8_t index, const char* typeStr, const char* name) {
  File settingsFile = fs.open("/settings.json", FILE_WRITE);

  if (!settingsFile) {
    // Serial.println(F("Failed to create settings file"));
    return false;
  }

  String settings_string;

  if (!spec) {
    DynamicJsonDocument jsonBuffer(JSON_SETTING_SIZE);

    jsonBuffer["Settings"][0]["name"] = "ForcePMKID";
    jsonBuffer["Settings"][0]["type"] = "bool";
    jsonBuffer["Settings"][0]["value"] = false;
    jsonBuffer["Settings"][0]["range"]["min"] = false;
    jsonBuffer["Settings"][0]["range"]["max"] = true;

    jsonBuffer["Settings"][1]["name"] = "ForceProbe";
    jsonBuffer["Settings"][1]["type"] = "bool";
    jsonBuffer["Settings"][1]["value"] = false;
    jsonBuffer["Settings"][1]["range"]["min"] = false;
    jsonBuffer["Settings"][1]["range"]["max"] = true;

    jsonBuffer["Settings"][2]["name"] = "SavePCAP";
    jsonBuffer["Settings"][2]["type"] = "bool";
    jsonBuffer["Settings"][2]["value"] = true;
    jsonBuffer["Settings"][2]["range"]["min"] = false;
    jsonBuffer["Settings"][2]["range"]["max"] = true;

    jsonBuffer["Settings"][3]["name"] = "EnableLED";
    jsonBuffer["Settings"][3]["type"] = "bool";
    jsonBuffer["Settings"][3]["value"] = true;
    jsonBuffer["Settings"][3]["range"]["min"] = false;
    jsonBuffer["Settings"][3]["range"]["max"] = true;

    jsonBuffer["Settings"][4]["name"] = "EPDeauth";
    jsonBuffer["Settings"][4]["type"] = "bool";
    jsonBuffer["Settings"][4]["value"] = false;
    jsonBuffer["Settings"][4]["range"]["min"] = false;
    jsonBuffer["Settings"][4]["range"]["max"] = true;

    jsonBuffer["Settings"][5]["name"] = "ChanHop";
    jsonBuffer["Settings"][5]["type"] = "bool";
    jsonBuffer["Settings"][5]["value"] = false;
    jsonBuffer["Settings"][5]["range"]["min"] = false;
    jsonBuffer["Settings"][5]["range"]["max"] = true;

    jsonBuffer["Settings"][6]["name"] = "ClientSSID";
    jsonBuffer["Settings"][6]["type"] = "String";
    jsonBuffer["Settings"][6]["value"] = "";
    jsonBuffer["Settings"][6]["range"]["min"] = "";
    jsonBuffer["Settings"][6]["range"]["max"] = "";

    jsonBuffer["Settings"][7]["name"] = "ClientPW";
    jsonBuffer["Settings"][7]["type"] = "String";
    jsonBuffer["Settings"][7]["value"] = "";
    jsonBuffer["Settings"][7]["range"]["min"] = "";
    jsonBuffer["Settings"][7]["range"]["max"] = "";

    jsonBuffer["Settings"][8]["name"] = "wu";
    jsonBuffer["Settings"][8]["type"] = "String";
    jsonBuffer["Settings"][8]["value"] = "";
    jsonBuffer["Settings"][8]["range"]["min"] = "";
    jsonBuffer["Settings"][8]["range"]["max"] = "";

    jsonBuffer["Settings"][9]["name"] = "wt";
    jsonBuffer["Settings"][9]["type"] = "String";
    jsonBuffer["Settings"][9]["value"] = "";
    jsonBuffer["Settings"][9]["range"]["min"] = "";
    jsonBuffer["Settings"][9]["range"]["max"] = "";

    jsonBuffer["Settings"][10]["name"] = WDG_KEY_NAME;
    jsonBuffer["Settings"][10]["type"] = "String";
    jsonBuffer["Settings"][10]["value"] = "";
    jsonBuffer["Settings"][10]["range"]["min"] = "";
    jsonBuffer["Settings"][10]["range"]["max"] = "";

    jsonBuffer["Settings"][11]["name"] = SAVED_WIFI_KEY_NAME;
    jsonBuffer["Settings"][11]["type"] = "wifi_list";
    jsonBuffer["Settings"][11].createNestedArray("value");
    jsonBuffer["Settings"][11]["range"]["min"] = 0;
    jsonBuffer["Settings"][11]["range"]["max"] = MAX_SAVED_WIFI_PROFILES;

    jsonBuffer["Settings"][12]["name"] = GEOFENCES_KEY_NAME;
    jsonBuffer["Settings"][12]["type"] = "geofence_list";
    jsonBuffer["Settings"][12].createNestedArray("value");
    jsonBuffer["Settings"][12]["range"]["min"] = 0;
    jsonBuffer["Settings"][12]["range"]["max"] = MAX_GEOFENCES;

    jsonBuffer["Settings"][13]["name"] = "Region";
    jsonBuffer["Settings"][13]["type"] = "String";
    jsonBuffer["Settings"][13]["value"] = "EU";
    jsonBuffer["Settings"][13]["range"]["min"] = "";
    jsonBuffer["Settings"][13]["range"]["max"] = "";

    jsonBuffer["Settings"][14]["name"] = "Cluster";
    jsonBuffer["Settings"][14]["type"] = "bool";
    jsonBuffer["Settings"][14]["value"] = false;
    jsonBuffer["Settings"][14]["range"]["min"] = false;
    jsonBuffer["Settings"][14]["range"]["max"] = true;

    jsonBuffer["Settings"][15]["name"] = "LogNoFix";
    jsonBuffer["Settings"][15]["type"] = "bool";
    jsonBuffer["Settings"][15]["value"] = false;
    jsonBuffer["Settings"][15]["range"]["min"] = false;
    jsonBuffer["Settings"][15]["range"]["max"] = true;

    jsonBuffer["Settings"][16]["name"] = WRD_KEY_NAME;
    jsonBuffer["Settings"][16]["type"] = "String";
    jsonBuffer["Settings"][16]["value"] = "";
    jsonBuffer["Settings"][16]["range"]["min"] = "";
    jsonBuffer["Settings"][16]["range"]["max"] = "";

    jsonBuffer["Settings"][17]["name"] = "Reboot Resume Scan";
    jsonBuffer["Settings"][17]["type"] = "bool";
    jsonBuffer["Settings"][17]["value"] = false;
    jsonBuffer["Settings"][17]["range"]["min"] = false;
    jsonBuffer["Settings"][17]["range"]["max"] = true;

    jsonBuffer["Settings"][18]["name"] = "GPSGrove";
    jsonBuffer["Settings"][18]["type"] = "bool";
    jsonBuffer["Settings"][18]["value"] = false;
    jsonBuffer["Settings"][18]["range"]["min"] = false;
    jsonBuffer["Settings"][18]["range"]["max"] = true;

    jsonBuffer["Settings"][19]["name"] = "TouchCal";
    jsonBuffer["Settings"][19]["type"] = "String";
    jsonBuffer["Settings"][19]["value"] = "";
    jsonBuffer["Settings"][19]["range"]["min"] = "";
    jsonBuffer["Settings"][19]["range"]["max"] = "";

    serializeJson(jsonBuffer, settingsFile);
    serializeJson(jsonBuffer, settings_string);
  } else {
    DynamicJsonDocument json(JSON_SETTING_SIZE);

    if (deserializeJson(json, this->json_settings_string)) {
      settingsFile.close();
      return false;
    }

    if (strcmp(typeStr, "bool") == 0) {
      json["Settings"][index]["name"] = name;
      json["Settings"][index]["type"] = typeStr;
      json["Settings"][index]["value"] = true;
      json["Settings"][index]["range"]["min"] = false;
      json["Settings"][index]["range"]["max"] = true;

      serializeJson(json, settings_string);
      serializeJson(json, settingsFile);
    } else if (strcmp(typeStr, "String") == 0) {
      json["Settings"][index]["name"] = name;
      json["Settings"][index]["type"] = typeStr;
      json["Settings"][index]["value"] = "";
      json["Settings"][index]["range"]["min"] = "";
      json["Settings"][index]["range"]["max"] = "";

      serializeJson(json, settings_string);
      serializeJson(json, settingsFile);
    }
  }

  settingsFile.close();

  this->json_settings_string = settings_string;

  // Rebuild cache from the newly written settings.
  this->_buildCache();

  this->printJsonSettings(settings_string);

  return true;
}

uint8_t Settings::getSavedWifiCount() {
  DynamicJsonDocument json(JSON_SETTING_SIZE);
  if (deserializeJson(json, this->json_settings_string))
    return 0;
  JsonObject setting = findSavedWifiSetting(json);
  if (setting.isNull())
    return 0;
  const size_t count = setting["value"].as<JsonArray>().size();
  return count > MAX_SAVED_WIFI_PROFILES ? MAX_SAVED_WIFI_PROFILES : count;
}

bool Settings::loadSavedWifiCredential(uint8_t index, String& ssid, String& password) {
  ssid = "";
  password = "";
  DynamicJsonDocument json(JSON_SETTING_SIZE);
  if (deserializeJson(json, this->json_settings_string))
    return false;
  JsonObject setting = findSavedWifiSetting(json);
  JsonArray profiles = setting["value"].as<JsonArray>();
  if (setting.isNull() || index >= profiles.size())
    return false;
  ssid = profiles[index]["ssid"].as<String>();
  password = _deobfuscateSecret(profiles[index]["password"].as<String>());
  return ssid.length() > 0;
}

WifiCredentialSaveResult Settings::saveWifiCredential(const String& ssid, const String& password, int8_t replace_index) {
  if (ssid.length() == 0 || ssid.length() > 32 || password.length() > 63)
    return WIFI_CREDENTIAL_ERROR;

  DynamicJsonDocument json(JSON_SETTING_SIZE);
  if (deserializeJson(json, this->json_settings_string))
    return WIFI_CREDENTIAL_ERROR;
  JsonObject setting = ensureSavedWifiSetting(json);
  JsonArray profiles = setting["value"].as<JsonArray>();

  int8_t existing_index = -1;
  for (uint8_t i = 0; i < profiles.size(); i++) {
    if (ssid == profiles[i]["ssid"].as<String>()) {
      existing_index = i;
      break;
    }
  }

  WifiCredentialSaveResult result = WIFI_CREDENTIAL_SAVED;
  int8_t target_index = existing_index;
  if (existing_index >= 0) {
    result = WIFI_CREDENTIAL_UPDATED;
  }
  else if (profiles.size() < MAX_SAVED_WIFI_PROFILES) {
    profiles.createNestedObject();
    target_index = profiles.size() - 1;
  }
  else if (replace_index >= 0 && replace_index < (int8_t)profiles.size()) {
    target_index = replace_index;
  }
  else {
    return WIFI_CREDENTIAL_FULL;
  }

  // Successful/new credentials become the first profile tried. Rotate the
  // small bounded array without retaining a second credential collection.
  for (int8_t i = target_index; i > 0; i--) {
    profiles[i]["ssid"] = profiles[i - 1]["ssid"].as<String>();
    profiles[i]["password"] = profiles[i - 1]["password"].as<String>();
  }
  profiles[0]["ssid"] = ssid;
  profiles[0]["password"] = _obfuscateSecret(password);

  File settings_file = SPIFFS.open("/settings.json", FILE_WRITE);
  if (!settings_file)
    return WIFI_CREDENTIAL_ERROR;
  serializeJson(json, settings_file);
  settings_file.close();
  serializeJson(json, this->json_settings_string);
  return result;
}

bool Settings::removeSavedWifiCredential(uint8_t index) {
  DynamicJsonDocument json(JSON_SETTING_SIZE);
  if (deserializeJson(json, this->json_settings_string))
    return false;
  JsonObject setting = findSavedWifiSetting(json);
  JsonArray profiles = setting["value"].as<JsonArray>();
  if (setting.isNull() || index >= profiles.size())
    return false;
  profiles.remove(index);

  File settings_file = SPIFFS.open("/settings.json", FILE_WRITE);
  if (!settings_file)
    return false;
  serializeJson(json, settings_file);
  settings_file.close();
  serializeJson(json, this->json_settings_string);
  return true;
}

bool Settings::markSavedWifiSuccessful(uint8_t index) {
  // The first profile is already the most recently successful. Avoid an
  // unnecessary settings-file rewrite on every normal connection.
  if (index == 0)
    return getSavedWifiCount() > 0;
  String ssid;
  String password;
  if (!loadSavedWifiCredential(index, ssid, password))
    return false;
  return saveWifiCredential(ssid, password) != WIFI_CREDENTIAL_ERROR;
}

bool Settings::loadGeofence(uint8_t index, GeofenceConfig& geofence) {
  geofence = GeofenceConfig();
  if (index >= MAX_GEOFENCES) return false;
  DynamicJsonDocument json(JSON_SETTING_SIZE);
  if (deserializeJson(json, this->json_settings_string)) return false;
  JsonArray entries = findGeofenceSetting(json)["value"].as<JsonArray>();
  for (JsonObject entry : entries) {
    if ((uint8_t)(entry["slot"] | 255) != index) continue;
    geofence.enabled = entry["enabled"] | false;
    geofence.latitude = entry["lat"] | 0.0;
    geofence.longitude = entry["lon"] | 0.0;
    geofence.radiusMiles = entry["radius_mi"] | 0.1f;
    geofence.name = entry["name"].as<String>();
    return geofence.enabled;
  }
  return false;
}

bool Settings::saveGeofence(uint8_t index, const GeofenceConfig& geofence) {
  if (index >= MAX_GEOFENCES || !geofence.enabled || geofence.name.length() == 0 ||
      geofence.name.length() > GEOFENCE_NAME_MAX || !isfinite(geofence.latitude) ||
      !isfinite(geofence.longitude) || geofence.latitude < -90.0 || geofence.latitude > 90.0 ||
      geofence.longitude < -180.0 || geofence.longitude > 180.0 ||
      geofence.radiusMiles < 0.1f || geofence.radiusMiles > 1.0f) return false;
  DynamicJsonDocument json(JSON_SETTING_SIZE);
  if (deserializeJson(json, this->json_settings_string)) return false;
  JsonArray entries = ensureGeofenceSetting(json)["value"].as<JsonArray>();
  JsonObject target;
  for (JsonObject entry : entries) if ((uint8_t)(entry["slot"] | 255) == index) target = entry;
  if (target.isNull()) target = entries.createNestedObject();
  target["slot"] = index;
  target["enabled"] = true;
  target["name"] = geofence.name;
  target["lat"] = geofence.latitude;
  target["lon"] = geofence.longitude;
  target["radius_mi"] = geofence.radiusMiles;
  return writeSettingsDocument(json, this->json_settings_string);
}

bool Settings::clearGeofence(uint8_t index) {
  if (index >= MAX_GEOFENCES) return false;
  DynamicJsonDocument json(JSON_SETTING_SIZE);
  if (deserializeJson(json, this->json_settings_string)) return false;
  JsonArray entries = ensureGeofenceSetting(json)["value"].as<JsonArray>();
  for (uint8_t i = 0; i < entries.size(); i++) {
    if ((uint8_t)(entries[i]["slot"] | 255) == index) { entries.remove(i); break; }
  }
  return writeSettingsDocument(json, this->json_settings_string);
}
