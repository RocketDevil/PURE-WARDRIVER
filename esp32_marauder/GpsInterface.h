#pragma once

#ifndef GpsInterface_h
#define GpsInterface_h

#include <MicroNMEA.h>
#include <SoftwareSerial.h>
#include <LinkedList.h>

#include "configs.h"

//#define GPS_TEXT_MAXLINES 5 //default:5 lines in the buffer maximum
//#define GPS_TEXT_MAXCYCLES 1 //default:1

//#define GPS_NMEA_SCRNLINES TEXT_HEIGHT //default: defined TEXT_HEIGHT from configs.h
//#define GPS_NMEA_SCRNWRAP true //default:true, except on MARAUDER_MINI where false
//#define GPS_NMEA_MAXQUEUE 30 //default:30 messages max in queue

#if defined(MARAUDER_MINI) || defined(MARAUDER_MINI_V3)
  #ifndef GPS_NMEA_SCRNWRAP
    #define GPS_NMEA_SCRNWRAP false
  #endif
#else
  #ifndef GPS_NMEA_SCRNWRAP
    #define GPS_NMEA_SCRNWRAP true
  #endif
#endif

struct nmea_sentence_t {
  bool unparsed;
  String type;
  String sentence;
};

void gps_nmea_notimp(MicroNMEA& nmea);

// PURE WARDRIVER: last-known fix older than this is never logged.
#define LAST_KNOWN_MAX_AGE_MS (10UL * 60UL * 1000UL)

class GpsInterface {
  public:
    void begin();
    void main();

    // PURE WARDRIVER: re-detect without a reboot - sweep the supported
    // wirings (EXT header, Grove port) across the baud chain, persist a
    // changed wiring via the GPSGrove setting and finish the init like
    // begin() does. report gets a short result line for the menu.
    // False = nothing answered on any wiring.
    bool detect(String &report);

    int getNumSats();
    String getNumSatsString();
    bool getFixStatus();
    String getFixStatusAsString();
    bool getGpsModuleStatus();
    String getLat();
    String getLon();
    int32_t getLatInt();
    int32_t getLonInt();
    float getAlt();
    float getAccuracy();
    // PURE WARDRIVER: RMC speed in km/h (0 while there is no fix).
    float getSpeedKmh();
    // PURE WARDRIVER: last known fix for optional fix-less logging
    // (LogNoFix). True + data if a fix existed within maxAgeMs.
    bool getLastKnown(String& lat, String& lon, float& acc, String& dt,
                      float& alt, uint32_t maxAgeMs);
    String getDatetime();
    String getText();
    int getTextQueueSize();
    String getTextQueue(bool flush=1);
    String getNmea();
    String getNmeaNotimp();
    String getNmeaNotparsed();

    void setType(String t);

    void enqueue(MicroNMEA& nmea);
    LinkedList<nmea_sentence_t>* get_queue();
    void flush_queue();
    void flush_text();
    void new_queue();
    void enable_queue();
    void disable_queue();
    bool queue_enabled();

    void sendSentence(const char* sentence);
    void sendSentence(Stream &s, const char* sentence);

    String generateGXgga();
    String generateGXrmc();

  private:
    enum type_t {
      GPSTYPE_NATIVE = 0,
      GPSTYPE_ALL = 1,
      GPSTYPE_GPS = 2,
      GPSTYPE_GLONASS = 3,
      GPSTYPE_GALILEO = 4,
      GPSTYPE_NAVIC = 5,
      GPSTYPE_QZSS = 6,
      GPSTYPE_BEIDOU = 7,
      GPSTYPE_BEIDOU_BD = 8
    };

    // GPS Info
    String gps_text = "";
    String nmea_sentence = "";
    String notimp_nmea_sentence = "";
    String notparsed_nmea_sentence = "";
    String lat = "";
    String lon = "";
    int32_t lat_int = 0;
    int32_t lon_int = 0;
    float altf = 0.0;
    float accuracy = 0.0;
    String datetime = "";

    // Last known fix (updated on every valid fix, never cleared).
    String last_lat = "";
    String last_lon = "";
    float last_acc = 0.0;
    String last_dt = "";
    float last_alt = 0.0;
    uint32_t last_fix_ms = 0;
    
    bool gps_enabled = false;
    bool good_fix = false;
    char nav_system='\0';
    uint8_t num_sats = 0;

    type_t type_flag = GPSTYPE_NATIVE;

    // Config sentences + gps_enabled + queue setup - shared by begin()
    // and detect() after a baud/pins decision was made.
    void finishInit();

    bool queue_enabled_flag=0;
    LinkedList<nmea_sentence_t> *queue=NULL;

    unsigned int text_cycles=0;
    LinkedList<String> *text_in=NULL;
    LinkedList<String> *text=NULL;

    String generateType();
    void flush_queue_text();
    void flush_queue_textin();
    void flush_queue_nmea();
    String dt_string_from_gps();
    void setGPSInfo();
    bool probeBaud(uint32_t baud);
    void setGpsTo115200From9600();
    uint32_t initGpsBaudAndForce115200();

    // PURE WARDRIVER: pick the GPS UART pins at runtime (CP-ADV: EXT header
    // G15/G13 or Grove port G1/G2, switched via the "GPSGrove" setting).
    // _esp_rx_pin is the ESP32 input (wire from the GPS module TX),
    // _esp_tx_pin the ESP32 output (wire to the GPS module RX).
    int _esp_rx_pin = GPS_TX;
    int _esp_tx_pin = GPS_RX;
    void selectPins();
};

#endif
