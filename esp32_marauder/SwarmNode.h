#pragma once

// PURE WARDRIVER Swarm link - the text-line protocol of the Swarm app.
//
// ARCHITECTURE: this class owns NO Bluetooth. WardriveNode owns the one BLE
// server, and its shared service (4fafc201-.../beb5483e-...26a8) carries both
// dialects on the same characteristics: Swarm and Biscuit use the same UUIDs
// and the same "TYPE:SUB:PAYLOAD" grammar, so WardriveNode routes each line
// to the right handler. Outgoing chunks leave through the sink WardriveNode
// installs (setSink), inbound bytes arrive via ingest().
//
// Settings toggle "Cluster" owns the feature (key was "Swarm" until 26.10.);
// the phone owns scanning, the owner lock (HMAC-SHA256 hello challenge,
// flag 64, unproven link drop) and the channel plans are as the app expects.
// The namespace of the persisted owner key deliberately stays "swarm".

#include "configs.h"
#include <Arduino.h>

class WiFiScan;
class MenuFunctions;

extern WiFiScan wifi_scan_obj;
extern MenuFunctions menu_function_obj;

class SwarmNode {
public:
  // Sent in the Status JSON so the app can tell which build it talks to
  // (also read by WardriveNode::biscStatusJson()).
  static const uint8_t SWARM_BUILD = 2;

  // Link state for the home-screen indicator.
  enum LinkState : uint8_t {
    SWARM_OFF = 0,      // feature disabled in settings
    SWARM_ADVERTISING,  // enabled, waiting for the phone
    SWARM_LINKED        // phone connected + hello accepted
  };

  void begin();
  void main(uint32_t now);

  bool isEnabled();
  LinkState linkState();
  bool isLinked() const { return _connected; }
  // Sightings waiting for the phone (shown on the home status row).
  uint16_t backlog() const { return _qCount; }
  // PURE WARDRIVER: while the WiFi TLS upload runs the whole BLE stack is
  // parked by WardriveNode - this side just stops talking and drops the link.
  void suspendForUpload();
  void resumeFromUpload();

  // --- Glue to WardriveNode (which owns the BLE stack) ---------------------
  // Inbound: raw bytes from the shared Command characteristic. Line assembly
  // happens here (a line may span several writes).
  void ingest(const uint8_t* data, size_t len);
  // Outbound: every chunk that must go out on the shared Response char.
  // Returns how many bytes were accepted (0 = the link is full, try later) -
  // WardriveNode chunks to the negotiated MTU itself.
  typedef size_t (*Sink)(const uint8_t* data, size_t len);
  static void setSink(Sink sink);
  // Connect / disconnect of the shared link (loop task).
  void setLink(bool connected);
  // WardriveNode tells us which dialect this connection turned out to speak;
  // only a Swarm link is subject to the unproven-link watchdog.
  void setSwarmDialect(bool on);
  // Peer address of the phone, needed for the owner proof. Runs in the NimBLE
  // host task - parses hex, no String, no Serial (same rule as before).
  // Scan hooks: WardriveNode is the only owner of scan start/stop so a link
  // drop can stop a phone-driven scan. Registered once in setup.
  typedef void (*ScanFn)();
  static void setScanHooks(ScanFn start, ScanFn stop);

  // Sighting hooks (called from the wardrive capture paths).
  void reportAP(const String& ssid, const String& bssid, uint8_t channel,
                int rssi, int authmode);
  void reportBT(const String& name, const String& mac, int rssi);

  // Spec helpers (public for unit sanity, match the reference vectors).
  static uint16_t planHash(uint8_t flags, const uint8_t* ch,
                           const uint8_t* dwell, uint8_t n);
  static String swarmSecurity(int authmode);

  // Owner lock (stage 2): release the board so another phone can take it.
  // "clusterforget" on the serial console wipes the stored owner key
  // ("swarmforget" is accepted as an alias).
  void forgetOwner();
  String ownerInfo();
  String advNamePublic() { return advName(); }

private:
  static Sink s_sink;          // WardriveNode's notify path (shared Response)
  static ScanFn s_scanStart;   // WardriveNode::scanStartForPeer
  static ScanFn s_scanStop;    // WardriveNode::scanStopForPeer
  // 400 slots like the reference node: with a 5 min AP repeat window a small
  // queue overflows long before the phone is back in range.
  static const uint16_t SWARM_QUEUE_CAP = 400;
  static const uint16_t SWARM_DEDUP_AP = 256;
  static const uint16_t SWARM_DEDUP_BT = 128;
  // uint32 on purpose: 256 in a uint8_t is 0 and "% 0" is undefined behaviour.
  static const uint32_t SWARM_SEQ_RESERVE = 1000;
  // A phone that proved the owner key stays welcome for a short while after
  // it reconnects. Some app builds stop answering the challenge once they
  // consider a node "known", so a bare hello would otherwise loop forever.
  

  struct Sighting {
    uint32_t seq = 0;
    uint32_t capMs = 0;
    uint8_t kind = 0;  // 0 = AP, 1 = BT
    char id1[25] = {0};
    char id2[18] = {0};
    uint8_t ch = 0;
    int8_t rssi = 0;
    char sec[16] = {0};
    uint32_t session = 0;
  };
  struct Dedup {
    char key[18] = {0};
    uint32_t ms = 0;
  };

  // Persistent (NVS "swarm"): node, plan, run mask/session, seq high-water,
  // owner key. The namespace deliberately stays "swarm" although the feature
  // is called Cluster now - renaming it would orphan the stored owner key.
  void loadPersist();
  void saveNode();
  void savePlan();
  void saveRun();
  void reserveSeq();
  void saveOwner();

  // Owner lock (HMAC-SHA256 over the phone's nonce).
  bool handleHello(const String& payload);
  bool ownerProve(const String& payload);
  uint16_t ownerId() const;
  bool bleAddressPrinted(uint8_t out[6]) const;
  static void hmacSha256(const uint8_t* key, size_t keyLen, const uint8_t* msg1,
                         size_t len1, const uint8_t* msg2, size_t len2,
                         uint8_t out[32]);
  static void sha256(const uint8_t* data, size_t len, uint8_t out[32]);
  static int hexVal(char c);
  static bool fromHex(const char* s, size_t len, uint8_t* out, size_t n);
  static void toHex(const uint8_t* d, size_t n, char* out);

  // Protocol (no BLE plumbing here - WardriveNode owns the stack).
  void handleLine(const String& line);
  void sendHeartbeat();
  void sendTimeRequest();
  void sendStatus(const char* text);
  void pumpUpload(uint32_t now);
  bool sendLine(const String& line);
  bool sendLineRaw(const String& line);  // bypasses the _proven gate (hello challenge)
  // Outgoing buffer, same idea as the reference node: lines are queued here
  // and pushed as far as the BLE link accepts them. The link - not a timer -
  // sets the pace, and bursts (a BLE scan round is 10+ devices) are absorbed.
  bool flushOutbox();
  void queueSighting(const Sighting& s);
  String sightingLine(const Sighting& s, uint32_t unixTime);
bool dedupHit(Dedup* table, uint16_t n, const char* key, uint32_t now,
                uint32_t windowMs);
  uint32_t sightingUnix(uint32_t capMs);
  void parsePlan(uint8_t* ch, uint8_t* dwell, uint8_t* n);
  void stopWardriveRemote();
  void startWardriveRemote();
  String advName();

  bool _begun = false;
  bool _suspended = false;   // upload running: this side stays quiet
  bool _connected = false;   // pushed by WardriveNode::setLink()
  bool _proven = false;  // link authenticated (tag proved when we are owned)
  bool _swarmDialect = false;  // this connection turned out to speak Swarm
  // Inbound ring buffer. The NimBLE host task appends raw bytes, the loop task
  // parses them. Plain memory on purpose: an Arduino String shared between the
  // two tasks corrupts the heap and can wedge the device.
  static const uint16_t SWARM_RX_CAP = 2048;
  char _rxBuf[SWARM_RX_CAP];
  volatile uint16_t _rxHead = 0;
  uint16_t _rxTail = 0;

  // Owner lock
  bool _owned = false;
  uint8_t _ownerKey[16] = {0};
  uint8_t _challenge[8] = {0};
  bool _challengeOut = false;  // a challenge is waiting for the phone's tag
  // Phone identity as raw bytes (parsed in the BLE callback, never as String).
  
  String _inBuf;
  bool _rxStallNoticed = false;
  uint32_t _linkSilentSince = 0;

  uint8_t _node = 0;
  String _plan;  // raw plan line payload, verbatim
  uint8_t _runMask = 0;
  uint32_t _runSession = 0;
  uint32_t _seqNext = 1;
  uint32_t _seqReserved = SWARM_SEQ_RESERVE;
  bool _seqReserveDue = false;  // set by the scan callback, done in main()

  bool _clockSet = false;
  uint32_t _clockUnix = 0;
  uint32_t _clockMs = 0;

  Sighting _queue[SWARM_QUEUE_CAP];
  uint16_t _qHead = 0;
  uint16_t _qCount = 0;
  uint32_t _queueBaseSeq = 1;  // seq of _queue[_qHead]
  uint32_t _ackedBefore = 1;  // phone has everything before this seq
  uint32_t _lastAckSeq = 1;
  uint32_t _ackProgressMs = 0;
  uint32_t _lost = 0;
  uint32_t _sendCursor = 1;  // oldest seq not yet (re)sent this link
  uint32_t _ackStallSince = 0;
  uint32_t _lastSendMs = 0;  // paces the upload stream
  uint32_t _stallLogMs = 0;      // rate limit for the stall diagnostics
  uint32_t _lastProgressMs = 0; // last successful send or ack

  String _outbox;               // queued outgoing text
  uint16_t _outboxHead = 0;     // bytes of _outbox already handed to BLE
  uint8_t _sentLines = 0;        // how many sighting lines we logged

  Dedup _dedupAP[SWARM_DEDUP_AP];
  Dedup _dedupBT[SWARM_DEDUP_BT];

  uint32_t _lastBeatMs = 0;
  uint32_t _lastTimeReqMs = 0;
  uint32_t _lastStatusMs = 0;
  bool _lastFixReported = false;
};

extern SwarmNode swarm_obj;
