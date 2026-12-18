# DeskSense — Dual-Board Desk Productivity Monitor

Standalone two-board hardware system that tracks your productive sitting time with **zero tablet/PC overhead**:

- **Adafruit MEMENTO (ESP32-S3 + OV5640):** Faces your chair and runs 96x96 grayscale DC-compensated background subtraction to detect sitting/away status, even when looking straight down at notes.
- **M5StickC Plus2 (Upgraded 0.96" ST7735S):** Sits on your desk facing you, receiving status packets over **ESP-NOW** (no Wi-Fi router or pairing needed) and tracking your current session + daily productive total.

## Repository Structure

```text
.
├── .github/workflows/build.yml   # Auto-compiles both firmwares & publishes GitHub Release
├── platformio.ini                # Dual PlatformIO envs: [env:memento] & [env:m5stickc_plus2]
├── scripts/merge_bin.py          # Creates 0x0 merged images alongside standard app .bin files
├── include/protocol.h            # Shared ESP-NOW struct, channel & optional unicast MAC
└── src/
    ├── memento/                  # Adafruit MEMENTO camera presence firmware
    └── m5stick/                  # M5StickC Plus2 focus timer firmware
```

## GitHub Actions Build & Release

1. Upload all files in this archive directly to the root of a new GitHub repository (`main` branch).
2. Open the **Actions** tab — `Build & Release DeskSense Firmware` runs automatically on every push.
3. Download your compiled binaries from **Releases → DeskSense Latest Build** (or from the workflow Artifacts):
   - `desksense-m5stickc_plus2-app.bin` — flash via **M5Launcher** / OTA
   - `desksense-m5stickc_plus2-merged.bin` — full image for flashing at `0x0`
   - `desksense-memento-app.bin` — app binary for OTA / launcher
   - `desksense-memento-merged.bin` — full image for flashing at `0x0`

## First-Time Setup & Controls

### 1. Adafruit MEMENTO (Sensor)
- Mount it facing your chair (avoid pointing directly at a bright window).
- Press **Shutter** or **OK** → step away during the 5-second countdown so it captures an empty-chair baseline and locks exposure.
- **UP / DOWN:** Raise or lower detection threshold (`THR`, saved to flash).
- **SELECT:** Toggle the rear TFT screen ON/OFF (Stealth Mode) once positioned.

### 2. M5StickC Plus2 (Desk Timer)
- **Button A (Front) short press:** Switch between **Timer View** and **Sensor Debug & MAC View**.
- **Button A long press (2s):** Reset today's total time.
- **Button B (Side) short press:** Toggle buzzer mute.
- **Button B long press (2s):** Flip screen 180° (`rotation 1` ↔ `3`).
- **Button C (Power) long press (3s):** Save stats & power off cleanly on battery.

### Optional Tweaks
- **Display alignment:** Edit `SCREEN_OFFSET_X` / `SCREEN_OFFSET_Y` in `src/m5stick/display_m5stick.h`.
- **Private unicast link:** Copy the M5StickC MAC shown on the Debug View into `TARGET_PEER_MAC` in `include/protocol.h`.
