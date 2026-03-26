# PortaPack HackRF — Police Scanner App

A police / public safety scanner app for the [PortaPack HackRF H4M](https://github.com/portapack-mayhem/mayhem-firmware) running Mayhem firmware.

Scans police, fire, and EMS frequencies using **NFM demodulation** (narrowband FM — the standard for public safety radio). Automatically detects signals above a squelch threshold and plays audio through the headphone jack.

---

## Features

- NFM demodulation, 16 kHz bandwidth (standard for police/fire/EMS)
- Loads frequency lists from `FREQMAN/POLICE.TXT` on the SD card
- Falls back to built-in Florida / statewide interop frequencies if no SD card file is found
- Signal lock detection — requires 8 consecutive hits before stopping on a channel (eliminates false triggers)
- Adjustable squelch, browse-wait, and lock-wait timers
- HOLD button to manually stay on a channel
- PREV / NEXT buttons and rotary encoder support for manual stepping
- Opens the full Audio RX app on the current frequency via the AUDIO button
- Settings (squelch, wait timers, last file) are saved between sessions

---

## Included Frequencies (`POLICE.TXT`)

Pre-loaded with South Florida public safety channels:

| Frequency | Description | Status |
|-----------|-------------|--------|
| 158.775 MHz | Glades County Fire/Rescue Dispatch | ✅ Conventional, unencrypted |
| 159.420 MHz | Glades County EMS Dispatch | ✅ Conventional, unencrypted |
| 159.210 MHz | Glades County Jail | ✅ Conventional |
| 151.175 MHz | Glades County Emergency Management | ✅ Conventional |
| 155.745 MHz | Glades County Emergency Management 2 | ✅ Conventional |
| 154.010 MHz | Martin County Fire/Rescue Paging | ✅ Voice paging in clear |
| 462.975 MHz | Martin County EMS Alerting | ✅ In clear |
| 154.400 MHz | Seminole Tribe Fire | ✅ Conventional |
| 155.655 MHz | Seminole Tribe PD | ✅ Conventional |
| 154.280 MHz | FL Fire Mutual Aid "White" | ✅ Statewide interop |
| 154.950 MHz | FL LE Emergency VHF | ✅ Statewide interop |
| 155.370 MHz | FL LE Intercity/Mutual Aid | ✅ Statewide interop |
| 460.275 MHz | FL LE Emergency UHF | ✅ Statewide interop |
| 463.175 MHz | FL EMS MED-8 | ✅ Statewide interop |
| 154.355 MHz | PBC Fire-Rescue Dispatch | ⚠️ May be legacy/backup |
| 154.190 MHz | PBC Fire South/West TAC | ⚠️ May be legacy/backup |
| 154.815 MHz | PBSO West Dispatch F4 (Wellington) | ⚠️ May be legacy/backup |
| 154.145 MHz | PBC Fireground | ⚠️ May be legacy/backup |

> **Note:** Fort Pierce (St. Lucie Co.), Stuart (Martin Co.), and Wellington (Palm Beach Co.) have moved to **encrypted P25 trunked systems**. The conventional frequencies above are for interop channels, fire paging, and any remaining legacy conventional use. Glades County (Moore Haven) is fully conventional and unencrypted.

You can edit `POLICE.TXT` to add your local frequencies. Use [RadioReference.com](https://www.radioreference.com) to find frequencies for your area.

---

## Installation

### Requirements

- [Mayhem firmware](https://github.com/portapack-mayhem/mayhem-firmware) source code
- ARM GNU Toolchain 9.x (`arm-none-eabi-gcc`)
- CMake 3.x, make, lz4, dfu-util

### Step 1 — Clone Mayhem firmware

```bash
git clone --depth=1 --recurse-submodules https://github.com/portapack-mayhem/mayhem-firmware.git
cd mayhem-firmware
```

### Step 2 — Copy the app source files

```bash
cp ui_police_scanner.hpp firmware/application/apps/
cp ui_police_scanner.cpp firmware/application/apps/
```

### Step 3 — Register the app

**`firmware/application/CMakeLists.txt`** — add before `apps/ui_recon.cpp`:
```
apps/ui_police_scanner.cpp
```

**`firmware/application/ui_navigation.cpp`** — add include near the top:
```cpp
#include "ui_police_scanner.hpp"
```

Add to the RX app list (after the `"audio"` entry):
```cpp
{"policescan", "Police Scn", RX, Color::cyan(), &bitmap_icon_scanner, new ViewFactory<PoliceScannerView>()},
```

### Step 4 — Build

```bash
mkdir build && cd build
cmake ..
make -j$(nproc)
```

### Step 5 — Flash

Put your PortaPack into DFU mode (hold the button while plugging in USB), then:

```bash
hackrf_spiflash -w firmware/portapack-mayhem-firmware.bin
```

### Step 6 — Copy frequency list to SD card

Copy `POLICE.TXT` to the `FREQMAN/` folder on your PortaPack SD card.

---

## Usage

On the device: **Receive → Police Scn**

| Control | Action |
|---------|--------|
| **LOAD FILE** | Browse SD card for a `.TXT` freqman file |
| **CLEAR** | Clear the in-memory frequency list |
| **<<PREV / NEXT>>** | Step to previous/next channel manually |
| **\<PAUSE\>** | Pause scanning (rotary encoder steps through channels while paused) |
| **HOLD** | Lock on current channel; press again to resume |
| **REVERSE/FORWARD** | Toggle scan direction |
| **AUDIO** | Open Audio RX app on current frequency |
| **SQ** | Squelch level (dB) — raise if too much noise, lower for weak signals |
| **Wsa** | Seconds to stay on a channel after signal detected |
| **Wsl** | Seconds to wait after signal drops before resuming scan |

---

## Freqman File Format

`POLICE.TXT` uses the standard Mayhem freqman format — one entry per line:

```
f=158775000,d=Glades Co Fire
f=154010000,d=Martin Fire Page
```

- `f=` frequency in Hz
- `d=` description (up to 30 characters)

Files live in `FREQMAN/` on the SD card. You can load any `.TXT` file from that folder using the **LOAD FILE** button.

---

## License

GPL-2.0 — same as the Mayhem firmware this app is built on.
