<p align="center">
  <img src="assets/logo/orbit-lockup.svg" alt="Orbit" width="280">
</p>

<p align="center">
  <b>A Zune &times; Windows Phone Metro smartwatch firmware and Android companion app for the Waveshare ESP32-S3-Touch-AMOLED-1.75C.</b>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Orbit-2.2.0-e6007e" alt="Orbit 2.2.0">
  <img src="https://img.shields.io/badge/ESP--IDF-5.5+-blue" alt="ESP-IDF 5.5+">
  <img src="https://img.shields.io/badge/LVGL-9.5-brightgreen" alt="LVGL 9.5">
  <img src="https://img.shields.io/badge/Hardware-Waveshare%20AMOLED%201.75C-orange" alt="Waveshare ESP32-S3-Touch-AMOLED-1.75C">
  <img src="https://img.shields.io/badge/License-MIT-lightgrey" alt="MIT License">
</p>

---

Orbit 2.2 brings a unified **Zune &times; Windows Phone 8 / Windows 10 Mobile (Metro)** interface across the round 466&times;466 AMOLED **Waveshare ESP32-S3-Touch-AMOLED-1.75C**, embedded web console, and Android companion app — with Selawik typography, pure black & pure white Dark/Light themes, 8 classic Metro accents, sharp 0 px Live Tiles (with visual phone-side Start Screen Tile Editor), Action Center, Always-on Display + Nightstand Bedside Clock, 6 watch faces + **Orbit Face Studio** (9 layered clock styles, 5 backdrop FX, curved bezel text, drag-and-drop layout & BLE Live Preview), **Rich Open-Meteo Weather** (12-hour forecast sparkline, barometer & multi-city pinning), **Wi-Fi Internet Radio** (MP3/AAC Icecast streaming, ICY metadata & 32-ray circular bezel equalizer), **Halation32** camera viewfinder, 37 built-in apps total, wrist-flick gestures, 80% battery health charge limiting, and **Bluetooth + Wi-Fi OTA updates** with automatic rollback.

## Highlights

- **Windows Phone Metro navigation**: Swipe down from the Lock Screen / Watch Face for **Action Center** (quick toggles, brightness/volume sliders, and notifications), swipe up for the **Start Screen** (customizable Live Tiles), swipe left from the Watch Face for **All Apps** (A–Z jump-grid list or 3-column Metro tile grid), and drag right inside any app to dismiss.
- **Dark & Light Themes + 8 Metro Accents**: Pure black (`#000000`) and pure white (`#FFFFFF`) themes across watch, web setup page, and companion app, with Magenta, Orange, Cyan, Lime, Cobalt, Crimson, Teal, and Amber accents (Always-on Display stays pure black to protect the OLED).
- **Always-on Display (AoD) & Nightstand Clock**: Dims whichever watch face you're using (or cycles your photos) with ±10 px minute-by-minute OLED burn-in shifting, or automatically switches to a dim green oversized **Nightstand Bedside Clock** with a full-bezel charging arc when plugged into USB power.
- **6 Watch Faces + Orbit Face Studio**: *Digital* (Lock / Stacked / Pure), *Analog* (Classic / Minimal / Sport), *Modular* (Agenda / Weather / Pet), *Photo* (Bottom / Top / Compact), *Minimal* (Zune typographic dial), and *Custom* — build up to 6 layered custom faces in the Android **Orbit Face Studio** with 9 clock styles (Digital, Compact, Analog, Minimal, 7-seg LCD, Neon, Split-Flap, Dot Matrix, Comet), 5 backdrop FX (Stars, Meteors, Grid, Halo), curved bezel text, drag-and-drop offsets, custom hex accents, `.orbitface.json` sharing, and BLE Live Mode (or edit over Wi-Fi at `http://orbit.local`).
- **Rich Open-Meteo Weather**: Multi-city weather (current location + up to 2 pinned cities from the companion app), 12-hour forecast sparkline + precipitation bars, barometer + trend, humidity, wind, feels-like, and clothing tips.
- **Visual Start Screen Tile Editor**: Reorder, add, and remove your watch's Wide & Medium Live Tiles directly from the Android companion app with instant BLE sync.
- **Wi-Fi Internet Radio**: Stream direct MP3 & AAC Icecast radio stations directly over the watch's Wi-Fi with `ICY` Now Playing track titles, a 32-ray circular bezel reactive equalizer, and Radio Browser catalog search & station sync in the Android app.
- **Wrist-Flick Gestures**: Flick your wrist while awake to dismiss notification peeks, skip the current playing track, or step back out of an app (toggle in *Settings > Display*).
- **Battery Health**: Optional **80% Charge Limit** in *Settings > Battery* enforced directly via the AXP2101 PMIC (`CELL_BATT_CHG_EN`, 75% resume hysteresis).
- **Bluetooth & Wi-Fi OTA with Rollback**: Dual 4 MB OTA slots with a 5-minute physical approval window (*Settings > System > Allow update*), live on-watch progress screen, direct **Bluetooth (BLE)** firmware streaming from the Android app (no Wi-Fi required) or fast **Wi-Fi** upload, and automatic bootloader rollback if a bad build fails to start.
- **Phone & Computer Connectivity**:
  - **Android (Orbit Companion App)**: Encrypted BLE link with notifications + quick replies, calls, full media controls + album art, calendar/agenda, weather, GPS, photo sync, remote settings, step history, phone-relayed voice assistant, and Bluetooth/Wi-Fi OTA updates.
  - **Android (Gadgetbridge)**: Works out of the box as a *Bangle.js* device.
  - **iPhone**: Native ANCS/AMS/CTS support — notifications, calls, media controls, and clock sync with no app required.
  - **Bluetooth HID & MIDI**: Switch into a wireless macro pad (*Orbit Keys*), presentation remote, or BLE MIDI instrument (*Orbit MIDI*).
- **Smooth Hardware Performance**: Internal DMA double buffering (2 &times; 28 lines) pinned to Core 1 with LVGL objects in 8 MB PSRAM, keeping Core 0 dedicated to Wi-Fi and BLE. Only the visible circle is drawn and sent in the panel's byte order, synced to the panel's tearing-effect pulse for tear-free 30 fps motion with pre-rendered tile snapshots.

## Getting Around

| Gesture / Button | Action |
| --- | --- |
| Swipe down from watch face | Action Center (quick toggles, brightness, volume, notifications) |
| Swipe up from watch face | Start Screen (customizable Live Tiles; long-press a tile to edit) |
| Swipe left from watch face | All Apps (A–Z list with letter jump grid, or 3-column tile grid) |
| Press side (BOOT) button | Open Start Screen (or return to watch face from Start/apps) |
| Double-press side button | Switch to previous app |
| Hold side button | Voice assistant (starts listening immediately) |
| Drag right inside an app | Swipe-to-dismiss back to home |
| Press power button | Back &rarr; home &rarr; rest display (AoD / sleep) |
| Hold power button | Power menu (Off / Restart) |
| Flick wrist while awake | Dismiss peek, skip playing track, or step back out of an app |
| Long-press watch face | Watch face picker & editor |

## Built-in Apps (37)

| Group | Apps |
| --- | --- |
| **Clock** | Alarm, Stopwatch, Timer, World Clock, Calendar |
| **Health & Focus** | Fitness, Workout, Focus (4-4-4-4 Box Breathing + 25/5 Pomodoro) |
| **Audio & Music** | Internet Radio (Wi-Fi MP3/AAC + Bezel EQ), Music Remote, Memos (Voice Recorder), Tuner & Metronome, Sound (dB SPL Meter) |
| **Photography** | Halation32 (XIAO Film Camera Viewfinder), LUMIX Wi-Fi Camera Remote (with time-lapse), Shutter (Phone Camera Remote), Photos, Sun Times, Exposure, Moon |
| **Tools** | Level (2D Spirit Level), Calculator, Flashlight (hold for SOS), Find Phone |
| **Connected** | Voice Assistant, Phone, Agenda, Checklist (Synced To-Do), Home (Smart Home Webhooks), Macro Keys, Presenter, Offline Maps, Weather (12h Curve & Multi-City) |
| **Games & Fun** | 2048, Snake, Virtual Pet |

## Quick Install (Prebuilt Releases)

Download the latest release assets from the [**Releases**](https://github.com/AnriMnwh/Orbit/releases) page (or `releases/` on `main`):

1. **First install over USB** (requires [esptool](https://docs.espressif.com/projects/espressif/esptool/)):
   ```bash
   esptool --chip esp32s3 -p COM5 -b 460800 write_flash 0x0 orbit-v2.2.0-factory.bin
   ```
   *(Replace `COM5` with your watch's serial port, e.g. `/dev/ttyACM0` on Linux or `/dev/cu.usbmodem*` on macOS. Hold BOOT while plugging in USB if flashing doesn't start automatically.)* The factory image covers the start of flash, so it **erases settings, pairings, and saved networks**; photos are kept.

2. **Updating over Bluetooth or Wi-Fi** (no USB cable needed; keeps everything):
   - On the watch: **Settings > System > Allow update**
   - **Over Bluetooth (Orbit Android app, v2.0.0+):** Open the **watch** tab &rarr; **Firmware update** &rarr; choose `orbit-v2.2.0-ota.bin` &rarr; tap **Install over Bluetooth** (no Wi-Fi needed).
   - **Over Wi-Fi (browser or app):** Open `http://orbit.local` (or use **Install over Wi-Fi** in the companion app) &rarr; upload `orbit-v2.2.0-ota.bin`.
   - An OTA update keeps the watch's partition table. Watches first flashed before v1.0.0 keep the original 24 KB settings area until updated once over USB (below).

3. **Updating over USB, keeping your settings**: unzip `orbit-v2.2.0-usb-update.zip` and run the command in its `FLASH.txt`. It writes only the bootloader, partition table, and app, never your settings.

4. **Android companion app** (optional):
   - Install `orbit-companion-v2.2.0.apk` on Android 13+ (API 33+), grant Bluetooth and notification access, and tap **Pair watch**. Confirm the six-digit number shown on both the phone and the watch.
   - If upgrading from an older APK signed with a different release key, uninstall the previous Orbit Companion APK first.

## First-Time Setup & Web Setup Page

On first boot, the watch walks you through Wi-Fi, time zone, phone pairing, accent colour, and watch face selection (you can re-run it anytime under *Settings > System*).

For photos, custom watch faces, macro keys, OpenAI keys, LUMIX Wi-Fi credentials, offline map tiles, and OTA updates, open the watch's built-in setup page:
- **On Wi-Fi**: open `http://orbit.local` (or the IP shown in *Settings > Connectivity*).
- **No Wi-Fi yet**: open *Settings > Connectivity > Set up from phone* to start the `Orbit-Setup` hotspot and scan its QR code (or browse to `http://192.168.4.1`).

## Building from Source

### Watch Firmware (ESP-IDF 5.5+)

```powershell
# Windows (PowerShell wrapper auto-detects ESP-IDF 5.5.x under C:\Espressif)
.\tools\idf.ps1 build
.\tools\idf.ps1 -p COM5 flash monitor
```

Or with standard `idf.py` on Windows/Linux/macOS:
```bash
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

### Android Companion App

Requires JDK 21 and the Android SDK (compileSdk 37):
```bash
cd companion/android
./gradlew :app:testDebugUnitTest :app:assembleDebug
```

### Desktop Simulator

Compiles `main/core`, `main/ui`, and `main/apps` natively with LVGL against mock hardware (requires MSYS2 UCRT64 `gcc`, `cmake`, and `ninja` on Windows):
```powershell
.\tools\sim.ps1          # render all screens to sim/out/*.png
.\tools\sim.ps1 quick    # render screens matching "quick"
```

## Hardware Status & Notes

- **Verified on hardware**: CO5300 QSPI AMOLED display (466×466), CST9217 touch, AXP2101 PMIC (battery, power button, 80% charge limit), QMI8658 IMU, ES8311 speaker + ES7210 dual mics, Wi-Fi, mDNS (`orbit.local`), BLE NimBLE advertising, and internal DMA double buffering (~49 KB free internal RAM + ~6.7 MB free PSRAM at boot).
- **Power**: CPU frequency scaling (80–240 MHz) and display rest/AoD are active; deep/light sleep with radio wake is planned for a future release.
- **Clock**: The 1.75C has no battery-backed clock chip (the non-C 1.75 has a PCF85063, which the firmware uses if present). The time survives restarts and updates, but after a full power-off or flat battery it is set again by the phone (on connect) or by Wi-Fi.
- **Haptics**: The Waveshare 1.75C board has no vibration motor, so alerts use the onboard speaker.
- **Security**: Every Bluetooth peer (Orbit app, Gadgetbridge, iPhone, or a computer using Orbit Keys) must pair with LE Secure Connections and a six-digit number confirmed on the watch before it can read, write or subscribe to anything beyond Device Information and Battery. The watch web server enforces same-origin checks on state-changing API endpoints, sets strict CSP/security headers, zeroes secret buffers after use, and gates OTA behind a 5-minute physical approval window.

## Project Layout

```text
main/core       Portable state, settings, event bus, synth engine
main/ui         Theme, shell, watch faces, Control Centre, tiles
main/apps       Built-in apps (one file per app group)
main/platform   ESP32-S3 hardware layer (board, audio, Wi-Fi, web, BLE, OTA, maps, camera, AI)
main/web        Embedded web setup & OTA page
companion/      Android companion app (Kotlin + Jetpack Compose) & BLE protocol spec
sim/            Desktop LVGL simulator
tools/          Build wrappers and icon/font/logo generators
assets/         Fonts (Selawik, MIT) and Orbit vector/PNG branding
releases/       Prebuilt firmware binaries and signed companion APK
```

## License & Credits

- Licensed under the [MIT License](LICENSE).
- Selawik typeface used under the MIT License (Microsoft Open Source).
- Offline map tiles use data from OpenStreetMap contributors.
