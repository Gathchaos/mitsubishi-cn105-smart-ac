# Motorized Room Grille RS-485 Node PCB (`v1.0`) — Shopping, DIP Switch & Soldering Guide

Compact `62 × 52 mm` 2-layer node PCB designed to sit hidden inside each room's AC duct plenum behind the supply grille. Order **Qty 10** via **JLCPCB Economic PCBA** (6 rooms `R1, LR, R4, KT, R3, R2` + 4 spares!).

---

## 1. JLCPCB Upload Files (`production/`)
- **Gerbers:** `mitsubishi-grille-node-gerbers-jlcpcb.zip` (`2 Layers`, `62 × 52 mm`, `1.6 mm`, **`LeadFree HASL`**)
- **PCB Assembly:** **ON** → **Economic** → **Top Side** → **Qty 10** (or **5** if building half first)
- **BOM:** `mitsubishi-grille-node-jlcpcb-bom.csv` (**17 rows: 14 JLCPCB Basic reels + only 3 Extended reels** — `SM712` TVS shared with Master `v1.3`, `22 µH 2.9 A` inductor, and `0.10 Ω 1 W` `2512` jam-sensing shunt)
- **CPL:** `mitsubishi-grille-node-jlcpcb-cpl.csv` (origin-aligned 1:1 with Gerbers)

**Already pre-soldered by JLCPCB on every board:**
- Complete **`12 V → 5.0 V @ 2.0 A` buck power supply** (`XL1509-5.0E1` + `SS34` + `22 µH 2.9 A` shielded inductor + `66 µF` low-ESR ceramic tank) + `SS34` reverse-polarity input protection + isolated `MCU_5V` hold-up rail.
- **`AO3401A` + `2N7002` high-side servo power cutoff (`0.0 mA` standby, zero night buzz)** + **`0.10 Ω 1 W` jam current sensor**.
- **`SP3485EN` RS-485 transceiver** + **`SM712` surge/ESD protection** + **`SW2` (`TEST`) push-button**.

---

## 2. Easy Through-Hole Parts to Hand-Solder per Grille (~€12/room including Servo & XIAO!)

| Ref | Part to Buy | Qty / Node | Notes |
| :---: | :--- | :---: | :--- |
| **`J3, J4`** | `2×` `1×7` `2.54 mm` **female** pin headers + **`Seeed Studio XIAO ESP32C3`** (~€5.50) | 1 set | Plug the XIAO ESP32C3 in with **USB-C facing the top edge (`XIAO ESP32C3` label)**. |
| **`J1, J2`** | `2×` `4-pin` `3.50 mm` PCB screw terminal blocks (`KF350-4P` / Phoenix `PT-1.5-4-3.5-H`, ~€0.30) | 2 | **`BUS IN`** and **`BUS OUT`** daisy-chain (`1:+12V, 2:GND, 3:RS485_A, 4:RS485_B`). |
| **`J5`** | `1×3` `2.54 mm` male pin header + **`DS3218` `20 kg·cm` (`180°`) metal-gear digital servo** (~€5.50) | 1 | Standard 3-pin hobby servo pinout: **Top = Signal (Orange/White)**, **Middle = `+5V` (Red)**, **Bottom = `GND` (Brown/Black)**. |
| **`SW1`** | `4-position` `2.54 mm` THT DIP switch (~€0.15) | 1 | Sets Room ID `1..6` + `120 Ω` RS-485 end-of-line termination (table below) — **1 single firmware works for all 6 rooms!** |
| **`J6`** | *(Optional)* `1×3` `2.54 mm` header for `DS18B20` 1-Wire probe | Optional | Leave unpopulated unless you want to measure duct supply-air temperature inside the vent. |

---

## 3. 4-Way DIP Switch (`SW1`) Room Table

All 6 rooms run the **exact same firmware** (`firmware-grille-node`). Just set `SW1` switches `1–2–3` (Room ID) and switch `4` (`120 Ω` RS-485 termination — **`ON` ONLY at the two ends of the duct line, `LR` and `R2`!**):

| Room / Zone | Duct Trunk | Node ID | SW1-1 (`ID0`) | SW1-2 (`ID1`) | SW1-3 (`ID2`) | SW1-4 (`120 Ω Term`) |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: |
| **`R1`** (Room 1) | Right Trunk (mid) | **1** | **ON** | OFF | OFF | OFF |
| **`LR`** (Living Room) | **Right Trunk END** | **2** | OFF | **ON** | OFF | **ON (`120 Ω`)** |
| **`R4`** (Room 4) | Left Trunk (mid) | **3** | **ON** | **ON** | OFF | OFF |
| **`KT`** (Kitchen) | Left Trunk (mid) | **4** | OFF | OFF | **ON** | OFF |
| **`R3`** (Room 3) | Left Trunk (mid) | **5** | **ON** | OFF | **ON** | OFF |
| **`R2`** (Room 2) | **Left Trunk END** | **6** | OFF | **ON** | **ON** | **ON (`120 Ω`)** |

---

## 4. Flashing & Ladder Testing

1. Plug USB-C into each `Seeed Studio XIAO ESP32C3` on your desk and run once:
   ```powershell
   cd firmware-grille-node
   pio run -e mitsubishi_grille_node_c3 -t upload
   ```
2. Up on the ladder when fitting the 3D-printed Bambu Lab P1S bracket onto a grille, press the onboard **`TEST` button (`SW2`)** to cycle the grille **`0 % (Closed) → 50 % → 100 % (Open)`** live and verify smooth travel before closing the grille into the wall!
