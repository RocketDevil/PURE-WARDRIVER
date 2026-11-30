#pragma once

#ifndef MenuFunctions_h
#define MenuFunctions_h

#include "configs.h"

#if defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
  #include "Keyboard.h"
#endif

#ifdef HAS_TOUCH
  #include "TouchKeyboard.h"
#endif

#ifdef HAS_SCREEN

#define BATTERY_ANALOG_ON 0

#include "WiFiScan.h"
// Pure Wardrive: ReconMission removed.
#include "TargetListSort.h"
#include "BatteryInterface.h"
#include "SDInterface.h"
#include "settings.h"
#include "MenuInputRepeat.h"
#include "InputLock.h"

#ifdef HAS_BUTTONS
  #include "Switches.h"
  #if (U_BTN >= 0)
    extern Switches u_btn;
  #endif
  #if (D_BTN >= 0)
    extern Switches d_btn;
  #endif
  #if (L_BTN >= 0)
    extern Switches l_btn;
  #endif
  #if (R_BTN >= 0)
    extern Switches r_btn;
  #endif
  #if (C_BTN >= 0)
    extern Switches c_btn;
  #endif
#endif

extern WiFiScan wifi_scan_obj;
// Pure Wardrive: ReconMission removed.
extern SDInterface sd_obj;
// #ifdef HAS_BATTERY
extern BatteryInterface battery_obj;
// #endif
extern Settings settings_obj;

#define FLASH_BUTTON 0

#if BATTERY_ANALOG_ON == 1
#define BATTERY_PIN 13
#define ANALOG_PIN 34
#define CHARGING_PIN 27
#endif

// Icon definitions
#define ATTACKS 0
#define BEACON_SNIFF 1
#define BLUETOOTH 2
#define BLUETOOTH_SNIFF 3
#define DEAUTH_SNIFF 4
#define DRAW 5
#define PACKET_MONITOR 6
#define PROBE_SNIFF 7
#define SCANNERS 8
#define CC_SKIMMERS 9
#define SNIFFERS 10
#define WIFI 11
#define BEACON_SPAM 12
#define RICK_ROLL 13
#define REBOOT 14
#define GENERAL_APPS 15
#define UPDATE 16
#define DEVICE 17
#define DEVICE_INFO 18
#define SD_UPDATE 19
#define WEB_UPDATE 20
#define EAPOL 21
#define STATUS_BAT 22
#define STATUS_SD 23
#define PWNAGOTCHI 24
#define SHUTDOWN 25
#define BEACON_LIST 26
#define GENERATE 27
#define CLEAR_ICO 28
#define KEYBOARD_ICO 29
#define JOIN_WIFI 30
#define LANGUAGE 31
#define STATUS_GPS 32
#define GPS_MENU 33
#define DISABLE_TOUCH 34
#define FLIPPER 35
#define BLANK 36
#define PINESCAN_SNIFF 37 // Use blanks icon
#define MULTISSID_SNIFF 37 // Use blanks icon
#define JOINED 38
#define FORCE 39
#define FUNNY_BEACON 40
#define FLOCK 41
#define BRIGHTNESS 42
#define SETTINGS 43

struct Menu;

// Individual Nodes of a menu

struct MenuNode {
  String name;
  bool command;
  uint8_t color;
  uint8_t icon;
  bool selected;
  std::function<void()> callable;
};

// Full Menus
struct Menu {
  String name;
  LinkedList<MenuNode>* list;
  Menu                * parentMenu;
  uint16_t               selected = 0;
};


class MenuFunctions
{
  private:

    // Pure Wardrive: FoxHunt removed.

    String u_result = "";


    float _graph_scale = 1.0;
    uint32_t initTime = 0;
    uint32_t last_scan_toggle_ms = 0;
    // PURE WARDRIVER: two-tap stop guard — first STOP tap arms (button
    // shows SURE?), second tap within the window ends the scan. 0 = idle.
    uint32_t stop_arm_ms = 0;
    int menu_start_index = 0;
    uint8_t mini_kb_index = 0;
    uint8_t old_gps_sat_count = 0;
    uint8_t max_graph_value = 0;
    Menu* marquee_menu = nullptr;
    uint16_t marquee_selected = 0xFFFF;
    uint16_t marquee_rendered_offset = 0;
    uint16_t marquee_max_offset = 0;
    uint32_t marquee_selected_since = 0;
    MenuInputRepeat menu_up_repeat;
    MenuInputRepeat menu_down_repeat;
    int8_t menu_touch_button = -1;
    // PURE WARDRIVER Fix1: slot of the visible button (key[0..N)) that owns
    // the current touch gesture; -1 = no direct-button gesture. The legacy
    // key[] hit-test was commented out, so buttons were only reachable via
    // the three full-screen zones (tap middle = fire SELECTED item).
    int8_t menu_direct_button = -1;
    // Menu the current press started in + previous pressed state. A menu
    // change in the middle of a press (first wardrive tap brings up the
    // home screen) must not activate a button the user never saw.
    Menu* menu_direct_press_menu = nullptr;
    bool menu_direct_was_pressed = false;
    // PURE WARDRIVER (T-Display key scheme, tester spec): two keys, four
    // gestures. Short click = Next/Prev but only after the double-click
    // window, otherwise the first press of a double click would already
    // have navigated; double click or a600 ms hold = Select (GPIO14) /
    // Back (GPIO0). Index0 = BOOT (GPIO0),1 = SELECT (GPIO14).
    static constexpr uint32_t kKeyHoldMs = 600;
    static constexpr uint32_t kKeyDoubleMs = 300;
    static constexpr int8_t KEY_GESTURE_BACK = -2;
    uint32_t key_down_ms[2] = {0, 0};
    uint32_t key_up_ms[2] = {0, 0};
    bool key_level[2] = {false, false};
    bool key_act_done[2] = {false, false};
    bool key_click_armed[2] = {false, false};
    int8_t keyGesture(uint32_t now, uint8_t idx, bool pressed, bool is_select);

    // Pure Wardrive: FoxHunt removed.

    // Main menu stuff
    Menu mainMenu;
    Menu fullMenu;

    #ifdef HAS_GPS
      Menu gpsMenu;   // H4W9 Added GPS Menu option to Main Menu
    #endif
    Menu deviceMenu;

    // Device menu stuff
    //Menu whichUpdateMenu;
    Menu failedUpdateMenu;
    Menu updateMenu;
    Menu settingsMenu;
    Menu specSettingMenu;
    Menu geofenceMenu;
    Menu geofenceActionMenu;
    #ifdef HAS_MINI_SCREEN
      Menu geofenceRadiusMenu;
      GeofenceConfig pendingGeofence;
      uint8_t pendingGeofenceSlot = 0;
      bool geofenceMenuRefreshPending = false;
    #endif
    uint8_t selectedGeofence = 0;
    //Menu languageMenu;
    Menu sdDeleteMenu;
    LinkedList<SDDirectoryEntry>* sd_browser_entries = nullptr;
    LinkedList<String>* sd_delete_selection = nullptr;
    String sd_browser_path = "/";
    bool sd_browser_release_pending = false;
    bool saved_wifi_release_pending = false;
    void ensureSDDeleteBrowserResources();
    void releaseSDDeleteBrowserResources();

    // Pure Wardrive: pentest menus removed.
    Menu savedWifiMenu;
    Menu miniKbMenu;

    #ifdef HAS_DIRECT_UPLOAD
      Menu fileActionMenu;
    #endif

    //static void lv_tick_handler();

    // Menu icons

    void buildUploadFileMenu();
    void buildHomeMenu();
    // PURE WARDRIVER (D3): neighbour list from the WiFi node link.
    void buildNodesMenu();
    #ifdef HAS_LORA
      // PURE WARDRIVER: LoRa capture status screen (CP-ADV).
      void buildLoraMenu();
    #endif
    void displayHomeMenu();
    void doUpload(const String& filename, uint8_t uploadType, const char* label,
                  Menu* back_to = nullptr);
    // PURE WARDRIVER: shared bulk-upload bodies (all-files / selected-file).
    void uploadBulkFiles(uint8_t uploadType, const char* okLabel, const char* failLabel);
    void uploadSelectedFile(uint8_t uploadType, const char* okLabel, const char* failLabel);
    void setupSDFileList(bool update = false);
    void buildSDFileMenu(bool update = false);
    void buildSavedWifiMenu(bool replace_mode = false);
    void buildGeofenceMenu();
    void buildGeofenceActionMenu(uint8_t slot);
    String geofenceTextInput(const char* title);
    bool editGeofence(uint8_t slot, bool use_current_location);
    #ifdef HAS_MINI_SCREEN
      void beginMiniGeofenceEdit(uint8_t slot, bool use_current_location);
      void buildGeofenceRadiusMenu(uint8_t slot, const GeofenceConfig& fence);
      void deferGeofenceMenuRefresh();
    #endif
    void releaseSavedWifiMenu();
    void buildSDDeleteBrowser(const String& path, bool reset_selection = false);
    void toggleSDDeleteSelection(const String& path);
    bool isSDFileSelected(const String& path) const;
    String parentSDPath(const String& path) const;
    void displayMenuButtons();
    uint16_t getColor(uint16_t color);
    void drawAvgLine(int16_t value);
    void drawMaxLine(int16_t value, uint16_t color);
    void drawMaxLine(uint8_t value, uint16_t color);
    float calculateGraphScale(int16_t value);
    float calculateGraphScale(uint8_t value);
    float graphScaleCheck(const int16_t array[TFT_WIDTH]);
    #ifndef HAS_DUAL_BAND
      float graphScaleCheckSmall(const uint8_t array[MAX_CHANNEL]);
    #else
      float graphScaleCheckSmall(const uint8_t array[DUAL_BAND_CHANNELS]);
    #endif
    void drawGraph(int16_t *values);
    void drawGraphSmall(uint8_t *values);
    void renderGraphUI(uint8_t scan_mode = 0);
    void addNodes(Menu* menu, const char* name, uint8_t color, int place, std::function<void()> callable, bool selected = false);
    void battery(bool initial = false);
    void battery2(bool initial = false);
    const char* callSetting(const char* key);
    void displaySetting(const char* key, Menu* menu, int index);
    void buttonSelected(int b, int x = -1, uint16_t text_offset = 0);
    void buttonNotSelected(int b, int x = -1);
    String menuLabelWindow(const String& name, uint16_t offset = 0);
    uint16_t menuLabelMaxOffset(const String& name);
    void updateMenuMarquee(uint32_t current_time);
    #ifdef HAS_MINI_SCREEN
      void drawMiniMenuButton(int b, int x, bool selected, uint16_t text_offset = 0);
    #endif
    //#if (!defined(HAS_ILI9341) && defined(HAS_BUTTONS))
    #ifdef HAS_MINI_KB
      String miniKeyboard(Menu * targetMenu, bool do_pass = false);
    #endif
    //#endif

    #if defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
      Keyboard_Class M5CardputerKeyboard = Keyboard_Class();
      void updateKeyboard();
      bool isKeyPressed(char c);
    #endif

  public:
    Menu* current_menu;

    #ifdef HAS_GPS
      // GPS Menu
      Menu gpsInfoMenu;
      // PURE WARDRIVER (D3): neighbours from the WiFi node link.
      Menu nodesMenu;
      #ifdef HAS_LORA
        // PURE WARDRIVER: LoRa capture status (CP-ADV).
        Menu loraMenu;
      #endif
    #endif

    Menu infoMenu;

    #ifdef HAS_DIRECT_UPLOAD
      Menu uploadLogsMenu;
    #endif

    //Ticker tick;

    uint16_t x = -1, y = -1;
    boolean pressed = false;

    bool disable_touch;

    // PURE WARDRIVER input lock (tester list D1): swallows touch and key
    // input until the unlock combo - select x3 inside1.5 s. Session only.
    InputLock input_lock;

    String loaded_file = "";

    void setGraphScale(float scale);
    void updateStatusBar();
    void drawLockIcon(int x, int y, int size, uint16_t fg, uint16_t bg);
    void unlockFeedback(uint32_t now_ms);
    void buildButtons(Menu* menu, int starting_index = 0, const char* button_name = nullptr);
    void changeMenu(Menu* menu, bool simple_change = false);
    void drawStatusBar();
    void drawClusterState();
    void drawHomeBattery();
    void displayCurrentMenu(int start_index = 0);
    #ifndef HAS_MINI_SCREEN
      void brightnessMode();
    #endif
    void main(uint32_t currentTime);
    void RunSetup();
    void orientDisplay();
    void showBootChecklist();
    // PURE WARDRIVER: true while home is shown during a running wardrive
    // (taps toggle stats/home, only STOP ends the session).
    bool show_home_during_scan = false;
    // PURE WARDRIVER: true while the home dashboard owns the screen
    // (its top row must not be overpainted, e.g. by live channel info).
    bool homeDashboardActive() { return show_home_during_scan && (current_menu == &mainMenu); }
    // PURE WARDRIVER: auto-dim state (backlight only, logging continues).
    uint32_t last_ui_activity_ms = 0;
    bool screen_dimmed = false;
    // PURE WARDRIVER (tester R2-7): auto-dim timeout in ms;0 = screensaver
    // off. Loaded from the "Screensaver" setting when the settings menu is
    // built, so the dim check stays a plain integer compare.
    uint32_t dim_timeout_ms = 60000;
};


#endif
#endif


