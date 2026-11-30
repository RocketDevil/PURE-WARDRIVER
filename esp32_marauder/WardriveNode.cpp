// PURE WARDRIVER WardriveESP node - the Wardrive Go link. See WardriveNode.h.
//
// Protocol reference: PROTOCOL.md + wardrive_bridge.c from RocketGod's
// WardriveESP package. This is the subset a Marauder-based board can serve:
// Wi-Fi wardrive streaming, GPS, and the terminal commands. Capabilities we
// do not implement are declared as 0 in WD:CAPS so Wardrive Go never offers
// them (OTA, Bluetooth mode, capture mode, USB session, LED ring, screen).

#include "WardriveNode.h"
#include "SwarmNode.h"      // sibling protocol on the same characteristics
#include "settings.h"
#include "WiFiScan.h"
#ifdef HAS_SCREEN
#include "MenuFunctions.h"
#include "Display.h"
#endif
#include <WiFi.h>
#include <esp_system.h>
#ifdef HAS_BT
#include <NimBLEDevice.h>
#endif

WardriveNode wardrive_node;
static WardriveNode* g_wd = nullptr;

// WardriveESP GATT (PROTOCOL.md "GATT"). RX and CTRL both carry commands,
// TX carries every output line framed.
static const char* WD_SVC_UUID  = "47686F73-7445-5350-4272-696467655376";
static const char* WD_RX_UUID   = "0147686F-7374-4553-5042-726964675852";
static const char* WD_TX_UUID   = "0247686F-7374-4553-5042-726964675854";
static const char* WD_CTRL_UUID = "0347686F-7374-4553-5042-72694C525443";

// Advertised device name. Wardrive Go looks for a "WardriveESP" prefix and
// historically also accepted a bare name without the "-XXXX" address suffix,
// so the short form is what fits: legacy advertising allows 31 bytes per PDU
// and a 16 character name next to a 128-bit UUID does not.
static const char* WD_ADV_NAME = "WardriveESP";

// The second link: Biscuit Manager scans for this service UUID and expects the
// local name "Biscuit" (Biscuit-Wiki, GATT Reference). Slot 1 of the rotating
// advertisement carries the UUID, slot 0 the WardriveESP one.
static const char* BISCUIT_SVC_UUID  = "4fafc201-1fb5-459e-8fcc-c5c9c331914b";
static const char* BISCUIT_ADV_NAME  = "Biscuit";
// The four characteristics the Biscuit-Wiki documents. Security (...26ac) is
// deliberately absent - the wiki says older firmware simply omits it.
static const char* BISCUIT_CMD_UUID  = "beb5483e-36e1-4688-b7f5-ea07361b26a8";
static const char* BISCUIT_RSP_UUID  = "beb5483e-36e1-4688-b7f5-ea07361b26a9";
static const char* BISCUIT_STA_UUID  = "beb5483e-36e1-4688-b7f5-ea07361b26aa";
static const char* BISCUIT_SET_UUID  = "beb5483e-36e1-4688-b7f5-ea07361b26ab";

// Message queue channels (which protocol a queued write belongs to).
static const uint8_t CH_WD = 0;
static const uint8_t CH_BISCUIT = 1;

#ifndef HAS_NIMBLE_2
// NimBLE 1.3.8 has no NimBLEDevice::setDeviceName() - it only names the
// device in init(). This is the host call init() itself makes.
extern "C" int ble_svc_gap_device_name_set(const char* name);
#endif

// The GAP device name is one per device but the two links expect different
// ones: Wardrive Go shows "WardriveESP-XXXX", the Biscuit-Wiki says the local
// name is the literal "Biscuit". Set it from the link that just attached and
// put it back when a link goes away.
static void setGapName(const char* name) {
#ifdef HAS_NIMBLE_2
  NimBLEDevice::setDeviceName(name);
#else
  ble_svc_gap_device_name_set(name);
#endif
}

#ifdef HAS_BT
static NimBLEServer* s_pServer = nullptr;
static NimBLECharacteristic* s_pRx = nullptr;
static NimBLECharacteristic* s_pTx = nullptr;
static NimBLECharacteristic* s_pCtrl = nullptr;
static NimBLECharacteristic* s_pBiscCmd = nullptr;
static NimBLECharacteristic* s_pBiscRsp = nullptr;
static NimBLECharacteristic* s_pBiscSta = nullptr;
static NimBLECharacteristic* s_pBiscSet = nullptr;

#ifdef HAS_NIMBLE_2
// Callbacks of the one BLE server the node runs.
class WdServerCB : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* pServer, NimBLEConnInfo& connInfo) override {
    // One phone at a time: refuse the newcomer instead of stacking links.
    if (g_wd && g_wd->isLinked()) {
      if (pServer != nullptr) pServer->disconnect(connInfo.getConnHandle());
      return;
    }
    if (g_wd) WardriveNode::onServerEvent(true, connInfo.getConnHandle());
    (void)pServer;
  }
  void onDisconnect(NimBLEServer* pServer, NimBLEConnInfo& connInfo, int reason) override {
    Serial.println(String(F("[CLUSTER] app disconnected 0x")) + String(reason, HEX));
    if (g_wd) WardriveNode::onServerEvent(false, connInfo.getConnHandle());
    (void)pServer;
  }
};

class WdChrCB : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* pChar, NimBLEConnInfo& connInfo) override {
    if (!g_wd) return;
    const NimBLEAttValue& v = pChar->getValue();
    // The queue needs to know which protocol this write belongs to: Biscuit
    // lines ("CMD:...") and WardriveESP frames share one queue.
    WardriveNode::onCommandWrite(v.data(), v.length(),
                                 (pChar == s_pBiscCmd) ? CH_BISCUIT : CH_WD);
    (void)connInfo;
  }
  void onSubscribe(NimBLECharacteristic* pChar, NimBLEConnInfo& connInfo,
                   uint16_t subValue) override {
    if (!g_wd) return;
    if (pChar == s_pBiscRsp) WardriveNode::onBiscSubscribe(subValue > 0);
    else WardriveNode::onSubscribe(subValue > 0);
    (void)connInfo;
  }
};
#else
// NimBLE 1.x (CP-ADV core 2.0.11): same roles, older signatures.
class WdServerCB : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* pServer, ble_gap_conn_desc* desc) override {
    if (desc == nullptr) return;
    if (g_wd && g_wd->isLinked()) {
      if (pServer != nullptr) pServer->disconnect(desc->conn_handle);
      return;
    }
    if (g_wd) WardriveNode::onServerEvent(true, desc->conn_handle);
    (void)pServer;
  }
  void onDisconnect(NimBLEServer* pServer, ble_gap_conn_desc* desc) override {
    uint16_t h = (desc != nullptr) ? desc->conn_handle : BLE_HS_CONN_HANDLE_NONE;
    Serial.println(F("[CLUSTER] app disconnected"));
    if (g_wd) WardriveNode::onServerEvent(false, h);
    (void)pServer;
  }
};

class WdChrCB : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* pChar) override {
    if (!g_wd) return;
    std::string v = pChar->getValue();
    WardriveNode::onCommandWrite((const uint8_t*)v.data(), v.length(),
                                 (pChar == s_pBiscCmd) ? CH_BISCUIT : CH_WD);
  }
  void onSubscribe(NimBLECharacteristic* pChar, ble_gap_conn_desc* desc,
                   uint16_t subValue) override {
    if (!g_wd) return;
    if (pChar == s_pBiscRsp) WardriveNode::onBiscSubscribe(subValue > 0);
    else WardriveNode::onSubscribe(subValue > 0);
    (void)desc;
  }
};
#endif   // HAS_NIMBLE_2 (the NimBLE 1.x variant sits above the #else)
#endif   // HAS_BT

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

// "v1.17.0" -> "1.17.0" (the protocol shows fw without the v)
static const char* wdFw() {
  static char buf[16];
  const char* v = MARAUDER_VERSION;
  snprintf(buf, sizeof(buf), "%s", (*v == 'v' || *v == 'V') ? v + 1 : v);
  return buf;
}

static const char* wdChip() {
  static char buf[16];
  String m = ESP.getChipModel();     // "ESP32-C5"
  m.replace("-", "");
  m.toLowerCase();
  snprintf(buf, sizeof(buf), "%s", m.c_str());
  return buf;
}

static const char* wdResetReason() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:   return "power_on";
    case ESP_RST_SW:        return "software";
    case ESP_RST_PANIC:     return "crash";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:       return "watchdog";
    case ESP_RST_BROWNOUT:  return "brownout";
    default:                return "other";
  }
}

// Auth token for WD:AP - the token names are the ones PROTOCOL.md lists
// (OPEN, WEP, WPA, WPA2, WPA3, WPA2_WPA3, UNKNOWN), deliberately not the
// wifi_auth_mode_t names the WiFi driver uses.
static const char* wdAuth(int authmode) {
  switch (authmode) {
    case WIFI_AUTH_OPEN:            return "OPEN";
    case WIFI_AUTH_WEP:             return "WEP";
    case WIFI_AUTH_WPA_PSK:         return "WPA";
    case WIFI_AUTH_WPA2_PSK:        return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK:    return "WPA2_WPA3";  // transitional counts as mixed
    case WIFI_AUTH_WPA2_ENTERPRISE: return "WPA2";
    case WIFI_AUTH_WPA3_PSK:        return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK:   return "WPA2_WPA3";
    default:                        return "UNKNOWN";
  }
}

// SSID bytes as lower-case hex (empty and hidden=1 for an empty SSID).
static String wdSsidHex(const String& ssid) {
  String out;
  out.reserve(ssid.length() * 2);
  for (unsigned i = 0; i < ssid.length(); i++) {
    uint8_t c = (uint8_t)ssid.charAt(i);
    if (c < 0x20 || c > 0x7e) return String("");   // not printable: treat as hidden
    if (c < 0x10) out += "0";
    out += String(c, HEX);
  }
  return out;
}

// Every channel the board may hop, for WD:CAPS and `ch`.
static String wdChannelList() {
  String out;
  for (uint8_t ch = 1; ch <= 14; ch++) { out += String(ch); out += ","; }
#ifdef HAS_DUAL_BAND
  static const uint8_t five[] = {36, 40, 44, 48, 52, 56, 60, 64,
                                 100, 104, 108, 112, 116, 120, 124, 128,
                                 132, 136, 140, 144,
                                 149, 153, 157, 161, 165};
  for (unsigned i = 0; i < sizeof(five); i++) { out += String(five[i]); out += ","; }
#endif
  if (out.length()) out.remove(out.length() - 1);
  return out;
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

const char* WardriveNode::serviceUuid() {
  return WD_SVC_UUID;
}

void WardriveNode::begin() {
  g_wd = this;
  _begun = true;
  // The Swarm link shares our service and our characteristics, but owns no
  // Bluetooth: it gets the byte sink for its outbox and the scan hooks, so
  // scan start/stop has exactly one owner (a link drop can stop a run).
  swarm_obj.begin();                       // NVS load only, no BLE
  SwarmNode::setSink(&WardriveNode::swarmSink);
  SwarmNode::setScanHooks(&WardriveNode::scanStartForPeer,
                          &WardriveNode::scanStopForPeer);
}

bool WardriveNode::isEnabled() {
  // "Cluster" is the only switch: it brings up this node's BLE service.
  return settings_obj.loadSetting<bool>("Cluster");
}

WardriveNode::LinkState WardriveNode::linkState() {
  if (!isEnabled()) return WD_OFF;
  if (_connected) return WD_LINKED;
  return WD_ADVERTISING;
}

// Serial console (`clusterstatus`). Two lines: who we are and what the link
// is doing. Read-only - it must never bring BLE up, so it uses the plain
// state flags instead of touching the stack.
void WardriveNode::printSerialStatus() {
  const char* st = "off";
  switch (linkState()) {
    case WD_ADVERTISING: st = "advertising"; break;
    case WD_LINKED:      st = _subscribed ? "linked" : "connected"; break;
    case WD_OFF:
    default:             st = "off"; break;
  }
  Serial.println(String("Cluster: ") + (isEnabled() ? "ON" : "OFF") +
                 "  Link: " + st +
                 "  Name: " + advName() +
                 "  Holder: " + (_holder.length() ? _holder : "-") +
                 "  Owner: " + swarm_obj.ownerInfo());
  Serial.println(String("Hosts: ") + _links +
                 "  Streaming: " + (_streaming ? "wifi" : "no") +
                 "  Sweeps: " + _sweeps +
                 "  APs last sweep: " + _apsLastSweep);
}

void WardriveNode::suspendForUpload() {
  if (!isEnabled()) return;
  _suspended = true;
  swarm_obj.suspendForUpload();   // stops talking, forgets the link
  teardownBle();
}

void WardriveNode::resumeFromUpload() {
  _suspended = false;
  swarm_obj.resumeFromUpload();
}

// ---------------------------------------------------------------------------
// BLE plumbing (written for the two NimBLE variants we ship: NimBLE-Arduino
// behind HAS_NIMBLE_2 and the older one without it)
// ---------------------------------------------------------------------------

String WardriveNode::advName() {
#ifdef HAS_BT
  // Never ask for the address before the host exists: getAddress() takes the
  // host mutex, which nimble_port_init() has not created yet - that deref of
  // NULL+0x44 is the boot loop the first test build hit.
  // NimBLE 2.x calls it isInitialized(), 1.3.8 (CP-ADV) getInitialized().
#ifdef HAS_NIMBLE_2
  if (!NimBLEDevice::isInitialized()) return WD_ADV_NAME;
#else
  if (!NimBLEDevice::getInitialized()) return WD_ADV_NAME;
#endif
  String addr = String(NimBLEDevice::getAddress().toString().c_str());
  addr.toUpperCase();
  // last two octets of "aa:bb:cc:dd:ee:ff" -> "EEFF"
  String tail = (addr.length() >= 5) ? addr.substring(addr.length() - 5) : addr;
  tail.replace(":", "");
  return String(WD_ADV_NAME) + "-" + tail;
#else
  return WD_ADV_NAME;
#endif
}

bool WardriveNode::ensureBle() {
#ifdef HAS_BT
  if (!isEnabled() || _suspended) {
    teardownBle();
    return false;
  }
  // Bring the stack up if nobody has yet. A literal on purpose: advName()
  // needs the device address and the address needs a host - see advName().
#ifdef HAS_NIMBLE_2
  if (!NimBLEDevice::isInitialized()) {
    // Stack was torn down (upload suspend, scan shutdown): the old server
    // object belongs to a dead host - drop the handles and rebuild below.
    s_pServer = nullptr;
    s_pRx = nullptr;
    s_pTx = nullptr;
    s_pCtrl = nullptr;
    _bleUp = false;
    _svcUp = false;
    _connected = false;
    _subscribed = false;
    if (!NimBLEDevice::init(WD_ADV_NAME)) return false;
  }
#else
  NimBLEDevice::init(WD_ADV_NAME);
#endif
  // ONE server: reuse one that already exists (the stack may have created
  // it), otherwise create it. Whoever creates it installs its callbacks.
  if (s_pServer == nullptr || NimBLEDevice::getServer() != s_pServer) {
    s_pServer = NimBLEDevice::getServer();
    if (s_pServer == nullptr) {
      s_pServer = NimBLEDevice::createServer();
      if (s_pServer == nullptr) return false;
      static WdServerCB serverCB;
      s_pServer->setCallbacks(&serverCB);
      s_pServer->advertiseOnDisconnect(true);
    }
    // A fresh server: our services have to be registered on it again.
    _svcUp = false;
    s_pRx = nullptr;
    s_pTx = nullptr;
    s_pCtrl = nullptr;
    s_pBiscCmd = nullptr;
    s_pBiscRsp = nullptr;
    s_pBiscSta = nullptr;
    s_pBiscSet = nullptr;
  }
  if (_bleUp && _svcUp && s_pRx != nullptr && s_pBiscCmd != nullptr) return true;

  NimBLEDevice::setMTU(247);
  NimBLEService* pSvc = s_pServer->createService(WD_SVC_UUID);
  if (pSvc == nullptr) return false;
  s_pRx = pSvc->createCharacteristic(WD_RX_UUID,
                                     NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR
#ifdef HAS_NIMBLE_2
                                     , 512
#endif
                                     );
  s_pCtrl = pSvc->createCharacteristic(WD_CTRL_UUID,
                                       NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR
#ifdef HAS_NIMBLE_2
                                       , 512
#endif
                                       );
  s_pTx = pSvc->createCharacteristic(WD_TX_UUID, NIMBLE_PROPERTY::NOTIFY);
  if (s_pRx == nullptr || s_pTx == nullptr || s_pCtrl == nullptr) return false;
  static WdChrCB chrCB;
  s_pRx->setCallbacks(&chrCB);
  s_pCtrl->setCallbacks(&chrCB);
  // TX carries the subscription event (onSubscribe): without callbacks here
  // the node never learns the app started listening, sends no WD:CAPS, and
  // the app drops the link after its timeout - which is exactly the
  // connect/disconnect loop Wardrive Go showed in the serial log.
  s_pTx->setCallbacks(&chrCB);
  pSvc->start();

  // --- Biscuit link: a SECOND service on the same server ------------------
  // One class owns the stack, one ensureBle() starts it - the second link
  // only adds characteristics, it can never fight over init/teardown (which
  // is what the old two-node setup did).
  NimBLEService* pBis = s_pServer->createService(BISCUIT_SVC_UUID);
  if (pBis == nullptr) return false;
  s_pBiscCmd = pBis->createCharacteristic(BISCUIT_CMD_UUID,
                                         NIMBLE_PROPERTY::WRITE |
                                         NIMBLE_PROPERTY::WRITE_NR
#ifdef HAS_NIMBLE_2
                                         , 256
#endif
                                         );
  s_pBiscRsp = pBis->createCharacteristic(BISCUIT_RSP_UUID,
                                          NIMBLE_PROPERTY::NOTIFY);
  s_pBiscSta = pBis->createCharacteristic(BISCUIT_STA_UUID,
                                          NIMBLE_PROPERTY::READ);
  s_pBiscSet = pBis->createCharacteristic(BISCUIT_SET_UUID,
                                          NIMBLE_PROPERTY::READ |
                                          NIMBLE_PROPERTY::WRITE |
                                          NIMBLE_PROPERTY::NOTIFY);
  if (s_pBiscCmd == nullptr || s_pBiscRsp == nullptr ||
      s_pBiscSta == nullptr || s_pBiscSet == nullptr) return false;
  // Command (write) and Response (subscribe) need the dispatcher; Status and
  // Settings answer reads with their stored value and accept writes silently
  // - the MVP does not persist anything, the wiki allows a minimal JSON.
  s_pBiscCmd->setCallbacks(&chrCB);
  s_pBiscRsp->setCallbacks(&chrCB);
  {
    String j = biscStatusJson();
    s_pBiscSta->setValue(std::string(j.c_str()));
    s_pBiscSet->setValue(std::string("{}"));
  }
  pBis->start();

  // --- Device Information Service (0x180A) ---------------------------------
  // Biscuit Manager reads the firmware revision from here for its dashboard:
  // without it the app logs firmware_wroom/firmware_c5 as EMPTY and retries
  // the connection (its own log shows connect_reason=ActiveRetry). The wiki
  // names the strings the app expects, and on single-chip boards 2A28 does
  // not exist - only 2A26.
  NimBLEService* pDis = s_pServer->createService(NimBLEUUID((uint16_t)0x180A));
  if (pDis != nullptr) {
    NimBLECharacteristic* mfr = pDis->createCharacteristic(
        NimBLEUUID((uint16_t)0x2A29), NIMBLE_PROPERTY::READ);
    NimBLECharacteristic* mod = pDis->createCharacteristic(
        NimBLEUUID((uint16_t)0x2A24), NIMBLE_PROPERTY::READ);
    NimBLECharacteristic* fw = pDis->createCharacteristic(
        NimBLEUUID((uint16_t)0x2A26), NIMBLE_PROPERTY::READ);
    if (mfr != nullptr && mod != nullptr && fw != nullptr) {
      mfr->setValue(std::string("Biscuit Shop"));   // 2A29 Manufacturer
      mod->setValue(std::string("Biscuit DIY"));    // 2A24 Model
      fw->setValue(std::string(MARAUDER_VERSION));  // 2A26 -> "v1.17.0"
      pDis->start();
    }
  }

  _svcUp = true;
  _bleUp = true;
  _connected = false;
  _subscribed = false;
  _biscSubscribed = false;
  _biscSession = false;
  Serial.println(String(F("[WD] service up, advertising ")) + advName());
  startAdvertising();
  return true;
#else
  return false;
#endif
}

void WardriveNode::teardownBle() {
#ifdef HAS_BT
  // Called from main() on every pass while the node is not the selected mode
  // - the guard keeps us from touching a stack that was never started (an
  // unguarded adv->stop() asserts on NimBLE 1.x and reboots the board).
  if (!_bleUp) return;
  if (s_pServer != nullptr && _connected) s_pServer->disconnect(_connHandle);
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  if (adv != nullptr && adv->isAdvertising()) adv->stop();
  _connected = false;
  _subscribed = false;
  _headerSent = false;
  _biscSubscribed = false;
  _biscSession = false;
  _timeSynced = false;
  _bleUp = false;
#endif
}

// Advertisement layout. Legacy advertising allows 31 bytes per PDU and a
// single 128-bit service UUID already costs 18 of them:
//
//   slot 0  advertisement : Flags(3) + WardriveESP UUID(18)    = 21 / 31
//           scan response : name "WardriveESP-XXXX" (18)       = 18 / 31
//   slot 1  advertisement : Flags(3) + Biscuit UUID(18)        = 21 / 31
//           scan response : name "Biscuit" (9)                 =  9 / 31
//
// Two UUIDs never fit in one PDU, so the slots rotate while nobody is linked
// (see rotateAdvertisement()). Android and iOS merge advertisement and scan
// response into one record, so both apps see their service UUID plus the name
// they expect - just not in the same advertising event.
void WardriveNode::buildAdvertisement() {
#ifdef HAS_BT
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  if (adv == nullptr) return;

  const bool biscuit = (_advSlot == 1);

  NimBLEAdvertisementData ad;
  // 0x06 = LE General Discoverable | BR/EDR not supported (the NimBLE names
  // for these live in ble_hs_adv.h, which our translation unit does not pull
  // in - the value is what goes on the air either way).
  ad.setFlags(0x06);
#ifdef HAS_NIMBLE_2
  ad.addServiceUUID(biscuit ? BISCUIT_SVC_UUID : WD_SVC_UUID);
#else
  // NimBLE 1.3.8 (CP-ADV): the data class has no addServiceUUID(), it takes
  // the UUID through setCompleteServices() - same AD type on the air.
  ad.setCompleteServices(NimBLEUUID(biscuit ? BISCUIT_SVC_UUID : WD_SVC_UUID));
#endif

  NimBLEAdvertisementData sr;
  const String name = biscuit ? String(BISCUIT_ADV_NAME) : advName();
  sr.setName(std::string(name.c_str()));

  // Both setters push straight into the controller (ble_gap_adv_set_data) and
  // need a synced host. A failed attempt is retried from main() about once a
  // second - one early call that lost the race would otherwise leave the node
  // invisible for good. While advertising the same call swaps the payload live.
#ifdef HAS_NIMBLE_2
  if (!adv->setAdvertisementData(ad)) return;
  if (!adv->setScanResponseData(sr)) return;
#else
  // 1.3.8 returns void, so there is nothing to test - main() keeps retrying
  // the whole start while the advertisement is down.
  adv->setAdvertisementData(ad);
  adv->setScanResponseData(sr);
#endif
#endif
}

void WardriveNode::startAdvertising() {
#ifdef HAS_BT
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  if (adv == nullptr) return;
  if (adv->isAdvertising()) adv->stop();
  buildAdvertisement();
#ifdef HAS_NIMBLE_2
  adv->setConnectableMode(BLE_GAP_CONN_MODE_UND);
  adv->setDiscoverableMode(BLE_GAP_DISC_MODE_GEN);
#endif
  adv->start();
#endif
}

// main(): flip the slot about every 1.28 s while nobody is linked, so both
// service UUIDs stay visible. No stop/start - the payload is swapped live.
void WardriveNode::rotateAdvertisement(uint32_t now) {
#ifdef HAS_BT
  if (_connected || _suspended) return;
  if ((now - _lastRotateMs) < WD_ADV_ROTATE_MS) return;
  _lastRotateMs = now;
  _advSlot ^= 1;
  buildAdvertisement();
#endif
}

void WardriveNode::restartAdvertising() {
  startAdvertising();
}

// ---------------------------------------------------------------------------
// Callbacks (NimBLE host task - no String, no Serial, no BLE calls)
// ---------------------------------------------------------------------------

void WardriveNode::onServerEvent(bool connected, uint16_t connHandle) {
  if (g_wd == nullptr) return;
  if (connected) {
    g_wd->_connHandle = connHandle;
    g_wd->_linkNote = 1;
  } else {
    g_wd->_linkNote = 2;
  }
}

void WardriveNode::onSubscribe(bool subscribed) {
  if (g_wd == nullptr) return;
  g_wd->_subNote = subscribed ? 1 : 2;
}

void WardriveNode::onBiscSubscribe(bool subscribed) {
  // Biscuit Response characteristic (CCCD). Everything it does - TIME:REQUEST,
  // the Ready status, DATA: lines - happens in main(), never in this task.
  if (g_wd == nullptr) return;
  g_wd->_biscSubNote = subscribed ? 1 : 2;
}

void WardriveNode::onCommandWrite(const uint8_t* data, size_t len,
                                  uint8_t channel) {
  if (g_wd == nullptr || data == nullptr || len == 0) return;
  // _msgLen is a byte, so 256 would wrap to 0 - keep one byte for the end.
  if (len > WD_MSG_CAP - 1) len = WD_MSG_CAP - 1;
  // One ATT write is one message: a command line or one whole frame. The
  // consumer is the loop task, so only the head index is written here.
  uint8_t head = g_wd->_msgHead;
  uint8_t next = (uint8_t)((head + 1) % WD_MSGQ);
  if (next == g_wd->_msgTail) return;   // queue full: drop, the app retries
  memcpy(g_wd->_msgQ[head], data, len);
  g_wd->_msgLen[head] = (uint8_t)len;
  g_wd->_msgCh[head] = channel;
  g_wd->_msgHead = next;
}

// ---------------------------------------------------------------------------
// Inbound
// ---------------------------------------------------------------------------

void WardriveNode::drainMessages() {
  uint8_t guard = 0;
  while (_msgTail != _msgHead && guard++ < WD_MSGQ) {
    uint8_t tail = _msgTail;
    execMessage(_msgQ[tail], _msgLen[tail], _msgCh[tail]);
    _msgTail = (uint8_t)((tail + 1) % WD_MSGQ);
  }
}

void WardriveNode::execMessage(const char* msg, size_t len, uint8_t channel) {
  if (len == 0) return;
  // The shared line protocol: Swarm and Biscuit use the same characteristics
  // and the same "TYPE:SUB:PAYLOAD" grammar. biscCommand() splits the write
  // into lines and dispatchLine() picks the dialect - one connection speaks
  // one of them, so a client never receives the other's replies.
  if (channel == CH_BISCUIT) {
    biscCommand(msg, len);
    return;
  }
  // Frame: magic, magic, version, type ... (PROTOCOL.md "Frames"). Unframed
  // text written to RX or CTRL is accepted as a command too.
  if (len >= FR_HEADER && (uint8_t)msg[0] == FR_MAGIC_0 &&
      (uint8_t)msg[1] == FR_MAGIC_1) {
    uint8_t type = (uint8_t)msg[3];
    uint16_t plen = (uint16_t)((uint8_t)msg[10] | ((uint8_t)msg[11] << 8));
    if (FR_HEADER + (size_t)plen > len) return;
    if (type != FR_CMD) return;          // only commands carry a payload
    _replyId = (uint32_t)(uint8_t)msg[6] | ((uint32_t)(uint8_t)msg[7] << 8) |
               ((uint32_t)(uint8_t)msg[8] << 16) | ((uint32_t)(uint8_t)msg[9] << 24);
    sendAck();
    runCommand(msg + FR_HEADER, plen);
    _replyId = 0;
    return;
  }
  // Plain text command.
  _replyId = 0;
  runCommand(msg, len);
}

void WardriveNode::runCommand(const char* text, size_t len) {
  char buf[WD_MSG_CAP + 1];
  size_t n = (len < sizeof(buf) - 1) ? len : sizeof(buf) - 1;
  memcpy(buf, text, n);
  buf[n] = '\0';

  char* p = buf;
  while (*p == ' ') p++;
  size_t plen = strlen(p);
  while (plen && (p[plen - 1] == ' ' || p[plen - 1] == '\r' || p[plen - 1] == '\n'))
    p[--plen] = '\0';
  if (!*p) return;

  ensureHeader();

  char word[16];
  size_t wlen = strcspn(p, " ");
  if (wlen >= sizeof(word)) wlen = sizeof(word) - 1;
  memcpy(word, p, wlen);
  word[wlen] = '\0';
  const char* rest = p + strcspn(p, " ");
  while (*rest == ' ') rest++;

  if (strcmp(word, "help") == 0)          cmdHelp();
  else if (strcmp(word, "info") == 0)     cmdInfo();
  else if (strcmp(word, "status") == 0)   cmdStatus();
  else if (strcmp(word, "caps") == 0)     sendCaps();
  else if (strcmp(word, "ch") == 0)       cmdChannels(rest);
  else if (strcmp(word, "link") == 0)     cmdLink();
  else if (strcmp(word, "drop") == 0) {
    sendLine("disconnecting the phone - the board advertises again right after");
#ifdef HAS_BT
    if (_bleUp && s_pServer != nullptr) s_pServer->disconnect(_connHandle);
#endif
  }
  else if (strcmp(word, "reboot") == 0) {
    sendLine("rebooting");
    _rebootAt = millis() + 500;      // let the line leave first
  }
  else if (strcmp(word, "start") == 0)    streamStart();
  else if (strcmp(word, "stop") == 0)     streamStop();
  else if (strcmp(word, "wdstream") == 0) {
    if (strstr(rest, "stop")) { streamStop(); return; }
    if (strstr(rest, "-bt") || strstr(rest, "-promisc") || strstr(rest, "-cap")) {
      sendLine("WD:ERR reason=unsupported_mode");   // bt=0 cap=0 in WD:CAPS
      return;
    }
    const char* ch_arg = strstr(rest, "-ch ");
    if (ch_arg) {
      _chanPlan = String(ch_arg + 4);
      _chanPlan.trim();
      int sp = _chanPlan.indexOf(' ');
      if (sp > 0) _chanPlan = _chanPlan.substring(0, sp);
      if (_chanPlan.length()) sendPlan();
    }
    if (strstr(rest, "-wifi")) { /* our only mode */ }
    streamStart();
  }
  else if (strcmp(word, "bt") == 0 || strcmp(word, "cap") == 0)
    sendLine("WD:ERR reason=unsupported_mode");
  else if (strcmp(word, "iam") == 0) {
    // "iam a|i <nickname>": who holds this link. Silent, no reply.
    if ((rest[0] == 'a' || rest[0] == 'i') && rest[1] == ' ') {
      _holder = String(rest + 2);
      _holder.trim();
      if (_holder.length() > 18) _holder = _holder.substring(0, 18);
    }
  }
  else if (strcmp(word, "hb") == 0 || strcmp(word, "client") == 0) {
    // Sent by app builds since 2026-10-22 - ignore quietly (reference does).
  }
  else {
    sendLine(String("unknown command '") + word + "'");
    cmdHelp();
  }
}

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------

void WardriveNode::cmdHelp() {
  sendLine(String("WardriveESP ") + wdFw() + " commands:");
  sendLine("  info          firmware, chip, memory, uptime");
  sendLine("  status        scanning, sweeps, channels");
  sendLine("  link          what it's connected to");
  sendLine("  drop          disconnect the phone so another one can link");
  sendLine("  ch            show channels  -  ch 1,6,11  -  ch all");
  sendLine("  start | stop  resume or pause scanning");
  sendLine("  wdstream start -wifi [-ch 1,6,11]  |  wdstream stop");
  sendLine("  caps          the capability line");
  sendLine("  reboot        restart the board");
}

void WardriveNode::cmdInfo() {
  sendLine(String("WardriveESP ") + wdFw() + "  -  " + wdChip() + "  -  " + advName());
  sendLine(String("Wi-Fi MAC ") + WiFi.macAddress());
  uint32_t up = millis() / 1000;
  sendLine(String("uptime ") + (up / 3600) + "h " + ((up / 60) % 60) + "m " +
           (up % 60) + "s");
  sendLine(String("memory ") + (ESP.getFreeHeap() / 1024) + " KB free (low " +
           (ESP.getMinFreeHeap() / 1024) + " KB)  -  flash " +
           (ESP.getFlashChipSize() / (1024 * 1024)) + " MB");
  sendLine(String("bands ") +
#ifdef HAS_DUAL_BAND
           "2.4 + 5 GHz"
#else
           "2.4 GHz"
#endif
           + "  -  " + wdChannelList().length() + " channels listed");
  sendLine(String("WD:BOOT fw=") + wdFw() + " slot=0 image=confirmed reset=" +
           wdResetReason() + " boots=1 prev_fw=none prev_stage=ready rolled_back=none");
}

void WardriveNode::cmdStatus() {
  const bool running = (wifi_scan_obj.currentScanMode == WIFI_SCAN_WAR_DRIVE);
  sendLine(String("mode Wi-Fi  -  scanning ") + (running ? "on" : "off") +
           "  -  " + _sweeps + " sweeps  -  " + _apsLastSweep + " APs last sweep");
  sendLine(String("channels ") + (_chanPlan.length() ? _chanPlan : wdChannelList()));
  sendLine(String("BLE MTU ") + peerMtu() + "  -  USB off");
}

void WardriveNode::cmdChannels(const char* arg) {
  String supported = wdChannelList();
  if (!*arg) {
    sendLine(String("supported ") + supported);
    sendLine(String("scanning  ") + (_chanPlan.length() ? _chanPlan : supported));
    return;
  }
  if (strcmp(arg, "all") == 0) {
    _chanPlan = "";
    sendPlan();
    sendLine("scanning all supported channels");
    return;
  }
  String want = String(arg);
  want.trim();
  // Every requested channel must be one the board can tune.
  bool any = false;
  int start = 0;
  while (start <= (int)want.length()) {
    int comma = want.indexOf(',', start);
    String tok = (comma < 0) ? want.substring(start) : want.substring(start, comma);
    tok.trim();
    if (tok.length()) {
      bool ok = false;
      int c = tok.toInt();
      if (c >= 1 && c <= 14) ok = true;
#ifdef HAS_DUAL_BAND
      if (c >= 36 && c <= 165) ok = true;
#endif
      if (!ok) { any = false; break; }
      any = true;
    }
    if (comma < 0) break;
    start = comma + 1;
  }
  if (!any) {
    sendLine("none of those channels are supported");
    sendLine(String("supported ") + supported);
    return;
  }
  _chanPlan = want;
  sendPlan();
  sendLine("ok - the app re-splits channels when a board links or drops");
}

void WardriveNode::cmdLink() {
  if (!_connected) {
    sendLine(String("Bluetooth: not connected  -  advertising as ") + advName());
  } else {
    uint32_t up = (millis() - _connectedSince) / 1000;
    sendLine(String("Bluetooth: connected  -  for ") + (up / 3600) + "h " +
             ((up / 60) % 60) + "m " + (up % 60) + "s");
    sendLine(String("  held by ") + (_holder.length() ? _holder : "an app that didn't say"));
    sendLine(String("  MTU ") + peerMtu() +
             "  -  stream " + (_subscribed ? "on" : "off"));
  }
  sendLine(String("  links since boot ") + _links);
}

// ---------------------------------------------------------------------------
// Output
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Biscuit link - "TYPE:SUBTYPE:PAYLOAD\n" text, no framing at all
// (Biscuit-Wiki: GATT Reference, Commands Reference, Wardrive Integration)
// ---------------------------------------------------------------------------

// One ATT write can carry several lines and the protocol is line oriented,
// so split first and dispatch every line on its own.
void WardriveNode::biscCommand(const char* text, size_t len) {
  if (text == nullptr || len == 0) return;
  const char* p = text;
  const char* stop = text + len;
  while (p < stop) {
    const void* nl = memchr(p, '\n', (size_t)(stop - p));
    const char* lineEnd = nl ? (const char*)nl : stop;
    while (lineEnd > p && (lineEnd[-1] == '\r' || lineEnd[-1] == ' '))
      lineEnd--;
    if (lineEnd > p) dispatchLine(p, (size_t)(lineEnd - p));
    p = nl ? ((const char*)nl + 1) : stop;
  }
}

// Sub-commands the Swarm dialect owns. The Swarm app always starts with
// `hello`, and not one of these exists in the Biscuit vocabulary - so seeing
// one decides the whole connection (reset on disconnect). Until then the
// Biscuit parser answers, which keeps each client from receiving the other
// dialect's replies: Swarm would refuse everything with RSP:<cmd>:ERROR:owned
// before its hello, and we would answer hello with ERROR:unsupported.
static bool swarmOwnsCmd(const char* sub) {
  static const char* k[] = {"hello", "ping", "ack", "slot",
                            "plan",  "run",  "own", "disown"};
  for (uint8_t i = 0; i < sizeof(k) / sizeof(k[0]); i++)
    if (strcmp(sub, k[i]) == 0) return true;
  return false;
}

void WardriveNode::dispatchLine(const char* line, size_t len) {
  char buf[WD_MSG_CAP + 1];
  size_t n = (len < sizeof(buf) - 1) ? len : sizeof(buf) - 1;
  memcpy(buf, line, n);
  buf[n] = '\0';

  if (strncmp(buf, "CMD:", 4) == 0) {
    const char* c = buf + 4;
    const char* colon = strchr(c, ':');
    size_t sl = colon ? (size_t)(colon - c) : strlen(c);
    if (sl > 23) sl = 23;
    char sub[24] = {0};
    memcpy(sub, c, sl);
    // Debug: what the client actually sends (the protocol itself has no echo).
    // A client that repeats itself (the Biscuit app sends wardriveall in a
    // retry loop) is marked, so eight lines do not look like eight commands.
    uint32_t t = millis();
    bool repeat = (_lastCmd == sub && (t - _lastCmdMs) < 3000);
    _lastCmd = sub;
    _lastCmdMs = t;
    Serial.println(String(F("[WD] cmd: ")) + sub + (repeat ? F(" (repeat)") : F("")));
    if (swarmOwnsCmd(sub)) {
      _swarmLink = true;
      // SwarmNode needs to know: only a Swarm link may be dropped for staying
      // unproven - Wardrive Go and Biscuit never send a hello (see setSwarmDialect).
      swarm_obj.setSwarmDialect(true);
    }
  }

  if (_swarmLink) {
    // Swarm owns this connection: its ring re-assembles lines itself, so it
    // wants the raw text including the terminating newline.
    if (len < WD_MSG_CAP - 1) {
      char out[WD_MSG_CAP];
      memcpy(out, line, len);
      out[len] = '\n';
      swarm_obj.ingest((const uint8_t*)out, len + 1);
    } else {
      swarm_obj.ingest((const uint8_t*)line, len);
    }
    return;
  }
  biscLine(buf, n);
}

void WardriveNode::biscLine(const char* line, size_t len) {
  char buf[WD_MSG_CAP + 1];
  size_t n = (len < sizeof(buf) - 1) ? len : sizeof(buf) - 1;
  memcpy(buf, line, n);
  buf[n] = '\0';

  // The app answers our TIME:REQUEST: with "TIME:SYNC:<ISO8601>". We do not
  // use the time, but the app retries every five seconds until it is seen, so
  // acknowledge it (the wiki allows a client to skip time sync entirely).
  if (strncmp(buf, "TIME:SYNC:", 10) == 0) {
    _timeSynced = true;
    return;
  }

  // Everything else must be "CMD:<command>:[params]".
  if (strncmp(buf, "CMD:", 4) != 0) return;      // unknown type: drop
  const char* c = buf + 4;
  const char* colon = strchr(c, ':');
  String cmd = colon ? String(c).substring(0, (int)(colon - c)) : String(c);
  cmd.trim();
  if (!cmd.length()) return;
  // (the "[WD] cmd: ..." trace lives in dispatchLine - it also runs for lines
  // that belong to the Swarm dialect, which this parser never sees.)

  // Universal stop - every long running operation ends here.
  if (cmd == "stopscan") {
    sendBiscLine("RSP:stopscan:OK");
    if (_biscSession || _streaming) streamStop();
    _biscSession = false;
    _biscBand = 0;
    _biscBt = false;
    sendBiscLine("STATUS:1:Ready");
    biscStatusUpdate();
    return;
  }

  // The wardriving family - the only thing this firmware can honestly do.
  // Per the wiki (Wardrive Integration, "Single-radio variants") the stream
  // content differs per command: wardriveall interleaves Wi-Fi and Bluetooth
  // on one stream, wardrive/wardrive5g/scanap are Wi-Fi only, and btwardrive
  // carries BT records only. The scan underneath is always the one war-drive
  // pass Marauder runs (executeWarDrive(), both radios); these flags decide
  // which record types reach the app.
  if (cmd == "wardriveall" || cmd == "wardrive" || cmd == "wardrive5g" ||
      cmd == "scanap" || cmd == "btwardrive") {
    if (!streamStart()) {
      sendBiscLine(String("RSP:") + cmd + ":ERROR:no_scan");
      return;
    }
    _biscSession = true;
    _biscBt = (cmd == "wardriveall" || cmd == "btwardrive");
    _biscBtLogged = false;
    _biscBand = (cmd == "wardrive") ? 1 : ((cmd == "wardrive5g") ? 2
               : ((cmd == "btwardrive") ? 3 : 0));
    sendBiscLine(String("RSP:") + cmd + ":OK");
    sendBiscLine(String("STATUS:2:Scan started: ") + cmd);
    biscStatusUpdate();
    return;
  }

  // Everything else (attacks, Evil Portal, OTA, BT-only scans, flock, ...)
  // is not part of a pure wardriver - reject instead of pretending.
  sendBiscLine(String("RSP:") + cmd + ":ERROR:unsupported");
}

// The Status characteristic is a polled JSON snapshot (the iOS app reads it
// every 15 s, five while a diagnostic pill is on). Only keys the wiki
// documents and we can honestly answer; every key is optional there.
String WardriveNode::biscStatusJson() {
  int status = 1;                     // 0 booting, 1 ready, 2 busy, 6 done
  if (_streaming) status = 2;
  int lvl = -1;
#ifdef HAS_BATTERY
  lvl = battery_obj.getBatteryLevel();
#endif
  // build: SwarmNode::SWARM_BUILD, its app reads the key. gps/sats: without
  // them a client cannot tell "no fix yet" from "board gone" and keeps
  // waiting for data that never arrives.
  bool fix = false;
  int sats = 0;
#ifdef HAS_GPS
  fix = gps_obj.getGpsModuleStatus() && gps_obj.getFixStatus();
  sats = gps_obj.getNumSats();
#endif
  return String("{\"status\":") + status +
         ",\"battery\":" + lvl +
         ",\"build\":" + (int)SwarmNode::SWARM_BUILD +
         ",\"gps\":" + (fix ? 1 : 0) +
         ",\"sats\":" + sats + "}";
}

void WardriveNode::biscStatusUpdate() {
#ifdef HAS_BT
  if (s_pBiscSta == nullptr) return;
  String j = biscStatusJson();
  s_pBiscSta->setValue(std::string(j.c_str()));
  // Debug: log only when the run state or the GPS fix flips. The satellite
  // count moves every few seconds and used to bury the console; the value
  // itself still goes out with every refresh, just without a line each time.
  int key = _streaming ? 2 : 1;
#ifdef HAS_GPS
  if (gps_obj.getGpsModuleStatus() && gps_obj.getFixStatus()) key |= 4;
#endif
  if (_biscSubscribed && key != _lastStatusKey) {
    _lastStatusKey = key;
    Serial.println(String(F("[WD] status ")) + j);
  }
#endif
}

// Raw text out on the Response characteristic. Biscuit has no frame header,
// so the only rules are: one line always ends inside one notification, and
// the queue absorbs bursts (DATA: lines during a scan come in waves).
void WardriveNode::sendBiscLine(const String& text) {
#ifdef HAS_BT
  if (!_connected || !_biscSubscribed || s_pBiscRsp == nullptr) return;
  if (_bOutboxHead > 0) {
    _bOutbox = _bOutbox.substring(_bOutboxHead);
    _bOutboxHead = 0;
  }
  _bOutbox += text;
  _bOutbox += "\n";
  if (_bOutbox.length() > WD_OUTBOX_MAX)
    _bOutbox = _bOutbox.substring(_bOutbox.length() - WD_OUTBOX_MAX);
  flushBiscOutbox();
#endif
}

void WardriveNode::flushBiscOutbox() {
#ifdef HAS_BT
  if (!_connected || !_biscSubscribed || s_pBiscRsp == nullptr) return;
  // Room for one notification: ATT header is 3 bytes (opcode + handle). The
  // wiki warns that clients split every notification on '\n' - so never cut
  // inside a line, that is what keeps the two rules compatible.
  const uint16_t mtu = peerMtu();
  size_t room = (mtu > 3) ? (mtu - 3) : 20;
  for (uint8_t i = 0; i < WD_CHUNKS_PER_TICK; i++) {
    if (_bOutboxHead >= _bOutbox.length()) {
      if (_bOutboxHead > 0) { _bOutbox = ""; _bOutboxHead = 0; }
      return;
    }
    size_t n = _bOutbox.length() - _bOutboxHead;
    if (n > room) {
      // only up to the last line end inside the window
      size_t cut = _bOutbox.lastIndexOf('\n', (int)(_bOutboxHead + room - 1));
      if (cut >= (int)_bOutboxHead) n = (size_t)(cut + 1 - _bOutboxHead);
      else if (room > 1) n = room;   // single line longer than the MTU
    }
    if (n == 0) return;
#ifdef HAS_NIMBLE_2
    s_pBiscRsp->notify((const uint8_t*)(_bOutbox.c_str() + _bOutboxHead),
                       (uint16_t)n, _connHandle);
#else
    s_pBiscRsp->setValue((const uint8_t*)(_bOutbox.c_str() + _bOutboxHead), n);
    s_pBiscRsp->notify();
#endif
    _bOutboxHead = (uint16_t)(_bOutboxHead + n);
  }
  if (_bOutboxHead > 1024) {
    _bOutbox = _bOutbox.substring(_bOutboxHead);
    _bOutboxHead = 0;
  }
#endif
}

void WardriveNode::sendLine(const char* text) {
  sendLine(String(text));
}

void WardriveNode::sendLine(const String& text) {
  if (!_connected || !_subscribed) return;
  String out = text + "\n";
  if (_outboxHead > 0) {
    _outbox = _outbox.substring(_outboxHead);
    _outboxHead = 0;
  }
  _outbox += out;
  if (_outbox.length() > WD_OUTBOX_MAX)
    _outbox = _outbox.substring(_outbox.length() - WD_OUTBOX_MAX);
  flushOutbox();
}

void WardriveNode::sendFrame(uint8_t type, const uint8_t* payload, size_t len) {
#ifdef HAS_BT
  if (!_connected || !_subscribed || s_pTx == nullptr) return;
  uint8_t frame[FR_HEADER + 240];
  if (len > sizeof(frame) - FR_HEADER) len = sizeof(frame) - FR_HEADER;
  memset(frame, 0, FR_HEADER);
  frame[0] = FR_MAGIC_0;
  frame[1] = FR_MAGIC_1;
  frame[2] = FR_VERSION;
  frame[3] = type;
  frame[4] = 0;                                     // status
  frame[5] = 0;                                     // flags
  frame[6] = (uint8_t)(_replyId & 0xff);
  frame[7] = (uint8_t)((_replyId >> 8) & 0xff);
  frame[8] = (uint8_t)((_replyId >> 16) & 0xff);
  frame[9] = (uint8_t)((_replyId >> 24) & 0xff);
  frame[10] = (uint8_t)(len & 0xff);
  frame[11] = (uint8_t)((len >> 8) & 0xff);
  if (len) memcpy(frame + FR_HEADER, payload, len);
#ifdef HAS_NIMBLE_2
  s_pTx->notify(frame, (uint16_t)(FR_HEADER + len), _connHandle);
#else
  s_pTx->setValue(frame, (size_t)(FR_HEADER + len));
  s_pTx->notify();
#endif
#else
  (void)type; (void)payload; (void)len;
#endif
}

uint16_t WardriveNode::peerMtu() {
#ifdef HAS_BT
  if (s_pServer != nullptr && _connected) {
    uint16_t m = s_pServer->getPeerMTU(_connHandle);
    if (m >= 23) return m;      // 0 or garbage before the link is up
  }
  return 23;
#else
  return 23;
#endif
}

void WardriveNode::sendAck() {
  sendFrame(FR_ACK, nullptr, 0);
}

bool WardriveNode::flushOutbox() {
#ifdef HAS_BT
  if (!_connected || !_subscribed || s_pTx == nullptr) return false;
  // Frame payload = the *negotiated* MTU of this link minus the ATT header
  // minus our 12 byte frame header (the reference reads ble_att_mtu() for the
  // same reason: NimBLEDevice::getMTU() only reports what we offered, and on
  // a link the phone never expanded that is 23 - an 232 byte notification
  // would go nowhere).
  const uint16_t mtu = peerMtu();
  size_t room = (mtu > (3 + FR_HEADER)) ? (mtu - 3 - FR_HEADER) : 8;
  if (room > 240) room = 240;
  for (uint8_t i = 0; i < WD_CHUNKS_PER_TICK; i++) {
    if (_outboxHead >= _outbox.length()) {
      if (_outboxHead > 0) { _outbox = ""; _outboxHead = 0; }
      return true;
    }
    size_t n = _outbox.length() - _outboxHead;
    if (n > room) n = room;
    sendFrame(FR_DATA, (const uint8_t*)(_outbox.c_str() + _outboxHead), n);
    _outboxHead = (uint16_t)(_outboxHead + n);
  }
  if (_outboxHead > 1024) {
    _outbox = _outbox.substring(_outboxHead);
    _outboxHead = 0;
  }
  return false;   // still queued
#else
  return false;
#endif
}

void WardriveNode::sendCaps() {
  String caps = String("WD:CAPS fw=") + wdFw() +
                " chip=" + wdChip() +
                " bands=" +
#ifdef HAS_DUAL_BAND
                "2g,5g"
#else
                "2g"
#endif
                + " ota=0 bt=0 gps=" + ((_gpsSeen) ? "1" : "0") +
                " cap=0 usb=0 link=ble chans=" + wdChannelList();
  sendLine(caps);
}

void WardriveNode::sendPlan() {
  sendLine(String("WD:PLAN chans=") +
           (_chanPlan.length() ? _chanPlan : wdChannelList()));
}

void WardriveNode::ensureHeader() {
  if (_headerSent || !_connected || !_subscribed) return;
  _headerSent = true;
  sendCaps();
  sendLine(String("WD:BOOT fw=") + wdFw() + " slot=0 image=confirmed reset=" +
           wdResetReason() + " boots=1 prev_fw=none prev_stage=ready rolled_back=none");
  sendLine("WD:MODE mode=wifi");
  if (wifi_scan_obj.currentScanMode == WIFI_SCAN_WAR_DRIVE) {
    sendLine("WD:BEGIN type=wifi interval=0 channel=auto");
    sendPlan();
  }
}

// ---------------------------------------------------------------------------
// Scanning
// ---------------------------------------------------------------------------

bool WardriveNode::streamStart() {
  // PURE WARDRIVER: the scan no longer waits for a module. The active
  // path (StartScan -> RunBeaconScan) never needed GPS - the old refusal
  // pointed at executeWarDrive(), which is commented out - and boards
  // compiled without HAS_GPS always streamed fine. Records now leave
  // regardless; whoever owns a GPS position fixes them (this node's own
  // module, or the Zero injecting coordinates on receive since G1), and
  // saving on THIS side still waits for a fix, so a moduleless node
  // never writes a coordless row into its own CSV.
#ifdef HAS_GPS
  if (!gps_obj.getGpsModuleStatus()) {
    sendLine("WD:WARN reason=no_gps_module");
  }
#endif
  if (wifi_scan_obj.currentScanMode == WIFI_SCAN_WAR_DRIVE) {
    _streaming = true;
    sendPlan();
    return true;
  }
  wifi_scan_obj.StartScan(WIFI_SCAN_WAR_DRIVE, TFT_GREEN);
  _streaming = true;
  _sweeps = 0;
  _apsLastSweep = 0;
  _apsThisSweep = 0;
  // Fresh session, fresh sight: the per-BSSID window exists to stop ONE
  // session from repeating itself (a sweep hears the same AP every few
  // seconds), not to starve the next client. Both links share this table, so
  // a session that starts right after another app ran would otherwise be
  // served nothing for a minute - which looks like "0 APs" on the app.
  memset(_dedup, 0, sizeof(_dedup));
  sendLine("WD:BEGIN type=wifi interval=0 channel=auto");
  sendPlan();
  return true;
}

void WardriveNode::streamStop() {
  if (wifi_scan_obj.currentScanMode == WIFI_SCAN_WAR_DRIVE)
    wifi_scan_obj.StartScan(WIFI_SCAN_OFF);
  _streaming = false;
  sendLine("WD:END reason=stop");
}

// ---------------------------------------------------------------------------
// Scan hooks (loop task, called from WiFiScan.cpp)
// ---------------------------------------------------------------------------

void WardriveNode::reportAP(const String& ssid, const String& bssid,
                            uint8_t channel, int rssi, int authmode) {
  if (!isEnabled()) return;
  // Swarm keeps its own queue (its own dedup, only while a Swarm run is
  // active) so a phone that reconnects gets the records it missed.
  swarm_obj.reportAP(ssid, bssid, channel, rssi, authmode);
  _apsThisSweep++;
  const bool wd = _connected && _subscribed;          // WardriveESP link
  const bool bis = _biscSubscribed && _biscSession;   // Biscuit session
  if (!wd && !bis) return;

  // Band scope of CMD:wardrive / CMD:wardrive5g (Biscuit side only; the WiFi
  // scan itself always sweeps both bands because Wardrive Go wants that).
  // Band 3 is CMD:btwardrive: BT records only, so no DATA:AP at all.
  if (bis && _biscBand) {
    if (_biscBand == 3) return;
    if (_biscBand == 1 && channel > 14) return;
    if (_biscBand == 2 && channel < 36) return;
  }

  uint32_t now = millis();
  String mac = bssid;
  mac.toUpperCase();
  if (dedupHit(mac.c_str(), now)) return;

  if (wd) {
    String hex = wdSsidHex(ssid);
    bool hidden = hex.length() == 0;
    char line[220];
    snprintf(line, sizeof(line),
             "WD:AP ts=%lu bssid=%s ssid_hex=%s rssi=%d ch=%u auth=%s hidden=%d",
             (unsigned long)now, mac.c_str(), hex.c_str(),
             (rssi < -128) ? -128 : rssi, (unsigned)channel,
             wdAuth(authmode), hidden ? 1 : 0);
    sendLine(String(line));
  }

  if (bis) {
    // DATA:AP:SSID,BSSID,Channel,RSSI,Security. A comma or a line break in
    // the SSID would break the line protocol, so flatten it (the wiki spells
    // this out); security uses the canonical bracketed token the CSV already
    // produces, e.g. [WPA2_PSK].
    String s = ssid;
    s.replace(",", "_");
    s.replace("\r", "_");
    s.replace("\n", "_");
    String line = String("DATA:AP:") + s + "," + mac + "," + (int)channel + "," +
                  ((rssi < -128) ? -128 : rssi) + "," +
                  wifi_scan_obj.security_int_to_string(authmode);
    sendBiscLine(line);
    // (no per-AP console line here: the CSV sampler already prints sightings,
    // and during a scan this would flood the serial - the CMD/status lines
    // above are what a field test actually needs.)
  }
}

// BLE sightings. The WiFiScan wardrive path calls this next to reportAP()
// for every BLE row it writes - on NimBLE 1.x builds from the NimBLE host
// task, on 2.x from loop() (drainBtWardrive). Both sinks take their record
// through a fixed queue: the Biscuit outbox is a String owned by the loop
// task, and touching it from the host task is the same race that once froze
// the scan (see the drainBtWardrive comment in WiFiScan.cpp).
void WardriveNode::reportBT(const String& name, const String& mac, int rssi) {
  if (!isEnabled()) return;
  // Biscuit link: wardriveall (and btwardrive) interleave Bluetooth records
  // with the APs on one stream - "DATA:BT:Name,MAC,RSSI,Type" per the wiki.
  // Only queued while a session that asked for BT is running.
  if (_biscSubscribed && _biscSession && _biscBt) {
    uint8_t head = _btHead;
    uint8_t next = (uint8_t)((head + 1) % WD_BTQ);
    if (next != _btTail) {   // full: drop, the CSV already has the record
      BtRec& r = _btQ[head];
      strncpy(r.mac, mac.c_str(), sizeof(r.mac) - 1);
      r.mac[sizeof(r.mac) - 1] = '\0';
      strncpy(r.name, name.c_str(), sizeof(r.name) - 1);
      r.name[sizeof(r.name) - 1] = '\0';
      r.rssi = (int8_t)((rssi < -128) ? -128 : ((rssi > 127) ? 127 : rssi));
      _btHead = next;   // publish last: the consumer reads the record first
    }
  }
  // Swarm keeps its own queue (its own dedup, only while a Swarm run is
  // active) so a phone that reconnects gets the records it missed.
  swarm_obj.reportBT(name, mac, rssi);
}

// The other half of reportBT(): loop task, formats the queued sightings as
// DATA:BT lines. A comma or line break in a BLE name would break the line
// protocol, so it is flattened exactly like the SSID in reportAP(); an
// unnamed device is reported under its MAC (the CSV serial print does the
// same), and the type is always BLE - NimBLE never sees Classic frames.
void WardriveNode::drainBtQueue() {
  uint8_t guard = 0;
  while (_btTail != _btHead && guard++ < WD_BTQ) {
    uint8_t tail = _btTail;
    BtRec r = _btQ[tail];
    _btTail = (uint8_t)((tail + 1) % WD_BTQ);   // free the slot for the hook
    if (!_biscSubscribed || !_biscSession || !_biscBt) continue;
    String mac(r.mac);
    mac.toUpperCase();
    String n(r.name);
    if (!n.length()) n = mac;
    n.replace(",", "_");
    n.replace("\r", "_");
    n.replace("\n", "_");
    sendBiscLine(String("DATA:BT:") + n + "," + mac + "," + (int)r.rssi +
                 ",BLE");
    // One line per session, not per record: the CSV sampler already prints
    // every BLE sighting, and this proves on the console that the Biscuit
    // sink emits BT at all (the field test reads exactly that).
    if (!_biscBtLogged) {
      _biscBtLogged = true;
      Serial.println(String(F("[WD] bisc BT: ")) + n + "," + mac + "," +
                     (int)r.rssi);
    }
  }
}

// --- Glue for SwarmNode (it owns no Bluetooth) -----------------------------

// Byte sink for its outbox: chunk to the negotiated MTU and notify the shared
// Response characteristic. Returns how many bytes went out - 0 means the link
// is full and SwarmNode retries on its next tick. A fresh connect has an MTU
// of 23, so the challenge line leaves as 20 byte pieces, which is what the
// phone expects (a single 200 byte notification would be dropped silently).
size_t WardriveNode::swarmSink(const uint8_t* data, size_t len) {
#ifdef HAS_BT
  if (g_wd == nullptr || data == nullptr || len == 0) return 0;
  if (!g_wd->_connected || !g_wd->_biscSubscribed || s_pBiscRsp == nullptr) return 0;
  const uint16_t mtu = g_wd->peerMtu();
  size_t room = (mtu > 3) ? (mtu - 3) : 20;
  size_t done = 0;
  for (uint8_t i = 0; i < WD_CHUNKS_PER_TICK && done < len; i++) {
    size_t n = len - done;
    if (n > room) n = room;
#ifdef HAS_NIMBLE_2
    if (!s_pBiscRsp->notify(data + done, (uint16_t)n, g_wd->_connHandle)) break;
#else
    s_pBiscRsp->setValue(data + done, n);
    s_pBiscRsp->notify();
#endif
    done += n;
  }
  return done;
#else
  (void)data; (void)len;
  return 0;
#endif
}

// Scan hooks for SwarmNode: one owner for start/stop, so a link drop can stop
// a phone-driven run. streamStart() carries the GPS guard and the WD:BEGIN
// line (silent unless a WardriveESP host is subscribed).
void WardriveNode::scanStartForPeer() {
  if (g_wd == nullptr) return;
  g_wd->streamStart();
}

void WardriveNode::scanStopForPeer() {
  if (g_wd == nullptr) return;
  g_wd->streamStop();
}

void WardriveNode::disconnectLink() {
#ifdef HAS_BT
  if (_connected && s_pServer != nullptr) s_pServer->disconnect(_connHandle);
#endif
}

void WardriveNode::sweepDone() {
  if (!isEnabled()) return;
  _sweeps++;
  _apsLastSweep = _apsThisSweep;
  _apsThisSweep = 0;
  _sweepPending = true;
}

bool WardriveNode::dedupHit(const char* key, uint32_t now) {
  int freeSlot = -1;
  for (uint8_t i = 0; i < WD_DEDUP; i++) {
    if (_dedup[i].key[0] && strcmp(_dedup[i].key, key) == 0) {
      if (now - _dedup[i].ms < WD_DEDUP_MS) return true;
      _dedup[i].ms = now;
      return false;
    }
    if (!_dedup[i].key[0] && freeSlot < 0) freeSlot = i;
  }
  uint8_t slot = (freeSlot >= 0) ? (uint8_t)freeSlot : (uint8_t)(now % WD_DEDUP);
  strncpy(_dedup[slot].key, key, sizeof(_dedup[slot].key) - 1);
  _dedup[slot].key[sizeof(_dedup[slot].key) - 1] = '\0';
  _dedup[slot].ms = now;
  return false;
}

void WardriveNode::sendGpsLine() {
#ifdef HAS_GPS
  if (!gps_obj.getFixStatus()) return;
  _gpsSeen = true;
  char line[160];
  snprintf(line, sizeof(line),
           "WD:GPS ts=%lu lat=%s lon=%s alt=%d fix=1 sats=%d",
           (unsigned long)millis(), gps_obj.getLat().c_str(),
           gps_obj.getLon().c_str(), (int)gps_obj.getAlt(),
           gps_obj.getNumSats());
  sendLine(String(line));
#endif
}

// ---------------------------------------------------------------------------
// Main loop (loop task)
// ---------------------------------------------------------------------------

void WardriveNode::main(uint32_t now) {
  if (!_begun) return;

  if (!isEnabled()) {
    teardownBle();
    return;
  }
  if (_suspended) return;
  if (!ensureBle()) return;

  // Link transitions, decoded from the flags the callbacks left behind.
  uint8_t note = _linkNote;
  _linkNote = 0;
  if (note == 1) {
    _connected = true;
    _connectedSince = now;
    _links++;
    _headerSent = false;
    _subscribed = false;
    _outbox = "";
    _outboxHead = 0;
    _biscSubscribed = false;
    _biscSession = false;
    _timeSynced = false;
    _swarmLink = false;
    _lastStatusKey = -1;   // log the status once for this link
    _bOutbox = "";
    _bOutboxHead = 0;
    _btTail = _btHead;     // drop sightings queued for the previous link
    swarm_obj.setLink(true);
    Serial.println(String(F("[WD] app connected, links=")) + _links);
  } else if (note == 2) {
    _connected = false;
    _subscribed = false;
    _headerSent = false;
    _outbox = "";
    _outboxHead = 0;
    _biscSubscribed = false;
    _biscSession = false;
    _timeSynced = false;
    _swarmLink = false;
    _bOutbox = "";
    _bOutboxHead = 0;
    _btTail = _btHead;   // no stale sightings for the next link
    swarm_obj.setLink(false);
    setGapName(WD_ADV_NAME);   // back to the WardriveESP identity
    // Scanning stops when the last host goes away - but only a scan we
    // started for the app, never one the user began from the menu.
    if (_streaming) {
      if (wifi_scan_obj.currentScanMode == WIFI_SCAN_WAR_DRIVE)
        wifi_scan_obj.StartScan(WIFI_SCAN_OFF);
      _streaming = false;
    }
  }

  uint8_t sub = _subNote;
  _subNote = 0;
  if (sub == 1 && !_subscribed) {
    _subscribed = true;
    setGapName(WD_ADV_NAME);   // Wardrive Go link keeps our own name
    Serial.println(F("[WD] wd client subscribed"));
    ensureHeader();
    // The reference node starts scanning when the app subscribes to TX.
    if (!_streaming) streamStart();
  } else if (sub == 2) {
    _subscribed = false;
    _headerSent = false;
  }

  // Biscuit link: the Response CCCD crossing. Everything sent from here runs
  // in the loop task - the NimBLE callback only drops a flag.
  uint8_t bsub = _biscSubNote;
  _biscSubNote = 0;
  if (bsub == 1 && !_biscSubscribed) {
    _biscSubscribed = true;
    _timeSynced = false;
    _lastTimeReqMs = now;
    _lastStatusMs = now;
    setGapName(BISCUIT_ADV_NAME);   // the app expects the local name "Biscuit"
    // Per the wiki the device emits TIME:REQUEST: shortly after the CCCD, and
    // STATUS:1 tells the app that no DATA is in flight yet.
    sendBiscLine("TIME:REQUEST:");
    sendBiscLine("STATUS:1:Ready");
    biscStatusUpdate();
    Serial.println(F("[WD] biscuit client subscribed"));
  } else if (bsub == 2) {
    _biscSubscribed = false;
  }
  // The app answers TIME:SYNC: - until then retry every five seconds.
  if (_biscSubscribed && !_timeSynced && (now - _lastTimeReqMs) >= 5000) {
    _lastTimeReqMs = now;
    sendBiscLine("TIME:REQUEST:");
  }
  // Queued BT sightings become DATA:BT lines here (reportBT() may have run
  // in the NimBLE host task - only this task touches the outbox).
  drainBtQueue();
  // The Status characteristic is polled (15 s, five while a pill is on) -
  // refresh it anyway so a read never returns a stale battery or state.
  if (_biscSubscribed && (now - _lastStatusMs) >= 5000) {
    _lastStatusMs = now;
    biscStatusUpdate();
  }
  flushBiscOutbox();

#ifdef HAS_BT
  // Alternate between the two advertisement slots while nobody is linked: a
  // 31 byte PDU cannot carry both service UUIDs at once (see
  // buildAdvertisement()). Payload swaps live, no gap on the radio.
  rotateAdvertisement(now);

  // Keep the advertisement alive while nobody is linked. The first attempt can
  // still lose the race against host sync (setAdvertisementData needs a synced
  // host) and a silent failure would leave the node invisible for good - so
  // retry about once a second, but only when advertising is really down.
  //
  // The moment it comes back is logged: without that line a "why can't the app
  // see the board" question is unanswerable from the console - the answer is
  // usually "another app is still connected, this board takes one link".
  if (!_connected) {
    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    bool up = (adv != nullptr && adv->isAdvertising());
    if (!up && (now - _lastAdvMs) >= 1000) {
      _lastAdvMs = now;
      startAdvertising();
      adv = NimBLEDevice::getAdvertising();
      up = (adv != nullptr && adv->isAdvertising());
    }
    if (up && !_advWasUp) {
      _advWasUp = true;
      Serial.println(String(F("[WD] advertising again as ")) + advName() +
                     F(" (slot ") + String(_advSlot) + F(")"));
    } else if (!up) {
      _advWasUp = false;
    }
  } else {
    _advWasUp = false;   // so the resume after this link is logged too
  }
#endif

  drainMessages();

  // The Swarm link runs its own tick (heartbeats, upload pump, its ring
  // buffer) right after ours drained the shared queue: its bytes arrived
  // through swarm_obj.ingest() inside dispatchLine().
  swarm_obj.main(now);

  if (_sweepPending) {
    _sweepPending = false;
    if (_connected && _subscribed) {
      String line = String("WD:STATUS aps=") + _apsLastSweep +
                    " scans=" + _sweeps;
#ifdef HAS_GPS
      // Wave V: none = no fix ever, fix = live fix, lost = had one, gone.
      // _gpsSeen is updated here too so a fix that appears between two
      // WD:GPS ticks is already reported as fix on the status line.
      if (gps_obj.getFixStatus())
        _gpsSeen = true;
      line += gps_obj.getFixStatus() ? " gps=fix"
              : (_gpsSeen ? " gps=lost" : " gps=none");
      line += " sats=" + String(gps_obj.getNumSats());
#else
      line += " gps=none sats=0";
#endif
      sendLine(line);
    }
  }

#ifdef HAS_GPS
  if (_connected && _subscribed && (now - _lastGpsMs) >= WD_GPS_MS) {
    _lastGpsMs = now;
    sendGpsLine();
  }
#endif

  flushOutbox();

  if (_rebootAt && (int32_t)(now - _rebootAt) >= 0) {
    _rebootAt = 0;
    ESP.restart();
  }
}
