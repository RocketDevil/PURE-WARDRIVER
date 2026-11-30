#pragma once

// PURE WARDRIVER node - TWO links on ONE BLE server:
//
//  1. WardriveESP (Wardrive Go): a 12 byte binary frame header around plain
//     text commands and plain text output lines ("WD:..."). Specification and
//     reference firmware from RocketGod's WardriveESP package (PROTOCOL.md).
//  2. Biscuit (Biscuit Manager): the Biscuit GATT surface, line oriented text
//     "TYPE:SUBTYPE:PAYLOAD\n" with no framing at all - see biscCommand() and
//     the Biscuit-Wiki GATT Reference. Only wardriving is implemented; every
//     other command answers RSP:<cmd>:ERROR:unsupported.
//
// Settings: "Cluster" is the only switch. When it is on this node brings its
// services up on the shared BLE server and starts advertising; when it is off
// the class tears the stack down again. The advertisement rotates between the
// two service UUIDs because a 31 byte PDU cannot hold both.
//
// Deliberately NOT implemented (declared as 0 in WD:CAPS so the app never
// asks for them): OTA over BLE, the status beacon, Bluetooth/capture modes,
// USB sessions, the LED ring - and on the Biscuit side every attack, Evil
// Portal and OTA command.

#include "configs.h"
#include <Arduino.h>

class WiFiScan;
extern WiFiScan wifi_scan_obj;

class WardriveNode {
public:
  // Link state for the status row (drawClusterState() in MenuFunctions.cpp).
  enum LinkState : uint8_t {
    WD_OFF = 0,        // Cluster setting is off
    WD_ADVERTISING,    // enabled, waiting for the app
    WD_LINKED          // app connected
  };

  void begin();
  void main(uint32_t now);

  bool isEnabled();
  LinkState linkState();

  // Scan hooks, called from the wardrive scan path in WiFiScan.cpp.
  void reportAP(const String& ssid, const String& bssid, uint8_t channel,
                int rssi, int authmode);
  void reportBT(const String& name, const String& mac, int rssi);
  void sweepDone();

  // --- Swarm protocol glue -------------------------------------------------
  // SwarmNode speaks the Swarm text protocol on the same characteristics
  // (identical UUIDs), we own the BLE stack. See SwarmNode.h for the split.
  // Byte sink for its outbox: chunked notify on the shared Response char,
  // returns how many bytes the link accepted (0 = full, try again).
  static size_t swarmSink(const uint8_t* data, size_t len);
  // Scan hooks handed to SwarmNode, so there is one owner for start/stop.
  static void scanStartForPeer();
  static void scanStopForPeer();
  // Drop the current link (`clusterforget`, Swarm owner logic).
  void disconnectLink();

  // PURE WARDRIVER: park BLE while the WiFi TLS upload runs (shared radio).
  void suspendForUpload();
  void resumeFromUpload();

  // BLE callback entry points (public so the NimBLE callbacks can reach them).
  // The channel tells which characteristic the write came in on:
  // 0 = WardriveESP RX/CTRL, 1 = Biscuit Command.
  static void onServerEvent(bool connected, uint16_t connHandle);
  static void onCommandWrite(const uint8_t* data, size_t len,
                             uint8_t channel = 0);
  static void onSubscribe(bool subscribed);
  static void onBiscSubscribe(bool subscribed);   // Response CCCD (Biscuit)

  // One shared BLE server: it is created on first use and our service is
  // attached to it (see ensureBle()).
  static const char* serviceUuid();
  // Builds the advertisement of the CURRENT slot and starts it. A 31 byte PDU
  // carries Flags (3) + one 128-bit service UUID (18) - never two - so the two
  // links rotate between two layouts, see buildAdvertisement().
  void startAdvertising();
  bool isLinked() const { return _connected; }

  // Serial console: `clusterstatus` - link, name, holder and scan counters
  // (CommandLine.cpp). Purely informational, never touches the BLE stack.
  void printSerialStatus();

private:
  // Frame header (PROTOCOL.md "Frames"), little endian, 12 bytes.
  static const uint8_t FR_MAGIC_0 = 0x47;  // 'G'
  static const uint8_t FR_MAGIC_1 = 0x42;  // 'B'
  static const uint8_t FR_VERSION = 0x01;
  static const uint8_t FR_CMD = 1;
  static const uint8_t FR_ACK = 2;
  static const uint8_t FR_DATA = 3;
  static const size_t FR_HEADER = 12;

  // Pending messages: written by the NimBLE host task, drained by the loop
  // task. Fixed buffers on purpose - an Arduino String shared between the two
  // tasks corrupts the heap.
  static const uint8_t WD_MSGQ = 4;
  static const uint16_t WD_MSG_CAP = 256;
  static const uint16_t WD_OUTBOX_MAX = 2048;
  static const uint8_t WD_CHUNKS_PER_TICK = 6;
  static const uint8_t WD_DEDUP = 64;
  static const uint32_t WD_DEDUP_MS = 60000;    // re-report an AP after a minute
  static const uint32_t WD_GPS_MS = 1000;       // at most one fix line a second
  static const uint32_t WD_ADV_ROTATE_MS = 1280; // switch the advertisement slot

  struct Dedup {
    char key[20] = {0};
    uint32_t ms = 0;
  };

  // BLE plumbing.
  bool ensureBle();
  void teardownBle();
  void restartAdvertising();
  static String advName();   // no member state - usable from static helpers

  // Advertising: one PDU per link, alternating (31 byte limit).
  void buildAdvertisement();
  void rotateAdvertisement(uint32_t now);

  // Inbound path (loop task). The channel says which protocol the message
  // arrived on: 0 = WardriveESP (frame or plain text), 1 = the shared line
  // protocol (Biscuit and Swarm - both parsers run, each ignores what it does
  // not know).
  void drainMessages();
  void execMessage(const char* msg, size_t len, uint8_t channel);
  void runCommand(const char* text, size_t len);
  void biscCommand(const char* text, size_t len);   // splits on '\n'
  void dispatchLine(const char* line, size_t len);  // picks the dialect
  void biscLine(const char* line, size_t len);      // one "CMD:..." line

  // Outbound path (loop task).
  void sendLine(const char* text);
  void sendLine(const String& text);
  void sendFrame(uint8_t type, const uint8_t* payload, size_t len);
  void sendAck();
  uint16_t peerMtu();          // negotiated ATT MTU of this link (23 min)
  bool flushOutbox();
  void ensureHeader();   // CAPS/BOOT/MODE/BEGIN/PLAN, once per link

  // Biscuit outbound: raw lines, no frame, own queue (see sendBiscLine()).
  void sendBiscLine(const String& text);
  void flushBiscOutbox();
  void drainBtQueue();           // loop task: BtRec -> DATA:BT lines
  String biscStatusJson();   // the Status characteristic snapshot
  void biscStatusUpdate();   // push it into the characteristic

  // Commands.
  void cmdHelp();
  void cmdInfo();
  void cmdStatus();
  void cmdChannels(const char* arg);
  void cmdLink();
  void sendCaps();
  void sendPlan();
  bool streamStart();   // false = the scan could not be started (no GPS etc.)
  void streamStop();
  void sendGpsLine();
  bool dedupHit(const char* key, uint32_t now);

  bool _begun = false;
  bool _bleUp = false;
  bool _svcUp = false;         // our service is registered on the shared server
  bool _suspended = false;
  bool _connected = false;
  bool _subscribed = false;   // the app enabled notifications on TX
  bool _headerSent = false;   // start lines went out for this link
  uint16_t _connHandle = 0;
  uint32_t _replyId = 0;      // command id to echo in ACK/DATA frames

  // NimBLE task -> loop task.
  char _msgQ[WD_MSGQ][WD_MSG_CAP];
  volatile uint8_t _msgLen[WD_MSGQ];
  volatile uint8_t _msgCh[WD_MSGQ] = {0};   // 0 = WardriveESP, 1 = Biscuit
  volatile uint8_t _msgHead = 0;
  uint8_t _msgTail = 0;
  volatile uint8_t _linkNote = 0;   // 1 = connected, 2 = disconnected
  volatile uint8_t _subNote = 0;    // 1 = subscribed, 2 = unsubscribed (WD TX)
  volatile uint8_t _biscSubNote = 0;   // 1/2 for the Biscuit Response char

  // Outgoing text, framed on the way out (the link sets the pace, bursts are
  // absorbed).
  String _outbox;
  uint16_t _outboxHead = 0;

  // Biscuit link state (loop task only; _biscSubNote is the crossing).
  bool _biscSubscribed = false;  // Response CCCD set by the app
  bool _biscSession = false;     // a scan was started over the Biscuit link
  uint8_t _biscBand = 0;         // 0 = all, 1 = 2.4 GHz only, 2 = 5 GHz only,
                                 // 3 = BT only (CMD:btwardrive, no AP records)
  bool _biscBt = false;          // this session takes BT records as well
  bool _biscBtLogged = false;    // first DATA:BT of the session was logged

  // BT sightings wait here between the capture hook and the loop task: the
  // NimBLE 1.x path calls reportBT() from the NimBLE host task, and the
  // Biscuit outbox is a String that belongs to the loop task. Same crossing
  // as _msgQ, just with a record instead of a command line.
  struct BtRec {
    char mac[18];
    char name[33];
    int8_t rssi;
  };
  // 32 slots on purpose: when a session starts, mac_history is empty and the
  // first scan window reports 15-20 new devices within ONE loop pass - with
  // 8 slots the burst overflowed and the app saw fewer devices than the CSV
  // logged (field test: 11 of ~18). 32 x 52 B = 1.6 KB of RAM.
  static const uint8_t WD_BTQ = 32;
  BtRec _btQ[WD_BTQ];
  volatile uint8_t _btHead = 0;
  uint8_t _btTail = 0;
  bool _timeSynced = false;      // TIME:SYNC: seen (we do not use the time)
  bool _swarmLink = false;       // this connection speaks Swarm (see dispatchLine)
  uint32_t _lastTimeReqMs = 0;   // retry cadence for TIME:REQUEST:
  uint32_t _lastStatusMs = 0;    // keep the Status characteristic fresh
  int _lastStatusKey = -1;       // run state + fix, for the debug line
  String _bOutbox;               // raw lines waiting for the Response notify
  uint16_t _bOutboxHead = 0;

  // Scan state reported to the app.
  bool _streaming = false;
  uint32_t _sweeps = 0;
  uint16_t _apsThisSweep = 0;
  uint16_t _apsLastSweep = 0;
  volatile bool _sweepPending = false;
  bool _gpsSeen = false;
  uint32_t _lastGpsMs = 0;
  uint32_t _lastAdvMs = 0;     // rate limiter for the advertising retry
  bool _advWasUp = true;       // so the resume after a link is logged once
  String _lastCmd;             // last command name (for the repeat marker)
  uint32_t _lastCmdMs = 0;
  uint8_t _advSlot = 0;        // 0 = WardriveESP layout, 1 = Biscuit layout
  uint32_t _lastRotateMs = 0;  // when the slot was switched last
  uint32_t _rebootAt = 0;      // set by `reboot`, fired from main()
  uint32_t _connectedSince = 0;
  uint32_t _links = 0;
  String _holder;        // "iam a|i <nick>"
  String _chanPlan;      // channels from "-ch ", empty = our own schedule

  Dedup _dedup[WD_DEDUP];
};

extern WardriveNode wardrive_node;
