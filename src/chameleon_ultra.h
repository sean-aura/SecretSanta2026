// =============================================================================
//  chameleon_ultra.h  —  BLE-central driver + command framing for Chameleon Ultra
// =============================================================================
//
//  Transport : BLE (ESP32-C3 as central) over the Nordic-UART service.
//  Framing   : LRC-checksummed packets, written in 20-byte BLE chunks; replies
//              may span several notifications and are reassembled.
//  Protocol  : https://rfidresearchgroup.github.io/ChameleonUltra/protocol.html
//
//  The transport/framing here was validated against a working ESP32<->CU sketch:
//  standard NUS UUIDs, 20-byte chunked writes, multi-notification reassembly,
//  and a secure-pairing fallback (default passkey) are all confirmed-good.
// =============================================================================

#pragma once
#include <Arduino.h>
#include "config.h"

class ChameleonUltra {
public:
  bool connectNearest(uint32_t scanSeconds = 5);
  bool isConnected();
  void disconnect();

  // Liveness: round-trips GET_APP_VERSION. A valid reply proves the link
  // end-to-end (not merely BLE-connected). Fills the firmware version.
  bool pingVersion(uint8_t& major, uint8_t& minor, uint32_t timeoutMs = 2000);

  // Visible confirmation ON THE CU: cycles its active slot so the onboard LED
  // row sweeps, then returns to CLI slot 8.
  void handshakeLightShow();

  // Program CLI slot 8 for this option's type and enable it. Call on type switch.
  bool prepareSlot(const CycleOption& opt);

  // Push one swept value, encoded per the option (EM410x / HID / MIFARE).
  bool setId(const CycleOption& opt, uint32_t id);

  // ---- Discovery / diagnostics (DEBUG) -------------------------------------
  // Reads active slot, per-slot HF/LF tag types, and enabled flags, and prints
  // them. This is how you read the REAL tag_specific_type_t values for your
  // firmware: set a slot's type in the official app, then call this.
  void dumpDiagnostics();

  // Read the HF and LF tag-type integers the firmware reports for one slot.
  bool readSlotTagTypes(uint8_t slotProto, uint16_t& hfType, uint16_t& lfType);

  // DEBUG: read the active slot's EM410x ID back out, to prove the load landed.
  void debugReadbackEM410X();

private:
  // Core transport. Sends a command (20-byte chunked) and waits for the reply
  // frame to that command. Returns true if a well-formed reply arrived; fills
  // status + payload. Does NOT judge the status value — the caller/logs do.
  bool sendCommand(uint16_t cmd, const uint8_t* data, uint16_t len,
                   uint16_t& outStatus, uint8_t* outPayload, size_t cap,
                   size_t& outLen, uint32_t timeoutMs = 2500);

  // Confirmed send: waits for the reply and checks STATUS_SUCCESS. Used for
  // slot prep / mode / handshake where we want to know it landed.
  bool sendAndLog(uint16_t cmd, const uint8_t* data, uint16_t len);

  // Fire-and-forget write (no reply wait). NOT used for per-ID loads: on this CU
  // the per-ID set must be confirmed (sendAndLog) or writes get dropped and the
  // slot never updates. Kept for reference/experiments only.
  bool sendFast(uint16_t cmd, const uint8_t* data, uint16_t len);

  bool setId_EM410X(uint32_t id);
  bool setId_HID(const CycleOption& opt, uint32_t cardNumber);
  bool setId_Mifare(const CycleOption& opt, uint32_t uid);
};

extern ChameleonUltra cu;
