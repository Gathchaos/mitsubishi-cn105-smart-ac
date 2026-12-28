# Mitsubishi Electric `CN105` Smart AC Controller — Custom PCB, ESP32-S3 Firmware & PWA

Open-hardware PCB + ESP32-S3 firmware + installable Progressive Web App (PWA) to locally control a ducted **Mitsubishi Electric** heat-pump AC via its internal 5-pin **`CN105`** UART port (`2400 baud, 8E1`), working in full two-way sync alongside the existing wired `PAC-YT51CRA` / `PAC-YT52CRA` wall panel.

---

## Repository Layout

- **`hardware/mitsubishi-cn105-xiao/` — Recommended `v1.2.2` Economic Carrier PCB (`46 × 38 mm`)**
  - Uses a plug-in **`Seeed Studio XIAO ESP32S3`** + **100% JLCPCB Basic SMD parts (\$0 extended fees)** → **~\$16 for 5 assembled PCBs** on JLCPCB Economic PCBA, plus 4 easy through-hole parts soldered at home in ~10 minutes.
  - `mitsubishi-cn105-xiao.kicad_pro` / `.kicad_sch` / `.kicad_pcb` / `.step` — KiCad 10 design (`0` ERC, `0` DRC).
  - `mitsubishi-cn105-xiao-schematic.pdf` — Printable schematic diagram.
  - `production/` — Verified JLCPCB Gerbers ZIP, 7-row Basic BOM CSV, and 3D-verified CPL CSV.
  - `SHOPPING_AND_SOLDERING.md` — Exact shopping list, `CN105` cable polarity checklist, and flashing guide.
- **`hardware/mitsubishi-cn105/` — Alternative `v1.1` All-in-One `ESP32-S3-WROOM-1-N16R8` PCB (`60 × 48 mm`)**
  - Full surface-mount design (requires JLCPCB Standard PCBA).
- **`firmware/` — ESP32-S3 PlatformIO Firmware (`v1.3.0`)**
  - True `2400 8E1` Mitsubishi `CN105` driver (`0xFC` checksum, 300 ms TX frame pacing, `0.5 °C` target & remote room temperature precision, automatic staleness fallback to the AC's return thermistor).
  - Thread-safe FreeRTOS queue isolation between `NimBLE 2.x` passive BLE scanner (`BTHome v2` & `ATC / pvvx` Xiaomi Mijia `LYWSD03MMC`), `ESPAsyncWebServer` WebSocket/REST handlers, and the main `CN105` control loop.
  - Home Assistant **MQTT Auto-Discovery**, persistent NVS schedules (`CET/CEST` automatic DST), WPA2 setup AP fallback (`Mitsubishi-AC-Setup` / `cn105setup`) with background router auto-reconnect, and browser **Wireless OTA** updates.
  - Built-in **Bench Simulation Mode** (toggled via BOOT button or UI, never auto-activated on a real AC).
- **`app/` — Installable Progressive Web App (PWA)**
  - Works on iOS, Android, and desktop (`Add to Home Screen`), mirrored into `firmware/data/` for `LittleFS`.
  - Includes an offline **Interactive Simulator** for zero-hardware UI testing.

---

## Quick Start

### 1. Preview the Web App Locally (No Hardware Required)
```powershell
python -m http.server 8080 --directory app
```
Open `http://localhost:8080`.

### 2. Build & Flash Firmware (`Seeed Studio XIAO ESP32S3`)
```powershell
cd firmware
pio run -e mitsubishi_cn105_xiao_s3 -t upload
pio run -e mitsubishi_cn105_xiao_s3 -t uploadfs
```
Connect to Wi-Fi **`Mitsubishi-AC-Setup`** (password: **`cn105setup`**) once to configure your home Wi-Fi, then access the controller anytime at `http://mitsubishi-ac.local`.

### 3. Order the `v1.2.2` Carrier PCBs (~$16 for 5 Assembled Boards)
Follow the step-by-step instructions and `CN105` cable verification checklist in [`hardware/mitsubishi-cn105-xiao/SHOPPING_AND_SOLDERING.md`](hardware/mitsubishi-cn105-xiao/SHOPPING_AND_SOLDERING.md).
