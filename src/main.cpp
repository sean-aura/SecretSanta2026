// =============================================================================
//  main.cpp  —  RFID reader / monitoring test rig  (ESP32-C3 + Chameleon Ultra)
// =============================================================================
//
//  The OLED is monochrome, so the *text* carries the state (the RGB LED mirrors
//  it as a bonus). The flow is button-advanced:
//
//    "Pair"      not connected        -> press: attempt pairing ("Pairing")
//    "Pairing"   attempt in progress  -> success: "Ready"   fail: "Pair"
//    "Ready"     paired, idle         -> press: start ALL mode
//    "ALL"/row   running              -> press: ALL -> row0 -> row1 -> ... -> ALL
//    "Pair fail" dropped / failed     -> press: re-pair, then RESUME where it
//                                        dropped (same row + ID)
//
//  Default start is ALL: walk every *confirmed* row in turn. Each presented ID
//  is logged as "millis,tech,fmt,id" — that is your test evidence.
// =============================================================================

#include <Arduino.h>
#include <Wire.h>
#include <U8g2lib.h>
#include <Adafruit_NeoPixel.h>
#include "config.h"
#include "chameleon_ultra.h"

U8G2_SSD1306_72X40_ER_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
Adafruit_NeoPixel led(WS2812_COUNT, PIN_WS2812, NEO_GRB + NEO_KHZ800);

// --- Status LED (mirrors the screen; optional eye-candy) ----------------------
enum LedState { LED_PAIR, LED_PAIRING, LED_READY, LED_SWITCH };
static void setLed(LedState s) {
  switch (s) {
    case LED_PAIR:    led.setPixelColor(0, led.Color(90, 35, 0 )); break; // orange
    case LED_PAIRING: led.setPixelColor(0, led.Color(0,  0,  80)); break; // blue
    case LED_READY:   led.setPixelColor(0, led.Color(0,  80, 0 )); break; // green
    case LED_SWITCH:  led.setPixelColor(0, led.Color(90, 0,  0 )); break; // red
  }
  led.show();
}

// --- OLED: up to three centred lines in the 72x40 window ----------------------
static void screen(const char* l1, const char* l2 = nullptr, const char* l3 = nullptr) {
  oled.clearBuffer();
  oled.setFontMode(1);
  oled.setFont(u8g2_font_helvB12_tr);
  int w = oled.getStrWidth(l1);
  oled.drawStr((72 - w) / 2 < 0 ? 0 : (72 - w) / 2, 15, l1);
  if (l2) {
    oled.setFont(u8g2_font_5x8_tr);
    int w2 = oled.getStrWidth(l2);
    oled.drawStr((72 - w2) / 2 < 0 ? 0 : (72 - w2) / 2, 27, l2);
  }
  if (l3) {
    oled.setFont(u8g2_font_4x6_tr);
    int w3 = oled.getStrWidth(l3);
    oled.drawStr((72 - w3) / 2 < 0 ? 0 : (72 - w3) / 2, 38, l3);
  }
  oled.sendBuffer();
}

// --- Phases -------------------------------------------------------------------
enum Phase { PH_PAIR, PH_PAIRING, PH_READY, PH_RUNNING, PH_PAIRFAIL };
static Phase phase = PH_PAIR;

// --- Sequencer state ----------------------------------------------------------
static uint8_t  modeSelector = MODE_ALL_INDEX;
static uint8_t  seqIndex     = 0;
static uint32_t seqId        = 0;
static uint32_t lastStepMs   = 0;
static bool     running      = false;
static uint8_t  cuMaj = 0, cuMin = 0;

// Saved place for resume-after-reconnect.
static bool     hadSession = false;
static uint8_t  savedMode, savedIndex;
static uint32_t savedId;

// Effective transmit interval for the active row (per-row override, else global).
static uint32_t activeDwell() {
  uint16_t d = CYCLE[seqIndex].dwellMs;
  return d ? (uint32_t)d : (uint32_t)DWELL_MS_DEFAULT;
}

static uint8_t nextConfirmedFrom(uint8_t start) {
  for (uint8_t i = 0; i < CYCLE_COUNT; i++) {
    uint8_t idx = (start + i) % CYCLE_COUNT;
    if (CYCLE[idx].confirmed) return idx;
  }
  return 0xFF;
}

// Begin emulating one row. isAll controls the on-screen label.
static void enterRow(uint8_t idx, bool isAll, const char* note) {
  const CycleOption& o = CYCLE[idx];
  seqIndex = idx;
  seqId    = o.idStart;
  setLed(LED_SWITCH);
  if (isAll) screen("ALL", o.techLabel, o.fmtLabel);
  else       screen(o.techLabel, o.fmtLabel, note);
  if (cu.isConnected()) {
    cu.prepareSlot(o);
    cu.setId(o, seqId);
#if DEBUG
    if (o.enc == ENC_EM410X) cu.debugReadbackEM410X();   // confirm the ID loaded
#endif
  }
  Serial.printf("[ROW] %s / %s  range %lu..%lu\n",
                o.techLabel, o.fmtLabel, (unsigned long)o.idStart, (unsigned long)o.idEnd);
  delay(200);
  setLed(LED_READY);
  running = true;
  phase   = PH_RUNNING;
  lastStepMs = millis();
}

// Enter/refresh the current modeSelector (ALL or a single row).
static void applyMode() {
  running = false;
  if (modeSelector == MODE_ALL_INDEX) {
    uint8_t idx = nextConfirmedFrom(0);
    if (idx == 0xFF) { setLed(LED_SWITCH); screen("ALL", "no types", "confirm"); phase = PH_RUNNING; return; }
    enterRow(idx, true, nullptr);
  } else {
    const CycleOption& o = CYCLE[modeSelector];
    if (!o.confirmed) {
      setLed(LED_SWITCH);
      screen(o.techLabel, o.fmtLabel, "UNCONFIRMED");
      Serial.printf("[ROW] %s / %s UNCONFIRMED — not emulating\n", o.techLabel, o.fmtLabel);
      phase = PH_RUNNING;
      return;
    }
    enterRow(modeSelector, false, "run");
  }
}

static void stepSequence() {
  const CycleOption& o = CYCLE[seqIndex];
#if LOG_EACH_ATTEMPT
  Serial.printf("%lu,%s,%s,%lu\n", (unsigned long)millis(),
                o.techLabel, o.fmtLabel, (unsigned long)seqId);
#endif
  cu.setId(o, seqId);

  if (seqId >= o.idEnd) {
    if (modeSelector == MODE_ALL_INDEX) {
      uint8_t nxt = nextConfirmedFrom((seqIndex + 1) % CYCLE_COUNT);
      enterRow(nxt == 0xFF ? seqIndex : nxt, true, nullptr);
    } else {
      seqId = o.idStart;
    }
  } else {
    seqId++;
  }
}

// --- Pairing ------------------------------------------------------------------
// resume=true means a running session was interrupted; on success we continue
// from where it dropped instead of returning to the idle "Ready" screen.
static void doPair(bool resume) {
  phase = PH_PAIRING;
  setLed(LED_PAIRING);
  screen("Pairing", "scanning");
  Serial.println("[BLE] pairing attempt...");

  bool ok = cu.connectNearest(5) && cu.pingVersion(cuMaj, cuMin);
  if (!ok) {
    cu.disconnect();
    setLed(LED_PAIR);
    if (resume) { phase = PH_PAIRFAIL; screen("Pair fail", "press btn"); }
    else        { phase = PH_PAIR;     screen("Pair", "press btn"); }
    Serial.println("[BLE] pairing failed.");
    return;
  }
  Serial.printf("[CU] confirmed, firmware v%u.%u\n", cuMaj, cuMin);

  if (resume && hadSession) {
    // Reconnected mid-run: restore and carry on from the saved position.
    modeSelector = savedMode;
    const CycleOption& o = CYCLE[savedIndex];
    seqIndex = savedIndex;
    seqId    = savedId;
    setLed(LED_SWITCH);
    if (modeSelector == MODE_ALL_INDEX) screen("ALL", o.techLabel, "resume");
    else                                screen(o.techLabel, o.fmtLabel, "resume");
    cu.prepareSlot(o);
    cu.setId(o, seqId);
    Serial.printf("[CU] resumed at %s/%s id=%lu\n", o.techLabel, o.fmtLabel, (unsigned long)seqId);
    delay(200);
    setLed(LED_READY);
    running = true;
    phase = PH_RUNNING;
    lastStepMs = millis();
    return;
  }

  // First-time success: visible handshake + (DEBUG) diagnostics, then idle.
  setLed(LED_SWITCH);
  screen("CU OK", "handshake");
  cu.handshakeLightShow();
#if DEBUG
  cu.dumpDiagnostics();
#endif
  char ver[16]; snprintf(ver, sizeof(ver), "v%u.%u", cuMaj, cuMin);
  setLed(LED_READY);
  phase = PH_READY;
  screen("Ready", ver, "press btn");
}

// --- Button (debounced falling edge) -----------------------------------------
static bool buttonPressed() {
  static bool last = HIGH; static uint32_t t = 0;
  bool now = digitalRead(PIN_BUTTON);
  if (now != last && millis() - t > 40) {
    t = millis(); last = now;
    if (now == LOW) return true;
  }
  last = now;
  return false;
}

// =============================================================================
void setup() {
  Serial.begin(SERIAL_BAUD);
  // Native-USB C3: wait briefly for the host to open the CDC port so the first
  // lines aren't lost. Bounded so the rig still runs with no monitor attached.
  for (uint32_t t = millis(); !Serial && millis() - t < 3000; ) delay(10);
  delay(100);
  Serial.println("\n[boot] rfid-test-rig starting");
  pinMode(PIN_BUTTON, INPUT_PULLUP);

  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  oled.setI2CAddress(0x3C << 1);
  oled.begin();

  led.begin();
  led.setBrightness(60);

  // Rest at "Pair" and attempt once so power-up is hands-free; if it fails you
  // land on "Pair" and a button press retries.
  setLed(LED_PAIR);
  screen("Pair", "press btn");
  doPair(false);
}

void loop() {
  // Link-loss handling.
  if (!cu.isConnected()) {
    if (phase == PH_RUNNING) {
      hadSession = true; savedMode = modeSelector; savedIndex = seqIndex; savedId = seqId;
      running = false; phase = PH_PAIRFAIL;
      setLed(LED_PAIR); screen("Pair fail", "press btn");
      Serial.println("[BLE] link lost mid-run; saved position.");
    } else if (phase == PH_READY) {
      phase = PH_PAIR;
      setLed(LED_PAIR); screen("Pair", "press btn");
    }
  }

  if (buttonPressed()) {
    switch (phase) {
      case PH_PAIR:     doPair(false); break;
      case PH_PAIRFAIL: doPair(hadSession); break;
      case PH_READY:    modeSelector = MODE_ALL_INDEX; applyMode(); break;  // -> ALL
      case PH_RUNNING:
        if (modeSelector == MODE_ALL_INDEX)        modeSelector = 0;
        else if (modeSelector + 1 >= CYCLE_COUNT)  modeSelector = MODE_ALL_INDEX;
        else                                       modeSelector++;
        applyMode();
        break;
      case PH_PAIRING:  break;                      // ignore presses mid-attempt
    }
  }

  if (phase == PH_RUNNING && running && millis() - lastStepMs >= activeDwell()) {
    lastStepMs = millis();
    stepSequence();
  }
}
