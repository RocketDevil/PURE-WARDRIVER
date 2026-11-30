// PURE WARDRIVER Swarm link - the protocol half. See SwarmNode.h.
// Speaks the Swarm text lines: hello/time/ack, heartbeats, slot/plan/run/ping,
// the sighting queue with ack/resend, TIME:REQUEST clock sync and the owner
// lock. Bluetooth lives in WardriveNode: bytes arrive through ingest(), every
// outgoing chunk leaves through the sink installed with setSink().
//
// The service UUIDs are WardriveNode's - Swarm and Biscuit share them.

#include "SwarmNode.h"
#include "WardriveNode.h"   // scan start/stop hooks live there
#include "settings.h"
#include "WiFiScan.h"
#ifdef HAS_SCREEN
#include "MenuFunctions.h"
#include "Display.h"
#endif
#include <Preferences.h>
#ifdef HAS_BT
#include <NimBLEDevice.h>   // peer-address fallback in bleAddressPrinted()
#endif

SwarmNode swarm_obj;
static SwarmNode* g_swarm = nullptr;

// The service UUIDs live in WardriveNode.cpp: Swarm and Biscuit share them,
// so there is exactly one advertisement and one set of characteristics.

static const uint32_t SWARM_BEAT_MS = 3000;
static const uint32_t SWARM_TIMEREQ_MS = 5000;
static const uint32_t SWARM_HELLO_BEAT_MS = 4000;
static const uint32_t SWARM_UNPROVEN_DROP_MS = 15000;
static const uint32_t SWARM_ACK_STALL_MS = 10000;
static const uint8_t SWARM_PUMP_PER_TICK = 1;
// Outgoing buffer and how much of it we push per loop iteration. The reference
// node uses the same shape: queue lines, notify until the link refuses.
static const uint16_t SWARM_OUTBOX_MAX = 4096;
static const uint16_t SWARM_OUTBOX_HIGH_WATER = 1536;
static const uint8_t SWARM_OUTBOX_CHUNKS_PER_TICK = 8;
// Command flood guard: more inbound lines than this per tick stay in the
  // buffer for the next tick instead of blocking the scan in the same task.
  static const uint8_t SWARM_MAX_LINES_PER_TICK = 6;
  // A repeated, unchanged run is acknowledged but must not push a heartbeat
  // every time - that filled the notify queue and wedged the loop.
  static const uint32_t SWARM_REPEAT_RSP_MS = 1000;
static const uint16_t SWARM_NOTIFY_SAFE = 200;

// ---------------------------------------------------------------------------
// Glue installed by WardriveNode (which owns the BLE stack)
// ---------------------------------------------------------------------------
// Outgoing chunks go straight onto the shared Response characteristic; Wardrive
// Node does the MTU chunking and the notify. Scan start/stop is likewise not
// ours: one owner means a link drop can reliably stop a phone-driven scan.
SwarmNode::Sink SwarmNode::s_sink = nullptr;
SwarmNode::ScanFn SwarmNode::s_scanStart = nullptr;
SwarmNode::ScanFn SwarmNode::s_scanStop = nullptr;

void SwarmNode::setSink(Sink sink) { s_sink = sink; }

void SwarmNode::setScanHooks(ScanFn start, ScanFn stop) {
  s_scanStart = start;
  s_scanStop = stop;
}

void SwarmNode::setLink(bool connected) {
  // Loop task, called from WardriveNode's link note. No Serial here either -
  // main() logs the transition.
  _connected = connected;
  _swarmDialect = false;   // a fresh link has not said which dialect it speaks
  if (connected) {
    _proven = false;
    _challengeOut = false;
    _linkSilentSince = millis();
  } else {
    _proven = false;
    _challengeOut = false;
  }
}

void SwarmNode::setSwarmDialect(bool on) {
  // WardriveNode decides this from the first commands seen on the shared
  // characteristic. Only a link that actually speaks Swarm may be dropped for
  // staying unproven - Wardrive Go and Biscuit never send a hello, and the
  // watchdog killed both after 15 s (it looked like a random disconnect).
  if (on && !_swarmDialect) _linkSilentSince = millis();
  _swarmDialect = on;
}

void SwarmNode::ingest(const uint8_t* data, size_t len) {
  if (data == nullptr || len == 0) return;
  if (len > 512) len = 512;
  _linkSilentSince = millis();
  // Plain bytes into the ring, no String: the loop task parses them.
  volatile uint16_t head = _rxHead;
  uint16_t tail = _rxTail;
  for (size_t i = 0; i < len; i++) {
    if ((uint16_t)(head - tail) >= SWARM_RX_CAP) {
      // Full: drop the oldest byte so a burst cannot stall the producer.
      tail = (uint16_t)(tail + 1);
      _rxTail = tail;
    }
    _rxBuf[head] = (char)data[i];
    head = (uint16_t)((head + 1) % SWARM_RX_CAP);
  }
  _rxHead = head;
}

// ---------------------------------------------------------------------------
// Helpers (spec algorithms; test vectors: plan 1.25/6.25/11.25 -> 8195)
// ---------------------------------------------------------------------------

uint16_t SwarmNode::planHash(uint8_t flags, const uint8_t* ch,
                             const uint8_t* dwell, uint8_t n) {
  uint32_t h = 2166136261u;
  h = (h ^ (uint8_t)(flags & 3)) * 16777619u;
  h = (h ^ n) * 16777619u;
  for (uint8_t i = 0; i < n; i++) {
    h = (h ^ ch[i]) * 16777619u;
    h = (h ^ dwell[i]) * 16777619u;
  }
  return (uint16_t)((h >> 16) ^ (h & 0xFFFF));
}

String SwarmNode::swarmSecurity(int authmode) {
  switch (authmode) {
    case WIFI_AUTH_OPEN: return "OPEN";
    case WIFI_AUTH_WEP: return "WEP";
    case WIFI_AUTH_WPA_PSK: return "WPA_PSK";
    case WIFI_AUTH_WPA2_PSK: return "WPA2_PSK";
    case WIFI_AUTH_WPA_WPA2_PSK: return "WPA_WPA2_PSK";
    case WIFI_AUTH_WPA2_ENTERPRISE: return "WPA2_ENTERPRISE";
    case WIFI_AUTH_WPA3_PSK: return "WPA3_PSK";
    case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA2_WPA3_PSK";
    default: return "UNKNOWN";
  }
}

static int64_t days_from_civil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (int64_t)doe - 719468;
}

static String swarmSanitize(const String& in) {
  String out;
  out.reserve(25);
  for (size_t i = 0; i < in.length() && out.length() < 24; i++) {
    char c = in.charAt(i);
    if (c == ',' || c == '\r' || c == '\n' || c == '\0')
      out += '_';
    else
      out += c;
  }
  return out;
}

// ---------------------------------------------------------------------------
// SHA-256 / HMAC-SHA256 for the owner lock (FIPS 180-4 / RFC 2104).
// Written for this project; the phone derives the same values from the
// node lock key, so the byte layout has to match the Swarm spec exactly.
// ---------------------------------------------------------------------------

static const uint32_t SHA256_K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
    0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
    0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

static inline uint32_t rotr32(uint32_t x, int n) {
  return (x >> n) | (x << (32 - n));
}

static void sha256Block(uint32_t h[8], const uint8_t* p) {
  uint32_t w[64];
  for (int i = 0; i < 16; i++)
    w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 |
           (uint32_t)p[4 * i + 2] << 8 | (uint32_t)p[4 * i + 3];
  for (int i = 16; i < 64; i++) {
    uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
    uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
  uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
  for (int i = 0; i < 64; i++) {
    uint32_t s1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
    uint32_t ch = (e & f) ^ (~e & g);
    uint32_t t1 = hh + s1 + ch + SHA256_K[i] + w[i];
    uint32_t s0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
    uint32_t mj = (a & b) ^ (a & c) ^ (b & c);
    uint32_t t2 = s0 + mj;
    hh = g; g = f; f = e; e = d + t1;
    d = c; c = b; b = a; a = t1 + t2;
  }
  h[0] += a; h[1] += b; h[2] += c; h[3] += d;
  h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}

void SwarmNode::sha256(const uint8_t* data, size_t len, uint8_t out[32]) {
  uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                   0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  size_t i = 0;
  while (i + 64 <= len) {
    sha256Block(h, data + i);
    i += 64;
  }
  uint8_t tail[128];
  size_t rem = len - i;
  memcpy(tail, data + i, rem);
  tail[rem] = 0x80;
  size_t tailLen = (rem + 1 <= 56) ? 64 : 128;
  memset(tail + rem + 1, 0, tailLen - rem - 1);
  uint64_t bits = (uint64_t)len * 8;
  for (int k = 0; k < 8; k++)
    tail[tailLen - 1 - k] = (uint8_t)(bits >> (8 * k));
  sha256Block(h, tail);
  if (tailLen == 128) sha256Block(h, tail + 64);
  for (int k = 0; k < 8; k++) {
    out[4 * k] = (uint8_t)(h[k] >> 24);
    out[4 * k + 1] = (uint8_t)(h[k] >> 16);
    out[4 * k + 2] = (uint8_t)(h[k] >> 8);
    out[4 * k + 3] = (uint8_t)h[k];
  }
}

void SwarmNode::hmacSha256(const uint8_t* key, size_t keyLen, const uint8_t* m1,
                           size_t l1, const uint8_t* m2, size_t l2,
                           uint8_t out[32]) {
  // RFC 2104: key longer than the block is hashed first, shorter keys are
  // zero-padded. (The owner lock always uses a 16-byte key, but the published
  // test vectors do not, and a wrong vector hides real bugs.)
  uint8_t k[64], pad[64], buf[224];
  memset(k, 0, sizeof(k));
  if (keyLen > 64) {
    sha256(key, keyLen, k);
  } else {
    memcpy(k, key, keyLen);
  }
  for (int i = 0; i < 64; i++) pad[i] = (uint8_t)(k[i] ^ 0x36);
  size_t n = 0;
  memcpy(buf + n, pad, 64);
  n += 64;
  if (l1 && m1) { memcpy(buf + n, m1, l1); n += l1; }
  if (l2 && m2) { memcpy(buf + n, m2, l2); n += l2; }
  uint8_t inner[32];
  sha256(buf, n, inner);
  for (int i = 0; i < 64; i++) pad[i] = (uint8_t)(k[i] ^ 0x5c);
  memcpy(buf, pad, 64);
  memcpy(buf + 64, inner, 32);
  sha256(buf, 96, out);
}

int SwarmNode::hexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool SwarmNode::fromHex(const char* s, size_t len, uint8_t* out, size_t n) {
  if (len != 2 * n) return false;
  for (size_t i = 0; i < n; i++) {
    int hi = hexVal(s[2 * i]);
    int lo = hexVal(s[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = (uint8_t)((hi << 4) | lo);
  }
  return true;
}

void SwarmNode::toHex(const uint8_t* d, size_t n, char* out) {
  static const char HEXCHARS[] = "0123456789abcdef";
  for (size_t i = 0; i < n; i++) {
    out[2 * i] = HEXCHARS[d[i] >> 4];
    out[2 * i + 1] = HEXCHARS[d[i] & 0x0f];
  }
  out[2 * n] = 0;
}

bool SwarmNode::bleAddressPrinted(uint8_t out[6]) const {
#ifdef HAS_BT
  // toString() is the printed ("AA:BB:CC:DD:EE:FF") order in NimBLE 1.x and
  // 2.x alike, and the phone hashes exactly that form.
  std::string s = NimBLEDevice::getAddress().toString();
  if (s.length() != 17) return false;
  std::string hex;
  hex += s.substr(0, 2);
  for (int i = 1; i < 6; i++) hex += s.substr(i * 3, 2);
  return fromHex(hex.c_str(), 12, out, 6);
#else
  (void)out;
  return false;
#endif
}

uint16_t SwarmNode::ownerId() const {
  if (!_owned) return 0;
  uint8_t h[32];
  hmacSha256(_ownerKey, 16, (const uint8_t*)"swarm-owner", 11, nullptr, 0, h);
  return (uint16_t)(h[0] | (h[1] << 8));
}
// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

void SwarmNode::begin() {
  g_swarm = this;
  loadPersist();
  _begun = true;
}

bool SwarmNode::isEnabled() {
  // PURE WARDRIVER: the setting key was "Swarm" until 26.10., it is called
  // "Cluster" now (app-agnostic name) - settings.cpp migrates old installs.
  // There is no protocol switch anymore: the Cluster node offers this link
  // and the WardriveGo link side by side on one BLE server.
  return settings_obj.loadSetting<bool>("Cluster");
}

SwarmNode::LinkState SwarmNode::linkState() {
  if (!isEnabled()) return SWARM_OFF;
  if (_connected && _proven) return SWARM_LINKED;
  return SWARM_ADVERTISING;
}

void SwarmNode::loadPersist() {
  Preferences prefs;
  if (!prefs.begin("swarm", true)) return;
  _node = prefs.getUChar("node", 0);
  _plan = prefs.getString("plan", "");
  _runMask = prefs.getUChar("runm", 0);
  _runSession = prefs.getUInt("runs", 0);
  _seqReserved = prefs.getUInt("seqrsv", SWARM_SEQ_RESERVE);
  _owned = prefs.isKey("okey") && prefs.getBytes("okey", _ownerKey, 16) == 16;
  prefs.end();
  if (_seqReserved < SWARM_SEQ_RESERVE) _seqReserved = SWARM_SEQ_RESERVE;
  _seqNext = _seqReserved;
  _ackedBefore = _seqNext;
  _sendCursor = _seqNext;
  if (_owned) Serial.println(String(F("[SWARM] owner locked: ")) + ownerInfo());
}

void SwarmNode::saveOwner() {
  Preferences prefs;
  if (!prefs.begin("swarm", false)) return;
  if (_owned)
    prefs.putBytes("okey", _ownerKey, 16);
  else
    prefs.remove("okey");
  prefs.end();
}

void SwarmNode::forgetOwner() {
  _owned = false;
  _challengeOut = false;
  memset(_ownerKey, 0, 16);
  saveOwner();
  Serial.println(F("[SWARM] owner forgotten: any cluster app can take this board now"));
  _proven = false;
  // Drop the link so the phone re-handshakes against the now-open board -
  // WardriveNode owns the connection.
  wardrive_node.disconnectLink();
}

String SwarmNode::ownerInfo() {
  if (!_owned) return String("none");
  char b[8];
  snprintf(b, sizeof(b), "%04x", ownerId());
  return String(b);
}

void SwarmNode::saveNode() {
  Preferences prefs;
  if (!prefs.begin("swarm", false)) return;
  prefs.putUChar("node", _node);
  prefs.end();
}

void SwarmNode::savePlan() {
  Preferences prefs;
  if (!prefs.begin("swarm", false)) return;
  prefs.putString("plan", _plan);
  prefs.end();
}

void SwarmNode::saveRun() {
  Preferences prefs;
  if (!prefs.begin("swarm", false)) return;
  prefs.putUChar("runm", _runMask);
  prefs.putUInt("runs", _runSession);
  prefs.end();
}

void SwarmNode::reserveSeq() {
  Preferences prefs;
  if (!prefs.begin("swarm", false)) return;
  _seqReserved = _seqNext + SWARM_SEQ_RESERVE;
  prefs.putUInt("seqrsv", _seqReserved);
  prefs.end();
}

String SwarmNode::advName() {
  if (_node == 0) return "WDU";
  return "WDN" + String(_node);
}

// ---------------------------------------------------------------------------
// BLE plumbing
// ---------------------------------------------------------------------------
void SwarmNode::suspendForUpload() {
  if (!isEnabled()) return;
  // Upload runs on the WiFi radio: WardriveNode parks the whole BLE stack,
  // this side only stops talking and forgets the link.
  _suspended = true;
  _connected = false;
  _proven = false;
}

void SwarmNode::resumeFromUpload() {
  _suspended = false;
}
// ---------------------------------------------------------------------------
// Protocol
// ---------------------------------------------------------------------------

static String swarmArg(const String& args, const String& key) {
  int start = 0;
  while (start < (int)args.length()) {
    int comma = args.indexOf(',', start);
    String pair = comma < 0 ? args.substring(start) : args.substring(start, comma);
    int eq = pair.indexOf('=');
    if (eq > 0 && pair.substring(0, eq) == key)
      return pair.substring(eq + 1);
    if (comma < 0) break;
    start = comma + 1;
  }
  return "";
}

bool SwarmNode::ownerProve(const String& payload) {
  if (!_owned || !_challengeOut) return false;
  String tag = swarmArg(payload, "a");
  if (tag.length() != 16) {
    Serial.println(String(F("[SWARM] hello tag missing/short (")) +
                   tag.length() + F("), payload=") + payload);
    return false;
  }
  uint8_t got[8], addr[6];
  if (!fromHex(tag.c_str(), 16, got, 8)) {
    Serial.println(F("[SWARM] hello tag not hex"));
    return false;
  }
  if (!bleAddressPrinted(addr)) return false;
  uint8_t msg[19];
  memcpy(msg, "hello", 5);
  memcpy(msg + 5, _challenge, 8);
  memcpy(msg + 13, addr, 6);
  uint8_t h[32];
  hmacSha256(_ownerKey, 16, msg, sizeof(msg), nullptr, 0, h);
  uint8_t diff = 0;
  for (int i = 0; i < 8; i++) diff |= (uint8_t)(got[i] ^ h[i]);
  char sentHex[17], wantHex[17], macHex[13];
  toHex(got, 8, sentHex);
  toHex(h, 8, wantHex);
  toHex(addr, 6, macHex);
  Serial.println(String(F("[SWARM] tag got=")) + sentHex + F(" want=") +
                 wantHex + F(" mac=") + macHex +
                 (diff == 0 ? F(" MATCH") : F(" MISMATCH")));
  return diff == 0;
}

bool SwarmNode::handleHello(const String& payload) {
  if (_owned && !ownerProve(payload)) {
    // Fresh nonce on every hello: the app answers the challenge on every
    // new link and never remembers a board, so a stable nonce per link is
    // unnecessary. No reconnect grace needed either.
    esp_fill_random(_challenge, 8);
    _challengeOut = true;
    _proven = false;
    char c[17], line[80];
    toHex(_challenge, 8, c);
    snprintf(line, sizeof(line), "RSP:hello:ERROR:owned,o=%04x,c=%s",
             ownerId(), c);
    sendLineRaw(String(line));
    Serial.println(String(F("[SWARM] owned ")) + ownerInfo() +
                   F(", fresh challenge sent"));
    return false;
  }
  _challengeOut = false;
  _proven = true;
  _linkSilentSince = millis();
  _sendCursor = _ackedBefore;  // upload from oldest unacked
  if (sendLine("RSP:hello:OK"))
    Serial.println(F("[SWARM] hello ok, RSP sent"));
  else
    Serial.println(F("[SWARM] hello ok, RSP FAILED"));
  sendHeartbeat();
  return true;
}

void SwarmNode::handleLine(const String& line) {
  // Protocol trace: without this the owner-lock handshake is a guessing game.
  // Acks are skipped - they arrive per sighting and would drown everything.
  // Guarded by the TX free space: serial must never block the scan.
  if (!line.startsWith("CMD:ack") && Serial.availableForWrite() > 80)
    Serial.println(String(F("[SWARM] <")) + line);
  int c1 = line.indexOf(':');
  if (c1 <= 0) return;
  int c2 = line.indexOf(':', c1 + 1);
  if (c2 <= c1) return;
  String type = line.substring(0, c1);
  String sub = line.substring(c1 + 1, c2);
  String payload = line.substring(c2 + 1);

  if (type == "TIME" && sub == "SYNC") {
    // An owned board only takes the clock from a proved link, so a stranger
    // cannot hand us a time before authenticating.
    if (_owned && !_proven) return;
    int Y, Mo, D, h, mi, s;
    if (sscanf(payload.c_str(), "%d-%d-%dT%d:%d:%dZ", &Y, &Mo, &D, &h, &mi, &s) == 6) {
      _clockUnix = (uint32_t)(days_from_civil(Y, (unsigned)Mo, (unsigned)D) * 86400LL + h * 3600 + mi * 60 + s);
      _clockMs = millis();
      _clockSet = true;
    }
    return;  // TIME lines get no RSP and no heartbeat
  }

  if (type != "CMD") return;

  if (!_proven && sub != "hello" && sub != "ping" && sub != "stopscan") {
    // Pre-hello (and, while owned, until the tag proves the link): ack stays
    // silent, everything else is refused. Raw send: the refusal itself must
    // reach a link that is not proven yet.
    if (sub != "ack") sendLineRaw("RSP:" + sub + ":ERROR:owned");
    return;
  }

  if (sub == "ack") {
    uint32_t n = strtoul(swarmArg(payload, "n").c_str(), nullptr, 10);
    if (n > _ackedBefore) {
      while (_qCount > 0 && _queueBaseSeq < n) {
        _qHead = (uint16_t)((_qHead + 1) % SWARM_QUEUE_CAP);
        _qCount--;
        if (_qCount > 0) _queueBaseSeq = _queue[_qHead].seq;
      }
      // The phone answers "n=1000" on connect (I have nothing). Never claim
      // more than we ever handed out, or the send cursor jumps past records
      // that are not in the ring and we transmit empty rows.
      _ackedBefore = (n > _seqNext) ? _seqNext : n;
      _lastAckSeq = _ackedBefore;
      _ackProgressMs = millis();
      _lastProgressMs = millis();
      if (_sendCursor < _ackedBefore) _sendCursor = _ackedBefore;
    }
    return;  // acks: no RSP, no heartbeat
  }

  if (sub == "hello") {
    handleHello(payload);
    return;
  }

  if (sub == "ping") {
    sendLineRaw("RSP:ping:OK");
    if (_proven) sendHeartbeat();
    return;
  }

  if (sub == "stopscan") {
    // Accepted before the owner proof as well: stopping a scan is harmless and
    // refusing it here used to strand the app in a connect/retry loop.
    _runMask = 0;
    saveRun();
    Serial.println(F("[SWARM] stopscan"));
    sendLineRaw("RSP:stopscan:OK");
    sendStatus("STATUS:1:Ready");
    stopWardriveRemote();
    if (_proven) sendHeartbeat();
    return;
  }

  if (sub == "slot") {
    _node = (uint8_t)strtoul(swarmArg(payload, "n").c_str(), nullptr, 10);
    saveNode();
    // No advertisement rebuild any more: the advert is WardriveNode's and does
    // not carry the Swarm node name (the app reads it from this reply).
    Serial.println(String(F("[SWARM] slot node=")) + _node);
    sendLine("RSP:slot:OK");
    sendHeartbeat();
    return;
  }

  if (sub == "plan") {
    _plan = payload;
    if (_plan.length() > 512) _plan = _plan.substring(0, 512);
    savePlan();
    Serial.println(F("[SWARM] plan stored"));
    sendLine("RSP:plan:OK");
    sendHeartbeat();
    return;
  }

  if (sub == "run") {
    uint8_t m = (uint8_t)strtoul(swarmArg(payload, "m").c_str(), nullptr, 10);
    uint32_t s = strtoul(swarmArg(payload, "s").c_str(), nullptr, 10);
    // Idempotent: the app may re-send the same run in a tight loop (it did,
    // dozens of times in a row). Only an actual change touches the session,
    // the flash or the scan, otherwise the repeated restarts starve the
    // wardrive loop and nothing is ever captured.
    bool scanning = (wifi_scan_obj.currentScanMode == WIFI_SCAN_WAR_DRIVE);
    bool changed = (m != _runMask) || (s != _runSession) ||
                   (m != 0 && !scanning);
    if (changed) {
      _runMask = m;
      _runSession = s;
      saveRun();
      Serial.println(String(F("[SWARM] run m=")) + m + " s=" + s);
    }
    sendLine("RSP:run:OK");
    if (m == 0) {
      if (changed) {
        sendStatus("STATUS:1:Ready");
        stopWardriveRemote();
      }
    } else if (changed) {
      sendStatus("STATUS:2:Busy");
      startWardriveRemote();
    }
    // Rate limit the reply on unchanged repeats: the app retries in a tight
    // loop, and answering (plus a heartbeat) every time starves the scan.
    static uint32_t lastRunRsp = 0;
    if (changed || (uint32_t)(millis() - lastRunRsp) >= SWARM_REPEAT_RSP_MS) {
      lastRunRsp = millis();
      sendHeartbeat();
    }
    return;
  }

  if (sub == "own") {
    // First phone to link claims the board: 16-byte key from the app.
    String k = swarmArg(payload, "k");
    if (_owned || k.length() != 32 || !fromHex(k.c_str(), 32, _ownerKey, 16)) {
      sendLine("RSP:own:ERROR");
      sendHeartbeat();
      return;
    }
    _owned = true;
    _proven = true;
    _challengeOut = false;
    saveOwner();
    Serial.println(String(F("[SWARM] locked to owner ")) + ownerInfo());
    sendLine("RSP:own:OK");
    sendHeartbeat();
    return;
  }

  if (sub == "disown") {
    sendLine("RSP:disown:OK");
    bool was = _owned;
    _owned = false;
    _challengeOut = false;
    memset(_ownerKey, 0, 16);
    saveOwner();
    if (was) Serial.println(F("[SWARM] owner released by the app"));
    sendHeartbeat();
    return;
  }

  // App scan commands (no payload): wardrive = 2.4 GHz WiFi,
  // wardrive5g = 5 GHz WiFi, btwardrive = BLE only, wardriveall = all.
  // stopscan is handled earlier (it also works before the owner proof).
  if (sub == "wardrive" || sub == "wardrive5g" || sub == "btwardrive" ||
      sub == "wardriveall") {
    uint8_t m = 0;
    if (sub == "wardrive" || sub == "wardrive5g") m = 1;
    else if (sub == "btwardrive") m = 2;
    else if (sub == "wardriveall") m = 3;
    bool scanning = (wifi_scan_obj.currentScanMode == WIFI_SCAN_WAR_DRIVE);
    // Idempotent for the same reason as CMD:run: repeats must not restart the
    // scan or bump the session.
    bool changed = (m != _runMask) || (m != 0 && !scanning);
    if (changed) {
      _runSession++;
      _runMask = m;
      saveRun();
      Serial.println(String(F("[SWARM] ")) + sub + " session=" + _runSession);
    }
    sendLine("RSP:" + sub + ":OK");
    if (changed) {
      sendStatus("STATUS:2:Busy");
      startWardriveRemote();
    }
    static uint32_t lastStartRsp = 0;
    if (changed || (uint32_t)(millis() - lastStartRsp) >= SWARM_REPEAT_RSP_MS) {
      lastStartRsp = millis();
      sendHeartbeat();
    }
    return;
  }

  sendLine("RSP:" + sub + ":ERROR:unknown command");
  Serial.println(String(F("[SWARM] unknown cmd: ")) + sub + " args=" + payload);
  sendHeartbeat();
}

bool SwarmNode::sendLine(const String& line) {
  if (!_proven) return false;  // an unproven link only gets the hello challenge
  return sendLineRaw(line);
}

bool SwarmNode::sendLineRaw(const String& line) {
  if (!_connected || s_sink == nullptr) return false;
  String out = line + "\n";
  if (out.length() > 240) out = out.substring(0, 240);
  // Queue first, then push what the link takes. Lines may span chunks; the
  // phone joins them (same contract as the reference node).
  if (_outboxHead > 0) {  // compact before growing again
    _outbox = _outbox.substring(_outboxHead);
    _outboxHead = 0;
  }
  _outbox += out;
  if (_outbox.length() > SWARM_OUTBOX_MAX)
    _outbox = _outbox.substring(_outbox.length() - SWARM_OUTBOX_MAX);
  return flushOutbox();
}

bool SwarmNode::flushOutbox() {
  if (!_connected || s_sink == nullptr) return false;
  if (_outboxHead >= _outbox.length()) {
    _outbox = "";
    _outboxHead = 0;
    return true;
  }
  // The sink splits by the negotiated MTU and notifies the shared Response
  // characteristic; a fresh connect has an MTU of 23, so the challenge line
  // leaves as 20 byte pieces - exactly what the phone expects.
  size_t sent = s_sink((const uint8_t*)(_outbox.c_str() + _outboxHead),
                       _outbox.length() - _outboxHead);
  if (sent == 0) return false;   // link full: try again next tick, nothing lost
  _outboxHead = (uint16_t)(_outboxHead + sent);
  if (_outboxHead >= _outbox.length()) {
    _outbox = "";
    _outboxHead = 0;
    return true;
  }
  if (_outboxHead > 1024) {  // keep the buffer compact
    _outbox = _outbox.substring(_outboxHead);
    _outboxHead = 0;
  }
  return false;   // still queued
}
void SwarmNode::sendHeartbeat() {
  if (!_connected || !_proven) return;
  bool scanning = (wifi_scan_obj.currentScanMode == WIFI_SCAN_WAR_DRIVE);
  uint8_t f = 0;
  if (scanning) f += 1;
#ifdef HAS_DUAL_BAND
  f += 8;
#endif
  if (_clockSet) f += 32;
#ifdef HAS_GPS
  // Proposal extension: 128 = own GPS hardware present (module answers
  // on UART, onboard or soldered) — independent of fix.
  if (gps_obj.getGpsModuleStatus()) f += 128;
#endif
  // 64 = owner locked (spec flag). No flash spill (16) by design.
  if (_owned) f += 64;
  uint8_t h_n = 0;
  uint8_t h_ch[48];
  uint8_t h_dw[48];
  parsePlan(h_ch, h_dw, &h_n);
  uint8_t h_f = 0;
  int comma = _plan.indexOf(',');
  if (comma > 0) h_f = (uint8_t)strtoul(_plan.substring(2, comma).c_str(), nullptr, 10);
  uint16_t h = planHash(h_f, h_ch, h_dw, h_n);
  uint8_t m = scanning ? (_runMask ? _runMask : 3) : 0;
  // Why we are not scanning (additive field, phone build 29 ignores it):
  // 0 running, 1 idle, 2 phone wants a scan but the node stopped,
  // 3 no GPS fix, 4 geofence pause.
  uint8_t r = 0;
  if (!scanning) {
    r = 1;
    if (_runMask != 0) {
      r = 2;
      if (wifi_scan_obj.isGeofencePaused()) {
        r = 4;
      } else {
#ifdef HAS_GPS
        if (!gps_obj.getGpsModuleStatus() || !gps_obj.getFixStatus()) r = 3;
#endif
      }
    }
  }
  uint32_t t = _qCount > 0 ? _queueBaseSeq : _seqNext;
  // Field set aligned with the reference node so the app's node detail view
  // has what it expects: rg = region, up = uptime minutes, hp = free heap KB.
  // bv = battery millivolts (0 = no reading), tc = temperature C (-128 = no
  // sensor). v is omitted: the app reads it as a firmware build number and
  // v=2 triggers an "old firmware" warning.
  char rg = 'E';
  {
    String region = settings_obj.loadSetting<String>("Region");
    region.toUpperCase();
    if (region == "US" || region == "U") rg = 'U';
  }
  String beat = "DATA:BEAT:f=" + String(f) + ",h=" + String(h) + ",m=" + String(m) +
                ",r=" + String(r) + ",s=" + String(_runSession) + ",n=" + String(_node) +
                ",b=" + String(_qCount) + ",l=" + String(_lost) + ",q=" + String(_seqNext) +
                ",t=" + String(t) + ",rg=" + String(rg) +
                ",bv=0,tc=-128,up=" + String((uint32_t)(millis() / 60000UL)) +
                ",hp=" + String((uint32_t)(ESP.getFreeHeap() / 1024));
  sendLine(beat);
}

void SwarmNode::sendTimeRequest() {
  sendLine("TIME:REQUEST:");
}

void SwarmNode::sendStatus(const char* text) {
  sendLine(String(text));
}

void SwarmNode::pumpUpload(uint32_t now) {
  if (!_connected || !_proven || _qCount == 0) return;
  if (_sendCursor < _ackedBefore) _sendCursor = _ackedBefore;
  if (_sendCursor < _queueBaseSeq) _sendCursor = _queueBaseSeq;
  // One sighting at a time, but paced by the outbox: while the pending text
  // keeps growing the link has not caught up, so we wait. No timers involved.
  if ((uint16_t)(_outbox.length() - _outboxHead) > SWARM_OUTBOX_HIGH_WATER) return;
  flushOutbox();
  if ((uint16_t)(_outbox.length() - _outboxHead) > SWARM_OUTBOX_HIGH_WATER) return;
  if (_ackedBefore == _lastAckSeq && _qCount > 0 &&
      (uint32_t)(now - _ackStallSince) > SWARM_ACK_STALL_MS) {
    _sendCursor = _ackedBefore < _queueBaseSeq ? _queueBaseSeq : _ackedBefore;
    _ackStallSince = now;
    Serial.println(String(F("[SWARM] pump stalled, resend from ")) + _sendCursor +
                   F(" q=") + String(_qCount));
  }
  uint8_t sent = 0;
  while (sent < SWARM_PUMP_PER_TICK && _sendCursor < _seqNext) {
    if (_sendCursor < _queueBaseSeq) {
      _sendCursor = _queueBaseSeq;
      continue;
    }
    // Phantom seq (never queued, e.g. after the phone's "n=1000" reset):
    // skip forward to the oldest record we actually hold instead of reading a
    // stale ring slot and shipping an empty row.
    if ((uint32_t)(_sendCursor - _queueBaseSeq) >= _qCount) {
      _sendCursor = _queueBaseSeq + _qCount;
      continue;
    }
    // uint16_t: the queue holds 400 entries, a uint8_t index wraps at 256
    // and would resend records the phone already dropped.
    uint16_t idx = (uint16_t)((_qHead + (_sendCursor - _queueBaseSeq)) % SWARM_QUEUE_CAP);
    uint32_t t = sightingUnix(_queue[idx].capMs);
    if (t == 0) {  // clock not set: hold, keep queued
      if (_stallLogMs == 0 || (uint32_t)(now - _stallLogMs) > 5000) {
        _stallLogMs = now;
        Serial.println(F("[SWARM] pump: no clock, holding"));
      }
      break;
    }
    String line = sightingLine(_queue[idx], t);
    // sendLine() queues into the outbox and pushes what the link takes, so a
    // false return only means "more is pending", not a lost line.
    sendLine(line);
    if ((uint16_t)(_outbox.length() - _outboxHead) > SWARM_OUTBOX_HIGH_WATER) {
      // The phone is not draining fast enough. Wait and log the pressure.
      if (_stallLogMs == 0 || (uint32_t)(now - _stallLogMs) > 5000) {
        _stallLogMs = now;
        Serial.println(String(F("[SWARM] link saturated, outbox=")) +
                       String((uint16_t)(_outbox.length() - _outboxHead)) +
                       F(" q=") + String(_qCount));
      }
      break;
    }
    // First few outgoing lines and a sample later: shows the exact format on
    // the wire so it can be compared against the app's parser.
    if (_sentLines < 6) {
      _sentLines++;
      Serial.println(String(F("[SWARM] > ")) + line);
    } else if ((_sendCursor % 50) == 0) {
      Serial.println(String(F("[SWARM] > ")) + line);
    }
    _lastSendMs = now;
    _lastProgressMs = now;
    _sendCursor++;
    sent++;
  }
  // Backlog that does not move for a while: report the full pointer state.
  // Compared against the time of the last real progress (a send or an ack),
  // otherwise every burst looked like a stall.
  if (_qCount > 0 && (_ackedBefore < (_queueBaseSeq + _qCount) || _sendCursor < _seqNext) &&
      (uint32_t)(now - _lastProgressMs) > 5000) {
    Serial.println(String(F("[SWARM] no progress q=")) + String(_qCount) +
                   F(" cur=") + String(_sendCursor) + F(" next=") + String(_seqNext) +
                   F(" base=") + String(_queueBaseSeq) + F(" acked=") +
                   String(_ackedBefore) + F(" lastAck=") + String(_lastAckSeq) +
                   F(" clock=") + (_clockSet ? F("set") : F("unset")));
    _lastProgressMs = now;
  }
  if (_sendCursor >= _seqNext) _ackStallSince = now;
}

// ---------------------------------------------------------------------------
// Queue + sightings
// ---------------------------------------------------------------------------

void SwarmNode::parsePlan(uint8_t* ch, uint8_t* dwell, uint8_t* n) {
  *n = 0;
  if (_plan.length() == 0) return;
  int comma = _plan.indexOf(',');
  if (comma < 0) return;
  // entries look like "6.25" (channel 6, dwell 25 = 250 ms)
  int start = comma + 1;
  while (start < (int)_plan.length() && *n < 48) {
    int slash = _plan.indexOf('/', start);
    String entry = slash < 0 ? _plan.substring(start) : _plan.substring(start, slash);
    int dot = entry.indexOf('.');
    if (dot > 0) {
      int c = atoi(entry.substring(0, dot).c_str());
      int d = atoi(entry.substring(dot + 1).c_str());
      if (c > 0 && c < 240 && d >= 2 && d <= 255) {
        ch[*n] = (uint8_t)c;
        dwell[*n] = (uint8_t)d;
        (*n)++;
      }
    }
    if (slash < 0) break;
    start = slash + 1;
  }
}

uint32_t SwarmNode::sightingUnix(uint32_t capMs) {
  if (!_clockSet) return 0;
  return _clockUnix + (capMs - _clockMs) / 1000;
}

bool SwarmNode::dedupHit(Dedup* table, uint16_t n, const char* key,
                         uint32_t now, uint32_t windowMs) {
  static uint16_t rrAP = 0;
  static uint16_t rrBT = 0;
  for (uint16_t i = 0; i < n; i++) {
    if (table[i].key[0] != '\0' && strcmp(table[i].key, key) == 0) {
      if (now - table[i].ms < windowMs) return true;
      table[i].ms = now;
      return false;
    }
  }
  uint16_t slot = (table == _dedupAP) ? (rrAP++ % n) : (rrBT++ % n);
  strncpy(table[slot].key, key, sizeof(table[slot].key) - 1);
  table[slot].key[sizeof(table[slot].key) - 1] = '\0';
  table[slot].ms = now;
  return false;
}

void SwarmNode::queueSighting(const Sighting& s) {
  if (_qCount >= SWARM_QUEUE_CAP) {
    // Full: drop oldest, count it (heartbeat l).
    _qHead = (uint16_t)((_qHead + 1) % SWARM_QUEUE_CAP);
    _qCount--;
    // The oldest entry defines the base - see baseSeqFromQueue().
    if (_qCount > 0) _queueBaseSeq = _queue[_qHead].seq;
    _lost++;
  }
  uint16_t idx = (uint16_t)((_qHead + _qCount) % SWARM_QUEUE_CAP);
  _queue[idx] = s;
  // First entry sets the base. seqNext jumps ahead on boot (NVS reserve), so a
  // separate counter would not match where the records actually live.
  if (_qCount == 0) _queueBaseSeq = s.seq;
  _qCount++;
  // Only flag the work: reserveSeq() writes NVS, and queueSighting() runs in
  // the scan callback where SPI is busy with the SD card -> load fault.
  if (SWARM_SEQ_RESERVE && (_seqNext % SWARM_SEQ_RESERVE) == 0)
    _seqReserveDue = true;
}

String SwarmNode::sightingLine(const Sighting& s, uint32_t unixTime) {
  // On the wire the MAC goes out lowercase, exactly like the reference node
  // (snprintf "%02x:..."). Our SD/CSV keeps the uppercase form WiGLE and
  // Wardrift expect - the app silently dropped every sighting when we sent
  // uppercase here, the CSV is a different parser.
  String mac(s.id2);
  mac.toLowerCase();
  if (s.kind == 0) {
    return "DATA:AP:" + String(s.id1) + "," + mac + "," +
           String(s.ch) + "," + String(s.rssi) + ",[" + String(s.sec) +
           "],q=" + String(s.seq) + ",t=" + String(unixTime) +
           ",s=" + String(s.session);
  }
  return "DATA:BT:" + String(s.id1) + "," + mac + "," +
         String(s.rssi) + ",BLE,q=" + String(s.seq) + ",t=" +
         String(unixTime) + ",s=" + String(s.session);
}

void SwarmNode::reportAP(const String& ssid, const String& bssid,
                         uint8_t channel, int rssi, int authmode) {
  if (!isEnabled() || _runMask == 0) return;
  uint32_t now = millis();
  String mac = bssid;
  mac.toUpperCase();  // app drops lines with badly formed MACs; spec shows AA:BB:CC form
  if (dedupHit(_dedupAP, SWARM_DEDUP_AP, mac.c_str(), now, 300000)) return;
  Sighting s;
  s.seq = _seqNext++;
  s.capMs = now;
  s.kind = 0;
  strncpy(s.id1, swarmSanitize(ssid).c_str(), sizeof(s.id1) - 1);
  strncpy(s.id2, mac.c_str(), sizeof(s.id2) - 1);
  s.ch = channel;
  s.rssi = (rssi < -128) ? -128 : (int8_t)rssi;
  strncpy(s.sec, swarmSecurity(authmode).c_str(), sizeof(s.sec) - 1);
  s.session = _runSession;
  queueSighting(s);
}

void SwarmNode::reportBT(const String& name, const String& mac, int rssi) {
  if (!isEnabled() || _runMask == 0) return;
  uint32_t now = millis();
  String m = mac;
  m.toUpperCase();  // see reportAP: MAC form matters to the app
  if (dedupHit(_dedupBT, SWARM_DEDUP_BT, m.c_str(), now, 30000)) return;
  Sighting s;
  s.seq = _seqNext++;
  s.capMs = now;
  s.kind = 1;
  strncpy(s.id1, swarmSanitize(name).c_str(), sizeof(s.id1) - 1);
  strncpy(s.id2, m.c_str(), sizeof(s.id2) - 1);
  s.ch = 0;
  s.rssi = (rssi < -128) ? -128 : (int8_t)rssi;
  s.session = _runSession;
  queueSighting(s);
}

// ---------------------------------------------------------------------------
// Remote scan control (mirrors the manual SCAN/STOP UI paths)
// ---------------------------------------------------------------------------

void SwarmNode::stopWardriveRemote() {
  // WardriveNode owns scan start/stop (one owner means a link drop can stop
  // a phone-driven run too) - the hook also keeps its bookkeeping in step.
  if (s_scanStop) s_scanStop();
  else wifi_scan_obj.StartScan(WIFI_SCAN_OFF, TFT_RED);
  wifi_scan_obj.suppress_wardrive_stats = false;
#ifdef HAS_SCREEN
  menu_function_obj.show_home_during_scan = false;
  // PURE WARDRIVER: no clearScreen() and no "Wardriving stopped" splash.
  // Both blanked the home dashboard for a moment on every stop before the very
  // same screen was drawn again. changeMenu() repaints the home view directly.
  menu_function_obj.changeMenu(menu_function_obj.current_menu, true);
#endif
}

void SwarmNode::startWardriveRemote() {
  // No clearScreen()/drawStatusBar() here either: they flashed a blank screen
  // with a status bar for a frame before the home dashboard came back.
  // The hook runs WardriveNode::streamStart (GPS guard, WD:BEGIN, bookkeeping).
  if (s_scanStart) s_scanStart();
  else wifi_scan_obj.StartScan(WIFI_SCAN_WAR_DRIVE, TFT_BLUE);
}

// ---------------------------------------------------------------------------
// Main tick (called from loop())
// ---------------------------------------------------------------------------

void SwarmNode::main(uint32_t now) {
  // The caller passes a timestamp it took before its own (possibly long)
  // work; the wardrive loop can block for minutes waiting on the BLE scan
  // callback. Mixing that stale value with the millis() used by the BLE
  // callbacks underflows the age maths and drops a healthy link instantly.
  now = millis();
  if (!_begun) begin();
  if (_suspended || !isEnabled()) {
    // Upload running or the feature switched off: WardriveNode owns the stack
    // and handles both cases; this side simply stays quiet and is told about
    // the link through setLink().
    _connected = false;
    _proven = false;
    return;
  }

  // Flash high-water for the sighting sequence: NVS writes belong here, not in
  // the scan callback that raised the flag.
  if (_seqReserveDue) {
    _seqReserveDue = false;
    reserveSeq();
  }

  // Inbound lines from the ring buffer, rate limited: the app can flood us (it
  // re-sent the same CMD:run dozens of times), and handling every line in one
  // tick starves the wardrive loop in the same task, which looks like a hang.
  uint8_t lines = 0;
  while (lines < SWARM_MAX_LINES_PER_TICK) {
    // Collect up to the next newline.
    String line;
    bool have = false;
    while (_rxTail != _rxHead) {
      char c = _rxBuf[_rxTail];
      _rxTail = (uint16_t)((_rxTail + 1) % SWARM_RX_CAP);
      if (c == '\n') { have = line.length() > 0; break; }
      if (c != '\r') line += c;
      if (line.length() > 200) { have = line.length() > 0; break; }
    }
    if (!have) break;
    line.trim();
    lines++;
    if (line.length() > 0) handleLine(line);
  }

  // Drop unproven SWARM links (pre-hello only matters; proven links idle
  // silently when there is no backlog, by design). GATED on the dialect:
  // Wardrive Go and Biscuit never say hello, and killing them here showed up
  // as a 15 s disconnect on their side (0x216).
  if (_swarmDialect && _connected && !_proven &&
      (now - _linkSilentSince) > SWARM_UNPROVEN_DROP_MS) {
    Serial.println(String(F("[SWARM] dropping unproven link after ")) +
                   String((now - _linkSilentSince) / 1000) + F("s"));
    wardrive_node.disconnectLink();
    _connected = false;
    return;
  }

// Reboot resume: a run that was active before the reboot continues only when
  // the user opted in ("Reboot Resume Scan" setting). Default off keeps the
  // phone the sole authority for starting a scan.
  static bool bootResumed = false;
  if (!bootResumed) {
    bootResumed = true;
    if (settings_obj.loadSetting<bool>("Reboot Resume Scan") && _runMask != 0 &&
        wifi_scan_obj.currentScanMode == WIFI_SCAN_OFF) {
      Serial.println(String(F("[SWARM] reboot resume run m=")) + _runMask);
      startWardriveRemote();
    }
  }

  // Heartbeat every 3 s once proven.
  if (_connected && _proven && (now - _lastBeatMs) >= SWARM_BEAT_MS) {
    _lastBeatMs = now;
    sendHeartbeat();
    // Proposal extension: node GPS for the phone. Sent while our own fix
    // is valid; the app gates START on it (5 min phone fallback).
    bool fix = false;
#ifdef HAS_GPS
    fix = gps_obj.getGpsModuleStatus() && gps_obj.getFixStatus();
#endif
    if (fix != _lastFixReported) {
      _lastFixReported = fix;
      Serial.println(fix ? F("[SWARM] GPS fix ok") : F("[SWARM] GPS fix lost"));
    }
    if (fix && _clockSet) {
      String g = "DATA:GPS:" + gps_obj.getLat() + "," + gps_obj.getLon() +
                 "," + String(gps_obj.getAccuracy(), 1) + "," +
                 String(sightingUnix(now));
      sendLine(g);
    }
  }

  // Clock request until the phone sets it.
  if (_connected && !_clockSet && (now - _lastTimeReqMs) >= SWARM_TIMEREQ_MS) {
    _lastTimeReqMs = now;
    sendTimeRequest();
  }

  // Upload pump.
  pumpUpload(now);

  // The Status characteristic belongs to WardriveNode (it owns the GATT
  // objects); the JSON it writes carries status/battery plus the build, gps
  // and sats keys this protocol used to write here itself.
}