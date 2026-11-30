#pragma once

#include <Arduino.h>
#include <stdint.h>
#include <WiFiUdp.h>

// PURE WARDRIVER node link (WiFi): every board broadcasts its counters to
// the LAN every10 s over UDP broadcast - no discovery dance, the master
// hears everyone that sits on the same WiFi, and every board keeps what
// the neighbours send. The portal's NODE SHARE block renders this table.
//
// Payload (ASCII, one datagram per send):
//   PW1|<id4hex>|<wifi>|<ble>|<flock>|<session_seconds>
//   id = last four hex digits of the efuse MAC, so it is stable per board.
//
// Limitations (documented on purpose): all boards must be on the same
// WiFi (the boot portal's own AP is per board and does not carry this),
// and broadcast datagrams are dropped by some APs - the link is a status
// display, never a control path.
class NodeLink {
 public:
  static const uint8_t kMaxNodes = 8;
  static const uint32_t kSendIntervalMs = 10000;
  static const uint32_t kStaleMs = 60000;

  struct Stat {
    uint16_t id;            // last4 hex of the efuse MAC
    uint32_t wifi;          // beacon frames this run
    uint32_t ble;           // BLE frames this run
    uint32_t flock;         // flock devices this run
    uint32_t session_s;     // wardrive session seconds
    uint32_t last_seen_ms;
    bool valid;
  };

  // Called from loop(): binds lazily (the WiFi might not be up yet),
  // sends on the timer and drains the receive queue.
  void poll(uint32_t now_ms);

  // Neighbour table for the UI. Slot0..kMaxNodes-1, check .valid and
  // kStaleMs before showing a row as live.
  const Stat& node(uint8_t i) const { return stats_[i]; }
  static uint8_t nodeCount() { return kMaxNodes; }

  uint16_t selfId() const { return self_id_; }

 private:
  void send(uint32_t now_ms);

  Stat stats_[kMaxNodes];
  WiFiUDP udp_;
  uint32_t last_send_ms_ = 0;
  uint32_t last_bind_try_ms_ = 0;
  uint16_t self_id_ = 0;
  bool bound_ = false;
};

// Global like wifi_scan_obj - the portal and loop() share it.
extern NodeLink node_link;
