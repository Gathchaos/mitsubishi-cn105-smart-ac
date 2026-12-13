# `Seeed XIAO ESP32S3` Carrier PCB (`v1.2`) — Economic PCBA & Hand-Soldering Guide

This `46 × 38 mm` 2-layer carrier PCB uses **100% JLCPCB Basic SMD parts (\$0.00 extended-part fees)** so you can order **Economic PCBA** for **~\$18–\$22 total delivered** (down from \$95!).

## 1. JLCPCB Upload Files (`production/`)
- **Gerbers:** `mitsubishi-cn105-xiao-gerbers-jlcpcb.zip` (`2 Layers`, `46 × 38 mm`, `1.6 mm`, `LeadFree HASL`)
- **PCB Assembly:** **ON** → **Economic** → **Top Side** → **Qty 2** (or **5**)
- **BOM:** `mitsubishi-cn105-xiao-jlcpcb-bom.csv` (**7 rows, 100% JLCPCB Basic parts!**)
- **CPL:** `mitsubishi-cn105-xiao-jlcpcb-cpl.csv` (origin-aligned 1:1 with Gerbers)

## 2. Four Easy Through-Hole Parts to Hand-Solder (~€10 total)
All four use big, beginner-friendly `2.54 mm` / `2.00 mm` through-hole pins:

| Ref | Part to Buy | Qty | Notes |
| :---: | :--- | :---: | :--- |
| **`J1, J4`** | `1×7` `2.54 mm` female pin headers + **`Seeed Studio XIAO ESP32S3`** (~€6–€7) | 1 set | Solder the two female headers onto `J1`/`J4`, then plug the XIAO in with its **USB-C port facing the top edge (`XIAO ESP32S3` label)**! Includes external stick-on antenna in the box. |
| **`U2`** | **`RECOM R-78E5.0-1.0`** (or any 3-pin `7805`-pinout 12 V → 5 V 1 A switching buck, ~€2) | 1 | Pin 1 = `+12 V IN` (top), Pin 2 = `GND` (middle), Pin 3 = `+5 V OUT` (bottom). |
| **`J2`** | `5-pin` `2.00 mm` JST header (`B5B-PH-K` or `B05B-PASK`, ~€0.20) | 1 | Connects to your Mitsubishi `CN105` 5-pin cable (`1:12V, 2:GND, 3:5V, 4:TX, 5:RX`). |
| **`J3`** | `1×5` `2.54 mm` male or female pin header (~€0.10) | 1 | Optional v2 room-damper expansion bus (`1:+3.3V, 2:GND, 3:D4/SDA, 4:D5/SCL, 5:D3/DIR`). |

## 3. Flashing Firmware Over USB-C
Plug USB-C straight into the `Seeed XIAO ESP32S3` (safe even when attached to the carrier board thanks to Schottky diode `D1`) and flash using PlatformIO environment `mitsubishi_cn105_xiao_s3`:
```powershell
cd firmware
pio run -e mitsubishi_cn105_xiao_s3 -t upload
pio run -e mitsubishi_cn105_xiao_s3 -t uploadfs
```
