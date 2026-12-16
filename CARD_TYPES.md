# Supported card types — reference

This is neutral, physical-layer reference material: carrier frequency, the
governing standard, and the ID structure you need in order to configure a
sequencing range in `config.h`. It is **not** a ranking of which technologies
are easy to defeat, and it deliberately does not provide tuned attack timings —
see [*On read timing*](#on-read-timing) below for why, and what to do instead.

All of these are **standards**, not RFCs (RFCs are IETF/internet protocols).
The relevant bodies are ISO/IEC and the chip/format vendors (EM Microelectronic,
HID Global).

---

## Low frequency — 125 kHz

LF tags use a 125 kHz carrier and are read at close range. They are simple,
unauthenticated identifiers (no on-card cryptography), which is why the "ID" is
just a number you set.

### EM410x (EM4100 family)
- **Carrier**: 125 kHz
- **Standard**: de-facto EM Microelectronic EM4100/EM4102 (no ISO number)
- **Modulation / bit rate**: Manchester, typically carrier ÷ 64 (~1.95 kbit/s)
- **ID structure**: **40-bit** (5-byte) read-only identifier
- **config.h mapping**: the sequenced integer is placed in the low bytes of the
  5-byte EM ID (see `setId_EM410X` in `chameleon_ultra.cpp`).

### HID Prox (H10301, 26-bit)
- **Carrier**: 125 kHz
- **Standard**: HID Global proprietary; 26-bit **Wiegand** (H10301) format
- **Modulation**: FSK
- **ID structure (26-bit Wiegand)**: 1 leading parity · **8-bit facility code**
  · **16-bit card number** · 1 trailing parity
- **config.h mapping**: the rig sweeps the **card number** and holds the facility
  code fixed (default 0 — set it to your bench value in `setId_HIDProx`). Other
  HID formats (35-bit Corporate 1000, etc.) exist and widen both fields.

### Indala
- **Carrier**: 125 kHz
- **Standard**: Motorola/HID proprietary; PSK-modulated, several bit lengths
- **Note**: not wired up in this rig by default — the Chameleon protocol page
  used here does not document an Indala set-ID command. Add it only if your
  firmware version exposes one (check its enum/command list first).

---

## High frequency — 13.56 MHz

HF tags use a 13.56 MHz carrier. Many support real cryptographic authentication;
for those, a bare ID sweep only exercises the **UID / anti-collision** stage, not
the secure application layer. That is usually exactly what you want when testing
whether a controller or SIEM reacts to unknown cards.

### MIFARE Classic 1K (ISO/IEC 14443 Type A)
- **Carrier**: 13.56 MHz
- **Standard**: **ISO/IEC 14443-2/-3 Type A** (MIFARE Classic is NXP's product
  layer on top). Related: ISO/IEC 14443-4, ISO/IEC 18092 (NFC).
- **Default bit rate**: 106 kbit/s
- **ID structure**: **4-byte (32-bit) UID** (7-byte UIDs also exist). The rig
  sets the UID plus ATQA/SAK via anti-collision data (`setId_Mifare`). Default
  ATQA `0x0004` / SAK `0x08` are typical for MFC 1K — confirm against your test
  cards.

### Other HF worth knowing (not enabled by default)
- **ISO/IEC 14443 Type B** — 13.56 MHz, different modulation/framing than Type A.
- **ISO/IEC 15693** ("vicinity", e.g. ICODE) — 13.56 MHz, longer range, own UID.
- **ISO/IEC 18000-3** — umbrella air-interface standard for 13.56 MHz.

---

## On read timing

You asked for per-type read speed / transmit frequency. Two different things sit
under that word "speed", and only one of them belongs in a public repo as a
fixed number:

1. **Physical-layer rate** — the carrier (125 kHz / 13.56 MHz) and the standard
   bit rate (e.g. 106 kbit/s for 14443A, ~1.95 kbit/s for EM410x). These are
   public facts from the standards above and are listed per type.

2. **How long to hold each emulated ID so a given reader actually latches it**
   (the rig's *dwell time*). This is **reader-specific** — it depends on that
   reader's polling interval and how many frames it needs before it accepts a
   read — and it is also the parameter that, if tuned and published, would read
   as a "how fast can you brute a live reader" recipe.

So the rig treats dwell time as an **operator setting** (`DWELL_MS_DEFAULT`) with
a deliberately slow, conservative default, and the right value is something you
**measure on your own bench**: watch the serial log against your reader/SIEM,
lower the dwell until reads start to fail, then back off. That number is a
property of *your* equipment and belongs in your test notes, not hard-coded here.

This is also the honest answer to "which types can be brute-forced and how fast":
characterise it empirically on the gear you own. Your own measurements are both
more accurate than anything scraped from the web and more defensible to put your
name on.
