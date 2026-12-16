// =============================================================================
//  chameleon_ultra.cpp
// =============================================================================
#include "chameleon_ultra.h"
#include <NimBLEDevice.h>

// -----------------------------------------------------------------------------
//  BLE UUIDs — standard Nordic UART Service. CONFIRMED working against a real
//  Chameleon Ultra over BLE. If a future firmware changes them, edit here only.
// -----------------------------------------------------------------------------
static const char* UUID_SVC   = "6e400001-b5a3-f393-e0a9-e50e24dcca9e";
static const char* UUID_RX_WR = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"; // ESP writes
static const char* UUID_TX_NT = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"; // notifications

// -----------------------------------------------------------------------------
//  Command codes (decimal, from the official protocol page)
// -----------------------------------------------------------------------------
static const uint16_t CMD_GET_APP_VERSION    = 1000;
static const uint16_t CMD_CHANGE_DEVICE_MODE  = 1001;  // [0]=emulator, [1]=reader
static const uint16_t CMD_SET_ACTIVE_SLOT     = 1003;  // [slot]
static const uint16_t CMD_SET_SLOT_TAG_TYPE   = 1004;  // [slot, type_hi, type_lo]
static const uint16_t CMD_SET_SLOT_DATA_DEF   = 1005;  // [slot, type_hi, type_lo]
static const uint16_t CMD_SET_SLOT_ENABLE     = 1006;  // [slot, sense_type, enable]
static const uint16_t CMD_GET_ACTIVE_SLOT     = 1018;  // -> [slot]
static const uint16_t CMD_GET_SLOT_INFO       = 1019;  // -> 8 x (hf[2]|lf[2])
static const uint16_t CMD_GET_ENABLED_SLOTS   = 1023;  // -> 8 x (hf|lf)
static const uint16_t CMD_HF14A_SET_ANTI_COLL = 4001;  // uidlen|uid|atqa[2]|sak|atslen|ats  (CONFIRM)
static const uint16_t CMD_EM410X_SET_EMU_ID   = 5000;  // 5-byte id  (CONFIRMED)
static const uint16_t CMD_EM410X_GET_EMU_ID   = 5001;  // -> 5-byte id (read-back)

// HID Prox LF emulator-set command (CONFIRMED, firmware v2.3).
static const uint16_t CMD_LF_HID_SET_EMU_ID   = 5002;  // DATA_CMD_HIDPROX_SET_EMU_ID

// Reply status values (CONFIRMED from firmware v2.3 app_status.h). The emulator
// SET commands (EM410x set, HID set, HF14A anti-coll) and the slot/device
// commands all reply STATUS_SUCCESS (0x68) on success. 0x40/0x00 are for LF/HF
// *reader* ops — NOT the emu-set path, which is a common sketch mistake.
static const uint16_t STATUS_SUCCESS    = 0x0068;  // device / emulator op OK
static const uint16_t STATUS_HF_TAG_OK  = 0x0000;  // HF reader op OK
static const uint16_t STATUS_LF_TAG_OK  = 0x0040;  // LF reader op OK

static const size_t MAX_PAYLOAD = 512;
static const size_t MAX_FRAME   = MAX_PAYLOAD + 10;

// -----------------------------------------------------------------------------
//  BLE state
// -----------------------------------------------------------------------------
static NimBLEClient*                s_client = nullptr;
static NimBLERemoteCharacteristic*  s_rx = nullptr;   // write
static NimBLERemoteCharacteristic*  s_tx = nullptr;   // notify
static bool                         s_writeNoResp = false;

ChameleonUltra cu;

// --- Notification reassembly (a reply may span several notifications) ---------
static uint8_t       s_rxBuf[MAX_FRAME];
static size_t        s_rxLen = 0;
static volatile bool s_respReady = false;
static uint8_t       s_respFrame[MAX_FRAME];
static size_t        s_respLen = 0;
static portMUX_TYPE  s_mux = portMUX_INITIALIZER_UNLOCKED;

static void onNotify(NimBLERemoteCharacteristic*, uint8_t* data, size_t len, bool) {
#if DEBUG
  Serial.print("[CU<-] ");
  for (size_t i = 0; i < len; i++) Serial.printf("%02X ", data[i]);
  Serial.println();
#endif
  portENTER_CRITICAL(&s_mux);
  if (s_rxLen == 0 && (len == 0 || data[0] != 0x11)) {
    // not a frame start; ignore
  } else if (s_rxLen + len > sizeof(s_rxBuf)) {
    s_rxLen = 0;                                   // overflow -> resync
  } else {
    memcpy(s_rxBuf + s_rxLen, data, len);
    s_rxLen += len;
    if (s_rxLen >= 8) {
      size_t payloadLen = ((size_t)s_rxBuf[6] << 8) | s_rxBuf[7];
      if (payloadLen > MAX_PAYLOAD) {
        s_rxLen = 0;
      } else if (s_rxLen >= payloadLen + 10) {
        memcpy(s_respFrame, s_rxBuf, payloadLen + 10);
        s_respLen = payloadLen + 10;
        s_respReady = true;
        s_rxLen = 0;
      }
    }
  }
  portEXIT_CRITICAL(&s_mux);
}

// =============================================================================
//  Frame build / parse
// =============================================================================
//  SOF(0x11) LRC1(0xEF) CMD[2] STATUS[2] LEN[2] LRC2 DATA[LEN] LRC3  (big-endian)
//  LRC(bytes) = two's complement of the byte sum = (uint8_t)(0 - sum)
static uint8_t lrc(const uint8_t* p, size_t n) {
  uint8_t s = 0;
  for (size_t i = 0; i < n; i++) s += p[i];
  return (uint8_t)(0 - s);
}

static bool buildFrame(uint16_t cmd, const uint8_t* data, uint16_t len,
                       uint8_t* out, size_t& outLen) {
  if (len > MAX_PAYLOAD) return false;
  out[0] = 0x11; out[1] = 0xEF;
  out[2] = (uint8_t)(cmd >> 8); out[3] = (uint8_t)cmd;
  out[4] = 0x00; out[5] = 0x00;                    // client status always 0
  out[6] = (uint8_t)(len >> 8); out[7] = (uint8_t)len;
  out[8] = lrc(&out[2], 6);                        // LRC over CMD|STATUS|LEN
  if (len && data) memcpy(&out[9], data, len);
  out[9 + len] = lrc(&out[9], len);                // LRC over DATA
  outLen = 10 + (size_t)len;
  return true;
}

static bool parseFrame(const uint8_t* f, size_t n,
                       uint16_t& cmd, uint16_t& status, uint16_t& len) {
  if (n < 10) return false;
  if (f[0] != 0x11 || f[1] != 0xEF) return false;
  if (lrc(&f[2], 6) != f[8]) return false;
  cmd    = ((uint16_t)f[2] << 8) | f[3];
  status = ((uint16_t)f[4] << 8) | f[5];
  len    = ((uint16_t)f[6] << 8) | f[7];
  if (len > MAX_PAYLOAD || n != (size_t)len + 10) return false;
  if (lrc(&f[9], len) != f[9 + len]) return false;
  return true;
}

// =============================================================================
//  Core transport
// =============================================================================
bool ChameleonUltra::sendCommand(uint16_t cmd, const uint8_t* data, uint16_t len,
                                 uint16_t& outStatus, uint8_t* outPayload,
                                 size_t cap, size_t& outLen, uint32_t timeoutMs) {
  outStatus = 0xFFFF; outLen = 0;
  if (!s_client || !s_client->isConnected() || !s_rx) return false;

  uint8_t frame[MAX_FRAME];
  size_t frameLen = 0;
  if (!buildFrame(cmd, data, len, frame, frameLen)) return false;

  portENTER_CRITICAL(&s_mux);
  s_respReady = false; s_respLen = 0; s_rxLen = 0;
  portEXIT_CRITICAL(&s_mux);

  // The CU BLE endpoint expects command frames written in 20-byte chunks.
  for (size_t off = 0; off < frameLen; off += 20) {
    size_t chunk = min((size_t)20, frameLen - off);
    if (!s_rx->writeValue(frame + off, chunk, !s_writeNoResp)) return false;
    delay(8);
  }

  uint32_t t0 = millis();
  static uint8_t local[MAX_FRAME];
  while (millis() - t0 < timeoutMs) {
    bool ready = false; size_t n = 0;
    portENTER_CRITICAL(&s_mux);
    if (s_respReady) { ready = true; n = s_respLen; memcpy(local, s_respFrame, n); s_respReady = false; }
    portEXIT_CRITICAL(&s_mux);
    if (ready) {
      uint16_t rc = 0, rs = 0, rl = 0;
      if (!parseFrame(local, n, rc, rs, rl)) continue;
      if (rc != cmd) continue;                     // stale/unrelated; keep waiting
#if DEBUG
      Serial.printf("[CU] cmd=%u status=0x%04X len=%u\n", rc, rs, rl);
#endif
      outStatus = rs;
      if (rl > cap) rl = cap;
      if (rl) memcpy(outPayload, &local[9], rl);
      outLen = rl;
      return true;
    }
    delay(5);
  }
#if DEBUG
  Serial.printf("[CU] cmd=%u no reply\n", cmd);
#endif
  return false;
}

bool ChameleonUltra::sendAndLog(uint16_t cmd, const uint8_t* data, uint16_t len) {
  uint16_t status = 0xFFFF; uint8_t buf[32]; size_t n;
#if DEBUG
  uint32_t t0 = millis();
#endif
  bool got = sendCommand(cmd, data, len, status, buf, sizeof(buf), n, 800);
#if DEBUG
  uint32_t dt = millis() - t0;   // round-trip = the CU's real swap-time floor
  if (!got)                       Serial.printf("[CU] cmd=%u: no reply (%lums)\n", cmd, (unsigned long)dt);
  else if (status != STATUS_SUCCESS) Serial.printf("[CU] cmd=%u: status 0x%04X in %lums (expected 0x0068)\n", cmd, status, (unsigned long)dt);
  else                            Serial.printf("[CU] cmd=%u: ok in %lums  <- CU swap time\n", cmd, (unsigned long)dt);
#endif
  return got && status == STATUS_SUCCESS;
}

// =============================================================================
//  Connection
// =============================================================================
bool ChameleonUltra::connectNearest(uint32_t scanSeconds) {
  if (!NimBLEDevice::isInitialized()) {
    NimBLEDevice::init("rfid-test-rig");
    // Only used if the CU has BLE pairing enabled.
    NimBLEDevice::setSecurityAuth(true, true, true);
    NimBLEDevice::setSecurityIOCap(BLE_HS_IO_KEYBOARD_ONLY);
    NimBLEDevice::setSecurityPasskey(CU_BLE_PASSKEY);
  }

  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setActiveScan(true);
  scan->setInterval(100);
  scan->setWindow(80);

  const NimBLEAdvertisedDevice* found = nullptr;
  NimBLEScanResults results = scan->getResults(scanSeconds * 1000, false);
  for (int i = 0; i < results.getCount(); i++) {
    const NimBLEAdvertisedDevice* dev = results.getDevice(i);
    if (!dev) continue;
    if (strlen(CU_PIN_TO_MAC) > 0) {
      if (dev->getAddress().toString() == std::string(CU_PIN_TO_MAC)) { found = dev; break; }
      continue;
    }
    bool nameMatch = dev->haveName() &&
                     String(dev->getName().c_str()).startsWith(CU_MATCH_NAME_PREFIX);
    bool svcMatch  = dev->isAdvertisingService(NimBLEUUID(UUID_SVC));
    if (nameMatch || svcMatch) { found = dev; break; }
  }
  if (!found) return false;

  if (!s_client) s_client = NimBLEDevice::createClient();
  if (s_client->isConnected()) s_client->disconnect();
  if (!s_client->connect(found)) return false;
  scan->clearResults();

  NimBLERemoteService* svc = s_client->getService(UUID_SVC);
  if (!svc) { disconnect(); return false; }
  s_rx = svc->getCharacteristic(UUID_RX_WR);
  s_tx = svc->getCharacteristic(UUID_TX_NT);
  if (!s_rx || !s_tx || !s_tx->canNotify()) { disconnect(); return false; }
  s_writeNoResp = s_rx->canWriteNoResponse();

  // Subscribe; if the CCCD write needs encryption (CU pairing on), pair + retry.
  if (!s_tx->subscribe(true, onNotify)) {
    if (!s_client->secureConnection() || !s_tx->subscribe(true, onNotify)) {
      disconnect(); return false;
    }
  }

  // Ask for a tight connection interval — the CU often defaults to a slow one,
  // which is the usual cause of multi-hundred-ms / multi-second transmits.
  // Gated so it can be ruled out during bring-up (see config.h).
#if BLE_REQUEST_FAST_INTERVAL
  s_client->updateConnParams(BLE_CONN_MIN_1250US, BLE_CONN_MAX_1250US, 0, 400);
#endif

  uint8_t emu = 0x00;                               // ensure emulator mode
  sendAndLog(CMD_CHANGE_DEVICE_MODE, &emu, 1);
  return true;
}

// Fire-and-forget write for the hot per-ID path (see header). No reply wait.
bool ChameleonUltra::sendFast(uint16_t cmd, const uint8_t* data, uint16_t len) {
  if (!s_rx) return false;
  uint8_t frame[MAX_FRAME]; size_t fl = 0;
  if (!buildFrame(cmd, data, len, frame, fl)) return false;
#if DEBUG
  uint32_t t0 = millis();
#endif
  for (size_t off = 0; off < fl; off += 20) {
    size_t chunk = min((size_t)20, fl - off);
    if (!s_rx->writeValue(frame + off, chunk, !s_writeNoResp)) return false;
  }
#if DEBUG
  Serial.printf("[CU] cmd=%u sent in %lums\n", cmd, (unsigned long)(millis() - t0));
#endif
  return true;
}

bool ChameleonUltra::isConnected() { return s_client && s_client->isConnected(); }

void ChameleonUltra::disconnect() {
  if (s_client) { s_client->disconnect(); }
  s_rx = s_tx = nullptr;
}

bool ChameleonUltra::pingVersion(uint8_t& major, uint8_t& minor, uint32_t timeoutMs) {
  major = minor = 0;
  uint16_t status; uint8_t buf[8]; size_t n;
  if (!sendCommand(CMD_GET_APP_VERSION, nullptr, 0, status, buf, sizeof(buf), n, timeoutMs))
    return false;
  if (n >= 2) { major = buf[0]; minor = buf[1]; }
  return true;                                      // a well-formed reply = alive
}

void ChameleonUltra::handshakeLightShow() {
  for (uint8_t pass = 0; pass < 2; pass++) {
    for (uint8_t s = 0; s < 8; s++) { uint8_t d[1] = { s }; sendAndLog(CMD_SET_ACTIVE_SLOT, d, 1); delay(60); }
  }
  uint8_t back[1] = { CU_SLOT_PROTO };
  sendAndLog(CMD_SET_ACTIVE_SLOT, back, 1);
  delay(60);
}

// =============================================================================
//  Diagnostics / discovery  (the tag-type value finder)
// =============================================================================
bool ChameleonUltra::readSlotTagTypes(uint8_t slotProto, uint16_t& hfType, uint16_t& lfType) {
  uint16_t status; uint8_t buf[40]; size_t n;
  if (!sendCommand(CMD_GET_SLOT_INFO, nullptr, 0, status, buf, sizeof(buf), n) || n < 32)
    return false;
  const uint8_t* e = &buf[slotProto * 4];           // hf[2]|lf[2], big-endian
  hfType = ((uint16_t)e[0] << 8) | e[1];
  lfType = ((uint16_t)e[2] << 8) | e[3];
  return true;
}

// DEBUG: read the active slot's EM410x ID back out, to confirm it actually
// loaded (proves the write landed, independent of whether the reader reads it).
void ChameleonUltra::debugReadbackEM410X() {
  uint16_t status = 0xFFFF; uint8_t buf[16]; size_t n = 0;
  if (sendCommand(CMD_EM410X_GET_EMU_ID, nullptr, 0, status, buf, sizeof(buf), n) && n >= 5) {
    Serial.printf("[CU] slot readback EM410x = %02X%02X%02X%02X%02X (status 0x%04X)\n",
                  buf[0], buf[1], buf[2], buf[3], buf[4], status);
  } else {
    Serial.printf("[CU] slot readback EM410x: no/short reply (status 0x%04X)\n", status);
  }
}

void ChameleonUltra::dumpDiagnostics() {
  uint16_t status; uint8_t buf[40]; size_t n;
  Serial.println("---- CU diagnostics (read-only) ----");

  uint8_t active = 0xFF;
  if (sendCommand(CMD_GET_ACTIVE_SLOT, nullptr, 0, status, buf, sizeof(buf), n) && n == 1) {
    active = buf[0];
    Serial.printf("  active slot (proto)=%u  (CLI %u)\n", active, active + 1);
  }
  if (sendCommand(CMD_GET_SLOT_INFO, nullptr, 0, status, buf, sizeof(buf), n) && n == 32) {
    Serial.println("  per-slot tag types (hf | lf), hex:");
    for (int s = 0; s < 8; s++) {
      const uint8_t* e = &buf[s * 4];
      uint16_t hf = ((uint16_t)e[0] << 8) | e[1];
      uint16_t lf = ((uint16_t)e[2] << 8) | e[3];
      Serial.printf("    slot %d (CLI %d): hf=0x%04X (%u)  lf=0x%04X (%u)%s\n",
                    s, s + 1, hf, hf, lf, lf, (s == active ? "  <-- active" : ""));
    }
    Serial.println("  ^ set a slot's type in the official app, read it here,");
    Serial.println("    and copy the integer into that row's cuTagType in config.h.");
  }
  if (sendCommand(CMD_GET_ENABLED_SLOTS, nullptr, 0, status, buf, sizeof(buf), n) && n == 16) {
    Serial.print("  enabled (hf,lf per slot):");
    for (int i = 0; i < 16; i += 2) Serial.printf(" [%u,%u]", buf[i], buf[i + 1]);
    Serial.println();
  }
  Serial.println("---- end diagnostics ----");
}

// =============================================================================
//  Slot preparation + per-ID encoders
// =============================================================================
bool ChameleonUltra::prepareSlot(const CycleOption& opt) {
  const uint8_t slot = CU_SLOT_PROTO;
  uint8_t slot1[1] = { slot };
  uint8_t type3[3] = { slot, (uint8_t)(opt.cuTagType >> 8), (uint8_t)(opt.cuTagType & 0xFF) };
  uint8_t en3[3]   = { slot, (uint8_t)opt.freq, 0x01 };

  bool ok = true;
  ok &= sendAndLog(CMD_SET_ACTIVE_SLOT,   slot1, 1);
  ok &= sendAndLog(CMD_SET_SLOT_TAG_TYPE, type3, 3);
  ok &= sendAndLog(CMD_SET_SLOT_DATA_DEF, type3, 3);   // init default content for type
  ok &= sendAndLog(CMD_SET_SLOT_ENABLE,   en3,   3);
  return ok;
}

bool ChameleonUltra::setId(const CycleOption& opt, uint32_t id) {
  switch (opt.enc) {
    case ENC_EM410X: return setId_EM410X(id);
    case ENC_HID:    return setId_HID(opt, id);
    case ENC_MIFARE: return setId_Mifare(opt, id);
  }
  return false;
}

// EM410x: 5 raw bytes (40-bit ID). Swept value in the low bytes. CONFIRMED path.
bool ChameleonUltra::setId_EM410X(uint32_t id) {
  uint8_t d[5] = { 0x00,
                   (uint8_t)(id >> 24), (uint8_t)(id >> 16),
                   (uint8_t)(id >> 8),  (uint8_t)(id) };
  // Confirmed send: fire-and-forget (write-without-response) proved unreliable
  // here — some loads were dropped and the slot never updated.
  return sendAndLog(CMD_EM410X_SET_EMU_ID, d, 5);
}

// HID Prox: 13-byte payload — layout CONFIRMED from firmware hidprox.c:
//   [0]      format        (26 = H10301, 35 = Corporate 1000, 37 = H10304, ...)
//   [1..4]   facility_code (big-endian)
//   [5..9]   card_number   (40-bit, big-endian; [5] is the top byte)
//   [10]     issue_level
//   [11..12] OEM
bool ChameleonUltra::setId_HID(const CycleOption& opt, uint32_t cardNumber) {
  uint8_t d[13] = {
    (uint8_t)opt.hidFormat,
    (uint8_t)(opt.facilityCode >> 24),(uint8_t)(opt.facilityCode >> 16),
    (uint8_t)(opt.facilityCode >> 8), (uint8_t)(opt.facilityCode),
    0x00,                                            // card_number bits 32..39 (0 for a 32-bit sweep)
    (uint8_t)(cardNumber >> 24),(uint8_t)(cardNumber >> 16),
    (uint8_t)(cardNumber >> 8), (uint8_t)(cardNumber),
    0x00,                                            // issue level
    0x00, 0x00                                       // OEM
  };
  return sendAndLog(CMD_LF_HID_SET_EMU_ID, d, sizeof(d));
}

// MIFARE: set UID via anti-collision data — layout CONFIRMED from firmware:
//   uidlen[1] | uid[uidlen] | atqa[2] | sak[1] | atslen[1] | ats[atslen]
// cmd 4001, replies STATUS_SUCCESS. ATQA/SAK per row (4B: 0x0004/0x08, 7B: 0x0044/0x08).
bool ChameleonUltra::setId_Mifare(const CycleOption& opt, uint32_t uid) {
  uint8_t d[20]; uint8_t n = 0;
  uint8_t ul = opt.uidLen ? opt.uidLen : 4;
  d[n++] = ul;
  // right-align the swept value into the UID bytes (low bytes vary)
  for (int i = ul - 1; i >= 0; i--) d[n++] = (i < 4) ? (uint8_t)(uid >> (8 * i)) : 0x00;
  d[n++] = (uint8_t)(opt.atqa >> 8); d[n++] = (uint8_t)(opt.atqa & 0xFF);
  d[n++] = opt.sak;
  d[n++] = 0x00;                                     // atslen = 0 (no ATS)
  return sendAndLog(CMD_HF14A_SET_ANTI_COLL, d, n);
}
