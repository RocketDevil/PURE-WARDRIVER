#include "Display.h"
#include "DisplayLine.h"
#include "lang_var.h"
#include "settings.h"
#include "ScreenFlip.h"  // PURE WARDRIVER: D2 - the persisted180 degree flip

#ifdef HAS_SCREEN

Display::Display()
#ifdef HAS_CYD_TOUCH
  : touchscreenSPI(VSPI),
    touchscreen(XPT2046_CS, XPT2046_IRQ)
#endif
{
}

int8_t Display::menuButton(uint16_t *x, uint16_t *y, bool pressed, bool check_hold) {
  // Touch input is gated on the display family for the ILI9341 panels and on
  // HAS_TOUCH for boards like the T-Display-S3-Touch (ST7789 + I2C touch).
  #if defined(HAS_ILI9341) || defined(HAS_TOUCH)
    for (uint8_t b = BUTTON_ARRAY_LEN; b < BUTTON_ARRAY_LEN + 3; b++) {
      if (pressed && this->key[b].contains(*x, *y)) {
        this->key[b].press(true);  // tell the button it is pressed
      } else {
        this->key[b].press(false);  // tell the button it is NOT pressed
      }
    }

    for (uint8_t b = BUTTON_ARRAY_LEN; b < BUTTON_ARRAY_LEN + 3; b++) {
      if (!check_hold) {
        if ((this->key[b].justReleased()) && (!pressed)) {
          return b - BUTTON_ARRAY_LEN;
        }
      }
      else {
        if ((this->key[b].isPressed())) {
          return b - BUTTON_ARRAY_LEN;
        }
      }
    }

  #endif

  return -1;
}

uint8_t Display::updateTouch(uint16_t *x, uint16_t *y, uint16_t threshold) {
  // Same gate as menuButton(): every touch consumer (zones, boot skip,
  // input lock, brightness gesture) has to see the same boards.
  #if defined(HAS_ILI9341) || defined(HAS_TOUCH)
    if (!this->headless_mode) {
      #ifdef HAS_CAP_TOUCH
        // FT6336 capacitive touch: rotation-aware + edge exclusion
        {
          uint16_t raw_x, raw_y;
          if (!ft6336_read_raw(&raw_x, &raw_y)) return 0;

          // Discard touches within PANCAKE_TOUCH_MARGIN pixels of any panel edge
          #define PANCAKE_PANEL_W TFT_WIDTH
          #define PANCAKE_PANEL_H TFT_HEIGHT
          #define PANCAKE_TOUCH_MARGIN 5
          if (raw_x < PANCAKE_TOUCH_MARGIN || raw_x >= (PANCAKE_PANEL_W - PANCAKE_TOUCH_MARGIN)) return 0;
          if (raw_y < PANCAKE_TOUCH_MARGIN || raw_y >= (PANCAKE_PANEL_H - PANCAKE_TOUCH_MARGIN)) return 0;

          // Transform panel-native portrait coords to screen coords per rotation
          uint8_t rot = this->tft.getRotation();
          switch (rot) {
            case 0: // Portrait
              *x = raw_x;
              *y = raw_y;
              break;
            case 1: // Landscape 90 CW
              *x = raw_y;
              *y = (PANCAKE_PANEL_W - 1) - raw_x;
              break;
            case 2: // Portrait 180
              *x = (PANCAKE_PANEL_W - 1) - raw_x;
              *y = (PANCAKE_PANEL_H - 1) - raw_y;
              break;
            case 3: // Landscape 270 CW
              *x = (PANCAKE_PANEL_H - 1) - raw_y;
              *y = raw_x;
              break;
            default:
              *x = raw_x;
              *y = raw_y;
              break;
          }
          return 1;
        }
      #elif !defined(HAS_CYD_TOUCH)
        return this->tft.getTouch(x, y, threshold);
      #else
        if (this->touchscreen.tirqTouched() && this->touchscreen.touched()) {
          TS_Point p = this->touchscreen.getPoint();

          //*x = map(p.x, 200, 3700, 1, TFT_WIDTH);
          //*y = map(p.y, 240, 3800, 1, TFT_HEIGHT);

          uint8_t rot = this->tft.getRotation();

          //#ifdef HAS_CYD_PORTRAIT
          //  rot = 0;
          //#endif

          switch (rot) {
            case 0: // Standard Protrait
              *x = map(p.x, 200, 3700, 1, TFT_WIDTH);
              *y = map(p.y, 240, 3800, 1, TFT_HEIGHT);
              break;
            case 1:
              *x = map(p.y, 143, 3715, 0, TFT_HEIGHT);     // Horizontal (Y axis in touch, X on screen)
              *y = map(p.x, 3786, 216, 0, TFT_WIDTH);    // Vertical (X axis in touch, Y on screen)
              break;
            case 2:
              *x = map(p.x, 3700, 200, 1, TFT_WIDTH);
              *y = map(p.y, 3800, 240, 1, TFT_HEIGHT);
              break;
            case 3:
              *x = map(p.y, 3800, 240, 1, TFT_WIDTH);
              *y = map(p.x, 200, 3700, 1, TFT_HEIGHT);
              break;
          }
          return 1;
        }
        else
          return 0;
      #endif
    } else {
      return !this->headless_mode;
    }
  #endif

  return 0;
}

bool Display::isTouchHeld(uint16_t threshold) {
  static unsigned long touchStartTime = 0;
  static bool touchHeld = false;
  uint16_t x, y;

  if (this->updateTouch(&x, &y, threshold)) {
    // Touch detected
    if (touchStartTime == 0) {
      touchStartTime = millis();  // First touch timestamp
    } else if (!touchHeld && millis() - touchStartTime >= 1000) {
      touchHeld = true;  // Held for at least 1000ms
      return true;
    }
  } else {
    // Touch released
    touchStartTime = 0;
    touchHeld = false;
  }

  return false;
}

void Display::init() {
  tft.init();

  #if defined(HAS_DUAL_BAND) && !defined(MARAUDER_MINI_V3)
    digitalWrite(TFT_BL, HIGH);
  #endif
}

void Display::setCalData(bool landscape) {
  #if !defined(HAS_CYD_TOUCH) && !defined(HAS_CAP_TOUCH)
    // PURE WARDRIVER: a calibration measured at runtime wins over the
    // board default - panels with a different resistive film need it.
    if (!landscape && this->applyStoredTouchCal()) {
      return;
    }
    if (!landscape) {
      #ifdef TFT_SHIELD
        uint16_t calData[5] = { 275, 3494, 361, 3528, 4 }; // tft.setRotation(0); // Portrait with TFT Shield
      #elif defined(MARAUDER_CYD_3_5_INCH)
        uint16_t calData[5] = { 239, 3560, 262, 3643, 4 };
      #elif defined(MARAUDER_V8)
        //uint16_t calData[5] = { 351, 3279, 214, 3394, 2 };
        uint16_t calData[5] = { 312, 3431, 191, 3456, 2 };
      #elif defined(TFT_DIY)
        uint16_t calData[5] = { 339, 3470, 237, 3438, 2 }; // tft.setRotation(0); // Portrait with DIY TFT
      #endif
      #ifdef HAS_ILI9341
        tft.setTouch(calData);
      #endif
    }
    else {
      #ifdef TFT_SHIELD
        uint16_t calData[5] = { 391, 3491, 266, 3505, 7 }; // Landscape TFT Shield
      #elif defined(MARAUDER_CYD_3_5_INCH)
        uint16_t calData[5] = { 272, 3648, 234, 3565, 7 };
      #elif defined(MARAUDER_V8)
        uint16_t calData[5] = { 213, 3396, 350, 3275, 1 };
      #else if defined(TFT_DIY)
        uint16_t calData[5] = { 213, 3469, 320, 3446, 1 }; // Landscape TFT DIY
      #endif
      #ifdef HAS_ILI9341
      tft.setTouch(calData);
      #endif
    }
  #endif
}

// PURE WARDRIVER: apply the touch calibration that was measured at runtime.
// The setting holds "x0,x1,y0,y1,flags" in the format TFT_eSPI expects.
bool Display::applyStoredTouchCal() {
  String stored = settings_obj.loadSetting<String>("TouchCal");
  if (stored.length() < 5) return false;

  uint16_t cal[5] = {0, 0, 0, 0, 0};
  int part = 0;
  String value;
  for (uint16_t i = 0; i <= stored.length(); i++) {
    const char c = (i < stored.length()) ? stored[i] : ',';
    if (c >= '0' && c <= '9') {
      value += c;
    } else if (value.length() > 0) {
      if (part < 5) cal[part] = (uint16_t)strtoul(value.c_str(), nullptr, 10);
      part++;
      value = "";
      if (part >= 5) break;
    }
  }
  if (part < 5) return false;

#ifdef TOUCH_CS
  tft.setTouch(cal);
#endif
  // Panels without TOUCH_CS (8/16-bit parallel) have no touch functions in
  // TFT_eSPI at all - there is nothing to apply, calibration cannot exist.
  return true;
}

// PURE WARDRIVER: measure the touch calibration on the panel that is
// actually mounted. TFT_eSPI shows the targets and collects the raw
// values, the result is stored so it survives a reboot.
bool Display::runTouchCalibration() {
#ifndef TOUCH_CS
  // TFT_eSPI compiles no touch functions without TOUCH_CS (parallel
  // panels), so there is nothing to calibrate on this board.
  return false;
#else
  uint16_t cal[5] = {0, 0, 0, 0, 0};

  // Sanity check first: with the wrong touch CS the controller does not
  // drive MISO and every read returns the idle value. Calibrating then
  // would only collect garbage (and on some boards it takes the I2C
  // driver down with it), so stop early with a clear message.
  uint16_t raw_x = 0, raw_y = 0;
  this->tft.getTouchRaw(&raw_x, &raw_y);
  if (raw_x == 0x0FFF || raw_x == 0x0000) {
    this->tft.fillScreen(TFT_BLACK);
    this->tft.setTextColor(TFT_RED);
    this->tft.setCursor(4, 4);
    this->tft.println("No touch controller");
    this->tft.setTextColor(TFT_WHITE);
    this->tft.setCursor(4, 20);
    this->tft.println("CS does not answer");
    Serial.println(String("[TOUCH] no controller on the configured CS (raw=") + raw_x + ")");
    delay(2000);
    return false;
  }

  this->tft.fillScreen(TFT_BLACK);
  this->tft.setTextColor(TFT_WHITE);
  this->tft.setFreeFont(NULL);
  this->tft.setTextSize(1);
  this->tft.setCursor(4, 4);
  this->tft.println("Touch calibration");
  this->tft.setCursor(4, 20);
  this->tft.println("Tap the 4 corners");
  delay(1500);

  this->tft.calibrateTouch(cal, TFT_WHITE, TFT_BLACK, 20);

  String stored = String(cal[0]) + "," + String(cal[1]) + "," +
                  String(cal[2]) + "," + String(cal[3]) + "," +
                  String(cal[4]);
  if (!settings_obj.saveSetting<bool>("TouchCal", stored)) return false;

  this->tft.setTouch(cal);

  this->tft.fillScreen(TFT_BLACK);
  this->tft.setTextColor(TFT_GREEN);
  this->tft.setCursor(4, 4);
  this->tft.println("Touch calibration saved");
  this->tft.setTextColor(TFT_WHITE);
  this->tft.setCursor(4, 20);
  this->tft.println(stored);
  delay(1500);
  return true;
#endif // TOUCH_CS
}


// Function to prepare the display and the menus
void Display::RunSetup() {
  run_setup = false;

  // Need to declare new
  display_buffer = new LinkedList<String>();

  #ifdef SCREEN_BUFFER
    screen_buffer = new LinkedList<String>();
  #endif

  #ifdef HAS_CYD_TOUCH
    this->touchscreenSPI.begin(XPT2046_CLK, XPT2046_MISO, XPT2046_MOSI, XPT2046_CS);
    this->touchscreen.begin(touchscreenSPI);
    this->touchscreen.setRotation(pwTouchRotation());
  #endif

  #ifdef HAS_CAP_TOUCH
    ft6336_init();
  #endif
  
  tft.init();

  tft.setRotation(pwRotation());

  tft.setCursor(0, 0);

  #ifdef HAS_ILI9341

    #if !defined(HAS_CYD_TOUCH) && !defined(HAS_CAP_TOUCH)
      this->setCalData();
    #endif

  #endif

  clearScreen();

  #ifdef KIT
    pinMode(KIT_LED_BUILTIN, OUTPUT);
  #endif

  #ifdef MARAUDER_REV_FEATHER
    pinMode(7, OUTPUT);

    delay(10);

    digitalWrite(7, HIGH);
  #endif
}

void Display::drawSkullWatermark(uint16_t color) {
  // FORCE icon (menu_icons[39]) is 16x16 XBM, LSB-first, 2 bytes per row.
  // Scale up and center below the status bar; only set bits are painted.
  const uint8_t scale =
    #ifdef HAS_MINI_SCREEN
      3;
    #else
      6;
    #endif
  const int16_t size = 16 * scale;
  const int16_t x0 = (tft.width() - size) / 2;
  const int16_t y0 = STATUS_BAR_WIDTH + (tft.height() - STATUS_BAR_WIDTH - size) / 2;
  for (uint8_t y = 0; y < 16; y++) {
    for (uint8_t x = 0; x < 16; x++) {
      if (menu_icons[39][y * 2 + x / 8] & (1 << (x % 8)))
        tft.fillRect(x0 + x * scale, y0 + y * scale, scale, scale, color);
    }
  }
}

void Display::drawBootSplash() {
  const int16_t width = tft.width();
  const int16_t height = tft.height();
  #ifdef MARAUDER_CYD_3_5_INCH
    constexpr bool half_scale_logo = true;
  #else
    constexpr bool half_scale_logo = false;
  #endif
  const marauder::BootSplashLayout layout =
      marauder::bootSplashLayout(width, height, half_scale_logo);

  // PURE WARDRIVER (Zero design): the same dark sheet as every other
  // screen. The old navy splash with the skull watermark came from
  // marauder and stood out against the PW palette.
  tft.fillScreen(PW_BG);
  tft.setTextWrap(false);
  tft.setFreeFont(NULL);

  #ifdef MARAUDER_CARDPUTER_ADV
    const char* title = "CP-ADV PURE WARDRIVE";
  #elif defined(MARAUDER_CYD_C5)
    const char* title = "CYD-C5 PURE WARDRIVE";
  #elif defined(MARAUDER_TDISPLAY_S3_114) || \
        defined(MARAUDER_TDISPLAY_S3_190) || \
        defined(MARAUDER_TDISPLAY_S3_TOUCH)
    // Both T-Display panels are170/135 px wide: the title has to shrink
    // (see the loop below), keep the board name short.
    const char* title = "T-DISPLAY S3 PURE WARDRIVE";
  #elif defined(MARAUDER_FREENOVE_4INCH)
    const char* title = "FREENOVE 4.0 PURE WARDRIVE";
  #else
    const char* title = "V8 PURE WARDRIVE";
  #endif

  // Chip comes from the IDF target the FQBN selected, so it cannot drift
  // out of sync with the board list (T-Display and CP-ADV are S3, V8 is C5).
  #if defined(CONFIG_IDF_TARGET_ESP32S3)
    const char* chip = "ESP32-S3";
  #elif defined(CONFIG_IDF_TARGET_ESP32C3)
    const char* chip = "ESP32-C3";
  #elif defined(CONFIG_IDF_TARGET_ESP32C6)
    const char* chip = "ESP32-C6";
  #elif defined(CONFIG_IDF_TARGET_ESP32C5)
    const char* chip = "ESP32-C5";
  #else
    const char* chip = "ESP32";
  #endif

  // Start at the layout size and step down until the title fits the panel:
  // at size2 the16-char title needs192 px, which a170 px T-Display cut off
  // on both sides (GLCD font =6 px per character).
  uint8_t title_size = layout.text_size;
  const uint16_t title_budget = width - 8;
  while (title_size > 1 &&
         (uint16_t)(strlen(title) * 6 * title_size) > title_budget)
    title_size--;

  tft.setTextSize(title_size);
  tft.setTextColor(PW_WHITE);
  tft.drawCentreString(title, width / 2, layout.title_y, 1);

  tft.setTextSize(1);
  tft.setTextColor(PW_SKY);
  tft.drawCentreString(chip, width / 2, layout.title_y + 18, 1);

  tft.setTextColor(PW_GRAY);
  tft.drawCentreString(PURE_WARDRIVER_VERSION, width / 2, layout.version_y, 1);
  tft.setTextColor(PW_EMERALD);
  tft.drawCentreString("Initializing...", width / 2, layout.status_y, 1);
  tft.setTextSize(1);
}

void Display::tftDrawGraphObjects(byte x_scale)
{
  //draw the graph objects
  tft.fillRect(11, 5, x_scale+1, PKT_HALF, PW_BG); // positive start point
  tft.fillRect(11, PKT_HALF + 1, x_scale+1, PKT_HALF - 1, PW_BG); // negative start point
  tft.drawFastVLine(10, 5, PKT_HALF * 2 - 10, PW_WHITE); // y axis
  tft.drawFastHLine(10, HEIGHT_1 - 1, PKT_AXIS_W, PW_WHITE); // x axis
  tft.setTextColor(TFT_YELLOW); tft.setTextSize(1); // set parameters for y axis labels
  tft.setCursor(3, 6); tft.print("+"); // '+' at top of y axis
  tft.setCursor(3, PKT_HALF * 2 - 12); tft.print("0"); // "0" near baseline
}

void Display::tftDrawEapolColorKey(bool filter)
{
  //Display color key
  tft.setTextSize(1); tft.setTextColor(PW_WHITE);
  tft.fillRect(14, 0, 15, 8, PW_SKY); tft.setCursor(30, 0); tft.println(" - EAPOL"); 
  if (filter) {
    uint16_t y = tft.getCursorY();
    tft.setCursor(14, y);
    tft.println("Filter Active");
  }
}

void Display::tftDrawColorKey()
{
  //Display color key
  tft.setTextSize(1); tft.setTextColor(TFT_WHITE);
  tft.fillRect(14, 0, 15, 8, TFT_GREEN); tft.setCursor(30, 0); tft.print(" - Beacons"); 
  tft.fillRect(14, 8, 15, 8, TFT_RED); tft.setCursor(30, 8); tft.print(" - Deauths");
  tft.fillRect(14, 16, 15, 8, TFT_BLUE); tft.setCursor(30, 16); tft.print(" - Probes");
}

void Display::tftDrawXScaleButtons(byte x_scale) {
  tft.drawFastVLine(234, 0, 20, TFT_WHITE);
  tft.setCursor(208, 21); tft.setTextColor(TFT_WHITE); tft.setTextSize(1); tft.print("X Scale:"); tft.print(x_scale);

  key[X_MINUS_INDEX].initButton(&tft, // x - box
                        220,
                        10, // x, y, w, h, outline, fill, text
                        20,
                        20,
                        TFT_BLACK, // Outline
                        TFT_CYAN, // Fill
                        TFT_BLACK, // Text
                        "-",
                        2);
  key[X_PLUS_INDEX].initButton(&tft, // x + box
                        249,
                        10, // x, y, w, h, outline, fill, text
                        20,
                        20,
                        TFT_BLACK, // Outline
                        TFT_CYAN, // Fill
                        TFT_BLACK, // Text
                        "+",
                        2);

  key[X_PLUS_INDEX].setLabelDatum(1, 5, MC_DATUM);
  key[X_MINUS_INDEX].setLabelDatum(1, 5, MC_DATUM);

  key[X_PLUS_INDEX].drawButton();
  key[X_MINUS_INDEX].drawButton();
}

void Display::tftDrawYScaleButtons(byte y_scale)
{
  tft.drawFastVLine(290, 0, 20, TFT_WHITE);
  tft.setCursor(265, 21); tft.setTextColor(TFT_WHITE); tft.setTextSize(1); tft.print("Y Scale:"); tft.print(y_scale);

  key[Y_MINUS_INDEX].initButton(&tft, // y - box
                        276,
                        10, // x, y, w, h, outline, fill, text
                        20,
                        20,
                        TFT_BLACK, // Outline
                        TFT_MAGENTA, // Fill
                        TFT_BLACK, // Text
                        "-",
                        2);
  key[Y_PLUS_INDEX].initButton(&tft, // y + box
                        305,
                        10, // x, y, w, h, outline, fill, text
                        20,
                        20,
                        TFT_BLACK, // Outline
                        TFT_MAGENTA, // Fill
                        TFT_BLACK, // Text
                        "+",
                        2);

  key[Y_MINUS_INDEX].setLabelDatum(1, 5, MC_DATUM);
  key[Y_PLUS_INDEX].setLabelDatum(1, 5, MC_DATUM);

  key[Y_MINUS_INDEX].drawButton();
  key[Y_PLUS_INDEX].drawButton();
}

void Display::tftDrawChannelScaleButtons(int set_channel, bool lnd_an) {
  #ifdef MARAUDER_PANCAKE
    TOP_FIXED_AREA_2 = lnd_an ? 48 : 64;
  #endif
  if (lnd_an) {
    tft.drawFastVLine(178, 0, 20, TFT_WHITE);
    tft.setCursor(145, 21); tft.setTextColor(TFT_WHITE); tft.setTextSize(1); tft.print(text10); tft.print(set_channel);

    key[CHAN_MINUS_INDEX].initButton(&tft, // channel - box
                          164,
                          10, // x, y, w, h, outline, fill, text
                          EXT_BUTTON_WIDTH - (EXT_BUTTON_WIDTH * 0.33),
                          EXT_BUTTON_WIDTH - (EXT_BUTTON_WIDTH * 0.33),
                          TFT_BLACK, // Outline
                          TFT_BLUE, // Fill
                          TFT_BLACK, // Text
                          "-",
                          2);
    key[CHAN_PLUS_INDEX].initButton(&tft, // channel + box
                          193,
                          10, // x, y, w, h, outline, fill, text
                          EXT_BUTTON_WIDTH - (EXT_BUTTON_WIDTH * 0.33),
                          EXT_BUTTON_WIDTH - (EXT_BUTTON_WIDTH * 0.33),
                          TFT_BLACK, // Outline
                          TFT_BLUE, // Fill
                          TFT_BLACK, // Text
                          "+",
                          2);
  }

  else {
    key[CHAN_MINUS_INDEX].initButton(&tft, // channel - box
                          (EXT_BUTTON_WIDTH / 2) * 6,
                          (STATUS_BAR_WIDTH * 2) + (EXT_BUTTON_WIDTH / 2), // x, y, w, h, outline, fill, text
                          EXT_BUTTON_WIDTH,
                          EXT_BUTTON_WIDTH,
                          TFT_BLACK, // Outline
                          TFT_BLUE, // Fill
                          TFT_BLACK, // Text
                          "-",
                          1);
    key[CHAN_PLUS_INDEX].initButton(&tft, // channel + box
                          (EXT_BUTTON_WIDTH / 2) * 10,
                          (STATUS_BAR_WIDTH * 2) + (EXT_BUTTON_WIDTH / 2), // x, y, w, h, outline, fill, text
                          EXT_BUTTON_WIDTH,
                          EXT_BUTTON_WIDTH,
                          TFT_BLACK, // Outline
                          TFT_BLUE, // Fill
                          TFT_BLACK, // Text
                          "+",
                          1);
  }

  key[CHAN_MINUS_INDEX].setLabelDatum(1, 5, MC_DATUM);
  key[CHAN_PLUS_INDEX].setLabelDatum(1, 5, MC_DATUM);

  key[CHAN_MINUS_INDEX].drawButton();
  key[CHAN_PLUS_INDEX].drawButton();
}

void Display::tftDrawChanHopButton(bool lnd_an, bool en) {
  #ifdef MARAUDER_PANCAKE
    TOP_FIXED_AREA_2 = lnd_an ? 48 : 64;
  #endif
  if (lnd_an) {
    if (!en) {
      key[CHAN_HOP_INDEX].initButton(&tft, // Exit box
                        137,
                        10, // x, y, w, h, outline, fill, text
                        EXT_BUTTON_WIDTH,
                        EXT_BUTTON_WIDTH,
                        TFT_ORANGE, // Outline
                        PW_RED, // Fill
                        PW_BG, // Text
                        "X",
                        2);
    } else {
      key[CHAN_HOP_INDEX].initButton(&tft, // Exit box
                        137,
                        10, // x, y, w, h, outline, fill, text
                        EXT_BUTTON_WIDTH,
                        EXT_BUTTON_WIDTH,
                        PW_WHITE, // Outline
                        PW_EMERALD, // Fill
                        PW_BG, // Text
                        "O",
                        2);
    }
  }

  else {
    if (!en) {
      key[CHAN_HOP_INDEX].initButton(&tft, // Exit box
                        (EXT_BUTTON_WIDTH / 2) * 14,
                        (STATUS_BAR_WIDTH * 2) + (EXT_BUTTON_WIDTH / 2), // x, y, w, h, outline, fill, text
                        EXT_BUTTON_WIDTH,
                        EXT_BUTTON_WIDTH,
                        TFT_ORANGE, // Outline
                        PW_RED, // Fill
                        PW_BG, // Text
                        "HOP",
                        1);
    } else {
      key[CHAN_HOP_INDEX].initButton(&tft, // Exit box
                        (EXT_BUTTON_WIDTH / 2) * 14,
                        (STATUS_BAR_WIDTH * 2) + (EXT_BUTTON_WIDTH / 2), // x, y, w, h, outline, fill, text
                        EXT_BUTTON_WIDTH,
                        EXT_BUTTON_WIDTH,
                        PW_WHITE, // Outline
                        PW_EMERALD, // Fill
                        PW_BG, // Text
                        "HOP",
                        1);
    }
  }

  key[CHAN_HOP_INDEX].setLabelDatum(1, 5, MC_DATUM);

  key[CHAN_HOP_INDEX].drawButton();
}

void Display::tftDrawExitScaleButtons(bool lnd_an) {
  #ifdef MARAUDER_PANCAKE
    TOP_FIXED_AREA_2 = lnd_an ? 48 : 64;
  #endif
  //tft.drawFastVLine(178, 0, 20, TFT_WHITE);
  //tft.setCursor(145, 21); tft.setTextColor(TFT_WHITE); tft.setTextSize(1); tft.print("Channel:"); tft.print(set_channel);

  if (lnd_an) {

    key[EXIT_BUTTON_INDEX].initButton(&tft, // Exit box
                      137,
                      10, // x, y, w, h, outline, fill, text
                      EXT_BUTTON_WIDTH - (EXT_BUTTON_WIDTH * 0.33),
                      EXT_BUTTON_WIDTH - (EXT_BUTTON_WIDTH * 0.33),
                      TFT_ORANGE, // Outline
                      TFT_RED, // Fill
                      TFT_BLACK, // Text
                      "X",
                      2);
  }

  else {
    key[EXIT_BUTTON_INDEX].initButton(&tft, // Exit box
                      EXT_BUTTON_WIDTH,
                      (STATUS_BAR_WIDTH * 2) + (EXT_BUTTON_WIDTH / 2), // x, y, w, h, outline, fill, text
                      EXT_BUTTON_WIDTH,
                      EXT_BUTTON_WIDTH,
                      TFT_ORANGE, // Outline
                      TFT_RED, // Fill
                      TFT_BLACK, // Text
                      "X",
                      1);
  }

  key[EXIT_BUTTON_INDEX].setLabelDatum(1, 5, MC_DATUM);

  key[EXIT_BUTTON_INDEX].drawButton();
}

void Display::twoPartDisplay(String center_text)
{
  tft.setTextColor(TFT_BLACK, TFT_YELLOW);
  tft.fillRect(0,16,HEIGHT_1,144, TFT_YELLOW);
  //tft.drawCentreString(center_text,120,82,1);
  tft.setTextWrap(true);
  tft.setFreeFont(NULL);
  //showCenterText(center_text, 82);
  //tft.drawCentreString(center_text,120,82,1);
  tft.setCursor(0, 82);
  tft.println(center_text);
  tft.setFreeFont(MENU_FONT);
  tft.setTextWrap(false);
}

void Display::touchToExit()
{
  tft.setTextColor(PW_GRAY, PW_BORDER);
  tft.fillRect(0,32,HEIGHT_1,16, PW_BORDER);
  tft.drawCentreString(text11,TFT_WIDTH / 2,32,2);
}


// Function to just draw the screen black
void Display::clearScreen()
{
  #ifdef MARAUDER_PANCAKE
    TOP_FIXED_AREA_2 = 48;
  #endif
  //Serial.println(F("clearScreen()"));
  #ifndef MARAUDER_V7
    tft.fillScreen(PW_BG);
    tft.setCursor(0, 0);
  #elif defined(MARAUDER_MINI) || defined(MARAUDER_MINI_V3)
    tft.fillRect(0, 0, TFT_WIDTH, TFT_HEIGHT, TFT_BLACK);
    tft.setCursor(0, 0);
  #else
    tft.fillRect(0, 0, TFT_WIDTH, TFT_HEIGHT, TFT_BLACK);
    tft.setCursor(0, 0);
  #endif
}

#ifdef SCREEN_BUFFER
void Display::scrollScreenBuffer(bool down) {
  // Scroll screen normal direction (Up)
  if (!down) {
    this->screen_buffer->shift();
  }
}
#endif

void Display::processAndPrintString(TFT_eSPI& tft, const String& originalString) {
  // Define colors
  uint16_t text_color = PW_EMERALD; // Default text color
  uint16_t background_color = PW_BG; // Default background color

  String new_string = originalString;

  // Check for color macros at the start of the string
  if (new_string.startsWith(";")) {
    if (new_string.startsWith(RED_KEY)) {
      text_color = PW_RED;
      new_string.remove(0, strlen(RED_KEY)); // Remove the macro
    } else if (new_string.startsWith(GREEN_KEY)) {
      text_color = PW_EMERALD;
      new_string.remove(0, strlen(GREEN_KEY)); // Remove the macro
    } else if (new_string.startsWith(CYAN_KEY)) {
      text_color = PW_SKY;
      new_string.remove(0, strlen(CYAN_KEY)); // Remove the macro
    } else if (new_string.startsWith(WHITE_KEY)) {
      text_color = PW_WHITE;
      new_string.remove(0, strlen(WHITE_KEY)); // Remove the macro
    } else if (new_string.startsWith(MAGENTA_KEY)) {
      text_color = PW_VIOLET;
      new_string.remove(0, strlen(MAGENTA_KEY)); // Remove the macro
    }
  }

  // Scan output uses the built-in 6-pixel font. CHAR_WIDTH describes larger
  // menu/layout cells on full-size displays, so using it here cut their line
  // capacity in half and truncated values such as MAC addresses.
  char line[STANDARD_FONT_CHAR_LIMIT + 1];
  fitDisplayLine(line, sizeof(line), new_string.c_str()); // GCOVR_EXCL_LINE

  // Set text color and print the string
  tft.setTextColor(text_color, background_color);
  tft.print(line);
}

void Display::displayBuffer(bool do_clear)
{
  if (this->display_buffer->size() > 0)
  {

    int print_count = 2;

    while ((display_buffer->size() > 0) && (print_count > 0))
    {
      // Freeze adding to display buffer
      if (display_buffer->size() > DISPLAY_BUFFER_LIMIT)
        this->printing = true;

      /*#ifndef SCREEN_BUFFER
        xPos = 0;
        if ((display_buffer->size() > 0) && (!loading))
        {
          //printing = true;
          delay(print_delay_1);
          yDraw = scroll_line(TFT_RED);
          tft.setCursor(xPos, yDraw);
          tft.setTextColor(TFT_GREEN, TFT_BLACK);
          tft.print(display_buffer->shift());
          //printing = false;
          delay(print_delay_2);
        }
        if (!tteBar)
          blank[(18+(yStart - TOP_FIXED_AREA) / TEXT_HEIGHT)%19] = xPos;
        else
          blank[(18+(yStart - TOP_FIXED_AREA_2) / TEXT_HEIGHT)%19] = xPos;
      #else*/
        xPos = 0;
        if (this->screen_buffer->size() >= MAX_SCREEN_BUFFER)
          this->scrollScreenBuffer();

        screen_buffer->add(display_buffer->shift());

        for (int i = 0; i < this->screen_buffer->size(); i++) {
		  #ifdef MARAUDER_PANCAKE
			tft.setCursor(xPos, (i * TEXT_HEIGHT) + TOP_FIXED_AREA_2);
		  #else
			#ifdef HAS_TOUCH
			  tft.setCursor(xPos, (i * 12) + ((TFT_HEIGHT / 6) * 1.3));
			#else
			  tft.setCursor(xPos, (i * 12) + (TFT_HEIGHT / 6));
			#endif
		  #endif

          this->processAndPrintString(tft, this->screen_buffer->get(i));
        }
      //#endif

      print_count--;
    }

    this->printing = false;
  }
}

void Display::showCenterText(const char* text, int y, bool small_pp, uint8_t text_size)
{
  if (!text)
    text = "";

  // Centering already assumes either the 1x bitmap font or text_size scaling.
  // Apply that size here as well so callers never inherit a previous UI's
  // text scale (for example, the 2x upload percentage display).
  const uint8_t effective_text_size = resolveDisplayTextSize(small_pp, text_size);
  tft.setTextSize(effective_text_size);

  size_t len = strlen(text);

  if (!small_pp)
    tft.setCursor((SCREEN_WIDTH - (len * (6 * effective_text_size))) / 2, y);
  else
    tft.setCursor((SCREEN_WIDTH - (len * 6)) / 2, y);

  tft.println(text);
}


void Display::updateBanner(String msg)
{
  this->buildBanner(msg, current_banner_pos);
}


void Display::buildBanner(String msg, int xpos)
{
  int h = TEXT_HEIGHT;

  #if defined(MARAUDER_CARDPUTER) || defined(MARAUDER_CARDPUTER_ADV)
    int banner_y = STATUS_BAR_WIDTH + 8;
  #else
    int banner_y = STATUS_BAR_WIDTH;
  #endif
  this->tft.fillRect(0, STATUS_BAR_WIDTH, SCREEN_WIDTH, TEXT_HEIGHT + (banner_y - STATUS_BAR_WIDTH), PW_BG);
  this->tft.setFreeFont(NULL);           // Font 4 selected
  this->tft.setTextSize(BANNER_TEXT_SIZE);           // Font size scaling is x1
  this->tft.setTextColor(PW_WHITE, PW_BG);
  this->showCenterText(msg.c_str(), banner_y);
}

#endif
