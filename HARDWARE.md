# Hardware

## Bill of materials
- **ESP32-C3 "0.42 OLED" board** (01space / ABRobot and clones). ESP32-C3-FH4,
  RISC-V @ 160 MHz, Wi-Fi + BLE 5.0, 4 MB flash. Integrates:
  - a **0.42" OLED**, SSD1306-class, **72×40 visible**, I²C
  - an onboard **WS2812B RGB LED**
  - an onboard **BOOT button**
- **Chameleon Ultra** (v3 here), charged, on current RfidResearchGroup firmware.
- A USB-C (or micro-USB, depending on board rev) cable.
- For actual testing: the **reader / access controller you own**, on a bench.

No wiring is required between the ESP32 and the Chameleon — they talk over BLE.
Everything the firmware uses (display, LED, button) is on the ESP32 board itself.

## Pin map (as used in `config.h`)
| Function | GPIO | Notes |
|---|---|---|
| OLED SDA | 5 | I²C |
| OLED SCL | 6 | I²C |
| WS2812B data | 2 | some board revs use GPIO8 — confirm yours |
| BOOT button | 9 | strapping pin, active-LOW, usable as input after boot |

> Pin assignments vary slightly between board revisions and clones. If the OLED
> stays blank or the LED never lights, verify SDA/SCL and the WS2812 data pin for
> your specific board (an I²C scan sketch and the vendor pinout will confirm them).

## Why the status colours are on the LED, not the screen

Your spec asked for colour-coded screen states (blue *Start*, orange *Pair*,
green run, red switch). That board's **OLED is monochrome** — an SSD1306-class
panel drives single-colour pixels only, so coloured backgrounds are not possible
on it.

This firmware therefore splits the job the way the hardware allows:
- **WS2812B RGB LED** carries the status colour (blue / orange / green / red).
- **OLED** shows the **bold, centred card-type text** (`ALL`, `EM410X`, `HID`,
  `MIFARE`).

This matches your four states exactly and uses only hardware already on the board.

### If you want colour *on the screen*
Swap the display for a small colour **TFT** (e.g. ST7735 0.96"/1.14", or ST7789
1.14"/1.3", SPI). Then full coloured backgrounds with centred text are possible.
That changes:
- the display library (e.g. `TFT_eSPI` or `Adafruit_ST7735` instead of `U8g2`),
- the wiring (SPI: SCK/MOSI/CS/DC/RST instead of I²C), and
- `showText()` / `setLed()` in `main.cpp` (draw a filled coloured rect + text
  instead of setting the LED).
The BLE, Chameleon, sequencing and button logic are unchanged. Open an issue /
ask if you want this variant and it can be added as a second build env.
