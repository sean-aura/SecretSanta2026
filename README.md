# RFID Reader / Monitoring Test Rig

An **ESP32-C3** bench instrument that drives a **Chameleon Ultra** over BLE to
present a *configurable sequence* of emulated card IDs at a reader you own, so
you can observe and log how your **reader / access controller / SIEM** responds —
does it read, rate-limit, lock out, and does your monitoring raise an alert, and
how fast?

> ### Scope & authorised use
> This is a lab instrument for testing equipment **you own or are explicitly
> authorised to test**. Its purpose is to characterise how security hardware and
> monitoring behave — not to discover unknown valid credentials in the field. On
> a bench you already know your enrolled IDs; the value is in the *system's
> response*, which the rig timestamps and logs. Use it accordingly.

---

## What it does

- Connects to the **nearest** advertising Chameleon Ultra (or a MAC you pin).
- **Confirms the link two ways** (see below) before it starts.
- Programs **CLI slot 8** and sequences IDs across a configurable range.
- Presents card types from a flat, extensible **cycle list** — each row is one
  (technology, format/variant) pair. Defaults to **ALL** mode: walk every
  *confirmed* row in turn, then repeat. A button cycles to single rows.
- Logs every presented ID over serial (`115200`) as `millis,tech,fmt,id` — that
  log, lined up against your reader/controller/SIEM, is your test evidence.

### Screen states (text-driven)

The 0.42" OLED is **monochrome**, so the screen *text* carries the state (the
WS2812B RGB LED mirrors it as a bonus). The flow is button-advanced:

| Screen | Meaning | Button press does |
|---|---|---|
| `Pair` | not connected | attempt pairing |
| `Pairing` | attempt in progress | — |
| `Ready` + version | paired, idle | start **ALL** mode |
| `ALL` + row | cycling every confirmed row | next: ALL → row0 → row1 → … → ALL |
| `<tech>` / `<fmt>` | single row running | next row |
| `Pair fail` | dropped or attempt failed | re-pair, then **resume** where it dropped |
| row + `UNCONFIRMED` | single row, tag type not verified | next row (not emulated) |

At boot it attempts to pair once (hands-free); on failure it rests on `Pair` and
a button press retries. A dropped link saves the current row + ID, shows
`Pair fail`, and a button press reconnects and **resumes from that exact point**.

### Connection confirmation

"Connected" means more than a BLE link — it means the CU is actually answering:

1. **Software round-trip** — the rig queries the CU's firmware version and waits
   for a valid reply before going green; the version is shown on the OLED.
2. **Visible handshake on the CU** — the rig cycles the Chameleon's active slot
   so its **own onboard LED row visibly sweeps**, then settles on slot 8. You see
   the Chameleon physically react to the pairing.

---

## Supported card types

The cycle list lives in `src/config.h`; physical-layer reference in
[`docs/CARD_TYPES.md`](docs/CARD_TYPES.md); how the tag-type values were obtained
in [`docs/DISCOVERING_TAG_TYPES.md`](docs/DISCOVERING_TAG_TYPES.md).

Pre-populated rows (tag-type values **confirmed for firmware v2.3**):

| Row | Freq | CU tag_type | Sweeps | Notes |
|---|---|---|---|---|
| EM410x 40-bit | LF | 100 | 5-byte ID | unauthenticated |
| HID 26b H10301 | LF | 200 | 16-bit card no. | 8-bit facility, fixed |
| HID 35b Corp1K | LF | 200 | 20-bit card no. | same tag type, format=35 |
| MIFARE 1K 4B UID | HF | 1001 | 4-byte UID | ATQA 0x0004 / SAK 0x08 |
| MIFARE 1K 7B UID | HF | 1001 | 7-byte UID | ATQA 0x0044 / SAK 0x08 |

HID Prox is a **single** tag type (200); the 26/35/37-bit format is carried in
the emu-ID payload, so adding a format = adding a row, not a new type. Add any
new card type the same way — one row. On different firmware, re-verify the
tag_type values (see the discovery doc) and set `confirmed=false` until you do.

---

## Hardware

- **ESP32-C3 "0.42 OLED"** board (01space / ABRobot and clones): SSD1306-class
  72×40 OLED (I²C), onboard WS2812B RGB LED, onboard BOOT button.
- **Chameleon Ultra** on current RfidResearchGroup firmware.
- No wiring between them — they talk over BLE. Full pinout and the colour-TFT
  alternative are in [`docs/HARDWARE.md`](docs/HARDWARE.md).

---

## Build & flash

**PlatformIO (recommended):**
```bash
pio run -t upload       # build + flash
pio device monitor      # serial log @ 115200
```

**Arduino IDE:** fully supported — see
[`docs/MIGRATION_ARDUINO_TO_PLATFORMIO.md`](docs/MIGRATION_ARDUINO_TO_PLATFORMIO.md)
for the exact board settings and library list, and for moving either direction.

Libraries (pinned in `platformio.ini`): U8g2, Adafruit NeoPixel, NimBLE-Arduino.

---

## Status: confirmed vs. to-tune

Thanks to the v2.3 firmware source, the hard values are **confirmed**, not guessed:

- **BLE UUIDs** — standard Nordic UART; confirmed working against a real CU.
- **Tag-type values** (`config.h`) — from `tag_specific_type_t`, firmware v2.3.
- **Command codes + payload layouts** — from the firmware handlers (EM410x `5000`,
  HID `5002` / 13-byte, HF14A anti-coll `4001`, slot/info commands).
- **Success status** — emu-set + slot commands reply `STATUS_SUCCESS` (`0x68`);
  the rig checks for it. (A common mistake, including in the scratch sketch this
  grew from, is expecting `0x40` back from the EM410x set — that's a *reader* status.)

Still genuinely yours to set/tune on the bench:

1. **Dwell time** (`config.h DWELL_MS_DEFAULT`) — measure your reader's minimum
   reliable read window and set above it. Not a bug; a measurement.
2. **WS2812 LED data pin** (`config.h PIN_WS2812`) — GPIO2 vs GPIO8 on some board
   revisions. If the status LED never lights, that's the one to change.
3. **If you flash different firmware** — re-verify tag-type values with DEBUG
   mode (`dumpDiagnostics` prints them) and flip `confirmed` back on per row.

---

## Prior art / credits

Useful references, especially for the values above:

- **`rennancockles/esp-chameleonultra`** — Arduino/ESP32 library for the Chameleon
  Ultra (NimBLE). Closest prior art; good source for confirmed UUIDs/framing.
- **`taichunmin/chameleon-ultra.js`** — reference client (WebBLE/WebSerial) with
  the authoritative `TagType` / `FreqType` enums and command methods.
- **`RfidResearchGroup/ChameleonUltra`** — official firmware, CLI, and the
  [protocol spec](https://rfidresearchgroup.github.io/ChameleonUltra/protocol.html).
- **`mischif/chameleon-rf`** — Python client for Chameleon Lite/Ultra.
- **`h2zero/NimBLE-Arduino`** — the BLE stack (see its `NimBLE_Client` example).
- **`peff74/esp32-c3_oled`** — Arduino examples for this exact OLED board.

The tag-type values, command codes and payload layouts in this project were
confirmed directly against the **ChameleonUltra firmware v2.3 source**
(`tag_base_type.h`, `data_cmd.h`, `app_cmd.c`, `app_status.h`).

---

## Repository layout
```
├── platformio.ini
├── README.md
├── src/
│   ├── config.h              # DEBUG flag, pins, the cycle list, tag-type values
│   ├── chameleon_ultra.h/.cpp# BLE central + framing + confirmation + discovery
│   └── main.cpp              # state machine, OLED, RGB LED, button, sequencer
└── docs/
    ├── CARD_TYPES.md         # per-type physical-layer reference
    ├── DISCOVERING_TAG_TYPES.md  # reading tag_type values off your own CU
    ├── HARDWARE.md           # BOM, pinout, display rationale, TFT alternative
    └── MIGRATION_ARDUINO_TO_PLATFORMIO.md
```
