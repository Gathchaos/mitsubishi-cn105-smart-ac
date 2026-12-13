# Mitsubishi Electric `CN105` Smart AC Controller — Custom PCB, Firmware & PWA App

Full-stack open hardware + embedded firmware + installable Web App (PWA) to control a ducted **Mitsubishi Electric** AC indoor unit (paired with a wired `PAC-YT52CRA` / `PAC-YT51CRA` MA wall controller) locally over Wi-Fi, BLE, Apple Home / Google Home (**Matter**), and Home Assistant (**MQTT**).

---

## Repository Layout

- `hardware/mitsubishi-cn105/` — **KiCad 10 Hardware Project** (`60 × 48 mm` 2-layer PCB, ERC & DRC verified, with `J3` 5-pin v2 room-damper / zoning expansion bus)
  - `mitsubishi-cn105.kicad_pro` / `.kicad_sch` / `.kicad_pcb` — Native KiCad 10 project files
  - `mitsubishi-cn105-schematic.pdf` — High-resolution printable schematic diagram
  - `mitsubishi-cn105.step` — 3D ISO-10303 STEP board assembly for enclosure fit checks
  - `production/` — Ready-to-order **JLCPCB Factory SMT Assembly Pack**:
    - `mitsubishi-cn105-gerbers-jlcpcb.zip` — Gerbers + Excellon drill files
    - `mitsubishi-cn105-jlcpcb-bom.csv` — Cost-optimized Bill of Materials with LCSC part numbers
    - `mitsubishi-cn105-jlcpcb-cpl.csv` — Component Pick-and-Place coordinates
- `firmware/` — **ESP32-S3 PlatformIO Firmware (`ESP32-S3-WROOM-1-N8R2`)**
  - Genuine `2400 baud, 8E1` Mitsubishi `CN105` bidirectional UART driver + **Simulated AC Mode** for USB-C desk testing
  - Passive **BLE wireless room-thermometer scanner** (`BTHome v2` & `ATC / pvvx` Xiaomi Mijia `LYWSD03MMC`) feeding real room temperature to `CN105`
  - Simultaneous local **Async WebSocket + REST API**, **Home Assistant MQTT Auto-Discovery**, **Matter-over-Wi-Fi** hook, local CET/CEST schedule engine, and **Wireless Browser OTA** updates
- `app/` — **Custom Installable Progressive Web App (PWA)**
  - Works on iPhone, Android, and desktop browsers (`Add to Home Screen`)
  - Includes a built-in **Interactive Simulator** (with virtual `PAC-YT52CRA` wall-panel sync test buttons) so you can try the entire UI immediately before your PCBs arrive

---

## Quick Start

### 1. Preview the App Right Now (Zero Hardware Needed)
Run a local static server from `app/` and open it in your browser:
```powershell
python -m http.server 8080 --directory app
```
Then open `http://localhost:8080`.

### 2. Inspect or Edit the PCB in KiCad 10
Open `hardware/mitsubishi-cn105/mitsubishi-cn105.kicad_pro` in **KiCad 10** to inspect the schematic, 2-layer copper layout, and 3D board viewer (`Alt+3`).

### 3. Order Factory-Assembled PCBs from JLCPCB
1. Go to https://jlcpcb.com and upload `hardware/mitsubishi-cn105/production/mitsubishi-cn105-gerbers-jlcpcb.zip`.
2. Enable **PCB Assembly** (Top side, Economic PCBA, Qty 5).
3. Upload `mitsubishi-cn105-jlcpcb-bom.csv` and `mitsubishi-cn105-jlcpcb-cpl.csv`, verify component orientation in JLCPCB's 3D preview, and place the order.
4. Pick up a pre-crimped **5-pin `JST PAP-05V-S` (AC `CN105` end) to `JST PHR-5` 2.0 mm cable** (1.5 m–2 m), a small **IP65 ABS enclosure** (`~70 × 50 × 27 mm` with cable gland), and optional acrylic **conformal coating** spray/brush for bathroom false-ceiling steam protection.

### 4. Flash Firmware Over USB-C (First Time Only)
Plug your assembled PCB into your PC via USB-C and run with PlatformIO:
```powershell
cd firmware
pio run -t upload
pio run -t uploadfs
```
Connect to the `Mitsubishi-AC-Setup` Wi-Fi hotspot once to enter your home Wi-Fi credentials, coat and close the IP65 box, turn off the AC breaker before plugging into `CN105` up in the bathroom false ceiling, and enjoy wireless control & future OTA updates from `http://mitsubishi-ac.local`!
