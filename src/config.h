// =============================================================================
//  config.h  —  Build-time configuration for the RFID reader/monitoring test rig
// =============================================================================
//
//  WHAT THIS DEVICE IS
//  -------------------
//  A bench instrument. An ESP32-C3 connects over BLE to a Chameleon Ultra (CU)
//  and drives it to present a *configurable sequence* of emulated card IDs at a
//  reader you own, so you can observe how your reader / access controller / SIEM
//  responds (does it read, rate-limit, lock out, alert, and how fast?).
//
//  It is NOT a tool for discovering unknown valid credentials in the field. On a
//  bench you already know your enrolled IDs; the value is in the *response* of
//  the system under test, which the rig timestamps and logs over serial.
//
//  Use it only against equipment you own or are explicitly authorised to test.
//
//  HARDWARE TARGET
//  ---------------
//  Board : 01space / ABRobot "ESP32-C3 0.42 OLED" (ESP32-C3-FH4, RISC-V, BLE 5.0)
//  OLED  : 0.42", SSD1306-class, 72x40 visible, I2C.  *** MONOCHROME ***
//  LED   : onboard WS2812B RGB  -> colour-coded status states
//  Button: onboard BOOT button (GPIO9, strapping pin, usable as input post-boot)
// =============================================================================

#pragma once
#include <Arduino.h>

// -----------------------------------------------------------------------------
//  DEBUG — set to 1 to turn on verbose serial + on-connect diagnostics dump.
//  The diagnostics dump reads the CU's active slot, per-slot tag types and
//  enabled flags, and raw reply status for every command — this is how you
//  DISCOVER the real tag-type enum values for your firmware (see
//  docs/DISCOVERING_TAG_TYPES.md). Leave at 1 while bringing the rig up.
// -----------------------------------------------------------------------------
#define DEBUG 1

// -----------------------------------------------------------------------------
//  Pin map  (01space ESP32-C3 0.42 OLED — verify against your board revision)
// -----------------------------------------------------------------------------
#define PIN_I2C_SDA        5     // OLED SDA  (confirmed working on this board)
#define PIN_I2C_SCL        6     // OLED SCL
#define PIN_WS2812         2     // onboard RGB LED data (some revs use GPIO8 — confirm)
#define PIN_BUTTON         9     // onboard BOOT button, active-LOW
#define WS2812_COUNT       1

// -----------------------------------------------------------------------------
//  Chameleon Ultra target
// -----------------------------------------------------------------------------
#define CU_MATCH_NAME_PREFIX  "Chameleon"   // adv name prefix filter
#define CU_PIN_TO_MAC         ""            // "AA:BB:.." to pin one device; "" = nearest
#define CU_BLE_PASSKEY        123456        // used only if the CU has BLE pairing enabled

// Requested BLE connection interval (units of 1.25 ms). nRF peripherals often
// negotiate a SLOW interval to save power, which makes every command a slow
// round-trip and is the usual reason transmits look like 1-2 s. Requesting a
// tight interval after connect cuts per-transmit latency sharply.
#define BLE_CONN_MIN_1250US   12          // 15 ms
#define BLE_CONN_MAX_1250US   24          // 30 ms

// Set to 1 to actually request that interval after connecting. Left at 0 while
// bringing the rig up: if the board ever boot-loops or serial goes silent right
// after pairing, this call is the first thing to rule out. sendFast already
// removes the old per-ID blocking wait, so transmits are quick without it.
#define BLE_REQUEST_FAST_INTERVAL  0

// CLI "slot 8" == protocol slot index 7. This rig writes to CLI slot 8.
#define CU_SLOT_CLI           8
#define CU_SLOT_PROTO         (CU_SLOT_CLI - 1)   // -> 7, value sent on the wire

// Dwell: the gap between transmits — how long each emulated ID is held (and
// presented to the reader) before advancing. This is the global default; any
// CYCLE row may override it with its own dwellMs (0 = inherit this). It must
// stay ABOVE your reader's read-cycle time, or the reader won't finish a read
// before the ID changes. MEASURE that floor on your own bench — the DEBUG log
// prints the CU's swap time per command. No reader-timing presets are shipped
// here; set these from your own measurements. 500 ms is a safe starting point.
#define DWELL_MS_DEFAULT      500     // default ms between ID transmits

// -----------------------------------------------------------------------------
//  THE CYCLE LIST  —  the heart of the tool
// -----------------------------------------------------------------------------
//  One flat list of options. Each row = one (technology, format/variant) pair,
//  shown as two lines on the OLED and stepped through by the button. "ALL" mode
//  walks every *confirmed* row in turn; single mode locks to one row.
//
//  Adding a new card type later = add a row. The design absorbs the two hard
//  questions: each row carries its OWN cuTagType, so "is HID one tag-type or
//  several?" doesn't matter, and the card-number range is per-row because the
//  field width changes with format.
//
//  >>> cuTagType is firmware-version-specific. The values below are CONFIRMED
//      from ChameleonUltra firmware v2.3 (tag_specific_type_t in tag_base_type.h).
//      If you flash a different firmware, re-verify with DEBUG mode
//      (dumpDiagnostics) and set `confirmed = false` on any row you haven't
//      re-checked — ALL mode skips unconfirmed rows and single mode shows but
//      does not emulate them, so a stale value can't silently mislead a test.
// -----------------------------------------------------------------------------

enum FreqClass : uint8_t { FREQ_LF = 1, FREQ_HF = 2 };   // CU tag_sense_type_t; CONFIRM
enum Encoding  : uint8_t { ENC_EM410X, ENC_HID, ENC_MIFARE };

struct CycleOption {
  const char* techLabel;   // OLED line 1, e.g. "HID"
  const char* fmtLabel;    // OLED line 2, e.g. "26b H10301"
  uint16_t    cuTagType;   // tag_specific_type_t value (per-row, per-firmware)
  FreqClass   freq;        // LF / HF
  Encoding    enc;         // how the swept value is packed on the wire
  uint16_t    hidFormat;   // HID: format bit length (26/35/37/48); else 0
  uint32_t    facilityCode;// HID: site facility code (held fixed); else 0
  uint8_t     uidLen;      // MIFARE: UID length 4/7/10; else 0
  uint16_t    atqa;        // MIFARE: ATQA (e.g. 0x0004); else 0
  uint8_t     sak;         // MIFARE: SAK  (e.g. 0x08);  else 0
  uint32_t    idStart;     // sweep start (card number / ID), inclusive
  uint32_t    idEnd;       // sweep end, inclusive
  uint16_t    dwellMs;     // per-row transmit interval; 0 = use DWELL_MS_DEFAULT
  bool        confirmed;   // true once cuTagType is verified for your firmware
};

// Tag-type values — CONFIRMED from ChameleonUltra firmware v2.3.
// HID Prox is ONE tag type (200); the 26/35/37-bit *format* is carried in the
// HID emu-ID payload (see setId_HID), NOT as separate tag types. MIFARE 1K is
// 1001 for both 4- and 7-byte UID (UID length is set via anti-collision data).
#define CU_TAG_EM410X       100    // TAG_TYPE_EM410X
#define CU_TAG_HID_PROX     200    // TAG_TYPE_HID_PROX
#define CU_TAG_MF1_1K       1001   // TAG_TYPE_MIFARE_1024

// Legend:  tech      fmt            cuTagType        freq      enc         hidFmt fc  uidLen atqa    sak   start  end      dwell confirmed
// dwell = per-row transmit interval in ms; 0 means "use DWELL_MS_DEFAULT". Give a
// row its own value only if that card type needs a different pace on your bench,
// set from the CU swap time + reader read-cycle you MEASURE (not from datasheets).
static const CycleOption CYCLE[] = {
  { "EM410x", "40-bit",      CU_TAG_EM410X,   FREQ_LF,  ENC_EM410X,  0,   0,  0,     0,      0,    1,     1024,    0,    true },
  { "HID",    "26b H10301",  CU_TAG_HID_PROX, FREQ_LF,  ENC_HID,     26,  0,  0,     0,      0,    1,     65535,   0,    true },
  { "HID",    "35b Corp1K",  CU_TAG_HID_PROX, FREQ_LF,  ENC_HID,     35,  0,  0,     0,      0,    1,     1048575, 0,    true },
  { "MIFARE", "1K 4B UID",   CU_TAG_MF1_1K,   FREQ_HF,  ENC_MIFARE,  0,   0,  4,     0x0004, 0x08, 1,     1024,    0,    true },
  { "MIFARE", "1K 7B UID",   CU_TAG_MF1_1K,   FREQ_HF,  ENC_MIFARE,  0,   0,  7,     0x0044, 0x08, 1,     1024,    0,    true },
};
static const uint8_t CYCLE_COUNT = sizeof(CYCLE) / sizeof(CYCLE[0]);

// "ALL" mode (default at boot) walks every confirmed row in turn.
// Button cycles: ALL -> row0 -> row1 -> ... -> ALL
#define MODE_ALL_INDEX     0xFF

// -----------------------------------------------------------------------------
//  Serial logging (your test evidence)
// -----------------------------------------------------------------------------
#define SERIAL_BAUD        115200
#define LOG_EACH_ATTEMPT   1       // 1 = print "millis,tech,fmt,id" for every presented ID
