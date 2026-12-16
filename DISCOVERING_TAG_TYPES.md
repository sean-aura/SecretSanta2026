# Discovering tag-type values

The one value each cycle-list row must get right is `cuTagType` — the Chameleon
firmware's `tag_specific_type_t` integer for that technology. It is **firmware-
version-specific** (the enum has been renumbered across releases), so a value
list from the web can be stale. This doc records the values confirmed for v2.3
and the two ways to (re)confirm them for any firmware.

## Confirmed values — ChameleonUltra firmware v2.3

From `firmware/application/src/rfid/nfctag/tag_base_type.h` (`tag_specific_type_t`):

| Technology | Name | Value |
|---|---|---|
| EM410x | `TAG_TYPE_EM410X` | **100** |
| HID Prox | `TAG_TYPE_HID_PROX` | **200** |
| ioProx | `TAG_TYPE_IOPROX` | 201 |
| Viking | `TAG_TYPE_VIKING` | 170 |
| PAC/Stanley | `TAG_TYPE_PAC` | 150 |
| Jablotron | `TAG_TYPE_JABLOTRON` | 180 |
| IDTECK | `TAG_TYPE_IDTECK` | 310 |
| MIFARE Mini | `TAG_TYPE_MIFARE_Mini` | 1000 |
| MIFARE Classic 1K | `TAG_TYPE_MIFARE_1024` | **1001** |
| MIFARE Classic 2K | `TAG_TYPE_MIFARE_2048` | 1002 |
| MIFARE Classic 4K | `TAG_TYPE_MIFARE_4096` | 1003 |
| NTAG 213 / 215 / 216 | `TAG_TYPE_NTAG_21x` | 1100 / 1101 / 1102 |

Sense type (`tag_sense_type_t`): `TAG_SENSE_LF = 1`, `TAG_SENSE_HF = 2`.

**Key point:** HID Prox is one tag type (200). There is *no* separate enum per
26-bit / 35-bit / 37-bit format — the format is a byte inside the HID emu-ID
payload. So different HID formats are different *rows* in the cycle list that
share `cuTagType = 200` and differ only in `hidFormat`.

## Method 1 — read them off your own device (authoritative)

This is what DEBUG mode does, and it always matches the firmware you're running:

1. In the official ChameleonUltra app, set a slot's tag type to the one you want.
2. Boot the rig with `#define DEBUG 1` (the default). On connect it calls
   `dumpDiagnostics()`, which prints, per slot, the `hf` and `lf` tag-type
   integers via `GET_SLOT_INFO` (1019):
   ```
   slot 7 (CLI 8): hf=0x0000 (0)  lf=0x00C8 (200)  <-- active
   ```
   `0x00C8 = 200 = HID Prox`.
3. Copy that integer into the row's `cuTagType` in `config.h`, set
   `confirmed = true`, rebuild.

## Method 2 — read the firmware source

The enum is defined in, in order of convenience:

- `RfidResearchGroup/ChameleonUltra` → `firmware/application/src/rfid/nfctag/tag_base_type.h`
  (`tag_specific_type_t`) — the ground truth for your exact version.
- `taichunmin/chameleon-ultra.js` → the `TagType` enum (same values, as JS numbers).
- `ChameleonUltraGUI` (GameTec-live) → its Dart type maps.

## Command codes + payload layouts (v2.3, for reference)

Confirmed from `data_cmd.h` and the handlers in `app_cmd.c`:

| Purpose | Cmd | Payload |
|---|---|---|
| Set active slot | 1003 | `slot` |
| Set slot tag type | 1004 | `slot, type[2]` |
| Init slot default data | 1005 | `slot, type[2]` |
| Enable slot | 1006 | `slot, sense, enable` |
| Get active slot | 1018 | — → `slot` |
| Get slot info | 1019 | — → 8×`hf[2]|lf[2]` |
| Get enabled slots | 1023 | — → 8×`hf|lf` |
| EM410x set emu id | 5000 | 5 bytes |
| HID set emu id | 5002 | 13 bytes: `fmt, fc[4], cn[5], issue, oem[2]` |
| HF14A set anti-coll | 4001 | `uidlen, uid[], atqa[2], sak, atslen, ats[]` |

All of the above reply **`STATUS_SUCCESS = 0x68`** on success (not `0x40`, which
is a low-frequency *reader* status, not the emulator-set status).
