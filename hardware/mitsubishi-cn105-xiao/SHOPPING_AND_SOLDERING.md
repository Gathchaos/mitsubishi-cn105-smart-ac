# `Seeed XIAO ESP32S3` Carrier PCB (`v1.2.2`) — Economic PCBA & Hand-Soldering Guide

This `46 × 38 mm` 2-layer carrier PCB uses **100% JLCPCB Basic SMD parts (\$0.00 extended-part fees)** so you can order **5 assembled boards via Economic PCBA for ~\$16** (down from \$95!).

---

## 1. JLCPCB Upload Files (`production/`)
- **Gerbers:** `mitsubishi-cn105-xiao-gerbers-jlcpcb.zip` (`2 Layers`, `46 × 38 mm`, `1.6 mm`, **`LeadFree HASL`**)
- **PCB Assembly:** **ON** → **Economic** → **Top Side** → **Qty 5** (same ~\$16 price as Qty 2!)
- **BOM:** `mitsubishi-cn105-xiao-jlcpcb-bom.csv` (**7 rows, 13 SMD parts, 100% JLCPCB Basic**)
- **CPL:** `mitsubishi-cn105-xiao-jlcpcb-cpl.csv` (origin-aligned 1:1 with Gerbers; `D1`, `D4`, `Q1`, `Q2` rotations verified on JLCPCB 3D preview)

---

## 2. Four Easy Through-Hole Parts to Hand-Solder (~€13–€18 total)
All four use big, beginner-friendly `2.54 mm` / `2.00 mm` through-hole pins:

| Ref | Part to Buy | Qty | Notes |
| :---: | :--- | :---: | :--- |
| **`J1, J4`** | `2×` `1×7` `2.54 mm` **female** pin headers + **`Seeed Studio XIAO ESP32S3`** (e.g. Amazon ASIN `B0BYSB66S5`, ~€8–€9) | 1 set | Solder the male pins included in the XIAO box to the XIAO, solder the two **female** `1×7` headers onto `J1`/`J4`, click on the external stick-on U.FL antenna, and plug the XIAO in with **USB-C facing the top edge (`XIAO ESP32S3` label)**! |
| **`U2`** | **`RECOM R-78E5.0-1.0`** (or `R-78E5.0-0.5` / any 3-pin `7805`-pinout 12 V → 5 V switching buck, ~€2–€3) | 1 | Pin 1 (square pad, top) = `+12 V IN`, Pin 2 (middle) = `GND`, Pin 3 (bottom) = `+5 V OUT`. |
| **`J2`** | **`JST B5B-PH-K-S`** (`5-pin` `2.00 mm` **JST-PH** vertical PCB header) + **`CN105` 5-wire cable** (~€2–€4) | 1 | **Important:** The PCB footprint on `J2` is **JST-PH (`B5B-PH-K`)**, while the Mitsubishi AC indoor unit's `CN105` socket is **JST-PA (`PAP-05V-S`)**. Do **not** solder a `B05B-PASK` onto `J2` (different housing key) and make sure your `CN105` cable has **all 5 wires** populated (many cheap pre-made cables omit Pin 1 `+12 V`!). |
| **`J3`** | `1×5` `2.54 mm` male or female pin header (~€0.10) | 1 | Optional **v2 motorized room-grille expansion bus** (`1:+3.3V, 2:GND, 3:D4/GPIO5, 4:D5/GPIO6, 5:D3/GPIO4`). |

---

## 3. Critical `CN105` Cable Polarity Check Before First Plug-In!

Never trust wire colors blindly on aftermarket JST pigtails — **a mirrored 1-to-1 double-ended cable swaps Pin 1 (`+12 V`) with Pin 5 (`RX`)**, which would send `+12 V` into the UART level shifter and destroy the ESP32-S3!

Before plugging `J2` into our PCB:
1. Turn **OFF** the AC circuit breaker, plug the **`JST PAP-05V-S`** end into the Mitsubishi indoor unit's `CN105` port, turn the breaker back on, and check with a multimeter on the bare/PCB cable end:
   - **Pin 1** (square pad on `J2`, top pin near `CN105` text) = **`+12 V DC`** (relative to Pin 2 `GND`)
   - **Pin 2** = **`GND`**
   - **Pin 3** = **`+5 V DC`**
   - **Pin 4** = **`AC TX`** (~5 V idle)
   - **Pin 5** = **`AC RX`** (~5 V idle)
2. *(Backup power bonus)*: If your specific Mitsubishi indoor unit model leaves `CN105` Pin 1 (`+12 V`) unpopulated, you can leave Pin 1 disconnected and simply power the XIAO through its **USB-C port** from any 5 V phone charger plugged into your false-ceiling AC outlet! (`D1` safely isolates the rails, while Pin 3 `+5 V` still biases the 5 V UART level shifter.)

---

## 4. Flashing Firmware & Web App Over USB-C

Plug USB-C straight into the `Seeed XIAO ESP32S3` (safe even while seated in the carrier PCB thanks to Schottky diode `D1`) and run from `firmware/`:
```powershell
pio run -e mitsubishi_cn105_xiao_s3 -t upload
pio run -e mitsubishi_cn105_xiao_s3 -t uploadfs
```
On first boot, connect to Wi-Fi hotspot **`Mitsubishi-AC-Setup`** (password: **`cn105setup`**), open `http://192.168.4.1` (or `http://mitsubishi-ac.local`), save your home Wi-Fi credentials, and all future updates can be uploaded wirelessly from the browser (`Settings → Wireless OTA`).
