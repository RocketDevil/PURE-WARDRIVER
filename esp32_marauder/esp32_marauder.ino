/* FLASH SETTINGS
Board: LOLIN D32
 Frequency: 80MHz
Partition Scheme: Minimal SPIFFS
https://www.online-utility.org/image/convert/to/XBM
*/

#include "configs.h"

#ifndef HAS_SCREEN
  #define MenuFunctions_h
  #define Display_h
#endif

#include <stdio.h>
#include "esp_ota_ops.h"  // PURE WARDRIVER: running-partition detection

#ifdef HAS_GPS
  #include "GpsInterface.h"
#endif

#include "Assets.h"
#include "WiFiScan.h"
#include "ConfigPortal.h"
#include "BootProfile.h"
#include "ScreenFlip.h"
#include "NodeLink.h"
#include "LoRaCapture.h"    // PURE WARDRIVER: Cap LoRa-1262 (CP-ADV only)
#ifdef HAS_SD
  #include "SDInterface.h"
#endif
#include "Buffer.h"

#ifdef HAS_FLIPPER_LED
  #include "flipperLED.h"
#elif defined(XIAO_ESP32_S3)
  #include "xiaoLED.h"
#elif defined(MARAUDER_M5STICKC) || defined(MARAUDER_M5STICKCP2)
  #include "stickcLED.h"
#elif defined(HAS_NEOPIXEL_LED) || defined(HAS_T_DONGLE_LED)
  #include "LedInterface.h"
#endif

#include "settings.h"
#include "CommandLine.h"
#include "WardriveNode.h"
// Pure Wardrive: ReconMission removed.
#include "lang_var.h"

#ifdef HAS_T_DONGLE_DISPLAY
  #include "TDongleDisplay.h"
#endif

#ifdef HAS_BATTERY
  #include "BatteryInterface.h"
#endif

#ifdef HAS_SCREEN
  #include "Display.h"
  #include "MenuFunctions.h"
#endif

#ifdef HAS_BUTTONS
  #include "Switches.h"
  
  #if (U_BTN >= 0)
    Switches u_btn = Switches(U_BTN, 1000, U_PULL);
  #endif
  #if (D_BTN >= 0)
    Switches d_btn = Switches(D_BTN, 1000, D_PULL);
  #endif
  #if (L_BTN >= 0)
    Switches l_btn = Switches(L_BTN, 1000, L_PULL);
  #endif
  #if (R_BTN >= 0)
    Switches r_btn = Switches(R_BTN, 1000, R_PULL);
  #endif
  #if (C_BTN >= 0)
    Switches c_btn = Switches(C_BTN, 1000, C_PULL);
  #endif

#endif

WiFiScan wifi_scan_obj;
ConfigPortal config_portal;   // PURE WARDRIVER: http://pw.local setup AP
Buffer buffer_obj;
Settings settings_obj;
CommandLine cli_obj;
// Pure Wardrive: ReconMission removed.

#ifdef HAS_T_DONGLE_DISPLAY
  TDongleDisplay t_dongle_display;
#endif

#ifdef HAS_GPS
  GpsInterface gps_obj;
#endif

#ifdef HAS_BATTERY
  BatteryInterface battery_obj;
#endif

#ifdef HAS_SCREEN
  Display display_obj;
  MenuFunctions menu_function_obj;
#endif

#if defined(HAS_SD) && !defined(HAS_C5_SD)
  SDInterface sd_obj;
#endif

#ifdef HAS_FLIPPER_LED
  flipperLED flipper_led;
#elif defined(XIAO_ESP32_S3)
  xiaoLED xiao_led;
#elif defined(MARAUDER_M5STICKC) || defined(MARAUDER_M5STICKCP2)
  stickcLED stickc_led;
#elif defined(HAS_NEOPIXEL_LED) || defined(HAS_T_DONGLE_LED)
  LedInterface led_obj;
#endif

const String PROGMEM version_number = MARAUDER_VERSION;

#ifdef HAS_NEOPIXEL_LED
  Adafruit_NeoPixel strip = Adafruit_NeoPixel(Pixels, PIN, NEO_GRB + NEO_KHZ800);
#endif

uint32_t currentTime  = 0;

// PWM Brightness Control
#ifdef HAS_SCREEN
  #include <Preferences.h>
  #define BL_CHANNEL 0
  #define BL_FREQ 5000
  #define BL_RESOLUTION 8
  const uint8_t BL_LEVELS[] = {26, 51, 77, 102, 128, 153, 179, 204, 230, 255};
  const uint8_t BL_NUM_LEVELS = 10;
  // The Waveshare datasheet asks for <=50% backlight to keep the panel
  // cool (level 4 = 128/255); every other board keeps full brightness.
  #if defined(MARAUDER_WAVESHARE_C6_LCD)
    #define BL_DEFAULT_IDX 4
  #else
    #define BL_DEFAULT_IDX 9
  #endif
  uint8_t bl_level_idx = BL_DEFAULT_IDX; // default brightness
  Preferences bl_prefs;
#endif

// Helper macros for LEDC API compatibility (2.x vs 3.x board package)
#ifdef HAS_SCREEN
  #ifndef HAS_MINI_SCREEN
    #if ESP_ARDUINO_VERSION_MAJOR >= 3
      #define BL_SETUP()       ledcAttach(TFT_BL, BL_FREQ, BL_RESOLUTION)
      #define BL_SET(duty)     ledcWrite(TFT_BL, (duty))
    #else
      #define BL_SETUP()       do { ledcSetup(BL_CHANNEL, BL_FREQ, BL_RESOLUTION); ledcAttachPin(TFT_BL, BL_CHANNEL); } while(0)
      #define BL_SET(duty)     ledcWrite(BL_CHANNEL, (duty))
    #endif
  #endif
#endif

#ifndef HAS_MINI_SCREEN
  void brightnessInit() {
    #ifdef HAS_SCREEN
      BL_SETUP();
      bl_prefs.begin("backlight", false);
      bl_level_idx = bl_prefs.getUChar("level", BL_DEFAULT_IDX);
      if (bl_level_idx >= BL_NUM_LEVELS) bl_level_idx = BL_DEFAULT_IDX;
      BL_SET(BL_LEVELS[bl_level_idx]);
    #endif
  }

  void brightnessCycle() {
    #ifdef HAS_SCREEN
      bl_level_idx = (bl_level_idx + 1) % BL_NUM_LEVELS;
      BL_SET(BL_LEVELS[bl_level_idx]);
      bl_prefs.putUChar("level", bl_level_idx);
      Serial.print(F("[Brightness] Level "));
      Serial.print(bl_level_idx + 1);
      Serial.print(F("/"));
      Serial.print(BL_NUM_LEVELS);
      Serial.print(F(" ("));
      Serial.print(BL_LEVELS[bl_level_idx] * 100 / 255);
      Serial.println(F("%)"));
    #endif
  }

  uint8_t getBrightnessLevel() {
    #ifdef HAS_SCREEN
      return bl_level_idx;
    #else
      return 0;
    #endif
  }

  void brightnessSave(uint8_t level) {
    #ifdef HAS_SCREEN
      if (level >= BL_NUM_LEVELS) level = BL_NUM_LEVELS - 1;
      bl_level_idx = level;
      BL_SET(BL_LEVELS[bl_level_idx]);
      bl_prefs.putUChar("level", bl_level_idx);
    #endif
  }

  void backlightOn() {
    #ifdef HAS_SCREEN
      BL_SET(BL_LEVELS[bl_level_idx]);
    #endif
  }

  void backlightOff() {
    #ifdef HAS_SCREEN
      BL_SET(0);
    #endif
  }
#else
  void backlightOn() {
    #ifdef HAS_SCREEN
      #if defined(MARAUDER_MINI) || defined(MARAUDER_MINI_V3)
        digitalWrite(TFT_BL, LOW);
      #endif
    
      #if !defined(MARAUDER_MINI) && !defined(MARAUDER_MINI_V3)
        digitalWrite(TFT_BL, HIGH);
      #endif
    #endif
  }

  void backlightOff() {
    #ifdef HAS_SCREEN
      #if defined(MARAUDER_MINI) || defined(MARAUDER_MINI_V3)
        digitalWrite(TFT_BL, HIGH);
      #endif
    
      #if !defined(MARAUDER_MINI) && !defined(MARAUDER_MINI_V3)
        digitalWrite(TFT_BL, LOW);
      #endif
    #endif
  }
#endif

#ifdef HAS_C5_SD
  SPIClass sharedSPI(SPI);
  SDInterface sd_obj = SDInterface(&sharedSPI, SD_CS);
#endif

void setup()
{
  randomSeed(esp_random());
  
  #ifndef DEVELOPER
    esp_log_level_set("*", ESP_LOG_NONE);
  #endif
  
  #ifndef HAS_IDF_3
    esp_spiram_init();
  #endif

  Serial.begin(115200);

  #ifdef HAS_ACT_LED
    pinMode(ACT_LED_PIN, OUTPUT);
    delay(100);
    digitalWrite(ACT_LED_PIN, LOW);
  #endif

  // PURE WARDRIVER: bounded wait — on native-USB targets (S3) Serial stays
  // false until a host opens the CDC port; never block boot on a monitor.
  uint32_t serial_wait_start = millis();
  while (!Serial && (millis() - serial_wait_start < 2000))
    delay(10);

  // PURE WARDRIVER: report where we boot from. Standalone 0x0 flashes run
  // the factory app @0x10000; anything else is a firmware-launcher slot,
  // which is detected here but NOT supported yet (see README "Planned").
  const esp_partition_t* running = esp_ota_get_running_partition();
  if (running != nullptr) {
    Serial.print(F("[BOOT] Partition '"));
    Serial.print(running->label);
    Serial.print(F("' @ 0x"));
    Serial.println(running->address, HEX);
    if (running->address != 0x10000)
      Serial.println(F("[BOOT] WARNING: launcher-slot boot is not supported, flash standalone @0x0"));
  }

  // PURE WARDRIVER CP-ADV debug lifelines (S3-only, V8 untouched):
  // USBSerial mirrors boot progress to the USB-Serial-JTAG port (the one
  // ROM logs appear on), and the RGB LED shows setup stages with no
  // display or serial monitor needed. Red = entered setup,
  // yellow = display/menu ready, green = setup done.
  #ifdef MARAUDER_CARDPUTER_ADV
    USBSerial.begin(115200);
    USBSerial.println(F("[BOOT] PURE WARDRIVER " PURE_WARDRIVER_VERSION " CP-ADV"));
    neopixelWrite(21, 24, 0, 0);
  #endif

  #ifdef HAS_C5_SD
    sharedSPI.begin(SD_SCK, SD_MISO, SD_MOSI);
    delay(100);
  #endif

  #if defined(MARAUDER_M5STICKCP2) // Prevent StickCP2 from turning off when disconnect USB cable
    pinMode(POWER_HOLD_PIN, OUTPUT);
    digitalWrite(POWER_HOLD_PIN, HIGH);
  #endif
  
  #ifdef HAS_SCREEN
    pinMode(TFT_BL, OUTPUT);
  #endif
  
  backlightOff();
  #if BATTERY_ANALOG_ON == 1
    pinMode(BATTERY_PIN, OUTPUT);
    pinMode(CHARGING_PIN, INPUT);
  #endif
  
  // Preset SPI CS pins to avoid bus conflicts
  #ifdef HAS_SCREEN
    digitalWrite(TFT_CS, HIGH);
  #endif
  
  #if defined(HAS_SD) && !defined(HAS_C5_SD)
    pinMode(SD_CS, OUTPUT);

    delay(10);
  
    digitalWrite(SD_CS, HIGH);

    delay(10);
  #endif

  //Serial.begin(115200);

  //while(!Serial)
  //  delay(10);

  Serial.println("ESP-IDF version is: " + String(esp_get_idf_version()));

  #ifdef HAS_PSRAM
    if (!psramInit()) {
      Serial.println(F("PSRAM not available"));
    }
  #endif

  #ifdef HAS_SIMPLEX_DISPLAY
    #if defined(HAS_SD)
      // Do some SD stuff
      if(!sd_obj.initSD())
        Serial.println(F("SD Card NOT Supported"));

    #endif
  #endif

  #ifdef HAS_SCREEN
    // PURE WARDRIVER (D2): read the persisted180-degree flip before the
    // first setRotation() inside Display::RunSetup().
    g_screen_mode = loadScreenModePref();
    display_obj.RunSetup();
    display_obj.tft.setTextColor(TFT_WHITE, TFT_BLACK);
  #endif

  // Init PWM brightness AFTER display init (so ledcAttach overrides TFT_eSPI's pinMode)
  #ifndef HAS_MINI_SCREEN
    brightnessInit();
    backlightOff();
  #endif

  #ifdef HAS_SCREEN
    display_obj.drawBootSplash();
  #endif


  backlightOn(); // Need this

  #ifdef HAS_SCREEN
    // Do some stealth mode stuff
    #ifdef HAS_BUTTONS
      if (c_btn.justPressed()) {
        display_obj.headless_mode = true;

        backlightOff();
      }
    #endif
  #endif

  settings_obj.begin();

  const char* type = settings_obj.getSettingType("wu");

  if (type == nullptr || type[0] == '\0') {
    Serial.println(F("Current settings format not supported. Installing new default settings..."));
    settings_obj.createDefaultSettings(SPIFFS);
  }

  buffer_obj = Buffer();

  #ifndef HAS_SIMPLEX_DISPLAY
    #if defined(HAS_SD)
      // Do some SD stuff
      if(!sd_obj.initSD())
        Serial.println(F("SD Card NOT Supported"));

    #endif
  #endif

  // PURE WARDRIVER boot profile (tester spec): MASTER = archivar (SD CSV
  // + direct upload), NODE = sensor (stream only, no local saves). Shown
  // every boot BEFORE MenuFunctions::RunSetup() builds the menu from it;
  // arrows/tap pick instantly,5s of silence keeps the last choice.
  // Stealth boots (center key held during splash -> headless) skip the
  // screen and keep the preference - a no-UI boot must not show a UI.
  g_boot_profile = loadBootProfilePref();
  #if !defined(HAS_SD)
    // No card slot on this board: only the sensor role exists.
    g_boot_profile = PROFILE_NODE;
  #else
    #ifdef HAS_SCREEN
      if (!display_obj.headless_mode) {
        display_obj.tft.fillScreen(TFT_BLACK);
        display_obj.tft.setTextColor(TFT_WHITE);
        display_obj.tft.setTextSize(2);
        display_obj.tft.setCursor(16, 24);
        display_obj.tft.print("SELECT PROFILE");
        display_obj.tft.setTextSize(1);
        display_obj.tft.setTextColor(TFT_CYAN);
        display_obj.tft.setCursor(16, 64);
        display_obj.tft.print("UP / tap top     MASTER");
        display_obj.tft.setCursor(16, 84);
        display_obj.tft.print("DOWN / tap bot   NODE");
        display_obj.tft.setTextColor(TFT_WHITE);
        display_obj.tft.setCursor(16, 112);
        display_obj.tft.print("no key: last choice in 5s");

        uint8_t choice = g_boot_profile;
        bool picked = false;
        const uint32_t pick_t0 = millis();
        while (!picked && (millis() - pick_t0) < 5000) {
          #ifdef HAS_BUTTONS
            #if (U_BTN >= 0)
              if (!picked && u_btn.justPressed()) { choice = PROFILE_MASTER; picked = true; }
            #endif
            #if (D_BTN >= 0)
              if (!picked && d_btn.justPressed()) { choice = PROFILE_NODE; picked = true; }
            #endif
            #if (L_BTN >= 0)
              if (!picked && l_btn.justPressed()) { choice = PROFILE_MASTER; picked = true; }
            #endif
            #if (R_BTN >= 0)
              if (!picked && r_btn.justPressed()) { choice = PROFILE_NODE; picked = true; }
            #endif
          #endif
          if (!picked) {
            #if defined(HAS_TOUCH) || defined(HAS_CAP_TOUCH)
              uint16_t tx = 0, ty = 0;
              if (display_obj.updateTouch(&tx, &ty)) {
                choice = (ty < (uint16_t)(display_obj.tft.height() / 2))
                             ? PROFILE_MASTER
                             : PROFILE_NODE;
                picked = true;
              }
            #endif
          }
          delay(20);
        }
        g_boot_profile = choice;
        if (choice != loadBootProfilePref())
          saveBootProfilePref(choice);
        display_obj.tft.fillScreen(TFT_BLACK);
      }
    #endif

    // Hard lock (tester spec): master without a card cannot archive -
    // switch THIS session to node, keep the preference, count it down.
    if (g_boot_profile == PROFILE_MASTER && !sd_obj.supported) {
      #ifdef HAS_SCREEN
        for (int s = 10; s > 0; --s) {
          display_obj.tft.fillScreen(TFT_BLACK);
          display_obj.tft.setTextColor(TFT_RED);
          display_obj.tft.setTextSize(2);
          display_obj.tft.setCursor(12, 48);
          display_obj.tft.print("NO SD CARD");
          display_obj.tft.setTextColor(TFT_WHITE);
          display_obj.tft.setTextSize(1);
          display_obj.tft.setCursor(12, 88);
          display_obj.tft.print("switching to Node in ");
          display_obj.tft.setTextSize(2);
          display_obj.tft.print(String(s));
          display_obj.tft.print("s");
          delay(1000);
        }
        display_obj.tft.fillScreen(TFT_BLACK);
      #endif
      g_boot_profile = PROFILE_NODE;
      Serial.println(F("[BOOT] no SD card - session profile NODE"));
    }

    // Master boot hint (tester spec): SD save and stream run at the same
    // time, but leading from WardriveGo is the easier path.
    #ifdef HAS_SCREEN
      if (g_boot_profile == PROFILE_MASTER && !display_obj.headless_mode) {
        display_obj.tft.fillScreen(TFT_BLACK);
        display_obj.tft.setTextColor(TFT_CYAN);
        display_obj.tft.setTextSize(1);
        display_obj.tft.setCursor(12, 64);
        display_obj.tft.print("Tip: using WardriveGo as Master");
        display_obj.tft.setCursor(12, 80);
        display_obj.tft.print("is easier.");
        delay(3000);
        display_obj.tft.fillScreen(TFT_BLACK);
      }
    #endif
  #endif  // HAS_SD

  wifi_scan_obj.RunSetup();

  // PURE WARDRIVER: Cap LoRa-1262 - after initSD() so the shared FSPI
  // bus exists; loads /lora.txt (same keys as the Zero) and starts RX
  // when a capture mode is configured.
  #ifdef HAS_LORA
    lora_capture.begin();
  #endif

  // PURE WARDRIVER: API keys + upload WiFi from SD card (if present).
  wifi_scan_obj.loadUploadApiKeys();
  wifi_scan_obj.autoConnectUploadWiFi();

  #ifdef HAS_T_DONGLE_DISPLAY
    t_dongle_display.begin();
  #endif

  // Pure Wardrive: EvilPortal removed.

  #ifdef HAS_BATTERY
    battery_obj.RunSetup();
  #endif

  #ifdef HAS_BATTERY
    battery_obj.battery_level = battery_obj.getBatteryLevel();
  #endif

  // Do some LED stuff
  #ifdef HAS_FLIPPER_LED
    flipper_led.RunSetup();
  #elif defined(XIAO_ESP32_S3)
    xiao_led.RunSetup();
  #elif defined(MARAUDER_M5STICKC)
    stickc_led.RunSetup();
  #elif defined(HAS_NEOPIXEL_LED) || defined(HAS_T_DONGLE_LED)
    led_obj.RunSetup();
  #endif

  #ifdef HAS_GPS
    gps_obj.begin();
  #endif

  #ifdef HAS_SCREEN  
    display_obj.tft.setTextColor(TFT_WHITE, TFT_BLACK);
  #endif

  #ifdef HAS_SCREEN
    #if defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
      display_obj.clearScreen();
    #endif
    menu_function_obj.RunSetup();
  #endif

  /*char ssidBuf[64] = {0};  // or prefill with existing SSID
  if (keyboardInput(ssidBuf, sizeof(ssidBuf), "Enter SSID")) {
    // user pressed OK
    Serial.println(ssidBuf);
  } else {
    Serial.println(F("User exited keyboard"));
  }

  menu_function_obj.changeMenu(menu_function_obj.current_menu);*/

  wifi_scan_obj.StartScan(WIFI_SCAN_OFF);

  #ifdef MARAUDER_CARDPUTER_ADV
    USBSerial.println(F("[BOOT] display/menu ready"));
    neopixelWrite(21, 24, 20, 0);
  #endif

  // PURE WARDRIVER boot hotspot (tester spec): opens together with the
  // startup check, closes on Save or after 120 s with no phone connected.
  // Deliberately OUTSIDE HAS_SCREEN: on a headless node this portal is the
  // only frontend there is. A stealth boot (headless_mode) stays silent -
  // no UI, no AP either.
  bool boot_portal_wanted = loadBootPortalPref();
  #ifdef HAS_SCREEN
    if (display_obj.headless_mode)
      boot_portal_wanted = false;
  #endif
  if (boot_portal_wanted && !config_portal.startBoot())
    Serial.println(F("[PORTAL] boot hotspot failed"));

  #ifdef HAS_SCREEN
    // PURE WARDRIVER boot checklist, then home menu.
    menu_function_obj.showBootChecklist();
  #endif

  cli_obj.RunSetup();

  // PURE WARDRIVER: Cluster node (Wardrive Go link) - NVS load only here,
  // BLE + resume happen in the tick below.
  wardrive_node.begin();

  #ifdef MARAUDER_CARDPUTER_ADV
    USBSerial.println(F("[BOOT] setup done"));
    neopixelWrite(21, 0, 24, 0);
  #endif
}


void loop()
{
  currentTime = millis();
  bool mini = false;

  #ifdef SCREEN_BUFFER
    #ifndef HAS_ILI9341
      mini = true;
    #endif
  #endif

  #if (defined(HAS_ILI9341) && !defined(MARAUDER_CYD_2USB))
    #ifdef HAS_BUTTONS
      // PURE WARDRIVER input lock (D1): the touch on/off hold must not work
      // while locked - it is a menu action like any other.
      if (c_btn.isHeld() && !menu_function_obj.input_lock.locked) {
        if (menu_function_obj.disable_touch)
          menu_function_obj.disable_touch = false;
        else
          menu_function_obj.disable_touch = true;

        menu_function_obj.updateStatusBar();

        while (!c_btn.justReleased())
          delay(1);
      }
    #endif
  #endif

  // Update all of our objects
  cli_obj.main(currentTime);
  wifi_scan_obj.main(currentTime);
  config_portal.poll();   // PURE WARDRIVER: serve the config page while AP is up
  node_link.poll(currentTime); // PURE WARDRIVER: node counters over UDP broadcast
  #ifdef HAS_LORA
    lora_capture.poll(currentTime); // PURE WARDRIVER: drain the LoRa radio
  #endif
  wardrive_node.main(currentTime);
  // Pure Wardrive: ReconMission removed.

  #ifdef HAS_T_DONGLE_DISPLAY
    t_dongle_display.update(currentTime, wifi_scan_obj);
  #endif

  #ifdef HAS_GPS
    gps_obj.main();
  #endif

  // Save buffer to SD and/or serial
  buffer_obj.save();

  #ifdef HAS_BATTERY
    battery_obj.main(currentTime);
  #endif
  if ((wifi_scan_obj.currentScanMode != WIFI_PACKET_MONITOR) ||
      (mini)) {
    #ifdef HAS_SCREEN
      menu_function_obj.main(currentTime);
    #endif
  }
  #ifdef HAS_FLIPPER_LED
    flipper_led.main();
  #elif defined(XIAO_ESP32_S3)
    xiao_led.main();
  #elif defined(MARAUDER_M5STICKC)
    stickc_led.main();
  #elif defined(HAS_T_DONGLE_LED)
    // The LED shares GPIO2/GPIO7 with the display/SD bus. Always make it the
    // final writer so later SPI activity cannot leave it latched white.
    led_obj.refresh();
  #elif defined(HAS_NEOPIXEL_LED)
    led_obj.main(currentTime);
  #endif

  #ifdef HAS_SCREEN
    delay(1);
  #else
    delay(50);
  #endif
}
