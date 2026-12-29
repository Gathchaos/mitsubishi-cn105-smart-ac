# `Seeed XIAO ESP32S3` Master Carrier PCB (`v1.3`) — CN105 + Dual-Trunk RS-485 Hub

This `58 × 54 mm` 2-layer ceiling master PCB controls your **Mitsubishi Electric** ducted indoor unit via **`CN105`** *and* integrates the **RS-485 transceiver + TVS protection + dual 4-pin screw terminals (`TRUNK R` & `TRUNK L`)** to drive all 6 motorized room grilles (`R1, LR, R4, KT, R3, R2`) from a single box in the false ceiling!

---

## 1. JLCPCB Upload Files (`production/`)
- **Gerbers:** `mitsubishi-cn105-xiao-gerbers-jlcpcb.zip` (`2 Layers`, `58 × 54 mm`, `1.6 mm`, **`LeadFree HASL`**)
- **PCB Assembly:** **ON** → **Economic** → **Top Side** → **Qty 5**
- **BOM:** `mitsubishi-cn105-xiao-jlcpcb-bom.csv` (**10 rows: 9 JLCPCB Basic reels (`SP3485EN` `C8963` is Basic!) + only 1 Extended reel (`SM712` `C521963` RS-485 TVS)**, ~\$17–\$18 total for 5 assembled boards!)
- **CPL:** `mitsubishi-cn105-xiao-jlcpcb-cpl.csv` (origin-aligned 1:1 with Gerbers)

---

## 2. Through-Hole Parts to Hand-Solder on Master `v1.3`

| Ref | Part to Buy | Qty | Notes |
| :---: | :--- | :---: | :--- |
| **`J1, J4`** | `2×` `1×7` `2.54 mm` **female** pin headers + **`Seeed Studio XIAO ESP32S3`** (Amazon ASIN `B0BYSB66S5`, ~€8–€9) | 1 set | Click on the external U.FL antenna first, then plug the XIAO in with **USB-C facing the top edge (`XIAO ESP32S3` label)**. |
| **`U2`** | **`RECOM R-78E5.0-1.0`** (`7805`-pinout 12 V → 5 V 1 A switching buck, ~€2–€3) | 1 | Automatically OR-powered from **either** `CN105` Pin 1 (`+12 V`) **or** your `12 V` Grille PSU (`J6`), with dual Schottky isolation (`D2, D3`) so neither rail can ever back-feed the other! |
| **`J2`** | **`JST B5B-PH-K-S`** (`5-pin` `2.00 mm` **JST-PH** PCB header) + **`CN105` 5-wire cable (`JST PAP-05V-S` on AC end)** | 1 | Check Pin 1 (`+12 V`) polarity with a multimeter before plugging into `J2` (see Section 3 below!). |
| **`J6`** | `2-pin` `3.50 mm` PCB screw terminal (`KF350-2P` / `PT-1.5-2-3.5-H`) + **`12 V DC ≥ 2 A` power supply** | 1 | Plugs into your false-ceiling 230 V outlet to power the 6 room grille servos (`Pin 1 = +12V, Pin 2 = GND`). Optional in Phase 1 before grilles are wired! |
| **`J3, J5`** | `2×` `4-pin` `3.50 mm` PCB screw terminals (`KF350-4P` / `PT-1.5-4-3.5-H`) | 2 | **`J3` (`TRUNK R`):** 4-wire cable (`+12V, GND, A, B`) to `R1 → LR`. **`J5` (`TRUNK L`):** 4-wire cable (`+12V, GND, A, B`) to `R4 → KT → R3 → R2`. |
| **`JP1`** | *(Optional)* `1×2` `2.54 mm` jumper header | 1 | Leave **OPEN** in the ceiling (since `120 Ω` termination is enabled at the two ends `LR` and `R2`). Close with a jumper cap only when bench-testing a single branch. |

---

## 3. Critical `CN105` Cable Polarity Check Before First Plug-In!

Never trust wire colors blindly on aftermarket JST pigtails — **a mirrored 1-to-1 double-ended cable swaps Pin 1 (`+12 V`) with Pin 5 (`RX`)**, which would feed `+12 V` into the 5 V UART level shifter and destroy the ESP32-S3!

1. Turn **OFF** the AC circuit breaker, plug the **`JST PAP-05V-S`** end into the Mitsubishi indoor unit's `CN105` port, turn the breaker on, and verify on the PCB cable end with a multimeter before plugging into `J2`:
   - **Pin 1** (top square pad near `CN105` text) = **`+12 V DC`** (protected by reverse-blocking Schottky `D2`)
   - **Pin 2** = **`GND`**
   - **Pin 3** = **`+5 V DC`**
   - **Pin 4** = **`AC TX`** (~5 V idle)
   - **Pin 5** = **`AC RX`** (~5 V idle)

---

## 4. Flashing Master Firmware & Web App Over USB-C
```powershell
cd firmware
pio run -e mitsubishi_cn105_xiao_s3 -t upload
pio run -e mitsubishi_cn105_xiao_s3 -t uploadfs
```
Connect once to Wi-Fi **`Mitsubishi-AC-Setup`** (password: **`cn105setup`**) to enter your home Wi-Fi, then manage your AC and all 6 motorized grilles at `http://mitsubishi-ac.local`.
