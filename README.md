# RFID Reader / Monitoring Test Rig

A portable bench instrument for exercising physical-access card readers and the
monitoring behind them. An **ESP32-C3** connects over Bluetooth LE to a
**Chameleon Ultra** and drives it to present a configurable sequence of emulated
card IDs at a reader, while logging every presented ID over serial. Lining that
log up against the reader, access controller, or SIEM shows how the system
responds — whether it reads, rate-limits, locks out, and whether (and how fast)
monitoring raises an alert.

> ### Scope and authorised use
> This is a lab instrument for testing equipment **you own or are explicitly
> authorised to test**. Its purpose is to characterise how access-control
> hardware and monitoring behave — not to discover unknown live credentials. On
> a bench the enrolled IDs are known; the value is in the system's *response*,
> which the rig timestamps and logs.

---

## What it does

- Connects to the nearest advertising Chameleon Ultra (or a pinned MAC) over BLE.
- Programs **CLI slot 8** and emulates a card from a configurable **cycle list**.
- Steps through a range of card IDs at a configurable interval, logging each as
  `millis,tech,fmt,id` over serial at 115200 baud.
- Cycles card technologies/formats on a button press; an **ALL** mode walks every
  configured type in turn.
- Shows state on the onboard display and RGB LED, and (in DEBUG) prints the
  Chameleon's command round-trips for timing and verification.

## How it works

```
  ESP32-C3                         Chameleon Ultra                 Reader
  --------                         ---------------                 ------
  cycle list ──BLE(NimBLE)──▶ slot 8: tag type + ID  ──RF──▶ reads emulated card
  (config.h)   set/load cmds       (emulates autonomously)        │
  serial log ◀── round-trips ──    responds to reader field       ▼
                                                           controller / SIEM
```

The ESP32 is a BLE **central**; the Chameleon is the peripheral. Communication
uses the Chameleon's Nordic-UART-style service and its LRC-checksummed command
protocol (frames written in 20-byte chunks; replies reassembled across
notifications). The ESP32 never triggers a transmit directly — once a slot is
enabled and an ID is loaded, the Chameleon emulates it autonomously and answers
any reader in its field. The firmware's job is only to **arm the slot** and
**load each ID** in sequence; the reader and the Chameleon handle the RF exchange
between themselves.

The card list is a flat table in `config.h`. Each row is one
`(technology, format/variant)` pair carrying its own Chameleon tag-type value,
frequency, ID encoding, and sweep range, so adding a card type is adding a row.

## Supported card types

| Row | Freq | Tag type | Sweeps |
|---|---|---|---|
| EM410x 40-bit | LF 125 kHz | 100 | 5-byte ID |
| HID Prox 26-bit (H10301) | LF 125 kHz | 200 | 16-bit card number |
| HID Prox 35-bit (Corporate 1000) | LF 125 kHz | 200 | 20-bit card number |
| MIFARE Classic 1K, 4-byte UID | HF 13.56 MHz | 1001 | 4-byte UID |
| MIFARE Classic 1K, 7-byte UID | HF 13.56 MHz | 1001 | 7-byte UID |

Tag-type values and command/payload layouts match ChameleonUltra firmware v2.3.
HID Prox is a single tag type (200); the 26/35/37-bit format is carried in the
emulation payload, so each format is a separate row sharing that tag type. For
physical-layer reference see [`docs/CARD_TYPES.md`](docs/CARD_TYPES.md); for how
tag-type values are verified on a device see
[`docs/DISCOVERING_TAG_TYPES.md`](docs/DISCOVERING_TAG_TYPES.md).

## Hardware

- **ESP32-C3 "0.42 OLED" board** (01space / ABRobot and clones): ESP32-C3-FH4,
  BLE 5.0, with an onboard **72×40 SSD1306 OLED** (monochrome, I²C), a
  **WS2812B RGB LED**, and a **BOOT button**.
- **Chameleon Ultra** on current RfidResearchGroup firmware.
- A USB cable, and the reader/controller under test.

No wiring between the boards — they communicate over BLE. Full pinout and the
colour-display alternative are in [`docs/HARDWARE.md`](docs/HARDWARE.md).

## Controls and screen

The OLED is monochrome, so the screen text carries the state (the RGB LED mirrors
it). The button advances through states:

| Screen | Meaning | Button press |
|---|---|---|
| `Pair` | not connected | attempt pairing |
| `Pairing` | attempt in progress | — |
| `Ready` + version | paired, idle | start **ALL** mode |
| `ALL` + row | cycling every confirmed row | next: ALL → row0 → row1 → … → ALL |
| `<tech>` / `<fmt>` | one row running | next row |
| `Pair fail` | dropped or failed | re-pair, then resume where it dropped |

At boot it attempts to pair once. A dropped link saves the current row and ID,
shows `Pair fail`, and a button press reconnects and resumes from that point.

## Configuration (`src/config.h`)

- **`CYCLE[]`** — the card list. Edit a row's `idStart`/`idEnd` to scope the
  sweep; set `confirmed = false` on any row whose tag-type value you have not
  verified for your firmware (unconfirmed rows are shown but not emulated).
- **`DWELL_MS_DEFAULT`** — the interval between transmits; any row may override
  it with its own `dwellMs`. See *Tuning* below.
- **`DEBUG`** — `1` prints verbose serial, an on-connect diagnostics dump
  (active slot, per-slot tag types, enabled flags), and per-command timing.
- **`PIN_*`** — board pins; adjust if your board revision differs.
- **`BLE_CONN_MIN/MAX_1250US`** — requested BLE connection interval.

## Build and deploy

### PlatformIO (recommended)
```bash
pio run -t upload       # build + flash
pio device monitor      # serial log at 115200
```
Dependencies (U8g2, Adafruit NeoPixel, NimBLE-Arduino 2.x) are pinned in
`platformio.ini` and fetched automatically.

### Arduino IDE
Install the ESP32 core and the three libraries, select **ESP32C3 Dev Module**
with **USB CDC On Boot: Enabled**, and upload. Full board settings and the file
layout for the IDE are in
[`docs/MIGRATION_ARDUINO_TO_PLATFORMIO.md`](docs/MIGRATION_ARDUINO_TO_PLATFORMIO.md).

### First-run checklist
1. Flash with `DEBUG 1` (the default).
2. Power on near the Chameleon; it pairs and shows `Ready`.
3. Press the button to start **ALL** mode; watch the serial log.
4. Hold the board at the reader under test and correlate the log with the
   reader/controller/SIEM.

## Tuning the transmit interval

Each ID is presented for one dwell period, so dwell should sit just above the
reader's read-cycle time. Measure, don't guess:

- With DEBUG on, each command logs its round-trip (`[CU] cmd=… sent in …ms`);
  that is the Chameleon's own floor on your link.
- The gap between accepted reads in your reader/controller log is that reader's
  read cycle.
- Set `DWELL_MS_DEFAULT` (or a per-row `dwellMs`) to roughly
  `max(reader_cycle, cu_floor)` plus a margin.

Each per-ID load is a confirmed round-trip to the Chameleon (fire-and-forget
writes proved unreliable — the slot would not always update, so the reader read
nothing). If transmits are slower than you want, the fix is the BLE connection
interval, not skipping the confirmation: set `BLE_REQUEST_FAST_INTERVAL 1` in
`config.h` to ask the Chameleon for a tight interval, which shrinks every
round-trip while keeping the delivery guarantee.

## Repository layout
```
├── platformio.ini
├── README.md
├── LICENSE
├── src/
│   ├── config.h               # cycle list, pins, dwell, DEBUG, BLE interval
│   ├── chameleon_ultra.h/.cpp # BLE central, command framing, diagnostics
│   └── main.cpp               # state machine, display, LED, button, sequencer
└── docs/
    ├── CARD_TYPES.md
    ├── DISCOVERING_TAG_TYPES.md
    ├── HARDWARE.md
    └── MIGRATION_ARDUINO_TO_PLATFORMIO.md
```

## References

- [RfidResearchGroup/ChameleonUltra](https://github.com/RfidResearchGroup/ChameleonUltra)
  — firmware, CLI, and [protocol spec](https://rfidresearchgroup.github.io/ChameleonUltra/protocol.html).
- [taichunmin/chameleon-ultra.js](https://github.com/taichunmin/chameleon-ultra.js)
  — reference client with the tag-type and frequency enums.
- [h2zero/NimBLE-Arduino](https://github.com/h2zero/NimBLE-Arduino) — the BLE stack.

## License

MIT — see [`LICENSE`](LICENSE). Published for authorised security testing of
equipment you own or have permission to test.
