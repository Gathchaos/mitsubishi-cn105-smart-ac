# Mitsubishi Electric `CN105` + Multi-Room Motorized Grille Smart AC System

Complete open-hardware + dual-ESP32 firmware + installable Progressive Web App (PWA) to locally control a ducted **Mitsubishi Electric** heat-pump AC via its internal **`CN105`** UART port (`2400 baud, 8E1`) **and** dynamically zone all **6 room supply grilles** (`R1, LR, R4, KT, R3, R2`) over a linear 4-wire `12 V + RS-485` daisy-chain bus.

- **Full Spanish Engineering Dossier & Pin-to-Pin Wire Layout (6-page A4 PDF):** [`docs/RESUMEN_PROYECTO_AC_ZONIFICACION.pdf`](docs/RESUMEN_PROYECTO_AC_ZONIFICACION.pdf)

---

## System Architecture & Repository Layout

1. **`hardware/mitsubishi-cn105-xiao/` — Ceiling Master PCB `v1.3` (`58 × 54 mm`, `Seeed XIAO ESP32S3`)**
   - Bidirectional `5 V ↔ 3.3 V` `CN105` UART interface (in full two-way sync with the wired `PAC-YT51CRA` / `PAC-YT52CRA` wall panel).
   - Integrated **`SP3485EN` (JLCPCB Basic `C8963`) RS-485 transceiver + `SM712` TVS surge protection + dual 4-pin duct trunk terminals (`TRUNK R` & `TRUNK L`)** + isolated dual-OR `12 V → 5 V` power stage (~**\$19–\$20** for 5 assembled boards on JLCPCB Economic PCBA).
   - Guide: [`hardware/mitsubishi-cn105-xiao/SHOPPING_AND_SOLDERING.md`](hardware/mitsubishi-cn105-xiao/SHOPPING_AND_SOLDERING.md).

2. **`hardware/mitsubishi-grille-node/` — Motorized Room Grille Node PCB `v1.0` (`62 × 52 mm`, `Seeed XIAO ESP32C3`)**
   - Sits tucked inside the plenum behind each room's supply grille; daisy-chains `BUS IN → BUS OUT` (`+12 V, GND, RS485_A, RS485_B`).
   - Pre-soldered **`12 V → 5.0 V @ 2.0 A` buck (`XL1509-5.0E1` Basic)** for high-torque **`20 kg·cm` `DS3218` metal-gear servos**, **`AO3401A` high-side MOSFET cutoff (`0.0 mA` silent night standby)**, **`0.10 Ω 1 W` over-current jam detector**, **4-way DIP switch** (sets Room ID `1..6` + `120 Ω` end-of-line termination at `LR` and `R2`), and an onboard **`TEST` push-button** for ladder calibration.
   - Guide: [`hardware/mitsubishi-grille-node/SHOPPING_AND_SOLDERING.md`](hardware/mitsubishi-grille-node/SHOPPING_AND_SOLDERING.md).

3. **`firmware/` — Ceiling Master Firmware (`Seeed Studio XIAO ESP32S3`)**
   - `CN105` `2400 8E1` driver (`0xFC` checksum, 300 ms TX pacing, `0.5 °C` precision, BLE `BTHome v2` & Xiaomi `ATC/pvvx` room thermometers).
   - **`GrilleZoneBus` RS-485 Master (`38400 8N1`, CRC-8)** with **hard aerodynamic over-pressure protection** (enforces minimum total open area `≥ 200 %` across non-jammed zones) and **1-servo-at-a-time open-before-close sequencing** (so a single `12 V 2 A` PSU drives all 6 rooms cleanly).
   - Async WebSocket/REST API, Home Assistant **MQTT Auto-Discovery**, persistent NVS schedules (`CET/CEST`), and browser **Wireless OTA**.

4. **`firmware-grille-node/` — Room Grille Node Firmware (`Seeed Studio XIAO ESP32C3`)**
   - Single identical binary for all 6 rooms (reads Room ID `1..6` from DIP switch `SW1`), smooth constant-speed servo ramp, `1.65 A` jam backoff & `0.0 mA` cutoff, and local `0 % → 50 % → 100 %` `TEST` button.

5. **`app/` — Installable Progressive Web App (PWA)**
   - Works on iOS, Android, and desktop (`Add to Home Screen`), mirrored to `firmware/data/`.

---

## Build & Flash Commands

```powershell
# 1. Ceiling Master (Seeed Studio XIAO ESP32S3)
cd firmware
pio run -e mitsubishi_cn105_xiao_s3 -t upload
pio run -e mitsubishi_cn105_xiao_s3 -t uploadfs

# 2. All 6 Room Grille Nodes (Seeed Studio XIAO ESP32C3 — same binary on every node!)
cd ../firmware-grille-node
pio run -e mitsubishi_grille_node_c3 -t upload
```
