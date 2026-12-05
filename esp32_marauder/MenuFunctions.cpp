#include "MenuFunctions.h"
#include "MenuMarquee.h"
#include "CommandLine.h"
#include "OwnedListLifecycle.h"
#include "lang_var.h"
#include "WardriveNode.h"
#include "ConfigPortal.h"   // PURE WARDRIVER: http://wardrive.ui setup AP
#include "BootProfile.h"    // PURE WARDRIVER: master/node menu filtering
#include "ScreenFlip.h"     // PURE WARDRIVER: D2 - persist the180 degree flip
#include "NodeLink.h"       // PURE WARDRIVER: D3 - the neighbour list
#include "LoRaCapture.h"    // PURE WARDRIVER: capture status/config
#include <WiFi.h>           // PURE WARDRIVER: portal address on the home

#ifdef HAS_SCREEN

extern const unsigned char menu_icons[][66];
extern LinkedList<AccessPoint>* access_points;
extern LinkedList<Station>* stations;
extern LinkedList<AirTag>* airtags;
extern LinkedList<Flipper>* flippers;
extern LinkedList<BleDevice>* ble_devices;
extern CommandLine cli_obj;

namespace {
bool parseGeofenceNumber(const String& value, double& parsed) {
  char* end = nullptr;
  parsed = strtod(value.c_str(), &end);
  return end != value.c_str() && *end == '\0' && isfinite(parsed);
}
}

#ifdef HAS_MINI_SCREEN
void MenuFunctions::drawMiniMenuButton(int b, int x, bool selected, uint16_t text_offset) {
  if (!current_menu || !current_menu->list || x < 0 || x >= current_menu->list->size())
    return;

  MenuNode mini_node = current_menu->list->get(x);
  bool is_setting_node = (mini_node.icon == SETTINGS && mini_node.color == TFTLIGHTGREY);
  uint16_t color = is_setting_node ? (mini_node.selected ? TFT_GREEN : TFT_RED) : this->getColor(mini_node.color);
  int16_t button_x = KEY_X - (KEY_W / 2);
  int16_t button_y = (KEY_Y + (b * (KEY_H + KEY_SPACING_Y))) - (KEY_H / 2);

  uint16_t background = selected ? (is_setting_node ? TFT_LIGHTGREY : PW_EMERALD) : PW_PANEL;
  uint16_t text_color = (selected && !is_setting_node) ? PW_BG : color;

  display_obj.tft.setFreeFont(NULL);
  display_obj.tft.setTextSize(1);
  display_obj.tft.setTextWrap(false);
  display_obj.tft.fillRect(button_x, button_y - 4, KEY_W, KEY_H, background);
  display_obj.tft.setTextColor(text_color, background);
  display_obj.tft.setCursor(button_x + BUTTON_PADDING, button_y + (KEY_H / 2) - 8);
  display_obj.tft.print(this->menuLabelWindow(current_menu->list->get(x).name, text_offset));
}
#endif

String MenuFunctions::menuLabelWindow(const String& name, uint16_t offset) {
  const int16_t available_width = max(1, KEY_W - (2 * BUTTON_PADDING));

  #ifdef HAS_MINI_SCREEN
    display_obj.tft.setFreeFont(NULL);
    display_obj.tft.setTextSize(1);
  #else
    display_obj.tft.setFreeFont(MENU_FONT);
    display_obj.tft.setTextSize(KEY_TEXTSIZE);
  #endif

  if (offset >= name.length())
    offset = 0;

  String visible = name.substring(offset);
  while (visible.length() > 1 && display_obj.tft.textWidth(visible) > available_width)
    visible.remove(visible.length() - 1);

  return visible;
}

uint16_t MenuFunctions::menuLabelMaxOffset(const String& name) {
  const int16_t available_width = max(1, KEY_W - (2 * BUTTON_PADDING));
  uint16_t max_offset = 0;

  #ifdef HAS_MINI_SCREEN
    display_obj.tft.setFreeFont(NULL);
    display_obj.tft.setTextSize(1);
  #else
    display_obj.tft.setFreeFont(MENU_FONT);
    display_obj.tft.setTextSize(KEY_TEXTSIZE);
  #endif

  if (display_obj.tft.textWidth(name) > available_width) {
    max_offset = name.length() > 0 ? name.length() - 1 : 0;
    for (uint16_t offset = 1; offset < name.length(); offset++) {
      if (display_obj.tft.textWidth(name.substring(offset)) <= available_width) {
        max_offset = offset;
        break;
      }
    }
  }

  #ifdef HAS_FULL_SCREEN
    display_obj.tft.setFreeFont(NULL);
  #endif

  return max_offset;
}

void MenuFunctions::updateMenuMarquee(uint32_t current_time) {
  const bool menu_visible = (wifi_scan_obj.currentScanMode == WIFI_SCAN_OFF) ||
                            (wifi_scan_obj.currentScanMode == WIFI_CONNECTED) ||
                            (wifi_scan_obj.currentScanMode == OTA_UPDATE);

  if (!menu_visible || !current_menu || !current_menu->list ||
      current_menu->list->size() == 0 || current_menu->selected >= current_menu->list->size()) {
    marquee_menu = nullptr;
    marquee_selected = 0xFFFF;
    marquee_rendered_offset = 0;
    marquee_max_offset = 0;
    return;
  }

  if (marquee_menu != current_menu || marquee_selected != current_menu->selected) {
    marquee_menu = current_menu;
    marquee_selected = current_menu->selected;
    marquee_selected_since = current_time;
    marquee_rendered_offset = 0;
    marquee_max_offset = this->menuLabelMaxOffset(
      current_menu->list->get(current_menu->selected).name
    );
    return;
  }

  const uint16_t next_offset = MenuMarquee::offsetForElapsed(
    current_time - marquee_selected_since,
    marquee_max_offset
  );

  if (next_offset == marquee_rendered_offset)
    return;

  marquee_rendered_offset = next_offset;
  this->buttonSelected(
    current_menu->selected - menu_start_index,
    current_menu->selected,
    marquee_rendered_offset
  );
}

void MenuFunctions::buttonNotSelected(int b, int x) {
  if (x == -1)
    x = b;

  // Ensure b is within valid button index range
  b = (x - menu_start_index) % BUTTON_SCREEN_LIMIT;

  #ifdef HAS_FULL_SCREEN
    // PURE WARDRIVER home uses custom buttons: redraw the dashboard instead.
    if (current_menu == &mainMenu) {
      this->displayHomeMenu();
      return;
    }
  #endif

  #ifdef HAS_MINI_SCREEN
    this->drawMiniMenuButton(b, x, false);
  #endif

  uint16_t color = (current_menu->list->get(x).icon == SETTINGS && current_menu->list->get(x).color == TFTLIGHTGREY) ? (current_menu->list->get(x).selected ? TFT_GREEN : TFT_RED) : this->getColor(current_menu->list->get(x).color);
  uint16_t icon_color = (current_menu->list->get(x).icon == SETTINGS && current_menu->list->get(x).color == TFTLIGHTGREY) ? TFT_LIGHTGREY : color;

  #ifdef HAS_FULL_SCREEN
    display_obj.tft.setFreeFont(MENU_FONT);
    // Zero design (mockup): unselected rows are plain white text on the
    // screen with the item colour kept for the icon - no card, no hairline.
    // Settings rows keep the green/red on-off semantics as their text.
    const bool settings_row = (current_menu->list->get(x).icon == SETTINGS && current_menu->list->get(x).color == TFTLIGHTGREY);
    display_obj.key[b].initButton(&display_obj.tft, KEY_X, KEY_Y + b * (KEY_H + KEY_SPACING_Y), KEY_W, KEY_H,
                                  PW_BG, PW_BG,
                                  settings_row ? color : PW_WHITE,
                                  (char*)"", KEY_TEXTSIZE);
    display_obj.key[b].drawButton(false, this->menuLabelWindow(current_menu->list->get(x).name));
    if ((current_menu->list->get(x).name != text09) && (current_menu->list->get(x).icon != 255))
          display_obj.tft.drawXBitmap(0,
                                      KEY_Y + (b * (KEY_H + KEY_SPACING_Y)) - (ICON_H / 2),
                                      menu_icons[current_menu->list->get(x).icon],
                                      ICON_W,
                                      ICON_H,
                                      PW_BG,
                                      icon_color);
    display_obj.tft.setFreeFont(NULL);
  #endif
}

void MenuFunctions::buttonSelected(int b, int x, uint16_t text_offset) {
  if (x == -1)
    x = b;

  // Ensure b is within valid button index range
  b = (x - menu_start_index) % BUTTON_SCREEN_LIMIT;

  #ifdef HAS_FULL_SCREEN
    // PURE WARDRIVER home uses custom buttons: redraw the dashboard instead.
    if (current_menu == &mainMenu) {
      this->displayHomeMenu();
      return;
    }
  #endif

  uint16_t color = this->getColor(current_menu->list->get(x).color);

  #ifdef HAS_MINI_SCREEN
    this->drawMiniMenuButton(b, x, true, text_offset);
  #endif

  #ifdef HAS_FULL_SCREEN
    display_obj.tft.setFreeFont(MENU_FONT);
    if (current_menu->list->get(x).icon == SETTINGS && current_menu->list->get(x).color == TFTLIGHTGREY) {
      // Settings row: the on/off colour stays the label colour, the cursor
      // is the same emerald outline every other row uses.
      uint16_t setting_color = current_menu->list->get(x).selected ? PW_EMERALD : PW_RED;
      display_obj.key[b].initButton(&display_obj.tft, KEY_X, KEY_Y + b * (KEY_H + KEY_SPACING_Y), KEY_W, KEY_H, PW_EMERALD, PW_PANEL, setting_color, (char*)"", KEY_TEXTSIZE);
      display_obj.key[b].drawButton(false, this->menuLabelWindow(current_menu->list->get(x).name, text_offset));
      display_obj.tft.drawXBitmap(0,
                                      KEY_Y + (b * (KEY_H + KEY_SPACING_Y)) - (ICON_H / 2),
                                      menu_icons[current_menu->list->get(x).icon],
                                      ICON_W,
                                      ICON_H,
                                      PW_PANEL,
                                      PW_GRAY);
    } else {
      // Zero design (mockup): the selected row is an emerald outline on a
      // panel fill with white text - the old emerald fill inverts the whole
      // label and reads worse from the corner of the eye.
      display_obj.key[b].initButton(&display_obj.tft, KEY_X, KEY_Y + b * (KEY_H + KEY_SPACING_Y), KEY_W, KEY_H, PW_EMERALD, PW_PANEL, PW_WHITE, (char*)"", KEY_TEXTSIZE);
      display_obj.key[b].drawButton(false, this->menuLabelWindow(current_menu->list->get(x).name, text_offset));
      if ((current_menu->list->get(x).name != text09) && (current_menu->list->get(x).icon != 255))
            display_obj.tft.drawXBitmap(0,
                                        KEY_Y + (b * (KEY_H + KEY_SPACING_Y)) - (ICON_H / 2),
                                        menu_icons[current_menu->list->get(x).icon],
                                        ICON_W,
                                        ICON_H,
                                        PW_PANEL,
                                        PW_EMERALD);
    }
    display_obj.tft.setFreeFont(NULL);
  #endif
}

void MenuFunctions::displayMenuButtons() {
  // Zone ticks: drawn wherever touch can arrive (the caller in main() is
  // already gated that way since wave T) - a plain HAS_ILI9341 gate here
  // left the T-Display-S3-Touch with zone input but no zone marks.
  #if defined(HAS_ILI9341) || defined(HAS_TOUCH)
    // Draw lines to show each menu button
    for (int i = 0; i < 3; i++) {

      // Draw horizontal line on left
      display_obj.tft.drawLine(0, 
                              TFT_HEIGHT / 3 * (i),
                              (TFT_WIDTH / 12) / 2,
                              TFT_HEIGHT / 3 * (i),
                              TFT_FARTGRAY);

      // Draw horizontal line on right
      display_obj.tft.drawLine(TFT_WIDTH - 1 - ((TFT_WIDTH / 12) / 2), 
                              TFT_HEIGHT / 3 * (i),
                              TFT_WIDTH,
                              TFT_HEIGHT / 3 * (i),
                              TFT_FARTGRAY);

      // Draw vertical line on left
      display_obj.tft.drawLine(0, 
                              (TFT_HEIGHT / 3 * (i)) - ((TFT_WIDTH / 12) / 2),
                              0,
                              (TFT_HEIGHT / 3 * (i)) + ((TFT_WIDTH / 12) / 2),
                              TFT_FARTGRAY);

      // Draw vertical line on right
      display_obj.tft.drawLine(TFT_WIDTH - 1, 
                              (TFT_HEIGHT / 3 * (i)) - ((TFT_WIDTH / 12) / 2),
                              TFT_WIDTH - 1,
                              (TFT_HEIGHT / 3 * (i)) + ((TFT_WIDTH / 12) / 2),
                              TFT_FARTGRAY);
    }
  #endif
}

// PURE WARDRIVER (T-Display key scheme): decode one key into an event.
// Returns UP_BUTTON / DOWN_BUTTON / SELECT_BUTTON, KEY_GESTURE_BACK for
// the double click / hold of BOOT, or -1 when nothing happened yet.
int8_t MenuFunctions::keyGesture(uint32_t now, uint8_t idx, bool pressed,
                                 bool is_select) {
  const int8_t click_ev = is_select ? DOWN_BUTTON : UP_BUTTON;
  const int8_t action_ev = is_select ? SELECT_BUTTON : KEY_GESTURE_BACK;

  if (pressed && !key_level[idx]) {                 // press edge
    // Only while the short click is still pending: once it fired (or a
    // hold took over) a quick second press is a NEW click, not a double.
    if (key_click_armed[idx] && key_up_ms[idx] != 0 &&
        (now - key_up_ms[idx]) <= kKeyDoubleMs) {
      // Second press inside the window: act now and cancel the short
      // click that the first press had armed.
      key_act_done[idx] = true;
      key_click_armed[idx] = false;
      key_down_ms[idx] = now;
      key_level[idx] = true;
      return action_ev;
    }
    key_down_ms[idx] = now;
    key_act_done[idx] = false;
    key_click_armed[idx] = true;
    key_level[idx] = true;
  }

  if (pressed && !key_act_done[idx] &&
      (now - key_down_ms[idx]) >= kKeyHoldMs) {      // hold threshold
    key_act_done[idx] = true;
    key_click_armed[idx] = false;
    return action_ev;
  }

  if (!pressed && key_level[idx]) {                  // release edge
    key_up_ms[idx] = now;
    key_level[idx] = false;
  }

  // Short click only once the double window passed with no second press.
  // Anchored on RELEASE (Bruce kDoublePressIntervalMs): the window and
  // this click then end at the same instant, so a second press can never
  // race a click that already went out.
  if (!pressed && key_click_armed[idx] &&
      (now - key_up_ms[idx]) >= kKeyDoubleMs) {
    key_click_armed[idx] = false;
    return click_ev;
  }
  return -1;
}

// Function to check menu input
void MenuFunctions::main(uint32_t currentTime)
{
  #ifdef HAS_MINI_SCREEN
    if (geofenceMenuRefreshPending) {
      geofenceMenuRefreshPending = false;
      this->buildGeofenceMenu();
    }
  #endif
  #ifdef HAS_SD
    if (sd_browser_release_pending && current_menu != &sdDeleteMenu)
      this->releaseSDDeleteBrowserResources();
  #endif
  if (saved_wifi_release_pending && current_menu != &savedWifiMenu) {
    this->releaseSavedWifiMenu();
    saved_wifi_release_pending = false;
  }

  #if defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
    this->updateKeyboard();
  #endif

  // Some function exited and we need to go back to normal
  if (display_obj.exit_draw) {
    if (wifi_scan_obj.currentScanMode != WIFI_CONNECTED)
      wifi_scan_obj.currentScanMode = WIFI_SCAN_OFF;
    display_obj.exit_draw = false;
    this->orientDisplay();
  }
  if ((wifi_scan_obj.currentScanMode == WIFI_SCAN_OFF) ||
      (wifi_scan_obj.currentScanMode == WIFI_CONNECTED) ||
      (wifi_scan_obj.currentScanMode == OTA_UPDATE) ||
      (wifi_scan_obj.currentScanMode == ESP_UPDATE) ||
      (wifi_scan_obj.currentScanMode == SHOW_INFO) ||
      (wifi_scan_obj.currentScanMode == WIFI_SCAN_GPS_DATA) ||
      (wifi_scan_obj.currentScanMode == GPS_POI) ||
      (wifi_scan_obj.currentScanMode == GPS_TRACKER) ||
      (wifi_scan_obj.currentScanMode == WIFI_SCAN_GPS_NMEA)) {
    if (wifi_scan_obj.orient_display) {
      this->orientDisplay();
      wifi_scan_obj.orient_display = false;
    }
  }

  if (currentTime != 0) {
    if (currentTime - initTime >= BANNER_TIME) {
      this->initTime = millis();
      if ((wifi_scan_obj.currentScanMode != LV_JOIN_WIFI) &&
          (wifi_scan_obj.currentScanMode != LV_ADD_SSID) && (wifi_scan_obj.currentScanMode != WIFI_PACKET_MONITOR)) // GCOVR_EXCL_LINE -- Packet Monitor owns its full hardware display.
        this->updateStatusBar();
      
      // Do channel analyzer stuff
      if ((wifi_scan_obj.currentScanMode == WIFI_SCAN_CHAN_ANALYZER) ||
          (wifi_scan_obj.currentScanMode == BT_SCAN_ANALYZER)){
        #ifdef HAS_SCREEN
          this->setGraphScale(this->graphScaleCheck(wifi_scan_obj._analyzer_values));

          this->drawGraph(wifi_scan_obj._analyzer_values);
        #endif
      }

      if (wifi_scan_obj.currentScanMode == WIFI_SCAN_CHAN_ACT) {
        #ifdef HAS_SCREEN
          this->setGraphScale(this->graphScaleCheckSmall(wifi_scan_obj.channel_activity));

          this->drawGraphSmall(wifi_scan_obj.channel_activity);

        #endif
      }
    }
  }

  this->updateMenuMarquee(currentTime);

  // PURE WARDRIVER: refresh the home dashboard while anything on it can
  // change. Two cadences, because displayHomeMenu() repaints the WHOLE screen:
  //   - a state change (scan stopped/started, GPS fix arrived, cluster link)
  //     redraws after at most 750 ms - that is the case the user notices
  //   - plain counter/battery updates keep the old 3 s rhythm
  //
  // This used to run only while WIFI_SCAN_WAR_DRIVE was active AND stats were
  // suppressed, so the dashboard froze after "stop" - and on boot before the
  // first fix - until the user tapped the screen.
  #ifdef HAS_SCREEN
    if (current_menu == &mainMenu) {
      static uint32_t last_home_refresh = 0;
      static uint32_t last_home_state = 0xFFFFFFFF;   // force the first draw
      const uint32_t state =
          ((uint32_t)wifi_scan_obj.currentScanMode) ^
          ((uint32_t)wardrive_node.linkState() << 3) ^
          (gps_obj.getFixStatus() ? (1u << 5) : 0) ^
          (wifi_scan_obj.suppress_wardrive_stats ? (1u << 6) : 0);
      if (currentTime - last_home_refresh >= 750) {
        if (state != last_home_state ||
            currentTime - last_home_refresh >= 3000) {
          last_home_state = state;
          last_home_refresh = currentTime;
          this->displayHomeMenu();
          this->displayMenuButtons();
        }
      }
    }
  #endif


  boolean pressed = false;
  // PURE WARDRIVER input lock (D1): raw combo activity of this pass - used
  // to wake the backlight while every real event is being swallowed.
  bool lock_activity = false;
  // This is code from bodmer's keypad example
  uint16_t t_x = 0, t_y = 0; // To store the touch coordinates

  // Get the display buffer out of the way
  if ((wifi_scan_obj.currentScanMode != WIFI_SCAN_OFF ) &&
      (wifi_scan_obj.currentScanMode != WIFI_CONNECTED) &&
      (wifi_scan_obj.currentScanMode != WIFI_ATTACK_BEACON_SPAM) &&
      (wifi_scan_obj.currentScanMode != WIFI_ATTACK_AP_SPAM) &&
      (wifi_scan_obj.currentScanMode != WIFI_ATTACK_CSA) &&
      (wifi_scan_obj.currentScanMode != WIFI_ATTACK_QUIET) &&
      (wifi_scan_obj.currentScanMode != WIFI_ATTACK_AUTH) &&
      (wifi_scan_obj.currentScanMode != WIFI_ATTACK_DEAUTH) &&
      (wifi_scan_obj.currentScanMode != WIFI_ATTACK_DEAUTH_MANUAL) &&
      (wifi_scan_obj.currentScanMode != WIFI_ATTACK_DEAUTH_TARGETED) &&
      (wifi_scan_obj.currentScanMode != WIFI_ATTACK_BAD_MSG_TARGETED) &&
      (wifi_scan_obj.currentScanMode != WIFI_ATTACK_BAD_MSG) &&
      (wifi_scan_obj.currentScanMode != WIFI_ATTACK_SLEEP) &&
      (wifi_scan_obj.currentScanMode != WIFI_ATTACK_SLEEP_TARGETED) &&
      (wifi_scan_obj.currentScanMode != WIFI_ATTACK_MIMIC) &&
	  (wifi_scan_obj.currentScanMode != WIFI_ATTACK_FUNNY_BEACON) &&
      (wifi_scan_obj.currentScanMode != WIFI_ATTACK_RICK_ROLL))
    display_obj.displayBuffer();


  int pre_getTouch = millis();

  #if defined(HAS_ILI9341) || defined(HAS_TOUCH)
    if (!this->disable_touch)
      pressed = display_obj.updateTouch(&t_x, &t_y);
    else
      // Touch switched off mid-gesture: drop the direct-button lock so the
      // release handler cannot fire a button while the panel is dead.
      menu_direct_button = -1;
  #endif

  // PURE WARDRIVER input lock (D1): while locked every touch is swallowed
  // except the unlock combo - three taps inside the lock zone (top-right
  // 80x44 px) within a rolling 1.5 s window (InputLock.h). The combo tap
  // also wakes the screen so the unlock is visible.
  #if defined(HAS_ILI9341) || defined(HAS_TOUCH)
    if (this->input_lock.locked) {
      const bool in_zone = pressed &&
                           (t_x >= SCREEN_WIDTH - 80 && t_y <= 44);
      lock_activity = in_zone;
      const bool unlocked = this->input_lock.feedTap(in_zone, currentTime);
      pressed = false;
      menu_touch_button = -1;
      menu_direct_button = -1;
      menu_up_repeat.reset();
      menu_down_repeat.reset();
      if (unlocked)
        this->unlockFeedback(currentTime);
    }
  #endif

  // PURE WARDRIVER Fix1: remember which menu the press started in. Only on
  // the rising edge - a menu change while the finger is still down (first
  // wardrive tap brings up the home screen) keeps the old value, so the
  // button lock below refuses to engage.
  // Same gate as menuButton(): the bookkeeping has to exist wherever touch
  // input can arrive, otherwise the press-menu check below never matches
  // on a HAS_TOUCH board and every tap degrades to the zone behavior.
  #if defined(HAS_ILI9341) || defined(HAS_TOUCH)
    if (pressed && !menu_direct_was_pressed)
      menu_direct_press_menu = current_menu;
    menu_direct_was_pressed = pressed;
  #endif

  // Brightness gesture: hold top or bottom zone 1.5s to enter brightness mode
  #if defined(HAS_ILI9341) || defined(HAS_TOUCH)
    bool touching_menu_control = false;
    if (pressed) {
      for (uint8_t b = BUTTON_ARRAY_LEN; b < BUTTON_ARRAY_LEN + 3; b++) {
        if (display_obj.key[b].contains(t_x, t_y)) {
          touching_menu_control = true;
          break;
        }
      }
    }
    if (pressed && !touching_menu_control &&
        (wifi_scan_obj.currentScanMode == WIFI_SCAN_OFF ||
                    wifi_scan_obj.currentScanMode == WIFI_CONNECTED)) {
      uint16_t zoneUp = TFT_HEIGHT * 25 / 100;
      uint16_t zoneDown = TFT_HEIGHT * 75 / 100;
      if (t_y < zoneUp || t_y >= zoneDown) {
        uint32_t hold_start = millis();
        uint16_t hx, hy;
        bool held = false;
        while (display_obj.updateTouch(&hx, &hy)) {
          if (millis() - hold_start >= 1500) {
            held = true;
            break;
          }
          delay(10);
        }
        if (held) {
          // Wait for release before entering brightness mode
          while (display_obj.updateTouch(&hx, &hy)) delay(10);
          // Fix1: this path consumed the touch on its own - drop any direct
          // button lock so the release handler cannot fire it later.
          menu_direct_button = -1;
          menu_direct_was_pressed = false;
          this->brightnessMode();
          return;
        }
      }
    }
  #endif

  // Pure Wardrive: POI interception removed (Geofences only).

  // This is if there are scans/attacks going on
  #if defined(HAS_ILI9341) || defined(HAS_TOUCH)
    if ((wifi_scan_obj.currentScanMode != WIFI_SCAN_OFF) &&
        (pressed) &&
        (wifi_scan_obj.currentScanMode != WIFI_CONNECTED) &&
        (wifi_scan_obj.currentScanMode != OTA_UPDATE) &&
        (wifi_scan_obj.currentScanMode != ESP_UPDATE) &&
        (wifi_scan_obj.currentScanMode != SHOW_INFO) &&
        (wifi_scan_obj.currentScanMode != WIFI_SCAN_GPS_DATA) &&
        (wifi_scan_obj.currentScanMode != GPS_POI) &&
        (wifi_scan_obj.currentScanMode != GPS_TRACKER) &&
        (wifi_scan_obj.currentScanMode != WIFI_SCAN_GPS_NMEA))
    {
      // PURE WARDRIVER: taps during wardrive toggle stats/home, never stop.
      // Only the STOP button (5s guard) ends a session.
      bool wardrive_active =
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_WAR_DRIVE) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_STATION_WAR_DRIVE) ||
          (wifi_scan_obj.currentScanMode == BT_SCAN_WAR_DRIVE) ||
          (wifi_scan_obj.currentScanMode == BT_SCAN_WAR_DRIVE_CONT);
      if (wardrive_active && !this->show_home_during_scan) {
        this->show_home_during_scan = true;
        wifi_scan_obj.suppress_wardrive_stats = true;
        this->changeMenu(&mainMenu, true);
        x = -1;
        y = -1;
        return;
      }
      if (!wardrive_active) {
      // Stop the current scan
      if ((wifi_scan_obj.currentScanMode == WIFI_SCAN_SAE_COMMIT) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_DETECT_FOLLOW) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_STATION_WAR_DRIVE) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_STATION) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_WAR_DRIVE) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_DISPLAY_AP_INFO) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_EVIL_PORTAL) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_AP_STA) ||
          (wifi_scan_obj.currentScanMode == WIFI_PING_SCAN) ||
          (wifi_scan_obj.currentScanMode == WIFI_ARP_SCAN) ||
          (wifi_scan_obj.currentScanMode == WIFI_PORT_SCAN_ALL) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_SSH) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_TELNET) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_DNS) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_SMTP) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_HTTP) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_HTTPS) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_RDP) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_PWN) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_PINESCAN) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_MULTISSID) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_ESPRESSIF) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_ALL) ||
          (wifi_scan_obj.currentScanMode == WIFI_ATTACK_BEACON_SPAM) ||
          (wifi_scan_obj.currentScanMode == WIFI_ATTACK_AP_SPAM) ||
          (wifi_scan_obj.currentScanMode == WIFI_ATTACK_CSA) ||
          (wifi_scan_obj.currentScanMode == WIFI_ATTACK_QUIET) ||
          (wifi_scan_obj.currentScanMode == WIFI_ATTACK_AUTH) ||
          (wifi_scan_obj.currentScanMode == WIFI_ATTACK_DEAUTH) ||
          (wifi_scan_obj.currentScanMode == WIFI_ATTACK_DEAUTH_MANUAL) ||
          (wifi_scan_obj.currentScanMode == WIFI_ATTACK_DEAUTH_TARGETED) ||
          (wifi_scan_obj.currentScanMode == WIFI_ATTACK_BAD_MSG_TARGETED) ||
          (wifi_scan_obj.currentScanMode == WIFI_ATTACK_BAD_MSG) ||
          (wifi_scan_obj.currentScanMode == WIFI_ATTACK_SLEEP) ||
          (wifi_scan_obj.currentScanMode == WIFI_ATTACK_SLEEP_TARGETED) ||
          (wifi_scan_obj.currentScanMode == WIFI_ATTACK_SAE_COMMIT) ||
          (wifi_scan_obj.currentScanMode == WIFI_ATTACK_MIMIC) ||
		      (wifi_scan_obj.currentScanMode == WIFI_ATTACK_FUNNY_BEACON) ||
          (wifi_scan_obj.currentScanMode == WIFI_ATTACK_RICK_ROLL) ||
          (wifi_scan_obj.currentScanMode == WIFI_ATTACK_BEACON_LIST) ||
          (wifi_scan_obj.currentScanMode == BT_SCAN_ALL) ||
          (wifi_scan_obj.currentScanMode == BT_SCAN_FOX_HUNT) ||
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_SIG_STREN) ||
          (wifi_scan_obj.currentScanMode == BT_ATTACK_FINDMY_LIVE) ||
          (wifi_scan_obj.currentScanMode == BT_SCAN_RAYBAN) ||
          (wifi_scan_obj.currentScanMode == BT_SCAN_AIRTAG) ||
          (wifi_scan_obj.currentScanMode == BT_SCAN_AIRTAG_MON) ||
          (wifi_scan_obj.currentScanMode == BT_SCAN_FLIPPER) ||
          (wifi_scan_obj.currentScanMode == BT_SCAN_SIMPLE) ||
          (wifi_scan_obj.currentScanMode == BT_SCAN_SIMPLE_TWO) ||
          (wifi_scan_obj.currentScanMode == BT_ATTACK_SOUR_APPLE) ||
          (wifi_scan_obj.currentScanMode == BT_ATTACK_APPLE_JUICE) ||
          (wifi_scan_obj.currentScanMode == BT_ATTACK_SWIFTPAIR_SPAM) ||
          (wifi_scan_obj.currentScanMode == BT_ATTACK_SPAM_ALL) ||
          (wifi_scan_obj.currentScanMode == BT_ATTACK_SAMSUNG_SPAM) ||
          (wifi_scan_obj.currentScanMode == BT_ATTACK_GOOGLE_SPAM) ||
          (wifi_scan_obj.currentScanMode == BT_ATTACK_FLIPPER_SPAM) ||
          (wifi_scan_obj.currentScanMode == BT_SPOOF_AIRTAG) ||
          (wifi_scan_obj.currentScanMode == BT_SCAN_WAR_DRIVE) ||
          (wifi_scan_obj.currentScanMode == BT_SCAN_WAR_DRIVE_CONT) ||
          (wifi_scan_obj.currentScanMode == BT_SCAN_SKIMMERS) ||
          (wifi_scan_obj.currentScanMode == BT_SCAN_ANALYZER))
      {
        wifi_scan_obj.StartScan(WIFI_SCAN_OFF);
  
        // If we don't do this, the text and button coordinates will be off
        display_obj.init();
  
        // Take us back to the menu
        changeMenu(current_menu, true);
      }
  
      x = -1;
      y = -1;
  
      return;
      } // end if (!wardrive_active)
    }
  #endif

  #ifdef HAS_BUTTONS

    #if (C_BTN >= 0) && !defined(MARAUDER_CARDPUTER) && !defined(MARAUDER_CARDPUTER_ADV)
      bool c_btn_press = c_btn.justPressed();
    #elif defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
      bool c_btn_press = this->isKeyPressed('(');
    #endif

    // PURE WARDRIVER input lock (D1): while locked the select key feeds the
    // unlock combo (3x within 1.5 s) and is swallowed afterwards - no menu
    // action, no scan stop from a pocket press.
    #if (C_BTN >= 0) || defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
      if (this->input_lock.locked) {
        const bool sel_down = c_btn_press;
        if (sel_down)
          lock_activity = true;
        if (this->input_lock.feedSelect(sel_down, currentTime))
          this->unlockFeedback(currentTime);
        c_btn_press = false;
        // A press swallowed by the lock must not resolve into a click or a
        // hold later - drop the gesture state of both keys.
        for (uint8_t k = 0; k < 2; k++) {
          key_down_ms[k] = 0;
          key_level[k] = false;
          key_act_done[k] = true;
          key_click_armed[k] = false;
        }
      }
    #endif

    #ifndef HAS_ILI9341
    
      if ((c_btn_press) &&
          (wifi_scan_obj.currentScanMode != WIFI_SCAN_OFF) &&
          (wifi_scan_obj.currentScanMode != WIFI_CONNECTED) &&
          (wifi_scan_obj.currentScanMode != OTA_UPDATE) &&
          (wifi_scan_obj.currentScanMode != ESP_UPDATE) &&
          (wifi_scan_obj.currentScanMode != SHOW_INFO) &&
          (wifi_scan_obj.currentScanMode != WIFI_SCAN_GPS_DATA) &&
          (wifi_scan_obj.currentScanMode != GPS_POI) &&
          (wifi_scan_obj.currentScanMode != GPS_TRACKER) &&
          (wifi_scan_obj.currentScanMode != WIFI_SCAN_GPS_NMEA))
      {
        // PURE WARDRIVER pocket-press guard (button boards): keypresses
        // during wardrive toggle stats/home, never stop the session.
        bool wardrive_active_btn =
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_WAR_DRIVE) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_STATION_WAR_DRIVE) ||
            (wifi_scan_obj.currentScanMode == BT_SCAN_WAR_DRIVE) ||
            (wifi_scan_obj.currentScanMode == BT_SCAN_WAR_DRIVE_CONT);
        if (wardrive_active_btn && !this->show_home_during_scan) {
          this->show_home_during_scan = true;
          wifi_scan_obj.suppress_wardrive_stats = true;
          this->changeMenu(&mainMenu, true);
          return;
        }
        if (!wardrive_active_btn) {
        // Stop the current scan
        if ((wifi_scan_obj.currentScanMode == WIFI_SCAN_PROBE) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_SAE_COMMIT) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_DETECT_FOLLOW) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_STATION_WAR_DRIVE) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_RAW_CAPTURE) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_STATION) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_AP) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_WAR_DRIVE) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_DISPLAY_AP_INFO) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_EVIL_PORTAL) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_SIG_STREN) ||
            (wifi_scan_obj.currentScanMode == BT_ATTACK_FINDMY_LIVE) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_AP_STA) ||
            (wifi_scan_obj.currentScanMode == WIFI_PING_SCAN) ||
            (wifi_scan_obj.currentScanMode == WIFI_ARP_SCAN) ||
            (wifi_scan_obj.currentScanMode == WIFI_PORT_SCAN_ALL) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_SSH) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_TELNET) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_DNS) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_SMTP) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_HTTP) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_HTTPS) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_RDP) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_PWN) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_PINESCAN) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_MULTISSID) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_ESPRESSIF) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_ALL) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_DEAUTH) ||
            (wifi_scan_obj.currentScanMode == WIFI_ATTACK_BEACON_SPAM) ||
            (wifi_scan_obj.currentScanMode == WIFI_ATTACK_AP_SPAM) ||
            (wifi_scan_obj.currentScanMode == WIFI_ATTACK_CSA) ||
            (wifi_scan_obj.currentScanMode == WIFI_ATTACK_QUIET) ||
            (wifi_scan_obj.currentScanMode == WIFI_ATTACK_AUTH) ||
            (wifi_scan_obj.currentScanMode == WIFI_ATTACK_DEAUTH) ||
            (wifi_scan_obj.currentScanMode == WIFI_ATTACK_DEAUTH_MANUAL) ||
            (wifi_scan_obj.currentScanMode == WIFI_ATTACK_DEAUTH_TARGETED) ||
            (wifi_scan_obj.currentScanMode == WIFI_ATTACK_BAD_MSG_TARGETED) ||
            (wifi_scan_obj.currentScanMode == WIFI_ATTACK_BAD_MSG) ||
            (wifi_scan_obj.currentScanMode == WIFI_ATTACK_SLEEP) ||
            (wifi_scan_obj.currentScanMode == WIFI_ATTACK_SLEEP_TARGETED) ||
            (wifi_scan_obj.currentScanMode == WIFI_ATTACK_SAE_COMMIT) ||
            (wifi_scan_obj.currentScanMode == WIFI_ATTACK_MIMIC) ||
			      (wifi_scan_obj.currentScanMode == WIFI_ATTACK_FUNNY_BEACON) ||
            (wifi_scan_obj.currentScanMode == WIFI_ATTACK_RICK_ROLL) ||
            (wifi_scan_obj.currentScanMode == WIFI_ATTACK_BEACON_LIST) ||
            (wifi_scan_obj.currentScanMode == BT_SCAN_ALL) ||
            (wifi_scan_obj.currentScanMode == BT_SCAN_FOX_HUNT) ||
            (wifi_scan_obj.currentScanMode == BT_SCAN_RAYBAN) ||
            (wifi_scan_obj.currentScanMode == BT_SCAN_AIRTAG) ||
            (wifi_scan_obj.currentScanMode == BT_SCAN_AIRTAG_MON) ||
            (wifi_scan_obj.currentScanMode == BT_SCAN_FLIPPER) ||
            (wifi_scan_obj.currentScanMode == BT_SCAN_FLOCK) ||
            (wifi_scan_obj.currentScanMode == BT_SCAN_SIMPLE) ||
            (wifi_scan_obj.currentScanMode == BT_SCAN_SIMPLE_TWO) ||
            (wifi_scan_obj.currentScanMode == BT_ATTACK_SOUR_APPLE) ||
            (wifi_scan_obj.currentScanMode == BT_ATTACK_APPLE_JUICE) ||
            (wifi_scan_obj.currentScanMode == BT_ATTACK_SWIFTPAIR_SPAM) ||
            (wifi_scan_obj.currentScanMode == BT_ATTACK_SPAM_ALL) ||
            (wifi_scan_obj.currentScanMode == BT_ATTACK_SAMSUNG_SPAM) ||
            (wifi_scan_obj.currentScanMode == BT_ATTACK_GOOGLE_SPAM) ||
            (wifi_scan_obj.currentScanMode == BT_ATTACK_FLIPPER_SPAM) ||
            (wifi_scan_obj.currentScanMode == BT_SPOOF_AIRTAG) ||
            (wifi_scan_obj.currentScanMode == BT_SCAN_WAR_DRIVE) ||
            (wifi_scan_obj.currentScanMode == BT_SCAN_WAR_DRIVE_CONT) ||
            (wifi_scan_obj.currentScanMode == BT_SCAN_SKIMMERS) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_EAPOL) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_ACTIVE_EAPOL) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_ACTIVE_LIST_EAPOL) ||
            (wifi_scan_obj.currentScanMode == WIFI_PACKET_MONITOR) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_CHAN_ANALYZER) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_CHAN_ACT) ||
            (wifi_scan_obj.currentScanMode == WIFI_SCAN_PACKET_RATE) ||
            (wifi_scan_obj.currentScanMode == BT_SCAN_ANALYZER))
        {
          wifi_scan_obj.StartScan(WIFI_SCAN_OFF);

          // Restore display state without full reinit to avoid screen flash
          #if defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
            display_obj.tft.setRotation(pwRotation());
            display_obj.clearScreen();
          #else
            display_obj.init();
          #endif

          // Take us back to the menu
          changeMenu(current_menu, true);
        }
    
        x = -1;
        y = -1;
    
        return;
        } // end if (!wardrive_active_btn)
      }
    #endif

  #endif


  // PURE WARDRIVER: auto-dim after 60s without input, wake on any input.
  // Backlight only — capture and logging never stop.
  #ifdef HAS_SCREEN
    extern void backlightOn();
    extern void backlightOff();
    bool ui_activity = pressed || lock_activity;
    // Button boards have no touch: their keys must count as activity,
    // otherwise the screen dims once and never wakes again (tester R2-6).
    // Only boards WITHOUT touch need this - on touch boards `pressed`
    // already covers it. Edge flag is read here before the menu code
    // consumes it later in this same pass.
    #if defined(HAS_BUTTONS) && !defined(HAS_ILI9341) && !defined(HAS_TOUCH)
      #if U_BTN >= 0
        if (u_btn.justPressed()) ui_activity = true;
      #endif
      #if C_BTN >= 0
        if (c_btn.justPressed()) ui_activity = true;
      #endif
    #endif
    #if defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
      // PURE WARDRIVER input lock: random typing must not keep the screen
      // alive while locked - only the select key of the unlock combo does.
      if (!M5CardputerKeyboard.keysState().word.empty() &&
          !this->input_lock.locked)
        ui_activity = true;
    #endif
    if (ui_activity) {
      this->last_ui_activity_ms = currentTime;
      if (this->screen_dimmed) {
        this->screen_dimmed = false;
        backlightOn();
      }
    } else if (!this->screen_dimmed && this->dim_timeout_ms > 0 &&
               (currentTime - this->last_ui_activity_ms >= this->dim_timeout_ms)) {
      this->screen_dimmed = true;
      backlightOff();
    }
  #endif


  // Check if any key coordinate boxes contain the touch coordinates
  // This is for when on a menu
  // Make sure to add certain scanning functions here or else
  // menu items will be selected while scans and attacks are running
  #if defined(HAS_ILI9341) || defined(HAS_TOUCH)
    if ((wifi_scan_obj.currentScanMode != WIFI_ATTACK_BEACON_SPAM) &&
        (wifi_scan_obj.currentScanMode != WIFI_ATTACK_AP_SPAM) &&
        (wifi_scan_obj.currentScanMode != WIFI_ATTACK_CSA) &&
        (wifi_scan_obj.currentScanMode != WIFI_ATTACK_QUIET) &&
        (wifi_scan_obj.currentScanMode != WIFI_ATTACK_AUTH) &&
        (wifi_scan_obj.currentScanMode != WIFI_ATTACK_DEAUTH) &&
        (wifi_scan_obj.currentScanMode != WIFI_ATTACK_DEAUTH_MANUAL) &&
        (wifi_scan_obj.currentScanMode != WIFI_ATTACK_DEAUTH_TARGETED) &&
        (wifi_scan_obj.currentScanMode != WIFI_ATTACK_BAD_MSG_TARGETED) &&
        (wifi_scan_obj.currentScanMode != WIFI_ATTACK_BAD_MSG) &&
        (wifi_scan_obj.currentScanMode != WIFI_ATTACK_SLEEP) &&
        (wifi_scan_obj.currentScanMode != WIFI_ATTACK_SLEEP_TARGETED) &&
        (wifi_scan_obj.currentScanMode != WIFI_ATTACK_SAE_COMMIT) &&
        (wifi_scan_obj.currentScanMode != WIFI_ATTACK_MIMIC) &&
        (wifi_scan_obj.currentScanMode != WIFI_SCAN_PACKET_RATE) &&
        (wifi_scan_obj.currentScanMode != WIFI_SCAN_RAW_CAPTURE) &&
        (wifi_scan_obj.currentScanMode != WIFI_SCAN_CHAN_ANALYZER) &&
        (wifi_scan_obj.currentScanMode != WIFI_SCAN_CHAN_ACT) &&
        (wifi_scan_obj.currentScanMode != WIFI_SCAN_SIG_STREN) &&
        (wifi_scan_obj.currentScanMode != WIFI_SCAN_AP) &&
        (wifi_scan_obj.currentScanMode != BT_SCAN_FLOCK) &&
        (wifi_scan_obj.currentScanMode != WIFI_SCAN_PROBE) &&
        (wifi_scan_obj.currentScanMode != WIFI_SCAN_DEAUTH) &&
		    (wifi_scan_obj.currentScanMode != WIFI_ATTACK_FUNNY_BEACON) &&
        (wifi_scan_obj.currentScanMode != WIFI_SCAN_EAPOL) &&
        (wifi_scan_obj.currentScanMode != WIFI_ATTACK_RICK_ROLL))
    {
      // Need this to set all keys to false
      /*for (uint8_t b = 0; b < BUTTON_ARRAY_LEN; b++) {
        if (pressed && display_obj.key[b].contains(t_x, t_y)) {
          display_obj.key[b].press(true);  // tell the button it is pressed
        } else {
          display_obj.key[b].press(false);  // tell the button it is NOT pressed
        }
      }*/

      // PURE WARDRIVER Fix1: a touch that lands on a visible menu button
      // owns the gesture - the three full-screen zones stay quiet and the
      // button fires on release. The target is locked at press time, so a
      // slide cannot retarget it. Only while scanning is off or the home
      // menu is shown; everywhere else the classic zones rule.
      int8_t direct_hit = -1;
      const bool direct_ok =
          (wifi_scan_obj.currentScanMode == WIFI_SCAN_OFF) ||
          (current_menu == &mainMenu);
      if (direct_ok && pressed && current_menu->list != NULL &&
          menu_direct_press_menu == current_menu) {
        const int visible =
            min((int)BUTTON_SCREEN_LIMIT,
                (int)(current_menu->list->size() - this->menu_start_index));
        for (int i = 0; i < visible; i++) {
          if (display_obj.key[i].contains(t_x, t_y)) {
            direct_hit = (int8_t)i;
            break;
          }
        }
      }

      // Quiet while the direct gesture is alive. Evaluated before the
      // release handler clears menu_direct_button so the release frame
      // stays quiet too - otherwise the zone logic would fire a second
      // SELECT from its stale press state.
      const bool direct_zone_quiet =
          menu_direct_button >= 0 || (pressed && direct_hit >= 0);

      if (pressed && direct_hit >= 0) {
        if (menu_direct_button < 0)
          menu_direct_button = direct_hit; // lock target at press
      } else if (!pressed && menu_direct_button >= 0) {
        const int8_t fired = menu_direct_button;
        menu_direct_button = -1;
        const int idx = this->menu_start_index + fired;
        if (direct_ok && display_obj.key[fired].contains(t_x, t_y) &&
            idx >= 0 && idx < (int)current_menu->list->size()) {
          Menu* const menu_before = current_menu;
          const int old_sel = (int)current_menu->selected;
          current_menu->selected = idx;
          current_menu->list->get(idx).callable();
          // Most callables navigate (changeMenu repaints on its own). Only
          // repaint the highlight when we are still on the same menu and
          // page and the selection actually moved.
          if (current_menu == menu_before && old_sel != idx &&
              old_sel >= this->menu_start_index &&
              old_sel < this->menu_start_index + BUTTON_SCREEN_LIMIT) {
            #ifdef HAS_FULL_SCREEN
              if (current_menu == &mainMenu)
                this->displayHomeMenu();
              else
            #endif
              {
                this->buttonNotSelected(old_sel - this->menu_start_index, old_sel);
                this->buttonSelected(idx - this->menu_start_index, idx);
              }
          }
        }
      }

      // Detect up, down, select
      int8_t menu_button;
      const bool menu_navigation_active =
          wifi_scan_obj.currentScanMode == WIFI_SCAN_OFF ||
          wifi_scan_obj.currentScanMode == WIFI_CONNECTED ||
          wifi_scan_obj.currentScanMode == OTA_UPDATE;
      if (direct_zone_quiet) {
        // A direct-button gesture owns this frame: no zone events, and no
        // stale press state left behind for the release detection.
        menu_touch_button = -1;
        menu_up_repeat.reset();
        menu_down_repeat.reset();
        menu_button = -1;
      } else if (menu_navigation_active) {
        const int8_t held_button =
            display_obj.menuButton(&t_x, &t_y, pressed, true);
        const int8_t released_button = menuTouchReleasedButton(
            menu_touch_button, held_button, pressed);
        menu_touch_button = held_button;
        const bool up_event = menu_up_repeat.update(
            held_button == UP_BUTTON, currentTime);
        const bool down_event = menu_down_repeat.update(
            held_button == DOWN_BUTTON, currentTime);
        menu_button = up_event ? UP_BUTTON :
                      down_event ? DOWN_BUTTON :
                      released_button == SELECT_BUTTON ? SELECT_BUTTON : -1;
      } else {
        menu_up_repeat.reset();
        menu_down_repeat.reset();
        menu_touch_button = -1;
        menu_button = display_obj.menuButton(&t_x, &t_y, pressed);
      }

      if (menu_button >= 0) {
        if (menu_button == UP_BUTTON) {
          if ((wifi_scan_obj.currentScanMode == WIFI_SCAN_OFF) ||
              (wifi_scan_obj.currentScanMode == WIFI_CONNECTED) ||
              (wifi_scan_obj.currentScanMode == OTA_UPDATE)) {
            if (current_menu->selected > 0) {
              current_menu->selected--;
              // Page up
              if (current_menu->selected < this->menu_start_index) {
                this->buildButtons(current_menu, current_menu->selected);
                this->displayCurrentMenu(current_menu->selected);
              }
              this->buttonSelected(current_menu->selected - this->menu_start_index, current_menu->selected);
              if (!current_menu->list->get(current_menu->selected + 1).selected || (current_menu->list->get(current_menu->selected + 1).icon == SETTINGS && current_menu->list->get(current_menu->selected + 1).color == TFTLIGHTGREY))
                this->buttonNotSelected(current_menu->selected + 1 - this->menu_start_index, current_menu->selected + 1);
            }
            // Loop to end
            else {
              current_menu->selected = current_menu->list->size() - 1;
              if (current_menu->selected >= BUTTON_SCREEN_LIMIT) {
                this->buildButtons(current_menu, current_menu->selected + 1 - BUTTON_SCREEN_LIMIT);
                this->displayCurrentMenu(current_menu->selected + 1 - BUTTON_SCREEN_LIMIT);
              }
              this->buttonSelected(current_menu->selected, current_menu->selected);
              if (!current_menu->list->get(0).selected || (current_menu->list->get(0).icon == SETTINGS && current_menu->list->get(0).color == TFTLIGHTGREY))
                this->buttonNotSelected(0, this->menu_start_index);
            }
          }
          else if ((wifi_scan_obj.currentScanMode == WIFI_PACKET_MONITOR) ||
                  (wifi_scan_obj.currentScanMode == WIFI_SCAN_EAPOL) ||
                  (wifi_scan_obj.currentScanMode == WIFI_SCAN_CHAN_ANALYZER) ||
                  (wifi_scan_obj.currentScanMode == WIFI_SCAN_PACKET_RATE) ||
                  (wifi_scan_obj.currentScanMode == WIFI_SCAN_RAW_CAPTURE) ||
                  (wifi_scan_obj.currentScanMode == WIFI_SCAN_AP) ||
                  (wifi_scan_obj.currentScanMode == BT_SCAN_FLOCK) ||
                  (wifi_scan_obj.currentScanMode == WIFI_SCAN_PROBE) ||
                  (wifi_scan_obj.currentScanMode == WIFI_SCAN_DEAUTH) ||
                  (wifi_scan_obj.currentScanMode == WIFI_SCAN_SIG_STREN)) {
            #ifndef HAS_DUAL_BAND
              if (wifi_scan_obj.set_channel < 14)
                wifi_scan_obj.changeChannel(wifi_scan_obj.set_channel + 1);
              else
                wifi_scan_obj.changeChannel(1);
            #else
              if (wifi_scan_obj.dual_band_channel_index < DUAL_BAND_CHANNELS - 1)
                wifi_scan_obj.dual_band_channel_index++;
              else
                wifi_scan_obj.dual_band_channel_index = 0;

              wifi_scan_obj.changeChannel(wifi_scan_obj.dual_band_channels[wifi_scan_obj.dual_band_channel_index]);
            #endif
          }
          else if (wifi_scan_obj.currentScanMode == WIFI_SCAN_CHAN_ACT) {
            #ifndef HAS_DUAL_BAND
              if (wifi_scan_obj.activity_page < MAX_CHANNEL / CHAN_PER_PAGE) {
                wifi_scan_obj.activity_page++;
              }
            #else
              if (wifi_scan_obj.activity_page < DUAL_BAND_CHANNELS / CHAN_PER_PAGE) {
                wifi_scan_obj.activity_page++;
              }
            #endif
            // Pure Wardrive: channel analyzer removed.
          }
        }
        if (menu_button == DOWN_BUTTON) {
          if ((wifi_scan_obj.currentScanMode == WIFI_SCAN_OFF) ||
              (wifi_scan_obj.currentScanMode == WIFI_CONNECTED) ||
              (wifi_scan_obj.currentScanMode == OTA_UPDATE)) {
            if (current_menu->selected < current_menu->list->size() - 1) {
              current_menu->selected++;
              // Page down
              if (current_menu->selected - this->menu_start_index >= BUTTON_SCREEN_LIMIT) {
                this->buildButtons(current_menu, current_menu->selected + 1 - BUTTON_SCREEN_LIMIT);
                this->displayCurrentMenu(current_menu->selected + 1 - BUTTON_SCREEN_LIMIT);
              }
              else
                this->buttonSelected(current_menu->selected - this->menu_start_index, current_menu->selected);
              if (!current_menu->list->get(current_menu->selected - 1).selected || (current_menu->list->get(current_menu->selected - 1).icon == SETTINGS && current_menu->list->get(current_menu->selected - 1).color == TFTLIGHTGREY))
                this->buttonNotSelected(current_menu->selected - 1 - this->menu_start_index, current_menu->selected - 1);
            }
            // Loop to beginning
            else {
              if (current_menu->selected >= BUTTON_SCREEN_LIMIT) {
                current_menu->selected = 0;
                this->buildButtons(current_menu);
                this->displayCurrentMenu();
                this->buttonSelected(current_menu->selected);
              }
              else {
                current_menu->selected = 0;
                this->buttonSelected(current_menu->selected);
                if (!current_menu->list->get(current_menu->list->size() - 1).selected || (current_menu->list->get(current_menu->list->size() - 1).icon == SETTINGS && current_menu->list->get(current_menu->list->size() - 1).color == TFTLIGHTGREY))
                  this->buttonNotSelected(current_menu->list->size() - 1);
              }
            }
          }
          else if ((wifi_scan_obj.currentScanMode == WIFI_PACKET_MONITOR) ||
                  (wifi_scan_obj.currentScanMode == WIFI_SCAN_EAPOL) ||
                  (wifi_scan_obj.currentScanMode == WIFI_SCAN_CHAN_ANALYZER) ||
                  (wifi_scan_obj.currentScanMode == WIFI_SCAN_PACKET_RATE) ||
                  (wifi_scan_obj.currentScanMode == WIFI_SCAN_RAW_CAPTURE) ||
                  (wifi_scan_obj.currentScanMode == WIFI_SCAN_AP) ||
                  (wifi_scan_obj.currentScanMode == BT_SCAN_FLOCK) ||
                  (wifi_scan_obj.currentScanMode == WIFI_SCAN_PROBE) ||
                  (wifi_scan_obj.currentScanMode == WIFI_SCAN_DEAUTH) ||
                  (wifi_scan_obj.currentScanMode == WIFI_SCAN_SIG_STREN)) {
            #ifndef HAS_DUAL_BAND
              if (wifi_scan_obj.set_channel > 1)
                wifi_scan_obj.changeChannel(wifi_scan_obj.set_channel - 1);
              else
                wifi_scan_obj.changeChannel(14);
            #else
              if (wifi_scan_obj.dual_band_channel_index > 0)
                wifi_scan_obj.dual_band_channel_index--;
              else
                wifi_scan_obj.dual_band_channel_index = DUAL_BAND_CHANNELS - 1;

              wifi_scan_obj.changeChannel(wifi_scan_obj.dual_band_channels[wifi_scan_obj.dual_band_channel_index]);
            #endif
          }
          else if (wifi_scan_obj.currentScanMode == WIFI_SCAN_CHAN_ACT) {
            #ifndef HAS_DUAL_BAND
              if (wifi_scan_obj.activity_page > 1) {
                wifi_scan_obj.activity_page--;
              }
            #else
              if (wifi_scan_obj.activity_page > 0) {
                wifi_scan_obj.activity_page--;
              }
            #endif
            // Pure Wardrive: channel analyzer removed.
          }
        }
        if(menu_button == SELECT_BUTTON) {
          current_menu->list->get(current_menu->selected).callable();
        }
        else {
          if ((wifi_scan_obj.currentScanMode == WIFI_SCAN_OFF) ||
              (wifi_scan_obj.currentScanMode == WIFI_CONNECTED))
            this->displayMenuButtons();
        }
      }
    }
    else {
      // Touch block inactive (scan/attack running): never carry a direct
      // button lock or zone press state across the gap - it would fire a
      // stale button on the first frame back.
      menu_direct_button = -1;
      menu_touch_button = -1;
      menu_up_repeat.reset();
      menu_down_repeat.reset();
    }
    x = -1;
    y = -1;
  #endif

  // Menu navigation and paging
  #ifdef HAS_BUTTONS
    // Don't do this for touch screens
    #if !(defined(MARAUDER_V6) || defined(MARAUDER_V6_1) || defined(MARAUDER_CYD_MICRO) || defined(MARAUDER_CYD_GUITION) || defined(MARAUDER_CYD_2USB) || defined(MARAUDER_CYD_3_5_INCH))
      #if !defined(MARAUDER_M5STICKC) || defined(MARAUDER_M5STICKCP2)
        #if (U_BTN >= 0 || defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV) || defined(MARAUDER_WAVESHARE_C6_LCD))
          #if (U_BTN >= 0)
            const bool up_just_pressed = u_btn.justPressed() && !this->input_lock.locked;
            const bool up_is_pressed = u_btn.isPressedNow() && !this->input_lock.locked;
          #elif defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
            const bool up_just_pressed = this->isKeyPressed(';') && !this->input_lock.locked;
            const bool up_is_pressed = up_just_pressed;
          #elif defined(MARAUDER_WAVESHARE_C6_LCD)
            // One-key board (Waveshare ESP32-C6-LCD-1.47): there is no up
            // key - the single BOOT key lives in the D/select slot below and
            // decodes to Next / Select. These flags only exist so the block
            // compiles; they never fire.
            const bool up_just_pressed = false;
            const bool up_is_pressed = false;
          #endif
          // PURE WARDRIVER (T-Display key scheme): decode both keys once per
          // loop - every consumer below reads these events instead of the raw
          // press flags. Tester spec: short click = Next/Prev, double click or
          //600 ms hold = Select (GPIO14) / Back (GPIO0). The one-key Waveshare
          // C6-LCD reuses the SELECT slot: Tap = Next, double/hold = Select,
          // Back via wrap to the first menu row.
          #if defined(MARAUDER_TDISPLAY_S3_114) || defined(MARAUDER_TDISPLAY_S3_190) || defined(MARAUDER_TDISPLAY_S3_TOUCH) || defined(MARAUDER_WAVESHARE_C6_LCD)
            const int8_t key_boot_ev = keyGesture(currentTime, 0, up_is_pressed, false);
            const int8_t key_sel_ev = keyGesture(currentTime, 1,
                c_btn.isPressedNow() && !this->input_lock.locked, true);
          #endif
            const bool menu_navigation_active =
                wifi_scan_obj.currentScanMode == WIFI_SCAN_OFF ||
                wifi_scan_obj.currentScanMode == WIFI_CONNECTED ||
                wifi_scan_obj.currentScanMode == OTA_UPDATE;
            #if defined(MARAUDER_TDISPLAY_S3_114) || defined(MARAUDER_TDISPLAY_S3_190) || defined(MARAUDER_TDISPLAY_S3_TOUCH)
              // Prev = short click on BOOT, decoded once above (no hold
              // repeat: a hold is the Back gesture on this board).
              const bool up_event = (key_boot_ev == UP_BUTTON);
            #else
              const bool up_event = menu_navigation_active
                  ? menu_up_repeat.update(up_is_pressed, currentTime)
                  : up_just_pressed;
            #endif
            if (!menu_navigation_active) menu_up_repeat.reset();
            if (up_event) {
              if ((wifi_scan_obj.currentScanMode == WIFI_SCAN_OFF) ||
                  (wifi_scan_obj.currentScanMode == WIFI_CONNECTED) ||
                  (wifi_scan_obj.currentScanMode == OTA_UPDATE)) {
                if (current_menu->selected > 0) {
                  current_menu->selected--;
                  // Page up
                  if (current_menu->selected < this->menu_start_index) {
                    this->buildButtons(current_menu, current_menu->selected);
                    this->displayCurrentMenu(current_menu->selected);
                  }
                  this->buttonSelected(current_menu->selected - this->menu_start_index, current_menu->selected);
                  if (!current_menu->list->get(current_menu->selected + 1).selected || (current_menu->list->get(current_menu->selected + 1).icon == SETTINGS && current_menu->list->get(current_menu->selected + 1).color == TFTLIGHTGREY))
                    this->buttonNotSelected(current_menu->selected + 1 - this->menu_start_index, current_menu->selected + 1);
                }
                // Loop to end
                else {
                  current_menu->selected = current_menu->list->size() - 1;
                  if (current_menu->selected >= BUTTON_SCREEN_LIMIT) {
                    this->buildButtons(current_menu, current_menu->selected + 1 - BUTTON_SCREEN_LIMIT);
                    this->displayCurrentMenu(current_menu->selected + 1 - BUTTON_SCREEN_LIMIT);
                  }
                  this->buttonSelected(current_menu->selected, current_menu->selected);
                  if (!current_menu->list->get(0).selected || (current_menu->list->get(0).icon == SETTINGS && current_menu->list->get(0).color == TFTLIGHTGREY))
                    this->buttonNotSelected(0, this->menu_start_index);
                }
              }
              else if ((wifi_scan_obj.currentScanMode == WIFI_PACKET_MONITOR) ||
                      (wifi_scan_obj.currentScanMode == WIFI_SCAN_EAPOL) ||
                      (wifi_scan_obj.currentScanMode == WIFI_SCAN_CHAN_ANALYZER) ||
                      (wifi_scan_obj.currentScanMode == WIFI_SCAN_PACKET_RATE) ||
                      (wifi_scan_obj.currentScanMode == WIFI_SCAN_RAW_CAPTURE) ||
                      (wifi_scan_obj.currentScanMode == WIFI_SCAN_AP) ||
                      (wifi_scan_obj.currentScanMode == BT_SCAN_FLOCK) ||
                      (wifi_scan_obj.currentScanMode == WIFI_SCAN_PROBE) ||
                      (wifi_scan_obj.currentScanMode == WIFI_SCAN_DEAUTH) ||
                      (wifi_scan_obj.currentScanMode == WIFI_SCAN_SIG_STREN)) {
                #ifndef HAS_DUAL_BAND
                  if (wifi_scan_obj.set_channel < 14)
                    wifi_scan_obj.changeChannel(wifi_scan_obj.set_channel + 1);
                  else
                    wifi_scan_obj.changeChannel(1);
                #else
                  if (wifi_scan_obj.dual_band_channel_index < DUAL_BAND_CHANNELS - 1)
                    wifi_scan_obj.dual_band_channel_index++;
                  else
                    wifi_scan_obj.dual_band_channel_index = 0;

                  wifi_scan_obj.changeChannel(wifi_scan_obj.dual_band_channels[wifi_scan_obj.dual_band_channel_index]);
                #endif
              }
              else if (wifi_scan_obj.currentScanMode == WIFI_SCAN_CHAN_ACT) {
                #ifndef HAS_DUAL_BAND
                  if (wifi_scan_obj.activity_page < MAX_CHANNEL / CHAN_PER_PAGE) {
                    wifi_scan_obj.activity_page++;
                  }
                #else
                  if (wifi_scan_obj.activity_page < DUAL_BAND_CHANNELS / CHAN_PER_PAGE) {
                    wifi_scan_obj.activity_page++;
                  }
                #endif
                // Pure Wardrive: channel analyzer removed.
              }
            }
        #endif
      #endif

      #if (D_BTN >= 0 || defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV) || defined(MARAUDER_TDISPLAY_S3_114) || defined(MARAUDER_TDISPLAY_S3_190) || defined(MARAUDER_TDISPLAY_S3_TOUCH) || defined(MARAUDER_WAVESHARE_C6_LCD))
      #if (D_BTN >= 0)
      const bool down_just_pressed = d_btn.justPressed() && !this->input_lock.locked;
      const bool down_is_pressed = d_btn.isPressedNow() && !this->input_lock.locked;
      #elif defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
      const bool down_just_pressed = this->isKeyPressed('.') && !this->input_lock.locked;
      const bool down_is_pressed = down_just_pressed;
      #elif defined(MARAUDER_TDISPLAY_S3_114) || defined(MARAUDER_TDISPLAY_S3_190) || defined(MARAUDER_TDISPLAY_S3_TOUCH) || defined(MARAUDER_WAVESHARE_C6_LCD)
      // Next = short click on SELECT (GPIO14), decoded together with the
      // other key in the U block above. It is a one-frame pulse, which the
      // repeat helper below turns into exactly one step (a hold is the
      // Select gesture on this board, not a repeat). The one-key Waveshare
      // C6-LCD wires its BOOT key into the same slot (Tap = Next).
      const bool down_just_pressed = (key_sel_ev == DOWN_BUTTON);
      const bool down_is_pressed = down_just_pressed;
      #endif
      const bool down_menu_navigation_active =
          wifi_scan_obj.currentScanMode == WIFI_SCAN_OFF ||
          wifi_scan_obj.currentScanMode == WIFI_CONNECTED ||
          wifi_scan_obj.currentScanMode == OTA_UPDATE;
      const bool down_event = down_menu_navigation_active
          ? menu_down_repeat.update(down_is_pressed, currentTime)
          : down_just_pressed;
      if (!down_menu_navigation_active) menu_down_repeat.reset();
      if (down_event) {
        if ((wifi_scan_obj.currentScanMode == WIFI_SCAN_OFF) ||
            (wifi_scan_obj.currentScanMode == WIFI_CONNECTED) ||
            (wifi_scan_obj.currentScanMode == OTA_UPDATE)) {
          if (current_menu->selected < current_menu->list->size() - 1) {
            current_menu->selected++;
            // Page down
            if (current_menu->selected - this->menu_start_index >= BUTTON_SCREEN_LIMIT) {
              this->buildButtons(current_menu, current_menu->selected + 1 - BUTTON_SCREEN_LIMIT);
              this->displayCurrentMenu(current_menu->selected + 1 - BUTTON_SCREEN_LIMIT);
            }
            else
              this->buttonSelected(current_menu->selected - this->menu_start_index, current_menu->selected);
            if (!current_menu->list->get(current_menu->selected - 1).selected || (current_menu->list->get(current_menu->selected - 1).icon == SETTINGS && current_menu->list->get(current_menu->selected - 1).color == TFTLIGHTGREY))
              this->buttonNotSelected(current_menu->selected - 1 - this->menu_start_index, current_menu->selected - 1);
          }
          // Loop to beginning
          else {
            if (current_menu->selected >= BUTTON_SCREEN_LIMIT) {
              current_menu->selected = 0;
              this->buildButtons(current_menu);
              this->displayCurrentMenu();
              this->buttonSelected(current_menu->selected);
            }
            else {
              current_menu->selected = 0;
              this->buttonSelected(current_menu->selected);
              if (!current_menu->list->get(current_menu->list->size() - 1).selected || (current_menu->list->get(current_menu->list->size() - 1).icon == SETTINGS && current_menu->list->get(current_menu->list->size() - 1).color == TFTLIGHTGREY))
                this->buttonNotSelected(current_menu->list->size() - 1);
            }
          }
        }
        else if ((wifi_scan_obj.currentScanMode == WIFI_PACKET_MONITOR) ||
                (wifi_scan_obj.currentScanMode == WIFI_SCAN_EAPOL) ||
                (wifi_scan_obj.currentScanMode == WIFI_SCAN_CHAN_ANALYZER) ||
                (wifi_scan_obj.currentScanMode == WIFI_SCAN_PACKET_RATE) ||
                (wifi_scan_obj.currentScanMode == WIFI_SCAN_RAW_CAPTURE) ||
                (wifi_scan_obj.currentScanMode == WIFI_SCAN_AP) ||
                (wifi_scan_obj.currentScanMode == BT_SCAN_FLOCK) ||
                (wifi_scan_obj.currentScanMode == WIFI_SCAN_PROBE) ||
                (wifi_scan_obj.currentScanMode == WIFI_SCAN_DEAUTH) ||
                (wifi_scan_obj.currentScanMode == WIFI_SCAN_SIG_STREN)) {
          #ifndef HAS_DUAL_BAND
            if (wifi_scan_obj.set_channel > 1)
              wifi_scan_obj.changeChannel(wifi_scan_obj.set_channel - 1);
            else
              wifi_scan_obj.changeChannel(14);
          #else
            if (wifi_scan_obj.dual_band_channel_index > 0)
              wifi_scan_obj.dual_band_channel_index--;
            else
              wifi_scan_obj.dual_band_channel_index = DUAL_BAND_CHANNELS - 1;

            wifi_scan_obj.changeChannel(wifi_scan_obj.dual_band_channels[wifi_scan_obj.dual_band_channel_index]);
          #endif
        }
        else if (wifi_scan_obj.currentScanMode == WIFI_SCAN_CHAN_ACT) {
          #ifndef HAS_DUAL_BAND
            if (wifi_scan_obj.activity_page > 1) {
              wifi_scan_obj.activity_page--;
            }
          #else
            if (wifi_scan_obj.activity_page > 0) {
              wifi_scan_obj.activity_page--;
            }
          #endif
          // Pure Wardrive: channel analyzer removed.
        }
      }
      #endif

      #if (R_BTN >= 0 || defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV))
      #if (R_BTN >= 0)
      if (r_btn.justPressed() && !this->input_lock.locked) {
      #elif defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
      if (this->isKeyPressed('/') && !this->input_lock.locked) {
      #endif
        if (wifi_scan_obj.currentScanMode == WIFI_SCAN_OFF) {
          #ifndef HAS_DUAL_BAND
            if (wifi_scan_obj.set_channel < 14)
              wifi_scan_obj.changeChannel(wifi_scan_obj.set_channel + 1);
            else
              wifi_scan_obj.changeChannel(1);
          #else
            if (wifi_scan_obj.dual_band_channel_index < DUAL_BAND_CHANNELS - 1)
              wifi_scan_obj.dual_band_channel_index++;
            else
              wifi_scan_obj.dual_band_channel_index = 0;

            wifi_scan_obj.changeChannel(wifi_scan_obj.dual_band_channels[wifi_scan_obj.dual_band_channel_index]);
          #endif
        }
      }
      #endif

      #if (L_BTN >= 0 || defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV))
      #if (L_BTN >= 0)
      if (l_btn.justPressed() && !this->input_lock.locked) {
      #elif defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
      if (this->isKeyPressed(',') && !this->input_lock.locked) {
      #endif
        if (wifi_scan_obj.currentScanMode == WIFI_SCAN_OFF) {
          #ifndef HAS_DUAL_BAND
            if (wifi_scan_obj.set_channel > 1)
              wifi_scan_obj.changeChannel(wifi_scan_obj.set_channel - 1);
            else
              wifi_scan_obj.changeChannel(14);
          #else
            if (wifi_scan_obj.dual_band_channel_index > 0)
              wifi_scan_obj.dual_band_channel_index--;
            else
              wifi_scan_obj.dual_band_channel_index = DUAL_BAND_CHANNELS - 1;

            wifi_scan_obj.changeChannel(wifi_scan_obj.dual_band_channels[wifi_scan_obj.dual_band_channel_index]);
          #endif
        }
      }
      #endif

      #if defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
      if ((this->isKeyPressed('`') || this->isKeyPressed(KEY_BACKSPACE)) &&
          !this->input_lock.locked) {
        if (wifi_scan_obj.currentScanMode == WIFI_SCAN_OFF) {
          if (current_menu->parentMenu != NULL) {
            this->changeMenu(current_menu->parentMenu, true);
          }
        }
      }
      #endif

      #if defined(MARAUDER_TDISPLAY_S3_114) || defined(MARAUDER_TDISPLAY_S3_190) || defined(MARAUDER_TDISPLAY_S3_TOUCH) || defined(MARAUDER_WAVESHARE_C6_LCD)
        // PURE WARDRIVER key scheme (tester spec): SELECT short = Next (the
        // D block above), SELECT double click /600 ms hold = confirm, BOOT
        // double click /600 ms hold = Back into the parent menu. Both keys
        // are already resolved by keyGesture(), the raw press does nothing.
        // One-key Waveshare C6-LCD: BOOT sits in the SELECT slot (Tap = Next,
        // double/hold = confirm); key_boot_ev never fires because the board
        // has no up key - Back is reached by wrapping to the first row.
        if (key_sel_ev == SELECT_BUTTON) {
          current_menu->list->get(current_menu->selected).callable();
        } else if (key_boot_ev == KEY_GESTURE_BACK) {
          if (wifi_scan_obj.currentScanMode == WIFI_SCAN_OFF &&
              current_menu->parentMenu != NULL)
            this->changeMenu(current_menu->parentMenu, true);
        }
      #else
        if(c_btn_press){
          current_menu->list->get(current_menu->selected).callable();
        }
      #endif

    #endif
  #endif
}

#if BATTERY_ANALOG_ON == 1
byte battery_analog_array[10];
byte battery_count = 0;
byte battery_analog_last = 101;
#define BATTERY_CHECK 50
uint16_t battery_analog = 0;
void MenuFunctions::battery(bool initial)
{
  if (BATTERY_ANALOG_ON) {
    uint8_t n = 0;
    byte battery_analog_sample[10];
    byte deviation;
    if (battery_count == BATTERY_CHECK - 5)  digitalWrite(BATTERY_PIN, HIGH);
    else if (battery_count == 5) digitalWrite(BATTERY_PIN, LOW);
    if (battery_count == 0) {
      battery_analog = 0;
      for (n = 9; n > 0; n--)battery_analog_array[n] = battery_analog_array[n - 1];
      for (n = 0; n < 10; n++) {
        battery_analog_sample[n] = map((analogRead(ANALOG_PIN) * 5), 2400, 4200, 0, 100);
        if (battery_analog_sample[n] > 100) battery_analog_sample[n] = 100;
        else if (battery_analog_sample[n] < 0) battery_analog_sample[n] = 0;
        battery_analog += battery_analog_sample[n];
      }
      battery_analog = battery_analog / 10;
      for (n = 0; n < 10; n++) {
        deviation = abs(battery_analog - battery_analog_sample[n]);
        if (deviation >= 10) battery_analog_sample[n] = battery_analog;
      }
      battery_analog = 0;
      for (n = 0; n < 10; n++) battery_analog += battery_analog_sample[n];
      battery_analog = battery_analog / 10;
      battery_analog_array[0] = battery_analog;
      if (battery_analog_array[9] > 0 ) {
        battery_analog = 0;
        for (n = 0; n < 10; n++) battery_analog += battery_analog_array[n];
        battery_analog = battery_analog / 10;
      }
      battery_count ++;
    }
    else if (battery_count < BATTERY_CHECK) battery_count++;
    else if (battery_count >= BATTERY_CHECK) battery_count = 0;

    if (battery_analog_last != battery_analog) {
      battery_analog_last = battery_analog;
      MenuFunctions::battery2();
    }
  }
}
void MenuFunctions::battery2(bool initial)
{
  uint16_t the_color;
  if ( digitalRead(CHARGING_PIN) == 1) the_color = PW_SKY;
  else if (battery_analog < 20) the_color = PW_RED;
  else if (battery_analog < 40)  the_color = TFT_YELLOW;
  else the_color = PW_EMERALD;

  display_obj.tft.setTextColor(the_color, STATUSBAR_COLOR);
  display_obj.tft.fillRect(SB_TOUCH_X, 0, 50, STATUS_BAR_WIDTH, STATUSBAR_COLOR);
  display_obj.tft.drawXBitmap(SB_TOUCH_X,
                              0,
                              menu_icons[STATUS_BAT],
                              16,
                              16,
                              STATUSBAR_COLOR,
                              the_color);
  display_obj.tft.drawString((String) battery_analog + "%", SB_BAT_X, 0, 2);
}
#else
void MenuFunctions::battery(bool initial)
{
  #ifdef HAS_BATTERY
    uint16_t the_color;
    if (battery_obj.i2c_supported || battery_obj.has_adc_battery)
    {
      // Could use int compare maybe idk
      if (((String)battery_obj.battery_level != "25") && ((String)battery_obj.battery_level != "0"))
        the_color = PW_EMERALD;
      else
        the_color = PW_RED;

      if ((battery_obj.battery_level != battery_obj.old_level) || (initial)) {
        battery_obj.old_level = battery_obj.battery_level;
        display_obj.tft.fillRect(204, 0, SCREEN_WIDTH, STATUS_BAR_WIDTH, STATUSBAR_COLOR);
      }

      display_obj.tft.setCursor(0, 1);
      /*if (!this->disable_touch) {
        display_obj.tft.drawXBitmap(SB_TOUCH_X,
                                    0,
                                    menu_icons[STATUS_BAT],
                                    16,
                                    16,
                                    STATUSBAR_COLOR,
                                    the_color);
      }*/
      #if defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
        display_obj.tft.drawString((String)battery_obj.battery_level + "%", SB_BAT_X, 0, 1);
      #else
        display_obj.tft.drawString((String)battery_obj.battery_level + "%", SB_BAT_X, 0, 2);
      #endif
    }
  #endif
}
void MenuFunctions::battery2(bool initial)
{
  MenuFunctions::battery(initial);
}
#endif

void MenuFunctions::updateStatusBar()
{
  // PURE WARDRIVER: home draws its own status row (WARDRIVE/CLUSTER/BAT).
  // The status bar must never paint over the home top line (e.g. live
  // "CH:" covering the cluster state), and battery() must not run here
  // either: it fills a grey rect from x=204 and writes the value in font 2
  // over the home's font-1 "BAT 100%" - the grey block in the corner.
  // The battery cell still has to stay live, so refresh it in home style.
  if (current_menu == &mainMenu) {
    drawHomeBattery();
    return;
  }
  display_obj.tft.setTextSize(1);

  bool status_changed = false;
  
  #if defined(MARAUDER_MINI) || defined(MARAUDER_M5STICKC) || defined(MARAUDER_REV_FEATHER) || defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV) || defined(MARAUDER_MINI_V3)
    display_obj.tft.setFreeFont(NULL);
  #endif

  uint16_t the_color; 

  #ifdef HAS_GPS
    if (this->old_gps_sat_count != gps_obj.getNumSats()) {
      this->old_gps_sat_count = gps_obj.getNumSats();
      display_obj.tft.fillRect(0, 0, SCREEN_WIDTH, STATUS_BAR_WIDTH, STATUSBAR_COLOR);
      status_changed = true;
    }
  #endif

  // GPS Stuff
  #ifdef HAS_GPS
    if (gps_obj.getGpsModuleStatus()) {
      if (gps_obj.getFixStatus())
        the_color = PW_EMERALD;
      else
        the_color = PW_RED;
        
      #ifdef HAS_FULL_SCREEN
        display_obj.tft.drawXBitmap(4,
                                    0,
                                    menu_icons[STATUS_GPS],
                                    16,
                                    16,
                                    STATUSBAR_COLOR,
                                    the_color);
        display_obj.tft.setTextColor(PW_WHITE, STATUSBAR_COLOR, true);

        display_obj.tft.drawString(gps_obj.getNumSatsString(), 22, 0, 2);
      #elif defined(HAS_SCREEN)
        display_obj.tft.setTextColor(the_color, STATUSBAR_COLOR, true);
        display_obj.tft.drawString("GPS", 0, 0, 1);
      #endif
    }
  #endif

  display_obj.tft.setTextColor(PW_WHITE, STATUSBAR_COLOR, true);

  // WiFi Channel Stuff
  uint8_t primaryChannel;
  wifi_second_chan_t secondChannel;
  esp_err_t err = esp_wifi_get_channel(&primaryChannel, &secondChannel);

  uint8_t current_channel = wifi_scan_obj.set_channel;

  if (err == ESP_OK)
    current_channel = primaryChannel;

  if ((current_channel != wifi_scan_obj.old_channel) || (status_changed)) {
    wifi_scan_obj.old_channel = current_channel;
    #if defined(MARAUDER_MINI) || defined(MARAUDER_M5STICKC) || defined(MARAUDER_REV_FEATHER) || defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV) || defined(MARAUDER_MINI_V3)
      display_obj.tft.fillRect(TFT_WIDTH/4, 0, CHAR_WIDTH * 6, STATUS_BAR_WIDTH, STATUSBAR_COLOR);
    #elif defined(HAS_DUAL_BAND)
      display_obj.tft.fillRect(50, 0, (CHAR_WIDTH / 2) * 8, STATUS_BAR_WIDTH, STATUSBAR_COLOR);
    #else
      display_obj.tft.fillRect(50, 0, (CHAR_WIDTH / 2) * 7, STATUS_BAR_WIDTH, STATUSBAR_COLOR);
    #endif
    #ifdef HAS_FULL_SCREEN
      display_obj.tft.drawString("CH: " + (String)wifi_scan_obj.old_channel, 50, 0, 2);
    #endif

    #ifdef HAS_MINI_SCREEN
      display_obj.tft.drawString("CH:" + (String)wifi_scan_obj.old_channel, TFT_WIDTH/4, 0, 1);
    #endif
  }

  // RAM Stuff
  wifi_scan_obj.free_ram = String(esp_get_free_heap_size());
  if ((wifi_scan_obj.free_ram != wifi_scan_obj.old_free_ram) || (status_changed)) {
    wifi_scan_obj.old_free_ram = wifi_scan_obj.free_ram;
    //display_obj.tft.fillRect(SB_MEM_X, 0, 60, STATUS_BAR_WIDTH, STATUSBAR_COLOR);
    #ifdef HAS_FULL_SCREEN
    #ifndef HAS_PSRAM
      display_obj.tft.drawString("D:" + String(getDRAMUsagePercent()) + "%", SB_MEM_X, 0, 2);
    #else
      display_obj.tft.drawString("D:" + String(getDRAMUsagePercent()) + "%", SB_MEM_X, 0, 1);
      display_obj.tft.drawString("P:" + String(getPSRAMUsagePercent()) + "%", SB_MEM_X, 8, 1);
    #endif
  #endif

  #ifdef HAS_MINI_SCREEN
    display_obj.tft.drawString(String(getDRAMUsagePercent()) + "%", TFT_WIDTH/1.75, 0, 1);
  #endif
  }

  // Draw battery info
  MenuFunctions::battery(false);
  display_obj.tft.fillRect(186, 0, 16, STATUS_BAR_WIDTH, STATUSBAR_COLOR);

  // Disable touch stuff (wave U: every touch board shows the off state)
  #if defined(HAS_ILI9341) || defined(HAS_TOUCH)
    #ifdef HAS_BUTTONS
      if (this->disable_touch) {
        display_obj.tft.setCursor(0, 1);
        display_obj.tft.drawXBitmap(SB_TOUCH_X,
                                    0,
                                    menu_icons[DISABLE_TOUCH],
                                    16,
                                    16,
                                    STATUSBAR_COLOR,
                                    PW_RED);
      }
      else {
        display_obj.tft.setCursor(0, 1);
        display_obj.tft.drawXBitmap(SB_TOUCH_X,
                                    0,
                                    menu_icons[DISABLE_TOUCH],
                                    16,
                                    16,
                                    STATUSBAR_COLOR,
                                    PW_GRAY);
      }
    #endif
  #endif

  // Draw SD info
  #ifdef HAS_SD
    if (sd_obj.supported)
      the_color = PW_EMERALD;
    else
      the_color = PW_RED;

    #ifdef HAS_FULL_SCREEN
      display_obj.tft.drawXBitmap(SB_SD_X,
                                  0,
                                  menu_icons[STATUS_SD],
                                  16,
                                  16,
                                  STATUSBAR_COLOR,
                                  the_color);
    #endif
  #endif

  #ifdef HAS_MINI_SCREEN
    display_obj.tft.setTextColor(the_color, STATUSBAR_COLOR, true);
    display_obj.tft.drawString("SD", TFT_WIDTH - 12, 0, 1);
  #endif

  // WiFi connection status stuff
  if (wifi_scan_obj.wifi_connected) {
    #ifdef HAS_FULL_SCREEN
      display_obj.tft.drawXBitmap(SB_WIFI_X,
                                  0,
                                  menu_icons[JOINED],
                                  16,
                                  16,
                                  STATUSBAR_COLOR,
                                  PW_EMERALD);
    #endif
  } else {
    #ifdef HAS_FULL_SCREEN
      display_obj.tft.drawXBitmap(SB_WIFI_X,
                                  0,
                                  menu_icons[JOINED],
                                  16,
                                  16,
                                  STATUSBAR_COLOR,
                                  PW_GRAY);
    #endif
  }

  // PURE WARDRIVER: Force-PMKID skull removed (attack switches don't
  // exist anymore; the skull now lives on as watermark, see
  // Display::drawSkullWatermark).

  // PURE WARDRIVER: cluster state - only while the feature is on.
  this->drawClusterState();

  // PURE WARDRIVER input lock (D1): padlock in the status row. The cell is
  // the touch-icon slot (SB_TOUCH_X) and is repainted every pass, so the
  // indicator disappears again the moment the lock opens.
  #ifdef HAS_SCREEN
    display_obj.tft.fillRect(SB_TOUCH_X, 0, 26, STATUS_BAR_WIDTH,
                             STATUSBAR_COLOR);
    #if (defined(HAS_ILI9341) || defined(HAS_TOUCH)) && defined(HAS_BUTTONS)
      // the touch on/off icon lives in the same cell - repaint it
      display_obj.tft.drawXBitmap(SB_TOUCH_X,
                                  0,
                                  menu_icons[DISABLE_TOUCH],
                                  16,
                                  16,
                                  STATUSBAR_COLOR,
                                  this->disable_touch ? PW_RED : PW_GRAY);
    #endif
    if (this->input_lock.locked) {
      #ifdef HAS_MINI_SCREEN
        // the mini status row is only 8 px tall - text, not the 16 px icon
        display_obj.tft.setTextColor(PW_RED, STATUSBAR_COLOR, true);
        display_obj.tft.drawString("LOCK", SB_TOUCH_X, 0, 1);
      #else
        this->drawLockIcon(SB_TOUCH_X, 0, STATUS_BAR_WIDTH, PW_RED, STATUSBAR_COLOR);
      #endif
    }
  #endif
}

// PURE WARDRIVER: cluster state in the status row. The text takes the memory
// readout slot - on every panel we ship that is the only free stretch of the
// row. "CLUSTER" is 42 px wide at font 1 (TFT_eSPI font 1 is 6 px per
// character), so on the 240 px V8/CYD panel it runs from 100 to 142 while the
// WiFi icon sits at 154; the Force skull at 138 is gone, so nothing is in the
// way. On the Cardputer ADV (240x135, one 8 px line) the same slot is the DRAM
// readout at TFT_WIDTH/1.75 = 77, ending at 119 with the "SD" label at 123.
// While the feature is on the readout steps aside, switching it off brings the
// readout back with the next redraw of the status row. Panels too narrow to
// fit the text draw nothing at all rather than overlapping their icons.
void MenuFunctions::drawClusterState()
{
#if defined(HAS_FULL_SCREEN) || defined(HAS_MINI_SCREEN)
  if (!wardrive_node.isEnabled()) return;

  // PURE WARDRIVER: green while an app is linked, yellow while the node is
  // only advertising. (The row shows the state of the one node we have.)
  uint16_t color;
  if (wardrive_node.linkState() == WardriveNode::WD_LINKED)
    color = PW_EMERALD;
  else
    color = TFT_YELLOW;

  const uint16_t text_w = 7 * 6;    // "CLUSTER" at font 1
  uint16_t x, y, clear_h, limit;

  #if defined(HAS_MINI_SCREEN)
    // Compact row (Cardputer ADV): a single 8 px line, DRAM readout slot.
    x = (uint16_t)(TFT_WIDTH / 1.75);
    y = 0;
    clear_h = STATUS_BAR_WIDTH;
    limit = (uint16_t)(TFT_WIDTH - 12);        // "SD" label sits there
  #elif defined(HAS_PSRAM)
    // Second line of the row: the PSRAM readout lives there.
    x = SB_MEM_X;
    y = STATUS_BAR_WIDTH - 8;
    clear_h = 8;
    limit = SB_WIFI_X;
  #else
    // Full screen without PSRAM: the DRAM readout spans both lines at font 2.
    x = SB_MEM_X;
    y = 0;
    clear_h = STATUS_BAR_WIDTH;
    limit = SB_WIFI_X;
  #endif

  if (x + text_w + 2 > limit) return;          // no room: draw nothing

  display_obj.tft.fillRect(x, y, text_w, clear_h, STATUSBAR_COLOR);
  display_obj.tft.setTextSize(1);
  display_obj.tft.setTextColor(color, STATUSBAR_COLOR, true);
  display_obj.tft.drawString("CLUSTER", x, y, 1);
  display_obj.tft.setTextColor(PW_WHITE, STATUSBAR_COLOR, true);
#endif
}

void MenuFunctions::drawStatusBar()
{
  display_obj.tft.setTextSize(1);
  #ifdef HAS_MINI_SCREEN
    display_obj.tft.setFreeFont(NULL);
  #endif
  display_obj.tft.fillRect(0, 0, SCREEN_WIDTH, STATUS_BAR_WIDTH, STATUSBAR_COLOR);
  display_obj.tft.setTextColor(PW_WHITE, STATUSBAR_COLOR);

  uint16_t the_color;

  // GPS Stuff
  #ifdef HAS_GPS
    if (gps_obj.getGpsModuleStatus()) {
      if (gps_obj.getFixStatus())
        the_color = PW_EMERALD;
      else
        the_color = PW_RED;
        
      #ifdef HAS_FULL_SCREEN
        display_obj.tft.drawXBitmap(4,
                                    0,
                                    menu_icons[STATUS_GPS],
                                    16,
                                    16,
                                    STATUSBAR_COLOR,
                                    the_color);
        display_obj.tft.setTextColor(PW_WHITE, STATUSBAR_COLOR);

        display_obj.tft.drawString(gps_obj.getNumSatsString(), 22, 0, 2);
      #endif
    }
  #endif

  display_obj.tft.setTextColor(PW_WHITE, STATUSBAR_COLOR);


  // WiFi Channel Stuff
  uint8_t primaryChannel;
  wifi_second_chan_t secondChannel;
  esp_err_t err = esp_wifi_get_channel(&primaryChannel, &secondChannel);

  if (err == ESP_OK)
    wifi_scan_obj.old_channel = primaryChannel;
  else
    wifi_scan_obj.old_channel = wifi_scan_obj.set_channel;

  #ifdef HAS_MINI_SCREEN
    display_obj.tft.fillRect(43, 0, TFT_WIDTH * 0.21, STATUS_BAR_WIDTH, STATUSBAR_COLOR);
  #else
    display_obj.tft.fillRect(50, 0, TFT_WIDTH * 0.21, STATUS_BAR_WIDTH, STATUSBAR_COLOR);
  #endif
  #ifdef HAS_FULL_SCREEN
    display_obj.tft.drawString("CH: " + (String)wifi_scan_obj.old_channel, 50, 0, 2);
  #endif

  #ifdef HAS_MINI_SCREEN
    display_obj.tft.drawString("CH:" + (String)wifi_scan_obj.old_channel, TFT_WIDTH/4, 0, 1);
  #endif

  // RAM Stuff
  wifi_scan_obj.free_ram = String(esp_get_free_heap_size());
  wifi_scan_obj.old_free_ram = wifi_scan_obj.free_ram;
  display_obj.tft.fillRect(100, 0, 60, STATUS_BAR_WIDTH, STATUSBAR_COLOR);
  #ifdef HAS_FULL_SCREEN
    #ifndef HAS_PSRAM
      display_obj.tft.drawString("D:" + String(getDRAMUsagePercent()) + "%", SB_MEM_X, 0, 2);
    #else
      display_obj.tft.drawString("D:" + String(getDRAMUsagePercent()) + "%", SB_MEM_X, 0, 1);
      display_obj.tft.drawString("P:" + String(getPSRAMUsagePercent()) + "%", SB_MEM_X, 8, 1);
    #endif
  #endif

  #ifdef HAS_MINI_SCREEN
    display_obj.tft.drawString(String(getDRAMUsagePercent()) + "%", TFT_WIDTH/1.75, 0, 1);
  #endif


  MenuFunctions::battery(true);
  display_obj.tft.fillRect(186, 0, 16, STATUS_BAR_WIDTH, STATUSBAR_COLOR);


  // Disable touch stuff (wave U: every touch board shows the off state)
  #if defined(HAS_ILI9341) || defined(HAS_TOUCH)
    #ifdef HAS_BUTTONS
      if (this->disable_touch) {
        display_obj.tft.setCursor(0, 1);
        display_obj.tft.drawXBitmap(SB_TOUCH_X,
                                    0,
                                    menu_icons[DISABLE_TOUCH],
                                    16,
                                    16,
                                    STATUSBAR_COLOR,
                                    PW_RED);
      }
      else {
        display_obj.tft.setCursor(0, 1);
        display_obj.tft.drawXBitmap(SB_TOUCH_X,
                                    0,
                                    menu_icons[DISABLE_TOUCH],
                                    16,
                                    16,
                                    STATUSBAR_COLOR,
                                    PW_GRAY);
      }
    #endif
  #endif

  // Draw SD info
  #ifdef HAS_SD
    if (sd_obj.supported)
      the_color = PW_EMERALD;
    else
      the_color = PW_RED;
  

    #ifdef HAS_FULL_SCREEN
      display_obj.tft.drawXBitmap(SB_SD_X,
                                  0,
                                  menu_icons[STATUS_SD],
                                  16,
                                  16,
                                  STATUSBAR_COLOR,
                                  the_color);
    #endif
  #endif

  #ifdef HAS_MINI_SCREEN
    display_obj.tft.setTextColor(the_color, STATUSBAR_COLOR);
    display_obj.tft.drawString("SD", TFT_WIDTH - 12, 0, 1);
  #endif

  // WiFi connection status stuff
  if (wifi_scan_obj.wifi_connected) {
    #ifdef HAS_FULL_SCREEN
      display_obj.tft.drawXBitmap(SB_WIFI_X,
                                  0,
                                  menu_icons[JOINED],
                                  16,
                                  16,
                                  STATUSBAR_COLOR,
                                  PW_EMERALD);
    #endif
  } else {
    #ifdef HAS_FULL_SCREEN
      display_obj.tft.drawXBitmap(SB_WIFI_X,
                                  0,
                                  menu_icons[JOINED],
                                  16,
                                  16,
                                  STATUSBAR_COLOR,
                                  PW_GRAY);
    #endif
  }

  // PURE WARDRIVER: Force-PMKID skull removed (attack switches don't
  // exist anymore; the skull now lives on as watermark, see
  // Display::drawSkullWatermark).

  // PURE WARDRIVER: cluster state - only while the feature is on.
  this->drawClusterState();

  // PURE WARDRIVER input lock (D1): same indicator as updateStatusBar().
  #ifdef HAS_SCREEN
    display_obj.tft.fillRect(SB_TOUCH_X, 0, 26, STATUS_BAR_WIDTH,
                             STATUSBAR_COLOR);
    #if (defined(HAS_ILI9341) || defined(HAS_TOUCH)) && defined(HAS_BUTTONS)
      display_obj.tft.drawXBitmap(SB_TOUCH_X,
                                  0,
                                  menu_icons[DISABLE_TOUCH],
                                  16,
                                  16,
                                  STATUSBAR_COLOR,
                                  this->disable_touch ? PW_RED : PW_GRAY);
    #endif
    if (this->input_lock.locked) {
      #ifdef HAS_MINI_SCREEN
        display_obj.tft.setTextColor(PW_RED, STATUSBAR_COLOR, true);
        display_obj.tft.drawString("LOCK", SB_TOUCH_X, 0, 1);
      #else
        this->drawLockIcon(SB_TOUCH_X, 0, STATUS_BAR_WIDTH, PW_RED, STATUSBAR_COLOR);
      #endif
    }
  #endif
}

void MenuFunctions::orientDisplay() {
  display_obj.init();

  display_obj.tft.setRotation(pwRotation()); // Portrait

  display_obj.tft.setCursor(0, 0);

  #ifdef HAS_ILI9341
    #ifndef HAS_CYD_TOUCH
      display_obj.setCalData();
    #else
      display_obj.touchscreen.setRotation(pwTouchRotation());
    #endif
  #endif

  changeMenu(current_menu, true);
}

const char* MenuFunctions::callSetting(const char* key) {
  specSettingMenu.name = key;

  const char* setting_type = settings_obj.getSettingType(key);

  if (setting_type && strcmp(setting_type, "bool") == 0) {
    return "bool";
  }

  return "";
}

/*void MenuFunctions::displaySetting(String key, Menu* menu, int index) {
  specSettingMenu.name = key;

  bool setting_value = settings_obj.loadSetting<bool>(key);

  // Make a local copy of menu node
  MenuNode node = menu->list->get(index);

  display_obj.tft.setTextWrap(false);
  display_obj.tft.setFreeFont(NULL);
  display_obj.tft.setCursor(0, 100);
  display_obj.tft.setTextSize(1);

  // Set local copy value
  if (!setting_value) {
    display_obj.tft.setTextColor(TFT_RED);
    display_obj.tft.println(F(text_table1[4]));
    node.selected = false;
  }
  else {
    display_obj.tft.setTextColor(TFT_GREEN);
    display_obj.tft.println(F(text_table1[5]));
    node.selected = true;
  }

  // Put local copy back into menu
  menu->list->set(index, node);
    
}*/

void MenuFunctions::displaySetting(const char* key, Menu* menu, int index) {
  specSettingMenu.name = String(key);

  bool setting_value = settings_obj.loadSetting<bool>(key);

  // Make a local copy of menu node
  MenuNode node = menu->list->get(index);

  display_obj.tft.setTextWrap(false);
  display_obj.tft.setFreeFont(NULL);
  display_obj.tft.setCursor(0, 100);
  display_obj.tft.setTextSize(1);

  // Set local copy value
  if (!setting_value) {
    display_obj.tft.setTextColor(TFT_RED);
    display_obj.tft.println(F(text_table1[4]));
    node.selected = false;
  } else {
    display_obj.tft.setTextColor(TFT_GREEN);
    display_obj.tft.println(F(text_table1[5]));
    node.selected = true;
  }

  // Put local copy back into menu
  menu->list->set(index, node);
}

#if defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
void MenuFunctions::updateKeyboard()
{
  M5CardputerKeyboard.updateKeyList();
  M5CardputerKeyboard.updateKeysState();
}

bool MenuFunctions::isKeyPressed(char c)
{
  bool pressed = M5CardputerKeyboard.isKeyPressed(c);

  if (pressed)
    delay(200);

  return pressed;
}
#endif

#ifdef HAS_DIRECT_UPLOAD
  void MenuFunctions::buildUploadFileMenu() {
    // PURE WARDRIVER: (re)connect upload WiFi so SYNC is ready on entry.
    wifi_scan_obj.autoConnectUploadWiFi();
    #ifdef HAS_SD
    if (sd_obj.supported) {
      this->setupSDFileList();

      uploadLogsMenu.list->clear();
      delete uploadLogsMenu.list;
      uploadLogsMenu.list = new LinkedList<MenuNode>();
      uploadLogsMenu.name = "SYNC";
      uploadLogsMenu.selected = 0;

      uploadLogsMenu.parentMenu = &mainMenu;

      this->addNodes(&uploadLogsMenu, "Back", TFTLIGHTGREY, 0, [this]() {
        this->changeMenu(uploadLogsMenu.parentMenu, true);
      });

      // PURE WARDRIVER wave B: TARGETS - the persistent toggles that decide
      // where a file row sends its upload (all on = the old "Upload all").
      this->addNodes(&uploadLogsMenu, "TARGETS", TFTCYAN, 255, []() {});
      struct SyncTarget { const char* label; const char* key; };
      const SyncTarget targets[3] = {
        {"WDG Wars", "Upload WDG"},
        {"WiGLE",    "Upload WiGLE"},
        {"Wardrift", "Upload Wardrift"},
      };
      for (uint8_t t = 0; t < 3; t++) {
        const char* key = targets[t].key;
        const bool on = settings_obj.loadSetting<bool>(key);
        String text = String(targets[t].label) + (on ? "   ON" : "   OFF");
        this->addNodes(&uploadLogsMenu, text.c_str(),
                       on ? TFTGREEN : TFTLIGHTGREY, 255,
                       [this, key]() {
                         settings_obj.saveSetting<bool>(
                             key, !settings_obj.loadSetting<bool>(key));
                         this->buildUploadFileMenu();
                         this->changeMenu(&uploadLogsMenu, true);
                       });
      }

      // FILES - one row per log; SELECT sends it to the enabled targets.
      // Deleting lives in the SD Card menu (multi-select browser).
      this->addNodes(&uploadLogsMenu, "FILES", TFTCYAN, 255, []() {});
      for (int i = 0; i < sd_obj.sd_files->size(); i++) {
        if (sd_obj.sd_files->get(i).startsWith("wardrive_") || sd_obj.sd_files->get(i).startsWith("wigle-")) {
          if (!sd_obj.sd_files->get(i).endsWith(".wdg") && !sd_obj.sd_files->get(i).endsWith(".wrd") && !sd_obj.sd_files->get(i).endsWith(".wigle") && !sd_obj.sd_files->get(i).endsWith(".gpx")) {
            String fname = sd_obj.sd_files->get(i);
            this->addNodes(&uploadLogsMenu, fname.c_str(), TFTCYAN, 0, [this, fname]() {
              sd_obj.selected_file_name = fname;
              Serial.println(fname + " selected");
              // Nothing to send to: uploadFile() would report a vacuous OK.
              if (!settings_obj.loadSetting<bool>("Upload WDG") &&
                  !settings_obj.loadSetting<bool>("Upload WiGLE") &&
                  !settings_obj.loadSetting<bool>("Upload Wardrift")) {
                display_obj.clearScreen();
                display_obj.showCenterText("No target enabled",
                                           TFT_HEIGHT / 2, true);
                delay(1500);
                this->buildUploadFileMenu();
                this->changeMenu(&uploadLogsMenu, true);
                return;
              }
              this->doUpload(fname, SELECTED_UPLOAD, "Sync", &uploadLogsMenu);
            });
          }
        }
      }

      this->addNodes(&uploadLogsMenu, "select: toggle / upload",
                     TFTLIGHTGREY, 255, []() {});

      Serial.println("Built upload menu with " + (String)sd_obj.sd_files->size() + " files");
    } else {
      Serial.println("SD Card not detected. Skipping menu creation...");
    }
    #endif // HAS_SD
  }

  #ifdef HAS_LORA
  // PURE WARDRIVER: LoRa capture status - the on-device sibling of the
  // portal's LIVE chip. Rows are rebuilt on every open.
  void MenuFunctions::buildLoraMenu() {
    // Same lazy-list pattern as nodesMenu: guard the first open (see
    // buildNodesMenu) so clear() never runs on a NULL list.
    if (loraMenu.list != nullptr) {
      loraMenu.list->clear();
      delete loraMenu.list;
    }
    loraMenu.list = new LinkedList<MenuNode>();
    loraMenu.name = "LoRa";
    loraMenu.selected = 0;
    loraMenu.parentMenu = &fullMenu;

    this->addNodes(&loraMenu, text09, TFTLIGHTGREY, 0, [this]() {
      this->changeMenu(loraMenu.parentMenu, true);
    });

    char line[72];
    snprintf(line, sizeof(line), "status %s",
             lora_capture.statusLine().c_str());
    this->addNodes(&loraMenu, line, TFTCYAN, 255, []() {});
    snprintf(line, sizeof(line), "heard  %lu packets, %lu other",
             (unsigned long)lora_capture.packets(),
             (unsigned long)lora_capture.other());
    this->addNodes(&loraMenu, line, TFTWHITE, 255, []() {});
    snprintf(line, sizeof(line), "rssi   %d dBm",
             (int)lora_capture.lastRssi());
    this->addNodes(&loraMenu, line, TFTWHITE, 255, []() {});
    this->addNodes(&loraMenu, "csv    /lora.csv on the SD", TFTWHITE, 255,
                   []() {});
    this->addNodes(&loraMenu, "change mode / region...", TFTLIGHTGREY, 255,
                   [this]() {
                     this->changeMenu(&settingsMenu, true);
                   });

    this->changeMenu(&loraMenu, true);
  }
  #endif

  // PURE WARDRIVER (D3): neighbour list of the WiFi node link - the
  // on-device sibling of the portal's NODE SHARE block. Rows are rebuilt
  // on every open so the counters are current; long rows scroll with the
  // existing menu marquee.
  void MenuFunctions::buildNodesMenu() {
    // List is created lazily (RunSetup does not pre-allocate it): clear
    // only what exists, otherwise the first open dereferences NULL -
    // LoadProhibited at EXCVADDR0, the tester's reboot on menu open.
    if (nodesMenu.list != nullptr) {
      nodesMenu.list->clear();
      delete nodesMenu.list;
    }
    nodesMenu.list = new LinkedList<MenuNode>();
    nodesMenu.name = "Nodes";
    nodesMenu.selected = 0;
    nodesMenu.parentMenu = &fullMenu;

    this->addNodes(&nodesMenu, text09, TFTLIGHTGREY, 0, [this]() {
      this->changeMenu(nodesMenu.parentMenu, true);
    });

    const uint32_t now = millis();
    const uint32_t own_total = wifi_scan_obj.beacon_frames +
                               wifi_scan_obj.bt_frames +
                               wifi_scan_obj.flock_devices;
    uint32_t total = own_total;
    for (uint8_t i = 0; i < NodeLink::kMaxNodes; i++) {
      const NodeLink::Stat& s = node_link.node(i);
      if (s.valid && (uint32_t)(now - s.last_seen_ms) <= NodeLink::kStaleMs)
        total += s.wifi + s.ble + s.flock;
    }

    char line[56];
    snprintf(line, sizeof(line), "THIS  W%u B%u F%u  %u%%",
             (unsigned)wifi_scan_obj.beacon_frames,
             (unsigned)wifi_scan_obj.bt_frames,
             (unsigned)wifi_scan_obj.flock_devices,
             total ? (unsigned)((own_total * 100UL) / total) : 0U);
    this->addNodes(&nodesMenu, line, TFTGREEN, 255, []() {});

    for (uint8_t i = 0; i < NodeLink::kMaxNodes; i++) {
      const NodeLink::Stat& s = node_link.node(i);
      if (!s.valid)
        continue;
      const bool live =
          (uint32_t)(now - s.last_seen_ms) <= NodeLink::kStaleMs;
      const uint32_t t = s.wifi + s.ble + s.flock;
      char pct[8];
      if (live)
        snprintf(pct, sizeof(pct), "%u%%",
                 total ? (unsigned)((t * 100UL) / total) : 0U);
      else
        snprintf(pct, sizeof(pct), "offline");
      snprintf(line, sizeof(line), "NODE-%04x W%u B%u F%u  %s",
               s.id, (unsigned)s.wifi, (unsigned)s.ble,
               (unsigned)s.flock, pct);
      this->addNodes(&nodesMenu, line, live ? TFTCYAN : TFTLIGHTGREY, 255,
                     []() {});
    }

    this->changeMenu(&nodesMenu, true);
  }

  // PURE WARDRIVER home menu: SCAN toggle + SYNC + MENU.
  // SCAN label follows the wardrive state.
  void MenuFunctions::buildHomeMenu() {
    mainMenu.list->clear();
    delete mainMenu.list;
    mainMenu.list = new LinkedList<MenuNode>();
    mainMenu.selected = 0;

    bool scanning = (wifi_scan_obj.currentScanMode == WIFI_SCAN_WAR_DRIVE);
    this->addNodes(&mainMenu, scanning ? "STOP" : "SCAN", scanning ? TFTRED : TFTGREEN, BEACON_SNIFF, [this]() {
      uint32_t now = millis();
      bool stopping = (wifi_scan_obj.currentScanMode == WIFI_SCAN_WAR_DRIVE);
      if (stopping) {
        // PURE WARDRIVER two-tap stop guard: the middle touch zone is
        // SELECT, so a stray tap would otherwise end the scan. First tap
        // arms (button shows SURE?), second tap within 5s ends it.
        if (this->stop_arm_ms == 0 || (now - this->stop_arm_ms) >= 5000) {
          this->stop_arm_ms = now;
          this->last_scan_toggle_ms = now;
          Serial.println(F("STOP armed: tap again to end scan"));
          this->buildHomeMenu();
          this->changeMenu(&mainMenu, true);
          return;
        }
        this->stop_arm_ms = 0;
        this->last_scan_toggle_ms = now;
      } else {
        // 5s guard against accidental double-tap (re)starting a scan.
        if (this->last_scan_toggle_ms != 0 && (now - this->last_scan_toggle_ms) < 5000) {
          Serial.println(F("SCAN ignored: toggle guard active"));
          return;
        }
        this->last_scan_toggle_ms = now;
        this->stop_arm_ms = 0;
      }
      this->show_home_during_scan = false;
      wifi_scan_obj.suppress_wardrive_stats = false;
      if (wifi_scan_obj.currentScanMode == WIFI_SCAN_WAR_DRIVE) {
        wifi_scan_obj.StartScan(WIFI_SCAN_OFF, PW_RED);
        display_obj.clearScreen();
        display_obj.showCenterText("Wardriving stopped", TFT_HEIGHT / 2, true);
        delay(1000);
      } else {
        display_obj.clearScreen();
        this->drawStatusBar();
          wifi_scan_obj.StartScan(WIFI_SCAN_WAR_DRIVE, PW_SKY);
        return;
      }
      this->buildHomeMenu();
      this->changeMenu(&mainMenu, true);
    });
    #ifdef HAS_DIRECT_UPLOAD
      this->addNodes(&mainMenu, "SYNC", TFTCYAN, GENERAL_APPS, [this]() {
        display_obj.clearScreen();
        display_obj.tft.setTextWrap(false);
        display_obj.tft.setCursor(0, SCREEN_HEIGHT / 3);
        display_obj.tft.setTextColor(PW_SKY, PW_BG);
        display_obj.tft.println("Loading...");

        this->buildUploadFileMenu();

        this->changeMenu(&uploadLogsMenu, true);
      });
    #endif
    this->addNodes(&mainMenu, "MENU", TFTBLUE, DEVICE, [this]() {
      this->changeMenu(&fullMenu, true);
    });
  }

  // PURE WARDRIVER: shared bulk-upload bodies so WiGLE/WDGWars/Wardrift/All
  // stay identical everywhere (single file, all files, selected file).
  void MenuFunctions::uploadBulkFiles(uint8_t uploadType, const char* okLabel, const char* failLabel) {
    display_obj.tft.setTextColor(PW_SKY, PW_BG);

    if (settings_obj.getSavedWifiCount() == 0) {
      display_obj.clearScreen();
      display_obj.tft.setTextWrap(true);
      display_obj.tft.setCursor(0, SCREEN_HEIGHT / 3);
      display_obj.tft.println("WiFi Credentials Empty.");
      display_obj.tft.println("Returning...");
      display_obj.tft.setTextWrap(false);
      return;
    }
    if (!wifi_scan_obj.joinSavedWiFi(true)) {
      display_obj.clearScreen();
      display_obj.tft.setTextWrap(true);
      display_obj.tft.setCursor(0, SCREEN_HEIGHT / 3);
      display_obj.tft.println("Could not connect to WiFi.");
      display_obj.tft.println("Returning...");
      display_obj.tft.setTextWrap(false);
      return;
    }
    delay(1000);
    for (int i = 0; i < sd_obj.sd_files->size(); i++) {
      if (sd_obj.sd_files->get(i).startsWith("wardrive_") || sd_obj.sd_files->get(i).startsWith("wigle-")) {
        if (!sd_obj.sd_files->get(i).endsWith(".wigle") && !sd_obj.sd_files->get(i).endsWith(".wdg") && !sd_obj.sd_files->get(i).endsWith(".wrd") && !sd_obj.sd_files->get(i).endsWith(".wrd") && !sd_obj.sd_files->get(i).endsWith(".gpx")) {
          Serial.println("Uploading " + sd_obj.sd_files->get(i) + "...");
          if (wifi_scan_obj.uploadFile("/" + sd_obj.sd_files->get(i), true, uploadType)) {
            display_obj.clearScreen();
            display_obj.showCenterText(okLabel, TFT_HEIGHT / 2);
          } else {
            display_obj.clearScreen();
            display_obj.showCenterText(failLabel, TFT_HEIGHT / 2);
          }
        }
      }
    }
    WiFi.disconnect(true);
    delay(100);
    wifi_scan_obj.StartScan(WIFI_SCAN_OFF, PW_RED);
  }

  void MenuFunctions::uploadSelectedFile(uint8_t uploadType, const char* okLabel, const char* failLabel) {
    display_obj.tft.setTextColor(PW_SKY, PW_BG);

    if (settings_obj.getSavedWifiCount() == 0) {
      display_obj.clearScreen();
      display_obj.tft.setTextWrap(true);
      display_obj.tft.setCursor(0, SCREEN_HEIGHT / 3);
      display_obj.tft.println("WiFi Credentials Empty.");
      display_obj.tft.println("Returning...");
      display_obj.tft.setTextWrap(false);
      return;
    }
    if (!wifi_scan_obj.joinSavedWiFi(true)) {
      display_obj.clearScreen();
      display_obj.tft.setTextWrap(true);
      display_obj.tft.setCursor(0, SCREEN_HEIGHT / 3);
      display_obj.tft.println("Could not connect to WiFi.");
      display_obj.tft.println("Returning...");
      display_obj.tft.setTextWrap(false);
      return;
    }
    delay(1000);
    Serial.println("Uploading " + sd_obj.selected_file_name + "...");
    if (wifi_scan_obj.uploadFile("/" + sd_obj.selected_file_name, true, uploadType)) {
      display_obj.clearScreen();
      display_obj.showCenterText(okLabel, TFT_HEIGHT / 2, true);
    } else {
      display_obj.clearScreen();
      display_obj.showCenterText(failLabel, TFT_HEIGHT / 2, true);
    }

    WiFi.disconnect(true);
    delay(100);
    wifi_scan_obj.StartScan(WIFI_SCAN_OFF, PW_RED);
  }

  void MenuFunctions::doUpload(const String& filename, uint8_t uploadType, const char* label, Menu* back_to) {
    // Where to land when the run ends: the file-action menu by default,
    // the SYNC list when the upload was started straight from a file row.
    Menu* const back = (back_to != nullptr) ? back_to : &fileActionMenu;
    display_obj.clearScreen();
    display_obj.tft.setTextWrap(true);
    display_obj.tft.setCursor(0, SCREEN_HEIGHT / 3);
    display_obj.tft.setTextColor(PW_SKY, PW_BG);

    // PURE WARDRIVER: never disturb a running wardrive session.
    if (wifi_scan_obj.currentScanMode == WIFI_SCAN_WAR_DRIVE) {
      display_obj.tft.println("Stop scan first.");
      display_obj.tft.println("Returning...");
      display_obj.tft.setTextWrap(false);
      delay(2000);
      this->changeMenu(back, true);
      return;
    }

    // PURE WARDRIVER: existing link first, then SD file creds, then SavedWiFi.
    if (!wifi_scan_obj.wifi_connected) {
      if (!wifi_scan_obj.autoConnectUploadWiFi() && !wifi_scan_obj.joinSavedWiFi(true)) {
        display_obj.tft.println("Could not connect to WiFi.");
        display_obj.tft.println("Returning...");
        display_obj.tft.setTextWrap(false);
        delay(2000);
        this->changeMenu(back, true);
        return;
      }
    }

    delay(1000);
    Serial.println("Uploading " + filename + " to " + label + "...");
    bool ok = wifi_scan_obj.uploadFile("/" + filename, true, uploadType);
    display_obj.clearScreen();
    display_obj.showCenterText(ok ? String(String(label) + " OK").c_str() : String(String(label) + " failed").c_str(), TFT_HEIGHT / 2, true);

    WiFi.disconnect(true);
    delay(100);
    wifi_scan_obj.StartScan(WIFI_SCAN_OFF, PW_RED);

    delay(2000);
    this->changeMenu(back, true);
  }
#endif

// PURE WARDRIVER boot checklist (blue theme). Called once at end of setup.
void MenuFunctions::showBootChecklist() {
  #ifdef HAS_SCREEN
    // PURE WARDRIVER: dark background with the Zero palette instead of the
    // old navy (logo background disabled until the new artwork arrives).
    display_obj.tft.fillScreen(PW_BG);
    display_obj.tft.setTextWrap(false);
    display_obj.tft.setFreeFont(NULL);
    display_obj.tft.setTextSize(1);
    display_obj.tft.setTextColor(PW_EMERALD);
    // PURE WARDRIVER: short landscape panels (CP-ADV: 240x135) cannot show
    // the tall checklist - and narrow portrait panels (T-Display: 135/170
    // wide) would wrap the label+value rows, so both get the short list.
    const bool compact = (SCREEN_HEIGHT < 200);
    const bool narrow = (SCREEN_WIDTH < 200);
    const bool useCompact = compact || narrow;
    const uint16_t title_y = compact ? 3 : 8;
    const uint16_t sub_y = compact ? 13 : 20;
    const uint16_t hline_y = compact ? 23 : 32;
    const uint16_t row_start = compact ? 27 : 42;
    const uint16_t row_step = compact ? 11 : 20;
    #ifdef MARAUDER_CARDPUTER_ADV
      display_obj.tft.drawCentreString("CP-ADV PURE WARDRIVE boot", SCREEN_WIDTH / 2, title_y, 1);
    #elif defined(MARAUDER_CYD_C5)
      display_obj.tft.drawCentreString("CYD-C5 PURE WARDRIVE boot", SCREEN_WIDTH / 2, title_y, 1);
    #else
      display_obj.tft.drawCentreString("PURE WARDRIVER boot", SCREEN_WIDTH / 2, title_y, 1);
    #endif
    display_obj.tft.setTextColor(PW_GRAY);
    #ifdef MARAUDER_CARDPUTER_ADV
      display_obj.tft.drawCentreString("ESP32-S3", SCREEN_WIDTH / 2, sub_y, 1);
    #else
      display_obj.tft.drawCentreString("ESP32", SCREEN_WIDTH / 2, sub_y, 1);
    #endif
    display_obj.tft.drawFastHLine(0, hline_y, SCREEN_WIDTH, PW_BORDER);

    struct BootCheckRow { const char* label; bool ok; String extra; };
    String battExtra = "";
    bool battOk = false;
    #ifdef HAS_BATTERY
      int8_t lvl = battery_obj.getBatteryLevel();
      if (lvl >= 0) {
        battOk = true;
        battExtra = String(lvl) + "%";
      }
    #endif

    // PURE WARDRIVER: what a drive actually needs before it starts - the
    // upload WiFi, the four API.txt keys, the hotspot and the profile.
    String upSsid = "";
    String upPass = "";
    wifi_scan_obj.loadUploadCredentials(upSsid, upPass);
    if (upSsid.length() > 16)
      upSsid = upSsid.substring(0, 15) + ".";
    uint8_t apiCount = 0;
    if (settings_obj.loadSetting<String>(WDG_KEY_NAME).length() > 0) apiCount++;
    if (settings_obj.loadSetting<String>(WRD_KEY_NAME).length() > 0) apiCount++;
    if (settings_obj.loadSetting<String>("wu").length() > 0) apiCount++;
    if (settings_obj.loadSetting<String>("wt").length() > 0) apiCount++;
    const char* hotspotExtra =
        config_portal.active()
            ? (config_portal.bootWindowOpen() ? "120s" : "on")
            : "off";
    const char* profileExtra =
        (g_boot_profile == PROFILE_MASTER) ? "MASTER" : "NODE";

    BootCheckRow rowsFull[] = {
      {"display panel", true, ""},
      #ifdef HAS_TOUCH
        {"touch", true, ""},
      #else
        {"touch", false, ""},
      #endif
      {"battery", battOk, battExtra},
      #ifdef HAS_SD
        {"SD card", sd_obj.supported, ""},
      #else
        {"SD card", false, ""},
      #endif
      {"upload wifi", upSsid.length() > 0,
       upSsid.length() > 0 ? upSsid : String("--")},
      {"api keys", apiCount > 0, String(apiCount) + "/4"},
      {"config", settings_obj.getNumberSettings() > 0, ""},
      {"WiFi 6 dual-band", true, ""},
      #ifdef HAS_BT
        {"BLE 5", true, ""},
      #else
        {"BLE 5", false, ""},
      #endif
      #ifdef HAS_GPS
        {"GPS uart", gps_obj.getGpsModuleStatus(), ""},
      #else
        {"GPS uart", false, ""},
      #endif
      {"setup hotspot", config_portal.active(), hotspotExtra},
      {"profile", true, profileExtra},
      #ifdef HAS_LORA
        {"LoRa", lora_capture.mode() != LORA_OFF && lora_capture.moduleOk(),
         String(LoRaCapture::modeName(lora_capture.mode()))},
      #endif
      {"wardrive engine", true, ""},
    };
    // Short panels (CP-ADV: 240x135) cannot fit the whole list - they get
    // the dynamic rows only: everything that can be missing before a drive.
    BootCheckRow rowsCompact[] = {
      {"battery", battOk, battExtra},
      #ifdef HAS_SD
        {"SD card", sd_obj.supported, ""},
      #else
        {"SD card", false, ""},
      #endif
      {"upload wifi", upSsid.length() > 0,
       upSsid.length() > 0 ? upSsid : String("--")},
      {"api keys", apiCount > 0, String(apiCount) + "/4"},
      #ifdef HAS_GPS
        {"GPS uart", gps_obj.getGpsModuleStatus(), ""},
      #else
        {"GPS uart", false, ""},
      #endif
      {"setup hotspot", config_portal.active(), hotspotExtra},
      {"profile", true, profileExtra},
      #ifdef HAS_LORA
        {"LoRa", lora_capture.mode() != LORA_OFF && lora_capture.moduleOk(),
         String(LoRaCapture::modeName(lora_capture.mode()))},
      #endif
    };
    BootCheckRow* rows = useCompact ? rowsCompact : rowsFull;
    const uint8_t rowCount =
        useCompact ? (uint8_t)(sizeof(rowsCompact) / sizeof(rowsCompact[0]))
                   : (uint8_t)(sizeof(rowsFull) / sizeof(rowsFull[0]));
    for (uint8_t i = 0; i < rowCount; i++) {
      uint16_t y = row_start + i * row_step;
      // Zero design: colored dot per row, white label, value and state in
      // the row color. The value is dropped when it would collide with the
      // right-aligned state on a narrow panel.
      uint16_t row_color = rows[i].ok ? PW_EMERALD : PW_RED;
      if (strcmp(rows[i].label, "setup hotspot") == 0) row_color = PW_SKY;
      if (strcmp(rows[i].label, "profile") == 0) row_color = PW_VIOLET;
      #ifdef HAS_LORA
        // "off" is a valid choice, not a fault: grey instead of red.
        if (strcmp(rows[i].label, "LoRa") == 0)
          row_color = (lora_capture.mode() == LORA_OFF) ? PW_GRAY
                     : (lora_capture.moduleOk() ? PW_EMERALD : PW_RED);
      #endif
      display_obj.tft.fillCircle(15, y + 4, 3, row_color);
      display_obj.tft.setTextColor(PW_WHITE);
      display_obj.tft.setCursor(25, y);
      display_obj.tft.print(rows[i].label);
      String state = rows[i].ok ? "OK" : "--";
      const uint16_t state_x = SCREEN_WIDTH - 12 - state.length() * 6;
      if (rows[i].extra.length() > 0 &&
          (uint16_t)(25 + strlen(rows[i].label) * 6 + 6 +
                     rows[i].extra.length() * 6) < state_x - 4) {
        display_obj.tft.print(" ");
        display_obj.tft.setTextColor(row_color);
        display_obj.tft.print(rows[i].extra);
      }
      display_obj.tft.setTextColor(row_color);
      display_obj.tft.drawString(state, state_x, y, 1);
    }

    display_obj.tft.setTextColor(PW_EMERALD);
    // Mockup: ONLINE right below the last row (the fixed126 y could
    // collide with the LoRa row), auto-start hint underneath when it fits.
    const uint16_t online_y = compact ? (row_start + rowCount * row_step + 4)
                                      : (42 + rowCount * 20 + 8);
    display_obj.tft.drawCentreString(">> WARDRIVER ONLINE", SCREEN_WIDTH / 2,
                                     online_y, 1);
    const char *foot = narrow ? "in10s any key skips"
                              : "auto-start in10 s - any key skips";
    if (strlen(foot) * 6 + 2 <= SCREEN_WIDTH &&
        online_y + 11 + 9 <= SCREEN_HEIGHT) {
      display_obj.tft.setTextColor(PW_GRAY);
      display_obj.tft.drawCentreString(foot, SCREEN_WIDTH / 2,
                                       online_y + 11, 1);
    }

    // PURE WARDRIVER: replaces the old boot logo - the check stays until
    // the user acts, up to 10 s (tester spec). A tap/press skips it; the
    // touch is drained first so it cannot leak into the menu behind it.
    const uint32_t wait0 = millis();
    bool leave_check = false;
    while (!leave_check && millis() - wait0 < 10000) {
      #if defined(HAS_ILI9341) || defined(HAS_TOUCH)
        uint16_t wx = 0, wy = 0;
        if (!this->disable_touch && display_obj.updateTouch(&wx, &wy)) {
          while (display_obj.updateTouch(&wx, &wy))
            delay(10);
          leave_check = true;
        }
      #endif
      #ifdef HAS_BUTTONS
        #if (C_BTN >= 0) && !defined(MARAUDER_CARDPUTER) && !defined(MARAUDER_CARDPUTER_ADV)
          if (c_btn.justPressed())
            leave_check = true;
        #elif defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
          if (this->isKeyPressed('('))
            leave_check = true;
        #endif
      #endif
      delay(10);
    }
    this->changeMenu(&mainMenu, true);
  #endif
}

#if 0 // Pure Wardrive: FoxHunt removed.
const char* MenuFunctions::foxSortLabel() const {
  switch (fox_sort_mode) {
    case TargetSortMode::SIGNAL_DESC: return "Signal v";
    case TargetSortMode::NAME_ASC: return "Name A-Z";
    case TargetSortMode::CHANNEL_ASC: return "Channel 1-177";
  }
  return "Signal v";
}

const char* MenuFunctions::foxFilterLabel() const {
  switch (fox_filter_mode) {
    case TargetFilterMode::ALL: return "All";
    case TargetFilterMode::RECENT_30S: return "Seen <30s";
    case TargetFilterMode::BAND_24_GHZ: return "2.4 GHz";
    case TargetFilterMode::BAND_5_GHZ: return "5 GHz";
  }
  return "All";
}

bool MenuFunctions::foxListSupportsRecent() const {
  return fox_target_list == FoxHuntListKind::AP_TARGETS ||
         fox_target_list == FoxHuntListKind::APS_WITH_STATIONS ||
         fox_target_list == FoxHuntListKind::FINDMY_TARGETS;
}

bool MenuFunctions::foxListSupportsBand() const {
  return fox_target_list == FoxHuntListKind::AP_TARGETS ||
         fox_target_list == FoxHuntListKind::APS_WITH_STATIONS ||
         fox_target_list == FoxHuntListKind::STATION_TARGETS ||
         fox_target_list == FoxHuntListKind::PINEAPPLE_TARGETS ||
         fox_target_list == FoxHuntListKind::MULTISSID_TARGETS;
}

void MenuFunctions::buildFoxSortMenu() {
  foxSortMenu.list->clear();
  foxSortMenu.parentMenu = current_menu;
  this->addNodes(&foxSortMenu, text09, TFTLIGHTGREY, 0, [this]() { this->changeMenu(foxSortMenu.parentMenu, true); });
  this->addNodes(&foxSortMenu, "Signal: Strongest", TFTCYAN, 255, [this]() {
    fox_sort_mode = TargetSortMode::SIGNAL_DESC;
    buildFoxTargetList(fox_target_list, fox_target_context_ap);
  });
  this->addNodes(&foxSortMenu, "Name/MAC: A-Z", TFTCYAN, 255, [this]() {
    fox_sort_mode = TargetSortMode::NAME_ASC;
    buildFoxTargetList(fox_target_list, fox_target_context_ap);
  });
  if (foxListSupportsBand()) {
    this->addNodes(&foxSortMenu, "Channel: Low-High", TFTCYAN, 255, [this]() {
      fox_sort_mode = TargetSortMode::CHANNEL_ASC;
      buildFoxTargetList(fox_target_list, fox_target_context_ap);
    });
  }
  this->changeMenu(&foxSortMenu, true);
}

void MenuFunctions::buildFoxFilterMenu() {
  foxFilterMenu.list->clear();
  foxFilterMenu.parentMenu = current_menu;
  this->addNodes(&foxFilterMenu, text09, TFTLIGHTGREY, 0, [this]() { this->changeMenu(foxFilterMenu.parentMenu, true); });
  this->addNodes(&foxFilterMenu, "All", TFTGREEN, 255, [this]() {
    fox_filter_mode = TargetFilterMode::ALL;
    buildFoxTargetList(fox_target_list, fox_target_context_ap);
  });
  if (foxListSupportsRecent()) {
    this->addNodes(&foxFilterMenu, "Seen in 30 Seconds", TFTGREEN, 255, [this]() {
      fox_filter_mode = TargetFilterMode::RECENT_30S;
      buildFoxTargetList(fox_target_list, fox_target_context_ap);
    });
  }
  if (foxListSupportsBand()) {
    this->addNodes(&foxFilterMenu, "2.4 GHz", TFTGREEN, 255, [this]() {
      fox_filter_mode = TargetFilterMode::BAND_24_GHZ;
      buildFoxTargetList(fox_target_list, fox_target_context_ap);
    });
    #ifdef HAS_DUAL_BAND
      this->addNodes(&foxFilterMenu, "5 GHz", TFTGREEN, 255, [this]() {
        fox_filter_mode = TargetFilterMode::BAND_5_GHZ;
        buildFoxTargetList(fox_target_list, fox_target_context_ap);
      });
    #endif
  }
  this->changeMenu(&foxFilterMenu, true);
}

void MenuFunctions::buildFoxTargetList(FoxHuntListKind type, int context_ap) {
  fox_target_list = type;
  fox_target_context_ap = context_ap;
  if (!foxListSupportsRecent() && fox_filter_mode == TargetFilterMode::RECENT_30S)
    fox_filter_mode = TargetFilterMode::ALL;
  if (!foxListSupportsBand() && (fox_filter_mode == TargetFilterMode::BAND_24_GHZ || fox_filter_mode == TargetFilterMode::BAND_5_GHZ))
    fox_filter_mode = TargetFilterMode::ALL;
  if (!foxListSupportsBand() && fox_sort_mode == TargetSortMode::CHANNEL_ASC)
    fox_sort_mode = TargetSortMode::SIGNAL_DESC;

  Menu* menu = type == FoxHuntListKind::STATION_TARGETS ? &wifiStationMenu : &wifiAPMenu;
  menu->list->clear();
  menu->parentMenu = type == FoxHuntListKind::STATION_TARGETS ? &wifiAPMenu : &foxHuntMenu;
  this->addNodes(menu, text09, TFTLIGHTGREY, 0, [this, menu]() { this->changeMenu(menu->parentMenu, true); });
  String sort_row = "Sort: " + String(foxSortLabel());
  this->addNodes(menu, sort_row.c_str(), TFTCYAN, 255, [this]() { buildFoxSortMenu(); });
  String filter_row = "Filter: " + String(foxFilterLabel());
  this->addNodes(menu, filter_row.c_str(), TFTGREEN, 255, [this]() { buildFoxFilterMenu(); });
  this->addNodes(menu, "Refresh List", TFTYELLOW, 255, [this]() { buildFoxTargetList(fox_target_list, fox_target_context_ap); });

  std::vector<TargetListItem> items;
  auto add_item = [&items](size_t index, int16_t rssi, uint8_t channel, uint32_t last_seen, const String& name) {
    TargetListItem item = {index, rssi, channel, last_seen, {}};
    strncpy(item.name, name.c_str(), sizeof(item.name) - 1);
    items.push_back(item);
  };

  if (type == FoxHuntListKind::AP_TARGETS || type == FoxHuntListKind::APS_WITH_STATIONS) {
    for (int i = 0; i < access_points->size(); i++) {
      const AccessPoint& ap = access_points->get(i);
      if (type == FoxHuntListKind::APS_WITH_STATIONS && ap.stations->size() == 0)
        continue;
      add_item(i, ap.rssi, ap.channel, ap.last_seen_ms, ap.essid.length() ? ap.essid : macToString(ap.bssid));
    }
  } else if (type == FoxHuntListKind::STATION_TARGETS && context_ap >= 0 && context_ap < access_points->size()) {
    const AccessPoint& ap = access_points->get(context_ap);
    for (int x = 0; x < ap.stations->size(); x++) {
      int station_index = ap.stations->get(x);
      add_item(station_index, -128, ap.channel, 0, macToString(stations->get(station_index).mac));
    }
  } else if (type == FoxHuntListKind::PINEAPPLE_TARGETS) {
    for (size_t i = 0; i < wifi_scan_obj.getPineScanCount(); i++)
      add_item(i, wifi_scan_obj.getPineScanRssi(i), wifi_scan_obj.getPineScanChannel(i), 0, wifi_scan_obj.getPineScanLabel(i));
  } else if (type == FoxHuntListKind::MULTISSID_TARGETS) {
    for (size_t i = 0; i < wifi_scan_obj.getMultiSSIDCount(); i++)
      add_item(i, wifi_scan_obj.getMultiSSIDRssi(i), wifi_scan_obj.getMultiSSIDChannel(i), 0, wifi_scan_obj.getMultiSSIDLabel(i));
  } else if (type == FoxHuntListKind::BLE_TARGETS) {
    for (int i = 0; i < ble_devices->size(); i++)
      add_item(i, ble_devices->get(i).rssi, 0, 0, ble_devices->get(i).name.length() ? ble_devices->get(i).name : macToString(ble_devices->get(i).mac));
  } else if (type == FoxHuntListKind::FINDMY_TARGETS) {
    for (int i = 0; i < airtags->size(); i++)
      add_item(i, airtags->get(i).rssi, 0, airtags->get(i).last_seen, airtags->get(i).mac);
  } else if (type == FoxHuntListKind::FLIPPER_TARGETS) {
    for (int i = 0; i < flippers->size(); i++)
      add_item(i, flippers->get(i).rssi, 0, flippers->get(i).last_seen,
               flippers->get(i).name.length() ? flippers->get(i).name : flippers->get(i).mac);
  } else if (type == FoxHuntListKind::META_TARGETS || type == FoxHuntListKind::FLOCK_TARGETS) {
    const String device_type = type == FoxHuntListKind::META_TARGETS ? "Meta" : "Flock";
    for (int i = 0; i < ble_devices->size(); i++) {
      const BleDevice& device = ble_devices->get(i);
      if (device.device_type == device_type)
        add_item(i, device.rssi, 0, device.last_seen_ms,
                 device.name.length() ? device.name : macToString(device.mac));
    }
  }

  std::vector<TargetListItem> filtered;
  uint32_t now = millis();
  for (const TargetListItem& item : items) {
    if (targetListItemMatchesFilter(item, fox_filter_mode, now))
      filtered.push_back(item);
  }
  sortTargetList(filtered, fox_sort_mode);

  for (const TargetListItem& item : filtered) {
    int index = item.source_index;
    String label;
    uint16_t color = TFTCYAN;
    if (type == FoxHuntListKind::AP_TARGETS) {
      const AccessPoint& ap = access_points->get(index);
      label = String(ap.rssi) + " " + ap.essid;
      color = rssiToMenuColor(ap.rssi);
    } else if (type == FoxHuntListKind::APS_WITH_STATIONS) {
      const AccessPoint& ap = access_points->get(index);
      label = ap.essid + " (" + String(ap.stations->size()) + ")";
      color = TFTMAGENTA;
    } else if (type == FoxHuntListKind::STATION_TARGETS) {
      label = macToString(stations->get(index).mac);
      color = TFTMAGENTA;
    } else if (type == FoxHuntListKind::PINEAPPLE_TARGETS) {
      label = wifi_scan_obj.getPineScanLabel(index);
      color = TFTYELLOW;
    } else if (type == FoxHuntListKind::MULTISSID_TARGETS) {
      label = wifi_scan_obj.getMultiSSIDLabel(index);
      color = TFTORANGE;
    } else if (type == FoxHuntListKind::BLE_TARGETS) {
      label = String(ble_devices->get(index).rssi) + " " + ble_devices->get(index).name;
      color = rssiToMenuColor(ble_devices->get(index).rssi);
    } else if (type == FoxHuntListKind::FINDMY_TARGETS) {
      label = String(airtags->get(index).rssi) + " " + airtags->get(index).mac;
      color = TFTWHITE;
    } else if (type == FoxHuntListKind::FLIPPER_TARGETS) {
      label = flippers->get(index).name.length() ? flippers->get(index).name : flippers->get(index).mac;
      color = TFTORANGE;
    } else {
      const BleDevice& device = ble_devices->get(index);
      label = String(device.rssi) + " " + (device.name.length() ? device.name : macToString(device.mac));
      color = type == FoxHuntListKind::META_TARGETS ? TFTWHITE : TFTORANGE;
    }

    this->addNodes(menu, label.c_str(), color, 255, [this, type, context_ap, index]() {
      if (type == FoxHuntListKind::APS_WITH_STATIONS) {
        buildFoxTargetList(FoxHuntListKind::STATION_TARGETS, index);
        return;
      }
      if (type == FoxHuntListKind::PINEAPPLE_TARGETS) {
        if (!wifi_scan_obj.selectPineScanFoxTarget(index)) return;
      } else if (type == FoxHuntListKind::MULTISSID_TARGETS) {
        if (!wifi_scan_obj.selectMultiSSIDFoxTarget(index)) return;
      } else if (type == FoxHuntListKind::AP_TARGETS) {
        const AccessPoint& ap = access_points->get(index);
        wifi_scan_obj.setFoxHuntTarget(ap.bssid, ap.essid, ap.rssi, ap.channel, false);
      } else if (type == FoxHuntListKind::STATION_TARGETS) {
        const AccessPoint& ap = access_points->get(context_ap);
        const Station& station = stations->get(index);
        wifi_scan_obj.setFoxHuntTarget(station.mac, macToString(station.mac), -128, ap.channel, false);
      } else if (type == FoxHuntListKind::BLE_TARGETS) {
        const BleDevice& device = ble_devices->get(index);
        wifi_scan_obj.setFoxHuntTarget(device.mac, device.name, device.rssi, 0, true, macToString(device.mac));
      } else if (type == FoxHuntListKind::FINDMY_TARGETS) {
        uint8_t mac[6];
        convertMacStringToUint8(airtags->get(index).mac, mac);
        wifi_scan_obj.setFoxHuntTarget(mac, airtags->get(index).mac, airtags->get(index).rssi, 0, true, airtags->get(index).mac);
      } else if (type == FoxHuntListKind::FLIPPER_TARGETS) {
        uint8_t mac[6];
        convertMacStringToUint8(flippers->get(index).mac, mac);
        String name = flippers->get(index).name.length() ? flippers->get(index).name : flippers->get(index).mac;
        wifi_scan_obj.setFoxHuntTarget(mac, name, flippers->get(index).rssi, 0, true, flippers->get(index).mac);
      } else if (type == FoxHuntListKind::META_TARGETS || type == FoxHuntListKind::FLOCK_TARGETS) {
        const BleDevice& device = ble_devices->get(index);
        wifi_scan_obj.setFoxHuntTarget(device.mac, device.name, device.rssi, 0, true, macToString(device.mac));
      }
      display_obj.clearScreen();
      this->drawStatusBar();
      wifi_scan_obj.StartScan(type == FoxHuntListKind::BLE_TARGETS ||
                              type == FoxHuntListKind::FINDMY_TARGETS ||
                              type == FoxHuntListKind::FLIPPER_TARGETS ||
                              type == FoxHuntListKind::META_TARGETS ||
                              type == FoxHuntListKind::FLOCK_TARGETS
                                ? BT_SCAN_FOX_HUNT : WIFI_SCAN_SIG_STREN, PW_SKY);
    });
  }
  this->changeMenu(menu, true);
}

void MenuFunctions::buildWiFiFoxHuntMenu() {
  foxHuntMenu.list->clear();
  foxHuntMenu.parentMenu = &wifiSnifferMenu;
  this->addNodes(&foxHuntMenu, text09, TFTLIGHTGREY, 0, [this]() { this->changeMenu(foxHuntMenu.parentMenu, true); });
  this->addNodes(&foxHuntMenu, "APs", TFTLIME, WIFI, [this]() { buildFoxTargetList(FoxHuntListKind::AP_TARGETS); });
  this->addNodes(&foxHuntMenu, "Stations", TFTMAGENTA, WIFI, [this]() { buildFoxTargetList(FoxHuntListKind::APS_WITH_STATIONS); });
  this->addNodes(&foxHuntMenu, "WiFi Pineapples", TFTYELLOW, PINESCAN_SNIFF, [this]() { buildFoxTargetList(FoxHuntListKind::PINEAPPLE_TARGETS); });
  this->addNodes(&foxHuntMenu, "MultiSSID", TFTORANGE, MULTISSID_SNIFF, [this]() { buildFoxTargetList(FoxHuntListKind::MULTISSID_TARGETS); });
  this->changeMenu(&foxHuntMenu, true);
}

void MenuFunctions::buildBluetoothFoxHuntMenu() {
  foxHuntMenu.list->clear();
  foxHuntMenu.parentMenu = &bluetoothSnifferMenu;
  this->addNodes(&foxHuntMenu, text09, TFTLIGHTGREY, 0, [this]() { this->changeMenu(foxHuntMenu.parentMenu, true); });
  this->addNodes(&foxHuntMenu, "BLE Devices", TFTCYAN, BLUETOOTH, [this]() { buildFoxTargetList(FoxHuntListKind::BLE_TARGETS); });
  this->addNodes(&foxHuntMenu, "FindMy", TFTWHITE, BLUETOOTH, [this]() { buildFoxTargetList(FoxHuntListKind::FINDMY_TARGETS); });
  this->addNodes(&foxHuntMenu, "Flipper Zero", TFTORANGE, FLIPPER, [this]() { buildFoxTargetList(FoxHuntListKind::FLIPPER_TARGETS); });
  this->addNodes(&foxHuntMenu, "Meta", TFTWHITE, BLUETOOTH, [this]() { buildFoxTargetList(FoxHuntListKind::META_TARGETS); });
  this->addNodes(&foxHuntMenu, "Flock", TFTORANGE, FLOCK, [this]() { buildFoxTargetList(FoxHuntListKind::FLOCK_TARGETS); });
  this->changeMenu(&foxHuntMenu, true);
}
#endif // Pure Wardrive.

// Function to build the menus
void MenuFunctions::RunSetup()
{
  extern LinkedList<AccessPoint>* access_points;
  extern LinkedList<Station>* stations;
  extern LinkedList<AirTag>* airtags;
  extern LinkedList<IPAddress>* ipList;
  extern LinkedList<ProbeReqSsid>* probe_req_ssids;
  extern LinkedList<ssid>* ssids;
  extern LinkedList<BleDevice>* ble_devices;

  this->disable_touch = false;

  #if defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
    M5CardputerKeyboard.begin();
  #endif
   
  // root menu stuff
  mainMenu.list = new LinkedList<MenuNode>(); // Get list in first menu ready
  fullMenu.list = new LinkedList<MenuNode>();

  // Main menu stuff
  // Pure Wardrive: pentest menu allocs removed.
  deviceMenu.list = new LinkedList<MenuNode>();
  #ifdef HAS_GPS
    // PURE WARDRIVER: always allocate - the GPS menu must exist even
    // without a module so "GPS Detect" can find one plugged in later.
    gpsMenu.list = new LinkedList<MenuNode>();
    gpsInfoMenu.list = new LinkedList<MenuNode>();
  #endif

  // Device menu stuff
  failedUpdateMenu.list = new LinkedList<MenuNode>();
  updateMenu.list = new LinkedList<MenuNode>();
  settingsMenu.list = new LinkedList<MenuNode>();
  specSettingMenu.list = new LinkedList<MenuNode>();
  geofenceMenu.list = new LinkedList<MenuNode>();
  geofenceActionMenu.list = new LinkedList<MenuNode>();
  #ifdef HAS_MINI_SCREEN
    geofenceRadiusMenu.list = new LinkedList<MenuNode>();
  #endif
  infoMenu.list = new LinkedList<MenuNode>();
  // Pure Wardrive: pentest menu allocs removed.
  savedWifiMenu.list = nullptr;

  // WiFi HTML menu stuff
  miniKbMenu.list = new LinkedList<MenuNode>();
  #ifdef HAS_SD
    sdDeleteMenu.list = nullptr;
  #endif

  // Pure Wardrive: pentest menu allocs removed.

  #ifdef HAS_DIRECT_UPLOAD
    uploadLogsMenu.list = new LinkedList<MenuNode>();
    fileActionMenu.list = new LinkedList<MenuNode>();
  #endif

  // Work menu names
  mainMenu.name = "WARDRIVE";
  fullMenu.name = "Menu";
  // Pure Wardrive: pentest menu names removed.
  deviceMenu.name = text_table1[9];
  failedUpdateMenu.name = text_table1[11];
  updateMenu.name = text_table1[15];
  infoMenu.name = text_table1[17];
  settingsMenu.name = text_table1[18];
  geofenceMenu.name = "Geofences";
  geofenceActionMenu.name = "Geofence";
  #ifdef HAS_MINI_SCREEN
    geofenceRadiusMenu.name = "Radius (miles)";
  #endif
  // Pure Wardrive: pentest menu names removed.

  #ifdef HAS_DIRECT_UPLOAD
    uploadLogsMenu.name = "Upload";
    fileActionMenu.name = "File";
  #endif

  #ifdef HAS_GPS
    gpsMenu.name = "GPS";
    gpsInfoMenu.name = "GPS Data";
  #endif
  miniKbMenu.name = "Mini Keyboard";

  #ifdef HAS_SD
    sdDeleteMenu.name = "Delete SD Files";
  #endif

  // Pure Wardrive: pentest menus removed.

  // Build Main Menu - PURE WARDRIVER home (SCAN/SYNC/MENU)
  mainMenu.parentMenu = NULL;
  this->buildHomeMenu();

  // Full menu behind MENU button
  fullMenu.parentMenu = &mainMenu;
  this->addNodes(&fullMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(fullMenu.parentMenu, true);
  });
  #ifdef HAS_DIRECT_UPLOAD
    if (bootProfileIsMaster()) {
    this->addNodes(&fullMenu, "Upload", TFTCYAN, GENERAL_APPS, [this]() {
      display_obj.clearScreen();
      display_obj.tft.setTextWrap(false);
      display_obj.tft.setCursor(0, SCREEN_HEIGHT / 3);
      display_obj.tft.setTextColor(PW_SKY, PW_BG);
      display_obj.tft.println("Loading...");

      this->buildUploadFileMenu();

      this->changeMenu(&uploadLogsMenu, true);
    });
    } // bootProfileIsMaster
  #endif
  if (bootProfileIsMaster()) {
  this->addNodes(&fullMenu, "Manage Saved WiFi", TFTWHITE, SETTINGS, [this]() {
    this->buildSavedWifiMenu(false);
    this->changeMenu(&savedWifiMenu, true);
  });
  } // bootProfileIsMaster
  // PURE WARDRIVER (D3): neighbours from the WiFi node link - the
  // on-device sibling of the portal's NODE SHARE block.
  this->addNodes(&fullMenu, "Nodes", TFTCYAN, 255, [this]() {
    this->buildNodesMenu();
  });
  #ifdef HAS_LORA
    // PURE WARDRIVER: LoRa capture status (CP-ADV with the cap).
    this->addNodes(&fullMenu, "LoRa", TFTCYAN, 255, [this]() {
      this->buildLoraMenu();
    });
  #endif
  this->addNodes(&fullMenu, "Geofences", TFTGREEN, GPS_MENU, [this]() {
    this->buildGeofenceMenu();
  });
  #ifdef HAS_GPS
    // PURE WARDRIVER: entry without the module guard (see deviceMenu).
    this->addNodes(&fullMenu, "GPS", TFTRED, GPS_MENU, [this]() {
      this->changeMenu(&gpsMenu, true);
    });
  #endif
  // PURE WARDRIVER: opens deviceMenu (title "Device"), not settingsMenu —
  // label it accordingly so the path reads Menu > Device > Settings.
  this->addNodes(&fullMenu, "Device", TFTBLUE, DEVICE, [this]() {
    this->changeMenu(&deviceMenu, true);
  });
  this->addNodes(&fullMenu, text_table1[30], TFTLIGHTGREY, REBOOT, []() {
    ESP.restart();
  });

#if 0 // Pure Wardrive: pentest menu construction removed.
  // Build WiFi Menu
  wifiMenu.parentMenu = &mainMenu; // Main Menu is second menu parent
  this->addNodes(&wifiMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(wifiMenu.parentMenu, true);
  });
  this->addNodes(&wifiMenu, text_table1[31], TFTYELLOW, SNIFFERS, [this]() {
    this->changeMenu(&wifiSnifferMenu, true);
  });
  this->addNodes(&wifiMenu, "Scanners", TFTORANGE, SCANNERS, [this]() {
    this->changeMenu(&wifiScannerMenu, true);
  });
  /*#ifdef HAS_GPS
    this->addNodes(&wifiMenu, "Wardriving", TFTGREEN, NULL, BEACON_SNIFF, [this]() {
      this->changeMenu(&wardrivingMenu, true);
    });
  #endif*/
  this->addNodes(&wifiMenu, text_table1[33], TFTPURPLE, GENERAL_APPS, [this]() {
    this->changeMenu(&wifiGeneralMenu, true);
  });

  // Build WiFi scanner Menu
  wifiScannerMenu.parentMenu = &wifiMenu; // Main Menu is second menu parent
  this->addNodes(&wifiScannerMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(wifiScannerMenu.parentMenu, true);
  });
  this->addNodes(&wifiScannerMenu, "Ping Scan", TFTGREEN, SCANNERS, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_PING_SCAN, PW_SKY);
  });
  // The C5 implementation uses the active station netif with lwIP core
  // locking, so dual-band hardware supports the same ARP scanner.
  this->addNodes(&wifiScannerMenu, "ARP Scan", TFTCYAN, SCANNERS, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_ARP_SCAN, PW_SKY);
  });
  this->addNodes(&wifiScannerMenu, "Port Scan All", TFTMAGENTA, BEACON_LIST, [this](){
    // Add the back button
    wifiIPMenu.list->clear();
      this->addNodes(&wifiIPMenu, text09, TFTLIGHTGREY, 0, [this]() {
      this->changeMenu(wifiIPMenu.parentMenu, true);
    });

    // Populate the menu with buttons
    for (int i = 0; i < ipList->size(); i++) {
      // This is the menu node
      this->addNodes(&wifiIPMenu, ipList->get(i).toString().c_str(), TFTBLUE, 255, [this, i](){
        Serial.println("Selected: " + ipList->get(i).toString());
        wifi_scan_obj.current_scan_ip = ipList->get(i);
        display_obj.clearScreen();
        this->drawStatusBar();
        wifi_scan_obj.StartScan(WIFI_PORT_SCAN_ALL, PW_SKY);
      });
    }
    this->changeMenu(&wifiIPMenu, true);
  });
  this->addNodes(&wifiScannerMenu, "SSH Scan", TFTORANGE, SCANNERS, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_SCAN_SSH, PW_SKY);
  });
  this->addNodes(&wifiScannerMenu, "Telnet Scan", TFTRED, SCANNERS, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_SCAN_TELNET, PW_SKY);
  });
  this->addNodes(&wifiScannerMenu, "SMTP Scan", TFTWHITE, SCANNERS, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_SCAN_SMTP, PW_SKY);
  });
  this->addNodes(&wifiScannerMenu, "DNS Scan", TFTLIME, SCANNERS, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_SCAN_DNS, PW_SKY);
  });
  this->addNodes(&wifiScannerMenu, "HTTP Scan", TFTSKYBLUE, SCANNERS, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_SCAN_HTTP, PW_SKY);
  });
  this->addNodes(&wifiScannerMenu, "HTTPS Scan", TFTYELLOW, SCANNERS, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_SCAN_HTTPS, PW_SKY);
  });
  this->addNodes(&wifiScannerMenu, "RDP Scan", TFTPURPLE, SCANNERS, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_SCAN_RDP, PW_SKY);
  });

  // Build WiFi sniffer Menu
  wifiSnifferMenu.parentMenu = &wifiMenu; // Main Menu is second menu parent
  this->addNodes(&wifiSnifferMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(wifiSnifferMenu.parentMenu, true);
  });
  this->addNodes(&wifiSnifferMenu, text_table1[42], TFTCYAN, PROBE_SNIFF, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_SCAN_PROBE, PW_SKY);
  });
  this->addNodes(&wifiSnifferMenu, text_table1[43], TFTMAGENTA, BEACON_SNIFF, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_SCAN_AP, PW_VIOLET);
  });
  this->addNodes(&wifiSnifferMenu, text_table1[44], TFTRED, DEAUTH_SNIFF, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_SCAN_DEAUTH, PW_RED);
  });
  this->addNodes(&wifiSnifferMenu, "Packet Count", TFTORANGE, PACKET_MONITOR, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_SCAN_PACKET_RATE, TFT_ORANGE);
    wifi_scan_obj.renderPacketRate();
  });
  #ifdef HAS_ILI9341
    this->addNodes(&wifiSnifferMenu, text_table1[46], TFTVIOLET, EAPOL, [this]() {
      display_obj.clearScreen();
      this->drawStatusBar();
      wifi_scan_obj.StartScan(WIFI_SCAN_EAPOL, PW_VIOLET);
    });
    this->addNodes(&wifiSnifferMenu, text_table1[45], TFTBLUE, PACKET_MONITOR, [this]() {
      wifi_scan_obj.StartScan(WIFI_PACKET_MONITOR, PW_SKY);
    });
  #else // No touch
    this->addNodes(&wifiSnifferMenu, text_table1[46], TFTVIOLET, EAPOL, [this]() {
      display_obj.clearScreen();
      this->drawStatusBar();
      wifi_scan_obj.StartScan(WIFI_SCAN_EAPOL, PW_VIOLET);
    });
    this->addNodes(&wifiSnifferMenu, text_table1[45], TFTBLUE, PACKET_MONITOR, [this]() {
      display_obj.clearScreen();
      this->drawStatusBar();
      wifi_scan_obj.StartScan(WIFI_PACKET_MONITOR, PW_SKY);
    });
  #endif
  this->addNodes(&wifiSnifferMenu, "Channel Analyzer", TFTCYAN, PACKET_MONITOR, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    this->renderGraphUI(WIFI_SCAN_CHAN_ANALYZER);
    wifi_scan_obj.StartScan(WIFI_SCAN_CHAN_ANALYZER, PW_SKY);
  });
  this->addNodes(&wifiSnifferMenu, "Channel Summary", TFTORANGE, PACKET_MONITOR, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    this->renderGraphUI(WIFI_SCAN_CHAN_ACT);
    wifi_scan_obj.StartScan(WIFI_SCAN_CHAN_ACT, PW_SKY);
  });

  this->addNodes(&wifiSnifferMenu, text_table1[58], TFTWHITE, PACKET_MONITOR, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_SCAN_RAW_CAPTURE, PW_WHITE);
  });

  this->addNodes(&wifiSnifferMenu, text_table1[47], TFTRED, PWNAGOTCHI, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_SCAN_PWN, PW_RED);
  });
  
  this->addNodes(&wifiSnifferMenu, text_table1[63], TFTYELLOW, PINESCAN_SNIFF, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_SCAN_PINESCAN, TFT_YELLOW);
  });

  this->addNodes(&wifiSnifferMenu, text_table1[64], TFTORANGE, MULTISSID_SNIFF, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_SCAN_MULTISSID, TFT_ORANGE);
  });
  this->addNodes(&wifiSnifferMenu, "Scan AP/STA", TFTLIME, BEACON_SNIFF, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_SCAN_AP_STA, 0x97e0);
  });
  /*this->addNodes(&wifiSnifferMenu, "Fox Hunt", TFTCYAN, PACKET_MONITOR, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_SCAN_SIG_STREN, PW_SKY);
  });*/
  this->addNodes(&wifiSnifferMenu, "Fox Hunt", TFTCYAN, SCANNERS, [this]() {
    this->buildWiFiFoxHuntMenu();
  });
  this->addNodes(&wifiSnifferMenu, "MAC Monitor", TFTMAGENTA, SCANNERS, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_SCAN_DETECT_FOLLOW, PW_VIOLET);
  });
  this->addNodes(&wifiSnifferMenu, "SAE Commit", TFTLIME, EAPOL, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_SCAN_SAE_COMMIT, PW_EMERALD);
  });

  // Build Wardriving menu
  #ifdef HAS_GPS
    /*wardrivingMenu.parentMenu = &wifiMenu; // Main Menu is second menu parent
    this->addNodes(&wardrivingMenu, text09, TFTLIGHTGREY, NULL, 0, [this]() {
      this->changeMenu(wardrivingMenu.parentMenu, true);
    });*/
    if (gps_obj.getGpsModuleStatus()) {
      this->addNodes(&wifiSnifferMenu, "Wardrive", TFTGREEN, BEACON_SNIFF, [this]() {
        display_obj.clearScreen();
        this->drawStatusBar();
          wifi_scan_obj.StartScan(WIFI_SCAN_WAR_DRIVE, PW_SKY);
      });
    }
  #endif
  /*#ifdef HAS_GPS
    if (gps_obj.getGpsModuleStatus()) {
      this->addNodes(&wardrivingMenu, "Station Wardrive", TFTORANGE, NULL, PROBE_SNIFF, [this]() {
        display_obj.clearScreen();
        this->drawStatusBar();
        wifi_scan_obj.StartScan(WIFI_SCAN_STATION_WAR_DRIVE, TFT_ORANGE);
      });
    }
  #endif*/

  // Build WiFi attack menu
  wifiAttackMenu.parentMenu = &wifiMenu; // Main Menu is second menu parent
  this->addNodes(&wifiAttackMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(wifiAttackMenu.parentMenu, true);
  });
  this->addNodes(&wifiAttackMenu, text_table1[50], TFTRED, BEACON_LIST, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_ATTACK_BEACON_LIST, PW_RED);
  });
  this->addNodes(&wifiAttackMenu, text_table1[51], TFTORANGE, BEACON_SPAM, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_ATTACK_BEACON_SPAM, TFT_ORANGE);
  });
  this->addNodes(&wifiAttackMenu, text1_67, TFTCYAN, FUNNY_BEACON, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_ATTACK_FUNNY_BEACON, PW_SKY);
  });
  this->addNodes(&wifiAttackMenu, text_table1[52], TFTYELLOW, RICK_ROLL, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_ATTACK_RICK_ROLL, TFT_YELLOW);
  });
  this->addNodes(&wifiAttackMenu, text_table1[53], TFTRED, PROBE_SNIFF, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_ATTACK_AUTH, PW_RED);
  });
  this->addNodes(&wifiAttackMenu, "Evil Portal", TFTORANGE, BEACON_SNIFF, [this]() {

    wifiAPMenu.list->clear();
    ssidsMenu.list->clear();

    wifiAPMenu.parentMenu = &evilPortalMenu;
    ssidsMenu.parentMenu = &evilPortalMenu;

    this->addNodes(&wifiAPMenu, text09, TFTLIGHTGREY, 0, [this]() {
      this->changeMenu(wifiAPMenu.parentMenu, true);
    });
    this->addNodes(&ssidsMenu, text09, TFTLIGHTGREY, 0, [this]() {
      this->changeMenu(ssidsMenu.parentMenu, true);
    });

    // Get AP list ready
    for (int i = 0; i < access_points->size(); i++) {
      // This is the menu node
      this->addNodes(&wifiAPMenu, access_points->get(i).essid.c_str(), TFTCYAN, 255, [this, i](){
        if (evil_portal_obj.setAP(access_points->get(i).essid)) {
          AccessPoint new_ap = access_points->get(i);
          new_ap.selected = true;
          access_points->set(i, new_ap);

          evil_portal_obj.ap_index = i;

          display_obj.clearScreen();
          this->drawStatusBar();
          wifi_scan_obj.StartScan(WIFI_SCAN_EVIL_PORTAL, TFT_ORANGE);
          wifi_scan_obj.setMac();
        }
        else
          this->changeMenu(&evilPortalMenu, true);
      });
    }

    for (int i = 0; i < ssids->size(); i++) {
      // This is the menu node
      this->addNodes(&ssidsMenu, ssids->get(i).essid.c_str(), TFTCYAN, 255, [this, i](){
        if (evil_portal_obj.setAP(ssids->get(i).essid)) {
          display_obj.clearScreen();
          this->drawStatusBar();
          wifi_scan_obj.StartScan(WIFI_SCAN_EVIL_PORTAL, TFT_ORANGE);
          wifi_scan_obj.setMac();
        }
        else
          this->changeMenu(&evilPortalMenu, true);
      });
    }
    this->changeMenu(&evilPortalMenu, true);
  });
  this->addNodes(&wifiAttackMenu, text_table1[54], TFTRED, DEAUTH_SNIFF, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_ATTACK_DEAUTH, PW_RED);
  });
  this->addNodes(&wifiAttackMenu, text_table1[57], TFTMAGENTA, BEACON_LIST, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_ATTACK_AP_SPAM, PW_VIOLET);
  });
  this->addNodes(&wifiAttackMenu, text_table1[62], TFTRED, DEAUTH_SNIFF, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_ATTACK_DEAUTH_TARGETED, TFT_ORANGE);
  });

  this->addNodes(&wifiAttackMenu, "Karma", TFTORANGE, KEYBOARD_ICO, [this](){
    // Add the back button
    selectProbeSSIDsMenu.list->clear();
    this->addNodes(&selectProbeSSIDsMenu, text09, TFTLIGHTGREY, 0, [this]() {
      this->changeMenu(&wifiAttackMenu, true);
    });

    // Populate the menu with buttons
    for (int i = 0; i < probe_req_ssids->size(); i++) {
      // This is the menu node
      this->addNodes(&selectProbeSSIDsMenu, probe_req_ssids->get(i).essid.c_str(), TFTCYAN, 255, [this, i](){
        if (evil_portal_obj.setAP(probe_req_ssids->get(i).essid)) {
          display_obj.clearScreen();
          this->drawStatusBar();
          wifi_scan_obj.StartScan(WIFI_SCAN_EVIL_PORTAL, TFT_ORANGE);
          wifi_scan_obj.setMac();
        }
        else
          this->changeMenu(&wifiAttackMenu, true);
      });
    }
    this->changeMenu(&selectProbeSSIDsMenu, true);
  });

  this->addNodes(&wifiAttackMenu, "Bad Msg", TFTRED, DEAUTH_SNIFF, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_ATTACK_BAD_MSG, PW_RED);
  });
  this->addNodes(&wifiAttackMenu, "Bad Msg Targeted", TFTYELLOW, DEAUTH_SNIFF, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_ATTACK_BAD_MSG_TARGETED, TFT_YELLOW);
  });
  this->addNodes(&wifiAttackMenu, "Assoc Sleep", TFTRED, DEAUTH_SNIFF, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_ATTACK_SLEEP, PW_RED);
  });
  this->addNodes(&wifiAttackMenu, "Assoc Sleep Targ", TFTMAGENTA, DEAUTH_SNIFF, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_ATTACK_SLEEP_TARGETED, PW_VIOLET);
  });
  this->addNodes(&wifiAttackMenu, "SAE Commit Flood", TFTLIME, EAPOL, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_ATTACK_SAE_COMMIT, PW_EMERALD);
  });
  this->addNodes(&wifiAttackMenu, "Channel Switch", TFTORANGE, BEACON_LIST, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_ATTACK_CSA, PW_EMERALD);
  });
  this->addNodes(&wifiAttackMenu, "Quiet Time", TFTRED, BEACON_LIST, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(WIFI_ATTACK_QUIET, PW_EMERALD);
  });

  evilPortalMenu.parentMenu = &wifiAttackMenu;
  this->addNodes(&evilPortalMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(evilPortalMenu.parentMenu, true);
  });
  this->addNodes(&evilPortalMenu, "AP Config", TFTMAGENTA, SD_UPDATE, [this]() {
    if (evil_portal_obj.setAPFromConfig()) {
      display_obj.clearScreen();
      this->drawStatusBar();
      wifi_scan_obj.StartScan(WIFI_SCAN_EVIL_PORTAL, PW_VIOLET);
      wifi_scan_obj.setMac();
    }
    else
      this->changeMenu(&evilPortalMenu, true);
  });
  this->addNodes(&evilPortalMenu, "Access Points", TFTGREEN, BEACON_SNIFF, [this]() {
    this->changeMenu(&wifiAPMenu, true);
  });
  this->addNodes(&evilPortalMenu, "User SSIDs", TFTCYAN, PROBE_SNIFF, [this]() {
    this->changeMenu(&ssidsMenu, true);
  });

  // Build WiFi General menu
  wifiGeneralMenu.parentMenu = &wifiMenu;
  this->addNodes(&wifiGeneralMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(wifiGeneralMenu.parentMenu, true);
  });
  this->addNodes(&wifiGeneralMenu, text_table1[27], TFTSKYBLUE, GENERATE, [this]() {
    this->changeMenu(&generateSSIDsMenu, true);
    wifi_scan_obj.RunGenerateSSIDs();
  });

	//Add Select probe ssid
  this->addNodes(&wifiGeneralMenu, text_table1[65], TFTCYAN, KEYBOARD_ICO, [this]() {
    selectProbeSSIDsMenu.list->clear();

    // Add the back button
    this->addNodes(&selectProbeSSIDsMenu, text09, TFTLIGHTGREY, 0, [this]() {
      this->changeMenu(&wifiGeneralMenu, true);

      // TODO: TBD - Should probe_req_ssids have it´s own life and override ap.config and/or ssids -list for EP?
      // If so, then we should not add selected ssids to ssids list

      // Add selected ssid names to ssids list when clicking back button
      if (probe_req_ssids->size() > 0) {

        //TODO: TBD - Clear ssids list before adding new ones??

        for (int i = 0; i < probe_req_ssids->size(); i++) {
          ProbeReqSsid cur_probe_ssid = probe_req_ssids->get(i);
          if (cur_probe_ssid.selected) {
            bool ssidExists = false;
            for (int i = 0; i < ssids->size(); i++) {
              if (ssids->get(i).essid == cur_probe_ssid.essid) {
                ssidExists = true;
                break;
              }
            }
            if (!ssidExists) {
              wifi_scan_obj.addSSID(cur_probe_ssid.essid);
            }
          }
        }
      }
    });

    // Populate the menu with buttons
    for (int i = 0; i < probe_req_ssids->size(); i++) {
      ProbeReqSsid cur_ssid = probe_req_ssids->get(i);
      // This is the menu node
      String button_name = "[" + String(cur_ssid.requests) + "]" + cur_ssid.essid;
      this->addNodes(
        &selectProbeSSIDsMenu,
        button_name.c_str(),
        TFTCYAN,
        255,
        [this, i]() {
          ProbeReqSsid new_ssid = probe_req_ssids->get(i);
          new_ssid.selected = !probe_req_ssids->get(i).selected;

          // Change selection status of menu node
          MenuNode new_node = current_menu->list->get(i + 1);
          new_node.selected = !current_menu->list->get(i + 1).selected;
          current_menu->list->set(i + 1, new_node);

          probe_req_ssids->set(i, new_ssid);
        },
        probe_req_ssids->get(i).selected);
    }
    this->changeMenu(&selectProbeSSIDsMenu, true);
  });

  clearSSIDsMenu.parentMenu = &wifiGeneralMenu;

  #ifdef HAS_ILI9341
    this->addNodes(&wifiGeneralMenu, text_table1[1], TFTNAVY, KEYBOARD_ICO, [this](){
      char ssidBuf[64] = {0};
      bool keep_going = true;
      while (keep_going) {
        display_obj.clearScreen(); 
        if (keyboardInput(ssidBuf, sizeof(ssidBuf), "Enter SSID")) {
          if (ssidBuf[0] != 0)
            wifi_scan_obj.addSSID(String(ssidBuf));
          for (int i = 0; i < 64; i++)
            ssidBuf[i] = NULL;
        }
        else
          keep_going = false;
      }

      this->changeMenu(current_menu);
    });
  #endif
  #if (!defined(HAS_ILI9341) && defined(HAS_BUTTONS))
    this->addNodes(&wifiGeneralMenu, text_table1[1], TFTNAVY, KEYBOARD_ICO, [this](){
      this->changeMenu(&miniKbMenu, true);
      #ifdef HAS_MINI_KB
        this->miniKeyboard(&miniKbMenu);
      #endif
    });
  #endif
  this->addNodes(&wifiGeneralMenu, text_table1[28], TFTSILVER, CLEAR_ICO, [this]() {
    this->changeMenu(&clearSSIDsMenu, true);
    wifi_scan_obj.RunClearSSIDs();
  });
  this->addNodes(&wifiGeneralMenu, text_table1[29], TFTDARKGREY, CLEAR_ICO, [this]() {
    this->changeMenu(&clearAPsMenu, true);
    wifi_scan_obj.RunClearAPs();
  });
  this->addNodes(&wifiGeneralMenu, text_table1[60], TFTBLUE, CLEAR_ICO, [this]() {
    this->changeMenu(&clearAPsMenu, true);
    wifi_scan_obj.RunClearStations();
  });
  //#else // Mini EP HTML select
    this->addNodes(&wifiGeneralMenu, "Select EP HTML File", TFTCYAN, KEYBOARD_ICO, [this](){
      // Add the back button
      htmlMenu.list->clear();
        this->addNodes(&htmlMenu, text09, TFTLIGHTGREY, 0, [this]() {
        this->changeMenu(htmlMenu.parentMenu, true);
      });

      // Populate the menu with buttons
      for (int i = 0; i < evil_portal_obj.html_files->size(); i++) {
        // This is the menu node
        this->addNodes(&htmlMenu, evil_portal_obj.html_files->get(i).c_str(), TFTCYAN, 255, [this, i](){
          evil_portal_obj.selected_html_index = i;
          evil_portal_obj.target_html_name = evil_portal_obj.html_files->get(evil_portal_obj.selected_html_index);
          Serial.println("Set Evil Portal HTML as " + evil_portal_obj.target_html_name);
          evil_portal_obj.using_serial_html = false;
          this->changeMenu(htmlMenu.parentMenu, true);
          return;
        });
      }
      this->changeMenu(&htmlMenu, true);
    });

    //#if (!defined(HAS_ILI9341) && defined(HAS_BUTTONS))
      miniKbMenu.parentMenu = &wifiGeneralMenu;
      #if !defined(MARAUDER_CARDPUTER) && !defined(MARAUDER_CARDPUTER_ADV)
        this->addNodes(&miniKbMenu, "a", TFTCYAN, 0, [this]() {
          this->changeMenu(miniKbMenu.parentMenu, true);
        });
      #endif
    //#endif

    htmlMenu.parentMenu = &wifiGeneralMenu;
    this->addNodes(&htmlMenu, text09, TFTLIGHTGREY, 0, [this]() {
      this->changeMenu(htmlMenu.parentMenu, true);
    });

    // Select APs on Mini
    this->addNodes(&wifiGeneralMenu, "Select APs", TFTNAVY, KEYBOARD_ICO, [this](){
      wifiAPMenu.parentMenu = &wifiGeneralMenu;
      // Add the back button
      wifiAPMenu.list->clear();
        this->addNodes(&wifiAPMenu, text09, TFTLIGHTGREY, 0, [this]() {
        this->changeMenu(wifiAPMenu.parentMenu, true);
      });

      this->addNodes(&wifiAPMenu, "Select ALL", TFTGREEN, 255, [this](){

        for (int x = 0; x < access_points->size(); x++) {
          AccessPoint new_ap = access_points->get(x);
          new_ap.selected = !access_points->get(x).selected;
          access_points->set(x, new_ap);

          MenuNode new_node = current_menu->list->get(x + 2);
          new_node.selected = !current_menu->list->get(x + 2).selected;
          current_menu->list->set(x + 2, new_node);
        }

        this->changeMenu(current_menu, true);

      });

      // Populate the menu with buttons
      for (int i = 0; i < access_points->size(); i++) {
        // This is the menu node
        this->addNodes(&wifiAPMenu, access_points->get(i).essid.c_str(), TFTCYAN, 255, [this, i](){
        AccessPoint new_ap = access_points->get(i);
        new_ap.selected = !access_points->get(i).selected;

        // Change selection status of menu node
        MenuNode new_node = current_menu->list->get(i + 2);
        new_node.selected = !current_menu->list->get(i + 2).selected;
        current_menu->list->set(i + 2, new_node);

        access_points->set(i, new_ap);
        }, access_points->get(i).selected);
      }
      this->changeMenu(&wifiAPMenu, true);
    });

    this->addNodes(&wifiGeneralMenu, "View AP Info", TFTCYAN, KEYBOARD_ICO, [this](){
      wifiAPMenu.parentMenu = &wifiGeneralMenu;
      
      // Add the back button
      wifiAPMenu.list->clear();
        this->addNodes(&wifiAPMenu, text09, TFTLIGHTGREY, 0, [this]() {
        this->changeMenu(wifiAPMenu.parentMenu, true);
      });

      // Populate the menu with buttons
      for (int i = 0; i < access_points->size(); i++) {
        // This is the menu node
        this->addNodes(&wifiAPMenu, access_points->get(i).essid.c_str(), TFTCYAN, 255, [this, i](){
          this->changeMenu(&apInfoMenu, true);
          wifi_scan_obj.RunAPInfo(i);
        });
      }
      this->changeMenu(&wifiAPMenu, true);
    });

    apInfoMenu.parentMenu = &wifiAPMenu;
    this->addNodes(&apInfoMenu, text09, TFTLIGHTGREY, 0, [this]() {
      this->changeMenu(apInfoMenu.parentMenu, true);
    });

    wifiAPMenu.parentMenu = &wifiGeneralMenu;
    this->addNodes(&wifiAPMenu, text09, TFTLIGHTGREY, 0, [this]() {
      this->changeMenu(wifiAPMenu.parentMenu, true);
    });

    wifiIPMenu.parentMenu = &wifiScannerMenu;
    this->addNodes(&wifiIPMenu, text09, TFTLIGHTGREY, 0, [this]() {
      this->changeMenu(wifiIPMenu.parentMenu, true);
    });


    // Select Stations on Mini v2
    this->addNodes(&wifiGeneralMenu, "Select Stations", TFTCYAN, KEYBOARD_ICO, [this](){
      wifiAPMenu.parentMenu = &wifiGeneralMenu;

      wifiAPMenu.list->clear();
        this->addNodes(&wifiAPMenu, text09, TFTLIGHTGREY, 0, [this]() {
        this->changeMenu(wifiAPMenu.parentMenu, true);
      });

      int menu_limit = access_points->size();


      for (int i = 0; i < menu_limit; i++) {
        wifiStationMenu.list->clear();
        this->addNodes(&wifiAPMenu, access_points->get(i).essid.c_str(), TFTCYAN, 255, [this, i](){

          wifiStationMenu.list->clear();

          wifiStationMenu.parentMenu = &wifiAPMenu;

          // Add back button to the APs
          this->addNodes(&wifiStationMenu, text09, TFTLIGHTGREY, 0, [this]() {
            this->changeMenu(wifiStationMenu.parentMenu, true);
          });

          this->addNodes(&wifiStationMenu, "Select ALL", TFTGREEN, 255, [this, i](){

            for (int y = 0; y < access_points->get(i).stations->size(); y++) {
              int cur_ap_sta_inx = access_points->get(i).stations->get(y);
              Station new_sta = stations->get(cur_ap_sta_inx);
              new_sta.selected = !stations->get(cur_ap_sta_inx).selected;

              // Change selection status of menu node
              MenuNode new_node = current_menu->list->get(y + 2);
              new_node.selected = !current_menu->list->get(y + 2).selected;
              current_menu->list->set(y + 2, new_node);

              stations->set(cur_ap_sta_inx, new_sta);
            }

            this->changeMenu(current_menu, true);

          });

          // Add the AP's stations to the specific AP menu
          for (int x = 0; x < access_points->get(i).stations->size(); x++) {
            int cur_ap_sta = access_points->get(i).stations->get(x);

            this->addNodes(&wifiStationMenu, macToString(stations->get(cur_ap_sta)).c_str(), TFTCYAN, 255, [this, i, cur_ap_sta, x](){
            Station new_sta = stations->get(cur_ap_sta);
            new_sta.selected = !stations->get(cur_ap_sta).selected;

            // Change selection status of menu node
            MenuNode new_node = current_menu->list->get(x + 2);
            new_node.selected = !current_menu->list->get(x + 2).selected;
            current_menu->list->set(x + 2, new_node);

            stations->set(cur_ap_sta, new_sta);
            }, stations->get(cur_ap_sta).selected);
          }

          // Final change menu to the menu of Stations
          this->changeMenu(&wifiStationMenu, true);
          
        }, false);
      }
      this->changeMenu(&wifiAPMenu, true);
    });

    this->addNodes(&wifiGeneralMenu, "Join WiFi", TFTWHITE, KEYBOARD_ICO, [this](){

      wifiAPMenu.parentMenu = &wifiGeneralMenu;

      // Add the back button
      wifiAPMenu.list->clear();
        this->addNodes(&wifiAPMenu, text09, TFTLIGHTGREY, 0, [this]() {
        this->changeMenu(wifiAPMenu.parentMenu, true);
      });

      // Populate the menu with buttons
      for (int i = 0; i < access_points->size(); i++) {
        // This is the menu node
        this->addNodes(&wifiAPMenu, access_points->get(i).essid.c_str(), TFTCYAN, 255, [this, i](){
          // Join WiFi using mini keyboard
          #ifdef HAS_MINI_KB
            this->changeMenu(&miniKbMenu, true);
            String password = this->miniKeyboard(&miniKbMenu, true);
            if (password != "") {
              Serial.println("Using SSID: " + (String)access_points->get(i).essid);
              wifi_scan_obj.currentScanMode = LV_JOIN_WIFI;
              wifi_scan_obj.StartScan(LV_JOIN_WIFI, TFT_YELLOW); 
              wifi_scan_obj.joinWiFi(access_points->get(i).essid, password);
              if (wifi_scan_obj.hasPendingWifiCredential()) {
                this->buildSavedWifiMenu(true);
                this->changeMenu(&savedWifiMenu, true);
              }
              else {
                this->changeMenu(current_menu, true);
              }
            }
          #endif

          // Join WiFi using touch screen keyboard
          #ifdef HAS_TOUCH
            char passwordBuf[64] = {0};  // or prefill with existing SSID
            if (keyboardInput(passwordBuf, sizeof(passwordBuf), "Enter Password")) {
              wifi_scan_obj.joinWiFi(access_points->get(i).essid, String(passwordBuf), true);
              if (wifi_scan_obj.hasPendingWifiCredential()) {
                this->buildSavedWifiMenu(true);
                this->changeMenu(&savedWifiMenu, true);
                return;
              }
            }

            this->changeMenu(&wifiGeneralMenu, true);
          #endif
        });
      }
      this->changeMenu(&wifiAPMenu, true);
    });

    this->addNodes(&wifiGeneralMenu, "Join Saved WiFi", TFTWHITE, KEYBOARD_ICO, [this](){
      wifi_scan_obj.joinSavedWiFi(true);
      this->changeMenu(&wifiGeneralMenu, true);
    });

    this->addNodes(&wifiGeneralMenu, "Manage Saved WiFi", TFTWHITE, SETTINGS, [this](){
      this->buildSavedWifiMenu(false);
      this->changeMenu(&savedWifiMenu, true);
    });

    this->addNodes(&wifiGeneralMenu, "Start AP", TFTGREEN, KEYBOARD_ICO, [this](){
      ssidsMenu.parentMenu = &wifiGeneralMenu;

      // Add the back button
      ssidsMenu.list->clear();
        this->addNodes(&ssidsMenu, text09, TFTLIGHTGREY, 0, [this]() {
        this->changeMenu(ssidsMenu.parentMenu, true);
      });

      // Populate the menu with buttons
      for (int i = 0; i < ssids->size(); i++) {
        // This is the menu node
        this->addNodes(&ssidsMenu, ssids->get(i).essid.c_str(), TFTCYAN, 255, [this, i](){
          // Join WiFi using mini keyboard
          #ifdef HAS_MINI_KB
            this->changeMenu(&miniKbMenu, true);
            String password = this->miniKeyboard(&miniKbMenu, true);
            if (password != "") {
              Serial.println("Using SSID: " + (String)ssids->get(i).essid);
              wifi_scan_obj.currentScanMode = LV_JOIN_WIFI;
              wifi_scan_obj.StartScan(LV_JOIN_WIFI, TFT_YELLOW); 
              wifi_scan_obj.startWiFi(ssids->get(i).essid, password);
              this->changeMenu(current_menu, true);
            }
          #endif

          // Join WiFi using touch screen keyboard
          #ifdef HAS_TOUCH
            char passwordBuf[64] = {0};  // or prefill with existing SSID
            if (keyboardInput(passwordBuf, sizeof(passwordBuf), "Enter Password")) {
              Serial.println("Using SSID: " + (String)ssids->get(i).essid);
              wifi_scan_obj.startWiFi(ssids->get(i).essid, String(passwordBuf));
            }

            this->changeMenu(&wifiGeneralMenu, false);
          #endif
        });
      }
      this->changeMenu(&ssidsMenu, true);
    });

    this->addNodes(&wifiGeneralMenu, "Host AP Info", TFTGREEN, BEACON_SNIFF, [this]() {
      display_obj.clearScreen();
      this->drawStatusBar();
      wifi_scan_obj.StartScan(WIFI_SCAN_DISPLAY_AP_INFO, PW_EMERALD);
    });

    wifiStationMenu.parentMenu = &ssidsMenu;
    this->addNodes(&wifiStationMenu, text09, TFTLIGHTGREY, 0, [this]() {
      this->changeMenu(wifiStationMenu.parentMenu, true);
    });

  this->addNodes(&wifiGeneralMenu, "Set MACs", TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(&setMacMenu, true);
  });

  this->addNodes(&wifiGeneralMenu, "Shutdown WiFi", TFTRED, 0, [this]() {
    WiFi.softAPdisconnect(true); // Also shut down the SoftAP if it is running
	WiFi.disconnect(true);
    delay(100);
    wifi_scan_obj.StartScan(WIFI_SCAN_OFF, PW_RED);
    this->changeMenu(current_menu, true);
  });
  
  #ifdef HAS_DIRECT_UPLOAD
    if (bootProfileIsMaster()) {
    this->addNodes(&wifiGeneralMenu, "Upload Wardrive Logs", TFTGREEN, 0, [this]() {
      display_obj.clearScreen();
      display_obj.tft.setTextWrap(false);
      display_obj.tft.setCursor(0, SCREEN_HEIGHT / 3);
      display_obj.tft.setTextColor(PW_SKY, PW_BG);
      display_obj.tft.println("Loading...");

      this->buildUploadFileMenu();

      this->changeMenu(&uploadLogsMenu, true);
    });
    } // bootProfileIsMaster

    uploadAllMenu.parentMenu = &uploadLogsMenu;
    this->addNodes(&uploadAllMenu, text09, TFTLIGHTGREY, 0, [this]() {
      this->changeMenu(uploadAllMenu.parentMenu, true);
    });
    this->addNodes(&uploadAllMenu, "WiGLE", TFTLIGHTGREY, 0, [this]() {
      display_obj.tft.setTextColor(PW_SKY, PW_BG);

      if (settings_obj.getSavedWifiCount() == 0) {
        display_obj.clearScreen();
        display_obj.tft.setTextWrap(true);
        display_obj.tft.setCursor(0, SCREEN_HEIGHT / 3);
        display_obj.tft.println("WiFi Credentials Empty.");
        display_obj.tft.println("Returning...");
        display_obj.tft.setTextWrap(false);
      }
      else {
        if (!wifi_scan_obj.joinSavedWiFi(true)) {
          display_obj.clearScreen();
          display_obj.tft.setTextWrap(true);
          display_obj.tft.setCursor(0, SCREEN_HEIGHT / 3);
          display_obj.tft.println("Could not connect to WiFi.");
          display_obj.tft.println("Returning...");
          display_obj.tft.setTextWrap(false);
        }
        else {
          delay(1000);
          for (int i = 0; i < sd_obj.sd_files->size(); i++) {
            if (sd_obj.sd_files->get(i).startsWith("wardrive_") || sd_obj.sd_files->get(i).startsWith("wigle-")) {
              if (!sd_obj.sd_files->get(i).endsWith(".wigle") && !sd_obj.sd_files->get(i).endsWith(".wdg") && !sd_obj.sd_files->get(i).endsWith(".wrd") && !sd_obj.sd_files->get(i).endsWith(".gpx")) {
                Serial.println("Uploading " + sd_obj.sd_files->get(i) + "...");
                if (wifi_scan_obj.uploadFile("/" + sd_obj.sd_files->get(i), true, WIGLE_UPLOAD)) {
                  display_obj.clearScreen();
                  display_obj.showCenterText("WiGLE OK", TFT_HEIGHT / 2);
                } else {
                  display_obj.clearScreen();
                  display_obj.showCenterText("WiGLE failed", TFT_HEIGHT / 2);
                }
              }
            }
          }
          WiFi.disconnect(true);
          delay(100);
          wifi_scan_obj.StartScan(WIFI_SCAN_OFF, PW_RED);
        }
      }

      delay(2000);

      this->changeMenu(uploadAllMenu.parentMenu, true);
    });
    this->addNodes(&uploadAllMenu, "WDGWars", TFTLIGHTGREY, 0, [this]() {
      display_obj.tft.setTextColor(PW_SKY, PW_BG);

      if (settings_obj.getSavedWifiCount() == 0) {
        display_obj.clearScreen();
        display_obj.tft.setTextWrap(true);
        display_obj.tft.setCursor(0, SCREEN_HEIGHT / 3);
        display_obj.tft.println("WiFi Credentials Empty.");
        display_obj.tft.println("Returning...");
        display_obj.tft.setTextWrap(false);
      }
      else {
        if (!wifi_scan_obj.joinSavedWiFi(true)) {
          display_obj.clearScreen();
          display_obj.tft.setTextWrap(true);
          display_obj.tft.setCursor(0, SCREEN_HEIGHT / 3);
          display_obj.tft.println("Could not connect to WiFi.");
          display_obj.tft.println("Returning...");
          display_obj.tft.setTextWrap(false);
        }
        else {
          delay(1000);
          for (int i = 0; i < sd_obj.sd_files->size(); i++) {
            if (sd_obj.sd_files->get(i).startsWith("wardrive_") || sd_obj.sd_files->get(i).startsWith("wigle-")) {
              if (!sd_obj.sd_files->get(i).endsWith(".wigle") && !sd_obj.sd_files->get(i).endsWith(".wdg") && !sd_obj.sd_files->get(i).endsWith(".wrd") && !sd_obj.sd_files->get(i).endsWith(".gpx")) {
                Serial.println("Uploading " + sd_obj.sd_files->get(i) + "...");
                if (wifi_scan_obj.uploadFile("/" + sd_obj.sd_files->get(i), true, WDG_UPLOAD)) {
                  display_obj.clearScreen();
                  display_obj.showCenterText("WDG OK", TFT_HEIGHT / 2);
                } else {
                  display_obj.clearScreen();
                  display_obj.showCenterText("WDG failed", TFT_HEIGHT / 2);
                }
              }
            }
          }
          WiFi.disconnect(true);
          delay(100);
          wifi_scan_obj.StartScan(WIFI_SCAN_OFF, PW_RED);
        }
      }

      delay(2000);

      this->changeMenu(uploadAllMenu.parentMenu, true);
    });
    this->addNodes(&uploadAllMenu, "Wardrift", TFTLIGHTGREY, 0, [this]() {
      this->uploadBulkFiles(WARDRIFT_UPLOAD, "Wardrift OK", "Wardrift failed");
      delay(2000);

      this->changeMenu(uploadAllMenu.parentMenu, true);
    });
    this->addNodes(&uploadAllMenu, "All", TFTLIGHTGREY, 0, [this]() {
      this->uploadBulkFiles(ALL_UPLOAD, "Upload OK", "Upload failed");
      delay(2000);

      this->changeMenu(uploadAllMenu.parentMenu, true);
    });

    deleteAllMenu.parentMenu = &uploadLogsMenu;
    this->addNodes(&deleteAllMenu, "No", TFTLIGHTGREY, 0, [this]() {
      this->changeMenu(deleteAllMenu.parentMenu, true);
    });
    this->addNodes(&deleteAllMenu, "Yes", TFTRED, 0, [this]() {
      display_obj.tft.setTextColor(TFT_ORANGE, PW_BG);

      display_obj.clearScreen();

      display_obj.showCenterText("Deleting logs...", TFT_HEIGHT / 2, true);

      for (int i = 0; i < sd_obj.sd_files->size(); i++) {
        if (sd_obj.sd_files->get(i).startsWith("wardrive_") || sd_obj.sd_files->get(i).startsWith("wigle-")) {
          if (sd_obj.removeFile("/" + sd_obj.sd_files->get(i))) {
            Serial.println("Removed file: " + sd_obj.sd_files->get(i));
            sd_obj.removeFile("/" + sd_obj.sd_files->get(i) + ".wdg");
            sd_obj.removeFile("/" + sd_obj.sd_files->get(i) + ".wigle");
          }
          else {
            Serial.println("Could not remove file: " + sd_obj.sd_files->get(i));
          }
        }
      }
      display_obj.clearScreen();

      display_obj.showCenterText("Logs removed", TFT_HEIGHT / 2, true);

      delay(2000);

      this->buildUploadFileMenu();

      this->changeMenu(&uploadLogsMenu, true);
    });

    actionMenu.parentMenu = &uploadLogsMenu;
    this->addNodes(&actionMenu, text09, TFTLIGHTGREY, 0, [this]() {
      this->changeMenu(actionMenu.parentMenu, true);
    });
    this->addNodes(&actionMenu, "WiGLE", TFTLIGHTGREY, 0, [this]() {
      display_obj.tft.setTextColor(PW_SKY, PW_BG);

      if (settings_obj.getSavedWifiCount() == 0) {
        display_obj.clearScreen();
        display_obj.tft.setTextWrap(true);
        display_obj.tft.setCursor(0, SCREEN_HEIGHT / 3);
        display_obj.tft.println("WiFi Credentials Empty.");
        display_obj.tft.println("Returning...");
        display_obj.tft.setTextWrap(false);
      }
      else {
        if (!wifi_scan_obj.joinSavedWiFi(true)) {
          display_obj.clearScreen();
          display_obj.tft.setTextWrap(true);
          display_obj.tft.setCursor(0, SCREEN_HEIGHT / 3);
          display_obj.tft.setTextColor(PW_SKY, PW_BG);
          display_obj.tft.println("Could not connect to WiFi.");
          display_obj.tft.println("Returning...");
          display_obj.tft.setTextWrap(false);
        }
        else {
          delay(1000);
          Serial.println("Uploading " + sd_obj.selected_file_name + "...");
          if (wifi_scan_obj.uploadFile("/" + sd_obj.selected_file_name, true, WIGLE_UPLOAD)) {
            display_obj.clearScreen();
            display_obj.showCenterText("WiGLE OK", TFT_HEIGHT / 2, true);
          } else {
            display_obj.clearScreen();
            display_obj.showCenterText("WiGLE failed", TFT_HEIGHT / 2, true);
          }

          WiFi.disconnect(true);
          delay(100);
          wifi_scan_obj.StartScan(WIFI_SCAN_OFF, PW_RED);
        }
      }

      delay(2000);

      this->changeMenu(&actionMenu, true);
    });
    this->addNodes(&actionMenu, "WDGWars", TFTLIGHTGREY, 0, [this]() {
      display_obj.tft.setTextColor(PW_SKY, PW_BG);

      if (settings_obj.getSavedWifiCount() == 0) {
        display_obj.clearScreen();
        display_obj.tft.setTextWrap(true);
        display_obj.tft.setCursor(0, SCREEN_HEIGHT / 3);
        display_obj.tft.println("WiFi Credentials Empty.");
        display_obj.tft.println("Returning...");
        display_obj.tft.setTextWrap(false);
      }
      else {
        if (!wifi_scan_obj.joinSavedWiFi(true)) {
          display_obj.clearScreen();
          display_obj.tft.setTextWrap(true);
          display_obj.tft.setCursor(0, SCREEN_HEIGHT / 3);
          display_obj.tft.println("Could not connect to WiFi.");
          display_obj.tft.println("Returning...");
          display_obj.tft.setTextWrap(false);
        }
        else {
          delay(1000);
          Serial.println("Uploading " + sd_obj.selected_file_name + "...");
          if (wifi_scan_obj.uploadFile("/" + sd_obj.selected_file_name, true, WDG_UPLOAD)) {
            display_obj.clearScreen();
            display_obj.showCenterText("WDG OK", TFT_HEIGHT / 2, true);
          } else {
            display_obj.clearScreen();
            display_obj.showCenterText("WDG failed", TFT_HEIGHT / 2, true);
          }

          WiFi.disconnect(true);
        delay(100);
        wifi_scan_obj.StartScan(WIFI_SCAN_OFF, PW_RED);
        }
      }

      delay(2000);

      this->changeMenu(&actionMenu, true);
    });
    this->addNodes(&actionMenu, "Wardrift", TFTLIGHTGREY, 0, [this]() {
      this->uploadSelectedFile(WARDRIFT_UPLOAD, "Wardrift OK", "Wardrift failed");
      delay(2000);

      this->changeMenu(&actionMenu, true);
    });
    this->addNodes(&actionMenu, "All", TFTLIGHTGREY, 0, [this]() {
      this->uploadSelectedFile(ALL_UPLOAD, "Upload OK", "Upload failed");
      delay(2000);

      this->changeMenu(&actionMenu, true);
    });
  #endif


  // Menu for generating and setting MAC addrs for AP and STA
  setMacMenu.parentMenu = &wifiGeneralMenu;
  this->addNodes(&setMacMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(setMacMenu.parentMenu, true);
  });

  // Generate random MAC for AP
  this->addNodes(&setMacMenu, "Generate AP MAC", TFTLIME, 0, [this]() {
    this->changeMenu(&genAPMacMenu, true);
    wifi_scan_obj.RunGenerateRandomMac(true);
  });

  // Generate random MAC for AP
  this->addNodes(&setMacMenu, "Generate STA MAC", TFTCYAN, 0, [this]() {
    this->changeMenu(&genAPMacMenu, true);
    wifi_scan_obj.RunGenerateRandomMac(false);
  });

  // Clone AP MAC to ESP32 for button folks
  //#ifndef HAS_ILI9341
    this->addNodes(&setMacMenu, "Clone AP MAC", TFTRED, CLEAR_ICO, [this](){
      wifiAPMenu.parentMenu = &wifiGeneralMenu;

      // Add the back button
      wifiAPMenu.list->clear();
        this->addNodes(&wifiAPMenu, text09, TFTLIGHTGREY, 0, [this]() {
        this->changeMenu(wifiAPMenu.parentMenu, true);
      });

      // Populate the menu with buttons
      for (int i = 0; i < access_points->size(); i++) {
        // This is the menu node
        this->addNodes(&wifiAPMenu, access_points->get(i).essid.c_str(), TFTLIME, 255, [this, i](){
          this->changeMenu(&genAPMacMenu, true);
          wifi_scan_obj.RunSetMac(access_points->get(i).bssid, true);
        });
      }
      this->changeMenu(&wifiAPMenu, true);
    });

    this->addNodes(&setMacMenu, "Clone STA MAC", TFTMAGENTA, CLEAR_ICO, [this](){
      wifiAPMenu.parentMenu = &wifiGeneralMenu;

      // Add the back button
      wifiAPMenu.list->clear();
        this->addNodes(&wifiAPMenu, text09, TFTLIGHTGREY, 0, [this]() {
        this->changeMenu(wifiAPMenu.parentMenu, true);
      });

      // Populate the menu with buttons
      for (int i = 0; i < stations->size(); i++) {
        // This is the menu node
        this->addNodes(&wifiAPMenu, macToString(stations->get(i).mac).c_str(), TFTMAGENTA, 255, [this, i](){
          this->changeMenu(&genAPMacMenu, true);
          wifi_scan_obj.RunSetMac(stations->get(i).mac, false);
        });
      }
      this->changeMenu(&wifiAPMenu, true);
    });
  //#endif

  // Menu for generating and setting access point MAC (just goes bacK)
  genAPMacMenu.parentMenu = &wifiGeneralMenu;
  this->addNodes(&genAPMacMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(genAPMacMenu.parentMenu, true);
  });

  // Build generate ssids menu
  generateSSIDsMenu.parentMenu = &wifiGeneralMenu;
  this->addNodes(&generateSSIDsMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(generateSSIDsMenu.parentMenu, true);
  });

  // Build clear ssids menu
  
  this->addNodes(&clearSSIDsMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(clearSSIDsMenu.parentMenu, true);
  });
  clearAPsMenu.parentMenu = &wifiGeneralMenu;
  this->addNodes(&clearAPsMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(clearAPsMenu.parentMenu, true);
  });

#ifdef HAS_BT
  // Build Bluetooth Menu
  bluetoothMenu.parentMenu = &mainMenu; // Second Menu is third menu parent
  this->addNodes(&bluetoothMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(bluetoothMenu.parentMenu, true);
  });
  this->addNodes(&bluetoothMenu, text_table1[31], TFTYELLOW, SNIFFERS, [this]() {
    this->changeMenu(&bluetoothSnifferMenu, true);
  });
  this->addNodes(&bluetoothMenu, "Bluetooth Attacks", TFTRED, ATTACKS, [this]() {
    this->changeMenu(&bluetoothAttackMenu, true);
  });

  // Build bluetooth sniffer Menu
  bluetoothSnifferMenu.parentMenu = &bluetoothMenu; // Second Menu is third menu parent
  this->addNodes(&bluetoothSnifferMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(bluetoothSnifferMenu.parentMenu, true);
  });
  this->addNodes(&bluetoothSnifferMenu, text_table1[34], TFTGREEN, BLUETOOTH_SNIFF, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(BT_SCAN_ALL, PW_EMERALD);
  });
  this->addNodes(&bluetoothSnifferMenu, "Flipper Sniff", TFTORANGE, FLIPPER, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(BT_SCAN_FLIPPER, TFT_ORANGE);
  });
  this->addNodes(&bluetoothSnifferMenu, "FindMy Sniff", TFTWHITE, BLUETOOTH_SNIFF, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(BT_SCAN_AIRTAG, PW_WHITE);
  });
  this->addNodes(&bluetoothSnifferMenu, "FindMy Monitor", TFTWHITE, BLUETOOTH_SNIFF, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(BT_SCAN_AIRTAG_MON, PW_WHITE);
  });
  this->addNodes(&bluetoothSnifferMenu, text_table1[35], TFTMAGENTA, CC_SKIMMERS, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(BT_SCAN_SKIMMERS, PW_VIOLET);
  });
  this->addNodes(&bluetoothSnifferMenu, "Bluetooth Analyzer", TFTCYAN, PACKET_MONITOR, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    this->renderGraphUI(BT_SCAN_ANALYZER);
    wifi_scan_obj.StartScan(BT_SCAN_ANALYZER, PW_SKY);
  });
  this->addNodes(&bluetoothSnifferMenu, "Flock Sniff", TFTORANGE, FLOCK, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(BT_SCAN_FLOCK, TFT_ORANGE);
  });
  this->addNodes(&bluetoothSnifferMenu, "Meta Detect", TFTWHITE, BLUETOOTH_SNIFF, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(BT_SCAN_RAYBAN, PW_SKY);
  });
  this->addNodes(&bluetoothSnifferMenu, "Fox Hunt", TFTCYAN, SCANNERS, [this]() {
    this->buildBluetoothFoxHuntMenu();
  });

  // Bluetooth Attack menu
  bluetoothAttackMenu.parentMenu = &bluetoothMenu; // Second Menu is third menu parent
  this->addNodes(&bluetoothAttackMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(bluetoothAttackMenu.parentMenu, true);
  });
  this->addNodes(&bluetoothAttackMenu, "Sour Apple", TFTGREEN, DEAUTH_SNIFF, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(BT_ATTACK_SOUR_APPLE, PW_EMERALD);
  });
  this->addNodes(&bluetoothAttackMenu, "Apple Juice", TFTYELLOW, DEAUTH_SNIFF, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(BT_ATTACK_APPLE_JUICE, TFT_YELLOW);
  });
  this->addNodes(&bluetoothAttackMenu, "Swiftpair Spam", TFTCYAN, KEYBOARD_ICO, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(BT_ATTACK_SWIFTPAIR_SPAM, PW_SKY);
  });
  this->addNodes(&bluetoothAttackMenu, "Samsung BLE Spam", TFTRED, GENERAL_APPS, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(BT_ATTACK_SAMSUNG_SPAM, PW_RED);
  });
  this->addNodes(&bluetoothAttackMenu, "Google BLE Spam", TFTPURPLE, LANGUAGE, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(BT_ATTACK_GOOGLE_SPAM, TFT_PURPLE);
  });
  this->addNodes(&bluetoothAttackMenu, "Flipper BLE Spam", TFTORANGE, FLIPPER, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(BT_ATTACK_FLIPPER_SPAM, TFT_ORANGE);
  });
  this->addNodes(&bluetoothAttackMenu, "BLE Spam All", TFTMAGENTA, DEAUTH_SNIFF, [this]() {
    display_obj.clearScreen();
    this->drawStatusBar();
    wifi_scan_obj.StartScan(BT_ATTACK_SPAM_ALL, PW_VIOLET);
  });

#endif

  //#ifndef HAS_ILI9341
    #ifdef HAS_BT
      this->addNodes(&bluetoothAttackMenu, "Spoof Airtag", TFTWHITE, ATTACKS, [this](){
          wifiAPMenu.parentMenu = &bluetoothAttackMenu;

          // Clear nodes and add back button
          wifiAPMenu.list->clear();
          this->addNodes(&wifiAPMenu, text09, TFT_LIGHTGREY, 0, [this]() {
          this->changeMenu(wifiAPMenu.parentMenu, true);
        });

        // Add buttons for all airtags
        // Find out how big our menu is going to be
        int menu_limit;
        if (airtags->size() <= BUTTON_ARRAY_LEN)
          menu_limit = airtags->size();
        else
          menu_limit = BUTTON_ARRAY_LEN;

        // Create the menu nodes for all of the list items
        for (int i = 0; i < menu_limit; i++) {
          this->addNodes(&wifiAPMenu, airtags->get(i).mac.c_str(), TFTWHITE, BLUETOOTH, [this, i](){
            AirTag new_at = airtags->get(i);
            new_at.selected = true;

            airtags->set(i, new_at);

            // Set all other airtags to "Not Selected"
            for (int x = 0; x < airtags->size(); x++) {
              if (x != i) {
                AirTag new_atx = airtags->get(x);
                new_atx.selected = false;
                airtags->set(x, new_atx);
              }
            }

            // Start the spoof
            display_obj.clearScreen();
            this->drawStatusBar();
            wifi_scan_obj.StartScan(BT_SPOOF_AIRTAG, PW_WHITE);

          });
        }
        this->changeMenu(&wifiAPMenu, true);
      });

      #ifdef HAS_NIMBLE_2
      this->addNodes(&bluetoothAttackMenu, "FindMy Sound", TFTCYAN, ATTACKS, [this](){
          wifiAPMenu.parentMenu = &bluetoothAttackMenu;

          // Clear nodes and add back button
          wifiAPMenu.list->clear();
          this->addNodes(&wifiAPMenu, text09, TFTLIGHTGREY, 0, [this]() {
          this->changeMenu(wifiAPMenu.parentMenu, true);
        });

        /*this->addNodes(&wifiAPMenu, "Live", TFTMAGENTA, 0, [this]() {
          display_obj.clearScreen();
          this->drawStatusBar();
          wifi_scan_obj.StartScan(BT_ATTACK_FINDMY_LIVE, PW_RED);
        });*/

        int menu_limit = airtags->size();

        // Create the menu nodes for all of the list items
        for (int i = 0; i < menu_limit; i++) {
          uint8_t node_color = rssiToMenuColor(airtags->get(i).rssi);
          String node_name = String(airtags->get(i).rssi) + " " + airtags->get(i).mac;
          this->addNodes(&wifiAPMenu, node_name.c_str(), node_color, BLUETOOTH, [this, i](){
            AirTag new_at = airtags->get(i);
            new_at.selected = true;
            new_at.connectable = true;

            airtags->set(i, new_at);

            // Set all other airtags to "Not Selected"
            for (int x = 0; x < airtags->size(); x++) {
              if (x != i) {
                AirTag new_atx = airtags->get(x);
                new_atx.selected = false;
                airtags->set(x, new_atx);
              }
            }

            // Start the spoof
            display_obj.clearScreen();
            this->drawStatusBar();
            wifi_scan_obj.executeFindMySound(true);
            delay(2000);
            this->changeMenu(&wifiAPMenu, true);
          });
        }
        this->changeMenu(&wifiAPMenu, true);
      });
      #endif

      wifiAPMenu.parentMenu = &bluetoothAttackMenu;
      this->addNodes(&wifiAPMenu, text09, TFTLIGHTGREY, 0, [this]() {
        this->changeMenu(wifiAPMenu.parentMenu, true);
      });

      wifiAPMenu.parentMenu = &bluetoothAttackMenu;
      this->addNodes(&wifiAPMenu, text09, TFTLIGHTGREY, 0, [this]() {
        this->changeMenu(wifiAPMenu.parentMenu, true);
      });
    #endif
#endif // Pure Wardrive.

  //#endif

  // Device menu
  deviceMenu.parentMenu = &mainMenu;
  this->addNodes(&deviceMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(deviceMenu.parentMenu, true);
  });

  #ifdef HAS_SD
    if (sd_obj.supported) {

      sdDeleteMenu.parentMenu = &deviceMenu;

      this->addNodes(&deviceMenu, "Update Firmware", TFTORANGE, SD_UPDATE, [this]() {
        display_obj.clearScreen();
        display_obj.tft.setTextWrap(false);
        display_obj.tft.setCursor(0, SCREEN_HEIGHT / 3);
        display_obj.tft.setTextColor(PW_SKY, PW_BG);
        display_obj.tft.println("Loading...");

        // Clear menu and lists
        this->buildSDFileMenu(true);

        this->changeMenu(&sdDeleteMenu, true);
      });

      this->addNodes(&deviceMenu, "Backup SPIFFS", TFTGREEN, SD_UPDATE, [this]() {
        cli_obj.runCommand(BACKUP_SPIFFS_CMD);
      });

      this->addNodes(&deviceMenu, "Restore SPIFFS", TFTORANGE, SD_UPDATE, [this]() {
        cli_obj.runCommand(RESTORE_SPIFFS_CMD);
      });

    }
  #endif

  #ifdef HAS_GPS
    // PURE WARDRIVER: entry without the module guard - hot-plugged GPS
    // must be reachable for "GPS Detect" without a reboot.
    this->addNodes(&deviceMenu, "GPS", TFTRED, GPS_MENU, [this]() {
      this->changeMenu(&gpsMenu, true);
    });
  #endif

  #ifndef HAS_MINI_SCREEN
    this->addNodes(&deviceMenu, "Brightness", TFTYELLOW, BRIGHTNESS, [this]() {
      this->brightnessMode();
    });
  #endif

  // PURE WARDRIVER: runtime touch calibration for panels with a different
  // resistive film (the M5Shark V8 has a 2.4 inch instead of 2.8 inch).
  #if defined(HAS_TOUCH) && !defined(HAS_CYD_TOUCH) && !defined(HAS_CAP_TOUCH)
    this->addNodes(&deviceMenu, "Touch Calibration", TFTGREEN, DEVICE, [this]() {
      if (display_obj.runTouchCalibration()) {
        Serial.println(F("[TOUCH] calibration saved"));
      } else {
        Serial.println(F("[TOUCH] calibration failed"));
      }
      display_obj.tft.fillScreen(PW_BG);
      this->changeMenu(&deviceMenu, true);
    });
  #endif

  this->addNodes(&deviceMenu, text_table1[17], TFTWHITE, DEVICE_INFO, [this]() {
    wifi_scan_obj.currentScanMode = SHOW_INFO;
    this->changeMenu(&infoMenu, true);
    wifi_scan_obj.RunInfo();
  });
  this->addNodes(&deviceMenu, text08, TFTBLUE, SETTINGS, [this]() {
    this->changeMenu(&settingsMenu, true);
  });
  this->addNodes(&deviceMenu, "Geofences", TFTGREEN, GPS_MENU, [this]() {
    this->buildGeofenceMenu();
  });
  if (bootProfileIsMaster()) {
  this->addNodes(&deviceMenu, "Manage Saved WiFi", TFTWHITE, SETTINGS, [this]() {
    this->buildSavedWifiMenu(false);
    this->changeMenu(&savedWifiMenu, true);
  });
  } // bootProfileIsMaster

  #ifdef HAS_SD
    // PURE WARDRIVER: the browser lists local files - master only; a
    // node keeps its state in NVS and has nothing to browse.
    if (sd_obj.supported && bootProfileIsMaster()) {

      sdDeleteMenu.parentMenu = &deviceMenu;

      this->addNodes(&deviceMenu, "SD File Browser", TFTCYAN, SD_UPDATE, [this]() {
        display_obj.clearScreen();
        display_obj.tft.setTextWrap(false);
        display_obj.tft.setCursor(0, SCREEN_HEIGHT / 3);
        display_obj.tft.setTextColor(PW_SKY, PW_BG);
        display_obj.tft.println("Loading...");

        // Clear menu and lists
        this->buildSDDeleteBrowser("/", true);

        this->changeMenu(&sdDeleteMenu, true);
      });
    }
  #endif

#if 0 // Pure Wardrive: attack-list file menus removed.
  // Save Files Menu
  saveFileMenu.parentMenu = &deviceMenu;
  this->addNodes(&saveFileMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(saveFileMenu.parentMenu, true);
  });
  this->addNodes(&saveFileMenu, "Save SSIDs", TFTCYAN, SD_UPDATE, [this]() {
    this->changeMenu(&saveSSIDsMenu, true);
    wifi_scan_obj.RunSaveSSIDList(true);
  });
  this->addNodes(&saveFileMenu, "Load SSIDs", TFTSKYBLUE, SD_UPDATE, [this]() {
    this->changeMenu(&loadSSIDsMenu, true);
    wifi_scan_obj.RunLoadSSIDList();
  });
  this->addNodes(&saveFileMenu, "Save APs", TFTNAVY, SD_UPDATE, [this]() {
    this->changeMenu(&saveAPsMenu, true);
    wifi_scan_obj.RunSaveAPList();
  });
  this->addNodes(&saveFileMenu, "Load APs", TFTBLUE, SD_UPDATE, [this]() {
    this->changeMenu(&loadAPsMenu, true);
    wifi_scan_obj.RunLoadAPList();
  });
  this->addNodes(&saveFileMenu, "Save Airtags", TFTWHITE, SD_UPDATE, [this]() {
    this->changeMenu(&saveAPsMenu, true);
    wifi_scan_obj.RunSaveATList();
  });
  this->addNodes(&saveFileMenu, "Load Airtags", TFTWHITE, SD_UPDATE, [this]() {
    this->changeMenu(&loadAPsMenu, true);
    wifi_scan_obj.RunLoadATList();
  });

  saveSSIDsMenu.parentMenu = &saveFileMenu;
  this->addNodes(&saveSSIDsMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(saveSSIDsMenu.parentMenu, true);
  });

  loadSSIDsMenu.parentMenu = &saveFileMenu;
  this->addNodes(&loadSSIDsMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(loadSSIDsMenu.parentMenu, true);
  });

  saveAPsMenu.parentMenu = &saveFileMenu;
  this->addNodes(&saveAPsMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(saveAPsMenu.parentMenu, true);
  });

  loadAPsMenu.parentMenu = &saveFileMenu;
  this->addNodes(&loadAPsMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(loadAPsMenu.parentMenu, true);
  });

  saveATsMenu.parentMenu = &saveFileMenu;
  this->addNodes(&saveATsMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(saveATsMenu.parentMenu, true);
  });

  loadATsMenu.parentMenu = &saveFileMenu;
  this->addNodes(&loadATsMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(loadATsMenu.parentMenu, true);
  });
#endif // Pure Wardrive.

  // GPS Menu
  #ifdef HAS_GPS
    // PURE WARDRIVER: builds regardless of an attached module - the old
    // getGpsModuleStatus() guard hid the whole menu until a reboot, so a
    // GPS stick plugged in after boot was unreachable. "GPS Detect"
    // finds it in place; the data screens stay harmless without one.
    gpsMenu.parentMenu = &deviceMenu;

      this->addNodes(&gpsMenu, text09, TFTLIGHTGREY, 0, [this]() {
        this->changeMenu(gpsMenu.parentMenu, true);
      });

    this->addNodes(&gpsMenu, "GPS Detect", TFTCYAN, GPS_MENU, [this]() {
      display_obj.showCenterText("detecting GPS...", TFT_HEIGHT / 2, true);
      String report;
      gps_obj.detect(report);
      display_obj.showCenterText(report.c_str(), TFT_HEIGHT / 2, true);
      delay(1500);
      // Repaint the menu so the result line disappears.
      this->changeMenu(&gpsMenu, true);
    });

      this->addNodes(&gpsMenu, "GPS Data", TFTRED, GPS_MENU, [this]() {
        wifi_scan_obj.currentScanMode = WIFI_SCAN_GPS_DATA;
        this->changeMenu(&gpsInfoMenu, true);
        wifi_scan_obj.StartScan(WIFI_SCAN_GPS_DATA, PW_SKY);
      });

      this->addNodes(&gpsMenu, "NMEA Stream", TFTORANGE, GPS_MENU, [this]() {
        wifi_scan_obj.currentScanMode = WIFI_SCAN_GPS_NMEA;
        this->changeMenu(&gpsInfoMenu, true);
        wifi_scan_obj.StartScan(WIFI_SCAN_GPS_NMEA, TFT_ORANGE);
      });

      this->addNodes(&gpsMenu, "GPS Tracker", TFTGREEN, GPS_MENU, [this]() {
        wifi_scan_obj.currentScanMode = GPS_TRACKER;
        this->changeMenu(&gpsInfoMenu, true);
        wifi_scan_obj.StartScan(GPS_TRACKER, PW_SKY);
      });

      // GPS Info Menu
      gpsInfoMenu.parentMenu = &gpsMenu;
      this->addNodes(&gpsInfoMenu, text09, TFTLIGHTGREY, 0, [this]() {
        if(wifi_scan_obj.currentScanMode != GPS_TRACKER)
          wifi_scan_obj.currentScanMode = WIFI_SCAN_OFF;
        wifi_scan_obj.StartScan(WIFI_SCAN_OFF);
        this->changeMenu(gpsInfoMenu.parentMenu, true);
      });
  #endif

  // Settings menu
  // Device menu
  settingsMenu.parentMenu = &deviceMenu;
  this->addNodes(&settingsMenu, text09, TFTLIGHTGREY, 0, [this]() {
    changeMenu(settingsMenu.parentMenu, true);
  });
  // Node 0 of the settings list is the "Settings" back entry, so the first
  // real setting sits at index 1. The JSON index and the menu index are not
  // the same (some settings are skipped), so the menu index is tracked on
  // its own - otherwise the Enabled/Disabled marker lands on the wrong row.
  int settingsNodeIndex = 1;
  // PURE WARDRIVER: GPSGrove is CP-ADV only (Grove port G1/G2 instead of the
  // EXT header G15/G13). On every other board the entry is hidden.
  bool gpsGroveSupported = false;
#ifdef MARAUDER_CARDPUTER_ADV
  gpsGroveSupported = true;
#endif
  for (int i = 0; i < settings_obj.getNumberSettings(); i++) {
    String settingName = settings_obj.setting_index_to_name(i);
    // PURE WARDRIVER: hide attack-related settings (ForcePMKID/ForceProbe/EPDeauth).
    if (settingName == "ForcePMKID" || settingName == "ForceProbe" || settingName == "EPDeauth")
      continue;
    if (settingName == "GPSGrove" && !gpsGroveSupported)
      continue;
    const char* type = this->callSetting(settingName.c_str());
    if (type && strcmp(type, "bool") == 0) {
      const int nodeIndex = settingsNodeIndex;
      String label = settingName;
      if (settingName == "GPSGrove")
        label = settings_obj.loadSetting<bool>("GPSGrove")
                    ? String("GPS: Grove (G1/G2)")
                    : String("GPS: EXT (G15/G13)");
      this->addNodes(&settingsMenu, label.c_str(), TFTLIGHTGREY, SETTINGS, [this, nodeIndex, settingName]() {
          settings_obj.toggleSetting(settingName.c_str());
          this->callSetting(settingName.c_str());
          // PURE WARDRIVER: the GPS UART is only initialized at boot, so the
          // pin change takes effect after a reboot.
          if (settingName == "GPSGrove")
            specSettingMenu.name = settings_obj.loadSetting<bool>("GPSGrove")
                                     ? String("GPS: Grove (G1/G2)")
                                     : String("GPS: EXT (G15/G13)");
          this->changeMenu(&specSettingMenu, true);
          this->displaySetting(settingName.c_str(), &settingsMenu, nodeIndex);
          if (settingName == "GPSGrove") {
            const bool grove = settings_obj.loadSetting<bool>("GPSGrove");
            MenuNode node = settingsMenu.list->get(nodeIndex);
            node.name = grove ? String("GPS: Grove (G1/G2)") : String("GPS: EXT (G15/G13)");
            settingsMenu.list->set(nodeIndex, node);
            // displaySetting resets the title to the raw setting key.
            specSettingMenu.name = node.name;
            Serial.println(grove ? F("GPS: Grove port (G1/G2) - applies after reboot")
                                 : F("GPS: EXT header (G15/G13) - applies after reboot"));
          }
          wifi_scan_obj.force_pmkid = settings_obj.loadSetting<bool>(text_table4[5]);
          wifi_scan_obj.force_probe = settings_obj.loadSetting<bool>(text_table4[6]);
          wifi_scan_obj.save_pcap = settings_obj.loadSetting<bool>(text_table4[7]);
          wifi_scan_obj.ep_deauth = settings_obj.loadSetting<bool>("EPDeauth");
          wifi_scan_obj.channel_hop = settings_obj.loadSetting<bool>("ChanHop");
      }, settings_obj.loadSetting<bool>(settingName.c_str()));
      settingsNodeIndex++;
    }
  }

  // PURE WARDRIVER: region toggle (EU/US wardrive channel schedules).
  {
    String regionLabel = settings_obj.loadSetting<String>("Region");
    regionLabel.toUpperCase();
    if (regionLabel != "US" && regionLabel != "EU") regionLabel = "EU";
    this->addNodes(&settingsMenu, ("Region: " + regionLabel).c_str(), TFTLIGHTGREY, SETTINGS, [this]() {
      String cur = settings_obj.loadSetting<String>("Region");
      cur.toUpperCase();
      String next = (cur == "US") ? "EU" : "US";
      if (settings_obj.saveSetting<bool>("Region", next)) {
        // Refresh the menu label right away: changeMenu() re-renders the
        // existing list instead of rebuilding the nodes.
        for (int idx = 0; idx < settingsMenu.list->size(); idx++) {
          MenuNode node = settingsMenu.list->get(idx);
          if (node.name.startsWith("Region:")) {
            node.name = "Region: " + next;
            settingsMenu.list->set(idx, node);
            break;
          }
        }
      }
      display_obj.clearScreen();
      display_obj.showCenterText(("Region: " + next).c_str(), TFT_HEIGHT / 2, true);
      delay(1000);
      this->changeMenu(&settingsMenu, true);
    }, false);
  }

  // PURE WARDRIVER: config portal - set WiFi + upload keys from a phone
  // (http://wardrive.ui) instead of pulling the SD card. Writes through the
  // same storage the firmware reads; stop() hands the radio back to the
  // scans and auto-upload.
  if (bootProfileIsMaster()) {
    const int portal_idx = settingsMenu.list->size();
    this->addNodes(&settingsMenu,
                   config_portal.active() ? "WiFi Config: ON (pw:wardrive)"
                                          : "WiFi Config: off",
                   TFTLIGHTGREY, SETTINGS,
                   [this, portal_idx]() {
                     String center;
                     if (config_portal.active()) {
                       config_portal.closeAndResume();
                       center = "AP off";
                     } else {
                       // Portal and scan exclude each other (tester
                       // decision): opening the UI stops a search first,
                       // closing it starts that search again as a new run.
                       config_portal.setResumeMode(
                           wifi_scan_obj.currentScanMode);
                       if (wifi_scan_obj.currentScanMode != WIFI_SCAN_OFF)
                         wifi_scan_obj.StartScan(WIFI_SCAN_OFF);
                       if (config_portal.start())
                         center = PW_PORTAL_URL "  pass:wardrive";
                       else
                         center = "AP start failed";
                     }
                     MenuNode portalNode = settingsMenu.list->get(portal_idx);
                     portalNode.name = config_portal.active()
                                           ? String("WiFi Config: ON (pw:wardrive)")
                                           : String("WiFi Config: off");
                     settingsMenu.list->set(portal_idx, portalNode);
                     display_obj.clearScreen();
                     display_obj.showCenterText(center.c_str(), TFT_HEIGHT / 2, true);
                     delay(1500);
                     this->changeMenu(&settingsMenu, true);
                   },
                   false);
  }

  // PURE WARDRIVER: boot profile preference - applies from the NEXT
  // boot (the menu entries were already built for the boot choice; the
  // session can still differ after the no-SD countdown).
  {
    const uint8_t pref = loadBootProfilePref();
    const int pref_idx = settingsMenu.list->size();
    this->addNodes(&settingsMenu,
                   pref == PROFILE_MASTER ? "Boot profile: MASTER"
                                          : "Boot profile: NODE",
                   TFTLIGHTGREY, SETTINGS,
                   [this, pref_idx]() {
                     const uint8_t cur = loadBootProfilePref();
                     const uint8_t next = (cur == PROFILE_MASTER)
                                              ? PROFILE_NODE
                                              : PROFILE_MASTER;
                     saveBootProfilePref(next);
                     MenuNode n = settingsMenu.list->get(pref_idx);
                     n.name = next == PROFILE_MASTER
                                  ? String("Boot profile: MASTER")
                                  : String("Boot profile: NODE");
                     settingsMenu.list->set(pref_idx, n);
                     display_obj.clearScreen();
                     display_obj.showCenterText(
                         next == PROFILE_MASTER ? "next boot: MASTER"
                                                : "next boot: NODE",
                         TFT_HEIGHT / 2, true);
                     delay(1200);
                     this->changeMenu(&settingsMenu, true);
                   },
                   false);
  }

  // PURE WARDRIVER input lock (D1): session-only (RAM flag), so a reboot
  // always opens it again. Unlock = select / lock-zone tap three times
  // within a rolling 1.5 s window (InputLock.h). The serial console stays
  // active as the escape hatch.
  this->addNodes(&settingsMenu,
                 "Input lock",
                 TFTLIGHTGREY, SETTINGS,
                 [this]() {
                   this->input_lock.lock();
                   display_obj.clearScreen();
                   #ifdef HAS_ILI9341
                     display_obj.showCenterText("tap lock 3x",
                                                TFT_HEIGHT / 2, true);
                   #else
                     display_obj.showCenterText("press select 3x",
                                                TFT_HEIGHT / 2, true);
                   #endif
                   delay(1200);
                   this->changeMenu(&settingsMenu, true);
                 },
                 false);

  // Touch input on/off (wave U): a settings entry instead of the legacy
  // long-SELECT hold - on the two-key boards long-SELECT is the Select
  // gesture (keyGesture), so a hold toggle would fight it. The legacy
  // hold in esp32_marauder.ino stays for the ILI9341+buttons boards
  // where no keyGesture exists; both write the same flag. Keys are
  // required: a touch-only board (the V8 has no buttons) that switches
  // touch off has no way back until a reboot, so it does not get the
  // entry - the same rule the legacy hold already used.
  #if (defined(HAS_ILI9341) || defined(HAS_TOUCH)) && defined(HAS_BUTTONS)
    {
      this->addNodes(&settingsMenu,
                     this->disable_touch ? "Touch input: off"
                                         : "Touch input: ON",
                     TFTLIGHTGREY, SETTINGS,
                     [this]() {
                       this->disable_touch = !this->disable_touch;
                       this->updateStatusBar();
                       this->changeMenu(&settingsMenu, true);
                     },
                     false);
    }
  #endif

  // PURE WARDRIVER boot hotspot (tester spec): AP at boot, closes on
  // Save or 120 s without a phone - default on, persisted like the profile.
  {
    const bool on = loadBootPortalPref();
    const int idx = settingsMenu.list->size();
    this->addNodes(&settingsMenu,
                   on ? "Boot hotspot: ON" : "Boot hotspot: off",
                   TFTLIGHTGREY, SETTINGS,
                   [this, idx]() {
                     const bool next = !loadBootPortalPref();
                     saveBootPortalPref(next);
                     MenuNode n = settingsMenu.list->get(idx);
                     n.name = next ? String("Boot hotspot: ON")
                                   : String("Boot hotspot: off");
                     settingsMenu.list->set(idx, n);
                     this->changeMenu(&settingsMenu, true);
                   },
                   false);
  }

  // PURE WARDRIVER (tester R2-7): auto-dim timeout for the screensaver.
  // One click = next value (OFF,30,60,120,300 s); OFF never dims.
  // Stored as a String setting, cached in dim_timeout_ms so the dim check
  // in main() stays a plain integer compare.
  {
    static const char* const kVals[] = {"off", "30", "60", "120", "300"};
    String cur = settings_obj.loadSetting<String>("Screensaver");
    if (cur.length() == 0) cur = "60";          // absent = historical default
    int vi = 0;
    for (int i = 0; i < 5; i++) if (cur == kVals[i]) vi = i;
    this->dim_timeout_ms = (vi == 0) ? 0 : (uint32_t)atoi(kVals[vi]) * 1000UL;
    const int entry = settingsMenu.list->size();
    String lab = String("Screensaver: ") +
                 (vi == 0 ? String("OFF") : String(kVals[vi]) + "s");
    this->addNodes(&settingsMenu, lab.c_str(), TFTLIGHTGREY, SETTINGS,
                   [this, entry]() {
                     // Re-read on every click: the captured index would
                     // only ever toggle between the first two values.
                     String cur = settings_obj.loadSetting<String>(
                         "Screensaver");
                     if (cur.length() == 0) cur = "60";
                     int vi = 0;
                     for (int i = 0; i < 5; i++) if (cur == kVals[i]) vi = i;
                     const int next = (vi + 1) % 5;
                     // The settings API defines only saveSetting<bool>:
                     // T is the SUCCESS return type, the value type picks
                     // the overload. saveSetting<String> would be declared
                     // but never defined and fail to link.
                     settings_obj.saveSetting<bool>(
                         "Screensaver", String(kVals[next]));
                     this->dim_timeout_ms =
                         (next == 0) ? 0 : (uint32_t)atoi(kVals[next]) * 1000UL;
                     MenuNode n = settingsMenu.list->get(entry);
                     n.name = String("Screensaver: ") +
                              (next == 0 ? String("OFF")
                                         : String(kVals[next]) + "s");
                     settingsMenu.list->set(entry, n);
                     this->changeMenu(&settingsMenu, true);
                   },
                   false);
  }

  // PURE WARDRIVER (tester D2, echo_name): one click = one turn - cycles
  // normal -> flipped180 -> side90 -> normal. Side turns ONLY the wardrive
  // dashboard; every other screen stays portrait. Persisted
  // (/screen_flip.txt), applied immediately.
  {
    const int idx = settingsMenu.list->size();
    auto modeName = []() -> String {
      switch (g_screen_mode) {
        case SCREEN_MODE_FLIP: return "Screen rotation: flipped";
        case SCREEN_MODE_SIDE: return "Screen rotation: side90";
        default:               return "Screen rotation: normal";
      }
    };
    const String lab = modeName();
    this->addNodes(&settingsMenu,
                   lab.c_str(),
                   TFTLIGHTGREY, SETTINGS,
                   [this, idx, modeName]() {
                     g_screen_mode =
                         (ScreenMode)(((uint8_t)g_screen_mode + 1) % 3);
                     saveScreenModePref(g_screen_mode);
                     const String next = modeName();
                     MenuNode n = settingsMenu.list->get(idx);
                     n.name = next;
                     settingsMenu.list->set(idx, n);
                     display_obj.tft.setRotation(pwRotation());
                     #ifdef HAS_CYD_TOUCH
                       display_obj.touchscreen.setRotation(pwTouchRotation());
                     #endif
                     display_obj.clearScreen();
                     this->changeMenu(&settingsMenu, true);
                   },
                   false);
  }

  // PURE WARDRIVER: capture mode - cycles through the same lora.txt
  // proto key the Zero reads: off -> meshcore -> meshtastic.
  #ifdef HAS_LORA
  {
    const int idx = settingsMenu.list->size();
    this->addNodes(&settingsMenu,
                   (String("LoRa capture: ") +
                    LoRaCapture::modeName(lora_capture.mode())).c_str(),
                   TFTLIGHTGREY, SETTINGS,
                   [this, idx]() {
                     const uint8_t next =
                         (lora_capture.mode() == LORA_OFF) ? LORA_MESHCORE :
                         (lora_capture.mode() == LORA_MESHCORE)
                             ? LORA_MESHTASTIC : LORA_OFF;
                     lora_capture.setMode(next);
                     MenuNode n = settingsMenu.list->get(idx);
                     n.name = (String("LoRa capture: ") +
                               LoRaCapture::modeName(next)).c_str();
                     settingsMenu.list->set(idx, n);
                     display_obj.clearScreen();
                     this->changeMenu(&settingsMenu, true);
                   },
                   false);
  }
  #endif

  Serial.println("Finished settings nodes");

  // Specific setting menu
  specSettingMenu.parentMenu = &settingsMenu;
  addNodes(&specSettingMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(specSettingMenu.parentMenu, true);
  });

  // Web Update
  updateMenu.parentMenu = &deviceMenu;

  // Failed update menu
  failedUpdateMenu.parentMenu = &deviceMenu;
  this->addNodes(&failedUpdateMenu, text09, TFTLIGHTGREY, 0, [this]() {
    wifi_scan_obj.currentScanMode = WIFI_SCAN_OFF;
    this->changeMenu(failedUpdateMenu.parentMenu, true);
  });

  // Device info menu
  infoMenu.parentMenu = &deviceMenu;
  this->addNodes(&infoMenu, text09, TFTLIGHTGREY, 0, [this]() {
    wifi_scan_obj.currentScanMode = WIFI_SCAN_OFF;
    this->changeMenu(infoMenu.parentMenu, true);
  });

  Serial.println("Changing to main menu...");

  // Set the current menu to the mainMenu
  this->changeMenu(&mainMenu, true);

  this->initTime = millis();

#ifdef QEMU_DIAG
  // Emulation cannot inject button presses: open the Nodes menu a few
  // seconds after boot so the tester's crash scenario (reboot when the
  // Nodes menu opens) runs by itself under QEMU and lands on the serial
  // console with a full panic dump.
  delay(5000);
  Serial.println("[QEMU_DIAG] auto-opening the Nodes menu...");
  this->buildNodesMenu();
#endif
}

String MenuFunctions::geofenceTextInput(const char* title) {
  #ifdef HAS_TOUCH
    char value[40] = {0};
    if (keyboardInput(value, sizeof(value), title)) return String(value);
    return "";
  #elif defined(HAS_MINI_KB)
    miniKbMenu.name = title;
    miniKbMenu.parentMenu = &geofenceActionMenu;
    this->changeMenu(&miniKbMenu, true);
    return this->miniKeyboard(&miniKbMenu, true);
  #else
    return "";
  #endif
}

bool MenuFunctions::editGeofence(uint8_t slot, bool use_current_location) {
  GeofenceConfig fence;
  fence.enabled = true;
  fence.name = this->geofenceTextInput("Geofence name");
  fence.name.trim();
  if (fence.name.length() == 0 || fence.name.length() > GEOFENCE_NAME_MAX) return false;

  if (use_current_location) {
    #ifdef HAS_GPS
      if (!gps_obj.getFixStatus()) return false;
      fence.latitude = gps_obj.getLat().toDouble();
      fence.longitude = gps_obj.getLon().toDouble();
    #else
      return false;
    #endif
  } else {
    String latitude = this->geofenceTextInput("Latitude (-90 to 90)");
    String longitude = this->geofenceTextInput("Longitude (-180 to 180)");
    if (latitude.length() == 0 || longitude.length() == 0) return false;
    if (!parseGeofenceNumber(latitude, fence.latitude) || !parseGeofenceNumber(longitude, fence.longitude)) return false;
  }
  String radius = this->geofenceTextInput("Radius miles (0.1-1.0)");
  if (radius.length() == 0) return false;
  double radius_miles = 0;
  if (!parseGeofenceNumber(radius, radius_miles)) return false;
  fence.radiusMiles = radius_miles;
  if (!settings_obj.saveGeofence(slot, fence)) return false;
  wifi_scan_obj.reloadGeofences();
  return true;
}

#ifdef HAS_MINI_SCREEN
void MenuFunctions::beginMiniGeofenceEdit(uint8_t slot, bool use_current_location) {
  GeofenceConfig fence;
  fence.enabled = true;
  fence.name = this->geofenceTextInput("Geofence name");
  fence.name.trim();
  if (fence.name.length() == 0 || fence.name.length() > GEOFENCE_NAME_MAX) {
    this->buildGeofenceActionMenu(slot);
    return;
  }

  if (use_current_location) {
    #ifdef HAS_GPS
      if (!gps_obj.getFixStatus()) {
        display_obj.clearScreen();
        display_obj.showCenterText("GPS fix needed", TFT_HEIGHT / 2);
        delay(1200);
        this->buildGeofenceActionMenu(slot);
        return;
      }
      fence.latitude = gps_obj.getLat().toDouble();
      fence.longitude = gps_obj.getLon().toDouble();
    #else
      this->buildGeofenceActionMenu(slot);
      return;
    #endif
  } else {
    String latitude = this->geofenceTextInput("Latitude (-90 to 90)");
    String longitude = this->geofenceTextInput("Longitude (-180 to 180)");
    if (latitude.length() == 0 || longitude.length() == 0 ||
        !parseGeofenceNumber(latitude, fence.latitude) ||
        !parseGeofenceNumber(longitude, fence.longitude) ||
        fence.latitude < -90.0 || fence.latitude > 90.0 ||
        fence.longitude < -180.0 || fence.longitude > 180.0) {
      display_obj.clearScreen();
      display_obj.showCenterText("Invalid coordinates", TFT_HEIGHT / 2);
      delay(1200);
      this->buildGeofenceActionMenu(slot);
      return;
    }
  }

  this->buildGeofenceRadiusMenu(slot, fence);
}

void MenuFunctions::buildGeofenceRadiusMenu(uint8_t slot, const GeofenceConfig& fence) {
  this->pendingGeofenceSlot = slot;
  this->pendingGeofence = fence;
  geofenceRadiusMenu.list->clear();
  geofenceRadiusMenu.parentMenu = &geofenceActionMenu;

  for (uint8_t step = 1; step <= 10; step++) {
    String label = String(step / 10.0f, 1) + " mi";
    this->addNodes(&geofenceRadiusMenu, label.c_str(), TFTCYAN, GPS_MENU, [this, step]() {
      this->pendingGeofence.radiusMiles = step / 10.0f;
      const bool saved = settings_obj.saveGeofence(this->pendingGeofenceSlot, this->pendingGeofence);
      if (saved) wifi_scan_obj.reloadGeofences();
      display_obj.clearScreen();
      display_obj.showCenterText(saved ? "Geofence saved" : "Unable to save", TFT_HEIGHT / 2);
      delay(1200);
      this->deferGeofenceMenuRefresh();
    });
  }

  this->changeMenu(&geofenceRadiusMenu, false);
}

void MenuFunctions::deferGeofenceMenuRefresh() {
  // Menu callbacks run inside the button event that selected them. Rebuilding
  // immediately lets the remainder of that event redraw stale button objects
  // on Mini displays. Defer the rebuild until the next main UI cycle.
  geofenceMenuRefreshPending = true;
}
#endif

void MenuFunctions::buildGeofenceMenu() {
  geofenceMenu.list->clear();
  geofenceMenu.parentMenu = &deviceMenu;
  this->addNodes(&geofenceMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(geofenceMenu.parentMenu, true);
  });
  for (uint8_t i = 0; i < MAX_GEOFENCES; i++) {
    GeofenceConfig fence;
    const bool configured = settings_obj.loadGeofence(i, fence);
    String label = String(i + 1) + ": " + (configured ? fence.name : "Empty");
    this->addNodes(&geofenceMenu, label.c_str(), configured ? TFTGREEN : TFTLIGHTGREY, GPS_MENU, [this, i]() {
      this->buildGeofenceActionMenu(i);
    });
  }
  // A full display reinitialization clears keyboard/status font state and
  // guarantees newly persisted labels are visible immediately.
  this->changeMenu(&geofenceMenu, false);
}

void MenuFunctions::buildGeofenceActionMenu(uint8_t slot) {
  this->selectedGeofence = slot;
  geofenceActionMenu.list->clear();
  geofenceActionMenu.parentMenu = &geofenceMenu;
  this->addNodes(&geofenceActionMenu, text09, TFTLIGHTGREY, 0, [this]() { this->buildGeofenceMenu(); });
  this->addNodes(&geofenceActionMenu, "Enter coordinates", TFTCYAN, GPS_MENU, [this, slot]() {
    #ifdef HAS_MINI_SCREEN
      this->beginMiniGeofenceEdit(slot, false);
    #else
    const bool saved = this->editGeofence(slot, false);
    display_obj.clearScreen();
    display_obj.showCenterText(saved ? "Geofence saved" : "Invalid or cancelled", TFT_HEIGHT / 2);
    delay(1200);
    this->buildGeofenceMenu();
    #endif
  });
  #ifdef HAS_GPS
    this->addNodes(&geofenceActionMenu, "Use current GPS", TFTGREEN, GPS_MENU, [this, slot]() {
      #ifdef HAS_MINI_SCREEN
        this->beginMiniGeofenceEdit(slot, true);
      #else
      const bool saved = this->editGeofence(slot, true);
      display_obj.clearScreen();
      display_obj.showCenterText(saved ? "Geofence saved" : "GPS fix/input needed", TFT_HEIGHT / 2);
      delay(1200);
      this->buildGeofenceMenu();
      #endif
    });
  #endif
  GeofenceConfig fence;
  if (settings_obj.loadGeofence(slot, fence)) {
    this->addNodes(&geofenceActionMenu, "Clear geofence", TFTRED, CLEAR_ICO, [this, slot]() {
      settings_obj.clearGeofence(slot);
      wifi_scan_obj.reloadGeofences();
      #ifdef HAS_MINI_SCREEN
        this->deferGeofenceMenuRefresh();
      #else
        this->buildGeofenceMenu();
      #endif
    });
  }
  this->changeMenu(&geofenceActionMenu, true);
}

//#if (!defined(HAS_ILI9341) && defined(HAS_BUTTONS))
#ifdef HAS_MINI_KB
  String MenuFunctions::miniKeyboard(Menu * targetMenu, bool do_pass) {
    // Prepare a char array and reset temp SSID string
    extern LinkedList<ssid>* ssids;

    String ret_val = "";

    bool pressed = true;

    wifi_scan_obj.current_mini_kb_ssid = "";

    #ifdef HAS_MINI_KB
      if (c_btn.isHeld()) {
        while (!c_btn.justReleased())
          delay(1);
      }
    #endif

    int str_len = wifi_scan_obj.alfa.length() + 1; 

    char char_array[str_len];

    wifi_scan_obj.alfa.toCharArray(char_array, str_len);

    #ifdef HAS_TOUCH
      uint16_t t_x = 0, t_y = 0;

    #endif

    // Button loop until hold center button
    #ifdef HAS_BUTTONS
      //#if !(defined(MARAUDER_V6) || defined(MARAUDER_V6_1) || defined(MARAUDER_CYD_MICRO))
        while(true) {
          // Keyboard functions for switch hardware
          #ifdef HAS_MINI_KB
            // Cycle char previous
            #ifdef HAS_L
              if ((l_btn.justPressed()) || (l_btn.isHeld())) {
                pressed = true;
                if (this->mini_kb_index > 0)
                  this->mini_kb_index--;
                else
                  this->mini_kb_index = str_len - 2;

                targetMenu->list->set(0, MenuNode{String(char_array[this->mini_kb_index]).c_str(), false, TFTCYAN, 0, true, NULL});
                this->buildButtons(targetMenu);

                while (!l_btn.justReleased()) {
                  l_btn.justPressed();
                  if (!l_btn.isHeld())
                    delay(1);
                  else
                    break;
                }
              }
            #endif

            // Cycle char next
            #ifdef HAS_R
              if ((r_btn.justPressed()) || (r_btn.isHeld())) {
                pressed = true;
                if (this->mini_kb_index < str_len - 2)
                  this->mini_kb_index++;
                else
                  this->mini_kb_index = 0;

                targetMenu->list->set(0, MenuNode{String(char_array[this->mini_kb_index]).c_str(), false, TFTCYAN, 0, true, NULL});
                this->buildButtons(targetMenu, 0, &char_array[this->mini_kb_index]);
                
                while (!r_btn.justReleased()) {
                  r_btn.justPressed();
                  if (!r_btn.isHeld())
                    delay(1);
                  else
                    break;
                }
              }
            #endif

            //// 5-WAY SWITCH STUFF
            // Add character
            #if (defined(HAS_D) && defined(HAS_R))
              if (d_btn.justPressed()) {
                pressed = true;
                wifi_scan_obj.current_mini_kb_ssid.concat(String(char_array[this->mini_kb_index]).c_str());
                while (!d_btn.justReleased())
                  delay(1);
              }
            #endif

            // Remove character
            #if (defined(HAS_U) && defined(HAS_L))
              if (u_btn.justPressed()) {
                pressed = true;
                wifi_scan_obj.current_mini_kb_ssid.remove(wifi_scan_obj.current_mini_kb_ssid.length() - 1);
                while (!u_btn.justReleased())
                  delay(1);
              }
            #endif

            //// PARTIAL SWITCH STUFF
            // Advance char or add char
            #if (defined(HAS_D) && !defined(HAS_R))
              if (d_btn.justPressed()) {
                bool was_held = false;
                pressed = true;
                while(!d_btn.justReleased()) {
                  d_btn.justPressed();

                  // Add letter to string
                  if (d_btn.isHeld()) {
                    wifi_scan_obj.current_mini_kb_ssid.concat(String(char_array[this->mini_kb_index]).c_str());
                    was_held = true;
                    break;
                  }
                }
                if (!was_held) {
                  if (this->mini_kb_index < str_len - 2)
                    this->mini_kb_index++;
                  else
                    this->mini_kb_index = 0;

                  targetMenu->list->set(0, MenuNode{String(char_array[this->mini_kb_index]).c_str(), false, TFTCYAN, 0, true, NULL});
                  this->buildButtons(targetMenu, 0, &char_array[this->mini_kb_index]);
                }
              }
            #endif

            // Prev char or remove char
            #if (defined(HAS_U) && !defined(HAS_L))
              if (u_btn.justPressed()) {
                bool was_held = false;
                pressed = true;
                while(!u_btn.justReleased()) {
                  u_btn.justPressed();

                  // Remove letter from string
                  if (u_btn.isHeld()) {
                    wifi_scan_obj.current_mini_kb_ssid.remove(wifi_scan_obj.current_mini_kb_ssid.length() - 1);
                    was_held = true;
                    break;
                  }
                }
                if (!was_held) {
                  if (this->mini_kb_index > 0)
                    this->mini_kb_index--;
                  else
                    this->mini_kb_index = str_len - 2;

                  targetMenu->list->set(0, MenuNode{String(char_array[this->mini_kb_index]).c_str(), false, TFTCYAN, 0, true, NULL});
                  this->buildButtons(targetMenu);
                }
              }
            #endif

            // Add SSID
            #if defined(HAS_C) && !defined(MARAUDER_CARDPUTER) && !defined(MARAUDER_CARDPUTER_ADV)
              if (c_btn.justPressed()) {
                while (!c_btn.justReleased()) {
                  c_btn.justPressed(); // Need to continue updating button hold status. My shitty library.

                  // Exit
                  if (c_btn.isHeld()) {
                    this->changeMenu(targetMenu->parentMenu);
                    return wifi_scan_obj.current_mini_kb_ssid;
                  }
                  delay(1);
                }

                if (!do_pass) {
                // If we have a string, add it to list of SSIDs
                  if (wifi_scan_obj.current_mini_kb_ssid != "") {
                    pressed = true;
                    ssid s = {wifi_scan_obj.current_mini_kb_ssid, random(1, 12), {random(256), random(256), random(256), random(256), random(256), random(256)}, false};
                    ssids->unshift(s);
                    wifi_scan_obj.current_mini_kb_ssid = "";
                  }
                }
              }
            #endif
          #endif

          #if defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
            for (int i = 0; i < 95; i++) {
              if ((M5CardputerKeyboard._ascii_list[i] != '(') &&
                  (M5CardputerKeyboard._ascii_list[i] != '`')) {
                if (this->isKeyPressed(M5CardputerKeyboard._ascii_list[i])) {
                  pressed = true;
                  wifi_scan_obj.current_mini_kb_ssid.concat(M5CardputerKeyboard._ascii_list[i]);
                }
                if (this->isKeyPressed(KEY_BACKSPACE)) {
                  pressed = true;
                  wifi_scan_obj.current_mini_kb_ssid.remove(wifi_scan_obj.current_mini_kb_ssid.length() - 1);
                }
              }
            }

            if (!do_pass) {
              if (this->isKeyPressed('`')) {
                this->changeMenu(targetMenu->parentMenu, true);
                return wifi_scan_obj.current_mini_kb_ssid;
              }

              if (this->isKeyPressed('(')) {
                if (!do_pass) {
                  if (wifi_scan_obj.current_mini_kb_ssid != "") {
                    pressed = true;
                    ssid s = {wifi_scan_obj.current_mini_kb_ssid, random(1, 12), {random(256), random(256), random(256), random(256), random(256), random(256)}, false};
                    ssids->unshift(s);
                    wifi_scan_obj.current_mini_kb_ssid = "";
                  }
                }
              }
            }
            else {
              if (this->isKeyPressed('(')) {
                this->changeMenu(targetMenu->parentMenu, true);
                return wifi_scan_obj.current_mini_kb_ssid;
              }

              if (this->isKeyPressed('`')) {
                this->changeMenu(targetMenu->parentMenu, true);
                return "";
              }
            }
            
          #endif

          // Keyboard functions for touch hardware
          #ifdef HAS_TOUCH
            bool touched = display_obj.updateTouch(&t_x, &t_y);

            uint8_t menu_button = display_obj.menuButton(&t_x, &t_y, touched);

            // Cycle char previous
            if (menu_button == UP_BUTTON) {
              pressed = true;
              if (this->mini_kb_index > 0)
                this->mini_kb_index--;
              else
                this->mini_kb_index = str_len - 2;

              targetMenu->list->set(0, MenuNode{String(char_array[this->mini_kb_index]).c_str(), false, TFTCYAN, 0, true, NULL});
              this->buildButtons(targetMenu);
              while (display_obj.updateTouch(&t_x, &t_y) > 0)
                delay(1);
              display_obj.menuButton(&t_x, &t_y, display_obj.updateTouch(&t_x, &t_y));
            }

            // Cycle char next
            if (menu_button == DOWN_BUTTON) {
              pressed = true;
              if (this->mini_kb_index < str_len - 2)
                this->mini_kb_index++;
              else
                this->mini_kb_index = 0;

              targetMenu->list->set(0, MenuNode{String(char_array[this->mini_kb_index]).c_str(), false, TFTCYAN, 0, true, NULL});
              this->buildButtons(targetMenu, 0, &char_array[this->mini_kb_index]);
              while (display_obj.updateTouch(&t_x, &t_y) > 0)
                delay(1);
              display_obj.menuButton(&t_x, &t_y, display_obj.updateTouch(&t_x, &t_y));
            }

            //// 5-WAY SWITCH STUFF
            // Add character when select button is pressed
            if (menu_button == SELECT_BUTTON) {
              pressed = true;
              wifi_scan_obj.current_mini_kb_ssid.concat(String(char_array[this->mini_kb_index]).c_str());
              while (display_obj.updateTouch(&t_x, &t_y) > 0)
                delay(1);
              display_obj.menuButton(&t_x, &t_y, display_obj.updateTouch(&t_x, &t_y));
            }

            // Remove character when select button is held
            if ((display_obj.isTouchHeld()) && (display_obj.menuButton(&t_x, &t_y, touched, true) == SELECT_BUTTON)) {
              pressed = true;
              wifi_scan_obj.current_mini_kb_ssid.remove(wifi_scan_obj.current_mini_kb_ssid.length() - 1);
              while (display_obj.menuButton(&t_x, &t_y, display_obj.updateTouch(&t_x, &t_y)) < 0)
                delay(1);
            }

            //// PARTIAL SWITCH STUFF
            // Advance char or add char
            #if (defined(HAS_D) && !defined(HAS_R))
              if (d_btn.justPressed()) {
                bool was_held = false;
                pressed = true;
                while(!d_btn.justReleased()) {
                  d_btn.justPressed();

                  // Add letter to string
                  if (d_btn.isHeld()) {
                    wifi_scan_obj.current_mini_kb_ssid.concat(String(char_array[this->mini_kb_index]).c_str());
                    was_held = true;
                    break;
                  }
                }
                if (!was_held) {
                  if (this->mini_kb_index < str_len - 2)
                    this->mini_kb_index++;
                  else
                    this->mini_kb_index = 0;

                  targetMenu->list->set(0, MenuNode{String(char_array[this->mini_kb_index]).c_str(), false, TFTCYAN, 0, true, NULL});
                  this->buildButtons(targetMenu, 0, &char_array[this->mini_kb_index]);
                }
              }
            #endif

            // Prev char or remove char
            #if (defined(HAS_U) && !defined(HAS_L))
              if (u_btn.justPressed()) {
                bool was_held = false;
                pressed = true;
                while(!u_btn.justReleased()) {
                  u_btn.justPressed();

                  // Remove letter from string
                  if (u_btn.isHeld()) {
                    wifi_scan_obj.current_mini_kb_ssid.remove(wifi_scan_obj.current_mini_kb_ssid.length() - 1);
                    was_held = true;
                    break;
                  }
                }
                if (!was_held) {
                  if (this->mini_kb_index > 0)
                    this->mini_kb_index--;
                  else
                    this->mini_kb_index = str_len - 2;

                  targetMenu->list->set(0, MenuNode{String(char_array[this->mini_kb_index]).c_str(), false, TFTCYAN, 0, true, NULL});
                  this->buildButtons(targetMenu);
                }
              }
            #endif

            // Exit if UP button is held
            if ((display_obj.isTouchHeld()) && (display_obj.menuButton(&t_x, &t_y, touched, true) == UP_BUTTON)) {
              display_obj.clearScreen();
              while (display_obj.menuButton(&t_x, &t_y, display_obj.updateTouch(&t_x, &t_y)) < 0)
                delay(1);

              // Reset the touch keys so we don't activate the keys when we go back
              display_obj.menuButton(&t_x, &t_y, display_obj.updateTouch(&t_x, &t_y));
              this->changeMenu(targetMenu->parentMenu, true);
              return wifi_scan_obj.current_mini_kb_ssid;
            }

            // If the screen is touched but none of the keys are used, don't refresh display
            if (menu_button < 0)
              pressed = false;

          #endif

          // Display info on screen
          if (pressed) {
            this->displayCurrentMenu();
            display_obj.tft.setTextWrap(false);
            display_obj.tft.fillRect(0, SCREEN_HEIGHT / 3, SCREEN_WIDTH, STATUS_BAR_WIDTH, TFT_BLACK);
            display_obj.tft.fillRect(0, SCREEN_HEIGHT / 3 + TEXT_HEIGHT * 2, SCREEN_WIDTH, STATUS_BAR_WIDTH, TFT_BLACK);
            display_obj.tft.setCursor(0, SCREEN_HEIGHT / 3);
            display_obj.tft.setTextColor(PW_SKY, PW_BG);
            display_obj.tft.println(wifi_scan_obj.current_mini_kb_ssid + "\n");
            display_obj.tft.setTextColor(PW_EMERALD, PW_BG);

            display_obj.tft.println(ssids->get(0).essid);

            display_obj.tft.setTextColor(TFT_ORANGE, PW_BG);
            #ifdef HAS_MINI_KB
              #if !defined(MARAUDER_CARDPUTER) && !defined(MARAUDER_CARDPUTER_ADV)
              display_obj.tft.println("U/D - Rem/Add Char");
              display_obj.tft.println("L/R - Prev/Nxt Char");
              #endif
              if (!do_pass) {
                #if defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
                  display_obj.tft.println("Enter - Save");
                  display_obj.tft.println("Esc - Exit");
                #else
                  display_obj.tft.println("C - Save");
                  display_obj.tft.println("C(Hold) - Exit");
                #endif
              }
              else {
                #if defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
                  display_obj.tft.println("Enter - Enter");
                #else
                  display_obj.tft.println("C(Hold) - Enter");
                #endif
              }
            #endif

            #ifdef HAS_TOUCH
              display_obj.tft.println("U/D - Prev/Nxt Char");
              display_obj.tft.println("C - Add Char");
              display_obj.tft.println("C(Hold) - Rem Char");
              display_obj.tft.println("U(Hold) - Enter");
            #endif
            pressed = false;
          }
        }
      //#endif
    #endif
  }
#endif

void MenuFunctions::releaseSavedWifiMenu() {
  if (savedWifiMenu.list != nullptr) {
    savedWifiMenu.list->clear();
    delete savedWifiMenu.list;
    savedWifiMenu.list = nullptr;
  }
}

void MenuFunctions::buildSavedWifiMenu(bool replace_mode) {
  this->releaseSavedWifiMenu();
  savedWifiMenu.list = new LinkedList<MenuNode>();
  savedWifiMenu.selected = 0;
  savedWifiMenu.parentMenu = &deviceMenu;
  savedWifiMenu.name = replace_mode ? "Replace Saved WiFi" : "Saved WiFi";

  this->addNodes(&savedWifiMenu, replace_mode ? "Cancel" : text09, TFTLIGHTGREY, 0, [this, replace_mode]() {
    if (replace_mode)
      wifi_scan_obj.discardPendingWifiCredential();
    this->changeMenu(savedWifiMenu.parentMenu, true);
    saved_wifi_release_pending = true;
  });

  const uint8_t count = settings_obj.getSavedWifiCount();
  for (uint8_t index = 0; index < count; index++) {
    String ssid;
    String password;
    if (!settings_obj.loadSavedWifiCredential(index, ssid, password))
      continue;
    String label = replace_mode ? "Replace " + ssid : "Remove " + ssid;
    this->addNodes(&savedWifiMenu, label.c_str(), replace_mode ? TFTORANGE : TFTRED, 0, [this, index, replace_mode]() {
      if (replace_mode)
        wifi_scan_obj.savePendingWifiCredential(index);
      else
        settings_obj.removeSavedWifiCredential(index);

      // Leave before freeing the node whose callback is currently running.
      // The menu is rebuilt on demand, so another profile can be removed by
      // reopening Manage Saved WiFi.
      this->changeMenu(savedWifiMenu.parentMenu, true);
      saved_wifi_release_pending = true;
    });
  }
}

void MenuFunctions::setupSDFileList(bool update) {
  #ifdef HAS_SD
    resetOwnedList(sd_obj.sd_files);

    if (!update)
      sd_obj.listDirToLinkedList(sd_obj.sd_files);
    else
      sd_obj.listDirToLinkedList(sd_obj.sd_files, "/", ".bin");
  #endif
}

void MenuFunctions::buildSDFileMenu(bool update) {
  if (!update) {
    this->buildSDDeleteBrowser("/", true);
    return;
  }

  this->setupSDFileList(update);

  resetOwnedList(sdDeleteMenu.list);

  sdDeleteMenu.name = "Bin Files";

  this->addNodes(&sdDeleteMenu, text09, TFTLIGHTGREY, 0, [this]() {
    this->changeMenu(sdDeleteMenu.parentMenu, true);
  });

  for (int x = 0; x < sd_obj.sd_files->size(); x++) {
    this->addNodes(&sdDeleteMenu, sd_obj.sd_files->get(x).c_str(), TFTCYAN, SD_UPDATE, [this, x]() {
      wifi_scan_obj.currentScanMode = OTA_UPDATE;
      this->changeMenu(&failedUpdateMenu, true);
      sd_obj.runUpdate("/" + sd_obj.sd_files->get(x));
    });
  }
}

String MenuFunctions::parentSDPath(const String& path) const {
  if (path == "/")
    return "/";

  int slash = path.lastIndexOf('/');
  return slash <= 0 ? "/" : path.substring(0, slash);
}

bool MenuFunctions::isSDFileSelected(const String& path) const {
  if (sd_delete_selection == nullptr)
    return false;

  for (int i = 0; i < sd_delete_selection->size(); i++) {
    if (sd_delete_selection->get(i) == path)
      return true;
  }
  return false;
}

void MenuFunctions::toggleSDDeleteSelection(const String& path) {
  for (int i = 0; i < sd_delete_selection->size(); i++) {
    if (sd_delete_selection->get(i) == path) {
      sd_delete_selection->remove(i);
      return;
    }
  }
  sd_delete_selection->add(path);
}

void MenuFunctions::ensureSDDeleteBrowserResources() {
  if (sdDeleteMenu.list == nullptr)
    sdDeleteMenu.list = new LinkedList<MenuNode>();
  if (sd_browser_entries == nullptr)
    sd_browser_entries = new LinkedList<SDDirectoryEntry>();
  if (sd_delete_selection == nullptr)
    sd_delete_selection = new LinkedList<String>();
  sd_browser_release_pending = false;
}

void MenuFunctions::releaseSDDeleteBrowserResources() {
  if (sdDeleteMenu.list != nullptr) {
    sdDeleteMenu.list->clear();
    delete sdDeleteMenu.list;
    sdDeleteMenu.list = nullptr;
  }
  if (sd_browser_entries != nullptr) {
    sd_browser_entries->clear();
    delete sd_browser_entries;
    sd_browser_entries = nullptr;
  }
  if (sd_delete_selection != nullptr) {
    sd_delete_selection->clear();
    delete sd_delete_selection;
    sd_delete_selection = nullptr;
  }
  sd_browser_path = "/";
  sd_browser_release_pending = false;
}

void MenuFunctions::buildSDDeleteBrowser(const String& path, bool reset_selection) {
  this->ensureSDDeleteBrowserResources();

  if (reset_selection)
    sd_delete_selection->clear();

  sd_browser_path = path;
  sd_browser_entries->clear();
  sd_obj.listDirectory(path, sd_browser_entries);

  sdDeleteMenu.list->clear();
  delete sdDeleteMenu.list;
  sdDeleteMenu.list = new LinkedList<MenuNode>();
  sdDeleteMenu.selected = 0;
  sdDeleteMenu.name = path == "/" ? "SD File Browser" : path;

  this->addNodes(&sdDeleteMenu, text09, TFTLIGHTGREY, 0, [this, path]() {
    if (path == "/") {
      sd_delete_selection->clear();
      this->changeMenu(sdDeleteMenu.parentMenu, true);
      return;
    }
    this->buildSDDeleteBrowser(this->parentSDPath(path));
    this->changeMenu(&sdDeleteMenu, true);
  });

  if (path == "/") {
    this->addNodes(&sdDeleteMenu, "Delete Selected", TFTRED, 0, [this]() {
      display_obj.clearScreen();
      display_obj.tft.setTextWrap(false);
      display_obj.tft.setCursor(0, SCREEN_HEIGHT / 3);
      display_obj.tft.setTextColor(PW_SKY, PW_BG);

      int deleted = 0;
      for (int i = 0; i < sd_delete_selection->size(); i++) {
        String selected_path = sd_delete_selection->get(i);
        if (sd_obj.removeFile(selected_path)) {
          Serial.println("Deleted " + selected_path);
          deleted++;
        }
        else {
          Serial.println("Could not delete " + selected_path);
        }
      }
      sd_delete_selection->clear();
      display_obj.tft.println("Deleted " + String(deleted) + " file(s)");
      delay(1000);
      this->buildSDDeleteBrowser("/");
      this->changeMenu(&sdDeleteMenu, true);
    });

    this->addNodes(&sdDeleteMenu, "Deselect All", TFTYELLOW, 0, [this]() {
      sd_delete_selection->clear();
      for (int index = 0; index < current_menu->list->size(); index++) {
        MenuNode node = current_menu->list->get(index);
        node.selected = false;
        current_menu->list->set(index, node);
      }
      this->buildButtons(current_menu, menu_start_index);
      this->displayCurrentMenu(menu_start_index);
    });
  }

  for (int i = 0; i < sd_browser_entries->size(); i++) {
    SDDirectoryEntry entry = sd_browser_entries->get(i);
    if (entry.is_directory) {
      String label = "[DIR] " + entry.name;
      this->addNodes(&sdDeleteMenu, label.c_str(), TFTYELLOW, SD_UPDATE, [this, entry]() {
        this->buildSDDeleteBrowser(entry.path);
        this->changeMenu(&sdDeleteMenu, true);
      });
    }
    else {
      this->addNodes(
        &sdDeleteMenu,
        entry.name.c_str(),
        TFTCYAN,
        SD_UPDATE,
        [this, entry]() {
          this->toggleSDDeleteSelection(entry.path);
          MenuNode node = current_menu->list->get(current_menu->selected);
          node.selected = this->isSDFileSelected(entry.path);
          current_menu->list->set(current_menu->selected, node);
        },
        this->isSDFileSelected(entry.path)
      );
    }
  }
}


// Function to add MenuNodes to a menu
void MenuFunctions::addNodes(Menu * menu, const char* name, uint8_t color, int place, std::function<void()> callable, bool selected)
{
  //Serial.println("Building node: " + name);
  menu->list->add(MenuNode{String(name), false, color, place, selected, callable});
}

void MenuFunctions::setGraphScale(float scale) {
  this->_graph_scale = scale;
}

float MenuFunctions::calculateGraphScale(uint8_t value) {
  if ((value * this->_graph_scale < GRAPH_VERT_LIM) && (value * this->_graph_scale > GRAPH_VERT_LIM * 0.75)) {
    return this->_graph_scale;  // No scaling needed if the value is within the limit
  }

  if (value < GRAPH_VERT_LIM)
    return 1.0;

  // Calculate the multiplier proportionally
  return (0.75 * GRAPH_VERT_LIM) / value;
}

float MenuFunctions::calculateGraphScale(int16_t value) {
  if ((value * this->_graph_scale < GRAPH_VERT_LIM) && (value * this->_graph_scale > GRAPH_VERT_LIM * 0.75)) {
    return this->_graph_scale;  // No scaling needed if the value is within the limit
  }

  if (value < GRAPH_VERT_LIM)
    return 1.0;

  // Calculate the multiplier proportionally
  return (0.75 * GRAPH_VERT_LIM) / value;
}

float MenuFunctions::graphScaleCheck(const int16_t array[SCREEN_WIDTH]) {
  int16_t maxValue = 0;

  // Iterate through the array to find the highest value
  for (int16_t i = 0; i < SCREEN_WIDTH; i++) {
    if (array[i] > maxValue) {
      maxValue = array[i];
    }
  }

  // If the highest value exceeds GRAPH_VERT_LIM, call calculateMultiplier
  if (maxValue > GRAPH_VERT_LIM) {
    return this->calculateGraphScale(maxValue);
  }

  // If the highest value does not exceed GRAPH_VERT_LIM, return 1.0
  return 1.0;
}

float MenuFunctions::graphScaleCheckSmall(const uint8_t array[CHAN_PER_PAGE]) {
  uint8_t maxValue = 0;

  // Iterate through the array to find the highest value
  for (uint8_t i = 0; i < CHAN_PER_PAGE; i++) {
    if (array[i] > maxValue) {
      maxValue = array[i];
    }
  }

  // If the highest value exceeds GRAPH_VERT_LIM, call calculateMultiplier
  if (maxValue > GRAPH_VERT_LIM) {
    return this->calculateGraphScale(maxValue);
  }

  // If the highest value does not exceed GRAPH_VERT_LIM, return 1.0
  return 1.0;
}

void MenuFunctions::drawMaxLine(int16_t value, uint16_t color) {
  display_obj.tft.drawLine(0, TFT_HEIGHT - (value * this->_graph_scale), TFT_WIDTH, TFT_HEIGHT - (value * this->_graph_scale), color);
  display_obj.tft.setCursor(0, TFT_HEIGHT - (value * this->_graph_scale));
  display_obj.tft.setTextColor(color, PW_BG);
  display_obj.tft.setTextSize(1);
  display_obj.tft.println((String)(value / BASE_MULTIPLIER));
}

void MenuFunctions::drawMaxLine(uint8_t value, uint16_t color) {
  //display_obj.tft.drawLine(0, TFT_HEIGHT - (value * this->_graph_scale), TFT_WIDTH, TFT_HEIGHT - (value * this->_graph_scale), color);
  display_obj.tft.setCursor(0, TFT_HEIGHT - (value * this->_graph_scale));
  display_obj.tft.setTextColor(color, PW_BG);
  display_obj.tft.setTextSize(1);
  display_obj.tft.println((String)value);
}

void MenuFunctions::drawGraphSmall(uint8_t *values) {
  uint8_t maxValue = 0;
  //(i + (CHAN_PER_PAGE * (this->activity_page - 1)))

  int bar_width = SCREEN_WIDTH / (CHAN_PER_PAGE * 2);
  //display_obj.tft.fillRect(0, TFT_HEIGHT / 2 + 1, SCREEN_WIDTH, (TFT_HEIGHT / 2) + 1, TFT_BLACK);

  #ifndef HAS_DUAL_BAND
    for (int i = 1; i < CHAN_PER_PAGE + 1; i++) {
      int targ_val = i + (CHAN_PER_PAGE * (wifi_scan_obj.activity_page - 1)) - 1;
      int x_mult = (i * 2) - 1;
      int x_coord = (SCREEN_WIDTH / (CHAN_PER_PAGE * 2)) * (x_mult - 1);

      if (values[targ_val] > maxValue) {
        maxValue = values[targ_val];
      }

      if (values[targ_val] * this->_graph_scale <= GRAPH_VERT_LIM) {
        display_obj.tft.fillRect(x_coord, SCREEN_HEIGHT / 2 + 1, bar_width, SCREEN_HEIGHT / 2 + 1, TFT_BLACK);
        display_obj.tft.fillRect(x_coord, SCREEN_HEIGHT - (values[targ_val] * this->_graph_scale), bar_width, values[targ_val] * this->_graph_scale, PW_SKY);
      }

      display_obj.tft.drawLine(x_coord - 2, SCREEN_HEIGHT - GRAPH_VERT_LIM - (CHAR_WIDTH * 2), x_coord - 2, SCREEN_HEIGHT, PW_WHITE);
    }
  #else
    for (int i = 1; i < CHAN_PER_PAGE + 1; i++) {
      int targ_val = i + (CHAN_PER_PAGE * (wifi_scan_obj.activity_page - 1)) - 1;
      int x_mult = (i * 2) - 1;
      int x_coord = (SCREEN_WIDTH / (CHAN_PER_PAGE * 2)) * (x_mult - 1);

      if (values[targ_val] > maxValue) {
        maxValue = values[targ_val];
      }

      if (values[targ_val] * this->_graph_scale <= GRAPH_VERT_LIM) {
        display_obj.tft.fillRect(x_coord, SCREEN_HEIGHT / 2 + 1, bar_width + 3, SCREEN_HEIGHT / 2 + 1, TFT_BLACK);
        display_obj.tft.fillRect(x_coord, SCREEN_HEIGHT - (values[targ_val] * this->_graph_scale), bar_width, values[targ_val] * this->_graph_scale, PW_SKY);
      }

      display_obj.tft.drawLine(x_coord - 2, SCREEN_HEIGHT - GRAPH_VERT_LIM - (CHAR_WIDTH * 2), x_coord - 2, SCREEN_HEIGHT, PW_WHITE);
    }
  #endif

  this->drawMaxLine(maxValue, PW_EMERALD); // Draw max
}

void MenuFunctions::drawGraph(int16_t *values) {
  #if !defined(MARAUDER_CARDPUTER) && !defined(MARAUDER_CARDPUTER_ADV)
    int width = TFT_WIDTH;
  #else
    int width = SCREEN_WIDTH;
  #endif

  int16_t maxValue = 0;
  int total = 0;
  for (int i = width - 1; i >= 0; i--) {
    if (values[i] >= 0) {
      total = total + values[i];
      if (values[i] > maxValue) {
        maxValue = values[i];
      }
      #if !defined(MARAUDER_CARDPUTER) && !defined(MARAUDER_CARDPUTER_ADV)
        display_obj.tft.drawLine(i, TFT_HEIGHT, i, TFT_HEIGHT - GRAPH_VERT_LIM, TFT_BLACK);
        display_obj.tft.drawLine(i, TFT_HEIGHT, i, TFT_HEIGHT - (values[i] * this->_graph_scale), PW_SKY);
      #else
        display_obj.tft.drawLine(i, TFT_WIDTH, i, TFT_WIDTH - GRAPH_VERT_LIM, TFT_BLACK);
        display_obj.tft.drawLine(i, TFT_WIDTH, i, TFT_WIDTH - (values[i] * this->_graph_scale), PW_SKY);
        display_obj.tft.setCursor(0, 0);
        display_obj.tft.setTextColor(PW_WHITE, PW_BG);
      #endif
    }
    else {
      int16_t ch_val = values[i] * -1;
      #if !defined(MARAUDER_CARDPUTER) && !defined(MARAUDER_CARDPUTER_ADV)
        display_obj.tft.drawLine(i, TFT_HEIGHT, i, TFT_HEIGHT - GRAPH_VERT_LIM, TFT_BLACK);
        display_obj.tft.drawLine(i, TFT_HEIGHT, i, TFT_HEIGHT - GRAPH_VERT_LIM, PW_RED);
        display_obj.tft.setCursor(i, TFT_HEIGHT - GRAPH_VERT_LIM);
      #else
        display_obj.tft.drawLine(i, TFT_WIDTH, i, TFT_WIDTH - GRAPH_VERT_LIM, TFT_BLACK);
        display_obj.tft.drawLine(i, TFT_WIDTH, i, TFT_WIDTH - GRAPH_VERT_LIM, PW_RED);
        display_obj.tft.setCursor(i, TFT_WIDTH - GRAPH_VERT_LIM);
      #endif
      display_obj.tft.setTextColor(PW_BG, PW_RED);
      display_obj.tft.setTextSize(1);
      display_obj.tft.println((String)ch_val);
    }
  }

  this->drawMaxLine(maxValue, PW_EMERALD); // Draw max
  this->drawMaxLine((int16_t)(total / TFT_WIDTH), TFT_ORANGE); // Draw average
}

void MenuFunctions::renderGraphUI(uint8_t scan_mode) {
  display_obj.tft.setTextColor(PW_WHITE, PW_BG);
  if (scan_mode == WIFI_SCAN_CHAN_ANALYZER)
    display_obj.tft.drawCentreString("Frames/" + (String)BANNER_TIME + "ms", SCREEN_WIDTH / 2, SCREEN_HEIGHT - GRAPH_VERT_LIM - (CHAR_WIDTH * 2), 1);
  else if (scan_mode == BT_SCAN_ANALYZER)
    display_obj.tft.drawCentreString("BLE Beacons/" + (String)BANNER_TIME + "ms", SCREEN_WIDTH / 2, SCREEN_HEIGHT - GRAPH_VERT_LIM - (CHAR_WIDTH * 2), 1);
  display_obj.tft.drawLine(0, SCREEN_HEIGHT - GRAPH_VERT_LIM - 1, SCREEN_WIDTH, SCREEN_HEIGHT - GRAPH_VERT_LIM - 1, PW_WHITE);
  display_obj.tft.setCursor(0, SCREEN_HEIGHT - GRAPH_VERT_LIM - (CHAR_WIDTH * 8));
  display_obj.tft.setTextSize(1);
  display_obj.tft.setTextColor(PW_EMERALD, PW_BG);
  display_obj.tft.println("Max");
  display_obj.tft.setTextColor(TFT_ORANGE, PW_BG);
  display_obj.tft.println("Average");
  display_obj.tft.setTextColor(PW_RED, PW_BG);
  if (scan_mode != BT_SCAN_ANALYZER)
    display_obj.tft.println("Channel Marker");
}

uint16_t MenuFunctions::getColor(uint16_t color) {
  // Zero palette for menu rows: the marauder colour codes keep their
  // meaning but land on the PW_ hues. Orange/yellow stay themselves -
  // they are warning/attention colours with no palette equivalent.
  if (color == TFTWHITE) return PW_WHITE;
  else if (color == TFTCYAN) return PW_SKY;
  else if (color == TFTBLUE) return PW_VIOLET;
  else if (color == TFTRED) return PW_RED;
  else if (color == TFTGREEN) return PW_EMERALD;
  else if (color == TFTGREY) return PW_GRAY;
  else if (color == TFTGRAY) return PW_GRAY;
  else if (color == TFTMAGENTA) return PW_VIOLET;
  else if (color == TFTVIOLET) return PW_VIOLET;
  else if (color == TFTORANGE) return TFT_ORANGE;
  else if (color == TFTYELLOW) return TFT_YELLOW;
  else if (color == TFTLIGHTGREY) return PW_GRAY;
  else if (color == TFTPURPLE) return PW_VIOLET;
  else if (color == TFTNAVY) return TFT_NAVY;
  else if (color == TFTSILVER) return PW_GRAY;
  else if (color == TFTDARKGREY) return PW_GRAY;
  else if (color == TFTSKYBLUE) return PW_SKY;
  else if (color == TFTLIME) return PW_EMERALD;
  else return color;
}

// Function to change menu
void MenuFunctions::changeMenu(Menu* menu, bool simple_change) {
  #ifdef HAS_SD
    const bool leaving_sd_browser = current_menu == &sdDeleteMenu && menu != &sdDeleteMenu;
  #endif

  if (!simple_change) {
    //display_obj.initScrollValues();
    //display_obj.setupScrollArea(TOP_FIXED_AREA, BOT_FIXED_AREA);
    display_obj.init();

    #ifdef HAS_ILI9341
      extern void backlightOn();
	  backlightOn();
    #endif
  }
  current_menu = menu;

  current_menu->selected = 0;
  marquee_menu = nullptr;
  marquee_selected = 0xFFFF;
  marquee_rendered_offset = 0;
  marquee_max_offset = 0;
  // PURE WARDRIVER Fix1: never carry a half-finished touch gesture into
  // another menu - the button indexes are rebuilt by buildButtons() below.
  menu_direct_button = -1;
  menu_touch_button = -1;
  menu_up_repeat.reset();
  menu_down_repeat.reset();

  buildButtons(menu);

  displayCurrentMenu();

  #ifdef HAS_SD
    if (leaving_sd_browser)
      sd_browser_release_pending = true;
  #endif

  //#ifdef MARAUDER_V8
  //  digitalWrite(TFT_BL, HIGH);
  //#endif
}

void MenuFunctions::buildButtons(Menu *menu, int starting_index, const char* button_name) {
  if (menu->list == NULL || menu->list->size() == 0)
      return;

  if (starting_index >= menu->list->size())
    starting_index = menu->list->size() - BUTTON_SCREEN_LIMIT;
  if (starting_index < 0)
    starting_index = 0;

  this->menu_start_index = starting_index;

  uint8_t visible_buttons = min(BUTTON_SCREEN_LIMIT, menu->list->size() - starting_index);

  for (uint8_t i = 0; i < visible_buttons; i++) {
    MenuNode node = menu->list->get(starting_index + i);
    uint16_t color = (node.icon == SETTINGS && node.color == TFTLIGHTGREY) ? (node.selected ? TFT_GREEN : TFT_RED) : this->getColor(node.color);

    char buf[64];

    if (button_name != nullptr && button_name[0] != '\0') {
      strncpy(buf, button_name, sizeof(buf));
      buf[sizeof(buf) - 1] = '\0';
    } else {
      node.name.toCharArray(buf, sizeof(buf));
    }

    // Zero design (mockup): rows are plain white text on the screen, the
    // settings row keeps green/red as its on/off text. This only sets the
    // unselected look - displayCurrentMenu/buttonSelected re-init the key
    // for the selected state.
    display_obj.key[i].initButton(&display_obj.tft,
                                  KEY_X,
                                  KEY_Y + i * (KEY_H + KEY_SPACING_Y),
                                  KEY_W,
                                  KEY_H,
                                  PW_BG,
                                  PW_BG,
                                  (node.icon == SETTINGS && node.color == TFTLIGHTGREY) ? color : PW_WHITE,
                                  buf,
                                  KEY_TEXTSIZE);

    #if defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
      display_obj.key[i].setLabelDatum(BUTTON_PADDING - (KEY_W / 2), 4, ML_DATUM);
    #else
      display_obj.key[i].setLabelDatum(BUTTON_PADDING - (KEY_W / 2), 2, ML_DATUM);
    #endif
  }

  for (int i = BUTTON_ARRAY_LEN; i < BUTTON_ARRAY_LEN + 3; i++) {
    uint16_t x = TFT_WIDTH / 2;
    uint16_t y = TFT_HEIGHT / 3 * (i - BUTTON_ARRAY_LEN) + ((TFT_HEIGHT / 3) / 2);
    uint16_t w = TFT_WIDTH;
    uint16_t h = TFT_HEIGHT / 3 - 1;

    display_obj.key[i].initButton(&display_obj.tft,
                                  x,
                                  y,
                                  w,
                                  h,
                                  TFT_LIGHTGREY,
                                  TFT_BLACK,
                                  TFT_BLACK,
                                  "Chicken",
                                  1);
  }
}

void MenuFunctions::displayCurrentMenu(int start_index)
{
  // Side mode leaves the wardrive dashboard in landscape - every menu
  // draws portrait again (a no-op on boards that never leave it).
  display_obj.tft.setRotation(pwRotation());
  //Serial.println(F("Displaying current menu..."));
  marquee_menu = nullptr;
  marquee_selected = 0xFFFF;
  marquee_rendered_offset = 0;
  marquee_max_offset = 0;
  marquee_selected_since = 0;
  #ifdef HAS_FULL_SCREEN
    if (current_menu == &mainMenu) {
      this->displayHomeMenu();
      this->displayMenuButtons();
      return;
    }
  #endif
  display_obj.clearScreen();
  display_obj.updateBanner(current_menu->name);
  display_obj.tft.setTextColor(TFT_LIGHTGREY, TFT_DARKGREY);
  this->drawStatusBar();

  if (current_menu->list != NULL)
  {
    #ifdef HAS_FULL_SCREEN
      display_obj.tft.setFreeFont(MENU_FONT);
    #endif

    #ifdef HAS_MINI_SCREEN
      display_obj.tft.setFreeFont(NULL);
      display_obj.tft.setTextSize(1);
    #endif

    for (uint16_t i = start_index; i < min(start_index + BUTTON_SCREEN_LIMIT, current_menu->list->size()); i++)
    {
      if (!current_menu || !current_menu->list || i >= current_menu->list->size())
        continue;
      uint16_t color = this->getColor(current_menu->list->get(i).color);
      #ifdef HAS_FULL_SCREEN
        bool is_setting_node = (current_menu->list->get(i).icon == SETTINGS && current_menu->list->get(i).color == TFTLIGHTGREY);
        if (is_setting_node && current_menu->selected == i) {
          // Settings row under the cursor: emerald outline like every other
          // row, the on/off colour stays the label colour.
          uint16_t setting_color = current_menu->list->get(i).selected ? PW_EMERALD : PW_RED;
          display_obj.key[i - start_index].initButton(&display_obj.tft, KEY_X, KEY_Y + (i - start_index) * (KEY_H + KEY_SPACING_Y), KEY_W, KEY_H, PW_EMERALD, PW_PANEL, setting_color, (char*)"", KEY_TEXTSIZE);
          display_obj.key[i - start_index].drawButton(false, this->menuLabelWindow(current_menu->list->get(i).name));
          display_obj.tft.drawXBitmap(0,
                                      KEY_Y + (i - start_index) * (KEY_H + KEY_SPACING_Y) - (ICON_H / 2),
                                      menu_icons[current_menu->list->get(i).icon],
                                      ICON_W,
                                      ICON_H,
                                      PW_PANEL,
                                      PW_GRAY);
        } else if ((!is_setting_node && current_menu->list->get(i).selected) || (current_menu->selected == i)) {
          // Zero design (mockup): selected = emerald outline on panel fill
          // with white text. Re-init because buildButtons only knows the
          // unselected look - drawButton(true) would invert to a white card.
          display_obj.key[i - start_index].initButton(&display_obj.tft, KEY_X, KEY_Y + (i - start_index) * (KEY_H + KEY_SPACING_Y), KEY_W, KEY_H, PW_EMERALD, PW_PANEL, PW_WHITE, (char*)"", KEY_TEXTSIZE);
          display_obj.key[i - start_index].drawButton(false, this->menuLabelWindow(current_menu->list->get(i).name));
          if ((current_menu->list->get(i).name != text09) && (current_menu->list->get(i).icon != 255))
            display_obj.tft.drawXBitmap(0,
                                        KEY_Y + (i - start_index) * (KEY_H + KEY_SPACING_Y) - (ICON_H / 2),
                                        menu_icons[current_menu->list->get(i).icon],
                                        ICON_W,
                                        ICON_H,
                                        PW_PANEL,
                                        PW_EMERALD);
        } else {
          display_obj.key[i - start_index].drawButton(false, this->menuLabelWindow(current_menu->list->get(i).name));
          if ((current_menu->list->get(i).name != text09) && (current_menu->list->get(i).icon != 255))
            display_obj.tft.drawXBitmap(0,
                                        KEY_Y + (i - start_index) * (KEY_H + KEY_SPACING_Y) - (ICON_H / 2),
                                        menu_icons[current_menu->list->get(i).icon],
                                        ICON_W,
                                        ICON_H,
                                        PW_BG,
                                        is_setting_node ? PW_GRAY : color);
        }

      #endif

      #ifdef HAS_MINI_SCREEN
        if ((current_menu->selected == i) || ((current_menu->list->get(i).icon != SETTINGS || current_menu->list->get(i).color != TFTLIGHTGREY) && current_menu->list->get(i).selected))
          this->drawMiniMenuButton(i - start_index, i, true);
        else 
          this->drawMiniMenuButton(i - start_index, i, false);
      #endif
    }
    display_obj.tft.setFreeFont(NULL);
  }

  this->displayMenuButtons();
}

// PURE WARDRIVER home dashboard (blue theme): status row, AP counters,
// GPS/SD box and three big SCAN/SYNC/MENU buttons. Navigation reuses the
// standard UP/DOWN/SELECT touch zones.
// PURE WARDRIVER: the battery cell of the home status row, in the home style
// (font 1, right aligned, white on navy). Shared by displayHomeMenu() and the
// periodic refresh in updateStatusBar(): the status-bar variant battery()
// paints a grey rect from x=204 and "100%" in font 2 ON TOP of the home's
// font-1 "BAT 100%" (188..236) - that is the grey block with the wrong size
// in the corner. The cell is cleared first because the string can shrink
// ("BAT 100%" -> "BAT --") and the periodic call would leave the tail behind.
// PURE WARDRIVER input lock (D1): tiny padlock, `size` px square. Flat
// geometry on purpose - it has to stay readable in a 9 px status line.
void MenuFunctions::drawLockIcon(int x, int y, int size, uint16_t fg,
                                 uint16_t bg) {
  #ifdef HAS_SCREEN
    if (size < 8)
      return;
    display_obj.tft.fillRect(x, y, size, size, bg);
    const int bw = size - 2;        // body width
    const int bh = (size / 2) + 1;  // body height
    const int bx = x + 1;
    const int by = y + size - bh;
    // shackle: open-bottom frame above the body
    const int sy = y + 1;
    const int sh = by - sy;
    if (sh >= 2) {
      display_obj.tft.drawFastVLine(bx + 2, sy + 1, sh - 1, fg);
      display_obj.tft.drawFastVLine(bx + bw - 3, sy + 1, sh - 1, fg);
      display_obj.tft.drawFastHLine(bx + 2, sy, bw - 4, fg);
    }
    // body with a keyhole cut
    display_obj.tft.fillRect(bx, by, bw, bh, fg);
    display_obj.tft.fillRect(bx + bw / 2, by + 1, 1, bh - 2, bg);
  #endif
}

// PURE WARDRIVER input lock (D1): what the user sees when the combo
// completes - toast, backlight, back to the menu they were in.
void MenuFunctions::unlockFeedback(uint32_t now_ms) {
  #ifdef HAS_SCREEN
    extern void backlightOn();
    backlightOn();
    this->screen_dimmed = false;
    this->last_ui_activity_ms = now_ms;
    display_obj.clearScreen();
    display_obj.showCenterText("input unlocked", TFT_HEIGHT / 2, true);
    delay(800);
    this->changeMenu(current_menu, true);
  #endif
}

void MenuFunctions::drawHomeBattery() {
  #ifdef HAS_SCREEN
    // Runtime dimensions: the home path can be in side mode, where the
    // rotation has already swapped width and height.
    const uint16_t scr_w = display_obj.tft.width();
    const uint16_t scr_h = display_obj.tft.height();
    const bool compact = (scr_h < 200);
    const uint16_t status_y = compact ? 1 : 4;
    #ifdef HAS_BATTERY
      int8_t lvl = battery_obj.getBatteryLevel();
      String batt = (lvl >= 0) ? ("BAT " + String(lvl) + "%") : "BAT --";
    #else
      // PURE WARDRIVER: this board has no battery circuit at all - it can
      // only run on external power, which counts as full (tester list).
      String batt = "BAT100%";
    #endif
    const int batt_x = scr_w - 4 - batt.length() * 6;
    // 9 px = one font-1 line - stays clear of the cyan separator
    // (line_y = 11 compact / 16 otherwise).
    display_obj.tft.fillRect(batt_x, status_y, scr_w - batt_x, 9, PW_BG);
    display_obj.tft.setTextSize(1);
    display_obj.tft.setTextColor(TFT_WHITE);
    display_obj.tft.drawString(batt, batt_x, status_y, 1);
    // PURE WARDRIVER input lock (D1): padlock left of the battery text,
    // cleared on every redraw so it vanishes with the lock.
    const int lock_x = batt_x - 12;
    display_obj.tft.fillRect(lock_x, status_y, 11, 9, PW_BG);
    if (this->input_lock.locked)
      this->drawLockIcon(lock_x, status_y, 9, TFT_RED, PW_BG);
  #endif
}

void MenuFunctions::displayHomeMenu() {
  #ifdef HAS_SCREEN
    // Side mode (echo_name): the dashboard turns a quarter turn while
    // every other screen stays portrait - set it FIRST so width/height
    // below follow the rotation (the compact layout family then carries
    // the landscape view, as built for the CP-ADV panel).
    display_obj.tft.setRotation(pwHomeRotation());
    const uint16_t scr_w = display_obj.tft.width();
    const uint16_t scr_h = display_obj.tft.height();
    // Keep the SCAN/STOP label in sync with the wardrive state.
    // Armed stop shows SURE? until the 5s window expires.
    if (current_menu->list != nullptr && current_menu->list->size() > 0) {
      MenuNode scanNode = current_menu->list->get(0);
      if (current_menu == &mainMenu && wifi_scan_obj.currentScanMode == WIFI_SCAN_WAR_DRIVE) {
        if (this->stop_arm_ms != 0 && (millis() - this->stop_arm_ms) < 5000)
          scanNode.name = "SURE?";
        else {
          scanNode.name = "STOP";
          this->stop_arm_ms = 0;
        }
      } else {
        scanNode.name = (wifi_scan_obj.currentScanMode == WIFI_SCAN_WAR_DRIVE) ? "STOP" : "SCAN";
      }
      current_menu->list->set(0, scanNode);
    }
    // PURE WARDRIVER: dark background with the Zero palette (PW_* in
    // configs.h) instead of the old navy.
    display_obj.tft.fillScreen(PW_BG);
    display_obj.tft.setTextWrap(false);
    display_obj.tft.setFreeFont(NULL);

    // PURE WARDRIVER: the dashboard was laid out for the tall V8 panel
    // (240x320). Short landscape panels (CP-ADV: 240x135) get a compact
    // layout - everything below y=135 was cut off there. Narrow portrait
    // panels (T-Display: 135/170 wide) keep the tall layout but lose the
    // CLUSTER text and shorten the counter pills.
    const bool compact = (scr_h < 200);
    const bool narrow = (scr_w < 200);
    #ifdef HAS_TOUCH
      // Touch home buttons: one row of three columns along the bottom
      // (mockup). The tester list reserves the space above it, so the two
      // blocks can never collide.
      const uint16_t home_btn_h = 34;
      const uint16_t home_btn_y = scr_h - 8 - home_btn_h;
    #endif
    const uint16_t status_y = compact ? 1 : 4;
    const uint16_t line_y = compact ? 11 : 16;
    const uint16_t label_y = compact ? 13 : 20;
    const uint8_t num_size = compact ? 4 : 5;
    // Number sits2 px higher on compact panels so its last row (y=46)
    // clears the counter boxes at y=49 instead of touching them.
    const uint16_t num_y = compact ? 20 : 36;
    const uint16_t detail_y = compact ? 55 : 80;

    // Status row: WARDRIVE + battery
    display_obj.tft.setTextSize(1);
    display_obj.tft.setTextColor(PW_EMERALD);
    display_obj.tft.setCursor(4, status_y);
    display_obj.tft.print("WARDRIVE");
    // PURE WARDRIVER Cluster state: searching (--) / linked (ON).
    // With a backlog the number is appended: on a drive there is no serial
    // console, so the screen is the only place to see the phone falling behind.
    // Narrow panels (135/170 px) have no room next to the battery.
    if (wardrive_node.isEnabled() && !narrow) {
      if (wardrive_node.linkState() == WardriveNode::WD_LINKED) {
        display_obj.tft.setTextColor(PW_SKY);
        display_obj.tft.print(" CLUSTER ON");
      } else {
        display_obj.tft.setTextColor(TFT_YELLOW);
        display_obj.tft.print(" CLUSTER --");
      }
    }
    // PURE WARDRIVER: off draws nothing at all - a grey "CLUSTER OFF" in the
    // status row only adds noise, the setting is off so the state is off.
    // PURE WARDRIVER: shared with the periodic refresh, so both draw the same
    // cell (see drawHomeBattery()).
    drawHomeBattery();
    // PURE WARDRIVER: the live channel lives in the expert box (TIME / CH /
    // DIST / RATE), not up here — the top row stays WARDRIVE / CLUSTER / BAT.
    display_obj.tft.drawFastHLine(0, line_y, scr_w, PW_EMERALD);

    // Scan results: big total on top, WIFI/BLE/FLOCK as colored pills below
    // (Zero design). Narrow panels use short labels so all three fit.
    display_obj.tft.setTextSize(1);
    display_obj.tft.setTextColor(PW_GRAY);
    display_obj.tft.drawCentreString("APs CAPTURED", scr_w / 2, label_y, 1);
    display_obj.tft.setTextSize(num_size);
    display_obj.tft.setTextColor(PW_WHITE);
    display_obj.tft.drawCentreString(String(wifi_scan_obj.beacon_frames + wifi_scan_obj.bt_frames), scr_w / 2, num_y, 1);
    display_obj.tft.setTextSize(1);
    {
      char p1[24], p2[24], p3[24];
      snprintf(p1, sizeof(p1), "WIFI %d", wifi_scan_obj.beacon_frames);
      snprintf(p2, sizeof(p2), "BLE %d", wifi_scan_obj.bt_frames);
      snprintf(p3, sizeof(p3), "FLOCK %d", wifi_scan_obj.flock_devices);
      // three pills = sum(len)*6 + 3*12 padding + 2*6 gaps
      uint16_t total = (strlen(p1) + strlen(p2) + strlen(p3)) * 6 + 48;
      if (narrow || total > scr_w - 8) {
        snprintf(p1, sizeof(p1), "W%d", wifi_scan_obj.beacon_frames);
        snprintf(p2, sizeof(p2), "B%d", wifi_scan_obj.bt_frames);
        snprintf(p3, sizeof(p3), "F%d", wifi_scan_obj.flock_devices);
        total = (strlen(p1) + strlen(p2) + strlen(p3)) * 6 + 48;
      }
      const uint16_t pill_h = compact ? 14 : 16;
      const uint16_t pill_y = compact ? (detail_y - 6) : detail_y;
      uint16_t px = (scr_w - total) / 2;
      const auto draw_pill = [&](const char* txt, uint16_t color) {
        const uint16_t w = strlen(txt) * 6 + 12;
        // Plain border, not a pill: the rounded ends belonged to the
        // hotspot settings sliders and looked wrong on the counters
        // (user decision 2026-12-04).
        display_obj.tft.drawRect(px, pill_y, w, pill_h, color);
        display_obj.tft.setTextColor(color);
        display_obj.tft.setCursor(px + 6, pill_y + (pill_h - 8) / 2);
        display_obj.tft.print(txt);
        px += w + 6;
      };
      draw_pill(p1, PW_EMERALD);
      draw_pill(p2, PW_SKY);
      draw_pill(p3, PW_VIOLET);
    }

    // GPS / state / SD box — expert rows (time/dist/coords) while scanning.
    const bool expert = (wifi_scan_obj.currentScanMode == WIFI_SCAN_WAR_DRIVE);
    // The pills sit at detail_y..detail_y+16 (80..96 on the full screens);
    // the expert box used to start at88 and was painted OVER their lower
    // half on the1.9" during a drive (tester R2-4). Start it at the pill
    // edge instead - every row inside is positioned relative to box_y, so
    // only the box moves, not its content.
    const uint16_t box_y = compact ? 64 : (expert ? 96 : 128);
    // Tight (128x128 Mini drive): the expert box would end at y=134 -
    // past the panel. Close it under the last row instead (SD ends
    // y=116, border at y=118); the portal/hints row stays below it.
    uint16_t box_h = compact ? (expert ? (narrow ? 55 : 70) : 44)
                             : (expert ? 92 : 54);
    // On the narrow two-key panels everything below the box belongs to the
    // button stack (T-Display sheet). The coordinate line wraps to two rows
    // there, which is what the expert box has to make room for - idle44,
    // expert94 (170x320: ends at y=172 resp. y=190; the buttons start at
    // y=272, the key legend fits as long as the bottom is <=256).
    if (narrow && !compact)
      box_h = expert ? 94 : 44;
    display_obj.tft.fillRoundRect(8, box_y, scr_w - 16, box_h, 4, PW_PANEL);
    display_obj.tft.drawRoundRect(8, box_y, scr_w - 16, box_h, 4, PW_BORDER);
    display_obj.tft.setTextSize(1);
    uint16_t row_y = box_y + 6;
    // PURE WARDRIVER: full-row fix indicator — green = fix, red = none,
    // readable at a glance from the corner of the eye.
    bool gps_fix = false;
    #ifdef HAS_GPS
      gps_fix = gps_obj.getGpsModuleStatus() && gps_obj.getFixStatus();
    #endif
    display_obj.tft.fillRect(8, row_y - 2, scr_w - 16, 12,
                             gps_fix ? PW_EMERALD : PW_RED);
    #ifdef HAS_GPS
      String gpsLine = "GPS ";
      if (gps_obj.getGpsModuleStatus()) {
        gpsLine += gps_fix
            ? "fix " + (String)gps_obj.getNumSats() + " sat"
            : "searching " + (String)gps_obj.getNumSats() + " sat";
      } else {
        gpsLine += "--";
      }
    #else
      String gpsLine = "GPS --";
    #endif
    display_obj.tft.setTextColor(gps_fix ? TFT_BLACK : TFT_WHITE);
    display_obj.tft.setCursor(16, row_y);
    display_obj.tft.print(gpsLine);
    row_y += 13;

    // SD line, shared by both layouts.
    String sdLine = "SD --";
    uint16_t sdColor = TFT_WHITE;
    #ifdef HAS_SD
      // Tight = compact + narrow + expert: the second column starts at
      // x=72, so only ~8 chars fit left of it (128x128 Mini drive).
      const bool tightSd = compact && narrow && expert;
      sdLine = "SD ";
      if (sd_obj.supported) {
        if (wifi_scan_obj.currentScanMode == WIFI_SCAN_WAR_DRIVE) {
          String fn = buffer_obj.getFileName();
          if (tightSd) {
            // The name is constant (wardrive_N) anyway - state only.
            sdLine += "rec";
          } else {
            // The compact box has a second column, so the file name has to
            // stay short enough to fit in front of it.
            sdLine += (fn.length() > 0) ? fn.substring(0, compact ? 15 : 18) : "recording";
          }
        } else {
          sdLine += "ready";
        }
      } else {
        sdLine += tightSd ? "none" : "no card";
        sdColor = TFT_RED;
      }
    #endif

    // Expert telemetry, shared by both layouts.
    char elapsed_text[16] = "--:--:--";
    String distance_text = "--";
    String rate_text = "--";
    String acc_text = "--";
    #ifdef HAS_GPS
      if (expert) {
        uint32_t elapsed_s = (millis() - wifi_scan_obj.wardrive_start_ms) / 1000;
        snprintf(elapsed_text, sizeof(elapsed_text), "%02lu:%02u:%02u",
                 (unsigned long)(elapsed_s / 3600), (unsigned)(elapsed_s / 60) % 60, (unsigned)elapsed_s % 60);
        const float distance_m = wifi_scan_obj.gps_tracker_stats.distanceMeters();
        distance_text = distance_m >= 1000.0f
            ? String(distance_m / 1000.0f, 2) + " km"
            : String(distance_m, 1) + " m";
        const uint32_t ap_total = wifi_scan_obj.beacon_frames + wifi_scan_obj.bt_frames;
        // Narrow panels only have room for the bare value in the right
        // column ("RATE 1590 AP/min" overflows a135-px panel) - the unit
        // is dropped there, see the RATE prints below.
        rate_text = (elapsed_s >= 5)
            ? String(ap_total * 60 / elapsed_s) + (narrow ? "" : " AP/min")
            : "--";
        acc_text = gps_obj.getFixStatus()
            ? String(gps_obj.getAccuracy(), 1) + "m"
            : "--";
      }
    #endif

    if (compact) {
      // Compact box: two columns, so the channel, the rate and the distance
      // share a row with the state and the file name.
      const uint16_t col_x = scr_w / 2 + 8;
      // Tight columns: on the 128x128 Mini panels col_x=72 leaves 56 px
      // left / 40 px right - "STATE SCANNING", the band suffix, "TIME "
      // and "DIST " would all collide with the second column, so the
      // rows show their value only there (every metric stays visible).
      const bool tight = narrow && expert;
      display_obj.tft.setTextColor(TFT_WHITE);
      display_obj.tft.setCursor(16, row_y);
      display_obj.tft.print(tight ? String("SCANNING")
                                  : String("STATE ") + (expert ? "SCANNING" : "IDLE"));
      if (expert) {
        display_obj.tft.setCursor(col_x, row_y);
        // band per mockup: channels1-14 =2.4 GHz, above =5 GHz (dropped
        // when tight - "CH 6 2.4G" would cross the box border)
        String chLine = String("CH ") + wifi_scan_obj.old_channel;
        if (!tight)
          chLine += (wifi_scan_obj.old_channel <= 14 ? " 2.4G" : " 5G");
        display_obj.tft.print(chLine);
      }
      row_y += 13;
      if (expert) {
        display_obj.tft.setTextColor(TFT_WHITE);
        display_obj.tft.setCursor(16, row_y);
        display_obj.tft.print(tight ? elapsed_text
                                    : String("TIME ") + elapsed_text);
        display_obj.tft.setCursor(col_x, row_y);
        // Narrow: value only - "RATE " + value would still overflow the
        // right column on the128-px Mini panels.
        display_obj.tft.print(narrow ? rate_text
                                     : String("RATE ") + rate_text);
      }
      row_y += 13;
      display_obj.tft.setTextColor(sdColor);
      display_obj.tft.setCursor(16, row_y);
      display_obj.tft.print(sdLine);
      if (expert) {
        display_obj.tft.setTextColor(TFT_WHITE);
        display_obj.tft.setCursor(col_x, row_y);
        display_obj.tft.print(tight ? distance_text
                                    : String("DIST ") + distance_text);
      }
      row_y += 13;
      // Mockup bottom row: portal address left, key hints right. The
      // coords row moves out - no room on135 px panels (GPS Data menu
      // still shows them in full).
      display_obj.tft.setTextColor(PW_GRAY);
      // The captive portal runs wildcard DNS: "wardrive.ui" resolves to
      // this device while the setup AP is up; the raw IP is the fallback
      // for every other network. Long addresses would run into the key
      // hints - those win, the portal line is dropped when it collides.
      String portal_line;
      {
        const IPAddress ap = WiFi.softAPIP();
        portal_line = (ap[0] != 0 || ap[3] != 0)
            ? "portal:" + ap.toString()
            : String("portal wardrive.ui");
      }
      const char *hints = "sel:( rows:;/.";
      const int hints_x = scr_w - 16 - (int)(strlen(hints) * 6);
      if (16 + (int)portal_line.length() * 6 + 4 <= hints_x) {
        display_obj.tft.setCursor(16, row_y);
        display_obj.tft.print(portal_line);
      }
      display_obj.tft.setCursor(hints_x, row_y);
      display_obj.tft.print(hints);
    } else {
      display_obj.tft.setTextColor(TFT_WHITE);
      display_obj.tft.setCursor(16, row_y);
      display_obj.tft.print(String("STATE ") + (expert ? "SCANNING" : "IDLE"));
      row_y += 13;
      display_obj.tft.setTextColor(sdColor);
      display_obj.tft.setCursor(16, row_y);
      display_obj.tft.print(sdLine);
      row_y += 13;

      #ifdef HAS_GPS
        if (expert) {
          // PURE WARDRIVER: expert telemetry in two columns so CH/RATE/ACC
          // fit without growing the box (row count unchanged). On the narrow
          // panels (T-Display135/170) "TIME 00:00:03" already ends at x=94
          // while the half-width column starts at x=93, so the right column
          // sits behind the longest left label instead, and the coordinate
          // line -168 px wide - wraps instead of running off the panel.
          const uint16_t col_x = narrow ? (16 + 13 * 6 + 4)
                                        : (scr_w / 2 + 8);
          display_obj.tft.setTextColor(PW_WHITE);
          display_obj.tft.setCursor(16, row_y);
          display_obj.tft.print(String("TIME ") + elapsed_text);
          display_obj.tft.setCursor(col_x, row_y);
          // PURE WARDRIVER: the live wardrive channel, not set_channel — that
          // is the static configured channel (always 1) and never moved.
          display_obj.tft.print(String("CH ") + wifi_scan_obj.old_channel);
          row_y += 13;
          display_obj.tft.setCursor(16, row_y);
          display_obj.tft.print("DIST " + distance_text);
          display_obj.tft.setCursor(col_x, row_y);
          // Narrow: value only (col_x=98 leaves37 px on a135-px panel,
          // "RATE " + value alone needs54).
          display_obj.tft.print(narrow ? rate_text
                                       : String("RATE ") + rate_text);
          row_y += 13;
          display_obj.tft.setCursor(16, row_y);
          if (narrow) {
            display_obj.tft.print(gps_obj.getLat());
            row_y += 13;
            display_obj.tft.setCursor(16, row_y);
          }
          display_obj.tft.print(gps_obj.getLon() + " " + acc_text);
        }
      #endif
    }

    // Rows can extend BELOW the box border: the compact layout draws the
    // SD line (y=109) and the portal/hints row (y=122) past it. Tester
    // lines and button stacks have to clear all of it - otherwise they
    // overprint those rows (CP-ADV/Cardputer/StickC idle, the Mini
    // sheet, the1.14" side90 view).
    uint16_t content_bottom = box_y + box_h;
    if (compact && box_y + 66 > content_bottom)
      content_bottom = box_y + 66;  // portal row y=122 +8 px of text

    // PURE WARDRIVER tester list: newest-scan device counts + the three
    // nearest APs, drawn small below the counts. Recency uses the
    // last_seen_ms the beacon/advertisement callbacks already refresh,
    // so nothing in the scan paths changes. Placement: the gap between
    // the detail row and the box (idle layouts), else below the box and
    // short of the touch buttons; skipped where neither fits (compact
    // expert view, touch panels while scanning).
    {
      const uint32_t now_ms = millis();
      uint16_t line1_y = 0, line2_y = 0;
      // The pills sit at detail_y and are 16 px tall on full screens, so
      // the tester line has to start below them - "detail_y + 10" drew it
      // straight through the pill borders.
      const uint16_t detail_end = detail_y + (compact ? 10 : 18);
      if (box_y >= detail_end + 20) {
        line1_y = detail_end + 2;
        line2_y = line1_y + 10;
      } else {
        uint16_t limit = scr_h;
        #ifdef HAS_TOUCH
          // Narrow panels: the stacked rows AND their legend own everything
          // below the box - on the 135x240 panel a second tester line would
          // land right where the legend sits.
          if (narrow) limit = box_y;
          else if (home_btn_y - 6 < limit) limit = home_btn_y - 6;   // button row owns the bottom
        #endif
        #ifndef HAS_TOUCH
          // Two-key panels (T-Display) and side mode: the home buttons
          // and their key legend own everything below the box.
          if (narrow || g_screen_mode == SCREEN_MODE_SIDE) limit = box_y;
        #endif
        const uint16_t below = content_bottom + 3;
        if (limit >= below + 20) { line1_y = below; line2_y = below + 10; }
        else if (limit >= below + 10) { line1_y = below; }
      }

      if (line1_y != 0) {
        // One pass over the AP list: seen within the last10 s (roughly
        // one full channel sweep) plus the three strongest entries.
        int wifi_recent = 0;
        int top_idx[3] = {-1, -1, -1};
        int top_rssi[3] = {-128, -128, -128};
        for (int i = 0; i < access_points->size(); i++) {
          const AccessPoint& ap = access_points->get(i);
          if ((uint32_t)(now_ms - ap.last_seen_ms) <= 10000) wifi_recent++;
          if (ap.rssi > top_rssi[0]) {
            top_rssi[2] = top_rssi[1]; top_idx[2] = top_idx[1];
            top_rssi[1] = top_rssi[0]; top_idx[1] = top_idx[0];
            top_rssi[0] = ap.rssi;     top_idx[0] = i;
          } else if (ap.rssi > top_rssi[1]) {
            top_rssi[2] = top_rssi[1]; top_idx[2] = top_idx[1];
            top_rssi[1] = ap.rssi;     top_idx[1] = i;
          } else if (ap.rssi > top_rssi[2]) {
            top_rssi[2] = ap.rssi;     top_idx[2] = i;
          }
        }
        int ble_recent = 0;
        for (int i = 0; i < ble_devices->size(); i++) {
          const BleDevice& d = ble_devices->get(i);
          if ((uint32_t)(now_ms - d.last_seen_ms) <= 10000) ble_recent++;
        }

        display_obj.tft.setTextSize(1);
        display_obj.tft.setTextColor(PW_SKY);
        display_obj.tft.drawCentreString(
            "LAST SCAN W" + String(wifi_recent) + " B" + String(ble_recent),
            scr_w / 2, line1_y, 1);
        if (line2_y != 0 && top_idx[0] >= 0) {
          String line = "";
          for (uint8_t k = 0; k < 3 && top_idx[k] >= 0; k++) {
            const AccessPoint& ap = access_points->get(top_idx[k]);
            String ssid = ap.essid.length() ? ap.essid : String("*");
            if (ssid.length() > 6) ssid = ssid.substring(0, 5) + "~";
            if (k) line += " ";
            line += String(k + 1) + " " + ssid + " " + String(ap.rssi);
          }
          display_obj.tft.setTextColor(TFT_WHITE);
          display_obj.tft.drawCentreString(line, scr_w / 2, line2_y, 1);
        }
      }
    }

    // Home buttons at the bottom. Two layouts: every narrow panel (both
    // T-Display revisions share one sheet) gets full-width rows stacked on
    // top of each other - three columns would leave only 49 px per label on
    // a 170 px panel. The wide touch panels (V8/CYD) get the three columns
    // of their sheet; key[] is what the direct-touch hit test (Fix1) uses,
    // so the taps follow them.
    // T-Display sheet: the three entries are full-width rows stacked on
    // top of each other - three columns would leave only 49 px per label
    // on this 170 px panel. Bottom anchored. Drawn only where the row
    // clears ALL box content: on the 128x128 Mini panels btn_y0=80 lands
    // inside the box rows (STATE y=83, SD y=109) and would overprint them.
    const uint16_t btn_h = 14;
    const uint16_t btn_gap = 0;
    const uint16_t btn_w = scr_w - 16;
    const uint16_t rows_h = (btn_h + btn_gap) * 3;
    const uint16_t btn_y0 = scr_h - 6 - rows_h;
    const uint16_t box_bottom = box_y + box_h;
    if (narrow && btn_y0 >= content_bottom) {
      display_obj.tft.setTextSize(1);
      // The legend sits two lines above the buttons and only fits while the
      // box is the idle one - in the expert view the telemetry box is too
      // tall for it on the 135x240 panel, and the scheme is only needed
      // while browsing menus anyway. Content = the tester scheme (font 1
      // is 6 px per char, so both lines are 22 chars = 132 px, they fit
      // the 135 px panel): short click = prev/next, double click or
      // ~600 ms hold = back/ok, in the same BOOT/SELECT order as line one.
      if (scr_h >= box_bottom + 2 + 16 + rows_h + 4) {
        display_obj.tft.setTextColor(PW_GRAY);
        display_obj.tft.drawCentreString("BOOT:prev  SELECT:next",
                                         scr_w / 2, btn_y0 - 16, 1);
        display_obj.tft.drawCentreString("double/hold: back / ok",
                                         scr_w / 2, btn_y0 - 8, 1);
      }
      for (uint8_t i = 0; i < 3 && i < current_menu->list->size(); i++) {
        char buf[32];
        current_menu->list->get(i).name.toCharArray(buf, sizeof(buf));
        const bool sel = (current_menu->selected == i);
        const uint16_t y = btn_y0 + i * (btn_h + btn_gap);
        // Sheet style: emerald outline card with marker + emerald text for
        // the selection, hairline card with gray text for the rest. The
        // GLCD font has no triangle, so ">" stands in for the marker.
        display_obj.tft.fillRoundRect(8, y, btn_w, btn_h, 4,
                                      sel ? PW_PANEL : PW_BG);
        display_obj.tft.drawRoundRect(8, y, btn_w, btn_h, 4,
                                      sel ? PW_EMERALD : PW_BORDER);
        display_obj.tft.setTextColor(sel ? PW_EMERALD : PW_GRAY);
        display_obj.tft.setCursor(sel ? 13 : 17, y + 3);
        if (sel)
          display_obj.tft.print("> ");
        display_obj.tft.print(buf);
      }
    }
    #ifndef HAS_TOUCH
    else if (g_screen_mode == SCREEN_MODE_SIDE &&
             (scr_h - 6 - 14) >= content_bottom) {
      // Side mode: three columns along the bottom - the stacked sheet has
      // no room here (the compact expert box already ends at y=134 of170)
      // and the touch row does not exist on key boards. Visual only:
      // navigation still runs through the keys. Drawn only when the row
      // clears ALL box content: on the1.14" side90 view (content ends
      // y=130/134, row at y=115) it would overprint the SD and portal
      // rows (side90 finding).
      display_obj.tft.setTextSize(1);
      const uint16_t side_gap = 6;
      const uint16_t side_w = (scr_w - 16 - 2 * side_gap) / 3;
      const uint16_t side_y = scr_h - 6 - 14;
      for (uint8_t i = 0; i < 3 && i < current_menu->list->size(); i++) {
        char buf[32];
        current_menu->list->get(i).name.toCharArray(buf, sizeof(buf));
        const bool sel = (current_menu->selected == i);
        const uint16_t x = 8 + i * (side_w + side_gap);
        display_obj.tft.fillRoundRect(x, side_y, side_w, 14, 4,
                                      sel ? PW_PANEL : PW_BG);
        display_obj.tft.drawRoundRect(x, side_y, side_w, 14, 4,
                                      sel ? PW_EMERALD : PW_BORDER);
        display_obj.tft.setTextColor(sel ? PW_EMERALD : PW_GRAY);
        display_obj.tft.setCursor(x + (sel ? 8 : 10), side_y + 3);
        if (sel)
          display_obj.tft.print("> ");
        display_obj.tft.print(buf);
      }
    }
    #endif
    #ifdef HAS_TOUCH
      if (!narrow) {
        const uint16_t accent[3] = {PW_EMERALD, PW_SKY, PW_VIOLET};
        const uint16_t btn_gap = 6;
        const uint16_t btn_w = (scr_w - 16 - 2 * btn_gap) / 3;
        for (uint8_t i = 0; i < 3 && i < current_menu->list->size(); i++) {
          char buf[32];
          current_menu->list->get(i).name.toCharArray(buf, sizeof(buf));
          const bool sel = (current_menu->selected == i);
          const uint16_t col = accent[i % 3];
          const uint16_t x = 8 + i * (btn_w + btn_gap);
          // Zero design (mockup): the accent is the outline of every button,
          // the selected one is filled with it and its label goes dark.
          display_obj.key[i].initButton(&display_obj.tft,
                                        x + btn_w / 2,
                                        home_btn_y + home_btn_h / 2,
                                        btn_w,
                                        home_btn_h,
                                        col,
                                        sel ? col : PW_PANEL,
                                        sel ? PW_BG : col,
                                        buf,
                                        2);
          display_obj.key[i].drawButton(false, buf);
        }
      }
    #endif
    display_obj.tft.setTextSize(1);
  #endif
}

// ============================================================
// BRIGHTNESS ADJUSTMENT MODE
// Hold top/bottom zone 1.5s to enter. TAP TOP = brighter, TAP BOTTOM = dimmer.
// TAP MIDDLE or wait 3s = save & exit.
// ============================================================
#ifndef HAS_MINI_SCREEN
  void MenuFunctions::brightnessMode() {
    extern void brightnessSave(uint8_t level);
    extern uint8_t getBrightnessLevel();

    const uint8_t levels[] = {26, 51, 77, 102, 128, 153, 179, 204, 230, 255};
    const uint8_t numLevels = 10;
    uint8_t level = getBrightnessLevel();

    // LEDC write compatibility (2.x vs 3.x board package)
    #if ESP_ARDUINO_VERSION_MAJOR >= 3
      #define BL_PREVIEW(duty) ledcWrite(TFT_BL, (duty))
    #else
      #define BL_PREVIEW(duty) ledcWrite(0, (duty))
    #endif

    display_obj.tft.fillScreen(PW_BG);
    display_obj.tft.setTextColor(PW_SKY, PW_BG);
    display_obj.tft.drawCentreString("BRIGHTNESS", TFT_WIDTH/2, 30, 2);

    display_obj.tft.setTextColor(PW_GRAY, PW_BG);
    #if defined(MARAUDER_WAVESHARE_C6_LCD)
    // One-key board: the single BOOT key steps through the levels and
    // wraps at the top, so it can reach the dim end without a second key.
    display_obj.tft.drawCentreString("BOOT = NEXT LEVEL", TFT_WIDTH/2, 10, 1);
    display_obj.tft.drawCentreString("WRAPS AT MAXIMUM", TFT_WIDTH/2, TFT_HEIGHT - 20, 1);
    display_obj.tft.setTextColor(PW_RED, PW_BG);
    display_obj.tft.drawCentreString("WAIT 3s = SAVE", TFT_WIDTH/2, TFT_HEIGHT/2 + 50, 1);
    #elif defined(HAS_ILI9341) || defined(HAS_TOUCH)
    display_obj.tft.drawCentreString("TAP TOP = BRIGHTER", TFT_WIDTH/2, 10, 1);
    display_obj.tft.drawCentreString("TAP BOTTOM = DIMMER", TFT_WIDTH/2, TFT_HEIGHT - 20, 1);
    display_obj.tft.setTextColor(PW_RED, PW_BG);
    display_obj.tft.drawCentreString("TAP MIDDLE or WAIT 3s = SAVE", TFT_WIDTH/2, TFT_HEIGHT/2 + 50, 1);
    #else
    // Button boards (tester R2-1): no touch here - name the two keys.
    display_obj.tft.drawCentreString("SELECT = BRIGHTER", TFT_WIDTH/2, 10, 1);
    display_obj.tft.drawCentreString("BOOT = DIMMER", TFT_WIDTH/2, TFT_HEIGHT - 20, 1);
    display_obj.tft.setTextColor(PW_RED, PW_BG);
    display_obj.tft.drawCentreString("WAIT 3s = SAVE", TFT_WIDTH/2, TFT_HEIGHT/2 + 50, 1);
    #endif

    auto drawBar = [&]() {
      uint16_t barX = 30, barY = TFT_HEIGHT/2 - 25, barW = TFT_WIDTH - 60, barH = 30;
      display_obj.tft.drawRect(barX, barY, barW, barH, PW_GRAY);
      uint16_t fillW = (barW - 4) * (level + 1) / numLevels;
      display_obj.tft.fillRect(barX + 2, barY + 2, barW - 4, barH - 4, PW_PANEL);
      display_obj.tft.fillRect(barX + 2, barY + 2, fillW, barH - 4, PW_EMERALD);
      display_obj.tft.fillRect(0, barY + barH + 5, TFT_WIDTH, 20, PW_BG);
      display_obj.tft.setTextColor(PW_WHITE, PW_BG);
      String pct = String(levels[level] * 100 / 255) + "%";
      display_obj.tft.drawCentreString(pct, TFT_WIDTH/2, barY + barH + 8, 2);
    };
    drawBar();

    uint16_t zoneUp = TFT_HEIGHT * 25 / 100;
    uint16_t zoneDown = TFT_HEIGHT * 75 / 100;
    uint32_t lastTouch = millis();

    while (true) {
      // Auto-save after 3s of no touch
      if (millis() - lastTouch >= 3000) {
        brightnessSave(level);
        break;
      }

      uint16_t tx, ty;
      if (display_obj.updateTouch(&tx, &ty)) {
        lastTouch = millis();
        // Wait for release
        while (display_obj.updateTouch(&tx, &ty)) delay(10);

        if (ty < zoneUp) {
          if (level < numLevels - 1) {
            level++;
            BL_PREVIEW(levels[level]);
            drawBar();
          }
        } else if (ty >= zoneDown) {
          if (level > 0) {
            level--;
            BL_PREVIEW(levels[level]);
            drawBar();
          }
        } else {
          // Middle = save now
          brightnessSave(level);
          break;
        }
        delay(150);
      }

      // Button boards (tester R2-1): SELECT = brighter, BOOT = dimmer,
      // same3s auto-save as the touch flow. The modal blocks main(), so
      // the edge flags cannot be consumed anywhere else meanwhile.
      // HAS_BUTTONS guards the extern Switches declarations (MenuFunctions.h).
      #if defined(HAS_BUTTONS) && (C_BTN >= 0)
        if (c_btn.justPressed()) {
          lastTouch = millis();
          #if defined(MARAUDER_WAVESHARE_C6_LCD)
            // One key only: wrap through the levels the panel allows
            // (0..4 = up to 50%, the datasheet limit) so the single button
            // also reaches the dim end. Two-key boards keep the clamp and
            // dim with their second key.
            level = (level + 1) % 5;
            BL_PREVIEW(levels[level]);
            drawBar();
          #else
            if (level < numLevels - 1) {
              level++;
              BL_PREVIEW(levels[level]);
              drawBar();
            }
          #endif
          delay(150);
        }
      #endif
      #if defined(HAS_BUTTONS) && (U_BTN >= 0)
        if (u_btn.justPressed()) {
          lastTouch = millis();
          if (level > 0) {
            level--;
            BL_PREVIEW(levels[level]);
            drawBar();
          }
          delay(150);
        }
      #endif

      delay(30);
    }

    #undef BL_PREVIEW
    this->changeMenu(current_menu, true);
  }
#endif

#endif
