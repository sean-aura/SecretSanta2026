# Migrating between Arduino IDE and PlatformIO

This project is written in the **Arduino framework**, so the *same source code*
builds under both the Arduino IDE and PlatformIO. What differs is the project
layout, how libraries and the board are managed, and how you flash. This guide
covers moving **both** directions.

> TL;DR recommendation: use **PlatformIO** for this repo. It pins exact library
> versions in `platformio.ini`, so anyone who clones the public repo gets a
> reproducible build instead of "works on my machine". The Arduino IDE path is
> fully supported below for people who prefer it.

---

## 1. The key structural difference

| | Arduino IDE | PlatformIO |
|---|---|---|
| Entry file | `*.ino` sketch (folder name == sketch name) | `src/main.cpp` |
| Extra files | `.h`/`.cpp` beside the `.ino` | anything under `src/` |
| Libraries | installed globally in the IDE | declared per-project in `platformio.ini` |
| Board/flags | chosen in GUI menus (not version-controlled) | in `platformio.ini` (version-controlled) |
| Build/flash | Verify / Upload buttons | `pio run` / `pio run -t upload` |

The Arduino IDE requires the main sketch to be a `.ino` whose name matches its
folder. PlatformIO uses plain C++ (`main.cpp`) and treats `.ino` as C++ anyway.

---

## 2. PlatformIO -> Arduino IDE  (this repo as-is into the IDE)

1. **Install the ESP32 core** in the Arduino IDE:
   *File -> Preferences -> Additional Boards Manager URLs*, add
   `https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json`,
   then *Tools -> Board -> Boards Manager* -> install **esp32 by Espressif**.

2. **Recreate the sketch folder.** Arduino needs `main.ino` in a folder of the
   same name. Create a folder `rfid_test_rig/` and copy in:
   - rename `src/main.cpp` -> `rfid_test_rig.ino`
   - copy `src/config.h`, `src/chameleon_ultra.h`, `src/chameleon_ultra.cpp`
     alongside it (flat — the IDE does not use `src/`).

3. **Install the libraries** (match the versions in `platformio.ini`) via
   *Tools -> Manage Libraries*:
   - `U8g2` by oliver
   - `Adafruit NeoPixel`
   - `NimBLE-Arduino` by h2zero

4. **Select the board**: *Tools -> Board -> ESP32 Arduino -> "ESP32C3 Dev Module"*.
   Then set, to match `platformio.ini`'s `build_flags`:
   - *USB CDC On Boot*: **Enabled**  (so the Serial Monitor works over native USB)
   - *Upload Speed*: 921600
   - leave flash/partition at defaults.

5. **Upload**, then open *Tools -> Serial Monitor* at **115200**.

> The `build_flags` in `platformio.ini` map to these Tools-menu items. Anything
> you set in the menus is NOT saved in the repo, which is exactly why PlatformIO
> is preferred for a shared project.

---

## 3. Arduino IDE -> PlatformIO  (general recipe)

If you start a sketch in the IDE and want to bring it here:

1. Install PlatformIO (VS Code extension, or `pip install platformio` for the CLI).
2. `pio project init --board esp32-c3-devkitm-1`
3. Move the sketch body into `src/main.cpp`. A `.ino` works too, but `.cpp` is
   cleaner. Keep `#include <Arduino.h>` at the top (the IDE injects this for you;
   PlatformIO does not).
4. Move helper `.h`/`.cpp` into `src/`.
5. Translate each installed library into a `lib_deps` line, **with a version**:
   ```ini
   lib_deps =
       olikraus/U8g2 @ ^2.35.19
       adafruit/Adafruit NeoPixel @ ^1.12.3
       h2zero/NimBLE-Arduino @ ^1.4.2
   ```
   Find a library's registry name with `pio pkg search <name>`.
6. Translate Tools-menu choices into `build_flags` / `board_build.*` keys.
   The USB-CDC-on-boot and USB-mode flags are already in `platformio.ini`.
7. `pio run -t upload && pio device monitor`.

---

## 4. ESP32-C3 flashing gotchas (both toolchains)

- **No serial port appears / upload fails**: put the board in download mode —
  hold **BOOT**, tap **RESET**, release BOOT — then upload. Needed on some C3
  boards after a crash or deep sleep.
- **Serial Monitor is silent but the board runs**: the `ARDUINO_USB_CDC_ON_BOOT`
  flag (PlatformIO) / *USB CDC On Boot = Enabled* (IDE) is missing. Native-USB C3
  boards route `Serial` through USB-CDC, not a UART bridge.
- **Port busy**: close the other toolchain's monitor. The IDE and `pio device
  monitor` cannot hold the same port at once.
- **Driver**: native-USB boards enumerate as a USB CDC device (no CH340/CP210x
  driver needed). Boards with a bridge chip do need that vendor driver.

---

## 5. Which should *you* use?

- Collaborating / public repo / CI / reproducible builds -> **PlatformIO**.
- Quick one-off tweak on a machine that already has the Arduino IDE -> the IDE
  path in section 2 is fine.

Either way the firmware is identical; only the scaffolding around it changes.
